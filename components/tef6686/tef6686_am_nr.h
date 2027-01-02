// Pure-C AM/SSB dynamic noise reduction (NR) and SSB noise-floor tracker.
// Ported from PE5PVB TEF6686_ESP32 v3.0.0 TEF668X::updateLevel() / CutNoise().
// Host-compilable without ESP-IDF headers for deterministic unit testing.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TEF_AM_NR_PHASE_READS     8U
#define TEF_AM_NR_MAX_CUT_DB      20.0f
#define TEF_AM_NR_AM_ATTACK_DB    1.5f
#define TEF_AM_NR_AM_RELEASE_DB   4.0f
#define TEF_AM_NR_SSB_ATTACK_DB   2.0f
#define TEF_AM_NR_AM_HOLD_TICKS   20U
#define TEF_AM_NR_SSB_OPEN_TICKS  5U

typedef struct {
    float real;
    float imag;
    float average;
    float lowest;
    float lowest_before;
    float floor_set;
    float noise_cut_db;
    uint8_t count;
    uint8_t hold;
    uint8_t ssb_open;
    uint16_t last_tuned_am;
    uint8_t last_patch_variant;
} tef_am_nr_state_t;

typedef struct {
    bool write_floor;
    uint16_t shift;
    uint16_t level;
} tef_am_nr_ssb_floor_out_t;

void tef_am_nr_init(tef_am_nr_state_t *st);

// Reset per-station tracking on frequency or patch change.
// When patch_changed is true, also clears floor_set so DSP cells re-seed.
void tef_am_nr_reset_station(tef_am_nr_state_t *st, uint16_t tuned_am,
                             uint8_t patch_variant, bool patch_changed);

// Force attenuation to 0 dB immediately (when leaving AM/SSB or disabling NR).
// Returns true if integer dB attenuation changed.
bool tef_am_nr_clear_cut(tef_am_nr_state_t *st);

// Compute phase-coherence carrier metric (0..1) from consecutive DSP phase reads.
float tef_am_nr_update_carrier(tef_am_nr_state_t *st,
                               const uint16_t *phases,
                               size_t count);

// Step plain AM dynamic NR (100 ms cadence).
// Returns true if the integer dB volume attenuation changed.
bool tef_am_nr_step_am(tef_am_nr_state_t *st,
                       const uint16_t *phases,
                       size_t count,
                       bool nr_enabled,
                       float *out_carrier,
                       float *out_cut_db);

// Same as tef_am_nr_step_am but with an explicit maximum noise cut in dB
// (upstream AM uses 12 dB by default and 20 dB when NR is enabled).
bool tef_am_nr_step_am_limit(tef_am_nr_state_t *st,
                             const uint16_t *phases,
                             size_t count,
                             bool nr_enabled,
                             float max_cut_db,
                             float *out_carrier,
                             float *out_cut_db);

// Step SSB/CW/RTTY/PSK dynamic NR gate + noise floor tracker (100 ms cadence).
// Returns true if the integer dB volume attenuation changed.
bool tef_am_nr_step_ssb(tef_am_nr_state_t *st,
                        const uint16_t *phases,
                        size_t count,
                        uint16_t level,
                        uint16_t scale,
                        bool nr_enabled,
                        tef_am_nr_ssb_floor_out_t *floor_out,
                        float *out_cut_db);

// Current volume attenuation in 0.1 dB units (0..200, rounded to whole dB like upstream).
int16_t tef_am_nr_cut_db10(const tef_am_nr_state_t *st);
