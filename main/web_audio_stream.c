#include "web_audio_stream.h"

#include "audio.h"
#include "audio_fanout.h"
#include "auth_manager.h"
#include "ima_adpcm.h"
#include "web_audio_kick_policy.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <lwip/sockets.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>

#if !CONFIG_HTTPD_WS_SUPPORT
esp_err_t web_audio_stream_init(void)
{
    return ESP_OK;
}

esp_err_t web_audio_stream_handler(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Connection", "close");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_status(req, "503 Service Unavailable");
    (void)httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"websocket_disabled\"}");
    return ESP_OK;
}

void web_audio_stream_get_diagnostics(web_audio_diag_t *out)
{
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
    }
}

void web_audio_stream_stop_all(void)
{
}
#else
static const char *TAG = "web_audio";

#define WEB_AUDIO_CHUNK_BYTES \
    (WEB_AUDIO_PCM_CHUNK_FRAMES * AUDIO_FANOUT_FRAME_BYTES)
#define WEB_AUDIO_ADPCM_MAX_PAYLOAD \
    (IMA_ADPCM_HEADER_BYTES + WEB_AUDIO_PCM_CHUNK_FRAMES)
#define WEB_AUDIO_PACKET_BUF_BYTES \
    (WEB_AUDIO_PACKET_HEADER_BYTES + WEB_AUDIO_CHUNK_BYTES)
#define WEB_AUDIO_UNUSED_CONSUMER (-1)
#define WEB_AUDIO_TASK_PRIO 2
#define WEB_AUDIO_TASK_STACK 4096
#define WEB_AUDIO_CHUNK_WAIT_MS 15
#define WEB_AUDIO_SEND_TIMEOUT_S 1
#define WEB_AUDIO_SEND_WAIT_MS 3000

typedef struct web_audio_slot web_audio_slot_t;
typedef struct web_audio_session_ctx web_audio_session_ctx_t;

struct web_audio_session_ctx {
    web_audio_slot_t *slot;
    uint32_t session_id;
};

struct web_audio_slot {
    bool used;
    int consumer_id;
    web_audio_codec_t codec;
    int fd;
    httpd_handle_t hd;
    TaskHandle_t task;
    SemaphoreHandle_t send_done;
    httpd_ws_frame_t send_frame;
    esp_err_t send_work_err;
    uint8_t *read_buf;
    uint8_t *packet_buf;
    ima_adpcm_encoder_t encoder;
    uint32_t session_id;
    web_audio_session_ctx_t *session_ctx;
    bool send_inflight;
    bool cleanup_deferred;
    volatile bool start_gate;
    volatile bool stop_requested;
    uint16_t seq;
    uint64_t frames_sent;
    uint64_t bytes_sent;
    uint32_t send_errors;
};

static SemaphoreHandle_t s_lock;
static bool s_initialized;
static bool s_stopping;
static uint32_t s_next_session_id;
static web_audio_slot_t s_slots[WEB_AUDIO_MAX_CLIENTS];
static uint32_t s_total_clients_served;
static uint32_t s_rejected_capacity;
static uint32_t s_rejected_auth;
static web_audio_kick_policy_t s_policy;

static void *web_audio_alloc_psram(size_t size)
{
    void *ptr = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (ptr == NULL) {
        ESP_LOGW(TAG, "PSRAM alloc of %u bytes failed, falling back to internal RAM",
                 (unsigned)size);
        ptr = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    return ptr;
}

static const char *codec_name(web_audio_codec_t codec)
{
    return codec == WEB_AUDIO_CODEC_ADPCM ? "adpcm" : "pcm";
}

static bool parse_codec(const char *fmt, web_audio_codec_t *out)
{
    // 缺省 fmt 默认走 ADPCM（~384 kbps）；无损需显式 ?fmt=pcm。
    if (fmt == NULL || fmt[0] == '\0' || strcasecmp(fmt, "adpcm") == 0) {
        *out = WEB_AUDIO_CODEC_ADPCM;
        return true;
    }
    if (strcasecmp(fmt, "pcm") == 0) {
        *out = WEB_AUDIO_CODEC_PCM;
        return true;
    }
    return false;
}

static bool request_authorized(httpd_req_t *req, const char *query_token)
{
    if (query_token != NULL && query_token[0] != '\0' &&
        auth_manager_verify_token(query_token)) {
        return true;
    }
    char header[96] = {0};
    if (httpd_req_get_hdr_value_str(req, "Authorization", header, sizeof(header)) == ESP_OK) {
        const char prefix[] = "Bearer ";
        if (strncmp(header, prefix, strlen(prefix)) == 0 &&
            auth_manager_verify_token(header + strlen(prefix))) {
            return true;
        }
    }
    return false;
}

static void plain_http_error(httpd_req_t *req, const char *status, const char *error)
{
    httpd_resp_set_hdr(req, "Connection", "close");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_status(req, status);
    char body[96];
    snprintf(body, sizeof(body), "{\"ok\":false,\"error\":\"%s\"}", error);
    (void)httpd_resp_sendstr(req, body);
}

static void reject_after_upgrade(httpd_req_t *req, uint16_t close_code)
{
    int fd = httpd_req_to_sockfd(req);
    uint8_t payload[2] = {
        (uint8_t)((close_code >> 8) & 0xFFU),
        (uint8_t)(close_code & 0xFFU),
    };
    httpd_ws_frame_t frame = {
        .final = true,
        .fragmented = false,
        .type = HTTPD_WS_TYPE_CLOSE,
        .payload = payload,
        .len = sizeof(payload),
    };
    (void)httpd_ws_send_frame(req, &frame);
    if (httpd_sess_trigger_close(req->handle, fd) != ESP_OK) {
        ESP_LOGW(TAG, "failed to queue close for rejected ws fd=%d", fd);
    }
}

static void slot_cleanup(web_audio_slot_t *slot)
{
    uint8_t *read_buf = NULL;
    uint8_t *packet_buf = NULL;
    SemaphoreHandle_t send_done = NULL;
    audio_fanout_t *bus = audio_fanout_get_bus();
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
    if (bus != NULL && slot->consumer_id != WEB_AUDIO_UNUSED_CONSUMER) {
        (void)audio_fanout_unregister(bus, slot->consumer_id);
    }
    if (slot->session_id != 0U) {
        web_audio_kick_policy_release(&s_policy, slot->session_id);
    }
    read_buf = slot->read_buf;
    packet_buf = slot->packet_buf;
    send_done = slot->send_done;
    memset(slot, 0, sizeof(*slot));
    slot->consumer_id = WEB_AUDIO_UNUSED_CONSUMER;
    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
    if (send_done != NULL) {
        vSemaphoreDelete(send_done);
    }
    if (read_buf != NULL) {
        heap_caps_free(read_buf);
    }
    if (packet_buf != NULL) {
        heap_caps_free(packet_buf);
    }
}

static void web_audio_session_free(void *arg)
{
    web_audio_session_ctx_t *ctx = (web_audio_session_ctx_t *)arg;
    if (ctx == NULL) {
        return;
    }
    web_audio_slot_t *slot = ctx->slot;
    if (s_lock != NULL && slot != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (slot->session_ctx == ctx) {
            slot->session_ctx = NULL;
            __atomic_store_n(&slot->stop_requested, true, __ATOMIC_RELEASE);
            web_audio_kick_policy_release(&s_policy, slot->session_id);
        }
        xSemaphoreGive(s_lock);
    }
    free(ctx);
}

// Executed on the httpd task so all socket table access and control-frame
// handling stay serialized with the server loop.
static void web_audio_send_work(void *arg)
{
    web_audio_slot_t *slot = (web_audio_slot_t *)arg;
    SemaphoreHandle_t send_done = slot->send_done;
    web_audio_session_ctx_t *ctx = slot->session_ctx;
    bool ctx_matches = ctx != NULL && ctx->slot == slot &&
                       ctx->session_id == slot->session_id &&
                       httpd_sess_get_ctx(slot->hd, slot->fd) == (void *)ctx &&
                       httpd_ws_get_fd_info(slot->hd, slot->fd) ==
                           HTTPD_WS_CLIENT_WEBSOCKET;
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (ctx_matches &&
        !__atomic_load_n(&slot->stop_requested, __ATOMIC_ACQUIRE)) {
        err = httpd_ws_send_frame_async(slot->hd, slot->fd, &slot->send_frame);
        if (err != ESP_OK) {
            (void)httpd_sess_trigger_close(slot->hd, slot->fd);
        }
    } else if (ctx_matches) {
        // Our own session is stopping; never close a fd that was reused by
        // another connection (ctx mismatch takes the branch above instead).
        (void)httpd_sess_trigger_close(slot->hd, slot->fd);
    }
    slot->send_work_err = err;

    bool deferred_cleanup = false;
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        slot->send_inflight = false;
        deferred_cleanup = slot->cleanup_deferred;
        if (deferred_cleanup) {
            slot->cleanup_deferred = false;
        }
        xSemaphoreGive(s_lock);
    }
    if (send_done != NULL) {
        xSemaphoreGive(send_done);
    }
    if (deferred_cleanup) {
        slot_cleanup(slot);
    }
}

static esp_err_t slot_send_chunk(web_audio_slot_t *slot, const uint8_t *pcm,
                                 size_t pcm_len, bool is_raw)
{
    if (pcm_len < AUDIO_FANOUT_FRAME_BYTES) {
        return ESP_OK;
    }
    size_t payload_len = 0;
    if (slot->codec == WEB_AUDIO_CODEC_ADPCM) {
        size_t frames = pcm_len / AUDIO_FANOUT_FRAME_BYTES;
        int encoded = ima_adpcm_encode_block(&slot->encoder,
                                             (const int16_t *)pcm, frames,
                                             slot->packet_buf + WEB_AUDIO_PACKET_HEADER_BYTES,
                                             WEB_AUDIO_PACKET_BUF_BYTES -
                                                 WEB_AUDIO_PACKET_HEADER_BYTES);
        if (encoded < 0) {
            ESP_LOGE(TAG, "ADPCM encode failed: %d", encoded);
            return ESP_FAIL;
        }
        payload_len = (size_t)encoded;
    } else {
        memcpy(slot->packet_buf + WEB_AUDIO_PACKET_HEADER_BYTES, pcm, pcm_len);
        payload_len = pcm_len;
    }

    uint16_t seq;
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
    seq = slot->seq++;
    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }

    uint8_t *packet = slot->packet_buf;
    packet[0] = WEB_AUDIO_PACKET_MAGIC;
    packet[1] = (uint8_t)(slot->codec == WEB_AUDIO_CODEC_ADPCM ? 0x01U : 0x00U);
    packet[2] = (uint8_t)(seq & 0xFFU);
    packet[3] = (uint8_t)((seq >> 8) & 0xFFU);
    packet[4] = is_raw ? 1U : 0U;
    packet[5] = 0U;
    packet[6] = (uint8_t)(payload_len & 0xFFU);
    packet[7] = (uint8_t)((payload_len >> 8) & 0xFFU);

    slot->send_frame.final = true;
    slot->send_frame.fragmented = false;
    slot->send_frame.type = HTTPD_WS_TYPE_BINARY;
    slot->send_frame.payload = packet;
    slot->send_frame.len = WEB_AUDIO_PACKET_HEADER_BYTES + payload_len;
    slot->send_work_err = ESP_FAIL;
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        slot->send_inflight = true;
        xSemaphoreGive(s_lock);
    }
    esp_err_t err = httpd_queue_work(slot->hd, web_audio_send_work, slot);
    if (err == ESP_OK) {
        if (xSemaphoreTake(slot->send_done, pdMS_TO_TICKS(WEB_AUDIO_SEND_WAIT_MS)) != pdTRUE) {
            err = ESP_ERR_TIMEOUT;
        } else {
            err = slot->send_work_err;
        }
    } else if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        slot->send_inflight = false;
        xSemaphoreGive(s_lock);
    }
    if (err != ESP_OK) {
        __atomic_store_n(&slot->stop_requested, true, __ATOMIC_RELEASE);
    }
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
    if (err == ESP_OK) {
        slot->frames_sent += pcm_len / AUDIO_FANOUT_FRAME_BYTES;
        slot->bytes_sent += slot->send_frame.len;
    } else {
        slot->send_errors++;
    }
    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
    return err;
}

static void web_audio_task(void *arg)
{
    web_audio_slot_t *slot = (web_audio_slot_t *)arg;
    while (!__atomic_load_n(&slot->start_gate, __ATOMIC_ACQUIRE)) {
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    ESP_LOGI(TAG, "stream task started: slot=%d codec=%s fd=%d",
             (int)(slot - s_slots), codec_name(slot->codec), slot->fd);

    size_t filled = 0;
    bool chunk_raw = false;
    TickType_t fill_start = 0;
    bool stop = __atomic_load_n(&slot->stop_requested, __ATOMIC_ACQUIRE);

    while (!stop) {
        if (__atomic_load_n(&slot->stop_requested, __ATOMIC_ACQUIRE)) {
            stop = true;
            break;
        }
        audio_fanout_t *bus = audio_fanout_get_bus();
        if (bus == NULL || slot->consumer_id == WEB_AUDIO_UNUSED_CONSUMER) {
            break;
        }

        if (filled == 0) {
            size_t n = audio_fanout_read(bus, slot->consumer_id,
                                         slot->read_buf, WEB_AUDIO_CHUNK_BYTES,
                                         &chunk_raw);
            if (n == 0) {
                // Session-close notifications arrive through the httpd ctx
                // free callback, so no cross-thread httpd_ws_get_fd_info call
                // is needed while idle.
                vTaskDelay(pdMS_TO_TICKS(2));
                continue;
            }
            filled = n;
            fill_start = xTaskGetTickCount();
        }

        bool flushed = false;
        while (filled < WEB_AUDIO_CHUNK_BYTES && !stop) {
            if (__atomic_load_n(&slot->stop_requested, __ATOMIC_ACQUIRE)) {
                stop = true;
                break;
            }
            bool next_raw = false;
            size_t n = audio_fanout_read(bus, slot->consumer_id,
                                         slot->read_buf + filled,
                                         WEB_AUDIO_CHUNK_BYTES - filled,
                                         &next_raw);
            if (n == 0) {
                if (xTaskGetTickCount() - fill_start >=
                    pdMS_TO_TICKS(WEB_AUDIO_CHUNK_WAIT_MS)) {
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(1));
                continue;
            }
            if (next_raw != chunk_raw) {
                // A raw-flag transition ends the current packet; send both the
                // old chunk and the new-flag chunk without mixing flags.
                size_t old_filled = filled;
                if (slot_send_chunk(slot, slot->read_buf, old_filled, chunk_raw) != ESP_OK) {
                    stop = true;
                    break;
                }
                if (slot_send_chunk(slot, slot->read_buf + old_filled, n, next_raw) != ESP_OK) {
                    stop = true;
                    break;
                }
                filled = 0;
                flushed = true;
                break;
            }
            filled += n;
        }
        if (stop) {
            break;
        }
        if (!flushed && filled > 0) {
            if (slot_send_chunk(slot, slot->read_buf, filled, chunk_raw) != ESP_OK) {
                stop = true;
                break;
            }
            filled = 0;
        }
    }

    int fd = slot->fd;
    int slot_idx = (int)(slot - s_slots);
    bool deferred_cleanup = false;
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (slot->send_inflight) {
            // A timed-out send work item is still queued on the httpd task;
            // hand slot cleanup over to web_audio_send_work to avoid UAF.
            slot->cleanup_deferred = true;
            slot->task = NULL;
            deferred_cleanup = true;
        }
        xSemaphoreGive(s_lock);
    }
    if (!deferred_cleanup) {
        slot_cleanup(slot);
    }
    ESP_LOGI(TAG, "stream task stopped: slot=%d fd=%d deferred=%d",
             slot_idx, fd, deferred_cleanup ? 1 : 0);
    vTaskDelete(NULL);
}

static void reset_query_state(void)
{
    memset(s_slots, 0, sizeof(s_slots));
    for (size_t i = 0; i < WEB_AUDIO_MAX_CLIENTS; i++) {
        s_slots[i].consumer_id = WEB_AUDIO_UNUSED_CONSUMER;
    }
}

esp_err_t web_audio_stream_init(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_initialized) {
        reset_query_state();
        s_total_clients_served = 0;
        s_rejected_capacity = 0;
        s_rejected_auth = 0;
        web_audio_kick_policy_init(&s_policy);
        s_initialized = true;
    }
    s_stopping = false;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

static void release_reserved_slot(web_audio_slot_t *slot, audio_fanout_t *bus)
{
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
    if (bus != NULL && slot->consumer_id != WEB_AUDIO_UNUSED_CONSUMER) {
        (void)audio_fanout_unregister(bus, slot->consumer_id);
    }
    if (slot->session_id != 0U) {
        web_audio_kick_policy_release(&s_policy, slot->session_id);
    }
    memset(slot, 0, sizeof(*slot));
    slot->consumer_id = WEB_AUDIO_UNUSED_CONSUMER;
    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
}

static esp_err_t start_stream_client(httpd_req_t *req, web_audio_codec_t codec)
{
    if (s_lock == NULL) {
        esp_err_t init_err = web_audio_stream_init();
        if (init_err != ESP_OK) {
            return init_err;
        }
    }
    audio_fanout_t *bus = audio_fanout_get_bus();
    if (bus == NULL) {
        return ESP_ERR_NOT_FOUND;
    }

    web_audio_slot_t *slot = NULL;
    const int fd = httpd_req_to_sockfd(req);
    const httpd_handle_t hd = req->handle;
    uint32_t session_id = 0;
    // 记录需要踢旧的旧 WS 会话，解锁后统一在 httpd 任务上安全触发关闭。
    httpd_handle_t kick_hd[WEB_AUDIO_MAX_CLIENTS] = {0};
    int kick_fd[WEB_AUDIO_MAX_CLIENTS] = {-1, -1};
    web_audio_session_ctx_t *kick_ctx[WEB_AUDIO_MAX_CLIENTS] = {0};
    uint32_t kick_session_id[WEB_AUDIO_MAX_CLIENTS] = {0};
    size_t kick_count = 0;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_stopping || !s_initialized) {
        xSemaphoreGive(s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    for (size_t i = 0; i < WEB_AUDIO_MAX_CLIENTS; i++) {
        if (!s_slots[i].used) {
            slot = &s_slots[i];
            break;
        }
    }
    if (slot == NULL) {
        s_rejected_capacity++;
        xSemaphoreGive(s_lock);
        return ESP_ERR_NO_MEM;
    }
    char consumer_name[AUDIO_FANOUT_NAME_MAX];
    snprintf(consumer_name, sizeof(consumer_name), "web%u-%s",
             (unsigned)(slot - s_slots) + 1U, codec_name(codec));
    int consumer_id = audio_fanout_register(bus, consumer_name);
    if (consumer_id < 0) {
        s_rejected_capacity++;
        xSemaphoreGive(s_lock);
        return ESP_ERR_NO_MEM;
    }
    session_id = ++s_next_session_id;
    if (session_id == 0) {
        session_id = ++s_next_session_id;
    }
    // 严格单路活跃：由纯 C 踢旧策略登记新会话并返回旧活跃会话 ID。
    uint32_t old_id = web_audio_kick_policy_accept(&s_policy, session_id);
    if (old_id != 0U) {
        for (size_t i = 0; i < WEB_AUDIO_MAX_CLIENTS; i++) {
            if (&s_slots[i] == slot || !s_slots[i].used) {
                continue;
            }
            if (s_slots[i].session_id != old_id) {
                continue;
            }
            bool already_stopping = __atomic_load_n(&s_slots[i].stop_requested, __ATOMIC_ACQUIRE);
            __atomic_store_n(&s_slots[i].stop_requested, true, __ATOMIC_RELEASE);
            if (!already_stopping && kick_count < WEB_AUDIO_MAX_CLIENTS) {
                kick_hd[kick_count] = s_slots[i].hd;
                kick_fd[kick_count] = s_slots[i].fd;
                kick_ctx[kick_count] = s_slots[i].session_ctx;
                kick_session_id[kick_count] = s_slots[i].session_id;
                kick_count++;
            }
        }
    }
    memset(slot, 0, sizeof(*slot));
    slot->consumer_id = consumer_id;
    slot->codec = codec;
    slot->fd = fd;
    slot->hd = hd;
    slot->session_id = session_id;
    slot->session_ctx = NULL;
    slot->stop_requested = false;
    slot->start_gate = false;
    slot->used = true;
    s_total_clients_served++;
    xSemaphoreGive(s_lock);

    for (size_t i = 0; i < kick_count; i++) {
        if (kick_fd[i] >= 0 && kick_hd[i] != NULL && kick_ctx[i] != NULL &&
            httpd_sess_get_ctx(kick_hd[i], kick_fd[i]) == (void *)kick_ctx[i]) {
            ESP_LOGI(TAG, "ws kick old session=%u fd=%d -> new session=%u fd=%d",
                     (unsigned)kick_session_id[i], kick_fd[i],
                     (unsigned)session_id, fd);
            (void)httpd_sess_trigger_close(kick_hd[i], kick_fd[i]);
        } else if (kick_session_id[i] != 0U) {
            ESP_LOGI(TAG, "ws kick old session=%u -> new session=%u fd=%d (old already closing)",
                     (unsigned)kick_session_id[i], (unsigned)session_id, fd);
        }
    }

    uint8_t *read_buf = (uint8_t *)web_audio_alloc_psram(WEB_AUDIO_CHUNK_BYTES);
    uint8_t *packet_buf = (uint8_t *)web_audio_alloc_psram(WEB_AUDIO_PACKET_BUF_BYTES);
    SemaphoreHandle_t send_done = NULL;
    web_audio_session_ctx_t *ctx = NULL;
    if (read_buf == NULL || packet_buf == NULL) {
        if (read_buf != NULL) heap_caps_free(read_buf);
        if (packet_buf != NULL) heap_caps_free(packet_buf);
        release_reserved_slot(slot, bus);
        return ESP_ERR_NO_MEM;
    }
    send_done = xSemaphoreCreateBinary();
    ctx = (web_audio_session_ctx_t *)calloc(1, sizeof(*ctx));
    if (send_done == NULL || ctx == NULL) {
        if (send_done != NULL) vSemaphoreDelete(send_done);
        if (ctx != NULL) free(ctx);
        heap_caps_free(read_buf);
        heap_caps_free(packet_buf);
        release_reserved_slot(slot, bus);
        return ESP_ERR_NO_MEM;
    }
    ctx->slot = slot;
    ctx->session_id = session_id;

    struct timeval send_timeout = {
        .tv_sec = WEB_AUDIO_SEND_TIMEOUT_S,
        .tv_usec = 0,
    };
    if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO,
                   &send_timeout, sizeof(send_timeout)) != 0) {
        ESP_LOGW(TAG, "set SO_SNDTIMEO failed for fd=%d", fd);
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (__atomic_load_n(&slot->stop_requested, __ATOMIC_ACQUIRE) || !slot->used) {
        xSemaphoreGive(s_lock);
        vSemaphoreDelete(send_done);
        free(ctx);
        heap_caps_free(read_buf);
        heap_caps_free(packet_buf);
        release_reserved_slot(slot, bus);
        return ESP_ERR_INVALID_STATE;
    }
    slot->read_buf = read_buf;
    slot->packet_buf = packet_buf;
    slot->send_done = send_done;
    slot->session_ctx = ctx;
    ima_adpcm_encoder_init(&slot->encoder);
    slot->seq = 0;
    slot->frames_sent = 0;
    slot->bytes_sent = 0;
    slot->send_errors = 0;
    xSemaphoreGive(s_lock);

    TaskHandle_t task = NULL;
    BaseType_t ok = xTaskCreatePinnedToCore(
        web_audio_task, "web_audio", WEB_AUDIO_TASK_STACK, slot,
        WEB_AUDIO_TASK_PRIO, &task, 0);
    if (ok != pdPASS) {
        free(ctx);
        heap_caps_free(read_buf);
        heap_caps_free(packet_buf);
        vSemaphoreDelete(send_done);
        release_reserved_slot(slot, bus);
        return ESP_ERR_NO_MEM;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (__atomic_load_n(&slot->stop_requested, __ATOMIC_ACQUIRE) || !slot->used) {
        slot->task = task;
        slot->session_ctx = NULL;
        __atomic_store_n(&slot->start_gate, true, __ATOMIC_RELEASE);
        xSemaphoreGive(s_lock);
        // Task will observe stop_requested and clean up the slot.
        free(ctx);
        return ESP_ERR_INVALID_STATE;
    }
    slot->task = task;
    xSemaphoreGive(s_lock);

    httpd_sess_set_ctx(hd, fd, ctx, web_audio_session_free);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool stopped = __atomic_load_n(&slot->stop_requested, __ATOMIC_ACQUIRE);
    __atomic_store_n(&slot->start_gate, true, __ATOMIC_RELEASE);
    xSemaphoreGive(s_lock);
    if (stopped) {
        (void)httpd_sess_trigger_close(hd, fd);
    }
    ESP_LOGI(TAG, "ws client accepted: slot=%d codec=%s fd=%d consumer=%d session=%u",
             (int)(slot - s_slots), codec_name(codec), fd, consumer_id,
             (unsigned)session_id);
    return ESP_OK;
}

esp_err_t web_audio_stream_handler(httpd_req_t *req)
{
    if (req->method != HTTP_GET) {
        // Established stream frame. Control frames are delivered here because
        // the URI is registered with handle_ws_control_frames; the sender task
        // and this handler both run sends on the httpd task.
        httpd_ws_frame_t frame = {0};
        if (httpd_ws_recv_frame(req, &frame, 0) != ESP_OK) {
            return ESP_FAIL;
        }
        httpd_ws_type_t frame_type = frame.type;
        size_t payload_len = frame.len;
        uint8_t scratch[512];
        if (payload_len > sizeof(scratch)) {
            return ESP_FAIL;
        }
        if (payload_len > 0) {
            frame.payload = scratch;
            if (httpd_ws_recv_frame(req, &frame, payload_len) != ESP_OK) {
                return ESP_FAIL;
            }
        }
        if (frame_type == HTTPD_WS_TYPE_PING) {
            frame.type = HTTPD_WS_TYPE_PONG;
            frame.final = true;
            frame.fragmented = false;
            frame.len = payload_len;
            frame.payload = payload_len > 0 ? scratch : NULL;
            if (httpd_ws_send_frame(req, &frame) != ESP_OK) {
                return ESP_FAIL;
            }
            return ESP_OK;
        }
        if (frame_type == HTTPD_WS_TYPE_CLOSE) {
            int fd = httpd_req_to_sockfd(req);
            void *sess_ctx = httpd_sess_get_ctx(req->handle, fd);
            if (s_lock != NULL) {
                xSemaphoreTake(s_lock, portMAX_DELAY);
                for (size_t i = 0; i < WEB_AUDIO_MAX_CLIENTS; i++) {
                    if (s_slots[i].used && s_slots[i].session_ctx == sess_ctx &&
                        s_slots[i].fd == fd) {
                        __atomic_store_n(&s_slots[i].stop_requested, true,
                                         __ATOMIC_RELEASE);
                    }
                }
                xSemaphoreGive(s_lock);
            }
            frame.type = HTTPD_WS_TYPE_CLOSE;
            frame.final = true;
            frame.fragmented = false;
            frame.len = payload_len;
            frame.payload = payload_len > 0 ? scratch : NULL;
            (void)httpd_ws_send_frame(req, &frame);
            (void)httpd_sess_trigger_close(req->handle, fd);
            return ESP_OK;
        }
        return ESP_OK;
    }

    if (s_lock == NULL) {
        (void)web_audio_stream_init();
    }

    char query[192] = {0};
    bool has_query = httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK;
    char fmt[16] = {0};
    char query_token[AUTH_MANAGER_TOKEN_HEX_LEN + 1] = {0};
    if (has_query) {
        (void)httpd_query_key_value(query, "fmt", fmt, sizeof(fmt));
        (void)httpd_query_key_value(query, "token", query_token, sizeof(query_token));
    }

    int fd = httpd_req_to_sockfd(req);
    bool is_ws = httpd_ws_get_fd_info(req->handle, fd) == HTTPD_WS_CLIENT_WEBSOCKET;

    if (!request_authorized(req, query_token)) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_rejected_auth++;
        xSemaphoreGive(s_lock);
        ESP_LOGW(TAG, "ws audio rejected: auth required fd=%d", fd);
        if (is_ws) {
            reject_after_upgrade(req, 1008);
            return ESP_OK;
        }
        plain_http_error(req, "401 Unauthorized", "auth_required");
        return ESP_OK;
    }

    web_audio_codec_t codec = WEB_AUDIO_CODEC_ADPCM;
    if (!parse_codec(fmt, &codec)) {
        ESP_LOGW(TAG, "ws audio rejected: invalid fmt=%s", fmt);
        if (is_ws) {
            reject_after_upgrade(req, 1008);
            return ESP_OK;
        }
        plain_http_error(req, "400 Bad Request", "invalid_fmt");
        return ESP_OK;
    }

    if (!is_ws) {
        // A plain HTTP probe can report capacity/availability cleanly and gets
        // a real HTTP status code without ever upgrading to WebSocket.
        bool available = audio_fanout_get_bus() != NULL;
        bool full = true;
        if (s_lock != NULL) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            full = true;
            for (size_t i = 0; i < WEB_AUDIO_MAX_CLIENTS; i++) {
                if (!s_slots[i].used) {
                    full = false;
                    break;
                }
            }
            if (full) {
                s_rejected_capacity++;
            }
            xSemaphoreGive(s_lock);
        }
        if (!available) {
            plain_http_error(req, "503 Service Unavailable", "audio_bus_unavailable");
            return ESP_OK;
        }
        if (full) {
            httpd_resp_set_hdr(req, "Retry-After", "2");
            plain_http_error(req, "503 Service Unavailable", "too_many_streams");
            return ESP_OK;
        }
        plain_http_error(req, "426 Upgrade Required", "websocket_upgrade_required");
        return ESP_OK;
    }

    esp_err_t err = start_stream_client(req, codec);
    if (err == ESP_ERR_NOT_FOUND) {
        ESP_LOGW(TAG, "ws audio rejected: fanout bus unavailable");
        reject_after_upgrade(req, 1013);
        return ESP_OK;
    }
    if (err == ESP_ERR_NO_MEM || err == ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "ws audio rejected: capacity full, shutting down, or out of memory");
        reject_after_upgrade(req, 1013);
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ws audio start failed: %s", esp_err_to_name(err));
        reject_after_upgrade(req, 1011);
        return ESP_OK;
    }
    return ESP_OK;
}

void web_audio_stream_get_diagnostics(web_audio_diag_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (s_lock == NULL) {
        return;
    }
    audio_fanout_t *bus = audio_fanout_get_bus();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    out->total_clients_served = s_total_clients_served;
    out->rejected_capacity = s_rejected_capacity;
    out->rejected_auth = s_rejected_auth;
    out->kicked_clients = s_policy.kicked_count;
    for (size_t i = 0; i < WEB_AUDIO_MAX_CLIENTS; i++) {
        web_audio_client_diag_t *diag = &out->clients[i];
        web_audio_slot_t *slot = &s_slots[i];
        diag->slot = (uint8_t)i;
        if (!slot->used) {
            continue;
        }
        diag->active = web_audio_kick_policy_is_active(&s_policy, slot->session_id);
        if (diag->active) {
            out->active_count++;
        }
        snprintf(diag->codec, sizeof(diag->codec), "%s", codec_name(slot->codec));
        diag->seq = slot->seq;
        diag->frames_sent = slot->frames_sent;
        diag->bytes_sent = slot->bytes_sent;
        diag->send_errors = slot->send_errors;
        if (bus != NULL && slot->consumer_id != WEB_AUDIO_UNUSED_CONSUMER) {
            audio_fanout_consumer_stats_t cs;
            if (audio_fanout_get_consumer_stats(bus, slot->consumer_id, &cs)) {
                diag->read_frames = cs.read_frames;
                diag->dropped_frames = cs.dropped_frames;
                diag->overrun_events = cs.overrun_events;
                diag->buffered_frames = cs.buffered_frames;
            }
        }
    }
    xSemaphoreGive(s_lock);
}

void web_audio_stream_stop_all(void)
{
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_stopping = true;
    for (size_t i = 0; i < WEB_AUDIO_MAX_CLIENTS; i++) {
        if (s_slots[i].used) {
            __atomic_store_n(&s_slots[i].stop_requested, true, __ATOMIC_RELEASE);
        }
    }
    xSemaphoreGive(s_lock);

    int64_t deadline_us = esp_timer_get_time() + 5000000LL;
    while (esp_timer_get_time() < deadline_us) {
        bool any = false;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        for (size_t i = 0; i < WEB_AUDIO_MAX_CLIENTS; i++) {
            if (s_slots[i].used) {
                any = true;
                break;
            }
        }
        xSemaphoreGive(s_lock);
        if (!any) {
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    ESP_LOGW(TAG, "timed out waiting for web audio stream tasks to stop");
}
#endif
