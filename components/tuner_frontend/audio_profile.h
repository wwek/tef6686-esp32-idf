#pragma once

#include "esp_err.h"
#include "sdkconfig.h"
#include <stdbool.h>
#include <stdint.h>

#ifndef CONFIG_AUDIO_EXTERNAL_I2S_MCLK_PIN
#define CONFIG_AUDIO_EXTERNAL_I2S_MCLK_PIN 7
#endif

#define AUDIO_PROFILE_FIXED_SAMPLE_RATE 48000
#define AUDIO_PROFILE_MAX_I2S_BITS_PER_SAMPLE 32
#define AUDIO_PROFILE_MAX_I2S_BYTES_PER_SAMPLE (AUDIO_PROFILE_MAX_I2S_BITS_PER_SAMPLE / 8)
#define AUDIO_PROFILE_MAX_USB_BITS_PER_SAMPLE 16
#define AUDIO_PROFILE_MAX_USB_BYTES_PER_SAMPLE (AUDIO_PROFILE_MAX_USB_BITS_PER_SAMPLE / 8)

#define AUDIO_PROFILE_TEF_I2S_OUTPUT CONFIG_TEF6686_ENABLE_DIGITAL_I2S_OUTPUT
#define AUDIO_PROFILE_TEF_I2S_OUTPUT_SAMPLE_RATE AUDIO_PROFILE_FIXED_SAMPLE_RATE

typedef enum {
    AUDIO_INPUT_PROFILE_TEF6686_I2S = 0,
    AUDIO_INPUT_PROFILE_EXTERNAL_I2S = 1,
} audio_input_profile_t;

typedef struct {
    audio_input_profile_t id;
    const char *name;
    bool i2s_master;
    int mclk_pin;
    uint32_t sample_rate;
    int i2s_bits_per_sample;
    int usb_bits_per_sample;
    int usb_gain_q8;
    uint16_t usb_ep_size;
} audio_profile_config_t;

esp_err_t audio_profile_init(void);
const audio_profile_config_t *audio_profile_get_active(void);
const audio_profile_config_t *audio_profile_get_default(void);
const audio_profile_config_t *audio_profile_get(audio_input_profile_t profile);
const char *audio_profile_name(audio_input_profile_t profile);
bool audio_profile_parse_name(const char *name, audio_input_profile_t *profile);
esp_err_t audio_profile_save(audio_input_profile_t profile);
esp_err_t audio_profile_clear_saved(void);
