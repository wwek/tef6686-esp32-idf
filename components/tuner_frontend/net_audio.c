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
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "lwip/sockets.h"
#include "netdb.h"
#include <string.h>
#include <math.h>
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
#define NA_RING_SIZE           (NA_PAYLOAD_BYTES * 40)   // ~200ms buffer
#define NA_RING_TRIGGER        1   // read as soon as any byte is available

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

// Test-tone mode: bypass the tuner ring and emit a multi-stage calibration
// signal so the RTP chain can be verified without an FM station.
static volatile bool s_test_tone;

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

// ---- Test tone generator ----------------------------------------------
// Test tone: a gentle chord melody (C-major I-V-vi-IV progression) so the RTP
// chain can be verified without an FM station and without the harshness of a
// bare sine. Each chord plays 2 s; one cycle = 8 s. Three sine voices (root,
// third, fifth) are summed into a stereo pair with a slight stereo spread and
// an attack/release envelope at chord boundaries to avoid clicks.
//
// Chords (frequencies in Hz):
//   C  : C4 E4 G4   262 330 392
//   G  : G3 B3 D4   196 247 294
//   Am : A3 C4 E4   220 262 330
//   F  : F3 A3 C4   175 220 262
//
// Pure integer math in the real-time path: phase is a 32-bit accumulator,
// frequency is a per-sample phase step = freq * 2^32 / sample_rate.

#define NA_TONE_LUT_SIZE   512
#define NA_TONE_CHORD_SAMPLES  (NA_SAMPLE_RATE * 2)  // 2s per chord
#define NA_TONE_CHORDS      4
#define NA_TONE_VOICES      3
#define NA_TONE_VOICE_AMP   5500  // per-voice; 3 voices sum to ~ -6 dBFS peak

static int16_t s_tone_lut[NA_TONE_LUT_SIZE];
static bool s_tone_lut_ready;

#define TONE_STEP(freq)  ((uint32_t)((uint64_t)(freq) * (1ULL << 32) / NA_SAMPLE_RATE))

// Chord table: [chord][voice] -> phase step.
static const uint32_t s_chord_steps[NA_TONE_CHORDS][NA_TONE_VOICES] = {
    { TONE_STEP(262), TONE_STEP(330), TONE_STEP(392) },  // C
    { TONE_STEP(196), TONE_STEP(247), TONE_STEP(294) },  // G
    { TONE_STEP(220), TONE_STEP(262), TONE_STEP(330) },  // Am
    { TONE_STEP(175), TONE_STEP(220), TONE_STEP(262) },  // F
};

static void tone_lut_init(void)
{
    if (s_tone_lut_ready) return;
    for (int i = 0; i < NA_TONE_LUT_SIZE; i++) {
        double a = sin(2.0 * M_PI * i / NA_TONE_LUT_SIZE);
        s_tone_lut[i] = (int16_t)(a * NA_TONE_VOICE_AMP);
    }
    s_tone_lut_ready = true;
}

static inline int16_t tone_sine(uint32_t phase)
{
    uint32_t idx = phase >> (32 - 9);   // top 9 bits -> 512-entry LUT
    return s_tone_lut[idx & (NA_TONE_LUT_SIZE - 1)];
}

// Three phase accumulators, one per voice.
static uint32_t s_tone_phase[NA_TONE_VOICES];
// Sample-frame index into the melody; reset by set_test_tone so each trigger
// starts from the top.
static uint32_t s_tone_frame_idx;

static void tone_fill_payload(int16_t *out, uint32_t frame_idx)
{
    uint32_t chord = (frame_idx / NA_TONE_CHORD_SAMPLES) % NA_TONE_CHORDS;
    uint32_t in_chord = frame_idx % NA_TONE_CHORD_SAMPLES;
    const uint32_t *steps = s_chord_steps[chord];

    // Envelope: 20 ms attack at the start, 60 ms release at the end of each
    // chord so transitions are click-free. Linear in Q15.
    const uint32_t attack = NA_SAMPLE_RATE / 50;   // 20 ms
    const uint32_t release = NA_SAMPLE_RATE * 3 / 50;  // 60 ms
    const uint32_t chord_end = NA_TONE_CHORD_SAMPLES;

    for (int i = 0; i < NA_FRAMES_PER_PACKET; i++) {
        uint32_t pos = in_chord + i;

        // Sum the three voices.
        int32_t sum = 0;
        for (int v = 0; v < NA_TONE_VOICES; v++) {
            sum += tone_sine(s_tone_phase[v]);
            s_tone_phase[v] += steps[v];
        }
        // Slight stereo spread: voice 0 (root) center, voice 1 left, voice 2
        // right, gives a subtle wide feel on headphones.
        int32_t center = sum / 3;
        int32_t left  = center + (tone_sine(s_tone_phase[1] - steps[1]) / 6);
        int32_t right = center + (tone_sine(s_tone_phase[2] - steps[2]) / 6);

        // Apply envelope (Q15 gain, 0..32768).
        uint32_t env = 32768;
        if (pos < attack) {
            env = (pos * 32768U) / attack;
        } else if (pos > chord_end - release) {
            uint32_t rem = chord_end - pos;
            env = (rem * 32768U) / release;
        }
        left  = (left  * (int32_t)env) >> 15;
        right = (right * (int32_t)env) >> 15;

        out[i * 2]     = (int16_t)left;
        out[i * 2 + 1] = (int16_t)right;
    }
}




static void rtp_tx_task(void *arg)
{
    (void)arg;
    uint8_t packet[NA_PACKET_BYTES];
    uint8_t *payload = packet + NA_RTP_HEADER_BYTES;

    ESP_LOGI(TAG, "RTP tx task started -> %s (test_tone=%d)", s_peer_str, s_test_tone ? 1 : 0);

    if (s_test_tone) {
        tone_lut_init();
    }

    // Absolute-time pacing: each packet is due 5ms after the previous one
    // (5000us = 240 frames @ 48kHz). We compute the next due time from the
    // monotonic clock and sleep until then. This compensates for sendto()
    // jitter — if one packet takes 7ms, the next delay is 3ms, keeping the
    // average rate at exactly 200 pkt/s with minimal per-packet deviation.
    const int64_t PKT_PERIOD_US = 1000000LL * NA_FRAMES_PER_PACKET / NA_SAMPLE_RATE;
    int64_t next_send_us = esp_timer_get_time() + PKT_PERIOD_US;

    while (s_running) {
        // Sleep until the next scheduled send time.
        int64_t now = esp_timer_get_time();
        int64_t delay_us = next_send_us - now;
        if (delay_us > 1000) {
            vTaskDelay(pdMS_TO_TICKS(delay_us / 1000));
        } else if (delay_us < -PKT_PERIOD_US) {
            // Fell behind by more than one period (e.g. long sendto stall):
            // reset the schedule to avoid a burst catch-up.
            next_send_us = now;
        }
        next_send_us += PKT_PERIOD_US;

        if (s_test_tone) {
            // Auto-stop after one full 8-second melody cycle (4 chords x 2s).
            const uint32_t tone_total = NA_TONE_CHORD_SAMPLES * NA_TONE_CHORDS;
            if (s_tone_frame_idx >= tone_total) {
                s_test_tone = false;
                ESP_LOGI(TAG, "test tone cycle complete, stopping");
                continue;  // fall through to normal tuner-audio mode
            }
            // Generate a fixed-rate test tone regardless of tuner audio.
            tone_fill_payload((int16_t *)payload, s_tone_frame_idx);
            s_tone_frame_idx += NA_FRAMES_PER_PACKET;
            swap_to_be16(payload, NA_PAYLOAD_BYTES);
            build_rtp_header(packet);
            int n = sendto(s_sock, packet, NA_PACKET_BYTES, 0,
                           (struct sockaddr *)&s_peer_addr, sizeof(s_peer_addr));
            if (n < 0) {
                s_send_errors++;
                if ((s_send_errors & 0x3F) == 1) {
                    ESP_LOGW(TAG, "sendto errno=%d", errno);
                }
            } else {
                s_packets_sent++;
            }
            continue;
        }

        // Normal mode: accumulate tuner audio from the ring into a packet
        // buffer. audio_task feeds the ring in small chunks; we drain whatever
        // is available each tick and emit an RTP packet once a full 960-byte
        // payload is assembled. If the ring is empty we still send a silence
        // packet so the RTP timeline stays continuous for receivers.
        static int16_t accum[NA_FRAMES_PER_PACKET * NA_CHANNELS];
        static size_t accum_fill;

        size_t got = xStreamBufferReceive(s_ring,
                                          (uint8_t *)accum + accum_fill,
                                          NA_PAYLOAD_BYTES - accum_fill,
                                          0);
        accum_fill += got;

        if (accum_fill >= NA_PAYLOAD_BYTES) {
            swap_to_be16((uint8_t *)accum, NA_PAYLOAD_BYTES);
            memcpy(payload, accum, NA_PAYLOAD_BYTES);
            accum_fill = 0;
        } else {
            // Not enough real audio yet: send whatever we have (padded with
            // silence) so the receiver doesn't gap. Timestamp still advances.
            memset(payload, 0, NA_PAYLOAD_BYTES);
            memcpy(payload, accum, accum_fill);
            accum_fill = 0;
        }

        build_rtp_header(packet);
        int n = sendto(s_sock, packet, NA_PACKET_BYTES, 0,
                       (struct sockaddr *)&s_peer_addr, sizeof(s_peer_addr));
        if (n < 0) {
            s_send_errors++;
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

static bool net_audio_dest_ipv4_allowed(uint32_t ipv4_host_order)
{
    // Block 0.0.0.0, limited broadcast (255.255.255.255), multicast (224.0.0.0/4),
    // reserved (240.0.0.0/4), and /24 directed broadcast (x.x.x.255).
    if (ipv4_host_order == 0x00000000U || ipv4_host_order == 0xFFFFFFFFU) {
        return false;
    }
    if ((ipv4_host_order & 0xF0000000U) == 0xE0000000U ||
        (ipv4_host_order & 0xF0000000U) == 0xF0000000U) {
        return false;
    }
    if ((ipv4_host_order & 0x000000FFU) == 0x000000FFU) {
        return false;
    }
    return true;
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
    uint32_t dest_ip_host = ntohl(s_peer_addr.sin_addr.s_addr);
    if (!net_audio_dest_ipv4_allowed(dest_ip_host)) {
        snprintf(s_last_error, sizeof(s_last_error), "blocked dest ip");
        ESP_LOGW(TAG, "rejected unsafe RTP destination %s", inet_ntoa(s_peer_addr.sin_addr));
        return ESP_ERR_INVALID_ARG;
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

    // rtp_tx_task only does buffer math + sendto (no flash/NVS), so its stack
    // is safe on PSRAM. Internal DRAM is too scarce (~13KB free) to host a 6KB
    // task stack alongside the audio/Wi-Fi/BLE tasks.
    if (xTaskCreateWithCaps(rtp_tx_task, "rtp_tx",
                            CONFIG_NET_AUDIO_TASK_STACK, NULL,
                            CONFIG_NET_AUDIO_TASK_PRIO, &s_task,
                            MALLOC_CAP_SPIRAM) != pdPASS) {
        s_running = false;
        audio_unregister_data_cb(net_audio_on_data);
        close(s_sock);
        s_sock = -1;
        ESP_LOGE(TAG, "failed to spawn rtp_tx task");
        snprintf(s_last_error, sizeof(s_last_error), "task spawn");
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

bool net_audio_set_test_tone(bool enabled)
{
    if (enabled) {
        tone_lut_init();
        // Reset melody to the top so each trigger plays from the start.
        s_tone_frame_idx = 0;
        for (int v = 0; v < NA_TONE_VOICES; v++) {
            s_tone_phase[v] = 0;
        }
    }
    s_test_tone = enabled;
    ESP_LOGI(TAG, "test tone %s", enabled ? "ON" : "OFF");
    return s_test_tone;
}

bool net_audio_test_tone_enabled(void)
{
    return s_test_tone;
}

void net_audio_get_diagnostics(net_audio_diagnostics_t *diag)
{
    if (!diag) return;
    diag->running = s_running;
    diag->test_tone = s_test_tone;
    diag->packets_sent = s_packets_sent;
    diag->send_errors = s_send_errors;
    diag->ring_drops = s_ring_drops;
    diag->ring_high_watermark = s_ring_high_watermark;
    snprintf(diag->last_peer, sizeof(diag->last_peer), "%s", s_peer_str);
    snprintf(diag->last_error, sizeof(diag->last_error), "%s", s_last_error);
}
