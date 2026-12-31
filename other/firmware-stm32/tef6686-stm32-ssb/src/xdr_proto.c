/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  TEF6686 Headless STM32F072C8T6 Firmware (PE5PVB v3.0.0 SSB/IQ DSP)
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#include "xdr_proto.h"
#include "tef6686_dsp.h"
#include "stm32_usb_cdc.h"
#include "stm32_i2c.h"
#include "stm32_i2s.h"
#include "../Config.h"
#include <Arduino.h>
#include <string.h>

static char s_line[64];
static uint8_t s_line_pos = 0;
static bool s_running = false;
static bool s_force_mono = false;
static int16_t s_squelch_db = 0;
static uint8_t s_squelch_mode = 0;
static bool s_squelch_muted = false;
static uint32_t s_last_qual_ms = 0;
static uint32_t s_last_rds_ms = 0;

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
    *out = neg ? -(int32_t)u : (int32_t)u;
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
    usb_cdc_puts("@CAP,chip=V");
    usb_cdc_put_u32(TEF_CHIP_VERSION);
    usb_cdc_puts(",fw=3.0.0-stm32,demods=wfm,am,usb,lsb,cw,sam,nfm,air=");
    usb_cdc_putc(TEF_ENABLE_AIR ? '1' : '0');
    usb_cdc_puts(",am_filters=");
    usb_cdc_put_u32(TEF_ENABLE_AM_FILTERS ? TEF_AM_FILTER_COUNT : 4U);
#if TEF_ENABLE_IQ
#if TEF_CHIP_V205
    usb_cdc_puts(",iq=lowif12|offset|iq0,iq_stereo_draft=1");
#else
    usb_cdc_puts(",iq=lowif12,iq_stereo_draft=0");
#endif
#else
    usb_cdc_puts(",iq=none");
#endif
    usb_cdc_puts(",audio=uac2_48k\n");
}

static void handle_ext_info(void)
{
    const tef_state_t *st = tef_get_state();
    usb_cdc_puts("@INFO,chip=V");
    usb_cdc_put_u32(st->chip_version);
    usb_cdc_puts(",mode=");
    usb_cdc_puts(tef_demod_name(st->demod));
    usb_cdc_puts(",freq=");
    usb_cdc_put_u32(st->freq_hz);
    usb_cdc_puts(",bw=");
    usb_cdc_put_u32(st->bw_hz);
    usb_cdc_puts(",patch=");
    usb_cdc_put_u32((uint32_t)st->patch_variant);
    usb_cdc_puts(",ssb_agc=");
    usb_cdc_puts(st->ssb_agc_fast ? "fast" : "slow");
    usb_cdc_puts(",iq=");
    usb_cdc_puts(tef_iq_mode_name(st->iq_mode));
    usb_cdc_puts(",stage=");
    usb_cdc_put_u32(st->init_stage);
    usb_cdc_puts(",i2c_err=");
    usb_cdc_puts(stm32_i2c_err_name(stm32_i2c_last_err()));
    usb_cdc_putc('\n');
}

static void handle_ext_diag(void)
{
    const tef_state_t *st = tef_get_state();
    /* Snapshot error/ISR from previous radio op before probing the bus. */
    const stm32_i2c_err_t prev_err = stm32_i2c_last_err();
    const uint32_t prev_isr = stm32_i2c_last_isr();

    usb_cdc_puts("@DIAG,i2c_clk=");
    usb_cdc_put_u32(stm32_i2c_clock_hz());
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
        if (stm32_i2c_probe(a)) {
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
    usb_cdc_put_u32(st->chip_version);
    usb_cdc_puts(",exp=V");
    usb_cdc_put_u32(TEF_CHIP_VERSION);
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

#if TEF_ENABLE_IQ
static void handle_ext_iq(char **tok, uint8_t n)
{
    if (n < 2U) {
        ext_err("arg");
        return;
    }
    if (str_ieq(tok[1], "off")) {
        if (!tef_iq_exit()) {
            ext_err("hw");
            return;
        }
        usb_cdc_puts("@IQ,off,fmt=off,fs=48000,center=0,bw=0,draft=0\n");
        return;
    }

    tef_iq_mode_t mode;
    int32_t offset = 0;
    uint32_t bw_khz = 12U;

    if (str_ieq(tok[1], "lowif12") || str_ieq(tok[1], "if12")) {
        mode = TEF_IQ_LOWIF12;
        offset = 12000L;
        if (n >= 3U && (!parse_u32(tok[2], &bw_khz) || (bw_khz != 12U && bw_khz != 17U))) {
            ext_err("range");
            return;
        }
    } else if (str_ieq(tok[1], "iq0") || str_ieq(tok[1], "zero_if")) {
        mode = TEF_IQ_ZERO_IF;
        offset = 0L;
        if (n >= 3U && (!parse_u32(tok[2], &bw_khz) || (bw_khz != 12U && bw_khz != 17U))) {
            ext_err("range");
            return;
        }
    } else if (str_ieq(tok[1], "offset") || str_ieq(tok[1], "stereo_offset")) {
        uint32_t off_u = 8000UL;
        if (n >= 3U && !parse_u32(tok[2], &off_u)) {
            ext_err("range");
            return;
        }
        if (n >= 4U && (!parse_u32(tok[3], &bw_khz) || (bw_khz != 12U && bw_khz != 17U))) {
            ext_err("range");
            return;
        }
        mode = TEF_IQ_STEREO_OFFSET;
        offset = (int32_t)off_u;
    } else {
        ext_err("arg");
        return;
    }

    if (!tef_iq_enter(mode, offset, (uint8_t)bw_khz)) {
        ext_err("state");
        return;
    }
    const tef_state_t *st = tef_get_state();
    usb_cdc_puts("@IQ,");
    usb_cdc_puts(tef_iq_mode_name(st->iq_mode));
    usb_cdc_puts(",fmt=");
    usb_cdc_puts((st->iq_mode == TEF_IQ_LOWIF12) ? "real_if" : "complex_iq");
    usb_cdc_puts(",fs=48000,center=");
    usb_cdc_put_i32(st->iq_offset_hz);
    usb_cdc_puts(",bw=");
    usb_cdc_put_u32((uint32_t)st->iq_bw_khz * 1000UL);
    usb_cdc_puts(",draft=");
    usb_cdc_putc(st->iq_draft ? '1' : '0');
    usb_cdc_putc('\n');
}
#endif

static void handle_ext_line(char *line)
{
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
        handle_ext_diag();
        return;
    }
#if TEF_ENABLE_IQ
    if (str_ieq(tok[0], "@IQ")) {
        handle_ext_iq(tok, n);
        return;
    }
    if (str_ieq(tok[0], "@SIG") && n >= 2U) {
        if (str_ieq(tok[1], "off") || str_ieq(tok[1], "if12") || str_ieq(tok[1], "lowif12")) {
            handle_ext_iq(tok, n);
            return;
        }
        if (str_ieq(tok[1], "iq") && n >= 3U) {
            handle_ext_iq(tok + 1, (uint8_t)(n - 1U));
            return;
        }
        ext_err("arg");
        return;
    }
#endif
    if (str_ieq(tok[0], "@MODE") && n >= 2U) {
        tef_demod_t d;
        if (!parse_demod_atom(tok[1], &d)) {
            ext_err("mode");
            return;
        }
        if (tef_get_state()->iq_active) {
            (void)tef_iq_exit();
        }
        if (!tef_set_demod(d)) {
            ext_err("hw");
            return;
        }
        usb_cdc_puts("@MODE,");
        usb_cdc_puts(tef_demod_name(d));
        usb_cdc_putc('\n');
        return;
    }
    if (str_ieq(tok[0], "@TUNE") && n >= 2U) {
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
    if (str_ieq(tok[0], "@BW") && n >= 2U) {
        uint32_t hz = 0;
        if (!parse_u32(tok[1], &hz) || !tef_set_bandwidth_hz(hz)) {
            ext_err("range");
            return;
        }
        usb_cdc_puts("@BW,");
        usb_cdc_put_u32(tef_get_state()->bw_hz);
        usb_cdc_putc('\n');
        return;
    }
    if (str_ieq(tok[0], "@FILTER") && n >= 2U) {
        const char *arg = tok[1];
        if ((arg[0] == 'a' || arg[0] == 'A') && (arg[1] == 'm' || arg[1] == 'M') && arg[2] == ':') {
            arg += 3;
        } else if (n >= 3U && str_ieq(tok[1], "am")) {
            arg = tok[2];
        }
        uint32_t choice = 0;
        if (!parse_u32(arg, &choice) || !tef_set_am_filter((uint8_t)choice)) {
            ext_err("range");
            return;
        }
        usb_cdc_puts("@FILTER,am:");
        usb_cdc_put_u32(choice);
        usb_cdc_putc('\n');
        return;
    }
    if (str_ieq(tok[0], "@SSB_AGC") && n >= 2U) {
        bool fast = str_ieq(tok[1], "fast");
        if (!fast && !str_ieq(tok[1], "slow")) {
            ext_err("arg");
            return;
        }
        (void)tef_set_ssb_agc_fast(fast);
        usb_cdc_puts("@SSB_AGC,");
        usb_cdc_puts(fast ? "fast\n" : "slow\n");
        return;
    }
    if (str_ieq(tok[0], "@SAM_SIDE") && n >= 2U) {
        uint8_t side = str_ieq(tok[1], "both") ? 0U
                     : str_ieq(tok[1], "usb")  ? 1U
                     : str_ieq(tok[1], "lsb")  ? 2U : 9U;
        if (side > 2U || !tef_set_sam_side(side)) {
            ext_err("arg");
            return;
        }
        usb_cdc_puts("@SAM_SIDE,");
        usb_cdc_puts(side == 0U ? "both\n" : side == 1U ? "usb\n" : "lsb\n");
        return;
    }
    if (str_ieq(tok[0], "@CW_NARROW") && n >= 2U) {
        bool on = (tok[1][0] == '1');
        (void)tef_set_cw_narrow(on);
        usb_cdc_puts("@CW_NARROW,");
        usb_cdc_putc(on ? '1' : '0');
        usb_cdc_putc('\n');
        return;
    }

    ext_err("unknown");
}

static void handle_xdr_line(char *line)
{
    if (line[0] == '\0') {
        return;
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
            usb_cdc_puts("\nOK\n");
            break;

        case 'X':
            s_running = false;
            break;

        case 'M':
            if (parse_u32(arg, &u) && u <= 1U) {
                tef_demod_t target = (u == 0U) ? TEF_DEMOD_WFM : TEF_DEMOD_AM;
                if (tef_set_demod(target)) {
                    usb_cdc_putc('M');
                    usb_cdc_put_u32(u);
                    usb_cdc_putc('\n');
                }
            }
            break;

        case 'T':
            if (parse_u32(arg, &u)) {
                tef_demod_t d = tef_get_state()->demod;
                if (u >= 64000UL && u <= 108000UL) {
                    d = TEF_DEMOD_WFM;
                } else if (u >= 144UL && u <= 27000UL && d == TEF_DEMOD_WFM) {
                    d = TEF_DEMOD_AM;
                }
#if TEF_ENABLE_AIR
                else if (u > 108000UL && u <= 138000UL && d == TEF_DEMOD_WFM) {
                    d = TEF_DEMOD_AM;
                }
#endif
                if (tef_tune_hz(u * 1000UL, d)) {
                    tef_reset_rds();
                    usb_cdc_putc('T');
                    usb_cdc_put_u32(tef_get_state()->freq_hz / 1000UL);
                    usb_cdc_putc('\n');
                }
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

        case 'V':
            if (parse_u32(arg, &u) && tef_set_attenuation((uint8_t)u)) {
                usb_cdc_putc('V');
                usb_cdc_put_u32(u);
                usb_cdc_putc('\n');
            }
            break;

        case 'W':
            if (parse_u32(arg, &u) && tef_set_bandwidth_hz(u)) {
                usb_cdc_putc('W');
                usb_cdc_put_u32(tef_get_state()->bw_hz);
                usb_cdc_putc('\n');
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
            if (parse_i32(arg, &v)) {
                s_squelch_db = (int16_t)v;
                s_squelch_mode = (v == 0) ? 0U : (v < 0 ? 2U : 1U);
                if (s_squelch_mode == 0U && s_squelch_muted) {
                    s_squelch_muted = false;
                    (void)tef_set_mute(false);
                }
                usb_cdc_putc('Q');
                usb_cdc_put_i32(v);
                usb_cdc_putc('\n');
            }
            break;

        case 'B':
            if (parse_u32(arg, &u) && u <= 2U && tef_set_output_mode((uint8_t)u)) {
                s_force_mono = (u == 1U);
                usb_cdc_putc('B');
                usb_cdc_put_u32(u);
                usb_cdc_putc('\n');
            }
            break;

        case 'G':
#if TEF_ENABLE_DIAG
            if (arg[0] == '?') {
                if (arg[1] == 'i') {
                    stm32_i2s_print_diag();
                } else if (arg[1] == 's') {
                    usb_cdc_puts("DSCAN");
                    for (uint8_t a = 3U; a < 0x78U; a++) {
                        if (stm32_i2c_probe(a)) {
                            usb_cdc_putc(',');
                            usb_cdc_put_hex8(a);
                        }
                    }
                    usb_cdc_putc('\n');
                } else {
                    handle_ext_info();
                }
                break;
            }
#endif
            if (arg[0] && arg[1]) {
                (void)tef_set_ims_eq(arg[0] == '1', arg[1] == '1');
                usb_cdc_putc('G');
                usb_cdc_puts(arg);
                usb_cdc_putc('\n');
            }
            break;

        default:
            break;
    }
}

static bool poll_line(void)
{
    while (usb_cdc_rx_available()) {
        char c = (char)usb_cdc_rx_read();
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            s_line[s_line_pos] = '\0';
            s_line_pos = 0;
            return true;
        }
        if (s_line_pos < (sizeof(s_line) - 1U)) {
            s_line[s_line_pos++] = c;
        }
    }
    return false;
}

void xdr_proto_init(void)
{
    s_line_pos = 0;
    s_running = false;
    s_force_mono = false;
    s_squelch_mode = 0;
    s_squelch_muted = false;
}

void xdr_proto_await_startup(void)
{
    for (;;) {
        if (!poll_line()) {
            continue;
        }
        if (s_line[0] == 'x' && s_line[1] == '\0') {
            s_running = true;
            return;
        }
        if (s_line[0] == '@') {
            handle_ext_line(s_line);
        } else if (s_line[0] == 'G' && s_line[1] == '?') {
            handle_xdr_line(s_line);
        }
    }
}

bool xdr_proto_is_running(void)
{
    return s_running;
}

void xdr_proto_hello(void)
{
    usb_cdc_rx_flush();
    usb_cdc_puts("\nOK\n");
}

static void push_quality(void)
{
    tef_quality_t q;
    if (!tef_read_quality(&q)) {
        return;
    }

    int16_t dbf_x100 = (int16_t)(q.level * 10 + 1125);
    int16_t cci = -1;
    if (q.cochannel >= 32U) {
        int32_t clamped = (q.cochannel > 360U) ? 360L : (int32_t)q.cochannel;
        cci = (int16_t)(((clamped - 32L) * 100L) / 328L);
    } else {
        cci = 0;
    }

    if (s_squelch_mode == 1U) {
        bool want_mute = (dbf_x100 / 100) < s_squelch_db;
        if (want_mute != s_squelch_muted) {
            s_squelch_muted = want_mute;
            (void)tef_set_mute(want_mute);
        }
    }

    usb_cdc_putc('S');
    if (s_force_mono) {
        usb_cdc_putc(q.stereo ? 'S' : 'M');
    } else {
        usb_cdc_putc(q.stereo ? 's' : 'm');
    }
    usb_cdc_put_decimal(dbf_x100, 2U);
    usb_cdc_putc(',');
    usb_cdc_put_i32(cci);
    usb_cdc_puts(",-1,-1\n");
}

static void push_rds(void)
{
    tef_rds_t r;
    if (!tef_read_rds(&r)) {
        return;
    }
    usb_cdc_putc('P');
    usb_cdc_put_hex16(r.block_a);
    for (uint8_t i = 0; i < r.err_a; i++) {
        usb_cdc_putc('?');
    }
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
    if (poll_line()) {
        handle_xdr_line(s_line);
    }

    tef_poll();

    uint32_t now = millis();
    if ((uint32_t)(now - s_last_qual_ms) >= 66UL) {
        s_last_qual_ms = now;
        push_quality();
    }
    if (tef_get_state()->demod == TEF_DEMOD_WFM &&
        (uint32_t)(now - s_last_rds_ms) >= 43UL) {
        s_last_rds_ms = now;
        push_rds();
    }
}
