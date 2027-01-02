/*  SPDX-License-Identifier: GPL-3.0-or-later
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 *
 *  Host-testable fixed digital gain for the TEF_IQ_MEMORY I2S->USB path.
 */

#ifndef TEF_STM32_AUDIO_GAIN_H
#define TEF_STM32_AUDIO_GAIN_H

#include <stdint.h>

/* Raw memory-IQ samples measured at +-55 LSB max; x256 maps them to ~+-14080
 * (43% full scale), leaving ~2.3x headroom before int16 clipping. */
#define STM32_IQ_MEM_GAIN 256U

static inline int16_t stm32_audio_gain_sample(int16_t sample, uint16_t gain)
{
    int32_t scaled = (int32_t)sample * (int32_t)gain;
    if (scaled > 32767) {
        return 32767;
    }
    if (scaled < -32768) {
        return -32768;
    }
    return (int16_t)scaled;
}

/* Packed stereo word: low 16 bits = first channel, high 16 bits = second. */
static inline uint32_t stm32_audio_gain_word_iq_mem(uint32_t word)
{
    int16_t l = stm32_audio_gain_sample((int16_t)(word & 0xFFFFU), STM32_IQ_MEM_GAIN);
    int16_t r = stm32_audio_gain_sample((int16_t)(word >> 16), STM32_IQ_MEM_GAIN);
    return (uint32_t)(uint16_t)l | ((uint32_t)(uint16_t)r << 16);
}

#endif /* TEF_STM32_AUDIO_GAIN_H */
