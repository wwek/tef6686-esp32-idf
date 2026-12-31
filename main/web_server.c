#include "web_server.h"
#include "app_settings.h"
#include "auth_manager.h"
#include "audio_enhancer.h"
#include "audio_profile.h"
#include "audio.h"
#include "dx_logbook.h"
#include "eibi_sync.h"
#include "logbook_service.h"
#include "presets_store.h"
#include "net_audio.h"
#include "rtsp_audio.h"
#include "storage_fs.h"
#include "tef6686_xtal_config.h"
#include "tuner_controller.h"
#include "tuner_rules.h"
#include "tuner_spectrum.h"
#include "web_audio_stream.h"
#include "wifi_manager.h"
#include "xdr_core.h"
#include "xdr_proto_util.h"
#include "xdr_tcp.h"
#include "version.h"
#include "esp_chip_info.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_flash.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "board_config.h"
#include "board_rtc.h"
#if CONFIG_SPIRAM
#include "esp_psram.h"
#endif
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "cJSON.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>

static const char *TAG = "web_server";

extern const uint8_t web_asset_index_html_gz_start[] asm("_binary_index_html_gz_start");
extern const uint8_t web_asset_index_html_gz_end[] asm("_binary_index_html_gz_end");
extern const uint8_t web_asset_common_css_gz_start[] asm("_binary_common_css_gz_start");
extern const uint8_t web_asset_common_css_gz_end[] asm("_binary_common_css_gz_end");
extern const uint8_t web_asset_common_js_gz_start[] asm("_binary_common_js_gz_start");
extern const uint8_t web_asset_common_js_gz_end[] asm("_binary_common_js_gz_end");
extern const uint8_t web_asset_settings_html_gz_start[] asm("_binary_settings_html_gz_start");
extern const uint8_t web_asset_settings_html_gz_end[] asm("_binary_settings_html_gz_end");
extern const uint8_t web_asset_system_html_gz_start[] asm("_binary_system_html_gz_start");
extern const uint8_t web_asset_system_html_gz_end[] asm("_binary_system_html_gz_end");

static httpd_handle_t s_server;
static bool s_reboot_pending;
static portMUX_TYPE s_http_diag_lock = portMUX_INITIALIZER_UNLOCKED;

typedef struct {
    uint32_t asset_response_count;
    uint64_t asset_response_total_us;
    uint32_t asset_response_max_us;
    uint32_t json_body_read_count;
    uint64_t json_body_read_total_us;
    uint32_t json_body_read_max_us;
    uint32_t json_response_count;
    uint64_t json_response_total_us;
    uint32_t json_response_max_us;
    uint32_t ota_recv_call_count;
    uint64_t ota_recv_total_us;
    uint32_t ota_recv_max_us;
    uint32_t ota_recv_timeout_retries;
    uint32_t ota_recv_failures;
} http_diagnostics_t;

static http_diagnostics_t s_http_diag;

static esp_err_t set_common_response_headers(httpd_req_t *req);

#define OTA_RECV_BUFFER_SIZE 2048
#define OTA_RECV_TIMEOUT_LIMIT 30
#define OTA_APP_DESC_OFFSET (sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t))
#define OTA_APP_HEADER_MIN_SIZE (OTA_APP_DESC_OFFSET + sizeof(uint32_t))

static void http_diag_record_asset_response(uint32_t duration_us)
{
    taskENTER_CRITICAL(&s_http_diag_lock);
    s_http_diag.asset_response_count++;
    s_http_diag.asset_response_total_us += duration_us;
    if (duration_us > s_http_diag.asset_response_max_us) {
        s_http_diag.asset_response_max_us = duration_us;
    }
    taskEXIT_CRITICAL(&s_http_diag_lock);
}

static void http_diag_record_json_body_read(uint32_t duration_us)
{
    taskENTER_CRITICAL(&s_http_diag_lock);
    s_http_diag.json_body_read_count++;
    s_http_diag.json_body_read_total_us += duration_us;
    if (duration_us > s_http_diag.json_body_read_max_us) {
        s_http_diag.json_body_read_max_us = duration_us;
    }
    taskEXIT_CRITICAL(&s_http_diag_lock);
}

static void http_diag_record_json_response(uint32_t duration_us)
{
    taskENTER_CRITICAL(&s_http_diag_lock);
    s_http_diag.json_response_count++;
    s_http_diag.json_response_total_us += duration_us;
    if (duration_us > s_http_diag.json_response_max_us) {
        s_http_diag.json_response_max_us = duration_us;
    }
    taskEXIT_CRITICAL(&s_http_diag_lock);
}

static void http_diag_record_ota_recv(uint32_t duration_us, uint32_t timeout_retries, bool failed)
{
    taskENTER_CRITICAL(&s_http_diag_lock);
    s_http_diag.ota_recv_call_count++;
    s_http_diag.ota_recv_total_us += duration_us;
    s_http_diag.ota_recv_timeout_retries += timeout_retries;
    if (duration_us > s_http_diag.ota_recv_max_us) {
        s_http_diag.ota_recv_max_us = duration_us;
    }
    if (failed) {
        s_http_diag.ota_recv_failures++;
    }
    taskEXIT_CRITICAL(&s_http_diag_lock);
}

static void reboot_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(750));
    esp_err_t flush_err = app_settings_flush_pending();
    if (flush_err != ESP_OK) {
        ESP_LOGE(TAG, "pre-reboot settings flush failed: %s (continuing reboot)",
                 esp_err_to_name(flush_err));
    }
    ESP_LOGW(TAG, "reboot requested from web admin");
    esp_restart();
}

static bool ota_upload_has_app_header(const char *data, size_t len)
{
    if (data == NULL || len < OTA_APP_HEADER_MIN_SIZE) {
        return false;
    }

    if ((uint8_t)data[0] != ESP_IMAGE_HEADER_MAGIC) {
        return false;
    }

    uint32_t app_magic = 0;
    memcpy(&app_magic, data + OTA_APP_DESC_OFFSET, sizeof(app_magic));
    return app_magic == ESP_APP_DESC_MAGIC_WORD;
}

static int ota_recv_chunk(httpd_req_t *req, char *buffer, size_t max_len,
                          const esp_partition_t *update, size_t received, size_t total)
{
    int64_t start_us = esp_timer_get_time();
    int timeout_count = 0;
    while (true) {
        int ret = httpd_req_recv(req, buffer, max_len);
        if (ret == HTTPD_SOCK_ERR_TIMEOUT && timeout_count < OTA_RECV_TIMEOUT_LIMIT) {
            timeout_count++;
            continue;
        }
        if (ret <= 0) {
            ESP_LOGE(TAG,
                     "OTA recv failed for %s after %u/%u bytes: ret=%d",
                     update ? update->label : "unknown",
                     (unsigned)received,
                     (unsigned)total,
                     ret);
        }
        http_diag_record_ota_recv((uint32_t)(esp_timer_get_time() - start_us),
                                  (uint32_t)timeout_count,
                                  ret <= 0);
        return ret;
    }
}

static const char *wifi_mode_name(wifi_mgr_mode_t mode)
{
    switch (mode) {
    case WIFI_MGR_MODE_OFF:
        return "OFF";
    case WIFI_MGR_MODE_AP:
        return "AP";
    case WIFI_MGR_MODE_STA:
        return "STA";
    case WIFI_MGR_MODE_APSTA:
        return "APSTA";
    default:
        return "UNKNOWN";
    }
}

static const char *chip_model_name(esp_chip_model_t model)
{
    switch (model) {
    case CHIP_ESP32:
        return "ESP32";
    case CHIP_ESP32S2:
        return "ESP32-S2";
    case CHIP_ESP32S3:
        return "ESP32-S3";
    case CHIP_ESP32C3:
        return "ESP32-C3";
    case CHIP_ESP32C2:
        return "ESP32-C2";
    case CHIP_ESP32C6:
        return "ESP32-C6";
    case CHIP_ESP32H2:
        return "ESP32-H2";
    case CHIP_ESP32P4:
        return "ESP32-P4";
    case CHIP_ESP32C61:
        return "ESP32-C61";
#if defined(CHIP_ESP32C5)
    case CHIP_ESP32C5:
        return "ESP32-C5";
#endif
    case CHIP_POSIX_LINUX:
        return "POSIX";
    default:
        return "UNKNOWN";
    }
}

static uint32_t configured_flash_size_bytes(void)
{
#if CONFIG_ESPTOOLPY_FLASHSIZE_1MB
    return 1U * 1024U * 1024U;
#elif CONFIG_ESPTOOLPY_FLASHSIZE_2MB
    return 2U * 1024U * 1024U;
#elif CONFIG_ESPTOOLPY_FLASHSIZE_4MB
    return 4U * 1024U * 1024U;
#elif CONFIG_ESPTOOLPY_FLASHSIZE_8MB
    return 8U * 1024U * 1024U;
#elif CONFIG_ESPTOOLPY_FLASHSIZE_16MB
    return 16U * 1024U * 1024U;
#elif CONFIG_ESPTOOLPY_FLASHSIZE_32MB
    return 32U * 1024U * 1024U;
#elif CONFIG_ESPTOOLPY_FLASHSIZE_64MB
    return 64U * 1024U * 1024U;
#elif CONFIG_ESPTOOLPY_FLASHSIZE_128MB
    return 128U * 1024U * 1024U;
#else
    return 0;
#endif
}

static uint32_t get_flash_size_bytes(void)
{
    uint32_t flash_size = 0;

    if (esp_flash_get_physical_size(NULL, &flash_size) == ESP_OK && flash_size > 0) {
        return flash_size;
    }
    if (esp_flash_get_size(NULL, &flash_size) == ESP_OK && flash_size > 0) {
        return flash_size;
    }

    return configured_flash_size_bytes();
}

static const char *get_preferred_wifi_ip(char *buf, size_t buf_len, wifi_mgr_mode_t mode)
{
    const char *sta_ip = wifi_manager_get_ip();
    if (sta_ip && buf && buf_len > 0) {
        strncpy(buf, sta_ip, buf_len - 1);
        buf[buf_len - 1] = '\0';
        return buf;
    }

    if (mode == WIFI_MGR_MODE_AP || mode == WIFI_MGR_MODE_APSTA) {
        esp_netif_t *ap_netif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
        esp_netif_ip_info_t ip_info = {0};
        if (ap_netif != NULL &&
            esp_netif_get_ip_info(ap_netif, &ip_info) == ESP_OK &&
            ip_info.ip.addr != 0 &&
            buf && buf_len > 0) {
            snprintf(buf, buf_len, IPSTR, IP2STR(&ip_info.ip));
            return buf;
        }
    }

    return NULL;
}

static void http_audio_on_fd_closed(int sockfd);

// Called by httpd when ANY session closes.
static void http_session_close_cb(httpd_handle_t hd, int sockfd)
{
    (void)hd;
    http_audio_on_fd_closed(sockfd);
    close(sockfd);
}

// --- Helpers ---

static esp_err_t set_common_response_headers(httpd_req_t *req)
{
    return httpd_resp_set_hdr(req, "Connection", "close");
}

static esp_err_t set_short_response_headers(httpd_req_t *req)
{
    esp_err_t err = set_common_response_headers(req);
    if (err != ESP_OK) return err;
    return httpd_resp_set_hdr(req, "Cache-Control", "no-store");
}

static esp_err_t set_cached_asset_response_headers(httpd_req_t *req)
{
    esp_err_t err = set_common_response_headers(req);
    if (err != ESP_OK) return err;
    return httpd_resp_set_hdr(req, "Cache-Control", "public, max-age=31536000, immutable");
}

static esp_err_t send_json_response(httpd_req_t *req, cJSON *root)
{
    int64_t start_us = esp_timer_get_time();
    if (root == NULL) {
        esp_err_t err = set_short_response_headers(req);
        if (err != ESP_OK) return err;
        httpd_resp_set_status(req, "500 Internal Server Error");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"json allocation failed\"}");
    }

    esp_err_t err = set_short_response_headers(req);
    if (err != ESP_OK) return err;
    err = httpd_resp_set_type(req, "application/json");
    if (err != ESP_OK) return err;
    char *json = cJSON_PrintUnformatted(root);
    if (json == NULL) {
        ESP_LOGE(TAG, "JSON print failed for %s", req->uri);
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"json print failed\"}");
    }
    err = httpd_resp_sendstr(req, json);
    free(json);
    http_diag_record_json_response((uint32_t)(esp_timer_get_time() - start_us));
    return err;
}

static esp_err_t send_json_error(httpd_req_t *req, const char *status, const char *error)
{
    esp_err_t err = set_short_response_headers(req);
    if (err != ESP_OK) return err;
    err = httpd_resp_set_type(req, "application/json");
    if (err != ESP_OK) return err;
    httpd_resp_set_status(req, status);
    char body[96];
    snprintf(body, sizeof(body), "{\"ok\":false,\"error\":\"%s\"}", error);
    return httpd_resp_sendstr(req, body);
}

static esp_err_t send_rate_limited_error(httpd_req_t *req)
{
    esp_err_t err = set_short_response_headers(req);
    if (err != ESP_OK) return err;
    err = httpd_resp_set_hdr(req, "Retry-After", "10");
    if (err != ESP_OK) return err;
    err = httpd_resp_set_type(req, "application/json");
    if (err != ESP_OK) return err;
    httpd_resp_set_status(req, "429 Too Many Requests");
    return httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"rate_limited\"}");
}

static esp_err_t read_json_body(httpd_req_t *req, cJSON **root)
{
    int64_t start_us = esp_timer_get_time();
    if (root == NULL || req->content_len == 0 || req->content_len > 1024) {
        return ESP_ERR_INVALID_ARG;
    }

    char body[1025];
    size_t received = 0;
    while (received < req->content_len) {
        int ret = httpd_req_recv(req, body + received, req->content_len - received);
        if (ret <= 0) {
            return ESP_FAIL;
        }
        received += (size_t)ret;
    }
    body[received] = '\0';

    *root = cJSON_ParseWithLength(body, received);
    http_diag_record_json_body_read((uint32_t)(esp_timer_get_time() - start_us));
    if (*root == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!cJSON_IsObject(*root)) {
        cJSON_Delete(*root);
        *root = NULL;
        return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
}

static bool request_has_valid_auth(httpd_req_t *req)
{
    char header[96] = {0};
    if (httpd_req_get_hdr_value_str(req, "Authorization", header, sizeof(header)) != ESP_OK) {
        return false;
    }

    const char prefix[] = "Bearer ";
    if (strncmp(header, prefix, strlen(prefix)) != 0) {
        return false;
    }
    return auth_manager_verify_token(header + strlen(prefix));
}

static esp_err_t require_auth(httpd_req_t *req)
{
    if (request_has_valid_auth(req)) {
        return ESP_OK;
    }
    return send_json_error(req, "401 Unauthorized", "auth_required");
}

static bool json_get_bool(cJSON *root, const char *name, bool *value)
{
    cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
    if (item == NULL) {
        return false;
    }
    if (!cJSON_IsBool(item)) {
        return false;
    }
    *value = cJSON_IsTrue(item);
    return true;
}

static esp_err_t json_read_bool(cJSON *root, const char *name, bool *value, bool *present)
{
    cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
    *present = item != NULL;
    if (item == NULL) {
        return ESP_OK;
    }
    if (!cJSON_IsBool(item)) {
        return ESP_ERR_INVALID_ARG;
    }
    *value = cJSON_IsTrue(item);
    return ESP_OK;
}

static esp_err_t json_read_int(cJSON *root, const char *name, int *value, bool *present)
{
    cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
    *present = item != NULL;
    if (item == NULL) {
        return ESP_OK;
    }
    if (!cJSON_IsNumber(item)) {
        return ESP_ERR_INVALID_ARG;
    }
    *value = item->valueint;
    return ESP_OK;
}

static const char *json_get_string(cJSON *root, const char *name)
{
    cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
    if (item == NULL || !cJSON_IsString(item)) {
        return NULL;
    }
    return item->valuestring;
}

static esp_err_t json_read_string(cJSON *root, const char *name, const char **value, bool *present)
{
    cJSON *item = cJSON_GetObjectItemCaseSensitive(root, name);
    *present = item != NULL;
    if (item == NULL) {
        return ESP_OK;
    }
    if (!cJSON_IsString(item)) {
        return ESP_ERR_INVALID_ARG;
    }
    *value = item->valuestring;
    return ESP_OK;
}

static esp_err_t parse_band_name(const char *band, tef_band_t *target_band)
{
    if (band == NULL || target_band == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (strcmp(band, "FM") == 0) {
        *target_band = TEF_BAND_FM;
    } else if (strcmp(band, "MW") == 0 || strcmp(band, "AM") == 0) {
        *target_band = TEF_BAND_MW;
    } else if (strcmp(band, "LW") == 0) {
        *target_band = TEF_BAND_LW;
    } else if (strcmp(band, "SW") == 0) {
        *target_band = TEF_BAND_SW;
    } else {
        return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
}

static esp_err_t parse_ext_band_name(const char *band, tef_band_t *target_band)
{
    if (band == NULL || target_band == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (strcasecmp(band, "FM") == 0) {
        *target_band = TEF_BAND_FM;
    } else if (strcasecmp(band, "OIRT") == 0) {
        *target_band = TEF_BAND_OIRT;
    } else if (strcasecmp(band, "AIR") == 0) {
        *target_band = TEF_BAND_AIR;
    } else if (strcasecmp(band, "LW") == 0) {
        *target_band = TEF_BAND_LW;
    } else if (strcasecmp(band, "MW") == 0 || strcasecmp(band, "AM") == 0) {
        *target_band = TEF_BAND_MW;
    } else if (strcasecmp(band, "SW") == 0) {
        *target_band = TEF_BAND_SW;
    } else {
        return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
}

static void set_candidate_frequency(app_tuner_settings_t *settings, tef_band_t band, uint32_t freq_khz)
{
    settings->active_band = band;
    switch (band) {
    case TEF_BAND_FM:
        settings->fm_freq_khz = freq_khz;
        break;
    case TEF_BAND_LW:
        settings->lw_freq_khz = freq_khz;
        break;
    case TEF_BAND_MW:
        settings->mw_freq_khz = freq_khz;
        break;
    case TEF_BAND_SW:
        settings->sw_freq_khz = freq_khz;
        break;
    default:
        break;
    }
}

static esp_err_t apply_tuner_settings_from_json(cJSON *root)
{
    int int_value = 0;
    bool bool_value = false;
    esp_err_t err = ESP_OK;
    bool present = false;
    app_tuner_settings_t candidate = {0};

    if (root == NULL || !cJSON_IsObject(root)) {
        return ESP_ERR_INVALID_ARG;
    }

    app_settings_get_tuner(&candidate);

    err = json_read_int(root, "volume", &int_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        if (int_value < 0 || int_value > 100) return ESP_ERR_INVALID_ARG;
        candidate.volume = (uint8_t)int_value;
    }
    err = json_read_bool(root, "muted", &bool_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        candidate.muted = bool_value;
    }
    err = json_read_int(root, "deemphasis_us", &int_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        if (int_value != 0 && int_value != 50 && int_value != 75) return ESP_ERR_INVALID_ARG;
        candidate.deemphasis_us = (uint16_t)int_value;
    }
    err = json_read_bool(root, "softmute_fm", &bool_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        candidate.softmute_fm = bool_value;
    }
    err = json_read_bool(root, "softmute_am", &bool_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        candidate.softmute_am = bool_value;
    }
    err = json_read_int(root, "fm_bandwidth_khz", &int_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        if (int_value < 0 || int_value > UINT16_MAX ||
            !tuner_rule_fm_bw_khz_valid((uint16_t)int_value)) {
            return ESP_ERR_INVALID_ARG;
        }
        candidate.fm_bandwidth_khz = (uint16_t)int_value;
    }
    err = json_read_int(root, "am_bandwidth_khz", &int_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        if (int_value <= 0 || int_value > UINT16_MAX ||
            !tuner_rule_am_bw_khz_valid((uint16_t)int_value)) {
            return ESP_ERR_INVALID_ARG;
        }
        candidate.am_bandwidth_khz = (uint16_t)int_value;
    }
    err = json_read_int(root, "agc_index", &int_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        if (int_value < 0 || int_value > UINT8_MAX) return ESP_ERR_INVALID_ARG;
        candidate.agc_index = (uint8_t)int_value;
    }
    err = json_read_int(root, "audio_mode", &int_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        if (int_value < TUNER_XDR_AUDIO_MODE_STEREO_AUTO || int_value > TUNER_XDR_AUDIO_MODE_MPX) {
            return ESP_ERR_INVALID_ARG;
        }
        candidate.audio_mode = (tuner_xdr_audio_mode_t)int_value;
    }
    err = json_read_bool(root, "ims_enabled", &bool_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        candidate.ims_enabled = bool_value;
    }
    err = json_read_bool(root, "eq_enabled", &bool_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        candidate.eq_enabled = bool_value;
    }
    err = json_read_bool(root, "auto_squelch_enabled", &bool_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        candidate.auto_squelch_enabled = bool_value;
    }
    err = json_read_int(root, "squelch_threshold_db", &int_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        if (int_value < TUNER_RULE_SQUELCH_MIN_DB || int_value > TUNER_RULE_SQUELCH_MAX_DB) {
            return ESP_ERR_INVALID_ARG;
        }
        candidate.squelch_threshold_db = (int16_t)int_value;
    }

    const char *band = NULL;
    err = json_read_string(root, "band", &band, &present);
    if (err != ESP_OK) return err;
    tef_band_t target_band = candidate.active_band;
    if (present) {
        err = parse_band_name(band, &target_band);
        if (err != ESP_OK) return err;
        candidate.active_band = target_band;
    }
    err = json_read_int(root, "freq_khz", &int_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        if (int_value <= 0 ||
            !tuner_rule_band_freq_khz_valid((int)target_band, (uint32_t)int_value)) {
            return ESP_ERR_INVALID_ARG;
        }
        set_candidate_frequency(&candidate, target_band, (uint32_t)int_value);
    }

    return app_settings_update_tuner(&candidate, "web_tuner_settings");
}

static esp_err_t apply_device_settings_from_json(cJSON *root)
{
    int int_value = 0;
    esp_err_t err = ESP_OK;
    bool present = false;
    app_device_settings_t candidate = {0};

    if (root == NULL || !cJSON_IsObject(root)) {
        return ESP_ERR_INVALID_ARG;
    }

    app_settings_get_device(&candidate);

    err = json_read_int(root, "antenna_index", &int_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        if (int_value < 0 || int_value > UINT8_MAX) return ESP_ERR_INVALID_ARG;
        candidate.antenna_index = (uint8_t)int_value;
    }
    err = json_read_int(root, "digital_audio_gain_db", &int_value, &present);
    if (err != ESP_OK) return err;
    if (present) {
        if (int_value < 0 || int_value > APP_DIGITAL_AUDIO_GAIN_DB_MAX) return ESP_ERR_INVALID_ARG;
        candidate.digital_audio_gain_db = (uint8_t)int_value;
    }

    return app_settings_update_device(&candidate, "web_device_settings");
}

static const char *audio_mode_name(tuner_xdr_audio_mode_t mode)
{
    switch (mode) {
    case TUNER_XDR_AUDIO_MODE_STEREO_AUTO:
        return "auto";
    case TUNER_XDR_AUDIO_MODE_FORCED_MONO:
        return "mono";
    case TUNER_XDR_AUDIO_MODE_MPX:
        return "mpx";
    default:
        return "unknown";
    }
}

static void add_tuner_settings_state(cJSON *root, const app_tuner_settings_t *settings)
{
    if (root == NULL || settings == NULL) {
        return;
    }

    cJSON_AddNumberToObject(root, "volume", settings->volume);
    cJSON_AddBoolToObject(root, "muted", settings->muted);
    cJSON_AddStringToObject(root, "active_band", tef_band_name(settings->active_band));
    cJSON_AddNumberToObject(root, "fm_freq_khz", settings->fm_freq_khz);
    cJSON_AddNumberToObject(root, "lw_freq_khz", settings->lw_freq_khz);
    cJSON_AddNumberToObject(root, "mw_freq_khz", settings->mw_freq_khz);
    cJSON_AddNumberToObject(root, "sw_freq_khz", settings->sw_freq_khz);
    cJSON_AddNumberToObject(root, "deemphasis_us", settings->deemphasis_us);
    cJSON_AddNumberToObject(root, "fm_bandwidth_khz", settings->fm_bandwidth_khz);
    cJSON_AddNumberToObject(root, "am_bandwidth_khz", settings->am_bandwidth_khz);
    cJSON_AddNumberToObject(root, "agc_index", settings->agc_index);
    cJSON_AddNumberToObject(root, "audio_mode", settings->audio_mode);
    cJSON_AddStringToObject(root, "audio_mode_name", audio_mode_name(settings->audio_mode));
    cJSON_AddBoolToObject(root, "softmute_fm", settings->softmute_fm);
    cJSON_AddBoolToObject(root, "softmute_am", settings->softmute_am);
    cJSON_AddBoolToObject(root, "ims_enabled", settings->ims_enabled);
    cJSON_AddBoolToObject(root, "eq_enabled", settings->eq_enabled);
    cJSON_AddBoolToObject(root, "auto_squelch_enabled", settings->auto_squelch_enabled);
    cJSON_AddNumberToObject(root, "squelch_threshold_db", settings->squelch_threshold_db);
}

static void add_tcp_runtime_status(cJSON *root, const app_device_settings_t *settings)
{
    if (root == NULL || settings == NULL) {
        return;
    }
    wifi_mgr_mode_t mode = wifi_manager_get_mode();
    bool wifi_ready = wifi_manager_is_connected() ||
                      mode == WIFI_MGR_MODE_AP ||
                      mode == WIFI_MGR_MODE_APSTA;
    bool listening = xdr_tcp_is_listening();
    const char *reason = xdr_tcp_status_reason(settings->tcp_enabled,
                                               settings->tcp_password[0] != '\0',
                                               wifi_ready,
                                               listening);
    cJSON_AddBoolToObject(root, "tcp_listening", listening);
    cJSON_AddBoolToObject(root, "tcp_client_connected", xdr_tcp_is_client_connected());
    cJSON_AddStringToObject(root, "tcp_status_reason", reason);
}

static cJSON *create_i2s_pins_json(const i2s_pin_set_t *pins)
{
    cJSON *obj = cJSON_CreateObject();
    if (obj == NULL || pins == NULL) {
        cJSON_Delete(obj);
        return NULL;
    }
    cJSON_AddNumberToObject(obj, "bclk", pins->bclk);
    cJSON_AddNumberToObject(obj, "ws", pins->ws);
    cJSON_AddNumberToObject(obj, "din", pins->din);
    cJSON_AddNumberToObject(obj, "mclk", pins->mclk);
    return obj;
}

static void add_i2s_template_entry(cJSON *templates,
                                   const i2s_board_pin_policy_t *policy,
                                   audio_input_profile_t profile,
                                   const i2s_pin_set_t *custom_pins)
{
    if (templates == NULL) {
        return;
    }
    i2s_pin_set_t pins = i2s_pin_resolve_for_profile(policy, profile, custom_pins);
    bool enabled = i2s_profile_is_enabled(policy, profile);
    bool master = enabled && i2s_profile_is_master(profile, &pins);
    cJSON *entry = cJSON_CreateObject();
    if (entry == NULL) {
        return;
    }
    cJSON_AddNumberToObject(entry, "bclk", pins.bclk);
    cJSON_AddNumberToObject(entry, "ws", pins.ws);
    cJSON_AddNumberToObject(entry, "din", pins.din);
    cJSON_AddNumberToObject(entry, "mclk", pins.mclk);
    cJSON_AddStringToObject(entry, "role", !enabled ? "off" : (master ? "master" : "slave"));
    cJSON_AddNumberToObject(entry, "i2s_bits", !enabled ? 0 : (master ? 32 : 16));
    cJSON_AddBoolToObject(entry, "i2s_enabled", enabled);
    cJSON_AddItemToObject(templates, i2s_profile_name(profile), entry);
}

static void add_i2s_config_state(cJSON *root)
{
    if (root == NULL) {
        return;
    }
    const audio_profile_config_t *active = audio_profile_get_active();
    const i2s_board_pin_policy_t *policy = audio_profile_get_board_policy();
    audio_input_profile_t next_profile = audio_profile_get_next();
    i2s_pin_set_t active_pins = audio_profile_get_active_pins();
    i2s_pin_set_t saved_pins = audio_profile_get_saved_pins();
    i2s_pin_set_t custom_pins = audio_profile_get_custom_pins();
    bool has_i2s = (BOARD_HAS_I2S_AUDIO != 0);
    bool i2s_active = has_i2s && active->i2s_enabled;
    int gpio_min = 0;
    int gpio_max = 48;
    if (policy != NULL) {
        i2s_pin_gpio_range(policy->chip_family, &gpio_min, &gpio_max);
    }

    cJSON_AddBoolToObject(root, "has_i2s_audio", has_i2s);
    cJSON_AddBoolToObject(root, "audio_i2s_active", i2s_active);
    cJSON_AddStringToObject(root, "audio_profile", active->name);
    cJSON_AddStringToObject(root, "audio_profile_saved", i2s_profile_name(next_profile));
    cJSON_AddBoolToObject(root, "audio_profile_reboot_required", audio_profile_reboot_required());
    cJSON_AddStringToObject(root, "audio_i2s_role",
                            !i2s_active ? "off" : (active->i2s_master ? "master" : "slave"));
    cJSON_AddNumberToObject(root, "audio_mclk_pin", active->mclk_pin);

    cJSON *j_active = create_i2s_pins_json(&active_pins);
    if (j_active != NULL) {
        cJSON_AddItemToObject(root, "audio_i2s_pins", j_active);
    }
    cJSON *j_saved = create_i2s_pins_json(&saved_pins);
    if (j_saved != NULL) {
        cJSON_AddItemToObject(root, "audio_i2s_saved_pins", j_saved);
    }
    cJSON *j_custom = create_i2s_pins_json(&custom_pins);
    if (j_custom != NULL) {
        cJSON_AddItemToObject(root, "audio_i2s_custom_pins", j_custom);
    }

    cJSON *templates = cJSON_CreateObject();
    if (templates != NULL) {
        add_i2s_template_entry(templates, policy, AUDIO_INPUT_PROFILE_DISABLED, NULL);
        add_i2s_template_entry(templates, policy, AUDIO_INPUT_PROFILE_TEF6686_I2S, NULL);
        add_i2s_template_entry(templates, policy, AUDIO_INPUT_PROFILE_EXTERNAL_I2S, NULL);
        add_i2s_template_entry(templates, policy, AUDIO_INPUT_PROFILE_CUSTOM, &custom_pins);
        cJSON_AddItemToObject(root, "audio_i2s_templates", templates);
    }

    cJSON *range = cJSON_CreateObject();
    if (range != NULL) {
        cJSON_AddNumberToObject(range, "min", gpio_min);
        cJSON_AddNumberToObject(range, "max", gpio_max);
        cJSON_AddItemToObject(root, "audio_i2s_gpio_range", range);
    }
    if (policy != NULL) {
        cJSON_AddNumberToObject(root, "board_i2c_sda_pin", policy->i2c_sda_pin);
        cJSON_AddNumberToObject(root, "board_i2c_scl_pin", policy->i2c_scl_pin);
    }
}

static esp_err_t send_i2s_validation_error(httpd_req_t *req, const i2s_pin_validation_t *val)
{
    const char *code = (val != NULL) ? i2s_pin_err_code(val->err) : "invalid_arg";
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return send_json_error(req, "400 Bad Request", code);
    }
    cJSON_AddBoolToObject(root, "ok", false);
    cJSON_AddStringToObject(root, "error", code);
    if (val != NULL && val->field != NULL) {
        cJSON_AddStringToObject(root, "field", val->field);
    }
    if (val != NULL && val->conflict_pin != I2S_PIN_UNUSED) {
        cJSON_AddNumberToObject(root, "conflict_pin", val->conflict_pin);
    }
    httpd_resp_set_status(req, "400 Bad Request");
    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t parse_i2s_pin_int(cJSON *obj,
                                   const char *key1,
                                   const char *key2,
                                   bool required,
                                   int8_t default_val,
                                   const char *field_name,
                                   int8_t *out_pin,
                                   bool *out_present,
                                   i2s_pin_validation_t *out_val)
{
    int v = 0;
    bool present = false;
    const char *used_key = key1;
    if (key1 != NULL && cJSON_GetObjectItemCaseSensitive(obj, key1) != NULL) {
        used_key = key1;
    } else if (key2 != NULL && cJSON_GetObjectItemCaseSensitive(obj, key2) != NULL) {
        used_key = key2;
    }

    esp_err_t err = (used_key != NULL) ? json_read_int(obj, used_key, &v, &present) : ESP_OK;
    if (err != ESP_OK) {
        if (out_val != NULL) {
            out_val->err = I2S_PIN_ERR_OUT_OF_RANGE;
            out_val->conflict_pin = I2S_PIN_UNUSED;
            out_val->field = field_name;
        }
        return ESP_ERR_INVALID_ARG;
    }
    if (out_present != NULL) {
        *out_present = present;
    }
    if (!present) {
        if (required) {
            if (out_val != NULL) {
                out_val->err = I2S_PIN_ERR_REQUIRED;
                out_val->conflict_pin = I2S_PIN_UNUSED;
                out_val->field = field_name;
            }
            return ESP_ERR_INVALID_ARG;
        }
        *out_pin = default_val;
        return ESP_OK;
    }
    if (v < -1 || v > 127) {
        if (out_val != NULL) {
            out_val->err = I2S_PIN_ERR_OUT_OF_RANGE;
            out_val->conflict_pin = (v >= -128 && v <= 127) ? (int8_t)v : I2S_PIN_UNUSED;
            out_val->field = field_name;
        }
        return ESP_ERR_INVALID_ARG;
    }
    *out_pin = (int8_t)v;
    return ESP_OK;
}

static esp_err_t parse_i2s_pins_from_body(cJSON *body,
                                          bool require_pins,
                                          i2s_pin_set_t *out_pins,
                                          bool *out_any_present,
                                          i2s_pin_validation_t *out_val)
{
    i2s_pin_set_t fallback = audio_profile_get_custom_pins();
    *out_pins = fallback;
    if (out_any_present != NULL) {
        *out_any_present = false;
    }
    if (body == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *pins_obj = cJSON_GetObjectItemCaseSensitive(body, "pins");
    if (pins_obj == NULL) {
        pins_obj = cJSON_GetObjectItemCaseSensitive(body, "i2s_pins");
    }
    if (pins_obj != NULL) {
        if (!cJSON_IsObject(pins_obj)) {
            if (out_val != NULL) {
                out_val->err = I2S_PIN_ERR_OUT_OF_RANGE;
                out_val->conflict_pin = I2S_PIN_UNUSED;
                out_val->field = "pins";
            }
            return ESP_ERR_INVALID_ARG;
        }
        bool pb = false, pw = false, pd = false, pm = false;
        if (parse_i2s_pin_int(pins_obj, "bclk", NULL, require_pins, fallback.bclk, "bclk",
                              &out_pins->bclk, &pb, out_val) != ESP_OK ||
            parse_i2s_pin_int(pins_obj, "ws", NULL, require_pins, fallback.ws, "ws",
                              &out_pins->ws, &pw, out_val) != ESP_OK ||
            parse_i2s_pin_int(pins_obj, "din", "data", require_pins, fallback.din, "din",
                              &out_pins->din, &pd, out_val) != ESP_OK ||
            parse_i2s_pin_int(pins_obj, "mclk", NULL, false, I2S_PIN_UNUSED, "mclk",
                              &out_pins->mclk, &pm, out_val) != ESP_OK) {
            return ESP_ERR_INVALID_ARG;
        }
        if (out_any_present != NULL) {
            *out_any_present = true;
        }
        return ESP_OK;
    }

    bool pb = false, pw = false, pd = false, pm = false;
    bool has_flat = (cJSON_GetObjectItemCaseSensitive(body, "i2s_bclk") != NULL ||
                     cJSON_GetObjectItemCaseSensitive(body, "i2s_ws") != NULL ||
                     cJSON_GetObjectItemCaseSensitive(body, "i2s_din") != NULL ||
                     cJSON_GetObjectItemCaseSensitive(body, "i2s_mclk") != NULL ||
                     cJSON_GetObjectItemCaseSensitive(body, "bclk") != NULL ||
                     cJSON_GetObjectItemCaseSensitive(body, "ws") != NULL ||
                     cJSON_GetObjectItemCaseSensitive(body, "din") != NULL ||
                     cJSON_GetObjectItemCaseSensitive(body, "mclk") != NULL);
    if (!has_flat && !require_pins) {
        return ESP_OK;
    }
    if (parse_i2s_pin_int(body, "i2s_bclk", "bclk", require_pins, fallback.bclk, "bclk",
                          &out_pins->bclk, &pb, out_val) != ESP_OK ||
        parse_i2s_pin_int(body, "i2s_ws", "ws", require_pins, fallback.ws, "ws",
                          &out_pins->ws, &pw, out_val) != ESP_OK ||
        parse_i2s_pin_int(body, "i2s_din", "din", require_pins, fallback.din, "din",
                          &out_pins->din, &pd, out_val) != ESP_OK ||
        parse_i2s_pin_int(body, "i2s_mclk", "mclk", false, I2S_PIN_UNUSED, "mclk",
                          &out_pins->mclk, &pm, out_val) != ESP_OK) {
        return ESP_ERR_INVALID_ARG;
    }
    if (out_any_present != NULL) {
        *out_any_present = pb || pw || pd || pm;
    }
    return ESP_OK;
}

static void add_device_settings_state(cJSON *root, const app_device_settings_t *settings)
{
    if (root == NULL || settings == NULL) {
        return;
    }

    cJSON_AddNumberToObject(root, "antenna_index", settings->antenna_index);
    cJSON_AddBoolToObject(root, "ble_enabled", settings->ble_enabled);
    cJSON_AddBoolToObject(root, "tcp_enabled", settings->tcp_enabled);
    cJSON_AddBoolToObject(root, "tcp_password_set", settings->tcp_password[0] != '\0');
    cJSON_AddNumberToObject(root, "tcp_port", settings->tcp_port);
    add_tcp_runtime_status(root, settings);
    cJSON_AddBoolToObject(root, "net_audio_enabled", settings->net_audio_enabled);
    cJSON_AddStringToObject(root, "net_audio_host", settings->net_audio_host);
    cJSON_AddNumberToObject(root, "net_audio_port", settings->net_audio_port);
    cJSON_AddBoolToObject(root, "net_audio_running", net_audio_is_running());
    cJSON_AddBoolToObject(root, "rtsp_enabled", settings->rtsp_enabled);
    cJSON_AddNumberToObject(root, "rtsp_port", settings->rtsp_port);
    cJSON_AddBoolToObject(root, "rtsp_listening", rtsp_audio_is_listening());
    cJSON_AddBoolToObject(root, "rtsp_playing", rtsp_audio_is_playing());
    cJSON_AddNumberToObject(root, "digital_audio_gain_db", settings->digital_audio_gain_db);
    add_i2s_config_state(root);
}

static void add_wifi_state(cJSON *root)
{
    if (root == NULL) {
        return;
    }

    char ap_ssid[32] = {0};
    char sta_ssid[33] = {0};
    const char *ip = wifi_manager_get_ip();
    const char *ipv6 = wifi_manager_get_ipv6();
    wifi_mgr_mode_t mode = wifi_manager_get_mode();
    wifi_static_ip_cfg_t st_ip = {0};

    wifi_manager_get_ap_ssid(ap_ssid, sizeof(ap_ssid));
    wifi_manager_get_sta_ssid(sta_ssid, sizeof(sta_ssid));
    wifi_manager_get_static_ip(&st_ip);

    cJSON_AddStringToObject(root, "mode", wifi_mode_name(mode));
    cJSON_AddBoolToObject(root, "connected", wifi_manager_is_connected());
    cJSON_AddBoolToObject(root, "power_save", wifi_manager_is_power_save_enabled());
    cJSON_AddBoolToObject(root, "has_saved", wifi_manager_has_sta_config());
    cJSON_AddStringToObject(root, "ap_ssid", ap_ssid);
    cJSON_AddStringToObject(root, "sta_ssid", sta_ssid);
    cJSON_AddStringToObject(root, "ip", ip ? ip : "");
    cJSON_AddStringToObject(root, "ipv6", ipv6 ? ipv6 : "");
    cJSON_AddStringToObject(root, "mdns_host", wifi_manager_get_mdns_host());
    cJSON_AddBoolToObject(root, "mdns_active", wifi_manager_is_mdns_active());

    cJSON *sip = cJSON_CreateObject();
    if (sip != NULL) {
        cJSON_AddBoolToObject(sip, "enabled", st_ip.enabled);
        cJSON_AddStringToObject(sip, "ip", st_ip.ip);
        cJSON_AddStringToObject(sip, "netmask", st_ip.netmask);
        cJSON_AddStringToObject(sip, "gateway", st_ip.gateway);
        cJSON_AddStringToObject(sip, "dns", st_ip.dns);
        cJSON_AddItemToObject(root, "static_ip", sip);
    }
}

static void add_tuner_state(cJSON *root, const tuner_state_t *state)
{
    if (root == NULL || state == NULL) {
        return;
    }

    cJSON_AddStringToObject(root, "band", tef_band_name(state->active_band));
    cJSON_AddNumberToObject(root, "freq", state->status.frequency);
    cJSON_AddBoolToObject(root, "tuned", state->status.tuned);
    cJSON_AddBoolToObject(root, "stereo", state->status.stereo);
    cJSON_AddBoolToObject(root, "rds", state->status.rds_sync);
    cJSON_AddNumberToObject(root, "level", state->status.level / 10.0);
    cJSON_AddNumberToObject(root, "snr", state->status.snr);
    cJSON_AddBoolToObject(root, "seeking", state->seeking);
    cJSON_AddBoolToObject(root, "sweeping", state->sweeping);
}

static void add_quality_state(cJSON *root, const tef_quality_t *quality)
{
    if (root == NULL || quality == NULL) {
        return;
    }

    cJSON_AddNumberToObject(root, "level", quality->level / 10.0);
    cJSON_AddNumberToObject(root, "usn", quality->usn);
    cJSON_AddNumberToObject(root, "wam", quality->wam);
    cJSON_AddNumberToObject(root, "offset", quality->offset);
    cJSON_AddNumberToObject(root, "bw", quality->bandwidth);
    cJSON_AddNumberToObject(root, "mod", quality->modulation);
    cJSON_AddNumberToObject(root, "snr", quality->snr);
}

static void add_rds_state(cJSON *root)
{
    if (root == NULL) {
        return;
    }

    tuner_rds_state_t *rds = (tuner_rds_state_t *)heap_caps_calloc(
        1, sizeof(tuner_rds_state_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!rds) {
        rds = (tuner_rds_state_t *)calloc(1, sizeof(tuner_rds_state_t));
    }
    if (!rds) {
        return;
    }

    tuner_controller_get_rds_state(rds);
    cJSON_AddBoolToObject(root, "synced", rds->synced);
    cJSON_AddStringToObject(root, "pi", rds->has_pi ? rds->pi : "");
    cJSON_AddStringToObject(root, "ps", rds->has_ps ? rds->ps : "");
    cJSON_AddStringToObject(root, "long_ps", rds->has_long_ps ? rds->long_ps : "");
    cJSON_AddStringToObject(root, "rt", rds->has_rt ? rds->rt : "");
    if (rds->rt_raw[0] != '\0') {
        cJSON_AddStringToObject(root, "rt_raw", rds->rt_raw);
    }
    cJSON_AddStringToObject(root, "ptyn", rds->has_ptyn ? rds->ptyn : "");
    cJSON_AddStringToObject(root, "ct", rds->has_ct ? rds->ct : "");
    if (rds->has_ct) {
        cJSON_AddNumberToObject(root, "ctOffsetMinutes", rds->ct_offset_minutes);
    }
    if (rds->has_pty) {
        cJSON_AddNumberToObject(root, "pty", rds->pty);
    }
    if (rds->has_ecc) {
        char ecc_hex[4];
        snprintf(ecc_hex, sizeof(ecc_hex), "%02X", (unsigned)rds->ecc);
        cJSON_AddStringToObject(root, "ecc", ecc_hex);
    }
    if (rds->has_pin) {
        char pin_buf[12];
        snprintf(pin_buf, sizeof(pin_buf), "%02u %02u:%02u",
                 (unsigned)rds->pin_day, (unsigned)rds->pin_hour, (unsigned)rds->pin_min);
        cJSON_AddStringToObject(root, "pin", pin_buf);
    }
    if (rds->has_ms) {
        cJSON_AddBoolToObject(root, "ms", rds->ms);
    }
    const char *mode_name = (rds->mode == TUNER_RDS_MODE_FAST) ? "fast" :
                            (rds->mode == TUNER_RDS_MODE_RAW_DX) ? "raw_dx" : "std";
    cJSON_AddStringToObject(root, "mode", mode_name);
    cJSON_AddNumberToObject(root, "af_count", rds->af_count);
    cJSON_AddBoolToObject(root, "af_method_b", rds->af_method_b);
    if (rds->af_count > 0U) {
        cJSON *af_arr = cJSON_CreateArray();
        cJSON *af_reg = rds->af_method_b ? cJSON_CreateArray() : NULL;
        bool any_reg = false;
        if (af_arr != NULL) {
            uint8_t lim = rds->af_count;
            if (lim > TUNER_RDS_AF_MAX) lim = TUNER_RDS_AF_MAX;
            for (uint8_t i = 0; i < lim; i++) {
                cJSON_AddItemToArray(af_arr, cJSON_CreateNumber((double)rds->af_list_khz[i]));
                if (af_reg != NULL && rds->af_is_regional[i]) {
                    cJSON_AddItemToArray(af_reg, cJSON_CreateNumber((double)rds->af_list_khz[i]));
                    any_reg = true;
                }
            }
            cJSON_AddItemToObject(root, "af_list", af_arr);
        }
        if (af_reg != NULL) {
            if (any_reg) {
                cJSON_AddItemToObject(root, "af_regional", af_reg);
            } else {
                cJSON_Delete(af_reg);
            }
        }
    }
    if (rds->eon_count > 0U) {
        cJSON *eon_arr = cJSON_CreateArray();
        if (eon_arr != NULL) {
            uint8_t lim = rds->eon_count;
            if (lim > TUNER_RDS_EON_MAX) lim = TUNER_RDS_EON_MAX;
            for (uint8_t i = 0; i < lim; i++) {
                cJSON *item = cJSON_CreateObject();
                if (!item) continue;
                cJSON_AddStringToObject(item, "pi", rds->eon[i].pi_hex);
                cJSON_AddStringToObject(item, "ps", rds->eon[i].ps);
                cJSON_AddNumberToObject(item, "freq", (double)rds->eon[i].mapped_freq_khz);
                if (rds->eon[i].has_pty) {
                    cJSON_AddNumberToObject(item, "pty", rds->eon[i].pty);
                }
                cJSON_AddBoolToObject(item, "tp", rds->eon[i].tp);
                cJSON_AddBoolToObject(item, "ta", rds->eon[i].ta);
                cJSON_AddItemToArray(eon_arr, item);
            }
            cJSON_AddItemToObject(root, "eon", eon_arr);
        }
    }
    if (rds->eon_ta_active) {
        cJSON_AddBoolToObject(root, "eon_ta_active", true);
        cJSON_AddNumberToObject(root, "eon_ta_freq", (double)rds->eon_ta_freq_khz);
    }
    cJSON_AddBoolToObject(root, "pi_sure", rds->pi_sure);
    cJSON_AddBoolToObject(root, "tp", rds->has_tp && rds->tp);
    cJSON_AddBoolToObject(root, "ta", rds->has_ta && rds->ta);

    // Group 0A/0B Decoder Identification (DI) flags
    cJSON *di_obj = cJSON_CreateObject();
    if (di_obj != NULL) {
        cJSON_AddNumberToObject(di_obj, "seen", rds->di_seen_mask);
        cJSON_AddBoolToObject(di_obj, "stereo", (rds->di_flags & TUNER_RDS_DI_STEREO) != 0U);
        cJSON_AddBoolToObject(di_obj, "artificial_head",
                              (rds->di_flags & TUNER_RDS_DI_ARTIFICIAL_HEAD) != 0U);
        cJSON_AddBoolToObject(di_obj, "compressed",
                              (rds->di_flags & TUNER_RDS_DI_COMPRESSED) != 0U);
        cJSON_AddBoolToObject(di_obj, "dynamic_pty",
                              (rds->di_flags & TUNER_RDS_DI_DYNAMIC_PTY) != 0U);
        cJSON_AddItemToObject(root, "di", di_obj);
    }

    // Group 3A Open Data Applications (ODA)
    cJSON *oda_arr = cJSON_CreateArray();
    if (oda_arr != NULL) {
        uint8_t lim = rds->oda_count;
        if (lim > TUNER_RDS_ODA_MAX) lim = TUNER_RDS_ODA_MAX;
        for (uint8_t i = 0U; i < lim; i++) {
            cJSON *item = cJSON_CreateObject();
            if (!item) continue;
            char aid_hex[6];
            snprintf(aid_hex, sizeof(aid_hex), "%04X", (unsigned)rds->oda[i].aid);
            cJSON_AddStringToObject(item, "aid", aid_hex);
            cJSON_AddStringToObject(item, "group",
                                    rds->oda[i].group_idx < TUNER_RDS_GROUP_SLOTS
                                        ? tuner_rds_group_name(rds->oda[i].group_idx)
                                        : "--");
            cJSON_AddStringToObject(item, "name", tuner_rds_oda_name(rds->oda[i].aid));
            cJSON_AddItemToArray(oda_arr, item);
        }
        cJSON_AddItemToObject(root, "oda", oda_arr);
    }

    // RadioText Plus (RT+, Group 11A or ODA-assigned group)
    cJSON *rtp_obj = cJSON_CreateObject();
    if (rtp_obj != NULL) {
        cJSON_AddBoolToObject(rtp_obj, "active", rds->has_rtplus);
        cJSON_AddBoolToObject(rtp_obj, "running", rds->rtplus_running);
        cJSON_AddStringToObject(rtp_obj, "group",
                                rds->has_rtplus && rds->rtplus_group < TUNER_RDS_GROUP_SLOTS
                                    ? tuner_rds_group_name(rds->rtplus_group)
                                    : "");
        cJSON_AddNumberToObject(rtp_obj, "tag1", rds->rtplus_tag1);
        cJSON_AddStringToObject(rtp_obj, "tag1_name",
                                rds->rtplus_tag1 ? tuner_rds_rtplus_class_name(rds->rtplus_tag1) : "");
        cJSON_AddStringToObject(rtp_obj, "text1", rds->rtplus_text1);
        cJSON_AddNumberToObject(rtp_obj, "tag2", rds->rtplus_tag2);
        cJSON_AddStringToObject(rtp_obj, "tag2_name",
                                rds->rtplus_tag2 ? tuner_rds_rtplus_class_name(rds->rtplus_tag2) : "");
        cJSON_AddStringToObject(rtp_obj, "text2", rds->rtplus_text2);
        cJSON_AddItemToObject(root, "rtplus", rtp_obj);
    }

    // Group 8A Traffic Message Channel (TMC) basic recognition & counters
    cJSON *tmc_obj = cJSON_CreateObject();
    if (tmc_obj != NULL) {
        cJSON_AddBoolToObject(tmc_obj, "active", rds->has_tmc);
        cJSON_AddNumberToObject(tmc_obj, "count", (double)rds->tmc_group_count);
        cJSON_AddBoolToObject(tmc_obj, "has_msg", rds->tmc_has_msg);
        if (rds->tmc_has_msg) {
            cJSON_AddNumberToObject(tmc_obj, "event", rds->tmc_last_event);
            cJSON_AddNumberToObject(tmc_obj, "location", rds->tmc_last_location);
            cJSON_AddNumberToObject(tmc_obj, "extent", rds->tmc_last_extent);
            cJSON_AddBoolToObject(tmc_obj, "direction", rds->tmc_last_direction);
        }
        cJSON_AddItemToObject(root, "tmc", tmc_obj);
    }
    free(rds);

    tuner_rds_stats_t *st = (tuner_rds_stats_t *)heap_caps_calloc(
        1, sizeof(tuner_rds_stats_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!st) {
        st = (tuner_rds_stats_t *)calloc(1, sizeof(tuner_rds_stats_t));
    }
    if (st) {
        tuner_controller_get_rds_stats(st);
        cJSON *st_obj = cJSON_CreateObject();
        if (st_obj != NULL) {
            cJSON_AddNumberToObject(st_obj, "total_groups", (double)st->total_groups);
            uint64_t total_blks = 0;
            uint64_t err_blks = 0;
            cJSON *blk_arr = cJSON_CreateArray();
            for (int b = 0; b < 4; b++) {
                uint32_t bt = st->block_total[b];
                uint32_t be = st->block_err_bins[b][2] + st->block_err_bins[b][3];
                total_blks += bt;
                err_blks += be;
                double pct = (bt > 0U) ? (round(((double)be * 1000.0) / (double)bt) / 10.0) : 0.0;
                if (blk_arr != NULL) {
                    cJSON_AddItemToArray(blk_arr, cJSON_CreateNumber(pct));
                }
            }
            double total_bler = (total_blks > 0U)
                                    ? (round(((double)err_blks * 1000.0) / (double)total_blks) / 10.0)
                                    : 0.0;
            cJSON_AddNumberToObject(st_obj, "bler", total_bler);
            if (blk_arr != NULL) {
                cJSON_AddItemToObject(st_obj, "block_bler", blk_arr);
            }
            cJSON *grp_arr = cJSON_CreateArray();
            cJSON *frm_arr = cJSON_CreateArray();
            int frm_count = 0;
            for (uint8_t g = 0; g < TUNER_RDS_GROUP_SLOTS; g++) {
                if (st->group_counts[g] == 0U) {
                    continue;
                }
                const char *gname = tuner_rds_group_name(g);
                if (grp_arr != NULL) {
                    cJSON *gi = cJSON_CreateObject();
                    if (gi != NULL) {
                        cJSON_AddStringToObject(gi, "g", gname);
                        cJSON_AddNumberToObject(gi, "n", (double)st->group_counts[g]);
                        cJSON_AddItemToArray(grp_arr, gi);
                    }
                }
                if (frm_arr != NULL && st->last_frame[g].valid && frm_count < 16) {
                    cJSON *fi = cJSON_CreateObject();
                    if (fi != NULL) {
                        char hex[24];
                        snprintf(hex, sizeof(hex), "%04X %04X %04X %04X",
                                 (unsigned)st->last_frame[g].block_a,
                                 (unsigned)st->last_frame[g].block_b,
                                 (unsigned)st->last_frame[g].block_c,
                                 (unsigned)st->last_frame[g].block_d);
                        cJSON_AddStringToObject(fi, "g", gname);
                        cJSON_AddStringToObject(fi, "hex", hex);
                        cJSON_AddNumberToObject(fi, "err", (double)st->last_frame[g].dec_error);
                        cJSON_AddItemToArray(frm_arr, fi);
                        frm_count++;
                    }
                }
            }
            if (grp_arr != NULL) {
                cJSON_AddItemToObject(st_obj, "groups", grp_arr);
            }
            if (frm_arr != NULL) {
                cJSON_AddItemToObject(st_obj, "frames", frm_arr);
            }
            cJSON_AddItemToObject(root, "stats", st_obj);
        }
        free(st);
    }
}

static void add_system_state(cJSON *root)
{
    if (root == NULL) {
        return;
    }

    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_partition_t *boot = esp_ota_get_boot_partition();
    const esp_partition_t *next = esp_ota_get_next_update_partition(NULL);
    esp_chip_info_t chip_info = {0};
    wifi_mgr_mode_t wifi_mode = wifi_manager_get_mode();
    const audio_profile_config_t *audio_profile = audio_profile_get_active();
#if CONFIG_SPIRAM
    bool psram_enabled = esp_psram_is_initialized();
    size_t psram_size_bytes = psram_enabled ? esp_psram_get_size() : 0;
#else
    bool psram_enabled = false;
    size_t psram_size_bytes = 0;
#endif
    uint8_t saved_xtal = 0;
    bool has_saved_xtal = tef6686_xtal_config_get_saved(&saved_xtal);
    uint8_t active_xtal = tef6686_xtal_config_get_active();
    uint8_t default_xtal = tef6686_xtal_config_get_default();
    uint8_t next_xtal = has_saved_xtal ? saved_xtal : default_xtal;
    char wifi_ip[16] = {0};
    char ap_ssid[32] = {0};
    char sta_ssid[33] = {0};
    wifi_mgr_link_info_t wifi_link = {0};
    http_diagnostics_t http_diag = {0};
    audio_diagnostics_t audio_diag = {0};
    int http_client_fds[8] = {0};
    size_t http_client_count = sizeof(http_client_fds) / sizeof(http_client_fds[0]);
    esp_err_t client_list_err = s_server == NULL
                              ? ESP_ERR_INVALID_STATE
                              : httpd_get_client_list(s_server, &http_client_count, http_client_fds);
    if (client_list_err != ESP_OK) {
        http_client_count = 0;
    }

    esp_chip_info(&chip_info);
    wifi_manager_get_ap_ssid(ap_ssid, sizeof(ap_ssid));
    wifi_manager_get_sta_ssid(sta_ssid, sizeof(sta_ssid));
    (void)wifi_manager_get_link_info(&wifi_link);
    taskENTER_CRITICAL(&s_http_diag_lock);
    http_diag = s_http_diag;
    taskEXIT_CRITICAL(&s_http_diag_lock);
    audio_get_diagnostics(&audio_diag);

    cJSON_AddStringToObject(root, "version", FIRMWARE_VERSION);
    cJSON_AddStringToObject(root, "board", BOARD_ID_STR);
    cJSON_AddStringToObject(root, "repo_url", FIRMWARE_REPO_URL);
    cJSON_AddStringToObject(root, "repo_short", FIRMWARE_REPO_SHORT);
    cJSON_AddStringToObject(root, "commit", FIRMWARE_COMMIT);
    cJSON_AddStringToObject(root, "branch", FIRMWARE_BRANCH);
    cJSON_AddStringToObject(root, "date", FIRMWARE_BUILD_DATE);
    cJSON_AddStringToObject(root, "running_partition", running ? running->label : "");
    cJSON_AddStringToObject(root, "boot_partition", boot ? boot->label : "");
    cJSON_AddStringToObject(root, "next_partition", next ? next->label : "");
    cJSON_AddStringToObject(root, "chip_model", chip_model_name(chip_info.model));
    cJSON_AddNumberToObject(root, "chip_revision", chip_info.revision);
    cJSON_AddNumberToObject(root, "cpu_cores", chip_info.cores);
    cJSON_AddNumberToObject(root, "flash_size_bytes", get_flash_size_bytes());
    cJSON_AddStringToObject(root, "board_id", BOARD_ID_STR);
    add_i2s_config_state(root);
    board_rtc_status_t rtc_st = {0};
    board_rtc_get_status(&rtc_st);
    cJSON_AddStringToObject(root, "rtc_chip", board_rtc_get_chip_name());
    cJSON_AddNumberToObject(root, "rtc_i2c_addr", rtc_st.i2c_addr);
    cJSON_AddBoolToObject(root, "rtc_time_valid", rtc_st.time_valid);
    cJSON_AddBoolToObject(root, "psram_enabled", psram_enabled);
    cJSON_AddNumberToObject(root, "psram_size_bytes", psram_size_bytes);
    // Heap metrics follow the ESPHome Debug component convention: free,
    // minimum since boot, and the largest contiguous free block (a low block
    // relative to free signals fragmentation). Per-region free lets the
    // reader see that an "internal" pool near-full is normal (DMA buffers).
    cJSON_AddNumberToObject(root, "free_heap_bytes", esp_get_free_heap_size());
    cJSON_AddNumberToObject(root, "minimum_free_heap_bytes", esp_get_minimum_free_heap_size());
    cJSON_AddNumberToObject(root, "largest_free_block_bytes", heap_caps_get_largest_free_block(MALLOC_CAP_DEFAULT));
    cJSON_AddNumberToObject(root, "internal_free_bytes", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    cJSON_AddNumberToObject(root, "psram_free_bytes", psram_enabled ? heap_caps_get_free_size(MALLOC_CAP_SPIRAM) : 0);
    cJSON_AddNumberToObject(root, "uptime_seconds", esp_timer_get_time() / 1000000LL);
    cJSON_AddNumberToObject(root, "audio_sample_rate", audio_profile->sample_rate);
    cJSON_AddNumberToObject(root, "audio_bits_per_sample", audio_profile->usb_bits_per_sample);
    cJSON_AddNumberToObject(root, "audio_i2s_bits_per_sample", audio_profile->i2s_bits_per_sample);
    cJSON_AddNumberToObject(root, "audio_usb_bits_per_sample", audio_profile->usb_bits_per_sample);
    cJSON_AddNumberToObject(root, "audio_digital_gain_db", audio_get_digital_gain_db());
    cJSON_AddBoolToObject(root, "audio_enhancer_enabled", audio_enhancer_enabled());
    cJSON_AddStringToObject(root, "audio_enhancer_preset", audio_enhancer_preset_name(audio_enhancer_get_preset()));
    cJSON_AddNumberToObject(root, "tef_xtal_type", active_xtal);
    cJSON_AddStringToObject(root, "tef_xtal_name", tef6686_xtal_type_name(active_xtal));
    cJSON_AddNumberToObject(root, "tef_xtal_hz", tef6686_xtal_type_hz(active_xtal));
    cJSON_AddNumberToObject(root, "tef_xtal_default_type", default_xtal);
    cJSON_AddBoolToObject(root, "tef_xtal_saved", has_saved_xtal);
    cJSON_AddNumberToObject(root, "tef_xtal_saved_type", next_xtal);
    cJSON_AddStringToObject(root, "tef_xtal_saved_name", tef6686_xtal_type_name(next_xtal));
    tef_capabilities_t tef_caps = {0};
    (void)tef6686_get_capabilities(&tef_caps);
    cJSON_AddStringToObject(root, "tef_chip_model", tef6686_chip_model_name(tef_caps.chip_model));
    cJSON_AddBoolToObject(root, "tef_fmsi_supported", tef_caps.supports_fmsi);
    cJSON_AddBoolToObject(root, "tef_fmsi_unlocked", tef_caps.fmsi_unlocked);
    cJSON_AddBoolToObject(root, "tef_fmsi_enabled", tuner_controller_get_fmsi());
    cJSON_AddStringToObject(root, "wifi_mode", wifi_mode_name(wifi_mode));
    cJSON_AddBoolToObject(root, "wifi_connected", wifi_manager_is_connected());
    cJSON_AddBoolToObject(root, "wifi_power_save", wifi_manager_is_power_save_enabled());
    cJSON_AddBoolToObject(root, "wifi_ap_active", wifi_mode == WIFI_MGR_MODE_AP || wifi_mode == WIFI_MGR_MODE_APSTA);
    cJSON_AddStringToObject(root, "wifi_ip", get_preferred_wifi_ip(wifi_ip, sizeof(wifi_ip), wifi_mode) ?: "");
    cJSON_AddStringToObject(root, "wifi_ap_ssid", (wifi_mode == WIFI_MGR_MODE_AP || wifi_mode == WIFI_MGR_MODE_APSTA) ? ap_ssid : "");
    cJSON_AddStringToObject(root, "wifi_sta_ssid", sta_ssid);
    cJSON_AddBoolToObject(root, "wifi_link_available", wifi_link.available);
    cJSON_AddNumberToObject(root, "wifi_rssi_dbm", wifi_link.rssi);
    cJSON_AddNumberToObject(root, "wifi_primary_channel", wifi_link.primary_channel);
    cJSON_AddNumberToObject(root, "wifi_second_channel", wifi_link.second_channel);
    cJSON_AddNumberToObject(root, "wifi_authmode", wifi_link.authmode);
    cJSON_AddNumberToObject(root, "wifi_protocol_bitmap", wifi_link.protocol_bitmap);
    cJSON_AddNumberToObject(root, "wifi_bandwidth", wifi_link.bandwidth);
    cJSON_AddNumberToObject(root, "wifi_disconnect_count", wifi_link.disconnect_count);
    cJSON_AddNumberToObject(root, "diag_http_client_count", http_client_count);
    cJSON_AddNumberToObject(root, "diag_audio_task_core", audio_diag.configured_core);
    cJSON_AddBoolToObject(root, "diag_audio_running", audio_diag.running);
    cJSON_AddNumberToObject(root, "diag_audio_loop_count", audio_diag.loop_count);
    cJSON_AddNumberToObject(root, "diag_audio_loop_avg_us",
                            audio_diag.loop_count == 0 ? 0 :
                            (double)audio_diag.loop_total_us / (double)audio_diag.loop_count);
    cJSON_AddNumberToObject(root, "diag_audio_loop_max_us", audio_diag.loop_max_us);
    cJSON_AddNumberToObject(root, "diag_audio_dsp_count", audio_diag.dsp_count);
    cJSON_AddNumberToObject(root, "diag_audio_dsp_avg_us",
                            audio_diag.dsp_count == 0 ? 0 :
                            (double)audio_diag.dsp_total_us / (double)audio_diag.dsp_count);
    cJSON_AddNumberToObject(root, "diag_audio_dsp_max_us", audio_diag.dsp_max_us);
    cJSON_AddNumberToObject(root, "diag_audio_usb_feed_count", audio_diag.usb_feed_count);
    cJSON_AddNumberToObject(root, "diag_audio_usb_feed_avg_us",
                            audio_diag.usb_feed_count == 0 ? 0 :
                            (double)audio_diag.usb_feed_total_us / (double)audio_diag.usb_feed_count);
    cJSON_AddNumberToObject(root, "diag_audio_usb_feed_max_us", audio_diag.usb_feed_max_us);
    cJSON_AddNumberToObject(root, "diag_audio_i2s_read_count", audio_diag.i2s_read_count);
    cJSON_AddNumberToObject(root, "diag_audio_i2s_timeout_count", audio_diag.i2s_read_timeout_count);
    cJSON_AddNumberToObject(root, "diag_audio_i2s_error_count", audio_diag.i2s_read_error_count);
    cJSON_AddNumberToObject(root, "diag_audio_i2s_last_bytes_read", audio_diag.i2s_last_bytes_read);
    cJSON_AddNumberToObject(root, "diag_audio_i2s_raw_nonzero_frames", audio_diag.i2s_raw_nonzero_frames);
    cJSON_AddNumberToObject(root, "diag_audio_i2s_raw_peak_hi16", audio_diag.i2s_raw_peak_hi16);
    cJSON_AddNumberToObject(root, "diag_audio_i2s_raw_peak_lo16", audio_diag.i2s_raw_peak_lo16);
    cJSON_AddNumberToObject(root, "diag_audio_usb_nonzero_frames", audio_diag.usb_nonzero_frames);
    cJSON_AddNumberToObject(root, "diag_audio_usb_peak_i16", audio_diag.usb_peak_i16);
    cJSON_AddNumberToObject(root, "diag_http_asset_count", http_diag.asset_response_count);
    cJSON_AddNumberToObject(root, "diag_http_asset_avg_us",
                            http_diag.asset_response_count == 0 ? 0 :
                            (double)http_diag.asset_response_total_us / (double)http_diag.asset_response_count);
    cJSON_AddNumberToObject(root, "diag_http_asset_max_us", http_diag.asset_response_max_us);
    cJSON_AddNumberToObject(root, "diag_http_json_body_count", http_diag.json_body_read_count);
    cJSON_AddNumberToObject(root, "diag_http_json_body_avg_us",
                            http_diag.json_body_read_count == 0 ? 0 :
                            (double)http_diag.json_body_read_total_us / (double)http_diag.json_body_read_count);
    cJSON_AddNumberToObject(root, "diag_http_json_body_max_us", http_diag.json_body_read_max_us);
    cJSON_AddNumberToObject(root, "diag_http_json_response_count", http_diag.json_response_count);
    cJSON_AddNumberToObject(root, "diag_http_json_response_avg_us",
                            http_diag.json_response_count == 0 ? 0 :
                            (double)http_diag.json_response_total_us / (double)http_diag.json_response_count);
    cJSON_AddNumberToObject(root, "diag_http_json_response_max_us", http_diag.json_response_max_us);
    cJSON_AddNumberToObject(root, "diag_http_ota_recv_count", http_diag.ota_recv_call_count);
    cJSON_AddNumberToObject(root, "diag_http_ota_recv_avg_us",
                            http_diag.ota_recv_call_count == 0 ? 0 :
                            (double)http_diag.ota_recv_total_us / (double)http_diag.ota_recv_call_count);
    cJSON_AddNumberToObject(root, "diag_http_ota_recv_max_us", http_diag.ota_recv_max_us);
    cJSON_AddNumberToObject(root, "diag_http_ota_timeout_retries", http_diag.ota_recv_timeout_retries);
    cJSON_AddNumberToObject(root, "diag_http_ota_recv_failures", http_diag.ota_recv_failures);
}

typedef struct {
    const uint8_t *start;
    const uint8_t *end;
    const char *content_type;
    const char *label;
} web_asset_t;

// --- URI handlers ---

static esp_err_t send_web_asset(httpd_req_t *req, const web_asset_t *asset, bool cacheable)
{
    int64_t start_us = esp_timer_get_time();
    esp_err_t err = cacheable ? set_cached_asset_response_headers(req) : set_short_response_headers(req);
    if (err != ESP_OK) return err;
    err = httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    if (err != ESP_OK) return err;
    err = httpd_resp_set_type(req, asset->content_type);
    if (err != ESP_OK) return err;
    size_t len = (size_t)(asset->end - asset->start);
    ESP_LOGI(TAG, "HTTP GET %s -> %s (%u bytes gzip)", req->uri, asset->label, (unsigned)len);
    err = httpd_resp_send(req, (const char *)asset->start, len);
    http_diag_record_asset_response((uint32_t)(esp_timer_get_time() - start_us));
    return err;
}

static esp_err_t h_index(httpd_req_t *req)
{
    const web_asset_t asset = {
        web_asset_index_html_gz_start,
        web_asset_index_html_gz_end,
        "text/html; charset=utf-8",
        "index",
    };
    return send_web_asset(req, &asset, false);
}

static esp_err_t h_common_css(httpd_req_t *req)
{
    const web_asset_t asset = {
        web_asset_common_css_gz_start,
        web_asset_common_css_gz_end,
        "text/css; charset=utf-8",
        "common css",
    };
    return send_web_asset(req, &asset, true);
}

static esp_err_t h_common_js(httpd_req_t *req)
{
    const web_asset_t asset = {
        web_asset_common_js_gz_start,
        web_asset_common_js_gz_end,
        "application/javascript; charset=utf-8",
        "common js",
    };
    return send_web_asset(req, &asset, true);
}

static esp_err_t h_settings_page(httpd_req_t *req)
{
    const web_asset_t asset = {
        web_asset_settings_html_gz_start,
        web_asset_settings_html_gz_end,
        "text/html; charset=utf-8",
        "settings page",
    };
    return send_web_asset(req, &asset, false);
}

static esp_err_t h_system_page(httpd_req_t *req)
{
    const web_asset_t asset = {
        web_asset_system_html_gz_start,
        web_asset_system_html_gz_end,
        "text/html; charset=utf-8",
        "system page",
    };
    return send_web_asset(req, &asset, false);
}

static esp_err_t h_get_version(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "version", FIRMWARE_VERSION);
    cJSON_AddStringToObject(root, "commit", FIRMWARE_COMMIT);
    cJSON_AddStringToObject(root, "branch", FIRMWARE_BRANCH);
    cJSON_AddStringToObject(root, "date", FIRMWARE_BUILD_DATE);
    cJSON_AddStringToObject(root, "board", BOARD_ID_STR);
    cJSON_AddStringToObject(root, "repo_url", FIRMWARE_REPO_URL);
    cJSON_AddStringToObject(root, "repo_short", FIRMWARE_REPO_SHORT);
    cJSON_AddNumberToObject(root, "uptime_seconds", esp_timer_get_time() / 1000000LL);
    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_get_wifi(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    add_wifi_state(root);
    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_wifi(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    bool clear_saved = false;
    bool clear_present = false;
    bool power_state_present = false;
    int power_state = -1;
    err = json_read_bool(body, "clear", &clear_saved, &clear_present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    err = json_read_int(body, "power_state", &power_state, &power_state_present);
    if (err != ESP_OK || (power_state_present && (power_state < 0 || power_state > 2))) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }

    const char *ssid = json_get_string(body, "ssid");
    const char *password = json_get_string(body, "password");
    bool has_ssid = ssid != NULL && ssid[0] != '\0';
    int action_count = (clear_saved ? 1 : 0) + (has_ssid ? 1 : 0) + (power_state_present ? 1 : 0);
    if (action_count != 1) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }

    if (clear_saved) {
        err = wifi_manager_clear_sta_config();
    } else if (has_ssid) {
        err = wifi_manager_set_sta_config(ssid, password != NULL ? password : "");
    } else if ((wifi_mgr_power_mode_t)power_state == WIFI_MGR_POWER_OFF) {
        // Wi-Fi stop and web_server_stop() must stay off the httpd task.
        err = wifi_manager_power_off_async(true);
    } else {
        err = wifi_manager_set_power_mode((wifi_mgr_power_mode_t)power_state, true);
    }
    cJSON_Delete(body);

    if (err == ESP_ERR_INVALID_ARG) {
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (err == WIFI_MANAGER_ERR_RATE_LIMIT) {
        return send_rate_limited_error(req);
    }
    if (err != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    add_wifi_state(root);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_get_system(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    cJSON *root = cJSON_CreateObject();
    add_system_state(root);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_get_tuner_settings(httpd_req_t *req)
{
    app_tuner_settings_t settings = {0};
    app_settings_get_tuner(&settings);

    cJSON *root = cJSON_CreateObject();
    add_tuner_settings_state(root, &settings);
    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_tuner_settings(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    err = apply_tuner_settings_from_json(body);
    cJSON_Delete(body);
    if (err == ESP_ERR_INVALID_ARG) {
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (err == ESP_ERR_INVALID_STATE) {
        return send_json_error(req, "409 Conflict", "busy");
    }
    if (err != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
    }

    app_tuner_settings_t settings = {0};
    app_settings_get_tuner(&settings);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    add_tuner_settings_state(root, &settings);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_get_device_settings(httpd_req_t *req)
{
    app_device_settings_t settings = {0};
    app_settings_get_device(&settings);

    cJSON *root = cJSON_CreateObject();
    add_device_settings_state(root, &settings);
    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_device_settings(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    // Optional I2S profile + custom pins update via /api/device-settings.
    // Validate completely before applying any settings to guarantee atomicity.
    const char *profile_name = NULL;
    bool profile_present = false;
    err = json_read_string(body, "audio_profile", &profile_name, &profile_present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_profile");
    }
    if (!profile_present) {
        err = json_read_string(body, "profile", &profile_name, &profile_present);
        if (err != ESP_OK) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_profile");
        }
    }

    bool clear_profile = false;
    bool clear_present = false;
    err = json_read_bool(body, "clear_audio_profile", &clear_profile, &clear_present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }

    i2s_pin_set_t custom_pins = audio_profile_get_custom_pins();
    bool pins_present = false;
    i2s_pin_validation_t val = { .err = I2S_PIN_ERR_NONE, .conflict_pin = I2S_PIN_UNUSED, .field = NULL };
    audio_input_profile_t target_profile = audio_profile_get_next();
    bool update_i2s = false;

    if (clear_profile) {
        if (!audio_profile_get_board_policy()->has_i2s_audio) {
            cJSON_Delete(body);
            val.err = I2S_PIN_ERR_NOT_SUPPORTED;
            return send_i2s_validation_error(req, &val);
        }
        update_i2s = true;
    } else if (profile_present) {
        if (!audio_profile_parse_name(profile_name, &target_profile)) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_profile");
        }
        bool require_pins = (target_profile == AUDIO_INPUT_PROFILE_CUSTOM);
        if (parse_i2s_pins_from_body(body, require_pins, &custom_pins, &pins_present, &val) != ESP_OK) {
            cJSON_Delete(body);
            return send_i2s_validation_error(req, &val);
        }
        if (target_profile == AUDIO_INPUT_PROFILE_CUSTOM) {
            val = audio_profile_validate_custom_pins(&custom_pins);
            if (val.err != I2S_PIN_ERR_NONE) {
                cJSON_Delete(body);
                return send_i2s_validation_error(req, &val);
            }
        } else if (!audio_profile_get_board_policy()->has_i2s_audio) {
            val.err = I2S_PIN_ERR_NOT_SUPPORTED;
            cJSON_Delete(body);
            return send_i2s_validation_error(req, &val);
        }
        update_i2s = true;
    } else {
        if (parse_i2s_pins_from_body(body, false, &custom_pins, &pins_present, &val) != ESP_OK) {
            cJSON_Delete(body);
            return send_i2s_validation_error(req, &val);
        }
        if (pins_present) {
            target_profile = AUDIO_INPUT_PROFILE_CUSTOM;
            val = audio_profile_validate_custom_pins(&custom_pins);
            if (val.err != I2S_PIN_ERR_NONE) {
                cJSON_Delete(body);
                return send_i2s_validation_error(req, &val);
            }
            update_i2s = true;
        }
    }

    bool has_device_fields = (cJSON_GetObjectItemCaseSensitive(body, "antenna_index") != NULL ||
                              cJSON_GetObjectItemCaseSensitive(body, "digital_audio_gain_db") != NULL);
    if (has_device_fields || !update_i2s) {
        err = apply_device_settings_from_json(body);
    } else {
        err = ESP_OK;
    }
    cJSON_Delete(body);

    if (err == ESP_ERR_INVALID_ARG) {
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (err == ESP_ERR_INVALID_STATE) {
        return send_json_error(req, "409 Conflict", "busy");
    }
    if (err != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
    }

    if (update_i2s) {
        if (clear_profile) {
            err = audio_profile_clear_saved();
        } else {
            err = audio_profile_save_with_pins(target_profile,
                                               target_profile == AUDIO_INPUT_PROFILE_CUSTOM ? &custom_pins : NULL,
                                               &val);
        }
        if (err == ESP_ERR_INVALID_ARG || err == ESP_ERR_NOT_SUPPORTED) {
            return send_i2s_validation_error(req, &val);
        }
        if (err != ESP_OK) {
            return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
        }
    }

    app_device_settings_t settings = {0};
    app_settings_get_device(&settings);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    if (update_i2s) {
        cJSON_AddBoolToObject(root, "reboot_required", audio_profile_reboot_required());
    }
    add_device_settings_state(root, &settings);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_get_auth_status(httpd_req_t *req)
{
    auth_manager_status_t status = {0};
    auth_manager_get_status(&status);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "password_changed", status.password_changed);
    cJSON_AddBoolToObject(root, "default_password_active", status.default_password_active);
    cJSON_AddNumberToObject(root, "failed_attempts", status.failed_attempts);
    cJSON_AddNumberToObject(root, "lock_remaining_s", status.lock_remaining_s);
    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_auth_login(httpd_req_t *req)
{
    cJSON *body = NULL;
    esp_err_t err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    const char *password = json_get_string(body, "password");
    char token[AUTH_MANAGER_TOKEN_HEX_LEN + 1] = {0};
    err = auth_manager_create_session(password, token, sizeof(token));
    cJSON_Delete(body);
    if (err == ESP_ERR_TIMEOUT) {
        auth_manager_status_t status = {0};
        auth_manager_get_status(&status);
        cJSON *locked = cJSON_CreateObject();
        if (locked == NULL) {
            return send_json_error(req, "429 Too Many Requests", "auth_locked");
        }
        cJSON_AddBoolToObject(locked, "ok", false);
        cJSON_AddStringToObject(locked, "error", "auth_locked");
        cJSON_AddNumberToObject(locked, "retry_after_s", status.lock_remaining_s);
        httpd_resp_set_status(req, "429 Too Many Requests");
        esp_err_t send_err = send_json_response(req, locked);
        cJSON_Delete(locked);
        return send_err;
    }
    if (err != ESP_OK) {
        return send_json_error(req, "401 Unauthorized", "invalid_password");
    }

    auth_manager_status_t status = {0};
    auth_manager_get_status(&status);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddStringToObject(root, "token", token);
    cJSON_AddBoolToObject(root, "password_changed", status.password_changed);
    cJSON_AddBoolToObject(root, "default_password_active", status.default_password_active);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_auth_password(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    const char *new_password = json_get_string(body, "new_password");
    err = auth_manager_set_password(new_password);
    cJSON_Delete(body);
    if (err == ESP_ERR_INVALID_ARG) {
        return send_json_error(req, "400 Bad Request", "invalid_password");
    }
    if (err != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddBoolToObject(root, "password_changed", true);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_audio_profile(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    const char *profile_name = json_get_string(body, "profile");
    bool clear_saved = false;
    (void)json_get_bool(body, "clear", &clear_saved);
    i2s_pin_validation_t val = { .err = I2S_PIN_ERR_NONE, .conflict_pin = I2S_PIN_UNUSED, .field = NULL };
    const char *saved_label = "default";

    if (clear_saved || (profile_name != NULL && strcmp(profile_name, "default") == 0)) {
        if (!audio_profile_get_board_policy()->has_i2s_audio) {
            cJSON_Delete(body);
            val.err = I2S_PIN_ERR_NOT_SUPPORTED;
            return send_i2s_validation_error(req, &val);
        }
        err = audio_profile_clear_saved();
        saved_label = i2s_profile_name(audio_profile_get_next());
    } else {
        audio_input_profile_t profile;
        if (!audio_profile_parse_name(profile_name, &profile)) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_profile");
        }
        i2s_pin_set_t custom_pins = audio_profile_get_custom_pins();
        bool pins_present = false;
        if (profile == AUDIO_INPUT_PROFILE_CUSTOM) {
            if (parse_i2s_pins_from_body(body, true, &custom_pins, &pins_present, &val) != ESP_OK) {
                cJSON_Delete(body);
                return send_i2s_validation_error(req, &val);
            }
        }
        err = audio_profile_save_with_pins(profile,
                                           profile == AUDIO_INPUT_PROFILE_CUSTOM ? &custom_pins : NULL,
                                           &val);
        saved_label = i2s_profile_name(profile);
    }
    cJSON_Delete(body);

    if (err == ESP_ERR_INVALID_ARG || err == ESP_ERR_NOT_SUPPORTED) {
        return send_i2s_validation_error(req, &val);
    }
    if (err != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddStringToObject(root, "profile", saved_label);
    cJSON_AddBoolToObject(root, "reboot_required", audio_profile_reboot_required());
    add_i2s_config_state(root);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_tef_config(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    bool clear_saved = false;
    (void)json_get_bool(body, "clear", &clear_saved);

    if (clear_saved) {
        err = tef6686_xtal_config_clear_saved();
    } else {
        int xtal_type = 0;
        bool present = false;
        err = json_read_int(body, "xtal_type", &xtal_type, &present);
        if (err != ESP_OK || !present || xtal_type < 0 || xtal_type > UINT8_MAX ||
            !tef6686_xtal_type_is_valid((uint8_t)xtal_type)) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_xtal");
        }
        err = tef6686_xtal_config_save((uint8_t)xtal_type);
    }
    cJSON_Delete(body);

    if (err != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
    }

    uint8_t saved_xtal = 0;
    bool has_saved_xtal = tef6686_xtal_config_get_saved(&saved_xtal);
    uint8_t active_xtal = tef6686_xtal_config_get_active();
    uint8_t next_xtal = has_saved_xtal ? saved_xtal : tef6686_xtal_config_get_default();

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddNumberToObject(root, "tef_xtal_type", active_xtal);
    cJSON_AddStringToObject(root, "tef_xtal_name", tef6686_xtal_type_name(active_xtal));
    cJSON_AddBoolToObject(root, "tef_xtal_saved", has_saved_xtal);
    cJSON_AddNumberToObject(root, "tef_xtal_saved_type", next_xtal);
    cJSON_AddStringToObject(root, "tef_xtal_saved_name", tef6686_xtal_type_name(next_xtal));
    cJSON_AddBoolToObject(root, "reboot_required", next_xtal != active_xtal);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_audio_enhancer(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    bool enabled = false;
    bool enabled_present = false;
    err = json_read_bool(body, "enabled", &enabled, &enabled_present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }

    const char *preset_name = NULL;
    bool preset_present = false;
    err = json_read_string(body, "preset", &preset_name, &preset_present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (!enabled_present && !preset_present) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }

    if (preset_present) {
        audio_enhancer_preset_t preset;
        if (!audio_enhancer_parse_preset(preset_name, &preset)) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_preset");
        }
        err = audio_enhancer_set_preset(preset);
        if (err != ESP_OK) {
            cJSON_Delete(body);
            return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
        }
    }
    cJSON_Delete(body);

    if (enabled_present) {
        err = audio_enhancer_set_enabled(enabled);
        if (err == ESP_ERR_INVALID_STATE) {
            return send_json_error(req, "409 Conflict", "disabled_by_firmware");
        }
        if (err != ESP_OK) {
            return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
        }
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddBoolToObject(root, "audio_enhancer_enabled", audio_enhancer_enabled());
    cJSON_AddStringToObject(root, "audio_enhancer_preset", audio_enhancer_preset_name(audio_enhancer_get_preset()));
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_ble(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    bool enabled = false;
    bool present = false;
    err = json_read_bool(body, "enabled", &enabled, &present);
    cJSON_Delete(body);
    if (err != ESP_OK || !present) {
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }

    err = app_settings_set_ble_enabled(enabled);
    if (err != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
    }

    // The flag only takes effect at boot (NimBLE init), so the response flags a
    // pending reboot regardless of whether the value changed.
    app_device_settings_t dev = {0};
    app_settings_get_device(&dev);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddBoolToObject(root, "ble_enabled", dev.ble_enabled);
    cJSON_AddBoolToObject(root, "reboot_required", true);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_tcp(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    // Optional "enabled" toggle.
    bool enabled = false;
    bool enabled_present = false;
    err = json_read_bool(body, "enabled", &enabled, &enabled_present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (enabled_present) {
        err = app_settings_set_tcp_enabled(enabled);
        if (err != ESP_OK) {
            cJSON_Delete(body);
            return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
        }
    }

    // Optional "password" set (non-empty string to change; empty clears).
    cJSON *jpass = cJSON_GetObjectItemCaseSensitive(body, "password");
    if (cJSON_IsString(jpass)) {
        err = app_settings_set_tcp_password(jpass->valuestring);
        if (err != ESP_OK) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", esp_err_to_name(err));
        }
    }

    // Optional "port" set (1..65535; takes effect at boot).
    int port_value = 0;
    bool port_present = false;
    err = json_read_int(body, "port", &port_value, &port_present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (port_present) {
        if (port_value < 1 || port_value > 65535) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_port");
        }
        err = app_settings_set_tcp_port((uint16_t)port_value);
        if (err != ESP_OK) {
            cJSON_Delete(body);
            return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
        }
    }

    cJSON_Delete(body);

    app_device_settings_t dev = {0};
    app_settings_get_device(&dev);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddBoolToObject(root, "tcp_enabled", dev.tcp_enabled);
    cJSON_AddBoolToObject(root, "tcp_password_set", dev.tcp_password[0] != '\0');
    cJSON_AddNumberToObject(root, "tcp_port", dev.tcp_port);
    add_tcp_runtime_status(root, &dev);
    // All TCP settings take effect at boot, so a reboot is always expected after a change.
    cJSON_AddBoolToObject(root, "reboot_required", true);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_reboot(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    const char *confirm = json_get_string(body, "confirm");
    if (confirm == NULL || strcmp(confirm, "reboot") != 0) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "confirmation_required");
    }
    cJSON_Delete(body);

    if (s_reboot_pending) {
        cJSON *root = cJSON_CreateObject();
        cJSON_AddBoolToObject(root, "ok", true);
        cJSON_AddBoolToObject(root, "rebooting", true);
        err = send_json_response(req, root);
        cJSON_Delete(root);
        return err;
    }

    // Flush any debounced settings write before allowing the device to reboot.
    err = app_settings_flush_pending();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "reboot rejected: settings flush failed: %s", esp_err_to_name(err));
        return send_json_error(req, "500 Internal Server Error", "nvs_flush_failed");
    }

    s_reboot_pending = true;
    BaseType_t task_ok = xTaskCreate(reboot_task, "web_reboot", 4096, NULL, 5, NULL);
    if (task_ok != pdPASS) {
        s_reboot_pending = false;
        return send_json_error(req, "500 Internal Server Error", "reboot_task_failed");
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddBoolToObject(root, "rebooting", true);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_ota(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    const esp_partition_t *update = esp_ota_get_next_update_partition(NULL);
    if (update == NULL) {
        ESP_LOGE(TAG, "OTA upload rejected: no update partition");
        return send_json_error(req, "500 Internal Server Error", "no_update_partition");
    }
    if (req->content_len < OTA_APP_HEADER_MIN_SIZE) {
        ESP_LOGW(TAG, "OTA upload rejected: size=%u is smaller than app header",
                 (unsigned)req->content_len);
        return send_json_error(req, "400 Bad Request", "invalid_size");
    }
    if ((size_t)req->content_len > update->size) {
        ESP_LOGW(TAG,
                 "OTA upload rejected: size=%u partition=%s capacity=%u",
                 (unsigned)req->content_len,
                 update->label,
                 (unsigned)update->size);
        return send_json_error(req, "413 Payload Too Large", "invalid_size");
    }

    // Persist debounced settings before touching the OTA partition.
    err = app_settings_flush_pending();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "OTA rejected: settings flush failed: %s", esp_err_to_name(err));
        return send_json_error(req, "500 Internal Server Error", "nvs_flush_failed");
    }

    char buffer[OTA_RECV_BUFFER_SIZE];
    size_t received = 0;
    while (received < OTA_APP_HEADER_MIN_SIZE) {
        size_t remaining = req->content_len - received;
        size_t want = remaining > sizeof(buffer) - received ? sizeof(buffer) - received : remaining;
        int ret = ota_recv_chunk(req, buffer + received, want, update, received, req->content_len);
        if (ret <= 0) {
            return send_json_error(req, "500 Internal Server Error", "ota_recv_failed");
        }
        received += (size_t)ret;
    }

    if (!ota_upload_has_app_header(buffer, received)) {
        ESP_LOGW(TAG,
                 "OTA upload rejected: invalid app image header size=%u partition=%s",
                 (unsigned)req->content_len,
                 update->label);
        return send_json_error(req, "400 Bad Request", "invalid_ota_app_image");
    }

    esp_ota_handle_t ota_handle = 0;
    err = esp_ota_begin(update, req->content_len, &ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_begin failed for %s: %s", update->label, esp_err_to_name(err));
        return send_json_error(req, "500 Internal Server Error", "ota_begin_failed");
    }

    err = esp_ota_write(ota_handle, buffer, received);
    if (err != ESP_OK) {
        ESP_LOGE(TAG,
                 "esp_ota_write failed for %s after %u bytes: %s",
                 update->label,
                 (unsigned)received,
                 esp_err_to_name(err));
        (void)esp_ota_abort(ota_handle);
        return send_json_error(req, "500 Internal Server Error", "ota_write_failed");
    }

    while (received < req->content_len) {
        size_t remaining = req->content_len - received;
        int ret = ota_recv_chunk(req, buffer, remaining > sizeof(buffer) ? sizeof(buffer) : remaining,
                                 update, received, req->content_len);
        if (ret <= 0) {
            (void)esp_ota_abort(ota_handle);
            return send_json_error(req, "500 Internal Server Error", "ota_recv_failed");
        }

        err = esp_ota_write(ota_handle, buffer, ret);
        if (err != ESP_OK) {
            ESP_LOGE(TAG,
                     "esp_ota_write failed for %s after %u bytes: %s",
                     update->label,
                     (unsigned)received,
                     esp_err_to_name(err));
            (void)esp_ota_abort(ota_handle);
            return send_json_error(req, "500 Internal Server Error", "ota_write_failed");
        }
        received += (size_t)ret;
    }

    err = esp_ota_end(ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_end failed for %s: %s", update->label, esp_err_to_name(err));
        return send_json_error(req, "400 Bad Request", "ota_end_failed");
    }

    err = esp_ota_set_boot_partition(update);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition failed for %s: %s", update->label, esp_err_to_name(err));
        return send_json_error(req, "500 Internal Server Error", "set_boot_partition_failed");
    }

    ESP_LOGW(TAG,
             "OTA upload installed %u bytes to %s; reboot required",
             (unsigned)received,
             update->label);
    err = app_settings_flush_pending();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "post-OTA settings flush failed: %s", esp_err_to_name(err));
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddBoolToObject(root, "reboot_required", true);
    cJSON_AddStringToObject(root, "partition", update->label);
    cJSON_AddNumberToObject(root, "size", received);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_favicon(httpd_req_t *req)
{
    esp_err_t err = set_cached_asset_response_headers(req);
    if (err != ESP_OK) {
        return err;
    }
    httpd_resp_set_status(req, "204 No Content");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t h_err_not_found(httpd_req_t *req, httpd_err_code_t err)
{
    (void)err;
    if (strncmp(req->uri, "/api/", 5) == 0) {
        return send_json_error(req, "404 Not Found", "not_found");
    }
    (void)set_short_response_headers(req);
    httpd_resp_set_status(req, "404 Not Found");
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    return httpd_resp_send(req, "Not Found", HTTPD_RESP_USE_STRLEN);
}

static esp_err_t h_err_method_not_allowed(httpd_req_t *req, httpd_err_code_t err)
{
    (void)err;
    if (strncmp(req->uri, "/api/", 5) == 0) {
        return send_json_error(req, "405 Method Not Allowed", "method_not_allowed");
    }
    (void)set_short_response_headers(req);
    httpd_resp_set_status(req, "405 Method Not Allowed");
    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    return httpd_resp_send(req, "Method Not Allowed", HTTPD_RESP_USE_STRLEN);
}

static bool ext_mode_from_atom_local(const char *atom, cw_decoder_mode_t *out)
{
    if (!atom || !out) return false;
    if (strcasecmp(atom, "off") == 0) { *out = CW_DECODER_MODE_OFF; return true; }
    if (strcasecmp(atom, "cw") == 0) { *out = CW_DECODER_MODE_CW; return true; }
    if (strcasecmp(atom, "rtty") == 0) { *out = CW_DECODER_MODE_RTTY; return true; }
    if (strcasecmp(atom, "psk") == 0 || strcasecmp(atom, "psk31") == 0) {
        *out = CW_DECODER_MODE_PSK31;
        return true;
    }
    return false;
}

static const char *tuner_ext_demod_name_or_unknown(tef_demod_t demod)
{
    return tuner_demod_name(demod);
}

static void add_ext_capabilities(cJSON *root)
{
    xdr_cap_snapshot_t cap;
    xdr_cap_collect_snapshot(&cap);
    cJSON *caps_obj = cJSON_CreateObject();
    if (caps_obj == NULL) {
        return;
    }
    bool iq_supported = cap.iq_lowif12 || cap.iq_stereo_offset || cap.iq_zero_if;
    cJSON_AddNumberToObject(caps_obj, "proto", (double)XDR_CAP_PROTO_VERSION);
    cJSON_AddStringToObject(caps_obj, "board", cap.board_id ? cap.board_id : "unknown");
    cJSON_AddStringToObject(caps_obj, "rtc",
                            (cap.rtc_chip && strcasecmp(cap.rtc_chip, "None") != 0)
                            ? cap.rtc_chip : "none");
    cJSON_AddNumberToObject(caps_obj, "chip_version", (double)cap.patch_version);
    cJSON_AddStringToObject(caps_obj, "chip_model", cap.chip_model ? cap.chip_model : "TEF6686");
    cJSON_AddBoolToObject(caps_obj, "fmsi", cap.has_fmsi);
    cJSON_AddBoolToObject(caps_obj, "fmsi_unlocked", cap.fmsi_unlocked);
    cJSON_AddBoolToObject(caps_obj, "mpx_spectrum", cap.has_mpx_spectrum);
    cJSON_AddBoolToObject(caps_obj, "live_iq", tef6686_live_iq_is_supported());
    cJSON_AddBoolToObject(caps_obj, "live_iq_experimental", tef6686_live_iq_is_experimental());
    cJSON_AddBoolToObject(caps_obj, "band_sweep", cap.has_band_sweep);
    cJSON_AddBoolToObject(caps_obj, "deviation", cap.has_mpx_spectrum);
    cJSON_AddBoolToObject(caps_obj, "oirt", cap.has_oirt);
    cJSON_AddBoolToObject(caps_obj, "air", cap.has_air);
    cJSON_AddBoolToObject(caps_obj, "ssb", cap.has_ssb);
    cJSON_AddBoolToObject(caps_obj, "sam", cap.has_sam);
    cJSON_AddBoolToObject(caps_obj, "nfm", cap.has_nfm);
    cJSON_AddBoolToObject(caps_obj, "polar", cap.has_polar);
    cJSON_AddNumberToObject(caps_obj, "am_filters", cap.am_filter_count);
    cJSON_AddNumberToObject(caps_obj, "fm_own_filters", cap.fm_filter_custom_count);
    cJSON_AddNumberToObject(caps_obj, "decoder", cap.has_decoder ? 1 : 0);
    cJSON_AddBoolToObject(caps_obj, "disc_supported", true);
    cJSON_AddBoolToObject(caps_obj, "iq_supported", iq_supported);
    cJSON_AddBoolToObject(caps_obj, "iq_lowif12", cap.iq_lowif12);
    cJSON_AddBoolToObject(caps_obj, "iq_stereo_offset", cap.iq_stereo_offset);
    cJSON_AddBoolToObject(caps_obj, "iq_zero_if", cap.iq_zero_if);
    cJSON_AddBoolToObject(caps_obj, "iq_draft_q", cap.iq_draft_q);
    cJSON_AddBoolToObject(caps_obj, "i2s", cap.has_i2s);
    cJSON_AddNumberToObject(caps_obj, "sample_rate", (double)cap.sample_rate_hz);
    cJSON_AddStringToObject(caps_obj, "audio_http", cap.audio_http ? cap.audio_http : "");
    cJSON_AddStringToObject(caps_obj, "audio_ws", cap.audio_ws ? cap.audio_ws : "");
    cJSON_AddNumberToObject(caps_obj, "rtsp_port", (double)cap.rtsp_port);
    cJSON_AddBoolToObject(caps_obj, "rtp_push", cap.rtp_push);
    cJSON_AddItemToObject(root, "capabilities", caps_obj);
}

static void add_iq_state(cJSON *root, const tuner_ext_state_t *ext)
{
    if (root == NULL || ext == NULL) {
        return;
    }
    const audio_profile_config_t *profile = audio_profile_get_active();
    cJSON_AddStringToObject(root, "iq_mode", tef6686_iq_mode_name(ext->iq_mode));
    cJSON_AddNumberToObject(root, "iq_offset_hz", ext->iq_offset_hz);
    cJSON_AddStringToObject(root, "iq_audio_profile", profile ? profile->name : "unknown");
    cJSON_AddStringToObject(root, "raw_mode", tuner_raw_mode_name(ext->raw_mode));
    cJSON_AddStringToObject(root, "disc_profile",
                            tuner_disc_profile_name(ext->disc_profile));
    cJSON_AddNumberToObject(root, "iq_bw_khz",
                            ext->iq_bw_khz ? ext->iq_bw_khz : 12);
}

static const char *sam_side_name(uint8_t side)
{
    switch (side) {
    case 1: return "usb";
    case 2: return "lsb";
    default: return "both";
    }
}

static const char *polar_mode_name(uint8_t mode)
{
    switch (mode) {
    case 1: return "1";
    case 2: return "mono";
    default: return "0";
    }
}

static void add_tuner_ext_state_for(cJSON *root, const tuner_state_t *tuner_state)
{
    if (root == NULL || tuner_state == NULL) {
        return;
    }
    tuner_ext_state_t ext = {0};
    tuner_controller_get_ext_state(&ext);

    char decoder_text[CW_DECODER_TEXT_RING_SIZE + 1U];
    tuner_controller_decoder_snapshot_text(decoder_text, sizeof(decoder_text));

    cJSON_AddStringToObject(root, "demod", tuner_ext_demod_name_or_unknown(ext.settings.demod));
    cJSON_AddStringToObject(root, "ext_band", tef_band_name(tuner_state->active_band));
    cJSON_AddNumberToObject(root, "freq_hz", ext.freq_hz > 0 ? ext.freq_hz : tuner_state->status.frequency * 1000U);
    cJSON_AddNumberToObject(root, "am_filter", ext.settings.am_filter);
    cJSON_AddNumberToObject(root, "fm_custom_bw_khz", ext.settings.fm_custom_bw_khz);
    cJSON_AddNumberToObject(root, "step_hz", ext.settings.step_hz);
    cJSON_AddBoolToObject(root, "mute_while_tuning", !ext.settings.no_mute_tuning);
    cJSON_AddBoolToObject(root, "no_mute_tuning", ext.settings.no_mute_tuning);
    cJSON_AddBoolToObject(root, "ssb_agc_fast", ext.settings.ssb_agc_fast);
    cJSON_AddStringToObject(root, "sam_side", sam_side_name(ext.settings.sam_side));
    cJSON_AddStringToObject(root, "polar", polar_mode_name(ext.settings.polar_mode));
    cJSON_AddBoolToObject(root, "polar_active", ext.polar_active);
    cJSON_AddBoolToObject(root, "polar_locked", ext.polar_locked);
    cJSON_AddBoolToObject(root, "fmsi", ext.fmsi_enabled);
    cJSON_AddStringToObject(root, "decoder", tuner_decoder_mode_name(ext.decoder_mode));
    cJSON_AddBoolToObject(root, "decoder_running", ext.decoder_running);
    cJSON_AddNumberToObject(root, "decoder_rtty_mode", ext.decoder_rtty_mode);
    cJSON_AddBoolToObject(root, "decoder_reverse", ext.decoder_reverse);
    cJSON_AddNumberToObject(root, "decoder_pitch_hz", ext.decoder_pitch_hz);
    cJSON_AddStringToObject(root, "decoder_text", decoder_text);
    add_iq_state(root, &ext);
    add_ext_capabilities(root);
}

static void add_tuner_ext_state(cJSON *root)
{
    if (root == NULL) {
        return;
    }
    tuner_state_t tuner_state = tuner_controller_get_state();
    add_tuner_ext_state_for(root, &tuner_state);
}

static esp_err_t h_get_tuner_ext(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return send_json_response(req, NULL);
    }
    cJSON_AddBoolToObject(root, "ok", true);
    add_tuner_ext_state(root);
    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static bool parse_sam_side_json(cJSON *item, uint8_t *out)
{
    if (!item) return false;
    if (cJSON_IsNumber(item)) {
        int v = item->valueint;
        if (v < 0 || v > 2) return false;
        *out = (uint8_t)v;
        return true;
    }
    if (cJSON_IsString(item) && item->valuestring) {
        if (strcmp(item->valuestring, "both") == 0) { *out = 0; return true; }
        if (strcmp(item->valuestring, "usb") == 0) { *out = 1; return true; }
        if (strcmp(item->valuestring, "lsb") == 0) { *out = 2; return true; }
    }
    return false;
}

static bool parse_polar_json(cJSON *item, uint8_t *out)
{
    if (!item) return false;
    if (cJSON_IsNumber(item)) {
        int v = item->valueint;
        if (v < 0 || v > 2) return false;
        *out = (uint8_t)v;
        return true;
    }
    if (cJSON_IsString(item) && item->valuestring) {
        const char *s = item->valuestring;
        if (strcmp(s, "0") == 0 || strcmp(s, "off") == 0) { *out = 0; return true; }
        if (strcmp(s, "1") == 0 || strcmp(s, "stereo") == 0) { *out = 1; return true; }
        if (strcmp(s, "mono") == 0 || strcmp(s, "2") == 0) { *out = 2; return true; }
    }
    return false;
}

static esp_err_t h_post_tuner_ext(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }
    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    bool has_band = false;
    tef_band_t target_band = TEF_BAND_FM;
    bool has_freq_hz = false;
    uint32_t freq_hz = 0;
    int seek_cmd = 0; // 0 = none, 1 = down, 2 = up, 3 = stop
    bool has_demod = false;
    tef_demod_t demod = TEF_DEMOD_WFM;
    bool has_am_filter = false;
    int am_filter = 0;
    bool has_fm_bw = false;
    int fm_bw = 0;
    bool has_step = false;
    int step = 0;
    bool has_mute = false;
    bool mute_while_tuning = true;
    bool has_no_mute = false;
    bool no_mute = false;
    bool has_ssb_agc = false;
    bool ssb_agc_fast = false;
    bool has_sam_side = false;
    uint8_t sam_side = 0;
    bool has_polar = false;
    uint8_t polar = 0;
    bool has_fmsi = false;
    bool fmsi_enabled = true;
    bool has_decoder = false;
    cw_decoder_mode_t dec_mode = CW_DECODER_MODE_OFF;
    bool has_dec_rtty = false;
    int dec_rtty = 0;
    bool has_dec_rev = false;
    bool dec_rev = false;
    bool has_dec_pitch = false;
    int dec_pitch = 700;
    bool has_raw_mode = false;
    tuner_raw_mode_t raw_mode = TUNER_RAW_MODE_OFF;
    bool has_disc_profile = false;
    tuner_disc_profile_t disc_profile = TUNER_DISC_PROFILE_OFF;
    bool has_iq_bw = false;
    int iq_bw = 12;
    bool has_iq_offset = false;
    int iq_offset = 12000;

    const char *str_value = NULL;
    bool present = false;
    err = json_read_string(body, "band", &str_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        if (parse_ext_band_name(str_value, &target_band) != ESP_OK) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        has_band = true;
    }

    err = json_read_string(body, "seek", &str_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        if (!str_value) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        if (strcasecmp(str_value, "down") == 0) seek_cmd = 1;
        else if (strcasecmp(str_value, "up") == 0) seek_cmd = 2;
        else if (strcasecmp(str_value, "stop") == 0) seek_cmd = 3;
        else {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
    }

    err = json_read_string(body, "demod", &str_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        if (!tuner_demod_from_name(str_value, &demod)) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        has_demod = true;
    }

    int int_value = 0;
    err = json_read_int(body, "freq_hz", &int_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        if (int_value <= 0) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        freq_hz = (uint32_t)int_value;
        has_freq_hz = true;
    }
    err = json_read_int(body, "am_filter", &int_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        if (int_value < 0 || int_value > TEF6686_AM_FILTER_COUNT) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        am_filter = int_value;
        has_am_filter = true;
    }

    err = json_read_int(body, "fm_custom_bw_khz", &int_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        if (int_value != 0 && int_value != 28 && int_value != 32 &&
            int_value != 36 && int_value != 42 && int_value != 48) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        fm_bw = int_value;
        has_fm_bw = true;
    }

    err = json_read_int(body, "step_hz", &int_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        if (int_value < 0) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        step = int_value;
        has_step = true;
    }

    bool bool_value = false;
    err = json_read_bool(body, "mute_while_tuning", &bool_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        mute_while_tuning = bool_value;
        has_mute = true;
    }
    err = json_read_bool(body, "no_mute_tuning", &bool_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        no_mute = bool_value;
        has_no_mute = true;
    }
    err = json_read_bool(body, "ssb_agc_fast", &bool_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        ssb_agc_fast = bool_value;
        has_ssb_agc = true;
    }

    cJSON *item = cJSON_GetObjectItemCaseSensitive(body, "sam_side");
    if (item != NULL) {
        if (!parse_sam_side_json(item, &sam_side)) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        has_sam_side = true;
    }
    item = cJSON_GetObjectItemCaseSensitive(body, "polar");
    if (item != NULL) {
        if (!parse_polar_json(item, &polar)) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        has_polar = true;
    }

    err = json_read_bool(body, "fmsi", &bool_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        fmsi_enabled = bool_value;
        has_fmsi = true;
    }

    err = json_read_string(body, "decoder", &str_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        if (!str_value || !ext_mode_from_atom_local(str_value, &dec_mode)) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        has_decoder = true;
    }
    err = json_read_int(body, "decoder_rtty_mode", &int_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        if (int_value < 0 || int_value > 2) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        dec_rtty = int_value;
        has_dec_rtty = true;
    }
    err = json_read_bool(body, "decoder_reverse", &bool_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        dec_rev = bool_value;
        has_dec_rev = true;
    }
    err = json_read_int(body, "decoder_pitch_hz", &int_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        if (int_value < 50 || int_value > 5000) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        dec_pitch = int_value;
        has_dec_pitch = true;
    }

    err = json_read_string(body, "raw_mode", &str_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        if (!str_value) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        if (strcasecmp(str_value, "off") == 0) raw_mode = TUNER_RAW_MODE_OFF;
        else if (strcasecmp(str_value, "iq") == 0) raw_mode = TUNER_RAW_MODE_IQ;
        else if (strcasecmp(str_value, "disc") == 0) raw_mode = TUNER_RAW_MODE_DISC;
        else {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        has_raw_mode = true;
    }

    err = json_read_string(body, "disc_profile", &str_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        if (!str_value ||
            !tuner_disc_profile_from_name(str_value, &disc_profile)) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        has_disc_profile = true;
    }

    err = json_read_int(body, "iq_bw_khz", &int_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        if (int_value != 12 && int_value != 17) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        iq_bw = int_value;
        has_iq_bw = true;
    }

    err = json_read_int(body, "iq_offset_hz", &int_value, &present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (present) {
        if (int_value != 0 && int_value != 6000 &&
            int_value != 8000 && int_value != 12000) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_arg");
        }
        iq_offset = int_value;
        has_iq_offset = true;
    }
    cJSON_Delete(body);

    // Exiting raw mode must happen before applying normal tuner fields, which
    // reject updates while IQ/DISC owns the DSP image.
    if (has_raw_mode && raw_mode == TUNER_RAW_MODE_OFF) {
        err = tuner_controller_exit_raw_mode();
        if (err != ESP_OK) goto apply_failed;
        if (has_iq_bw) {
            err = tuner_controller_set_iq_bw_preference((uint8_t)iq_bw);
            if (err != ESP_OK) goto apply_failed;
            has_iq_bw = false;
        }
        has_raw_mode = false;
    }

    if (has_raw_mode || has_disc_profile || has_iq_bw || seek_cmd != 0) {
        err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
        if (err != ESP_OK) goto apply_failed;
    }

    {
        tuner_ext_state_t active_ext = {0};
        tuner_controller_get_ext_state(&active_ext);
        if (active_ext.raw_mode != TUNER_RAW_MODE_OFF &&
            (has_band || has_freq_hz || has_demod)) {
            err = ESP_ERR_INVALID_STATE;
            goto apply_failed;
        }
    }

    if (seek_cmd == 3) {
        if (!tuner_controller_abort_seek()) {
            err = ESP_ERR_TIMEOUT;
            goto apply_failed;
        }
    }

    if (has_band) {
        tef_capabilities_t caps = {0};
        (void)tef6686_get_capabilities(&caps);
        if ((target_band == TEF_BAND_AIR && !caps.supports_air_band) ||
            (target_band == TEF_BAND_OIRT && caps.oirt_max_khz == 0)) {
            err = ESP_ERR_NOT_SUPPORTED;
            goto apply_failed;
        }
        if (!has_freq_hz || !has_demod) {
            if (has_demod) {
                err = app_settings_switch_band_ext_demod(target_band, demod, NULL);
            } else {
                err = app_settings_switch_band_ext(target_band, NULL);
            }
            if (err != ESP_OK) goto apply_failed;
        }
    }

    if (has_freq_hz) {
        tef_demod_t target_demod = demod;
        if (!has_demod) {
            tuner_ext_state_t ext = {0};
            tuner_controller_get_ext_state(&ext);
            target_demod = ext.settings.demod;
        }
        err = app_settings_tune_ext(freq_hz, target_demod);
        if (err != ESP_OK) goto apply_failed;
    } else if (has_demod && !has_band) {
        err = app_settings_set_ext_demod(demod);
        if (err != ESP_OK) goto apply_failed;
    }
    if (has_am_filter) {
        err = app_settings_set_ext_am_filter((uint8_t)am_filter);
        if (err != ESP_OK) goto apply_failed;
    }
    if (has_fm_bw) {
        err = app_settings_set_ext_fm_custom_bw((uint16_t)fm_bw);
        if (err != ESP_OK) goto apply_failed;
    }
    if (has_step) {
        err = app_settings_set_ext_step_hz((uint32_t)step);
        if (err != ESP_OK) goto apply_failed;
    }
    if (has_no_mute) {
        err = app_settings_set_ext_no_mute_tuning(no_mute);
        if (err != ESP_OK) goto apply_failed;
    } else if (has_mute) {
        err = app_settings_set_ext_no_mute_tuning(!mute_while_tuning);
        if (err != ESP_OK) goto apply_failed;
    }
    if (has_ssb_agc) {
        err = app_settings_set_ext_ssb_agc_fast(ssb_agc_fast);
        if (err != ESP_OK) goto apply_failed;
    }
    if (has_sam_side) {
        err = app_settings_set_ext_sam_side(sam_side);
        if (err != ESP_OK) goto apply_failed;
    }
    if (has_polar) {
        err = app_settings_set_ext_polar_mode(polar);
        if (err != ESP_OK) goto apply_failed;
    }
    if (has_fmsi) {
        err = app_settings_set_fmsi(fmsi_enabled);
        if (err != ESP_OK) goto apply_failed;
    }
    if (has_decoder || has_dec_rtty || has_dec_rev || has_dec_pitch) {
        tuner_ext_state_t ext = {0};
        tuner_controller_get_ext_state(&ext);
        if (!has_dec_rtty) dec_rtty = ext.decoder_rtty_mode;
        if (!has_dec_rev) dec_rev = ext.decoder_reverse;
        if (!has_dec_pitch) dec_pitch = ext.decoder_pitch_hz ? (int)ext.decoder_pitch_hz : 700;
        if (has_decoder) {
            err = tuner_controller_set_decoder(dec_mode, (uint8_t)dec_rtty, dec_rev, (uint32_t)dec_pitch);
            if (err != ESP_OK) goto apply_failed;
            if (dec_mode == CW_DECODER_MODE_OFF && (has_dec_rtty || has_dec_rev || has_dec_pitch)) {
                err = tuner_controller_set_decoder_params((uint8_t)dec_rtty, dec_rev, (uint32_t)dec_pitch);
                if (err != ESP_OK) goto apply_failed;
            }
        } else {
            err = tuner_controller_set_decoder_params((uint8_t)dec_rtty, dec_rev, (uint32_t)dec_pitch);
            if (err != ESP_OK) goto apply_failed;
        }
    }
    if (seek_cmd == 1 || seek_cmd == 2) {
        tuner_state_t state = tuner_controller_get_state();
        if (state.active_band != TEF_BAND_FM && state.active_band != TEF_BAND_LW &&
            state.active_band != TEF_BAND_MW && state.active_band != TEF_BAND_SW) {
            err = ESP_ERR_NOT_SUPPORTED;
            goto apply_failed;
        }
        err = app_settings_start_seek(seek_cmd == 2, state.active_band != TEF_BAND_FM);
        if (err != ESP_OK) goto apply_failed;
    }

    if (has_raw_mode) {
        if (raw_mode == TUNER_RAW_MODE_IQ) {
            tuner_state_t state = tuner_controller_get_state();
            if (state.active_band != TEF_BAND_LW &&
                state.active_band != TEF_BAND_MW &&
                state.active_band != TEF_BAND_SW) {
                return send_json_error(req, "400 Bad Request", "iq_am_band_only");
            }
            if (has_iq_offset) {
                tef_iq_mode_t iq_mode = TEF_IQ_LOWIF12;
                int32_t offset_hz = TEF6686_IQ_LOWIF12_OFFSET_HZ;
                if (iq_offset == 0) {
                    iq_mode = TEF_IQ_ZERO_IF;
                    offset_hz = 0;
                } else if (iq_offset == 6000 || iq_offset == 8000) {
                    iq_mode = TEF_IQ_STEREO_OFFSET;
                    offset_hz = iq_offset;
                }
                err = tuner_controller_enter_iq_mode_bw(
                    iq_mode, offset_hz, 0, has_iq_bw ? (uint8_t)iq_bw : 0);
            } else {
                err = tuner_controller_enter_iq_preferred(has_iq_bw ? (uint8_t)iq_bw : 0);
            }
        } else {
            tuner_disc_profile_t target = disc_profile;
            if (!has_disc_profile || target == TUNER_DISC_PROFILE_OFF) {
                target = TUNER_DISC_PROFILE_AUTO;
            }
            err = tuner_controller_set_disc_profile(target);
        }
        if (err != ESP_OK) goto apply_failed;
    } else if (has_disc_profile) {
        err = tuner_controller_set_disc_profile(disc_profile);
        if (err != ESP_OK) goto apply_failed;
        if (has_iq_bw) {
            err = tuner_controller_set_iq_bw_preference((uint8_t)iq_bw);
            if (err != ESP_OK) goto apply_failed;
        }
    } else if (has_iq_bw) {
        err = tuner_controller_set_iq_bw_preference((uint8_t)iq_bw);
        if (err != ESP_OK) goto apply_failed;
    }

    {
        cJSON *root = cJSON_CreateObject();
        if (root == NULL) {
            return send_json_response(req, NULL);
        }
        cJSON_AddBoolToObject(root, "ok", true);
        add_tuner_ext_state(root);
        err = send_json_response(req, root);
        cJSON_Delete(root);
        return err;
    }

apply_failed:
    if (err == ESP_ERR_INVALID_ARG) {
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (err == ESP_ERR_INVALID_STATE) {
        return send_json_error(req, "409 Conflict", "busy");
    }
    if (err == ESP_ERR_NOT_SUPPORTED) {
        return send_json_error(req, "400 Bad Request", "unsupported");
    }
    return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
}

static esp_err_t h_get_state(httpd_req_t *req)
{
    tuner_state_t state = tuner_controller_get_state();
    cJSON *root = cJSON_CreateObject();
    cJSON *status = cJSON_CreateObject();
    cJSON *quality = cJSON_CreateObject();
    cJSON *rds = cJSON_CreateObject();

    if (root == NULL || status == NULL || quality == NULL || rds == NULL) {
        cJSON_Delete(root);
        cJSON_Delete(status);
        cJSON_Delete(quality);
        cJSON_Delete(rds);
        return send_json_response(req, NULL);
    }

    add_tuner_state(status, &state);
    add_quality_state(quality, &state.quality);
    cJSON_AddNumberToObject(quality, "dev_khz10", state.deviation_khz10);
    add_rds_state(rds);

    cJSON_AddItemToObject(root, "status", status);
    cJSON_AddItemToObject(root, "quality", quality);
    cJSON_AddItemToObject(root, "rds", rds);

    add_tuner_ext_state_for(root, &state);

    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_net_audio(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }
#if !BOARD_HAS_I2S_AUDIO
    return send_json_error(req, "501 Not Implemented", "digital_audio_not_supported");
#endif

    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    // Optional "enabled" toggle.
    bool enabled = false;
    bool enabled_present = false;
    err = json_read_bool(body, "enabled", &enabled, &enabled_present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (enabled_present) {
        err = app_settings_set_net_audio_enabled(enabled);
        if (err != ESP_OK) {
            cJSON_Delete(body);
            return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
        }
    }

    // Optional "host" set.
    cJSON *jhost = cJSON_GetObjectItemCaseSensitive(body, "host");
    if (cJSON_IsString(jhost)) {
        err = app_settings_set_net_audio_host(jhost->valuestring);
        if (err != ESP_OK) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", esp_err_to_name(err));
        }
    }

    // Optional "port" set.
    int port_value = 0;
    bool port_present = false;
    err = json_read_int(body, "port", &port_value, &port_present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (port_present) {
        if (port_value < 1 || port_value > 65535) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_port");
        }
        err = app_settings_set_net_audio_port((uint16_t)port_value);
        if (err != ESP_OK) {
            cJSON_Delete(body);
            return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
        }
    }

    // Optional "test_tone" toggle (instant, no restart; only meaningful while running).
    bool tone = false;
    bool tone_present = false;
    err = json_read_bool(body, "test_tone", &tone, &tone_present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (tone_present) {
        net_audio_set_test_tone(tone);
    }

    cJSON_Delete(body);

    // Apply: if enabled with a host, (re)start the stream; if disabled, stop it.
    app_device_settings_t dev = {0};
    app_settings_get_device(&dev);
    if (dev.net_audio_enabled && dev.net_audio_host[0] != '\0') {
        err = net_audio_start(dev.net_audio_host, dev.net_audio_port);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "net_audio_start: %s", esp_err_to_name(err));
        }
    } else {
        net_audio_stop();
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddBoolToObject(root, "net_audio_enabled", dev.net_audio_enabled);
    cJSON_AddStringToObject(root, "net_audio_host", dev.net_audio_host);
    cJSON_AddNumberToObject(root, "net_audio_port", dev.net_audio_port);
    cJSON_AddBoolToObject(root, "test_tone", net_audio_test_tone_enabled());
    cJSON_AddBoolToObject(root, "net_audio_running", net_audio_is_running());
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_get_net_audio_diag(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    net_audio_diagnostics_t diag;
    net_audio_get_diagnostics(&diag);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "running", diag.running);
    cJSON_AddBoolToObject(root, "test_tone", diag.test_tone);
    cJSON_AddNumberToObject(root, "packets_sent", (double)diag.packets_sent);
    cJSON_AddNumberToObject(root, "send_errors", (double)diag.send_errors);
    cJSON_AddNumberToObject(root, "ring_drops", (double)diag.ring_drops);
    cJSON_AddNumberToObject(root, "ring_high_watermark", (double)diag.ring_high_watermark);
    cJSON_AddStringToObject(root, "last_peer", diag.last_peer);
    cJSON_AddStringToObject(root, "last_error", diag.last_error);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_rtsp(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }
#if !BOARD_HAS_I2S_AUDIO
    return send_json_error(req, "501 Not Implemented", "digital_audio_not_supported");
#endif

    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    bool enabled = false;
    bool enabled_present = false;
    err = json_read_bool(body, "enabled", &enabled, &enabled_present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (enabled_present) {
        err = app_settings_set_rtsp_enabled(enabled);
        if (err != ESP_OK) {
            cJSON_Delete(body);
            return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
        }
    }

    int port_value = 0;
    bool port_present = false;
    err = json_read_int(body, "port", &port_value, &port_present);
    if (err != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_arg");
    }
    if (port_present) {
        if (port_value < 1 || port_value > 65535) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_port");
        }
        err = app_settings_set_rtsp_port((uint16_t)port_value);
        if (err != ESP_OK) {
            cJSON_Delete(body);
            return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
        }
    }
    cJSON_Delete(body);

    app_device_settings_t dev = {0};
    app_settings_get_device(&dev);
    if (dev.rtsp_enabled) {
        err = rtsp_audio_start(dev.rtsp_port);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "rtsp_audio_start: %s", esp_err_to_name(err));
        }
    } else {
        (void)rtsp_audio_stop();
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddBoolToObject(root, "rtsp_enabled", dev.rtsp_enabled);
    cJSON_AddNumberToObject(root, "rtsp_port", dev.rtsp_port);
    cJSON_AddBoolToObject(root, "rtsp_listening", rtsp_audio_is_listening());
    cJSON_AddBoolToObject(root, "rtsp_playing", rtsp_audio_is_playing());
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_get_nvs_health(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    app_nvs_health_t health;
    memset(&health, 0, sizeof(health));
    esp_err_t health_err = app_settings_get_nvs_health(&health);

    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return send_json_response(req, NULL);
    }
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddNumberToObject(root, "used_entries", (double)health.used_entries);
    cJSON_AddNumberToObject(root, "free_entries", (double)health.free_entries);
    cJSON_AddNumberToObject(root, "available_entries", (double)health.available_entries);
    cJSON_AddNumberToObject(root, "total_entries", (double)health.total_entries);
    cJSON_AddNumberToObject(root, "namespace_count", (double)health.namespace_count);
    cJSON_AddNumberToObject(root, "commit_count", (double)health.commit_count);
    cJSON_AddNumberToObject(root, "skipped_unchanged_count",
                            (double)health.skipped_unchanged_count);
    cJSON_AddNumberToObject(root, "last_error_code", (double)health.last_error);
    cJSON_AddStringToObject(root, "last_error", esp_err_to_name(health.last_error));
    cJSON_AddBoolToObject(root, "dirty", health.dirty);
    cJSON_AddBoolToObject(root, "health_ok", health.health_ok);
    cJSON_AddNumberToObject(root, "free_percent", health.free_percent);
    cJSON_AddNumberToObject(root, "free_warn_percent", APP_NVS_HEALTH_FREE_WARN_PERCENT);
    cJSON_AddStringToObject(root, "stats_error", esp_err_to_name(health_err));
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static const char *web_audio_active_codec_name(const web_audio_diag_t *diag)
{
    bool has_pcm = false;
    bool has_adpcm = false;
    for (size_t i = 0; i < WEB_AUDIO_MAX_CLIENTS; i++) {
        if (!diag->clients[i].active) {
            continue;
        }
        if (strcmp(diag->clients[i].codec, "adpcm") == 0) {
            has_adpcm = true;
        } else {
            has_pcm = true;
        }
    }
    if (has_pcm && has_adpcm) {
        return "mixed";
    }
    if (has_adpcm) {
        return "adpcm";
    }
    if (has_pcm) {
        return "pcm";
    }
    return "none";
}

static esp_err_t h_get_audio_fanout(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    audio_fanout_snapshot_t snap;
    memset(&snap, 0, sizeof(snap));
    bool bus_ok = audio_fanout_get_stats_snapshot(&snap);
    web_audio_diag_t diag;
    web_audio_stream_get_diagnostics(&diag);

    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return send_json_response(req, NULL);
    }
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddBoolToObject(root, "available", bus_ok && snap.available);
    cJSON_AddNumberToObject(root, "ring_bytes", (double)snap.stats.ring_bytes);
    cJSON_AddNumberToObject(root, "written_frames", (double)snap.stats.written_frames);
    cJSON_AddNumberToObject(root, "buffered_frames", (double)snap.stats.buffered_frames);
    cJSON_AddNumberToObject(root, "active_consumers", (double)snap.stats.active_consumers);
    cJSON_AddNumberToObject(root, "active_clients", diag.active_count);
    cJSON_AddStringToObject(root, "codec", web_audio_active_codec_name(&diag));
    cJSON_AddNumberToObject(root, "total_clients_served", diag.total_clients_served);
    cJSON_AddNumberToObject(root, "rejected_capacity", diag.rejected_capacity);
    cJSON_AddNumberToObject(root, "rejected_auth", diag.rejected_auth);

    cJSON *consumers = cJSON_CreateArray();
    cJSON *clients = cJSON_CreateArray();
    if (consumers == NULL || clients == NULL) {
        cJSON_Delete(consumers);
        cJSON_Delete(clients);
        cJSON_Delete(root);
        return send_json_response(req, NULL);
    }
    if (bus_ok && snap.available) {
        for (size_t i = 0; i < AUDIO_FANOUT_MAX_CONSUMERS; i++) {
            const audio_fanout_consumer_stats_t *cs = &snap.consumers[i];
            if (!cs->active) {
                continue;
            }
            cJSON *item = cJSON_CreateObject();
            if (item == NULL) {
                continue;
            }
            cJSON_AddNumberToObject(item, "id", (double)i);
            cJSON_AddStringToObject(item, "name", cs->name);
            cJSON_AddNumberToObject(item, "read_frames", (double)cs->read_frames);
            cJSON_AddNumberToObject(item, "dropped_frames", (double)cs->dropped_frames);
            cJSON_AddNumberToObject(item, "overrun_events", (double)cs->overrun_events);
            cJSON_AddNumberToObject(item, "buffered_frames", (double)cs->buffered_frames);
            cJSON_AddItemToArray(consumers, item);
        }
    }
    for (size_t i = 0; i < WEB_AUDIO_MAX_CLIENTS; i++) {
        const web_audio_client_diag_t *client = &diag.clients[i];
        cJSON *item = cJSON_CreateObject();
        if (item == NULL) {
            continue;
        }
        cJSON_AddBoolToObject(item, "active", client->active);
        cJSON_AddNumberToObject(item, "slot", client->slot);
        cJSON_AddStringToObject(item, "codec", client->codec);
        cJSON_AddNumberToObject(item, "seq", client->seq);
        cJSON_AddNumberToObject(item, "frames_sent", (double)client->frames_sent);
        cJSON_AddNumberToObject(item, "bytes_sent", (double)client->bytes_sent);
        cJSON_AddNumberToObject(item, "send_errors", client->send_errors);
        cJSON_AddNumberToObject(item, "read_frames", (double)client->read_frames);
        cJSON_AddNumberToObject(item, "dropped_frames", (double)client->dropped_frames);
        cJSON_AddNumberToObject(item, "overrun_events", (double)client->overrun_events);
        cJSON_AddNumberToObject(item, "buffered_frames", (double)client->buffered_frames);
        cJSON_AddItemToArray(clients, item);
    }
    cJSON_AddItemToObject(root, "consumers", consumers);
    cJSON_AddItemToObject(root, "clients", clients);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static bool parse_spectrum_band(const char *s, tef_band_t *out)
{
    if (!s || !out) {
        return false;
    }
    if (strcasecmp(s, "FM") == 0) { *out = TEF_BAND_FM; return true; }
    if (strcasecmp(s, "OIRT") == 0) { *out = TEF_BAND_OIRT; return true; }
    if (strcasecmp(s, "AIR") == 0) { *out = TEF_BAND_AIR; return true; }
    if (strcasecmp(s, "LW") == 0) { *out = TEF_BAND_LW; return true; }
    if (strcasecmp(s, "MW") == 0) { *out = TEF_BAND_MW; return true; }
    if (strcasecmp(s, "SW") == 0) { *out = TEF_BAND_SW; return true; }
    return false;
}

static esp_err_t h_get_spectrum_mpx(httpd_req_t *req)
{
    bool reset = false;
    char query[64] = {0};
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        char val[16] = {0};
        if (httpd_query_key_value(query, "reset", val, sizeof(val)) == ESP_OK &&
            (strcmp(val, "1") == 0 || strcasecmp(val, "true") == 0)) {
            reset = true;
        }
    }

    tuner_mpx_spectrum_t *spec = (tuner_mpx_spectrum_t *)heap_caps_calloc(
        1, sizeof(tuner_mpx_spectrum_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!spec) {
        spec = (tuner_mpx_spectrum_t *)calloc(1, sizeof(tuner_mpx_spectrum_t));
    }
    if (!spec) {
        return send_json_error(req, "500 Internal Server Error", "out_of_memory");
    }

    esp_err_t cap_err = tuner_spectrum_capture_mpx(reset, spec);
    if (cap_err != ESP_OK) {
        free(spec);
        if (cap_err == ESP_ERR_INVALID_STATE) {
            return send_json_error(req, "409 Conflict", "mpx_requires_fm_wfm");
        }
        if (cap_err == ESP_ERR_TIMEOUT) {
            return send_json_error(req, "503 Service Unavailable", "mpx_capture_timeout");
        }
        return send_json_error(req, "500 Internal Server Error", esp_err_to_name(cap_err));
    }

    const size_t buf_cap = 2304U;
    char *buf = (char *)heap_caps_malloc(buf_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        buf = (char *)malloc(buf_cap);
    }
    if (!buf) {
        free(spec);
        return send_json_error(req, "500 Internal Server Error", "out_of_memory");
    }

    char mpx_pwr_buf[24];
    if (isnan(spec->mpx_power_dbr) || isinf(spec->mpx_power_dbr)) {
        snprintf(mpx_pwr_buf, sizeof(mpx_pwr_buf), "null");
    } else {
        snprintf(mpx_pwr_buf, sizeof(mpx_pwr_buf), "%.2f", spec->mpx_power_dbr);
    }

    int pos = snprintf(
        buf, buf_cap,
        "{\"ok\":true,\"polar\":%s,\"oirt\":%s,\"freq_hz\":%" PRIu32 ",\"rate_hz\":%" PRIu32 ","
        "\"peak_dev_khz10\":%u,\"pilot_khz\":%.2f,\"rds_khz\":%.2f,"
        "\"mpx_power_dbr\":%s,\"hi_sub_khz\":%.2f,\"hi_sub_db\":%.1f,"
        "\"hi_sub_prom_db\":%.1f,\"hi_max_khz\":%.1f,\"range_db\":%u,\"bins\":[",
        spec->polar ? "true" : "false",
        spec->oirt ? "true" : "false",
        spec->freq_hz,
        spec->sample_rate_hz,
        (unsigned)spec->peak_dev_khz10,
        spec->pilot_khz,
        spec->rds_khz,
        mpx_pwr_buf,
        spec->hi_sub_khz,
        spec->hi_sub_db,
        spec->hi_sub_prom_db,
        spec->hi_max_khz,
        (unsigned)spec->range_db);

    for (uint32_t i = 0; i < TUNER_MPX_DISPLAY_BINS && pos > 0 && (size_t)pos + 8U < buf_cap; i++) {
        pos += snprintf(buf + pos, buf_cap - (size_t)pos, "%s%u",
                        i ? "," : "", (unsigned)spec->bins[i]);
    }
    if (pos > 0 && (size_t)pos + 3U < buf_cap) {
        buf[pos++] = ']';
        buf[pos++] = '}';
        buf[pos] = '\0';
    } else {
        free(buf);
        free(spec);
        return send_json_error(req, "500 Internal Server Error", "mpx_buffer_overflow");
    }

    free(spec);
    esp_err_t err = set_short_response_headers(req);
    if (err == ESP_OK) {
        err = httpd_resp_set_type(req, "application/json");
    }
    if (err == ESP_OK) {
        err = httpd_resp_send(req, buf, pos);
    }
    free(buf);
    return err;
}

static esp_err_t send_live_iq_snapshot_json(httpd_req_t *req,
                                            const tuner_live_iq_snapshot_t *snap)
{
    const size_t buf_cap = 3584U;
    char *buf = (char *)heap_caps_malloc(buf_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        buf = (char *)malloc(buf_cap);
    }
    if (!buf) {
        return send_json_error(req, "500 Internal Server Error", "out_of_memory");
    }

    static const char k_hex[] = "0123456789abcdef";
    int pos = snprintf(
        buf, buf_cap,
        "{\"ok\":true,\"inverted\":%s,\"experimental\":%s,\"rate_hz\":%" PRIu32 ","
        "\"center_hz\":%" PRId32 ",\"dial_hz\":%" PRId32 ","
        "\"span_hz\":%" PRId32 ",\"origin_hz\":%" PRId32 ","
        "\"view_start_hz\":%" PRId32 ","
        "\"sideband\":%d,\"filter_hz\":%" PRId32 ",\"zoom\":%u,"
        "\"wf\":\"",
        snap->inverted ? "true" : "false",
        snap->experimental ? "true" : "false",
        snap->sample_rate_hz,
        snap->center_hz,
        snap->dial_hz,
        snap->span_hz,
        snap->origin_hz,
        snap->view_start_hz,
        (int)snap->sideband,
        snap->filter_hz,
        (unsigned)snap->zoom);
    if (pos <= 0 || (size_t)pos + TUNER_LIVE_IQ_POINTS + 16U >= buf_cap) {
        free(buf);
        return send_json_error(req, "500 Internal Server Error", "live_iq_buffer_overflow");
    }
    for (uint32_t i = 0; i < TUNER_LIVE_IQ_POINTS; i++) {
        buf[pos++] = k_hex[snap->wf_row[i] & 0x0FU];
    }
    int added = snprintf(buf + pos, buf_cap - (size_t)pos, "\",\"profile\":[");
    if (added <= 0 || (size_t)pos + (size_t)added >= buf_cap) {
        free(buf);
        return send_json_error(req, "500 Internal Server Error", "live_iq_buffer_overflow");
    }
    pos += added;

    uint32_t count = 0;
    for (; count < TUNER_LIVE_IQ_POINTS && (size_t)pos + 8U < buf_cap; count++) {
        added = snprintf(buf + pos, buf_cap - (size_t)pos, "%s%u",
                         count ? "," : "", (unsigned)snap->profile[count]);
        if (added <= 0 || (size_t)pos + (size_t)added >= buf_cap) {
            break;
        }
        pos += added;
    }
    if (count != TUNER_LIVE_IQ_POINTS || (size_t)pos + 3U >= buf_cap) {
        free(buf);
        return send_json_error(req, "500 Internal Server Error", "live_iq_buffer_overflow");
    }
    buf[pos++] = ']';
    buf[pos++] = '}';
    buf[pos] = '\0';

    esp_err_t err = set_short_response_headers(req);
    if (err == ESP_OK) {
        err = httpd_resp_set_type(req, "application/json");
    }
    if (err == ESP_OK) {
        err = httpd_resp_send(req, buf, pos);
    }
    free(buf);
    return err;
}

// Read-only GET handler: never reloads DSP patches, arms/disarms hooks, or
// mutates shared state. Control (start/poll/stop/reset) requires authenticated POST.
static esp_err_t h_get_spectrum_live_iq(httpd_req_t *req)
{
    char query[96] = {0};
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        char val[16] = {0};
        if (httpd_query_key_value(query, "stop", val, sizeof(val)) == ESP_OK ||
            httpd_query_key_value(query, "reset", val, sizeof(val)) == ESP_OK) {
            return send_json_error(req, "405 Method Not Allowed", "use_post_for_live_iq_control");
        }
    }

    tuner_live_iq_snapshot_t *snap = (tuner_live_iq_snapshot_t *)heap_caps_calloc(
        1, sizeof(tuner_live_iq_snapshot_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!snap) {
        snap = (tuner_live_iq_snapshot_t *)calloc(1, sizeof(tuner_live_iq_snapshot_t));
    }
    if (!snap) {
        return send_json_error(req, "500 Internal Server Error", "out_of_memory");
    }

    if (!tuner_spectrum_get_live_iq(snap)) {
        bool exp_flag = snap->experimental;
        int err_code = (int)snap->error_code;
        free(snap);
        char msg[112];
        int n = snprintf(msg, sizeof(msg),
                         "{\"ok\":false,\"pending\":true,\"experimental\":%s,\"error_code\":%d}",
                         exp_flag ? "true" : "false", err_code);
        esp_err_t err = set_short_response_headers(req);
        if (err == ESP_OK) err = httpd_resp_set_type(req, "application/json");
        if (err == ESP_OK) err = httpd_resp_send(req, msg, n);
        return err;
    }

    esp_err_t err = send_live_iq_snapshot_json(req, snap);
    free(snap);
    return err;
}

static esp_err_t h_post_spectrum_live_iq(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    cJSON *action_item = cJSON_GetObjectItem(body, "action");
    const char *action = (cJSON_IsString(action_item) && action_item->valuestring)
                             ? action_item->valuestring
                             : "poll";
    if (strcasecmp(action, "stop") == 0) {
        cJSON_Delete(body);
        tuner_spectrum_stop_live_iq();
        err = set_short_response_headers(req);
        if (err == ESP_OK) {
            err = httpd_resp_set_type(req, "application/json");
        }
        if (err == ESP_OK) {
            const char *resp = "{\"ok\":true,\"stopped\":true}";
            err = httpd_resp_send(req, resp, HTTPD_RESP_USE_STRLEN);
        }
        return err;
    }

    if (strcasecmp(action, "start") != 0 && strcasecmp(action, "poll") != 0) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_action");
    }

    bool reset = (strcasecmp(action, "start") == 0);
    cJSON *reset_item = cJSON_GetObjectItem(body, "reset");
    if (cJSON_IsBool(reset_item)) {
        reset = cJSON_IsTrue(reset_item);
    }
    int zoom = 0;
    cJSON *zoom_item = cJSON_GetObjectItem(body, "zoom");
    if (cJSON_IsNumber(zoom_item)) {
        zoom = zoom_item->valueint;
        if (zoom < 0) zoom = 0;
        if (zoom > 3) zoom = 3;
    }
    int theme = 1;
    cJSON *theme_item = cJSON_GetObjectItem(body, "theme");
    if (cJSON_IsNumber(theme_item)) {
        theme = theme_item->valueint;
        if (theme < 0) theme = 0;
        if (theme > 2) theme = 2;
    }
    cJSON_Delete(body);

    tuner_live_iq_snapshot_t *snap = (tuner_live_iq_snapshot_t *)heap_caps_calloc(
        1, sizeof(tuner_live_iq_snapshot_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!snap) {
        snap = (tuner_live_iq_snapshot_t *)calloc(1, sizeof(tuner_live_iq_snapshot_t));
    }
    if (!snap) {
        return send_json_error(req, "500 Internal Server Error", "out_of_memory");
    }

    esp_err_t cap_err = tuner_spectrum_capture_live_iq(reset, zoom, theme, snap);
    if (cap_err == ESP_ERR_NOT_FOUND) {
        bool exp_flag = snap->experimental;
        int err_code = (int)snap->error_code;
        free(snap);
        char msg[112];
        int n = snprintf(msg, sizeof(msg),
                         "{\"ok\":false,\"pending\":true,\"experimental\":%s,\"error_code\":%d}",
                         exp_flag ? "true" : "false", err_code);
        err = set_short_response_headers(req);
        if (err == ESP_OK) err = httpd_resp_set_type(req, "application/json");
        if (err == ESP_OK) err = httpd_resp_send(req, msg, n);
        return err;
    }
    if (cap_err != ESP_OK) {
        int err_code = (int)snap->error_code;
        free(snap);
        if (cap_err == ESP_ERR_INVALID_STATE) {
            return send_json_error(req, "409 Conflict", "live_iq_requires_non_wfm");
        }
        if (cap_err == ESP_ERR_NOT_SUPPORTED) {
            return send_json_error(req, "501 Not Implemented", "live_iq_unsupported");
        }
        if (cap_err == ESP_ERR_TIMEOUT) {
            return send_json_error(req, "503 Service Unavailable", "live_iq_timeout");
        }
        if (cap_err == ESP_ERR_INVALID_RESPONSE) {
            char msg[96];
            int n = snprintf(msg, sizeof(msg),
                             "{\"ok\":false,\"error\":\"live_iq_selfcheck_failed\",\"error_code\":%d}",
                             err_code);
            err = set_short_response_headers(req);
            if (err == ESP_OK) err = httpd_resp_set_status(req, "503 Service Unavailable");
            if (err == ESP_OK) err = httpd_resp_set_type(req, "application/json");
            if (err == ESP_OK) err = httpd_resp_send(req, msg, n);
            return err;
        }
        return send_json_error(req, "500 Internal Server Error", esp_err_to_name(cap_err));
    }

    err = send_live_iq_snapshot_json(req, snap);
    free(snap);
    return err;
}

static esp_err_t h_get_spectrum_sweep(httpd_req_t *req)
{
    tuner_sweep_snapshot_t *snap = (tuner_sweep_snapshot_t *)heap_caps_malloc(
        sizeof(tuner_sweep_snapshot_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!snap) {
        snap = (tuner_sweep_snapshot_t *)malloc(sizeof(tuner_sweep_snapshot_t));
    }
    if (!snap) {
        return send_json_error(req, "500 Internal Server Error", "out_of_memory");
    }
    tuner_spectrum_get_sweep(snap);

    const size_t buf_cap = 4608U;
    char *buf = (char *)heap_caps_malloc(buf_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        buf = (char *)malloc(buf_cap);
    }
    if (!buf) {
        free(snap);
        return send_json_error(req, "500 Internal Server Error", "out_of_memory");
    }

    int pos = snprintf(
        buf, buf_cap,
        "{\"ok\":true,\"running\":%s,\"completed\":%s,\"generation\":%" PRIu32 ","
        "\"band\":\"%s\",\"start_khz\":%" PRIu32 ",\"end_khz\":%" PRIu32 ","
        "\"step_khz\":%" PRIu32 ",\"total\":%u,\"scanned\":%u,\"levels\":[",
        snap->running ? "true" : "false",
        snap->completed ? "true" : "false",
        snap->generation,
        tef_band_name(snap->band),
        snap->start_khz,
        snap->end_khz,
        snap->step_khz,
        (unsigned)snap->total_points,
        (unsigned)snap->scanned_points);

    uint16_t count = snap->total_points;
    if (count > TUNER_SWEEP_MAX_POINTS) {
        count = TUNER_SWEEP_MAX_POINTS;
    }
    for (uint16_t i = 0; i < count && pos > 0 && (size_t)pos + 10U < buf_cap; i++) {
        if (snap->levels_db10[i] == TUNER_SWEEP_LEVEL_NONE) {
            pos += snprintf(buf + pos, buf_cap - (size_t)pos, "%snull", i ? "," : "");
        } else {
            pos += snprintf(buf + pos, buf_cap - (size_t)pos, "%s%d",
                            i ? "," : "", (int)snap->levels_db10[i]);
        }
    }
    if (pos > 0 && (size_t)pos + 3U < buf_cap) {
        buf[pos++] = ']';
        buf[pos++] = '}';
        buf[pos] = '\0';
    } else {
        free(buf);
        free(snap);
        return send_json_error(req, "500 Internal Server Error", "sweep_buffer_overflow");
    }

    free(snap);
    esp_err_t err = set_short_response_headers(req);
    if (err == ESP_OK) {
        err = httpd_resp_set_type(req, "application/json");
    }
    if (err == ESP_OK) {
        err = httpd_resp_send(req, buf, pos);
    }
    free(buf);
    return err;
}

static esp_err_t h_post_spectrum_sweep(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    cJSON *action_item = cJSON_GetObjectItem(body, "action");
    const char *action = (cJSON_IsString(action_item) && action_item->valuestring)
                             ? action_item->valuestring
                             : "start";

    if (strcasecmp(action, "stop") == 0) {
        cJSON_Delete(body);
        tuner_spectrum_sweep_stop();
        cJSON *root = cJSON_CreateObject();
        cJSON_AddBoolToObject(root, "ok", true);
        cJSON_AddBoolToObject(root, "running", false);
        err = send_json_response(req, root);
        cJSON_Delete(root);
        return err;
    }

    if (strcasecmp(action, "start") != 0) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_action");
    }

    if (app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE) != ESP_OK) {
        cJSON_Delete(body);
        return send_json_error(req, "409 Conflict", "tuner_busy");
    }

    tuner_state_t cur_state = tuner_controller_get_state();
    tef_band_t band = cur_state.active_band;
    cJSON *band_item = cJSON_GetObjectItem(body, "band");
    if (cJSON_IsString(band_item) && band_item->valuestring) {
        if (!parse_spectrum_band(band_item->valuestring, &band)) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "unsupported_sweep_band");
        }
    }

    uint32_t start_khz = 0;
    uint32_t end_khz = 0;
    uint32_t step_khz = 0;
    cJSON *start_item = cJSON_GetObjectItem(body, "start_khz");
    cJSON *end_item = cJSON_GetObjectItem(body, "end_khz");
    cJSON *step_item = cJSON_GetObjectItem(body, "step_khz");
    if (cJSON_IsNumber(start_item) && start_item->valuedouble > 0) {
        start_khz = (uint32_t)llround(start_item->valuedouble);
    }
    if (cJSON_IsNumber(end_item) && end_item->valuedouble > 0) {
        end_khz = (uint32_t)llround(end_item->valuedouble);
    }
    if (cJSON_IsNumber(step_item) && step_item->valuedouble > 0) {
        step_khz = (uint32_t)llround(step_item->valuedouble);
    }
    cJSON_Delete(body);

    err = tuner_spectrum_sweep_start(band, start_khz, end_khz, step_khz);
    if (err != ESP_OK) {
        if (err == ESP_ERR_INVALID_STATE) {
            return send_json_error(req, "409 Conflict", "sweep_blocked_by_state");
        }
        if (err == ESP_ERR_INVALID_ARG || err == ESP_ERR_NOT_SUPPORTED) {
            return send_json_error(req, "400 Bad Request", "invalid_sweep_range");
        }
        return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddBoolToObject(root, "running", true);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

// --- Read-only HTTP/1.1 chunked WAV companion audio stream (GET /audio) ---
//
// Security boundary:
// - Intended for trusted LAN / VPN companion audio (e.g. TEFDeck NetAudioReceiver).
// - Strictly read-only PCM stream (no tuner/NVS mutations).
// - If a client supplies an Authorization Bearer header or ?token= query param,
//   it is validated against auth_manager; otherwise LAN read-only access is
//   allowed with a hard 2-client cap and 1 s SO_SNDTIMEO to prevent slot DoS.
//
// Thread-safety model (ESP-IDF v5.3.1 esp_http_server):
// - Mirrors main/web_audio_stream.c: ALL socket writes, LRU updates, and
//   httpd_sess_trigger_close() calls are serialized onto the httpd task via
//   httpd_queue_work() and guarded by a per-session context + generation ID so
//   a closed/reused FD can never receive stale audio bytes or be closed twice.

#if BOARD_HAS_I2S_AUDIO
#define HTTP_AUDIO_MAX_CLIENTS      2U
#define HTTP_AUDIO_CHUNK_FRAMES     480U
#define HTTP_AUDIO_CHUNK_BYTES      (HTTP_AUDIO_CHUNK_FRAMES * AUDIO_FANOUT_FRAME_BYTES)
#define HTTP_AUDIO_WIRE_BUF_BYTES   (16U + HTTP_AUDIO_CHUNK_BYTES + 4U)
#define HTTP_AUDIO_TASK_STACK       4096
#define HTTP_AUDIO_TASK_PRIO        2
#define HTTP_AUDIO_SEND_TIMEOUT_S   1
#define HTTP_AUDIO_SEND_WAIT_MS     3000
#define HTTP_AUDIO_UNUSED_CONSUMER  (-1)

typedef struct http_audio_slot http_audio_slot_t;

typedef struct {
    http_audio_slot_t *slot;
    uint32_t session_id;
} http_audio_session_ctx_t;

typedef enum {
    HTTP_AUDIO_WORK_SEND = 0,
    HTTP_AUDIO_WORK_FINISH = 1,
} http_audio_work_kind_t;

struct http_audio_slot {
    bool used;
    int consumer_id;
    int fd;
    httpd_handle_t hd;
    TaskHandle_t task;
    SemaphoreHandle_t work_done;
    http_audio_session_ctx_t *session_ctx;
    uint32_t session_id;
    uint8_t *pcm_buf;
    char *wire_buf;
    size_t work_len;
    http_audio_work_kind_t work_kind;
    esp_err_t work_err;
    bool send_failed;
    bool work_inflight;
    bool cleanup_deferred;
    volatile bool start_gate;
    volatile bool stop_requested;
};

static StaticSemaphore_t s_http_audio_mutex_buf;
static SemaphoreHandle_t s_http_audio_mutex;
static http_audio_slot_t s_http_audio_slots[HTTP_AUDIO_MAX_CLIENTS];
static uint32_t s_http_audio_next_session_id;
static volatile bool s_http_audio_stopping;

static void *http_audio_alloc_buf(size_t size)
{
    void *ptr = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (ptr == NULL) {
        ptr = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    return ptr;
}

static void http_audio_stream_init(void)
{
    if (s_http_audio_mutex == NULL) {
        s_http_audio_mutex = xSemaphoreCreateMutexStatic(&s_http_audio_mutex_buf);
    }
    xSemaphoreTake(s_http_audio_mutex, portMAX_DELAY);
    for (size_t i = 0; i < HTTP_AUDIO_MAX_CLIENTS; i++) {
        if (!s_http_audio_slots[i].used) {
            memset(&s_http_audio_slots[i], 0, sizeof(s_http_audio_slots[i]));
            s_http_audio_slots[i].consumer_id = HTTP_AUDIO_UNUSED_CONSUMER;
            s_http_audio_slots[i].fd = -1;
        }
    }
    s_http_audio_stopping = false;
    xSemaphoreGive(s_http_audio_mutex);
}

static void http_audio_on_fd_closed(int sockfd)
{
    if (s_http_audio_mutex == NULL || sockfd < 0) {
        return;
    }
    xSemaphoreTake(s_http_audio_mutex, portMAX_DELAY);
    for (size_t i = 0; i < HTTP_AUDIO_MAX_CLIENTS; i++) {
        if (s_http_audio_slots[i].used && s_http_audio_slots[i].fd == sockfd) {
            s_http_audio_slots[i].fd = -1;
            s_http_audio_slots[i].session_ctx = NULL;
            __atomic_store_n(&s_http_audio_slots[i].stop_requested, true, __ATOMIC_RELEASE);
        }
    }
    xSemaphoreGive(s_http_audio_mutex);
}

static void http_audio_session_free(void *arg)
{
    http_audio_session_ctx_t *ctx = (http_audio_session_ctx_t *)arg;
    if (ctx == NULL) {
        return;
    }
    http_audio_slot_t *slot = ctx->slot;
    if (s_http_audio_mutex != NULL && slot != NULL) {
        xSemaphoreTake(s_http_audio_mutex, portMAX_DELAY);
        if (slot->session_ctx == ctx) {
            slot->session_ctx = NULL;
            slot->fd = -1;
            __atomic_store_n(&slot->stop_requested, true, __ATOMIC_RELEASE);
        }
        xSemaphoreGive(s_http_audio_mutex);
    }
    free(ctx);
}

static void http_audio_slot_cleanup(http_audio_slot_t *slot)
{
    uint8_t *pcm_buf = NULL;
    char *wire_buf = NULL;
    SemaphoreHandle_t work_done = NULL;
    int consumer_id = HTTP_AUDIO_UNUSED_CONSUMER;
    audio_fanout_t *bus = audio_fanout_get_bus();

    xSemaphoreTake(s_http_audio_mutex, portMAX_DELAY);
    consumer_id = slot->consumer_id;
    pcm_buf = slot->pcm_buf;
    wire_buf = slot->wire_buf;
    work_done = slot->work_done;
    memset(slot, 0, sizeof(*slot));
    slot->consumer_id = HTTP_AUDIO_UNUSED_CONSUMER;
    slot->fd = -1;
    xSemaphoreGive(s_http_audio_mutex);

    if (bus != NULL && consumer_id != HTTP_AUDIO_UNUSED_CONSUMER) {
        (void)audio_fanout_unregister(bus, consumer_id);
    }
    if (work_done != NULL) {
        vSemaphoreDelete(work_done);
    }
    if (pcm_buf != NULL) {
        heap_caps_free(pcm_buf);
    }
    if (wire_buf != NULL) {
        heap_caps_free(wire_buf);
    }
}

static void http_audio_stream_stop_all(void)
{
    if (s_http_audio_mutex == NULL) {
        return;
    }
    xSemaphoreTake(s_http_audio_mutex, portMAX_DELAY);
    s_http_audio_stopping = true;
    for (size_t i = 0; i < HTTP_AUDIO_MAX_CLIENTS; i++) {
        if (s_http_audio_slots[i].used) {
            __atomic_store_n(&s_http_audio_slots[i].stop_requested, true, __ATOMIC_RELEASE);
        }
    }
    xSemaphoreGive(s_http_audio_mutex);

    for (int wait = 0; wait < 150; wait++) {
        bool any_active = false;
        xSemaphoreTake(s_http_audio_mutex, portMAX_DELAY);
        for (size_t i = 0; i < HTTP_AUDIO_MAX_CLIENTS; i++) {
            if (s_http_audio_slots[i].used) {
                any_active = true;
                break;
            }
        }
        xSemaphoreGive(s_http_audio_mutex);
        if (!any_active) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static void build_streaming_wav_header(uint8_t hdr[44], uint32_t sample_rate)
{
    const uint16_t channels = 2U;
    const uint16_t bits = 16U;
    const uint16_t block_align = (uint16_t)(channels * (bits / 8U));
    const uint32_t byte_rate = sample_rate * (uint32_t)block_align;

    memcpy(hdr + 0, "RIFF", 4);
    hdr[4] = 0xFFU; hdr[5] = 0xFFU; hdr[6] = 0xFFU; hdr[7] = 0xFFU;
    memcpy(hdr + 8, "WAVEfmt ", 8);
    hdr[16] = 16U; hdr[17] = 0U; hdr[18] = 0U; hdr[19] = 0U;
    hdr[20] = 1U;  hdr[21] = 0U; // PCM
    hdr[22] = (uint8_t)(channels & 0xFFU);
    hdr[23] = (uint8_t)(channels >> 8);
    hdr[24] = (uint8_t)(sample_rate & 0xFFU);
    hdr[25] = (uint8_t)((sample_rate >> 8) & 0xFFU);
    hdr[26] = (uint8_t)((sample_rate >> 16) & 0xFFU);
    hdr[27] = (uint8_t)((sample_rate >> 24) & 0xFFU);
    hdr[28] = (uint8_t)(byte_rate & 0xFFU);
    hdr[29] = (uint8_t)((byte_rate >> 8) & 0xFFU);
    hdr[30] = (uint8_t)((byte_rate >> 16) & 0xFFU);
    hdr[31] = (uint8_t)((byte_rate >> 24) & 0xFFU);
    hdr[32] = (uint8_t)(block_align & 0xFFU);
    hdr[33] = (uint8_t)(block_align >> 8);
    hdr[34] = (uint8_t)(bits & 0xFFU);
    hdr[35] = (uint8_t)(bits >> 8);
    memcpy(hdr + 36, "data", 4);
    hdr[40] = 0xFFU; hdr[41] = 0xFFU; hdr[42] = 0xFFU; hdr[43] = 0xFFU;
}

// Executed ONLY on the httpd task. Loops over short writes and fails fast on error/timeout.
static esp_err_t http_audio_raw_send_on_httpd(httpd_handle_t hd, int fd,
                                              const char *buf, size_t len)
{
    size_t sent = 0U;
    while (sent < len) {
        int n = httpd_socket_send(hd, fd, buf + sent, len - sent, 0);
        if (n <= 0) {
            return ESP_FAIL;
        }
        sent += (size_t)n;
    }
    return ESP_OK;
}

// Executed ONLY on the httpd task via httpd_queue_work(). Serialized with
// httpd_sess_delete() and http_audio_session_free() so FD reuse can never
// corrupt another HTTP connection.
static void http_audio_send_work(void *arg)
{
    http_audio_slot_t *slot = (http_audio_slot_t *)arg;
    SemaphoreHandle_t work_done = NULL;
    http_audio_session_ctx_t *ctx = NULL;
    httpd_handle_t hd = NULL;
    int fd = -1;
    uint32_t session_id = 0U;
    http_audio_work_kind_t kind = HTTP_AUDIO_WORK_SEND;
    const char *wire_buf = NULL;
    size_t work_len = 0U;
    bool send_failed = false;

    xSemaphoreTake(s_http_audio_mutex, portMAX_DELAY);
    work_done = slot->work_done;
    ctx = slot->session_ctx;
    hd = slot->hd;
    fd = slot->fd;
    session_id = slot->session_id;
    kind = slot->work_kind;
    wire_buf = slot->wire_buf;
    work_len = slot->work_len;
    send_failed = slot->send_failed;
    xSemaphoreGive(s_http_audio_mutex);

    bool ctx_matches = (ctx != NULL && ctx->slot == slot &&
                        ctx->session_id == session_id &&
                        hd != NULL && fd >= 0 &&
                        httpd_sess_get_ctx(hd, fd) == (void *)ctx);

    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (ctx_matches) {
        if (kind == HTTP_AUDIO_WORK_SEND &&
            !__atomic_load_n(&slot->stop_requested, __ATOMIC_ACQUIRE) &&
            !s_http_audio_stopping) {
            err = http_audio_raw_send_on_httpd(hd, fd, wire_buf, work_len);
            if (err == ESP_OK) {
                (void)httpd_sess_update_lru_counter(hd, fd);
            } else {
                slot->send_failed = true;
                __atomic_store_n(&slot->stop_requested, true, __ATOMIC_RELEASE);
                (void)httpd_sess_trigger_close(hd, fd);
            }
        } else {
            if (kind == HTTP_AUDIO_WORK_FINISH && !send_failed) {
                (void)http_audio_raw_send_on_httpd(hd, fd, "0\r\n\r\n", 5U);
            }
            (void)httpd_sess_trigger_close(hd, fd);
            err = ESP_OK;
        }
    }

    bool deferred_cleanup = false;
    xSemaphoreTake(s_http_audio_mutex, portMAX_DELAY);
    slot->work_err = err;
    slot->work_inflight = false;
    deferred_cleanup = slot->cleanup_deferred;
    if (deferred_cleanup) {
        slot->cleanup_deferred = false;
    }
    xSemaphoreGive(s_http_audio_mutex);

    if (work_done != NULL) {
        xSemaphoreGive(work_done);
    }
    if (deferred_cleanup) {
        http_audio_slot_cleanup(slot);
    }
}

static esp_err_t http_audio_queue_work_sync(http_audio_slot_t *slot,
                                            http_audio_work_kind_t kind,
                                            size_t len)
{
    xSemaphoreTake(s_http_audio_mutex, portMAX_DELAY);
    slot->work_kind = kind;
    slot->work_len = len;
    slot->work_err = ESP_FAIL;
    slot->work_inflight = true;
    httpd_handle_t hd = slot->hd;
    SemaphoreHandle_t work_done = slot->work_done;
    xSemaphoreGive(s_http_audio_mutex);

    esp_err_t err = httpd_queue_work(hd, http_audio_send_work, slot);
    if (err != ESP_OK) {
        xSemaphoreTake(s_http_audio_mutex, portMAX_DELAY);
        slot->work_inflight = false;
        xSemaphoreGive(s_http_audio_mutex);
        return err;
    }
    if (xSemaphoreTake(work_done, pdMS_TO_TICKS(HTTP_AUDIO_SEND_WAIT_MS)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    return slot->work_err;
}

static void http_audio_stream_task(void *arg)
{
    http_audio_slot_t *slot = (http_audio_slot_t *)arg;
    while (!__atomic_load_n(&slot->start_gate, __ATOMIC_ACQUIRE)) {
        vTaskDelay(pdMS_TO_TICKS(1));
    }

    audio_fanout_t *bus = audio_fanout_get_bus();
    while (!__atomic_load_n(&slot->stop_requested, __ATOMIC_ACQUIRE) &&
           !s_http_audio_stopping &&
           bus != NULL) {
        bool is_raw = false;
        size_t n = audio_fanout_read(bus, slot->consumer_id,
                                     slot->pcm_buf, HTTP_AUDIO_CHUNK_BYTES, &is_raw);
        if (n == 0U) {
            vTaskDelay(pdMS_TO_TICKS(6));
            continue;
        }
        int hlen = snprintf(slot->wire_buf, 16U, "%x\r\n", (unsigned)n);
        if (hlen <= 0 || (size_t)hlen + n + 2U > HTTP_AUDIO_WIRE_BUF_BYTES) {
            break;
        }
        memcpy(slot->wire_buf + (size_t)hlen, slot->pcm_buf, n);
        slot->wire_buf[(size_t)hlen + n] = '\r';
        slot->wire_buf[(size_t)hlen + n + 1U] = '\n';

        esp_err_t err = http_audio_queue_work_sync(slot, HTTP_AUDIO_WORK_SEND,
                                                   (size_t)hlen + n + 2U);
        if (err != ESP_OK) {
            if (err == ESP_ERR_TIMEOUT) {
                __atomic_store_n(&slot->stop_requested, true, __ATOMIC_RELEASE);
            }
            break;
        }
    }

    // If our session context is still live (e.g. server stopping cleanly), ask
    // the httpd task to send the terminating 0-chunk and close our own FD.
    bool still_open = false;
    bool work_inflight = false;
    xSemaphoreTake(s_http_audio_mutex, portMAX_DELAY);
    still_open = (slot->session_ctx != NULL && slot->fd >= 0 && !slot->send_failed);
    work_inflight = slot->work_inflight;
    xSemaphoreGive(s_http_audio_mutex);
    if (still_open && !work_inflight) {
        (void)http_audio_queue_work_sync(slot, HTTP_AUDIO_WORK_FINISH, 0U);
    }

    bool deferred_cleanup = false;
    xSemaphoreTake(s_http_audio_mutex, portMAX_DELAY);
    if (slot->work_inflight) {
        slot->cleanup_deferred = true;
        slot->task = NULL;
        deferred_cleanup = true;
    }
    xSemaphoreGive(s_http_audio_mutex);

    if (!deferred_cleanup) {
        http_audio_slot_cleanup(slot);
    }
    vTaskDelete(NULL);
}

static bool http_audio_check_optional_auth(httpd_req_t *req)
{
    // If explicit credentials are supplied (Authorization header or ?token=),
    // verify them strictly; otherwise allow read-only LAN companion access.
    char hdr[96] = {0};
    if (httpd_req_get_hdr_value_str(req, "Authorization", hdr, sizeof(hdr)) == ESP_OK) {
        return request_has_valid_auth(req);
    }
    char query[128] = {0};
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        char token[96] = {0};
        if (httpd_query_key_value(query, "token", token, sizeof(token)) == ESP_OK) {
            return auth_manager_verify_token(token);
        }
    }
    return true;
}

static esp_err_t h_get_http_audio(httpd_req_t *req)
{
    if (!http_audio_check_optional_auth(req)) {
        return send_json_error(req, "401 Unauthorized", "invalid_token");
    }
    if (s_http_audio_mutex == NULL) {
        http_audio_stream_init();
    }
    audio_fanout_t *bus = audio_fanout_get_bus();
    if (bus == NULL) {
        return send_json_error(req, "503 Service Unavailable", "audio_bus_unavailable");
    }

    uint8_t *pcm_buf = (uint8_t *)http_audio_alloc_buf(HTTP_AUDIO_CHUNK_BYTES);
    char *wire_buf = (char *)http_audio_alloc_buf(HTTP_AUDIO_WIRE_BUF_BYTES);
    SemaphoreHandle_t work_done = xSemaphoreCreateBinary();
    http_audio_session_ctx_t *ctx = (http_audio_session_ctx_t *)calloc(1, sizeof(*ctx));
    if (pcm_buf == NULL || wire_buf == NULL || work_done == NULL || ctx == NULL) {
        if (pcm_buf) heap_caps_free(pcm_buf);
        if (wire_buf) heap_caps_free(wire_buf);
        if (work_done) vSemaphoreDelete(work_done);
        if (ctx) free(ctx);
        return send_json_error(req, "503 Service Unavailable", "audio_stream_oom");
    }

    const int fd = httpd_req_to_sockfd(req);
    const httpd_handle_t hd = req->handle;
    http_audio_slot_t *slot = NULL;
    int consumer_id = HTTP_AUDIO_UNUSED_CONSUMER;

    xSemaphoreTake(s_http_audio_mutex, portMAX_DELAY);
    if (!s_http_audio_stopping && fd >= 0 && hd != NULL) {
        for (size_t i = 0; i < HTTP_AUDIO_MAX_CLIENTS; i++) {
            if (!s_http_audio_slots[i].used) {
                slot = &s_http_audio_slots[i];
                break;
            }
        }
    }
    if (slot != NULL) {
        char cname[AUDIO_FANOUT_NAME_MAX];
        snprintf(cname, sizeof(cname), "http%u-wav",
                 (unsigned)(slot - s_http_audio_slots) + 1U);
        consumer_id = audio_fanout_register(bus, cname);
        if (consumer_id < 0) {
            slot = NULL;
        }
    }
    if (slot == NULL) {
        xSemaphoreGive(s_http_audio_mutex);
        heap_caps_free(pcm_buf);
        heap_caps_free(wire_buf);
        vSemaphoreDelete(work_done);
        free(ctx);
        return send_json_error(req, "503 Service Unavailable", "audio_stream_busy");
    }

    uint32_t session_id = ++s_http_audio_next_session_id;
    if (session_id == 0U) {
        session_id = ++s_http_audio_next_session_id;
    }
    memset(slot, 0, sizeof(*slot));
    slot->used = true;
    slot->consumer_id = consumer_id;
    slot->fd = fd;
    slot->hd = hd;
    slot->work_done = work_done;
    slot->session_ctx = ctx;
    slot->session_id = session_id;
    slot->pcm_buf = pcm_buf;
    slot->wire_buf = wire_buf;
    slot->start_gate = false;
    slot->stop_requested = false;
    ctx->slot = slot;
    ctx->session_id = session_id;
    xSemaphoreGive(s_http_audio_mutex);

    struct timeval send_timeout = {
        .tv_sec = HTTP_AUDIO_SEND_TIMEOUT_S,
        .tv_usec = 0,
    };
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &send_timeout, sizeof(send_timeout));

    // Send HTTP/1.1 chunked headers + initial 44-byte streaming WAV header directly
    // on the httpd task before spawning the feeder task.
    const audio_profile_config_t *prof = audio_profile_get_active();
    uint32_t sample_rate = (prof && prof->sample_rate > 0U) ? prof->sample_rate : 48000U;
    uint8_t wav_hdr[44];
    build_streaming_wav_header(wav_hdr, sample_rate);

    char preamble[320];
    int plen = snprintf(preamble, sizeof(preamble),
                        "HTTP/1.1 200 OK\r\n"
                        "Content-Type: audio/wav\r\n"
                        "Transfer-Encoding: chunked\r\n"
                        "Cache-Control: no-store\r\n"
                        "Connection: close\r\n"
                        "X-Audio-Sample-Rate: %" PRIu32 "\r\n"
                        "X-Audio-Channels: 2\r\n"
                        "X-Audio-Bits: 16\r\n"
                        "\r\n"
                        "2c\r\n",
                        sample_rate);
    if (plen <= 0 || (size_t)plen + sizeof(wav_hdr) + 2U > sizeof(preamble)) {
        free(ctx);
        http_audio_slot_cleanup(slot);
        return send_json_error(req, "500 Internal Server Error", "audio_hdr_format");
    }
    memcpy(preamble + (size_t)plen, wav_hdr, sizeof(wav_hdr));
    preamble[(size_t)plen + sizeof(wav_hdr)] = '\r';
    preamble[(size_t)plen + sizeof(wav_hdr) + 1U] = '\n';

    if (http_audio_raw_send_on_httpd(hd, fd, preamble, (size_t)plen + sizeof(wav_hdr) + 2U) != ESP_OK) {
        free(ctx);
        http_audio_slot_cleanup(slot);
        (void)httpd_sess_trigger_close(hd, fd);
        return ESP_OK;
    }

    // Bind session context to BOTH httpd sock_db and req so httpd_req_cleanup()
    // preserves it and invokes http_audio_session_free() upon disconnect.
    httpd_sess_set_ctx(hd, fd, ctx, http_audio_session_free);
    req->sess_ctx = ctx;
    req->free_ctx = http_audio_session_free;

    TaskHandle_t task = NULL;
    if (xTaskCreatePinnedToCore(http_audio_stream_task, "http_audio",
                                HTTP_AUDIO_TASK_STACK, slot,
                                HTTP_AUDIO_TASK_PRIO, &task, 0) != pdPASS) {
        req->sess_ctx = NULL;
        req->free_ctx = NULL;
        httpd_sess_set_ctx(hd, fd, NULL, NULL);
        http_audio_slot_cleanup(slot);
        (void)httpd_sess_trigger_close(hd, fd);
        return ESP_OK;
    }

    xSemaphoreTake(s_http_audio_mutex, portMAX_DELAY);
    slot->task = task;
    if (s_http_audio_stopping) {
        __atomic_store_n(&slot->stop_requested, true, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&slot->start_gate, true, __ATOMIC_RELEASE);
    xSemaphoreGive(s_http_audio_mutex);

    return ESP_OK;
}
#else
static void http_audio_stream_init(void) {}
static void http_audio_on_fd_closed(int sockfd) { (void)sockfd; }
static void http_audio_stream_stop_all(void) {}

static esp_err_t h_get_http_audio(httpd_req_t *req)
{
    return send_json_error(req, "501 Not Implemented", "i2s_audio_not_supported");
}
#endif // BOARD_HAS_I2S_AUDIO

// --- DX Logbook, EiBi Schedule & Static IPv4 Endpoints ---

static const char k_logbook_page_html[] =
    "<!doctype html><html><head><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>Logbook &middot; TEF6686-ESP32-IDF</title>"
    "<style>body{font-family:system-ui,sans-serif;background:#0e1217;color:#e6edf3;margin:16px}"
    "a,button{color:#e6edf3;background:#1f6feb;border:0;border-radius:6px;padding:7px 12px;"
    "text-decoration:none;cursor:pointer;margin-right:8px;font-size:13px}"
    "button.danger{background:#da3633}button.sec{background:#30363d}"
    ".bar{display:flex;flex-wrap:wrap;gap:8px;align-items:center;margin:12px 0}"
    "table{width:100%;border-collapse:collapse;font-size:13px;margin-top:10px}"
    "th,td{border-bottom:1px solid #30363d;padding:6px 8px;text-align:left}"
    "th{color:#8b949e}code{color:#79c0ff}.meta{color:#8b949e;font-size:12px}</style></head><body>"
    "<h2 id=lbTitle>Logbook &middot; TEF6686-ESP32-IDF</h2><div class=meta id=meta>Loading...</div><div class=meta id=err style='color:#f85149'></div>"
    "<div class=bar>"
    "<a href='/'>Tuner</a>"
    "<button onclick='logNow()'>Log Current</button>"
    "<a href='/api/logbook.csv' download='logbook.csv'>Download CSV</a>"
    "<button class=sec id=udpBtn onclick='toggleUdp()'>UDP: ?</button>"
    "<button class=danger onclick='clearLog()'>Clear Logbook</button>"
    "</div>"
    "<table><thead><tr><th>UTC</th><th>Band</th><th>kHz</th><th>dBf</th>"
    "<th>PI</th><th>PS</th><th>Info / RT / EiBi</th></tr></thead>"
    "<tbody id=rows></tbody></table>"
    "<script>"
    "(function(){var l='';try{l=localStorage.getItem('lang')||'';}catch(e){}"
    "if(!l&&navigator.language&&navigator.language.indexOf('zh')===0)l='zh';"
    "var t=l==='zh'?'\\u65e5\\u5fd7 \\u00b7 TEF6686-ESP32-IDF':'Logbook \\u00b7 TEF6686-ESP32-IDF';"
    "document.title=t;var h=document.getElementById('lbTitle');if(h)h.textContent=t;})();"
    "let udpOn=false;"
    "function tok(){try{return localStorage.getItem('adminToken')||sessionStorage.getItem('adminToken')||localStorage.getItem('tef_auth_token')||'';}catch(e){return '';}}"
    "function hdrs(){const h={'Content-Type':'application/json'};if(tok())h['Authorization']='Bearer '+tok();return h;}"
    "function setErr(m){document.getElementById('err').textContent=m||'';}"
    "function esc(s){return (s||'').replace(/[&<>]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;'}[c]));}"
    "async function postJson(u,b){setErr('');const r=await fetch(u,{method:'POST',headers:hdrs(),body:JSON.stringify(b)});"
    "if(!r.ok){let d={};try{d=await r.json();}catch(e){}setErr('Error ('+r.status+'): '+(d.error||r.statusText));return false;}return true;}"
    "async function load(){"
    "const r=await fetch('/api/logbook');const d=await r.json();"
    "udpOn=!!d.udp_enabled;"
    "document.getElementById('udpBtn').textContent='UDP Broadcast: '+(udpOn?'ON':'OFF');"
    "document.getElementById('meta').textContent='Storage: '+(d.mounted?'LittleFS':'Unavailable')+"
    "' | Records: '+d.record_count+'/'+d.max_records+' | Size: '+d.file_bytes+'/'+d.max_bytes+' B';"
    "const tb=document.getElementById('rows');tb.innerHTML='';"
    "(d.entries||[]).forEach(e=>{"
    "const tr=document.createElement('tr');"
    "tr.innerHTML='<td>'+esc(e.utc)+'</td><td>'+esc(e.band)+'</td><td>'+e.freq_khz+'</td>'"
    "+'<td>'+e.dbf+'</td><td><code>'+esc(e.pi)+'</code></td><td>'+esc(e.ps)+'</td><td>'+esc(e.info)+'</td>';"
    "tb.appendChild(tr);});}"
    "async function logNow(){if(await postJson('/api/logbook/add',{}))load();}"
    "async function toggleUdp(){if(await postJson('/api/logbook/udp',{enabled:!udpOn}))load();}"
    "async function clearLog(){if(!confirm('Clear all DX Logbook entries?'))return;"
    "if(await postJson('/api/logbook/clear',{confirm:true}))load();}"
    "load();</script></body></html>";

static esp_err_t h_logbook_page(httpd_req_t *req)
{
    esp_err_t err = set_short_response_headers(req);
    if (err != ESP_OK) {
        return err;
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, k_logbook_page_html, HTTPD_RESP_USE_STRLEN);
}

static cJSON *preset_entry_to_json(uint8_t slot_idx, const preset_entry_t *entry)
{
    cJSON *item = cJSON_CreateObject();
    if (item == NULL || entry == NULL) {
        cJSON_Delete(item);
        return NULL;
    }
    cJSON_AddNumberToObject(item, "slot", slot_idx);
    cJSON_AddStringToObject(item, "band", tef_band_name((tef_band_t)entry->band));
    cJSON_AddNumberToObject(item, "freq_khz", entry->freq_khz);
    cJSON_AddStringToObject(item, "demod",
                            entry->demod <= PRESETS_STORE_DEMOD_MAX
                                ? tuner_demod_name((tef_demod_t)entry->demod)
                                : "");
    cJSON_AddStringToObject(item, "label", entry->label);
    cJSON_AddStringToObject(item, "pi", entry->pi);
    return item;
}

static esp_err_t h_get_presets(httpd_req_t *req)
{
    preset_bank_t *bank = (preset_bank_t *)calloc(1U, sizeof(preset_bank_t));
    if (bank == NULL) {
        return send_json_error(req, "500 Internal Server Error", "out_of_memory");
    }
    presets_store_get_all(bank);

    cJSON *root = cJSON_CreateObject();
    cJSON *arr = cJSON_CreateArray();
    if (root == NULL || arr == NULL) {
        cJSON_Delete(root);
        cJSON_Delete(arr);
        free(bank);
        return send_json_error(req, "500 Internal Server Error", "out_of_memory");
    }

    uint8_t count = 0U;
    for (uint8_t i = 0U; i < PRESETS_STORE_SLOTS; i++) {
        if (!presets_store_entry_is_valid(&bank->slots[i])) {
            continue;
        }
        cJSON *item = preset_entry_to_json(i, &bank->slots[i]);
        if (item != NULL) {
            cJSON_AddItemToArray(arr, item);
            count++;
        }
    }
    free(bank);

    cJSON_AddNumberToObject(root, "max", PRESETS_STORE_SLOTS);
    cJSON_AddNumberToObject(root, "count", count);
    cJSON_AddItemToObject(root, "slots", arr);
    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_presets(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    cJSON *body = NULL;
    if (req->content_len > 0) {
        err = read_json_body(req, &body);
        if (err != ESP_OK) {
            return send_json_error(req, "400 Bad Request", "invalid_json");
        }
    }

    tuner_state_t state = tuner_controller_get_state();
    tuner_ext_state_t ext = {0};
    tuner_controller_get_ext_state(&ext);
    tuner_rds_state_t rds = {0};
    tuner_controller_get_rds_state(&rds);

    bool has_slot = false;
    int slot_arg = -1;
    bool has_band = false;
    const char *band_str = NULL;
    bool has_freq = false;
    int freq_arg = 0;
    bool has_demod = false;
    const char *demod_str = NULL;
    bool has_label = false;
    const char *label_str = NULL;
    bool has_pi = false;
    const char *pi_str = NULL;

    if (body != NULL) {
        if (json_read_int(body, "slot", &slot_arg, &has_slot) != ESP_OK ||
            json_read_string(body, "band", &band_str, &has_band) != ESP_OK ||
            json_read_int(body, "freq_khz", &freq_arg, &has_freq) != ESP_OK ||
            json_read_string(body, "demod", &demod_str, &has_demod) != ESP_OK ||
            json_read_string(body, "label", &label_str, &has_label) != ESP_OK ||
            json_read_string(body, "pi", &pi_str, &has_pi) != ESP_OK) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_field");
        }
    }

    bool use_current = (!has_band && !has_freq);
    tef_band_t target_band = state.active_band;
    if (has_band) {
        if (parse_ext_band_name(band_str, &target_band) != ESP_OK) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_band");
        }
    }

    uint32_t target_freq_khz = has_freq ? (freq_arg > 0 ? (uint32_t)freq_arg : 0U)
                                        : state.status.frequency;
    if (target_freq_khz < 5U || target_freq_khz > 327100U) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "invalid_freq");
    }

    uint8_t target_demod = PRESETS_STORE_DEMOD_AUTO;
    if (has_demod && demod_str != NULL && demod_str[0] != '\0') {
        tef_demod_t parsed = TEF_DEMOD_WFM;
        if (!tuner_demod_from_name(demod_str, &parsed)) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_demod");
        }
        target_demod = (uint8_t)parsed;
    } else if (use_current && (uint8_t)ext.settings.demod <= PRESETS_STORE_DEMOD_MAX) {
        target_demod = (uint8_t)ext.settings.demod;
    }

    const char *final_label = NULL;
    if (has_label) {
        final_label = label_str;
    } else if (use_current && rds.has_ps && rds.ps[0] != '\0') {
        final_label = rds.ps;
    } else {
        final_label = tef_band_name(target_band);
    }

    const char *final_pi = "";
    if (has_pi) {
        final_pi = pi_str;
    } else if (use_current &&
               (target_band == TEF_BAND_FM || target_band == TEF_BAND_OIRT) &&
               rds.has_pi) {
        final_pi = rds.pi;
    }

    int target_slot = -1;
    if (has_slot) {
        if (slot_arg < 0 || slot_arg >= (int)PRESETS_STORE_SLOTS) {
            cJSON_Delete(body);
            return send_json_error(req, "400 Bad Request", "invalid_slot");
        }
        target_slot = slot_arg;
    } else {
        preset_bank_t *bank = (preset_bank_t *)calloc(1U, sizeof(preset_bank_t));
        if (bank == NULL) {
            cJSON_Delete(body);
            return send_json_error(req, "500 Internal Server Error", "out_of_memory");
        }
        presets_store_get_all(bank);
        target_slot = presets_store_find(bank, (uint8_t)target_band, target_freq_khz);
        if (target_slot < 0) {
            target_slot = presets_store_find_empty(bank);
        }
        free(bank);
        if (target_slot < 0) {
            cJSON_Delete(body);
            return send_json_error(req, "507 Insufficient Storage", "presets_full");
        }
    }

    err = presets_store_save((uint8_t)target_slot, (uint8_t)target_band, target_demod,
                             target_freq_khz, final_label, final_pi);
    cJSON_Delete(body);
    if (err != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", "preset_save_failed");
    }

    preset_entry_t saved = {0};
    (void)presets_store_get_slot((uint8_t)target_slot, &saved);
    preset_bank_t *bank = (preset_bank_t *)calloc(1U, sizeof(preset_bank_t));
    uint8_t count = 0U;
    if (bank != NULL) {
        presets_store_get_all(bank);
        count = presets_store_count(bank);
        free(bank);
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddNumberToObject(root, "slot", target_slot);
    cJSON_AddNumberToObject(root, "max", PRESETS_STORE_SLOTS);
    cJSON_AddNumberToObject(root, "count", count);
    cJSON *entry_json = preset_entry_to_json((uint8_t)target_slot, &saved);
    if (entry_json != NULL) {
        cJSON_AddItemToObject(root, "entry", entry_json);
    }
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_delete_presets(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }

    char query[64] = {0};
    char val[16] = {0};
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "slot", val, sizeof(val)) != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "missing_slot");
    }

    char *endptr = NULL;
    long slot = strtol(val, &endptr, 10);
    if (endptr == val || *endptr != '\0' || slot < 0 || slot >= (long)PRESETS_STORE_SLOTS) {
        return send_json_error(req, "400 Bad Request", "invalid_slot");
    }

    err = presets_store_clear((uint8_t)slot);
    if (err != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", "preset_delete_failed");
    }

    preset_bank_t *bank = (preset_bank_t *)calloc(1U, sizeof(preset_bank_t));
    uint8_t count = 0U;
    if (bank != NULL) {
        presets_store_get_all(bank);
        count = presets_store_count(bank);
        free(bank);
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddNumberToObject(root, "slot", (int)slot);
    cJSON_AddNumberToObject(root, "max", PRESETS_STORE_SLOTS);
    cJSON_AddNumberToObject(root, "count", count);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_get_logbook(httpd_req_t *req)
{
    dx_log_stats_t stats = {0};
    dx_logbook_global_get_stats(&stats);

    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return send_json_response(req, NULL);
    }
    bool quota_full = (stats.entries >= stats.max_entries || stats.bytes >= stats.max_bytes);
    cJSON_AddBoolToObject(root, "mounted", storage_fs_is_mounted());
    cJSON_AddNumberToObject(root, "record_count", stats.entries);
    cJSON_AddNumberToObject(root, "file_bytes", stats.bytes);
    cJSON_AddNumberToObject(root, "max_records", stats.max_entries);
    cJSON_AddNumberToObject(root, "max_bytes", stats.max_bytes);
    cJSON_AddBoolToObject(root, "quota_full", quota_full);
    cJSON_AddBoolToObject(root, "udp_enabled", app_settings_get_logbook_udp());

    cJSON *arr = cJSON_CreateArray();
    dx_log_entry_t *entries = (dx_log_entry_t *)calloc(32U, sizeof(dx_log_entry_t));
    if (entries != NULL && arr != NULL && storage_fs_is_mounted()) {
        size_t n = dx_logbook_global_read_recent(entries, 32U);
        for (size_t i = 0; i < n; i++) {
            cJSON *item = cJSON_CreateObject();
            if (item == NULL) continue;
            cJSON_AddStringToObject(item, "utc", entries[i].utc);
            cJSON_AddStringToObject(item, "band", entries[i].band);
            cJSON_AddNumberToObject(item, "freq_khz", entries[i].freq_khz);
            cJSON_AddNumberToObject(item, "dbf", entries[i].level_db10 / 10.0);
            cJSON_AddStringToObject(item, "pi", entries[i].pi);
            cJSON_AddStringToObject(item, "ps", entries[i].ps);
            cJSON_AddStringToObject(item, "long_ps", entries[i].long_ps);
            cJSON_AddStringToObject(item, "info", entries[i].info);
            cJSON_AddItemToArray(arr, item);
        }
    }
    free(entries);
    if (arr != NULL) {
        cJSON_AddItemToObject(root, "entries", arr);
    }

    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static bool logbook_csv_send_chunk(const char *data, size_t len, void *ctx)
{
    httpd_req_t *req = (httpd_req_t *)ctx;
    if (req == NULL || data == NULL || len == 0U) {
        return false;
    }
    return httpd_resp_send_chunk(req, data, (ssize_t)len) == ESP_OK;
}

static esp_err_t h_get_logbook_csv(httpd_req_t *req)
{
    set_common_response_headers(req);
    httpd_resp_set_type(req, "text/csv; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"logbook.csv\"");

    if (!storage_fs_is_mounted()) {
        return httpd_resp_send(req, dx_logbook_csv_header(), HTTPD_RESP_USE_STRLEN);
    }
    // Hold dx_logbook mutex during the entire CSV stream to serialize against add/clear.
    if (!dx_logbook_global_export_csv(logbook_csv_send_chunk, req)) {
        return ESP_FAIL;
    }
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t h_post_logbook_add(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }
    dx_log_result_t res = DX_LOG_ERR_IO;
    err = logbook_service_log_current(NULL, &res);
    if (err == ESP_ERR_NOT_SUPPORTED) {
        return send_json_error(req, "503 Service Unavailable", "storage_unavailable");
    }
    if (err == ESP_ERR_NO_MEM) {
        return send_json_error(req, "507 Insufficient Storage", "logbook_quota_full");
    }
    if (err != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", "logbook_write_failed");
    }

    dx_log_stats_t stats = {0};
    dx_logbook_global_get_stats(&stats);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddBoolToObject(root, "duplicate", res == DX_LOG_DUPLICATE);
    cJSON_AddNumberToObject(root, "record_count", stats.entries);
    cJSON_AddNumberToObject(root, "file_bytes", stats.bytes);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_logbook_clear(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }
    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }
    bool confirmed = false;
    (void)json_get_bool(body, "confirm", &confirmed);
    cJSON_Delete(body);
    if (!confirmed) {
        return send_json_error(req, "400 Bad Request", "confirm_required");
    }
    err = logbook_service_clear();
    if (err == ESP_ERR_NOT_SUPPORTED) {
        return send_json_error(req, "503 Service Unavailable", "storage_unavailable");
    }
    if (err != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", "logbook_clear_failed");
    }
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_logbook_udp(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }
    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }
    bool enabled = false;
    if (!json_get_bool(body, "enabled", &enabled)) {
        cJSON_Delete(body);
        return send_json_error(req, "400 Bad Request", "missing_enabled");
    }
    cJSON_Delete(body);

    err = app_settings_set_logbook_udp(enabled);
    if (err != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
    }
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddBoolToObject(root, "udp_enabled", app_settings_get_logbook_udp());
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_get_eibi_status(httpd_req_t *req)
{
    eibi_sync_info_t info = {0};
    eibi_sync_get_info(&info);

    const char *state_str = "idle";
    if (info.state == EIBI_SYNC_DOWNLOADING) state_str = "downloading";
    else if (info.state == EIBI_SYNC_OK) state_str = "ok";
    else if (info.state == EIBI_SYNC_ERROR) state_str = "error";

    size_t total_b = 0, used_b = 0;
    bool mounted = (storage_fs_get_info(&total_b, &used_b) == ESP_OK);

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "mounted", mounted);
    cJSON_AddNumberToObject(root, "storage_total_bytes", (double)total_b);
    cJSON_AddNumberToObject(root, "storage_used_bytes", (double)used_b);
    cJSON_AddBoolToObject(root, "available", info.available);
    cJSON_AddStringToObject(root, "state", state_str);
    cJSON_AddNumberToObject(root, "progress_pct", info.progress_pct);
    cJSON_AddNumberToObject(root, "record_count", info.record_count);
    cJSON_AddNumberToObject(root, "file_bytes", info.file_bytes);
    cJSON_AddStringToObject(root, "season", info.season);
    cJSON_AddStringToObject(root, "error", info.last_error);
    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_eibi_download(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }
    const char *url_opt = NULL;
    char url_buf[EIBI_MAX_URL_LEN] = {0};
    cJSON *body = NULL;
    if (req->content_len > 0 && read_json_body(req, &body) == ESP_OK && body != NULL) {
        const char *u = json_get_string(body, "url");
        if (u != NULL && u[0] != '\0') {
            size_t ulen = strlen(u);
            if (ulen >= sizeof(url_buf)) {
                cJSON_Delete(body);
                return send_json_error(req, "400 Bad Request", "url_too_long");
            }
            memcpy(url_buf, u, ulen + 1U);
            url_opt = url_buf;
        }
        cJSON_Delete(body);
    }

    err = eibi_sync_start(url_opt);
    if (err == ESP_ERR_NOT_SUPPORTED) {
        return send_json_error(req, "503 Service Unavailable", "storage_unavailable");
    }
    if (err == ESP_ERR_INVALID_STATE) {
        return send_json_error(req, "409 Conflict", "wifi_required_or_busy");
    }
    if (err == ESP_ERR_INVALID_ARG) {
        return send_json_error(req, "400 Bad Request", "invalid_http_url");
    }
    if (err != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    cJSON_AddStringToObject(root, "state", "downloading");
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_get_wifi_static_ip(httpd_req_t *req)
{
    wifi_static_ip_cfg_t cfg = {0};
    wifi_manager_get_static_ip(&cfg);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "enabled", cfg.enabled);
    cJSON_AddStringToObject(root, "ip", cfg.ip);
    cJSON_AddStringToObject(root, "netmask", cfg.netmask);
    cJSON_AddStringToObject(root, "gateway", cfg.gateway);
    cJSON_AddStringToObject(root, "dns", cfg.dns);
    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_post_wifi_static_ip(httpd_req_t *req)
{
    esp_err_t err = require_auth(req);
    if (err != ESP_OK) {
        return err;
    }
    cJSON *body = NULL;
    err = read_json_body(req, &body);
    if (err != ESP_OK) {
        return send_json_error(req, "400 Bad Request", "invalid_json");
    }

    wifi_static_ip_cfg_t cfg = {0};
    wifi_manager_get_static_ip(&cfg);
    bool en = cfg.enabled;
    if (json_get_bool(body, "enabled", &en)) {
        cfg.enabled = en;
    }
    const char *s = json_get_string(body, "ip");
    if (s != NULL) { strncpy(cfg.ip, s, sizeof(cfg.ip) - 1U); cfg.ip[sizeof(cfg.ip) - 1U] = '\0'; }
    s = json_get_string(body, "netmask");
    if (s != NULL) { strncpy(cfg.netmask, s, sizeof(cfg.netmask) - 1U); cfg.netmask[sizeof(cfg.netmask) - 1U] = '\0'; }
    s = json_get_string(body, "gateway");
    if (s != NULL) { strncpy(cfg.gateway, s, sizeof(cfg.gateway) - 1U); cfg.gateway[sizeof(cfg.gateway) - 1U] = '\0'; }
    s = json_get_string(body, "dns");
    if (s != NULL) { strncpy(cfg.dns, s, sizeof(cfg.dns) - 1U); cfg.dns[sizeof(cfg.dns) - 1U] = '\0'; }
    cJSON_Delete(body);

    err = wifi_manager_set_static_ip(&cfg);
    if (err == ESP_ERR_INVALID_ARG) {
        return send_json_error(req, "400 Bad Request", "invalid_static_ip");
    }
    if (err != ESP_OK) {
        return send_json_error(req, "500 Internal Server Error", esp_err_to_name(err));
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", true);
    add_wifi_state(root);
    err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

// --- Registration ---

typedef struct {
    const char  *uri;
    httpd_method_t method;
    esp_err_t   (*handler)(httpd_req_t *req);
    bool        is_websocket;
} uri_entry_t;

static const uri_entry_t s_uris[] = {
    { "/",              HTTP_GET,  h_index        , false },
    { "/common.css*",   HTTP_GET,  h_common_css   , false },
    { "/common.js*",    HTTP_GET,  h_common_js    , false },
    { "/settings",      HTTP_GET,  h_settings_page , false },
    { "/system",        HTTP_GET,  h_system_page   , false },
    { "/logbook",       HTTP_GET,  h_logbook_page  , false },
    { "/audio",         HTTP_GET,  h_get_http_audio, false },
    { "/api/wifi",      HTTP_GET,  h_get_wifi      , false },
    { "/api/wifi",      HTTP_POST, h_post_wifi     , false },
    { "/api/wifi/static-ip", HTTP_GET, h_get_wifi_static_ip, false },
    { "/api/wifi/static-ip", HTTP_POST, h_post_wifi_static_ip, false },
    { "/api/presets",       HTTP_GET,  h_get_presets       , false },
    { "/api/presets",       HTTP_POST, h_post_presets      , false },
    { "/api/presets",       HTTP_DELETE, h_delete_presets  , false },
    { "/api/logbook",       HTTP_GET,  h_get_logbook       , false },
    { "/api/logbook.csv",   HTTP_GET,  h_get_logbook_csv   , false },
    { "/api/logbook/add",   HTTP_POST, h_post_logbook_add  , false },
    { "/api/logbook/clear", HTTP_POST, h_post_logbook_clear, false },
    { "/api/logbook/udp",   HTTP_POST, h_post_logbook_udp  , false },
    { "/api/eibi/status",   HTTP_GET,  h_get_eibi_status   , false },
    { "/api/eibi/download", HTTP_POST, h_post_eibi_download, false },
    { "/api/system",    HTTP_GET,  h_get_system    , false },
    { "/api/state",     HTTP_GET,  h_get_state     , false },
    { "/api/tuner-ext", HTTP_GET,  h_get_tuner_ext , false },
    { "/api/tuner-ext", HTTP_POST, h_post_tuner_ext , false },
    { "/api/tuner-settings",  HTTP_GET,  h_get_tuner_settings  , false },
    { "/api/tuner-settings",  HTTP_POST, h_post_tuner_settings , false },
    { "/api/device-settings", HTTP_GET,  h_get_device_settings  , false },
    { "/api/device-settings", HTTP_POST, h_post_device_settings , false },
    { "/api/auth/status", HTTP_GET, h_get_auth_status , false },
    { "/api/auth/login", HTTP_POST, h_post_auth_login , false },
    { "/api/auth/password", HTTP_POST, h_post_auth_password , false },
    { "/api/audio-profile", HTTP_POST, h_post_audio_profile , false },
    { "/api/tef-config", HTTP_POST, h_post_tef_config , false },
    { "/api/audio-enhancer", HTTP_POST, h_post_audio_enhancer , false },
    { "/api/ble",       HTTP_POST, h_post_ble       , false },
    { "/api/tcp",       HTTP_POST, h_post_tcp       , false },
    { "/api/net-audio", HTTP_POST, h_post_net_audio , false },
    { "/api/net-audio/diagnostics", HTTP_GET, h_get_net_audio_diag , false },
    { "/api/rtsp",      HTTP_POST, h_post_rtsp      , false },
    { "/ws/audio",      HTTP_GET,  web_audio_stream_handler, true },
    { "/api/nvs-health",  HTTP_GET, h_get_nvs_health  , false },
    { "/api/audio-fanout", HTTP_GET, h_get_audio_fanout , false },
    { "/api/spectrum/mpx", HTTP_GET, h_get_spectrum_mpx , false },
    { "/api/spectrum/live-iq", HTTP_GET, h_get_spectrum_live_iq , false },
    { "/api/spectrum/live-iq", HTTP_POST, h_post_spectrum_live_iq , false },
    { "/api/spectrum/sweep", HTTP_GET, h_get_spectrum_sweep , false },
    { "/api/spectrum/sweep", HTTP_POST, h_post_spectrum_sweep , false },
    { "/api/ota",       HTTP_POST, h_post_ota      , false },
    { "/api/reboot",    HTTP_POST, h_post_reboot   , false },
    { "/api/version",   HTTP_GET,  h_get_version   , false },
    { "/favicon.ico",   HTTP_GET,  h_favicon       , false },
};

#define NUM_URIS (sizeof(s_uris) / sizeof(s_uris[0]))

esp_err_t web_server_start(void)
{
    if (s_server) {
        return ESP_OK;
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size        = 8192;
    config.core_id           = 0;
    config.max_open_sockets = 7;
    config.max_uri_handlers  = NUM_URIS;
    config.max_resp_headers  = 8;
    config.recv_wait_timeout = 5;
    config.send_wait_timeout = 10;
    config.lru_purge_enable  = true;
    config.uri_match_fn      = httpd_uri_match_wildcard;
    config.close_fn          = http_session_close_cb;

    ESP_LOGI(TAG,
             "http server config: req_hdr_max=%d, uri_max=%d, handlers=%u, sockets=%u, lru=%d, stack=%u",
             HTTPD_MAX_REQ_HDR_LEN,
             HTTPD_MAX_URI_LEN,
             (unsigned)config.max_uri_handlers,
             (unsigned)config.max_open_sockets,
             config.lru_purge_enable ? 1 : 0,
             (unsigned)config.stack_size);

    http_audio_stream_init();
    esp_err_t audio_init_err = web_audio_stream_init();
    if (audio_init_err != ESP_OK) {
        ESP_LOGE(TAG, "web audio stream init failed: %s", esp_err_to_name(audio_init_err));
    }

    esp_err_t err = httpd_start(&s_server, &config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed: %s", esp_err_to_name(err));
        return err;
    }

    for (size_t i = 0; i < NUM_URIS; i++) {
        httpd_uri_t uri = {
            .uri      = s_uris[i].uri,
            .method   = s_uris[i].method,
            .handler  = s_uris[i].handler,
            .user_ctx = NULL,
#if CONFIG_HTTPD_WS_SUPPORT
            .is_websocket = s_uris[i].is_websocket,
            .handle_ws_control_frames = s_uris[i].is_websocket,
            .supported_subprotocol = NULL,
#endif
        };
        err = httpd_register_uri_handler(s_server, &uri);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "register %s failed: %s", s_uris[i].uri, esp_err_to_name(err));
            httpd_stop(s_server);
            s_server = NULL;
            return err;
        }
    }

    (void)httpd_register_err_handler(s_server, HTTPD_404_NOT_FOUND, h_err_not_found);
    (void)httpd_register_err_handler(s_server, HTTPD_405_METHOD_NOT_ALLOWED, h_err_method_not_allowed);

    ESP_LOGI(TAG, "web server started");
    return ESP_OK;
}

void web_server_stop(void)
{
    if (!s_server) return;

    tuner_spectrum_sweep_stop();
    tuner_spectrum_stop_live_iq();

    // Stop audio sender tasks before stopping httpd so they never touch a
    // torn-down httpd handle or socket table.
    http_audio_stream_stop_all();
    web_audio_stream_stop_all();
    httpd_stop(s_server);
    s_server = NULL;
    ESP_LOGI(TAG, "web server stopped");
}
