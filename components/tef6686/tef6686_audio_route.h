// Pure-C single-source audio output routing policy for TEF6686.
// Ensures analog L/R DAC (AUDIO_SET_OUTPUT_SRC) and digital I2S (AUDIO_SET_DIG_IO)
// remain simultaneously enabled in DISC, lowif12, IQ, and normal AF modes whenever
// the board has an active I2S audio rate, without muting or disabling the peer path.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define TEF_AUDIO_SIG_DAC_LR        33U   // AUDIO_SET_OUTPUT_SRC signal: analog L/R DAC
#define TEF_AUDIO_SRC_ANALOG_DSP    224U  // Default DSP audio source (follows X[0751/0752] or X[18FC/18FD])
#define TEF_AUDIO_DIG_IO_OUT_SD1    33U   // AUDIO_SET_DIG_IO signal: IIS_SD_1 digital output
#define TEF_AUDIO_DIG_SRC_RADIO     16U   // Digital audio source feeding I2S output

typedef enum {
    TEF_ROUTE_MODE_AF = 0,
    TEF_ROUTE_MODE_DISC,
    TEF_ROUTE_MODE_LOWIF12,
    TEF_ROUTE_MODE_IQ_STEREO,
} tef_audio_route_mode_t;

typedef struct {
    tef_audio_route_mode_t mode;
    bool analog_enabled;
    uint16_t analog_signal;
    uint16_t analog_source;
    bool i2s_enabled;
    uint32_t i2s_rate_hz;
    bool chip_mute;
    bool bypass_postproc;
    bool stereo_iq_ptrs;
} tef_audio_route_plan_t;

// Compute the dual-output hardware routing state for the requested mode.
// When i2s_rate_hz == 0 (boards with BOARD_HAS_I2S_AUDIO == 0 such as DP-666,
// PE5PVB, and Attaky), i2s_enabled stays false so absent I2S pins are never driven.
void tef_audio_route_compute(tef_audio_route_mode_t mode,
                             uint32_t i2s_rate_hz,
                             bool normal_muted,
                             tef_audio_route_plan_t *out);
