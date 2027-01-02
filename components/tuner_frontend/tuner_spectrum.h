#pragma once

#include "esp_err.h"
#include "iq_spectrum.h"
#include "tef6686.h"
#include <stdbool.h>
#include <stdint.h>

#define TUNER_MPX_DISPLAY_BINS 292U
#define TUNER_DSP_RING_IQ_POINTS   IQ_SCOPE_POINTS
#define TUNER_DSP_RING_IQ_WIDTH    IQ_SCOPE_WIDTH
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
    bool valid;
    bool inverted;
    bool experimental;
    uint32_t sample_rate_hz;
    int32_t center_hz;
    int32_t dial_hz;
    int32_t span_hz;
    int32_t origin_hz;     // Center RF anchor of the current scope grid
    int32_t view_start_hz; // Explicit left viewport edge (center_anchor - span_hz / 2)
    int16_t cursor_px;
    int8_t sideband;   // -1=LSB, 0=DSB/AM, +1=USB
    int32_t filter_hz;
    uint8_t zoom;      // 0=40k, 1=20k, 2=10k, 3=5k
    int32_t error_code;
    uint16_t patch_version; // Active chip patch version (e.g. 102 or 205)
    float floor_dbfs;       // Estimated noise floor (dBFS)
    float peak_snr_db;      // Strongest bin SNR above noise floor (dB)
    // Full 40 kHz trace height (0..255, 80 Hz/point) and waterfall color codes (0..15).
    uint8_t profile[TUNER_DSP_RING_IQ_POINTS];
    uint8_t wf_row[TUNER_DSP_RING_IQ_POINTS];
    // Zoomed/panned 318 px trace (0..255) for compact 320x240 display profiles.
    uint8_t trace[TUNER_DSP_RING_IQ_WIDTH];
} tuner_dsp_ring_iq_snapshot_t;

// Capture one non-intrusive 40 kHz complex I/Q spectrum frame for non-WFM modes.
// Returns ESP_ERR_INVALID_STATE in WFM/polar/seek/sweep/RAW modes, ESP_ERR_NOT_FOUND
// when throttled or waiting for a varied block, or ESP_ERR_INVALID_RESPONSE if the
// DSP self-check failed (check out->error_code for details).
esp_err_t tuner_spectrum_capture_dsp_ring_iq(bool reset, int zoom, int theme,
                                         tuner_dsp_ring_iq_snapshot_t *out);
// Capture one 128-pair raw DSP Ring IQ frame through the same mutex-guarded L15
// engine (for @IQ,read direct DSP RAM snapshots). Returns ESP_ERR_INVALID_STATE
// in WFM/FM/OIRT/RAW/seek/sweep states and ESP_ERR_NOT_FOUND when the engine
// reports a non-varying block; out->iq holds 128 interleaved I/Q int16 pairs.
esp_err_t tuner_spectrum_capture_dsp_ring_iq_raw(tef_dsp_ring_iq_raw_t *out);

typedef struct {
    uint32_t ok;
    uint32_t failed;
    uint32_t elapsed_ms;
    esp_err_t first_error;
} tuner_dsp_ring_iq_stream_result_t;

typedef void (*tuner_dsp_ring_iq_stream_block_fn)(
    void *ctx, uint32_t block_idx, uint32_t blocks, uint32_t t_ms,
    const tef_dsp_ring_iq_raw_t *raw);

// Capture `blocks` consecutive 128-pair DSP Ring IQ blocks with one
// precondition validation, mutex acquisition, buffer allocation, and patch
// prepare/begin. Each block still runs the engine's clock/slot/ring safety
// checks; a failure stops the stream and rolls back the non-LIVE patch.
// block_idx is 0-based; t_ms is the block-start offset from stream start.
esp_err_t tuner_spectrum_stream_dsp_ring_iq_raw(
    uint32_t blocks, tuner_dsp_ring_iq_stream_block_fn on_block, void *ctx,
    tuner_dsp_ring_iq_stream_result_t *out_result);
// Return the latest cached DSP Ring IQ snapshot without touching DSP hardware,
// allocating memory, or changing patch state (safe for unauthenticated GET).
bool tuner_spectrum_get_dsp_ring_iq(tuner_dsp_ring_iq_snapshot_t *out);
// Disarm the DSP Ring IQ hook, restore the non-LIVE patch image if loaded, and
// release dynamically allocated spectrum/waterfall RAM.
void tuner_spectrum_stop_dsp_ring_iq(void);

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
