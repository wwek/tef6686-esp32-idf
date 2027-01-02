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
    TEF_PATCH_LIVE   = 32,
    TEF_PATCH_LIVE_AUDIO = 64,
} tef_patch_variant_t;

/* IQ mode selector (matches components/tef6686/tef6686_iq_patch.h). */
typedef enum {
    TEF_IQ_OFF           = 0,
    TEF_IQ_LOWIF12       = 1,
    TEF_IQ_STEREO_OFFSET = 2,
    TEF_IQ_ZERO_IF       = 3,
    TEF_IQ_MEMORY        = 4,
} tef_iq_mode_t;

typedef bool (*tef_stream_write_fn)(const uint8_t *data, uint16_t len);
typedef void (*tef_stream_delay_fn)(uint32_t ms);

/* Auto-IQ selection plan returned by tef_iq_plan_auto(). */
typedef struct {
    tef_iq_mode_t mode;
    int32_t       offset_hz;
    uint8_t       bw_khz;
    bool          draft;
} tef_iq_plan_t;

/* Compile-time / runtime chip patch support helpers. */
bool tef_patch_stream_has_chip(uint16_t chip_version);
bool tef_patch_stream_has_stereo_iq(uint16_t chip_version);
uint16_t tef_patch_stream_total_items(uint16_t chip_version);

/* Resolve detected Get_Identification chip version (100*hw + sw) to an enabled
 * patch target (102 or 205), supporting safe same-family fallback (1xx->102,
 * 2xx->205) without cross-family mismatch. Returns 0 if unsupported/invalid. */
uint16_t tef_patch_resolve_chip(uint16_t detected_ver, bool *used_fallback);

/* Plan maximum IQ output for the active chip:
 *   V205 (stereo_ready=true)  -> TEF_IQ_STEREO_OFFSET @ 8 kHz (draft=1, 17 kHz default)
 *   V205 (stereo_ready=false) -> safe fallback to TEF_IQ_LOWIF12 @ 12 kHz (draft=0)
 *   V102                      -> TEF_IQ_LOWIF12 @ 12 kHz (draft=0, 12 kHz default, 17 kHz optional)
 * req_bw_khz: 0 (auto default), 12, or 17. */
bool tef_iq_plan_auto(uint16_t chip_version, uint8_t req_bw_khz,
                      bool stereo_ready, tef_iq_plan_t *out);

/* Truthful IQ capability boundary helpers shared by @CAP and @INFO. */
const char *tef_iq_cap_fmt(uint16_t chip_version, bool iq_active, tef_iq_mode_t active_mode);
uint32_t tef_iq_cap_max_bw_hz(uint16_t chip_version);
bool tef_iq_cap_draft(uint16_t chip_version, bool iq_active, bool active_draft);

/* Stream-merge factory patch + selected v3.0.0 overlay layers for chip_version
 * (102 or 205) and send over I2C. Uses a <= 49 B stack buffer (fast: 48 B
 * payload + 1 B 0x1B header; slow: 24 B payload + 1 B 0x1B header). */
bool tef_patch_stream_send_chip(uint16_t chip_version,
                                tef_patch_variant_t variant,
                                tef_iq_mode_t iq_mode,
                                bool fast,
                                tef_stream_write_fn write_fn,
                                tef_stream_delay_fn delay_fn);

#if !TEF_PATCH_AUTO
/* Legacy single-chip wrapper kept for source compatibility. */
bool tef_patch_stream_send(tef_patch_variant_t variant,
                           tef_iq_mode_t iq_mode,
                           bool fast,
                           tef_stream_write_fn write_fn,
                           tef_stream_delay_fn delay_fn);
#endif

#ifdef __cplusplus
}
#endif

#endif /* TEF_STM32_PATCH_STREAM_H */
