#include "audio_enhancer.h"

#include "esp_dsp.h"
#include "esp_log.h"
#include "nvs.h"
#include "sdkconfig.h"
#include <limits.h>
#include <math.h>
#include <string.h>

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
#define AUDIO_ENHANCER_NVS_NAMESPACE "audio"
#define AUDIO_ENHANCER_NVS_ENABLED_KEY "enhancer"
#define AUDIO_ENHANCER_NVS_PRESET_KEY "enh_preset"

typedef struct {
    audio_enhancer_preset_t id;
    const char *name;
    uint16_t pre_gain_q8;
    uint16_t target_rms;
    uint16_t max_gain_q8;
    float low_level_max_gain;
    float hpf_hz;
    float low_shelf_hz;
    float low_shelf_gain_db;
    float body_hz;
    float body_q;
    float body_gain_db;
    float peak_hz;
    float peak_q;
    float peak_gain_db;
    float high_shelf_hz;
    float high_shelf_gain_db;
    float high_shelf_q;
    float air_hz;
    float air_q;
    float air_gain_db;
} audio_enhancer_preset_config_t;

static const audio_enhancer_preset_config_t s_presets[] = {
    {
        .id = AUDIO_ENHANCER_PRESET_EXTERNAL_ADC,
        .name = "external_adc",
        .pre_gain_q8 = CONFIG_AUDIO_ENHANCER_PRE_GAIN_Q8,
        .target_rms = CONFIG_AUDIO_ENHANCER_TARGET_RMS,
        .max_gain_q8 = CONFIG_AUDIO_ENHANCER_MAX_GAIN_Q8,
        .low_level_max_gain = 1.8f,
        .hpf_hz = 20.0f,
        .low_shelf_hz = 110.0f,
        .low_shelf_gain_db = 3.0f,
        .body_hz = 750.0f,
        .body_q = 0.8f,
        .body_gain_db = 11.0f,
        .peak_hz = 2200.0f,
        .peak_q = 0.9f,
        .peak_gain_db = 17.0f,
        .high_shelf_hz = 3500.0f,
        .high_shelf_gain_db = 19.0f,
        .high_shelf_q = 0.75f,
        .air_hz = 10500.0f,
        .air_q = 0.9f,
        .air_gain_db = 8.0f,
    },
    {
        .id = AUDIO_ENHANCER_PRESET_TEF_DIGITAL_CLEAN,
        .name = "tef_digital_clean",
        .pre_gain_q8 = 320,
        .target_rms = 8500,
        .max_gain_q8 = 640,
        .low_level_max_gain = 1.4f,
        .hpf_hz = 30.0f,
        .low_shelf_hz = 120.0f,
        .low_shelf_gain_db = 0.0f,
        .body_hz = 700.0f,
        .body_q = 0.9f,
        .body_gain_db = 1.5f,
        .peak_hz = 2500.0f,
        .peak_q = 0.9f,
        .peak_gain_db = 2.0f,
        .high_shelf_hz = 4200.0f,
        .high_shelf_gain_db = 1.5f,
        .high_shelf_q = 0.8f,
        .air_hz = 10000.0f,
        .air_q = 0.9f,
        .air_gain_db = 0.0f,
    },
    {
        .id = AUDIO_ENHANCER_PRESET_VOICE_CLARITY,
        .name = "voice_clarity",
        .pre_gain_q8 = 320,
        .target_rms = 9000,
        .max_gain_q8 = 768,
        .low_level_max_gain = 1.5f,
        .hpf_hz = 90.0f,
        .low_shelf_hz = 160.0f,
        .low_shelf_gain_db = -4.0f,
        .body_hz = 900.0f,
        .body_q = 0.8f,
        .body_gain_db = 2.5f,
        .peak_hz = 2800.0f,
        .peak_q = 0.9f,
        .peak_gain_db = 4.0f,
        .high_shelf_hz = 5200.0f,
        .high_shelf_gain_db = 2.0f,
        .high_shelf_q = 0.8f,
        .air_hz = 10500.0f,
        .air_q = 0.9f,
        .air_gain_db = -2.0f,
    },
    {
        .id = AUDIO_ENHANCER_PRESET_WEAK_SIGNAL_SOFT,
        .name = "weak_signal_soft",
        .pre_gain_q8 = 288,
        .target_rms = 7200,
        .max_gain_q8 = 512,
        .low_level_max_gain = 1.2f,
        .hpf_hz = 80.0f,
        .low_shelf_hz = 160.0f,
        .low_shelf_gain_db = -3.0f,
        .body_hz = 750.0f,
        .body_q = 0.8f,
        .body_gain_db = 1.0f,
        .peak_hz = 2400.0f,
        .peak_q = 0.9f,
        .peak_gain_db = 1.5f,
        .high_shelf_hz = 3600.0f,
        .high_shelf_gain_db = -4.0f,
        .high_shelf_q = 0.75f,
        .air_hz = 9500.0f,
        .air_q = 0.9f,
        .air_gain_db = -6.0f,
    },
};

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

static void audio_enhancer_gen_peaking(float *coeffs, float freq, float q_factor, float gain_db);

static audio_enhancer_state_t s_enhancer = {
    .compressor_gain = 1.0f,
    .attack_coeff = 0.99f,
    .release_coeff = 0.999f,
};
static volatile bool s_runtime_enabled;
static audio_enhancer_preset_t s_preset = AUDIO_ENHANCER_PRESET_EXTERNAL_ADC;
static volatile audio_enhancer_preset_t s_requested_preset = AUDIO_ENHANCER_PRESET_EXTERNAL_ADC;
static volatile bool s_preset_pending;
static volatile bool s_reset_pending;
static bool s_has_persisted_enabled;
static bool s_persisted_enabled;
static bool s_has_persisted_preset;
static audio_enhancer_preset_t s_persisted_preset = AUDIO_ENHANCER_PRESET_EXTERNAL_ADC;

static const audio_enhancer_preset_config_t *audio_enhancer_preset_config(audio_enhancer_preset_t preset)
{
    for (size_t i = 0; i < sizeof(s_presets) / sizeof(s_presets[0]); i++) {
        if (s_presets[i].id == preset) {
            return &s_presets[i];
        }
    }
    return &s_presets[0];
}

static void audio_enhancer_load_config(void)
{
    s_runtime_enabled = false;
    s_preset = AUDIO_ENHANCER_PRESET_EXTERNAL_ADC;
    s_requested_preset = AUDIO_ENHANCER_PRESET_EXTERNAL_ADC;
    s_preset_pending = false;
    s_has_persisted_enabled = false;
    s_persisted_enabled = false;
    s_has_persisted_preset = false;
    s_persisted_preset = AUDIO_ENHANCER_PRESET_EXTERNAL_ADC;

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
    if (err == ESP_OK) {
        s_persisted_enabled = stored != 0;
        s_has_persisted_enabled = true;
        s_runtime_enabled = CONFIG_AUDIO_ENHANCER_ENABLE && s_persisted_enabled;
    } else if (err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "read audio enhancer state failed: %s", esp_err_to_name(err));
    }

    err = nvs_get_u8(handle, AUDIO_ENHANCER_NVS_PRESET_KEY, &stored);
    nvs_close(handle);
    if (err == ESP_OK && audio_enhancer_preset_config((audio_enhancer_preset_t)stored)->id == stored) {
        s_preset = (audio_enhancer_preset_t)stored;
        s_requested_preset = s_preset;
        s_persisted_preset = s_preset;
        s_has_persisted_preset = true;
    } else if (err != ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "read audio enhancer preset failed: %s", esp_err_to_name(err));
    }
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

    if (!(s_has_persisted_enabled && s_persisted_enabled == enabled)) {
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
        s_persisted_enabled = enabled;
        s_has_persisted_enabled = true;
    }

    s_runtime_enabled = enabled;
    s_reset_pending = true;
    ESP_LOGI(TAG, "audio enhancer %s", enabled ? "enabled" : "disabled");
    return ESP_OK;
}

audio_enhancer_preset_t audio_enhancer_get_preset(void)
{
    return s_requested_preset;
}

const char *audio_enhancer_preset_name(audio_enhancer_preset_t preset)
{
    return audio_enhancer_preset_config(preset)->name;
}

bool audio_enhancer_parse_preset(const char *name, audio_enhancer_preset_t *preset)
{
    if (name == NULL || preset == NULL) {
        return false;
    }

    for (size_t i = 0; i < sizeof(s_presets) / sizeof(s_presets[0]); i++) {
        if (strcmp(name, s_presets[i].name) == 0) {
            *preset = s_presets[i].id;
            return true;
        }
    }
    return false;
}

static esp_err_t audio_enhancer_build_coeffs(void)
{
    s_enhancer.ready = false;
    s_enhancer.error_logged = false;

    if (s_enhancer.sample_rate_hz == 0) {
        return ESP_ERR_INVALID_STATE;
    }

    const audio_enhancer_preset_config_t *preset = audio_enhancer_preset_config(s_preset);
    float sample_rate = (float)s_enhancer.sample_rate_hz;

    esp_err_t err = dsps_biquad_gen_hpf_f32(s_enhancer.coeffs[0], preset->hpf_hz / sample_rate, 0.707f);
    if (err == ESP_OK) {
        err = dsps_biquad_gen_lowShelf_f32(s_enhancer.coeffs[1], preset->low_shelf_hz / sample_rate,
                                           preset->low_shelf_gain_db, 0.7f);
    }
    audio_enhancer_gen_peaking(s_enhancer.coeffs[2], preset->body_hz / sample_rate,
                               preset->body_q, preset->body_gain_db);
    audio_enhancer_gen_peaking(s_enhancer.coeffs[3], preset->peak_hz / sample_rate,
                               preset->peak_q, preset->peak_gain_db);
    if (err == ESP_OK) {
        err = dsps_biquad_gen_highShelf_f32(s_enhancer.coeffs[4],
                                            preset->high_shelf_hz / sample_rate,
                                            preset->high_shelf_gain_db,
                                            preset->high_shelf_q);
    }
    if (err == ESP_OK) {
        audio_enhancer_gen_peaking(s_enhancer.coeffs[5], preset->air_hz / sample_rate,
                                   preset->air_q, preset->air_gain_db);
        s_enhancer.ready = true;
        ESP_LOGI(TAG, "audio enhancer preset loaded: %s", preset->name);
    }
    return err;
}

esp_err_t audio_enhancer_set_preset(audio_enhancer_preset_t preset)
{
    if (audio_enhancer_preset_config(preset)->id != preset) {
        return ESP_ERR_INVALID_ARG;
    }

    if (!(s_has_persisted_preset && s_persisted_preset == preset)) {
        nvs_handle_t handle;
        esp_err_t err = nvs_open(AUDIO_ENHANCER_NVS_NAMESPACE, NVS_READWRITE, &handle);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "open audio enhancer NVS for preset failed: %s", esp_err_to_name(err));
            return err;
        }

        err = nvs_set_u8(handle, AUDIO_ENHANCER_NVS_PRESET_KEY, (uint8_t)preset);
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        nvs_close(handle);

        if (err != ESP_OK) {
            ESP_LOGE(TAG, "save audio enhancer preset failed: %s", esp_err_to_name(err));
            return err;
        }
        s_persisted_preset = preset;
        s_has_persisted_preset = true;
    }

    s_requested_preset = preset;
    s_preset_pending = true;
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

    const audio_enhancer_preset_config_t *preset = audio_enhancer_preset_config(s_preset);
    float target_rms = (float)preset->target_rms / 32768.0f;
    float target_gain = target_rms / rms;
    float max_gain = (float)preset->max_gain_q8 / 256.0f;

    if (rms < AUDIO_ENHANCER_LOW_LEVEL_RMS && target_gain > preset->low_level_max_gain) {
        target_gain = preset->low_level_max_gain;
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
        const audio_enhancer_preset_config_t *preset = audio_enhancer_preset_config(s_preset);
        esp_err_t err = dsps_mulc_f32(s_enhancer.channel_frame[ch], s_enhancer.channel_frame[ch],
                                      (int)frames, (float)preset->pre_gain_q8 / 256.0f, 1, 1);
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
    audio_enhancer_load_config();
    audio_enhancer_reset_processing_state();
    s_reset_pending = false;
    s_enhancer.sample_rate_hz = sample_rate_hz;
    s_enhancer.coeff_block_samples = 0;

    if (sample_rate_hz > 0) {
        esp_err_t err = audio_enhancer_build_coeffs();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "failed to initialize ESP-DSP biquad coefficients: %s", esp_err_to_name(err));
        }
    }
}

void audio_enhancer_process_i16(uint8_t *data, size_t len)
{
    if (!audio_enhancer_enabled() || data == NULL || len < sizeof(int16_t)) {
        return;
    }

    if (s_preset_pending) {
        s_preset = s_requested_preset;
        s_preset_pending = false;
        esp_err_t err = audio_enhancer_build_coeffs();
        if (err != ESP_OK) {
            if (!s_enhancer.error_logged) {
                ESP_LOGE(TAG, "failed to apply audio enhancer preset: %s", esp_err_to_name(err));
                s_enhancer.error_logged = true;
            }
            return;
        }
        audio_enhancer_reset_processing_state();
    }

    if (s_reset_pending) {
        audio_enhancer_reset_processing_state();
        s_reset_pending = false;
    }

    if (!s_enhancer.ready) {
        return;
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
