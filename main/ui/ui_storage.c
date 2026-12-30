#include "ui_storage.h"

#include "board_config.h"
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#define UI_NVS_NAMESPACE    "board_ui"
#define UI_NVS_KEY_CFG      "cfg"
#define UI_NVS_KEY_PRESETS  "presets"
#define UI_NVS_KEY_CTHEME   "ctheme"

static const char *TAG = "ui_storage";
static ui_display_cfg_t s_cfg;
static ui_preset_bank_t s_presets;
static ui_custom_themes_t s_cthemes;
static bool s_initialized;
#endif

static const uint32_t s_fm_steps_khz[UI_FM_STEP_COUNT] = { 10U, 50U, 100U, 200U, 1U };
static const uint32_t s_am_steps_khz[UI_AM_STEP_COUNT] = { 1U, 5U, 9U, 10U };
static const uint32_t s_sleep_timeouts_sec[UI_SLEEP_TIMEOUT_COUNT] = { 0U, 30U, 60U, 300U };
static const char *const s_sleep_timeout_labels[UI_SLEEP_TIMEOUT_COUNT] = {
    "Off", "30s", "60s", "5m"
};

uint32_t ui_storage_fm_step_khz(uint8_t idx)
{
    if (idx >= (uint8_t)(sizeof(s_fm_steps_khz) / sizeof(s_fm_steps_khz[0]))) {
        idx = 2U;
    }
    return s_fm_steps_khz[idx];
}

uint32_t ui_storage_am_step_khz(uint8_t idx)
{
    if (idx >= (uint8_t)(sizeof(s_am_steps_khz) / sizeof(s_am_steps_khz[0]))) {
        idx = 2U;
    }
    return s_am_steps_khz[idx];
}

uint32_t ui_storage_sleep_timeout_sec(uint8_t idx)
{
    if (idx >= UI_SLEEP_TIMEOUT_COUNT) {
        return 0U;
    }
    return s_sleep_timeouts_sec[idx];
}

const char *ui_storage_sleep_timeout_label(uint8_t idx)
{
    if (idx >= UI_SLEEP_TIMEOUT_COUNT) {
        idx = 0U;
    }
    return s_sleep_timeout_labels[idx];
}

void ui_storage_default_cfg(ui_display_cfg_t *cfg)
{
    if (cfg == NULL) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));
    cfg->version = UI_STORAGE_VERSION;
    cfg->backlight_pct = UI_BACKLIGHT_DEFAULT_PCT;
    cfg->rotation = (uint8_t)(BOARD_UI_DEFAULT_ROTATION & 0x03U);
    cfg->fm_step_idx = 2U; // 100 kHz
    cfg->am_step_idx = 2U; // 9 kHz
    cfg->sleep_timeout_idx = 0U; // Off by default
    cfg->theme_idx = 0U; // Dark Instrument
    cfg->battery_mode = UI_BAT_DISPLAY_PCT;
    cfg->audio_cues_mode = 0U; // Off
    cfg->tz_offset_min = 0; // UTC+00:00
}

void ui_storage_sanitize_cfg(ui_display_cfg_t *cfg)
{
    if (cfg == NULL) {
        return;
    }
    if (cfg->version != UI_STORAGE_VERSION) {
        ui_storage_default_cfg(cfg);
        return;
    }
    if (cfg->backlight_pct < UI_BACKLIGHT_MIN_PCT || cfg->backlight_pct > UI_BACKLIGHT_MAX_PCT) {
        cfg->backlight_pct = UI_BACKLIGHT_DEFAULT_PCT;
    }
    if (cfg->rotation >= UI_ROTATION_COUNT) {
        cfg->rotation = (uint8_t)(BOARD_UI_DEFAULT_ROTATION & 0x03U);
    }
    if (cfg->fm_step_idx >= (uint8_t)(sizeof(s_fm_steps_khz) / sizeof(s_fm_steps_khz[0]))) {
        cfg->fm_step_idx = 2U;
    }
    if (cfg->am_step_idx >= (uint8_t)(sizeof(s_am_steps_khz) / sizeof(s_am_steps_khz[0]))) {
        cfg->am_step_idx = 2U;
    }
    if (cfg->sleep_timeout_idx >= UI_SLEEP_TIMEOUT_COUNT) {
        cfg->sleep_timeout_idx = 0U;
    }
    if (cfg->theme_idx >= UI_THEME_COUNT) {
        cfg->theme_idx = 0U;
    }
    if (cfg->battery_mode >= UI_BAT_DISPLAY_COUNT) {
        cfg->battery_mode = UI_BAT_DISPLAY_PCT;
    }
    if (cfg->tz_offset_min < UI_TZ_OFFSET_MIN_LIMIT || cfg->tz_offset_min > UI_TZ_OFFSET_MAX_LIMIT ||
        (cfg->tz_offset_min % UI_TZ_OFFSET_STEP_MIN) != 0) {
        cfg->tz_offset_min = 0;
    }
    if (cfg->audio_cues_mode > 2U) {
        cfg->audio_cues_mode = 0U;
    }
}

bool ui_storage_decode_cfg_blob(const void *blob, size_t len, ui_display_cfg_t *out)
{
    if (blob == NULL || out == NULL) {
        return false;
    }
    if (len == sizeof(ui_display_cfg_t)) {
        ui_display_cfg_t v2;
        memcpy(&v2, blob, sizeof(v2));
        if (v2.version != UI_STORAGE_VERSION) {
            return false;
        }
        ui_storage_sanitize_cfg(&v2);
        *out = v2;
        return true;
    }
    if (len == sizeof(ui_display_cfg_v1_t)) {
        ui_display_cfg_v1_t v1;
        memcpy(&v1, blob, sizeof(v1));
        if (v1.version != UI_STORAGE_VERSION_V1) {
            return false;
        }
        ui_storage_default_cfg(out);
        out->backlight_pct = v1.backlight_pct;
        out->rotation = v1.rotation;
        out->fm_step_idx = v1.fm_step_idx;
        out->am_step_idx = v1.am_step_idx;
        out->sleep_timeout_idx = v1.sleep_timeout_idx;
        ui_storage_sanitize_cfg(out);
        return true;
    }
    return false;
}

void ui_storage_default_presets(ui_preset_bank_t *bank)
{
    if (bank == NULL) {
        return;
    }
    memset(bank, 0, sizeof(*bank));
    bank->version = UI_STORAGE_PRESETS_VERSION;
}

bool ui_storage_preset_is_valid(const ui_preset_t *slot)
{
    if (slot == NULL || slot->freq_khz == 0U) {
        return false;
    }
    if (slot->band > 5U) {
        return false;
    }
    if (slot->freq_khz < 5U || slot->freq_khz > 327100U) {
        return false;
    }
    return true;
}

void ui_storage_sanitize_pi(const char *src, char out[UI_PRESET_PI_MAX])
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, UI_PRESET_PI_MAX);
    if (src == NULL || src[0] == '\0') {
        return;
    }
    char tmp[UI_PRESET_PI_MAX] = {0};
    size_t n = 0U;
    for (size_t i = 0U; src[i] != '\0' && n < 4U; i++) {
        char c = src[i];
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F')) {
            tmp[n++] = c;
        } else if (c >= 'a' && c <= 'f') {
            tmp[n++] = (char)(c - 'a' + 'A');
        }
    }
    if (n == 4U) {
        memcpy(out, tmp, UI_PRESET_PI_MAX);
    }
}

bool ui_storage_decode_presets_blob(const void *blob, size_t len, ui_preset_bank_t *out)
{
    if (blob == NULL || out == NULL) {
        return false;
    }

    if (len == sizeof(ui_preset_bank_t)) {
        ui_preset_bank_t v2;
        memcpy(&v2, blob, sizeof(v2));
        if (v2.version != UI_STORAGE_PRESETS_VERSION) {
            return false;
        }
        v2.reserved = 0U;
        for (uint8_t i = 0U; i < UI_PRESET_SLOTS; i++) {
            v2.slots[i].label[UI_PRESET_LABEL_MAX - 1U] = '\0';
            v2.slots[i].pi[UI_PRESET_PI_MAX - 1U] = '\0';
            char clean_pi[UI_PRESET_PI_MAX];
            ui_storage_sanitize_pi(v2.slots[i].pi, clean_pi);
            memcpy(v2.slots[i].pi, clean_pi, sizeof(v2.slots[i].pi));
            memset(v2.slots[i].reserved, 0, sizeof(v2.slots[i].reserved));
            memset(v2.slots[i].pi_pad, 0, sizeof(v2.slots[i].pi_pad));
            if (!ui_storage_preset_is_valid(&v2.slots[i])) {
                memset(&v2.slots[i], 0, sizeof(v2.slots[i]));
            }
        }
        *out = v2;
        return true;
    }

    if (len == sizeof(ui_preset_bank_v1_t)) {
        ui_preset_bank_v1_t v1;
        memcpy(&v1, blob, sizeof(v1));
        if (v1.version != UI_STORAGE_PRESETS_VERSION_V1) {
            return false;
        }
        ui_storage_default_presets(out);
        for (uint8_t i = 0U; i < UI_PRESET_SLOTS; i++) {
            ui_preset_t *dst = &out->slots[i];
            dst->freq_khz = v1.slots[i].freq_khz;
            dst->band = v1.slots[i].band;
            memcpy(dst->label, v1.slots[i].label, UI_PRESET_LABEL_MAX);
            dst->label[UI_PRESET_LABEL_MAX - 1U] = '\0';
            memset(dst->pi, 0, sizeof(dst->pi));
            if (!ui_storage_preset_is_valid(dst)) {
                memset(dst, 0, sizeof(*dst));
            }
        }
        return true;
    }

    return false;
}

void ui_storage_default_custom_themes(ui_custom_themes_t *themes)
{
    if (themes == NULL) {
        return;
    }
    memset(themes, 0, sizeof(*themes));
    themes->version = UI_STORAGE_CTHEME_VERSION;
    for (uint8_t i = 0U; i < UI_THEME_CUSTOM_SLOTS; i++) {
        ui_gfx_default_custom_theme(i, &themes->slots[i]);
    }
}

bool ui_storage_decode_custom_themes_blob(const void *blob, size_t len, ui_custom_themes_t *out)
{
    if (blob == NULL || out == NULL || len != sizeof(ui_custom_themes_t)) {
        return false;
    }
    ui_custom_themes_t tmp;
    memcpy(&tmp, blob, sizeof(tmp));
    if (tmp.version != UI_STORAGE_CTHEME_VERSION) {
        return false;
    }
    tmp.reserved = 0U;
    *out = tmp;
    return true;
}

#ifdef ESP_PLATFORM

static esp_err_t save_blob_if_changed(const char *key, const void *data, size_t len, const void *cached)
{
    if (cached != NULL && memcmp(data, cached, len) == 0) {
        return ESP_OK;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(UI_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open(%s/%s) failed: %s", UI_NVS_NAMESPACE, key, esp_err_to_name(err));
        return err;
    }

    err = nvs_set_blob(handle, key, data, len);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_set_blob(%s/%s) failed: %s", UI_NVS_NAMESPACE, key, esp_err_to_name(err));
    }
    return err;
}

esp_err_t ui_storage_init(void)
{
    ui_storage_default_cfg(&s_cfg);
    ui_storage_default_presets(&s_presets);
    ui_storage_default_custom_themes(&s_cthemes);
    s_initialized = true;

    nvs_handle_t handle;
    esp_err_t err = nvs_open(UI_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "no saved UI settings, using defaults");
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "open %s NVS failed (%s), using defaults", UI_NVS_NAMESPACE, esp_err_to_name(err));
        return err;
    }

    size_t cfg_len = 0U;
    err = nvs_get_blob(handle, UI_NVS_KEY_CFG, NULL, &cfg_len);
    if (err == ESP_OK &&
        (cfg_len == sizeof(ui_display_cfg_t) || cfg_len == sizeof(ui_display_cfg_v1_t))) {
        union {
            ui_display_cfg_t v2;
            ui_display_cfg_v1_t v1;
        } raw_cfg;
        memset(&raw_cfg, 0, sizeof(raw_cfg));
        size_t read_len = cfg_len;
        if (nvs_get_blob(handle, UI_NVS_KEY_CFG, &raw_cfg, &read_len) == ESP_OK) {
            ui_display_cfg_t decoded_cfg;
            if (ui_storage_decode_cfg_blob(&raw_cfg, read_len, &decoded_cfg)) {
                s_cfg = decoded_cfg;
                if (read_len == sizeof(ui_display_cfg_v1_t)) {
                    ESP_LOGI(TAG, "migrated legacy v1 UI cfg to v2 (theme/bat/tz)");
                }
            }
        }
    }

    size_t presets_len = 0U;
    err = nvs_get_blob(handle, UI_NVS_KEY_PRESETS, NULL, &presets_len);
    if (err == ESP_OK &&
        (presets_len == sizeof(ui_preset_bank_t) || presets_len == sizeof(ui_preset_bank_v1_t))) {
        union {
            ui_preset_bank_t v2;
            ui_preset_bank_v1_t v1;
        } raw_presets;
        memset(&raw_presets, 0, sizeof(raw_presets));
        size_t read_len = presets_len;
        if (nvs_get_blob(handle, UI_NVS_KEY_PRESETS, &raw_presets, &read_len) == ESP_OK) {
            ui_preset_bank_t decoded;
            if (ui_storage_decode_presets_blob(&raw_presets, read_len, &decoded)) {
                s_presets = decoded;
                if (read_len == sizeof(ui_preset_bank_v1_t)) {
                    ESP_LOGI(TAG, "migrated legacy v1 presets to v2 (PI support)");
                }
            }
        }
    }

    size_t ctheme_len = 0U;
    err = nvs_get_blob(handle, UI_NVS_KEY_CTHEME, NULL, &ctheme_len);
    if (err == ESP_OK && ctheme_len == sizeof(ui_custom_themes_t)) {
        ui_custom_themes_t raw_ct;
        size_t read_len = ctheme_len;
        if (nvs_get_blob(handle, UI_NVS_KEY_CTHEME, &raw_ct, &read_len) == ESP_OK) {
            ui_custom_themes_t decoded_ct;
            if (ui_storage_decode_custom_themes_blob(&raw_ct, read_len, &decoded_ct)) {
                s_cthemes = decoded_ct;
            }
        }
    }
    for (uint8_t i = 0U; i < UI_THEME_CUSTOM_SLOTS; i++) {
        ui_gfx_set_custom_slot(i, &s_cthemes.slots[i]);
    }

    nvs_close(handle);
    return ESP_OK;
}

void ui_storage_get_cfg(ui_display_cfg_t *out)
{
    if (out == NULL) {
        return;
    }
    if (!s_initialized) {
        ui_storage_default_cfg(out);
        return;
    }
    *out = s_cfg;
}

esp_err_t ui_storage_save_cfg(const ui_display_cfg_t *cfg)
{
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    ui_display_cfg_t next = *cfg;
    next.version = UI_STORAGE_VERSION;
    ui_storage_sanitize_cfg(&next);

    esp_err_t err = save_blob_if_changed(UI_NVS_KEY_CFG, &next, sizeof(next), &s_cfg);
    if (err == ESP_OK) {
        s_cfg = next;
    }
    return err;
}

void ui_storage_get_presets(ui_preset_bank_t *out)
{
    if (out == NULL) {
        return;
    }
    if (!s_initialized) {
        ui_storage_default_presets(out);
        return;
    }
    *out = s_presets;
}

esp_err_t ui_storage_save_preset_pi(uint8_t index, uint8_t band, uint32_t freq_khz,
                                    const char *label, const char *pi)
{
    if (index >= UI_PRESET_SLOTS) {
        return ESP_ERR_INVALID_ARG;
    }

    ui_preset_bank_t next = s_presets;
    next.version = UI_STORAGE_PRESETS_VERSION;
    ui_preset_t *slot = &next.slots[index];
    memset(slot, 0, sizeof(*slot));
    slot->freq_khz = freq_khz;
    slot->band = band;
    if (label != NULL) {
        strncpy(slot->label, label, UI_PRESET_LABEL_MAX - 1U);
        slot->label[UI_PRESET_LABEL_MAX - 1U] = '\0';
    }
    ui_storage_sanitize_pi(pi, slot->pi);
    if (!ui_storage_preset_is_valid(slot)) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = save_blob_if_changed(UI_NVS_KEY_PRESETS, &next, sizeof(next), &s_presets);
    if (err == ESP_OK) {
        s_presets = next;
    }
    return err;
}

esp_err_t ui_storage_save_preset(uint8_t index, uint8_t band, uint32_t freq_khz, const char *label)
{
    return ui_storage_save_preset_pi(index, band, freq_khz, label, NULL);
}

esp_err_t ui_storage_clear_preset(uint8_t index)
{
    if (index >= UI_PRESET_SLOTS) {
        return ESP_ERR_INVALID_ARG;
    }

    ui_preset_bank_t next = s_presets;
    next.version = UI_STORAGE_PRESETS_VERSION;
    memset(&next.slots[index], 0, sizeof(next.slots[index]));

    esp_err_t err = save_blob_if_changed(UI_NVS_KEY_PRESETS, &next, sizeof(next), &s_presets);
    if (err == ESP_OK) {
        s_presets = next;
    }
    return err;
}

void ui_storage_get_custom_themes(ui_custom_themes_t *out)
{
    if (out == NULL) {
        return;
    }
    if (!s_initialized) {
        ui_storage_default_custom_themes(out);
        return;
    }
    *out = s_cthemes;
}

esp_err_t ui_storage_save_custom_themes(const ui_custom_themes_t *themes)
{
    if (themes == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    ui_custom_themes_t next = *themes;
    next.version = UI_STORAGE_CTHEME_VERSION;
    next.reserved = 0U;
    esp_err_t err = save_blob_if_changed(UI_NVS_KEY_CTHEME, &next, sizeof(next), &s_cthemes);
    if (err == ESP_OK) {
        s_cthemes = next;
        for (uint8_t i = 0U; i < UI_THEME_CUSTOM_SLOTS; i++) {
            ui_gfx_set_custom_slot(i, &s_cthemes.slots[i]);
        }
    }
    return err;
}

#endif // ESP_PLATFORM
