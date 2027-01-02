#pragma once

#include "cw_decoder.h"
#include "esp_err.h"
#include "lf_time_decoder.h"
#include "rds2_rft.h"
#include "rds_decoder.h"
#include "tef6686.h"
#include "tef6686_dsp_tune.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    tef_status_t status;
    tef_quality_t quality;
    tef_band_t active_band;
    bool seeking;
    bool sweeping;
    uint16_t deviation_khz10; // FM peak deviation in 0.1 kHz (0 when unavailable)
} tuner_state_t;

typedef enum {
    TUNER_XDR_AUDIO_MODE_STEREO_AUTO = 0,
    TUNER_XDR_AUDIO_MODE_FORCED_MONO,
    TUNER_XDR_AUDIO_MODE_MPX,
} tuner_xdr_audio_mode_t;

// Session-only raw output modes parallel to the normal demod modes. These
// are never persisted to NVS and always boot off.
typedef enum {
    TUNER_RAW_MODE_OFF = 0,
    TUNER_RAW_MODE_IQ,
    TUNER_RAW_MODE_DISC,
} tuner_raw_mode_t;

// DISC profile names match @SIG,disc,<profile> and @CAP,sig disc=.
typedef enum {
    TUNER_DISC_PROFILE_OFF = 0,
    TUNER_DISC_PROFILE_AUTO,
    TUNER_DISC_PROFILE_NFM12,
    TUNER_DISC_PROFILE_NFM17,
    TUNER_DISC_PROFILE_FM28,
    TUNER_DISC_PROFILE_FM32,
    TUNER_DISC_PROFILE_FM36,
    TUNER_DISC_PROFILE_FM42,
    TUNER_DISC_PROFILE_FM48,
} tuner_disc_profile_t;

typedef struct {
    // V3 extended preferences. Defaults keep legacy FM/AM behavior unchanged.
    tef_demod_t demod;
    uint8_t am_filter;          // 0 = legacy am_bandwidth_khz, 1..14 custom
    uint16_t fm_custom_bw_khz;  // 0 = legacy FM bandwidth, 28/32/36/42/48 kHz
    uint32_t step_hz;           // 0 = legacy default step
    bool no_mute_tuning;        // false = legacy mute while tuning
    bool ssb_agc_fast;
    uint8_t sam_side;           // 0 = both, 1 = USB, 2 = LSB
    uint8_t polar_mode;         // 0 = off, 1 = stereo, 2 = mono
} tuner_ext_settings_t;

typedef struct {
    tuner_ext_settings_t settings;
    uint32_t freq_hz;
    bool polar_active;
    bool polar_locked;
    bool fmsi_enabled;
    bool cw_narrow;
    bool am_nr;
    uint16_t am_nb;             // 0=OFF or 50..150 (%)
    uint16_t am_cochannel;      // 0=OFF or 50..150 (%)
    int16_t am_nr_cut_db10;     // Current dynamic AM/SSB NR attenuation (0.1 dB)
    tuner_rds_mode_t rds_mode;  // Standard / Fast / Raw DX
    bool pi_squelch_enabled;
    char pi_squelch_target[5];  // Empty = any valid PI opens squelch; else 4-hex PI
    bool eon_ta_enabled;
    bool eon_ta_switched;
    uint32_t eon_ta_origin_khz;
    uint32_t eon_ta_target_khz;
    uint16_t eon_ta_target_pi;
    uint8_t eon_ta_rem_sec;
    cw_decoder_mode_t decoder_mode;
    bool decoder_running;
    uint8_t decoder_rtty_mode;
    bool decoder_reverse;
    uint32_t decoder_pitch_hz;
    // Experimental IQ state (session-only, never persisted).
    tef_iq_mode_t iq_mode;
    int32_t iq_offset_hz;
    bool iq_active;
    bool iq_draft;
    uint8_t iq_am_filter;
    uint8_t iq_bw_khz;
    // Discriminator tap state (session-only, never persisted).
    bool disc_active;
    tuner_disc_profile_t disc_profile;
    tuner_raw_mode_t raw_mode;
    // Bottom-layer DSP fine tuning parameters.
    tuner_dsp_settings_t dsp;
} tuner_ext_state_t;

typedef struct {
    bool running;              // RDS2 background poll is active
    bool streaming;            // Hardware RDS2 ring currently enabled
    uint8_t stream;            // Current stream 0..3
    bool synced;
    uint32_t words;
    uint32_t bits;
    uint32_t groups;
    uint32_t errors;
    uint8_t phase_idx;
    float offset_hz;
    float level;
    uint32_t stream_groups[4];
    uint32_t file_size;
    uint16_t segments_total;
    uint16_t segments_have;
    uint16_t chunks_ok;
    uint16_t chunks_bad;
    uint8_t file_id;
    uint8_t version;
    int8_t logo_pipe;
    bool crc_enabled;
    bool logo_complete;
    char logo_ext[8];
} tuner_rds2_state_t;

typedef struct {
    uint8_t agc_index;
    tuner_xdr_audio_mode_t audio_mode;
    bool ims_enabled;
    bool eq_enabled;
    uint16_t deemphasis_us;
    bool softmute_fm;
    bool softmute_am;
    uint16_t fm_bandwidth_khz;
    uint16_t am_bandwidth_khz;
    uint8_t antenna_index;
} tuner_xdr_settings_t;

esp_err_t tuner_controller_start(void);

tuner_state_t tuner_controller_get_state(void);

bool tuner_controller_is_seeking(void);
esp_err_t tuner_controller_start_seek(bool up, bool am_mode);
bool tuner_controller_abort_seek(void);

esp_err_t tuner_controller_tune_fm(uint32_t freq_khz);
esp_err_t tuner_controller_tune_am(uint32_t freq_khz);
esp_err_t tuner_controller_switch_band(tef_band_t band, uint32_t *applied_freq_khz);

esp_err_t tuner_controller_set_volume(uint8_t volume);
esp_err_t tuner_controller_set_mute(bool mute);
esp_err_t tuner_controller_set_audio(bool on);
esp_err_t tuner_controller_set_power(bool on);
esp_err_t tuner_controller_set_deemphasis(uint16_t timeconstant);
esp_err_t tuner_controller_set_softmute_fm(bool on);
esp_err_t tuner_controller_set_softmute_am(bool on);
esp_err_t tuner_controller_set_bandwidth_fm(uint16_t bandwidth_khz);
esp_err_t tuner_controller_set_bandwidth_am(uint16_t bandwidth_khz);
esp_err_t tuner_controller_set_agc_index(uint8_t index);
esp_err_t tuner_controller_set_xdr_audio_mode(tuner_xdr_audio_mode_t mode);
esp_err_t tuner_controller_set_xdr_eq(bool ims_enabled, bool eq_enabled);
esp_err_t tuner_controller_set_antenna(uint8_t antenna_index);
esp_err_t tuner_controller_set_auto_squelch(bool on);
esp_err_t tuner_controller_set_squelch(int16_t threshold_db);
esp_err_t tuner_controller_set_stereo_squelch(bool enabled);
esp_err_t tuner_controller_set_scan_mute(bool mute);
void tuner_controller_get_xdr_settings(tuner_xdr_settings_t *settings);

esp_err_t tuner_controller_get_stereo_status(tef_stereo_status_t *st);
esp_err_t tuner_controller_get_rds_data(tef_rds_raw_t *rds);
void tuner_controller_get_rds_state(tuner_rds_state_t *rds);
void tuner_controller_get_rds_stats(tuner_rds_stats_t *stats);
esp_err_t tuner_controller_set_pi_squelch(bool enabled, const char *target_pi);
void tuner_controller_get_pi_squelch(bool *enabled, char *target_pi, size_t len);
esp_err_t tuner_controller_set_eon_ta_enabled(bool enabled);
bool tuner_controller_get_eon_ta_enabled(void);
void tuner_controller_get_eon_ta_status(tuner_eon_ta_tracker_t *out);
esp_err_t tuner_controller_eon_ta_return_now(void);
esp_err_t tuner_controller_get_identification(uint16_t *device, uint16_t *hw_ver, uint16_t *sw_ver);

// --- V3 extended control (Phase 2C) ---

const char *tuner_demod_name(tef_demod_t demod);
bool tuner_demod_from_name(const char *name, tef_demod_t *out);
const char *tuner_decoder_mode_name(cw_decoder_mode_t mode);

void tuner_controller_get_ext_state(tuner_ext_state_t *state);
void tuner_controller_seed_band_freq_khz(tef_band_t band, uint32_t freq_khz);
esp_err_t tuner_controller_tune_ext_hz(uint32_t freq_hz, tef_demod_t demod);
esp_err_t tuner_controller_set_demod(tef_demod_t demod);
esp_err_t tuner_controller_switch_band_ext(tef_band_t band, uint32_t *applied_freq_hz);
esp_err_t tuner_controller_switch_band_ext_demod(tef_band_t band, tef_demod_t demod,
                                                 uint32_t *applied_freq_hz);
esp_err_t tuner_controller_set_am_filter(uint8_t choice);
esp_err_t tuner_controller_set_fm_custom_bw(uint16_t bw_khz);
esp_err_t tuner_controller_set_step_hz(uint32_t step_hz);
esp_err_t tuner_controller_set_no_mute_tuning(bool no_mute);
esp_err_t tuner_controller_set_ssb_agc_fast(bool fast);
esp_err_t tuner_controller_set_sam_side(uint8_t side);
esp_err_t tuner_controller_set_polar_mode(uint8_t mode);
esp_err_t tuner_controller_set_fmsi(bool enabled);
bool tuner_controller_get_fmsi(void);
esp_err_t tuner_controller_set_cw_narrow(bool enabled);
bool tuner_controller_get_cw_narrow(void);
esp_err_t tuner_controller_set_am_nr(bool enabled);
bool tuner_controller_get_am_nr(void);
esp_err_t tuner_controller_set_am_nb(uint16_t start);
uint16_t tuner_controller_get_am_nb(void);
esp_err_t tuner_controller_set_am_cochannel(uint16_t start, uint8_t level);
uint16_t tuner_controller_get_am_cochannel(void);
esp_err_t tuner_controller_set_rds_mode(tuner_rds_mode_t mode);
tuner_rds_mode_t tuner_controller_get_rds_mode(void);
// DSP fine tuning state + atomic apply (range validated before any I2C write).
void tuner_controller_get_dsp_settings(tuner_dsp_settings_t *out);
esp_err_t tuner_controller_set_dsp_settings(const tuner_dsp_settings_t *settings);
// RDS2 multi-stream + RFT status / logo snapshot.
void tuner_controller_get_rds2_status(tuner_rds2_state_t *out);
bool tuner_controller_rds2_read_logo(uint8_t *buf, size_t cap, size_t *out_len,
                                     char *ext, size_t ext_len);
esp_err_t tuner_controller_apply_ext_settings(const tuner_ext_settings_t *settings, bool apply_demod);
// Experimental IQ over soundcard. mode=TEF_IQ_OFF exits and restores the saved
// tuning/audio/filter state. Never writes NVS. Rejects while seeking or when
// the current band/demod is not plain AM.
esp_err_t tuner_controller_set_iq_mode(tef_iq_mode_t mode, int32_t offset_hz,
                                       uint8_t am_filter_choice);
// Explicit IQ entry with 12/17 kHz bandwidth (0 = keep old/default behavior).
// Rejects non-AM demod on LW/MW/SW; exits DISC/IQ before re-entering.
esp_err_t tuner_controller_set_iq_mode_bw(tef_iq_mode_t mode, int32_t offset_hz,
                                          uint8_t am_filter_choice, uint8_t bw_khz);
// IQ entry that may temporarily switch a non-AM demod on LW/MW/SW to plain AM
// while saving/restoring the original demod and exact frequency. Intended for
// user-facing Web/XDR mode switches (including direct DISC -> IQ).
esp_err_t tuner_controller_enter_iq_mode_bw(tef_iq_mode_t mode, int32_t offset_hz,
                                            uint8_t am_filter_choice, uint8_t bw_khz);
// @SIG preferred path: uses the remembered submode (default lowif12/12 kHz), allows
// switching a non-AM demod on an LW/MW/SW band to plain AM and saves the
// original state for restore. Returns ESP_ERR_INVALID_STATE on non-AM bands.
esp_err_t tuner_controller_enter_iq_preferred(uint8_t bw_khz);
// Store the IQ bandwidth preference and retune an active IQ session when
// switching between 12 and 17 kHz.
esp_err_t tuner_controller_set_iq_bw_preference(uint8_t bw_khz);
const char *tuner_raw_mode_name(tuner_raw_mode_t mode);
const char *tuner_disc_profile_name(tuner_disc_profile_t profile);
bool tuner_disc_profile_from_name(const char *name, tuner_disc_profile_t *out);
// DISC profile switch. OFF exits DISC, AUTO picks fm28 on FM/OIRT or nfm17 on
// AM/AIR. Raw state is restored and raw passthrough disabled on exit/failure.
esp_err_t tuner_controller_set_disc_profile(tuner_disc_profile_t profile);
// Mute, exit IQ/DISC, restore saved settings and disable raw passthrough.
esp_err_t tuner_controller_exit_raw_mode(void);
esp_err_t tuner_controller_set_decoder(cw_decoder_mode_t mode, uint8_t rtty_mode,
                                       bool reverse, uint32_t pitch_hz);
esp_err_t tuner_controller_set_decoder_params(uint8_t rtty_mode, bool reverse,
                                              uint32_t pitch_hz);
uint32_t tuner_controller_decoder_line_seq(void);
bool tuner_controller_decoder_poll_line(uint32_t *cursor, char *out, size_t out_size,
                                        cw_decoder_mode_t *mode);
void tuner_controller_decoder_snapshot_text(char *out, size_t out_size);
bool tuner_controller_decoder_get_stats(cw_decoder_stats_t *out);
// Reapply tracked AM/SSB/CW/FM filters and DSP parameters after a patch reload.
void tuner_controller_reapply_active_params(void);

// --- Long-wave time signal capture (session-only, never persisted) ---
// Enter/switch a time station (saves and restores prior band/freq/demod).
// Passing LF_TIME_STATION_OFF stops capture and restores the saved state.
esp_err_t tuner_controller_time_signal_set(lf_time_station_t station);
esp_err_t tuner_controller_time_signal_stop(void);
bool tuner_controller_time_signal_is_active(void);
bool tuner_controller_time_signal_get_snapshot(lf_time_snapshot_t *out);
// Compute current UTC epoch from locked_utc + elapsed since locked_at_ms.
esp_err_t tuner_controller_time_signal_compute_utc(uint32_t now_ms, int64_t *utc_out);
