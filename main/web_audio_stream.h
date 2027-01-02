#pragma once

#include "esp_err.h"
#include "esp_http_server.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// 2 个槽位 = 1 路当前活跃会话 + 1 路被新连接踢旧、正在异步收尾的旧会话；
// 任一时刻最多只有 1 路活跃（由 web_audio_kick_policy 保证）。
#define WEB_AUDIO_MAX_CLIENTS 2U
#define WEB_AUDIO_PCM_CHUNK_FRAMES 480U
#define WEB_AUDIO_PACKET_HEADER_BYTES 8U
#define WEB_AUDIO_PACKET_MAGIC 0x54U

typedef enum {
    WEB_AUDIO_CODEC_PCM = 0,
    WEB_AUDIO_CODEC_ADPCM = 1,
} web_audio_codec_t;

typedef struct {
    bool active;
    uint8_t slot;
    char codec[8];
    uint16_t seq;
    uint64_t frames_sent;
    uint64_t bytes_sent;
    uint32_t send_errors;
    uint64_t read_frames;
    uint64_t dropped_frames;
    uint64_t overrun_events;
    size_t buffered_frames;
} web_audio_client_diag_t;

typedef struct {
    uint32_t active_count;
    uint32_t total_clients_served;
    uint32_t rejected_capacity;
    uint32_t rejected_auth;
    uint32_t kicked_clients; // 新连踢旧累计次数
    web_audio_client_diag_t clients[WEB_AUDIO_MAX_CLIENTS];
} web_audio_diag_t;

// Create the client-slot mutex once. Safe to call on every web server start.
esp_err_t web_audio_stream_init(void);
// URI handler for /ws/audio?fmt=pcm|adpcm(&token=<session token>).
// 省略 fmt 默认 adpcm；无损音频显式传 fmt=pcm。
// Register with .is_websocket = true under CONFIG_HTTPD_WS_SUPPORT.
esp_err_t web_audio_stream_handler(httpd_req_t *req);
void web_audio_stream_get_diagnostics(web_audio_diag_t *out);
// Signal all sender tasks to stop and wait briefly for their cleanup.
void web_audio_stream_stop_all(void);
