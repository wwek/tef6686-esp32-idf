/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  TEF6686 Headless STM32F072C8T6 Firmware (PE5PVB v3.0.0 SSB/IQ DSP)
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#include "xdr_proto.h"
#include "tef6686_dsp.h"
#include "stm32_usb_cdc.h"
#include "stm32_antenna.h"
#include "stm32_i2c.h"
#include "stm32_i2s.h"
#include "stm32_platform.h"
#include "../Config.h"
#ifndef TEF_HOST_TEST
#include <Arduino.h>
#else
extern uint32_t millis(void);
#endif
#include <string.h>

static char s_line[128];
static uint8_t s_line_pos = 0;
static bool s_line_dropping = false;
static bool s_last_was_cr = false;
static bool s_running = false;
static bool s_ext_enabled = false;
static bool s_force_mono = false;
static uint8_t s_output_mode = 0;
static int16_t s_squelch_db = 0;
static uint8_t s_squelch_mode = 0; /* 0=off, 1=RSSI level, 2=stereo pilot */
static uint8_t s_mute_sources = 0;
static bool s_stereo_force_mono = false;
static bool s_stereo_close_pending = false;
static uint32_t s_stereo_deadline_ms = 0;
static bool s_q_close_pending = false;
static uint32_t s_q_deadline_ms = 0;
static bool s_auto_squelch = false;
static bool s_auto_close_pending = false;
static uint32_t s_auto_deadline_ms = 0;
static uint32_t s_status_interval_ms = 66UL;
static uint32_t s_last_qual_ms = 0;
static uint32_t s_last_rds_ms = 0;
static bool poll_line(bool *out_empty);
static void handle_xdr_line(char *line, bool is_empty);

#define MUTE_SRC_Q     0x01U
#define MUTE_SRC_AUTO  0x02U
#define SQUELCH_DEBOUNCE_MS   250UL
#define AUTOSQUELCH_FM_MS    1000UL
#define AUTOSQUELCH_AM_MS      50UL

static void emit_sig_off_if_ext(void)
{
    if (s_ext_enabled) {
        usb_cdc_puts("@SIG,off,fmt=off,fs=48000,center=0,bw=0,draft=0\n");
    }
}

static bool deadline_reached(uint32_t now, uint32_t deadline)
{
    return (int32_t)(now - deadline) >= 0;
}

static void mute_sources_apply(void)
{
    bool mute = (s_mute_sources != 0U);
    if (mute != tef_is_muted()) {
        (void)tef_set_mute(mute);
    }
}

static void mute_source_set(uint8_t bit, bool on)
{
    if (on) {
        s_mute_sources |= bit;
    } else {
        s_mute_sources &= (uint8_t)~bit;
    }
    mute_sources_apply();
}

static bool output_mode_hw_apply(void)
{
    if (s_output_mode == 2U) {
        return tef_set_output_mode(2U);
    }
    uint8_t eff = (s_output_mode == 1U || s_stereo_force_mono) ? 1U : 0U;
    return tef_set_output_mode(eff);
}

static uint32_t fm_bw_from_index(int32_t idx)
{
    static const uint16_t k_fm_idx_khz[16] = {
        56, 64, 72, 84, 97, 114, 133, 151,
        168, 184, 200, 217, 236, 254, 287, 311,
    };
    if (idx < 0) {
        return 0UL;
    }
    if (idx >= 16) {
        return 0xFFFFFFFFUL;
    }
    return (uint32_t)k_fm_idx_khz[idx] * 1000UL;
}

/* Standard XDR-GTK asynchronous spectrum scanner (Sa/Sb/Sc/Sw/S/Sm -> U<f>=<r>,...\n). */
#define XDR_SCAN_MAX_POINTS   2000UL
#define XDR_SCAN_SETTLE_MS    12UL
#define XDR_SCAN_TIMEOUT_MS   30UL

typedef struct {
    bool        active;
    bool        repeat;
    bool        first_point;
    uint32_t    from_khz;
    uint32_t    to_khz;
    uint32_t    step_khz;
    uint32_t    bw_hz;
    uint32_t    cur_khz;
    uint32_t    tune_ms;
    tef_demod_t scan_demod;
    /* Saved tuner state restored when scan finishes or is interrupted. */
    uint32_t    prev_freq_hz;
    uint32_t    prev_bw_hz;
    tef_demod_t prev_demod;
    bool        prev_muted;
    /* Optional scan antenna (FMDX Sz0/Sz1), restored when scan ends. */
    bool        ant_valid;
    uint8_t     ant;
    uint8_t     prev_ant;
    bool        ant_switched;
} xdr_scan_t;

static xdr_scan_t s_scan;

static void scan_restore_antenna(void)
{
#if TEF_BOARD_FMDX
    if (s_scan.ant_switched) {
        (void)stm32_antenna_select(s_scan.prev_ant);
        s_scan.ant_switched = false;
    }
#endif
}

static uint16_t active_chip_version(const tef_state_t *st)
{
    if (st && st->chip_version != 0U) {
        return st->chip_version;
    }
    return TEF_CHIP_VERSION;
}

static bool scan_band_demod(uint32_t from_khz, uint32_t to_khz, tef_demod_t *out_demod)
{
    uint32_t min_fm = (active_chip_version(tef_get_state()) == 205U) ? 64000UL : 65000UL;
    if (from_khz >= min_fm && to_khz <= 108000UL) {
        *out_demod = TEF_DEMOD_WFM;
        return true;
    }
    if (from_khz >= 144UL && to_khz <= 27000UL) {
        *out_demod = TEF_DEMOD_AM;
        return true;
    }
#if TEF_ENABLE_AIR
    if (from_khz >= 108000UL && to_khz <= 138000UL) {
        *out_demod = TEF_DEMOD_AM;
        return true;
    }
#endif
    return false;
}

static void scan_stop(bool emit_nl)
{
    if (!s_scan.active) {
        return;
    }
    s_scan.active = false;
    if (emit_nl) {
        usb_cdc_putc('\n');
    }
    scan_restore_antenna();

    (void)tef_tune_hz(s_scan.prev_freq_hz, s_scan.prev_demod);
    (void)tef_set_bandwidth_hz(s_scan.prev_bw_hz);
    tef_reset_rds();
    (void)tef_set_mute(s_scan.prev_muted);
}

static bool scan_start(bool repeat)
{
    if (s_scan.from_khz == 0UL || s_scan.to_khz < s_scan.from_khz || s_scan.step_khz == 0UL) {
        return false;
    }
    if (((s_scan.to_khz - s_scan.from_khz) / s_scan.step_khz) >= XDR_SCAN_MAX_POINTS) {
        return false;
    }
    tef_demod_t target_demod;
    if (!scan_band_demod(s_scan.from_khz, s_scan.to_khz, &target_demod)) {
        return false;
    }

    const tef_state_t *st = tef_get_state();
    if (!st->initialized) {
        return false;
    }
    if (st->iq_active) {
        (void)tef_iq_exit();
        emit_sig_off_if_ext();
        st = tef_get_state();
    }

    s_scan.prev_freq_hz = st->freq_hz;
    s_scan.prev_bw_hz = st->bw_hz;
    s_scan.prev_demod = st->demod;
    s_scan.prev_muted = tef_is_muted();
    s_scan.scan_demod = target_demod;
    s_scan.repeat = repeat;
    s_scan.cur_khz = s_scan.from_khz;
    s_scan.first_point = true;
    s_scan.ant_switched = false;
#if TEF_BOARD_FMDX
    if (s_scan.ant_valid) {
        uint8_t prev = stm32_antenna_current();
        if (s_scan.ant != prev) {
            if (!stm32_antenna_select(s_scan.ant)) {
                return false;
            }
            s_scan.prev_ant = prev;
            s_scan.ant_switched = true;
        }
    }
#endif

    (void)tef_set_mute(true);
    if (!tef_tune_hz(s_scan.from_khz * 1000UL, target_demod)) {
        scan_restore_antenna();
        (void)tef_set_mute(s_scan.prev_muted);
        return false;
    }
    if (s_scan.bw_hz > 0UL || target_demod == TEF_DEMOD_WFM) {
        (void)tef_set_bandwidth_hz(s_scan.bw_hz);
    }

    s_scan.active = true;
    s_scan.tune_ms = millis();
    usb_cdc_putc('U');
    return true;
}

static void scan_process(void)
{
    if (!s_scan.active) {
        return;
    }
    uint32_t elapsed = (uint32_t)(millis() - s_scan.tune_ms);
    if (elapsed < XDR_SCAN_SETTLE_MS) {
        return;
    }

    tef_quality_t q;
    bool ready = tef_read_quality(&q);
    uint16_t ts = ready ? (uint16_t)(q.status & 0x01FFU) : 0U;
    if ((!ready || ts < 10U) && elapsed < XDR_SCAN_TIMEOUT_MS) {
        return;
    }

    int16_t dbf_x10 = ready ? (int16_t)(((int32_t)q.level * 100 + 10875) / 100) : 0;
    if (!s_scan.first_point) {
        usb_cdc_putc(',');
    }
    s_scan.first_point = false;
    usb_cdc_put_u32(s_scan.cur_khz);
    usb_cdc_putc('=');
    usb_cdc_put_decimal(dbf_x10, 1U);

    if (s_scan.cur_khz > (0xFFFFFFFFUL - s_scan.step_khz) ||
        (s_scan.cur_khz + s_scan.step_khz) > s_scan.to_khz) {
        if (!s_scan.repeat) {
            scan_stop(true);
            return;
        }
        usb_cdc_putc('\n');
        usb_cdc_putc('U');
        s_scan.cur_khz = s_scan.from_khz;
        s_scan.first_point = true;
    } else {
        s_scan.cur_khz += s_scan.step_khz;
    }

    if (!tef_tune_scan_khz(s_scan.cur_khz, s_scan.scan_demod)) {
        scan_stop(true);
        return;
    }
    s_scan.tune_ms = millis();
}

static bool str_ieq(const char *a, const char *b)
{
    while (*a && *b) {
        char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (ca != cb) return false;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static bool parse_u32(const char *s, uint32_t *out)
{
    if (!s || *s < '0' || *s > '9') return false;
    uint32_t v = 0;
    while (*s >= '0' && *s <= '9') {
        uint32_t d = (uint32_t)(*s - '0');
        if (v > (0xFFFFFFFFUL - d) / 10UL) return false;
        v = v * 10UL + d;
        s++;
    }
    if (*s != '\0') return false;
    *out = v;
    return true;
}

#if TEF_ENABLE_DIAG
static bool parse_hex16(const char *s, uint16_t *out)
{
    if (!s || !*s) return false;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    if (!*s) return false;
    uint32_t v = 0;
    uint8_t digits = 0;
    while (*s) {
        char c = *s++;
        uint8_t d;
        if (c >= '0' && c <= '9') d = (uint8_t)(c - '0');
        else if (c >= 'a' && c <= 'f') d = (uint8_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') d = (uint8_t)(c - 'A' + 10);
        else return false;
        if (++digits > 4U) return false;
        v = (v << 4U) | d;
    }
    *out = (uint16_t)v;
    return true;
}

/* Decimal by default so 128 means 128; 0x-prefixed accepts hex. */
static bool parse_word16(const char *s, uint16_t *out)
{
    if (!s || !*s) return false;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        return parse_hex16(s, out);
    }
    uint32_t v = 0;
    if (!parse_u32(s, &v) || v > 0xFFFFUL) return false;
    *out = (uint16_t)v;
    return true;
}
#endif

static bool parse_i32(const char *s, int32_t *out)
{
    if (!s || !*s) return false;
    bool neg = false;
    if (*s == '-') {
        neg = true;
        s++;
    }
    uint32_t u = 0;
    if (!parse_u32(s, &u)) return false;
    if (neg) {
        if (u > 2147483648UL) return false;
        *out = (u == 2147483648UL) ? (-2147483647L - 1L) : -(int32_t)u;
    } else {
        if (u > 2147483647UL) return false;
        *out = (int32_t)u;
    }
    return true;
}

static uint8_t split_csv(char *buf, char **tok, uint8_t max_tok)
{
    uint8_t n = 0;
    char *p = buf;
    while (n < max_tok) {
        tok[n++] = p;
        char *c = strchr(p, ',');
        if (!c) break;
        *c = '\0';
        p = c + 1;
    }
    return n;
}

static void ext_err(const char *code)
{
    usb_cdc_puts("@ERR,");
    usb_cdc_puts(code);
    usb_cdc_putc('\n');
}

static void ext_err2(const char *code, const char *detail)
{
    usb_cdc_puts("@ERR,");
    usb_cdc_puts(code);
    usb_cdc_putc(',');
    usb_cdc_puts(detail);
    usb_cdc_putc('\n');
}

static uint32_t xdr_step_for_demod(tef_demod_t demod)
{
    return (demod == TEF_DEMOD_WFM) ? 10UL : 1UL;
}

static void send_tune_line(const tef_state_t *st)
{
    usb_cdc_putc('T');
    usb_cdc_put_u32(st->freq_hz / 1000UL);
    usb_cdc_putc(',');
    usb_cdc_put_u32(xdr_step_for_demod(st->demod));
    usb_cdc_putc('\n');
}

static void send_b_line(void)
{
    usb_cdc_putc('B');
    usb_cdc_put_u32((uint32_t)s_output_mode);
    usb_cdc_putc('\n');
}

static void send_antenna_line(void)
{
#if TEF_BOARD_FMDX
    usb_cdc_putc('Z');
    usb_cdc_put_u32(stm32_antenna_current());
    usb_cdc_putc('\n');
#endif
}

static const char *band_name_for_state(const tef_state_t *st)
{
    if (st->demod == TEF_DEMOD_WFM) {
        return (st->freq_hz >= 65000000UL && st->freq_hz <= 74000000UL) ? "OIRT" : "FM";
    }
    if (st->freq_hz >= 108000000UL) {
        return "AIR";
    }
    if (st->freq_hz < 520000UL) {
        return "LW";
    }
    if (st->freq_hz <= 1710000UL) {
        return "MW";
    }
    return "SW";
}

static bool parse_demod_atom(const char *s, tef_demod_t *out)
{
    if (str_ieq(s, "wfm") || str_ieq(s, "fm")) { *out = TEF_DEMOD_WFM; return true; }
    if (str_ieq(s, "am"))  { *out = TEF_DEMOD_AM;  return true; }
    if (str_ieq(s, "usb")) { *out = TEF_DEMOD_USB; return true; }
    if (str_ieq(s, "lsb")) { *out = TEF_DEMOD_LSB; return true; }
    if (str_ieq(s, "cw"))  { *out = TEF_DEMOD_CW;  return true; }
    if (str_ieq(s, "sam")) { *out = TEF_DEMOD_SAM; return true; }
    if (str_ieq(s, "nfm")) { *out = TEF_DEMOD_NFM; return true; }
    return false;
}

static void handle_ext_cap(void)
{
    const tef_state_t *st = tef_get_state();
    const uint16_t chip = active_chip_version(st);

    /* 5-line @CAP proto=1 frame with pipe-separated lists (spec section 4.3.1). */
    usb_cdc_puts("@CAP,proto=1,fw=3.0.0-stm32,board=stm32f072c8,chip=TEF6686,patch=");
    if (chip == 205U) {
        usb_cdc_puts("205");
    } else if (chip == 102U) {
        usb_cdc_puts("102");
    } else {
        usb_cdc_puts("auto");
    }
    usb_cdc_puts(",rtc=none\n");

    usb_cdc_puts("@CAP,rx,bands=fm|oirt|lw|mw|sw");
#if TEF_ENABLE_AIR
    usb_cdc_puts("|air");
#endif
    usb_cdc_puts(",demod=wfm|nfm|am|sam|usb|lsb|cw,am_flt=");
    usb_cdc_put_u32(TEF_ENABLE_AM_FILTERS ? TEF_AM_FILTER_COUNT : 4U);
    usb_cdc_puts(",fm_flt=0,feat=cw_narrow");
#if TEF_ENABLE_IQ
    usb_cdc_puts("|dsp_ring_iq");
#endif
    usb_cdc_puts(",board_id=");
    usb_cdc_puts(TEF_BOARD_NAME);
    usb_cdc_puts(",antennas=");
    usb_cdc_put_u32(stm32_antenna_count());
    usb_cdc_puts("\n");

    usb_cdc_puts("@CAP,sig,i2s=");
    usb_cdc_putc(AUDIO_I2S_ENABLED ? '1' : '0');
    usb_cdc_puts(",fs=48000,paths=af");
#if TEF_ENABLE_IQ
    const bool has_stereo = tef_patch_stream_has_stereo_iq(chip) ||
                            (chip == 0U && TEF_PATCH_AUTO && TEF_CHIP_V205);
    const bool has_mem = tef_patch_stream_has_chip(chip) || chip == 0U;
    usb_cdc_puts((has_stereo || has_mem) ? "|if|iq" : "|if");
    usb_cdc_puts(",disc=,iq_modes=");
    if (has_mem) {
        usb_cdc_puts("mem");
        if (has_stereo) {
            usb_cdc_putc('|');
        }
    }
    if (has_stereo) {
        usb_cdc_puts("zero_if|offset6|offset8|offset12");
    }
    usb_cdc_puts(",sig_bw=");
    usb_cdc_puts(TEF_ENABLE_AM_FILTERS ? "12|17" : "0");
    usb_cdc_puts(",iq_draft=");
    usb_cdc_putc((has_stereo || has_mem) ? '1' : '0');
#else
    usb_cdc_puts(",disc=,iq_modes=,sig_bw=0,iq_draft=0");
#endif
    usb_cdc_puts("\n@CAP,net,http_port=0,audio_http=,audio_ws=,rtsp_port=0,rtp_push=0,rtp_port=0,rtp_fmt=none\n@CAP,END\n");
}

static void handle_ext_info(void)
{
    /* Dynamic runtime snapshot only (matches ESP32 format plus optional stage=<n>). */
    const tef_state_t *st = tef_get_state();
    const char *sig = "off";
    const char *fmt = "off";
    uint32_t bw_hz = (st->demod == TEF_DEMOD_CW && st->cw_narrow) ? 500UL : st->bw_hz;
    char draft = '0';

    if (st->iq_active) {
        bw_hz = (uint32_t)st->iq_bw_khz * 1000UL;
        if (st->iq_mode == TEF_IQ_LOWIF12) {
            sig = "if";
            fmt = "real_if";
        } else {
            sig = "iq";
            fmt = "complex_iq";
            draft = st->iq_draft ? '1' : '0';
        }
    }

    usb_cdc_puts("@INFO,band=");
    usb_cdc_puts(band_name_for_state(st));
    usb_cdc_puts(",mode=");
    usb_cdc_puts(tef_demod_name(st->demod));
    usb_cdc_puts(",freq=");
    usb_cdc_put_u32(st->freq_hz);
    usb_cdc_puts(",bw=");
    usb_cdc_put_u32(bw_hz);
    usb_cdc_puts(",sig=");
    usb_cdc_puts(sig);
    usb_cdc_puts(",fmt=");
    usb_cdc_puts(fmt);
    usb_cdc_puts(",draft=");
    usb_cdc_putc(draft);
    usb_cdc_puts(",stage=");
    usb_cdc_put_u32(st->init_stage);
    usb_cdc_putc('\n');
}

#if TEF_ENABLE_DIAG
static void handle_ext_diag(char **tok, uint8_t n)
{
    const tef_state_t *st = tef_get_state();
    if (n > 1U) {
        if (str_ieq(tok[1], "mem")) {
            if (n < 3U || n > 4U) {
                ext_err("arg");
                return;
            }
            uint16_t addr = 0;
            if (!parse_hex16(tok[2], &addr)) {
                ext_err("arg");
                return;
            }
            if (n == 4U) {
                uint16_t value = 0;
                if (!parse_word16(tok[3], &value)) {
                    ext_err("arg");
                    return;
                }
                if (!tef_write_mem(addr, value, false)) {
                    ext_err2("failed", "hw");
                    return;
                }
            }
            uint16_t got = 0;
            if (!tef_read_mem(addr, &got)) {
                ext_err2("failed", "hw");
                return;
            }
            usb_cdc_puts("@DIAG,mem=");
            usb_cdc_put_hex16(addr);
            usb_cdc_putc(':');
            usb_cdc_put_hex16(got);
            usb_cdc_putc('\n');
            return;
        }
        if (str_ieq(tok[1], "memq")) {
            if (n != 2U) {
                ext_err("arg");
                return;
            }
            static const uint16_t cells[4] = {0x1EE2U, 0x1EE4U, 0x1EF0U, 0x1EF1U};
            uint16_t vals[4];
            for (uint8_t i = 0; i < 4U; i++) {
                if (!tef_read_mem(cells[i], &vals[i])) {
                    ext_err2("failed", "hw");
                    return;
                }
            }
            bool armed = false;
            uint16_t slot = 0;
            (void)tef_mem_diag_status(&armed, &slot);
            usb_cdc_puts("@DIAG,memq,1EE2=");
            usb_cdc_put_hex16(vals[0]);
            usb_cdc_puts(",1EE4=");
            usb_cdc_put_hex16(vals[1]);
            usb_cdc_puts(",1EF0=");
            usb_cdc_put_hex16(vals[2]);
            usb_cdc_puts(",1EF1=");
            usb_cdc_put_hex16(vals[3]);
            usb_cdc_puts(",mode=");
            usb_cdc_puts(tef_iq_mode_name(st->iq_mode));
            usb_cdc_puts(",armed=");
            usb_cdc_putc(armed ? '1' : '0');
            usb_cdc_puts(",slot=");
            usb_cdc_put_hex16(slot);
            usb_cdc_putc('\n');
            return;
        }
        ext_err("arg");
        return;
    }
    /* Snapshot error/ISR from previous radio op before probing the bus. */
    const stm32_i2c_err_t prev_err = stm32_i2c_last_err();
    const uint32_t prev_isr = stm32_i2c_last_isr();

    usb_cdc_puts("@DIAG,board=");
    usb_cdc_puts(TEF_BOARD_NAME);
    usb_cdc_puts(",i2c_clk=");
    usb_cdc_put_u32(stm32_i2c_clock_hz());
    usb_cdc_puts(",i2c_pins=");
    usb_cdc_puts(TEF_I2C_PINS_NAME);
    usb_cdc_puts(",i2c_err=");
    usb_cdc_puts(stm32_i2c_err_name(prev_err));
    usb_cdc_putc(':');
    usb_cdc_put_hex16((uint16_t)prev_isr);
    usb_cdc_puts(",scl=");
    usb_cdc_putc(stm32_i2c_read_scl() ? '1' : '0');
    usb_cdc_puts(",sda=");
    usb_cdc_putc(stm32_i2c_read_sda() ? '1' : '0');
    usb_cdc_puts(",scan=");
    bool found = false;
    for (uint8_t a = 3U; a < 0x78U; a++) {
        if (stm32_i2c_scan_probe(a)) {
            if (found) {
                usb_cdc_putc('/');
            }
            usb_cdc_put_hex8(a);
            found = true;
        }
    }
    if (!found) {
        usb_cdc_puts("none");
    }
    usb_cdc_puts(",ref=");
    usb_cdc_put_u32(TEF_REF_CLOCK_HZ);
    usb_cdc_puts(",ant=");
    usb_cdc_put_u32(stm32_antenna_current());
    usb_cdc_puts(",cnt=");
    usb_cdc_put_u32(stm32_antenna_count());
    usb_cdc_puts(",stage=");
    usb_cdc_put_u32(st->init_stage);
    usb_cdc_puts(",tef_state=");
    usb_cdc_put_hex16(st->last_op_state);
    usb_cdc_puts(",tef_raw=");
    usb_cdc_put_hex16(st->raw_id[0]);
    usb_cdc_putc(':');
    usb_cdc_put_hex16(st->raw_id[1]);
    usb_cdc_putc(':');
    usb_cdc_put_hex16(st->raw_id[2]);
    usb_cdc_puts(",det=V");
    usb_cdc_put_u32(st->detected_chip_version ? st->detected_chip_version : st->chip_version);
    if (st->chip_fallback && st->chip_version != 0U) {
        usb_cdc_puts(",sel=V");
        usb_cdc_put_u32(st->chip_version);
    }
#if TEF_PATCH_AUTO
    usb_cdc_puts(",exp=AUTO");
#else
    usb_cdc_puts(",exp=V");
    usb_cdc_put_u32(TEF_CHIP_VERSION);
#endif
#if AUDIO_I2S_ENABLED
    {
        stm32_i2s_diag_t ad;
        stm32_i2s_get_diag(&ad);
        usb_cdc_puts(",i2s_en=");
        usb_cdc_putc(ad.started ? '1' : '0');
        usb_cdc_puts(",i2s_ws_to=");
        usb_cdc_put_u32(ad.ws_timeouts);
        usb_cdc_puts(",i2s_dma_cnt=");
        usb_cdc_put_u32(ad.dma_cnt);
        usb_cdc_puts(",i2s_peak=");
        usb_cdc_put_u32(ad.last_peak);
        usb_cdc_puts(",i2s_ovr=");
        usb_cdc_put_u32(ad.ovr_err);
        usb_cdc_puts(",uac_alt=");
        usb_cdc_put_u32(ad.uac_alt);
        usb_cdc_puts(",uac_tx_cnt=");
        usb_cdc_put_u32(ad.uac_tx_cnt);
        usb_cdc_puts(",i2s_pins=");
        usb_cdc_put_u32(ad.pins);
    }
#endif
    usb_cdc_putc('\n');
}
#endif

#if TEF_ENABLE_IQ
static bool parse_sig_bw_khz(const char *arg, uint8_t *out_bw)
{
    uint32_t v = 0UL;
    if (!parse_u32(arg, &v) || (v != 12UL && v != 17UL)) {
        return false;
    }
    *out_bw = (uint8_t)v;
    return true;
}

/* 统一扁平 @SIG 命令（最多 3 个参数段，强制同名 @SIG 前缀回显）：
 *   @SIG,off
 *   @SIG,if[,<bw_khz>]
 *   @SIG,iq,<mem|zero_if|offset6|offset8|offset12>[,<bw_khz>]
 *   其中 @SIG,iq,mem 附带 tap=i2s_mem 以标识经 I2S 输出的内存抽头。
 */
static void handle_ext_sig(char **tok, uint8_t n)
{
    const tef_state_t *st = tef_get_state();
    if (!st->initialized) {
        ext_err("state");
        return;
    }
    if (n < 2U) {
        ext_err("arg");
        return;
    }

    if (str_ieq(tok[1], "off")) {
        if (n > 2U) {
            ext_err("arg");
            return;
        }
        if (!tef_iq_exit()) {
            ext_err2("failed", "hw");
            return;
        }
        usb_cdc_puts("@SIG,off,fmt=off,fs=48000,center=0,bw=0,draft=0\n");
        return;
    }

    tef_iq_mode_t mode = TEF_IQ_OFF;
    int32_t offset = 0L;
    uint8_t bw_khz = 17U; /* Omitted bw_khz => chip max supported bandwidth. */
    const char *sub_name = NULL;

    if (str_ieq(tok[1], "disc")) {
        ext_err("unsupported");
        return;
    }
    if (str_ieq(tok[1], "if")) {
        if (n > 3U) {
            ext_err("arg");
            return;
        }
        if (n == 3U && !parse_sig_bw_khz(tok[2], &bw_khz)) {
            ext_err("range");
            return;
        }
        mode = TEF_IQ_LOWIF12;
        offset = 12000L;
    } else if (str_ieq(tok[1], "iq")) {
        if (n < 3U || n > 4U) {
            ext_err("arg");
            return;
        }
        if (str_ieq(tok[2], "zero_if")) {
            mode = TEF_IQ_ZERO_IF;
            offset = 0L;
            sub_name = "zero_if";
        } else if (str_ieq(tok[2], "offset6")) {
            mode = TEF_IQ_STEREO_OFFSET;
            offset = 6000L;
            sub_name = "offset6";
        } else if (str_ieq(tok[2], "offset8")) {
            mode = TEF_IQ_STEREO_OFFSET;
            offset = 8000L;
            sub_name = "offset8";
        } else if (str_ieq(tok[2], "offset12")) {
            mode = TEF_IQ_STEREO_OFFSET;
            offset = 12000L;
            sub_name = "offset12";
        } else if (str_ieq(tok[2], "mem")) {
            mode = TEF_IQ_MEMORY;
            offset = 0L;
            sub_name = "mem";
        } else {
            ext_err("arg");
            return;
        }
        if (mode == TEF_IQ_MEMORY && n == 4U) {
            ext_err("arg");
            return;
        }
        if (n == 4U && !parse_sig_bw_khz(tok[3], &bw_khz)) {
            ext_err("range");
            return;
        }
    } else {
        ext_err("arg");
        return;
    }

    if (mode == TEF_IQ_MEMORY) {
        const bool am_ok = (st->freq_hz >= 5000UL && st->freq_hz <= 32766000UL);
#if TEF_ENABLE_AIR
        const bool air_ok = (st->freq_hz >= 108000000UL && st->freq_hz <= 327100000UL);
#else
        const bool air_ok = false;
#endif
        if (st->demod == TEF_DEMOD_WFM || (!am_ok && !air_ok)) {
            ext_err2("band", "iq_memory_not_fm");
            return;
        }
    } else if (st->freq_hz < 5000UL || st->freq_hz > 32766000UL) {
        ext_err2("band", "iq_am_band_only");
        return;
    }
    if (mode != TEF_IQ_LOWIF12 && mode != TEF_IQ_MEMORY &&
        !tef_patch_stream_has_stereo_iq(st->chip_version)) {
        ext_err2("unsupported", "chip");
        return;
    }

    if (!tef_iq_enter(mode, offset, bw_khz)) {
        ext_err2("failed", "hw");
        return;
    }

    st = tef_get_state();
    usb_cdc_puts("@SIG,");
    if (mode == TEF_IQ_LOWIF12) {
        usb_cdc_puts("if,fmt=real_if");
    } else {
        usb_cdc_puts("iq,");
        usb_cdc_puts(sub_name);
        if (mode == TEF_IQ_MEMORY) {
            /* 标识 DSP 内存抽头经 I2S 输出，与 ESP32 的 tap=dsp_ring 成对对应 */
            usb_cdc_puts(",tap=i2s_mem");
        }
        usb_cdc_puts(",fmt=complex_iq");
    }
    usb_cdc_puts(",fs=48000,center=");
    usb_cdc_put_i32(st->iq_offset_hz);
    usb_cdc_puts(",bw=");
    usb_cdc_put_u32((uint32_t)st->iq_bw_khz * 1000UL);
    usb_cdc_puts(",draft=");
    usb_cdc_putc(st->iq_draft ? '1' : '0');
    usb_cdc_putc('\n');
}
#endif

static void handle_ext_band(char **tok, uint8_t n)
{
    if (n < 2U) {
        ext_err("arg");
        return;
    }
    const tef_state_t *st = tef_get_state();
    if (!st->initialized) {
        ext_err("state");
        return;
    }

    const char *band_name = NULL;
    uint32_t f_min = 0;
    uint32_t f_max = 0;
    uint32_t f_def = 0;
    bool is_fm = false;

    if (str_ieq(tok[1], "FM")) {
        band_name = "FM";
        f_min = 64000000UL;
        f_max = 108000000UL;
        f_def = 87500000UL;
        is_fm = true;
    } else if (str_ieq(tok[1], "OIRT")) {
        band_name = "OIRT";
        f_min = 65000000UL;
        f_max = 74000000UL;
        f_def = 65900000UL;
        is_fm = true;
    } else if (str_ieq(tok[1], "LW")) {
        band_name = "LW";
        f_min = 144000UL;
        f_max = 519000UL;
        f_def = 198000UL;
    } else if (str_ieq(tok[1], "MW") || str_ieq(tok[1], "AM")) {
        band_name = "MW";
        f_min = 520000UL;
        f_max = 1710000UL;
        f_def = 999000UL;
    } else if (str_ieq(tok[1], "SW")) {
        band_name = "SW";
        f_min = 1711000UL;
        f_max = 27000000UL;
        f_def = 7050000UL;
    } else if (str_ieq(tok[1], "AIR")) {
#if TEF_ENABLE_AIR
        band_name = "AIR";
        f_min = 108000000UL;
        f_max = 138000000UL;
        f_def = 118000000UL;
#else
        ext_err("unsupported");
        return;
#endif
    } else {
        ext_err("band");
        return;
    }

    if (st->iq_active) {
        ext_err("state");
        return;
    }

    uint32_t target_hz = (st->freq_hz >= f_min && st->freq_hz <= f_max) ? st->freq_hz : f_def;
    tef_demod_t target_demod = is_fm ? TEF_DEMOD_WFM
                                     : (st->demod == TEF_DEMOD_WFM ? TEF_DEMOD_AM : st->demod);

    if (!tef_tune_hz(target_hz, target_demod)) {
        ext_err2("failed", "hw");
        return;
    }
    tef_reset_rds();
    usb_cdc_puts("@BAND,");
    usb_cdc_puts(band_name);
    usb_cdc_putc(',');
    usb_cdc_put_u32(tef_get_state()->freq_hz);
    usb_cdc_putc('\n');
}

#if TEF_ENABLE_IQ
#define IQ_MAX_PAIRS       128U
#define IQ_PAIRS_PER_LINE  16U
#define IQ_STREAM_DEFAULT_BLOCKS 8U
#define IQ_STREAM_MAX_BLOCKS     64U

static uint32_t s_iq_seq = 0;
static tef_dsp_ring_iq_raw_t s_iq_raw;

static void cdc_tx_room(void)
{
    /* 限制 CDC TX 环占用在 256 B 以内，避免长块流输出把 512 B 环写满。 */
    const uint32_t start = millis();
    while (usb_cdc_tx_available() > 256U &&
           (uint32_t)(millis() - start) < 100UL) {
    }
}

static char iq_hex_nibble(uint8_t v)
{
    static const char digits[] = "0123456789abcdef";
    return digits[v & 0x0FU];
}

static void iq_put_i16_le(int16_t value)
{
    const uint16_t u = (uint16_t)value;
    usb_cdc_putc(iq_hex_nibble((uint8_t)((u >> 4U) & 0x0FU)));
    usb_cdc_putc(iq_hex_nibble((uint8_t)(u & 0x0FU)));
    usb_cdc_putc(iq_hex_nibble((uint8_t)((u >> 12U) & 0x0FU)));
    usb_cdc_putc(iq_hex_nibble((uint8_t)((u >> 8U) & 0x0FU)));
}

static void iq_put_meta_common(const char *mode, uint32_t seq)
{
    usb_cdc_puts("@IQ,meta,seq=");
    usb_cdc_put_u32(seq);
    usb_cdc_puts(",tap=dsp_ring,mode=");
    usb_cdc_puts(mode);
}

static void iq_emit_meta_snapshot(uint32_t seq, uint32_t pairs,
                                  const tef_dsp_ring_iq_raw_t *raw)
{
    iq_put_meta_common("snapshot", seq);
    usb_cdc_puts(",pairs=");
    usb_cdc_put_u32(pairs);
    usb_cdc_puts(",fs=");
    usb_cdc_put_u32(raw->twice_rate / 2U);
    usb_cdc_puts(",center=");
    usb_cdc_put_i32(raw->center_hz);
    usb_cdc_puts(",inverted=");
    usb_cdc_putc(raw->inverted ? '1' : '0');
    usb_cdc_putc('\n');
}

static void iq_emit_meta_stream(uint32_t seq, uint32_t block, uint32_t blocks,
                                uint32_t t_ms, const tef_dsp_ring_iq_raw_t *raw)
{
    iq_put_meta_common("stream", seq);
    usb_cdc_puts(",block=");
    usb_cdc_put_u32(block);
    usb_cdc_puts(",blocks=");
    usb_cdc_put_u32(blocks);
    usb_cdc_puts(",t_ms=");
    usb_cdc_put_u32(t_ms);
    usb_cdc_puts(",pairs=");
    usb_cdc_put_u32(IQ_MAX_PAIRS);
    usb_cdc_puts(",fs=");
    usb_cdc_put_u32(raw->twice_rate / 2U);
    usb_cdc_puts(",center=");
    usb_cdc_put_i32(raw->center_hz);
    usb_cdc_puts(",inverted=");
    usb_cdc_putc(raw->inverted ? '1' : '0');
    usb_cdc_putc('\n');
}

static void iq_emit_data_line(uint32_t seq, uint32_t chunk,
                              const int16_t *iq, uint32_t first_pair,
                              uint32_t pairs)
{
    cdc_tx_room();
    usb_cdc_puts("@IQ,data,");
    usb_cdc_put_u32(seq);
    usb_cdc_putc(',');
    usb_cdc_put_u32(chunk);
    usb_cdc_putc(',');
    const uint32_t words = pairs * 2U;
    const uint32_t base = first_pair * 2U;
    for (uint32_t i = 0; i < words; i++) {
        iq_put_i16_le(iq[base + i]);
    }
    usb_cdc_putc('\n');
}

static void iq_emit_end(uint32_t seq)
{
    usb_cdc_puts("@IQ,END,");
    usb_cdc_put_u32(seq);
    usb_cdc_putc('\n');
}

static void iq_emit_data_lines(uint32_t seq, const tef_dsp_ring_iq_raw_t *raw,
                               uint32_t pairs)
{
    uint32_t chunk = 0;
    for (uint32_t first = 0; first < pairs; first += IQ_PAIRS_PER_LINE) {
        uint32_t n = pairs - first;
        if (n > IQ_PAIRS_PER_LINE) {
            n = IQ_PAIRS_PER_LINE;
        }
        iq_emit_data_line(seq, chunk, raw->iq, first, n);
        chunk++;
    }
}

static void iq_emit_stream_end(uint32_t ok, uint32_t failed,
                               uint32_t elapsed_ms, uint32_t blocks)
{
    uint32_t avg_tenths = 0U;
    const uint32_t attempted = ok + failed;
    if (attempted > 0U) {
        avg_tenths = (elapsed_ms * 10U + attempted / 2U) / attempted;
    }
    usb_cdc_puts("@IQ,stream,end,ok=");
    usb_cdc_put_u32(ok);
    usb_cdc_puts(",failed=");
    usb_cdc_put_u32(failed);
    usb_cdc_puts(",elapsed_ms=");
    usb_cdc_put_u32(elapsed_ms);
    usb_cdc_puts(",avg_block_ms=");
    usb_cdc_put_u32(avg_tenths / 10U);
    usb_cdc_putc('.');
    usb_cdc_putc((char)('0' + (avg_tenths % 10U)));
    usb_cdc_puts(",blocks=");
    usb_cdc_put_u32(blocks);
    usb_cdc_putc('\n');
}

static void iq_send_capture_error(int rc)
{
    if (rc == 1) {
        ext_err2("failed", "no_variation");
    } else {
        ext_err2("failed", "hw");
    }
}

static bool iq_check_ready(void)
{
    const tef_state_t *st = tef_get_state();
    if (st->iq_active) {
        ext_err2("state", "dsp_ring_iq_raw_active");
        return false;
    }
    if (st->demod == TEF_DEMOD_WFM ||
        (st->freq_hz >= 64000000UL && st->freq_hz <= 108000000UL)) {
        ext_err2("state", "dsp_ring_iq_requires_non_wfm");
        return false;
    }
    if (s_scan.active) {
        ext_err("busy");
        return false;
    }
    if (!tef_patch_stream_has_chip(st->chip_version)) {
        ext_err2("unsupported", "chip");
        return false;
    }
    return true;
}

static void iq_emit_stream_block(uint32_t seq, uint32_t block, uint32_t blocks,
                                 uint32_t t_ms)
{
    iq_emit_meta_stream(seq, block, blocks, t_ms, &s_iq_raw);
    iq_emit_data_lines(seq, &s_iq_raw, IQ_MAX_PAIRS);
    iq_emit_end(seq);
}

static void handle_ext_iq_stream(char **tok, uint8_t n)
{
    if (n > 3U) {
        ext_err("arg");
        return;
    }
    uint32_t blocks = IQ_STREAM_DEFAULT_BLOCKS;
    if (n == 3U) {
        if (!parse_u32(tok[2], &blocks) || blocks < 1UL || blocks > IQ_STREAM_MAX_BLOCKS) {
            ext_err("range");
            return;
        }
    }
    if (!iq_check_ready()) {
        return;
    }
    if (!tef_dsp_ring_iq_prepare()) {
        ext_err2("failed", "hw");
        iq_emit_stream_end(0U, 1U, 0U, blocks);
        return;
    }
    const uint32_t start_ms = millis();
    uint32_t ok = 0U;
    uint32_t failed = 0U;
    bool interrupted = false;
    for (uint32_t i = 0; i < blocks; i++) {
        bool empty = false;
        if (poll_line(&empty)) {
            if (!empty) {
                interrupted = true;
                break;
            }
        }
        const uint32_t t_ms = millis() - start_ms;
        const int rc = tef_dsp_ring_iq_capture(&s_iq_raw);
        if (rc != 0) {
            failed = 1U;
            iq_send_capture_error(rc);
            break;
        }
        ok++;
        const uint32_t seq = ++s_iq_seq;
        iq_emit_stream_block(seq, i, blocks, t_ms);
    }
    const uint32_t elapsed_ms = millis() - start_ms;
    iq_emit_stream_end(ok, failed, elapsed_ms, blocks);
    if (interrupted) {
        handle_xdr_line(s_line, false);
    }
}

static void handle_ext_iq(char **tok, uint8_t n)
{
    if (n < 2U || tok[1][0] == '\0') {
        ext_err2("arg", "usage=@IQ,<read|stream|stop>[,<pairs|blocks>]");
        return;
    }
    if (str_ieq(tok[1], "stop")) {
        if (n != 2U) {
            ext_err("arg");
            return;
        }
        if (tef_get_state()->iq_active) {
            ext_err2("state", "dsp_ring_iq_raw_active");
            return;
        }
        tef_dsp_ring_iq_stop();
        usb_cdc_puts("@IQ,stop\n");
        return;
    }
    if (str_ieq(tok[1], "stream")) {
        handle_ext_iq_stream(tok, n);
        return;
    }
    if (!str_ieq(tok[1], "read")) {
        ext_err2("arg", "usage=@IQ,<read|stream|stop>[,<pairs|blocks>]");
        return;
    }
    if (n > 3U) {
        ext_err("arg");
        return;
    }
    uint32_t pairs = IQ_MAX_PAIRS;
    if (n == 3U) {
        if (!parse_u32(tok[2], &pairs) || pairs < 1UL || pairs > IQ_MAX_PAIRS) {
            ext_err("range");
            return;
        }
    }
    if (!iq_check_ready()) {
        return;
    }
    if (!tef_dsp_ring_iq_prepare()) {
        ext_err2("failed", "hw");
        return;
    }
    const int rc = tef_dsp_ring_iq_capture(&s_iq_raw);
    if (rc != 0) {
        iq_send_capture_error(rc);
        return;
    }
    const uint32_t seq = ++s_iq_seq;
    iq_emit_meta_snapshot(seq, pairs, &s_iq_raw);
    iq_emit_data_lines(seq, &s_iq_raw, pairs);
    iq_emit_end(seq);
}
#endif /* TEF_ENABLE_IQ */

static void handle_ext_line(char *line)
{
    s_ext_enabled = true;
    char *tok[6] = {0};
    uint8_t n = split_csv(line, tok, 6U);
    if (n == 0U) return;

    if (str_ieq(tok[0], "@CAP")) {
        handle_ext_cap();
        return;
    }
    if (str_ieq(tok[0], "@INFO")) {
        handle_ext_info();
        return;
    }
    if (str_ieq(tok[0], "@DIAG")) {
#if TEF_ENABLE_DIAG
        handle_ext_diag(tok, n);
#else
        ext_err("unsupported");
#endif
        return;
    }
    if (str_ieq(tok[0], "@IQ")) {
#if TEF_ENABLE_IQ
        handle_ext_iq(tok, n);
#else
        ext_err2("unsupported", "chip");
#endif
        return;
    }
    if (str_ieq(tok[0], "@SIG")) {
#if TEF_ENABLE_IQ
        handle_ext_sig(tok, n);
#else
        ext_err("unsupported");
#endif
        return;
    }
    /* Guard write @ commands while @SIG is active; allow read-only bare @OPT,<key> queries. */
    const bool is_opt_query = (str_ieq(tok[0], "@OPT") && n == 2U);
    const bool guarded_in_sig = str_ieq(tok[0], "@BAND") ||
                                str_ieq(tok[0], "@TUNE") ||
                                str_ieq(tok[0], "@BW") ||
                                (str_ieq(tok[0], "@OPT") && !is_opt_query);
    if (guarded_in_sig && tef_get_state()->iq_active) {
        ext_err("state");
        return;
    }

    if (str_ieq(tok[0], "@BAND")) {
        handle_ext_band(tok, n);
        return;
    }
    if (str_ieq(tok[0], "@MODE")) {
        if (n != 2U) {
            ext_err("arg");
            return;
        }
        tef_demod_t d;
        if (!parse_demod_atom(tok[1], &d)) {
            ext_err("mode");
            return;
        }
        if (tef_get_state()->iq_active) {
            (void)tef_iq_exit();
        }
        if (!tef_set_demod(d)) {
            ext_err2("failed", "hw");
            return;
        }
        usb_cdc_puts("@MODE,");
        usb_cdc_puts(tef_demod_name(d));
        usb_cdc_putc('\n');
        return;
    }
    if (str_ieq(tok[0], "@TUNE")) {
        if (n != 2U) {
            ext_err("arg");
            return;
        }
        uint32_t hz = 0;
        if (!parse_u32(tok[1], &hz)) {
            ext_err("range");
            return;
        }
        if (!tef_tune_hz(hz, tef_get_state()->demod)) {
            ext_err("range");
            return;
        }
        usb_cdc_puts("@TUNE,");
        usb_cdc_put_u32(tef_get_state()->freq_hz);
        usb_cdc_putc('\n');
        return;
    }
    if (str_ieq(tok[0], "@BW")) {
        if (n != 2U) {
            ext_err("arg");
            return;
        }
        uint32_t hz = 0;
        if (!parse_u32(tok[1], &hz)) {
            ext_err("range");
            return;
        }
        const tef_state_t *st = tef_get_state();
        if (st->demod == TEF_DEMOD_CW && hz > 0UL && hz < 1000UL) {
            (void)tef_set_cw_narrow(true);
            usb_cdc_puts("@BW,500\n");
            return;
        }
        if (st->demod == TEF_DEMOD_CW && st->cw_narrow) {
            (void)tef_set_cw_narrow(false);
        }
        if (!tef_set_bandwidth_hz(hz)) {
            ext_err("range");
            return;
        }
        usb_cdc_puts("@BW,");
        usb_cdc_put_u32(tef_get_state()->bw_hz);
        usb_cdc_putc('\n');
        return;
    }
    if (str_ieq(tok[0], "@OPT")) {
        if (n < 2U || n > 3U || tok[1][0] == '\0') {
            ext_err("arg");
            return;
        }
        if (str_ieq(tok[1], "ssb_agc")) {
            if (n == 2U) {
                usb_cdc_puts("@OPT,ssb_agc,");
                usb_cdc_puts(tef_get_state()->ssb_agc_fast ? "fast\n" : "slow\n");
                return;
            }
            bool fast = str_ieq(tok[2], "fast");
            if (!fast && !str_ieq(tok[2], "slow")) {
                ext_err("arg");
                return;
            }
            (void)tef_set_ssb_agc_fast(fast);
            usb_cdc_puts("@OPT,ssb_agc,");
            usb_cdc_puts(fast ? "fast\n" : "slow\n");
            return;
        }
        if (str_ieq(tok[1], "sam_side")) {
            if (n == 2U) {
                uint8_t cur = tef_get_state()->sam_side;
                usb_cdc_puts("@OPT,sam_side,");
                usb_cdc_puts(cur == 0U ? "both\n" : cur == 1U ? "usb\n" : "lsb\n");
                return;
            }
            uint8_t side = str_ieq(tok[2], "both") ? 0U
                         : str_ieq(tok[2], "usb")  ? 1U
                         : str_ieq(tok[2], "lsb")  ? 2U : 9U;
            if (side > 2U || !tef_set_sam_side(side)) {
                ext_err("arg");
                return;
            }
            usb_cdc_puts("@OPT,sam_side,");
            usb_cdc_puts(side == 0U ? "both\n" : side == 1U ? "usb\n" : "lsb\n");
            return;
        }
        ext_err2("unsupported", tok[1]);
        return;
    }

    ext_err("unknown");
}

static void handle_xdr_line(char *line, bool is_empty)
{
    if (is_empty) {
        /* Blank line cancels active scan silently and restores tuner state. */
        if (s_scan.active) {
            scan_stop(false);
        }
        return;
    }
    if (line[0] == '\0') {
        return;
    }
    stm32_led_command_pulse();
    /* Any incoming command interrupts an active spectrum scan and restores state. */
    if (s_scan.active) {
        scan_stop(true);
    }
    if (line[0] == '@') {
        handle_ext_line(line);
        return;
    }

    char cmd = line[0];
    const char *arg = line + 1;
    uint32_t u = 0;
    int32_t v = 0;

    switch (cmd) {
        case 'x':
            if (arg[0] != '\0') break;
            usb_cdc_puts("\nOK\n");
            send_tune_line(tef_get_state());
            send_b_line();
            send_antenna_line();
            break;

        case 'X':
            if (arg[0] != '\0') break;
            s_running = false;
            break;

        case 'M':
            if (parse_u32(arg, &u) && u <= 1U) {
                bool was_iq = tef_get_state()->iq_active;
                if (was_iq) {
                    (void)tef_iq_exit();
                    if (!tef_get_state()->iq_active) {
                        emit_sig_off_if_ext();
                    }
                }
                tef_demod_t target = (u == 0U) ? TEF_DEMOD_WFM : TEF_DEMOD_AM;
                if (tef_set_demod(target)) {
                    usb_cdc_putc('M');
                    usb_cdc_put_u32(u);
                    usb_cdc_putc('\n');
                    send_tune_line(tef_get_state());
                }
            }
            break;

        case 'T':
            if (parse_u32(arg, &u)) {
                tef_demod_t prev_d = tef_get_state()->demod;
                bool prev_is_fm = (prev_d == TEF_DEMOD_WFM);
                tef_demod_t d = prev_d;
                bool valid = false;
                if (u >= 64000UL && u <= 108000UL) {
                    d = TEF_DEMOD_WFM;
                    valid = true;
                } else if (u >= 144UL && u <= 27000UL) {
                    if (d == TEF_DEMOD_WFM) {
                        d = TEF_DEMOD_AM;
                    }
                    valid = true;
                }
#if TEF_ENABLE_AIR
                else if (u > 108000UL && u <= 138000UL) {
                    if (d == TEF_DEMOD_WFM) {
                        d = TEF_DEMOD_AM;
                    }
                    valid = true;
                }
#endif
                if (!valid) {
                    break;
                }
                bool was_iq = tef_get_state()->iq_active;
                if (was_iq) {
                    (void)tef_iq_exit();
                    if (!tef_get_state()->iq_active) {
                        emit_sig_off_if_ext();
                    }
                }
                if (tef_tune_hz(u * 1000UL, d)) {
                    tef_reset_rds();
                    bool new_is_fm = (tef_get_state()->demod == TEF_DEMOD_WFM);
                    if (new_is_fm != prev_is_fm) {
                        usb_cdc_putc('M');
                        usb_cdc_putc(new_is_fm ? '0' : '1');
                        usb_cdc_putc('\n');
                    }
                    send_tune_line(tef_get_state());
                    usb_cdc_puts("V0\n");
                }
            }
            break;

        case 'S':
            switch (arg[0]) {
                case 'a':
                    if (parse_u32(arg + 1, &u)) {
                        s_scan.from_khz = u;
                    }
                    break;
                case 'b':
                    if (parse_u32(arg + 1, &u)) {
                        s_scan.to_khz = u;
                    }
                    break;
                case 'c':
                    if (parse_u32(arg + 1, &u) && u > 0UL) {
                        s_scan.step_khz = u;
                    }
                    break;
                case 'w':
                    if (parse_u32(arg + 1, &u)) {
                        s_scan.bw_hz = u;
                    }
                    break;
                case 'z':
#if TEF_BOARD_FMDX
                    /* FMDX scan antenna: accept 0 or 1 (up to TEF_ANTENNA_COUNT). */
                    if (parse_u32(arg + 1, &u) && u < (uint32_t)stm32_antenna_count()) {
                        s_scan.ant_valid = true;
                        s_scan.ant = (uint8_t)u;
                    }
#else
                    /* Optional antenna parameter accepted as no-op on single-SMA hardware. */
#endif
                    break;
                case '\0':
                    (void)scan_start(false);
                    break;
                case 'm':
                    if (arg[1] == '\0') {
                        (void)scan_start(true);
                    }
                    break;
                default:
                    break;
            }
            break;

        case 'D':
            if (parse_u32(arg, &u) && u <= 2U && tef_set_deemphasis((uint8_t)u)) {
                usb_cdc_putc('D');
                usb_cdc_put_u32(u);
                usb_cdc_putc('\n');
            }
            break;

        case 'A':
            if (parse_u32(arg, &u) && u <= 3U && tef_set_agc((uint8_t)u)) {
                usb_cdc_putc('A');
                usb_cdc_put_u32(u);
                usb_cdc_putc('\n');
            }
            break;

        case 'F':
            if (tef_get_state()->demod == TEF_DEMOD_WFM && !tef_get_state()->iq_active &&
                parse_i32(arg, &v) && v >= -1 && v <= 15) {
                uint32_t bw_hz = fm_bw_from_index(v);
                if (bw_hz != 0xFFFFFFFFUL && tef_set_bandwidth_hz(bw_hz)) {
                    usb_cdc_putc('F');
                    usb_cdc_put_i32(v);
                    usb_cdc_putc('\n');
                }
            }
            break;

        case 'I':
            if (parse_u32(arg, &u) && u >= 31UL && u <= 1000UL) {
                s_status_interval_ms = u;
                usb_cdc_putc('I');
                usb_cdc_put_u32(u);
                usb_cdc_putc('\n');
            }
            break;

        case 'V':
            if (parse_u32(arg, &u) && u <= 100UL) {
                uint32_t aligned = ((u + 3UL) / 6UL) * 6UL;
                if (aligned > 36UL) {
                    aligned = 36UL;
                }
                if (tef_set_attenuation((uint8_t)aligned)) {
                    usb_cdc_putc('V');
                    usb_cdc_put_u32(aligned);
                    usb_cdc_putc('\n');
                }
            }
            break;

        case 'W':
            if (parse_u32(arg, &u)) {
                uint32_t bw_hz = (u == 0UL) ? 0UL : (u < 1000UL ? (u * 1000UL) : u);
                if (tef_set_bandwidth_hz(bw_hz)) {
                    usb_cdc_putc('W');
                    usb_cdc_put_u32(u);
                    usb_cdc_putc('\n');
                }
            }
            break;

        case 'Y':
            if (parse_u32(arg, &u) && u <= 100U && tef_set_volume((uint8_t)u)) {
                usb_cdc_putc('Y');
                usb_cdc_put_u32(u);
                usb_cdc_putc('\n');
            }
            break;

        case 'Q':
            if (parse_i32(arg, &v) && v >= -120L && v <= 1000L) {
                s_squelch_db = (int16_t)v;
                s_q_close_pending = false;
                if (v < 0) {
                    s_squelch_mode = 2U;
                    mute_source_set(MUTE_SRC_Q, false);
                } else if (v == 0) {
                    s_squelch_mode = 0U;
                    mute_source_set(MUTE_SRC_Q, false);
                } else {
                    if (s_squelch_mode != 1U) {
                        mute_source_set(MUTE_SRC_Q, false);
                    }
                    s_squelch_mode = 1U;
                }
                if (v >= 0 && s_stereo_force_mono) {
                    s_stereo_force_mono = false;
                    s_stereo_close_pending = false;
                    (void)output_mode_hw_apply();
                }
                usb_cdc_putc('Q');
                usb_cdc_put_i32(v);
                usb_cdc_putc('\n');
            }
            break;

        case 'B':
            if (parse_u32(arg, &u) && u <= 2U) {
                uint8_t prev = s_output_mode;
                s_output_mode = (uint8_t)u;
                if (output_mode_hw_apply()) {
                    s_force_mono = (u == 1U);
                    send_b_line();
                } else {
                    s_output_mode = prev;
                }
            }
            break;

        case 'H':
            if (arg[0] == '\0') {
                s_auto_squelch = !s_auto_squelch;
            } else if (arg[0] == '0' && arg[1] == '\0') {
                s_auto_squelch = false;
            } else if (arg[0] == '1' && arg[1] == '\0') {
                s_auto_squelch = true;
            } else {
                break;
            }
            s_auto_close_pending = false;
            if (!s_auto_squelch) {
                mute_source_set(MUTE_SRC_AUTO, false);
            }
            usb_cdc_putc('H');
            usb_cdc_putc(s_auto_squelch ? '1' : '0');
            usb_cdc_putc('\n');
            break;

        case 'G':
            /* Strictly accept only standard 2-bit G<eq><ims> (G00..G11); reject
             * legacy G?/G?i/G?s and non-standard tokens such as GDFU or 3-digit strings. */
            if ((arg[0] == '0' || arg[0] == '1') &&
                (arg[1] == '0' || arg[1] == '1') &&
                arg[2] == '\0') {
                (void)tef_set_ims_eq(arg[0] == '1', arg[1] == '1');
                usb_cdc_putc('G');
                usb_cdc_putc(arg[0]);
                usb_cdc_putc(arg[1]);
                usb_cdc_putc('\n');
            }
            break;

        case 'Z':
            /* Z0..Z3 on DIY placeholder; FMDX drives PB6 and delays 50 ms. */
            if (parse_u32(arg, &u) && u < (uint32_t)stm32_antenna_count()) {
                if (stm32_antenna_select((uint8_t)u)) {
#if TEF_BOARD_FMDX
                    tef_reset_rds();
#endif
                    usb_cdc_putc('Z');
                    usb_cdc_put_u32(u);
                    usb_cdc_putc('\n');
                }
            }
            break;

        default:
            break;
    }
}

static bool poll_line(bool *out_empty)
{
    while (usb_cdc_rx_available()) {
        char c = (char)usb_cdc_rx_read();
        if (c == '\n' && s_last_was_cr) {
            s_last_was_cr = false;
            continue;
        }
        if (c == '\r' || c == '\n') {
            s_last_was_cr = (c == '\r');
            if (s_line_dropping) {
                s_line_dropping = false;
                s_line_pos = 0U;
                ext_err2("range", "line_too_long");
                continue;
            }
            if (s_line_pos > 0U) {
                s_line[s_line_pos] = '\0';
                s_line_pos = 0U;
                *out_empty = false;
                return true;
            }
            s_line[0] = '\0';
            *out_empty = true;
            return true;
        }
        s_last_was_cr = false;
        if (s_line_dropping) {
            continue;
        }
        if (s_line_pos < (sizeof(s_line) - 1U)) {
            s_line[s_line_pos++] = c;
        } else {
            s_line_dropping = true;
            s_line_pos = 0U;
        }
    }
    return false;
}

void xdr_proto_init(void)
{
    s_line_pos = 0U;
    s_line_dropping = false;
    s_last_was_cr = false;
    s_running = false;
    s_ext_enabled = false;
    s_force_mono = false;
    s_output_mode = 0U;
    s_squelch_db = 0;
    s_squelch_mode = 0U;
    s_mute_sources = 0U;
    s_stereo_force_mono = false;
    s_stereo_close_pending = false;
    s_stereo_deadline_ms = 0UL;
    s_q_close_pending = false;
    s_q_deadline_ms = 0UL;
    s_auto_squelch = false;
    s_auto_close_pending = false;
    s_auto_deadline_ms = 0UL;
    s_status_interval_ms = 66UL;
    s_last_qual_ms = 0UL;
    s_last_rds_ms = 0UL;
#if TEF_ENABLE_IQ
    s_iq_seq = 0UL;
    memset(&s_iq_raw, 0, sizeof(s_iq_raw));
#endif
    memset(&s_scan, 0, sizeof(s_scan));
    stm32_antenna_init();
}

void xdr_proto_await_startup(void)
{
    for (;;) {
        stm32_led_poll();
        bool is_empty = false;
        if (!poll_line(&is_empty) || is_empty) {
            continue;
        }
        stm32_led_command_pulse();
        if (s_line[0] == 'x' && s_line[1] == '\0') {
            s_running = true;
            return;
        }
        if (s_line[0] == '@') {
            handle_ext_line(s_line);
        }
    }
}

bool xdr_proto_is_running(void)
{
    return s_running;
}

void xdr_proto_hello(void)
{
    usb_cdc_puts("\nOK\n");
    send_tune_line(tef_get_state());
    send_b_line();
    send_antenna_line();
}

static void push_quality(void)
{
    tef_quality_t q;
    if (!tef_read_quality(&q)) {
        return;
    }

    int16_t dbf_x10 = (int16_t)(((int32_t)q.level * 100 + 10875) / 100);
    int16_t cci = 0;
    if (q.cochannel >= 32U) {
        int32_t clamped = (q.cochannel > 360U) ? 360L : (int32_t)q.cochannel;
        cci = (int16_t)(((clamped - 32L) * 100L) / 328L);
    }
    /* Real USN/ACI (0..100%) and IF bandwidth (kHz, raw is 0.1 kHz units),
     * matching main/xdr_core.c standard XDR-GTK signal push format. */
    uint32_t aci = q.noise / 10U;
    if (aci > 100U) {
        aci = 100U;
    }
    uint32_t bw_khz = q.bandwidth / 10U;

    uint32_t now = millis();
    bool is_wfm = (tef_get_state()->demod == TEF_DEMOD_WFM);

    /* Q>0 信号静噪：保留 250 ms 延迟关门去抖。 */
    if (s_squelch_mode == 1U) {
        bool want_mute = (dbf_x10 / 10) < s_squelch_db;
        if (!want_mute) {
            s_q_close_pending = false;
            mute_source_set(MUTE_SRC_Q, false);
        } else if ((s_mute_sources & MUTE_SRC_Q) == 0U) {
            if (!s_q_close_pending) {
                s_q_close_pending = true;
                s_q_deadline_ms = now + SQUELCH_DEBOUNCE_MS;
            } else if (deadline_reached(now, s_q_deadline_ms)) {
                s_q_close_pending = false;
                mute_source_set(MUTE_SRC_Q, true);
            }
        }
    }

    /* Q<0 立体声静噪：无导频延迟 250 ms 强制单声道，不整机静音。 */
    if (s_squelch_mode == 2U) {
        bool pilot = is_wfm && q.stereo;
        if (is_wfm && pilot) {
            s_stereo_close_pending = false;
            if (s_stereo_force_mono) {
                s_stereo_force_mono = false;
                (void)output_mode_hw_apply();
            }
        } else if (is_wfm && !s_stereo_force_mono) {
            if (!s_stereo_close_pending) {
                s_stereo_close_pending = true;
                s_stereo_deadline_ms = now + SQUELCH_DEBOUNCE_MS;
            } else if (deadline_reached(now, s_stereo_deadline_ms)) {
                s_stereo_close_pending = false;
                s_stereo_force_mono = true;
                (void)output_mode_hw_apply();
            }
        } else if (!is_wfm && s_stereo_force_mono) {
            s_stereo_force_mono = false;
            (void)output_mode_hw_apply();
        }
    } else if (s_stereo_force_mono) {
        s_stereo_force_mono = false;
        s_stereo_close_pending = false;
        (void)output_mode_hw_apply();
    }

    /* H 自动静噪：FM USN/WAM/Offset 三因子与 AM USN/Offset 判据。 */
    if (s_auto_squelch) {
        bool good;
        if (is_wfm) {
            good = (q.noise < 300U) && (q.cochannel < 230U) &&
                   ((int16_t)q.offset > -100) && ((int16_t)q.offset < 100);
        } else if (tef_get_state()->demod == TEF_DEMOD_AM) {
            good = (q.noise < 300U) &&
                   ((int16_t)q.offset > -2) && ((int16_t)q.offset < 2);
        } else {
            good = true;
        }
        if (good) {
            s_auto_close_pending = false;
            mute_source_set(MUTE_SRC_AUTO, false);
        } else if ((s_mute_sources & MUTE_SRC_AUTO) == 0U) {
            if (!s_auto_close_pending) {
                s_auto_close_pending = true;
                s_auto_deadline_ms = now + (is_wfm ? AUTOSQUELCH_FM_MS : AUTOSQUELCH_AM_MS);
            } else if (deadline_reached(now, s_auto_deadline_ms)) {
                s_auto_close_pending = false;
                mute_source_set(MUTE_SRC_AUTO, true);
            }
        }
    } else {
        s_auto_close_pending = false;
    }

    char stereo_ch;
    if (!is_wfm) {
        stereo_ch = 'm';
    } else if (s_force_mono) {
        stereo_ch = q.stereo ? 'S' : 'M';
    } else {
        stereo_ch = q.stereo ? 's' : 'm';
    }

    usb_cdc_putc('S');
    usb_cdc_putc(stereo_ch);
    usb_cdc_put_decimal(dbf_x10, 1U);
    usb_cdc_putc(',');
    usb_cdc_put_i32(cci);
    usb_cdc_putc(',');
    usb_cdc_put_u32(aci);
    usb_cdc_putc(',');
    usb_cdc_put_u32(bw_khz);
    usb_cdc_putc('\n');
}

static void push_rds(void)
{
    tef_rds_t r;
    if (!tef_read_rds(&r)) {
        return;
    }
    /* Block A 不可纠正错误 (err_a==3)：整组丢弃，避免误发损坏 PI。 */
    if (r.err_a == 3U) {
        return;
    }
    usb_cdc_putc('P');
    usb_cdc_put_hex16(r.block_a);
    usb_cdc_putc('\n');

    usb_cdc_putc('R');
    usb_cdc_put_hex16(r.block_b);
    usb_cdc_put_hex16(r.block_c);
    usb_cdc_put_hex16(r.block_d);
    usb_cdc_put_hex8(r.err_all);
    usb_cdc_putc('\n');
}

void xdr_proto_loop(void)
{
    stm32_led_poll();
    bool is_empty = false;
    if (poll_line(&is_empty)) {
        handle_xdr_line(s_line, is_empty);
    }

    if (s_scan.active) {
        scan_process();
        return;
    }

    tef_poll();

    uint32_t now = millis();
    if ((uint32_t)(now - s_last_qual_ms) >= s_status_interval_ms) {
        s_last_qual_ms = now;
        push_quality();
    }
    if (tef_get_state()->demod == TEF_DEMOD_WFM &&
        (uint32_t)(now - s_last_rds_ms) >= 43UL) {
        s_last_rds_ms = now;
        push_rds();
    }
}
