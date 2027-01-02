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
 *   5. Real xdr_proto.c @CAP, @INFO, @DIAG, @SIG, and @OPT protocol assertions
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
#include "stm32_antenna.h"
#include "stm32_audio_gain.h"
#include "stm32_i2c.h"
#include "stm32_i2s.h"
#include "stm32_platform.h"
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
static uint32_t g_last_delay_ms = 0;

void delay(unsigned long ms) { g_last_delay_ms = (uint32_t)ms; g_now_ms += (uint32_t)ms; g_now_us += (uint32_t)(ms * 1000UL); }
void delayMicroseconds(unsigned int us) { g_now_us += (uint32_t)us; }
uint32_t millis(void) { return g_now_ms; }
uint32_t micros(void) { return g_now_us; }

static char g_rx_fifo[1024];
static size_t g_rx_fifo_len = 0;
static size_t g_rx_fifo_pos = 0;
static uint8_t g_rx_ring[128];
static uint8_t g_rx_ring_head = 0;
static uint8_t g_rx_ring_tail = 0;
static char g_tx_buf[8192];
static size_t g_tx_len = 0;

static void rx_ring_pump(void)
{
    while (g_rx_fifo_pos < g_rx_fifo_len) {
        uint8_t next = (uint8_t)((g_rx_ring_head + 1U) & 127U);
        if (next == g_rx_ring_tail) {
            break;
        }
        g_rx_ring[g_rx_ring_head] = (uint8_t)g_rx_fifo[g_rx_fifo_pos++];
        g_rx_ring_head = next;
    }
}

static void cdc_reset(void)
{
    g_rx_fifo_len = 0;
    g_rx_fifo_pos = 0;
    g_rx_ring_head = 0;
    g_rx_ring_tail = 0;
    g_tx_len = 0;
    g_tx_buf[0] = '\0';
}

static void cdc_feed_and_run(const char *cmd)
{
    cdc_reset();
    g_rx_fifo_len = strlen(cmd);
    assert(g_rx_fifo_len < sizeof(g_rx_fifo));
    memcpy(g_rx_fifo, cmd, g_rx_fifo_len);
    rx_ring_pump();
    xdr_proto_loop();
}

uint8_t usb_cdc_rx_available(void)
{
    uint8_t avail = (uint8_t)((g_rx_ring_head - g_rx_ring_tail) & 127U);
    if (avail == 0U && g_rx_fifo_pos < g_rx_fifo_len) {
        rx_ring_pump();
        avail = (uint8_t)((g_rx_ring_head - g_rx_ring_tail) & 127U);
    }
    return avail;
}

uint8_t usb_cdc_rx_read(void)
{
    if (g_rx_ring_head == g_rx_ring_tail) {
        return 0U;
    }
    uint8_t v = g_rx_ring[g_rx_ring_tail];
    g_rx_ring_tail = (uint8_t)((g_rx_ring_tail + 1U) & 127U);
    if (g_rx_fifo_pos < g_rx_fifo_len) {
        rx_ring_pump();
    }
    return v;
}

void usb_cdc_rx_flush(void)
{
    g_rx_ring_tail = g_rx_ring_head;
    if (g_rx_fifo_pos < g_rx_fifo_len) {
        rx_ring_pump();
    }
}

void usb_cdc_rx_pump(void)
{
    rx_ring_pump();
}

uint16_t usb_cdc_tx_available(void) { return 0U; }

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
static uint16_t g_mem[0x2000];
static uint16_t g_mem_read_addr = 0U;
static bool g_mem_read_pending = false;
static bool g_mem_read_burst = false;
static bool g_ring_left_active = false;
static bool g_sim_ring_hook = false;
static bool g_sim_ring_snapshot = false;
static uint16_t g_ring_left_total = 0U;
static uint32_t g_ring_left_start_us = 0U;
static bool g_sim_v205 = false;
static bool g_sim_qual_valid = false;
static uint16_t g_sim_qual_raw[7];
static bool g_sim_signal_valid = false;
static uint16_t g_sim_signal_raw = 0U;
static bool g_sim_rds_valid = false;
static uint16_t g_sim_rds_raw[6];
static uint16_t g_sim_antenna_last = 0xFFFFU;
static uint16_t g_sim_st_min_last = 0xFFFFU;

static void sim_reset_telemetry(void)
{
    g_sim_qual_valid = false;
    memset(g_sim_qual_raw, 0, sizeof(g_sim_qual_raw));
    g_sim_signal_valid = false;
    g_sim_signal_raw = 0U;
    g_sim_rds_valid = false;
    memset(g_sim_rds_raw, 0, sizeof(g_sim_rds_raw));
    g_sim_antenna_last = 0xFFFFU;
    g_sim_st_min_last = 0xFFFFU;
}

static void sim_seed_memory(uint8_t hw, uint8_t sw)
{
    memset(g_mem, 0, sizeof(g_mem));
    g_mem_read_pending = false;
    g_mem_read_burst = false;
    g_ring_left_active = false;
    g_sim_ring_hook = false;
    g_ring_left_total = 0U;
    g_ring_left_start_us = 0U;
    g_sim_v205 = (hw == 2U && sw == 5U);
    if (hw == 1U && sw == 2U) {
        g_mem[0x0BF8] = 0x4839U;
        g_mem[0x0EA0U + 36U] = 0x3FFFU;
        g_mem[0x0EA0U + 33U] = 0x3FFFU;
        g_mem[0x0566] = 0x2230U;
        g_mem[0x056E] = 0x22B0U;
    } else if (g_sim_v205) {
        g_mem[0x0CA6] = 0x4839U;
        g_mem[0x0EA0U + 49U] = 0xDFFFU;
        g_mem[0x0ECE] = 0xDFFFU;
        g_mem[0x0529] = 0x0553U;
        g_mem[0x053C] = 0x0553U;
        /* I ring pointer cell 0x0566, Q cell 0x056E, bases 0x2230/0x22B0. */
        g_mem[0x0566] = 0x2230U;
        g_mem[0x0560] = 0x2200U;
        g_mem[0x0562] = 0x2210U;
        g_mem[0x0563] = 0x2200U;
        g_mem[0x0564] = 0x2220U;
        g_mem[0x0565] = 0x2210U;
        g_mem[0x0571] = 0x2230U;
        g_mem[0x056E] = 0x22B0U;
        g_mem[0x0568] = 0x2280U;
        g_mem[0x056A] = 0x2290U;
        g_mem[0x056B] = 0x2280U;
        g_mem[0x056C] = 0x22A0U;
        g_mem[0x056D] = 0x2290U;
        g_mem[0x0579] = 0x22B0U;
    }
}

#if TEF_BOARD_FMDX
/* Mock PB6 antenna GPIO for stm32_antenna.c host tests. */
static bool g_mock_pb6_level = false;
static uint32_t g_mock_pb6_init_count = 0;
static uint32_t g_mock_pb6_write_count = 0;

void stm32_antenna_hw_init(void)
{
    g_mock_pb6_init_count++;
    g_mock_pb6_level = false;
}

void stm32_antenna_hw_write(bool high)
{
    g_mock_pb6_write_count++;
    g_mock_pb6_level = high;
}

static void mock_gpio_reset(void)
{
    g_mock_pb6_level = false;
    g_mock_pb6_init_count = 0;
    g_mock_pb6_write_count = 0;
}
#endif

void stm32_led_init(void) {}
void stm32_led_command_pulse(void) {}
void stm32_led_poll(void) {}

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
    sim_reset_telemetry();
    sim_seed_memory(hw, sw);
}

static uint32_t g_sim_i2c_clock_hz = 100000UL;
static uint32_t g_sim_ref_clk_hz = 0U;
static uint32_t g_sim_ref_clk_writes = 0U;
static uint32_t g_sim_rds_reset_count = 0U;

void stm32_i2c_init(uint32_t clock_hz) { g_sim_i2c_clock_hz = clock_hz; }
void stm32_i2c_recover(void) {}
bool stm32_i2c_probe(uint8_t addr7) { return addr7 == TEF_I2C_ADDR7; }
bool stm32_i2c_scan_probe(uint8_t addr7) { return addr7 == TEF_I2C_ADDR7; }
uint32_t stm32_i2c_clock_hz(void) { return g_sim_i2c_clock_hz; }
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
        uint16_t mem_val = (uint16_t)(((uint16_t)data[7] << 8U) | data[8]);
        if (mem_addr < 0x2000U) {
            g_mem[mem_addr] = mem_val;
        }
        if (mem_addr == 0x0EC4U || mem_addr == 0x0ED1U) {
            g_sim_ring_hook = (mem_val == 0x4215U || mem_val == 0x824BU);
        }
        if (mem_addr == 0x1EE4U && g_sim_ring_hook && g_sim_ring_snapshot) {
            if (mem_val == 0U) {
                g_ring_left_active = false;
            } else {
                g_ring_left_active = true;
                g_ring_left_total = mem_val;
                g_ring_left_start_us = g_now_us;
                g_mem[0x1EE2U] = 0x1EF2U;
                uint16_t fill = (mem_val >= 128U) ? 256U : (uint16_t)(mem_val * 2U);
                for (uint16_t i = 0U; i < fill; i++) {
                    g_mem[0x1EF0U + i] = (uint16_t)(0x1100U + i * 37U + (i & 3U));
                }
            }
        }
        return true;
    }
    if (len == 7U && data[0] == 0xFAU && data[1] == 0x82U) {
        g_mem_read_addr = (uint16_t)(((uint16_t)data[5] << 8U) | data[6]);
        g_mem_read_pending = true;
        g_mem_read_burst = false;
        return true;
    }
    if (len == 7U && data[0] == 0xFAU && data[1] == 0x81U) {
        g_mem_read_addr = (uint16_t)(((uint16_t)data[5] << 8U) | data[6]);
        g_mem_read_pending = true;
        g_mem_read_burst = true;
        return true;
    }
    if (len == 9U && data[0] == 64U && data[1] == 4U && data[2] == 1U) {
        g_sim_ref_clk_hz = ((uint32_t)data[3] << 24U) | ((uint32_t)data[4] << 16U) |
                           ((uint32_t)data[5] << 8U) | (uint32_t)data[6];
        g_sim_ref_clk_writes++;
        return true;
    }
    if (len == 9U && data[0] == 32U && data[1] == 81U) {
        g_sim_rds_reset_count++;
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
        if ((data[0] == 32U || data[0] == 33U) && data[1] == 12U) {
            g_sim_antenna_last = (uint16_t)(((uint16_t)data[3] << 8U) | data[4]);
        }
        if (data[0] == 32U && data[1] == 66U) {
            g_sim_st_min_last = (uint16_t)(((uint16_t)data[3] << 8U) | data[4]);
        }
    }
    return true;
}

bool stm32_i2c_read(uint8_t addr7, uint8_t *data, uint16_t len)
{
    if (addr7 != TEF_I2C_ADDR7 || !data || len == 0U) {
        return false;
    }
    memset(data, 0, len);
    if (g_mem_read_pending && g_mem_read_burst) {
        for (uint16_t i = 0U; i < (uint16_t)(len / 2U); i++) {
            uint16_t addr = (uint16_t)(g_mem_read_addr + i);
            uint16_t v = (addr < 0x2000U) ? g_mem[addr] : 0U;
            data[i * 2U] = (uint8_t)(v >> 8U);
            data[i * 2U + 1U] = (uint8_t)(v & 0xFFU);
        }
        g_mem_read_pending = false;
        g_mem_read_burst = false;
        return true;
    }
    if (g_mem_read_pending && len == 2U) {
        uint16_t v = (g_mem_read_addr < 0x2000U) ? g_mem[g_mem_read_addr] : 0U;
        if (g_mem_read_addr == 0x1EE4U && g_ring_left_active && g_sim_ring_hook &&
            g_sim_ring_snapshot) {
            uint16_t speed = g_sim_v205 ? g_mem[0x0CA6U] : 0x4839U;
            uint32_t ticks = (speed == 0x4B00U) ? 27UL : 26UL;
            uint32_t elapsed = g_now_us - g_ring_left_start_us;
            uint32_t consumed = (elapsed * ticks) / 640UL;
            v = (consumed < g_ring_left_total)
                    ? (uint16_t)(g_ring_left_total - consumed) : 0U;
            if (v == 0U) {
                g_ring_left_active = false;
                if (g_mem_read_addr < 0x2000U) {
                    g_mem[g_mem_read_addr] = 0U;
                }
            }
        } else if (g_sim_v205 && (g_mem_read_addr == 0x0566U || g_mem_read_addr == 0x056EU)) {
            uint16_t base = (g_mem_read_addr == 0x0566U) ? 0x2230U : 0x22B0U;
            v = (uint16_t)(base | ((g_now_us * 26UL / 640UL) % 16U));
        }
        g_mem_read_pending = false;
        data[0] = (uint8_t)(v >> 8U);
        data[1] = (uint8_t)(v & 0xFFU);
        return true;
    }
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
        g_sim_last_cmd_id == 128U && len >= 14U) {
        if (g_sim_qual_valid) {
            for (uint8_t i = 0; i < 7U; i++) {
                data[i * 2U] = (uint8_t)(g_sim_qual_raw[i] >> 8U);
                data[i * 2U + 1U] = (uint8_t)(g_sim_qual_raw[i] & 0xFFU);
            }
        } else {
            /* Keep periodic xdr_proto_loop() quality push quiet while testing @ replies. */
            data[0] = 0xFFU;
            data[1] = 0xFAU;
        }
        return true;
    }
    if (g_sim_last_cmd_mod == 32U && g_sim_last_cmd_id == 133U && len == 2U) {
        if (g_sim_signal_valid) {
            data[0] = (uint8_t)(g_sim_signal_raw >> 8U);
            data[1] = (uint8_t)(g_sim_signal_raw & 0xFFU);
        }
        return true;
    }
    if (g_sim_last_cmd_mod == 32U && g_sim_last_cmd_id == 131U && len == 12U) {
        if (g_sim_rds_valid) {
            for (uint8_t i = 0; i < 6U; i++) {
                data[i * 2U] = (uint8_t)(g_sim_rds_raw[i] >> 8U);
                data[i * 2U + 1U] = (uint8_t)(g_sim_rds_raw[i] & 0xFFU);
            }
        }
        return true;
    }
    return true;
}

static bool g_i2s_iq_mem_gain = false;

bool stm32_i2s_start(void) { return true; }
void stm32_i2s_stop(void) {}
void stm32_i2s_loop(void) {}
void stm32_i2s_request_restart(void) {}
void stm32_i2s_set_iq_mem_gain(bool enable) { g_i2s_iq_mem_gain = enable; }
void stm32_i2s_get_diag(stm32_i2s_diag_t *out) { memset(out, 0, sizeof(*out)); out->started = true; }
void stm32_i2s_print_diag(void) {}

static void test_audio_gain_clamp(void)
{
    assert(STM32_IQ_MEM_GAIN == 256U);
    assert(stm32_audio_gain_sample(0, STM32_IQ_MEM_GAIN) == 0);
    assert(stm32_audio_gain_sample(55, STM32_IQ_MEM_GAIN) == 14080);
    assert(stm32_audio_gain_sample(-55, STM32_IQ_MEM_GAIN) == -14080);
    assert(stm32_audio_gain_sample(128, STM32_IQ_MEM_GAIN) == 32767);
    assert(stm32_audio_gain_sample(-128, STM32_IQ_MEM_GAIN) == -32768);
    assert(stm32_audio_gain_sample(32767, STM32_IQ_MEM_GAIN) == 32767);
    assert(stm32_audio_gain_sample(-32768, STM32_IQ_MEM_GAIN) == -32768);

    uint32_t w = stm32_audio_gain_word_iq_mem(
        (uint32_t)(uint16_t)(int16_t)-55 | ((uint32_t)(uint16_t)(int16_t)55 << 16));
    assert((int16_t)(w & 0xFFFFU) == -14080);
    assert((int16_t)(w >> 16) == 14080);
    w = stm32_audio_gain_word_iq_mem(
        (uint32_t)(uint16_t)(int16_t)-32768 | ((uint32_t)(uint16_t)(int16_t)32767 << 16));
    assert((int16_t)(w & 0xFFFFU) == -32768);
    assert((int16_t)(w >> 16) == 32767);
    printf("[PASS] IQ memory audio gain x256 and int16 saturation\n");
}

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
    /* Before boot detection, @CAP emits 5-line proto=1 with patch=auto and @DIAG reports exp=AUTO */
    tef_setup();
    xdr_proto_init();
    cdc_feed_and_run("@CAP\n");
    assert(strstr(g_tx_buf, "@CAP,proto=1,fw=3.0.0-stm32,board=stm32f072c8,chip=TEF6686,patch=auto,rtc=none\n") != NULL);
    assert(strstr(g_tx_buf, "@CAP,rx,bands=fm|oirt|lw|mw|sw") != NULL);
    assert(strstr(g_tx_buf, "|dsp_ring_iq") != NULL);
    assert(strstr(g_tx_buf, "@CAP,sig,i2s=1,fs=48000,paths=af|if|iq,disc=,iq_modes=mem|zero_if|offset6|offset8|offset12,sig_bw=12|17,iq_draft=1\n") != NULL);
    assert(strstr(g_tx_buf, "@CAP,net,http_port=0,") != NULL);
    assert(strstr(g_tx_buf, "@CAP,END\n") != NULL);
    cdc_feed_and_run("@DIAG\n");
    assert(strstr(g_tx_buf, ",det=V0,exp=AUTO,") != NULL);
    printf("[PASS] AUTO pre-boot 5-line @CAP/@DIAG: patch=auto, exp=AUTO\n");
#endif

    /* Layer A & hygiene checks (run once per build profile) */
#if TEF_CHIP_V102
    boot_sim_chip(1U, 2U);
#else
    boot_sim_chip(2U, 5U);
#endif
    cdc_feed_and_run("x\n");
    assert(strstr(g_tx_buf, "\nOK\nT7050,1\nB0\n") != NULL);
    cdc_feed_and_run("B1\n");
    assert(strcmp(g_tx_buf, "B1\n") == 0);
    cdc_feed_and_run("x\n");
    assert(strstr(g_tx_buf, "\nOK\nT7050,1\nB1\n") != NULL);
    cdc_feed_and_run("B0\n");
    assert(strcmp(g_tx_buf, "B0\n") == 0);

    /* Q-1 disables squelch and unmutes cleanly */
    assert(tef_set_mute(true));
    cdc_feed_and_run("Q10\n");
    assert(strcmp(g_tx_buf, "Q10\n") == 0);
    cdc_feed_and_run("Q-1\n");
    assert(strcmp(g_tx_buf, "Q-1\n") == 0);

    /* Retired legacy commands rejected cleanly */
    cdc_feed_and_run("G?\n");
    assert(g_tx_buf[0] == '\0');
    cdc_feed_and_run("G?i\n");
    assert(g_tx_buf[0] == '\0');
    cdc_feed_and_run("G?s\n");
    assert(g_tx_buf[0] == '\0');
    cdc_feed_and_run("@IQ,off\n");
    assert(strcmp(g_tx_buf, "@ERR,arg,usage=@IQ,<read|stream|stop>[,<pairs|blocks>]\n") == 0);
    cdc_feed_and_run("@FILTER,am:1\n");
    assert(strcmp(g_tx_buf, "@ERR,unknown\n") == 0);
    cdc_feed_and_run("@CW_NARROW,1\n");
    assert(strcmp(g_tx_buf, "@ERR,unknown\n") == 0);
    cdc_feed_and_run("@MODE,iq\n");
    assert(strcmp(g_tx_buf, "@ERR,mode\n") == 0);
    /* Missing arguments return @ERR,arg (not @ERR,unknown) */
    cdc_feed_and_run("@MODE\n");
    assert(strcmp(g_tx_buf, "@ERR,arg\n") == 0);
    cdc_feed_and_run("@TUNE\n");
    assert(strcmp(g_tx_buf, "@ERR,arg\n") == 0);
    cdc_feed_and_run("@BW\n");
    assert(strcmp(g_tx_buf, "@ERR,arg\n") == 0);
    cdc_feed_and_run("@SSB_AGC\n");
    assert(strcmp(g_tx_buf, "@ERR,unknown\n") == 0);
    cdc_feed_and_run("@SSB_AGC,fast\n");
    assert(strcmp(g_tx_buf, "@ERR,unknown\n") == 0);
    cdc_feed_and_run("@SAM_SIDE\n");
    assert(strcmp(g_tx_buf, "@ERR,unknown\n") == 0);
    cdc_feed_and_run("@SAM_SIDE,usb\n");
    assert(strcmp(g_tx_buf, "@ERR,unknown\n") == 0);
    cdc_feed_and_run("@CFG,ssb_agc,fast\n");
    assert(strcmp(g_tx_buf, "@ERR,unknown\n") == 0);
    cdc_feed_and_run("@OPT\n");
    assert(strcmp(g_tx_buf, "@ERR,arg\n") == 0);
    cdc_feed_and_run("@OPT,ssb_agc\n");
    assert(strcmp(g_tx_buf, "@OPT,ssb_agc,slow\n") == 0);
    cdc_feed_and_run("@OPT,ssb_agc,bad\n");
    assert(strcmp(g_tx_buf, "@ERR,arg\n") == 0);
    cdc_feed_and_run("@OPT,sam_side\n");
    assert(strcmp(g_tx_buf, "@OPT,sam_side,both\n") == 0);
    cdc_feed_and_run("@OPT,sam_side,bad\n");
    assert(strcmp(g_tx_buf, "@ERR,arg\n") == 0);
    cdc_feed_and_run("@OPT,fmsi\n");
    assert(strcmp(g_tx_buf, "@ERR,unsupported,fmsi\n") == 0);
    cdc_feed_and_run("@OPT,step,1000\n");
    assert(strcmp(g_tx_buf, "@ERR,unsupported,step\n") == 0);
    cdc_feed_and_run("@OPT,ssb_agc,fast\n");
    assert(strcmp(g_tx_buf, "@OPT,ssb_agc,fast\n") == 0);
    cdc_feed_and_run("@OPT,ssb_agc,slow\n");
    assert(strcmp(g_tx_buf, "@OPT,ssb_agc,slow\n") == 0);
    cdc_feed_and_run("@OPT,sam_side,usb\n");
    assert(strcmp(g_tx_buf, "@OPT,sam_side,usb\n") == 0);
    cdc_feed_and_run("@OPT,sam_side,lsb\n");
    assert(strcmp(g_tx_buf, "@OPT,sam_side,lsb\n") == 0);
    cdc_feed_and_run("@OPT,sam_side,both\n");
    assert(strcmp(g_tx_buf, "@OPT,sam_side,both\n") == 0);

    /* Overlong line (>= 128 B) rejected explicitly with @ERR,range,line_too_long */
    {
        size_t test_lens[] = {127, 128, 129, 256, 259};
        const char *eols[] = {"\n", "\r\n"};
        for (size_t ei = 0; ei < 2U; ei++) {
            const char *eol = eols[ei];
            size_t eol_len = strlen(eol);
            for (size_t i = 0; i < sizeof(test_lens) / sizeof(test_lens[0]); i++) {
                size_t len = test_lens[i];
                char big[512];
                memset(big, 'u', len);
                memcpy(big + len, eol, eol_len + 1U);
                cdc_feed_and_run(big);
                if (len <= 127U) {
                    assert(g_tx_buf[0] == '\0');
                } else {
                    assert(strcmp(g_tx_buf, "@ERR,range,line_too_long\n") == 0);
                }
                /* Immediate next command must succeed cleanly without delayed errors. */
                cdc_feed_and_run("x\n");
                assert(strncmp(g_tx_buf, "\nOK\nT", 5) == 0);
            }
            for (size_t len = 300U; len <= 330U; len++) {
                char big[512];
                memset(big, 'u', len);
                memcpy(big + len, eol, eol_len + 1U);
                cdc_feed_and_run(big);
                assert(strcmp(g_tx_buf, "@ERR,range,line_too_long\n") == 0);
                cdc_feed_and_run("x\n");
                assert(strncmp(g_tx_buf, "\nOK\nT", 5) == 0);
            }
        }
        /* Pipelined overlong line followed immediately by x\n in one RX burst. */
        char combo[512];
        memset(combo, 'u', 310U);
        memcpy(combo + 310U, "\r\nx\n", 5U);
        cdc_feed_and_run(combo);
        assert(strncmp(g_tx_buf, "@ERR,range,line_too_long\n\nOK\nT", 30) == 0);
    }

    /* Full unlocked frequency range on @TUNE (AM 5k..32.766M, FM 46M..327.1M) */
    cdc_feed_and_run("@TUNE,5000\n");
    assert(strcmp(g_tx_buf, "@TUNE,5000\n") == 0);
    cdc_feed_and_run("@TUNE,32766000\n");
    assert(strcmp(g_tx_buf, "@TUNE,32766000\n") == 0);
    cdc_feed_and_run("@TUNE,4000\n");
    assert(strcmp(g_tx_buf, "@ERR,range\n") == 0);
    cdc_feed_and_run("@MODE,wfm\n");
    assert(strcmp(g_tx_buf, "@MODE,wfm\n") == 0);
    cdc_feed_and_run("@TUNE,46000000\n");
    assert(strcmp(g_tx_buf, "@TUNE,46000000\n") == 0);
    cdc_feed_and_run("@TUNE,327100000\n");
    assert(strcmp(g_tx_buf, "@TUNE,327100000\n") == 0);
    cdc_feed_and_run("@TUNE,327200000\n");
    assert(strcmp(g_tx_buf, "@ERR,range\n") == 0);

    /* @BW absorbs CW narrow (< 1000 Hz => 500 Hz) and echoes effective Hz */
    cdc_feed_and_run("@MODE,cw\n");
    assert(strcmp(g_tx_buf, "@MODE,cw\n") == 0);
    cdc_feed_and_run("@BW,500\n");
    assert(strcmp(g_tx_buf, "@BW,500\n") == 0);
    assert(tef_get_state()->cw_narrow);
    cdc_feed_and_run("@BW,3000\n");
    assert(strcmp(g_tx_buf, "@BW,3000\n") == 0);
    assert(!tef_get_state()->cw_narrow);

    /* W<hz|khz> unit parsing, nearest-step WFM selection, F<idx>, I<31..1000>, V<=100, and S level (+10.875 dB, 1 dec) */
    cdc_feed_and_run("@MODE,wfm\n");
    cdc_feed_and_run("W200\n");
    assert(strcmp(g_tx_buf, "W200\n") == 0);
    assert(tef_get_state()->bw_hz == 200000UL);
    cdc_feed_and_run("W110000\n");
    assert(strcmp(g_tx_buf, "W110000\n") == 0);
    assert(tef_get_state()->bw_hz == 114000UL); /* nearest to 110k (not floor 97k) */
    cdc_feed_and_run("F4\n");
    assert(strcmp(g_tx_buf, "F4\n") == 0);
    assert(tef_get_state()->bw_hz == 97000UL);
    cdc_feed_and_run("F-1\n");
    assert(strcmp(g_tx_buf, "F-1\n") == 0);
    assert(tef_get_state()->bw_hz == 0UL);
    cdc_feed_and_run("I100\n");
    assert(strcmp(g_tx_buf, "I100\n") == 0);
    cdc_feed_and_run("I30\n");
    assert(g_tx_buf[0] == '\0');
    cdc_feed_and_run("I1001\n");
    assert(g_tx_buf[0] == '\0');
    cdc_feed_and_run("Iabc\n");
    assert(g_tx_buf[0] == '\0');
    cdc_feed_and_run("I\n");
    assert(g_tx_buf[0] == '\0');
    cdc_feed_and_run("I31\n");
    assert(strcmp(g_tx_buf, "I31\n") == 0);
    cdc_feed_and_run("I1000\n");
    assert(strcmp(g_tx_buf, "I1000\n") == 0);
    cdc_feed_and_run("I100\n");
    assert(strcmp(g_tx_buf, "I100\n") == 0);
    cdc_feed_and_run("V101\n");
    assert(g_tx_buf[0] == '\0');
    cdc_feed_and_run("V18\n");
    assert(strcmp(g_tx_buf, "V18\n") == 0);
    cdc_feed_and_run("@BAND,FM\n");
    cdc_feed_and_run("@TUNE,64500000\n");
    cdc_feed_and_run("@BAND,FM\n");
    assert(strcmp(g_tx_buf, "@BAND,FM,64500000\n") == 0);
    cdc_feed_and_run("@MODE,am\n");
    cdc_feed_and_run("W4\n");
    assert(strcmp(g_tx_buf, "W4\n") == 0);
    assert(tef_get_state()->bw_hz == 4000UL);
    /* F<idx> rejected outside WFM; Q validates -100..1000 */
    cdc_feed_and_run("F4\n");
    assert(g_tx_buf[0] == '\0');
    assert(tef_get_state()->bw_hz == 4000UL);
    cdc_feed_and_run("Q100000\n");
    assert(g_tx_buf[0] == '\0');
    cdc_feed_and_run("Q-121\n");
    assert(g_tx_buf[0] == '\0');
    cdc_feed_and_run("Q-120\n");
    assert(strcmp(g_tx_buf, "Q-120\n") == 0);
    cdc_feed_and_run("Q0\n");
    assert(strcmp(g_tx_buf, "Q0\n") == 0);
    assert(!tef_is_muted());

    /* Invalid Layer A T and F/W during active @SIG must not exit/corrupt @SIG */
    cdc_feed_and_run("@SIG,if,12\n");
    assert(tef_get_state()->iq_active);
    cdc_feed_and_run("T40000\n");
    assert(g_tx_buf[0] == '\0');
    assert(tef_get_state()->iq_active);
    cdc_feed_and_run("F4\n");
    assert(g_tx_buf[0] == '\0');
    cdc_feed_and_run("W4000\n");
    assert(g_tx_buf[0] == '\0');
    assert(tef_get_state()->iq_bw_khz == 12U);
    cdc_feed_and_run("@OPT,ssb_agc\n");
    assert(strcmp(g_tx_buf, "@OPT,ssb_agc,slow\n") == 0);
    cdc_feed_and_run("@OPT,sam_side\n");
    assert(strcmp(g_tx_buf, "@OPT,sam_side,both\n") == 0);
    cdc_feed_and_run("@SIG,off\n");
    assert(strcmp(g_tx_buf, "@SIG,off,fmt=off,fs=48000,center=0,bw=0,draft=0\n") == 0);

    /* Freshly started tuner (bw_hz == 0) must restore bw_hz == 0 after @SIG exit */
#if TEF_CHIP_V102
    boot_sim_chip(1U, 2U);
#else
    boot_sim_chip(2U, 5U);
#endif
    assert(tef_get_state()->bw_hz == 0UL);
    cdc_feed_and_run("@SIG,if,12\n");
    assert(tef_get_state()->iq_active);
    cdc_feed_and_run("@SIG,off\n");
    assert(tef_get_state()->bw_hz == 0UL);

    /* CW narrow + explicit bw_hz round-trip across @SIG restore */
    cdc_feed_and_run("@MODE,cw\n");
    cdc_feed_and_run("@BW,500\n");
    assert(tef_get_state()->cw_narrow);
    assert(tef_set_bandwidth_hz(0UL));
    assert(tef_get_state()->bw_hz == 3000UL);
    cdc_feed_and_run("@SIG,if,12\n");
    assert(tef_get_state()->iq_active);
    cdc_feed_and_run("@SIG,off\n");
    assert(tef_get_state()->demod == TEF_DEMOD_CW);
    assert(tef_get_state()->cw_narrow);
    assert(tef_get_state()->bw_hz == 3000UL);
    cdc_feed_and_run("@MODE,am\n");

    /* xdr_proto_hello() must not flush pipelined @CAP from RX buffer */
    cdc_reset();
    memcpy(g_rx_fifo, "@CAP\n", 5);
    g_rx_fifo_len = 5;
    rx_ring_pump();
    xdr_proto_hello();
    assert(strstr(g_tx_buf, "\nOK\n") != NULL);
    assert(usb_cdc_rx_available() == 5U);
    xdr_proto_loop();
    assert(strstr(g_tx_buf, "@CAP,END\n") != NULL);

    /* @SIG,disc returns @ERR,unsupported; full AM range allowed for @SIG */
    cdc_feed_and_run("@SIG,disc,fm28\n");
    assert(strcmp(g_tx_buf, "@ERR,unsupported\n") == 0);
    cdc_feed_and_run("@TUNE,100000\n");
    cdc_feed_and_run("@MODE,usb\n");
    cdc_feed_and_run("@BW,2400\n");
    cdc_feed_and_run("@SIG,if,12\n");
    assert(strcmp(g_tx_buf, "@SIG,if,fmt=real_if,fs=48000,center=12000,bw=12000,draft=0\n") == 0);
    cdc_feed_and_run("@SIG,off\n");
    assert(strcmp(g_tx_buf, "@SIG,off,fmt=off,fs=48000,center=0,bw=0,draft=0\n") == 0);
    assert(tef_get_state()->demod == TEF_DEMOD_USB);
    assert(tef_get_state()->freq_hz == 100000UL);
    assert(tef_get_state()->bw_hz == 2400UL);
    /* Layer A T exiting @SIG broadcasts @SIG,off to ext-enabled session */
    cdc_feed_and_run("@SIG,if,12\n");
    assert(tef_get_state()->iq_active);
    cdc_feed_and_run("T97500\n");
    assert(strstr(g_tx_buf, "@SIG,off,fmt=off,fs=48000,center=0,bw=0,draft=0\n") != NULL);
    assert(strstr(g_tx_buf, "T97500,10\n") != NULL);
    /* Exact x/X check rejects trailing garbage */
    cdc_feed_and_run("xyz\n");
    assert(g_tx_buf[0] == '\0');
    cdc_feed_and_run("@TUNE,7050000\n");
    cdc_feed_and_run("@MODE,am\n");

    /* Blank line cancels active scan silently and restores tuner state */
    cdc_feed_and_run("@MODE,wfm\n");
    cdc_feed_and_run("@TUNE,98500000\n");
    cdc_feed_and_run("Sa87500\n");
    cdc_feed_and_run("Sb108000\n");
    cdc_feed_and_run("Sc100\n");
    cdc_feed_and_run("S\n");
    assert(g_tx_buf[0] == 'U');
    cdc_feed_and_run("\n");
    assert(g_tx_buf[0] == '\0');
    assert(tef_get_state()->freq_hz == 98500000UL);
    printf("[PASS] Layer A fixes, retired cmds, >=128B line_too_long, unlocked @TUNE, @BW CW, blank cancel\n");

#if TEF_CHIP_V102
    boot_sim_chip(1U, 2U);
    cdc_feed_and_run("@CAP\n");
    assert(strstr(g_tx_buf, "@CAP,proto=1,fw=3.0.0-stm32,board=stm32f072c8,chip=TEF6686,patch=102,rtc=none\n") != NULL);
    assert(strstr(g_tx_buf, "paths=af|if|iq,disc=,iq_modes=mem,sig_bw=12|17,iq_draft=1\n") != NULL);
    assert(strstr(g_tx_buf, "@CAP,END\n") != NULL);

    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, "@INFO,band=SW,mode=am,freq=7050000,bw=") != NULL);
    assert(strstr(g_tx_buf, ",sig=off,fmt=off,draft=0,stage=7\n") != NULL);

    cdc_feed_and_run("@DIAG\n");
    assert(strstr(g_tx_buf, ",det=V102,") != NULL);
#if TEF_PATCH_AUTO
    assert(strstr(g_tx_buf, ",exp=AUTO,") != NULL);
#else
    assert(strstr(g_tx_buf, ",exp=V102,") != NULL);
#endif

    /* @DIAG,mem read/write (addr hex, value decimal or 0x hex) + @DIAG,memq snapshot */
    cdc_feed_and_run("@DIAG,mem,1EE2\n");
    assert(strcmp(g_tx_buf, "@DIAG,mem=1EE2:0000\n") == 0);
    cdc_feed_and_run("@DIAG,mem,1EE4,128\n");
    assert(strcmp(g_tx_buf, "@DIAG,mem=1EE4:0080\n") == 0);
    assert(g_mem[0x1EE4] == 0x0080U);
    cdc_feed_and_run("@DIAG,mem,1EE4,0x2A\n");
    assert(strcmp(g_tx_buf, "@DIAG,mem=1EE4:002A\n") == 0);
    cdc_feed_and_run("@DIAG,mem,1EE4\n");
    assert(strcmp(g_tx_buf, "@DIAG,mem=1EE4:002A\n") == 0);
    cdc_feed_and_run("@DIAG,memq\n");
    assert(strcmp(g_tx_buf,
                  "@DIAG,memq,1EE2=0000,1EE4=002A,1EF0=0000,1EF1=0000,mode=off,armed=0,slot=0000\n") == 0);
    cdc_feed_and_run("@DIAG,mem,12345\n");
    assert(strcmp(g_tx_buf, "@ERR,arg\n") == 0);
    cdc_feed_and_run("@DIAG,mem,1EE4,70000\n");
    assert(strcmp(g_tx_buf, "@ERR,arg\n") == 0);
    cdc_feed_and_run("@DIAG,bogus\n");
    assert(strcmp(g_tx_buf, "@ERR,arg\n") == 0);

    /* Non-memory IQ modes must keep unity audio gain. */
    assert(!g_i2s_iq_mem_gain);
    /* V102 @SIG,if (omit bw => chip max 17 kHz; explicit 12 kHz) */
    cdc_feed_and_run("@SIG,if\n");
    assert(!g_i2s_iq_mem_gain);
    assert(strcmp(g_tx_buf, "@SIG,if,fmt=real_if,fs=48000,center=12000,bw=17000,draft=0\n") == 0);
    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, ",sig=if,fmt=real_if,draft=0,stage=7\n") != NULL);

    /* All non-raw-control @ commands rejected with @ERR,state while @SIG is active */
    cdc_feed_and_run("@BAND,FM\n");
    assert(strcmp(g_tx_buf, "@ERR,state\n") == 0);
    cdc_feed_and_run("@TUNE,7100000\n");
    assert(strcmp(g_tx_buf, "@ERR,state\n") == 0);
    cdc_feed_and_run("@BW,4000\n");
    assert(strcmp(g_tx_buf, "@ERR,state\n") == 0);
    cdc_feed_and_run("@OPT,ssb_agc,fast\n");
    assert(strcmp(g_tx_buf, "@ERR,state\n") == 0);
    cdc_feed_and_run("@OPT,sam_side,usb\n");
    assert(strcmp(g_tx_buf, "@ERR,state\n") == 0);
    /* Unknown/retired commands still return @ERR,unknown during @SIG */
    cdc_feed_and_run("@IQ,off\n");
    assert(strcmp(g_tx_buf, "@ERR,arg,usage=@IQ,<read|stream|stop>[,<pairs|blocks>]\n") == 0);
    /* Active @SIG bandwidth remains intact in @INFO */
    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, ",bw=17000,sig=if,fmt=real_if,draft=0,stage=7\n") != NULL);

    cdc_feed_and_run("@SIG,if,12\n");
    assert(strcmp(g_tx_buf, "@SIG,if,fmt=real_if,fs=48000,center=12000,bw=12000,draft=0\n") == 0);
    cdc_feed_and_run("@SIG,if,99\n");
    assert(strcmp(g_tx_buf, "@ERR,range\n") == 0);
    cdc_feed_and_run("@SIG,iq,offset8\n");
    assert(strcmp(g_tx_buf, "@ERR,unsupported,chip\n") == 0);
    cdc_feed_and_run("@SIG,iq,mem,12\n");
    assert(strcmp(g_tx_buf, "@ERR,arg\n") == 0);
    assert(!g_i2s_iq_mem_gain);
    cdc_feed_and_run("@SIG,iq,mem\n");
    assert(strcmp(g_tx_buf, "@SIG,iq,mem,tap=i2s_mem,fmt=complex_iq,fs=48000,center=0,bw=40000,draft=1\n") == 0);
    assert(g_i2s_iq_mem_gain);
    assert(g_mem[0x0751] == 0x1EF0U && g_mem[0x0752] == 0x1EF1U);
    cdc_feed_and_run("@DIAG,memq\n");
    assert(strcmp(g_tx_buf,
                  "@DIAG,memq,1EE2=0000,1EE4=0000,1EF0=0000,1EF1=0000,mode=mem,armed=1,slot=0EC4\n") == 0);
    cdc_feed_and_run("@DIAG,mem,1EE4,2\n");
    assert(strcmp(g_tx_buf, "@DIAG,mem=1EE4:0002\n") == 0);
    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, ",sig=iq,fmt=complex_iq,draft=1,stage=7\n") != NULL);
    cdc_feed_and_run("@SIG,off\n");
    assert(strcmp(g_tx_buf, "@SIG,off,fmt=off,fs=48000,center=0,bw=0,draft=0\n") == 0);
    assert(!g_i2s_iq_mem_gain);
    /* Layer A T exit from @SIG,iq,mem must also restore unity gain */
    cdc_feed_and_run("@SIG,iq,mem\n");
    assert(g_i2s_iq_mem_gain);
    cdc_feed_and_run("T7050\n");
    assert(!g_i2s_iq_mem_gain);
    assert(tef_get_state()->freq_hz == 7050000UL);

    /* P1-1 regression (V102 hot-switch failure rollback): inject write_mem failure on CELL_SHIFT (0x07F9) */
    g_sim_fail_mem_addr = 0x07F9U;
    g_sim_fail_mem_once = true;
    cdc_feed_and_run("@SIG,if,12\n");
    assert(strcmp(g_tx_buf, "@ERR,failed,hw\n") == 0);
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
    assert(strstr(g_tx_buf, ",sig=off,fmt=off,draft=0,stage=7\n") != NULL);

    /* Re-enter @SIG,if and exit cleanly via @SIG,off */
    cdc_feed_and_run("@SIG,if,12\n");
    assert(strcmp(g_tx_buf, "@SIG,if,fmt=real_if,fs=48000,center=12000,bw=12000,draft=0\n") == 0);
    cdc_feed_and_run("@SIG,off\n");
    assert(strcmp(g_tx_buf, "@SIG,off,fmt=off,fs=48000,center=0,bw=0,draft=0\n") == 0);

    /* Non-AM band guard returns @ERR,band,iq_am_band_only */
    cdc_feed_and_run("@BAND,FM\n");
    cdc_feed_and_run("@SIG,if\n");
    assert(strcmp(g_tx_buf, "@ERR,band,iq_am_band_only\n") == 0);
    cdc_feed_and_run("@SIG,iq,mem\n");
    assert(strcmp(g_tx_buf, "@ERR,band,iq_memory_not_fm\n") == 0);
    printf("[PASS] V102 5-line @CAP, dynamic @INFO, @SIG,if, @TUNE state guard, and rollback\n");
#endif

#if TEF_CHIP_V205
    boot_sim_chip(2U, 5U);
    cdc_feed_and_run("@CAP\n");
    assert(strstr(g_tx_buf, "@CAP,proto=1,fw=3.0.0-stm32,board=stm32f072c8,chip=TEF6686,patch=205,rtc=none\n") != NULL);
    assert(strstr(g_tx_buf, "paths=af|if|iq,disc=,iq_modes=mem|zero_if|offset6|offset8|offset12,sig_bw=12|17,iq_draft=1\n") != NULL);
    assert(strstr(g_tx_buf, "@CAP,END\n") != NULL);

    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, "@INFO,band=SW,mode=am,freq=7050000,bw=") != NULL);
    assert(strstr(g_tx_buf, ",sig=off,fmt=off,draft=0,stage=7\n") != NULL);

    cdc_feed_and_run("@DIAG\n");
    assert(strstr(g_tx_buf, ",det=V205,") != NULL);
#if TEF_PATCH_AUTO
    assert(strstr(g_tx_buf, ",exp=AUTO,") != NULL);
#else
    assert(strstr(g_tx_buf, ",exp=V205,") != NULL);
#endif

    /* V205 @SIG,iq (omit bw => chip max 17 kHz; explicit 12 kHz; zero_if/offset6/offset8/offset12) */
    cdc_feed_and_run("@SIG,iq,offset8\n");
    assert(strcmp(g_tx_buf, "@SIG,iq,offset8,fmt=complex_iq,fs=48000,center=8000,bw=17000,draft=1\n") == 0);
    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, ",bw=17000,sig=iq,fmt=complex_iq,draft=1,stage=7\n") != NULL);

    cdc_feed_and_run("@SIG,iq,offset6,12\n");
    assert(strcmp(g_tx_buf, "@SIG,iq,offset6,fmt=complex_iq,fs=48000,center=6000,bw=12000,draft=1\n") == 0);
    cdc_feed_and_run("@SIG,iq,offset12,12\n");
    assert(strcmp(g_tx_buf, "@SIG,iq,offset12,fmt=complex_iq,fs=48000,center=12000,bw=12000,draft=1\n") == 0);
    cdc_feed_and_run("@SIG,iq,zero_if,17\n");
    assert(strcmp(g_tx_buf, "@SIG,iq,zero_if,fmt=complex_iq,fs=48000,center=0,bw=17000,draft=1\n") == 0);
    cdc_feed_and_run("@SIG,iq,mem\n");
    assert(strcmp(g_tx_buf, "@SIG,iq,mem,tap=i2s_mem,fmt=complex_iq,fs=48000,center=0,bw=40000,draft=1\n") == 0);
    assert(g_mem[0x18FC] == 0x1EF0U && g_mem[0x18FD] == 0x1EF1U);
    assert(g_i2s_iq_mem_gain);
    /* Hot-switch from memory IQ to another IQ mode must restore unity gain */
    cdc_feed_and_run("@SIG,iq,offset8\n");
    assert(strcmp(g_tx_buf, "@SIG,iq,offset8,fmt=complex_iq,fs=48000,center=8000,bw=17000,draft=1\n") == 0);
    assert(!g_i2s_iq_mem_gain);
    cdc_feed_and_run("@SIG,iq,mem\n");
    assert(strcmp(g_tx_buf, "@SIG,iq,mem,tap=i2s_mem,fmt=complex_iq,fs=48000,center=0,bw=40000,draft=1\n") == 0);
    assert(g_i2s_iq_mem_gain);
    cdc_feed_and_run("@SIG,off\n");
    assert(strcmp(g_tx_buf, "@SIG,off,fmt=off,fs=48000,center=0,bw=0,draft=0\n") == 0);
    assert(!g_i2s_iq_mem_gain);

    /* Explicit @SIG,if stays real_if, draft=0 even on V205 */
    cdc_feed_and_run("@SIG,if,12\n");
    assert(strcmp(g_tx_buf, "@SIG,if,fmt=real_if,fs=48000,center=12000,bw=12000,draft=0\n") == 0);
    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, ",bw=12000,sig=if,fmt=real_if,draft=0,stage=7\n") != NULL);

    /* All non-raw-control @ commands rejected with @ERR,state while @SIG is active */
    cdc_feed_and_run("@BAND,FM\n");
    assert(strcmp(g_tx_buf, "@ERR,state\n") == 0);
    cdc_feed_and_run("@TUNE,7100000\n");
    assert(strcmp(g_tx_buf, "@ERR,state\n") == 0);
    cdc_feed_and_run("@BW,4000\n");
    assert(strcmp(g_tx_buf, "@ERR,state\n") == 0);
    cdc_feed_and_run("@OPT,ssb_agc,fast\n");
    assert(strcmp(g_tx_buf, "@ERR,state\n") == 0);
    cdc_feed_and_run("@OPT,sam_side,usb\n");
    assert(strcmp(g_tx_buf, "@ERR,state\n") == 0);
    /* Active @SIG bandwidth remains intact in @INFO */
    cdc_feed_and_run("@INFO\n");
    assert(strstr(g_tx_buf, ",bw=12000,sig=if,fmt=real_if,draft=0,stage=7\n") != NULL);

    /* V205 stereo @SIG,iq failure rollback (patch stream fail) */
    g_sim_fail_patch_streams = 2U;
    cdc_feed_and_run("@SIG,iq,offset8\n");
    assert(strcmp(g_tx_buf, "@ERR,failed,hw\n") == 0);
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
    assert(strstr(g_tx_buf, ",sig=off,fmt=off,draft=0,stage=7\n") != NULL);
    cdc_feed_and_run("@SIG,off\n");
    assert(strcmp(g_tx_buf, "@SIG,off,fmt=off,fs=48000,center=0,bw=0,draft=0\n") == 0);

    /* @MODE exits @SIG cleanly before switching demod */
    cdc_feed_and_run("@SIG,iq,offset8\n");
    assert(strcmp(g_tx_buf, "@SIG,iq,offset8,fmt=complex_iq,fs=48000,center=8000,bw=17000,draft=1\n") == 0);
    cdc_feed_and_run("@MODE,am\n");
    assert(strcmp(g_tx_buf, "@MODE,am\n") == 0);
    assert(!tef_get_state()->iq_active);

    /* P1-2: direct tef_iq_enter_auto() stereo->lowif12 safe fallback on V205 */
    g_sim_fail_mem_addr = 0x17B9U;
    g_sim_fail_mem_once = true;
    assert(tef_iq_enter_auto(0U));
    assert(tef_get_state()->iq_active);
    assert(tef_get_state()->iq_mode == TEF_IQ_LOWIF12);
    assert(!tef_get_state()->iq_draft);
    assert(tef_iq_exit());
    printf("[PASS] V205 5-line @CAP, dynamic @INFO, @SIG,if/iq, @TUNE state guard, and rollback\n");
#endif
}

static void test_board_config(void)
{
#if TEF_BOARD_FMDX
    assert(TEF_BOARD_DIY_C8T6 == 0);
    assert(TEF_BOARD_FMDX == 1);
    assert(TEF_I2C_PINS_PB8_PB9 == 1 && TEF_I2C_PINS_PB6_PB7 == 0);
    assert(TEF_I2C_SCL_PIN == 8U && TEF_I2C_SDA_PIN == 9U);
    assert(strcmp(TEF_I2C_PINS_NAME, "PB8/PB9") == 0);
    assert(TEF_I2C_CLOCK_HZ == 400000UL);
    assert(TEF_REF_CLOCK_HZ == 55466670UL);
    assert(TEF_BOARD_HAS_LEDS == 1);
    assert(TEF_ANTENNA_COUNT >= 1 && TEF_ANTENNA_COUNT <= 2);
    printf("[PASS] FMDX board config: PB8/PB9 400 kHz, 55.46667 MHz, LEDs, ant=%u\n",
           (unsigned)TEF_ANTENNA_COUNT);
#else
    assert(TEF_BOARD_DIY_C8T6 == 1);
    assert(TEF_BOARD_FMDX == 0);
    assert(TEF_I2C_PINS_PB6_PB7 == 1 && TEF_I2C_PINS_PB8_PB9 == 0);
    assert(TEF_I2C_SCL_PIN == 6U && TEF_I2C_SDA_PIN == 7U);
    assert(strcmp(TEF_I2C_PINS_NAME, "PB6/PB7") == 0);
    assert(TEF_I2C_CLOCK_HZ == 100000UL);
    assert(TEF_REF_CLOCK_HZ == 9216000UL);
    assert(TEF_BOARD_HAS_LEDS == 0);
    assert(TEF_ANTENNA_COUNT == 4);
    printf("[PASS] DIY C8T6 board config: PB6/PB7 100 kHz, 9.216 MHz\n");
#endif
}

#if TEF_BOARD_FMDX
static void test_fmdx_board(void)
{
    mock_gpio_reset();
    boot_sim_chip(2U, 5U);
    assert(stm32_antenna_count() == (uint8_t)TEF_ANTENNA_COUNT);
    assert(g_sim_ref_clk_writes >= 1U);
    assert(g_sim_ref_clk_hz == 55466670UL);
    assert(g_mock_pb6_init_count >= 1U);
    assert(g_mock_pb6_level == false);
    assert(stm32_antenna_current() == 0U);

    cdc_feed_and_run("@CAP\n");
    assert(strstr(g_tx_buf, "@CAP,proto=1,fw=3.0.0-stm32,board=stm32f072c8,chip=TEF6686,patch=") != NULL);
    assert(strstr(g_tx_buf, ",feat=cw_narrow|dsp_ring_iq,board_id=fmdx,antennas=") != NULL);
    assert(strlen(g_tx_buf) < 512U);

    cdc_feed_and_run("@DIAG\n");
    assert(strstr(g_tx_buf, "@DIAG,board=fmdx,") != NULL);
    assert(strstr(g_tx_buf, ",i2c_clk=400000,") != NULL);
    assert(strstr(g_tx_buf, ",i2c_pins=PB8/PB9,") != NULL);
    assert(strstr(g_tx_buf, ",ref=55466670,ant=0,cnt=") != NULL);
    assert(strlen(g_tx_buf) < 512U);

#if TEF_ANTENNA_COUNT > 1
    cdc_feed_and_run("@MODE,wfm\n");
    uint32_t rds0 = g_sim_rds_reset_count;
    uint32_t writes0 = g_mock_pb6_write_count;
    g_last_delay_ms = 0;
    cdc_feed_and_run("Z1\n");
    assert(strcmp(g_tx_buf, "Z1\n") == 0);
    assert(g_mock_pb6_level == true);
    assert(stm32_antenna_current() == 1U);
    assert(g_last_delay_ms == 50UL);
    assert(g_mock_pb6_write_count == writes0 + 1U);
    assert(g_sim_rds_reset_count == rds0 + 1U);

    /* x handshake reports current Z1 */
    cdc_feed_and_run("x\n");
    assert(strstr(g_tx_buf, "\nOK\nT") != NULL);
    assert(strstr(g_tx_buf, "Z1\n") != NULL);

    /* Z0 switches back low and clears RDS again */
    rds0 = g_sim_rds_reset_count;
    cdc_feed_and_run("Z0\n");
    assert(strcmp(g_tx_buf, "Z0\n") == 0);
    assert(g_mock_pb6_level == false);
    assert(stm32_antenna_current() == 0U);
    assert(g_sim_rds_reset_count == rds0 + 1U);
    cdc_feed_and_run("x\n");
    assert(strstr(g_tx_buf, "Z0\n") != NULL);

    /* Z>=2 and malformed Z rejected without touching PB6/state/RDS */
    cdc_feed_and_run("Z1\n");
    writes0 = g_mock_pb6_write_count;
    rds0 = g_sim_rds_reset_count;
    cdc_feed_and_run("Z2\n");
    assert(g_tx_buf[0] == '\0');
    assert(g_mock_pb6_level == true);
    assert(stm32_antenna_current() == 1U);
    assert(g_mock_pb6_write_count == writes0);
    assert(g_sim_rds_reset_count == rds0);
    cdc_feed_and_run("Z10\n");
    assert(g_tx_buf[0] == '\0');
    cdc_feed_and_run("Z-1\n");
    assert(g_tx_buf[0] == '\0');
    cdc_feed_and_run("Z\n");
    assert(g_tx_buf[0] == '\0');
    assert(g_mock_pb6_level == true);
    assert(stm32_antenna_current() == 1U);

    /* Sz1 sweep temporarily switches to ant 1 and restores ant 0 at end */
    cdc_feed_and_run("Z0\n");
    cdc_feed_and_run("Sa95000\n");
    cdc_feed_and_run("Sb97000\n");
    cdc_feed_and_run("Sc1000\n");
    cdc_feed_and_run("Sz1\n");
    assert(stm32_antenna_current() == 0U);
    assert(g_mock_pb6_level == false);
    cdc_feed_and_run("S\n");
    assert(g_tx_buf[0] == 'U');
    assert(g_mock_pb6_level == true);
    int guard = 0;
    while (g_mock_pb6_level && guard < 20) {
        g_now_ms += 100UL;
        cdc_feed_and_run("");
        guard++;
    }
    assert(!g_mock_pb6_level);
    assert(stm32_antenna_current() == 0U);

    /* Blank-line cancel during scan also restores original antenna */
    cdc_feed_and_run("S\n");
    assert(g_mock_pb6_level == true);
    cdc_feed_and_run("\n");
    assert(g_tx_buf[0] == '\0');
    assert(!g_mock_pb6_level);
    assert(stm32_antenna_current() == 0U);

    /* Scan started while ant 1 is active with Sz0 restores ant 1 afterwards */
    cdc_feed_and_run("Z1\n");
    assert(g_mock_pb6_level == true);
    cdc_feed_and_run("Sz0\n");
    cdc_feed_and_run("S\n");
    assert(!g_mock_pb6_level);
    guard = 0;
    while (!g_mock_pb6_level && guard < 20) {
        g_now_ms += 100UL;
        cdc_feed_and_run("");
        guard++;
    }
    assert(g_mock_pb6_level == true);
    assert(stm32_antenna_current() == 1U);
    printf("[PASS] FMDX dual-antenna PB6 Z0/Z1 switch, RDS clear, Z2 reject, x Z echo, Sz restore\n");
#else
    /* TEF_ANTENNA_COUNT=1: single-antenna Lite behavior, PB6 untouched by Z */
    g_last_delay_ms = 0;
    cdc_feed_and_run("Z0\n");
    assert(strcmp(g_tx_buf, "Z0\n") == 0);
    assert(g_mock_pb6_level == false);
    assert(stm32_antenna_current() == 0U);
    assert(g_mock_pb6_write_count == 0U);
    assert(g_last_delay_ms == 0UL);
    cdc_feed_and_run("Z1\n");
    assert(g_tx_buf[0] == '\0');
    assert(g_mock_pb6_level == false);
    assert(g_mock_pb6_write_count == 0U);
    cdc_feed_and_run("x\n");
    assert(strstr(g_tx_buf, "\nOK\nT") != NULL);
    assert(strstr(g_tx_buf, "Z0\n") != NULL);
    cdc_feed_and_run("@DIAG\n");
    assert(strstr(g_tx_buf, ",ref=55466670,ant=0,cnt=1,") != NULL);
    cdc_feed_and_run("Sa95000\n");
    cdc_feed_and_run("Sb97000\n");
    cdc_feed_and_run("Sc1000\n");
    cdc_feed_and_run("Sz1\n");
    cdc_feed_and_run("Sz0\n");
    cdc_feed_and_run("S\n");
    assert(g_tx_buf[0] == 'U');
    assert(g_mock_pb6_level == false);
    assert(g_mock_pb6_write_count == 0U);
    cdc_feed_and_run("\n");
    assert(stm32_antenna_current() == 0U);
    printf("[PASS] FMDX single-antenna (TEF_ANTENNA_COUNT=1) Z0 echo, Z1 reject, no GPIO writes\n");
#endif
}
#endif

static void sim_set_quality(bool stereo, int16_t level, uint16_t noise,
                            uint16_t wam, int16_t offset)
{
    g_sim_qual_valid = true;
    g_sim_qual_raw[0] = 0x0001U;
    g_sim_qual_raw[1] = (uint16_t)level;
    g_sim_qual_raw[2] = noise;
    g_sim_qual_raw[3] = wam;
    g_sim_qual_raw[4] = (uint16_t)offset;
    g_sim_qual_raw[5] = 2360U;
    g_sim_qual_raw[6] = 0U;
    g_sim_signal_valid = true;
    g_sim_signal_raw = stereo ? 0x8000U : 0x0000U;
}

static void loop_push_after(uint32_t delta_ms)
{
    g_now_ms += delta_ms;
    g_now_us += delta_ms * 1000UL;
    cdc_reset();
    xdr_proto_loop();
}

static void boot_test_chip(void)
{
#if TEF_CHIP_V102
    boot_sim_chip(1U, 2U);
#else
    boot_sim_chip(2U, 5U);
#endif
}

static size_t count_substr(const char *hay, const char *needle)
{
    size_t n = 0;
    const char *p = hay;
    size_t len = strlen(needle);
    while ((p = strstr(p, needle)) != NULL) {
        n++;
        p += len;
    }
    return n;
}

static void test_ring_iq_for_chip(uint8_t hw, uint8_t sw)
{
    boot_sim_chip(hw, sw);
    g_sim_ring_snapshot = true;
    cdc_feed_and_run("@CAP\n");
    assert(strstr(g_tx_buf, ",feat=cw_narrow|dsp_ring_iq,") != NULL);
    assert(tef_get_state()->demod == TEF_DEMOD_AM);
    assert(tef_get_state()->freq_hz == 7050000UL);

    /* 参数与错误契约（与 ESP32 对齐） */
    cdc_feed_and_run("@IQ\n");
    assert(strcmp(g_tx_buf, "@ERR,arg,usage=@IQ,<read|stream|stop>[,<pairs|blocks>]\n") == 0);
    cdc_feed_and_run("@IQ,read,0\n");
    assert(strcmp(g_tx_buf, "@ERR,range\n") == 0);
    cdc_feed_and_run("@IQ,read,129\n");
    assert(strcmp(g_tx_buf, "@ERR,range\n") == 0);
    cdc_feed_and_run("@IQ,stream,65\n");
    assert(strcmp(g_tx_buf, "@ERR,range\n") == 0);
    cdc_feed_and_run("@IQ,stream,abc\n");
    assert(strcmp(g_tx_buf, "@ERR,range\n") == 0);
    cdc_feed_and_run("@IQ,read,1,2\n");
    assert(strcmp(g_tx_buf, "@ERR,arg\n") == 0);
    cdc_feed_and_run("@IQ,stop,1\n");
    assert(strcmp(g_tx_buf, "@ERR,arg\n") == 0);

    /* WFM/FM 拒绝 */
    cdc_feed_and_run("@MODE,wfm\n");
    assert(strcmp(g_tx_buf, "@MODE,wfm\n") == 0);
    cdc_feed_and_run("@IQ,read\n");
    assert(strcmp(g_tx_buf, "@ERR,state,dsp_ring_iq_requires_non_wfm\n") == 0);
    cdc_feed_and_run("@IQ,stream,1\n");
    assert(strcmp(g_tx_buf, "@ERR,state,dsp_ring_iq_requires_non_wfm\n") == 0);
    cdc_feed_and_run("@MODE,am\n");
    cdc_feed_and_run("@TUNE,7050000\n");
    assert(tef_get_state()->freq_hz == 7050000UL);

    /* @SIG 互斥 */
    cdc_feed_and_run("@SIG,iq,mem\n");
    assert(strcmp(g_tx_buf, "@SIG,iq,mem,tap=i2s_mem,fmt=complex_iq,fs=48000,center=0,bw=40000,draft=1\n") == 0);
    cdc_feed_and_run("@IQ,read\n");
    assert(strcmp(g_tx_buf, "@ERR,state,dsp_ring_iq_raw_active\n") == 0);
    cdc_feed_and_run("@IQ,stream,1\n");
    assert(strcmp(g_tx_buf, "@ERR,state,dsp_ring_iq_raw_active\n") == 0);
    cdc_feed_and_run("@IQ,stop\n");
    assert(strcmp(g_tx_buf, "@ERR,state,dsp_ring_iq_raw_active\n") == 0);
    cdc_feed_and_run("@SIG,off\n");
    assert(strcmp(g_tx_buf, "@SIG,off,fmt=off,fs=48000,center=0,bw=0,draft=0\n") == 0);
    assert(!g_i2s_iq_mem_gain);

    /* 快照 @IQ,read,3：meta + 1 行 data（3 对）+ END，seq=1 */
    cdc_feed_and_run("@IQ,read,3\n");
    assert(strncmp(g_tx_buf,
        "@IQ,meta,seq=1,tap=dsp_ring,mode=snapshot,pairs=3,fs=40625,center=7050000,inverted=1\n"
        "@IQ,data,1,0,", 98) == 0);
    assert(strstr(g_tx_buf, "@IQ,END,1\n") != NULL);
    assert(count_substr(g_tx_buf, "@IQ,data,") == 1U);
    {
        const char *data = strstr(g_tx_buf, "@IQ,data,1,0,");
        assert(data != NULL);
        data += strlen("@IQ,data,1,0,");
        const char *nl = strchr(data, '\n');
        assert(nl != NULL && (size_t)(nl - data) == 24U);
    }
    assert(tef_get_state()->iq_active == false);
    assert((tef_get_state()->patch_variant & TEF_PATCH_LIVE) != 0);
    assert(tef_dsp_ring_iq_active());
    assert(!g_i2s_iq_mem_gain);
#if TEF_CHIP_V205
    if (hw == 2U && sw == 5U) {
        assert(g_mem[0x1923U] == 0x63A7U);
        assert(g_mem[0x18FCU] != 0x1EF0U && g_mem[0x18FDU] != 0x1EF1U);
        cdc_feed_and_run("@DIAG,memq\n");
        assert(strstr(g_tx_buf, "mode=off,armed=1,slot=0ED1\n") != NULL);
    }
#endif
#if TEF_CHIP_V102
    if (hw == 1U && sw == 2U) {
        assert(g_mem[0x0751U] != 0x1EF0U && g_mem[0x0752U] != 0x1EF1U);
        cdc_feed_and_run("@DIAG,memq\n");
        assert(strstr(g_tx_buf, "mode=off,armed=1,slot=0EC4\n") != NULL);
    }
#endif

    /* 完整 128 对快照：8 行 data chunk 0..7，seq 递增 */
    cdc_feed_and_run("@IQ,read\n");
    assert(strstr(g_tx_buf, "@IQ,meta,seq=2,tap=dsp_ring,mode=snapshot,pairs=128,fs=40625,center=7050000,inverted=1\n") != NULL);
    assert(count_substr(g_tx_buf, "@IQ,data,2,") == 8U);
    assert(strstr(g_tx_buf, "@IQ,data,2,7,") != NULL);
    assert(strstr(g_tx_buf, "@IQ,END,2\n") != NULL);
    {
        const char *last = strstr(g_tx_buf, "@IQ,END,2\n") + strlen("@IQ,END,2\n");
        assert(*last == '\0');
    }

    /* 流式 2 块 + stream,end 汇总 */
    cdc_feed_and_run("@IQ,stream,2\n");
    assert(strstr(g_tx_buf, "@IQ,stream,end,ok=2,failed=0,") != NULL);
    assert(strstr(g_tx_buf, ",blocks=2\n") != NULL);
    assert(count_substr(g_tx_buf, "@IQ,meta,seq=") == 2U);
    assert(count_substr(g_tx_buf, ",tap=dsp_ring,mode=stream,block=0,blocks=2,t_ms=") == 1U);
    assert(count_substr(g_tx_buf, ",tap=dsp_ring,mode=stream,block=1,blocks=2,t_ms=") == 1U);
    assert(count_substr(g_tx_buf, "@IQ,data,") == 16U);
    assert(count_substr(g_tx_buf, "@IQ,END,") == 2U);
    assert(count_substr(g_tx_buf, ",pairs=128,fs=40625,center=7050000,inverted=1\n") == 2U);

    /* @IQ,stop 恢复普通监听补丁与状态 */
    cdc_feed_and_run("@IQ,stop\n");
    assert(strcmp(g_tx_buf, "@IQ,stop\n") == 0);
    assert(!tef_dsp_ring_iq_active());
    assert((tef_get_state()->patch_variant & TEF_PATCH_LIVE) == 0);
    assert(tef_get_state()->freq_hz == 7050000UL);
    assert(tef_get_state()->demod == TEF_DEMOD_AM);
    assert(!g_i2s_iq_mem_gain);
#if TEF_CHIP_V205
    if (hw == 2U && sw == 5U) {
        assert(g_mem[0x1923U] == 0x0000U);
    }
#endif
    cdc_feed_and_run("@DIAG,memq\n");
    assert(strstr(g_tx_buf, "armed=0,") != NULL);

    /* 流式进行中收到 @IQ,stop：立即中止并恢复 */
    cdc_feed_and_run("@IQ,stream,4\n@IQ,stop\n");
    assert(strstr(g_tx_buf, "@IQ,stream,end,ok=0,failed=0,") != NULL);
    assert(strstr(g_tx_buf, ",blocks=4\n") != NULL);
    assert(strstr(g_tx_buf, "@IQ,stop\n") != NULL);
    assert(!tef_dsp_ring_iq_active());
    assert((tef_get_state()->patch_variant & TEF_PATCH_LIVE) == 0);

    /* 切波段/调谐命令自动退出 LIVE 补丁 */
    cdc_feed_and_run("@IQ,stream,1\n");
    assert(tef_dsp_ring_iq_active());
    cdc_feed_and_run("T7100\n");
    assert(!tef_dsp_ring_iq_active());
    assert((tef_get_state()->patch_variant & TEF_PATCH_LIVE) == 0);
    assert(tef_get_state()->freq_hz == 7100000UL);

    /* 切 @SIG 自动退出 LIVE 补丁，退出后音频增益/模式干净 */
    cdc_feed_and_run("@IQ,read,2\n");
    assert(tef_dsp_ring_iq_active());
    cdc_feed_and_run("@SIG,if,12\n");
    assert(strcmp(g_tx_buf, "@SIG,if,fmt=real_if,fs=48000,center=12000,bw=12000,draft=0\n") == 0);
    assert(!tef_dsp_ring_iq_active());
    assert(tef_get_state()->iq_active);
    cdc_feed_and_run("@SIG,off\n");
    assert(strcmp(g_tx_buf, "@SIG,off,fmt=off,fs=48000,center=0,bw=0,draft=0\n") == 0);
    assert(!tef_get_state()->iq_active);
    assert(tef_get_state()->freq_hz == 7100000UL);
    assert(!g_i2s_iq_mem_gain);

    /* 切 WFM 自动退出 LIVE 补丁 */
    cdc_feed_and_run("@IQ,read,2\n");
    assert(tef_dsp_ring_iq_active());
    cdc_feed_and_run("@MODE,wfm\n");
    assert(strcmp(g_tx_buf, "@MODE,wfm\n") == 0);
    assert(!tef_dsp_ring_iq_active());
    assert((tef_get_state()->patch_variant & TEF_PATCH_LIVE) == 0);
    assert(tef_get_state()->demod == TEF_DEMOD_WFM);
    cdc_feed_and_run("@MODE,am\n");
    cdc_feed_and_run("@TUNE,7050000\n");

    /* 零回归：@SIG,iq,mem 仍可进入并回显 tap=i2s_mem */
    cdc_feed_and_run("@SIG,iq,mem\n");
    assert(strcmp(g_tx_buf, "@SIG,iq,mem,tap=i2s_mem,fmt=complex_iq,fs=48000,center=0,bw=40000,draft=1\n") == 0);
    cdc_feed_and_run("@SIG,off\n");
    assert(strcmp(g_tx_buf, "@SIG,off,fmt=off,fs=48000,center=0,bw=0,draft=0\n") == 0);
    assert(!g_i2s_iq_mem_gain);
    printf("[PASS] DSP Ring IQ @IQ read/stream/stop, WFM reject, @SIG mutual exclusion, @CAP feat (hw=%u sw=%u)\n",
           (unsigned)hw, (unsigned)sw);
}

static void test_dsp_ring_iq(void)
{
#if TEF_CHIP_V102
    test_ring_iq_for_chip(1U, 2U);
#endif
#if TEF_CHIP_V205
    test_ring_iq_for_chip(2U, 5U);
#endif
}

static void test_fmdx_compat_fixes(void)
{
    /* 1) RDS: err_a==3 过滤；同 PI 连续多组均输出 P+R */
    boot_test_chip();
    cdc_feed_and_run("T87500\n");
    assert(tef_get_state()->demod == TEF_DEMOD_WFM);
    g_sim_rds_valid = true;
    g_sim_rds_raw[0] = 0x8000U;
    g_sim_rds_raw[1] = 0x1234U;
    g_sim_rds_raw[2] = 0x0101U;
    g_sim_rds_raw[3] = 0x2222U;
    g_sim_rds_raw[4] = 0x3333U;
    g_sim_rds_raw[5] = 0xC000U; /* err_a == 3，不可纠正 */
    loop_push_after(50);
    assert(strstr(g_tx_buf, "P1234") == NULL);
    assert(strstr(g_tx_buf, "R0101") == NULL);
    g_sim_rds_raw[5] = 0x0000U;
    loop_push_after(50);
    assert(strstr(g_tx_buf, "P1234\nR01012222333300\n") != NULL);
    g_sim_rds_raw[2] = 0x0102U;
    loop_push_after(50);
    assert(strstr(g_tx_buf, "P1234\nR01022222333300\n") != NULL);
    g_sim_rds_valid = false;

    /* 2) 切波段记忆上次 FM/AM 频率；T 调谐后 V0 重置硬件衰减 */
    boot_test_chip();
    xdr_proto_init();
    cdc_feed_and_run("T98500\n");
    assert(tef_get_state()->demod == TEF_DEMOD_WFM);
    assert(strstr(g_tx_buf, "T98500,10\n") != NULL);
    cdc_feed_and_run("T144\n");
    assert(tef_get_state()->demod == TEF_DEMOD_AM);
    assert(strstr(g_tx_buf, "M1\nT144,1\nV0\n") != NULL);
    cdc_feed_and_run("M0\n");
    assert(strstr(g_tx_buf, "T98500,10\n") != NULL);
    cdc_feed_and_run("M1\n");
    assert(strstr(g_tx_buf, "T144,1\n") != NULL);
    cdc_feed_and_run("V18\n");
    assert(strcmp(g_tx_buf, "V18\n") == 0);
    assert(g_sim_antenna_last == 180U);
    assert(g_sim_last_cmd_mod == 33U); /* AM 模块 */
    cdc_feed_and_run("T999\n");
    assert(strstr(g_tx_buf, "T999,1\nV0\n") != NULL);
    assert(g_sim_antenna_last == 0U);
    cdc_feed_and_run("M0\n");
    cdc_feed_and_run("V24\n");
    assert(g_sim_antenna_last == 240U);
    assert(g_sim_last_cmd_mod == 32U); /* FM 模块 */
    cdc_feed_and_run("T98000\n");
    assert(strstr(g_tx_buf, "T98000,10\nV0\n") != NULL);
    assert(g_sim_antenna_last == 0U);

    /* 3) B1 强制单声道：有导频 SS / 无导频 SM；B0 保持 Ss/Sm */
    boot_test_chip();
    xdr_proto_init();
    cdc_feed_and_run("T98500\n");
    sim_set_quality(true, 500, 50, 50, 0);
    cdc_feed_and_run("B0\n");
    assert(strncmp(g_tx_buf, "B0\n", 3) == 0);
    loop_push_after(70);
    assert(g_tx_buf[0] == 'S' && g_tx_buf[1] == 's');
    cdc_feed_and_run("B1\n");
    assert(strncmp(g_tx_buf, "B1\n", 3) == 0);
    loop_push_after(70);
    assert(g_tx_buf[0] == 'S' && g_tx_buf[1] == 'S');
    g_sim_signal_raw = 0U;
    loop_push_after(70);
    assert(g_tx_buf[0] == 'S' && g_tx_buf[1] == 'M');
    g_sim_signal_raw = 0x8000U;
    cdc_feed_and_run("B0\n");
    loop_push_after(70);
    assert(g_tx_buf[0] == 'S' && g_tx_buf[1] == 's');
    g_sim_signal_raw = 0U;
    loop_push_after(70);
    assert(g_tx_buf[0] == 'S' && g_tx_buf[1] == 'm');

    /* 4) Q<0 立体声静噪：无导频延迟强制单声道、不整机静音；导频恢复立即还原 */
    boot_test_chip();
    xdr_proto_init();
    cdc_feed_and_run("T98500\n");
    sim_set_quality(false, 500, 50, 50, 0);
    cdc_feed_and_run("Q-1\n");
    assert(strncmp(g_tx_buf, "Q-1\n", 4) == 0);
    loop_push_after(100);
    assert(g_sim_st_min_last == 0U);
    assert(!tef_is_muted());
    loop_push_after(300);
    assert(g_sim_st_min_last == 2U);
    assert(!tef_is_muted());
    g_sim_signal_raw = 0x8000U;
    loop_push_after(70);
    assert(g_sim_st_min_last == 0U);
    g_sim_signal_raw = 0U;
    loop_push_after(70);
    loop_push_after(300);
    assert(g_sim_st_min_last == 2U);
    cdc_feed_and_run("Q0\n");
    assert(strncmp(g_tx_buf, "Q0\n", 3) == 0);
    assert(g_sim_st_min_last == 0U);

    /* 5) Q>0 信号静噪 250 ms 去抖 + H 自动静噪与静音源计数 */
    boot_test_chip();
    xdr_proto_init();
    cdc_feed_and_run("T98500\n");
    sim_set_quality(true, -100, 500, 500, 150);
    cdc_feed_and_run("Q10\n");
    assert(strncmp(g_tx_buf, "Q10\n", 4) == 0);
    loop_push_after(100);
    assert(!tef_is_muted());
    loop_push_after(300);
    assert(tef_is_muted());
    sim_set_quality(true, 500, 50, 50, 0);
    loop_push_after(70);
    assert(!tef_is_muted());
    cdc_feed_and_run("Q0\n");
    assert(strncmp(g_tx_buf, "Q0\n", 3) == 0);

    sim_set_quality(true, -100, 500, 500, 150);
    cdc_feed_and_run("Q10\n");
    cdc_feed_and_run("H1\n");
    assert(strncmp(g_tx_buf, "H1\n", 3) == 0);
    loop_push_after(70);   /* 启动 Q/H 关门计时 */
    loop_push_after(300);  /* Q 250 ms 到点 */
    assert(tef_is_muted());
    loop_push_after(1100); /* H 1000 ms 到点 */
    assert(tef_is_muted());
    cdc_feed_and_run("Q0\n");
    assert(tef_is_muted()); /* H 仍持有静音，引用计数防冲突 */
    cdc_feed_and_run("H0\n");
    assert(!tef_is_muted());
    cdc_feed_and_run("H\n");
    assert(strncmp(g_tx_buf, "H1\n", 3) == 0);
    cdc_feed_and_run("H\n");
    assert(strncmp(g_tx_buf, "H0\n", 3) == 0);
    cdc_feed_and_run("H2\n");
    assert(strstr(g_tx_buf, "H2") == NULL);

    /* AM H 自动静噪：50 ms 短去抖 */
    boot_test_chip();
    xdr_proto_init();
    cdc_feed_and_run("T7050\n");
    sim_set_quality(false, 500, 50, 50, 0);
    cdc_feed_and_run("H1\n");
    assert(!tef_is_muted());
    g_sim_qual_raw[2] = 500U;
    g_sim_qual_raw[4] = 50U;
    loop_push_after(70);
    assert(!tef_is_muted());
    loop_push_after(70);
    assert(tef_is_muted());
    g_sim_qual_raw[2] = 50U;
    g_sim_qual_raw[4] = 0U;
    loop_push_after(70);
    assert(!tef_is_muted());

    printf("[PASS] FMDX P0/P1: RDS err_a filter + P/R pairing, band memory, T->V0, SS/SM, Q<0/Q>0 debounce, H refcount\n");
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
    check_variant(205U, "MEM_AM", TEF_PATCH_LIVE_AUDIO, TEF_IQ_OFF);
    assert(g_cap.patch_img[710U * 6U + 0U] == 0xF0U && g_cap.patch_img[710U * 6U + 2U] == 0x00U &&
           g_cap.patch_img[710U * 6U + 3U] == 0x00U);
    assert(g_cap.patch_img[714U * 6U + 2U] == 0x70U && g_cap.patch_img[714U * 6U + 3U] == 0x00U);
    check_variant(205U, "MEM_AIR_SSB",
                  (tef_patch_variant_t)(TEF_PATCH_AIR | TEF_PATCH_SSB | TEF_PATCH_LIVE_AUDIO),
                  TEF_IQ_OFF);
    assert(g_cap.patch_img[815U * 6U + 2U] == 0x00U && g_cap.patch_img[815U * 6U + 3U] == 0x00U);
    assert(g_cap.patch_img[819U * 6U + 2U] == 0x70U && g_cap.patch_img[819U * 6U + 3U] == 0x00U);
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
    check_variant(102U, "MEM_AM", TEF_PATCH_LIVE_AUDIO, TEF_IQ_OFF);
    assert(g_cap.patch_img[687U * 6U + 0U] == 0x90U && g_cap.patch_img[687U * 6U + 2U] == 0x00U &&
           g_cap.patch_img[687U * 6U + 3U] == 0x00U);
    assert(g_cap.patch_img[688U * 6U + 2U] == 0x70U && g_cap.patch_img[688U * 6U + 3U] == 0x00U);
    check_variant(102U, "MEM_NFM",
                  (tef_patch_variant_t)(TEF_PATCH_NFM | TEF_PATCH_LIVE_AUDIO), TEF_IQ_OFF);
    assert(g_cap.patch_img[96U * 6U + 2U] == 0x00U && g_cap.patch_img[97U * 6U + 2U] == 0x70U);
    /* V102 must reject stereo/zero-IF IQ modes explicitly */
    cap_reset();
    assert(!tef_patch_stream_send_chip(102U, TEF_PATCH_IQ, TEF_IQ_STEREO_OFFSET, true, cap_write, cap_delay));
    assert(!tef_patch_stream_send_chip(102U, TEF_PATCH_IQ, TEF_IQ_ZERO_IF, true, cap_write, cap_delay));
    assert(!tef_patch_stream_send_chip(102U, (tef_patch_variant_t)(TEF_PATCH_IQ | TEF_PATCH_SSB),
                                       TEF_IQ_LOWIF12, true, cap_write, cap_delay));
    printf("[PASS] V102 explicitly rejects unsupported stereo/zero-IF IQ modes\n");
#endif

    test_board_config();
    test_audio_gain_clamp();
    test_chip_resolution();
    test_protocol_auto_iq_and_rollback();
    test_dsp_ring_iq();
#if TEF_BOARD_FMDX
    test_fmdx_board();
#endif
    test_fmdx_compat_fixes();
    return 0;
}
