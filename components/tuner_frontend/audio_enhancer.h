#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

void audio_enhancer_init(uint32_t sample_rate_hz);
bool audio_enhancer_enabled(void);
esp_err_t audio_enhancer_set_enabled(bool enabled);
void audio_enhancer_process_i16(uint8_t *data, size_t len);
