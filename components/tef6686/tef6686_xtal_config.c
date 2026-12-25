#include "tef6686_xtal_config.h"

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#include <inttypes.h>

#define TEF_XTAL_NVS_NAMESPACE "tef"
#define TEF_XTAL_NVS_KEY       "xtal"

static const char *TAG = "tef_xtal";

static uint8_t s_active_xtal;
static uint8_t s_saved_xtal;
static bool s_has_saved_xtal;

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

bool tef6686_xtal_type_is_valid(uint8_t type)
{
    return type <= TEF6686_XTAL_TYPE_55M;
}

uint8_t tef6686_xtal_config_get_default(void)
{
    int configured = CONFIG_TEF_XTAL_TYPE;
    return (configured >= 0 && configured <= TEF6686_XTAL_TYPE_55M)
        ? (uint8_t)configured
        : TEF6686_XTAL_TYPE_4M;
}

uint8_t tef6686_xtal_config_get_active(void)
{
    return tef6686_xtal_type_is_valid(s_active_xtal) ? s_active_xtal : tef6686_xtal_config_get_default();
}

bool tef6686_xtal_config_get_saved(uint8_t *type)
{
    if (type != NULL) {
        *type = s_saved_xtal;
    }
    return s_has_saved_xtal;
}

const char *tef6686_xtal_type_name(uint8_t type)
{
    switch (type) {
    case TEF6686_XTAL_TYPE_4M:
        return "4m";
    case TEF6686_XTAL_TYPE_9216K:
        return "9216k";
    case TEF6686_XTAL_TYPE_12M:
        return "12m";
    case TEF6686_XTAL_TYPE_55M:
        return "55m";
    default:
        return "unknown";
    }
}

uint32_t tef6686_xtal_type_hz(uint8_t type)
{
    switch (type) {
    case TEF6686_XTAL_TYPE_4M:
        return 4000000U;
    case TEF6686_XTAL_TYPE_9216K:
        return 9216000U;
    case TEF6686_XTAL_TYPE_12M:
        return 12000000U;
    case TEF6686_XTAL_TYPE_55M:
        return 55000000U;
    default:
        return 0U;
    }
}

esp_err_t tef6686_xtal_config_init(void)
{
    s_active_xtal = tef6686_xtal_config_get_default();
    s_saved_xtal = s_active_xtal;
    s_has_saved_xtal = false;

    esp_err_t err = ensure_nvs_ready();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "using default TEF crystal after NVS init failure: %s", tef6686_xtal_type_name(s_active_xtal));
        return err;
    }

    nvs_handle_t handle;
    err = nvs_open(TEF_XTAL_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "no saved TEF crystal, using default: %s", tef6686_xtal_type_name(s_active_xtal));
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open TEF crystal NVS failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t stored = 0;
    err = nvs_get_u8(handle, TEF_XTAL_NVS_KEY, &stored);
    nvs_close(handle);

    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "no saved TEF crystal key, using default: %s", tef6686_xtal_type_name(s_active_xtal));
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "read TEF crystal failed: %s", esp_err_to_name(err));
        return err;
    }
    if (!tef6686_xtal_type_is_valid(stored)) {
        ESP_LOGW(TAG, "invalid saved TEF crystal=%u, using default: %s", stored, tef6686_xtal_type_name(s_active_xtal));
        return ESP_OK;
    }

    s_active_xtal = stored;
    s_saved_xtal = stored;
    s_has_saved_xtal = true;
    ESP_LOGI(TAG, "TEF crystal loaded: %s (%" PRIu32 " Hz)",
             tef6686_xtal_type_name(s_active_xtal),
             tef6686_xtal_type_hz(s_active_xtal));
    return ESP_OK;
}

esp_err_t tef6686_xtal_config_save(uint8_t type)
{
    if (!tef6686_xtal_type_is_valid(type)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_has_saved_xtal && s_saved_xtal == type) {
        ESP_LOGD(TAG, "TEF crystal unchanged (%s); skipping NVS write", tef6686_xtal_type_name(type));
        return ESP_OK;
    }

    esp_err_t err = ensure_nvs_ready();
    if (err != ESP_OK) {
        return err;
    }

    nvs_handle_t handle;
    err = nvs_open(TEF_XTAL_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open TEF crystal NVS for write failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_set_u8(handle, TEF_XTAL_NVS_KEY, type);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save TEF crystal %s failed: %s", tef6686_xtal_type_name(type), esp_err_to_name(err));
        return err;
    }

    s_saved_xtal = type;
    s_has_saved_xtal = true;
    ESP_LOGI(TAG, "TEF crystal saved for next boot: %s", tef6686_xtal_type_name(type));
    return ESP_OK;
}

esp_err_t tef6686_xtal_config_clear_saved(void)
{
    esp_err_t err = ensure_nvs_ready();
    if (err != ESP_OK) {
        return err;
    }

    nvs_handle_t handle;
    err = nvs_open(TEF_XTAL_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open TEF crystal NVS for clear failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_erase_key(handle, TEF_XTAL_NVS_KEY);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_OK;
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "clear saved TEF crystal failed: %s", esp_err_to_name(err));
        return err;
    }

    s_saved_xtal = tef6686_xtal_config_get_default();
    s_has_saved_xtal = false;
    ESP_LOGI(TAG, "saved TEF crystal cleared; default will be used on next boot");
    return ESP_OK;
}
