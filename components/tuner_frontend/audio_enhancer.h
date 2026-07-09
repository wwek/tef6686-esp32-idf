#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

typedef enum {
    AUDIO_ENHANCER_PRESET_EXTERNAL_ADC = 0,
    AUDIO_ENHANCER_PRESET_TEF_DIGITAL_CLEAN,
    AUDIO_ENHANCER_PRESET_VOICE_CLARITY,
    AUDIO_ENHANCER_PRESET_WEAK_SIGNAL_SOFT,
} audio_enhancer_preset_t;

void audio_enhancer_init(uint32_t sample_rate_hz);
bool audio_enhancer_enabled(void);
esp_err_t audio_enhancer_set_enabled(bool enabled);
audio_enhancer_preset_t audio_enhancer_get_preset(void);
const char *audio_enhancer_preset_name(audio_enhancer_preset_t preset);
bool audio_enhancer_parse_preset(const char *name, audio_enhancer_preset_t *preset);
esp_err_t audio_enhancer_set_preset(audio_enhancer_preset_t preset);
void audio_enhancer_process_i16(uint8_t *data, size_t len);
