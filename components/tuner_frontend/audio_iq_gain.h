#pragma once

#include <stdbool.h>
#include <stdint.h>

// Fixed x256 saturating digital gain for TEF_IQ_MEMORY raw samples.
// Raw memory IQ samples are only about +-55 LSB; x256 maps them to roughly
// +-14080 (43% full scale) while clipping instead of wrapping at int16 limits.
#define AUDIO_IQ_MEM_GAIN 256U

static inline int16_t audio_iq_mem_gain_sample(int16_t sample, uint16_t gain)
{
    int32_t scaled = (int32_t)sample * (int32_t)gain;
    if (scaled > INT16_MAX) {
        return INT16_MAX;
    }
    if (scaled < INT16_MIN) {
        return INT16_MIN;
    }
    return (int16_t)scaled;
}

static inline void audio_iq_mem_gain_store(bool *flag, bool enabled)
{
    __atomic_store_n(flag, enabled, __ATOMIC_RELEASE);
}

static inline bool audio_iq_mem_gain_load(const bool *flag)
{
    return __atomic_load_n(flag, __ATOMIC_ACQUIRE);
}
