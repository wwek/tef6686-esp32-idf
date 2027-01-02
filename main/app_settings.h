#pragma once

#include "audio.h"
#include "esp_err.h"
#include "tuner_controller.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint16_t deemphasis_us;
    uint16_t fm_bandwidth_khz;
    uint16_t am_bandwidth_khz;
    uint32_t fm_freq_khz;
    uint32_t lw_freq_khz;
    uint32_t mw_freq_khz;
    uint32_t sw_freq_khz;
    int16_t squelch_threshold_db;
    uint8_t volume;
    uint8_t agc_index;
    tef_band_t active_band;
    tuner_xdr_audio_mode_t audio_mode;
    bool muted;
    bool softmute_fm;
    bool softmute_am;
    bool ims_enabled;
    bool eq_enabled;
    bool auto_squelch_enabled;
} app_tuner_settings_t;

#define APP_TCP_PASSWORD_MAX 32
#define APP_TCP_PORT_DEFAULT 7373
#define APP_NET_AUDIO_HOST_MAX 64
#define APP_NET_AUDIO_PORT_DEFAULT 5004
#define APP_RTSP_PORT_DEFAULT 8554
#define APP_DIGITAL_AUDIO_GAIN_DB_DEFAULT AUDIO_DIGITAL_GAIN_DB_DEFAULT
#define APP_DIGITAL_AUDIO_GAIN_DB_MAX AUDIO_DIGITAL_GAIN_DB_MAX

typedef struct {
    uint8_t antenna_index;
    bool    ble_enabled;   // BLE SPP control path enable; default false, reboot to apply
    bool    tcp_enabled;   // TCP control path enable; default false, reboot to apply
    char    tcp_password[APP_TCP_PASSWORD_MAX]; // xdrd-style TCP auth password
    uint16_t tcp_port;     // TCP listen port; default 7373, reboot to apply
    bool    net_audio_enabled;  // RTP/UDP audio; default false
    char    net_audio_host[APP_NET_AUDIO_HOST_MAX]; // receiver IP/host; empty = off
    uint16_t net_audio_port;   // RTP target port; default 5004
    bool    rtsp_enabled;      // Minimal RTSP session control for net_audio; default false
    uint16_t rtsp_port;        // RTSP listen port; default 8554
    uint8_t digital_audio_gain_db; // USB UAC digital gain; default +3 dB
} app_device_settings_t;

typedef struct {
    app_tuner_settings_t tuner;
    app_device_settings_t device;
} app_settings_t;

typedef enum {
    APP_SETTINGS_BUSY_OWNER_NONE = 0,
    APP_SETTINGS_BUSY_OWNER_XDR_SCAN,
} app_settings_busy_owner_t;

// NVS free-entry warning threshold used by app_settings_get_nvs_health().
#define APP_NVS_HEALTH_FREE_WARN_PERCENT 15U

typedef struct {
    size_t used_entries;
    size_t free_entries;
    size_t available_entries;
    size_t total_entries;
    size_t namespace_count;
    uint32_t commit_count;            // Successful NVS commits from app_settings
    uint32_t skipped_unchanged_count; // Writes skipped because content matched cache
    esp_err_t last_error;             // Last persist/health error, ESP_OK if none
    bool dirty;                       // A debounced settings write is still pending
    bool health_ok;                   // false if stats failed or free% < threshold
    uint8_t free_percent;             // free_entries * 100 / total_entries
} app_nvs_health_t;

esp_err_t app_settings_init(void);
esp_err_t app_settings_apply(void);
// Flush any debounced settings write immediately (call before reboot/OTA).
esp_err_t app_settings_flush_pending(void);
// Query NVS capacity, wear counters and pending-write state for diagnostics.
esp_err_t app_settings_get_nvs_health(app_nvs_health_t *out);
void app_settings_get_all(app_settings_t *settings);
void app_settings_get_tuner(app_tuner_settings_t *settings);
void app_settings_get_device(app_device_settings_t *settings);
void app_settings_get_tuner_ext(tuner_ext_settings_t *settings);
esp_err_t app_settings_update_tuner(const app_tuner_settings_t *settings, const char *reason);
esp_err_t app_settings_update_device(const app_device_settings_t *settings, const char *reason);
esp_err_t app_settings_reset_all(void);
esp_err_t app_settings_check_busy(app_settings_busy_owner_t owner);
esp_err_t app_settings_begin_busy(app_settings_busy_owner_t owner);
void app_settings_end_busy(app_settings_busy_owner_t owner);

esp_err_t app_settings_tune_fm(uint32_t freq_khz);
esp_err_t app_settings_tune_am(uint32_t freq_khz);
esp_err_t app_settings_switch_band(tef_band_t band, uint32_t *applied_freq_khz);
esp_err_t app_settings_start_seek(bool up, bool am_mode);
esp_err_t app_settings_set_volume(uint8_t volume);
esp_err_t app_settings_set_mute(bool mute);
esp_err_t app_settings_set_deemphasis(uint16_t timeconstant);
esp_err_t app_settings_set_softmute_fm(bool on);
esp_err_t app_settings_set_softmute_am(bool on);
esp_err_t app_settings_set_bandwidth_fm(uint16_t bandwidth_khz);
esp_err_t app_settings_set_bandwidth_am(uint16_t bandwidth_khz);
esp_err_t app_settings_set_agc_index(uint8_t index);
esp_err_t app_settings_set_xdr_audio_mode(tuner_xdr_audio_mode_t mode);
esp_err_t app_settings_set_xdr_eq(bool ims_enabled, bool eq_enabled);
esp_err_t app_settings_set_antenna(uint8_t antenna_index);
esp_err_t app_settings_set_ble_enabled(bool enabled);
esp_err_t app_settings_set_tcp_enabled(bool enabled);
esp_err_t app_settings_set_tcp_password(const char *password);
esp_err_t app_settings_set_tcp_port(uint16_t port);
esp_err_t app_settings_set_net_audio_enabled(bool enabled);
esp_err_t app_settings_set_net_audio_host(const char *host);
esp_err_t app_settings_set_net_audio_port(uint16_t port);
esp_err_t app_settings_set_rtsp_enabled(bool enabled);
esp_err_t app_settings_set_rtsp_port(uint16_t port);
esp_err_t app_settings_set_digital_audio_gain_db(uint8_t gain_db);
esp_err_t app_settings_set_auto_squelch(bool on);
esp_err_t app_settings_set_squelch(int16_t threshold_db);

// V3 extended preferences stored in the separate tuner_ext NVS namespace.
esp_err_t app_settings_tune_ext(uint32_t freq_hz, tef_demod_t demod);
esp_err_t app_settings_switch_band_ext(tef_band_t band, uint32_t *applied_freq_hz);
esp_err_t app_settings_switch_band_ext_demod(tef_band_t band, tef_demod_t demod,
                                             uint32_t *applied_freq_hz);
esp_err_t app_settings_set_ext_demod(tef_demod_t demod);
esp_err_t app_settings_set_ext_am_filter(uint8_t choice);
esp_err_t app_settings_set_ext_fm_custom_bw(uint16_t bw_khz);
esp_err_t app_settings_set_ext_step_hz(uint32_t step_hz);
esp_err_t app_settings_set_ext_no_mute_tuning(bool no_mute);
esp_err_t app_settings_set_ext_ssb_agc_fast(bool fast);
esp_err_t app_settings_set_ext_sam_side(uint8_t side);
esp_err_t app_settings_set_ext_polar_mode(uint8_t mode);
bool app_settings_get_fmsi(void);
esp_err_t app_settings_set_fmsi(bool enabled);
bool app_settings_get_cw_narrow(void);
esp_err_t app_settings_set_cw_narrow(bool enabled);
bool app_settings_get_fixed_squelch(void);
esp_err_t app_settings_set_fixed_squelch(bool fixed);
bool app_settings_get_am_nr(void);
esp_err_t app_settings_set_am_nr(bool enabled);
uint16_t app_settings_get_am_nb(void);
esp_err_t app_settings_set_am_nb(uint16_t start);
uint16_t app_settings_get_am_cochannel(void);
esp_err_t app_settings_set_am_cochannel(uint16_t start);
tuner_rds_mode_t app_settings_get_rds_mode(void);
esp_err_t app_settings_set_rds_mode(tuner_rds_mode_t mode);
bool app_settings_get_pi_squelch(void);
esp_err_t app_settings_set_pi_squelch(bool enabled);
uint8_t app_settings_get_long_ps_mode(void);
esp_err_t app_settings_set_long_ps_mode(uint8_t mode);
bool app_settings_get_raw_rt(void);
esp_err_t app_settings_set_raw_rt(bool enabled);
bool app_settings_get_eon_ta_enabled(void);
esp_err_t app_settings_set_eon_ta_enabled(bool enabled);
bool app_settings_get_logbook_udp(void);
esp_err_t app_settings_set_logbook_udp(bool enabled);
void app_settings_get_dsp_settings(tuner_dsp_settings_t *out);
esp_err_t app_settings_set_dsp_settings(const tuner_dsp_settings_t *settings);
