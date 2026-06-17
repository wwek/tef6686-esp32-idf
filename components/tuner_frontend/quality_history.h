#pragma once

#include "tef6686.h"
#include <stdbool.h>
#include <stddef.h>

#define QUALITY_HISTORY_MAX_SAMPLES 3U

typedef struct {
    tef_quality_t samples[QUALITY_HISTORY_MAX_SAMPLES];
    size_t next;
    size_t count;
} quality_history_t;

void quality_history_reset(quality_history_t *history);
bool quality_history_add(quality_history_t *history, const tef_quality_t *sample);
size_t quality_history_count(const quality_history_t *history);
bool quality_history_latest(const quality_history_t *history, tef_quality_t *out);
bool quality_history_average(const quality_history_t *history, tef_quality_t *out);
