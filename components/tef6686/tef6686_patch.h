#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// One 6-byte DSP patch entry (3 words) or one 2-byte LUT entry.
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

// Patch variants. NORMAL is the factory base layer, AIR/SSB/NFM share one
// reloadable image (optionally combined with LIVE for non-intrusive 40 kHz
// I2C complex IQ spectrum capture), POLAR is a standalone image, and IQ is the
// exclusive experimental IQ image loaded through tef_patch_send_iq().
typedef enum {
    TEF_PATCH_NORMAL = 0,
    TEF_PATCH_AIR = 1,
    TEF_PATCH_SSB = 2,
    TEF_PATCH_NFM = 4,
    TEF_PATCH_POLAR = 8,
    TEF_PATCH_IQ = 16,
    TEF_PATCH_LIVE = 32,
    TEF_PATCH_LIVE_AUDIO = 64,
} tef_patch_variant_t;

// Factory patch/LUT table geometry and extended patch image sizes.
#define TEF_PATCH_V205_FACTORY_ITEMS 959u
#define TEF_PATCH_V205_TOTAL_ITEMS   1024u
#define TEF_PATCH_V102_FACTORY_ITEMS 1018u
#define TEF_PATCH_V102_TOTAL_ITEMS   1023u
#define TEF_PATCH_V205_TOTAL_BYTES   (TEF_PATCH_V205_TOTAL_ITEMS * 6u)
#define TEF_PATCH_V102_TOTAL_BYTES   (TEF_PATCH_V102_TOTAL_ITEMS * 6u)
#define TEF_PATCH_LUT_FACTORY_ITEMS_V205 64u
#define TEF_PATCH_LUT_FACTORY_ITEMS_V102 59u
#define TEF_PATCH_LUT_TOTAL_ITEMS    64u
#define TEF_PATCH_LUT_TOTAL_BYTES    (TEF_PATCH_LUT_TOTAL_ITEMS * 2u)

// Base DSP patch layer ported from PE5PVB/TEF6686_ESP32 v3.0.0
// (src/Tuner_Patch_Base.h). Tables live in flash rodata.
extern const tef_patch_word_t basePatch205[];
extern const size_t basePatch205Count;
extern const tef_lut_word_t baseLut205[];
extern const size_t baseLut205Count;
extern const tef_patch_word_t basePatch102[];
extern const size_t basePatch102Count;
extern const tef_lut_word_t baseLut102[];
extern const size_t baseLut102Count;

// Variant patch layers ported from PE5PVB/TEF6686_ESP32 v3.0.0
// (src/Tuner_Interface.cpp). Tables live in flash rodata.
extern const tef_patch_word_t airPatch205[];
extern const size_t airPatch205Count;
extern const tef_lut_word_t airLut205[];
extern const size_t airLut205Count;
extern const tef_patch_word_t airPatch102[];
extern const size_t airPatch102Count;
extern const tef_lut_word_t airLut102[];
extern const size_t airLut102Count;

extern const tef_patch_word_t demodPatch205[];
extern const size_t demodPatch205Count;
extern const tef_lut_word_t demodLut205[];
extern const size_t demodLut205Count;
extern const tef_patch_word_t demodPatch102[];
extern const size_t demodPatch102Count;
extern const tef_lut_word_t demodLut102[];
extern const size_t demodLut102Count;

extern const tef_patch_word_t agcPatch205[];
extern const size_t agcPatch205Count;
extern const tef_patch_word_t agcPatch102[];
extern const size_t agcPatch102Count;

extern const tef_patch_word_t ssbPatch205[];
extern const size_t ssbPatch205Count;
extern const tef_patch_word_t ssbPatch102[];
extern const size_t ssbPatch102Count;

extern const tef_patch_word_t nfmPatch205[];
extern const size_t nfmPatch205Count;
extern const tef_patch_word_t nfmPatch102[];
extern const size_t nfmPatch102Count;

extern const tef_patch_word_t scalePatch205[];
extern const size_t scalePatch205Count;
extern const tef_patch_word_t scalePatch102[];
extern const size_t scalePatch102Count;

extern const tef_patch_word_t halfPatch205[];
extern const size_t halfPatch205Count;
extern const tef_patch_word_t halfPatch102[];
extern const size_t halfPatch102Count;
extern const tef_lut_word_t halfLut102[];
extern const size_t halfLut102Count;

extern const tef_patch_word_t finePatch205[];
extern const size_t finePatch205Count;
extern const tef_patch_word_t finePatch102[];
extern const size_t finePatch102Count;

extern const tef_patch_word_t polarPatch205[];
extern const size_t polarPatch205Count;
extern const tef_lut_word_t polarLut205[];
extern const size_t polarLut205Count;
extern const tef_patch_word_t polarPatch102[];
extern const size_t polarPatch102Count;
extern const tef_lut_word_t polarLut102[];
extern const size_t polarLut102Count;

// Non-intrusive 40 kHz pre-channel-filter complex IQ tap layers ported from
// DXChat team L15 (LivePatch.h / LivePatch205.h, GPL-3.0).
// V102 uses fixed ring cells from L15; V205 tables pair with dynamic runtime
// probing and remain EXPERIMENTAL / UNVERIFIED ON LOCAL V205 SILICON.
extern const tef_patch_word_t liveAm102[];
extern const size_t liveAm102Count;
extern const tef_patch_word_t liveNfm102[];
extern const size_t liveNfm102Count;
extern const tef_patch_word_t live205[];
extern const size_t live205Count;
extern const tef_patch_word_t liveSsb205[];
extern const size_t liveSsb205Count;

// Continuous memory-IQ-to-audio variants of the live hooks above. Same slots
// and opcodes, with the masked ring offset forced to zero and the stop branch
// replaced by a NOP so every sample pair goes to X[1EF0]/X[1EF1]. The ESP
// loader selects these for TEF_PATCH_LIVE_AUDIO; the STM32 overlay generator
// copies the same words.
extern const tef_patch_word_t liveAudioAm102[];
extern const size_t liveAudioAm102Count;
extern const tef_patch_word_t liveAudioNfm102[];
extern const size_t liveAudioNfm102Count;
extern const tef_patch_word_t liveAudio205[];
extern const size_t liveAudio205Count;
extern const tef_patch_word_t liveAudioSsb205[];
extern const size_t liveAudioSsb205Count;

// Start values written after the data-memory unlock command during clock init.
extern const uint16_t startValues205[];
extern const size_t startValues205Count;
extern const tef_memory_value_t startValues102[];
extern const size_t startValues102Count;

// Transport abstraction so the patch merge/send logic stays independent of I2C.
typedef struct {
    void *ctx;
    esp_err_t (*write)(void *ctx, const uint8_t *data, uint16_t len);
    void (*delay_ms)(void *ctx, uint32_t ms);
} tef_patch_transport_t;

// Validate a variant before loading or switching modes. TEF_PATCH_IQ is
// accepted only as an exclusive variant (no AIR/SSB/NFM/POLAR bits).
esp_err_t tef_patch_variant_check(uint16_t chip_version, tef_patch_variant_t variant);

// Merge the variant tables over the factory image in the exact order of the
// upstream Tuner_Patch_Changes() function (zero-filling the extended region)
// and send patch + LUT blocks. fast uses 120-byte blocks and 5 ms control
// pauses; normal uses 24-byte blocks and 100 ms pauses.
// TEF_PATCH_IQ is rejected here; use tef_patch_send_iq() so the IQ mode is
// explicit.
esp_err_t tef_patch_send(uint16_t chip_version, tef_patch_variant_t variant, bool fast,
                         const tef_patch_transport_t *transport);
