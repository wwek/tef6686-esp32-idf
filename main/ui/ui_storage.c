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

static const char *TAG = "ui_storage";
static ui_display_cfg_t s_cfg;
static ui_preset_bank_t s_presets;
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
    cfg->reserved = 0U;
}

void ui_storage_default_presets(ui_preset_bank_t *bank)
{
    if (bank == NULL) {
        return;
    }
    memset(bank, 0, sizeof(*bank));
    bank->version = UI_STORAGE_VERSION;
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

    ui_display_cfg_t loaded_cfg;
    size_t cfg_len = sizeof(loaded_cfg);
    err = nvs_get_blob(handle, UI_NVS_KEY_CFG, &loaded_cfg, &cfg_len);
    if (err == ESP_OK && cfg_len == sizeof(loaded_cfg)) {
        ui_storage_sanitize_cfg(&loaded_cfg);
        s_cfg = loaded_cfg;
    }

    ui_preset_bank_t loaded_presets;
    size_t presets_len = sizeof(loaded_presets);
    err = nvs_get_blob(handle, UI_NVS_KEY_PRESETS, &loaded_presets, &presets_len);
    if (err == ESP_OK && presets_len == sizeof(loaded_presets) && loaded_presets.version == UI_STORAGE_VERSION) {
        for (uint8_t i = 0; i < UI_PRESET_SLOTS; i++) {
            loaded_presets.slots[i].label[UI_PRESET_LABEL_MAX - 1U] = '\0';
            if (!ui_storage_preset_is_valid(&loaded_presets.slots[i])) {
                memset(&loaded_presets.slots[i], 0, sizeof(loaded_presets.slots[i]));
            }
        }
        s_presets = loaded_presets;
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

esp_err_t ui_storage_save_preset(uint8_t index, uint8_t band, uint32_t freq_khz, const char *label)
{
    if (index >= UI_PRESET_SLOTS) {
        return ESP_ERR_INVALID_ARG;
    }

    ui_preset_bank_t next = s_presets;
    next.version = UI_STORAGE_VERSION;
    ui_preset_t *slot = &next.slots[index];
    memset(slot, 0, sizeof(*slot));
    slot->freq_khz = freq_khz;
    slot->band = band;
    if (label != NULL) {
        strncpy(slot->label, label, UI_PRESET_LABEL_MAX - 1U);
        slot->label[UI_PRESET_LABEL_MAX - 1U] = '\0';
    }
    if (!ui_storage_preset_is_valid(slot)) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = save_blob_if_changed(UI_NVS_KEY_PRESETS, &next, sizeof(next), &s_presets);
    if (err == ESP_OK) {
        s_presets = next;
    }
    return err;
}

esp_err_t ui_storage_clear_preset(uint8_t index)
{
    if (index >= UI_PRESET_SLOTS) {
        return ESP_ERR_INVALID_ARG;
    }

    ui_preset_bank_t next = s_presets;
    next.version = UI_STORAGE_VERSION;
    memset(&next.slots[index], 0, sizeof(next.slots[index]));

    esp_err_t err = save_blob_if_changed(UI_NVS_KEY_PRESETS, &next, sizeof(next), &s_presets);
    if (err == ESP_OK) {
        s_presets = next;
    }
    return err;
}

#endif // ESP_PLATFORM
