// Persistent UI display settings and station memory bank stored in a dedicated
// NVS namespace ("board_ui") to keep tuner_cfg/tuner_ext untouched.
#pragma once

#include <stdbool.h>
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
#endif

#define UI_STORAGE_VERSION          1U
#define UI_PRESET_SLOTS             16U
#define UI_PRESET_LABEL_MAX         12U
#define UI_BACKLIGHT_MIN_PCT        10U
#define UI_BACKLIGHT_MAX_PCT        100U
#define UI_BACKLIGHT_DEFAULT_PCT    80U
#define UI_ROTATION_COUNT           4U
#define UI_SLEEP_TIMEOUT_COUNT      4U
#define UI_FM_STEP_COUNT            5U
#define UI_AM_STEP_COUNT            4U

typedef struct {
    uint16_t version;
    uint8_t backlight_pct;     // 10..100
    uint8_t rotation;          // 0=0deg, 1=180deg, 2=flip-x, 3=flip-y
    uint8_t fm_step_idx;       // 0=10k, 1=50k, 2=100k, 3=200k, 4=1k
    uint8_t am_step_idx;       // 0=1k, 1=5k, 2=9k, 3=10k
    // Backward-compatible split of previous uint16_t reserved (0 = Off).
    uint8_t sleep_timeout_idx; // 0=Off, 1=30s, 2=60s, 3=300s (5m)
    uint8_t reserved;
} ui_display_cfg_t;

typedef struct {
    uint32_t freq_khz;       // 0 = empty slot
    uint8_t band;            // tef_band_t value
    uint8_t reserved[3];
    char label[UI_PRESET_LABEL_MAX];
} ui_preset_t;

typedef struct {
    uint16_t version;
    uint16_t reserved;
    ui_preset_t slots[UI_PRESET_SLOTS];
} ui_preset_bank_t;

void ui_storage_default_cfg(ui_display_cfg_t *cfg);
void ui_storage_sanitize_cfg(ui_display_cfg_t *cfg);
void ui_storage_default_presets(ui_preset_bank_t *bank);
bool ui_storage_preset_is_valid(const ui_preset_t *slot);

uint32_t ui_storage_fm_step_khz(uint8_t idx);
uint32_t ui_storage_am_step_khz(uint8_t idx);
uint32_t ui_storage_sleep_timeout_sec(uint8_t idx);
const char *ui_storage_sleep_timeout_label(uint8_t idx);

#ifdef ESP_PLATFORM
esp_err_t ui_storage_init(void);
void ui_storage_get_cfg(ui_display_cfg_t *out);
esp_err_t ui_storage_save_cfg(const ui_display_cfg_t *cfg);
void ui_storage_get_presets(ui_preset_bank_t *out);
esp_err_t ui_storage_save_preset(uint8_t index, uint8_t band, uint32_t freq_khz, const char *label);
esp_err_t ui_storage_clear_preset(uint8_t index);
#endif
