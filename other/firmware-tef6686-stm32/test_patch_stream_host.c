/* SPDX-License-Identifier: GPL-3.0-or-later
 * STM32F072C8T6 + TEF6686 adaptation and host test by wwek.
 *
 * Host regression test covering:
 *   1. Streaming patch sender parity (24 B slow vs 48 B fast) across V205 + V102
 *   2. AUTO dual-chip identification & same-family fallback selection
 *   3. V102/V205 automatic IQ routing + V205 stereo->lowif12 safe fallback
 *   4. Real xdr_proto.c @CAP, @INFO, @DIAG, and @MODE,iq protocol assertions
 *   5. TEF_RF_SPLIT_HZ == 2300000L regression guard
 *
 * Build & run (AUTO dual-chip default, plus single-chip V205 and V102):
 *   cc -Wall -Wextra -Werror -O2 -DTEF_HOST_TEST=1 -DTEF_PATCH_AUTO=1 \
 *      -Iother/firmware-tef6686-stm32/tef6686-stm32-ssb \
 *      -Iother/firmware-tef6686-stm32/tef6686-stm32-ssb/src \
 *      -Icomponents/tef6686 \
 *      other/firmware-tef6686-stm32/test_patch_stream_host.c \
 *      other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_patch_data.c \
 *      other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_patch_stream.c \
 *      other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/xdr_proto.c \
 *      -o /tmp/test_stm32_patch_auto && /tmp/test_stm32_patch_auto
 */

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "Config.h"
#include "tef6686_dsp.h"
#include "tef6686_patch_data.h"
#include "tef6686_patch_stream.h"
#include "stm32_i2c.h"
#include "stm32_i2s.h"
#include "stm32_usb_cdc.h"
#include "xdr_proto.h"

/* =========================================================================
 * Part 1: Streaming patch capture harness
 * ========================================================================= */
typedef struct {
    uint8_t patch_img[6144];
    uint16_t patch_len;
    uint8_t lut_img[128];
    uint16_t lut_len;
    uint8_t phase; /* 0=init, 1=reset, 2=ctrl0, 3=patch(0x74), 4=ctrl0, 5=lut(0x75), 6=done */
    uint16_t max_chunk_tx;
    uint16_t patch_chunks;
    uint16_t lut_chunks;
} capture_t;

static capture_t g_cap;

static void cap_reset(void)
{
    memset(&g_cap, 0, sizeof(g_cap));
}

static bool cap_write(const uint8_t *data, uint16_t len)
{
    assert(data != NULL && len > 0);
    if (len > g_cap.max_chunk_tx) {
        g_cap.max_chunk_tx = len;
    }

    if (g_cap.phase == 0) {
        static const uint8_t reset_cmd[5] = {0x1E, 0x5A, 0x01, 0x5A, 0x5A};
        assert(len == 5 && memcmp(data, reset_cmd, 5) == 0);
        g_cap.phase = 1;
        return true;
    }
    if (g_cap.phase == 1) {
        static const uint8_t ctrl0[3] = {0x1C, 0x00, 0x00};
        assert(len == 3 && memcmp(data, ctrl0, 3) == 0);
        g_cap.phase = 2;
        return true;
    }
    if (g_cap.phase == 2) {
        static const uint8_t ctrl74[3] = {0x1C, 0x00, 0x74};
        assert(len == 3 && memcmp(data, ctrl74, 3) == 0);
        g_cap.phase = 3;
        return true;
    }
    if (g_cap.phase == 3) {
        if (len == 3 && data[0] == 0x1C && data[1] == 0x00 && data[2] == 0x00) {
            g_cap.phase = 4;
            return true;
        }
        assert(data[0] == 0x1B);
        uint16_t pay = (uint16_t)(len - 1U);
        assert(pay > 0 && (pay % 6U) == 0U);
        assert(g_cap.patch_len + pay <= sizeof(g_cap.patch_img));
        memcpy(g_cap.patch_img + g_cap.patch_len, data + 1, pay);
        g_cap.patch_len = (uint16_t)(g_cap.patch_len + pay);
        g_cap.patch_chunks++;
        return true;
    }
    if (g_cap.phase == 4) {
        static const uint8_t ctrl75[3] = {0x1C, 0x00, 0x75};
        assert(len == 3 && memcmp(data, ctrl75, 3) == 0);
        g_cap.phase = 5;
        return true;
    }
    if (g_cap.phase == 5) {
        if (len == 3 && data[0] == 0x1C && data[1] == 0x00 && data[2] == 0x00) {
            g_cap.phase = 6;
            return true;
        }
        assert(data[0] == 0x1B);
        uint16_t pay = (uint16_t)(len - 1U);
        assert(pay > 0 && (pay % 2U) == 0U);
        assert(g_cap.lut_len + pay <= sizeof(g_cap.lut_img));
        memcpy(g_cap.lut_img + g_cap.lut_len, data + 1, pay);
        g_cap.lut_len = (uint16_t)(g_cap.lut_len + pay);
        g_cap.lut_chunks++;
        return true;
    }
    assert(0 && "Unexpected trailing write after final 0x1C 0x00 0x00");
    return false;
}

static void cap_delay(uint32_t ms)
{
    (void)ms;
}

static void check_variant(uint16_t chip, const char *label,
                          tef_patch_variant_t var, tef_iq_mode_t iq)
{
    uint8_t slow_patch[6144], slow_lut[128];
    uint16_t slow_plen, slow_llen;
    uint16_t expected_items = tef_patch_stream_total_items(chip);
    assert(expected_items == ((chip == 205U) ? 1024U : 1023U));

    cap_reset();
    assert(tef_patch_stream_send_chip(chip, var, iq, false, cap_write, cap_delay));
    assert(g_cap.phase == 6);
    assert(g_cap.patch_len == expected_items * 6U);
    assert(g_cap.lut_len == TEF_PATCH_LUT_TOTAL_ITEMS * 2U);
    assert(g_cap.max_chunk_tx == 25U); /* 1 B 0x1B + 24 B payload */
    memcpy(slow_patch, g_cap.patch_img, g_cap.patch_len);
    memcpy(slow_lut, g_cap.lut_img, g_cap.lut_len);
    slow_plen = g_cap.patch_len;
    slow_llen = g_cap.lut_len;

    cap_reset();
    assert(tef_patch_stream_send_chip(chip, var, iq, true, cap_write, cap_delay));
    assert(g_cap.phase == 6);
    assert(g_cap.patch_len == slow_plen);
    assert(g_cap.lut_len == slow_llen);
    assert(g_cap.max_chunk_tx == 49U); /* 1 B 0x1B + 48 B payload */
    assert(memcmp(g_cap.patch_img, slow_patch, slow_plen) == 0);
    assert(memcmp(g_cap.lut_img, slow_lut, slow_llen) == 0);

    printf("[PASS] V%u %-16s patch=%uB (%u fast chunks) lut=%uB max_tx=%uB\n",
           chip, label, g_cap.patch_len, g_cap.patch_chunks,
           g_cap.lut_len, g_cap.max_chunk_tx);
}

/* =========================================================================
 * Part 2: Minimal host stubs to drive the real xdr_proto.c state machine
 * ========================================================================= */
static tef_state_t g_mock_st;
static bool g_fail_stereo_iq = false;
static char g_rx_buf[256];
static size_t g_rx_len = 0;
static size_t g_rx_pos = 0;
static char g_tx_buf[1024];
static size_t g_tx_len = 0;
static uint32_t g_now_ms = 1000;

uint32_t millis(void)
{
    return g_now_ms;
}

static void cdc_reset(void)
{
    g_rx_len = 0;
    g_rx_pos = 0;
    g_tx_len = 0;
    g_tx_buf[0] = '\0';
}

static void cdc_feed_and_run(const char *cmd)
{
    cdc_reset();
    g_rx_len = strlen(cmd);
    assert(g_rx_len < sizeof(g_rx_buf));
    memcpy(g_rx_buf, cmd, g_rx_len);
    xdr_proto_loop();
}

uint8_t usb_cdc_rx_available(void)
{
    return (uint8_t)(g_rx_len - g_rx_pos);
}

uint8_t usb_cdc_rx_read(void)
{
    if (g_rx_pos >= g_rx_len) {
        return 0U;
    }
    return (uint8_t)g_rx_buf[g_rx_pos++];
}

void usb_cdc_rx_flush(void)
{
    g_rx_pos = g_rx_len;
}

void usb_cdc_putc(char c)
{
    assert(g_tx_len + 1U < sizeof(g_tx_buf));
    g_tx_buf[g_tx_len++] = c;
    g_tx_buf[g_tx_len] = '\0';
}

void usb_cdc_puts(const char *s)
{
    while (*s) {
        usb_cdc_putc(*s++);
    }
}

void usb_cdc_put_u32(uint32_t v)
{
    char tmp[16];
    snprintf(tmp, sizeof(tmp), "%lu", (unsigned long)v);
    usb_cdc_puts(tmp);
}

void usb_cdc_put_i32(int32_t v)
{
    char tmp[16];
    snprintf(tmp, sizeof(tmp), "%ld", (long)v);
    usb_cdc_puts(tmp);
}

void usb_cdc_put_decimal(int16_t scaled, uint8_t decimals)
{
    (void)decimals;
    usb_cdc_put_i32((int32_t)scaled);
}

void usb_cdc_put_hex8(uint8_t v)
{
    char tmp[8];
    snprintf(tmp, sizeof(tmp), "%02X", (unsigned)v);
    usb_cdc_puts(tmp);
}

void usb_cdc_put_hex16(uint16_t v)
{
    char tmp[8];
    snprintf(tmp, sizeof(tmp), "%04X", (unsigned)v);
    usb_cdc_puts(tmp);
}

/* Stubbed hardware telemetry for @DIAG */
uint32_t stm32_i2c_clock_hz(void) { return 100000UL; }
stm32_i2c_err_t stm32_i2c_last_err(void) { return STM32_I2C_OK; }
uint32_t stm32_i2c_last_isr(void) { return 0U; }
const char *stm32_i2c_err_name(stm32_i2c_err_t err) { (void)err; return "ok"; }
uint8_t stm32_i2c_read_scl(void) { return 1U; }
uint8_t stm32_i2c_read_sda(void) { return 1U; }
bool stm32_i2c_scan_probe(uint8_t addr7) { return addr7 == 0x64U; }
void stm32_i2s_get_diag(stm32_i2s_diag_t *out) { memset(out, 0, sizeof(*out)); out->started = true; }
void stm32_i2s_print_diag(void) {}

/* Stubbed TEF6686 driver hooks exercising real tef_iq_plan_auto & patch rules */
const tef_state_t *tef_get_state(void) { return &g_mock_st; }
void tef_poll(void) {}
void tef_reset_rds(void) {}
bool tef_is_muted(void) { return false; }
bool tef_set_mute(bool muted) { (void)muted; return true; }
bool tef_set_bandwidth_hz(uint32_t bw_hz) { g_mock_st.bw_hz = bw_hz; return true; }
bool tef_set_am_filter(uint8_t c) { g_mock_st.am_filter_choice = c; return c >= 1U && c <= 14U; }
bool tef_set_deemphasis(uint8_t m) { (void)m; return true; }
bool tef_set_agc(uint8_t l) { (void)l; return true; }
bool tef_set_attenuation(uint8_t db) { (void)db; return true; }
bool tef_set_volume(uint8_t pct) { (void)pct; return true; }
bool tef_set_output_mode(uint8_t m) { (void)m; return true; }
bool tef_set_ims_eq(bool e, bool i) { (void)e; (void)i; return true; }
bool tef_set_ssb_agc_fast(bool f) { g_mock_st.ssb_agc_fast = f; return true; }
bool tef_set_sam_side(uint8_t s) { g_mock_st.sam_side = s; return s <= 2U; }
bool tef_set_cw_narrow(bool on) { g_mock_st.cw_narrow = on; return true; }
bool tef_read_quality(tef_quality_t *out) { (void)out; return false; }
bool tef_read_rds(tef_rds_t *out) { (void)out; return false; }

bool tef_tune_hz(uint32_t freq_hz, tef_demod_t demod)
{
    g_mock_st.freq_hz = freq_hz;
    g_mock_st.demod = demod;
    return true;
}

bool tef_tune_scan_khz(uint32_t freq_khz, tef_demod_t demod)
{
    return tef_tune_hz(freq_khz * 1000UL, demod);
}

bool tef_set_demod(tef_demod_t demod)
{
    g_mock_st.demod = demod;
    return true;
}

const char *tef_demod_name(tef_demod_t demod)
{
    static const char *const names[] = {"wfm", "am", "usb", "lsb", "cw", "sam", "nfm"};
    return ((unsigned)demod <= (unsigned)TEF_DEMOD_NFM) ? names[(unsigned)demod] : "unknown";
}

const char *tef_iq_mode_name(tef_iq_mode_t mode)
{
    static const char *const names[] = {"off", "lowif12", "offset", "iq0"};
    return ((unsigned)mode <= (unsigned)TEF_IQ_ZERO_IF) ? names[(unsigned)mode] : "off";
}

bool tef_iq_enter(tef_iq_mode_t mode, int32_t offset_hz, uint8_t bw_khz)
{
    if (!g_mock_st.initialized) return false;
    if (mode != TEF_IQ_LOWIF12 && !tef_patch_stream_has_stereo_iq(g_mock_st.chip_version)) {
        return false;
    }
    if (mode != TEF_IQ_LOWIF12 && g_fail_stereo_iq) {
        return false;
    }
    /* Prove real streaming patch layer succeeds for this chip + IQ mode. */
    cap_reset();
    if (!tef_patch_stream_send_chip(g_mock_st.chip_version, TEF_PATCH_IQ, mode,
                                    true, cap_write, cap_delay)) {
        return false;
    }
    g_mock_st.iq_active = true;
    g_mock_st.iq_mode = mode;
    g_mock_st.iq_offset_hz = offset_hz;
    g_mock_st.iq_bw_khz = (bw_khz == 17U) ? 17U : 12U;
    g_mock_st.iq_draft = (mode != TEF_IQ_LOWIF12);
    g_mock_st.patch_variant = TEF_PATCH_IQ;
    return true;
}

bool tef_iq_enter_auto(uint8_t req_bw_khz)
{
    tef_iq_plan_t plan;
    if (!tef_iq_plan_auto(g_mock_st.chip_version, req_bw_khz, true, &plan)) {
        return false;
    }
    if (tef_iq_enter(plan.mode, plan.offset_hz, plan.bw_khz)) {
        return true;
    }
    if (plan.mode != TEF_IQ_LOWIF12 &&
        tef_iq_plan_auto(g_mock_st.chip_version, req_bw_khz, false, &plan)) {
        return tef_iq_enter(plan.mode, plan.offset_hz, plan.bw_khz);
    }
    return false;
}

bool tef_iq_exit(void)
{
    g_mock_st.iq_active = false;
    g_mock_st.iq_mode = TEF_IQ_OFF;
    g_mock_st.iq_offset_hz = 0;
    g_mock_st.iq_bw_khz = 0;
    g_mock_st.iq_draft = false;
    g_mock_st.patch_variant = TEF_PATCH_NORMAL;
    return true;
}

static void init_mock_chip(uint16_t det_ver)
{
    memset(&g_mock_st, 0, sizeof(g_mock_st));
    g_fail_stereo_iq = false;
    g_mock_st.detected_chip_version = det_ver;
    g_mock_st.chip_version = tef_patch_resolve_chip(det_ver, &g_mock_st.chip_fallback);
    g_mock_st.initialized = (g_mock_st.chip_version != 0U);
    g_mock_st.init_stage = 7U;
    g_mock_st.demod = TEF_DEMOD_AM;
    g_mock_st.freq_hz = 7050000UL;
    g_mock_st.bw_hz = 4000UL;
    xdr_proto_init();
}

static void test_chip_resolution(void)
{
    bool fb = false;

#if TEF_CHIP_V205
    assert(tef_patch_stream_has_chip(205U));
    assert(tef_patch_resolve_chip(205U, &fb) == 205U && !fb);
    assert(tef_patch_resolve_chip(204U, &fb) == 205U && fb);
#else
    assert(!tef_patch_stream_has_chip(205U));
    assert(tef_patch_resolve_chip(205U, &fb) == 0U);
#endif

#if TEF_CHIP_V102
    assert(tef_patch_stream_has_chip(102U));
    assert(tef_patch_resolve_chip(102U, &fb) == 102U && !fb);
    assert(tef_patch_resolve_chip(101U, &fb) == 102U && fb);
#else
    assert(!tef_patch_stream_has_chip(102U));
    assert(tef_patch_resolve_chip(102U, &fb) == 0U);
#endif

    assert(tef_patch_resolve_chip(0U, &fb) == 0U);
    assert(tef_patch_resolve_chip(999U, &fb) == 0U);
    printf("[PASS] Chip AUTO detection & same-family fallback selection\n");
}

static void test_protocol_and_auto_iq(void)
{
#if TEF_PATCH_AUTO
    /* Before boot detection, @CAP reports chip=AUTO,patch=auto and @DIAG reports exp=AUTO */
    memset(&g_mock_st, 0, sizeof(g_mock_st));
    xdr_proto_init();
    cdc_feed_and_run("@CAP\n");
    assert(strstr(g_tx_buf, "@CAP,chip=AUTO,fw=3.0.0-stm32,patch=auto,") != NULL);
    assert(strstr(g_tx_buf, ",iq_fmt=auto,iq_max_bw=40000,") != NULL);
    cdc_feed_and_run("@DIAG\n");
    assert(strstr(g_tx_buf, ",det=V0,exp=AUTO,") != NULL);
    printf("[PASS] AUTO pre-boot @CAP/@DIAG: exp=AUTO\n");
#endif

#if TEF_CHIP_V102
    init_mock_chip(102U);
    cdc_feed_and_run("@CAP\n");
    assert(strstr(g_tx_buf, "@CAP,chip=V102,fw=3.0.0-stm32,") != NULL);
    assert(strstr(g_tx_buf, ",iq=lowif12,iq_fmt=real_if,iq_max_bw=17000,iq_bw=12|17,iq_draft=0,") != NULL);

    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, "@INFO,chip=V102,fw=3.0.0-stm32,") != NULL);
    assert(strstr(g_tx_buf, ",patch=0,") != NULL);
    assert(strstr(g_tx_buf, ",iq=off,iq_fmt=real_if,iq_max_bw=17000,iq_bw=0,iq_draft=0,") != NULL);

    cdc_feed_and_run("@DIAG\n");
    assert(strstr(g_tx_buf, ",det=V102,") != NULL);
#if TEF_PATCH_AUTO
    assert(strstr(g_tx_buf, ",exp=AUTO,") != NULL);
#else
    assert(strstr(g_tx_buf, ",exp=V102,") != NULL);
#endif

    /* V102 @MODE,iq / auto / default -> real_if lowif12 12 kHz, draft=0 */
    cdc_feed_and_run("@MODE,iq\n");
    assert(strstr(g_tx_buf, "@MODE,iq,12,mode=lowif12,fmt=real_if,fs=48000,center=12000,bw=12000,draft=0\n") != NULL);
    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, ",patch=16,") != NULL);
    assert(strstr(g_tx_buf, ",iq=lowif12,iq_fmt=real_if,iq_max_bw=17000,iq_bw=12000,iq_draft=0,") != NULL);

    cdc_feed_and_run("@MODE,iq,auto\n");
    assert(strstr(g_tx_buf, "@MODE,iq,12,mode=lowif12,fmt=real_if,") != NULL);
    cdc_feed_and_run("@MODE,iq,default\n");
    assert(strstr(g_tx_buf, "@MODE,iq,12,mode=lowif12,fmt=real_if,") != NULL);
    cdc_feed_and_run("@MODE,iq,17\n");
    assert(strstr(g_tx_buf, "@MODE,iq,17,mode=lowif12,fmt=real_if,fs=48000,center=12000,bw=17000,draft=0\n") != NULL);
    cdc_feed_and_run("@MODE,iq,offset\n");
    assert(strcmp(g_tx_buf, "@ERR,unsupported\n") == 0);
    cdc_feed_and_run("@MODE,iq,off\n");
    assert(strcmp(g_tx_buf, "@MODE,am\n") == 0);
    printf("[PASS] V102 @CAP/@INFO/@DIAG and auto-IQ (real_if 12/17 kHz)\n");
#endif

#if TEF_CHIP_V205
    init_mock_chip(205U);
    cdc_feed_and_run("@CAP\n");
    assert(strstr(g_tx_buf, "@CAP,chip=V205,fw=3.0.0-stm32,") != NULL);
    assert(strstr(g_tx_buf, ",iq=lowif12|offset|iq0,iq_fmt=iq_stereo,iq_max_bw=40000,iq_bw=12|17,iq_draft=1,") != NULL);

    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, "@INFO,chip=V205,fw=3.0.0-stm32,") != NULL);
    assert(strstr(g_tx_buf, ",patch=0,") != NULL);
    assert(strstr(g_tx_buf, ",iq=off,iq_fmt=iq_stereo,iq_max_bw=40000,iq_bw=0,iq_draft=1,") != NULL);

    cdc_feed_and_run("@DIAG\n");
    assert(strstr(g_tx_buf, ",det=V205,") != NULL);
#if TEF_PATCH_AUTO
    assert(strstr(g_tx_buf, ",exp=AUTO,") != NULL);
#else
    assert(strstr(g_tx_buf, ",exp=V205,") != NULL);
#endif

    /* V205 @MODE,iq / auto / default -> stereo quadrature IQ (draft=1, 17 kHz default) */
    cdc_feed_and_run("@MODE,iq\n");
    assert(strstr(g_tx_buf, "@MODE,iq,17,mode=offset,fmt=iq_stereo,fs=48000,center=8000,bw=17000,draft=1\n") != NULL);
    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, ",patch=16,") != NULL);
    assert(strstr(g_tx_buf, ",iq=offset,iq_fmt=iq_stereo,iq_max_bw=40000,iq_bw=17000,iq_draft=1,") != NULL);

    cdc_feed_and_run("@MODE,iq,auto,12\n");
    assert(strstr(g_tx_buf, "@MODE,iq,12,mode=offset,fmt=iq_stereo,fs=48000,center=8000,bw=12000,draft=1\n") != NULL);
    cdc_feed_and_run("@MODE,iq,default\n");
    assert(strstr(g_tx_buf, "@MODE,iq,17,mode=offset,fmt=iq_stereo,fs=48000,center=8000,bw=17000,draft=1\n") != NULL);

    /* Explicit lowif12 stays real_if, draft=0 even on V205 */
    cdc_feed_and_run("@MODE,iq,lowif12,12\n");
    assert(strstr(g_tx_buf, "@MODE,iq,12,mode=lowif12,fmt=real_if,fs=48000,center=12000,bw=12000,draft=0\n") != NULL);
    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, ",iq=lowif12,iq_fmt=real_if,iq_max_bw=40000,iq_bw=12000,iq_draft=0,") != NULL);

    /* V205 stereo overlay failure -> safe automatic fallback to lowif12 (draft=0) */
    g_fail_stereo_iq = true;
    cdc_feed_and_run("@MODE,iq,auto\n");
    assert(strstr(g_tx_buf, "@MODE,iq,12,mode=lowif12,fmt=real_if,fs=48000,center=12000,bw=12000,draft=0\n") != NULL);
    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, ",iq=lowif12,iq_fmt=real_if,iq_max_bw=40000,iq_bw=12000,iq_draft=0,") != NULL);
    g_fail_stereo_iq = false;

    cdc_feed_and_run("@MODE,iq,off\n");
    assert(strcmp(g_tx_buf, "@MODE,am\n") == 0);
    printf("[PASS] V205 @CAP/@INFO/@DIAG, auto-IQ stereo + safe lowif12 fallback\n");
#endif
}

int main(void)
{
    /* Guard Bug #1 fix: TEF6686 SW sideband split is 2.3 MHz, not 10 MHz. */
    assert(TEF_RF_SPLIT_HZ == 2300000L);

#if TEF_CHIP_V205
    check_variant(205U, "NORMAL", TEF_PATCH_NORMAL, TEF_IQ_OFF);
    check_variant(205U, "SSB", TEF_PATCH_SSB, TEF_IQ_OFF);
    check_variant(205U, "NFM", TEF_PATCH_NFM, TEF_IQ_OFF);
    check_variant(205U, "AIR", TEF_PATCH_AIR, TEF_IQ_OFF);
    check_variant(205U, "AIR+SSB", (tef_patch_variant_t)(TEF_PATCH_AIR | TEF_PATCH_SSB), TEF_IQ_OFF);
    check_variant(205U, "IQ_LOWIF12", TEF_PATCH_IQ, TEF_IQ_LOWIF12);
    check_variant(205U, "IQ_STEREO", TEF_PATCH_IQ, TEF_IQ_STEREO_OFFSET);
    check_variant(205U, "IQ_ZERO_IF", TEF_PATCH_IQ, TEF_IQ_ZERO_IF);
    cap_reset();
    assert(!tef_patch_stream_send_chip(205U, (tef_patch_variant_t)(TEF_PATCH_IQ | TEF_PATCH_SSB),
                                       TEF_IQ_LOWIF12, true, cap_write, cap_delay));
#endif

#if TEF_CHIP_V102
    check_variant(102U, "NORMAL", TEF_PATCH_NORMAL, TEF_IQ_OFF);
    check_variant(102U, "SSB", TEF_PATCH_SSB, TEF_IQ_OFF);
    check_variant(102U, "NFM", TEF_PATCH_NFM, TEF_IQ_OFF);
    check_variant(102U, "AIR", TEF_PATCH_AIR, TEF_IQ_OFF);
    check_variant(102U, "AIR+SSB", (tef_patch_variant_t)(TEF_PATCH_AIR | TEF_PATCH_SSB), TEF_IQ_OFF);
    check_variant(102U, "IQ_LOWIF12", TEF_PATCH_IQ, TEF_IQ_LOWIF12);
    /* V102 must reject stereo/zero-IF IQ modes explicitly */
    cap_reset();
    assert(!tef_patch_stream_send_chip(102U, TEF_PATCH_IQ, TEF_IQ_STEREO_OFFSET, true, cap_write, cap_delay));
    assert(!tef_patch_stream_send_chip(102U, TEF_PATCH_IQ, TEF_IQ_ZERO_IF, true, cap_write, cap_delay));
    assert(!tef_patch_stream_send_chip(102U, (tef_patch_variant_t)(TEF_PATCH_IQ | TEF_PATCH_SSB),
                                       TEF_IQ_LOWIF12, true, cap_write, cap_delay));
    printf("[PASS] V102 explicitly rejects unsupported stereo/zero-IF IQ modes\n");
#endif

    test_chip_resolution();
    test_protocol_and_auto_iq();
    return 0;
}
