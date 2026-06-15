#include "web_server.h"
#include "app_settings.h"
#include "tuner_controller.h"
#include "wifi_manager.h"
#include "version.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_psram.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "cJSON.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static const char *TAG = "web_server";

// Embedded HTML
extern const char html_index_start[] asm("_binary_index_html_start");
extern const char html_index_end[]   asm("_binary_index_html_end");
extern const char html_system_start[] asm("_binary_system_html_start");
extern const char html_system_end[]   asm("_binary_system_html_end");

static httpd_handle_t s_server;

static esp_err_t set_cors_headers(httpd_req_t *req);
static void sse_broadcast(const char *event, const char *json);

static void close_http_session_after_response(httpd_req_t *req)
{
    if (req == NULL || req->handle == NULL) {
        return;
    }

    int sockfd = httpd_req_to_sockfd(req);
    if (sockfd >= 0) {
        (void)httpd_sess_trigger_close(req->handle, sockfd);
    }
}

static const char *wifi_mode_name(wifi_mgr_mode_t mode)
{
    switch (mode) {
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

// --- SSE ---

#define MAX_SSE_CLIENTS 4
#define SSE_REQ_QUEUE_LEN   MAX_SSE_CLIENTS
#define SSE_REQ_ITEM_SIZE   sizeof(httpd_req_t *)
#define SSE_MSG_QUEUE_LEN   16
#define SSE_MSG_ITEM_SIZE   sizeof(char *)
#define SSE_WORKER_STACK 4096
#define SSE_WORKER_PRIO  5
#define SSE_KEEPALIVE_MS 1000

typedef struct {
    httpd_req_t *req;
    int fd;
    bool active;
} sse_client_t;

static sse_client_t s_sse_clients[MAX_SSE_CLIENTS];
static SemaphoreHandle_t s_sse_mutex;
static QueueHandle_t s_sse_req_queue;
static QueueHandle_t s_sse_msg_queue;
static TaskHandle_t s_sse_worker_task;

static void sse_remove_client(int idx)
{
    if (idx < 0 || idx >= MAX_SSE_CLIENTS) return;
    sse_client_t *c = &s_sse_clients[idx];
    c->req = NULL;
    c->fd = -1;
    c->active = false;
}

static int sse_find_slot(void)
{
    for (int i = 0; i < MAX_SSE_CLIENTS; i++) {
        if (!s_sse_clients[i].active) return i;
    }
    return -1;
}

static void sse_complete_client_locked(int idx)
{
    if (idx < 0 || idx >= MAX_SSE_CLIENTS) {
        return;
    }
    sse_client_t *c = &s_sse_clients[idx];
    if (c->req) {
        httpd_req_async_handler_complete(c->req);
    }
    sse_remove_client(idx);
}

static void sse_complete_client(int idx)
{
    if (!s_sse_mutex) {
        sse_complete_client_locked(idx);
        return;
    }

    xSemaphoreTake(s_sse_mutex, portMAX_DELAY);
    sse_complete_client_locked(idx);
    xSemaphoreGive(s_sse_mutex);
}

static void sse_complete_clients_for_fd(int fd)
{
    if (fd < 0) {
        return;
    }

    if (!s_sse_mutex) {
        for (int i = 0; i < MAX_SSE_CLIENTS; i++) {
            if (s_sse_clients[i].active && s_sse_clients[i].fd == fd) {
                sse_complete_client_locked(i);
            }
        }
        return;
    }

    xSemaphoreTake(s_sse_mutex, portMAX_DELAY);
    for (int i = 0; i < MAX_SSE_CLIENTS; i++) {
        if (s_sse_clients[i].active && s_sse_clients[i].fd == fd) {
            sse_complete_client_locked(i);
        }
    }
    xSemaphoreGive(s_sse_mutex);
}

static void sse_send_to_active_clients(const char *msg)
{
    if (!s_server) {
        return;
    }

    if (s_sse_mutex) {
        xSemaphoreTake(s_sse_mutex, portMAX_DELAY);
    }
    for (int i = 0; i < MAX_SSE_CLIENTS; i++) {
        sse_client_t *c = &s_sse_clients[i];
        if (!c->active || !c->req) {
            continue;
        }
        esp_err_t err = httpd_resp_send_chunk(c->req, msg, strlen(msg));
        if (err != ESP_OK) {
            sse_complete_client_locked(i);
        }
    }
    if (s_sse_mutex) {
        xSemaphoreGive(s_sse_mutex);
    }
}

static void sse_broadcast(const char *event, const char *json)
{
    // Format: "event: <name>\ndata: <json>\n\n"
    int len = strlen(event) + strlen(json) + 16;
    char *msg = malloc(len);
    if (!msg) return;
    snprintf(msg, len, "event: %s\ndata: %s\n\n", event, json);
    if (!s_sse_msg_queue || xQueueSend(s_sse_msg_queue, &msg, 0) != pdTRUE) {
        free(msg);
    }
}

static void sse_worker(void *ctx)
{
    (void)ctx;
    for (;;) {
        httpd_req_t *async_req = NULL;
        while (xQueueReceive(s_sse_req_queue, &async_req, 0) == pdTRUE) {
            if (!async_req) {
                continue;
            }

            int fd = httpd_req_to_sockfd(async_req);
            if (fd < 0) {
                httpd_req_async_handler_complete(async_req);
                continue;
            }

            if (s_sse_mutex) {
                xSemaphoreTake(s_sse_mutex, portMAX_DELAY);
            }
            int slot = sse_find_slot();
            if (slot < 0) {
                if (s_sse_mutex) {
                    xSemaphoreGive(s_sse_mutex);
                }
                httpd_resp_send_err(async_req, HTTPD_500_INTERNAL_SERVER_ERROR, "too many SSE clients");
                httpd_req_async_handler_complete(async_req);
                continue;
            }

            s_sse_clients[slot].req = async_req;
            s_sse_clients[slot].fd = fd;
            s_sse_clients[slot].active = true;

            if (set_cors_headers(async_req) != ESP_OK ||
                httpd_resp_set_type(async_req, "text/event-stream") != ESP_OK ||
                httpd_resp_set_hdr(async_req, "Cache-Control", "no-cache") != ESP_OK ||
                httpd_resp_set_hdr(async_req, "Connection", "keep-alive") != ESP_OK ||
                httpd_resp_send_chunk(async_req, ": connected\n\n", strlen(": connected\n\n")) != ESP_OK) {
                sse_complete_client_locked(slot);
            }
            if (s_sse_mutex) {
                xSemaphoreGive(s_sse_mutex);
            }
        }

        char *msg = NULL;
        if (xQueueReceive(s_sse_msg_queue, &msg, pdMS_TO_TICKS(SSE_KEEPALIVE_MS)) == pdTRUE) {
            if (msg) {
                sse_send_to_active_clients(msg);
                free(msg);
            }
        } else {
            sse_send_to_active_clients(": keepalive\n\n");
        }
    }
}

static esp_err_t sse_submit_async(httpd_req_t *req)
{
    if (!s_sse_req_queue) {
        return ESP_ERR_INVALID_STATE;
    }

    httpd_req_t *copy = NULL;
    esp_err_t err = httpd_req_async_handler_begin(req, &copy);
    if (err != ESP_OK) {
        return err;
    }

    if (xQueueSend(s_sse_req_queue, &copy, pdMS_TO_TICKS(100)) != pdTRUE) {
        httpd_req_async_handler_complete(copy);
        return ESP_ERR_HTTPD_HANDLERS_FULL;
    }

    return ESP_OK;
}

// Status callback registered with cmd_handler
static void status_cb(const tuner_state_t *state, bool rds_changed, void *ctx)
{
    (void)ctx;

    // Status event
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "band", tef_band_name(state->active_band));
    cJSON_AddNumberToObject(root, "freq", state->status.frequency);
    cJSON_AddBoolToObject(root, "tuned", state->status.tuned);
    cJSON_AddBoolToObject(root, "stereo", state->status.stereo);
    cJSON_AddBoolToObject(root, "rds", state->status.rds_sync);
    cJSON_AddNumberToObject(root, "level", state->status.level / 10.0);
    cJSON_AddNumberToObject(root, "snr", state->status.snr);
    cJSON_AddBoolToObject(root, "seeking", state->seeking);
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    sse_broadcast("status", json);
    free(json);

    // Quality event
    root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "level", state->quality.level / 10.0);
    cJSON_AddNumberToObject(root, "usn", state->quality.usn);
    cJSON_AddNumberToObject(root, "wam", state->quality.wam);
    cJSON_AddNumberToObject(root, "offset", state->quality.offset);
    cJSON_AddNumberToObject(root, "bw", state->quality.bandwidth);
    cJSON_AddNumberToObject(root, "mod", state->quality.modulation);
    cJSON_AddNumberToObject(root, "snr", state->quality.snr);
    json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    sse_broadcast("quality", json);
    free(json);

    // RDS event
    if (rds_changed && state->rds.has_data) {
        root = cJSON_CreateObject();
        char pi[5];
        snprintf(pi, sizeof(pi), "%04X", state->rds.pi);
        cJSON_AddStringToObject(root, "pi", pi);
        cJSON_AddStringToObject(root, "ps", state->rds.ps);
        cJSON_AddStringToObject(root, "rt", state->rds.rt);
        cJSON_AddNumberToObject(root, "pty", state->rds.pty);
        cJSON_AddBoolToObject(root, "tp", state->rds.tp);
        cJSON_AddBoolToObject(root, "ta", state->rds.ta);
        cJSON_AddBoolToObject(root, "ms", state->rds.ms);
        json = cJSON_PrintUnformatted(root);
        cJSON_Delete(root);
        sse_broadcast("rds", json);
        free(json);
    }
}

// Called by httpd when ANY session closes.
static void http_session_close_cb(httpd_handle_t hd, int sockfd)
{
    (void)hd;
    sse_complete_clients_for_fd(sockfd);
    close(sockfd);
}

// --- Helpers ---

static esp_err_t set_cors_headers(httpd_req_t *req)
{
    esp_err_t err;
    err = httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    if (err != ESP_OK) return err;
    err = httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET,OPTIONS");
    if (err != ESP_OK) return err;
    return httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type");
}

static esp_err_t set_short_response_headers(httpd_req_t *req)
{
    esp_err_t err = set_cors_headers(req);
    if (err != ESP_OK) return err;
    return httpd_resp_set_hdr(req, "Connection", "close");
}

static esp_err_t send_json_response(httpd_req_t *req, cJSON *root)
{
    if (root == NULL) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        httpd_resp_set_type(req, "application/json");
        httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"json allocation failed\"}");
        close_http_session_after_response(req);
        return ESP_FAIL;
    }

    esp_err_t err = set_short_response_headers(req);
    if (err != ESP_OK) return err;
    err = httpd_resp_set_type(req, "application/json");
    if (err != ESP_OK) return err;
    char *json = cJSON_PrintUnformatted(root);
    if (json == NULL) {
        ESP_LOGE(TAG, "JSON print failed for %s", req->uri);
        httpd_resp_set_status(req, "500 Internal Server Error");
        httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"json print failed\"}");
        close_http_session_after_response(req);
        return ESP_FAIL;
    }
    err = httpd_resp_sendstr(req, json);
    free(json);
    if (err == ESP_OK) {
        close_http_session_after_response(req);
    }
    return err;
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

static void add_settings_state(cJSON *root, const app_settings_t *settings)
{
    if (root == NULL || settings == NULL) {
        return;
    }

    cJSON_AddNumberToObject(root, "deemphasis_us", settings->deemphasis_us);
    cJSON_AddNumberToObject(root, "fm_bandwidth_khz", settings->fm_bandwidth_khz);
    cJSON_AddNumberToObject(root, "agc_index", settings->agc_index);
    cJSON_AddNumberToObject(root, "antenna_index", settings->antenna_index);
    cJSON_AddNumberToObject(root, "audio_mode", settings->audio_mode);
    cJSON_AddStringToObject(root, "audio_mode_name", audio_mode_name(settings->audio_mode));
    cJSON_AddBoolToObject(root, "softmute_fm", settings->softmute_fm);
    cJSON_AddBoolToObject(root, "softmute_am", settings->softmute_am);
    cJSON_AddBoolToObject(root, "ims_enabled", settings->ims_enabled);
    cJSON_AddBoolToObject(root, "eq_enabled", settings->eq_enabled);
    cJSON_AddBoolToObject(root, "auto_squelch_enabled", settings->auto_squelch_enabled);
    cJSON_AddNumberToObject(root, "squelch_threshold_db", settings->squelch_threshold_db);
}

static void add_wifi_state(cJSON *root)
{
    if (root == NULL) {
        return;
    }

    char ap_ssid[32] = {0};
    const char *ip = wifi_manager_get_ip();
    wifi_mgr_mode_t mode = wifi_manager_get_mode();

    wifi_manager_get_ap_ssid(ap_ssid, sizeof(ap_ssid));
    cJSON_AddStringToObject(root, "mode", wifi_mode_name(mode));
    cJSON_AddBoolToObject(root, "connected", wifi_manager_is_connected());
    cJSON_AddBoolToObject(root, "has_saved", wifi_manager_has_sta_config());
    cJSON_AddStringToObject(root, "ap_ssid", ap_ssid);
    cJSON_AddStringToObject(root, "ip", ip ? ip : "");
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
    bool psram_enabled = esp_psram_is_initialized();
    char wifi_ip[16] = {0};
    char ap_ssid[32] = {0};

    esp_chip_info(&chip_info);
    wifi_manager_get_ap_ssid(ap_ssid, sizeof(ap_ssid));

    cJSON_AddStringToObject(root, "version", FIRMWARE_VERSION);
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
    cJSON_AddBoolToObject(root, "psram_enabled", psram_enabled);
    cJSON_AddNumberToObject(root, "psram_size_bytes", psram_enabled ? esp_psram_get_size() : 0);
    cJSON_AddNumberToObject(root, "free_heap_bytes", esp_get_free_heap_size());
    cJSON_AddNumberToObject(root, "minimum_free_heap_bytes", esp_get_minimum_free_heap_size());
    cJSON_AddNumberToObject(root, "uptime_seconds", esp_timer_get_time() / 1000000LL);
    cJSON_AddStringToObject(root, "wifi_mode", wifi_mode_name(wifi_mode));
    cJSON_AddBoolToObject(root, "wifi_connected", wifi_manager_is_connected());
    cJSON_AddBoolToObject(root, "wifi_ap_active", wifi_mode != WIFI_MGR_MODE_STA);
    cJSON_AddStringToObject(root, "wifi_ip", get_preferred_wifi_ip(wifi_ip, sizeof(wifi_ip), wifi_mode) ?: "");
    cJSON_AddStringToObject(root, "wifi_ap_ssid", wifi_mode == WIFI_MGR_MODE_STA ? "" : ap_ssid);
}

// --- URI handlers ---

static esp_err_t h_index(httpd_req_t *req)
{
    esp_err_t err = set_short_response_headers(req);
    if (err != ESP_OK) return err;
    err = httpd_resp_set_type(req, "text/html; charset=utf-8");
    if (err != ESP_OK) return err;
    size_t len = html_index_end - html_index_start;
    ESP_LOGI(TAG, "HTTP GET %s -> index (%u bytes)", req->uri, (unsigned)len);
    err = httpd_resp_send(req, html_index_start, len);
    if (err == ESP_OK) {
        close_http_session_after_response(req);
    }
    return err;
}

static esp_err_t h_system_page(httpd_req_t *req)
{
    esp_err_t err = set_short_response_headers(req);
    if (err != ESP_OK) return err;
    err = httpd_resp_set_type(req, "text/html; charset=utf-8");
    if (err != ESP_OK) return err;
    size_t len = html_system_end - html_system_start;
    ESP_LOGI(TAG, "HTTP GET %s -> system page (%u bytes)", req->uri, (unsigned)len);
    err = httpd_resp_send(req, html_system_start, len);
    if (err == ESP_OK) {
        close_http_session_after_response(req);
    }
    return err;
}

static esp_err_t h_get_version(httpd_req_t *req)
{
    esp_err_t err = set_cors_headers(req);
    if (err != ESP_OK) return err;
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "version", FIRMWARE_VERSION);
    cJSON_AddStringToObject(root, "commit", FIRMWARE_COMMIT);
    cJSON_AddStringToObject(root, "branch", FIRMWARE_BRANCH);
    cJSON_AddStringToObject(root, "date", FIRMWARE_BUILD_DATE);
    err = send_json_response(req, root);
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

static esp_err_t h_get_system(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    add_system_state(root);
    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_get_status(httpd_req_t *req)
{
    tuner_state_t state = tuner_controller_get_state();
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "band", tef_band_name(state.active_band));
    cJSON_AddNumberToObject(root, "freq", state.status.frequency);
    cJSON_AddBoolToObject(root, "tuned", state.status.tuned);
    cJSON_AddBoolToObject(root, "stereo", state.status.stereo);
    cJSON_AddBoolToObject(root, "rds", state.status.rds_sync);
    cJSON_AddNumberToObject(root, "level", state.status.level / 10.0);
    cJSON_AddNumberToObject(root, "snr", state.status.snr);
    cJSON_AddBoolToObject(root, "seeking", state.seeking);
    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_get_quality(httpd_req_t *req)
{
    tuner_state_t state = tuner_controller_get_state();
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "level", state.quality.level / 10.0);
    cJSON_AddNumberToObject(root, "usn", state.quality.usn);
    cJSON_AddNumberToObject(root, "wam", state.quality.wam);
    cJSON_AddNumberToObject(root, "offset", state.quality.offset);
    cJSON_AddNumberToObject(root, "bw", state.quality.bandwidth);
    cJSON_AddNumberToObject(root, "mod", state.quality.modulation);
    cJSON_AddNumberToObject(root, "snr", state.quality.snr);
    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_get_settings(httpd_req_t *req)
{
    app_settings_t settings = {0};
    app_settings_get(&settings);

    cJSON *root = cJSON_CreateObject();
    add_settings_state(root, &settings);
    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

static esp_err_t h_get_rds(httpd_req_t *req)
{
    tuner_state_t state = tuner_controller_get_state();
    cJSON *root = cJSON_CreateObject();
    char pi[5];
    snprintf(pi, sizeof(pi), "%04X", state.rds.pi);
    cJSON_AddStringToObject(root, "pi", pi);
    cJSON_AddStringToObject(root, "ps", state.rds.ps);
    cJSON_AddStringToObject(root, "rt", state.rds.rt);
    cJSON_AddNumberToObject(root, "pty", state.rds.pty);
    cJSON_AddBoolToObject(root, "tp", state.rds.tp);
    cJSON_AddBoolToObject(root, "ta", state.rds.ta);
    cJSON_AddBoolToObject(root, "ms", state.rds.ms);
    esp_err_t err = send_json_response(req, root);
    cJSON_Delete(root);
    return err;
}

// SSE handler: long-lived connection
static esp_err_t h_sse_events(httpd_req_t *req)
{
    esp_err_t err = sse_submit_async(req);
    if (err == ESP_OK) {
        return ESP_OK;
    }
    if (err == ESP_ERR_HTTPD_HANDLERS_FULL) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_sendstr(req, "too many SSE clients");
    } else {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "sse unavailable");
    }
    return ESP_FAIL;
}

// --- Registration ---

typedef struct {
    const char  *uri;
    httpd_method_t method;
    esp_err_t   (*handler)(httpd_req_t *req);
} uri_entry_t;

static const uri_entry_t s_uris[] = {
    { "/",              HTTP_GET,  h_index        },
    { "/system",        HTTP_GET,  h_system_page   },
    { "/api/wifi",      HTTP_GET,  h_get_wifi      },
    { "/api/system",    HTTP_GET,  h_get_system    },
    { "/api/status",    HTTP_GET,  h_get_status    },
    { "/api/settings",  HTTP_GET,  h_get_settings  },
    { "/api/quality",   HTTP_GET,  h_get_quality   },
    { "/api/rds",       HTTP_GET,  h_get_rds       },
    { "/api/events",    HTTP_GET,  h_sse_events    },
    { "/api/version",   HTTP_GET,  h_get_version   },
};

#define NUM_URIS (sizeof(s_uris) / sizeof(s_uris[0]))

esp_err_t web_server_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size        = 8192;
    config.max_open_sockets = 7;
    config.max_uri_handlers  = 24;
    config.max_resp_headers  = 8;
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

    esp_err_t err = httpd_start(&s_server, &config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed: %s", esp_err_to_name(err));
        return err;
    }

    s_sse_mutex = xSemaphoreCreateMutex();
    s_sse_req_queue = xQueueCreate(SSE_REQ_QUEUE_LEN, SSE_REQ_ITEM_SIZE);
    s_sse_msg_queue = xQueueCreate(SSE_MSG_QUEUE_LEN, SSE_MSG_ITEM_SIZE);
    if (!s_sse_mutex || !s_sse_req_queue || !s_sse_msg_queue) {
        if (s_sse_mutex) {
            vSemaphoreDelete(s_sse_mutex);
            s_sse_mutex = NULL;
        }
        if (s_sse_req_queue) {
            vQueueDelete(s_sse_req_queue);
            s_sse_req_queue = NULL;
        }
        if (s_sse_msg_queue) {
            vQueueDelete(s_sse_msg_queue);
            s_sse_msg_queue = NULL;
        }
        httpd_stop(s_server);
        s_server = NULL;
        ESP_LOGE(TAG, "failed to create SSE worker resources");
        return ESP_ERR_NO_MEM;
    }

    if (xTaskCreate(sse_worker, "sse_worker", SSE_WORKER_STACK, NULL, SSE_WORKER_PRIO, &s_sse_worker_task) != pdPASS) {
        vSemaphoreDelete(s_sse_mutex);
        s_sse_mutex = NULL;
        vQueueDelete(s_sse_req_queue);
        s_sse_req_queue = NULL;
        vQueueDelete(s_sse_msg_queue);
        s_sse_msg_queue = NULL;
        httpd_stop(s_server);
        s_server = NULL;
        ESP_LOGE(TAG, "failed to create SSE worker task");
        return ESP_ERR_NO_MEM;
    }

    for (size_t i = 0; i < NUM_URIS; i++) {
        httpd_uri_t uri = {
            .uri      = s_uris[i].uri,
            .method   = s_uris[i].method,
            .handler  = s_uris[i].handler,
            .user_ctx = NULL,
        };
        err = httpd_register_uri_handler(s_server, &uri);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "register %s failed: %s", s_uris[i].uri, esp_err_to_name(err));
            httpd_stop(s_server);
            s_server = NULL;
            return err;
        }
    }

    tuner_controller_register_cb(status_cb, NULL);

    ESP_LOGI(TAG, "web server started");
    return ESP_OK;
}

void web_server_stop(void)
{
    if (!s_server) return;

    tuner_controller_unregister_cb(status_cb);

    for (int i = 0; i < MAX_SSE_CLIENTS; i++) {
        if (s_sse_clients[i].active) {
            sse_complete_client(i);
        }
    }

    if (s_sse_worker_task) {
        vTaskDelete(s_sse_worker_task);
        s_sse_worker_task = NULL;
    }
    if (s_sse_req_queue) {
        httpd_req_t *pending_req = NULL;
        while (xQueueReceive(s_sse_req_queue, &pending_req, 0) == pdTRUE) {
            if (pending_req) {
                httpd_req_async_handler_complete(pending_req);
            }
        }
        vQueueDelete(s_sse_req_queue);
        s_sse_req_queue = NULL;
    }
    if (s_sse_msg_queue) {
        char *pending_msg = NULL;
        while (xQueueReceive(s_sse_msg_queue, &pending_msg, 0) == pdTRUE) {
            free(pending_msg);
        }
        vQueueDelete(s_sse_msg_queue);
        s_sse_msg_queue = NULL;
    }
    if (s_sse_mutex) {
        vSemaphoreDelete(s_sse_mutex);
        s_sse_mutex = NULL;
    }
    httpd_stop(s_server);
    s_server = NULL;
    ESP_LOGI(TAG, "web server stopped");
}
