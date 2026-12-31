#pragma once

#include "esp_err.h"
#include "i2s_pin_config.h"
#include "sdkconfig.h"
#include <stdbool.h>
#include <stdint.h>

#ifndef CONFIG_AUDIO_EXTERNAL_I2S_MCLK_PIN
#define CONFIG_AUDIO_EXTERNAL_I2S_MCLK_PIN 7
#endif

#ifndef CONFIG_AUDIO_BCLK_PIN
#define CONFIG_AUDIO_BCLK_PIN I2S_DEFAULT_BCLK_PIN
#endif

#ifndef CONFIG_AUDIO_WS_PIN
#define CONFIG_AUDIO_WS_PIN I2S_DEFAULT_WS_PIN
#endif

#ifndef CONFIG_AUDIO_DATA_PIN
#define CONFIG_AUDIO_DATA_PIN I2S_DEFAULT_DIN_PIN
#endif

#define AUDIO_PROFILE_FIXED_SAMPLE_RATE 48000
#define AUDIO_PROFILE_MAX_I2S_BITS_PER_SAMPLE 32
#define AUDIO_PROFILE_MAX_I2S_BYTES_PER_SAMPLE (AUDIO_PROFILE_MAX_I2S_BITS_PER_SAMPLE / 8)
#define AUDIO_PROFILE_MAX_USB_BITS_PER_SAMPLE 16
#define AUDIO_PROFILE_MAX_USB_BYTES_PER_SAMPLE (AUDIO_PROFILE_MAX_USB_BITS_PER_SAMPLE / 8)

#define AUDIO_PROFILE_TEF_I2S_OUTPUT CONFIG_TEF6686_ENABLE_DIGITAL_I2S_OUTPUT
#define AUDIO_PROFILE_TEF_I2S_OUTPUT_SAMPLE_RATE AUDIO_PROFILE_FIXED_SAMPLE_RATE

typedef struct {
    audio_input_profile_t id;
    const char *name;
    bool i2s_enabled;
    bool i2s_master;
    int bclk_pin;
    int ws_pin;
    int data_pin;
    int mclk_pin;
    uint32_t sample_rate;
    int i2s_bits_per_sample;
    int usb_bits_per_sample;
    uint16_t usb_ep_size;
} audio_profile_config_t;

void audio_profile_set_board_policy(const i2s_board_pin_policy_t *policy);
const i2s_board_pin_policy_t *audio_profile_get_board_policy(void);

esp_err_t audio_profile_init(void);
const audio_profile_config_t *audio_profile_get_active(void);
const audio_profile_config_t *audio_profile_get_default(void);
const audio_profile_config_t *audio_profile_get(audio_input_profile_t profile);
const char *audio_profile_name(audio_input_profile_t profile);
bool audio_profile_parse_name(const char *name, audio_input_profile_t *profile);

bool audio_profile_get_saved(audio_input_profile_t *out_profile);
audio_input_profile_t audio_profile_get_next(void);
i2s_pin_set_t audio_profile_get_active_pins(void);
i2s_pin_set_t audio_profile_get_saved_pins(void);
i2s_pin_set_t audio_profile_get_custom_pins(void);
bool audio_profile_reboot_required(void);

i2s_pin_validation_t audio_profile_validate_custom_pins(const i2s_pin_set_t *pins);
esp_err_t audio_profile_save(audio_input_profile_t profile);
esp_err_t audio_profile_save_with_pins(audio_input_profile_t profile,
                                       const i2s_pin_set_t *custom_pins,
                                       i2s_pin_validation_t *out_validation);
esp_err_t audio_profile_clear_saved(void);
