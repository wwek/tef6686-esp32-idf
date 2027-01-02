// Pure-C carrier-to-noise ratio (CNR) estimation ported from PE5PVB v3.0.0
// MeasureStrength() / MeasurePhase() / SetCarrierNoise() (TEF668X.cpp:889-935).
// Host-compilable without ESP-IDF headers for deterministic unit testing.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TEF_CNR_STRENGTH_READS  16U
#define TEF_CNR_PHASE_RING      64U
#define TEF_CNR_PHASE_MIN_USED  28U

typedef struct {
    double second;
    double fourth;
    uint8_t carrier_reads;
    float phase_last[TEF_CNR_PHASE_RING];
    uint8_t phase_next;
    uint8_t phase_used;
    float carrier_noise; // dB, 0..60
} tef_cnr_state_t;

void tef_cnr_reset(tef_cnr_state_t *st);
// FM/NFM strength moment estimator (upstream MeasureStrength). values are
// raw signed DSP memory reads; count is normally 16 with 1 or 8 cells.
void tef_cnr_measure_strength(tef_cnr_state_t *st, const int16_t *values, size_t count);
// AM phase-jitter median estimator (upstream MeasurePhase). turns are in radians.
void tef_cnr_measure_phase(tef_cnr_state_t *st, const float *turns, size_t count);
// SSB amplitude-ratio CNR update (upstream updateLevel ratio path).
void tef_cnr_set_amplitude_ratio(tef_cnr_state_t *st, float ratio);
// Mark one SSB level read (upstream: reset/seed carrierReads = 1).
void tef_cnr_note_ssb_read(tef_cnr_state_t *st);
// Current SNR in whole dB (upstream snr = carrierNoise + 0.5f).
int8_t tef_cnr_snr_db(const tef_cnr_state_t *st);
