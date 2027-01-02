#pragma once

#include "esp_err.h"
#include "tef6686_patch.h"
#include "tef6686_iq_patch.h"
#include "tef6686_dsp_ring_iq.h"
#include <stdint.h>
#include <stdbool.h>

// TEF6686 I2C address (7-bit)
#define TEF6686_I2C_ADDR 0x64

// Chip versions for patch selection
typedef enum {
    TEF_VERSION_AUTO = 0,
    TEF_VERSION_V102 = 102,
    TEF_VERSION_V205 = 205,
} tef_version_t;

// Tuner bands. Existing values are part of the public ABI; append only.
typedef enum {
    TEF_BAND_FM,
    TEF_BAND_LW,
    TEF_BAND_MW,
    TEF_BAND_SW,
    TEF_BAND_OIRT,
    TEF_BAND_AIR,
} tef_band_t;

// Demodulator modes exposed by the V3.0.0 patch layers.
typedef enum {
    TEF_DEMOD_WFM = 0,
    TEF_DEMOD_AM,
    TEF_DEMOD_USB,
    TEF_DEMOD_LSB,
    TEF_DEMOD_CW,
    TEF_DEMOD_RTTY,
    TEF_DEMOD_PSK,
    TEF_DEMOD_SAM,
    TEF_DEMOD_NFM,
} tef_demod_t;

// Truthful driver capabilities for the detected chip patch version.
typedef struct {
    tef_version_t patch_version;
    bool supports_air_band;
    bool supports_ssb;
    bool supports_nfm;
    bool supports_sam;
    bool supports_sam_follow_carrier;
    bool supports_tone_filter;
    bool supports_custom_am_filters;
    bool supports_custom_fm_filters;
    bool supports_fm_1khz_step;
    bool supports_polar_stereo;
    // V102 polar stereo is OIRT-only (<= 74 MHz) and its polar patch has no
    // RDS2 decoder, so the two are mutually exclusive. V205 supports both
    // capabilities (selected through the patch variant).
    bool polar_stereo_oirt_only;
    uint32_t polar_stereo_max_khz;
    bool supports_rds2;
    bool rds2_mutex_with_polar;
    bool supports_iq; // Mirrors tef6686_iq_get_caps() for the detected patch version.
    bool supports_fmsi;
    bool fmsi_unlocked;
    bool supports_mpx_spectrum;
    bool supports_dsp_ring_iq;
    bool dsp_ring_iq_experimental; // True for V205 dynamic probe (unverified on local silicon).
    uint16_t chip_model;       // Original silicon ID before Tuner_Enable_All unlock.
    uint16_t active_device_id; // Active device ID reported after patch/unlock.
    uint8_t am_filter_count;
    uint8_t am_filter_stock_count;
    uint8_t fm_filter_custom_count;
    uint32_t am_min_hz;
    uint32_t am_max_hz;
    uint32_t fm_min_hz;
    uint32_t fm_max_hz;
    uint32_t air_min_hz;
    uint32_t air_max_hz;
    uint32_t oirt_min_khz;
    uint32_t oirt_max_khz;
} tef_capabilities_t;

// Signal quality data
typedef struct {
    uint16_t status;
    int16_t level;      // dBf * 10
    uint16_t usn;       // ultrasonic noise
    uint16_t wam;       // wideband AM noise
    int16_t offset;     // frequency offset
    uint16_t bandwidth; // kHz
    uint16_t modulation;// %
    int8_t snr;         // estimated SNR in dB
} tef_quality_t;

// Stereo/processing status
typedef struct {
    uint16_t stereo_blend; // stereo blend %
    bool stereo;           // stereo decoded
} tef_stereo_status_t;

// Audio processing status
typedef struct {
    uint16_t highcut;      // highcut blend %
    uint16_t stereo;       // stereo blend %
    uint16_t st_hi_blend;  // stereo-high blend %
    uint8_t st_band[4];    // band blend values per SI band
} tef_processing_t;

// RDS raw blocks
typedef struct {
    uint16_t status;
    uint16_t block_a;   // PI code
    uint16_t block_b;
    uint16_t block_c;
    uint16_t block_d;
    uint16_t dec_error; // error flags per block
} tef_rds_raw_t;

// Full tuner status (application-level)
typedef struct {
    tef_band_t band;
    uint32_t frequency;  // kHz
    bool tuned;          // Current app-level tune target is valid
    bool stereo;
    bool rds_sync;
    int16_t level;       // dBf * 10
    int8_t snr;          // dB
    uint16_t bandwidth;  // kHz
} tef_status_t;

// Configuration
typedef struct {
    int i2c_port;
    int sda_pin;
    int scl_pin;
    uint32_t i2c_freq_hz;
    tef_version_t chip_version;
    uint8_t xtal_type;   // 0=4MHz, 1=9.216MHz, 2=12MHz, 3=55MHz
} tef_config_t;

typedef struct {
    uint16_t op_status;
    uint16_t device;
    uint16_t hw_ver;
    uint16_t sw_ver;
    uint16_t fm_quality[7];
} tef_debug_snapshot_t;

// --- Initialization and power ---

esp_err_t tef6686_init(const tef_config_t *config);
tef_version_t tef6686_get_patch_version(void);
tef_version_t tef6686_get_chip_version(void);
tef_patch_variant_t tef6686_get_patch_variant(void);
// Full patch load: reset, send the merged variant image, re-initialize the
// clock and init table, and (re)apply tracked audio settings. fast uses the
// short 120-byte/5 ms timing sequence.
esp_err_t tef6686_patch_load(tef_patch_variant_t variant, bool fast);
// Fast AM/SSB/NFM switch without reloading the shared patch image. The AIR
// bit must match the loaded image.
esp_err_t tef6686_patch_mode(tef_patch_variant_t variant);
esp_err_t tef6686_set_power(bool on);
esp_err_t tef6686_get_op_status(uint8_t *bootstatus);
esp_err_t tef6686_get_capabilities(tef_capabilities_t *out);
const char *tef6686_chip_model_name(uint16_t device_id);
bool tef6686_fmsi_supported(void);
bool tef6686_fmsi_unlocked(void);

// --- DSP data-memory access ---

// Write/read a 16-bit word in TEF DSP data memory (0xFA 0x02 / 0xFA 0x82).
// All primitives hold the existing I2C mutex for the whole transaction.
esp_err_t tef6686_write_memory(uint16_t addr, uint16_t value);
esp_err_t tef6686_read_memory(uint16_t addr, uint16_t *value);
// No-delay read for high-rate decoder polling (Phase 2+).
esp_err_t tef6686_read_memory_now(uint16_t addr, uint16_t *value);
// Read 4 consecutive words via 0xFA 0x81. V205 uses sub-command 0x00 and the
// vector prepared at X[1923]; V102 uses sub-command 0x10 (base patch entry 15).
esp_err_t tef6686_read_memory_block4(uint16_t addr, uint16_t *values);

// --- Tuning ---

esp_err_t tef6686_tune_fm(uint32_t freq_khz);
esp_err_t tef6686_tune_am(uint32_t freq_khz);
esp_err_t tef6686_set_band(tef_band_t band);

// --- Extended modes and tuning ---

// Stores/queried demod mode; tef6686_tune_hz() selects the required patch.
esp_err_t tef6686_set_demod(tef_demod_t demod);
tef_demod_t tef6686_get_demod(void);
// Unified tuning entry aligned with upstream SetFreqFine()/SetFreqAIR()/
// SetFreq()/Tuner_Set_KHz().
//   freq_hz: AM 5 kHz..32.766 MHz; FM 46..327.1 MHz (1 kHz steps);
//            AIR 108..327.1 MHz (AM 100 Hz, AM/NFM 8.33 kHz channel codes).
//   cw_pitch_hz <= 0 uses the upstream default of 700 Hz for CW.
//   rtty_shift_hz <= 0 uses the upstream default of 170 Hz.
// AM/AIR modes require 10 Hz multiples except plain AM (1 kHz) and AIR AM
// (100 Hz). The required patch variant is loaded (or fast-switched) as needed.
esp_err_t tef6686_tune_hz(uint32_t freq_hz, tef_demod_t demod,
                          int32_t cw_pitch_hz, bool cw_reverse,
                          int32_t rtty_shift_hz);
// 1 kHz FM fine offset stored in X[1D03] (V205) or X[1D8E] (V102).
esp_err_t tef6686_set_fm_khz_offset(uint8_t khz);
// false = no-mute tuning (upstream FadeSpeed() write to X[189E]/X[0750]);
// true = original tuning mute behavior (default).
esp_err_t tef6686_set_mute_while_tuning(bool mute_on_tune);
// SAM carrier tracking, called periodically (upstream followCarrier()).
esp_err_t tef6686_sam_follow_carrier(void);
// 0 = both sidebands, 1 = upper sideband, 2 = lower sideband.
esp_err_t tef6686_set_sam_sideband(uint8_t side);
esp_err_t tef6686_set_ssb_agc_fast(bool fast);
esp_err_t tef6686_set_tone_step(int hz);
// True when the SSB/CW tone filter turns the opposite way (s_mirrored != s_lower_side).
bool tef6686_is_tone_mirrored(void);
esp_err_t tef6686_set_cw_narrow(bool on);
// Returns the tone filter I/Q cell: X[17C3] on V205, X[07FE] on V102.
esp_err_t tef6686_get_tone_cell(uint16_t *addr);

// 长波授时采集：用 SSB 补丁按 10 Hz 精度调谐到载波下方 700 Hz（USB 音频通带
// 中心，安全下限 >=5 kHz），并把 tone_step 设为 700 Hz，使标称台频载波落入
// toneCell() 窄带 I/Q 最灵敏的 700 Hz 中心。仅运行期有效，退出由调用方恢复。
esp_err_t tef6686_lf_time_enter(uint32_t freq_hz);
// 读取一次供长波解码器使用的包络样本：优先使用窄带音调滤波器 I/Q 幅值，
// 不可用时回退到 AM 检测器瞬时幅度单元（V102 0x051A / V205 0x0533），
// 最后回退到 Get_Quality_Status 电平。
// source: 0 = 音调 I/Q，1 = 检测器幅度，2 = 质量电平。
esp_err_t tef6686_lf_time_read(float *envelope, uint8_t *source);
// OIRT polar stereo requires TEF_PATCH_POLAR. On V102 it is limited to the
// OIRT band (<= 74 MHz) and conflicts with RDS2.
esp_err_t tef6686_polar_start(bool mono);
esp_err_t tef6686_polar_poll(bool *locked);
bool tef6686_is_polar_locked(void);

// --- RDS2 multi-stream DSP ring capture (PE5PVB v3.0.0 Tuner_Rds2_*) ---

// Start/stop/switch/step/read the 128-word DSP RDS2 ring for stream 0..3.
// Valid only in WFM mode outside raw (IQ/DISC), polar stereo and sweeps.
esp_err_t tef6686_rds2_start(uint8_t stream);
esp_err_t tef6686_rds2_stop(void);
bool tef6686_rds2_is_active(void);
float tef6686_rds2_nominal_step(void);
esp_err_t tef6686_rds2_switch(uint8_t stream);
esp_err_t tef6686_rds2_step(uint16_t step);
uint16_t tef6686_rds2_read(uint16_t *words, uint16_t max_words);

// --- FM peak deviation and MPX baseband capture (PE5PVB v3.0.0) ---

#define TEF6686_MPX_SAMPLES 512

// Arm the FM frame hook (X[0EA0]) used by peak deviation and MPX capture.
// Valid on TEF_PATCH_NORMAL and TEF_PATCH_POLAR outside IQ/DISC modes.
esp_err_t tef6686_deviation_start(void);
// Read FM peak deviation since the previous call in 0.1 kHz units (750 = 75.0 kHz)
// and reset the DSP min/max trackers for the next window.
esp_err_t tef6686_get_deviation(uint16_t *deviation_khz10);
// Capture TEF6686_MPX_SAMPLES signed 8-bit averaged MPX samples (~3.2 ms DSP capture
// plus I2C readout) and report the effective sample rate in Hz (162500 or 168750).
esp_err_t tef6686_mpx_capture(int8_t *samples, uint32_t *sample_rate_hz);

// --- Non-intrusive 40 kHz live complex I/Q spectrum capture (DXChat L15) ---

// Capture 128 complex int16 pairs directly from DSP RAM without interrupting
// audio playback or occupying I2S. Automatically loads the matching LIVE patch
// variant on non-WFM modes (AM/SSB/CW/RTTY/PSK/SAM/NFM/AIR) if needed, and
// rolls back to the previous non-LIVE patch if entering or self-check fails.
// V102 uses fixed ring cells from L15; V205 uses dynamic probing and is
// experimental / unverified on local V205 silicon.
// Returns ESP_ERR_INVALID_STATE in WFM/polar/IQ/DISC modes, ESP_ERR_NOT_FOUND
// when throttled (force_now=false) or waiting for a varied frame, or
// ESP_ERR_INVALID_RESPONSE when the DSP self-check rejects the hook.
esp_err_t tef6686_dsp_ring_iq_capture(bool force_now, tef_dsp_ring_iq_raw_t *out);

// @IQ,stream: prepare the LIVE patch + L15 hook once, then trigger one
// 128-pair capture per call without repeating patch reapply/begin work.
// Each next() call revalidates mode/patch generation and keeps the per-block
// engine clock/slot/ring/guard safety checks; failure restores the non-LIVE
// patch exactly like a failed single capture.
esp_err_t tef6686_dsp_ring_iq_stream_begin(void);
esp_err_t tef6686_dsp_ring_iq_stream_next(tef_dsp_ring_iq_raw_t *out);
// Disarm the DSP Ring IQ DSP hook and restore saved DSP words (does not reload patch).
void tef6686_dsp_ring_iq_stop(void);
// Disarm the DSP Ring IQ hook and, if a TEF_PATCH_LIVE image is currently loaded,
// reload the matching non-LIVE patch and re-tune the active frequency/demod so
// no stale LIVE/shared image can corrupt FM/AM/MPX/FMSI state.
// Sets *out_reloaded (if non-NULL) to true when a patch reload occurred.
esp_err_t tef6686_dsp_ring_iq_exit(bool *out_reloaded);
// Return the last diagnostic error code from tef_dsp_ring_iq_begin/poll (0 = ok).
int tef6686_dsp_ring_iq_last_error(void);
bool tef6686_dsp_ring_iq_is_supported(void);
bool tef6686_dsp_ring_iq_is_experimental(void);

// --- Audio control ---

#define TEF6686_VOLUME_MIN_DB10 (-600)
#define TEF6686_VOLUME_MAX_DB10 240

esp_err_t tef6686_set_volume_db10(int16_t volume_db10);
esp_err_t tef6686_set_mute(bool mute);
esp_err_t tef6686_set_specials(uint16_t audio);
esp_err_t tef6686_set_wavegen(bool on, int16_t amplitude, uint16_t freq);
esp_err_t tef6686_set_i2s_input(bool on);
esp_err_t tef6686_set_i2s_output(uint32_t sample_rate_hz);

// --- FM signal processing ---

esp_err_t tef6686_set_bandwidth_fm(uint16_t bandwidth_khz);
esp_err_t tef6686_set_bandwidth_fm_auto(void);
// Custom FM filters: 48, 42, 36, 32 or 28 kHz (upstream fmOwn table).
// Other widths fall back to the stock fixed-bandwidth command.
#define TEF6686_FM_FILTER_CUSTOM_COUNT 5
esp_err_t tef6686_set_fm_filter_custom(uint16_t bw_khz);
esp_err_t tef6686_extend_bandwidth(bool on);
esp_err_t tef6686_set_deemphasis(uint16_t timeconstant);
esp_err_t tef6686_set_agc(uint8_t agc);
esp_err_t tef6686_set_softmute_fm(bool on);
esp_err_t tef6686_set_mono(bool mono);
// V<0..100> RF attenuation：按上游 ((v+3)/6)*6 对齐 6 dB 档位，上限 36 dB；WFM 走 FM 接口，其余走 AM 接口。
esp_err_t tef6686_set_attenuation(uint8_t db);
// 读取 FM 立体声导频指示（SIG_STATUS bit15，B1 强制单声道时仍有效）。
esp_err_t tef6686_get_stereo_pilot(bool *pilot);
esp_err_t tef6686_set_offset(int8_t offset);
esp_err_t tef6686_set_fm_noise_blanker(uint16_t start);
esp_err_t tef6686_set_high_cut_level(uint16_t limit);
esp_err_t tef6686_set_high_cut_offset(uint8_t start);
esp_err_t tef6686_set_stereo_level(uint8_t start);
esp_err_t tef6686_set_st_hi_blend_level(uint16_t limit);
esp_err_t tef6686_set_st_hi_blend_offset(uint8_t start);
esp_err_t tef6686_set_mph_suppression(bool on);
esp_err_t tef6686_set_channel_eq(bool on);
esp_err_t tef6686_set_stereo_improvement(uint8_t mode);
esp_err_t tef6686_set_fmsi(bool enabled);
bool tef6686_get_fmsi(void);
esp_err_t tef6686_set_si_blend_time(uint16_t attack, uint16_t decay);
esp_err_t tef6686_set_si_blend_gain(uint16_t b1, uint16_t b2, uint16_t b3, uint16_t b4);
esp_err_t tef6686_set_si_blend_bias(int16_t b1, int16_t b2, int16_t b3, int16_t b4);
esp_err_t tef6686_set_rds(bool full_search);
// Mode 2: raw 32-bit demodulator bitstream for weak-signal RdsRaw decoding.
esp_err_t tef6686_set_rds_raw_mode(bool enabled, bool full_search_fallback);
// Fast 6-byte raw RDS bitstream read without 2 ms inter-command delay.
esp_err_t tef6686_get_rds_raw_bits(uint16_t *status, uint32_t *bits);

// --- AM signal processing ---

esp_err_t tef6686_set_bandwidth_am(uint16_t bandwidth_khz);
// 14-entry custom AM filter table (1..14): 3, 4, 6, 8, 1.8, 2, 2.4, 3.5,
// 4.7, 5.1, 7, 10, 12, 17 kHz. Original set_bandwidth_am stays compatible.
#define TEF6686_AM_FILTER_COUNT 14
esp_err_t tef6686_set_am_filter(uint8_t choice_1_to_14);
// Returns width in 0.1 kHz units (30 = 3 kHz), or 0 for an invalid choice.
uint16_t tef6686_get_am_filter_width(uint8_t choice);
esp_err_t tef6686_set_am_agc(uint8_t agc);
esp_err_t tef6686_set_am_offset(int8_t offset);
esp_err_t tef6686_set_softmute_am(bool on);
esp_err_t tef6686_set_am_noise_blanker(uint16_t start);
esp_err_t tef6686_set_am_cochannel(uint16_t start, uint8_t level);
esp_err_t tef6686_set_am_attenuation(uint16_t start);
// Dynamic AM/SSB noise reduction (PE5PVB v3.0.0 updateLevel / CutNoise).
esp_err_t tef6686_set_am_nr(bool enabled);
bool tef6686_get_am_nr(void);
int16_t tef6686_get_am_nr_cut_db10(void);
esp_err_t tef6686_am_nr_update(void);

// --- Experimental IQ over soundcard (Phase 3) ---

typedef struct {
    bool active;
    tef_iq_mode_t mode;
    int32_t offset_hz;
    uint8_t am_filter_choice; // 0 = default 12 kHz row (choice 13)
    int32_t shift;            // 16-bit phase units per sample at the 40,612 Hz detector rate
    // True when the active mode relies on the DRAFT Q-phase overlay that has
    // not been verified on silicon (V205 stereo_offset / zero_if).
    bool draft;
} tef_iq_status_t;

// Enter the exclusive PATCH_IQ image for the current AM/LW/MW/SW frequency.
// Validates chip capability, fast-reloads the IQ image, disables TEF audio
// post-processing, sets 0 dB/unmuted, loads the requested AM filter (0 = 12
// kHz row choice 13; 13 = 12 kHz, 14 = 17 kHz), writes the detector LUT
// entry, configures the phase shift and routes audio pointers. Any failure
// rolls back to TEF_PATCH_NORMAL and returns the specific error. Stereo
// modes on V205 are experimental/draft. Does not persist anything to NVS.
esp_err_t tef6686_iq_enter(tef_iq_mode_t mode, int32_t offset_hz, uint8_t am_filter_choice);
// Leave IQ: restore default audio pointers and reload TEF_PATCH_NORMAL.
esp_err_t tef6686_iq_exit(void);
// Report current IQ state (mode/offset/shift/draft marker).
esp_err_t tef6686_iq_get_status(tef_iq_status_t *out);
// Re-assert the IQ stereo audio source pointers if firmware overwrote them.
// No-op for lowif12, off, or unsupported chips.
esp_err_t tef6686_iq_poll_ptrs(void);

// --- Discriminator tap over soundcard (DISC) ---

// Lightweight DISC state helpers. DISC is an exclusive session-only mode
// parallel to IQ: it never persists to NVS and all failures roll back to
// TEF_PATCH_NORMAL.
//
// use_fm_28k_path=false selects the narrowband NFM path (VHF/AIR
// PATCH_AIR|PATCH_NFM at 108..327.1 MHz, or AM/HF PATCH_NORMAL|PATCH_NFM at
// 5 kHz..32.766 MHz) and loads the custom 12/17 kHz AM filter.
//   am_bw_choice uses tef6686_set_am_filter() numbering: 0 defaults to 13
//   (12 kHz row); 13 = 12 kHz, 14 = 17 kHz.
// use_fm_28k_path=true selects the FM front-end PATCH_NORMAL path
// (46..327.1 MHz, 1 kHz steps) and loads the custom 28 kHz FM filter. Use
// tef6686_disc_set_fm_bw() while active for 32/36/42/48 kHz.
// All TEF audio post-processing is bypassed and audio is left 0 dB/unmuted.
esp_err_t tef6686_disc_enter(bool use_fm_28k_path, uint16_t am_bw_choice);
esp_err_t tef6686_disc_set_fm_bw(uint16_t fm_bw_khz);
esp_err_t tef6686_disc_exit(void);
bool tef6686_is_disc_active(void);

// --- Raw post-processing controls (Phase 3 IQ bypass helpers) ---

esp_err_t tef6686_set_highcut_max_fm(uint8_t mode, uint16_t limit);
esp_err_t tef6686_set_highcut_min_fm(uint8_t mode, uint16_t limit);
esp_err_t tef6686_set_highcut_max_am(uint8_t mode, uint16_t limit);
esp_err_t tef6686_set_highcut_min_am(uint8_t mode, uint16_t limit);
esp_err_t tef6686_set_lowcut_max_fm(uint8_t mode, uint16_t limit);
esp_err_t tef6686_set_lowcut_min_fm(uint8_t mode, uint16_t limit);
esp_err_t tef6686_set_lowcut_max_am(uint8_t mode, uint16_t limit);
esp_err_t tef6686_set_lowcut_min_am(uint8_t mode, uint16_t limit);
esp_err_t tef6686_set_noise_blanker_am(uint8_t mode, uint16_t start);
esp_err_t tef6686_set_noise_blanker_audio_am(uint8_t mode, uint16_t start);
// AUDIO cmd 13 Set_Output_Source (e.g. signal=33, source=224 default or
// source=4 for analog radio bypass).
esp_err_t tef6686_set_output_source(uint16_t signal, uint16_t source);
// Direct AUDIO volume (0.1 dB units, 0 = 0 dB) and mute bypass.
esp_err_t tef6686_set_raw_volume_db10(int16_t db10);
esp_err_t tef6686_set_raw_mute(bool muted);
// Route the audio left/right source cells for Phase 3 IQ reuse.
// V205: X[18FC]/X[18FD], default 0x18AD/0x18AE.
// V102: X[0751]/X[0752], default 0x08F9/0x08FA.
esp_err_t tef6686_set_audio_source_ptrs(uint16_t left_addr, uint16_t right_addr);
esp_err_t tef6686_restore_audio_source_ptrs(void);

// --- Hardware ---

esp_err_t tef6686_set_gpio(uint8_t mode);

// --- Status reads ---

esp_err_t tef6686_get_quality(tef_quality_t *quality);
esp_err_t tef6686_get_quality_am(tef_quality_t *quality);
esp_err_t tef6686_get_stereo_status(tef_stereo_status_t *st);
esp_err_t tef6686_get_processing(tef_processing_t *proc);
esp_err_t tef6686_get_rds_status(tef_rds_raw_t *rds);
esp_err_t tef6686_get_rds_data(tef_rds_raw_t *rds);
esp_err_t tef6686_get_status(tef_status_t *status);
esp_err_t tef6686_get_identification(uint16_t *device, uint16_t *hw_ver, uint16_t *sw_ver);
esp_err_t tef6686_get_debug_snapshot(tef_debug_snapshot_t *snapshot);

// --- Shared I2C bus helpers (for peripherals sharing the TEF6686 I2C bus) ---

esp_err_t tef6686_i2c_add_bus_device(uint16_t addr_7bit, uint32_t scl_hz, void **out_dev);
esp_err_t tef6686_i2c_remove_bus_device(void *dev);
esp_err_t tef6686_i2c_bus_transmit(void *dev, const uint8_t *tx, size_t tx_len, int timeout_ms);
esp_err_t tef6686_i2c_bus_transmit_receive(void *dev, const uint8_t *tx, size_t tx_len,
                                           uint8_t *rx, size_t rx_len, int timeout_ms);

const char *tef_band_name(tef_band_t band);
