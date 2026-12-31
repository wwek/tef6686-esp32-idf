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
#define AUDIO_PROFILE_NVS_KEY_PINS  "i2s_pins"

static const char *TAG = "audio_profile";

static i2s_board_pin_policy_t make_fallback_policy(void)
{
    i2s_board_pin_policy_t p;
    memset(&p, 0, sizeof(p));
#if defined(CONFIG_IDF_TARGET_ESP32)
    p.chip_family = I2S_CHIP_FAMILY_ESP32;
#else
    p.chip_family = I2S_CHIP_FAMILY_ESP32S3;
#endif
#if defined(CONFIG_TEF_BOARD_PE5PVB_ESP32_ILI9341) || defined(CONFIG_TEF_BOARD_DP666) \
    || defined(CONFIG_TEF_BOARD_ATTAKY)
    p.has_i2s_audio = false;
#else
    p.has_i2s_audio = true;
#endif
#if defined(CONFIG_SOC_USB_OTG_SUPPORTED) && CONFIG_SOC_USB_OTG_SUPPORTED \
    && !defined(CONFIG_TEF_BOARD_PE5PVB_ESP32_ILI9341) \
    && !defined(CONFIG_TEF_BOARD_DP666) \
    && !defined(CONFIG_TEF_BOARD_ATTAKY)
    p.has_usb_otg = true;
#else
    p.has_usb_otg = false;
#endif
#if defined(CONFIG_SPIRAM_MODE_OCT) && CONFIG_SPIRAM_MODE_OCT
    p.has_octal_psram = true;
#else
    p.has_octal_psram = false;
#endif
#ifdef CONFIG_TEF_I2C_SDA_PIN
    p.i2c_sda_pin = (int8_t)CONFIG_TEF_I2C_SDA_PIN;
#else
    p.i2c_sda_pin = 8;
#endif
#ifdef CONFIG_TEF_I2C_SCL_PIN
    p.i2c_scl_pin = (int8_t)CONFIG_TEF_I2C_SCL_PIN;
#else
    p.i2c_scl_pin = 9;
#endif
    p.default_bclk_pin = (int8_t)CONFIG_AUDIO_BCLK_PIN;
    p.default_ws_pin = (int8_t)CONFIG_AUDIO_WS_PIN;
    p.default_din_pin = (int8_t)CONFIG_AUDIO_DATA_PIN;
    p.default_ext_mclk_pin = (int8_t)CONFIG_AUDIO_EXTERNAL_I2S_MCLK_PIN;
    return p;
}

static i2s_board_pin_policy_t s_board_policy;
static bool s_board_policy_set;

static audio_profile_config_t s_profiles[4];
static bool s_profiles_built;

static audio_profile_config_t s_active_config;
static bool s_active_ready;
static audio_input_profile_t s_saved_profile = AUDIO_INPUT_PROFILE_TEF6686_I2S;
static bool s_has_saved_profile;
static i2s_pin_set_t s_active_custom_pins = {
    .bclk = CONFIG_AUDIO_BCLK_PIN,
    .ws = CONFIG_AUDIO_WS_PIN,
    .din = CONFIG_AUDIO_DATA_PIN,
    .mclk = I2S_PIN_UNUSED,
};
static i2s_pin_set_t s_saved_custom_pins = {
    .bclk = CONFIG_AUDIO_BCLK_PIN,
    .ws = CONFIG_AUDIO_WS_PIN,
    .din = CONFIG_AUDIO_DATA_PIN,
    .mclk = I2S_PIN_UNUSED,
};
static bool s_has_saved_custom_pins;

static const i2s_board_pin_policy_t *ensure_policy(void)
{
    if (!s_board_policy_set) {
        s_board_policy = make_fallback_policy();
        s_board_policy_set = true;
    }
    return &s_board_policy;
}

static void build_profile_config(const i2s_board_pin_policy_t *policy,
                                 audio_input_profile_t profile,
                                 const i2s_pin_set_t *custom_pins,
                                 audio_profile_config_t *out)
{
    i2s_pin_set_t pins = i2s_pin_resolve_for_profile(policy, profile, custom_pins);
    bool enabled = i2s_profile_is_enabled(policy, profile);
    bool master = enabled && i2s_profile_is_master(profile, &pins);
    int i2s_bits = !enabled ? 0 : (master ? 32 : 16);

    out->id = profile;
    out->name = i2s_profile_name(profile);
    out->i2s_enabled = enabled;
    out->i2s_master = master;
    out->bclk_pin = pins.bclk;
    out->ws_pin = pins.ws;
    out->data_pin = pins.din;
    out->mclk_pin = pins.mclk;
    out->sample_rate = AUDIO_PROFILE_FIXED_SAMPLE_RATE;
    out->i2s_bits_per_sample = i2s_bits;
    out->usb_bits_per_sample = 16;
    out->usb_ep_size = TUD_AUDIO_EP_SIZE(AUDIO_PROFILE_FIXED_SAMPLE_RATE, 2, 2);
}

static void rebuild_static_profiles(void)
{
    const i2s_board_pin_policy_t *policy = ensure_policy();
    build_profile_config(policy, AUDIO_INPUT_PROFILE_TEF6686_I2S, NULL, &s_profiles[0]);
    build_profile_config(policy, AUDIO_INPUT_PROFILE_EXTERNAL_I2S, NULL, &s_profiles[1]);
    build_profile_config(policy, AUDIO_INPUT_PROFILE_DISABLED, NULL, &s_profiles[2]);
    build_profile_config(policy, AUDIO_INPUT_PROFILE_CUSTOM, &s_active_custom_pins, &s_profiles[3]);
    s_profiles_built = true;
}

void audio_profile_set_board_policy(const i2s_board_pin_policy_t *policy)
{
    if (policy == NULL) {
        return;
    }
    s_board_policy = *policy;
    s_board_policy_set = true;
    s_profiles_built = false;
}

const i2s_board_pin_policy_t *audio_profile_get_board_policy(void)
{
    return ensure_policy();
}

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
    if (!s_profiles_built) {
        rebuild_static_profiles();
    }
    for (size_t i = 0; i < sizeof(s_profiles) / sizeof(s_profiles[0]); i++) {
        if (s_profiles[i].id == profile) {
            return &s_profiles[i];
        }
    }
    return NULL;
}

const audio_profile_config_t *audio_profile_get_default(void)
{
    const i2s_board_pin_policy_t *policy = ensure_policy();
    return audio_profile_get(policy->has_i2s_audio
                             ? AUDIO_INPUT_PROFILE_TEF6686_I2S
                             : AUDIO_INPUT_PROFILE_DISABLED);
}

const audio_profile_config_t *audio_profile_get_active(void)
{
    if (!s_active_ready) {
        return audio_profile_get_default();
    }
    return &s_active_config;
}

const char *audio_profile_name(audio_input_profile_t profile)
{
    return i2s_profile_name(profile);
}

bool audio_profile_parse_name(const char *name, audio_input_profile_t *profile)
{
    return i2s_profile_parse_name(name, profile);
}

bool audio_profile_get_saved(audio_input_profile_t *out_profile)
{
    if (out_profile != NULL) {
        *out_profile = s_saved_profile;
    }
    return s_has_saved_profile;
}

audio_input_profile_t audio_profile_get_next(void)
{
    if (s_has_saved_profile) {
        return s_saved_profile;
    }
    return audio_profile_get_default()->id;
}

i2s_pin_set_t audio_profile_get_active_pins(void)
{
    const audio_profile_config_t *active = audio_profile_get_active();
    i2s_pin_set_t pins = {
        .bclk = (int8_t)active->bclk_pin,
        .ws = (int8_t)active->ws_pin,
        .din = (int8_t)active->data_pin,
        .mclk = (int8_t)active->mclk_pin,
    };
    return pins;
}

i2s_pin_set_t audio_profile_get_saved_pins(void)
{
    const i2s_board_pin_policy_t *policy = ensure_policy();
    audio_input_profile_t next_profile = audio_profile_get_next();
    return i2s_pin_resolve_for_profile(policy, next_profile, &s_saved_custom_pins);
}

i2s_pin_set_t audio_profile_get_custom_pins(void)
{
    return s_saved_custom_pins;
}

static bool pins_equal(const i2s_pin_set_t *a, const i2s_pin_set_t *b)
{
    return a->bclk == b->bclk && a->ws == b->ws && a->din == b->din && a->mclk == b->mclk;
}

bool audio_profile_reboot_required(void)
{
    const audio_profile_config_t *active = audio_profile_get_active();
    audio_input_profile_t next = audio_profile_get_next();
    if (active->id != next) {
        return true;
    }
    if (active->id == AUDIO_INPUT_PROFILE_CUSTOM) {
        i2s_pin_set_t cur_pins = audio_profile_get_active_pins();
        i2s_pin_set_t next_pins = audio_profile_get_saved_pins();
        return !pins_equal(&cur_pins, &next_pins);
    }
    return false;
}

i2s_pin_validation_t audio_profile_validate_custom_pins(const i2s_pin_set_t *pins)
{
    return i2s_pin_validate_custom(ensure_policy(), pins);
}

esp_err_t audio_profile_init(void)
{
    const i2s_board_pin_policy_t *policy = ensure_policy();
    audio_profile_nvs_state_t state;
    i2s_profile_decode_nvs_state(policy, false, 0, NULL, 0, &state);

    s_active_custom_pins = state.custom_pins;
    s_saved_custom_pins = state.custom_pins;
    s_has_saved_custom_pins = false;
    s_has_saved_profile = false;
    s_saved_profile = state.saved_profile;
    build_profile_config(policy, state.active_profile, &s_active_custom_pins, &s_active_config);
    s_active_ready = true;
    rebuild_static_profiles();

    esp_err_t err = ensure_nvs_ready();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "using default audio profile after NVS init failure: %s", s_active_config.name);
        return err;
    }

    nvs_handle_t handle;
    err = nvs_open(AUDIO_PROFILE_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "no saved audio profile, using default: %s", s_active_config.name);
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open audio profile NVS failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t stored_profile = 0;
    bool has_stored_profile = false;
    esp_err_t prof_err = nvs_get_u8(handle, AUDIO_PROFILE_NVS_KEY, &stored_profile);
    if (prof_err == ESP_OK) {
        has_stored_profile = true;
    } else if (prof_err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGE(TAG, "read audio profile failed: %s", esp_err_to_name(prof_err));
    }

    audio_i2s_pins_blob_t pins_blob;
    size_t pins_blob_len = sizeof(pins_blob);
    const void *pins_ptr = NULL;
    size_t pins_len = 0;
    esp_err_t pins_err = nvs_get_blob(handle, AUDIO_PROFILE_NVS_KEY_PINS, &pins_blob, &pins_blob_len);
    if (pins_err == ESP_OK && pins_blob_len == sizeof(pins_blob)) {
        pins_ptr = &pins_blob;
        pins_len = pins_blob_len;
    } else if (pins_err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "ignore invalid saved i2s_pins blob: %s (len=%u)",
                 esp_err_to_name(pins_err), (unsigned)pins_blob_len);
    }
    nvs_close(handle);

    i2s_profile_decode_nvs_state(policy,
                                 has_stored_profile,
                                 stored_profile,
                                 pins_ptr,
                                 pins_len,
                                 &state);

    s_active_custom_pins = state.custom_pins;
    s_saved_custom_pins = state.custom_pins;
    s_has_saved_custom_pins = state.has_saved_custom_pins;
    s_has_saved_profile = state.has_saved_profile;
    s_saved_profile = state.saved_profile;
    build_profile_config(policy, state.active_profile, &s_active_custom_pins, &s_active_config);
    s_active_ready = true;
    rebuild_static_profiles();

    ESP_LOGI(TAG,
             "audio profile loaded: %s (i2s=%d role=%s bclk=%d ws=%d din=%d mclk=%d legacy=%d)",
             s_active_config.name,
             s_active_config.i2s_enabled ? 1 : 0,
             s_active_config.i2s_enabled ? (s_active_config.i2s_master ? "master" : "slave") : "off",
             s_active_config.bclk_pin,
             s_active_config.ws_pin,
             s_active_config.data_pin,
             s_active_config.mclk_pin,
             state.migrated_from_legacy ? 1 : 0);
    return ESP_OK;
}

esp_err_t audio_profile_save_with_pins(audio_input_profile_t profile,
                                       const i2s_pin_set_t *custom_pins,
                                       i2s_pin_validation_t *out_validation)
{
    const i2s_board_pin_policy_t *policy = ensure_policy();
    i2s_pin_validation_t val = { .err = I2S_PIN_ERR_NONE, .conflict_pin = I2S_PIN_UNUSED, .field = NULL };

    if (!policy->has_i2s_audio) {
        val.err = I2S_PIN_ERR_NOT_SUPPORTED;
        if (out_validation != NULL) {
            *out_validation = val;
        }
        return ESP_ERR_NOT_SUPPORTED;
    }

    if (profile > AUDIO_INPUT_PROFILE_CUSTOM) {
        val.err = I2S_PIN_ERR_INVALID_PROFILE;
        if (out_validation != NULL) {
            *out_validation = val;
        }
        return ESP_ERR_INVALID_ARG;
    }

    bool write_pins = false;
    i2s_pin_set_t pins_to_save = s_saved_custom_pins;
    if (profile == AUDIO_INPUT_PROFILE_CUSTOM) {
        if (custom_pins != NULL) {
            pins_to_save = *custom_pins;
        }
        val = i2s_pin_validate_custom(policy, &pins_to_save);
        if (val.err != I2S_PIN_ERR_NONE) {
            if (out_validation != NULL) {
                *out_validation = val;
            }
            return ESP_ERR_INVALID_ARG;
        }
        write_pins = !s_has_saved_custom_pins || !pins_equal(&pins_to_save, &s_saved_custom_pins);
    }

    if (out_validation != NULL) {
        *out_validation = val;
    }

    bool write_profile = !s_has_saved_profile || s_saved_profile != profile;
    if (!write_profile && !write_pins) {
        ESP_LOGD(TAG, "audio profile unchanged (%s); skipping NVS write", i2s_profile_name(profile));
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

    if (write_profile) {
        err = nvs_set_u8(handle, AUDIO_PROFILE_NVS_KEY, (uint8_t)profile);
    }
    if (err == ESP_OK && write_pins) {
        audio_i2s_pins_blob_t blob;
        i2s_pins_blob_encode(&blob, &pins_to_save);
        err = nvs_set_blob(handle, AUDIO_PROFILE_NVS_KEY_PINS, &blob, sizeof(blob));
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save audio profile %s failed: %s",
                 i2s_profile_name(profile), esp_err_to_name(err));
        return err;
    }

    s_saved_profile = profile;
    s_has_saved_profile = true;
    if (profile == AUDIO_INPUT_PROFILE_CUSTOM) {
        s_saved_custom_pins = pins_to_save;
        s_has_saved_custom_pins = true;
    }
    ESP_LOGI(TAG, "audio profile saved for next boot: %s (bclk=%d ws=%d din=%d mclk=%d)",
             i2s_profile_name(profile),
             audio_profile_get_saved_pins().bclk,
             audio_profile_get_saved_pins().ws,
             audio_profile_get_saved_pins().din,
             audio_profile_get_saved_pins().mclk);
    return ESP_OK;
}

esp_err_t audio_profile_save(audio_input_profile_t profile)
{
    return audio_profile_save_with_pins(profile, NULL, NULL);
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
    s_saved_profile = audio_profile_get_default()->id;
    ESP_LOGI(TAG, "saved audio profile cleared; default will be used on next boot");
    return ESP_OK;
}
