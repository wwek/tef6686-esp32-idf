// Pure-C single-source audio output routing policy for TEF6686.
// Register definitions verified against NXP User Manual TEF6686 Rev 1.6 (Sections 3.33-3.35):
//   - AUDIO cmd 13 Set_Output_Source: signal=128 (DAC L/R), signal=33 (IIS_SD_1),
//     source=224 (audio processor default, follows X[0751/0752] or X[18FC/18FD]).
//   - AUDIO cmd 22 Set_Dig_IO: (signal=33, mode=2 output, format=16 I2S 16-bit,
//     operation=256 master, samplerate in 10 Hz units).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define TEF_AUDIO_SIG_DAC_LR        128U  // 0x0080: Analog DAC L/R output
#define TEF_AUDIO_SIG_IIS_SD_1      33U   // 0x0021: Digital I2S output IIS_SD_1
#define TEF_AUDIO_SRC_ANALOG_DSP    224U  // 0x00E0: Audio processor (default)

#define TEF_AUDIO_DIG_MODE_OUT      2U    // Set_Dig_IO mode: output
#define TEF_AUDIO_DIG_FMT_I2S_16    16U   // Set_Dig_IO format: I2S 16-bit
#define TEF_AUDIO_DIG_OP_MASTER     256U  // Set_Dig_IO operation: master (drives BCK/WS)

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
    uint16_t i2s_signal;
    uint16_t i2s_source;
    uint32_t i2s_rate_hz;
    bool chip_mute;
    bool bypass_postproc;
    bool stereo_iq_ptrs;
} tef_audio_route_plan_t;

// Compute the dual-output hardware routing state for the requested mode.
// Analog DAC L/R (signal=128, source=224) is always enabled.
// When i2s_rate_hz == 0 (boards with BOARD_HAS_I2S_AUDIO == 0 such as DP-666,
// PE5PVB, and Attaky), i2s_enabled is false and i2s_signal/i2s_source are 0 so
// absent IIS_SD_1/BCK/WS pins are never configured or driven.
void tef_audio_route_compute(tef_audio_route_mode_t mode,
                             uint32_t i2s_rate_hz,
                             bool normal_muted,
                             tef_audio_route_plan_t *out);
