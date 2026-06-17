#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

esp_err_t audio_buffer_init(size_t frame_bytes, int bits_per_sample);
void audio_buffer_deinit(void);
void audio_buffer_reset(void);

bool audio_buffer_push_frame(const uint8_t *data, size_t len);
bool audio_buffer_pop(uint8_t *out, size_t out_cap, size_t *out_len);
size_t audio_buffer_fill_bytes(void);
