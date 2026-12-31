#pragma once

#include "esp_err.h"
#include "tef6686.h"
#include <stdbool.h>
#include <stdint.h>

#define TUNER_MPX_DISPLAY_BINS 292U
#define TUNER_SWEEP_MAX_POINTS 512U
#define TUNER_SWEEP_LEVEL_NONE INT16_MIN

typedef struct {
    bool valid;
    bool polar;
    bool oirt;
    uint32_t freq_hz;
    uint32_t sample_rate_hz;
    uint16_t peak_dev_khz10;
    float pilot_khz;
    float rds_khz;
    float mpx_power_dbr;
    float hi_sub_khz;      // Strongest spike in 66.5..hi_max_khz (0 if none above floor)
    float hi_sub_db;       // Level relative to 75 kHz full deviation (dB)
    float hi_sub_prom_db;  // Prominence above 10th-percentile floor (dB)
    float hi_max_khz;      // Effective upper frequency covered by raw FFT bins (kHz)
    uint8_t range_db;
    // Normalized bin heights 1..201 covering 0..73 kHz at 250 Hz/bin
    // (0 dB = 75 kHz deviation, bottom = -range_db dB).
    uint8_t bins[TUNER_MPX_DISPLAY_BINS];
} tuner_mpx_spectrum_t;

// Pure host-testable MPX analysis helpers operating on raw linear power bins.
float tuner_mpx_parabolic_peak_khz(const float *power, int bins, float bin_hz,
                                   float from_hz, float to_hz, float *out_peak_db);
void tuner_mpx_detect_high_subcarrier(const float *power, int bins, float bin_hz,
                                      float floor_db, float *out_khz,
                                      float *out_db, float *out_prom_db,
                                      float *out_max_khz);

typedef struct {
    bool running;
    bool completed;
    uint32_t generation;
    tef_band_t band;
    uint32_t start_khz;
    uint32_t end_khz;
    uint32_t step_khz;
    uint16_t total_points;
    uint16_t scanned_points;
    // Signal level in 0.1 dBuV per point; TUNER_SWEEP_LEVEL_NONE when not sampled yet.
    int16_t levels_db10[TUNER_SWEEP_MAX_POINTS];
} tuner_sweep_snapshot_t;

// Capture and compute one FM MPX spectrum frame (0..73 kHz) plus ITU-R BS.412
// 60 s MPX power, pilot/RDS deviation, and real peak deviation.
// Returns ESP_ERR_INVALID_STATE when not tuned to normal WFM/Polar FM or while
// seeking/sweeping/RAW mode is active.
esp_err_t tuner_spectrum_capture_mpx(bool reset, tuner_mpx_spectrum_t *out);

typedef struct {
    tef_band_t band;
    uint32_t start_khz;
    uint32_t end_khz;
    uint32_t step_khz;
    uint16_t total_points;
} tuner_sweep_plan_t;

// Validate and clamp sweep parameters for a target band (pure helper, host-testable).
esp_err_t tuner_spectrum_plan_sweep(tef_band_t band, uint32_t start_khz,
                                    uint32_t end_khz, uint32_t step_khz,
                                    tef_band_t cur_band, uint32_t cur_freq_khz,
                                    bool air_supported,
                                    tuner_sweep_plan_t *out);

// Start a background band sweep. Passing 0 for start/end/step selects band defaults.
esp_err_t tuner_spectrum_sweep_start(tef_band_t band, uint32_t start_khz,
                                     uint32_t end_khz, uint32_t step_khz);

// Stop an active sweep and restore the original frequency, bandwidth and mute state.
void tuner_spectrum_sweep_stop(void);

// Stop an active sweep when another caller is about to tune immediately:
// restores bandwidth and mute state, but skips tuning back to the old frequency.
void tuner_spectrum_sweep_abort_for_tune(void);

bool tuner_spectrum_is_sweeping(void);
void tuner_spectrum_get_sweep(tuner_sweep_snapshot_t *out);
