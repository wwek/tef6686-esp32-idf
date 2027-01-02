// Pure-C DSP tuning parameter model and strict range guards shared by the
// TEF6686 driver, tuner_controller, NVS settings, Web API and XDR @OPT.
// Host-compilable without ESP-IDF headers.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Hardware/upstream safe ranges (PE5PVB v3.0.0 menu and TEF6686 UM limits).
#define TUNER_DSP_FM_NB_MIN          50U
#define TUNER_DSP_FM_NB_MAX          150U
#define TUNER_DSP_HIGHCUT_LEVEL_MIN  15U
#define TUNER_DSP_HIGHCUT_LEVEL_MAX  70U
#define TUNER_DSP_HIGHCUT_OFF_MIN    20U
#define TUNER_DSP_HIGHCUT_OFF_MAX    60U
#define TUNER_DSP_LOWCUT_MIN         10U
#define TUNER_DSP_LOWCUT_MAX         200U
#define TUNER_DSP_STEREO_LEVEL_MIN   30U
#define TUNER_DSP_STEREO_LEVEL_MAX   60U
#define TUNER_DSP_STHIBLEND_LEVEL_MIN 15U
#define TUNER_DSP_STHIBLEND_LEVEL_MAX 70U
#define TUNER_DSP_AM_ATTENUATION_MAX 36U
#define TUNER_DSP_FM_LEVEL_OFF_MIN   (-25)
#define TUNER_DSP_FM_LEVEL_OFF_MAX   15
#define TUNER_DSP_AM_LEVEL_OFF_MIN   (-41)
#define TUNER_DSP_AM_LEVEL_OFF_MAX   15

typedef struct {
    uint16_t fm_nb;             // 0=off, 50..150 %
    uint8_t highcut_level;      // 15..70 (x100 Hz)
    uint8_t highcut_offset;     // 0=off, 20..60 dBuV
    bool lowcut_on;             // low-cut filter enable
    uint8_t lowcut_max;         // 10..200 Hz
    uint8_t lowcut_min;         // 10..200 Hz
    uint8_t stereo_level;       // 0=off, 30..60 dBuV
    uint8_t st_hiblend_level;   // 15..70 (x100 Hz)
    uint8_t st_hiblend_offset;  // 0=off, 20..60 dBuV
    uint8_t am_attenuation;     // 0..36 dB
    int8_t fm_level_offset;     // -25..15 dB
    int8_t am_level_offset;     // -41..15 dB
    bool fm_extend_bw;          // FM extended bandwidth option
} tuner_dsp_settings_t;

static inline void tuner_dsp_settings_default(tuner_dsp_settings_t *s)
{
    if (s == 0) {
        return;
    }
    s->fm_nb = 0U;
    s->highcut_level = 70U;
    s->highcut_offset = 0U;
    s->lowcut_on = false;
    s->lowcut_max = 100U;
    s->lowcut_min = 20U;
    s->stereo_level = 40U;
    s->st_hiblend_level = 70U;
    s->st_hiblend_offset = 0U;
    s->am_attenuation = 0U;
    s->fm_level_offset = 0;
    s->am_level_offset = 0;
    s->fm_extend_bw = false;
}

static inline bool tuner_dsp_fm_nb_valid(uint16_t v)
{
    return v == 0U || (v >= TUNER_DSP_FM_NB_MIN && v <= TUNER_DSP_FM_NB_MAX);
}

static inline bool tuner_dsp_highcut_level_valid(uint16_t v)
{
    return v >= TUNER_DSP_HIGHCUT_LEVEL_MIN && v <= TUNER_DSP_HIGHCUT_LEVEL_MAX;
}

static inline bool tuner_dsp_highcut_offset_valid(uint16_t v)
{
    return v == 0U || (v >= TUNER_DSP_HIGHCUT_OFF_MIN && v <= TUNER_DSP_HIGHCUT_OFF_MAX);
}

static inline bool tuner_dsp_lowcut_valid(uint16_t v)
{
    return v >= TUNER_DSP_LOWCUT_MIN && v <= TUNER_DSP_LOWCUT_MAX;
}

static inline bool tuner_dsp_stereo_level_valid(uint16_t v)
{
    return v == 0U || (v >= TUNER_DSP_STEREO_LEVEL_MIN && v <= TUNER_DSP_STEREO_LEVEL_MAX);
}

static inline bool tuner_dsp_sthiblend_level_valid(uint16_t v)
{
    return v >= TUNER_DSP_STHIBLEND_LEVEL_MIN && v <= TUNER_DSP_STHIBLEND_LEVEL_MAX;
}

static inline bool tuner_dsp_sthiblend_offset_valid(uint16_t v)
{
    return v == 0U || (v >= TUNER_DSP_HIGHCUT_OFF_MIN && v <= TUNER_DSP_HIGHCUT_OFF_MAX);
}

static inline bool tuner_dsp_am_attenuation_valid(uint16_t v)
{
    return v <= TUNER_DSP_AM_ATTENUATION_MAX;
}

static inline bool tuner_dsp_fm_level_offset_valid(int32_t v)
{
    return v >= TUNER_DSP_FM_LEVEL_OFF_MIN && v <= TUNER_DSP_FM_LEVEL_OFF_MAX;
}

static inline bool tuner_dsp_am_level_offset_valid(int32_t v)
{
    return v >= TUNER_DSP_AM_LEVEL_OFF_MIN && v <= TUNER_DSP_AM_LEVEL_OFF_MAX;
}

static inline bool tuner_dsp_settings_valid(const tuner_dsp_settings_t *s)
{
    if (s == 0) {
        return false;
    }
    if (!tuner_dsp_fm_nb_valid(s->fm_nb) ||
        !tuner_dsp_highcut_level_valid(s->highcut_level) ||
        !tuner_dsp_highcut_offset_valid(s->highcut_offset) ||
        !tuner_dsp_lowcut_valid(s->lowcut_max) ||
        !tuner_dsp_lowcut_valid(s->lowcut_min) ||
        s->lowcut_max < s->lowcut_min ||
        !tuner_dsp_stereo_level_valid(s->stereo_level) ||
        !tuner_dsp_sthiblend_level_valid(s->st_hiblend_level) ||
        !tuner_dsp_sthiblend_offset_valid(s->st_hiblend_offset) ||
        !tuner_dsp_am_attenuation_valid(s->am_attenuation) ||
        !tuner_dsp_fm_level_offset_valid(s->fm_level_offset) ||
        !tuner_dsp_am_level_offset_valid(s->am_level_offset)) {
        return false;
    }
    return true;
}
