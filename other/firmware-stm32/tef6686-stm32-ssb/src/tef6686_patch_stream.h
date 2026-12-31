/*  SPDX-License-Identifier: GPL-3.0-or-later
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#ifndef TEF_STM32_PATCH_STREAM_H
#define TEF_STM32_PATCH_STREAM_H

#include <stdbool.h>
#include <stdint.h>
#include "../Config.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Patch variant flags (matches components/tef6686/tef6686_patch.h). */
typedef enum {
    TEF_PATCH_NORMAL = 0,
    TEF_PATCH_AIR    = 1,
    TEF_PATCH_SSB    = 2,
    TEF_PATCH_NFM    = 4,
    TEF_PATCH_IQ     = 16,
} tef_patch_variant_t;

/* IQ mode selector (matches components/tef6686/tef6686_iq_patch.h). */
typedef enum {
    TEF_IQ_OFF           = 0,
    TEF_IQ_LOWIF12       = 1,
    TEF_IQ_STEREO_OFFSET = 2,
    TEF_IQ_ZERO_IF       = 3,
} tef_iq_mode_t;

typedef bool (*tef_stream_write_fn)(const uint8_t *data, uint16_t len);
typedef void (*tef_stream_delay_fn)(uint32_t ms);

/* Stream-merge factory patch + selected v3.0.0 overlay layers and send over I2C.
 * Uses a <= 49 B stack buffer (fast: 48 B payload + 1 B 0x1B header;
 * slow: 24 B payload + 1 B 0x1B header), total send_blocks frame <= 128 B. */
bool tef_patch_stream_send(tef_patch_variant_t variant,
                           tef_iq_mode_t iq_mode,
                           bool fast,
                           tef_stream_write_fn write_fn,
                           tef_stream_delay_fn delay_fn);

#ifdef __cplusplus
}
#endif

#endif /* TEF_STM32_PATCH_STREAM_H */
