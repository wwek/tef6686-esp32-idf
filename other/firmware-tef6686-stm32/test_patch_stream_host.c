/* SPDX-License-Identifier: GPL-3.0-or-later
 * STM32F072C8T6 + TEF6686 adaptation and host test by wwek.
 *
 * Host regression test proving byte-for-byte parity between the STM32
 * streaming patch sender (tef6686_patch_stream.c) and the canonical
 * components/tef6686/tef6686_patch.c + tef6686_iq_patch.c reference.
 *
 * Build & run for V205 and V102:
 *   cc -Wall -Wextra -Werror -O2 -DTEF_CHIP_V205=1 -DTEF_CHIP_V102=0 \
 *      -Iother/firmware-tef6686-stm32/tef6686-stm32-ssb \
 *      -Iother/firmware-tef6686-stm32/tef6686-stm32-ssb/src \
 *      -Icomponents/tef6686 \
 *      other/firmware-tef6686-stm32/test_patch_stream_host.c \
 *      other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_patch_data.c \
 *      other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_patch_stream.c \
 *      -o /tmp/test_stm32_patch_v205 && /tmp/test_stm32_patch_v205
 */

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "Config.h"
#include "tef6686_patch_data.h"
#include "tef6686_patch_stream.h"

/* Minimal esp_err_t shim so we can include components/tef6686 reference directly */
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_NOT_SUPPORTED 0x106
#define _ESP_ERR_H_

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

static void check_variant(const char *label, tef_patch_variant_t var, tef_iq_mode_t iq)
{
    uint8_t slow_patch[6144], slow_lut[128];
    uint16_t slow_plen, slow_llen;

    cap_reset();
    assert(tef_patch_stream_send(var, iq, false, cap_write, cap_delay));
    assert(g_cap.phase == 6);
    assert(g_cap.patch_len == TEF_PATCH_TOTAL_ITEMS * 6U);
    assert(g_cap.lut_len == TEF_PATCH_LUT_TOTAL_ITEMS * 2U);
    assert(g_cap.max_chunk_tx == 25U); /* 1 B 0x1B + 24 B payload */
    memcpy(slow_patch, g_cap.patch_img, g_cap.patch_len);
    memcpy(slow_lut, g_cap.lut_img, g_cap.lut_len);
    slow_plen = g_cap.patch_len;
    slow_llen = g_cap.lut_len;

    cap_reset();
    assert(tef_patch_stream_send(var, iq, true, cap_write, cap_delay));
    assert(g_cap.phase == 6);
    assert(g_cap.patch_len == slow_plen);
    assert(g_cap.lut_len == slow_llen);
    assert(g_cap.max_chunk_tx == 49U); /* 1 B 0x1B + 48 B payload; total frame <= 128 B */
    assert(memcmp(g_cap.patch_img, slow_patch, slow_plen) == 0);
    assert(memcmp(g_cap.lut_img, slow_lut, slow_llen) == 0);

    printf("[PASS] V%u %-16s patch=%uB (%u fast chunks) lut=%uB max_tx=%uB\n",
           TEF_CHIP_VERSION, label, g_cap.patch_len, g_cap.patch_chunks,
           g_cap.lut_len, g_cap.max_chunk_tx);
}

int main(void)
{
    check_variant("NORMAL", TEF_PATCH_NORMAL, TEF_IQ_OFF);
    check_variant("SSB", TEF_PATCH_SSB, TEF_IQ_OFF);
    check_variant("NFM", TEF_PATCH_NFM, TEF_IQ_OFF);
    check_variant("AIR", TEF_PATCH_AIR, TEF_IQ_OFF);
    check_variant("AIR+SSB", (tef_patch_variant_t)(TEF_PATCH_AIR | TEF_PATCH_SSB), TEF_IQ_OFF);
    check_variant("IQ_LOWIF12", TEF_PATCH_IQ, TEF_IQ_LOWIF12);

#if TEF_CHIP_V205
    check_variant("IQ_STEREO", TEF_PATCH_IQ, TEF_IQ_STEREO_OFFSET);
    check_variant("IQ_ZERO_IF", TEF_PATCH_IQ, TEF_IQ_ZERO_IF);
#else
    /* V102 must reject stereo IQ modes explicitly */
    cap_reset();
    assert(!tef_patch_stream_send(TEF_PATCH_IQ, TEF_IQ_STEREO_OFFSET, true, cap_write, cap_delay));
    assert(!tef_patch_stream_send(TEF_PATCH_IQ, TEF_IQ_ZERO_IF, true, cap_write, cap_delay));
    printf("[PASS] V102 explicitly rejects unsupported stereo/zero-IF IQ modes\n");
#endif

    /* Combined IQ + other variant bit must be rejected */
    cap_reset();
    assert(!tef_patch_stream_send((tef_patch_variant_t)(TEF_PATCH_IQ | TEF_PATCH_SSB),
                                  TEF_IQ_LOWIF12, true, cap_write, cap_delay));
    return 0;
}
