#include "eibi_sync.h"

#include "storage_fs.h"
#include "wifi_manager.h"

#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *TAG = "eibi_sync";

#define EIBI_SYNC_TASK_STACK  5120
#define EIBI_SYNC_TASK_PRIO   2
#define EIBI_HTTP_CHUNK_BYTES 1024
#define EIBI_LINE_BUF_BYTES   256
#define EIBI_MIN_FREE_BYTES   (48U * 1024U)

static SemaphoreHandle_t s_eibi_mutex;
static StaticSemaphore_t s_eibi_mutex_buf;
static TaskHandle_t s_sync_task;
static eibi_sync_info_t s_info;
static char s_pending_url[EIBI_MAX_URL_LEN];

static void ensure_mutex(void)
{
    if (s_eibi_mutex == NULL) {
        s_eibi_mutex = xSemaphoreCreateMutexStatic(&s_eibi_mutex_buf);
    }
}

static void *alloc_prefer_psram(size_t sz)
{
    void *p = heap_caps_calloc(1, sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == NULL) {
        p = heap_caps_calloc(1, sz, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    return p;
}

static void refresh_existing_meta_locked(void)
{
    s_info.available = false;
    s_info.record_count = 0;
    s_info.file_bytes = 0;
    s_info.season[0] = '\0';

    if (!storage_fs_is_mounted()) {
        return;
    }

    struct stat st;
    if (stat(EIBI_STORAGE_BIN_PATH, &st) != 0 || st.st_size <= 0) {
        return;
    }

    eibi_status_t st_hdr;
    if (!eibi_read_status(EIBI_STORAGE_BIN_PATH, &st_hdr) || !st_hdr.available) {
        return;
    }

    s_info.available = (st_hdr.records > 0U);
    s_info.record_count = st_hdr.records;
    s_info.file_bytes = (uint32_t)st.st_size;
    strncpy(s_info.season, st_hdr.season, sizeof(s_info.season) - 1U);
    s_info.season[sizeof(s_info.season) - 1U] = '\0';
}

void eibi_sync_init(void)
{
    ensure_mutex();
    xSemaphoreTake(s_eibi_mutex, portMAX_DELAY);
    memset(&s_info, 0, sizeof(s_info));
    refresh_existing_meta_locked();
    if (s_info.available) {
        ESP_LOGI(TAG, "EiBi schedule ready: season=%s records=%" PRIu32 " bytes=%" PRIu32,
                 s_info.season[0] ? s_info.season : "?",
                 s_info.record_count,
                 s_info.file_bytes);
    }
    xSemaphoreGive(s_eibi_mutex);
}

void eibi_sync_get_info(eibi_sync_info_t *out)
{
    if (out == NULL) {
        return;
    }
    ensure_mutex();
    xSemaphoreTake(s_eibi_mutex, portMAX_DELAY);
    *out = s_info;
    xSemaphoreGive(s_eibi_mutex);
}

bool eibi_sync_lookup(uint32_t freq_khz, int utc_hour, int utc_min, int dow_1_7,
                      eibi_match_t *out)
{
    if (out == NULL || freq_khz == 0U || freq_khz > 65535U) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (!storage_fs_is_mounted()) {
        return false;
    }
    ensure_mutex();
    if (xSemaphoreTake(s_eibi_mutex, pdMS_TO_TICKS(50)) != pdTRUE) {
        return false;
    }
    bool ok = false;
    if (s_info.available) {
        int minute_utc = (utc_hour >= 0 && utc_min >= 0) ? (utc_hour * 60 + utc_min) : -1;
        int dow_mon0 = (dow_1_7 >= 1 && dow_1_7 <= 7) ? (dow_1_7 - 1) : 0;
        ok = (eibi_lookup_file(EIBI_STORAGE_BIN_PATH, (uint16_t)freq_khz,
                               minute_utc, dow_mon0, out, 1U) > 0U);
    }
    xSemaphoreGive(s_eibi_mutex);
    return ok;
}

bool eibi_sync_validate_url(const char *url)
{
    if (url == NULL) {
        return false;
    }
    size_t len = strnlen(url, EIBI_MAX_URL_LEN);
    if (len < 12U || len >= EIBI_MAX_URL_LEN) {
        return false;
    }
    // Reject whitespace, control chars, non-ASCII, and userinfo '@' bypasses.
    for (size_t i = 0U; i < len; i++) {
        unsigned char c = (unsigned char)url[i];
        if (c <= 0x20U || c >= 0x7FU || c == '@' || c == '\\') {
            return false;
        }
    }
    if (strncasecmp(url, "http://", 7U) != 0) {
        return false;
    }

    const char *host_start = url + 7U;
    const char *p = host_start;
    while (*p != '\0' && *p != '/' && *p != '?' && *p != '#' && *p != ':') {
        p++;
    }
    size_t host_len = (size_t)(p - host_start);
    if (host_len == 0U || host_len >= 64U) {
        return false;
    }
    char host[64];
    memcpy(host, host_start, host_len);
    host[host_len] = '\0';

    // Strict allowlist: only official EiBi schedule hostnames are permitted.
    if (strcasecmp(host, "eibispace.de") != 0 &&
        strcasecmp(host, "www.eibispace.de") != 0) {
        return false;
    }

    // If an explicit port is specified, allow only standard HTTP port 80.
    if (*p == ':') {
        p++;
        const char *port_start = p;
        while (isdigit((unsigned char)*p)) {
            p++;
        }
        size_t port_len = (size_t)(p - port_start);
        if (port_len == 0U || port_len > 5U) {
            return false;
        }
        if (*p != '\0' && *p != '/' && *p != '?' && *p != '#') {
            return false;
        }
        if (atoi(port_start) != 80) {
            return false;
        }
    }
    return true;
}

static void set_sync_error(const char *msg)
{
    xSemaphoreTake(s_eibi_mutex, portMAX_DELAY);
    s_info.state = EIBI_SYNC_ERROR;
    s_info.progress_pct = 0;
    snprintf(s_info.last_error, sizeof(s_info.last_error), "%s", msg ? msg : "sync_failed");
    xSemaphoreGive(s_eibi_mutex);
    ESP_LOGW(TAG, "EiBi sync failed: %s", msg ? msg : "sync_failed");
}

static void eibi_sync_task(void *arg)
{
    (void)arg;
    char url[EIBI_MAX_URL_LEN];

    xSemaphoreTake(s_eibi_mutex, portMAX_DELAY);
    strncpy(url, s_pending_url, sizeof(url) - 1U);
    url[sizeof(url) - 1U] = '\0';
    xSemaphoreGive(s_eibi_mutex);

    char *chunk = (char *)alloc_prefer_psram(EIBI_HTTP_CHUNK_BYTES);
    char *line = (char *)alloc_prefer_psram(EIBI_LINE_BUF_BYTES);
    FILE *out_fp = NULL;
    eibi_builder_t *builder = NULL;

    if (chunk == NULL || line == NULL) {
        set_sync_error("out_of_memory");
        goto cleanup_mem;
    }

    // Remove any previous interrupted temporary file before checking free space.
    (void)unlink(EIBI_STORAGE_TMP_PATH);
    size_t total_b = 0, used_b = 0;
    if (storage_fs_get_info(&total_b, &used_b) != ESP_OK || total_b <= used_b ||
        (total_b - used_b) < EIBI_MIN_FREE_BYTES) {
        set_sync_error("storage_low");
        goto cleanup_mem;
    }

    out_fp = fopen(EIBI_STORAGE_TMP_PATH, "wb");
    if (out_fp == NULL) {
        set_sync_error("open_tmp_failed");
        goto cleanup_mem;
    }

    builder = eibi_builder_create(out_fp);
    if (builder == NULL) {
        set_sync_error("builder_oom");
        goto cleanup_mem;
    }

    esp_http_client_config_t http_cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 12000,
        .buffer_size = 1024,
        .buffer_size_tx = 512,
        .disable_auto_redirect = true,
        .max_redirection_count = 0,
    };
    esp_http_client_handle_t client = esp_http_client_init(&http_cfg);
    if (client == NULL) {
        set_sync_error("http_init_failed");
        goto cleanup_mem;
    }

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        esp_http_client_cleanup(client);
        set_sync_error("http_connect_failed");
        goto cleanup_mem;
    }

    int64_t content_len = esp_http_client_fetch_headers(client);
    int status = esp_http_client_get_status_code(client);
    if (status < 200 || status >= 300) {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        char msg[40];
        snprintf(msg, sizeof(msg), "http_status_%d", status);
        set_sync_error(msg);
        goto cleanup_mem;
    }

    if (content_len > (int64_t)EIBI_MAX_DOWNLOAD_BYTES) {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        set_sync_error("file_too_large");
        goto cleanup_mem;
    }

    size_t line_len = 0;
    int64_t total_read = 0;
    bool io_error = false;
    bool too_large = false;
    while (true) {
        int n = esp_http_client_read(client, chunk, EIBI_HTTP_CHUNK_BYTES);
        if (n < 0) {
            io_error = true;
            break;
        }
        if (n == 0) {
            if (esp_http_client_is_complete_data_received(client)) {
                break;
            }
            io_error = true;
            break;
        }
        total_read += n;
        if (total_read > (int64_t)EIBI_MAX_DOWNLOAD_BYTES) {
            too_large = true;
            break;
        }
        for (int i = 0; i < n; i++) {
            char c = chunk[i];
            if (c == '\r') {
                continue;
            }
            if (c == '\n') {
                line[line_len] = '\0';
                if (!eibi_builder_feed_line(builder, line, line_len)) {
                    if (eibi_builder_quota_exceeded(builder)) {
                        too_large = true;
                    } else {
                        io_error = true;
                    }
                    break;
                }
                line_len = 0;
            } else if (line_len + 1U < EIBI_LINE_BUF_BYTES) {
                line[line_len++] = c;
            }
        }
        if (too_large || io_error) {
            break;
        }
        uint8_t pct = 50U;
        if (content_len > 0) {
            int64_t p = (total_read * 95) / content_len;
            if (p < 1) p = 1;
            if (p > 95) p = 95;
            pct = (uint8_t)p;
        }
        xSemaphoreTake(s_eibi_mutex, portMAX_DELAY);
        s_info.progress_pct = pct;
        xSemaphoreGive(s_eibi_mutex);
        vTaskDelay(1);
    }

    if (!io_error && !too_large && line_len > 0) {
        line[line_len] = '\0';
        if (!eibi_builder_feed_line(builder, line, line_len)) {
            if (eibi_builder_quota_exceeded(builder)) {
                too_large = true;
            } else {
                io_error = true;
            }
        }
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    if (too_large) {
        set_sync_error("file_too_large");
        goto cleanup_mem;
    }
    if (io_error) {
        set_sync_error("http_read_failed");
        goto cleanup_mem;
    }

    uint32_t built_records = 0;
    bool finish_ok = eibi_builder_finish(builder, &built_records);
    bool quota_hit = eibi_builder_quota_exceeded(builder);
    eibi_builder_destroy(builder);
    builder = NULL;
    fclose(out_fp);
    out_fp = NULL;

    if (!finish_ok || built_records == 0U) {
        (void)unlink(EIBI_STORAGE_TMP_PATH);
        set_sync_error(quota_hit ? "file_too_large" : "parse_zero_records");
        goto cleanup_mem;
    }

    struct stat tmp_st;
    if (stat(EIBI_STORAGE_TMP_PATH, &tmp_st) != 0 ||
        tmp_st.st_size <= 0 ||
        (uint64_t)tmp_st.st_size > (uint64_t)EIBI_MAX_FILE_BYTES) {
        (void)unlink(EIBI_STORAGE_TMP_PATH);
        set_sync_error("file_too_large");
        goto cleanup_mem;
    }

    eibi_status_t verify_st;
    if (!eibi_read_status(EIBI_STORAGE_TMP_PATH, &verify_st) ||
        !verify_st.available || verify_st.records == 0U) {
        (void)unlink(EIBI_STORAGE_TMP_PATH);
        set_sync_error("verify_failed");
        goto cleanup_mem;
    }

    // Serialize atomic replace against concurrent UI lookups.
    xSemaphoreTake(s_eibi_mutex, portMAX_DELAY);
    (void)unlink(EIBI_STORAGE_BIN_PATH);
    int ren = rename(EIBI_STORAGE_TMP_PATH, EIBI_STORAGE_BIN_PATH);
    if (ren == 0) {
        refresh_existing_meta_locked();
        s_info.state = EIBI_SYNC_OK;
        s_info.progress_pct = 100U;
        s_info.last_error[0] = '\0';
        ESP_LOGI(TAG, "EiBi sync complete: season=%s records=%" PRIu32 " bytes=%" PRIu32,
                 s_info.season[0] ? s_info.season : "?",
                 s_info.record_count,
                 s_info.file_bytes);
    } else {
        (void)unlink(EIBI_STORAGE_TMP_PATH);
        s_info.state = EIBI_SYNC_ERROR;
        s_info.progress_pct = 0U;
        snprintf(s_info.last_error, sizeof(s_info.last_error), "rename_errno_%d", errno);
    }
    xSemaphoreGive(s_eibi_mutex);

cleanup_mem:
    if (builder) eibi_builder_destroy(builder);
    if (out_fp) {
        fclose(out_fp);
        (void)unlink(EIBI_STORAGE_TMP_PATH);
    }
    if (line) heap_caps_free(line);
    if (chunk) heap_caps_free(chunk);

    xSemaphoreTake(s_eibi_mutex, portMAX_DELAY);
    s_sync_task = NULL;
    xSemaphoreGive(s_eibi_mutex);
    vTaskDelete(NULL);
}

esp_err_t eibi_sync_start(const char *url_opt)
{
    ensure_mutex();
    if (!storage_fs_is_mounted()) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (!wifi_manager_is_connected()) {
        return ESP_ERR_INVALID_STATE;
    }

    const char *url = (url_opt != NULL && url_opt[0] != '\0') ? url_opt : EIBI_DEFAULT_URL;
    if (!eibi_sync_validate_url(url)) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_eibi_mutex, portMAX_DELAY);
    if (s_sync_task != NULL) {
        xSemaphoreGive(s_eibi_mutex);
        return ESP_ERR_INVALID_STATE;
    }
    strncpy(s_pending_url, url, sizeof(s_pending_url) - 1U);
    s_pending_url[sizeof(s_pending_url) - 1U] = '\0';
    s_info.state = EIBI_SYNC_DOWNLOADING;
    s_info.progress_pct = 1U;
    s_info.last_error[0] = '\0';

    BaseType_t ok = xTaskCreate(eibi_sync_task, "eibi_sync",
                                EIBI_SYNC_TASK_STACK, NULL,
                                EIBI_SYNC_TASK_PRIO, &s_sync_task);
    if (ok != pdPASS) {
        s_sync_task = NULL;
        s_info.state = EIBI_SYNC_ERROR;
        s_info.progress_pct = 0U;
        snprintf(s_info.last_error, sizeof(s_info.last_error), "task_oom");
        xSemaphoreGive(s_eibi_mutex);
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreGive(s_eibi_mutex);
    ESP_LOGI(TAG, "EiBi sync started: %s", url);
    return ESP_OK;
}
