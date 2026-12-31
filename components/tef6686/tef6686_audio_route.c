#include "tef6686_audio_route.h"

#include <string.h>

void tef_audio_route_compute(tef_audio_route_mode_t mode,
                             uint32_t i2s_rate_hz,
                             bool normal_muted,
                             tef_audio_route_plan_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->mode = mode;

    // Both analog L/R DAC (signal=128) and digital IIS_SD_1 (signal=33) draw
    // from source=224 (audio processor, following X[0751/0752] on V102 or
    // X[18FC/18FD] on V205). Never disable one path to enable the other.
    out->analog_enabled = true;
    out->analog_signal = TEF_AUDIO_SIG_DAC_LR;
    out->analog_source = TEF_AUDIO_SRC_ANALOG_DSP;

    if (i2s_rate_hz != 0U) {
        out->i2s_enabled = true;
        out->i2s_signal = TEF_AUDIO_SIG_IIS_SD_1;
        out->i2s_source = TEF_AUDIO_SRC_ANALOG_DSP;
        out->i2s_rate_hz = i2s_rate_hz;
    }

    const bool is_raw = (mode != TEF_ROUTE_MODE_AF);
    out->bypass_postproc = is_raw;
    out->stereo_iq_ptrs = (mode == TEF_ROUTE_MODE_IQ_STEREO);
    // Raw DISC/lowif12/IQ must stay unmuted at 0 dB on the TEF6686 core so both
    // the analog DAC (e.g. 3.5 mm jack) and digital I2S stream carry the raw tap.
    out->chip_mute = is_raw ? false : normal_muted;
}
