#include "audio_enhancer.h"

#include "esp_dsp.h"
#include "esp_log.h"
#include "nvs.h"
#include "sdkconfig.h"
#include <limits.h>
#include <math.h>

#ifndef CONFIG_AUDIO_ENHANCER_ENABLE
#define CONFIG_AUDIO_ENHANCER_ENABLE 0
#endif

#ifndef CONFIG_AUDIO_ENHANCER_PRE_GAIN_Q8
#define CONFIG_AUDIO_ENHANCER_PRE_GAIN_Q8 640
#endif

#ifndef CONFIG_AUDIO_ENHANCER_TARGET_RMS
#define CONFIG_AUDIO_ENHANCER_TARGET_RMS 11000
#endif

#ifndef CONFIG_AUDIO_ENHANCER_MAX_GAIN_Q8
#define CONFIG_AUDIO_ENHANCER_MAX_GAIN_Q8 1280
#endif

#define AUDIO_ENHANCER_CHANNELS 2
#define AUDIO_ENHANCER_BIQUADS 6
#define AUDIO_ENHANCER_COEFFS 5
#define AUDIO_ENHANCER_STATE_VALUES 2
#define AUDIO_ENHANCER_MAX_SAMPLES 128
#define AUDIO_ENHANCER_MAX_FRAMES (AUDIO_ENHANCER_MAX_SAMPLES / AUDIO_ENHANCER_CHANNELS)
#define AUDIO_ENHANCER_RMS_FLOOR (256.0f / 32768.0f)
#define AUDIO_ENHANCER_LIMIT_THRESHOLD (28000.0f / 32768.0f)
#define AUDIO_ENHANCER_LIMIT_CEILING (30000.0f / 32768.0f)
#define AUDIO_ENHANCER_MIN_COMPRESSOR_GAIN 0.25f
#define AUDIO_ENHANCER_LOW_LEVEL_RMS (1200.0f / 32768.0f)
#define AUDIO_ENHANCER_LOW_LEVEL_MAX_GAIN 1.8f
#define AUDIO_ENHANCER_LOW_SHELF_GAIN_DB 3.0f
#define AUDIO_ENHANCER_BODY_FREQ_HZ 750.0f
#define AUDIO_ENHANCER_BODY_Q 0.8f
#define AUDIO_ENHANCER_BODY_GAIN_DB 11.0f
#define AUDIO_ENHANCER_PEAK_FREQ_HZ 2200.0f
#define AUDIO_ENHANCER_PEAK_Q 0.9f
#define AUDIO_ENHANCER_PEAK_GAIN_DB 17.0f
#define AUDIO_ENHANCER_HIGH_SHELF_FREQ_HZ 3500.0f
#define AUDIO_ENHANCER_HIGH_SHELF_GAIN_DB 19.0f
#define AUDIO_ENHANCER_HIGH_SHELF_Q 0.75f
#define AUDIO_ENHANCER_AIR_PEAK_FREQ_HZ 10500.0f
#define AUDIO_ENHANCER_AIR_PEAK_Q 0.9f
#define AUDIO_ENHANCER_AIR_PEAK_GAIN_DB 8.0f
#define AUDIO_ENHANCER_NVS_NAMESPACE "audio"
#define AUDIO_ENHANCER_NVS_ENABLED_KEY "enhancer"

typedef struct {
    float coeffs[AUDIO_ENHANCER_BIQUADS][AUDIO_ENHANCER_COEFFS];
    float biquad_state[AUDIO_ENHANCER_BIQUADS][AUDIO_ENHANCER_CHANNELS][AUDIO_ENHANCER_STATE_VALUES];
    float channel_frame[AUDIO_ENHANCER_CHANNELS][AUDIO_ENHANCER_MAX_FRAMES];
    float compressor_gain;
    float attack_coeff;
    float release_coeff;
    uint32_t sample_rate_hz;
    size_t coeff_block_samples;
    bool ready;
    bool error_logged;
} audio_enhancer_state_t;

static const char *TAG = "audio_enhancer";

static audio_enhancer_state_t s_enhancer = {
    .compressor_gain = 1.0f,
    .attack_coeff = 0.99f,
    .release_coeff = 0.999f,
};
static volatile bool s_runtime_enabled = CONFIG_AUDIO_ENHANCER_ENABLE;
static volatile bool s_reset_pending;

static void audio_enhancer_load_enabled(void)
{
    s_runtime_enabled = CONFIG_AUDIO_ENHANCER_ENABLE;

    nvs_handle_t handle;
    esp_err_t err = nvs_open(AUDIO_ENHANCER_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "open audio enhancer NVS failed: %s", esp_err_to_name(err));
        return;
    }

    uint8_t stored = 0;
    err = nvs_get_u8(handle, AUDIO_ENHANCER_NVS_ENABLED_KEY, &stored);
    nvs_close(handle);

    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "read audio enhancer state failed: %s", esp_err_to_name(err));
        return;
    }

    s_runtime_enabled = CONFIG_AUDIO_ENHANCER_ENABLE && stored != 0;
}

static void audio_enhancer_reset_processing_state(void)
{
    for (size_t stage = 0; stage < AUDIO_ENHANCER_BIQUADS; stage++) {
        for (size_t ch = 0; ch < AUDIO_ENHANCER_CHANNELS; ch++) {
            for (size_t i = 0; i < AUDIO_ENHANCER_STATE_VALUES; i++) {
                s_enhancer.biquad_state[stage][ch][i] = 0.0f;
            }
        }
    }

    s_enhancer.compressor_gain = 1.0f;
}

bool audio_enhancer_enabled(void)
{
    return CONFIG_AUDIO_ENHANCER_ENABLE && s_runtime_enabled;
}

esp_err_t audio_enhancer_set_enabled(bool enabled)
{
    if (enabled && !CONFIG_AUDIO_ENHANCER_ENABLE) {
        return ESP_ERR_INVALID_STATE;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(AUDIO_ENHANCER_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open audio enhancer NVS for write failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_set_u8(handle, AUDIO_ENHANCER_NVS_ENABLED_KEY, enabled ? 1 : 0);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save audio enhancer state failed: %s", esp_err_to_name(err));
        return err;
    }

    s_runtime_enabled = enabled;
    s_reset_pending = true;
    ESP_LOGI(TAG, "audio enhancer %s", enabled ? "enabled" : "disabled");
    return ESP_OK;
}

static float audio_enhancer_soft_limit(float sample)
{
    float magnitude = fabsf(sample);
    if (magnitude <= AUDIO_ENHANCER_LIMIT_THRESHOLD) {
        return sample;
    }

    const float headroom = AUDIO_ENHANCER_LIMIT_CEILING - AUDIO_ENHANCER_LIMIT_THRESHOLD;
    float over = magnitude - AUDIO_ENHANCER_LIMIT_THRESHOLD;
    float limited = AUDIO_ENHANCER_LIMIT_THRESHOLD + (headroom * over) / (over + headroom);
    if (limited > AUDIO_ENHANCER_LIMIT_CEILING) {
        limited = AUDIO_ENHANCER_LIMIT_CEILING;
    }

    return sample < 0.0f ? -limited : limited;
}

static int16_t audio_enhancer_float_to_i16(float sample)
{
    if (sample >= 1.0f) {
        return INT16_MAX;
    }
    if (sample <= -1.0f) {
        return INT16_MIN;
    }
    return (int16_t)(sample * 32767.0f);
}

static void audio_enhancer_update_time_coeffs(size_t sample_count)
{
    if (sample_count == 0 || s_enhancer.sample_rate_hz == 0 ||
        s_enhancer.coeff_block_samples == sample_count) {
        return;
    }

    float frames = (float)(sample_count / AUDIO_ENHANCER_CHANNELS);
    float sample_rate = (float)s_enhancer.sample_rate_hz;
    s_enhancer.attack_coeff = expf(-frames / (0.010f * sample_rate));
    s_enhancer.release_coeff = expf(-frames / (0.200f * sample_rate));
    s_enhancer.coeff_block_samples = sample_count;
}

static float audio_enhancer_frame_gain(float samples[AUDIO_ENHANCER_CHANNELS][AUDIO_ENHANCER_MAX_FRAMES],
                                       size_t frames)
{
    if (frames == 0) {
        return 1.0f;
    }

    float square_sum = 0.0f;
    for (size_t ch = 0; ch < AUDIO_ENHANCER_CHANNELS; ch++) {
        for (size_t i = 0; i < frames; i++) {
            square_sum += samples[ch][i] * samples[ch][i];
        }
    }

    float rms = sqrtf(square_sum / (float)(frames * AUDIO_ENHANCER_CHANNELS));
    if (rms < AUDIO_ENHANCER_RMS_FLOOR) {
        rms = AUDIO_ENHANCER_RMS_FLOOR;
    }

    float target_rms = (float)CONFIG_AUDIO_ENHANCER_TARGET_RMS / 32768.0f;
    float target_gain = target_rms / rms;
    float max_gain = (float)CONFIG_AUDIO_ENHANCER_MAX_GAIN_Q8 / 256.0f;

    if (rms < AUDIO_ENHANCER_LOW_LEVEL_RMS && target_gain > AUDIO_ENHANCER_LOW_LEVEL_MAX_GAIN) {
        target_gain = AUDIO_ENHANCER_LOW_LEVEL_MAX_GAIN;
    }

    if (target_gain < AUDIO_ENHANCER_MIN_COMPRESSOR_GAIN) {
        target_gain = AUDIO_ENHANCER_MIN_COMPRESSOR_GAIN;
    }
    if (target_gain > max_gain) {
        target_gain = max_gain;
    }

    float coeff = target_gain < s_enhancer.compressor_gain
        ? s_enhancer.attack_coeff
        : s_enhancer.release_coeff;

    s_enhancer.compressor_gain = (s_enhancer.compressor_gain * coeff) + (target_gain * (1.0f - coeff));
    return s_enhancer.compressor_gain;
}

static void audio_enhancer_gen_peaking(float *coeffs, float freq, float q_factor, float gain_db)
{
    if (q_factor <= 0.0001f) {
        q_factor = 0.0001f;
    }

    float a = powf(10.0f, gain_db / 40.0f);
    float omega = 2.0f * (float)M_PI * freq;
    float alpha = sinf(omega) / (2.0f * q_factor);
    float cosine = cosf(omega);
    float a0 = 1.0f + alpha / a;

    coeffs[0] = (1.0f + alpha * a) / a0;
    coeffs[1] = (-2.0f * cosine) / a0;
    coeffs[2] = (1.0f - alpha * a) / a0;
    coeffs[3] = (-2.0f * cosine) / a0;
    coeffs[4] = (1.0f - alpha / a) / a0;
}

static bool audio_enhancer_process_block(int16_t *samples, size_t sample_count)
{
    if (sample_count == 0 || (sample_count % AUDIO_ENHANCER_CHANNELS) != 0) {
        return true;
    }

    size_t frames = sample_count / AUDIO_ENHANCER_CHANNELS;
    if (frames > AUDIO_ENHANCER_MAX_FRAMES) {
        return false;
    }

    for (size_t i = 0; i < frames; i++) {
        s_enhancer.channel_frame[0][i] = (float)samples[i * AUDIO_ENHANCER_CHANNELS] / 32768.0f;
        s_enhancer.channel_frame[1][i] = (float)samples[i * AUDIO_ENHANCER_CHANNELS + 1] / 32768.0f;
    }

    for (size_t ch = 0; ch < AUDIO_ENHANCER_CHANNELS; ch++) {
        esp_err_t err = dsps_mulc_f32(s_enhancer.channel_frame[ch], s_enhancer.channel_frame[ch],
                                      (int)frames, (float)CONFIG_AUDIO_ENHANCER_PRE_GAIN_Q8 / 256.0f, 1, 1);
        if (err != ESP_OK) {
            return false;
        }
    }

    for (size_t stage = 0; stage < AUDIO_ENHANCER_BIQUADS; stage++) {
        for (size_t ch = 0; ch < AUDIO_ENHANCER_CHANNELS; ch++) {
            esp_err_t err = dsps_biquad_f32(s_enhancer.channel_frame[ch], s_enhancer.channel_frame[ch],
                                            (int)frames, s_enhancer.coeffs[stage],
                                            s_enhancer.biquad_state[stage][ch]);
            if (err != ESP_OK) {
                return false;
            }
        }
    }

    audio_enhancer_update_time_coeffs(sample_count);
    float frame_gain = audio_enhancer_frame_gain(s_enhancer.channel_frame, frames);
    for (size_t ch = 0; ch < AUDIO_ENHANCER_CHANNELS; ch++) {
        esp_err_t err = dsps_mulc_f32(s_enhancer.channel_frame[ch], s_enhancer.channel_frame[ch],
                                      (int)frames, frame_gain, 1, 1);
        if (err != ESP_OK) {
            return false;
        }
    }

    for (size_t i = 0; i < frames; i++) {
        samples[i * AUDIO_ENHANCER_CHANNELS] =
            audio_enhancer_float_to_i16(audio_enhancer_soft_limit(s_enhancer.channel_frame[0][i]));
        samples[i * AUDIO_ENHANCER_CHANNELS + 1] =
            audio_enhancer_float_to_i16(audio_enhancer_soft_limit(s_enhancer.channel_frame[1][i]));
    }
    return true;
}

void audio_enhancer_init(uint32_t sample_rate_hz)
{
    audio_enhancer_load_enabled();
    audio_enhancer_reset_processing_state();
    s_reset_pending = false;
    s_enhancer.sample_rate_hz = sample_rate_hz;
    s_enhancer.coeff_block_samples = 0;
    s_enhancer.ready = false;
    s_enhancer.error_logged = false;

    if (sample_rate_hz > 0) {
        float sample_rate = (float)sample_rate_hz;

        esp_err_t err = dsps_biquad_gen_hpf_f32(s_enhancer.coeffs[0], 20.0f / sample_rate, 0.707f);
        if (err == ESP_OK) {
            err = dsps_biquad_gen_lowShelf_f32(s_enhancer.coeffs[1], 110.0f / sample_rate,
                                               AUDIO_ENHANCER_LOW_SHELF_GAIN_DB, 0.7f);
        }
        audio_enhancer_gen_peaking(s_enhancer.coeffs[2], AUDIO_ENHANCER_BODY_FREQ_HZ / sample_rate,
                                   AUDIO_ENHANCER_BODY_Q, AUDIO_ENHANCER_BODY_GAIN_DB);
        audio_enhancer_gen_peaking(s_enhancer.coeffs[3], AUDIO_ENHANCER_PEAK_FREQ_HZ / sample_rate,
                                   AUDIO_ENHANCER_PEAK_Q, AUDIO_ENHANCER_PEAK_GAIN_DB);
        if (err == ESP_OK) {
            err = dsps_biquad_gen_highShelf_f32(s_enhancer.coeffs[4],
                                                AUDIO_ENHANCER_HIGH_SHELF_FREQ_HZ / sample_rate,
                                                AUDIO_ENHANCER_HIGH_SHELF_GAIN_DB,
                                                AUDIO_ENHANCER_HIGH_SHELF_Q);
        }
        if (err == ESP_OK) {
            audio_enhancer_gen_peaking(s_enhancer.coeffs[5], AUDIO_ENHANCER_AIR_PEAK_FREQ_HZ / sample_rate,
                                       AUDIO_ENHANCER_AIR_PEAK_Q, AUDIO_ENHANCER_AIR_PEAK_GAIN_DB);
        }

        if (err == ESP_OK) {
            s_enhancer.ready = true;
        } else {
            ESP_LOGE(TAG, "failed to initialize ESP-DSP biquad coefficients: %s", esp_err_to_name(err));
        }
    }
}

void audio_enhancer_process_i16(uint8_t *data, size_t len)
{
    if (!audio_enhancer_enabled() || !s_enhancer.ready || data == NULL || len < sizeof(int16_t)) {
        return;
    }

    if (s_reset_pending) {
        audio_enhancer_reset_processing_state();
        s_reset_pending = false;
    }

    int16_t *samples = (int16_t *)data;
    size_t sample_count = len / sizeof(int16_t);
    size_t offset = 0;
    while (offset + AUDIO_ENHANCER_CHANNELS <= sample_count) {
        size_t block_samples = sample_count - offset;
        if (block_samples > AUDIO_ENHANCER_MAX_SAMPLES) {
            block_samples = AUDIO_ENHANCER_MAX_SAMPLES;
        }
        block_samples -= block_samples % AUDIO_ENHANCER_CHANNELS;
        if (!audio_enhancer_process_block(samples + offset, block_samples)) {
            if (!s_enhancer.error_logged) {
                ESP_LOGE(TAG, "ESP-DSP processing failed; bypassing audio enhancer");
                s_enhancer.error_logged = true;
            }
            return;
        }
        offset += block_samples;
    }
}
