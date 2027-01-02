#include "app_settings.h"

#include "audio.h"
#include "tuner_rules.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <inttypes.h>
#include <string.h>

#define TUNER_SETTINGS_VERSION  1U
#define DEVICE_SETTINGS_VERSION 7U
#define TUNER_SETTINGS_NVS_NAMESPACE  "tuner_cfg"
#define TUNER_SETTINGS_NVS_KEY_BLOB   "settings"
#define DEVICE_SETTINGS_NVS_NAMESPACE "device_cfg"
#define DEVICE_SETTINGS_NVS_KEY_BLOB  "routing"
#define TUNER_EXT_SETTINGS_VERSION 1U
#define TUNER_EXT_SETTINGS_NVS_NAMESPACE "tuner_ext"
#define TUNER_EXT_SETTINGS_NVS_KEY_BLOB  "ext"
#define TUNER_EXT_SETTINGS_NVS_KEY_CRC   "ext_crc"
#define TUNER_EXT_SETTINGS_NVS_KEY_FMSI  "fmsi"
#define TUNER_EXT_SETTINGS_NVS_KEY_CWNAR "cw_nar"
#define TUNER_EXT_SETTINGS_NVS_KEY_FXSQL "fix_sql"
#define TUNER_EXT_SETTINGS_NVS_KEY_AMNR  "am_nr"
#define TUNER_EXT_SETTINGS_NVS_KEY_AMNB  "am_nb"
#define TUNER_EXT_SETTINGS_NVS_KEY_AMCC  "am_cc"
#define TUNER_EXT_SETTINGS_NVS_KEY_RDSMD "rds_md"
#define TUNER_EXT_SETTINGS_NVS_KEY_PISQL "pi_sql"
#define TUNER_EXT_SETTINGS_NVS_KEY_LPSMD "lps_md"
#define TUNER_EXT_SETTINGS_NVS_KEY_RTRAW "rt_raw"
#define TUNER_EXT_SETTINGS_NVS_KEY_EONTA "eon_ta"
#define TUNER_EXT_SETTINGS_NVS_KEY_LOGUDP "log_udp"
#define TUNER_DSP_SETTINGS_VERSION 1U
#define TUNER_DSP_SETTINGS_NVS_KEY_BLOB "dsp"
#define TUNER_DSP_SETTINGS_NVS_KEY_CRC "dsp_crc"

// Coalesce high-frequency tuning/slider updates into one flash commit.
#define APP_SETTINGS_PERSIST_DEBOUNCE_US (2500 * 1000)

#define DEFAULT_FM_FREQ_KHZ 87500U
#define DEFAULT_LW_FREQ_KHZ   153U
#define DEFAULT_MW_FREQ_KHZ   999U
#define DEFAULT_SW_FREQ_KHZ  6000U
#define DEFAULT_AM_BANDWIDTH_KHZ 4U

static const char *TAG = "app_settings";

typedef struct {
    uint16_t version;
    app_tuner_settings_t settings;
} tuner_settings_blob_t;

typedef struct {
    uint16_t version;
    app_device_settings_t settings;
} device_settings_blob_t;

typedef struct {
    uint16_t version;
    tuner_ext_settings_t settings;
} tuner_ext_settings_blob_t;

typedef struct {
    uint16_t version;
    tuner_dsp_settings_t settings;
} tuner_dsp_settings_blob_t;

// Legacy v1 blob layout (version + app_tuner_settings_t) is frozen.
_Static_assert(sizeof(tuner_settings_blob_t) == 48,
               "legacy tuner_cfg/settings v1 blob size must stay 48 bytes");
// Device settings v7 blob layout is preserved losslessly across upgrades;
// custom I2S GPIO pins are stored separately in audio/i2s_pins (v1 blob).
_Static_assert(DEVICE_SETTINGS_VERSION == 7U,
               "device_cfg/routing v7 schema stays backward compatible");

static SemaphoreHandle_t s_settings_mutex;
static app_settings_t s_settings;
static tuner_ext_settings_t s_tuner_ext;
static bool s_tuner_ext_loaded;
static bool s_initialized;
static app_settings_busy_owner_t s_busy_owner;

static esp_timer_handle_t s_persist_timer;
static TaskHandle_t s_persist_task;
static bool s_tuner_dirty;
static bool s_ext_dirty;
static bool s_fmsi_enabled = true;
static bool s_fmsi_dirty;
static bool s_fmsi_persisted;
static bool s_fmsi_persisted_valid;
static bool s_cw_narrow_enabled;
static bool s_cw_narrow_dirty;
static bool s_cw_narrow_persisted;
static bool s_cw_narrow_persisted_valid;
static bool s_fixed_squelch_enabled;
static bool s_fixed_squelch_dirty;
static bool s_fixed_squelch_persisted;
static bool s_fixed_squelch_persisted_valid;
static bool s_am_nr_enabled;
static bool s_am_nr_dirty;
static bool s_am_nr_persisted;
static bool s_am_nr_persisted_valid;
static uint16_t s_am_nb_start;
static bool s_am_nb_dirty;
static uint16_t s_am_nb_persisted;
static bool s_am_nb_persisted_valid;
static uint16_t s_am_cc_start;
static bool s_am_cc_dirty;
static uint16_t s_am_cc_persisted;
static bool s_am_cc_persisted_valid;
static tuner_rds_mode_t s_rds_mode = TUNER_RDS_MODE_STANDARD;
static bool s_rds_mode_dirty;
static tuner_rds_mode_t s_rds_mode_persisted = TUNER_RDS_MODE_STANDARD;
static bool s_rds_mode_persisted_valid;
static bool s_pi_squelch_enabled;
static bool s_pi_squelch_dirty;
static bool s_pi_squelch_persisted;
static bool s_pi_squelch_persisted_valid;
static uint8_t s_long_ps_mode = 2U; // 0=OFF, 1=LPS, 2=SCROLL
static bool s_long_ps_mode_dirty;
static uint8_t s_long_ps_mode_persisted = 2U;
static bool s_long_ps_mode_persisted_valid;
static bool s_raw_rt_enabled;
static bool s_raw_rt_dirty;
static bool s_raw_rt_persisted;
static bool s_raw_rt_persisted_valid;
static bool s_eon_ta_enabled;
static bool s_eon_ta_dirty;
static bool s_eon_ta_persisted;
static bool s_eon_ta_persisted_valid;
static bool s_logbook_udp_enabled;
static bool s_logbook_udp_dirty;
static bool s_logbook_udp_persisted;
static bool s_logbook_udp_persisted_valid;
static tuner_dsp_settings_t s_dsp_settings;
static bool s_dsp_dirty;
static tuner_dsp_settings_blob_t s_dsp_persisted;
static bool s_dsp_persisted_valid;
static const char *s_dsp_reason;
static const char *s_tuner_reason;
static const char *s_ext_reason;
static tuner_settings_blob_t s_tuner_persisted;
static bool s_tuner_persisted_valid;
static device_settings_blob_t s_device_persisted;
static bool s_device_persisted_valid;
static tuner_ext_settings_blob_t s_ext_persisted;
static bool s_ext_persisted_valid;
static uint32_t s_commit_count;
static uint32_t s_skipped_unchanged_count;
static esp_err_t s_last_persist_error = ESP_OK;

static esp_err_t persist_ext_locked(const char *reason);
static esp_err_t flush_pending_locked(const char *reason);

static bool app_settings_ready(void)
{
    return s_initialized && s_settings_mutex != NULL;
}

static app_tuner_settings_t *tuner_settings_mut(void)
{
    return &s_settings.tuner;
}

static app_device_settings_t *device_settings_mut(void)
{
    return &s_settings.device;
}

static const app_tuner_settings_t *tuner_settings(const app_settings_t *settings)
{
    return &settings->tuner;
}

static const app_device_settings_t *device_settings(const app_settings_t *settings)
{
    return &settings->device;
}

static uint32_t default_freq_for_band(tef_band_t band)
{
    switch (band) {
    case TEF_BAND_FM:
        return DEFAULT_FM_FREQ_KHZ;
    case TEF_BAND_LW:
        return DEFAULT_LW_FREQ_KHZ;
    case TEF_BAND_MW:
        return DEFAULT_MW_FREQ_KHZ;
    case TEF_BAND_SW:
        return DEFAULT_SW_FREQ_KHZ;
    default:
        return DEFAULT_FM_FREQ_KHZ;
    }
}

static void app_tuner_settings_set_defaults(app_tuner_settings_t *settings)
{
    memset(settings, 0, sizeof(*settings));
    settings->deemphasis_us = 50;
    settings->fm_bandwidth_khz = 0;
    settings->am_bandwidth_khz = DEFAULT_AM_BANDWIDTH_KHZ;
    settings->fm_freq_khz = DEFAULT_FM_FREQ_KHZ;
    settings->lw_freq_khz = DEFAULT_LW_FREQ_KHZ;
    settings->mw_freq_khz = DEFAULT_MW_FREQ_KHZ;
    settings->sw_freq_khz = DEFAULT_SW_FREQ_KHZ;
    settings->squelch_threshold_db = -1;
    settings->volume = CONFIG_TUNER_DEFAULT_VOLUME;
    settings->agc_index = 0;
    settings->active_band = CONFIG_TUNER_DEFAULT_BAND_FM ? TEF_BAND_FM : TEF_BAND_MW;
    settings->audio_mode = TUNER_XDR_AUDIO_MODE_STEREO_AUTO;
}

static void app_device_settings_set_defaults(app_device_settings_t *settings)
{
    memset(settings, 0, sizeof(*settings));
    settings->antenna_index = 0;
    // ble_enabled / tcp_enabled default to false: control paths are opt-in.
    settings->ble_enabled = false;
    settings->tcp_enabled = false;
    // Default TCP password: xdrd clients must be told this; empty disables auth
    // acceptance (handshake always fails until a password is set).
    settings->tcp_password[0] = '\0';
    settings->tcp_port = APP_TCP_PORT_DEFAULT;
    // Network audio defaults off with an empty host (cannot send without one).
    settings->net_audio_enabled = false;
    settings->net_audio_host[0] = '\0';
    settings->net_audio_port = APP_NET_AUDIO_PORT_DEFAULT;
    // RTSP session control defaults off; port 8554 avoids privileged 554.
    settings->rtsp_enabled = false;
    settings->rtsp_port = APP_RTSP_PORT_DEFAULT;
    settings->digital_audio_gain_db = APP_DIGITAL_AUDIO_GAIN_DB_DEFAULT;
}

static void app_tuner_ext_settings_set_defaults(tuner_ext_settings_t *settings)
{
    memset(settings, 0, sizeof(*settings));
    settings->demod = TEF_DEMOD_WFM;
    settings->am_filter = 0;
    settings->fm_custom_bw_khz = 0;
    settings->step_hz = 0;
    settings->no_mute_tuning = false;
    settings->ssb_agc_fast = false;
    settings->sam_side = 0;
    settings->polar_mode = 0;
}

static void app_tuner_ext_settings_normalize(tuner_ext_settings_t *settings)
{
    if (settings->demod > TEF_DEMOD_NFM) {
        settings->demod = TEF_DEMOD_WFM;
    }
    if (settings->am_filter > TEF6686_AM_FILTER_COUNT) {
        settings->am_filter = 0;
    }
    if (settings->fm_custom_bw_khz != 28 && settings->fm_custom_bw_khz != 32 &&
        settings->fm_custom_bw_khz != 36 && settings->fm_custom_bw_khz != 42 &&
        settings->fm_custom_bw_khz != 48) {
        settings->fm_custom_bw_khz = 0;
    }
    if (settings->step_hz != 0 && settings->step_hz != 10 &&
        settings->step_hz != 100 && settings->step_hz != 1000 &&
        settings->step_hz != 8330 && settings->step_hz != 8333) {
        settings->step_hz = 0;
    }
    if (settings->sam_side > 2) {
        settings->sam_side = 0;
    }
    if (settings->polar_mode > 2) {
        settings->polar_mode = 0;
    }
}

static void app_settings_set_defaults(app_settings_t *settings)
{
    memset(settings, 0, sizeof(*settings));
    app_tuner_settings_set_defaults(&settings->tuner);
    app_device_settings_set_defaults(&settings->device);
}

static void app_tuner_settings_normalize(app_tuner_settings_t *settings)
{
    if (settings->volume > 100) {
        settings->volume = CONFIG_TUNER_DEFAULT_VOLUME;
    }
    if (settings->agc_index > 3) {
        settings->agc_index = 0;
    }
    if (settings->audio_mode > TUNER_XDR_AUDIO_MODE_MPX) {
        settings->audio_mode = TUNER_XDR_AUDIO_MODE_STEREO_AUTO;
    }
    if (settings->active_band != TEF_BAND_FM
        && settings->active_band != TEF_BAND_LW
        && settings->active_band != TEF_BAND_MW
        && settings->active_band != TEF_BAND_SW) {
        settings->active_band = CONFIG_TUNER_DEFAULT_BAND_FM ? TEF_BAND_FM : TEF_BAND_MW;
    }
    if (settings->deemphasis_us != 0 && settings->deemphasis_us != 50 && settings->deemphasis_us != 75) {
        settings->deemphasis_us = 50;
    }
    if (!tuner_rule_fm_bw_khz_valid(settings->fm_bandwidth_khz)) {
        settings->fm_bandwidth_khz = 0;
    }
    if (!tuner_rule_am_bw_khz_valid(settings->am_bandwidth_khz)) {
        settings->am_bandwidth_khz = DEFAULT_AM_BANDWIDTH_KHZ;
    }
    if (!tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_FM, settings->fm_freq_khz)) {
        settings->fm_freq_khz = DEFAULT_FM_FREQ_KHZ;
    }
    if (!tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_LW, settings->lw_freq_khz)) {
        settings->lw_freq_khz = DEFAULT_LW_FREQ_KHZ;
    }
    if (!tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_MW, settings->mw_freq_khz)) {
        settings->mw_freq_khz = DEFAULT_MW_FREQ_KHZ;
    }
    if (!tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_SW, settings->sw_freq_khz)) {
        settings->sw_freq_khz = DEFAULT_SW_FREQ_KHZ;
    }
}

static void app_settings_normalize_fixed_string(char *str, size_t cap)
{
    size_t len = strnlen(str, cap);
    if (len >= cap) {
        len = cap - 1;
    }
    memset(str + len, 0, cap - len);
    str[cap - 1] = '\0';
}

static void app_device_settings_normalize(app_device_settings_t *settings)
{
    if (settings->antenna_index > 3) {
        settings->antenna_index = 0;
    }
    // Guarantee NUL termination and zero tail bytes even if a corrupted blob
    // skipped the terminator; keeps blob comparison/CRC deterministic.
    app_settings_normalize_fixed_string(settings->tcp_password, sizeof(settings->tcp_password));
    app_settings_normalize_fixed_string(settings->net_audio_host, sizeof(settings->net_audio_host));
    // Port 0 or out of range falls back to the xdrd default.
    if (settings->tcp_port == 0) {
        settings->tcp_port = APP_TCP_PORT_DEFAULT;
    }
    if (settings->net_audio_port == 0) {
        settings->net_audio_port = APP_NET_AUDIO_PORT_DEFAULT;
    }
    if (settings->rtsp_port == 0) {
        settings->rtsp_port = APP_RTSP_PORT_DEFAULT;
    }
    if (settings->digital_audio_gain_db > APP_DIGITAL_AUDIO_GAIN_DB_MAX) {
        settings->digital_audio_gain_db = APP_DIGITAL_AUDIO_GAIN_DB_DEFAULT;
    }
}

static void app_settings_normalize(app_settings_t *settings)
{
    app_tuner_settings_normalize(&settings->tuner);
    app_device_settings_normalize(&settings->device);
}

static uint32_t app_settings_crc32_le(const void *data, size_t len)
{
    const uint8_t *bytes = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFU;
    for (size_t i = 0; i < len; i++) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 1U) != 0 ? (crc >> 1) ^ 0xEDB88320U : (crc >> 1);
        }
    }
    return ~crc;
}

static void app_settings_copy_fixed_string(char *dst, size_t cap, const char *src)
{
    memset(dst, 0, cap);
    if (src == NULL || cap == 0) {
        return;
    }
    size_t len = strnlen(src, cap);
    if (len >= cap) {
        len = cap - 1;
    }
    memcpy(dst, src, len);
}

static void fill_tuner_settings_blob(tuner_settings_blob_t *blob,
                                     const app_tuner_settings_t *settings)
{
    memset(blob, 0, sizeof(*blob));
    blob->version = TUNER_SETTINGS_VERSION;
    blob->settings.deemphasis_us = settings->deemphasis_us;
    blob->settings.fm_bandwidth_khz = settings->fm_bandwidth_khz;
    blob->settings.am_bandwidth_khz = settings->am_bandwidth_khz;
    blob->settings.fm_freq_khz = settings->fm_freq_khz;
    blob->settings.lw_freq_khz = settings->lw_freq_khz;
    blob->settings.mw_freq_khz = settings->mw_freq_khz;
    blob->settings.sw_freq_khz = settings->sw_freq_khz;
    blob->settings.squelch_threshold_db = settings->squelch_threshold_db;
    blob->settings.volume = settings->volume;
    blob->settings.agc_index = settings->agc_index;
    blob->settings.active_band = settings->active_band;
    blob->settings.audio_mode = settings->audio_mode;
    blob->settings.muted = settings->muted;
    blob->settings.softmute_fm = settings->softmute_fm;
    blob->settings.softmute_am = settings->softmute_am;
    blob->settings.ims_enabled = settings->ims_enabled;
    blob->settings.eq_enabled = settings->eq_enabled;
    blob->settings.auto_squelch_enabled = settings->auto_squelch_enabled;
}

static void fill_device_settings_blob(device_settings_blob_t *blob,
                                      const app_device_settings_t *settings)
{
    memset(blob, 0, sizeof(*blob));
    blob->version = DEVICE_SETTINGS_VERSION;
    blob->settings.antenna_index = settings->antenna_index;
    blob->settings.ble_enabled = settings->ble_enabled;
    blob->settings.tcp_enabled = settings->tcp_enabled;
    app_settings_copy_fixed_string(blob->settings.tcp_password,
                                   sizeof(blob->settings.tcp_password),
                                   settings->tcp_password);
    blob->settings.tcp_port = settings->tcp_port;
    blob->settings.net_audio_enabled = settings->net_audio_enabled;
    app_settings_copy_fixed_string(blob->settings.net_audio_host,
                                   sizeof(blob->settings.net_audio_host),
                                   settings->net_audio_host);
    blob->settings.net_audio_port = settings->net_audio_port;
    blob->settings.rtsp_enabled = settings->rtsp_enabled;
    blob->settings.rtsp_port = settings->rtsp_port;
    blob->settings.digital_audio_gain_db = settings->digital_audio_gain_db;
}

static void fill_tuner_ext_settings_blob(tuner_ext_settings_blob_t *blob,
                                         const tuner_ext_settings_t *settings)
{
    memset(blob, 0, sizeof(*blob));
    blob->version = TUNER_EXT_SETTINGS_VERSION;
    blob->settings.demod = settings->demod;
    blob->settings.am_filter = settings->am_filter;
    blob->settings.fm_custom_bw_khz = settings->fm_custom_bw_khz;
    blob->settings.step_hz = settings->step_hz;
    blob->settings.no_mute_tuning = settings->no_mute_tuning;
    blob->settings.ssb_agc_fast = settings->ssb_agc_fast;
    blob->settings.sam_side = settings->sam_side;
    blob->settings.polar_mode = settings->polar_mode;
}

static esp_err_t write_tuner_if_changed_locked(const char *reason)
{
    tuner_settings_blob_t blob;
    fill_tuner_settings_blob(&blob, &s_settings.tuner);
    if (s_tuner_persisted_valid &&
        memcmp(&blob, &s_tuner_persisted, sizeof(blob)) == 0) {
        s_skipped_unchanged_count++;
        ESP_LOGD(TAG, "tuner settings unchanged for %s; skipping NVS write", reason);
        return ESP_OK;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(TUNER_SETTINGS_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open tuner settings NVS for %s failed: %s", reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }

    err = nvs_set_blob(handle, TUNER_SETTINGS_NVS_KEY_BLOB, &blob, sizeof(blob));
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "persist tuner settings for %s failed: %s", reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }
    s_tuner_persisted = blob;
    s_tuner_persisted_valid = true;
    s_commit_count++;
    s_last_persist_error = ESP_OK;
    ESP_LOGD(TAG, "tuner settings persisted: %s", reason);
    return ESP_OK;
}

static esp_err_t write_device_if_changed_locked(const char *reason)
{
    device_settings_blob_t blob;
    fill_device_settings_blob(&blob, &s_settings.device);
    if (s_device_persisted_valid &&
        memcmp(&blob, &s_device_persisted, sizeof(blob)) == 0) {
        s_skipped_unchanged_count++;
        ESP_LOGD(TAG, "device settings unchanged for %s; skipping NVS write", reason);
        return ESP_OK;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(DEVICE_SETTINGS_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open device settings NVS for %s failed: %s", reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }

    err = nvs_set_blob(handle, DEVICE_SETTINGS_NVS_KEY_BLOB, &blob, sizeof(blob));
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "persist device settings for %s failed: %s", reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }
    s_device_persisted = blob;
    s_device_persisted_valid = true;
    s_commit_count++;
    s_last_persist_error = ESP_OK;
    ESP_LOGD(TAG, "device settings persisted: %s", reason);
    return ESP_OK;
}

static esp_err_t persist_device_settings_locked(const char *reason)
{
    return write_device_if_changed_locked(reason != NULL ? reason : "update_device");
}

static esp_err_t write_tuner_ext_if_changed_locked(const char *reason)
{
    tuner_ext_settings_blob_t blob;
    fill_tuner_ext_settings_blob(&blob, &s_tuner_ext);
    if (s_ext_persisted_valid &&
        memcmp(&blob, &s_ext_persisted, sizeof(blob)) == 0) {
        s_skipped_unchanged_count++;
        ESP_LOGD(TAG, "tuner_ext settings unchanged for %s; skipping NVS write", reason);
        return ESP_OK;
    }

    uint32_t crc = app_settings_crc32_le(&blob, sizeof(blob));
    nvs_handle_t handle;
    esp_err_t err = nvs_open(TUNER_EXT_SETTINGS_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open tuner_ext NVS for %s failed: %s", reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }
    err = nvs_set_blob(handle, TUNER_EXT_SETTINGS_NVS_KEY_BLOB, &blob, sizeof(blob));
    if (err == ESP_OK) {
        err = nvs_set_u32(handle, TUNER_EXT_SETTINGS_NVS_KEY_CRC, crc);
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "persist tuner_ext for %s failed: %s", reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }
    s_ext_persisted = blob;
    s_ext_persisted_valid = true;
    s_commit_count++;
    s_last_persist_error = ESP_OK;
    ESP_LOGD(TAG, "tuner_ext settings persisted: %s", reason);
    return ESP_OK;
}

static void fill_tuner_dsp_settings_blob(tuner_dsp_settings_blob_t *blob,
                                         const tuner_dsp_settings_t *settings)
{
    memset(blob, 0, sizeof(*blob));
    blob->version = TUNER_DSP_SETTINGS_VERSION;
    blob->settings = *settings;
}

static esp_err_t write_tuner_dsp_if_changed_locked(const char *reason)
{
    tuner_dsp_settings_blob_t blob;
    fill_tuner_dsp_settings_blob(&blob, &s_dsp_settings);
    if (s_dsp_persisted_valid &&
        memcmp(&blob, &s_dsp_persisted, sizeof(blob)) == 0) {
        s_skipped_unchanged_count++;
        ESP_LOGD(TAG, "DSP settings unchanged for %s; skipping NVS write", reason);
        return ESP_OK;
    }
    uint32_t crc = app_settings_crc32_le(&blob, sizeof(blob));
    nvs_handle_t handle;
    esp_err_t err = nvs_open(TUNER_EXT_SETTINGS_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open DSP NVS for %s failed: %s", reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }
    err = nvs_set_blob(handle, TUNER_DSP_SETTINGS_NVS_KEY_BLOB, &blob, sizeof(blob));
    if (err == ESP_OK) {
        err = nvs_set_u32(handle, TUNER_DSP_SETTINGS_NVS_KEY_CRC, crc);
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "persist DSP settings for %s failed: %s", reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }
    s_dsp_persisted = blob;
    s_dsp_persisted_valid = true;
    s_commit_count++;
    s_last_persist_error = ESP_OK;
    return ESP_OK;
}

static esp_err_t write_fmsi_if_changed_locked(const char *reason)
{
    if (s_fmsi_persisted_valid && s_fmsi_persisted == s_fmsi_enabled) {
        s_skipped_unchanged_count++;
        ESP_LOGD(TAG, "fmsi unchanged for %s; skipping NVS write", reason);
        return ESP_OK;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(TUNER_EXT_SETTINGS_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open tuner_ext NVS for %s failed: %s", reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }
    err = nvs_set_u8(handle, TUNER_EXT_SETTINGS_NVS_KEY_FMSI, s_fmsi_enabled ? 1U : 0U);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "persist fmsi for %s failed: %s", reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }
    s_fmsi_persisted = s_fmsi_enabled;
    s_fmsi_persisted_valid = true;
    s_commit_count++;
    s_last_persist_error = ESP_OK;
    ESP_LOGD(TAG, "fmsi persisted: %s (%d)", reason, s_fmsi_enabled ? 1 : 0);
    return ESP_OK;
}

static esp_err_t write_u8_ext_flag_if_changed_locked(const char *key,
                                                     bool value,
                                                     bool *persisted,
                                                     bool *persisted_valid,
                                                     const char *reason)
{
    if (*persisted_valid && *persisted == value) {
        s_skipped_unchanged_count++;
        ESP_LOGD(TAG, "%s unchanged for %s; skipping NVS write", key, reason);
        return ESP_OK;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(TUNER_EXT_SETTINGS_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open tuner_ext NVS for %s failed: %s", reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }
    err = nvs_set_u8(handle, key, value ? 1U : 0U);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "persist %s for %s failed: %s", key, reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }
    *persisted = value;
    *persisted_valid = true;
    s_commit_count++;
    s_last_persist_error = ESP_OK;
    return ESP_OK;
}

static esp_err_t write_u8_ext_val_if_changed_locked(const char *key,
                                                    uint8_t value,
                                                    uint8_t *persisted,
                                                    bool *persisted_valid,
                                                    const char *reason)
{
    if (*persisted_valid && *persisted == value) {
        s_skipped_unchanged_count++;
        ESP_LOGD(TAG, "%s unchanged for %s; skipping NVS write", key, reason);
        return ESP_OK;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(TUNER_EXT_SETTINGS_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open tuner_ext NVS for %s failed: %s", reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }
    err = nvs_set_u8(handle, key, value);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "persist %s for %s failed: %s", key, reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }
    *persisted = value;
    *persisted_valid = true;
    s_commit_count++;
    s_last_persist_error = ESP_OK;
    return ESP_OK;
}

static esp_err_t write_u16_ext_val_if_changed_locked(const char *key,
                                                     uint16_t value,
                                                     uint16_t *persisted,
                                                     bool *persisted_valid,
                                                     const char *reason)
{
    if (*persisted_valid && *persisted == value) {
        s_skipped_unchanged_count++;
        ESP_LOGD(TAG, "%s unchanged for %s; skipping NVS write", key, reason);
        return ESP_OK;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(TUNER_EXT_SETTINGS_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open tuner_ext NVS for %s failed: %s", reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }
    err = nvs_set_u16(handle, key, value);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "persist %s for %s failed: %s", key, reason, esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }
    *persisted = value;
    *persisted_valid = true;
    s_commit_count++;
    s_last_persist_error = ESP_OK;
    return ESP_OK;
}

static esp_err_t flush_pending_locked(const char *reason)
{
    esp_err_t first_err = ESP_OK;
    if (s_tuner_dirty) {
        const char *why = s_tuner_reason != NULL ? s_tuner_reason : reason;
        s_tuner_dirty = false;
        esp_err_t err = write_tuner_if_changed_locked(why);
        if (first_err == ESP_OK && err != ESP_OK) {
            first_err = err;
        }
    }
    if (s_ext_dirty) {
        const char *why = s_ext_reason != NULL ? s_ext_reason : reason;
        s_ext_dirty = false;
        esp_err_t err = write_tuner_ext_if_changed_locked(why);
        if (first_err == ESP_OK && err != ESP_OK) {
            first_err = err;
        }
    }
    if (s_fmsi_dirty) {
        s_fmsi_dirty = false;
        esp_err_t err = write_fmsi_if_changed_locked(reason != NULL ? reason : "set_fmsi");
        if (first_err == ESP_OK && err != ESP_OK) {
            first_err = err;
        }
    }
    if (s_cw_narrow_dirty) {
        s_cw_narrow_dirty = false;
        esp_err_t err = write_u8_ext_flag_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_CWNAR,
            s_cw_narrow_enabled,
            &s_cw_narrow_persisted,
            &s_cw_narrow_persisted_valid,
            reason != NULL ? reason : "set_cw_narrow");
        if (first_err == ESP_OK && err != ESP_OK) {
            first_err = err;
        }
    }
    if (s_fixed_squelch_dirty) {
        s_fixed_squelch_dirty = false;
        esp_err_t err = write_u8_ext_flag_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_FXSQL,
            s_fixed_squelch_enabled,
            &s_fixed_squelch_persisted,
            &s_fixed_squelch_persisted_valid,
            reason != NULL ? reason : "set_fixed_squelch");
        if (first_err == ESP_OK && err != ESP_OK) {
            first_err = err;
        }
    }
    if (s_am_nr_dirty) {
        s_am_nr_dirty = false;
        esp_err_t err = write_u8_ext_flag_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_AMNR,
            s_am_nr_enabled,
            &s_am_nr_persisted,
            &s_am_nr_persisted_valid,
            reason != NULL ? reason : "set_am_nr");
        if (first_err == ESP_OK && err != ESP_OK) {
            first_err = err;
        }
    }
    if (s_am_nb_dirty) {
        s_am_nb_dirty = false;
        esp_err_t err = write_u16_ext_val_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_AMNB,
            s_am_nb_start,
            &s_am_nb_persisted,
            &s_am_nb_persisted_valid,
            reason != NULL ? reason : "set_am_nb");
        if (first_err == ESP_OK && err != ESP_OK) {
            first_err = err;
        }
    }
    if (s_am_cc_dirty) {
        s_am_cc_dirty = false;
        esp_err_t err = write_u16_ext_val_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_AMCC,
            s_am_cc_start,
            &s_am_cc_persisted,
            &s_am_cc_persisted_valid,
            reason != NULL ? reason : "set_am_cochannel");
        if (first_err == ESP_OK && err != ESP_OK) {
            first_err = err;
        }
    }
    if (s_rds_mode_dirty) {
        s_rds_mode_dirty = false;
        uint8_t persisted_u8 = (uint8_t)s_rds_mode_persisted;
        esp_err_t err = write_u8_ext_val_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_RDSMD,
            (uint8_t)s_rds_mode,
            &persisted_u8,
            &s_rds_mode_persisted_valid,
            reason != NULL ? reason : "set_rds_mode");
        s_rds_mode_persisted = (tuner_rds_mode_t)persisted_u8;
        if (first_err == ESP_OK && err != ESP_OK) {
            first_err = err;
        }
    }
    if (s_pi_squelch_dirty) {
        s_pi_squelch_dirty = false;
        esp_err_t err = write_u8_ext_flag_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_PISQL,
            s_pi_squelch_enabled,
            &s_pi_squelch_persisted,
            &s_pi_squelch_persisted_valid,
            reason != NULL ? reason : "set_pi_squelch");
        if (first_err == ESP_OK && err != ESP_OK) {
            first_err = err;
        }
    }
    if (s_long_ps_mode_dirty) {
        s_long_ps_mode_dirty = false;
        esp_err_t err = write_u8_ext_val_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_LPSMD,
            s_long_ps_mode,
            &s_long_ps_mode_persisted,
            &s_long_ps_mode_persisted_valid,
            reason != NULL ? reason : "set_long_ps_mode");
        if (first_err == ESP_OK && err != ESP_OK) {
            first_err = err;
        }
    }
    if (s_raw_rt_dirty) {
        s_raw_rt_dirty = false;
        esp_err_t err = write_u8_ext_flag_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_RTRAW,
            s_raw_rt_enabled,
            &s_raw_rt_persisted,
            &s_raw_rt_persisted_valid,
            reason != NULL ? reason : "set_raw_rt");
        if (first_err == ESP_OK && err != ESP_OK) {
            first_err = err;
        }
    }
    if (s_eon_ta_dirty) {
        s_eon_ta_dirty = false;
        esp_err_t err = write_u8_ext_flag_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_EONTA,
            s_eon_ta_enabled,
            &s_eon_ta_persisted,
            &s_eon_ta_persisted_valid,
            reason != NULL ? reason : "set_eon_ta");
        if (first_err == ESP_OK && err != ESP_OK) {
            first_err = err;
        }
    }
    if (s_logbook_udp_dirty) {
        s_logbook_udp_dirty = false;
        esp_err_t err = write_u8_ext_flag_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_LOGUDP,
            s_logbook_udp_enabled,
            &s_logbook_udp_persisted,
            &s_logbook_udp_persisted_valid,
            reason != NULL ? reason : "set_logbook_udp");
        if (first_err == ESP_OK && err != ESP_OK) {
            first_err = err;
        }
    }
    if (s_dsp_dirty) {
        const char *why = s_dsp_reason != NULL ? s_dsp_reason : reason;
        s_dsp_dirty = false;
        esp_err_t err = write_tuner_dsp_if_changed_locked(why);
        if (first_err == ESP_OK && err != ESP_OK) {
            first_err = err;
        }
    }
    return first_err;
}

// Low-priority worker: actual NVS open/set/commit runs here, never inside the
// shared esp_timer task or while holding the settings mutex on a timer stack.
static void settings_persist_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t notified = 0;
        (void)xTaskNotifyWait(0, UINT32_MAX, &notified, portMAX_DELAY);
        if (s_settings_mutex == NULL) {
            continue;
        }
        xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
        if (s_initialized) {
            esp_err_t err = flush_pending_locked("deferred");
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "deferred settings persist failed: %s", esp_err_to_name(err));
            }
        }
        xSemaphoreGive(s_settings_mutex);
    }
}

static void persist_timer_cb(void *arg)
{
    (void)arg;
    TaskHandle_t task = s_persist_task;
    if (task != NULL) {
        xTaskNotifyGive(task);
    }
}

static esp_err_t arm_persist_timer_locked(void)
{
    if (s_persist_timer == NULL || s_persist_task == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (esp_timer_is_active(s_persist_timer)) {
        return ESP_OK;
    }
    esp_err_t err = esp_timer_start_once(s_persist_timer, APP_SETTINGS_PERSIST_DEBOUNCE_US);
    if (err == ESP_ERR_INVALID_STATE) {
        // Timer expired/started concurrently; the worker was or will be
        // notified and will flush the pending dirty state.
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "settings debounce timer start failed: %s", esp_err_to_name(err));
        s_last_persist_error = err;
        return err;
    }
    return ESP_OK;
}

static esp_err_t persist_tuner_settings_locked(const char *reason)
{
    s_tuner_dirty = true;
    s_tuner_reason = reason != NULL ? reason : "update";
    esp_err_t err = arm_persist_timer_locked();
    if (err == ESP_OK) {
        return ESP_OK;
    }
    // Timer unavailable: fall back to a direct, still deduplicated write.
    s_tuner_dirty = false;
    return write_tuner_if_changed_locked(s_tuner_reason);
}

static esp_err_t persist_tuner_ext_settings_locked(const char *reason)
{
    s_ext_dirty = true;
    s_ext_reason = reason != NULL ? reason : "update_ext";
    esp_err_t err = arm_persist_timer_locked();
    if (err == ESP_OK) {
        return ESP_OK;
    }
    s_ext_dirty = false;
    return write_tuner_ext_if_changed_locked(s_ext_reason);
}

static esp_err_t persist_fmsi_locked(const char *reason)
{
    s_fmsi_dirty = true;
    esp_err_t err = arm_persist_timer_locked();
    if (err == ESP_OK) {
        return ESP_OK;
    }
    s_fmsi_dirty = false;
    return write_fmsi_if_changed_locked(reason != NULL ? reason : "set_fmsi");
}

static esp_err_t erase_settings_key(const char *namespace_name, const char *key_name)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(namespace_name, NVS_READWRITE, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open %s NVS for reset failed: %s", namespace_name, esp_err_to_name(err));
        return err;
    }

    err = nvs_erase_key(handle, key_name);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_OK;
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "erase %s/%s failed: %s", namespace_name, key_name, esp_err_to_name(err));
    }
    return err;
}

esp_err_t app_settings_check_busy(app_settings_busy_owner_t owner)
{
    esp_err_t err = ESP_OK;

    if (!app_settings_ready()) {
        return ESP_OK;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    if (s_busy_owner != APP_SETTINGS_BUSY_OWNER_NONE && s_busy_owner != owner) {
        err = ESP_ERR_INVALID_STATE;
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

static void update_band_frequency_locked(tef_band_t band, uint32_t freq_khz)
{
    tuner_settings_mut()->active_band = band;

    switch (band) {
    case TEF_BAND_FM:
        tuner_settings_mut()->fm_freq_khz = freq_khz;
        break;
    case TEF_BAND_LW:
        tuner_settings_mut()->lw_freq_khz = freq_khz;
        break;
    case TEF_BAND_MW:
        tuner_settings_mut()->mw_freq_khz = freq_khz;
        break;
    case TEF_BAND_SW:
        tuner_settings_mut()->sw_freq_khz = freq_khz;
        break;
    default:
        break;
    }
}

static uint32_t frequency_for_band(const app_tuner_settings_t *settings, tef_band_t band)
{
    switch (band) {
    case TEF_BAND_FM:
        return settings->fm_freq_khz;
    case TEF_BAND_LW:
        return settings->lw_freq_khz;
    case TEF_BAND_MW:
        return settings->mw_freq_khz;
    case TEF_BAND_SW:
        return settings->sw_freq_khz;
    default:
        return default_freq_for_band(band);
    }
}

static void sync_tuned_frequency_from_state_locked(const tuner_state_t *state, uint32_t fallback_freq_khz)
{
    uint32_t applied_freq_khz = state->status.frequency > 0 ? state->status.frequency : fallback_freq_khz;
    update_band_frequency_locked(state->active_band, applied_freq_khz);
}

static esp_err_t apply_tuner_settings(const app_tuner_settings_t *settings)
{
    if (settings == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    tuner_controller_seed_band_freq_khz(TEF_BAND_FM, settings->fm_freq_khz);
    tuner_controller_seed_band_freq_khz(TEF_BAND_LW, settings->lw_freq_khz);
    tuner_controller_seed_band_freq_khz(TEF_BAND_MW, settings->mw_freq_khz);
    tuner_controller_seed_band_freq_khz(TEF_BAND_SW, settings->sw_freq_khz);

    uint32_t target_freq_khz = frequency_for_band(settings, settings->active_band);
    esp_err_t err;

    if (settings->active_band == TEF_BAND_FM) {
        err = tuner_controller_tune_fm(target_freq_khz);
    } else {
        err = tuner_controller_tune_am(target_freq_khz);
    }
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_set_volume(settings->volume);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_deemphasis(settings->deemphasis_us);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_softmute_fm(settings->softmute_fm);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_softmute_am(settings->softmute_am);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_bandwidth_fm(settings->fm_bandwidth_khz);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_bandwidth_am(settings->am_bandwidth_khz);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_agc_index(settings->agc_index);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_xdr_audio_mode(settings->audio_mode);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_xdr_eq(settings->ims_enabled, settings->eq_enabled);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_auto_squelch(settings->auto_squelch_enabled);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_squelch(settings->squelch_threshold_db);
    if (err != ESP_OK) {
        return err;
    }
    return tuner_controller_set_mute(settings->muted);
}

static esp_err_t apply_device_settings(const app_device_settings_t *settings)
{
    if (settings == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = tuner_controller_set_antenna(settings->antenna_index);
    if (err != ESP_OK) {
        return err;
    }
    return audio_set_digital_gain_db(settings->digital_audio_gain_db);
}

esp_err_t app_settings_init(void)
{
    if (s_initialized) {
        return ESP_OK;
    }

    s_settings_mutex = xSemaphoreCreateMutex();
    if (s_settings_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }

    const esp_timer_create_args_t timer_args = {
        .callback = persist_timer_cb,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "settings_timer",
    };
    esp_err_t timer_err = esp_timer_create(&timer_args, &s_persist_timer);
    if (timer_err != ESP_OK) {
        ESP_LOGE(TAG, "create settings persist timer failed: %s; using synchronous writes",
                 esp_err_to_name(timer_err));
        s_persist_timer = NULL;
    } else {
        BaseType_t task_ok = xTaskCreate(settings_persist_task, "settings_persist",
                                         4096, NULL, tskIDLE_PRIORITY + 1,
                                         &s_persist_task);
        if (task_ok != pdPASS) {
            s_persist_task = NULL;
            ESP_LOGE(TAG, "create settings persist task failed; using synchronous writes");
            esp_timer_delete(s_persist_timer);
            s_persist_timer = NULL;
        }
    }

    app_settings_t loaded = {0};
    tuner_ext_settings_t loaded_ext;
    tuner_settings_blob_t loaded_tuner_blob = {0};
    device_settings_blob_t loaded_device_blob = {0};
    tuner_ext_settings_blob_t loaded_ext_blob = {0};
    bool tuner_cache_valid = false;
    bool device_cache_valid = false;
    bool ext_cache_valid = false;
    app_settings_set_defaults(&loaded);

    nvs_handle_t handle;
    esp_err_t err = nvs_open(TUNER_SETTINGS_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_OK) {
        tuner_settings_blob_t blob = {0};
        size_t len = sizeof(blob);
        err = nvs_get_blob(handle, TUNER_SETTINGS_NVS_KEY_BLOB, &blob, &len);
        nvs_close(handle);
        if (err == ESP_OK && len == sizeof(blob) && blob.version == TUNER_SETTINGS_VERSION) {
            loaded.tuner = blob.settings;
            loaded_tuner_blob = blob;
            tuner_cache_valid = true;
        } else if (err == ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGI(TAG, "no saved tuner settings, using defaults");
        } else if (err == ESP_OK) {
            ESP_LOGW(TAG, "invalid tuner settings blob, using defaults");
        } else {
            ESP_LOGE(TAG, "read tuner settings failed: %s", esp_err_to_name(err));
        }
    } else if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "tuner settings namespace absent, using defaults");
    } else {
        ESP_LOGE(TAG, "open tuner settings NVS failed: %s", esp_err_to_name(err));
    }

    app_tuner_ext_settings_set_defaults(&loaded_ext);
    bool loaded_fmsi = true;
    bool fmsi_cache_valid = false;
    bool loaded_cw_narrow = false;
    bool cw_narrow_cache_valid = false;
    bool loaded_fixed_squelch = false;
    bool fixed_squelch_cache_valid = false;
    bool loaded_am_nr = false;
    bool am_nr_cache_valid = false;
    uint16_t loaded_am_nb = 0U;
    bool am_nb_cache_valid = false;
    uint16_t loaded_am_cc = 0U;
    bool am_cc_cache_valid = false;
    tuner_rds_mode_t loaded_rds_mode = TUNER_RDS_MODE_STANDARD;
    bool rds_mode_cache_valid = false;
    bool loaded_pi_squelch = false;
    bool pi_squelch_cache_valid = false;
    uint8_t loaded_long_ps_mode = 2U;
    bool long_ps_mode_cache_valid = false;
    bool loaded_raw_rt = false;
    bool raw_rt_cache_valid = false;
    bool loaded_eon_ta = false;
    bool eon_ta_cache_valid = false;
    bool loaded_logbook_udp = false;
    bool logbook_udp_cache_valid = false;
    tuner_dsp_settings_blob_t loaded_dsp_blob = {0};
    tuner_dsp_settings_t loaded_dsp;
    bool dsp_cache_valid = false;
    tuner_dsp_settings_default(&loaded_dsp);
    s_tuner_ext_loaded = false;
    err = nvs_open(TUNER_EXT_SETTINGS_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_OK) {
        tuner_ext_settings_blob_t ext_blob = {0};
        size_t ext_len = sizeof(ext_blob);
        uint32_t stored_crc = 0;
        bool has_crc = false;
        uint8_t stored_fmsi = 1U;
        esp_err_t fmsi_err = nvs_get_u8(handle, TUNER_EXT_SETTINGS_NVS_KEY_FMSI, &stored_fmsi);
        if (fmsi_err == ESP_OK) {
            if (stored_fmsi <= 1U) {
                loaded_fmsi = stored_fmsi != 0;
                fmsi_cache_valid = true;
            } else {
                ESP_LOGW(TAG, "invalid saved fmsi=%u; using default on", (unsigned)stored_fmsi);
            }
        } else if (fmsi_err != ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGE(TAG, "read fmsi setting failed: %s", esp_err_to_name(fmsi_err));
        }
        uint8_t stored_flag = 0U;
        if (nvs_get_u8(handle, TUNER_EXT_SETTINGS_NVS_KEY_CWNAR, &stored_flag) == ESP_OK &&
            stored_flag <= 1U) {
            loaded_cw_narrow = stored_flag != 0;
            cw_narrow_cache_valid = true;
        }
        stored_flag = 0U;
        if (nvs_get_u8(handle, TUNER_EXT_SETTINGS_NVS_KEY_FXSQL, &stored_flag) == ESP_OK &&
            stored_flag <= 1U) {
            loaded_fixed_squelch = stored_flag != 0;
            fixed_squelch_cache_valid = true;
        }
        stored_flag = 0U;
        if (nvs_get_u8(handle, TUNER_EXT_SETTINGS_NVS_KEY_AMNR, &stored_flag) == ESP_OK &&
            stored_flag <= 1U) {
            loaded_am_nr = stored_flag != 0;
            am_nr_cache_valid = true;
        }
        uint16_t stored_u16 = 0U;
        if (nvs_get_u16(handle, TUNER_EXT_SETTINGS_NVS_KEY_AMNB, &stored_u16) == ESP_OK &&
            (stored_u16 == 0U || (stored_u16 >= 50U && stored_u16 <= 150U))) {
            loaded_am_nb = stored_u16;
            am_nb_cache_valid = true;
        }
        stored_u16 = 0U;
        if (nvs_get_u16(handle, TUNER_EXT_SETTINGS_NVS_KEY_AMCC, &stored_u16) == ESP_OK &&
            (stored_u16 == 0U || (stored_u16 >= 50U && stored_u16 <= 150U))) {
            loaded_am_cc = stored_u16;
            am_cc_cache_valid = true;
        }
        stored_flag = 0U;
        if (nvs_get_u8(handle, TUNER_EXT_SETTINGS_NVS_KEY_RDSMD, &stored_flag) == ESP_OK &&
            stored_flag <= (uint8_t)TUNER_RDS_MODE_RAW_DX) {
            loaded_rds_mode = (tuner_rds_mode_t)stored_flag;
            rds_mode_cache_valid = true;
        }
        stored_flag = 0U;
        if (nvs_get_u8(handle, TUNER_EXT_SETTINGS_NVS_KEY_PISQL, &stored_flag) == ESP_OK &&
            stored_flag <= 1U) {
            loaded_pi_squelch = stored_flag != 0;
            pi_squelch_cache_valid = true;
        }
        stored_flag = 2U;
        if (nvs_get_u8(handle, TUNER_EXT_SETTINGS_NVS_KEY_LPSMD, &stored_flag) == ESP_OK &&
            stored_flag <= 2U) {
            loaded_long_ps_mode = stored_flag;
            long_ps_mode_cache_valid = true;
        }
        stored_flag = 0U;
        if (nvs_get_u8(handle, TUNER_EXT_SETTINGS_NVS_KEY_RTRAW, &stored_flag) == ESP_OK &&
            stored_flag <= 1U) {
            loaded_raw_rt = stored_flag != 0;
            raw_rt_cache_valid = true;
        }
        stored_flag = 0U;
        if (nvs_get_u8(handle, TUNER_EXT_SETTINGS_NVS_KEY_EONTA, &stored_flag) == ESP_OK &&
            stored_flag <= 1U) {
            loaded_eon_ta = stored_flag != 0;
            eon_ta_cache_valid = true;
        }
        stored_flag = 0U;
        if (nvs_get_u8(handle, TUNER_EXT_SETTINGS_NVS_KEY_LOGUDP, &stored_flag) == ESP_OK &&
            stored_flag <= 1U) {
            loaded_logbook_udp = stored_flag != 0;
            logbook_udp_cache_valid = true;
        }
        tuner_dsp_settings_blob_t dsp_blob = {0};
        size_t dsp_len = sizeof(dsp_blob);
        uint32_t dsp_crc = 0;
        if (nvs_get_blob(handle, TUNER_DSP_SETTINGS_NVS_KEY_BLOB, &dsp_blob, &dsp_len) == ESP_OK &&
            dsp_len == sizeof(dsp_blob) &&
            dsp_blob.version == TUNER_DSP_SETTINGS_VERSION &&
            nvs_get_u32(handle, TUNER_DSP_SETTINGS_NVS_KEY_CRC, &dsp_crc) == ESP_OK &&
            app_settings_crc32_le(&dsp_blob, sizeof(dsp_blob)) == dsp_crc &&
            tuner_dsp_settings_valid(&dsp_blob.settings)) {
            loaded_dsp = dsp_blob.settings;
            loaded_dsp_blob = dsp_blob;
            dsp_cache_valid = true;
        }
        err = nvs_get_blob(handle, TUNER_EXT_SETTINGS_NVS_KEY_BLOB, &ext_blob, &ext_len);
        if (err == ESP_OK && ext_len == sizeof(ext_blob) &&
            ext_blob.version == TUNER_EXT_SETTINGS_VERSION &&
            nvs_get_u32(handle, TUNER_EXT_SETTINGS_NVS_KEY_CRC, &stored_crc) == ESP_OK) {
            has_crc = true;
        }
        nvs_close(handle);
        if (err == ESP_OK && ext_len == sizeof(ext_blob) &&
            ext_blob.version == TUNER_EXT_SETTINGS_VERSION) {
            uint32_t computed_crc = app_settings_crc32_le(&ext_blob, sizeof(ext_blob));
            if (has_crc && stored_crc != computed_crc) {
                // Corrupt record: keep it untouched (no erase/overwrite) and use defaults.
                ESP_LOGW(TAG, "tuner_ext CRC mismatch stored=0x%08" PRIx32 " computed=0x%08" PRIx32
                         "; ignoring saved tuner_ext and using defaults",
                         stored_crc, computed_crc);
            } else {
                loaded_ext = ext_blob.settings;
                loaded_ext_blob = ext_blob;
                ext_cache_valid = true;
                s_tuner_ext_loaded = true;
            }
        } else if (err == ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGI(TAG, "no saved tuner_ext settings, using defaults");
        } else if (err == ESP_OK) {
            ESP_LOGW(TAG, "invalid tuner_ext settings blob, using defaults");
        } else {
            ESP_LOGE(TAG, "read tuner_ext settings failed: %s", esp_err_to_name(err));
        }
    } else if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "tuner_ext namespace absent, using defaults");
    } else {
        ESP_LOGE(TAG, "open tuner_ext NVS failed: %s", esp_err_to_name(err));
    }
    app_tuner_ext_settings_normalize(&loaded_ext);

    err = nvs_open(DEVICE_SETTINGS_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_OK) {
        device_settings_blob_t blob = {0};
        size_t len = sizeof(blob);
        err = nvs_get_blob(handle, DEVICE_SETTINGS_NVS_KEY_BLOB, &blob, &len);
        nvs_close(handle);
        if (err == ESP_OK && len == sizeof(blob) && blob.version == DEVICE_SETTINGS_VERSION) {
            loaded.device = blob.settings;
            loaded_device_blob = blob;
            device_cache_valid = true;
        } else if (err == ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGI(TAG, "no saved device settings, using defaults");
        } else if (err == ESP_OK) {
            ESP_LOGW(TAG, "invalid device settings blob, using defaults");
        } else {
            ESP_LOGE(TAG, "read device settings failed: %s", esp_err_to_name(err));
        }
    } else if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "device settings namespace absent, using defaults");
    } else {
        ESP_LOGE(TAG, "open device settings NVS failed: %s", esp_err_to_name(err));
    }

    app_settings_normalize(&loaded);

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_settings = loaded;
    s_tuner_ext = loaded_ext;
    s_tuner_persisted = loaded_tuner_blob;
    s_tuner_persisted_valid = tuner_cache_valid;
    s_device_persisted = loaded_device_blob;
    s_device_persisted_valid = device_cache_valid;
    s_ext_persisted = loaded_ext_blob;
    s_ext_persisted_valid = ext_cache_valid;
    s_fmsi_enabled = loaded_fmsi;
    s_fmsi_persisted = loaded_fmsi;
    s_fmsi_persisted_valid = fmsi_cache_valid;
    s_cw_narrow_enabled = loaded_cw_narrow;
    s_cw_narrow_persisted = loaded_cw_narrow;
    s_cw_narrow_persisted_valid = cw_narrow_cache_valid;
    s_fixed_squelch_enabled = loaded_fixed_squelch;
    s_fixed_squelch_persisted = loaded_fixed_squelch;
    s_fixed_squelch_persisted_valid = fixed_squelch_cache_valid;
    s_am_nr_enabled = loaded_am_nr;
    s_am_nr_persisted = loaded_am_nr;
    s_am_nr_persisted_valid = am_nr_cache_valid;
    s_am_nb_start = loaded_am_nb;
    s_am_nb_persisted = loaded_am_nb;
    s_am_nb_persisted_valid = am_nb_cache_valid;
    s_am_cc_start = loaded_am_cc;
    s_am_cc_persisted = loaded_am_cc;
    s_am_cc_persisted_valid = am_cc_cache_valid;
    s_rds_mode = loaded_rds_mode;
    s_rds_mode_persisted = loaded_rds_mode;
    s_rds_mode_persisted_valid = rds_mode_cache_valid;
    s_pi_squelch_enabled = loaded_pi_squelch;
    s_pi_squelch_persisted = loaded_pi_squelch;
    s_pi_squelch_persisted_valid = pi_squelch_cache_valid;
    s_long_ps_mode = loaded_long_ps_mode;
    s_long_ps_mode_persisted = loaded_long_ps_mode;
    s_long_ps_mode_persisted_valid = long_ps_mode_cache_valid;
    s_raw_rt_enabled = loaded_raw_rt;
    s_raw_rt_persisted = loaded_raw_rt;
    s_raw_rt_persisted_valid = raw_rt_cache_valid;
    s_eon_ta_enabled = loaded_eon_ta;
    s_eon_ta_persisted = loaded_eon_ta;
    s_eon_ta_persisted_valid = eon_ta_cache_valid;
    s_logbook_udp_enabled = loaded_logbook_udp;
    s_logbook_udp_persisted = loaded_logbook_udp;
    s_logbook_udp_persisted_valid = logbook_udp_cache_valid;
    s_dsp_settings = loaded_dsp;
    s_dsp_persisted = loaded_dsp_blob;
    s_dsp_persisted_valid = dsp_cache_valid;
    s_dsp_dirty = false;
    s_dsp_reason = NULL;
    s_tuner_dirty = false;
    s_ext_dirty = false;
    s_fmsi_dirty = false;
    s_cw_narrow_dirty = false;
    s_fixed_squelch_dirty = false;
    s_am_nr_dirty = false;
    s_am_nb_dirty = false;
    s_am_cc_dirty = false;
    s_rds_mode_dirty = false;
    s_pi_squelch_dirty = false;
    s_long_ps_mode_dirty = false;
    s_raw_rt_dirty = false;
    s_eon_ta_dirty = false;
    s_logbook_udp_dirty = false;
    s_busy_owner = APP_SETTINGS_BUSY_OWNER_NONE;
    s_initialized = true;
    xSemaphoreGive(s_settings_mutex);

    nvs_stats_t stats = {0};
    esp_err_t stats_err = nvs_get_stats(NULL, &stats);
    if (stats_err == ESP_OK) {
        size_t free_percent = stats.total_entries > 0
            ? (stats.free_entries * 100U) / stats.total_entries
            : 0;
        ESP_LOGI(TAG, "NVS health: used=%u free=%u available=%u total=%u namespaces=%u free_pct=%u",
                 (unsigned)stats.used_entries,
                 (unsigned)stats.free_entries,
                 (unsigned)stats.available_entries,
                 (unsigned)stats.total_entries,
                 (unsigned)stats.namespace_count,
                 (unsigned)free_percent);
        if (free_percent < APP_NVS_HEALTH_FREE_WARN_PERCENT) {
            ESP_LOGW(TAG, "NVS free entries below %u%% threshold",
                     (unsigned)APP_NVS_HEALTH_FREE_WARN_PERCENT);
        }
    } else {
        ESP_LOGW(TAG, "NVS health stats unavailable: %s", esp_err_to_name(stats_err));
    }

    return ESP_OK;
}

void app_settings_get_all(app_settings_t *settings)
{
    if (settings == NULL) {
        return;
    }

    if (!s_initialized || s_settings_mutex == NULL) {
        app_settings_set_defaults(settings);
        return;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    *settings = s_settings;
    xSemaphoreGive(s_settings_mutex);
}

void app_settings_get_tuner(app_tuner_settings_t *settings)
{
    if (settings == NULL) {
        return;
    }

    if (!s_initialized || s_settings_mutex == NULL) {
        app_tuner_settings_set_defaults(settings);
        return;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    *settings = s_settings.tuner;
    xSemaphoreGive(s_settings_mutex);
}

void app_settings_get_device(app_device_settings_t *settings)
{
    if (settings == NULL) {
        return;
    }

    if (!s_initialized || s_settings_mutex == NULL) {
        app_device_settings_set_defaults(settings);
        return;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    *settings = s_settings.device;
    xSemaphoreGive(s_settings_mutex);
}

void app_settings_get_tuner_ext(tuner_ext_settings_t *settings)
{
    if (settings == NULL) {
        return;
    }
    if (!s_initialized || s_settings_mutex == NULL) {
        app_tuner_ext_settings_set_defaults(settings);
        return;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    *settings = s_tuner_ext;
    xSemaphoreGive(s_settings_mutex);
}

static esp_err_t apply_ext_settings(const tuner_ext_settings_t *ext, bool apply_demod)
{
    if (ext == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    return tuner_controller_apply_ext_settings(ext, apply_demod);
}

esp_err_t app_settings_apply(void)
{
    if (!app_settings_ready()) {
        return ESP_ERR_INVALID_STATE;
    }

    app_settings_t settings;
    app_settings_get_all(&settings);
    tuner_ext_settings_t ext;
    app_settings_get_tuner_ext(&ext);
    bool ext_loaded = s_tuner_ext_loaded;

    esp_err_t err = apply_tuner_settings(tuner_settings(&settings));
    if (err != ESP_OK) {
        return err;
    }
    err = apply_ext_settings(&ext, ext_loaded);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "apply tuner_ext settings returned: %s", esp_err_to_name(err));
    }
    if (tef6686_fmsi_supported()) {
        esp_err_t fmsi_err = tuner_controller_set_fmsi(app_settings_get_fmsi());
        if (fmsi_err != ESP_OK) {
            ESP_LOGW(TAG, "apply fmsi setting returned: %s", esp_err_to_name(fmsi_err));
        }
    }
    esp_err_t cw_err = tuner_controller_set_cw_narrow(app_settings_get_cw_narrow());
    if (cw_err != ESP_OK && cw_err != ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGW(TAG, "apply cw_narrow setting returned: %s", esp_err_to_name(cw_err));
    }
    esp_err_t nr_err = tuner_controller_set_am_nr(app_settings_get_am_nr());
    if (nr_err != ESP_OK) {
        ESP_LOGW(TAG, "apply am_nr setting returned: %s", esp_err_to_name(nr_err));
    }
    esp_err_t nb_err = tuner_controller_set_am_nb(app_settings_get_am_nb());
    if (nb_err != ESP_OK) {
        ESP_LOGW(TAG, "apply am_nb setting returned: %s", esp_err_to_name(nb_err));
    }
    esp_err_t cc_err = tuner_controller_set_am_cochannel(app_settings_get_am_cochannel(), 3U);
    if (cc_err != ESP_OK) {
        ESP_LOGW(TAG, "apply am_cochannel setting returned: %s", esp_err_to_name(cc_err));
    }
    esp_err_t rds_err = tuner_controller_set_rds_mode(app_settings_get_rds_mode());
    if (rds_err != ESP_OK) {
        ESP_LOGW(TAG, "apply rds_mode setting returned: %s", esp_err_to_name(rds_err));
    }
    (void)tuner_controller_set_pi_squelch(app_settings_get_pi_squelch(), "");
    (void)tuner_controller_set_eon_ta_enabled(app_settings_get_eon_ta_enabled());
    tuner_dsp_settings_t dsp;
    app_settings_get_dsp_settings(&dsp);
    esp_err_t dsp_err = tuner_controller_set_dsp_settings(&dsp);
    if (dsp_err != ESP_OK) {
        ESP_LOGW(TAG, "apply DSP tuning settings returned: %s", esp_err_to_name(dsp_err));
    }
    return apply_device_settings(device_settings(&settings));
}

esp_err_t app_settings_flush_pending(void)
{
    if (!app_settings_ready()) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    if (s_persist_timer != NULL) {
        esp_err_t stop_err = esp_timer_stop(s_persist_timer);
        if (stop_err != ESP_OK && stop_err != ESP_ERR_INVALID_STATE) {
            ESP_LOGW(TAG, "stop settings persist timer failed: %s", esp_err_to_name(stop_err));
        }
    }
    esp_err_t err = flush_pending_locked("flush_pending");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_get_nvs_health(app_nvs_health_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));

    bool locked = false;
    if (s_settings_mutex != NULL) {
        xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
        locked = true;
    }
    out->commit_count = s_commit_count;
    out->skipped_unchanged_count = s_skipped_unchanged_count;
    out->last_error = s_last_persist_error;
    out->dirty = s_tuner_dirty || s_ext_dirty || s_fmsi_dirty ||
                 s_cw_narrow_dirty || s_fixed_squelch_dirty ||
                 s_am_nr_dirty || s_am_nb_dirty || s_am_cc_dirty || s_rds_mode_dirty ||
                 s_pi_squelch_dirty || s_long_ps_mode_dirty || s_raw_rt_dirty || s_eon_ta_dirty ||
                 s_logbook_udp_dirty || s_dsp_dirty;

    nvs_stats_t stats = {0};
    esp_err_t err = nvs_get_stats(NULL, &stats);
    if (err == ESP_OK) {
        out->used_entries = stats.used_entries;
        out->free_entries = stats.free_entries;
        out->available_entries = stats.available_entries;
        out->total_entries = stats.total_entries;
        out->namespace_count = stats.namespace_count;
        if (stats.total_entries > 0) {
            out->free_percent = (uint8_t)((stats.free_entries * 100U) / stats.total_entries);
        }
        out->health_ok = out->free_percent >= APP_NVS_HEALTH_FREE_WARN_PERCENT;
    } else {
        out->last_error = err;
        out->health_ok = false;
        ESP_LOGW(TAG, "NVS health stats unavailable: %s", esp_err_to_name(err));
    }
    if (locked) {
        xSemaphoreGive(s_settings_mutex);
    }
    return err;
}

esp_err_t app_settings_update_tuner(const app_tuner_settings_t *settings, const char *reason)
{
    if (settings == NULL || !app_settings_ready()) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    app_tuner_settings_t normalized = *settings;
    app_tuner_settings_normalize(&normalized);

    err = apply_tuner_settings(&normalized);
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_settings.tuner = normalized;
    err = persist_tuner_settings_locked(reason != NULL ? reason : "update");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_update_device(const app_device_settings_t *settings, const char *reason)
{
    if (settings == NULL || !app_settings_ready()) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    app_device_settings_t normalized = *settings;
    app_device_settings_normalize(&normalized);

    err = apply_device_settings(&normalized);
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_settings.device = normalized;
    err = persist_device_settings_locked(reason != NULL ? reason : "update_device");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_reset_all(void)
{
    if (!app_settings_ready()) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    app_settings_t defaults = {0};
    tuner_ext_settings_t ext_defaults;
    app_settings_set_defaults(&defaults);
    app_settings_normalize(&defaults);
    app_tuner_ext_settings_set_defaults(&ext_defaults);

    err = apply_tuner_settings(&defaults.tuner);
    if (err == ESP_OK) {
        err = apply_ext_settings(&ext_defaults, false);
    }
    if (err == ESP_OK && tef6686_fmsi_supported()) {
        err = tuner_controller_set_fmsi(true);
    }
    if (err == ESP_OK) {
        err = tuner_controller_set_am_nr(false);
    }
    if (err == ESP_OK) {
        err = tuner_controller_set_am_nb(0U);
    }
    if (err == ESP_OK) {
        err = tuner_controller_set_am_cochannel(0U, 3U);
    }
    if (err == ESP_OK) {
        err = tuner_controller_set_rds_mode(TUNER_RDS_MODE_STANDARD);
    }
    if (err == ESP_OK) {
        err = tuner_controller_set_pi_squelch(false, "");
    }
    if (err == ESP_OK) {
        err = tuner_controller_set_eon_ta_enabled(false);
    }
    tuner_dsp_settings_t dsp_defaults;
    tuner_dsp_settings_default(&dsp_defaults);
    if (err == ESP_OK) {
        err = tuner_controller_set_dsp_settings(&dsp_defaults);
    }
    if (err == ESP_OK) {
        err = apply_device_settings(&defaults.device);
    }
    if (err != ESP_OK) {
        return err;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    if (s_persist_timer != NULL) {
        esp_err_t stop_err = esp_timer_stop(s_persist_timer);
        if (stop_err != ESP_OK && stop_err != ESP_ERR_INVALID_STATE) {
            ESP_LOGW(TAG, "stop settings persist timer failed: %s", esp_err_to_name(stop_err));
        }
    }
    s_tuner_dirty = false;
    s_ext_dirty = false;
    s_fmsi_dirty = false;
    s_cw_narrow_dirty = false;
    s_fixed_squelch_dirty = false;
    s_am_nr_dirty = false;
    s_am_nb_dirty = false;
    s_am_cc_dirty = false;
    s_rds_mode_dirty = false;
    s_pi_squelch_dirty = false;
    s_long_ps_mode_dirty = false;
    s_raw_rt_dirty = false;
    s_eon_ta_dirty = false;
    s_logbook_udp_dirty = false;
    s_dsp_dirty = false;
    s_tuner_persisted_valid = false;
    s_device_persisted_valid = false;
    s_ext_persisted_valid = false;
    s_fmsi_persisted_valid = false;
    s_cw_narrow_persisted_valid = false;
    s_fixed_squelch_persisted_valid = false;
    s_am_nr_persisted_valid = false;
    s_am_nb_persisted_valid = false;
    s_am_cc_persisted_valid = false;
    s_rds_mode_persisted_valid = false;
    s_pi_squelch_persisted_valid = false;
    s_long_ps_mode_persisted_valid = false;
    s_raw_rt_persisted_valid = false;
    s_eon_ta_persisted_valid = false;
    s_logbook_udp_persisted_valid = false;
    s_dsp_persisted_valid = false;
    s_settings = defaults;
    s_tuner_ext = ext_defaults;
    s_fmsi_enabled = true;
    s_cw_narrow_enabled = false;
    s_fixed_squelch_enabled = false;
    s_am_nr_enabled = false;
    s_am_nb_start = 0U;
    s_am_cc_start = 0U;
    s_rds_mode = TUNER_RDS_MODE_STANDARD;
    s_pi_squelch_enabled = false;
    s_long_ps_mode = 2U;
    s_raw_rt_enabled = false;
    s_eon_ta_enabled = false;
    s_logbook_udp_enabled = false;
    s_dsp_settings = dsp_defaults;
    s_tuner_ext_loaded = false;

    // Hold the settings mutex across all key erases so a concurrent setter
    // cannot write a new blob between reset and erase.
    err = erase_settings_key(TUNER_SETTINGS_NVS_NAMESPACE, TUNER_SETTINGS_NVS_KEY_BLOB);
    if (err == ESP_OK) {
        err = erase_settings_key(DEVICE_SETTINGS_NVS_NAMESPACE, DEVICE_SETTINGS_NVS_KEY_BLOB);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_EXT_SETTINGS_NVS_KEY_BLOB);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_EXT_SETTINGS_NVS_KEY_CRC);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_EXT_SETTINGS_NVS_KEY_FMSI);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_EXT_SETTINGS_NVS_KEY_CWNAR);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_EXT_SETTINGS_NVS_KEY_FXSQL);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_EXT_SETTINGS_NVS_KEY_AMNR);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_EXT_SETTINGS_NVS_KEY_AMNB);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_EXT_SETTINGS_NVS_KEY_AMCC);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_EXT_SETTINGS_NVS_KEY_RDSMD);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_EXT_SETTINGS_NVS_KEY_PISQL);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_EXT_SETTINGS_NVS_KEY_LPSMD);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_EXT_SETTINGS_NVS_KEY_RTRAW);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_EXT_SETTINGS_NVS_KEY_EONTA);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_EXT_SETTINGS_NVS_KEY_LOGUDP);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_DSP_SETTINGS_NVS_KEY_BLOB);
    }
    if (err == ESP_OK) {
        err = erase_settings_key(TUNER_EXT_SETTINGS_NVS_NAMESPACE, TUNER_DSP_SETTINGS_NVS_KEY_CRC);
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_begin_busy(app_settings_busy_owner_t owner)
{
    esp_err_t err = ESP_OK;

    if (owner == APP_SETTINGS_BUSY_OWNER_NONE || !app_settings_ready()) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    if (s_busy_owner != APP_SETTINGS_BUSY_OWNER_NONE && s_busy_owner != owner) {
        err = ESP_ERR_INVALID_STATE;
    } else {
        s_busy_owner = owner;
    }
    xSemaphoreGive(s_settings_mutex);

    return err;
}

void app_settings_end_busy(app_settings_busy_owner_t owner)
{
    if (owner == APP_SETTINGS_BUSY_OWNER_NONE || !app_settings_ready()) {
        return;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    if (s_busy_owner == owner) {
        s_busy_owner = APP_SETTINGS_BUSY_OWNER_NONE;
    }
    xSemaphoreGive(s_settings_mutex);
}

esp_err_t app_settings_tune_fm(uint32_t freq_khz)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_tune_fm(freq_khz);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    tuner_state_t state = tuner_controller_get_state();
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    sync_tuned_frequency_from_state_locked(&state, freq_khz);
    err = persist_tuner_settings_locked("tune_fm");
    if (err == ESP_OK && s_tuner_ext_loaded && s_tuner_ext.demod != TEF_DEMOD_WFM) {
        s_tuner_ext.demod = TEF_DEMOD_WFM;
        err = persist_ext_locked("legacy_tune_fm");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_tune_am(uint32_t freq_khz)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_tune_am(freq_khz);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    tuner_state_t state = tuner_controller_get_state();
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    sync_tuned_frequency_from_state_locked(&state, freq_khz);
    err = persist_tuner_settings_locked("tune_am");
    if (err == ESP_OK && s_tuner_ext_loaded && s_tuner_ext.demod != TEF_DEMOD_AM) {
        s_tuner_ext.demod = TEF_DEMOD_AM;
        err = persist_ext_locked("legacy_tune_am");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_switch_band(tef_band_t band, uint32_t *applied_freq_khz)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    uint32_t applied_freq = 0;
    err = tuner_controller_switch_band(band, &applied_freq);
    if (err != ESP_OK) {
        return err;
    }

    if (applied_freq_khz != NULL) {
        *applied_freq_khz = applied_freq;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    tuner_ext_state_t ext_state;
    tuner_controller_get_ext_state(&ext_state);
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    update_band_frequency_locked(band, applied_freq > 0 ? applied_freq : default_freq_for_band(band));
    err = persist_tuner_settings_locked("switch_band");
    if (err == ESP_OK && s_tuner_ext_loaded && s_tuner_ext.demod != ext_state.settings.demod) {
        s_tuner_ext.demod = ext_state.settings.demod;
        err = persist_ext_locked("legacy_switch_band");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_start_seek(bool up, bool am_mode)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    return tuner_controller_start_seek(up, am_mode);
}

esp_err_t app_settings_set_volume(uint8_t volume)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_set_volume(volume);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    tuner_settings_mut()->volume = volume;
    err = persist_tuner_settings_locked("set_volume");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_mute(bool mute)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_set_mute(mute);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    tuner_settings_mut()->muted = mute;
    err = persist_tuner_settings_locked("set_mute");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_deemphasis(uint16_t timeconstant)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_set_deemphasis(timeconstant);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    tuner_settings_mut()->deemphasis_us = timeconstant;
    err = persist_tuner_settings_locked("set_deemphasis");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_softmute_fm(bool on)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_set_softmute_fm(on);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    tuner_settings_mut()->softmute_fm = on;
    err = persist_tuner_settings_locked("set_softmute_fm");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_softmute_am(bool on)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_set_softmute_am(on);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    tuner_settings_mut()->softmute_am = on;
    err = persist_tuner_settings_locked("set_softmute_am");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_bandwidth_fm(uint16_t bandwidth_khz)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_set_bandwidth_fm(bandwidth_khz);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    tuner_settings_mut()->fm_bandwidth_khz = bandwidth_khz;
    err = persist_tuner_settings_locked("set_bandwidth_fm");
    if (err == ESP_OK && s_tuner_ext_loaded && s_tuner_ext.fm_custom_bw_khz != 0) {
        s_tuner_ext.fm_custom_bw_khz = 0;
        err = persist_ext_locked("clear_ext_fm_custom_bw");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_bandwidth_am(uint16_t bandwidth_khz)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_set_bandwidth_am(bandwidth_khz);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    tuner_settings_mut()->am_bandwidth_khz = bandwidth_khz;
    err = persist_tuner_settings_locked("set_bandwidth_am");
    if (err == ESP_OK && s_tuner_ext_loaded && s_tuner_ext.am_filter != 0) {
        s_tuner_ext.am_filter = 0;
        err = persist_ext_locked("clear_ext_am_filter");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_agc_index(uint8_t index)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_set_agc_index(index);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    tuner_settings_mut()->agc_index = index;
    err = persist_tuner_settings_locked("set_agc_index");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_xdr_audio_mode(tuner_xdr_audio_mode_t mode)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_set_xdr_audio_mode(mode);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    tuner_settings_mut()->audio_mode = mode;
    err = persist_tuner_settings_locked("set_audio_mode");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_xdr_eq(bool ims_enabled, bool eq_enabled)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_set_xdr_eq(ims_enabled, eq_enabled);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    tuner_settings_mut()->ims_enabled = ims_enabled;
    tuner_settings_mut()->eq_enabled = eq_enabled;
    err = persist_tuner_settings_locked("set_xdr_eq");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_antenna(uint8_t antenna_index)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_set_antenna(antenna_index);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    device_settings_mut()->antenna_index = antenna_index;
    err = persist_device_settings_locked("set_antenna");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_ble_enabled(bool enabled)
{
    // Pure config persistence (reboot to apply); does not touch tuner hardware,
    // so it must not be blocked by a scan busy lock.
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    esp_err_t err;

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    device_settings_mut()->ble_enabled = enabled;
    err = persist_device_settings_locked("set_ble_enabled");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_tcp_enabled(bool enabled)
{
    // Pure config persistence (reboot to apply); not tuner-hardware related.
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    esp_err_t err;

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    device_settings_mut()->tcp_enabled = enabled;
    err = persist_device_settings_locked("set_tcp_enabled");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_tcp_password(const char *password)
{
    if (password == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t len = strlen(password);
    if (len >= APP_TCP_PASSWORD_MAX) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    esp_err_t err;

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    memset(device_settings_mut()->tcp_password, 0, sizeof(device_settings_mut()->tcp_password));
    memcpy(device_settings_mut()->tcp_password, password, len);
    err = persist_device_settings_locked("set_tcp_password");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_tcp_port(uint16_t port)
{
    if (port == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    esp_err_t err;

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    device_settings_mut()->tcp_port = port;
    err = persist_device_settings_locked("set_tcp_port");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_net_audio_enabled(bool enabled)
{
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    esp_err_t err;
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    device_settings_mut()->net_audio_enabled = enabled;
    err = persist_device_settings_locked("set_net_audio_enabled");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_net_audio_host(const char *host)
{
    if (host == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t len = strlen(host);
    if (len >= APP_NET_AUDIO_HOST_MAX) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    esp_err_t err;
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    memset(device_settings_mut()->net_audio_host, 0, sizeof(device_settings_mut()->net_audio_host));
    memcpy(device_settings_mut()->net_audio_host, host, len);
    err = persist_device_settings_locked("set_net_audio_host");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_net_audio_port(uint16_t port)
{
    if (port == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    esp_err_t err;
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    device_settings_mut()->net_audio_port = port;
    err = persist_device_settings_locked("set_net_audio_port");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_rtsp_enabled(bool enabled)
{
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    esp_err_t err;
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    device_settings_mut()->rtsp_enabled = enabled;
    err = persist_device_settings_locked("set_rtsp_enabled");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_rtsp_port(uint16_t port)
{
    if (port == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    esp_err_t err;
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    device_settings_mut()->rtsp_port = port;
    err = persist_device_settings_locked("set_rtsp_port");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_digital_audio_gain_db(uint8_t gain_db)
{
    if (gain_db > APP_DIGITAL_AUDIO_GAIN_DB_MAX) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = audio_set_digital_gain_db(gain_db);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    device_settings_mut()->digital_audio_gain_db = gain_db;
    err = persist_device_settings_locked("set_digital_audio_gain");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_auto_squelch(bool on)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_set_auto_squelch(on);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    tuner_settings_mut()->auto_squelch_enabled = on;
    err = persist_tuner_settings_locked("set_auto_squelch");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_squelch(int16_t threshold_db)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }

    err = tuner_controller_set_squelch(threshold_db);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }

    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    tuner_settings_mut()->squelch_threshold_db = threshold_db;
    err = persist_tuner_settings_locked("set_squelch");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

// ---- V3 extended preferences (Phase 2C) ------------------------------

// OIRT/AIR tuning is session-only and must never desync the frozen 48B legacy blob.
static bool band_persists_legacy_settings(tef_band_t band)
{
    return band == TEF_BAND_FM || band == TEF_BAND_LW ||
           band == TEF_BAND_MW || band == TEF_BAND_SW;
}

static esp_err_t persist_ext_locked(const char *reason)
{
    esp_err_t err = persist_tuner_ext_settings_locked(reason);
    if (err == ESP_OK) {
        s_tuner_ext_loaded = true;
    }
    return err;
}

static esp_err_t finish_switch_band_ext(tef_band_t band, uint32_t applied_hz)
{
    if (!app_settings_ready() || !band_persists_legacy_settings(band)) {
        return ESP_OK;
    }
    tuner_ext_state_t ext_state;
    tuner_controller_get_ext_state(&ext_state);
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    uint32_t khz = applied_hz > 0 ? applied_hz / 1000U : default_freq_for_band(band);
    update_band_frequency_locked(band, khz);
    esp_err_t err = persist_tuner_settings_locked("switch_band_ext");
    if (err == ESP_OK) {
        s_tuner_ext.demod = ext_state.settings.demod;
        err = persist_ext_locked("switch_band_ext");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_tune_ext(uint32_t freq_hz, tef_demod_t demod)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_tune_ext_hz(freq_hz, demod);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    tuner_state_t state = tuner_controller_get_state();
    if (!band_persists_legacy_settings(state.active_band)) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    sync_tuned_frequency_from_state_locked(&state, (freq_hz + 500U) / 1000U);
    err = persist_tuner_settings_locked("tune_ext");
    if (err == ESP_OK && s_tuner_ext.demod != demod) {
        s_tuner_ext.demod = demod;
        err = persist_ext_locked("tune_ext");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_switch_band_ext(tef_band_t band, uint32_t *applied_freq_hz)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    uint32_t applied_hz = 0;
    err = tuner_controller_switch_band_ext(band, &applied_hz);
    if (err != ESP_OK) {
        return err;
    }
    if (applied_freq_hz != NULL) {
        *applied_freq_hz = applied_hz;
    }
    return finish_switch_band_ext(band, applied_hz);
}

esp_err_t app_settings_switch_band_ext_demod(tef_band_t band, tef_demod_t demod,
                                             uint32_t *applied_freq_hz)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    uint32_t applied_hz = 0;
    err = tuner_controller_switch_band_ext_demod(band, demod, &applied_hz);
    if (err != ESP_OK) {
        return err;
    }
    if (applied_freq_hz != NULL) {
        *applied_freq_hz = applied_hz;
    }
    return finish_switch_band_ext(band, applied_hz);
}

esp_err_t app_settings_set_ext_demod(tef_demod_t demod)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_demod(demod);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    tuner_state_t state = tuner_controller_get_state();
    if (!band_persists_legacy_settings(state.active_band)) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_tuner_ext.demod = demod;
    err = persist_ext_locked("set_ext_demod");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_ext_am_filter(uint8_t choice)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_am_filter(choice);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_tuner_ext.am_filter = choice;
    err = persist_ext_locked("set_ext_am_filter");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_ext_fm_custom_bw(uint16_t bw_khz)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_fm_custom_bw(bw_khz);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_tuner_ext.fm_custom_bw_khz = bw_khz;
    err = persist_ext_locked("set_ext_fm_custom_bw");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_ext_step_hz(uint32_t step_hz)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_step_hz(step_hz);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_tuner_ext.step_hz = step_hz;
    err = persist_ext_locked("set_ext_step_hz");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_ext_no_mute_tuning(bool no_mute)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_no_mute_tuning(no_mute);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_tuner_ext.no_mute_tuning = no_mute;
    err = persist_ext_locked("set_ext_no_mute_tuning");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_ext_ssb_agc_fast(bool fast)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_ssb_agc_fast(fast);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_tuner_ext.ssb_agc_fast = fast;
    err = persist_ext_locked("set_ext_ssb_agc_fast");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_ext_sam_side(uint8_t side)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_sam_side(side);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_tuner_ext.sam_side = side;
    err = persist_ext_locked("set_ext_sam_side");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

esp_err_t app_settings_set_ext_polar_mode(uint8_t mode)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_polar_mode(mode);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_tuner_ext.polar_mode = mode;
    err = persist_ext_locked("set_ext_polar_mode");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

bool app_settings_get_fmsi(void)
{
    if (!s_initialized || s_settings_mutex == NULL) {
        return true;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    bool enabled = s_fmsi_enabled;
    xSemaphoreGive(s_settings_mutex);
    return enabled;
}

esp_err_t app_settings_set_fmsi(bool enabled)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_fmsi(enabled);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_fmsi_enabled = enabled;
    err = persist_fmsi_locked("set_fmsi");
    xSemaphoreGive(s_settings_mutex);
    return err;
}

bool app_settings_get_cw_narrow(void)
{
    if (!s_initialized || s_settings_mutex == NULL) {
        return false;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    bool enabled = s_cw_narrow_enabled;
    xSemaphoreGive(s_settings_mutex);
    return enabled;
}

esp_err_t app_settings_set_cw_narrow(bool enabled)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_cw_narrow(enabled);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_cw_narrow_enabled = enabled;
    s_cw_narrow_dirty = true;
    err = arm_persist_timer_locked();
    if (err != ESP_OK) {
        s_cw_narrow_dirty = false;
        err = write_u8_ext_flag_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_CWNAR,
            s_cw_narrow_enabled,
            &s_cw_narrow_persisted,
            &s_cw_narrow_persisted_valid,
            "set_cw_narrow");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

bool app_settings_get_fixed_squelch(void)
{
    if (!s_initialized || s_settings_mutex == NULL) {
        return false;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    bool fixed = s_fixed_squelch_enabled;
    xSemaphoreGive(s_settings_mutex);
    return fixed;
}

esp_err_t app_settings_set_fixed_squelch(bool fixed)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_fixed_squelch_enabled = fixed;
    s_fixed_squelch_dirty = true;
    err = arm_persist_timer_locked();
    if (err != ESP_OK) {
        s_fixed_squelch_dirty = false;
        err = write_u8_ext_flag_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_FXSQL,
            s_fixed_squelch_enabled,
            &s_fixed_squelch_persisted,
            &s_fixed_squelch_persisted_valid,
            "set_fixed_squelch");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

bool app_settings_get_am_nr(void)
{
    if (!s_initialized || s_settings_mutex == NULL) {
        return false;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    bool enabled = s_am_nr_enabled;
    xSemaphoreGive(s_settings_mutex);
    return enabled;
}

esp_err_t app_settings_set_am_nr(bool enabled)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_am_nr(enabled);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_am_nr_enabled = enabled;
    s_am_nr_dirty = true;
    err = arm_persist_timer_locked();
    if (err != ESP_OK) {
        s_am_nr_dirty = false;
        err = write_u8_ext_flag_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_AMNR,
            s_am_nr_enabled,
            &s_am_nr_persisted,
            &s_am_nr_persisted_valid,
            "set_am_nr");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

uint16_t app_settings_get_am_nb(void)
{
    if (!s_initialized || s_settings_mutex == NULL) {
        return 0U;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    uint16_t val = s_am_nb_start;
    xSemaphoreGive(s_settings_mutex);
    return val;
}

esp_err_t app_settings_set_am_nb(uint16_t start)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_am_nb(start);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_am_nb_start = start;
    s_am_nb_dirty = true;
    err = arm_persist_timer_locked();
    if (err != ESP_OK) {
        s_am_nb_dirty = false;
        err = write_u16_ext_val_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_AMNB,
            s_am_nb_start,
            &s_am_nb_persisted,
            &s_am_nb_persisted_valid,
            "set_am_nb");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

uint16_t app_settings_get_am_cochannel(void)
{
    if (!s_initialized || s_settings_mutex == NULL) {
        return 0U;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    uint16_t val = s_am_cc_start;
    xSemaphoreGive(s_settings_mutex);
    return val;
}

esp_err_t app_settings_set_am_cochannel(uint16_t start)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_am_cochannel(start, 3U);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_am_cc_start = start;
    s_am_cc_dirty = true;
    err = arm_persist_timer_locked();
    if (err != ESP_OK) {
        s_am_cc_dirty = false;
        err = write_u16_ext_val_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_AMCC,
            s_am_cc_start,
            &s_am_cc_persisted,
            &s_am_cc_persisted_valid,
            "set_am_cochannel");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

tuner_rds_mode_t app_settings_get_rds_mode(void)
{
    if (!s_initialized || s_settings_mutex == NULL) {
        return TUNER_RDS_MODE_STANDARD;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    tuner_rds_mode_t mode = s_rds_mode;
    xSemaphoreGive(s_settings_mutex);
    return mode;
}

esp_err_t app_settings_set_rds_mode(tuner_rds_mode_t mode)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_rds_mode(mode);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_rds_mode = mode;
    s_rds_mode_dirty = true;
    err = arm_persist_timer_locked();
    if (err != ESP_OK) {
        s_rds_mode_dirty = false;
        uint8_t persisted_u8 = (uint8_t)s_rds_mode_persisted;
        err = write_u8_ext_val_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_RDSMD,
            (uint8_t)s_rds_mode,
            &persisted_u8,
            &s_rds_mode_persisted_valid,
            "set_rds_mode");
        s_rds_mode_persisted = (tuner_rds_mode_t)persisted_u8;
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

bool app_settings_get_pi_squelch(void)
{
    if (!s_initialized || s_settings_mutex == NULL) {
        return false;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    bool en = s_pi_squelch_enabled;
    xSemaphoreGive(s_settings_mutex);
    return en;
}

esp_err_t app_settings_set_pi_squelch(bool enabled)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_pi_squelch(enabled, NULL);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_pi_squelch_enabled = enabled;
    s_pi_squelch_dirty = true;
    err = arm_persist_timer_locked();
    if (err != ESP_OK) {
        s_pi_squelch_dirty = false;
        err = write_u8_ext_flag_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_PISQL,
            s_pi_squelch_enabled,
            &s_pi_squelch_persisted,
            &s_pi_squelch_persisted_valid,
            "set_pi_squelch");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

uint8_t app_settings_get_long_ps_mode(void)
{
    if (!s_initialized || s_settings_mutex == NULL) {
        return 2U;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    uint8_t mode = s_long_ps_mode;
    xSemaphoreGive(s_settings_mutex);
    return mode;
}

esp_err_t app_settings_set_long_ps_mode(uint8_t mode)
{
    if (mode > 2U) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_long_ps_mode = mode;
    s_long_ps_mode_dirty = true;
    err = arm_persist_timer_locked();
    if (err != ESP_OK) {
        s_long_ps_mode_dirty = false;
        err = write_u8_ext_val_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_LPSMD,
            s_long_ps_mode,
            &s_long_ps_mode_persisted,
            &s_long_ps_mode_persisted_valid,
            "set_long_ps_mode");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

bool app_settings_get_raw_rt(void)
{
    if (!s_initialized || s_settings_mutex == NULL) {
        return false;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    bool en = s_raw_rt_enabled;
    xSemaphoreGive(s_settings_mutex);
    return en;
}

esp_err_t app_settings_set_raw_rt(bool enabled)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_raw_rt_enabled = enabled;
    s_raw_rt_dirty = true;
    err = arm_persist_timer_locked();
    if (err != ESP_OK) {
        s_raw_rt_dirty = false;
        err = write_u8_ext_flag_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_RTRAW,
            s_raw_rt_enabled,
            &s_raw_rt_persisted,
            &s_raw_rt_persisted_valid,
            "set_raw_rt");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

bool app_settings_get_eon_ta_enabled(void)
{
    if (!s_initialized || s_settings_mutex == NULL) {
        return false;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    bool en = s_eon_ta_enabled;
    xSemaphoreGive(s_settings_mutex);
    return en;
}

esp_err_t app_settings_set_eon_ta_enabled(bool enabled)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_eon_ta_enabled(enabled);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_eon_ta_enabled = enabled;
    s_eon_ta_dirty = true;
    err = arm_persist_timer_locked();
    if (err != ESP_OK) {
        s_eon_ta_dirty = false;
        err = write_u8_ext_flag_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_EONTA,
            s_eon_ta_enabled,
            &s_eon_ta_persisted,
            &s_eon_ta_persisted_valid,
            "set_eon_ta");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

bool app_settings_get_logbook_udp(void)
{
    if (!s_initialized || s_settings_mutex == NULL) {
        return false;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    bool en = s_logbook_udp_enabled;
    xSemaphoreGive(s_settings_mutex);
    return en;
}

esp_err_t app_settings_set_logbook_udp(bool enabled)
{
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_logbook_udp_enabled = enabled;
    s_logbook_udp_dirty = true;
    err = arm_persist_timer_locked();
    if (err != ESP_OK) {
        s_logbook_udp_dirty = false;
        err = write_u8_ext_flag_if_changed_locked(
            TUNER_EXT_SETTINGS_NVS_KEY_LOGUDP,
            s_logbook_udp_enabled,
            &s_logbook_udp_persisted,
            &s_logbook_udp_persisted_valid,
            "set_logbook_udp");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}

void app_settings_get_dsp_settings(tuner_dsp_settings_t *out)
{
    if (out == NULL) {
        return;
    }
    if (!s_initialized || s_settings_mutex == NULL) {
        tuner_dsp_settings_default(out);
        return;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    *out = s_dsp_settings;
    xSemaphoreGive(s_settings_mutex);
}

esp_err_t app_settings_set_dsp_settings(const tuner_dsp_settings_t *settings)
{
    if (settings == NULL || !tuner_dsp_settings_valid(settings)) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = app_settings_check_busy(APP_SETTINGS_BUSY_OWNER_NONE);
    if (err != ESP_OK) {
        return err;
    }
    err = tuner_controller_set_dsp_settings(settings);
    if (err != ESP_OK) {
        return err;
    }
    if (!app_settings_ready()) {
        return ESP_OK;
    }
    xSemaphoreTake(s_settings_mutex, portMAX_DELAY);
    s_dsp_settings = *settings;
    s_dsp_dirty = true;
    s_dsp_reason = "set_dsp";
    err = arm_persist_timer_locked();
    if (err != ESP_OK) {
        s_dsp_dirty = false;
        err = write_tuner_dsp_if_changed_locked("set_dsp");
    }
    xSemaphoreGive(s_settings_mutex);
    return err;
}
