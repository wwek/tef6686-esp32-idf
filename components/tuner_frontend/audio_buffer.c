#include "audio_buffer.h"

#include "audio_profile.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/ringbuf.h"
#include <inttypes.h>
#include <string.h>

static const char *TAG = "audio_buffer";

#define AUDIO_BUFFER_CHANNEL_COUNT 2
#define AUDIO_BUFFER_FRAME_SAMPLES (((AUDIO_PROFILE_FIXED_SAMPLE_RATE) + 999) / 1000)
#define AUDIO_BUFFER_MAX_FRAME_BYTES (AUDIO_BUFFER_FRAME_SAMPLES * AUDIO_BUFFER_CHANNEL_COUNT * AUDIO_PROFILE_MAX_USB_BYTES_PER_SAMPLE)
#define AUDIO_BUFFER_RING_BYTES (32 * 1024)
#define AUDIO_BUFFER_CAPACITY_FRAMES 32
#define AUDIO_BUFFER_TARGET_FRAMES 12

static RingbufHandle_t s_ring_buf;
static size_t s_frame_bytes;
static size_t s_queued_bytes;
static bool s_ready;
static uint32_t s_drop_count;
static uint32_t s_underflow_count;
static uint32_t s_invalid_frame_count;
static uint32_t s_oversize_pop_count;
static uint8_t s_silence_frame[AUDIO_BUFFER_MAX_FRAME_BYTES];

static size_t audio_buffer_fill_frames(void)
{
    if (s_frame_bytes == 0) {
        return 0;
    }
    return s_queued_bytes / s_frame_bytes;
}

static void audio_buffer_copy_silence(uint8_t *out, size_t out_cap, size_t *out_len)
{
    if (!out || !out_len || s_frame_bytes == 0 || out_cap < s_frame_bytes) {
        return;
    }

    memcpy(out, s_silence_frame, s_frame_bytes);
    *out_len = s_frame_bytes;
}

static bool audio_buffer_drop_oldest(void)
{
    size_t dropped_size = 0;
    void *dropped = xRingbufferReceive(s_ring_buf, &dropped_size, 0);
    if (!dropped) {
        return false;
    }

    vRingbufferReturnItem(s_ring_buf, dropped);
    if (s_queued_bytes >= dropped_size) {
        s_queued_bytes -= dropped_size;
    } else {
        s_queued_bytes = 0;
    }

    s_drop_count++;
    if (s_drop_count == 1 || (s_drop_count % 128) == 0) {
        ESP_LOGW(TAG,
                 "dropped old frame: count=%" PRIu32 " last_drop=%u queued=%u capacity=%u",
                 s_drop_count,
                 (unsigned)dropped_size,
                 (unsigned)s_queued_bytes,
                 (unsigned)AUDIO_BUFFER_RING_BYTES);
    }
    return true;
}

static bool audio_buffer_is_valid_frame_len(size_t len)
{
    return s_frame_bytes != 0 && len == s_frame_bytes;
}

static bool audio_buffer_send_raw(const uint8_t *data, size_t len)
{
    BaseType_t wr = xRingbufferSend(s_ring_buf, data, len, 0);
    if (wr == pdTRUE) {
        s_queued_bytes += len;
        return true;
    }
    return false;
}

esp_err_t audio_buffer_init(size_t frame_bytes, int bits_per_sample)
{
    if (frame_bytes == 0 || frame_bytes > AUDIO_BUFFER_MAX_FRAME_BYTES ||
        (bits_per_sample != 16 && bits_per_sample != 24 && bits_per_sample != 32)) {
        return ESP_ERR_INVALID_ARG;
    }

    audio_buffer_deinit();

    s_ring_buf = xRingbufferCreateWithCaps(
        AUDIO_BUFFER_RING_BYTES,
        RINGBUF_TYPE_NOSPLIT,
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT
    );
    if (!s_ring_buf) {
        ESP_LOGE(TAG, "failed to create internal ring buffer");
        return ESP_ERR_NO_MEM;
    }

    s_frame_bytes = frame_bytes;
    memset(s_silence_frame, 0, sizeof(s_silence_frame));
    audio_buffer_reset();
    return ESP_OK;
}

void audio_buffer_deinit(void)
{
    if (s_ring_buf) {
        vRingbufferDeleteWithCaps(s_ring_buf);
        s_ring_buf = NULL;
    }

    s_frame_bytes = 0;
    s_queued_bytes = 0;
    s_ready = false;
    s_drop_count = 0;
    s_underflow_count = 0;
    s_invalid_frame_count = 0;
    s_oversize_pop_count = 0;
}

void audio_buffer_reset(void)
{
    if (!s_ring_buf) {
        s_queued_bytes = 0;
        s_ready = false;
        s_drop_count = 0;
        s_underflow_count = 0;
        s_invalid_frame_count = 0;
        s_oversize_pop_count = 0;
        return;
    }

    while (true) {
        size_t item_size = 0;
        void *item = xRingbufferReceive(s_ring_buf, &item_size, 0);
        if (!item) {
            break;
        }
        vRingbufferReturnItem(s_ring_buf, item);
    }

    s_queued_bytes = 0;
    s_ready = false;
    s_drop_count = 0;
    s_underflow_count = 0;
    s_invalid_frame_count = 0;
    s_oversize_pop_count = 0;
}

bool audio_buffer_push_frame(const uint8_t *data, size_t len)
{
    if (!s_ring_buf || !data || len == 0) {
        return false;
    }
    if (!audio_buffer_is_valid_frame_len(len)) {
        s_invalid_frame_count++;
        if (s_invalid_frame_count == 1 || (s_invalid_frame_count % 128) == 0) {
            ESP_LOGW(TAG,
                     "rejected non-frame audio chunk: count=%" PRIu32 " len=%u frame=%u queued=%u",
                     s_invalid_frame_count,
                     (unsigned)len,
                     (unsigned)s_frame_bytes,
                     (unsigned)s_queued_bytes);
        }
        return false;
    }

    while (audio_buffer_fill_frames() >= AUDIO_BUFFER_CAPACITY_FRAMES) {
        if (!audio_buffer_drop_oldest()) {
            break;
        }
    }

    if (audio_buffer_send_raw(data, len)) {
        if (!s_ready && audio_buffer_fill_frames() >= AUDIO_BUFFER_TARGET_FRAMES) {
            s_ready = true;
        }
        return true;
    }

    (void)audio_buffer_drop_oldest();

    if (audio_buffer_send_raw(data, len)) {
        if (!s_ready && audio_buffer_fill_frames() >= AUDIO_BUFFER_TARGET_FRAMES) {
            s_ready = true;
        }
        return true;
    }

    ESP_LOGW(TAG, "write failed after drop: len=%u queued=%u", (unsigned)len, (unsigned)s_queued_bytes);
    return false;
}

bool audio_buffer_pop(uint8_t *out, size_t out_cap, size_t *out_len)
{
    if (out_len) {
        *out_len = 0;
    }
    if (!s_ring_buf || !out || out_cap == 0 || !out_len) {
        return false;
    }
    if (s_frame_bytes == 0 || out_cap < s_frame_bytes) {
        return false;
    }
    if (!s_ready) {
        audio_buffer_copy_silence(out, out_cap, out_len);
        return true;
    }

    size_t item_size = 0;
    uint8_t *data = (uint8_t *)xRingbufferReceive(s_ring_buf, &item_size, 0);
    if (!data || item_size == 0) {
        s_underflow_count++;
        if (s_underflow_count == 1 || (s_underflow_count % 128) == 0) {
            ESP_LOGW(TAG,
                     "audio ring underflow: count=%" PRIu32 " queued=%u target=%u capacity=%u",
                     s_underflow_count,
                     (unsigned)s_queued_bytes,
                     (unsigned)AUDIO_BUFFER_TARGET_FRAMES,
                     (unsigned)AUDIO_BUFFER_CAPACITY_FRAMES);
        }
        audio_buffer_copy_silence(out, out_cap, out_len);
        return true;
    }

    if (item_size > out_cap) {
        s_oversize_pop_count++;
        if (s_oversize_pop_count == 1 || (s_oversize_pop_count % 128) == 0) {
            ESP_LOGW(TAG,
                     "dropped oversize audio frame: count=%" PRIu32 " item=%u out_cap=%u queued=%u",
                     s_oversize_pop_count,
                     (unsigned)item_size,
                     (unsigned)out_cap,
                     (unsigned)s_queued_bytes);
        }

        vRingbufferReturnItem(s_ring_buf, data);
        if (s_queued_bytes >= item_size) {
            s_queued_bytes -= item_size;
        } else {
            s_queued_bytes = 0;
        }
        return false;
    }

    memcpy(out, data, item_size);
    vRingbufferReturnItem(s_ring_buf, data);
    if (s_queued_bytes >= item_size) {
        s_queued_bytes -= item_size;
    } else {
        s_queued_bytes = 0;
    }

    *out_len = item_size;
    return true;
}

size_t audio_buffer_fill_bytes(void)
{
    return s_queued_bytes;
}
