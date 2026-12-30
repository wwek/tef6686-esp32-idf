// Persistent UI display settings and station memory bank stored in a dedicated
// NVS namespace ("board_ui") to keep tuner_cfg/tuner_ext untouched.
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
#endif

#include "ui_gfx.h"

#define UI_STORAGE_VERSION_V1          1U
#define UI_STORAGE_VERSION             2U
#define UI_STORAGE_PRESETS_VERSION_V1  1U
#define UI_STORAGE_PRESETS_VERSION     2U
#define UI_STORAGE_CTHEME_VERSION      1U
#define UI_PRESET_SLOTS                16U
#define UI_PRESET_LABEL_MAX            12U
#define UI_PRESET_PI_MAX               5U
#define UI_BACKLIGHT_MIN_PCT           10U
#define UI_BACKLIGHT_MAX_PCT           100U
#define UI_BACKLIGHT_DEFAULT_PCT       80U
#define UI_ROTATION_COUNT              4U
#define UI_SLEEP_TIMEOUT_COUNT         4U
#define UI_FM_STEP_COUNT               5U
#define UI_AM_STEP_COUNT               4U
#define UI_BAT_DISPLAY_PCT             0U
#define UI_BAT_DISPLAY_VOLT            1U
#define UI_BAT_DISPLAY_OFF             2U
#define UI_BAT_DISPLAY_COUNT           3U
#define UI_TZ_OFFSET_MIN_LIMIT         (-720)  // UTC-12:00
#define UI_TZ_OFFSET_MAX_LIMIT         (840)   // UTC+14:00
#define UI_TZ_OFFSET_STEP_MIN          30

// Persistent bank of 3 user-editable custom theme slots (NVS key "ctheme").
typedef struct {
    uint16_t version;
    uint16_t reserved;
    ui_custom_theme_t slots[UI_THEME_CUSTOM_SLOTS];
} ui_custom_themes_t;

// Legacy v1 config layout preserved for lossless NVS migration.
typedef struct {
    uint16_t version;
    uint8_t backlight_pct;
    uint8_t rotation;
    uint8_t fm_step_idx;
    uint8_t am_step_idx;
    uint8_t sleep_timeout_idx;
    uint8_t reserved;
} ui_display_cfg_v1_t;

typedef struct {
    uint16_t version;
    uint8_t backlight_pct;     // 10..100
    uint8_t rotation;          // 0=0deg, 1=180deg, 2=flip-x, 3=flip-y
    uint8_t fm_step_idx;       // 0=10k, 1=50k, 2=100k, 3=200k, 4=1k
    uint8_t am_step_idx;       // 0=1k, 1=5k, 2=9k, 3=10k
    uint8_t sleep_timeout_idx; // 0=Off, 1=30s, 2=60s, 3=300s (5m)
    uint8_t theme_idx;         // 0..UI_THEME_COUNT-1 (6..8 = Custom 1..3)
    uint8_t battery_mode;      // 0=%, 1=x.xxV, 2=Off
    uint8_t audio_cues_mode;   // 0=Off, 1=Cues, 2=Cues+Morse (reuses former reserved byte)
    int16_t tz_offset_min;     // UTC offset in minutes (-720..+840, step 30)
} ui_display_cfg_t;

// Legacy v1 preset slot & bank layout preserved for lossless NVS migration.
typedef struct {
    uint32_t freq_khz;       // 0 = empty slot
    uint8_t band;            // tef_band_t value
    uint8_t reserved[3];
    char label[UI_PRESET_LABEL_MAX];
} ui_preset_v1_t;

typedef struct {
    uint16_t version;
    uint16_t reserved;
    ui_preset_v1_t slots[UI_PRESET_SLOTS];
} ui_preset_bank_v1_t;

// v2 preset slot extends v1 with optional 4-hex RDS PI code for PI Squelch.
typedef struct {
    uint32_t freq_khz;       // 0 = empty slot
    uint8_t band;            // tef_band_t value
    uint8_t reserved[3];
    char label[UI_PRESET_LABEL_MAX];
    char pi[UI_PRESET_PI_MAX]; // "" or 4 uppercase hex digits + NUL
    uint8_t pi_pad[3];
} ui_preset_t;

typedef struct {
    uint16_t version;
    uint16_t reserved;
    ui_preset_t slots[UI_PRESET_SLOTS];
} ui_preset_bank_t;

void ui_storage_default_cfg(ui_display_cfg_t *cfg);
void ui_storage_sanitize_cfg(ui_display_cfg_t *cfg);
// Decode either a v2 display config blob or migrate a legacy v1 config blob losslessly.
bool ui_storage_decode_cfg_blob(const void *blob, size_t len, ui_display_cfg_t *out);
void ui_storage_default_presets(ui_preset_bank_t *bank);
bool ui_storage_preset_is_valid(const ui_preset_t *slot);
void ui_storage_sanitize_pi(const char *src, char out[UI_PRESET_PI_MAX]);
// Decode either a v2 preset blob or migrate a legacy v1 preset blob losslessly.
bool ui_storage_decode_presets_blob(const void *blob, size_t len, ui_preset_bank_t *out);

void ui_storage_default_custom_themes(ui_custom_themes_t *themes);
bool ui_storage_decode_custom_themes_blob(const void *blob, size_t len, ui_custom_themes_t *out);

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
esp_err_t ui_storage_save_preset_pi(uint8_t index, uint8_t band, uint32_t freq_khz,
                                    const char *label, const char *pi);
esp_err_t ui_storage_clear_preset(uint8_t index);
void ui_storage_get_custom_themes(ui_custom_themes_t *out);
esp_err_t ui_storage_save_custom_themes(const ui_custom_themes_t *themes);
#endif
