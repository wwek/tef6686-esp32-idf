#include "audio_profile.h"

#include "nvs.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include "sdkconfig.h"
#if CONFIG_SOC_USB_OTG_SUPPORTED
#include "tusb.h"
#else
#define TUD_AUDIO_EP_SIZE(sr, bps, ch) ((((sr) / 1000U) + 1U) * (bps) * (ch))
#endif
#include <string.h>

#define AUDIO_PROFILE_NVS_NAMESPACE "audio"
#define AUDIO_PROFILE_NVS_KEY       "profile"

static const char *TAG = "audio_profile";

static const audio_profile_config_t s_profiles[] = {
    {
        .id = AUDIO_INPUT_PROFILE_TEF6686_I2S,
        .name = "tef-digital-i2s",
        .i2s_master = false,
        .mclk_pin = -1,
        .sample_rate = AUDIO_PROFILE_FIXED_SAMPLE_RATE,
        .i2s_bits_per_sample = 16,
        .usb_bits_per_sample = 16,
        .usb_ep_size = TUD_AUDIO_EP_SIZE(AUDIO_PROFILE_FIXED_SAMPLE_RATE, 2, 2),
    },
    {
        .id = AUDIO_INPUT_PROFILE_EXTERNAL_I2S,
        .name = "tef-analog-adc",
        .i2s_master = true,
        .mclk_pin = CONFIG_AUDIO_EXTERNAL_I2S_MCLK_PIN,
        .sample_rate = AUDIO_PROFILE_FIXED_SAMPLE_RATE,
        .i2s_bits_per_sample = 32,
        .usb_bits_per_sample = 16,
        .usb_ep_size = TUD_AUDIO_EP_SIZE(AUDIO_PROFILE_FIXED_SAMPLE_RATE, 2, 2),
    },
};

static const audio_profile_config_t *s_active_profile;
static audio_input_profile_t s_saved_profile = AUDIO_INPUT_PROFILE_TEF6686_I2S;
static bool s_has_saved_profile;

static esp_err_t ensure_nvs_ready(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGE(TAG, "NVS partition is not readable: %s", esp_err_to_name(err));
        return err;
    }

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS init failed: %s", esp_err_to_name(err));
    }
    return err;
}

const audio_profile_config_t *audio_profile_get(audio_input_profile_t profile)
{
    for (size_t i = 0; i < sizeof(s_profiles) / sizeof(s_profiles[0]); i++) {
        if (s_profiles[i].id == profile) {
            return &s_profiles[i];
        }
    }
    return NULL;
}

const audio_profile_config_t *audio_profile_get_default(void)
{
    return audio_profile_get(AUDIO_INPUT_PROFILE_TEF6686_I2S);
}

const audio_profile_config_t *audio_profile_get_active(void)
{
    if (s_active_profile == NULL) {
        return audio_profile_get_default();
    }
    return s_active_profile;
}

const char *audio_profile_name(audio_input_profile_t profile)
{
    const audio_profile_config_t *config = audio_profile_get(profile);
    return config != NULL ? config->name : "unknown";
}

bool audio_profile_parse_name(const char *name, audio_input_profile_t *profile)
{
    if (name == NULL || profile == NULL) {
        return false;
    }

    for (size_t i = 0; i < sizeof(s_profiles) / sizeof(s_profiles[0]); i++) {
        if (strcmp(name, s_profiles[i].name) == 0) {
            *profile = s_profiles[i].id;
            return true;
        }
    }

    return false;
}

esp_err_t audio_profile_init(void)
{
    const audio_profile_config_t *fallback = audio_profile_get_default();
    s_active_profile = fallback;
    s_has_saved_profile = false;

    esp_err_t err = ensure_nvs_ready();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "using default audio profile after NVS init failure: %s", fallback->name);
        return err;
    }

    nvs_handle_t handle;
    err = nvs_open(AUDIO_PROFILE_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "no saved audio profile, using default: %s", fallback->name);
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open audio profile NVS failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t stored = 0;
    err = nvs_get_u8(handle, AUDIO_PROFILE_NVS_KEY, &stored);
    nvs_close(handle);

    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "no saved audio profile key, using default: %s", fallback->name);
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "read audio profile failed: %s", esp_err_to_name(err));
        return err;
    }

    const audio_profile_config_t *stored_profile = audio_profile_get((audio_input_profile_t)stored);
    if (stored_profile == NULL) {
        ESP_LOGW(TAG, "invalid saved audio profile=%u, using default: %s", stored, fallback->name);
        return ESP_OK;
    }

    s_active_profile = stored_profile;
    s_saved_profile = stored_profile->id;
    s_has_saved_profile = true;
    ESP_LOGI(TAG, "audio profile loaded: %s", s_active_profile->name);
    return ESP_OK;
}

esp_err_t audio_profile_save(audio_input_profile_t profile)
{
    const audio_profile_config_t *config = audio_profile_get(profile);
    if (config == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_has_saved_profile && s_saved_profile == profile) {
        ESP_LOGD(TAG, "audio profile unchanged (%s); skipping NVS write", config->name);
        return ESP_OK;
    }

    esp_err_t err = ensure_nvs_ready();
    if (err != ESP_OK) {
        return err;
    }

    nvs_handle_t handle;
    err = nvs_open(AUDIO_PROFILE_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open audio profile NVS for write failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_set_u8(handle, AUDIO_PROFILE_NVS_KEY, (uint8_t)profile);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save audio profile %s failed: %s", config->name, esp_err_to_name(err));
        return err;
    }

    s_saved_profile = profile;
    s_has_saved_profile = true;
    ESP_LOGI(TAG, "audio profile saved for next boot: %s", config->name);
    return ESP_OK;
}

esp_err_t audio_profile_clear_saved(void)
{
    esp_err_t err = ensure_nvs_ready();
    if (err != ESP_OK) {
        return err;
    }

    nvs_handle_t handle;
    err = nvs_open(AUDIO_PROFILE_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open audio profile NVS for clear failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_erase_key(handle, AUDIO_PROFILE_NVS_KEY);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_OK;
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "clear saved audio profile failed: %s", esp_err_to_name(err));
        return err;
    }

    s_has_saved_profile = false;
    ESP_LOGI(TAG, "saved audio profile cleared; default will be used on next boot");
    return ESP_OK;
}
