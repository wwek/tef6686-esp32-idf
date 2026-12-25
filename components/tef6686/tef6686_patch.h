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

// Patch variants. Phase 1 activates NORMAL only; the other bits are reserved
// for Phase 2/3 tables and must be rejected by tef_patch_send until filled in.
typedef enum {
    TEF_PATCH_NORMAL = 0,
    TEF_PATCH_AIR = 1,
    TEF_PATCH_SSB = 2,
    TEF_PATCH_NFM = 4,
    TEF_PATCH_POLAR = 8,
    TEF_PATCH_IQ = 16,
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

// Merge the base override tables over the factory image (zero-filling the
// extended region) and send patch + LUT blocks. fast uses 120-byte blocks and
// 5 ms control pauses; normal uses 24-byte blocks and 100 ms pauses.
esp_err_t tef_patch_send(uint16_t chip_version, tef_patch_variant_t variant, bool fast,
                         const tef_patch_transport_t *transport);
