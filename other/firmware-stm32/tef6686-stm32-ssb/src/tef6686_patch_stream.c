/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  TEF6686 Headless STM32F072C8T6 Firmware (PE5PVB v3.0.0 SSB/IQ DSP)
 *  Ported from PE5PVB/TEF6686_ESP32 v3.0.0 and tef6686-esp32-idf.
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#include "tef6686_patch_stream.h"
#include "tef6686_patch_data.h"
#include <string.h>

#define TEF_MAX_LAYERS       8U
#define TEF_BLOCK_FAST_BYTES 48U  /* Multiple of both 6 and 2; 48 + 1 = 49 B, full frame <= 104 B */
#define TEF_BLOCK_SLOW_BYTES 24U  /* Standard TEF6686 24-byte chunk size */

typedef struct {
    const void *words;
    uint16_t count;
    uint8_t stride;
} patch_layer_t;

static void add_layer(patch_layer_t *layers, uint8_t *n,
                      const void *words, size_t count, uint8_t stride)
{
    if (*n < TEF_MAX_LAYERS && words && count > 0U) {
        layers[*n].words = words;
        layers[*n].count = (uint16_t)count;
        layers[*n].stride = stride;
        (*n)++;
    }
}

static bool validate_layers(const patch_layer_t *layers, uint8_t layer_count,
                            uint16_t total_items)
{
    for (uint8_t l = 0; l < layer_count; l++) {
        const uint8_t *base = (const uint8_t *)layers[l].words;
        for (uint16_t i = 0; i < layers[l].count; i++) {
            uint16_t idx;
            memcpy(&idx, base + (size_t)i * layers[l].stride, sizeof(idx));
            if (idx >= total_items) {
                return false;
            }
        }
    }
    return true;
}

static bool send_blocks(const uint8_t *factory, size_t factory_size,
                        uint16_t total_items, uint8_t item_size,
                        const patch_layer_t *layers, uint8_t layer_count,
                        uint16_t block_bytes,
                        tef_stream_write_fn write_fn)
{
    /* Stack buffer is strictly bounded to 49 bytes (1-byte 0x1B header + <=48 B payload). */
    uint8_t buf[TEF_BLOCK_FAST_BYTES + 1U];
    const uint16_t total_bytes = (uint16_t)(total_items * item_size);

    if (block_bytes == 0U || block_bytes > TEF_BLOCK_FAST_BYTES ||
        (block_bytes % item_size) != 0U) {
        return false;
    }

    buf[0] = 0x1BU;
    for (uint16_t pos = 0; pos < total_bytes; pos = (uint16_t)(pos + block_bytes)) {
        uint16_t rem = (uint16_t)(total_bytes - pos);
        uint16_t len = (rem > block_bytes) ? block_bytes : rem;

        memset(&buf[1], 0, len);

        if (pos < factory_size) {
            size_t avail = factory_size - pos;
            size_t copy_len = (avail > len) ? len : avail;
            memcpy(&buf[1], factory + pos, copy_len);
        }

        /* Apply overlays in canonical order; later layers override earlier ones.
         * Because pos and len are exact multiples of item_size, each entry falls
         * strictly within one block with no cross-boundary splitting. */
        for (uint8_t l = 0; l < layer_count; l++) {
            const uint8_t *base = (const uint8_t *)layers[l].words;
            for (uint16_t i = 0; i < layers[l].count; i++) {
                const uint8_t *entry = base + (size_t)i * layers[l].stride;
                uint16_t idx;
                memcpy(&idx, entry, sizeof(idx));
                uint16_t offset = (uint16_t)(idx * item_size);
                if (offset >= pos && (uint16_t)(offset + item_size) <= (uint16_t)(pos + len)) {
                    memcpy(&buf[1U + (offset - pos)], entry + sizeof(idx), item_size);
                }
            }
        }

        if (!write_fn(buf, (uint16_t)(len + 1U))) {
            return false;
        }
    }
    return true;
}

static bool collect_layers(tef_patch_variant_t variant, tef_iq_mode_t iq_mode,
                           bool is_lut, patch_layer_t *layers, uint8_t *out_count)
{
    const bool iq    = ((unsigned)variant & (unsigned)TEF_PATCH_IQ) != 0U;
    const bool demod = ((unsigned)variant & (unsigned)(TEF_PATCH_SSB | TEF_PATCH_NFM)) != 0U;
    const bool air   = ((unsigned)variant & (unsigned)TEF_PATCH_AIR) != 0U;
    const uint8_t p_stride = (uint8_t)sizeof(tef_patch_word_t);
    const uint8_t l_stride = (uint8_t)sizeof(tef_lut_word_t);
    uint8_t n = 0;
    *out_count = 0;

    if (iq && variant != TEF_PATCH_IQ) {
        return false;
    }
#if !TEF_ENABLE_AIR
    if (air) {
        return false;
    }
#endif
#if !TEF_ENABLE_IQ
    if (iq) {
        return false;
    }
#endif

#define ADD_P(tbl) add_layer(layers, &n, (tbl), (tbl##Count), p_stride)
#define ADD_L(tbl) add_layer(layers, &n, (tbl), (tbl##Count), l_stride)

#if TEF_CHIP_V205
    if (is_lut) {
        ADD_L(baseLut205);
    } else {
        ADD_P(basePatch205);
    }

#if TEF_ENABLE_IQ
    if (iq) {
        if (iq_mode == TEF_IQ_OFF || (unsigned)iq_mode > (unsigned)TEF_IQ_ZERO_IF) {
            return false;
        }
        if (is_lut) {
            ADD_L(demodLut205);
        } else {
            ADD_P(demodPatch205);
            ADD_P(ssbPatch205);
            ADD_P(scalePatch205);
            if (iq_mode != TEF_IQ_LOWIF12) {
                ADD_P(iqStereoOverlay205);
            }
        }
        *out_count = n;
        return true;
    }
#else
    (void)iq_mode;
#endif

#if TEF_ENABLE_AIR
    if (air) {
        if (is_lut) {
            ADD_L(airLut205);
        } else {
            ADD_P(airPatch205);
        }
    }
#endif
    if (!air && !demod) {
        *out_count = n;
        return true;
    }
    if (is_lut) {
        ADD_L(demodLut205);
        *out_count = n;
        return true;
    }
    ADD_P(demodPatch205);
    ADD_P(agcPatch205);
    ADD_P(ssbPatch205);
    ADD_P(nfmPatch205);
    ADD_P(scalePatch205);
#if TEF_ENABLE_AIR
    if (air) {
        ADD_P(finePatch205);
    } else {
        ADD_P(halfPatch205);
    }
#else
    ADD_P(halfPatch205);
#endif

#else /* TEF_CHIP_V102 */
    if (is_lut) {
        ADD_L(baseLut102);
    } else {
        ADD_P(basePatch102);
    }

#if TEF_ENABLE_IQ
    if (iq) {
        /* V102 only supports LOWIF12 (65 spare slots cannot host stereo Q copy). */
        if (iq_mode != TEF_IQ_LOWIF12) {
            return false;
        }
        if (is_lut) {
            ADD_L(demodLut102);
        } else {
            ADD_P(demodPatch102);
            ADD_P(ssbPatch102);
            ADD_P(scalePatch102);
        }
        *out_count = n;
        return true;
    }
#else
    (void)iq_mode;
#endif

#if TEF_ENABLE_AIR
    if (air) {
        if (is_lut) {
            ADD_L(airLut102);
        } else {
            ADD_P(airPatch102);
        }
    }
#endif
    if (!air && !demod) {
        *out_count = n;
        return true;
    }
    if (is_lut) {
        ADD_L(demodLut102);
        if (!air) {
            ADD_L(halfLut102);
        }
        *out_count = n;
        return true;
    }
    ADD_P(demodPatch102);
    if (!air) {
        ADD_P(halfPatch102);
    }
    ADD_P(agcPatch102);
    ADD_P(ssbPatch102);
    ADD_P(nfmPatch102);
    ADD_P(scalePatch102);
#if TEF_ENABLE_AIR
    if (air) {
        ADD_P(finePatch102);
    }
#endif
#endif /* TEF_CHIP_V205 / V102 */

#undef ADD_P
#undef ADD_L
    *out_count = n;
    return true;
}

bool tef_patch_stream_send(tef_patch_variant_t variant,
                           tef_iq_mode_t iq_mode,
                           bool fast,
                           tef_stream_write_fn write_fn,
                           tef_stream_delay_fn delay_fn)
{
    if (!write_fn || !delay_fn) {
        return false;
    }

    patch_layer_t patch_layers[TEF_MAX_LAYERS];
    patch_layer_t lut_layers[TEF_MAX_LAYERS];
    uint8_t patch_count = 0;
    uint8_t lut_count = 0;

    if (!collect_layers(variant, iq_mode, false, patch_layers, &patch_count) ||
        !collect_layers(variant, iq_mode, true, lut_layers, &lut_count)) {
        return false;
    }

    if (!validate_layers(patch_layers, patch_count, TEF_PATCH_TOTAL_ITEMS) ||
        !validate_layers(lut_layers, lut_count, TEF_PATCH_LUT_TOTAL_ITEMS)) {
        return false;
    }

    const uint16_t block = fast ? TEF_BLOCK_FAST_BYTES : TEF_BLOCK_SLOW_BYTES;
    const uint32_t pause = fast ? 5UL : 100UL;

    static const uint8_t reset_cmd[5] = {0x1E, 0x5A, 0x01, 0x5A, 0x5A};
    if (!write_fn(reset_cmd, sizeof(reset_cmd))) {
        return false;
    }
    delay_fn(pause);

    uint8_t ctrl[3] = {0x1C, 0x00, 0x00};
    if (!write_fn(ctrl, sizeof(ctrl))) {
        return false;
    }
    delay_fn(pause);

    ctrl[2] = 0x74;
    if (!write_fn(ctrl, sizeof(ctrl))) {
        return false;
    }
    if (!send_blocks(tef_factory_patch_bytes, tef_factory_patch_size,
                     TEF_PATCH_TOTAL_ITEMS, 6U,
                     patch_layers, patch_count, block, write_fn)) {
        return false;
    }

    ctrl[2] = 0x00;
    if (!write_fn(ctrl, sizeof(ctrl))) {
        return false;
    }
    delay_fn(pause);

    ctrl[2] = 0x75;
    if (!write_fn(ctrl, sizeof(ctrl))) {
        return false;
    }
    if (!send_blocks(tef_factory_lut_bytes, tef_factory_lut_size,
                     TEF_PATCH_LUT_TOTAL_ITEMS, 2U,
                     lut_layers, lut_count, block, write_fn)) {
        return false;
    }

    ctrl[2] = 0x00;
    return write_fn(ctrl, sizeof(ctrl));
}
