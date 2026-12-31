/* SPDX-License-Identifier: GPL-3.0-or-later
 * STM32F072C8T6 + TEF6686 adaptation and host test by wwek.
 *
 * Host regression test compiling real firmware modules (tef6686_patch_data.c,
 * tef6686_patch_stream.c, tef6686_dsp.c, xdr_proto.c) to verify:
 *   1. Streaming patch sender parity (24 B slow vs 48 B fast) across V205 + V102
 *   2. AUTO dual-chip Get_Identification detection, sw<100 guard, & fallback
 *   3. Real tef_iq_enter() / tef_iq_enter_auto() hot-switch & failure rollback
 *      (clearing iq_active/iq_mode/iq_offset_hz/iq_bw_khz/iq_draft cleanly)
 *   4. V102/V205 automatic IQ routing + V205 stereo->lowif12 safe fallback
 *   5. Real xdr_proto.c @CAP, @INFO, @DIAG, @IQ, and @MODE,iq protocol assertions
 *      (including fmt=real_if / fmt=complex_iq ESP32 main-branch compatibility)
 *   6. TEF_RF_SPLIT_HZ == 2300000L regression guard
 *
 * Build & run (AUTO dual-chip default, plus single-chip V205 and V102):
 *   cc -Wall -Wextra -Werror -O2 -DTEF_HOST_TEST=1 -DTEF_PATCH_AUTO=1 \
 *      -Iother/firmware-tef6686-stm32/tef6686-stm32-ssb \
 *      -Iother/firmware-tef6686-stm32/tef6686-stm32-ssb/src \
 *      -Icomponents/tef6686 \
 *      other/firmware-tef6686-stm32/test_patch_stream_host.c \
 *      other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_patch_data.c \
 *      other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_patch_stream.c \
 *      other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_dsp.c \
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
 * Part 2: Simulated TEF6686 I2C + timing + CDC/I2S stubs driving real
 *         tef6686_dsp.c and xdr_proto.c
 * ========================================================================= */
static uint32_t g_now_ms = 1000;
static uint32_t g_now_us = 1000000;

void delay(unsigned long ms) { g_now_ms += (uint32_t)ms; g_now_us += (uint32_t)(ms * 1000UL); }
void delayMicroseconds(unsigned int us) { g_now_us += (uint32_t)us; }
uint32_t millis(void) { return g_now_ms; }
uint32_t micros(void) { return g_now_us; }

static char g_rx_buf[256];
static size_t g_rx_len = 0;
static size_t g_rx_pos = 0;
static char g_tx_buf[1024];
static size_t g_tx_len = 0;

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

uint8_t usb_cdc_rx_available(void) { return (uint8_t)(g_rx_len - g_rx_pos); }
uint8_t usb_cdc_rx_read(void) { return (g_rx_pos < g_rx_len) ? (uint8_t)g_rx_buf[g_rx_pos++] : 0U; }
void usb_cdc_rx_flush(void) { g_rx_pos = g_rx_len; }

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

/* Simulated I2C TEF6686 silicon with deterministic fault injection */
static uint16_t g_sim_id[3] = {0x0901U, 0x0200U, 0x0500U};
static uint16_t g_sim_op_state = 1U;
static uint8_t g_sim_last_cmd_mod = 0U;
static uint8_t g_sim_last_cmd_id = 0U;
static uint8_t g_sim_fail_patch_streams = 0U;
static uint16_t g_sim_fail_mem_addr = 0U;
static bool g_sim_fail_mem_once = false;
static bool g_sim_in_patch_download = false;

static void sim_tef_set_chip(uint8_t type, uint8_t var, uint8_t hw, uint8_t sw)
{
    g_sim_id[0] = (uint16_t)(((uint16_t)type << 8U) | var);
    g_sim_id[1] = (uint16_t)((uint16_t)hw << 8U);
    g_sim_id[2] = (uint16_t)((uint16_t)sw << 8U);
    g_sim_op_state = 0U;
    g_sim_fail_patch_streams = 0U;
    g_sim_fail_mem_addr = 0U;
    g_sim_fail_mem_once = false;
    g_sim_in_patch_download = false;
}

void stm32_i2c_init(uint32_t clock_hz) { (void)clock_hz; }
void stm32_i2c_recover(void) {}
bool stm32_i2c_probe(uint8_t addr7) { return addr7 == TEF_I2C_ADDR7; }
bool stm32_i2c_scan_probe(uint8_t addr7) { return addr7 == TEF_I2C_ADDR7; }
uint32_t stm32_i2c_clock_hz(void) { return 100000UL; }
stm32_i2c_err_t stm32_i2c_last_err(void) { return STM32_I2C_OK; }
uint32_t stm32_i2c_last_isr(void) { return 0U; }
const char *stm32_i2c_err_name(stm32_i2c_err_t err) { (void)err; return "ok"; }
uint8_t stm32_i2c_read_scl(void) { return 1U; }
uint8_t stm32_i2c_read_sda(void) { return 1U; }

bool stm32_i2c_write(uint8_t addr7, const uint8_t *data, uint16_t len)
{
    if (addr7 != TEF_I2C_ADDR7 || !data || len == 0U) {
        return false;
    }
    /* Track patch stream reset + 0x1B payload block fault injection */
    if (len == 5U && data[0] == 0x1EU && data[1] == 0x5AU) {
        g_sim_op_state = 0U;
        g_sim_in_patch_download = true;
        return true;
    }
    if (data[0] == 0x1BU && g_sim_in_patch_download && g_sim_fail_patch_streams > 0U) {
        g_sim_fail_patch_streams--;
        g_sim_in_patch_download = false;
        return false;
    }
    /* Track tef_write_mem (0xFA 0x02 0x01 0x00 0x00 addrH addrL valH valL) */
    if (len == 9U && data[0] == 0xFAU && data[1] == 0x02U) {
        uint16_t mem_addr = (uint16_t)(((uint16_t)data[5] << 8U) | data[6]);
        if (g_sim_fail_mem_addr != 0U && mem_addr == g_sim_fail_mem_addr) {
            if (g_sim_fail_mem_once) {
                g_sim_fail_mem_addr = 0U;
                g_sim_fail_mem_once = false;
            }
            return false;
        }
        return true;
    }
    if (len == 3U && data[0] == 0x14U && data[1] == 0x00U && data[2] == 0x01U) {
        g_sim_op_state = 1U;
        g_sim_in_patch_download = false;
        return true;
    }
    if (len >= 3U && data[0] == 64U) {
        g_sim_last_cmd_mod = data[0];
        g_sim_last_cmd_id = data[1];
        if (data[1] == 5U && len >= 5U) {
            g_sim_op_state = 2U; /* APPL_ACTIVATE */
        } else if (data[1] == 1U && len >= 5U) {
            uint16_t mode = (uint16_t)(((uint16_t)data[3] << 8U) | data[4]);
            g_sim_op_state = (mode == 0U) ? 3U : 2U;
        }
        return true;
    }
    if (len >= 3U) {
        g_sim_last_cmd_mod = data[0];
        g_sim_last_cmd_id = data[1];
    }
    return true;
}

bool stm32_i2c_read(uint8_t addr7, uint8_t *data, uint16_t len)
{
    if (addr7 != TEF_I2C_ADDR7 || !data || len == 0U) {
        return false;
    }
    memset(data, 0, len);
    if (g_sim_last_cmd_mod == 64U && g_sim_last_cmd_id == 128U && len == 2U) {
        data[0] = (uint8_t)(g_sim_op_state >> 8U);
        data[1] = (uint8_t)(g_sim_op_state & 0xFFU);
        return true;
    }
    if (g_sim_last_cmd_mod == 64U && g_sim_last_cmd_id == 130U && len == 6U) {
        for (uint8_t i = 0; i < 3U; i++) {
            data[i * 2U] = (uint8_t)(g_sim_id[i] >> 8U);
            data[i * 2U + 1U] = (uint8_t)(g_sim_id[i] & 0xFFU);
        }
        return true;
    }
    if ((g_sim_last_cmd_mod == 32U || g_sim_last_cmd_mod == 33U) &&
        g_sim_last_cmd_id == 128U && len >= 2U) {
        /* Keep periodic xdr_proto_loop() quality push quiet while testing @ replies. */
        data[0] = 0xFFU;
        data[1] = 0xFAU;
        return true;
    }
    return true;
}

bool stm32_i2s_start(void) { return true; }
void stm32_i2s_stop(void) {}
void stm32_i2s_loop(void) {}
void stm32_i2s_request_restart(void) {}
void stm32_i2s_get_diag(stm32_i2s_diag_t *out) { memset(out, 0, sizeof(*out)); out->started = true; }
void stm32_i2s_print_diag(void) {}

static void boot_sim_chip(uint8_t hw, uint8_t sw)
{
    sim_tef_set_chip(9U, 1U, hw, sw);
    tef_setup();
    xdr_proto_init();
    assert(tef_start());
    assert(tef_tune_hz(7050000UL, TEF_DEMOD_AM));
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

    /* Guard against malformed I2C sw >= 100 overflowing hw=1 into 205 */
    sim_tef_set_chip(9U, 1U, 1U, 105U);
    tef_setup();
    assert(!tef_start());
    assert(tef_get_state()->detected_chip_version == 0U);
    assert(tef_get_state()->chip_version == 0U);
    printf("[PASS] Chip AUTO detection, sw<100 guard, & same-family fallback selection\n");
}

static void test_protocol_auto_iq_and_rollback(void)
{
#if TEF_PATCH_AUTO
    /* Before boot detection, @CAP reports chip=AUTO,patch=auto and @DIAG reports exp=AUTO */
    tef_setup();
    xdr_proto_init();
    cdc_feed_and_run("@CAP\n");
    assert(strstr(g_tx_buf, "@CAP,chip=AUTO,fw=3.0.0-stm32,patch=auto,") != NULL);
    assert(strstr(g_tx_buf, ",iq_fmt=auto,iq_max_bw=40000,") != NULL);
    cdc_feed_and_run("@DIAG\n");
    assert(strstr(g_tx_buf, ",det=V0,exp=AUTO,") != NULL);
    printf("[PASS] AUTO pre-boot @CAP/@DIAG: exp=AUTO\n");
#endif

#if TEF_CHIP_V102
    boot_sim_chip(1U, 2U);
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

    /* P1-1 regression (V102 hot-switch failure rollback): inject write_mem failure on CELL_SHIFT (0x07F9) */
    g_sim_fail_mem_addr = 0x07F9U;
    g_sim_fail_mem_once = true;
    cdc_feed_and_run("@MODE,iq,12\n");
    assert(strcmp(g_tx_buf, "@ERR,hw\n") == 0);
    {
        const tef_state_t *st = tef_get_state();
        assert(!st->iq_active);
        assert(st->iq_mode == TEF_IQ_OFF);
        assert(st->iq_offset_hz == 0);
        assert(st->iq_bw_khz == 0);
        assert(!st->iq_draft);
        assert(st->patch_variant == TEF_PATCH_NORMAL);
    }
    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, ",patch=0,") != NULL);
    assert(strstr(g_tx_buf, ",iq=off,iq_fmt=real_if,iq_max_bw=17000,iq_bw=0,iq_draft=0,") != NULL);

    /* Re-enter IQ and cleanly exit via @MODE,iq,off */
    cdc_feed_and_run("@MODE,iq\n");
    assert(strstr(g_tx_buf, "@MODE,iq,12,mode=lowif12,fmt=real_if,") != NULL);
    cdc_feed_and_run("@MODE,iq,off\n");
    assert(strcmp(g_tx_buf, "@MODE,am\n") == 0);
    printf("[PASS] V102 @CAP/@INFO/@DIAG, auto-IQ (real_if), and P1-1 failure rollback\n");
#endif

#if TEF_CHIP_V205
    boot_sim_chip(2U, 5U);
    cdc_feed_and_run("@CAP\n");
    assert(strstr(g_tx_buf, "@CAP,chip=V205,fw=3.0.0-stm32,") != NULL);
    assert(strstr(g_tx_buf, ",iq=lowif12|offset|iq0,iq_fmt=complex_iq,iq_max_bw=40000,iq_bw=12|17,iq_draft=1,") != NULL);

    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, "@INFO,chip=V205,fw=3.0.0-stm32,") != NULL);
    assert(strstr(g_tx_buf, ",patch=0,") != NULL);
    assert(strstr(g_tx_buf, ",iq=off,iq_fmt=complex_iq,iq_max_bw=40000,iq_bw=0,iq_draft=1,") != NULL);

    cdc_feed_and_run("@DIAG\n");
    assert(strstr(g_tx_buf, ",det=V205,") != NULL);
#if TEF_PATCH_AUTO
    assert(strstr(g_tx_buf, ",exp=AUTO,") != NULL);
#else
    assert(strstr(g_tx_buf, ",exp=V205,") != NULL);
#endif

    /* P1-2 regression: V205 @MODE,iq / auto / default / @IQ,offset emit fmt=complex_iq (ESP32 parity) */
    cdc_feed_and_run("@MODE,iq\n");
    assert(strstr(g_tx_buf, "@MODE,iq,17,mode=offset,fmt=complex_iq,fs=48000,center=8000,bw=17000,draft=1\n") != NULL);
    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, ",patch=16,") != NULL);
    assert(strstr(g_tx_buf, ",iq=offset,iq_fmt=complex_iq,iq_max_bw=40000,iq_bw=17000,iq_draft=1,") != NULL);

    cdc_feed_and_run("@IQ,offset,8000,12\n");
    assert(strstr(g_tx_buf, "@IQ,offset,fmt=complex_iq,fs=48000,center=8000,bw=12000,draft=1\n") != NULL);

    cdc_feed_and_run("@MODE,iq,auto,12\n");
    assert(strstr(g_tx_buf, "@MODE,iq,12,mode=offset,fmt=complex_iq,fs=48000,center=8000,bw=12000,draft=1\n") != NULL);
    cdc_feed_and_run("@MODE,iq,default\n");
    assert(strstr(g_tx_buf, "@MODE,iq,17,mode=offset,fmt=complex_iq,fs=48000,center=8000,bw=17000,draft=1\n") != NULL);

    /* Explicit lowif12 stays real_if, draft=0 even on V205 */
    cdc_feed_and_run("@MODE,iq,lowif12,12\n");
    assert(strstr(g_tx_buf, "@MODE,iq,12,mode=lowif12,fmt=real_if,fs=48000,center=12000,bw=12000,draft=0\n") != NULL);
    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, ",iq=lowif12,iq_fmt=real_if,iq_max_bw=40000,iq_bw=12000,iq_draft=0,") != NULL);

    /* V205 stereo overlay failure -> safe automatic fallback to lowif12 (draft=0):
     * fail CELL_IQ_OUT_L write (0x18FC ptr write after stereo load, or 0x17B9 shift write once). */
    g_sim_fail_mem_addr = 0x17B9U; /* V205 CELL_SHIFT fails once on stereo attempt, succeeds on lowif12 fallback */
    g_sim_fail_mem_once = true;
    cdc_feed_and_run("@MODE,iq,auto\n");
    assert(strstr(g_tx_buf, "@MODE,iq,12,mode=lowif12,fmt=real_if,fs=48000,center=12000,bw=12000,draft=0\n") != NULL);
    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, ",patch=16,") != NULL);
    assert(strstr(g_tx_buf, ",iq=lowif12,iq_fmt=real_if,iq_max_bw=40000,iq_bw=12000,iq_draft=0,") != NULL);

    /* P1-1 regression (V205 hot-switch + auto fallback BOTH fail during patch load):
     * fail 5 consecutive 0x1B patch streams:
     *   attempt 1 (stereo): fast fail + slow fail (2) + NORMAL rollback fail (1) = 3,
     *   attempt 2 (lowif12): fast fail + slow fail (2) = 5,
     *   final NORMAL rollback succeeds (6th stream).
     * Verify zero dirty IQ state remains and subsequent @IQ,off stays clean. */
    g_sim_fail_patch_streams = 5U;
    cdc_feed_and_run("@MODE,iq,auto\n");
    assert(strcmp(g_tx_buf, "@ERR,hw\n") == 0);
    {
        const tef_state_t *st = tef_get_state();
        assert(!st->iq_active);
        assert(st->iq_mode == TEF_IQ_OFF);
        assert(st->iq_offset_hz == 0);
        assert(st->iq_bw_khz == 0);
        assert(!st->iq_draft);
        assert(st->patch_variant == TEF_PATCH_NORMAL);
    }
    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, ",patch=0,") != NULL);
    assert(strstr(g_tx_buf, ",iq=off,iq_fmt=complex_iq,iq_max_bw=40000,iq_bw=0,iq_draft=1,") != NULL);
    cdc_feed_and_run("@IQ,off\n");
    assert(strcmp(g_tx_buf, "@IQ,off,fmt=off,fs=48000,center=0,bw=0,draft=0\n") == 0);

    /* Re-enter stereo IQ and cleanly exit via @MODE,iq,off */
    cdc_feed_and_run("@MODE,iq\n");
    assert(strstr(g_tx_buf, "@MODE,iq,17,mode=offset,fmt=complex_iq,") != NULL);
    cdc_feed_and_run("@MODE,iq,off\n");
    assert(strcmp(g_tx_buf, "@MODE,am\n") == 0);
    printf("[PASS] V205 @CAP/@INFO/@DIAG (complex_iq), auto-IQ fallback, and P1-1 double-fail rollback\n");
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
    test_protocol_auto_iq_and_rollback();
    return 0;
}
