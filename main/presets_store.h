// Shared 64-slot station memory bank stored in Layer 1 NVS ("tuner_presets"/"bank")
// so headless and display boards share a single source of truth.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "esp_err.h"
#else
typedef int esp_err_t;
#ifndef ESP_OK
#define ESP_OK 0
#endif
#ifndef ESP_ERR_INVALID_ARG
#define ESP_ERR_INVALID_ARG 0x102
#endif
#ifndef ESP_ERR_INVALID_STATE
#define ESP_ERR_INVALID_STATE 0x103
#endif
#endif

#define PRESETS_STORE_NAMESPACE          "tuner_presets"
#define PRESETS_STORE_KEY                "bank"
#define PRESETS_STORE_LEGACY_NAMESPACE   "board_ui"
#define PRESETS_STORE_LEGACY_KEY         "presets"

#define PRESETS_STORE_VERSION_V1         1U
#define PRESETS_STORE_VERSION_V2         2U
#define PRESETS_STORE_VERSION            3U

#define PRESETS_STORE_LEGACY_SLOTS       16U
#define PRESETS_STORE_LEGACY_LABEL_MAX   12U

#define PRESETS_STORE_SLOTS              64U
#define PRESETS_STORE_LABEL_MAX          16U
#define PRESETS_STORE_PI_MAX             5U
#define PRESETS_STORE_BAND_MAX           5U
#define PRESETS_STORE_DEMOD_MAX          8U
#define PRESETS_STORE_DEMOD_AUTO         0xFFU

// Legacy v1 layout (16 slots, 12-byte label, no PI/demod) kept for lossless migration.
typedef struct {
    uint32_t freq_khz;
    uint8_t band;
    uint8_t reserved[3];
    char label[PRESETS_STORE_LEGACY_LABEL_MAX];
} preset_legacy_v1_slot_t;

typedef struct {
    uint16_t version;
    uint16_t reserved;
    preset_legacy_v1_slot_t slots[PRESETS_STORE_LEGACY_SLOTS];
} preset_legacy_v1_bank_t;

// Legacy v2 layout (16 slots, 12-byte label, 5-byte PI) kept for lossless migration.
typedef struct {
    uint32_t freq_khz;
    uint8_t band;
    uint8_t reserved[3];
    char label[PRESETS_STORE_LEGACY_LABEL_MAX];
    char pi[PRESETS_STORE_PI_MAX];
    uint8_t pi_pad[3];
} preset_legacy_v2_slot_t;

typedef struct {
    uint16_t version;
    uint16_t reserved;
    preset_legacy_v2_slot_t slots[PRESETS_STORE_LEGACY_SLOTS];
} preset_legacy_v2_bank_t;

// v3 slot layout (32 bytes): 64 slots = 2052 bytes total blob.
typedef struct {
    uint32_t freq_khz;                 // 0 = empty slot
    uint8_t band;                      // 0..5 matching tef_band_t
    uint8_t demod;                     // 0..8 matching tef_demod_t, or 0xFF = auto
    uint8_t reserved[2];
    char label[PRESETS_STORE_LABEL_MAX];
    char pi[PRESETS_STORE_PI_MAX];     // "" or 4 uppercase hex digits + NUL
    uint8_t pi_pad[3];
} preset_entry_t;

typedef struct {
    uint16_t version;
    uint16_t reserved;
    preset_entry_t slots[PRESETS_STORE_SLOTS];
} preset_bank_t;

// Host-compilable helpers (no ESP-IDF dependency).
void presets_store_default_bank(preset_bank_t *bank);
bool presets_store_entry_is_valid(const preset_entry_t *slot);
void presets_store_sanitize_label(const char *src, char out[PRESETS_STORE_LABEL_MAX]);
void presets_store_sanitize_pi(const char *src, char out[PRESETS_STORE_PI_MAX]);
bool presets_store_decode_blob(const void *blob, size_t len, preset_bank_t *out);
int presets_store_find(const preset_bank_t *bank, uint8_t band, uint32_t freq_khz);
int presets_store_find_empty(const preset_bank_t *bank);
uint8_t presets_store_count(const preset_bank_t *bank);

#ifdef ESP_PLATFORM
esp_err_t presets_store_init(void);
void presets_store_get_all(preset_bank_t *out);
bool presets_store_get_slot(uint8_t index, preset_entry_t *out);
esp_err_t presets_store_save(uint8_t index, uint8_t band, uint8_t demod,
                             uint32_t freq_khz, const char *label, const char *pi);
esp_err_t presets_store_clear(uint8_t index);
esp_err_t presets_store_clear_all(void);
#endif
