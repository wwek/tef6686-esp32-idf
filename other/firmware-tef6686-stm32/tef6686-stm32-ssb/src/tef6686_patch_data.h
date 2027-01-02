/*  SPDX-License-Identifier: GPL-3.0-or-later
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#ifndef TEF_STM32_PATCH_DATA_H
#define TEF_STM32_PATCH_DATA_H

#include <stddef.h>
#include <stdint.h>
#include "../Config.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t index;
    uint8_t data[6];
} tef_patch_word_t;

typedef struct {
    uint16_t index;
    uint8_t data[2];
} tef_lut_word_t;

typedef struct {
    uint16_t address;
    uint16_t value;
} tef_memory_value_t;

#define TEF_PATCH_LUT_TOTAL_ITEMS 64U
#define TEF_PATCH_TOTAL_ITEMS_205 1024U
#define TEF_PATCH_TOTAL_ITEMS_102 1023U

#if !TEF_PATCH_AUTO
#if TEF_CHIP_V205
#define TEF_PATCH_TOTAL_ITEMS     TEF_PATCH_TOTAL_ITEMS_205
#else
#define TEF_PATCH_TOTAL_ITEMS     TEF_PATCH_TOTAL_ITEMS_102
#endif
#endif

#if TEF_CHIP_V205
extern const uint8_t *const tef_factory_patch_bytes_205;
extern const size_t tef_factory_patch_size_205;
extern const uint8_t *const tef_factory_lut_bytes_205;
extern const size_t tef_factory_lut_size_205;

extern const tef_patch_word_t basePatch205[];
extern const size_t basePatch205Count;
extern const tef_lut_word_t baseLut205[];
extern const size_t baseLut205Count;

extern const tef_patch_word_t demodPatch205[];
extern const size_t demodPatch205Count;
extern const tef_lut_word_t demodLut205[];
extern const size_t demodLut205Count;

extern const tef_patch_word_t agcPatch205[];
extern const size_t agcPatch205Count;
extern const tef_patch_word_t ssbPatch205[];
extern const size_t ssbPatch205Count;
extern const tef_patch_word_t nfmPatch205[];
extern const size_t nfmPatch205Count;
extern const tef_patch_word_t scalePatch205[];
extern const size_t scalePatch205Count;
extern const tef_patch_word_t halfPatch205[];
extern const size_t halfPatch205Count;

#if TEF_ENABLE_AIR
extern const tef_patch_word_t airPatch205[];
extern const size_t airPatch205Count;
extern const tef_lut_word_t airLut205[];
extern const size_t airLut205Count;
extern const tef_patch_word_t finePatch205[];
extern const size_t finePatch205Count;
#endif

#if TEF_ENABLE_IQ
extern const tef_patch_word_t iqStereoOverlay205[];
extern const size_t iqStereoOverlay205Count;
extern const tef_patch_word_t liveAudio205[];
extern const size_t liveAudio205Count;
extern const tef_patch_word_t liveSnapDelta205[];
extern const size_t liveSnapDelta205Count;
extern const tef_patch_word_t liveAudioSsb205[];
extern const size_t liveAudioSsb205Count;
extern const tef_patch_word_t liveSnapDeltaSsb205[];
extern const size_t liveSnapDeltaSsb205Count;
#endif

extern const uint16_t startValues205[];
extern const size_t startValues205Count;
#endif /* TEF_CHIP_V205 */

#if TEF_CHIP_V102
extern const uint8_t *const tef_factory_patch_bytes_102;
extern const size_t tef_factory_patch_size_102;
extern const uint8_t *const tef_factory_lut_bytes_102;
extern const size_t tef_factory_lut_size_102;

extern const tef_patch_word_t basePatch102[];
extern const size_t basePatch102Count;
extern const tef_lut_word_t baseLut102[];
extern const size_t baseLut102Count;

extern const tef_patch_word_t demodPatch102[];
extern const size_t demodPatch102Count;
extern const tef_lut_word_t demodLut102[];
extern const size_t demodLut102Count;

extern const tef_patch_word_t agcPatch102[];
extern const size_t agcPatch102Count;
extern const tef_patch_word_t ssbPatch102[];
extern const size_t ssbPatch102Count;
extern const tef_patch_word_t nfmPatch102[];
extern const size_t nfmPatch102Count;
extern const tef_patch_word_t scalePatch102[];
extern const size_t scalePatch102Count;
extern const tef_patch_word_t halfPatch102[];
extern const size_t halfPatch102Count;
extern const tef_lut_word_t halfLut102[];
extern const size_t halfLut102Count;

#if TEF_ENABLE_AIR
extern const tef_patch_word_t airPatch102[];
extern const size_t airPatch102Count;
extern const tef_lut_word_t airLut102[];
extern const size_t airLut102Count;
extern const tef_patch_word_t finePatch102[];
extern const size_t finePatch102Count;
#endif

#if TEF_ENABLE_IQ
extern const tef_patch_word_t liveAudioAm102[];
extern const size_t liveAudioAm102Count;
extern const tef_patch_word_t liveSnapDeltaAm102[];
extern const size_t liveSnapDeltaAm102Count;
extern const tef_patch_word_t liveAudioNfm102[];
extern const size_t liveAudioNfm102Count;
extern const tef_patch_word_t liveSnapDeltaNfm102[];
extern const size_t liveSnapDeltaNfm102Count;
#endif

extern const tef_memory_value_t startValues102[];
extern const size_t startValues102Count;
#endif /* TEF_CHIP_V102 */

#ifdef __cplusplus
}
#endif

#endif /* TEF_STM32_PATCH_DATA_H */
