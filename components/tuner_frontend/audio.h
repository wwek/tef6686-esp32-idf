#pragma once

#include "audio_fanout.h"
#include "esp_err.h"
#include <stdint.h>
#include <stdbool.h>

#define AUDIO_DIGITAL_GAIN_DB_DEFAULT 3U
#define AUDIO_DIGITAL_GAIN_DB_MAX 10U

typedef enum {
    AUDIO_CLOCK_ROLE_SLAVE = 0,
    AUDIO_CLOCK_ROLE_MASTER,
} audio_clock_role_t;

typedef struct {
    int i2s_port;
    audio_clock_role_t clock_role;
    int mclk_pin;
    int bclk_pin;
    int ws_pin;
    int data_pin;
    uint32_t sample_rate;
    int i2s_bits_per_sample;
    int usb_bits_per_sample;
} audio_config_t;

typedef struct {
    int configured_core;
    bool running;
    uint32_t loop_count;
    uint64_t loop_total_us;
    uint32_t loop_max_us;
    uint32_t dsp_count;
    uint64_t dsp_total_us;
    uint32_t dsp_max_us;
    uint32_t usb_feed_count;
    uint64_t usb_feed_total_us;
    uint32_t usb_feed_max_us;
    uint32_t i2s_read_count;
    uint32_t i2s_read_timeout_count;
    uint32_t i2s_read_error_count;
    uint32_t i2s_last_bytes_read;
    uint32_t i2s_raw_nonzero_frames;
    int32_t i2s_raw_peak_hi16;
    int32_t i2s_raw_peak_lo16;
    int32_t usb_peak_i16;
    uint32_t usb_nonzero_frames;
} audio_diagnostics_t;

esp_err_t audio_init(const audio_config_t *config);
esp_err_t audio_start(void);
esp_err_t audio_stop(void);
esp_err_t audio_set_digital_gain_db(uint8_t gain_db);
uint8_t audio_get_digital_gain_db(void);
void audio_get_diagnostics(audio_diagnostics_t *diag);
// Experimental IQ raw passthrough. While enabled, audio_task skips the
// enhancer/volume/mute/soft-limit processing and forwards 16-bit PCM bit-exact
// over the unchanged 48 kHz stereo UAC path; UAC volume/mute report 0 dB/unmuted.
// Default false and never persisted.
void audio_set_raw_iq(bool enabled);
bool audio_is_raw_iq(void);
// Semantic alias for DISC/IQ raw passthrough.
void audio_set_raw_passthrough(bool enabled);
bool audio_is_raw_passthrough(void);
// Drop queued USB audio frames and stale endpoint samples before a raw mode
// switch so no pre-switch audio leaks into the new stream.
void audio_flush_pipeline(void);
// Experimental fixed x256 saturating gain for TEF_IQ_MEMORY only (default off).
// Applied after 32-bit I2S -> 16-bit USB conversion and on the 16-bit
// passthrough path, before Web fanout and UAC delivery; no-op for other modes.
void audio_set_iq_mem_gain(bool enabled);
bool audio_is_iq_mem_gain(void);

typedef void (*audio_data_cb_t)(const uint8_t *data, size_t len, void *ctx);

void audio_register_data_cb(audio_data_cb_t cb, void *ctx);
void audio_unregister_data_cb(audio_data_cb_t cb);

typedef struct {
    bool available;
    audio_fanout_stats_t stats;
    audio_fanout_consumer_stats_t consumers[AUDIO_FANOUT_MAX_CONSUMERS];
} audio_fanout_snapshot_t;

// Shared 48 kHz stereo PCM16 fanout bus fed from the accepted USB PCM path.
// Returns NULL when the fanout ring could not be allocated; USB UAC/RTSP keep
// working in that case.
audio_fanout_t *audio_fanout_get_bus(void);
bool audio_fanout_get_stats_snapshot(audio_fanout_snapshot_t *out);
