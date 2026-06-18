#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void audio_enhancer_init(uint32_t sample_rate_hz);
bool audio_enhancer_enabled(void);
void audio_enhancer_process_i16(uint8_t *data, size_t len);
