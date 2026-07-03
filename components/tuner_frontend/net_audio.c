// Network audio (RTP/UDP L16 48k stereo) sender.
// See docs/rtp-udp-network-audio-design.md for the full design.
//
// audio_task (core 1) calls the registered consumer for every I2S frame. The
// consumer converts to S16LE and writes into a stream buffer with timeout=0
// (drop on overflow). rtp_tx_task drains the buffer in 960-byte chunks (one
// 5ms L16 stereo packet), builds an RTP header, swaps to big-endian and sends
// UDP. Neither the socket nor the buffer can block the audio/USB path.

#include "net_audio.h"
#include "audio.h"
#include "audio_profile.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "lwip/sockets.h"
#include "netdb.h"
#include <string.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define TAG "net_audio"

#ifndef CONFIG_NET_AUDIO_TASK_STACK
#define CONFIG_NET_AUDIO_TASK_STACK 6144
#endif
#ifndef CONFIG_NET_AUDIO_TASK_PRIO
#define CONFIG_NET_AUDIO_TASK_PRIO 3
#endif

// RTP L16/48000/2, 5ms: 240 frames * 2ch * 2 bytes = 960 bytes payload.
#define NA_FRAMES_PER_PACKET   240
#define NA_CHANNELS            2
#define NA_PAYLOAD_BYTES       (NA_FRAMES_PER_PACKET * NA_CHANNELS * 2)
#define NA_RTP_HEADER_BYTES    12
#define NA_PACKET_BYTES        (NA_RTP_HEADER_BYTES + NA_PAYLOAD_BYTES)

// Ring: ~10 packets worth of S16LE = ~9.6KB. Caps latency and memory.
#define NA_RING_SIZE           (NA_PAYLOAD_BYTES * 10)
#define NA_RING_TRIGGER        (NA_PAYLOAD_BYTES)

#define NA_SAMPLE_RATE         48000
#define NA_RTP_PAYLOAD_TYPE    96

static TaskHandle_t s_task;
static volatile bool s_running;
static StreamBufferHandle_t s_ring;

static int s_sock = -1;
static struct sockaddr_in s_peer_addr;

static char s_peer_str[48];

// RTP state
static uint16_t s_seq;
static uint32_t s_ts;
static uint32_t s_ssrc;

// Diagnostics (atomically read; single writer per counter mostly)
static volatile uint32_t s_packets_sent;
static volatile uint32_t s_send_errors;
static volatile uint32_t s_ring_drops;
static volatile uint32_t s_ring_high_watermark;
static char s_last_error[32];

// ---- RTP header builder ------------------------------------------------

static void build_rtp_header(uint8_t *h)
{
    // V=2, P=0, X=0, CC=0 -> 0x80; M=0; PT=96
    h[0] = 0x80;
    h[1] = NA_RTP_PAYLOAD_TYPE & 0x7F;
    h[2] = (s_seq >> 8) & 0xFF;
    h[3] = s_seq & 0xFF;
    s_seq++;
    h[4] = (s_ts >> 24) & 0xFF;
    h[5] = (s_ts >> 16) & 0xFF;
    h[6] = (s_ts >> 8) & 0xFF;
    h[7] = s_ts & 0xFF;
    s_ts += NA_FRAMES_PER_PACKET;
    h[8]  = (s_ssrc >> 24) & 0xFF;
    h[9]  = (s_ssrc >> 16) & 0xFF;
    h[10] = (s_ssrc >> 8) & 0xFF;
    h[11] = s_ssrc & 0xFF;
}

// Swap S16LE -> L16 big-endian in place.
static void swap_to_be16(uint8_t *p, size_t bytes)
{
    for (size_t i = 0; i < bytes; i += 2) {
        uint8_t t = p[i];
        p[i] = p[i + 1];
        p[i + 1] = t;
    }
}

// ---- Sender task -------------------------------------------------------

static void rtp_tx_task(void *arg)
{
    (void)arg;
    uint8_t packet[NA_PACKET_BYTES];
    uint8_t *payload = packet + NA_RTP_HEADER_BYTES;

    ESP_LOGI(TAG, "RTP tx task started -> %s", s_peer_str);

    while (s_running) {
        size_t got = xStreamBufferReceive(s_ring, payload, NA_PAYLOAD_BYTES,
                                          pdMS_TO_TICKS(200));
        if (!s_running) {
            break;
        }
        if (got == 0) {
            continue;  // no audio (e.g. tuner muted / USB not streaming)
        }
        if (got < NA_PAYLOAD_BYTES) {
            // Partial frame: pad with silence so receivers stay synced.
            memset(payload + got, 0, NA_PAYLOAD_BYTES - got);
        }

        swap_to_be16(payload, NA_PAYLOAD_BYTES);
        build_rtp_header(packet);

        int n = sendto(s_sock, packet, NA_PACKET_BYTES, 0,
                       (struct sockaddr *)&s_peer_addr, sizeof(s_peer_addr));
        if (n < 0) {
            s_send_errors++;
            // Avoid logging on every packet for transient Wi-Fi hiccups.
            if ((s_send_errors & 0x3F) == 1) {
                ESP_LOGW(TAG, "sendto errno=%d", errno);
            }
        } else {
            s_packets_sent++;
        }
    }

    // Task owns the socket lifetime: close it here so sendto never races a
    // close from net_audio_stop().
    if (s_sock >= 0) {
        close(s_sock);
        s_sock = -1;
    }

    ESP_LOGI(TAG, "RTP tx task stopped");
    // Self-delete; net_audio_stop() clears s_task after waiting for our exit.
    TaskHandle_t self = xTaskGetCurrentTaskHandle();
    s_task = NULL;
    vTaskDelete(self);
}

// ---- Audio consumer callback -------------------------------------------

// Worst-case I2S frame at 48k stereo 32-bit, 8 DMA descriptors of ~192 bytes:
// a single callback never exceeds this. Using a fixed-size scratch (not a VLA)
// keeps the audio_task stack usage bounded and predictable.
#define NA_MAX_FRAME_SAMPLES  (1024)

// Called on audio_task (core 1) for every I2S frame. Converts raw I2S to S16LE
// and pushes into the ring with zero timeout (drop on overflow). Must never
// block or touch the socket.
static void net_audio_on_data(const uint8_t *data, size_t len, void *ctx)
{
    (void)ctx;
    if (!s_running || !s_ring) return;

    // Convert raw I2S to S16LE inline. Source bit depth comes from the active
    // audio profile.
    const audio_profile_config_t *prof = audio_profile_get_active();
    int src_bits = prof->i2s_bits_per_sample;

    size_t samples = len / (src_bits / 8);
    if (samples > NA_MAX_FRAME_SAMPLES) {
        samples = NA_MAX_FRAME_SAMPLES;  // defensive: never overflow scratch
    }
    size_t out_bytes = samples * 2;
    static int16_t s16[NA_MAX_FRAME_SAMPLES];  // file-scope static, not stack

    if (src_bits == 16) {
        memcpy(s16, data, out_bytes);
    } else if (src_bits == 32) {
        const int32_t *src = (const int32_t *)data;
        for (size_t i = 0; i < samples; i++) {
            // Same high-16 truncation as audio_convert_i2s_to_usb, no gain/EQ.
            int32_t v = (int32_t)((int64_t)src[i] / 65536);
            s16[i] = (int16_t)v;
        }
    } else if (src_bits == 24) {
        // 24-bit packed little-endian: 3 bytes per sample.
        for (size_t i = 0; i < samples; i++) {
            int32_t v = (int32_t)((uint32_t)data[i*3]
                                  | ((uint32_t)data[i*3+1] << 8)
                                  | ((uint32_t)(int8_t)data[i*3+2] << 16));
            v = v / 256;
            s16[i] = (int16_t)v;
        }
    } else {
        return;  // unsupported bit depth, drop silently
    }

    // Track high watermark (bytes currently queued).
    size_t used = NA_RING_SIZE - xStreamBufferSpacesAvailable(s_ring);
    if (used > s_ring_high_watermark) {
        s_ring_high_watermark = used;
    }

    size_t wrote = xStreamBufferSend(s_ring, s16, out_bytes, 0);
    if (wrote < out_bytes) {
        s_ring_drops++;
    }
}

// ---- Lifecycle ---------------------------------------------------------

esp_err_t net_audio_start(const char *host, uint16_t port)
{
    if (host == NULL || host[0] == '\0' || port == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    // Already running to the same peer: nothing to do.
    if (s_running && s_peer_str[0] != '\0') {
        char existing[48];
        snprintf(existing, sizeof(existing), "%s:%u", host, (unsigned)port);
        if (strcmp(existing, s_peer_str) == 0) {
            return ESP_OK;
        }
    }

    // Stop any existing stream first.
    if (s_running) {
        net_audio_stop();
    }
    memset(&s_peer_addr, 0, sizeof(s_peer_addr));
    s_peer_addr.sin_family = AF_INET;
    s_peer_addr.sin_port = htons(port);
    if (inet_aton(host, &s_peer_addr.sin_addr) == 0) {
        struct hostent *he = gethostbyname(host);
        if (he == NULL || he->h_addr_list[0] == NULL) {
            snprintf(s_last_error, sizeof(s_last_error), "resolve failed");
            ESP_LOGW(TAG, "failed to resolve %s", host);
            return ESP_ERR_NOT_FOUND;
        }
        s_peer_addr.sin_addr.s_addr = *(uint32_t *)he->h_addr_list[0];
    }
    snprintf(s_peer_str, sizeof(s_peer_str), "%s:%u",
             inet_ntoa(s_peer_addr.sin_addr), (unsigned)port);

    // Create UDP socket.
    s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_sock < 0) {
        snprintf(s_last_error, sizeof(s_last_error), "socket errno=%d", errno);
        ESP_LOGE(TAG, "socket failed: errno=%d", errno);
        return ESP_FAIL;
    }

    // Create the ring if it does not exist yet. The audio ring lives in PSRAM:
    // it is bulk audio data (not on the call stack, never touched during flash
    // ops), and internal DRAM is too scarce after Wi-Fi/BLE init to host ~10KB.
    if (!s_ring) {
        s_ring = xStreamBufferCreateWithCaps(NA_RING_SIZE, NA_RING_TRIGGER,
                                             MALLOC_CAP_SPIRAM);
        if (!s_ring) {
            snprintf(s_last_error, sizeof(s_last_error), "ring alloc");
            close(s_sock);
            s_sock = -1;
            return ESP_ERR_NO_MEM;
        }
    } else {
        xStreamBufferReset(s_ring);
    }

    // Reset RTP state and diagnostics.
    s_seq = (uint16_t)(esp_random() & 0xFFFF);
    s_ts = esp_random();
    s_ssrc = esp_random();
    s_packets_sent = 0;
    s_send_errors = 0;
    s_ring_drops = 0;
    s_ring_high_watermark = 0;
    s_last_error[0] = '\0';

    s_running = true;

    // Register as an audio consumer so audio_task feeds the ring.
    audio_register_data_cb(net_audio_on_data, NULL);

    // Stack in internal DRAM: this task does not do flash ops, but we keep it
    // internal for determinism (audio path should not touch PSRAM latency).
    if (xTaskCreate(rtp_tx_task, "rtp_tx",
                    CONFIG_NET_AUDIO_TASK_STACK, NULL,
                    CONFIG_NET_AUDIO_TASK_PRIO, &s_task) != pdPASS) {
        s_running = false;
        audio_unregister_data_cb(net_audio_on_data);
        close(s_sock);
        s_sock = -1;
        ESP_LOGE(TAG, "failed to spawn rtp_tx task");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "started -> %s (PT=%d L16/%d/%d)",
             s_peer_str, NA_RTP_PAYLOAD_TYPE, NA_SAMPLE_RATE, NA_CHANNELS);
    return ESP_OK;
}

esp_err_t net_audio_stop(void)
{
    if (!s_running) {
        return ESP_OK;
    }
    s_running = false;
    audio_unregister_data_cb(net_audio_on_data);

    // Wait for rtp_tx_task to exit. It closes the socket itself before
    // self-deleting and clears s_task, so we just poll for s_task == NULL.
    // The task blocks up to 200ms in xStreamBufferReceive, hence the budget.
    for (int i = 0; i < 30 && s_task != NULL; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    s_task = NULL;

    // Defensive: if the task never ran or crashed, ensure socket is closed.
    if (s_sock >= 0) {
        close(s_sock);
        s_sock = -1;
    }
    // Keep the ring allocated for a fast restart.
    ESP_LOGI(TAG, "stopped");
    return ESP_OK;
}

bool net_audio_is_running(void)
{
    return s_running;
}

void net_audio_get_diagnostics(net_audio_diagnostics_t *diag)
{
    if (!diag) return;
    diag->running = s_running;
    diag->packets_sent = s_packets_sent;
    diag->send_errors = s_send_errors;
    diag->ring_drops = s_ring_drops;
    diag->ring_high_watermark = s_ring_high_watermark;
    snprintf(diag->last_peer, sizeof(diag->last_peer), "%s", s_peer_str);
    snprintf(diag->last_error, sizeof(diag->last_error), "%s", s_last_error);
}
