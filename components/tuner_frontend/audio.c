#include "audio.h"
#include "audio_buffer.h"
#include "audio_enhancer.h"
#include "audio_iq_gain.h"
#include "audio_profile.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#if CONFIG_SOC_USB_OTG_SUPPORTED
#include "usb_audio_desc.h"
#include "tusb.h"
#else
#define CFG_TUD_AUDIO 0
#define TU_ATTR_PACKED __attribute__((packed))
#define tu_htole16(x) ((uint16_t)(x))
#define tu_htole32(x) ((uint32_t)(x))
#endif
#include <inttypes.h>
#include <string.h>

static const char *TAG = "audio";

#ifndef CONFIG_AUDIO_TASK_CORE
#define CONFIG_AUDIO_TASK_CORE 1
#endif

#define AUDIO_CHANNEL_COUNT 2
#define AUDIO_FRAME_SAMPLES (((AUDIO_PROFILE_FIXED_SAMPLE_RATE) + 999) / 1000)
#define AUDIO_MAX_FRAME_BYTES (AUDIO_FRAME_SAMPLES * AUDIO_CHANNEL_COUNT * AUDIO_PROFILE_MAX_I2S_BYTES_PER_SAMPLE)
#define AUDIO_I2S_DMA_DESC_NUM 8
#define AUDIO_I2S_DMA_FRAME_NUM AUDIO_FRAME_SAMPLES
#define AUDIO_VOLUME_RANGE_MIN (-90 * 256)
#define AUDIO_VOLUME_RANGE_MAX 0
#define AUDIO_VOLUME_RANGE_RES 256
#define AUDIO_TASK_STACK_BYTES 4096
#define AUDIO_TASK_PRIO 6
#define AUDIO_SOFT_LIMIT_THRESHOLD_I16 28000
#define AUDIO_SOFT_LIMIT_CEILING_I16 30000

static i2s_chan_handle_t s_rx_chan;
static TaskHandle_t s_audio_task;
static volatile bool s_running;
static uint32_t s_sample_rate_hz;
static uint8_t s_clock_valid = 1;
static bool s_mute[AUDIO_CHANNEL_COUNT + 1];
static int16_t s_volume[AUDIO_CHANNEL_COUNT + 1];
static int s_i2s_bits_per_sample;
static int s_usb_bits_per_sample;
static uint8_t s_digital_gain_db = AUDIO_DIGITAL_GAIN_DB_DEFAULT;
static int s_digital_gain_q8 = 362;
static size_t s_i2s_frame_bytes;
static size_t s_usb_frame_bytes;
static uint8_t s_usb_stage_buf[AUDIO_MAX_FRAME_BYTES];
static size_t s_usb_stage_len;
static size_t s_usb_stage_offset;
static volatile bool s_usb_streaming;
static volatile bool s_usb_tx_ready;
// Atomically updated raw IQ passthrough flag (experimental, default off).
static bool s_raw_iq;
// Atomically updated x256 gain flag, only set for TEF_IQ_MEMORY (default off).
static bool s_iq_mem_gain;
// Shared PCM16 fanout bus (session-only, allocated once, ring in PSRAM).
static audio_fanout_t *s_fanout;
static bool s_fanout_init_attempted;
// Set by other tasks to request a pipeline flush; consumed by audio_task_fn.
static bool s_flush_pending;
static portMUX_TYPE s_diag_lock = portMUX_INITIALIZER_UNLOCKED;
static audio_diagnostics_t s_diag = {
    .configured_core = CONFIG_AUDIO_TASK_CORE,
};

#define MAX_AUDIO_CONSUMERS 4

typedef struct {
    audio_data_cb_t cb;
    void *ctx;
} audio_consumer_t;

static audio_consumer_t s_consumers[MAX_AUDIO_CONSUMERS];

static int audio_gain_db_to_q8(uint8_t gain_db)
{
    static const int q8_by_db[] = {
        256, 287, 322, 362, 406, 455, 512, 574, 644, 723, 811,
    };

    if (gain_db >= sizeof(q8_by_db) / sizeof(q8_by_db[0])) {
        gain_db = AUDIO_DIGITAL_GAIN_DB_MAX;
    }
    return q8_by_db[gain_db];
}

esp_err_t audio_set_digital_gain_db(uint8_t gain_db)
{
    if (gain_db > AUDIO_DIGITAL_GAIN_DB_MAX) {
        return ESP_ERR_INVALID_ARG;
    }

    s_digital_gain_db = gain_db;
    s_digital_gain_q8 = audio_gain_db_to_q8(gain_db);
    ESP_LOGI(TAG, "USB digital gain set: +%u dB (q8=%d)", gain_db, s_digital_gain_q8);
    return ESP_OK;
}

uint8_t audio_get_digital_gain_db(void)
{
    return s_digital_gain_db;
}

void audio_set_raw_iq(bool enabled)
{
    bool previous = __atomic_exchange_n(&s_raw_iq, enabled, __ATOMIC_RELEASE);
    if (previous != enabled) {
        ESP_LOGI(TAG, "Raw IQ passthrough %s (enhancer/gain/mute bypass)",
                 enabled ? "enabled" : "disabled");
    }
}

bool audio_is_raw_iq(void)
{
    return __atomic_load_n(&s_raw_iq, __ATOMIC_ACQUIRE);
}

void audio_set_raw_passthrough(bool enabled)
{
    audio_set_raw_iq(enabled);
}

bool audio_is_raw_passthrough(void)
{
    return audio_is_raw_iq();
}

void audio_set_iq_mem_gain(bool enabled)
{
    bool previous = audio_iq_mem_gain_load(&s_iq_mem_gain);
    audio_iq_mem_gain_store(&s_iq_mem_gain, enabled);
    if (previous != enabled) {
        ESP_LOGI(TAG, "IQ memory x%u saturating gain %s",
                 (unsigned)AUDIO_IQ_MEM_GAIN, enabled ? "enabled" : "disabled");
    }
}

bool audio_is_iq_mem_gain(void)
{
    return audio_iq_mem_gain_load(&s_iq_mem_gain);
}

void audio_flush_pipeline(void)
{
    __atomic_store_n(&s_flush_pending, true, __ATOMIC_RELEASE);
}

audio_fanout_t *audio_fanout_get_bus(void)
{
    return s_fanout;
}

bool audio_fanout_get_stats_snapshot(audio_fanout_snapshot_t *out)
{
    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    audio_fanout_t *bus = s_fanout;
    if (bus == NULL) {
        return false;
    }
    out->available = true;
    if (!audio_fanout_get_stats(bus, &out->stats)) {
        out->available = false;
        return false;
    }
    for (size_t i = 0; i < AUDIO_FANOUT_MAX_CONSUMERS; i++) {
        (void)audio_fanout_get_consumer_stats(bus, (int)i, &out->consumers[i]);
    }
    return true;
}

static void audio_diag_record_loop(uint32_t duration_us)
{
    taskENTER_CRITICAL(&s_diag_lock);
    s_diag.loop_count++;
    s_diag.loop_total_us += duration_us;
    if (duration_us > s_diag.loop_max_us) {
        s_diag.loop_max_us = duration_us;
    }
    taskEXIT_CRITICAL(&s_diag_lock);
}

static void audio_diag_record_dsp(uint32_t duration_us)
{
    taskENTER_CRITICAL(&s_diag_lock);
    s_diag.dsp_count++;
    s_diag.dsp_total_us += duration_us;
    if (duration_us > s_diag.dsp_max_us) {
        s_diag.dsp_max_us = duration_us;
    }
    taskEXIT_CRITICAL(&s_diag_lock);
}

static void audio_diag_record_usb_feed(uint32_t duration_us)
{
    taskENTER_CRITICAL(&s_diag_lock);
    s_diag.usb_feed_count++;
    s_diag.usb_feed_total_us += duration_us;
    if (duration_us > s_diag.usb_feed_max_us) {
        s_diag.usb_feed_max_us = duration_us;
    }
    taskEXIT_CRITICAL(&s_diag_lock);
}

static int32_t audio_abs_i32(int32_t sample)
{
    return sample == INT32_MIN ? INT32_MAX : (sample < 0 ? -sample : sample);
}

static void audio_diag_record_i2s_read(esp_err_t err, size_t bytes_read)
{
    taskENTER_CRITICAL(&s_diag_lock);
    if (err == ESP_OK && bytes_read > 0) {
        s_diag.i2s_read_count++;
        s_diag.i2s_last_bytes_read = (uint32_t)bytes_read;
    } else if (err == ESP_ERR_TIMEOUT) {
        s_diag.i2s_read_timeout_count++;
    } else if (err != ESP_OK) {
        s_diag.i2s_read_error_count++;
    }
    taskEXIT_CRITICAL(&s_diag_lock);
}

static void audio_diag_record_convert32(uint32_t raw_nonzero_frames,
                                        int32_t raw_peak_hi16,
                                        int32_t raw_peak_lo16,
                                        uint32_t usb_nonzero_frames,
                                        int32_t usb_peak_i16)
{
    taskENTER_CRITICAL(&s_diag_lock);
    s_diag.i2s_raw_nonzero_frames += raw_nonzero_frames;
    s_diag.usb_nonzero_frames += usb_nonzero_frames;
    if (raw_peak_hi16 > s_diag.i2s_raw_peak_hi16) {
        s_diag.i2s_raw_peak_hi16 = raw_peak_hi16;
    }
    if (raw_peak_lo16 > s_diag.i2s_raw_peak_lo16) {
        s_diag.i2s_raw_peak_lo16 = raw_peak_lo16;
    }
    if (usb_peak_i16 > s_diag.usb_peak_i16) {
        s_diag.usb_peak_i16 = usb_peak_i16;
    }
    taskEXIT_CRITICAL(&s_diag_lock);
}

void audio_get_diagnostics(audio_diagnostics_t *diag)
{
    if (diag == NULL) {
        return;
    }

    taskENTER_CRITICAL(&s_diag_lock);
    s_diag.running = s_running || s_audio_task != NULL;
    *diag = s_diag;
    taskEXIT_CRITICAL(&s_diag_lock);
}

void audio_register_data_cb(audio_data_cb_t cb, void *ctx)
{
    if (!cb) return;
    for (int i = 0; i < MAX_AUDIO_CONSUMERS; i++) {
        if (!s_consumers[i].cb) {
            s_consumers[i].cb = cb;
            s_consumers[i].ctx = ctx;
            return;
        }
    }
    ESP_LOGW(TAG, "no free audio consumer slot");
}

void audio_unregister_data_cb(audio_data_cb_t cb)
{
    if (!cb) return;
    for (int i = 0; i < MAX_AUDIO_CONSUMERS; i++) {
        if (s_consumers[i].cb == cb) {
            s_consumers[i].cb = NULL;
            s_consumers[i].ctx = NULL;
        }
    }
}

static struct TU_ATTR_PACKED {
    uint16_t wNumSubRanges;
    struct TU_ATTR_PACKED {
        int32_t bMin;
        int32_t bMax;
        uint32_t bRes;
    } subrange[1];
} s_sample_rate_range;

static i2s_data_bit_width_t audio_data_bit_width_from_config(int bits_per_sample)
{
    switch (bits_per_sample) {
        case 16:
            return I2S_DATA_BIT_WIDTH_16BIT;
        case 24:
            return I2S_DATA_BIT_WIDTH_24BIT;
        case 32:
            return I2S_DATA_BIT_WIDTH_32BIT;
        default:
            return I2S_DATA_BIT_WIDTH_16BIT;
    }
}

static int16_t audio_effective_volume_q8(int channel)
{
    int16_t volume = s_volume[0];

    if (channel > 0 && channel <= AUDIO_CHANNEL_COUNT) {
        volume = s_volume[channel];
    }

    if (volume < AUDIO_VOLUME_RANGE_MIN) {
        volume = AUDIO_VOLUME_RANGE_MIN;
    }
    if (volume > AUDIO_VOLUME_RANGE_MAX) {
        volume = AUDIO_VOLUME_RANGE_MAX;
    }

    return volume;
}

static bool audio_is_muted(int channel)
{
    return s_mute[0] || (channel > 0 && channel <= AUDIO_CHANNEL_COUNT && s_mute[channel]);
}

static int64_t audio_apply_gain_q8(int64_t sample, int16_t volume_q8)
{
    int32_t gain_q8 = 256 + volume_q8;
    if (gain_q8 < 0) {
        gain_q8 = 0;
    }
    return (sample * gain_q8) / 256;
}

static int64_t audio_apply_q8_gain(int64_t sample, int gain_q8)
{
    return (sample * gain_q8) / 256;
}

static int16_t audio_clamp_i16(int32_t sample)
{
    if (sample > INT16_MAX) {
        return INT16_MAX;
    }
    if (sample < INT16_MIN) {
        return INT16_MIN;
    }
    return (int16_t)sample;
}

static int16_t audio_soft_limit_i16(int32_t sample)
{
    int64_t magnitude = sample < 0 ? -(int64_t)sample : sample;
    if (magnitude <= AUDIO_SOFT_LIMIT_THRESHOLD_I16) {
        return audio_clamp_i16(sample);
    }

    const int32_t headroom = AUDIO_SOFT_LIMIT_CEILING_I16 - AUDIO_SOFT_LIMIT_THRESHOLD_I16;
    int64_t over = magnitude - AUDIO_SOFT_LIMIT_THRESHOLD_I16;
    int64_t limited = AUDIO_SOFT_LIMIT_THRESHOLD_I16 + ((int64_t)headroom * over) / (over + headroom);

    if (limited > AUDIO_SOFT_LIMIT_CEILING_I16) {
        limited = AUDIO_SOFT_LIMIT_CEILING_I16;
    }
    return sample < 0 ? (int16_t)-limited : (int16_t)limited;
}

static int32_t audio_read_i32_le(const uint8_t *data)
{
    return (int32_t)((uint32_t)data[0] |
                     ((uint32_t)data[1] << 8) |
                     ((uint32_t)data[2] << 16) |
                     ((uint32_t)data[3] << 24));
}

static void audio_write_i16_le(uint8_t *data, int16_t sample)
{
    data[0] = (uint8_t)((uint16_t)sample & 0xFF);
    data[1] = (uint8_t)(((uint16_t)sample >> 8) & 0xFF);
}

static void audio_process_pcm_16(uint8_t *data, size_t len)
{
    int16_t *samples = (int16_t *)data;
    size_t sample_count = len / sizeof(int16_t);

    for (size_t i = 0; i + 1 < sample_count; i += 2) {
        int32_t left = samples[i];
        int32_t right = samples[i + 1];

        if (audio_is_muted(1)) {
            left = 0;
        } else {
            left = audio_apply_gain_q8(left, audio_effective_volume_q8(1));
            left = audio_apply_q8_gain(left, s_digital_gain_q8);
        }

        if (audio_is_muted(2)) {
            right = 0;
        } else {
            right = audio_apply_gain_q8(right, audio_effective_volume_q8(2));
            right = audio_apply_q8_gain(right, s_digital_gain_q8);
        }

        samples[i] = audio_soft_limit_i16(left);
        samples[i + 1] = audio_soft_limit_i16(right);
    }
}

static void audio_process_pcm_24(uint8_t *data, size_t len)
{
    size_t frame_stride = 6;

    for (size_t i = 0; i + frame_stride <= len; i += frame_stride) {
        int32_t left = (int32_t)((data[i + 2] << 24) | (data[i + 1] << 16) | (data[i] << 8)) >> 8;
        int32_t right = (int32_t)((data[i + 5] << 24) | (data[i + 4] << 16) | (data[i + 3] << 8)) >> 8;

        if (audio_is_muted(1)) {
            left = 0;
        } else {
            left = audio_apply_gain_q8(left, audio_effective_volume_q8(1));
        }

        if (audio_is_muted(2)) {
            right = 0;
        } else {
            right = audio_apply_gain_q8(right, audio_effective_volume_q8(2));
        }

        if (left > 0x7FFFFF) left = 0x7FFFFF;
        if (left < -0x800000) left = -0x800000;
        if (right > 0x7FFFFF) right = 0x7FFFFF;
        if (right < -0x800000) right = -0x800000;

        data[i] = (uint8_t)(left & 0xFF);
        data[i + 1] = (uint8_t)((left >> 8) & 0xFF);
        data[i + 2] = (uint8_t)((left >> 16) & 0xFF);
        data[i + 3] = (uint8_t)(right & 0xFF);
        data[i + 4] = (uint8_t)((right >> 8) & 0xFF);
        data[i + 5] = (uint8_t)((right >> 16) & 0xFF);
    }
}

static void audio_process_pcm_32(uint8_t *data, size_t len)
{
    int32_t *samples = (int32_t *)data;
    size_t sample_count = len / sizeof(int32_t);

    for (size_t i = 0; i + 1 < sample_count; i += 2) {
        int64_t left = samples[i];
        int64_t right = samples[i + 1];

        if (audio_is_muted(1)) {
            left = 0;
        } else {
            left = audio_apply_gain_q8(left, audio_effective_volume_q8(1));
        }

        if (audio_is_muted(2)) {
            right = 0;
        } else {
            right = audio_apply_gain_q8(right, audio_effective_volume_q8(2));
        }

        if (left > INT32_MAX) left = INT32_MAX;
        if (left < INT32_MIN) left = INT32_MIN;
        if (right > INT32_MAX) right = INT32_MAX;
        if (right < INT32_MIN) right = INT32_MIN;

        samples[i] = (int32_t)left;
        samples[i + 1] = (int32_t)right;
    }
}

static void audio_process_buffer(uint8_t *data, size_t len)
{
    if (audio_is_raw_iq()) {
        return;
    }
    if (s_usb_bits_per_sample == 32) {
        audio_process_pcm_32(data, len);
    } else if (s_usb_bits_per_sample == 24) {
        audio_process_pcm_24(data, len);
    } else {
        audio_process_pcm_16(data, len);
    }
}

static bool audio_convert_i2s_to_usb(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_cap, size_t *out_len)
{
    if (!in || !out || !out_len || in_len != s_i2s_frame_bytes || out_cap < s_usb_frame_bytes) {
        return false;
    }

    *out_len = s_usb_frame_bytes;
    if (s_i2s_bits_per_sample == s_usb_bits_per_sample) {
        memcpy(out, in, s_usb_frame_bytes);
        if (s_usb_bits_per_sample == 16 && audio_is_iq_mem_gain()) {
            // 16-bit passthrough path: apply the same memory-IQ gain as the
            // 32->16 conversion path, per channel, without touching other modes.
            for (size_t i = 0; i + 1 < s_usb_frame_bytes; i += 2) {
                int16_t sample = (int16_t)((uint16_t)out[i] |
                                           ((uint16_t)out[i + 1] << 8));
                sample = audio_iq_mem_gain_sample(sample, AUDIO_IQ_MEM_GAIN);
                audio_write_i16_le(out + i, sample);
            }
        }
        return true;
    }

    if (s_i2s_bits_per_sample == 32 && s_usb_bits_per_sample == 16) {
        size_t sample_count = in_len / sizeof(int32_t);
        uint32_t raw_nonzero_frames = 0;
        uint32_t usb_nonzero_frames = 0;
        int32_t raw_peak_hi16 = 0;
        int32_t raw_peak_lo16 = 0;
        int32_t usb_peak_i16 = 0;
        const bool raw_iq = audio_is_raw_iq();
        const bool iq_mem_gain = audio_is_iq_mem_gain();

        for (size_t i = 0; i < sample_count; i++) {
            int32_t raw = audio_read_i32_le(in + (i * 4));
            int32_t hi16 = raw / 65536;
            int32_t lo16 = (int16_t)(raw & 0xFFFF);
            int32_t abs_hi16 = audio_abs_i32(hi16);
            int32_t abs_lo16 = audio_abs_i32(lo16);
            if (raw != 0) {
                raw_nonzero_frames++;
            }
            if (abs_hi16 > raw_peak_hi16) {
                raw_peak_hi16 = abs_hi16;
            }
            if (abs_lo16 > raw_peak_lo16) {
                raw_peak_lo16 = abs_lo16;
            }
            int32_t sample = (int32_t)((int64_t)raw / 65536);
            if (sample != 0) {
                usb_nonzero_frames++;
            }
            int16_t out_sample = raw_iq ? audio_clamp_i16(sample)
                                        : audio_soft_limit_i16(sample);
            if (iq_mem_gain) {
                out_sample = audio_iq_mem_gain_sample(out_sample,
                                                      AUDIO_IQ_MEM_GAIN);
            }
            int32_t abs_sample = iq_mem_gain ? audio_abs_i32(out_sample)
                                             : audio_abs_i32(sample);
            if (abs_sample > usb_peak_i16) {
                usb_peak_i16 = abs_sample;
            }
            audio_write_i16_le(out + (i * 2), out_sample);
        }
        audio_diag_record_convert32(raw_nonzero_frames, raw_peak_hi16, raw_peak_lo16,
                                    usb_nonzero_frames, usb_peak_i16);
        return true;
    }

    ESP_LOGE(TAG, "unsupported I2S-to-USB audio conversion: i2s=%dbit usb=%dbit",
             s_i2s_bits_per_sample, s_usb_bits_per_sample);
    *out_len = 0;
    return false;
}

static void audio_usb_state_reset(void)
{
    s_usb_stage_len = 0;
    s_usb_stage_offset = 0;
    s_usb_tx_ready = false;
}

esp_err_t audio_init(const audio_config_t *config)
{
    if (!config) {
        return ESP_ERR_INVALID_ARG;
    }

    i2s_data_bit_width_t width = audio_data_bit_width_from_config(config->i2s_bits_per_sample);
    size_t i2s_bytes_per_sample = (size_t)config->i2s_bits_per_sample / 8;
    size_t usb_bytes_per_sample = (size_t)config->usb_bits_per_sample / 8;
    size_t i2s_frame_bytes = AUDIO_FRAME_SAMPLES * AUDIO_CHANNEL_COUNT * i2s_bytes_per_sample;
    size_t usb_frame_bytes = AUDIO_FRAME_SAMPLES * AUDIO_CHANNEL_COUNT * usb_bytes_per_sample;
    esp_err_t err = ESP_OK;
    if (config->sample_rate != AUDIO_PROFILE_FIXED_SAMPLE_RATE ||
        (config->i2s_bits_per_sample != 16 && config->i2s_bits_per_sample != 24 && config->i2s_bits_per_sample != 32) ||
        (config->usb_bits_per_sample != 16 && config->usb_bits_per_sample != 24 && config->usb_bits_per_sample != 32) ||
        i2s_frame_bytes == 0 || i2s_frame_bytes > AUDIO_MAX_FRAME_BYTES ||
        usb_frame_bytes == 0 || usb_frame_bytes > AUDIO_MAX_FRAME_BYTES) {
        ESP_LOGE(TAG,
                 "Unsupported audio config: %" PRIu32 "Hz i2s=%dbit usb=%dbit",
                 config->sample_rate,
                 config->i2s_bits_per_sample,
                 config->usb_bits_per_sample);
        return ESP_ERR_INVALID_ARG;
    }

#if CFG_TUD_AUDIO
    err = audio_buffer_init(usb_frame_bytes, config->usb_bits_per_sample);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize audio buffer: %s", esp_err_to_name(err));
        return err;
    }
#else
    ESP_LOGW(TAG, "TinyUSB audio class is disabled; running I2S capture without USB audio streaming");
#endif

    i2s_role_t i2s_role = config->clock_role == AUDIO_CLOCK_ROLE_MASTER
        ? I2S_ROLE_MASTER
        : I2S_ROLE_SLAVE;
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(config->i2s_port, i2s_role);
    chan_cfg.auto_clear = false;
    chan_cfg.dma_desc_num = AUDIO_I2S_DMA_DESC_NUM;
    chan_cfg.dma_frame_num = AUDIO_I2S_DMA_FRAME_NUM;
    err = i2s_new_channel(&chan_cfg, NULL, &s_rx_chan);
    if (err != ESP_OK) {
#if CFG_TUD_AUDIO
        audio_buffer_deinit();
#endif
        ESP_LOGE(TAG, "Failed to create I2S channel: %s", esp_err_to_name(err));
        return err;
    }

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(config->sample_rate),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(width, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = config->mclk_pin >= 0 ? config->mclk_pin : I2S_GPIO_UNUSED,
            .bclk = config->bclk_pin,
            .ws = config->ws_pin,
            .dout = I2S_GPIO_UNUSED,
            .din = config->data_pin,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };

#if SOC_I2S_SUPPORTS_APLL
    std_cfg.clk_cfg.clk_src = I2S_CLK_SRC_APLL;
#endif

    if (width == I2S_DATA_BIT_WIDTH_32BIT) {
        // PCM1808 needs SCKI = 256*fs as system clock
        std_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    } else if (width == I2S_DATA_BIT_WIDTH_24BIT) {
        std_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_384;
    }

    err = i2s_channel_init_std_mode(s_rx_chan, &std_cfg);
    if (err != ESP_OK) {
        (void)i2s_del_channel(s_rx_chan);
        s_rx_chan = NULL;
#if CFG_TUD_AUDIO
        audio_buffer_deinit();
#endif
        ESP_LOGE(TAG, "Failed to init I2S std mode: %s", esp_err_to_name(err));
        return err;
    }

    s_sample_rate_hz = config->sample_rate;
    s_i2s_bits_per_sample = config->i2s_bits_per_sample;
    s_usb_bits_per_sample = config->usb_bits_per_sample;
    s_i2s_frame_bytes = i2s_frame_bytes;
    s_usb_frame_bytes = usb_frame_bytes;
    s_clock_valid = 1;
    memset(s_mute, 0, sizeof(s_mute));
    memset(s_volume, 0, sizeof(s_volume));
    audio_enhancer_init(config->sample_rate);
    if (config->usb_bits_per_sample != 16) {
        ESP_LOGW(TAG,
                 "audio fanout disabled: usb_bits=%d is not 16-bit PCM; web audio is unavailable for this profile",
                 config->usb_bits_per_sample);
    } else if (!s_fanout_init_attempted) {
        s_fanout_init_attempted = true;
        audio_fanout_config_t fanout_cfg = {.ring_bytes = 0};
        s_fanout = audio_fanout_create(&fanout_cfg);
        if (s_fanout != NULL) {
            audio_fanout_stats_t fanout_stats = {0};
            (void)audio_fanout_get_stats(s_fanout, &fanout_stats);
            ESP_LOGI(TAG, "audio fanout ready: ring=%u bytes (PSRAM preferred)",
                     (unsigned)fanout_stats.ring_bytes);
        } else {
            ESP_LOGW(TAG, "audio fanout unavailable; USB UAC and callbacks keep running");
        }
    }
#if CFG_TUD_AUDIO
    audio_buffer_reset();
#endif
    s_usb_streaming = false;
    audio_usb_state_reset();
    s_sample_rate_range.wNumSubRanges = tu_htole16(1);
    s_sample_rate_range.subrange[0].bMin = (int32_t)config->sample_rate;
    s_sample_rate_range.subrange[0].bMax = (int32_t)config->sample_rate;
    s_sample_rate_range.subrange[0].bRes = 0;

    ESP_LOGI(TAG, "Audio initialized: %" PRIu32 "Hz stereo, i2s=%dbit/%u bytes, usb=%dbit/%u bytes, role=%s, dma=%ux%u frames, buffer_queued=%u bytes, MCLK=%d BCLK=%d WS=%d DIN=%d",
             config->sample_rate,
             config->i2s_bits_per_sample,
             (unsigned)s_i2s_frame_bytes,
             config->usb_bits_per_sample,
             (unsigned)s_usb_frame_bytes,
             config->clock_role == AUDIO_CLOCK_ROLE_MASTER ? "master" : "slave",
             (unsigned)AUDIO_I2S_DMA_DESC_NUM,
             (unsigned)AUDIO_I2S_DMA_FRAME_NUM,
             (unsigned)audio_buffer_fill_bytes(),
             config->mclk_pin, config->bclk_pin, config->ws_pin, config->data_pin);
    return ESP_OK;
}

static void feed_usb_audio(void)
{
#if CFG_TUD_AUDIO
    if (!tud_audio_mounted()) {
        s_usb_streaming = false;
        audio_usb_state_reset();
        return;
    }
    if (!s_usb_streaming) {
        audio_usb_state_reset();
        return;
    }
    s_usb_tx_ready = false;

    if (s_usb_stage_offset >= s_usb_stage_len) {
        size_t item_size = 0;
        if (!audio_buffer_pop(s_usb_stage_buf, sizeof(s_usb_stage_buf), &item_size) || item_size == 0) {
            return;
        }
        audio_process_buffer(s_usb_stage_buf, item_size);
        s_usb_stage_len = item_size;
        s_usb_stage_offset = 0;
    }

    size_t remaining = s_usb_stage_len - s_usb_stage_offset;
    uint16_t written = tud_audio_write(s_usb_stage_buf + s_usb_stage_offset, (uint16_t)remaining);
    if (written > 0) {
        s_usb_stage_offset += written;
        if (s_usb_stage_offset >= s_usb_stage_len) {
            s_usb_stage_len = 0;
            s_usb_stage_offset = 0;
        }
    }
#endif
}

static void audio_task_fn(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "Audio task started");
    uint8_t buf[AUDIO_MAX_FRAME_BYTES];
    uint8_t usb_buf[AUDIO_MAX_FRAME_BYTES];

#if CFG_TUD_AUDIO
    audio_buffer_reset();
#endif
    audio_usb_state_reset();

    esp_err_t err = i2s_channel_enable(s_rx_chan);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to enable I2S channel: %s", esp_err_to_name(err));
        s_running = false;
        s_audio_task = NULL;
        vTaskDelete(NULL);
        return;
    }

    while (s_running) {
        if (__atomic_exchange_n(&s_flush_pending, false, __ATOMIC_ACQ_REL)) {
#if CFG_TUD_AUDIO
            audio_buffer_reset();
            memset(s_usb_stage_buf, 0, sizeof(s_usb_stage_buf));
            (void)tud_audio_clear_ep_in_ff();
#endif
            audio_usb_state_reset();
            s_usb_tx_ready = false;
            // Drop stale PCM and reset web fanout cursors so mode switches do
            // not replay pre-switch audio into browser streams.
            audio_fanout_reset(s_fanout);
        }
        int64_t loop_start_us = esp_timer_get_time();
        size_t bytes_read = 0;
        err = i2s_channel_read(s_rx_chan, buf, s_i2s_frame_bytes, &bytes_read, pdMS_TO_TICKS(100));
        audio_diag_record_i2s_read(err, bytes_read);
        if (err == ESP_OK && bytes_read > 0) {
            for (int i = 0; i < MAX_AUDIO_CONSUMERS; i++) {
                if (s_consumers[i].cb) {
                    s_consumers[i].cb(buf, bytes_read, s_consumers[i].ctx);
                }
            }

            size_t usb_len = 0;
            if (audio_convert_i2s_to_usb(buf, bytes_read, usb_buf, sizeof(usb_buf), &usb_len)) {
                if (s_usb_bits_per_sample == 16 && !audio_is_raw_iq()) {
                    int64_t dsp_start_us = esp_timer_get_time();
                    audio_enhancer_process_i16(usb_buf, usb_len);
                    audio_diag_record_dsp((uint32_t)(esp_timer_get_time() - dsp_start_us));
                }
                // Non-blocking fanout feed of the exact 16-bit PCM going to USB.
                // Raw IQ/DISC frames stay bit-exact and are flagged raw in the ring.
                if (s_usb_bits_per_sample == 16 && s_fanout != NULL && usb_len > 0) {
                    (void)audio_fanout_write(s_fanout, usb_buf, usb_len, audio_is_raw_iq());
                }
#if CFG_TUD_AUDIO
                (void)audio_buffer_push_frame(usb_buf, usb_len);
#endif
            }
        }

        // Try to feed USB only while the host has selected the streaming alt setting.
#if CFG_TUD_AUDIO
        if (s_usb_streaming && (s_usb_tx_ready || audio_buffer_fill_bytes() > 0)) {
            int64_t usb_feed_start_us = esp_timer_get_time();
            feed_usb_audio();
            audio_diag_record_usb_feed((uint32_t)(esp_timer_get_time() - usb_feed_start_us));
        }
#endif

        audio_diag_record_loop((uint32_t)(esp_timer_get_time() - loop_start_us));
    }

    (void)i2s_channel_disable(s_rx_chan);
    s_running = false;
    s_audio_task = NULL;
    ESP_LOGI(TAG, "Audio task stopped");
    vTaskDelete(NULL);
}

esp_err_t audio_start(void)
{
    if (s_running || s_audio_task != NULL) return ESP_OK;
    if (!s_rx_chan) return ESP_ERR_INVALID_STATE;

    s_running = true;
    BaseType_t ret = xTaskCreatePinnedToCore(
        audio_task_fn,
        "audio",
        AUDIO_TASK_STACK_BYTES,
        NULL,
        AUDIO_TASK_PRIO,
        &s_audio_task,
        CONFIG_AUDIO_TASK_CORE < 0 ? tskNO_AFFINITY : CONFIG_AUDIO_TASK_CORE
    );
    if (ret != pdPASS) {
        s_running = false;
        ESP_LOGE(TAG, "Failed to create audio task");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t audio_stop(void)
{
    if (!s_running && s_audio_task == NULL) return ESP_OK;
    s_running = false;
    while (s_audio_task != NULL) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
#if CFG_TUD_AUDIO
    s_usb_streaming = false;
    audio_buffer_reset();
#endif
    audio_usb_state_reset();
#if CFG_TUD_AUDIO
    (void)tud_audio_clear_ep_in_ff();
#endif
    return ESP_OK;
}

bool audio_is_running(void)
{
    return s_running;
}

#if CFG_TUD_AUDIO
static bool audio_get_input_terminal_request(uint8_t rhport, tusb_control_request_t const *request)
{
    uint8_t control_selector = TU_U16_HIGH(request->wValue);

    if (control_selector != AUDIO_TE_CTRL_CONNECTOR) {
        return false;
    }

    audio_desc_channel_cluster_t cluster = {
        .bNrChannels = AUDIO_CHANNEL_COUNT,
        .bmChannelConfig = AUDIO_STEREO_CHANNEL_CFG,
        .iChannelNames = 0,
    };

    return tud_audio_buffer_and_schedule_control_xfer(rhport, request, &cluster, sizeof(cluster));
}

static bool audio_get_feature_unit_request(uint8_t rhport, audio_control_request_t const *request)
{
    uint8_t channel = request->bChannelNumber;

    if (channel > AUDIO_CHANNEL_COUNT) {
        return false;
    }

    if (request->bControlSelector == AUDIO_FU_CTRL_MUTE && request->bRequest == AUDIO_CS_REQ_CUR) {
        audio_control_cur_1_t cur_mute = {
            .bCur = (!audio_is_raw_iq() && s_mute[channel]) ? 1 : 0,
        };
        return tud_audio_buffer_and_schedule_control_xfer(
            rhport,
            (tusb_control_request_t const *)request,
            &cur_mute,
            sizeof(cur_mute)
        );
    }

    if (request->bControlSelector == AUDIO_FU_CTRL_VOLUME) {
        if (request->bRequest == AUDIO_CS_REQ_CUR) {
            audio_control_cur_2_t cur_volume = {
                .bCur = tu_htole16(audio_is_raw_iq() ? 0 : (uint16_t)s_volume[channel]),
            };
            return tud_audio_buffer_and_schedule_control_xfer(
                rhport,
                (tusb_control_request_t const *)request,
                &cur_volume,
                sizeof(cur_volume)
            );
        }

        if (request->bRequest == AUDIO_CS_REQ_RANGE) {
            audio_control_range_2_n_t(1) volume_range = {
                .wNumSubRanges = tu_htole16(1),
                .subrange[0] = {
                    .bMin = tu_htole16((uint16_t)AUDIO_VOLUME_RANGE_MIN),
                    .bMax = tu_htole16((uint16_t)AUDIO_VOLUME_RANGE_MAX),
                    .bRes = tu_htole16((uint16_t)AUDIO_VOLUME_RANGE_RES),
                },
            };
            return tud_audio_buffer_and_schedule_control_xfer(
                rhport,
                (tusb_control_request_t const *)request,
                &volume_range,
                sizeof(volume_range)
            );
        }
    }

    return false;
}

static bool audio_set_feature_unit_request(audio_control_request_t const *request, uint8_t *buf)
{
    uint8_t channel = request->bChannelNumber;

    if (channel > AUDIO_CHANNEL_COUNT || request->bRequest != AUDIO_CS_REQ_CUR) {
        return false;
    }

    if (request->bControlSelector == AUDIO_FU_CTRL_MUTE) {
        if (request->wLength != sizeof(audio_control_cur_1_t)) {
            return false;
        }
        if (!audio_is_raw_iq()) {
            s_mute[channel] = ((audio_control_cur_1_t const *)buf)->bCur != 0;
        }
        return true;
    }

    if (request->bControlSelector == AUDIO_FU_CTRL_VOLUME) {
        if (request->wLength != sizeof(audio_control_cur_2_t)) {
            return false;
        }
        if (!audio_is_raw_iq()) {
            s_volume[channel] = ((audio_control_cur_2_t const *)buf)->bCur;
        }
        return true;
    }

    return false;
}

static bool audio_get_clock_request(uint8_t rhport, audio_control_request_t const *request)
{
    if (request->bControlSelector == AUDIO_CS_CTRL_SAM_FREQ) {
        if (request->bRequest == AUDIO_CS_REQ_CUR) {
            audio_control_cur_4_t cur_freq = {
                .bCur = (int32_t)s_sample_rate_hz,
            };
            return tud_audio_buffer_and_schedule_control_xfer(
                rhport,
                (tusb_control_request_t const *)request,
                &cur_freq,
                sizeof(cur_freq)
            );
        }

        if (request->bRequest == AUDIO_CS_REQ_RANGE) {
            return tud_audio_buffer_and_schedule_control_xfer(
                rhport,
                (tusb_control_request_t const *)request,
                &s_sample_rate_range,
                sizeof(s_sample_rate_range)
            );
        }
    }

    if (request->bControlSelector == AUDIO_CS_CTRL_CLK_VALID && request->bRequest == AUDIO_CS_REQ_CUR) {
        audio_control_cur_1_t cur_valid = {
            .bCur = s_clock_valid,
        };
        return tud_audio_buffer_and_schedule_control_xfer(
            rhport,
            (tusb_control_request_t const *)request,
            &cur_valid,
            sizeof(cur_valid)
        );
    }

    return false;
}

bool tud_audio_set_req_ep_cb(uint8_t rhport, tusb_control_request_t const *request, uint8_t *buf)
{
    (void)rhport;
    (void)request;
    (void)buf;
    return false;
}

bool tud_audio_set_req_itf_cb(uint8_t rhport, tusb_control_request_t const *request, uint8_t *buf)
{
    (void)rhport;
    (void)request;
    (void)buf;
    return false;
}

bool tud_audio_set_itf_cb(uint8_t rhport, tusb_control_request_t const *request)
{
    (void)rhport;

    uint8_t alt_setting = TU_U16_LOW(tu_le16toh(request->wValue));
    if (alt_setting != 0) {
        s_usb_streaming = true;
        audio_buffer_reset();
        audio_usb_state_reset();
        (void)tud_audio_clear_ep_in_ff();
    } else {
        s_usb_streaming = false;
        audio_buffer_reset();
        audio_usb_state_reset();
        (void)tud_audio_clear_ep_in_ff();
    }

    return true;
}

bool tud_audio_tx_done_isr(uint8_t rhport,
                           uint16_t n_bytes_sent,
                           uint8_t func_id,
                           uint8_t ep_in,
                           uint8_t cur_alt_setting)
{
    (void)rhport;
    (void)n_bytes_sent;
    (void)func_id;
    (void)ep_in;

    if (cur_alt_setting != 0 && s_usb_streaming) {
        s_usb_tx_ready = true;
    }
    return true;
}

bool tud_audio_set_req_entity_cb(uint8_t rhport, tusb_control_request_t const *request, uint8_t *buf)
{
    (void)rhport;

    audio_control_request_t const *audio_request = (audio_control_request_t const *)request;

    if (audio_request->bEntityID == UAC2_ENTITY_FEATURE_UNIT) {
        return audio_set_feature_unit_request(audio_request, buf);
    }

    return false;
}

bool tud_audio_get_req_ep_cb(uint8_t rhport, tusb_control_request_t const *request)
{
    (void)rhport;
    (void)request;
    return false;
}

bool tud_audio_get_req_itf_cb(uint8_t rhport, tusb_control_request_t const *request)
{
    (void)rhport;
    (void)request;
    return false;
}

bool tud_audio_get_req_entity_cb(uint8_t rhport, tusb_control_request_t const *request)
{
    audio_control_request_t const *audio_request = (audio_control_request_t const *)request;

    if (audio_request->bEntityID == UAC2_ENTITY_INPUT_TERMINAL) {
        return audio_get_input_terminal_request(rhport, request);
    }

    if (audio_request->bEntityID == UAC2_ENTITY_FEATURE_UNIT) {
        return audio_get_feature_unit_request(rhport, audio_request);
    }

    if (audio_request->bEntityID == UAC2_ENTITY_CLOCK) {
        return audio_get_clock_request(rhport, audio_request);
    }

    return false;
}

bool tud_audio_set_itf_close_ep_cb(uint8_t rhport, tusb_control_request_t const *request)
{
    (void)rhport;
    (void)request;

    s_usb_streaming = false;
    audio_buffer_reset();
    audio_usb_state_reset();
    (void)tud_audio_clear_ep_in_ff();
    return true;
}
#endif
