#pragma once

#include "esp_err.h"
#include "tef6686_patch.h"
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

// Tuner bands
typedef enum {
    TEF_BAND_FM,
    TEF_BAND_LW,
    TEF_BAND_MW,
    TEF_BAND_SW,
} tef_band_t;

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
esp_err_t tef6686_patch_load(tef_patch_variant_t variant, bool fast);
esp_err_t tef6686_set_power(bool on);
esp_err_t tef6686_get_op_status(uint8_t *bootstatus);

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
esp_err_t tef6686_extend_bandwidth(bool on);
esp_err_t tef6686_set_deemphasis(uint16_t timeconstant);
esp_err_t tef6686_set_agc(uint8_t agc);
esp_err_t tef6686_set_softmute_fm(bool on);
esp_err_t tef6686_set_mono(bool mono);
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
esp_err_t tef6686_set_si_blend_time(uint16_t attack, uint16_t decay);
esp_err_t tef6686_set_si_blend_gain(uint16_t b1, uint16_t b2, uint16_t b3, uint16_t b4);
esp_err_t tef6686_set_si_blend_bias(int16_t b1, int16_t b2, int16_t b3, int16_t b4);
esp_err_t tef6686_set_rds(bool full_search);

// --- AM signal processing ---

esp_err_t tef6686_set_bandwidth_am(uint16_t bandwidth_khz);
esp_err_t tef6686_set_am_agc(uint8_t agc);
esp_err_t tef6686_set_am_offset(int8_t offset);
esp_err_t tef6686_set_softmute_am(bool on);
esp_err_t tef6686_set_am_noise_blanker(uint16_t start);
esp_err_t tef6686_set_am_cochannel(uint16_t start, uint8_t level);
esp_err_t tef6686_set_am_attenuation(uint16_t start);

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

const char *tef_band_name(tef_band_t band);
