#include "tuner_controller.h"
#include "tuner_rules.h"
#include "tuner_spectrum.h"

#include "audio.h"
#include "audio_profile.h"
#include "quality_history.h"
#include "rds2_decoder.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include <inttypes.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define FM_MIN_FREQ_KHZ          TUNER_RULE_FM_MIN_KHZ
#define FM_MAX_FREQ_KHZ          TUNER_RULE_FM_MAX_KHZ
#define FM_STEP_KHZ               100U
#define FM_DEFAULT_FREQ_KHZ     87500U
#define LW_MIN_FREQ_KHZ          TUNER_RULE_LW_MIN_KHZ
#define LW_MAX_FREQ_KHZ          TUNER_RULE_LW_MAX_KHZ
#define LW_STEP_KHZ                 9U
#define LW_DEFAULT_FREQ_KHZ       153U
#define MW_MIN_FREQ_KHZ          TUNER_RULE_MW_MIN_KHZ
#define MW_MAX_FREQ_KHZ          TUNER_RULE_MW_MAX_KHZ
#define MW_STEP_KHZ                 9U
#define MW_DEFAULT_FREQ_KHZ       999U
#define SW_MIN_FREQ_KHZ          TUNER_RULE_SW_MIN_KHZ
#define SW_MAX_FREQ_KHZ          TUNER_RULE_SW_MAX_KHZ
#define SW_STEP_KHZ                 5U
#define SW_DEFAULT_FREQ_KHZ      6000U
#define AM_DEFAULT_BANDWIDTH_KHZ    4U

#define SEEK_WAIT_SLICE_MS         10U
#define SEEK_WAIT_TIMEOUT_MS      500U
#define SEEK_SETTLE_DELAY_MS       80U
#define EVENT_POLL_INTERVAL_MS    100U
#define SEEK_QUALITY_SAMPLE_COUNT   2U
#define SEEK_QUALITY_SAMPLE_GAP_MS 10U
#define VOLUME_PERCENT_MAX        100U

#define EXT_AM_MIN_HZ             TUNER_RULE_AM_MIN_HZ
#define EXT_AM_MAX_HZ             TUNER_RULE_AM_MAX_HZ
#define EXT_FM_MIN_HZ             TUNER_RULE_FM_MIN_HZ
#define EXT_FM_MAX_HZ             TUNER_RULE_FM_MAX_HZ
#define EXT_AIR_MIN_HZ            TUNER_RULE_AIR_MIN_HZ
#define EXT_AIR_MAX_HZ            TUNER_RULE_AIR_MAX_HZ
#define EXT_AIR_CIVIL_MIN_HZ      108100000U
#define EXT_AIR_CIVIL_MAX_HZ      137000000U
#define EXT_AIR_CHANNEL_STEP_HZ   25000U
#define EXT_AIR_CIVIL_STEP_HZ     12500U
#define EXT_OIRT_DEFAULT_HZ       67500000U
#define EXT_AIR_DEFAULT_HZ        118000000U
#define EXT_DEFAULT_HZ            1000000U
#define EXT_FM_DEFAULT_HZ         (FM_DEFAULT_FREQ_KHZ * 1000U)
#define EXT_DECODER_RTTY_SHIFT_DEFAULT_HZ 170
#define EXT_DECODER_RTTY_SHIFT_WIDE_HZ    450
#define EXT_DECODER_LINE_SLOTS    4U
#define EXT_DECODER_TEXT_MAX      (CW_DECODER_TEXT_RING_SIZE)

static const char *TAG = "tuner_ctl";

typedef struct {
    tef_band_t band;
    uint32_t min_freq_khz;
    uint32_t max_freq_khz;
    uint32_t step_khz;
    uint32_t default_freq_khz;
} band_profile_t;

static const band_profile_t s_band_profiles[] = {
    {TEF_BAND_FM, FM_MIN_FREQ_KHZ, FM_MAX_FREQ_KHZ, FM_STEP_KHZ, FM_DEFAULT_FREQ_KHZ},
    {TEF_BAND_LW, LW_MIN_FREQ_KHZ, LW_MAX_FREQ_KHZ, LW_STEP_KHZ, LW_DEFAULT_FREQ_KHZ},
    {TEF_BAND_MW, MW_MIN_FREQ_KHZ, MW_MAX_FREQ_KHZ, MW_STEP_KHZ, MW_DEFAULT_FREQ_KHZ},
    {TEF_BAND_SW, SW_MIN_FREQ_KHZ, SW_MAX_FREQ_KHZ, SW_STEP_KHZ, SW_DEFAULT_FREQ_KHZ},
};

// Rated broadcast sub-ranges keep C1/C2 and local seek fast instead of
// sweeping unlocked VHF/UHF/VLF/10m extension bands.
static const band_profile_t s_seek_profiles[] = {
    {TEF_BAND_FM, TUNER_RULE_FM_RATED_MIN_KHZ, TUNER_RULE_FM_RATED_MAX_KHZ, FM_STEP_KHZ, FM_DEFAULT_FREQ_KHZ},
    {TEF_BAND_LW, TUNER_RULE_LW_RATED_MIN_KHZ, TUNER_RULE_LW_MAX_KHZ, LW_STEP_KHZ, LW_DEFAULT_FREQ_KHZ},
    {TEF_BAND_MW, TUNER_RULE_MW_MIN_KHZ, TUNER_RULE_MW_MAX_KHZ, MW_STEP_KHZ, MW_DEFAULT_FREQ_KHZ},
    {TEF_BAND_SW, TUNER_RULE_SW_MIN_KHZ, TUNER_RULE_SW_RATED_MAX_KHZ, SW_STEP_KHZ, SW_DEFAULT_FREQ_KHZ},
};

static const band_profile_t *seek_profile_for(tef_band_t band)
{
    for (size_t i = 0; i < sizeof(s_seek_profiles) / sizeof(s_seek_profiles[0]); i++) {
        if (s_seek_profiles[i].band == band) {
            return &s_seek_profiles[i];
        }
    }
    return NULL;
}

static SemaphoreHandle_t s_state_mutex;
static TaskHandle_t s_seek_task;
static TaskHandle_t s_event_task;
static volatile bool s_started;
static volatile bool s_seeking;
static volatile bool s_seek_abort;
static volatile uint16_t s_last_deviation_khz10;
static tef_band_t s_active_band = TEF_BAND_FM;
static bool s_seek_up;
static bool s_seek_am_mode;
static bool s_user_muted;
static bool s_squelch_muted;
static bool s_scan_muted;
static bool s_effective_muted;
static bool s_effective_mute_known;
static bool s_auto_squelch_enabled;
static int16_t s_manual_squelch_threshold_db = -1;
#define SQUELCH_DEBOUNCE_MS 250U
static bool s_auto_squelch_muted;
static bool s_auto_squelch_pending;
static uint32_t s_auto_squelch_deadline_ms;
static bool s_manual_squelch_muted;
static bool s_manual_squelch_pending;
static uint32_t s_manual_squelch_deadline_ms;
static bool s_stereo_squelch_enabled;
static bool s_stereo_squelch_force_mono;
static bool s_stereo_squelch_pending;
static uint32_t s_stereo_squelch_deadline_ms;
static quality_history_t s_quality_history;
static bool s_quality_history_band_valid;
static tef_band_t s_quality_history_band;
static tuner_rds_decoder_t s_rds_decoder;
static bool s_rds_context_valid;
static tef_band_t s_rds_context_band;
static uint32_t s_rds_context_freq_khz;
static tuner_ext_settings_t s_ext_settings = {
    .demod = TEF_DEMOD_WFM,
    .am_filter = 0,
    .fm_custom_bw_khz = 0,
    .step_hz = 0,
    .no_mute_tuning = false,
    .ssb_agc_fast = false,
    .sam_side = 0,
    .polar_mode = 0,
};
static uint32_t s_ext_freq_hz = EXT_FM_DEFAULT_HZ;
static uint32_t s_band_freq_hz[6] = {
    EXT_FM_DEFAULT_HZ,
    LW_DEFAULT_FREQ_KHZ * 1000U,
    MW_DEFAULT_FREQ_KHZ * 1000U,
    SW_DEFAULT_FREQ_KHZ * 1000U,
    EXT_OIRT_DEFAULT_HZ,
    EXT_AIR_DEFAULT_HZ,
};
static bool s_polar_active;
static bool s_polar_locked;
static bool s_fmsi_enabled;
static bool s_cw_narrow;
static bool s_am_nr_enabled;
static uint16_t s_am_nb_start;
static uint16_t s_am_cochannel_start;
static uint8_t s_am_cochannel_level = 3U;
static tuner_rds_mode_t s_rds_mode = TUNER_RDS_MODE_STANDARD;
static bool s_pi_squelch_enabled;
static char s_pi_squelch_target[5];
static tuner_eon_ta_tracker_t s_eon_ta;
static tuner_dsp_settings_t s_dsp_settings;
static rds2_rft_ctx_t s_rds2_rft;
static rds2_decoder_t s_rds2_decoder;
static TaskHandle_t s_rds2_task;
static volatile bool s_rds2_started;
static uint8_t s_rds2_hw_stream = 1U;
static uint32_t s_rds2_freq_hz;
static uint32_t s_rds2_switched_ms;
static uint32_t s_rds2_retry_ms;
static uint16_t s_rds2_last_step;

// Session-only filter memory: band (LW/MW/SW/AIR) x mode class
// (AM/SSB/TEXT/NFM), plus custom FM bandwidth per FM/OIRT band.
#define BW_MEM_BANDS     4U
#define BW_MEM_KINDS     4U
#define BW_MEM_FM_SLOTS  2U
static uint8_t s_bw_mem[BW_MEM_BANDS][BW_MEM_KINDS];
static uint8_t s_fm_bw_mem[BW_MEM_FM_SLOTS];

// Session-only raw output state (IQ/DISC, never persisted to NVS).
static volatile bool s_iq_active;
static tef_iq_mode_t s_iq_mode = TEF_IQ_OFF;
static int32_t s_iq_offset_hz;
static uint8_t s_iq_am_filter;
static bool s_iq_draft;
static uint8_t s_iq_bw_khz = 12;
static tef_iq_mode_t s_iq_pref_mode = TEF_IQ_LOWIF12;
static int32_t s_iq_pref_offset_hz = TEF6686_IQ_LOWIF12_OFFSET_HZ;
static uint8_t s_iq_pref_bw_khz = 12;
static volatile bool s_disc_active;
static tuner_disc_profile_t s_disc_profile = TUNER_DISC_PROFILE_OFF;

typedef struct {
    bool valid;
    tef_band_t band;
    uint32_t freq_hz;
    tuner_ext_settings_t ext_settings;
    tuner_xdr_settings_t xdr_settings;
} raw_saved_state_t;
static raw_saved_state_t s_raw_saved;

static bool raw_mode_active(void);
static esp_err_t raw_exit_and_restore(void);

// 长波授时会话状态（仅运行期，不写 NVS；重启默认关闭）。
static volatile bool s_time_active;
static lf_time_station_t s_time_station = LF_TIME_STATION_OFF;
static lf_time_decoder_t s_time_decoder;
static TaskHandle_t s_time_task;
static volatile bool s_time_task_running;
static raw_saved_state_t s_time_saved;

static bool time_signal_active(void);
static esp_err_t time_signal_exit_and_restore(void);
static void time_capture_task(void *arg);

static cw_decoder_t *s_decoder_ctx;
static volatile bool s_decoder_task_active;
static uint16_t s_decoder_tone_cell;
static cw_decoder_mode_t s_decoder_requested_mode = CW_DECODER_MODE_OFF;
static uint8_t s_decoder_rtty_mode;
static bool s_decoder_reverse;
static uint32_t s_decoder_pitch_hz = 700;
static char s_decoder_line_ring[EXT_DECODER_LINE_SLOTS][CW_DECODER_LINE_MAX];
static uint32_t s_decoder_line_seq;
static char s_decoder_text_snapshot[EXT_DECODER_TEXT_MAX + 1U];
static size_t s_decoder_text_len;

static tuner_xdr_settings_t s_xdr_settings = {
    .agc_index = 0,
    .audio_mode = TUNER_XDR_AUDIO_MODE_STEREO_AUTO,
    .ims_enabled = false,
    .eq_enabled = false,
    .deemphasis_us = 50,
    .softmute_fm = false,
    .softmute_am = false,
    .fm_bandwidth_khz = 0,
    .am_bandwidth_khz = AM_DEFAULT_BANDWIDTH_KHZ,
    .antenna_index = 0,
};

#define XDR_AGC_INDEX_MAX 3U
#define XDR_FM_AGC_MIN    84U
#define XDR_FM_AGC_MAX    92U
#define XDR_AM_AGC_MIN    94U
#define XDR_AM_AGC_MAX    102U

static const char *tuner_decoder_mode_atom(cw_decoder_mode_t mode);
static bool band_is_am(tef_band_t band);
static bool band_is_fm(tef_band_t band);
static esp_err_t read_live_status(tef_status_t *status);
static esp_err_t read_quality_for_band(tef_band_t band, tef_quality_t *quality);
static esp_err_t read_and_record_quality_for_band(tef_band_t band, tef_quality_t *quality);
static esp_err_t read_snapshot_quality_for_band(tef_band_t band, tef_quality_t *quality);
static uint8_t map_xdr_agc_index(uint8_t index, uint8_t min_value, uint8_t max_value);
static void reset_rds_decoder_locked(void);
static void reset_rds_decoder(void);
static void process_rds_sample_for_band(tef_band_t band, uint32_t freq_khz);
static void rds2_task(void *arg);

static bool squelch_enabled_state(bool auto_squelch_enabled, int16_t manual_squelch_threshold_db)
{
    return auto_squelch_enabled || manual_squelch_threshold_db >= 0;
}

static uint8_t map_xdr_agc_index(uint8_t index, uint8_t min_value, uint8_t max_value)
{
    uint32_t span = (uint32_t)max_value - (uint32_t)min_value;
    uint32_t scaled = (uint32_t)max_value * XDR_AGC_INDEX_MAX;
    scaled -= (uint32_t)index * span;

    return (uint8_t)((scaled + (XDR_AGC_INDEX_MAX / 2U)) / XDR_AGC_INDEX_MAX);
}

static esp_err_t apply_effective_mute_locked(void)
{
    if (raw_mode_active()) {
        // Raw IQ/DISC requires TEF audio unmuted at 0 dB; ignore mute requests.
        return ESP_OK;
    }
    if (time_signal_active()) {
        // 授时采集期间保持静音，退出时统一恢复静音状态。
        return ESP_OK;
    }
    const bool muted = s_user_muted || s_squelch_muted || s_scan_muted;

    if (s_effective_mute_known && muted == s_effective_muted) {
        return ESP_OK;
    }

    esp_err_t err = tef6686_set_mute(muted);
    if (err == ESP_OK) {
        s_effective_muted = muted;
        s_effective_mute_known = true;
    }

    return err;
}

static bool pi_squelch_matches_locked(void)
{
    if (!s_rds_decoder.state.has_pi || s_rds_decoder.state.pi[0] == '\0') {
        return false;
    }
    if (s_pi_squelch_target[0] == '\0') {
        return true;
    }
    return strcasecmp(s_rds_decoder.state.pi, s_pi_squelch_target) == 0;
}

static esp_err_t apply_output_mode_hw_locked(void)
{
    esp_err_t err;
    if (s_xdr_settings.audio_mode == TUNER_XDR_AUDIO_MODE_MPX) {
        err = tef6686_set_mono(true);
        if (err == ESP_OK) {
            err = tef6686_set_specials(1);
        }
        return err;
    }
    err = tef6686_set_specials(0);
    if (err != ESP_OK) {
        return err;
    }
    bool mono = (s_xdr_settings.audio_mode == TUNER_XDR_AUDIO_MODE_FORCED_MONO) ||
                s_stereo_squelch_force_mono;
    return tef6686_set_mono(mono);
}

static uint32_t tuner_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

// Fix #6: squelch during seek is unconditional, not gated by squelch_enabled()
static void update_squelch_state(tef_band_t band, bool tuned, const tef_quality_t *quality)
{
    bool stereo_squelch;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    stereo_squelch = s_stereo_squelch_enabled && band_is_fm(band);
    xSemaphoreGive(s_state_mutex);

    bool pilot = false;
    if (stereo_squelch && tuned) {
        (void)tef6686_get_stereo_pilot(&pilot);
    }

    bool squelched = false;
    bool auto_squelch_enabled;
    bool pi_squelch_enabled;
    bool seeking;
    int16_t manual_squelch_threshold_db;
    uint32_t now_ms = tuner_now_ms();

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    if (raw_mode_active()) {
        s_squelch_muted = false;
        s_auto_squelch_pending = false;
        s_manual_squelch_pending = false;
        s_stereo_squelch_pending = false;
        xSemaphoreGive(s_state_mutex);
        return;
    }
    auto_squelch_enabled = s_auto_squelch_enabled;
    pi_squelch_enabled = s_pi_squelch_enabled;
    manual_squelch_threshold_db = s_manual_squelch_threshold_db;
    seeking = s_seeking;

    if (seeking) {
        squelched = true;
    } else {
        bool is_fm = band_is_fm(band);
        // H 自动静噪：上游 FM USN/WAM/Offset 三因子判据，FM 1 s / AM 50 ms 延迟关门。
        if (auto_squelch_enabled) {
            bool open = false;
            if (tuned && quality != NULL) {
                open = tuner_rule_autosquelch_open(is_fm, quality->usn,
                                                   quality->wam, quality->offset);
            }
            if (open) {
                s_auto_squelch_muted = false;
                s_auto_squelch_pending = false;
            } else if (!s_auto_squelch_muted) {
                if (!s_auto_squelch_pending) {
                    s_auto_squelch_pending = true;
                    s_auto_squelch_deadline_ms = now_ms + (is_fm ? 1000U : 50U);
                } else if (tuner_rule_deadline_reached(now_ms, s_auto_squelch_deadline_ms)) {
                    s_auto_squelch_muted = true;
                    s_auto_squelch_pending = false;
                }
            }
            squelched = s_auto_squelch_muted;
        } else {
            s_auto_squelch_muted = false;
            s_auto_squelch_pending = false;
        }

        // Q>0 信号静噪：保持原有回差，关门延迟 250 ms 去抖。
        if (manual_squelch_threshold_db >= 0) {
            bool want_close;
            if (!tuned) {
                want_close = true;
            } else if (quality == NULL) {
                want_close = s_manual_squelch_muted;
            } else {
                int16_t close_threshold = (int16_t)(manual_squelch_threshold_db * 10);
                int16_t open_threshold = (int16_t)(close_threshold + (is_fm ? 30 : 20));
                want_close = s_manual_squelch_muted
                    ? (quality->level < open_threshold)
                    : (quality->level < close_threshold);
            }
            if (!want_close) {
                s_manual_squelch_muted = false;
                s_manual_squelch_pending = false;
            } else if (!s_manual_squelch_muted) {
                if (!s_manual_squelch_pending) {
                    s_manual_squelch_pending = true;
                    s_manual_squelch_deadline_ms = now_ms + SQUELCH_DEBOUNCE_MS;
                } else if (tuner_rule_deadline_reached(now_ms, s_manual_squelch_deadline_ms)) {
                    s_manual_squelch_muted = true;
                    s_manual_squelch_pending = false;
                }
            }
            if (s_manual_squelch_muted) {
                squelched = true;
            }
        } else {
            s_manual_squelch_muted = false;
            s_manual_squelch_pending = false;
        }

        if (!squelched && pi_squelch_enabled && is_fm) {
            if (!pi_squelch_matches_locked()) {
                squelched = true;
            }
        }

        // Q<0 立体声静噪：无导频时延迟 250 ms 强制单声道，导频恢复立即还原，不触发整机静音。
        bool old_force = s_stereo_squelch_force_mono;
        if (s_stereo_squelch_enabled && is_fm) {
            if (tuned && pilot) {
                s_stereo_squelch_force_mono = false;
                s_stereo_squelch_pending = false;
            } else if (!s_stereo_squelch_force_mono) {
                if (!s_stereo_squelch_pending) {
                    s_stereo_squelch_pending = true;
                    s_stereo_squelch_deadline_ms = now_ms + SQUELCH_DEBOUNCE_MS;
                } else if (tuner_rule_deadline_reached(now_ms, s_stereo_squelch_deadline_ms)) {
                    s_stereo_squelch_force_mono = true;
                    s_stereo_squelch_pending = false;
                }
            }
        } else {
            s_stereo_squelch_force_mono = false;
            s_stereo_squelch_pending = false;
        }
        if (s_stereo_squelch_force_mono != old_force) {
            esp_err_t merr = apply_output_mode_hw_locked();
            if (merr != ESP_OK) {
                ESP_LOGW(TAG, "Stereo squelch mono apply failed: %s", esp_err_to_name(merr));
            }
        }
    }

    s_squelch_muted = squelched;
    (void)apply_effective_mute_locked();
    xSemaphoreGive(s_state_mutex);
}

static esp_err_t refresh_squelch_state_now(void)
{
    tef_quality_t quality = {0};
    esp_err_t err;

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    bool enabled = squelch_enabled_state(s_auto_squelch_enabled, s_manual_squelch_threshold_db) ||
                   (s_pi_squelch_enabled && band_is_fm(s_active_band)) ||
                   s_stereo_squelch_enabled;
    xSemaphoreGive(s_state_mutex);

    if (!enabled) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_squelch_muted = false;
        s_auto_squelch_muted = false;
        s_auto_squelch_pending = false;
        s_manual_squelch_muted = false;
        s_manual_squelch_pending = false;
        s_stereo_squelch_pending = false;
        bool old_force = s_stereo_squelch_force_mono;
        s_stereo_squelch_force_mono = false;
        if (old_force) {
            (void)apply_output_mode_hw_locked();
        }
        err = apply_effective_mute_locked();
        xSemaphoreGive(s_state_mutex);
        return err;
    }

    err = read_snapshot_quality_for_band(s_active_band, &quality);
    if (err != ESP_OK) {
        return err;
    }

    update_squelch_state(s_active_band, (quality.status & 0x0001) != 0, &quality);
    return ESP_OK;
}

static const band_profile_t *band_profile_for(tef_band_t band)
{
    for (size_t i = 0; i < sizeof(s_band_profiles) / sizeof(s_band_profiles[0]); i++) {
        if (s_band_profiles[i].band == band) {
            return &s_band_profiles[i];
        }
    }

    return NULL;
}

static bool band_is_am(tef_band_t band)
{
    return band == TEF_BAND_LW || band == TEF_BAND_MW || band == TEF_BAND_SW;
}

static bool band_is_fm(tef_band_t band)
{
    if (band == TEF_BAND_FM || band == TEF_BAND_OIRT) {
        return true;
    }
    return band == TEF_BAND_AIR && s_ext_settings.demod == TEF_DEMOD_WFM;
}

static bool freq_in_band(uint32_t freq_khz, const band_profile_t *profile)
{
    return profile != NULL
        && freq_khz >= profile->min_freq_khz
        && freq_khz <= profile->max_freq_khz;
}

static tef_band_t infer_am_band_from_freq(uint32_t freq_khz)
{
    if (freq_khz < MW_MIN_FREQ_KHZ) {
        return TEF_BAND_LW;
    }

    if (freq_khz <= MW_MAX_FREQ_KHZ) {
        return TEF_BAND_MW;
    }

    return TEF_BAND_SW;
}

static void active_band_sync(tef_band_t band)
{
    s_active_band = band;
}

static void sync_rds_context(tef_band_t band, uint32_t freq_khz)
{
    if (!s_state_mutex) {
        return;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    if (!s_rds_context_valid || s_rds_context_band != band || s_rds_context_freq_khz != freq_khz) {
        reset_rds_decoder_locked();
        tuner_rds_decoder_set_tuned_freq(&s_rds_decoder, freq_khz);
        s_rds_context_band = band;
        s_rds_context_freq_khz = freq_khz;
        s_rds_context_valid = true;
    }
    xSemaphoreGive(s_state_mutex);
}

static esp_err_t read_live_status(tef_status_t *status)
{
    esp_err_t err = tef6686_get_status(status);
    if (err == ESP_OK) {
        active_band_sync(status->band);
        sync_rds_context(status->band, status->frequency);
    }

    return err;
}

static esp_err_t read_quality_for_band(tef_band_t band, tef_quality_t *quality)
{
    if (band_is_fm(band)) {
        return tef6686_get_quality(quality);
    }

    return tef6686_get_quality_am(quality);
}

static void reset_quality_history_locked(void)
{
    quality_history_reset(&s_quality_history);
    s_quality_history_band_valid = false;
}

static void reset_quality_history(void)
{
    if (!s_state_mutex) {
        reset_quality_history_locked();
        return;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    reset_quality_history_locked();
    xSemaphoreGive(s_state_mutex);
}

static void reset_rds_decoder_locked(void)
{
    tuner_rds_decoder_reset(&s_rds_decoder);
}

static void reset_rds_decoder(void)
{
    if (!s_state_mutex) {
        reset_rds_decoder_locked();
        return;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    reset_rds_decoder_locked();
    xSemaphoreGive(s_state_mutex);
}

static void process_rds_sample_for_band(tef_band_t band, uint32_t freq_khz)
{
    if (!band_is_fm(band)) {
        reset_rds_decoder();
        return;
    }

    sync_rds_context(band, freq_khz);

    tuner_rds_mode_t mode = TUNER_RDS_MODE_STANDARD;
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        mode = s_rds_mode;
        xSemaphoreGive(s_state_mutex);
    } else {
        mode = s_rds_mode;
    }

    if (mode == TUNER_RDS_MODE_RAW_DX) {
        // Drain up to 10 raw 32-bit demodulator words (~27 ms each, ~1 s TEF FIFO).
        for (int i = 0; i < 10; i++) {
            uint16_t status = 0;
            uint32_t bits = 0;
            if (tef6686_get_rds_raw_bits(&status, &bits) != ESP_OK || (status & 0x8000U) == 0U) {
                break;
            }
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            tuner_rds_decoder_process_raw_bits(&s_rds_decoder, status, bits);
            xSemaphoreGive(s_state_mutex);
        }
        return;
    }

    tef_rds_raw_t raw = {0};
    if (tef6686_get_rds_data(&raw) != ESP_OK) {
        return;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    tuner_rds_decoder_process(&s_rds_decoder, &raw);
    xSemaphoreGive(s_state_mutex);
}

const char *tuner_demod_name(tef_demod_t demod)
{
    switch (demod) {
    case TEF_DEMOD_WFM: return "wfm";
    case TEF_DEMOD_AM: return "am";
    case TEF_DEMOD_USB: return "usb";
    case TEF_DEMOD_LSB: return "lsb";
    case TEF_DEMOD_CW: return "cw";
    case TEF_DEMOD_RTTY: return "rtty";
    case TEF_DEMOD_PSK: return "psk";
    case TEF_DEMOD_SAM: return "sam";
    case TEF_DEMOD_NFM: return "nfm";
    default: return "unknown";
    }
}

bool tuner_demod_from_name(const char *name, tef_demod_t *out)
{
    if (!name || !out) {
        return false;
    }
    static const struct {
        const char *name;
        tef_demod_t demod;
    } k_map[] = {
        {"wfm", TEF_DEMOD_WFM},
        {"am", TEF_DEMOD_AM},
        {"usb", TEF_DEMOD_USB},
        {"lsb", TEF_DEMOD_LSB},
        {"cw", TEF_DEMOD_CW},
        {"rtty", TEF_DEMOD_RTTY},
        {"psk", TEF_DEMOD_PSK},
        {"sam", TEF_DEMOD_SAM},
        {"nfm", TEF_DEMOD_NFM},
    };
    for (size_t i = 0; i < sizeof(k_map) / sizeof(k_map[0]); i++) {
        if (strcasecmp(name, k_map[i].name) == 0) {
            *out = k_map[i].demod;
            return true;
        }
    }
    return false;
}

const char *tuner_raw_mode_name(tuner_raw_mode_t mode)
{
    switch (mode) {
    case TUNER_RAW_MODE_IQ: return "iq";
    case TUNER_RAW_MODE_DISC: return "disc";
    default: return "off";
    }
}

const char *tuner_disc_profile_name(tuner_disc_profile_t profile)
{
    switch (profile) {
    case TUNER_DISC_PROFILE_AUTO: return "auto";
    case TUNER_DISC_PROFILE_NFM12: return "nfm12";
    case TUNER_DISC_PROFILE_NFM17: return "nfm17";
    case TUNER_DISC_PROFILE_FM28: return "fm28";
    case TUNER_DISC_PROFILE_FM32: return "fm32";
    case TUNER_DISC_PROFILE_FM36: return "fm36";
    case TUNER_DISC_PROFILE_FM42: return "fm42";
    case TUNER_DISC_PROFILE_FM48: return "fm48";
    default: return "off";
    }
}

bool tuner_disc_profile_from_name(const char *name, tuner_disc_profile_t *out)
{
    if (!name || !out) {
        return false;
    }
    static const struct {
        const char *name;
        tuner_disc_profile_t profile;
    } k_map[] = {
        {"off", TUNER_DISC_PROFILE_OFF},
        {"auto", TUNER_DISC_PROFILE_AUTO},
        {"nfm12", TUNER_DISC_PROFILE_NFM12},
        {"nfm17", TUNER_DISC_PROFILE_NFM17},
        {"fm28", TUNER_DISC_PROFILE_FM28},
        {"fm32", TUNER_DISC_PROFILE_FM32},
        {"fm36", TUNER_DISC_PROFILE_FM36},
        {"fm42", TUNER_DISC_PROFILE_FM42},
        {"fm48", TUNER_DISC_PROFILE_FM48},
    };
    for (size_t i = 0; i < sizeof(k_map) / sizeof(k_map[0]); i++) {
        if (strcasecmp(name, k_map[i].name) == 0) {
            *out = k_map[i].profile;
            return true;
        }
    }
    return false;
}

static const char *tuner_decoder_mode_atom(cw_decoder_mode_t mode)
{
    switch (mode) {
    case CW_DECODER_MODE_CW: return "cw";
    case CW_DECODER_MODE_RTTY: return "rtty";
    case CW_DECODER_MODE_PSK31: return "psk";
    default: return "off";
    }
}

const char *tuner_decoder_mode_name(cw_decoder_mode_t mode)
{
    return tuner_decoder_mode_atom(mode);
}

static bool decoder_mode_matches_demod(cw_decoder_mode_t mode, tef_demod_t demod)
{
    switch (mode) {
    case CW_DECODER_MODE_CW:
        return demod == TEF_DEMOD_CW;
    case CW_DECODER_MODE_RTTY:
        return demod == TEF_DEMOD_RTTY;
    case CW_DECODER_MODE_PSK31:
        return demod == TEF_DEMOD_PSK;
    default:
        return false;
    }
}

static void decoder_text_append_locked(char c)
{
    if (c == '\0') {
        return;
    }
    if (s_decoder_text_len >= EXT_DECODER_TEXT_MAX) {
        memmove(s_decoder_text_snapshot,
                s_decoder_text_snapshot + 1,
                EXT_DECODER_TEXT_MAX - 1U);
        s_decoder_text_len = EXT_DECODER_TEXT_MAX - 1U;
    }
    s_decoder_text_snapshot[s_decoder_text_len++] = c;
    s_decoder_text_snapshot[s_decoder_text_len] = '\0';
}

static void decoder_on_char(void *user_ctx, char c)
{
    (void)user_ctx;
    if (!s_state_mutex) {
        return;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    decoder_text_append_locked(c);
    xSemaphoreGive(s_state_mutex);
}

static void decoder_on_line(void *user_ctx, const char *line)
{
    (void)user_ctx;
    if (!line || !s_state_mutex) {
        return;
    }
    size_t len = strnlen(line, CW_DECODER_LINE_MAX - 1U);
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    uint32_t slot = s_decoder_line_seq % EXT_DECODER_LINE_SLOTS;
    memcpy(s_decoder_line_ring[slot], line, len);
    s_decoder_line_ring[slot][len] = '\0';
    s_decoder_line_seq++;
    decoder_text_append_locked('\n');
    xSemaphoreGive(s_state_mutex);
}

static bool decoder_sample_reader(void *user_ctx, uint64_t *t_us,
                                  int16_t *i_val, int16_t *q_val)
{
    (void)user_ctx;
    uint16_t re = 0;
    uint16_t im = 0;
    if (tef6686_read_memory_now(s_decoder_tone_cell, &re) != ESP_OK) {
        return false;
    }
    if (tef6686_read_memory_now((uint16_t)(s_decoder_tone_cell + 1U), &im) != ESP_OK) {
        return false;
    }
    *t_us = (uint64_t)esp_timer_get_time();
    *i_val = (int16_t)re;
    *q_val = (int16_t)im;
    return true;
}

static void decoder_stop_and_reset(void)
{
    if (s_decoder_ctx) {
        cw_decoder_stop_task(s_decoder_ctx);
        cw_decoder_reset(s_decoder_ctx);
    }
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_decoder_task_active = false;
        memset(s_decoder_line_ring, 0, sizeof(s_decoder_line_ring));
        s_decoder_text_snapshot[0] = '\0';
        s_decoder_text_len = 0;
        xSemaphoreGive(s_state_mutex);
    } else {
        s_decoder_task_active = false;
        memset(s_decoder_line_ring, 0, sizeof(s_decoder_line_ring));
        s_decoder_text_snapshot[0] = '\0';
        s_decoder_text_len = 0;
    }
}

static esp_err_t decoder_start_if_matching(void)
{
    if (!s_decoder_ctx) {
        return ESP_ERR_INVALID_STATE;
    }

    cw_decoder_mode_t requested;
    uint8_t rtty_mode;
    bool reverse;
    uint32_t pitch_hz;
    tef_demod_t demod;

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    requested = s_decoder_requested_mode;
    rtty_mode = s_decoder_rtty_mode;
    reverse = s_decoder_reverse;
    pitch_hz = s_decoder_pitch_hz;
    demod = s_ext_settings.demod;
    xSemaphoreGive(s_state_mutex);

    if (requested == CW_DECODER_MODE_OFF ||
        !decoder_mode_matches_demod(requested, demod)) {
        return ESP_OK;
    }

    uint16_t cell = 0;
    esp_err_t err = tef6686_get_tone_cell(&cell);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "decoder tone cell unavailable: %s", esp_err_to_name(err));
        return err;
    }
    s_decoder_tone_cell = cell;

    cw_decoder_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.mode = requested;
    cfg.rtty_mode = rtty_mode;
    cfg.rtty_reverse = reverse;
    cfg.mirrored = tef6686_is_tone_mirrored();
    cfg.on_char = decoder_on_char;
    cfg.on_line = decoder_on_line;
    cfg.user_ctx = NULL;

    // The tone filter step must be reprogrammed on every decoder start and
    // periodically afterwards: patch reloads and crystal switches clear it.
    int32_t tone_hz = (requested == CW_DECODER_MODE_CW) ? (int32_t)pitch_hz : 1000;
    err = tef6686_set_tone_step(tone_hz);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "decoder tone step %" PRId32 " Hz failed: %s",
                 tone_hz, esp_err_to_name(err));
        return err;
    }

    if (cw_decoder_set_config(s_decoder_ctx, &cfg) != CW_DECODER_OK) {
        return ESP_FAIL;
    }
    if (cw_decoder_start_task(s_decoder_ctx, decoder_sample_reader, NULL) != CW_DECODER_OK) {
        ESP_LOGW(TAG, "decoder task start failed (mode=%s)", tuner_decoder_mode_atom(requested));
        return ESP_FAIL;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_decoder_task_active = true;
    xSemaphoreGive(s_state_mutex);
    return ESP_OK;
}

static void decoder_sync_after_tune(void)
{
    cw_decoder_mode_t requested;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    requested = s_decoder_requested_mode;
    xSemaphoreGive(s_state_mutex);

    if (requested == CW_DECODER_MODE_OFF && !s_decoder_task_active) {
        return;
    }
    decoder_stop_and_reset();
    if (requested != CW_DECODER_MODE_OFF) {
        esp_err_t err = decoder_start_if_matching();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "decoder restart after tune failed: %s", esp_err_to_name(err));
        }
    }
}

uint32_t tuner_controller_decoder_line_seq(void)
{
    uint32_t seq;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    seq = s_decoder_line_seq;
    xSemaphoreGive(s_state_mutex);
    return seq;
}

bool tuner_controller_decoder_poll_line(uint32_t *cursor, char *out, size_t out_size,
                                        cw_decoder_mode_t *mode)
{
    if (!cursor || !out || out_size == 0) {
        return false;
    }
    bool found = false;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    if (s_decoder_line_seq == 0) {
        *cursor = 0;
    } else if (*cursor > s_decoder_line_seq) {
        *cursor = s_decoder_line_seq;
    }
    while (*cursor < s_decoder_line_seq) {
        if (s_decoder_line_seq - *cursor > EXT_DECODER_LINE_SLOTS) {
            *cursor = s_decoder_line_seq - EXT_DECODER_LINE_SLOTS;
        }
        const char *line = s_decoder_line_ring[*cursor % EXT_DECODER_LINE_SLOTS];
        (*cursor)++;
        if (line[0] == '\0') {
            continue;
        }
        strncpy(out, line, out_size - 1U);
        out[out_size - 1U] = '\0';
        if (mode) {
            *mode = s_decoder_requested_mode;
        }
        found = true;
        break;
    }
    xSemaphoreGive(s_state_mutex);
    return found;
}

void tuner_controller_decoder_snapshot_text(char *out, size_t out_size)
{
    if (!out || out_size == 0) {
        return;
    }
    out[0] = '\0';
    if (!s_state_mutex) {
        return;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    strncpy(out, s_decoder_text_snapshot, out_size - 1U);
    out[out_size - 1U] = '\0';
    xSemaphoreGive(s_state_mutex);
}

bool tuner_controller_decoder_get_stats(cw_decoder_stats_t *out)
{
    if (!out) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (!s_state_mutex) {
        return false;
    }
    cw_decoder_t *ctx = NULL;
    bool active = false;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    ctx = s_decoder_ctx;
    active = s_decoder_task_active;
    xSemaphoreGive(s_state_mutex);
    if (!ctx || !active) {
        return false;
    }
    cw_decoder_get_stats(ctx, out);
    return true;
}

static bool ext_freq_in_range(uint32_t freq_hz, tef_demod_t demod)
{
    return tuner_rule_ext_freq_in_range(freq_hz, (int)demod);
}

static bool ext_demod_is_ssb_family(tef_demod_t demod)
{
    return demod == TEF_DEMOD_USB || demod == TEF_DEMOD_LSB ||
           demod == TEF_DEMOD_CW || demod == TEF_DEMOD_RTTY ||
           demod == TEF_DEMOD_PSK;
}

static void ext_get_decoder_tune_args(int32_t *pitch_hz, bool *reverse, int32_t *rtty_shift_hz)
{
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    uint32_t pitch = s_decoder_pitch_hz;
    bool rev = s_decoder_reverse;
    uint8_t rtty_mode = s_decoder_rtty_mode;
    xSemaphoreGive(s_state_mutex);

    if (pitch_hz) {
        *pitch_hz = (pitch > 0) ? (int32_t)pitch : 700;
    }
    if (reverse) {
        *reverse = rev;
    }
    if (rtty_shift_hz) {
        *rtty_shift_hz = (rtty_mode == 1)
            ? EXT_DECODER_RTTY_SHIFT_WIDE_HZ
            : EXT_DECODER_RTTY_SHIFT_DEFAULT_HZ;
    }
}

static int bw_mem_band_slot(tef_band_t band)
{
    switch (band) {
    case TEF_BAND_LW: return 0;
    case TEF_BAND_MW: return 1;
    case TEF_BAND_SW: return 2;
    case TEF_BAND_AIR: return 3;
    default: return -1;
    }
}

static int bw_mem_kind_slot(tef_demod_t demod)
{
    switch (demod) {
    case TEF_DEMOD_AM:
    case TEF_DEMOD_SAM: return 0;
    case TEF_DEMOD_USB:
    case TEF_DEMOD_LSB: return 1;
    case TEF_DEMOD_CW:
    case TEF_DEMOD_RTTY:
    case TEF_DEMOD_PSK: return 2;
    case TEF_DEMOD_NFM: return 3;
    default: return -1;
    }
}

static int fm_bw_mem_slot(tef_band_t band)
{
    if (band == TEF_BAND_FM) {
        return 0;
    }
    if (band == TEF_BAND_OIRT) {
        return 1;
    }
    return -1;
}

static void bw_mem_seed_locked(uint8_t am_choice, uint8_t fm_bw_khz)
{
    for (unsigned b = 0; b < BW_MEM_BANDS; b++) {
        for (unsigned k = 0; k < BW_MEM_KINDS; k++) {
            s_bw_mem[b][k] = am_choice;
        }
    }
    for (unsigned i = 0; i < BW_MEM_FM_SLOTS; i++) {
        s_fm_bw_mem[i] = fm_bw_khz;
    }
}

static void bw_mem_record_am_locked(tef_band_t band, tef_demod_t demod, uint8_t choice)
{
    int b = bw_mem_band_slot(band);
    int k = bw_mem_kind_slot(demod);
    if (b >= 0 && k >= 0) {
        s_bw_mem[b][k] = choice;
    }
}

static void bw_mem_record_fm_locked(tef_band_t band, tef_demod_t demod, uint16_t bw_khz)
{
    int slot = fm_bw_mem_slot(band);
    if (slot >= 0 && demod == TEF_DEMOD_WFM) {
        s_fm_bw_mem[slot] = (uint8_t)bw_khz;
    }
}

static esp_err_t apply_dsp_settings_to_hw(const tuner_dsp_settings_t *d)
{
    if (d == NULL || !tuner_dsp_settings_valid(d)) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err;
    err = tef6686_set_fm_noise_blanker(d->fm_nb);
    if (err != ESP_OK) return err;
    err = tef6686_set_high_cut_level(d->highcut_level);
    if (err != ESP_OK) return err;
    err = tef6686_set_high_cut_offset(d->highcut_offset);
    if (err != ESP_OK) return err;
    const uint8_t lc_mode = d->lowcut_on ? 1U : 0U;
    err = tef6686_set_lowcut_max_fm(lc_mode, d->lowcut_max);
    if (err != ESP_OK) return err;
    err = tef6686_set_lowcut_min_fm(lc_mode, d->lowcut_min);
    if (err != ESP_OK) return err;
    err = tef6686_set_lowcut_max_am(lc_mode, d->lowcut_max);
    if (err != ESP_OK) return err;
    err = tef6686_set_lowcut_min_am(lc_mode, d->lowcut_min);
    if (err != ESP_OK) return err;
    err = tef6686_set_stereo_level(d->stereo_level);
    if (err != ESP_OK) return err;
    err = tef6686_set_st_hi_blend_level(d->st_hiblend_level);
    if (err != ESP_OK) return err;
    err = tef6686_set_st_hi_blend_offset(d->st_hiblend_offset);
    if (err != ESP_OK) return err;
    err = tef6686_set_am_attenuation(d->am_attenuation);
    if (err != ESP_OK) return err;
    err = tef6686_set_offset(d->fm_level_offset);
    if (err != ESP_OK) return err;
    err = tef6686_set_am_offset(d->am_level_offset);
    if (err != ESP_OK) return err;
    return tef6686_extend_bandwidth(d->fm_extend_bw);
}

static void ext_reapply_filters_after_tune(void)
{
    tef_band_t band;
    tef_demod_t demod;
    uint8_t am_filter;
    uint16_t fm_custom;
    uint16_t legacy_am_bw;
    uint16_t legacy_fm_bw;
    bool cw_narrow;
    bool softmute_am;
    uint8_t agc_index;
    bool ssb_agc_fast;
    uint8_t sam_side;
    bool am_nr;
    uint16_t am_nb;
    uint16_t am_cc;
    uint8_t am_cc_level;
    tuner_rds_mode_t rds_mode;
    int am_band;
    int am_kind;
    int fm_slot;

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    band = s_active_band;
    demod = s_ext_settings.demod;
    am_filter = s_ext_settings.am_filter;
    fm_custom = s_ext_settings.fm_custom_bw_khz;
    cw_narrow = s_cw_narrow;
    softmute_am = s_xdr_settings.softmute_am;
    agc_index = s_xdr_settings.agc_index;
    ssb_agc_fast = s_ext_settings.ssb_agc_fast;
    sam_side = s_ext_settings.sam_side;
    am_nr = s_am_nr_enabled;
    am_nb = s_am_nb_start;
    am_cc = s_am_cochannel_start;
    am_cc_level = s_am_cochannel_level;
    rds_mode = s_rds_mode;
    am_band = bw_mem_band_slot(band);
    am_kind = bw_mem_kind_slot(demod);
    fm_slot = fm_bw_mem_slot(band);
    if (am_band >= 0 && am_kind >= 0) {
        am_filter = s_bw_mem[am_band][am_kind];
        s_ext_settings.am_filter = am_filter;
    }
    if (demod == TEF_DEMOD_WFM && fm_slot >= 0) {
        fm_custom = s_fm_bw_mem[fm_slot];
        s_ext_settings.fm_custom_bw_khz = fm_custom;
    }
    legacy_am_bw = s_xdr_settings.am_bandwidth_khz;
    legacy_fm_bw = s_xdr_settings.fm_bandwidth_khz;
    xSemaphoreGive(s_state_mutex);

    if (am_band >= 0 && am_kind >= 0) {
        if (am_filter >= 1 && am_filter <= TEF6686_AM_FILTER_COUNT) {
            esp_err_t err = tef6686_set_am_filter(am_filter);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "reapply AM filter %u failed: %s", (unsigned)am_filter,
                         esp_err_to_name(err));
            }
        } else {
            if (legacy_am_bw == 0) {
                legacy_am_bw = AM_DEFAULT_BANDWIDTH_KHZ;
            }
            esp_err_t err = tef6686_set_bandwidth_am(legacy_am_bw);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "reapply legacy AM bandwidth %u failed: %s",
                         (unsigned)legacy_am_bw, esp_err_to_name(err));
            }
        }
    }
    if (demod == TEF_DEMOD_WFM) {
        if (fm_slot >= 0) {
            tuner_fm_bw_plan_t plan = tuner_rule_plan_fm_bw_restore(fm_custom, legacy_fm_bw);
            if (plan.action == TUNER_FM_BW_ACTION_CUSTOM) {
                esp_err_t err = tef6686_set_fm_filter_custom(plan.bw_khz);
                if (err != ESP_OK) {
                    ESP_LOGW(TAG, "reapply FM filter %u kHz failed: %s",
                             (unsigned)plan.bw_khz, esp_err_to_name(err));
                }
            } else if (plan.action == TUNER_FM_BW_ACTION_FIXED) {
                esp_err_t err = tef6686_set_bandwidth_fm(plan.bw_khz);
                if (err != ESP_OK) {
                    ESP_LOGW(TAG, "reapply legacy FM bandwidth %u failed: %s",
                             (unsigned)plan.bw_khz, esp_err_to_name(err));
                }
            } else {
                esp_err_t err = tef6686_set_bandwidth_fm_auto();
                if (err != ESP_OK) {
                    ESP_LOGW(TAG, "reapply legacy FM auto failed: %s",
                             esp_err_to_name(err));
                }
            }
        } else if (fm_custom > 0) {
            esp_err_t err = tef6686_set_fm_filter_custom(fm_custom);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "reapply FM filter %u kHz failed: %s",
                         (unsigned)fm_custom, esp_err_to_name(err));
            }
        }
    }
    if (demod == TEF_DEMOD_CW) {
        esp_err_t err = tef6686_set_cw_narrow(cw_narrow);
        if (err != ESP_OK && err != ESP_ERR_NOT_SUPPORTED) {
            ESP_LOGW(TAG, "reapply CW narrow (%d) failed: %s",
                     cw_narrow ? 1 : 0, esp_err_to_name(err));
        }
    }
    if (am_band >= 0 && demod != TEF_DEMOD_WFM && demod != TEF_DEMOD_NFM) {
        esp_err_t agc_err = tef6686_set_am_agc(map_xdr_agc_index(agc_index, XDR_AM_AGC_MIN, XDR_AM_AGC_MAX));
        if (agc_err != ESP_OK) {
            ESP_LOGW(TAG, "reapply AM AGC (%u) failed: %s", (unsigned)agc_index, esp_err_to_name(agc_err));
        }
        esp_err_t sm_err = tef6686_set_softmute_am(softmute_am);
        if (sm_err != ESP_OK) {
            ESP_LOGW(TAG, "reapply AM softmute (%d) failed: %s", softmute_am ? 1 : 0, esp_err_to_name(sm_err));
        }
        esp_err_t nb_err = tef6686_set_am_noise_blanker(am_nb);
        if (nb_err != ESP_OK) {
            ESP_LOGW(TAG, "reapply AM NB (%u) failed: %s", (unsigned)am_nb, esp_err_to_name(nb_err));
        }
        esp_err_t cc_err = tef6686_set_am_cochannel(am_cc, am_cc_level);
        if (cc_err != ESP_OK) {
            ESP_LOGW(TAG, "reapply AM co-channel (%u) failed: %s", (unsigned)am_cc, esp_err_to_name(cc_err));
        }
        esp_err_t nr_err = tef6686_set_am_nr(am_nr);
        if (nr_err != ESP_OK && nr_err != ESP_ERR_NOT_SUPPORTED) {
            ESP_LOGW(TAG, "reapply AM NR (%d) failed: %s", am_nr ? 1 : 0, esp_err_to_name(nr_err));
        }
    }
    if (demod == TEF_DEMOD_USB || demod == TEF_DEMOD_LSB ||
        demod == TEF_DEMOD_CW || demod == TEF_DEMOD_RTTY || demod == TEF_DEMOD_PSK) {
        esp_err_t fast_err = tef6686_set_ssb_agc_fast(ssb_agc_fast);
        if (fast_err != ESP_OK && fast_err != ESP_ERR_NOT_SUPPORTED) {
            ESP_LOGW(TAG, "reapply SSB AGC fast (%d) failed: %s", ssb_agc_fast ? 1 : 0, esp_err_to_name(fast_err));
        }
    }
    if (demod == TEF_DEMOD_SAM) {
        esp_err_t side_err = tef6686_set_sam_sideband(sam_side);
        if (side_err != ESP_OK && side_err != ESP_ERR_NOT_SUPPORTED) {
            ESP_LOGW(TAG, "reapply SAM sideband (%u) failed: %s", (unsigned)sam_side, esp_err_to_name(side_err));
        }
    }
    if (demod == TEF_DEMOD_WFM && (band == TEF_BAND_FM || band == TEF_BAND_OIRT)) {
        esp_err_t rds_err = tef6686_set_rds_raw_mode(rds_mode == TUNER_RDS_MODE_RAW_DX,
                                                     rds_mode == TUNER_RDS_MODE_FAST);
        if (rds_err != ESP_OK) {
            ESP_LOGW(TAG, "reapply RDS mode (%d) failed: %s", (int)rds_mode, esp_err_to_name(rds_err));
        }
    }
    tuner_dsp_settings_t dsp;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    dsp = s_dsp_settings;
    xSemaphoreGive(s_state_mutex);
    esp_err_t dsp_err = apply_dsp_settings_to_hw(&dsp);
    if (dsp_err != ESP_OK) {
        ESP_LOGW(TAG, "reapply DSP tuning failed: %s", esp_err_to_name(dsp_err));
    }
}

void tuner_controller_get_dsp_settings(tuner_dsp_settings_t *out)
{
    if (out == NULL) {
        return;
    }
    if (!s_state_mutex) {
        tuner_dsp_settings_default(out);
        return;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    *out = s_dsp_settings;
    xSemaphoreGive(s_state_mutex);
}

esp_err_t tuner_controller_set_dsp_settings(const tuner_dsp_settings_t *settings)
{
    if (settings == NULL || !tuner_dsp_settings_valid(settings)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = apply_dsp_settings_to_hw(settings);
    if (err != ESP_OK) {
        return err;
    }
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_dsp_settings = *settings;
        xSemaphoreGive(s_state_mutex);
    } else {
        s_dsp_settings = *settings;
    }
    return ESP_OK;
}

static void rds2_on_group(void *ctx, const uint16_t blocks[4], uint8_t stream)
{
    (void)ctx;
    rds2_rft_process_group(&s_rds2_rft, blocks, stream);
}

void tuner_controller_get_rds2_status(tuner_rds2_state_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->logo_pipe = -1;
    if (!s_state_mutex) {
        return;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    rds2_decoder_status_t ds;
    rds2_decoder_get_status(&s_rds2_decoder, &ds);
    rds2_rft_status_t rs;
    rds2_rft_get_status(&s_rds2_rft, &rs);
    out->running = s_started && s_rds2_task != NULL;
    out->streaming = s_rds2_started && tef6686_rds2_is_active();
    out->stream = ds.stream;
    out->synced = ds.synced;
    out->words = ds.words;
    out->bits = ds.bits;
    out->groups = ds.groups;
    out->errors = ds.errors;
    out->phase_idx = ds.phase_idx;
    out->offset_hz = ds.offset_hz;
    out->level = ds.level;
    memcpy(out->stream_groups, rs.stream_groups, sizeof(out->stream_groups));
    out->file_size = rs.file_size;
    out->segments_total = rs.segments_total;
    out->segments_have = rs.segments_have;
    out->chunks_ok = rs.chunks_ok;
    out->chunks_bad = rs.chunks_bad;
    out->file_id = rs.file_id;
    out->version = rs.version;
    out->logo_pipe = rs.logo_pipe;
    out->crc_enabled = rs.crc_enabled;
    out->logo_complete = rs.complete;
    memcpy(out->logo_ext, rs.mime_ext, sizeof(out->logo_ext));
    out->logo_ext[sizeof(out->logo_ext) - 1U] = '\0';
    xSemaphoreGive(s_state_mutex);
}

bool tuner_controller_rds2_read_logo(uint8_t *buf, size_t cap, size_t *out_len,
                                     char *ext, size_t ext_len)
{
    if (out_len != NULL) {
        *out_len = 0U;
    }
    if (ext != NULL && ext_len > 0U) {
        ext[0] = '\0';
    }
    if (buf == NULL || out_len == NULL || !s_state_mutex) {
        return false;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    size_t plen = 0U;
    const uint8_t *payload = rds2_rft_get_payload(&s_rds2_rft, &plen);
    if (payload == NULL || plen == 0U || plen > cap) {
        xSemaphoreGive(s_state_mutex);
        return false;
    }
    memcpy(buf, payload, plen);
    *out_len = plen;
    if (ext != NULL && ext_len > 0U) {
        const char *src = s_rds2_rft.status.mime_ext;
        if (src[0] == '\0') {
            src = "bin";
        }
        size_t n = strlen(src);
        if (n >= ext_len) {
            n = ext_len - 1U;
        }
        memcpy(ext, src, n);
        ext[n] = '\0';
    }
    xSemaphoreGive(s_state_mutex);
    return true;
}

static void rds2_suspend_hw(void)
{
    if (!s_rds2_started) {
        return;
    }
    (void)tef6686_rds2_stop();
    s_rds2_started = false;
    s_rds2_hw_stream = 1U;
    s_rds2_last_step = 0U;
    s_rds2_freq_hz = 0U;
}

static void rds2_task(void *arg)
{
    (void)arg;
    uint16_t words[64];

    while (1) {
        uint32_t now = (uint32_t)(esp_timer_get_time() / 1000LL);
        tef_band_t band = s_active_band;
        tef_demod_t demod = TEF_DEMOD_WFM;
        uint32_t freq_hz = 0U;
        bool polar_active = false;
        if (s_state_mutex) {
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            demod = s_ext_settings.demod;
            freq_hz = s_ext_freq_hz;
            polar_active = s_polar_active;
            xSemaphoreGive(s_state_mutex);
        }
        bool eligible = !s_seeking && !tuner_spectrum_is_sweeping() &&
                        !raw_mode_active() && !polar_active &&
                        demod == TEF_DEMOD_WFM &&
                        (band == TEF_BAND_FM || band == TEF_BAND_OIRT) &&
                        freq_hz > 0U;
        if (!eligible) {
            if (s_rds2_started) {
                (void)tef6686_rds2_stop();
                if (s_state_mutex) {
                    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
                    rds2_rft_reset(&s_rds2_rft);
                    rds2_decoder_reset(&s_rds2_decoder);
                    xSemaphoreGive(s_state_mutex);
                }
                s_rds2_started = false;
                s_rds2_hw_stream = 1U;
                s_rds2_last_step = 0U;
                s_rds2_freq_hz = 0U;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        if (s_rds2_started && freq_hz != s_rds2_freq_hz) {
            (void)tef6686_rds2_stop();
            s_rds2_started = false;
            s_rds2_hw_stream = 1U;
            s_rds2_last_step = 0U;
            s_rds2_freq_hz = 0U;
            if (s_state_mutex) {
                xSemaphoreTake(s_state_mutex, portMAX_DELAY);
                rds2_rft_reset(&s_rds2_rft);
                rds2_decoder_reset(&s_rds2_decoder);
                xSemaphoreGive(s_state_mutex);
            }
        }

        if (!s_rds2_started) {
            if ((int32_t)(now - s_rds2_retry_ms) < 0) {
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            esp_err_t err = tef6686_rds2_start(1U);
            if (err != ESP_OK) {
                s_rds2_retry_ms = now + 1000U;
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            s_rds2_started = true;
            s_rds2_hw_stream = 1U;
            s_rds2_freq_hz = freq_hz;
            s_rds2_switched_ms = now;
            s_rds2_last_step = 0U;
            if (s_state_mutex) {
                xSemaphoreTake(s_state_mutex, portMAX_DELAY);
                rds2_rft_reset(&s_rds2_rft);
                rds2_decoder_reset(&s_rds2_decoder);
                rds2_decoder_set_stream(&s_rds2_decoder, 1U);
                xSemaphoreGive(s_state_mutex);
            }
        }

        bool synced = false;
        if (s_state_mutex) {
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            synced = s_rds2_decoder.synced;
            xSemaphoreGive(s_state_mutex);
        }
        uint32_t dwell = synced ? 3000U : 1000U;
        if ((uint32_t)(now - s_rds2_switched_ms) >= dwell) {
            uint8_t next = (s_rds2_hw_stream >= 3U) ? 1U : (uint8_t)(s_rds2_hw_stream + 1U);
            if (tef6686_rds2_switch(next) == ESP_OK) {
                s_rds2_hw_stream = next;
                s_rds2_switched_ms = now;
                if (s_state_mutex) {
                    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
                    rds2_decoder_set_stream(&s_rds2_decoder, next);
                    rds2_decoder_restart(&s_rds2_decoder);
                    xSemaphoreGive(s_state_mutex);
                }
            } else {
                s_rds2_switched_ms = now;
            }
        }

        float nominal = tef6686_rds2_nominal_step();
        int16_t step = rds2_decoder_next_step(&s_rds2_decoder, nominal);
        if ((uint16_t)step != s_rds2_last_step) {
            (void)tef6686_rds2_step((uint16_t)step);
            s_rds2_last_step = (uint16_t)step;
        }
        uint16_t n = tef6686_rds2_read(words, 64U);
        if (n > 0U && s_state_mutex) {
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            for (uint16_t i = 0U; i < n; i++) {
                rds2_decoder_feed_word(&s_rds2_decoder, words[i]);
            }
            xSemaphoreGive(s_state_mutex);
        }
        uint32_t delay_ms = (n < 32U) ? 4U : 1U;
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
    }
}

void tuner_controller_reapply_active_params(void)
{
    if (!s_state_mutex) {
        return;
    }
    ext_reapply_filters_after_tune();
}

static void record_band_freq_hz_locked(tef_band_t band, uint32_t freq_hz)
{
    if ((unsigned)band >= 6U || freq_hz == 0) {
        return;
    }
    if (band == TEF_BAND_FM && freq_hz >= 65000000U && freq_hz <= 74000000U) {
        return;
    }
    s_band_freq_hz[band] = freq_hz;
}

void tuner_controller_seed_band_freq_khz(tef_band_t band, uint32_t freq_khz)
{
    if (freq_khz == 0 || (unsigned)band >= 6U) {
        return;
    }
    uint32_t freq_hz = freq_khz * 1000U;
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        record_band_freq_hz_locked(band, freq_hz);
        xSemaphoreGive(s_state_mutex);
    } else {
        record_band_freq_hz_locked(band, freq_hz);
    }
}

static void ext_sync_legacy_tune(tef_band_t band, uint32_t freq_khz, tef_demod_t demod)
{
    uint32_t freq_hz = freq_khz * 1000U;
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_ext_settings.demod = demod;
        s_ext_freq_hz = freq_hz;
        record_band_freq_hz_locked(band, freq_hz);
        active_band_sync(band);
        xSemaphoreGive(s_state_mutex);
    } else {
        s_ext_settings.demod = demod;
        s_ext_freq_hz = freq_hz;
        record_band_freq_hz_locked(band, freq_hz);
        active_band_sync(band);
    }
    (void)tef6686_set_demod(demod);
}

static void cancel_eon_ta_safe(void)
{
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        tuner_eon_ta_cancel(&s_eon_ta);
        xSemaphoreGive(s_state_mutex);
    } else {
        tuner_eon_ta_cancel(&s_eon_ta);
    }
}

static esp_err_t tune_ext_hz_internal(uint32_t freq_hz, tef_demod_t demod,
                                      bool sync_decoder, bool cancel_eon_ta);

esp_err_t tuner_controller_set_decoder(cw_decoder_mode_t mode, uint8_t rtty_mode,
                                       bool reverse, uint32_t pitch_hz)
{
    if (raw_mode_active() && mode != CW_DECODER_MODE_OFF) {
        return ESP_ERR_INVALID_STATE;
    }
    if (mode != CW_DECODER_MODE_OFF && mode != CW_DECODER_MODE_CW &&
        mode != CW_DECODER_MODE_RTTY && mode != CW_DECODER_MODE_PSK31) {
        return ESP_ERR_INVALID_ARG;
    }
    if (rtty_mode > 2) {
        return ESP_ERR_INVALID_ARG;
    }
    if (pitch_hz == 0) {
        pitch_hz = 700;
    }
    if (pitch_hz < 50 || pitch_hz > 5000) {
        return ESP_ERR_INVALID_ARG;
    }

    decoder_stop_and_reset();

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_decoder_requested_mode = mode;
    if (mode != CW_DECODER_MODE_OFF) {
        s_decoder_rtty_mode = rtty_mode;
        s_decoder_reverse = reverse;
        s_decoder_pitch_hz = pitch_hz;
    }
    uint32_t freq_hz = s_ext_freq_hz;
    tef_demod_t demod = s_ext_settings.demod;
    xSemaphoreGive(s_state_mutex);

    if (mode == CW_DECODER_MODE_OFF) {
        return ESP_OK;
    }
    if (!decoder_mode_matches_demod(mode, demod)) {
        return ESP_OK;
    }

    esp_err_t err = tune_ext_hz_internal(freq_hz, demod, false, true);
    if (err != ESP_OK) {
        return err;
    }
    return decoder_start_if_matching();
}

esp_err_t tuner_controller_set_decoder_params(uint8_t rtty_mode, bool reverse,
                                              uint32_t pitch_hz)
{
    if (!s_state_mutex || raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (rtty_mode > 2) {
        return ESP_ERR_INVALID_ARG;
    }
    if (pitch_hz == 0) {
        pitch_hz = 700;
    }
    if (pitch_hz < 50 || pitch_hz > 5000) {
        return ESP_ERR_INVALID_ARG;
    }

    cw_decoder_mode_t requested;
    uint32_t freq_hz;
    tef_demod_t demod;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    requested = s_decoder_requested_mode;
    if (requested == CW_DECODER_MODE_OFF) {
        s_decoder_rtty_mode = rtty_mode;
        s_decoder_reverse = reverse;
        s_decoder_pitch_hz = pitch_hz;
    }
    freq_hz = s_ext_freq_hz;
    demod = s_ext_settings.demod;
    xSemaphoreGive(s_state_mutex);

    if (requested != CW_DECODER_MODE_OFF) {
        return tuner_controller_set_decoder(requested, rtty_mode, reverse, pitch_hz);
    }
    if (demod == TEF_DEMOD_CW || demod == TEF_DEMOD_RTTY) {
        return tune_ext_hz_internal(freq_hz, demod, false, true);
    }
    return ESP_OK;
}

static bool record_quality_sample(tef_band_t band, const tef_quality_t *sample, tef_quality_t *smoothed)
{
    bool averaged = false;

    if (!sample || !smoothed) {
        return false;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    if (!s_quality_history_band_valid || s_quality_history_band != band) {
        reset_quality_history_locked();
        s_quality_history_band = band;
        s_quality_history_band_valid = true;
    }
    (void)quality_history_add(&s_quality_history, sample);
    averaged = quality_history_average(&s_quality_history, smoothed);
    xSemaphoreGive(s_state_mutex);

    if (!averaged) {
        *smoothed = *sample;
    }

    return averaged;
}

static bool read_quality_history_average(tef_band_t band, tef_quality_t *quality)
{
    bool averaged = false;

    if (!quality) {
        return false;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    if (s_quality_history_band_valid && s_quality_history_band == band) {
        averaged = quality_history_average(&s_quality_history, quality);
    }
    xSemaphoreGive(s_state_mutex);

    return averaged;
}

static esp_err_t read_and_record_quality_for_band(tef_band_t band, tef_quality_t *quality)
{
    tef_quality_t raw_quality = {0};
    esp_err_t err = read_quality_for_band(band, &raw_quality);
    if (err != ESP_OK) {
        return err;
    }

    (void)record_quality_sample(band, &raw_quality, quality);
    return ESP_OK;
}

static esp_err_t read_snapshot_quality_for_band(tef_band_t band, tef_quality_t *quality)
{
    if (read_quality_history_average(band, quality)) {
        return ESP_OK;
    }

    return read_quality_for_band(band, quality);
}

static bool read_seek_quality(tef_band_t band, tef_quality_t *quality)
{
    quality_history_t history = {0};
    bool have_sample = false;

    if (!quality) {
        return false;
    }

    quality_history_reset(&history);
    for (size_t i = 0; i < SEEK_QUALITY_SAMPLE_COUNT; i++) {
        tef_quality_t sample = {0};
        if (read_quality_for_band(band, &sample) == ESP_OK) {
            (void)quality_history_add(&history, &sample);
            have_sample = true;
        }

        if ((i + 1U) < SEEK_QUALITY_SAMPLE_COUNT) {
            vTaskDelay(pdMS_TO_TICKS(SEEK_QUALITY_SAMPLE_GAP_MS));
        }
    }

    return have_sample && quality_history_average(&history, quality);
}

static uint32_t next_seek_freq(uint32_t current_freq_khz, bool up, const band_profile_t *profile)
{
    int64_t next_freq_khz = up
        ? (int64_t)current_freq_khz + (int64_t)profile->step_khz
        : (int64_t)current_freq_khz - (int64_t)profile->step_khz;

    if (next_freq_khz > (int64_t)profile->max_freq_khz) {
        return profile->min_freq_khz;
    }

    if (next_freq_khz < (int64_t)profile->min_freq_khz) {
        return profile->max_freq_khz;
    }

    return (uint32_t)next_freq_khz;
}

static bool wait_for_seek_idle(void)
{
    uint32_t elapsed_ms = 0;

    while (s_seeking && elapsed_ms < SEEK_WAIT_TIMEOUT_MS) {
        vTaskDelay(pdMS_TO_TICKS(SEEK_WAIT_SLICE_MS));
        elapsed_ms += SEEK_WAIT_SLICE_MS;
    }

    return !s_seeking;
}

static uint32_t resolve_seek_start_freq(const band_profile_t *profile, uint32_t current_freq_khz)
{
    if (freq_in_band(current_freq_khz, profile)) {
        return current_freq_khz;
    }

    return profile->default_freq_khz;
}

static uint32_t resolve_legacy_switch_freq_khz(const band_profile_t *profile, tef_band_t band)
{
    uint32_t current_freq_khz = 0;
    tef_status_t status = {0};

    if (read_live_status(&status) == ESP_OK && status.band == band) {
        current_freq_khz = status.frequency;
    } else if ((unsigned)band < 6U && s_state_mutex != NULL) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        current_freq_khz = (s_band_freq_hz[band] + 500U) / 1000U;
        xSemaphoreGive(s_state_mutex);
    }

    if (current_freq_khz == 0) {
        return profile->default_freq_khz;
    }
    if (current_freq_khz < profile->min_freq_khz) {
        return profile->min_freq_khz;
    }
    if (current_freq_khz > profile->max_freq_khz) {
        return profile->max_freq_khz;
    }
    return current_freq_khz;
}

static esp_err_t clear_polar_if_disallowed(tef_band_t target_band,
                                           tef_demod_t demod,
                                           uint32_t freq_hz)
{
    bool polar_was_active;
    uint8_t polar_mode;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    polar_was_active = s_polar_active;
    polar_mode = s_ext_settings.polar_mode;
    xSemaphoreGive(s_state_mutex);

    if (!polar_was_active && polar_mode == 0U) {
        return ESP_OK;
    }

    tef_capabilities_t caps = {0};
    if (tef6686_get_capabilities(&caps) != ESP_OK) {
        return ESP_OK;
    }

    if (tuner_rule_polar_allowed(caps.supports_polar_stereo,
                                 caps.polar_stereo_oirt_only,
                                 caps.polar_stereo_max_khz,
                                 (int)target_band,
                                 (int)demod,
                                 freq_hz)) {
        return ESP_OK;
    }

    if (polar_was_active) {
        esp_err_t perr = tef6686_patch_load(TEF_PATCH_NORMAL, true);
        if (perr != ESP_OK) {
            return perr;
        }
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_polar_active = false;
    s_polar_locked = false;
    s_ext_settings.polar_mode = 0;
    xSemaphoreGive(s_state_mutex);
    return ESP_OK;
}

static esp_err_t switch_to_band_internal(tef_band_t band, uint32_t *applied_freq_khz)
{
    const band_profile_t *profile = band_profile_for(band);
    uint32_t current_freq_khz;
    esp_err_t err;

    if (!profile) {
        return ESP_ERR_INVALID_ARG;
    }

    current_freq_khz = resolve_legacy_switch_freq_khz(profile, band);

    esp_err_t perr = clear_polar_if_disallowed(band,
                                               band_is_fm(band) ? TEF_DEMOD_WFM : TEF_DEMOD_AM,
                                               current_freq_khz * 1000U);
    if (perr != ESP_OK) {
        return perr;
    }

    if (band_is_fm(band)) {
        err = tef6686_tune_fm(current_freq_khz);
    } else {
        err = tef6686_tune_am(current_freq_khz);
    }

    if (err != ESP_OK) {
        return err;
    }

    cancel_eon_ta_safe();
    active_band_sync(band);
    ext_sync_legacy_tune(band, current_freq_khz, band_is_fm(band) ? TEF_DEMOD_WFM : TEF_DEMOD_AM);
    reset_quality_history();
    sync_rds_context(band, current_freq_khz);
    if (applied_freq_khz) {
        *applied_freq_khz = current_freq_khz;
    }

    return ESP_OK;
}

static void event_task(void *arg)
{
    (void)arg;
    uint32_t tone_refresh_ms = 0;

    while (1) {
        if (tuner_spectrum_is_sweeping()) {
            vTaskDelay(pdMS_TO_TICKS(EVENT_POLL_INTERVAL_MS));
            continue;
        }
        // Keep squelch state updated from the same quality sample.
        tef_quality_t quality = {0};
        tef_band_t band = s_active_band;
        uint32_t rds_freq_khz = 0;
        bool can_sample_rds = false;
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        if (s_rds_context_valid && s_rds_context_band == band) {
            rds_freq_khz = s_rds_context_freq_khz;
            can_sample_rds = true;
        }
        xSemaphoreGive(s_state_mutex);

        if (read_and_record_quality_for_band(band, &quality) == ESP_OK) {
            update_squelch_state(band, (quality.status & 0x0001) != 0, &quality);
        }
        if (can_sample_rds) {
            process_rds_sample_for_band(band, rds_freq_khz);
        }

        // EON TA auto-switch & 10 s return state machine (FM/OIRT WFM only).
        if (!s_seeking && !raw_mode_active() && band_is_fm(band)) {
            uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);
            uint32_t target_khz = 0;
            tuner_eon_ta_action_t ta_act = TUNER_EON_TA_ACT_NONE;
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            if (s_ext_settings.demod == TEF_DEMOD_WFM && s_rds_context_valid) {
                ta_act = tuner_eon_ta_step(&s_eon_ta,
                                           &s_rds_decoder.state,
                                           (uint8_t)band,
                                           s_rds_context_freq_khz,
                                           now_ms,
                                           &target_khz);
            }
            xSemaphoreGive(s_state_mutex);

            if ((ta_act == TUNER_EON_TA_ACT_TUNE_TO_TA ||
                 ta_act == TUNER_EON_TA_ACT_RETURN_ORIGIN) && target_khz > 0U) {
                esp_err_t ta_err = tune_ext_hz_internal(target_khz * 1000U, TEF_DEMOD_WFM, false, false);
                if (ta_err != ESP_OK) {
                    ESP_LOGW(TAG, "EON TA retune to %" PRIu32 " kHz failed: %s",
                             target_khz, esp_err_to_name(ta_err));
                    cancel_eon_ta_safe();
                }
            }
        }

        tef_demod_t demod;
        bool polar_active;
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        demod = s_ext_settings.demod;
        polar_active = s_polar_active;
        xSemaphoreGive(s_state_mutex);

        if (demod == TEF_DEMOD_WFM && !s_seeking && !raw_mode_active() &&
            (band == TEF_BAND_FM || band == TEF_BAND_OIRT)) {
            uint16_t dev_khz10 = 0;
            if (tef6686_get_deviation(&dev_khz10) == ESP_OK) {
                s_last_deviation_khz10 = dev_khz10;
            }
        } else {
            s_last_deviation_khz10 = 0;
        }

        if (demod == TEF_DEMOD_SAM) {
            esp_err_t sam_err = tef6686_sam_follow_carrier();
            if (sam_err != ESP_OK && sam_err != ESP_ERR_INVALID_STATE) {
                ESP_LOGD(TAG, "sam follow carrier failed: %s", esp_err_to_name(sam_err));
            }
        }
        if (!s_seeking && !raw_mode_active()) {
            esp_err_t nr_err = tef6686_am_nr_update();
            if (nr_err != ESP_OK && nr_err != ESP_ERR_INVALID_STATE) {
                ESP_LOGD(TAG, "am nr update failed: %s", esp_err_to_name(nr_err));
            }
        }
        if (polar_active) {
            bool locked = false;
            esp_err_t polar_err = tef6686_polar_poll(&locked);
            if (polar_err == ESP_OK) {
                xSemaphoreTake(s_state_mutex, portMAX_DELAY);
                s_polar_locked = locked;
                xSemaphoreGive(s_state_mutex);
            } else if (polar_err != ESP_ERR_INVALID_STATE) {
                ESP_LOGD(TAG, "polar poll failed: %s", esp_err_to_name(polar_err));
            }
        }
        if (s_iq_active) {
            esp_err_t iq_err = tef6686_iq_poll_ptrs();
            if (iq_err != ESP_OK) {
                ESP_LOGD(TAG, "IQ audio pointer poll failed: %s", esp_err_to_name(iq_err));
            }
        }

        tone_refresh_ms += EVENT_POLL_INTERVAL_MS;
        if (tone_refresh_ms >= 250U) {
            tone_refresh_ms = 0;
            cw_decoder_mode_t dec_mode;
            uint32_t dec_pitch;
            bool dec_active;
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            dec_mode = s_decoder_requested_mode;
            dec_pitch = s_decoder_pitch_hz;
            dec_active = s_decoder_task_active;
            xSemaphoreGive(s_state_mutex);
            if (dec_active && dec_mode != CW_DECODER_MODE_OFF &&
                decoder_mode_matches_demod(dec_mode, demod)) {
                int32_t tone_hz = (dec_mode == CW_DECODER_MODE_CW) ? (int32_t)dec_pitch : 1000;
                esp_err_t tone_err = tef6686_set_tone_step(tone_hz);
                if (tone_err != ESP_OK) {
                    ESP_LOGD(TAG, "periodic tone step refresh failed: %s",
                             esp_err_to_name(tone_err));
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(EVENT_POLL_INTERVAL_MS));
    }
}

static void do_seek_fm(bool up)
{
    const int16_t seek_threshold = 300;
    const band_profile_t *profile = seek_profile_for(TEF_BAND_FM);
    tef_status_t st = {0};
    uint32_t freq = profile->default_freq_khz;
    uint32_t attempts = 0;
    uint32_t max_attempts = ((profile->max_freq_khz - profile->min_freq_khz) / profile->step_khz) + 1;

    (void)switch_to_band_internal(TEF_BAND_FM, NULL);
    if (read_live_status(&st) == ESP_OK) {
        freq = resolve_seek_start_freq(profile, st.frequency);
    }

    while (!s_seek_abort && attempts < max_attempts) {
        freq = next_seek_freq(freq, up, profile);
        attempts++;

        if (tef6686_tune_fm(freq) != ESP_OK) {
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(SEEK_SETTLE_DELAY_MS));

        tef_quality_t quality = {0};
        if (read_seek_quality(TEF_BAND_FM, &quality)
            && quality.level > seek_threshold
            && (quality.status & 0x0001) != 0) {
            active_band_sync(TEF_BAND_FM);
            reset_quality_history();
            break;
        }
    }

    cancel_eon_ta_safe();
    ext_sync_legacy_tune(TEF_BAND_FM, freq, TEF_DEMOD_WFM);
    sync_rds_context(TEF_BAND_FM, freq);
    ext_reapply_filters_after_tune();
    s_seeking = false;
}

static void do_seek_am(bool up)
{
    const int16_t seek_threshold = 200;
    tef_status_t st = {0};
    tef_band_t band = s_active_band;
    const band_profile_t *profile;
    uint32_t freq;
    uint32_t attempts = 0;
    uint32_t max_attempts;

    if (read_live_status(&st) == ESP_OK && band_is_am(st.band)) {
        band = st.band;
    } else if (!band_is_am(band)) {
        band = infer_am_band_from_freq(st.frequency);
    }

    profile = seek_profile_for(band);
    if (profile == NULL) {
        profile = seek_profile_for(TEF_BAND_MW);
        band = TEF_BAND_MW;
    }

    freq = resolve_seek_start_freq(profile, st.frequency);
    max_attempts = ((profile->max_freq_khz - profile->min_freq_khz) / profile->step_khz) + 1;

    (void)switch_to_band_internal(band, NULL);

    while (!s_seek_abort && attempts < max_attempts) {
        freq = next_seek_freq(freq, up, profile);
        attempts++;

        if (tef6686_tune_am(freq) != ESP_OK) {
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(SEEK_SETTLE_DELAY_MS));

        tef_quality_t quality = {0};
        if (read_seek_quality(band, &quality)
            && quality.level > seek_threshold
            && (quality.status & 0x0001) != 0) {
            active_band_sync(band);
            reset_quality_history();
            break;
        }
    }

    cancel_eon_ta_safe();
    ext_sync_legacy_tune(band, freq, TEF_DEMOD_AM);
    sync_rds_context(band, freq);
    ext_reapply_filters_after_tune();
    s_seeking = false;
}

static void seek_task(void *arg)
{
    (void)arg;

    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (s_seek_am_mode) {
            do_seek_am(s_seek_up);
        } else {
            do_seek_fm(s_seek_up);
        }
    }
}

esp_err_t tuner_controller_start(void)
{
    if (s_started) {
        return ESP_OK;
    }

    s_state_mutex = xSemaphoreCreateMutex();
    if (!s_state_mutex) {
        return ESP_ERR_NO_MEM;
    }

    if (!s_decoder_ctx) {
        s_decoder_ctx = (cw_decoder_t *)heap_caps_calloc(
            1, sizeof(cw_decoder_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_decoder_ctx) {
            s_decoder_ctx = (cw_decoder_t *)calloc(1, sizeof(cw_decoder_t));
        }
        if (!s_decoder_ctx) {
            ESP_LOGE(TAG, "decoder context allocation failed");
        } else if (cw_decoder_init(s_decoder_ctx, NULL) != CW_DECODER_OK) {
            ESP_LOGE(TAG, "decoder init failed");
            free(s_decoder_ctx);
            s_decoder_ctx = NULL;
        }
    }

    tef_status_t status = {0};
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    reset_quality_history_locked();
    reset_rds_decoder_locked();
    tuner_eon_ta_init(&s_eon_ta);
    tuner_dsp_settings_default(&s_dsp_settings);
    rds2_rft_init(&s_rds2_rft);
    rds2_decoder_init(&s_rds2_decoder, rds2_on_group, NULL);
    bw_mem_seed_locked(s_ext_settings.am_filter,
                       (uint8_t)s_ext_settings.fm_custom_bw_khz);
    xSemaphoreGive(s_state_mutex);
    if (read_live_status(&status) != ESP_OK) {
        active_band_sync(TEF_BAND_FM);
    }

    if (xTaskCreate(event_task, "tuner_events", 4096, NULL, 4, &s_event_task) != pdPASS) {
        vSemaphoreDelete(s_state_mutex);
        s_state_mutex = NULL;
        return ESP_ERR_NO_MEM;
    }

    if (xTaskCreate(seek_task, "tuner_seek", 4096, NULL, 5, &s_seek_task) != pdPASS) {
        vTaskDelete(s_event_task);
        s_event_task = NULL;
        vSemaphoreDelete(s_state_mutex);
        s_state_mutex = NULL;
        return ESP_ERR_NO_MEM;
    }

    if (xTaskCreate(rds2_task, "rds2", 4096, NULL, 1, &s_rds2_task) != pdPASS) {
        s_rds2_task = NULL;
        ESP_LOGW(TAG, "RDS2 task creation failed; RDS2 stays idle");
    }

    s_started = true;
    return ESP_OK;
}

tuner_state_t tuner_controller_get_state(void)
{
    tuner_state_t state = {0};
    if (read_live_status(&state.status) == ESP_OK) {
        (void)read_snapshot_quality_for_band(state.status.band, &state.quality);
    }
    state.active_band = s_active_band;
    state.seeking = s_seeking;
    state.sweeping = tuner_spectrum_is_sweeping();
    state.deviation_khz10 = s_last_deviation_khz10;
    return state;
}

bool tuner_controller_is_seeking(void)
{
    return s_seeking;
}

esp_err_t tuner_controller_start_seek(bool up, bool am_mode)
{
    if (s_seeking) {
        return ESP_ERR_INVALID_STATE;
    }
    if (time_signal_active()) {
        esp_err_t time_exit_err = time_signal_exit_and_restore();
        if (time_exit_err != ESP_OK) {
            return time_exit_err;
        }
    }
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (tuner_spectrum_is_sweeping()) {
        tuner_spectrum_sweep_stop();
    }

    if (!am_mode) {
        esp_err_t err = switch_to_band_internal(TEF_BAND_FM, NULL);
        if (err != ESP_OK) {
            return err;
        }
    } else {
        tef_status_t st = {0};
        tef_band_t band = s_active_band;

        if (read_live_status(&st) == ESP_OK && band_is_am(st.band)) {
            band = st.band;
        } else if (!band_is_am(band)) {
            band = infer_am_band_from_freq(st.frequency);
        }

        esp_err_t err = switch_to_band_internal(band, NULL);
        if (err != ESP_OK) {
            return err;
        }
    }

    if (s_decoder_requested_mode != CW_DECODER_MODE_OFF) {
        decoder_stop_and_reset();
    }
    s_seek_up = up;
    s_seek_am_mode = am_mode;
    s_seek_abort = false;
    s_seeking = true;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    tuner_eon_ta_cancel(&s_eon_ta);
    s_squelch_muted = true;
    (void)apply_effective_mute_locked();
    xSemaphoreGive(s_state_mutex);
    xTaskNotifyGive(s_seek_task);
    return ESP_OK;
}

bool tuner_controller_abort_seek(void)
{
    if (!s_seeking) {
        return true;
    }

    s_seek_abort = true;
    return wait_for_seek_idle();
}

esp_err_t tuner_controller_tune_fm(uint32_t freq_khz)
{
    if (!tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_FM, freq_khz)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (time_signal_active()) {
        esp_err_t time_exit_err = time_signal_exit_and_restore();
        if (time_exit_err != ESP_OK) {
            return time_exit_err;
        }
    }
    if (tuner_spectrum_is_sweeping()) {
        tuner_spectrum_sweep_abort_for_tune();
    }
    if (raw_mode_active()) {
        esp_err_t exit_err = raw_exit_and_restore();
        if (exit_err != ESP_OK) {
            return exit_err;
        }
    }
    if (!tuner_controller_abort_seek()) {
        return ESP_ERR_TIMEOUT;
    }

    esp_err_t perr = clear_polar_if_disallowed(TEF_BAND_FM, TEF_DEMOD_WFM, freq_khz * 1000U);
    if (perr != ESP_OK) {
        return perr;
    }

    esp_err_t err = tef6686_tune_fm(freq_khz);
    if (err == ESP_OK) {
        cancel_eon_ta_safe();
        active_band_sync(TEF_BAND_FM);
        ext_sync_legacy_tune(TEF_BAND_FM, freq_khz, TEF_DEMOD_WFM);
        reset_quality_history();
        sync_rds_context(TEF_BAND_FM, freq_khz);
        ext_reapply_filters_after_tune();
        decoder_sync_after_tune();
    }

    return err;
}

esp_err_t tuner_controller_tune_am(uint32_t freq_khz)
{
    if (!tuner_rule_am_freq_khz_valid(freq_khz)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (time_signal_active()) {
        esp_err_t time_exit_err = time_signal_exit_and_restore();
        if (time_exit_err != ESP_OK) {
            return time_exit_err;
        }
    }
    if (tuner_spectrum_is_sweeping()) {
        tuner_spectrum_sweep_abort_for_tune();
    }
    if (raw_mode_active()) {
        esp_err_t exit_err = raw_exit_and_restore();
        if (exit_err != ESP_OK) {
            return exit_err;
        }
    }
    if (!tuner_controller_abort_seek()) {
        return ESP_ERR_TIMEOUT;
    }

    esp_err_t perr = clear_polar_if_disallowed(infer_am_band_from_freq(freq_khz),
                                               TEF_DEMOD_AM,
                                               freq_khz * 1000U);
    if (perr != ESP_OK) {
        return perr;
    }

    esp_err_t err = tef6686_tune_am(freq_khz);
    if (err == ESP_OK) {
        cancel_eon_ta_safe();
        tef_band_t am_band = infer_am_band_from_freq(freq_khz);
        active_band_sync(am_band);
        ext_sync_legacy_tune(am_band, freq_khz, TEF_DEMOD_AM);
        reset_quality_history();
        sync_rds_context(s_active_band, freq_khz);
        ext_reapply_filters_after_tune();
        decoder_sync_after_tune();
    }

    return err;
}

esp_err_t tuner_controller_switch_band(tef_band_t band, uint32_t *applied_freq_khz)
{
    if (time_signal_active()) {
        esp_err_t time_exit_err = time_signal_exit_and_restore();
        if (time_exit_err != ESP_OK) {
            return time_exit_err;
        }
    }
    if (raw_mode_active()) {
        esp_err_t exit_err = raw_exit_and_restore();
        if (exit_err != ESP_OK) {
            return exit_err;
        }
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_ext_settings.polar_mode = 0;
        xSemaphoreGive(s_state_mutex);
    }
    if (!tuner_controller_abort_seek()) {
        return ESP_ERR_TIMEOUT;
    }

    esp_err_t err = switch_to_band_internal(band, applied_freq_khz);
    if (err == ESP_OK) {
        ext_reapply_filters_after_tune();
        decoder_sync_after_tune();
    }
    return err;
}

esp_err_t tuner_controller_set_volume(uint8_t volume)
{
    if (raw_mode_active()) {
        // Raw IQ/DISC fixes TEF audio at 0 dB; saved volume restores on exit.
        return ESP_OK;
    }
    if (volume > VOLUME_PERCENT_MAX) {
        volume = VOLUME_PERCENT_MAX;
    }

    int16_t volume_db10 = TEF6686_VOLUME_MIN_DB10;
    if (volume > 0) {
        int32_t mapped = (((int32_t)volume * -TEF6686_VOLUME_MIN_DB10) + (VOLUME_PERCENT_MAX / 2)) / VOLUME_PERCENT_MAX;
        volume_db10 = (int16_t)(mapped + TEF6686_VOLUME_MIN_DB10 + CONFIG_TUNER_VOLUME_GAIN_DB10);
    }
    return tef6686_set_volume_db10(volume_db10);
}

esp_err_t tuner_controller_set_mute(bool mute)
{
    if (raw_mode_active()) {
        return ESP_OK;
    }
    const bool previous = s_user_muted;

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_user_muted = mute;
    esp_err_t err = apply_effective_mute_locked();
    if (err != ESP_OK) {
        s_user_muted = previous;
    }
    xSemaphoreGive(s_state_mutex);
    return err;
}

esp_err_t tuner_controller_set_audio(bool on)
{
    return on ? audio_start() : audio_stop();
}

esp_err_t tuner_controller_set_power(bool on)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!tuner_controller_abort_seek()) {
        return ESP_ERR_TIMEOUT;
    }

    esp_err_t err = tef6686_set_power(on);
    return err;
}

esp_err_t tuner_controller_set_deemphasis(uint16_t timeconstant)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = tef6686_set_deemphasis(timeconstant);
    if (err == ESP_OK) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_xdr_settings.deemphasis_us = timeconstant;
        xSemaphoreGive(s_state_mutex);
    }
    return err;
}

// Fix #2: s_xdr_settings writes under mutex
esp_err_t tuner_controller_set_softmute_fm(bool on)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = tef6686_set_softmute_fm(on);
    if (err == ESP_OK) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_xdr_settings.softmute_fm = on;
        xSemaphoreGive(s_state_mutex);
    }
    return err;
}

esp_err_t tuner_controller_set_softmute_am(bool on)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = tef6686_set_softmute_am(on);
    if (err == ESP_OK) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_xdr_settings.softmute_am = on;
        xSemaphoreGive(s_state_mutex);
    }
    return err;
}

esp_err_t tuner_controller_set_bandwidth_fm(uint16_t bandwidth_khz)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!tuner_rule_fm_bw_khz_valid(bandwidth_khz)) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err;

    if (bandwidth_khz == 0) {
        err = tef6686_set_bandwidth_fm_auto();
    } else {
        err = tef6686_set_bandwidth_fm(bandwidth_khz);
    }

    if (err == ESP_OK) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_xdr_settings.fm_bandwidth_khz = bandwidth_khz;
        s_ext_settings.fm_custom_bw_khz = 0;
        for (unsigned i = 0; i < BW_MEM_FM_SLOTS; i++) {
            s_fm_bw_mem[i] = 0;
        }
        xSemaphoreGive(s_state_mutex);
    }
    return err;
}

esp_err_t tuner_controller_set_bandwidth_am(uint16_t bandwidth_khz)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!tuner_rule_am_bw_khz_valid(bandwidth_khz)) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = tef6686_set_bandwidth_am(bandwidth_khz);
    if (err == ESP_OK) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_xdr_settings.am_bandwidth_khz = bandwidth_khz;
        s_ext_settings.am_filter = 0;
        bw_mem_record_am_locked(s_active_band, s_ext_settings.demod, 0);
        xSemaphoreGive(s_state_mutex);
    }
    return err;
}

esp_err_t tuner_controller_set_agc_index(uint8_t index)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    tef_band_t band = s_active_band;

    if (index > XDR_AGC_INDEX_MAX) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err;
    if (band_is_fm(band)) {
        err = tef6686_set_agc(map_xdr_agc_index(index, XDR_FM_AGC_MIN, XDR_FM_AGC_MAX));
    } else {
        err = tef6686_set_am_agc(map_xdr_agc_index(index, XDR_AM_AGC_MIN, XDR_AM_AGC_MAX));
    }

    if (err == ESP_OK) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_xdr_settings.agc_index = index;
        xSemaphoreGive(s_state_mutex);
    }

    return err;
}

esp_err_t tuner_controller_set_xdr_audio_mode(tuner_xdr_audio_mode_t mode)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (mode != TUNER_XDR_AUDIO_MODE_STEREO_AUTO &&
        mode != TUNER_XDR_AUDIO_MODE_FORCED_MONO &&
        mode != TUNER_XDR_AUDIO_MODE_MPX) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    tuner_xdr_audio_mode_t previous = s_xdr_settings.audio_mode;
    s_xdr_settings.audio_mode = mode;
    esp_err_t err = apply_output_mode_hw_locked();
    if (err != ESP_OK) {
        s_xdr_settings.audio_mode = previous;
    }
    xSemaphoreGive(s_state_mutex);
    return err;
}

esp_err_t tuner_controller_set_xdr_eq(bool ims_enabled, bool eq_enabled)
{
    esp_err_t err = tef6686_set_mph_suppression(ims_enabled);
    if (err != ESP_OK) {
        return err;
    }

    err = tef6686_set_channel_eq(eq_enabled);
    if (err == ESP_OK) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_xdr_settings.ims_enabled = ims_enabled;
        s_xdr_settings.eq_enabled = eq_enabled;
        xSemaphoreGive(s_state_mutex);
    }

    return err;
}

esp_err_t tuner_controller_set_antenna(uint8_t antenna_index)
{
    esp_err_t err = ESP_OK;

    if (antenna_index < 2) {
        uint8_t gpio_mode = antenna_index;
        if (band_is_fm(s_active_band)) {
            gpio_mode = (uint8_t)(antenna_index + 2U);
        }
        err = tef6686_set_gpio(gpio_mode);
    }

    if (err == ESP_OK) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_xdr_settings.antenna_index = antenna_index;
        xSemaphoreGive(s_state_mutex);
    }
    return err;
}

esp_err_t tuner_controller_set_auto_squelch(bool on)
{
    const bool previous = s_auto_squelch_enabled;

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_auto_squelch_enabled = on;
    s_auto_squelch_pending = false;
    xSemaphoreGive(s_state_mutex);
    esp_err_t err = refresh_squelch_state_now();
    if (err != ESP_OK) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_auto_squelch_enabled = previous;
        xSemaphoreGive(s_state_mutex);
        (void)refresh_squelch_state_now();
    }
    return err;
}

esp_err_t tuner_controller_set_squelch(int16_t threshold_db)
{
    const int16_t previous = s_manual_squelch_threshold_db;

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_manual_squelch_threshold_db = threshold_db;
    s_manual_squelch_pending = false;
    xSemaphoreGive(s_state_mutex);
    esp_err_t err = refresh_squelch_state_now();
    if (err != ESP_OK) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_manual_squelch_threshold_db = previous;
        xSemaphoreGive(s_state_mutex);
        (void)refresh_squelch_state_now();
    }
    return err;
}

esp_err_t tuner_controller_set_stereo_squelch(bool enabled)
{
    const bool previous = s_stereo_squelch_enabled;

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_stereo_squelch_enabled = enabled;
    s_stereo_squelch_pending = false;
    xSemaphoreGive(s_state_mutex);
    esp_err_t err = refresh_squelch_state_now();
    if (err != ESP_OK) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_stereo_squelch_enabled = previous;
        xSemaphoreGive(s_state_mutex);
        (void)refresh_squelch_state_now();
    }
    return err;
}

esp_err_t tuner_controller_set_scan_mute(bool mute)
{
    const bool previous = s_scan_muted;

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_scan_muted = mute;
    esp_err_t err = apply_effective_mute_locked();
    if (err != ESP_OK) {
        s_scan_muted = previous;
    }
    xSemaphoreGive(s_state_mutex);
    return err;
}

// Fix #2: s_xdr_settings read under mutex
void tuner_controller_get_xdr_settings(tuner_xdr_settings_t *settings)
{
    if (settings != NULL) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        *settings = s_xdr_settings;
        xSemaphoreGive(s_state_mutex);
    }
}

// Fix #5: use s_active_band instead of heavy read_live_status
esp_err_t tuner_controller_get_stereo_status(tef_stereo_status_t *st)
{
    if (!band_is_fm(s_active_band)) {
        return ESP_ERR_INVALID_STATE;
    }

    return tef6686_get_stereo_status(st);
}

esp_err_t tuner_controller_get_rds_data(tef_rds_raw_t *rds)
{
    if (!band_is_fm(s_active_band)) {
        return ESP_ERR_INVALID_STATE;
    }

    return tef6686_get_rds_data(rds);
}

void tuner_controller_get_rds_state(tuner_rds_state_t *rds)
{
    if (rds == NULL) {
        return;
    }

    if (!s_state_mutex) {
        memset(rds, 0, sizeof(*rds));
        return;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    tuner_rds_decoder_snapshot(&s_rds_decoder, rds);
    xSemaphoreGive(s_state_mutex);
}

void tuner_controller_get_rds_stats(tuner_rds_stats_t *stats)
{
    if (stats == NULL) {
        return;
    }

    if (!s_state_mutex) {
        memset(stats, 0, sizeof(*stats));
        return;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    tuner_rds_decoder_get_stats(&s_rds_decoder, stats);
    xSemaphoreGive(s_state_mutex);
}

static void sanitize_pi_hex4(const char *src, char out[5])
{
    memset(out, 0, 5);
    if (src == NULL || src[0] == '\0') {
        return;
    }
    char tmp[5] = {0};
    size_t n = 0;
    for (size_t i = 0; src[i] != '\0' && n < 4U; i++) {
        char c = src[i];
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F')) {
            tmp[n++] = c;
        } else if (c >= 'a' && c <= 'f') {
            tmp[n++] = (char)(c - 'a' + 'A');
        }
    }
    if (n == 4U) {
        memcpy(out, tmp, 5);
    }
}

esp_err_t tuner_controller_set_pi_squelch(bool enabled, const char *target_pi)
{
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_pi_squelch_enabled = enabled;
        if (target_pi != NULL) {
            sanitize_pi_hex4(target_pi, s_pi_squelch_target);
        }
        xSemaphoreGive(s_state_mutex);
        return refresh_squelch_state_now();
    }
    s_pi_squelch_enabled = enabled;
    if (target_pi != NULL) {
        sanitize_pi_hex4(target_pi, s_pi_squelch_target);
    }
    return ESP_OK;
}

void tuner_controller_get_pi_squelch(bool *enabled, char *target_pi, size_t len)
{
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    }
    if (enabled != NULL) {
        *enabled = s_pi_squelch_enabled;
    }
    if (target_pi != NULL && len > 0U) {
        strncpy(target_pi, s_pi_squelch_target, len - 1U);
        target_pi[len - 1U] = '\0';
    }
    if (s_state_mutex) {
        xSemaphoreGive(s_state_mutex);
    }
}

esp_err_t tuner_controller_set_eon_ta_enabled(bool enabled)
{
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        tuner_eon_ta_set_enabled(&s_eon_ta, enabled);
        xSemaphoreGive(s_state_mutex);
    } else {
        tuner_eon_ta_set_enabled(&s_eon_ta, enabled);
    }
    return ESP_OK;
}

bool tuner_controller_get_eon_ta_enabled(void)
{
    if (!s_state_mutex) {
        return s_eon_ta.enabled;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    bool en = s_eon_ta.enabled;
    xSemaphoreGive(s_state_mutex);
    return en;
}

void tuner_controller_get_eon_ta_status(tuner_eon_ta_tracker_t *out)
{
    if (out == NULL) {
        return;
    }
    if (!s_state_mutex) {
        *out = s_eon_ta;
        return;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    *out = s_eon_ta;
    xSemaphoreGive(s_state_mutex);
}

esp_err_t tuner_controller_eon_ta_return_now(void)
{
    uint32_t origin_khz = 0;
    if (!s_state_mutex) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    if (s_eon_ta.state == TUNER_EON_TA_SWITCHED && s_eon_ta.origin_freq_khz > 0U) {
        origin_khz = s_eon_ta.origin_freq_khz;
    }
    tuner_eon_ta_cancel(&s_eon_ta);
    xSemaphoreGive(s_state_mutex);

    if (origin_khz == 0U) {
        return ESP_OK;
    }
    return tune_ext_hz_internal(origin_khz * 1000U, TEF_DEMOD_WFM, false, false);
}

esp_err_t tuner_controller_get_identification(uint16_t *device, uint16_t *hw_ver, uint16_t *sw_ver)
{
    return tef6686_get_identification(device, hw_ver, sw_ver);
}

// ---- V3 extended control (Phase 2C) --------------------------------

void tuner_controller_get_ext_state(tuner_ext_state_t *state)
{
    if (!state) {
        return;
    }
    memset(state, 0, sizeof(*state));
    if (!s_state_mutex) {
        state->settings = s_ext_settings;
        state->fmsi_enabled = s_fmsi_enabled && tef6686_fmsi_supported();
        state->cw_narrow = s_cw_narrow;
        state->am_nr = s_am_nr_enabled;
        state->am_nb = s_am_nb_start;
        state->am_cochannel = s_am_cochannel_start;
        state->am_nr_cut_db10 = tef6686_get_am_nr_cut_db10();
        state->rds_mode = s_rds_mode;
        state->pi_squelch_enabled = s_pi_squelch_enabled;
        memcpy(state->pi_squelch_target, s_pi_squelch_target, sizeof(state->pi_squelch_target));
        state->eon_ta_enabled = s_eon_ta.enabled;
        state->eon_ta_switched = (s_eon_ta.state == TUNER_EON_TA_SWITCHED);
        state->eon_ta_origin_khz = s_eon_ta.origin_freq_khz;
        state->eon_ta_target_khz = s_eon_ta.target_freq_khz;
        state->eon_ta_target_pi = s_eon_ta.target_pi;
        state->eon_ta_rem_sec = 0;
        state->decoder_mode = s_decoder_requested_mode;
        state->decoder_rtty_mode = s_decoder_rtty_mode;
        state->decoder_reverse = s_decoder_reverse;
        state->decoder_pitch_hz = s_decoder_pitch_hz;
        state->iq_mode = s_iq_mode;
        state->iq_offset_hz = s_iq_offset_hz;
        state->iq_active = s_iq_active;
        state->iq_draft = s_iq_active && s_iq_draft;
        state->iq_am_filter = s_iq_am_filter;
        state->iq_bw_khz = s_iq_bw_khz;
        state->disc_active = s_disc_active;
        state->disc_profile = s_disc_active ? s_disc_profile : TUNER_DISC_PROFILE_OFF;
        state->raw_mode = s_iq_active ? TUNER_RAW_MODE_IQ :
                          s_disc_active ? TUNER_RAW_MODE_DISC : TUNER_RAW_MODE_OFF;
        tuner_dsp_settings_default(&state->dsp);
        return;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    state->settings = s_ext_settings;
    state->freq_hz = s_ext_freq_hz;
    state->polar_active = s_polar_active;
    state->polar_locked = s_polar_locked;
    state->fmsi_enabled = s_fmsi_enabled && tef6686_fmsi_supported();
    state->cw_narrow = s_cw_narrow;
    state->am_nr = s_am_nr_enabled;
    state->am_nb = s_am_nb_start;
    state->am_cochannel = s_am_cochannel_start;
    state->am_nr_cut_db10 = tef6686_get_am_nr_cut_db10();
    state->rds_mode = s_rds_mode;
    state->pi_squelch_enabled = s_pi_squelch_enabled;
    memcpy(state->pi_squelch_target, s_pi_squelch_target, sizeof(state->pi_squelch_target));
    state->eon_ta_enabled = s_eon_ta.enabled;
    state->eon_ta_switched = (s_eon_ta.state == TUNER_EON_TA_SWITCHED);
    state->eon_ta_origin_khz = s_eon_ta.origin_freq_khz;
    state->eon_ta_target_khz = s_eon_ta.target_freq_khz;
    state->eon_ta_target_pi = s_eon_ta.target_pi;
    state->eon_ta_rem_sec = tuner_eon_ta_remaining_sec(
        &s_eon_ta, (uint32_t)(esp_timer_get_time() / 1000LL));
    state->decoder_mode = s_decoder_requested_mode;
    state->decoder_running = s_decoder_task_active;
    state->decoder_rtty_mode = s_decoder_rtty_mode;
    state->decoder_reverse = s_decoder_reverse;
    state->decoder_pitch_hz = s_decoder_pitch_hz;
    state->iq_mode = s_iq_mode;
    state->iq_offset_hz = s_iq_offset_hz;
    state->iq_active = s_iq_active;
    state->iq_draft = s_iq_active && s_iq_draft;
    state->iq_am_filter = s_iq_am_filter;
    state->iq_bw_khz = s_iq_bw_khz;
    state->disc_active = s_disc_active;
    state->disc_profile = s_disc_active ? s_disc_profile : TUNER_DISC_PROFILE_OFF;
    state->raw_mode = s_iq_active ? TUNER_RAW_MODE_IQ :
                      s_disc_active ? TUNER_RAW_MODE_DISC : TUNER_RAW_MODE_OFF;
    state->dsp = s_dsp_settings;
    xSemaphoreGive(s_state_mutex);
}

static bool air_freq_is_civil(uint32_t freq_hz)
{
    return freq_hz >= EXT_AIR_CIVIL_MIN_HZ && freq_hz <= EXT_AIR_CIVIL_MAX_HZ;
}

static uint32_t air_align_8330_hz(uint32_t freq_hz)
{
    static const uint32_t offsets[] = {0U, 8330U, 16670U, EXT_AIR_CHANNEL_STEP_HZ};
    uint32_t rem = freq_hz % EXT_AIR_CHANNEL_STEP_HZ;
    uint32_t base = freq_hz - rem;
    uint32_t best = freq_hz;
    uint32_t best_delta = UINT32_MAX;

    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        uint32_t cand = base + offsets[i];
        if (cand < EXT_AIR_MIN_HZ || cand > EXT_AIR_MAX_HZ) {
            continue;
        }
        uint32_t delta = cand >= freq_hz ? cand - freq_hz : freq_hz - cand;
        if (delta < best_delta) {
            best = cand;
            best_delta = delta;
        }
    }
    return best;
}

static uint32_t air_align_12500_hz(uint32_t freq_hz, bool up)
{
    uint32_t rem = freq_hz % EXT_AIR_CIVIL_STEP_HZ;
    if (rem == 0U) {
        return freq_hz;
    }
    uint32_t aligned = up ? freq_hz + (EXT_AIR_CIVIL_STEP_HZ - rem)
                          : freq_hz - rem;
    if (aligned < EXT_AIR_MIN_HZ) {
        aligned = EXT_AIR_MIN_HZ;
    } else if (aligned > EXT_AIR_MAX_HZ) {
        aligned = EXT_AIR_MAX_HZ;
    }
    return aligned;
}

static esp_err_t tune_ext_hz_internal(uint32_t freq_hz, tef_demod_t demod,
                                      bool sync_decoder, bool cancel_eon_ta)
{
    if (time_signal_active() || s_time_saved.valid) {
        esp_err_t time_exit_err = time_signal_exit_and_restore();
        if (time_exit_err != ESP_OK) {
            return time_exit_err;
        }
    }
    if (tuner_spectrum_is_sweeping()) {
        tuner_spectrum_sweep_abort_for_tune();
    }
    bool raw_active_on_entry = raw_mode_active();
    if (raw_active_on_entry) {
        esp_err_t exit_err = raw_exit_and_restore();
        if (exit_err != ESP_OK) {
            return exit_err;
        }
    }
    if (demod < TEF_DEMOD_WFM || demod > TEF_DEMOD_NFM) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!ext_freq_in_range(freq_hz, demod)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!tuner_controller_abort_seek()) {
        return ESP_ERR_TIMEOUT;
    }

    tef_band_t target_band = (tef_band_t)tuner_rule_infer_band(freq_hz, (int)demod);

    bool air_follow_step_update = false;
    uint32_t air_follow_step_hz = 0;
    if (!raw_active_on_entry && target_band == TEF_BAND_AIR) {
        tef_band_t previous_band;
        uint32_t previous_freq_hz;
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        previous_band = s_active_band;
        previous_freq_hz = s_ext_freq_hz;
        xSemaphoreGive(s_state_mutex);
        if (previous_band == TEF_BAND_AIR) {
            bool was_civil = air_freq_is_civil(previous_freq_hz);
            bool now_civil = air_freq_is_civil(freq_hz);
            if (was_civil != now_civil) {
                if (now_civil) {
                    demod = TEF_DEMOD_AM;
                    freq_hz = air_align_8330_hz(freq_hz);
                    air_follow_step_hz = 8330U;
                } else {
                    demod = TEF_DEMOD_NFM;
                    freq_hz = air_align_12500_hz(freq_hz,
                                                 freq_hz >= previous_freq_hz);
                    air_follow_step_hz = 0U;
                }
                air_follow_step_update = true;
                if (!ext_freq_in_range(freq_hz, demod)) {
                    return ESP_ERR_INVALID_ARG;
                }
            }
        }
    }

    esp_err_t perr = clear_polar_if_disallowed(target_band, demod, freq_hz);
    if (perr != ESP_OK) {
        return perr;
    }

    int32_t pitch_hz = 0;
    int32_t rtty_shift_hz = 0;
    bool reverse = false;
    ext_get_decoder_tune_args(&pitch_hz, &reverse, &rtty_shift_hz);

    // Stop the RDS2 DSP ring before any patch/tune sequence; the background
    // task resets and restarts it for the new station.
    rds2_suspend_hw();
    esp_err_t err = tef6686_tune_hz(freq_hz, demod, pitch_hz, reverse, rtty_shift_hz);
    if (err != ESP_OK) {
        return err;
    }

    tef_status_t status = {0};
    tef_band_t live_band = target_band;
    if (read_live_status(&status) == ESP_OK) {
        live_band = status.band;
    }
    active_band_sync(live_band);

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_ext_settings.demod = demod;
    if (air_follow_step_update) {
        s_ext_settings.step_hz = air_follow_step_hz;
    }
    s_ext_freq_hz = freq_hz;
    record_band_freq_hz_locked(live_band, freq_hz);
    if (cancel_eon_ta) {
        tuner_eon_ta_cancel(&s_eon_ta);
    }
    xSemaphoreGive(s_state_mutex);

    reset_quality_history();
    sync_rds_context(live_band, freq_hz / 1000U);
    ext_reapply_filters_after_tune();
    if (sync_decoder) {
        decoder_sync_after_tune();
    }
    return ESP_OK;
}

esp_err_t tuner_controller_tune_ext_hz(uint32_t freq_hz, tef_demod_t demod)
{
    return tune_ext_hz_internal(freq_hz, demod, true, true);
}

static uint32_t align_hz_1k(uint32_t hz, uint32_t min_hz, uint32_t max_hz)
{
    uint32_t aligned = ((hz + 500U) / 1000U) * 1000U;
    if (aligned < min_hz) {
        aligned = min_hz;
    } else if (aligned > max_hz) {
        aligned = max_hz;
    }
    return aligned;
}

esp_err_t tuner_controller_set_demod(tef_demod_t demod)
{
    if (demod < TEF_DEMOD_WFM || demod > TEF_DEMOD_NFM) {
        return ESP_ERR_INVALID_ARG;
    }
    uint32_t current_hz;
    tef_band_t current_band;
    uint32_t saved_bands[TUNER_RULE_BAND_COUNT];
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    current_hz = s_ext_freq_hz;
    current_band = s_active_band;
    memcpy(saved_bands, s_band_freq_hz, sizeof(saved_bands));
    xSemaphoreGive(s_state_mutex);

    uint32_t target_hz = 0;
    if (!tuner_rule_resolve_demod_switch((int)current_band, current_hz, (int)demod,
                                         saved_bands, &target_hz)) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    return tune_ext_hz_internal(target_hz, demod, true, true);
}

static uint32_t oirt_switch_target_hz(void)
{
    uint32_t saved_hz = EXT_OIRT_DEFAULT_HZ;
    if (s_state_mutex != NULL) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        saved_hz = s_band_freq_hz[TEF_BAND_OIRT];
        xSemaphoreGive(s_state_mutex);
    }
    if (saved_hz >= 65000000U && saved_hz <= 74000000U) {
        return align_hz_1k(saved_hz, 65000000U, 74000000U);
    }
    return EXT_OIRT_DEFAULT_HZ;
}

static void read_air_switch_state(tef_demod_t *demod, uint32_t *current_hz, uint32_t *saved_hz)
{
    if (s_state_mutex != NULL) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        *demod = s_ext_settings.demod;
        *current_hz = s_ext_freq_hz;
        *saved_hz = s_band_freq_hz[TEF_BAND_AIR];
        xSemaphoreGive(s_state_mutex);
        return;
    }
    *demod = s_ext_settings.demod;
    *current_hz = s_ext_freq_hz;
    *saved_hz = s_band_freq_hz[TEF_BAND_AIR];
}

static uint32_t air_switch_target_hz(tef_demod_t demod, uint32_t current_hz, uint32_t saved_hz)
{
    uint32_t target_hz = (current_hz >= EXT_AIR_MIN_HZ && current_hz <= EXT_AIR_MAX_HZ)
        ? current_hz
        : ((saved_hz >= EXT_AIR_MIN_HZ && saved_hz <= EXT_AIR_MAX_HZ)
            ? saved_hz : EXT_AIR_DEFAULT_HZ);
    if (demod == TEF_DEMOD_SAM || demod == TEF_DEMOD_NFM) {
        target_hz = (target_hz / 10U) * 10U;
    }
    return target_hz;
}

esp_err_t tuner_controller_switch_band_ext(tef_band_t band, uint32_t *applied_freq_hz)
{
    if (time_signal_active()) {
        esp_err_t time_exit_err = time_signal_exit_and_restore();
        if (time_exit_err != ESP_OK) {
            return time_exit_err;
        }
    }
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!tuner_controller_abort_seek()) {
        return ESP_ERR_TIMEOUT;
    }
    switch (band) {
    case TEF_BAND_FM:
    case TEF_BAND_LW:
    case TEF_BAND_MW:
    case TEF_BAND_SW: {
        uint32_t applied_khz = 0;
        esp_err_t err = switch_to_band_internal(band, &applied_khz);
        if (err == ESP_OK) {
            ext_reapply_filters_after_tune();
            decoder_sync_after_tune();
            if (applied_freq_hz) {
                *applied_freq_hz = applied_khz * 1000U;
            }
        }
        return err;
    }
    case TEF_BAND_OIRT: {
        uint32_t target_hz = oirt_switch_target_hz();
        esp_err_t err = tuner_controller_tune_ext_hz(target_hz, TEF_DEMOD_WFM);
        if (err == ESP_OK && applied_freq_hz) {
            *applied_freq_hz = target_hz;
        }
        return err;
    }
    case TEF_BAND_AIR: {
        tef_demod_t demod;
        uint32_t current_hz;
        uint32_t saved_hz;
        read_air_switch_state(&demod, &current_hz, &saved_hz);
        if (demod != TEF_DEMOD_AM && demod != TEF_DEMOD_SAM &&
            demod != TEF_DEMOD_NFM) {
            demod = TEF_DEMOD_AM;
        }
        uint32_t target_hz = air_switch_target_hz(demod, current_hz, saved_hz);
        esp_err_t err = tuner_controller_tune_ext_hz(target_hz, demod);
        if (err == ESP_OK && applied_freq_hz) {
            *applied_freq_hz = target_hz;
        }
        return err;
    }
    default:
        return ESP_ERR_INVALID_ARG;
    }
}

esp_err_t tuner_controller_switch_band_ext_demod(tef_band_t band, tef_demod_t demod,
                                                 uint32_t *applied_freq_hz)
{
    if (demod < TEF_DEMOD_WFM || demod > TEF_DEMOD_NFM) {
        return ESP_ERR_INVALID_ARG;
    }
    if (time_signal_active()) {
        esp_err_t time_exit_err = time_signal_exit_and_restore();
        if (time_exit_err != ESP_OK) {
            return time_exit_err;
        }
    }
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!tuner_controller_abort_seek()) {
        return ESP_ERR_TIMEOUT;
    }
    switch (band) {
    case TEF_BAND_FM:
    case TEF_BAND_LW:
    case TEF_BAND_MW:
    case TEF_BAND_SW: {
        const band_profile_t *profile = band_profile_for(band);
        if (profile == NULL) {
            return ESP_ERR_INVALID_ARG;
        }
        uint32_t target_hz = resolve_legacy_switch_freq_khz(profile, band) * 1000U;
        esp_err_t err = tuner_controller_tune_ext_hz(target_hz, demod);
        if (err == ESP_OK && applied_freq_hz) {
            *applied_freq_hz = target_hz;
        }
        return err;
    }
    case TEF_BAND_OIRT: {
        uint32_t target_hz = oirt_switch_target_hz();
        esp_err_t err = tuner_controller_tune_ext_hz(target_hz, demod);
        if (err == ESP_OK && applied_freq_hz) {
            *applied_freq_hz = target_hz;
        }
        return err;
    }
    case TEF_BAND_AIR: {
        tef_demod_t current_demod;
        uint32_t current_hz;
        uint32_t saved_hz;
        read_air_switch_state(&current_demod, &current_hz, &saved_hz);
        (void)current_demod;
        uint32_t target_hz = air_switch_target_hz(demod, current_hz, saved_hz);
        esp_err_t err = tuner_controller_tune_ext_hz(target_hz, demod);
        if (err == ESP_OK && applied_freq_hz) {
            *applied_freq_hz = target_hz;
        }
        return err;
    }
    default:
        return ESP_ERR_INVALID_ARG;
    }
}

esp_err_t tuner_controller_set_am_filter(uint8_t choice)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (choice > TEF6686_AM_FILTER_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err;
    if (choice == 0) {
        uint16_t bw;
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        bw = s_xdr_settings.am_bandwidth_khz;
        xSemaphoreGive(s_state_mutex);
        if (bw == 0) {
            bw = AM_DEFAULT_BANDWIDTH_KHZ;
        }
        err = tef6686_set_bandwidth_am(bw);
    } else {
        err = tef6686_set_am_filter(choice);
    }
    if (err == ESP_OK) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_ext_settings.am_filter = choice;
        bw_mem_record_am_locked(s_active_band, s_ext_settings.demod, choice);
        xSemaphoreGive(s_state_mutex);
    }
    return err;
}

esp_err_t tuner_controller_set_fm_custom_bw(uint16_t bw_khz)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!tuner_rule_fm_custom_bw_khz_valid(bw_khz)) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err;
    if (bw_khz == 0) {
        uint16_t legacy_bw;
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        legacy_bw = s_xdr_settings.fm_bandwidth_khz;
        xSemaphoreGive(s_state_mutex);
        tuner_fm_bw_plan_t plan = tuner_rule_plan_fm_bw_restore(0U, legacy_bw);
        if (plan.action == TUNER_FM_BW_ACTION_FIXED) {
            err = tef6686_set_bandwidth_fm(plan.bw_khz);
        } else {
            err = tef6686_set_bandwidth_fm_auto();
        }
    } else {
        err = tef6686_set_fm_filter_custom(bw_khz);
    }
    if (err == ESP_OK) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_ext_settings.fm_custom_bw_khz = bw_khz;
        bw_mem_record_fm_locked(s_active_band, s_ext_settings.demod, bw_khz);
        xSemaphoreGive(s_state_mutex);
    }
    return err;
}

esp_err_t tuner_controller_set_step_hz(uint32_t step_hz)
{
    tef_demod_t demod;
    tef_band_t band;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    demod = s_ext_settings.demod;
    band = s_active_band;
    xSemaphoreGive(s_state_mutex);

    bool valid = false;
    if (step_hz == 0) {
        valid = true;
    } else if (step_hz == 1000U && demod == TEF_DEMOD_WFM &&
               (band == TEF_BAND_FM || band == TEF_BAND_OIRT)) {
        valid = true;
    } else if ((step_hz == 8330U || step_hz == 8333U) && band == TEF_BAND_AIR) {
        valid = true;
    } else if ((step_hz == 10U || step_hz == 100U) && ext_demod_is_ssb_family(demod)) {
        valid = true;
    }
    if (!valid) {
        return ESP_ERR_INVALID_ARG;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_ext_settings.step_hz = step_hz;
    xSemaphoreGive(s_state_mutex);
    return ESP_OK;
}

esp_err_t tuner_controller_set_no_mute_tuning(bool no_mute)
{
    esp_err_t err = tef6686_set_mute_while_tuning(!no_mute);
    if (err == ESP_OK) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_ext_settings.no_mute_tuning = no_mute;
        xSemaphoreGive(s_state_mutex);
    }
    return err;
}

esp_err_t tuner_controller_set_ssb_agc_fast(bool fast)
{
    esp_err_t err = tef6686_set_ssb_agc_fast(fast);
    if (err == ESP_OK) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_ext_settings.ssb_agc_fast = fast;
        xSemaphoreGive(s_state_mutex);
    }
    return err;
}

esp_err_t tuner_controller_set_sam_side(uint8_t side)
{
    if (side > 2) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = tef6686_set_sam_sideband(side);
    if (err != ESP_OK) {
        return err;
    }
    uint32_t freq_hz;
    tef_demod_t demod;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_ext_settings.sam_side = side;
    freq_hz = s_ext_freq_hz;
    demod = s_ext_settings.demod;
    xSemaphoreGive(s_state_mutex);

    if (demod == TEF_DEMOD_SAM) {
        err = tune_ext_hz_internal(freq_hz, demod, true, true);
    }
    return err;
}

esp_err_t tuner_controller_set_polar_mode(uint8_t mode)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (mode > 2) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!tuner_controller_abort_seek()) {
        return ESP_ERR_TIMEOUT;
    }

    tef_capabilities_t caps = {0};
    esp_err_t err = tef6686_get_capabilities(&caps);
    if (err != ESP_OK) {
        return err;
    }

    uint32_t freq_hz;
    tef_demod_t demod;
    tef_band_t band;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    freq_hz = s_ext_freq_hz;
    demod = s_ext_settings.demod;
    band = s_active_band;
    xSemaphoreGive(s_state_mutex);

    if (mode == 0) {
        bool was_active;
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        was_active = s_polar_active;
        xSemaphoreGive(s_state_mutex);
        if (was_active) {
            err = tef6686_patch_load(TEF_PATCH_NORMAL, true);
            if (err != ESP_OK) {
                return err;
            }
        }
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_polar_active = false;
        s_polar_locked = false;
        s_ext_settings.polar_mode = 0;
        xSemaphoreGive(s_state_mutex);
        if (was_active) {
            err = tune_ext_hz_internal(freq_hz, demod, true, true);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "retune after polar off failed: %s", esp_err_to_name(err));
            }
        }
        return ESP_OK;
    }

    if (!caps.supports_polar_stereo) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (demod != TEF_DEMOD_WFM) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!tuner_rule_polar_allowed(caps.supports_polar_stereo,
                                  caps.polar_stereo_oirt_only,
                                  caps.polar_stereo_max_khz,
                                  (int)band,
                                  (int)demod,
                                  freq_hz)) {
        return ESP_ERR_NOT_SUPPORTED;
    }

    rds2_suspend_hw();
    err = tef6686_patch_load(TEF_PATCH_POLAR, true);
    if (err != ESP_OK) {
        return err;
    }
    int32_t pitch_hz = 0;
    int32_t rtty_shift_hz = 0;
    bool reverse = false;
    ext_get_decoder_tune_args(&pitch_hz, &reverse, &rtty_shift_hz);
    err = tef6686_tune_hz(freq_hz, TEF_DEMOD_WFM, pitch_hz, reverse, rtty_shift_hz);
    if (err == ESP_OK) {
        err = tef6686_polar_start(mode == 2);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "polar start failed (%s); restoring normal patch", esp_err_to_name(err));
        (void)tef6686_patch_load(TEF_PATCH_NORMAL, true);
        (void)tef6686_tune_hz(freq_hz, demod, pitch_hz, reverse, rtty_shift_hz);
        return err;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_ext_settings.polar_mode = mode;
    s_polar_active = true;
    s_polar_locked = false;
    xSemaphoreGive(s_state_mutex);
    return ESP_OK;
}

esp_err_t tuner_controller_set_fmsi(bool enabled)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (enabled && !tef6686_fmsi_supported()) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    esp_err_t err = tef6686_set_fmsi(enabled);
    if (err != ESP_OK) {
        return err;
    }
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_fmsi_enabled = enabled;
        xSemaphoreGive(s_state_mutex);
    } else {
        s_fmsi_enabled = enabled;
    }
    return ESP_OK;
}

bool tuner_controller_get_fmsi(void)
{
    if (!tef6686_fmsi_supported()) {
        return false;
    }
    if (!s_state_mutex) {
        return s_fmsi_enabled;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    bool enabled = s_fmsi_enabled;
    xSemaphoreGive(s_state_mutex);
    return enabled;
}

esp_err_t tuner_controller_set_cw_narrow(bool enabled)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    tef_demod_t demod = TEF_DEMOD_WFM;
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        demod = s_ext_settings.demod;
        xSemaphoreGive(s_state_mutex);
    }
    if (demod == TEF_DEMOD_CW) {
        esp_err_t err = tef6686_set_cw_narrow(enabled);
        if (err != ESP_OK) {
            return err;
        }
    }
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_cw_narrow = enabled;
        xSemaphoreGive(s_state_mutex);
    } else {
        s_cw_narrow = enabled;
    }
    return ESP_OK;
}

bool tuner_controller_get_cw_narrow(void)
{
    if (!s_state_mutex) {
        return s_cw_narrow;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    bool enabled = s_cw_narrow;
    xSemaphoreGive(s_state_mutex);
    return enabled;
}

esp_err_t tuner_controller_set_am_nr(bool enabled)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = tef6686_set_am_nr(enabled);
    if (err != ESP_OK) {
        return err;
    }
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_am_nr_enabled = enabled;
        xSemaphoreGive(s_state_mutex);
    } else {
        s_am_nr_enabled = enabled;
    }
    return ESP_OK;
}

bool tuner_controller_get_am_nr(void)
{
    if (!s_state_mutex) {
        return s_am_nr_enabled;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    bool enabled = s_am_nr_enabled;
    xSemaphoreGive(s_state_mutex);
    return enabled;
}

esp_err_t tuner_controller_set_am_nb(uint16_t start)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (start != 0U && (start < 50U || start > 150U)) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = tef6686_set_am_noise_blanker(start);
    if (err != ESP_OK) {
        return err;
    }
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_am_nb_start = start;
        xSemaphoreGive(s_state_mutex);
    } else {
        s_am_nb_start = start;
    }
    return ESP_OK;
}

uint16_t tuner_controller_get_am_nb(void)
{
    if (!s_state_mutex) {
        return s_am_nb_start;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    uint16_t val = s_am_nb_start;
    xSemaphoreGive(s_state_mutex);
    return val;
}

esp_err_t tuner_controller_set_am_cochannel(uint16_t start, uint8_t level)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (start != 0U && (start < 50U || start > 150U)) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t cnt = (level >= 1U && level <= 15U) ? level : 3U;
    esp_err_t err = tef6686_set_am_cochannel(start, cnt);
    if (err != ESP_OK) {
        return err;
    }
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_am_cochannel_start = start;
        s_am_cochannel_level = cnt;
        xSemaphoreGive(s_state_mutex);
    } else {
        s_am_cochannel_start = start;
        s_am_cochannel_level = cnt;
    }
    return ESP_OK;
}

uint16_t tuner_controller_get_am_cochannel(void)
{
    if (!s_state_mutex) {
        return s_am_cochannel_start;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    uint16_t val = s_am_cochannel_start;
    xSemaphoreGive(s_state_mutex);
    return val;
}

esp_err_t tuner_controller_set_rds_mode(tuner_rds_mode_t mode)
{
    if (raw_mode_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (mode > TUNER_RDS_MODE_RAW_DX) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = tef6686_set_rds_raw_mode(mode == TUNER_RDS_MODE_RAW_DX,
                                             mode == TUNER_RDS_MODE_FAST);
    if (err != ESP_OK) {
        return err;
    }
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_rds_mode = mode;
        tuner_rds_decoder_set_mode(&s_rds_decoder, mode);
        xSemaphoreGive(s_state_mutex);
    } else {
        s_rds_mode = mode;
        tuner_rds_decoder_set_mode(&s_rds_decoder, mode);
    }
    return ESP_OK;
}

tuner_rds_mode_t tuner_controller_get_rds_mode(void)
{
    if (!s_state_mutex) {
        return s_rds_mode;
    }
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    tuner_rds_mode_t mode = s_rds_mode;
    xSemaphoreGive(s_state_mutex);
    return mode;
}

esp_err_t tuner_controller_apply_ext_settings(const tuner_ext_settings_t *settings, bool apply_demod)
{
    if (!settings) {
        return ESP_ERR_INVALID_ARG;
    }
    // Seed session-only filter memory from the loaded defaults; never persisted.
    uint8_t seed_am = settings->am_filter <= TEF6686_AM_FILTER_COUNT
        ? settings->am_filter : 0;
    uint8_t seed_fm = 0;
    if (settings->fm_custom_bw_khz == 28 || settings->fm_custom_bw_khz == 32 ||
        settings->fm_custom_bw_khz == 36 || settings->fm_custom_bw_khz == 42 ||
        settings->fm_custom_bw_khz == 48) {
        seed_fm = (uint8_t)settings->fm_custom_bw_khz;
    }
    if (!raw_mode_active()) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        bw_mem_seed_locked(seed_am, seed_fm);
        xSemaphoreGive(s_state_mutex);
    }

    esp_err_t first_err = ESP_OK;
    esp_err_t err;

    if (apply_demod) {
        tef_demod_t current;
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        current = s_ext_settings.demod;
        xSemaphoreGive(s_state_mutex);
        if (settings->demod != current) {
            err = tuner_controller_set_demod(settings->demod);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "apply ext demod %s failed: %s",
                         tuner_demod_name(settings->demod), esp_err_to_name(err));
                if (first_err == ESP_OK) {
                    first_err = err;
                }
            }
        }
    }

    if (settings->am_filter >= 1 && settings->am_filter <= TEF6686_AM_FILTER_COUNT) {
        err = tuner_controller_set_am_filter(settings->am_filter);
        if (err != ESP_OK && first_err == ESP_OK) first_err = err;
    }
    if (settings->fm_custom_bw_khz != 0) {
        err = tuner_controller_set_fm_custom_bw(settings->fm_custom_bw_khz);
        if (err != ESP_OK && first_err == ESP_OK) first_err = err;
    }
    err = tuner_controller_set_step_hz(settings->step_hz);
    if (err != ESP_OK) {
        // Step depends on the current mode/band; an old persisted step that
        // no longer fits is dropped instead of failing the whole apply.
        ESP_LOGW(TAG, "apply ext step %" PRIu32 " rejected; clearing", settings->step_hz);
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_ext_settings.step_hz = 0;
        xSemaphoreGive(s_state_mutex);
        err = ESP_OK;
    }
    err = tuner_controller_set_no_mute_tuning(settings->no_mute_tuning);
    if (err != ESP_OK && first_err == ESP_OK) first_err = err;
    err = tuner_controller_set_ssb_agc_fast(settings->ssb_agc_fast);
    if (err != ESP_OK && first_err == ESP_OK) first_err = err;
    err = tuner_controller_set_sam_side(settings->sam_side);
    if (err != ESP_OK && first_err == ESP_OK) first_err = err;
    if (settings->polar_mode != 0) {
        err = tuner_controller_set_polar_mode(settings->polar_mode);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "apply ext polar mode %u failed: %s",
                     (unsigned)settings->polar_mode, esp_err_to_name(err));
            if (first_err == ESP_OK) first_err = err;
        }
    } else {
        tuner_ext_state_t ext_state;
        tuner_controller_get_ext_state(&ext_state);
        if (ext_state.polar_active) {
            err = tuner_controller_set_polar_mode(0);
            if (err != ESP_OK && first_err == ESP_OK) first_err = err;
        }
    }
    return first_err;
}

// ---- Parallel raw modes: IQ and DISC (session-only) --------------------

static bool raw_mode_active(void)
{
    return s_iq_active || s_disc_active;
}

static void restore_saved_state(raw_saved_state_t *saved_ptr)
{
    if (!saved_ptr || !saved_ptr->valid) {
        return;
    }
    raw_saved_state_t saved = *saved_ptr;
    saved_ptr->valid = false;

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_ext_settings = saved.ext_settings;
    s_xdr_settings = saved.xdr_settings;
    s_ext_freq_hz = saved.freq_hz;
    s_squelch_muted = false;
    s_effective_mute_known = false;
    xSemaphoreGive(s_state_mutex);
    active_band_sync(saved.band);

    esp_err_t err = tune_ext_hz_internal(saved.freq_hz, saved.ext_settings.demod, false, true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "restore retune %" PRIu32 " Hz (%s) failed: %s",
                 saved.freq_hz, tuner_demod_name(saved.ext_settings.demod),
                 esp_err_to_name(err));
    }

    // Restore the legacy stock bandwidth only when no custom filter owns it.
    if (saved.ext_settings.demod == TEF_DEMOD_WFM) {
        if (saved.ext_settings.fm_custom_bw_khz == 0) {
            err = saved.xdr_settings.fm_bandwidth_khz == 0
                ? tef6686_set_bandwidth_fm_auto()
                : tef6686_set_bandwidth_fm(saved.xdr_settings.fm_bandwidth_khz);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "restore FM bandwidth failed: %s", esp_err_to_name(err));
            }
        }
    } else if (saved.ext_settings.am_filter == 0) {
        uint16_t bw = saved.xdr_settings.am_bandwidth_khz;
        if (bw == 0) {
            bw = AM_DEFAULT_BANDWIDTH_KHZ;
        }
        err = tef6686_set_bandwidth_am(bw);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "restore AM bandwidth failed: %s", esp_err_to_name(err));
        }
    }
    ext_reapply_filters_after_tune();

    (void)tuner_controller_set_deemphasis(saved.xdr_settings.deemphasis_us);
    (void)tuner_controller_set_softmute_fm(saved.xdr_settings.softmute_fm);
    (void)tuner_controller_set_softmute_am(saved.xdr_settings.softmute_am);
    (void)tuner_controller_set_xdr_audio_mode(saved.xdr_settings.audio_mode);
    (void)tuner_controller_set_agc_index(saved.xdr_settings.agc_index);
    (void)tuner_controller_set_xdr_eq(saved.xdr_settings.ims_enabled,
                                      saved.xdr_settings.eq_enabled);
    if (tef6686_fmsi_supported()) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        bool restore_fmsi = s_fmsi_enabled;
        xSemaphoreGive(s_state_mutex);
        (void)tef6686_set_fmsi(restore_fmsi);
    }
    (void)tuner_controller_set_antenna(saved.xdr_settings.antenna_index);
    (void)refresh_squelch_state_now();
    decoder_sync_after_tune();
}

static void raw_restore_saved_state(void)
{
    restore_saved_state(&s_raw_saved);
}

// Stop decoder, leave POLAR patch and mute/flush before a raw DSP image load.
static esp_err_t raw_prepare_enter(raw_saved_state_t *saved)
{
    rds2_suspend_hw();
    decoder_stop_and_reset();
    bool polar_was_active = false;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    polar_was_active = s_polar_active;
    xSemaphoreGive(s_state_mutex);
    if (polar_was_active) {
        esp_err_t perr = tef6686_patch_load(TEF_PATCH_NORMAL, true);
        if (perr != ESP_OK) {
            return perr;
        }
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_polar_active = false;
        s_polar_locked = false;
        s_ext_settings.polar_mode = 0;
        saved->ext_settings.polar_mode = 0;
        xSemaphoreGive(s_state_mutex);
    }
    (void)tef6686_set_raw_mute(true);
    audio_flush_pipeline();
    return ESP_OK;
}

static esp_err_t raw_exit_and_restore(void)
{
    if (!raw_mode_active()) {
        audio_set_iq_mem_gain(false);
        audio_set_raw_passthrough(false);
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_iq_mode = TEF_IQ_OFF;
        s_iq_offset_hz = 0;
        s_iq_am_filter = 0;
        s_iq_draft = false;
        s_disc_profile = TUNER_DISC_PROFILE_OFF;
        xSemaphoreGive(s_state_mutex);
        return ESP_OK;
    }

    // Mute and flush first so the patch reload cannot pop.
    (void)tef6686_set_raw_mute(true);
    audio_flush_pipeline();

    const bool was_iq = s_iq_active;
    esp_err_t err = was_iq ? tef6686_iq_exit() : tef6686_disc_exit();

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_iq_active = false;
    s_iq_mode = TEF_IQ_OFF;
    s_iq_offset_hz = 0;
    s_iq_am_filter = 0;
    s_iq_draft = false;
    s_disc_active = false;
    s_disc_profile = TUNER_DISC_PROFILE_OFF;
    s_squelch_muted = false;
    s_effective_mute_known = false;
    xSemaphoreGive(s_state_mutex);

    raw_restore_saved_state();
    // Raw passthrough is disabled last so restored settings are applied first.
    // Memory-IQ gain must be cleared before leaving raw passthrough.
    audio_set_iq_mem_gain(false);
    audio_set_raw_passthrough(false);
    return err;
}

esp_err_t tuner_controller_exit_raw_mode(void)
{
    if (!s_state_mutex) {
        return ESP_ERR_INVALID_STATE;
    }
    return raw_exit_and_restore();
}

// ---- 长波授时采集会话（运行期，不持久化） -----------------------------

static bool time_signal_active(void)
{
    return s_time_active;
}

static uint32_t time_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

static void time_task_stop_wait(void)
{
    s_time_active = false;
    for (int i = 0; i < 250; i++) {
        if (!s_time_task_running && s_time_task == NULL) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}

static esp_err_t time_signal_exit_and_restore(void)
{
    if (!s_state_mutex) {
        return ESP_ERR_INVALID_STATE;
    }
    time_task_stop_wait();
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_time_station = LF_TIME_STATION_OFF;
    lf_time_decoder_init(&s_time_decoder, LF_TIME_STATION_OFF, time_now_ms());
    s_effective_mute_known = false;
    s_squelch_muted = false;
    xSemaphoreGive(s_state_mutex);
    if (s_time_saved.valid) {
        audio_flush_pipeline();
        restore_saved_state(&s_time_saved);
    }
    return ESP_OK;
}

static void time_capture_task(void *arg)
{
    (void)arg;
    s_time_task_running = true;
    TickType_t last_wake = xTaskGetTickCount();
    while (s_time_active) {
        float env = 0.0f;
        uint8_t src = 0U;
        esp_err_t err = tef6686_lf_time_read(&env, &src);
        uint32_t now_ms = time_now_ms();
        if (err == ESP_OK && s_state_mutex) {
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            lf_time_decoder_feed(&s_time_decoder, env, now_ms);
            xSemaphoreGive(s_state_mutex);
        }
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(10));
    }
    s_time_task_running = false;
    s_time_task = NULL;
    vTaskDelete(NULL);
}

esp_err_t tuner_controller_time_signal_set(lf_time_station_t station)
{
    if (!s_state_mutex) {
        return ESP_ERR_INVALID_STATE;
    }
    if (station == LF_TIME_STATION_OFF) {
        return time_signal_exit_and_restore();
    }
    if ((unsigned)station > (unsigned)LF_TIME_STATION_JJY60) {
        return ESP_ERR_INVALID_ARG;
    }

    // 切台或重进前先完整退出并恢复原调谐状态。
    if (s_time_active || s_time_saved.valid) {
        esp_err_t exit_err = time_signal_exit_and_restore();
        if (exit_err != ESP_OK) {
            return exit_err;
        }
    }
    if (raw_mode_active()) {
        esp_err_t exit_err = raw_exit_and_restore();
        if (exit_err != ESP_OK) {
            return exit_err;
        }
    }
    if (tuner_spectrum_is_sweeping()) {
        tuner_spectrum_sweep_abort_for_tune();
    }
    tuner_spectrum_stop_dsp_ring_iq();
    if (!tuner_controller_abort_seek()) {
        return ESP_ERR_TIMEOUT;
    }
    decoder_stop_and_reset();

    raw_saved_state_t saved;
    memset(&saved, 0, sizeof(saved));
    saved.valid = true;
    saved.band = s_active_band;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    saved.freq_hz = s_ext_freq_hz;
    saved.ext_settings = s_ext_settings;
    saved.xdr_settings = s_xdr_settings;
    xSemaphoreGive(s_state_mutex);
    s_time_saved = saved;

    (void)tef6686_set_mute(true);
    audio_flush_pipeline();

    const uint32_t freq_hz = lf_time_station_freq_hz(station);
    esp_err_t err = tef6686_lf_time_enter(freq_hz);
    if (err != ESP_OK) {
        restore_saved_state(&s_time_saved);
        return err;
    }

    uint32_t now_ms = time_now_ms();
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_ext_settings.demod = TEF_DEMOD_USB;
    s_ext_freq_hz = freq_hz;
    s_active_band = TEF_BAND_LW;
    s_squelch_muted = false;
    s_effective_mute_known = false;
    lf_time_decoder_init(&s_time_decoder, station, now_ms);
    s_time_station = station;
    xSemaphoreGive(s_state_mutex);

    s_time_task_running = false;
    s_time_task = NULL;
    s_time_active = true;
    if (xTaskCreate(time_capture_task, "lf_time", 4096, NULL, 2, &s_time_task) != pdPASS) {
        s_time_active = false;
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_time_station = LF_TIME_STATION_OFF;
        lf_time_decoder_init(&s_time_decoder, LF_TIME_STATION_OFF, now_ms);
        xSemaphoreGive(s_state_mutex);
        restore_saved_state(&s_time_saved);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t tuner_controller_time_signal_stop(void)
{
    return time_signal_exit_and_restore();
}

bool tuner_controller_time_signal_is_active(void)
{
    return s_time_active;
}

bool tuner_controller_time_signal_get_snapshot(lf_time_snapshot_t *out)
{
    if (!out) {
        return false;
    }
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        lf_time_decoder_get_snapshot(&s_time_decoder, out);
        xSemaphoreGive(s_state_mutex);
    } else {
        lf_time_decoder_get_snapshot(&s_time_decoder, out);
    }
    return out->station != LF_TIME_STATION_OFF;
}

esp_err_t tuner_controller_time_signal_compute_utc(uint32_t now_ms, int64_t *utc_out)
{
    if (!utc_out) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_state_mutex) {
        return ESP_ERR_INVALID_STATE;
    }
    bool locked;
    int64_t locked_utc;
    uint32_t locked_at_ms;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    locked = s_time_decoder.locked;
    locked_utc = s_time_decoder.locked_utc;
    locked_at_ms = s_time_decoder.locked_at_ms;
    xSemaphoreGive(s_state_mutex);
    if (!locked) {
        return ESP_ERR_INVALID_STATE;
    }
    int32_t elapsed_ms = (int32_t)(now_ms - locked_at_ms);
    int64_t elapsed_sec = elapsed_ms >= 0 ? (int64_t)(elapsed_ms / 1000)
                                          : -(int64_t)((-elapsed_ms) / 1000);
    *utc_out = locked_utc + elapsed_sec;
    return ESP_OK;
}

static esp_err_t iq_enter_internal(tef_iq_mode_t mode, int32_t offset_hz,
                                   uint8_t am_filter_choice, uint8_t bw_khz,
                                   bool allow_demod_switch)
{
    if (!s_state_mutex) {
        return ESP_ERR_INVALID_STATE;
    }
    if (mode == TEF_IQ_OFF || (unsigned)mode > (unsigned)TEF_IQ_MEMORY) {
        return ESP_ERR_INVALID_ARG;
    }
    if (am_filter_choice > TEF6686_AM_FILTER_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    if (bw_khz != 0 && bw_khz != 12 && bw_khz != 17) {
        return ESP_ERR_INVALID_ARG;
    }
    if (time_signal_active()) {
        esp_err_t time_exit_err = time_signal_exit_and_restore();
        if (time_exit_err != ESP_OK) {
            return time_exit_err;
        }
    }
    if (s_seeking) {
        return ESP_ERR_INVALID_STATE;
    }
    if (tuner_spectrum_is_sweeping()) {
        tuner_spectrum_sweep_stop();
    }

    uint8_t choice = am_filter_choice;
    uint8_t bw = 0;
    if (mode == TEF_IQ_MEMORY) {
        // Continuous memory IQ bypasses the detector and has no AM filter row.
        choice = 0;
        bw = 0;
    } else if (bw_khz != 0) {
        bw = bw_khz;
        choice = (bw == 17) ? 14 : 13;
    } else if (choice == 0) {
        choice = 13;
        bw = 12;
    } else {
        bw = (choice == 14) ? 17 : 12;
    }

    const bool reenter_active_iq = s_iq_active;
    if (s_iq_active) {
        if (s_iq_mode == mode && s_iq_offset_hz == offset_hz &&
            s_iq_am_filter == choice && s_iq_bw_khz == bw) {
            return ESP_OK;
        }
    }

    const audio_profile_config_t *profile = audio_profile_get_active();
    if (mode == TEF_IQ_ZERO_IF && profile &&
        profile->id == AUDIO_INPUT_PROFILE_EXTERNAL_I2S) {
        ESP_LOGW(TAG, "IQ zero_if rejected: analog profile %s blocks DC",
                 profile->name);
        return ESP_ERR_NOT_SUPPORTED;
    }

    tef_capabilities_t caps = {0};
    esp_err_t err = tef6686_get_capabilities(&caps);
    if (err != ESP_OK) {
        return err;
    }
    if (!caps.supports_iq) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    tef_iq_caps_t iq_caps;
    err = tef6686_iq_get_caps((uint16_t)caps.patch_version, &iq_caps);
    if (err != ESP_OK) {
        return err;
    }
    if ((iq_caps.supported_modes_mask & TEF_IQ_MODE_BIT(mode)) == 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (mode == TEF_IQ_LOWIF12) {
        if (offset_hz != TEF6686_IQ_LOWIF12_OFFSET_HZ) {
            return ESP_ERR_INVALID_ARG;
        }
    } else if (mode == TEF_IQ_STEREO_OFFSET) {
        bool offset_ok = false;
        for (uint8_t i = 0; i < iq_caps.offset_choice_count; i++) {
            if (iq_caps.offset_choices_hz[i] == offset_hz) {
                offset_ok = true;
                break;
            }
        }
        if (!offset_ok) {
            return ESP_ERR_INVALID_ARG;
        }
    } else if (offset_hz != 0) {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_iq_active || s_disc_active) {
        esp_err_t exit_err = raw_exit_and_restore();
        if (exit_err != ESP_OK) {
            return exit_err;
        }
    }

    raw_saved_state_t saved;
    memset(&saved, 0, sizeof(saved));
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    bool band_am = band_is_am(s_active_band);
    bool plain_am = band_am && s_ext_settings.demod == TEF_DEMOD_AM;
    saved.valid = true;
    saved.band = s_active_band;
    saved.freq_hz = s_ext_freq_hz;
    saved.ext_settings = s_ext_settings;
    saved.xdr_settings = s_xdr_settings;
    bool memory_mode = (mode == TEF_IQ_MEMORY);
    bool memory_blocked = memory_mode &&
        (s_active_band == TEF_BAND_FM || s_active_band == TEF_BAND_OIRT ||
         s_ext_settings.demod == TEF_DEMOD_WFM);
    xSemaphoreGive(s_state_mutex);
    if (memory_blocked) {
        ESP_LOGW(TAG, "Memory IQ is not available on FM/WFM paths");
        return ESP_ERR_INVALID_STATE;
    }
    if (!memory_mode) {
        if (!band_am) {
            ESP_LOGW(TAG, "IQ requires LW/MW/SW band");
            return ESP_ERR_INVALID_STATE;
        }
        if (!plain_am && !allow_demod_switch && !reenter_active_iq) {
            ESP_LOGW(TAG, "IQ requires plain AM demod on LW/MW/SW");
            return ESP_ERR_INVALID_STATE;
        }
    }

    err = raw_prepare_enter(&saved);
    if (err != ESP_OK) {
        return err;
    }
    s_raw_saved = saved;

    if (!plain_am && !memory_mode) {
        // Plain AM requires 1 kHz alignment; keep original saved.freq_hz for restore.
        uint32_t am_freq_hz = ((saved.freq_hz + 500U) / 1000U) * 1000U;
        err = tune_ext_hz_internal(am_freq_hz, TEF_DEMOD_AM, false, true);
        if (err != ESP_OK) {
            raw_restore_saved_state();
            return err;
        }
    }

    // Re-mute/flush after any helper tuning so the DSP image load starts clean.
    (void)tef6686_set_raw_mute(true);
    audio_flush_pipeline();

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_iq_active = true;
    s_iq_mode = mode;
    s_iq_offset_hz = offset_hz;
    s_iq_am_filter = choice;
    s_iq_bw_khz = bw;
    s_iq_draft = false;
    s_squelch_muted = false;
    xSemaphoreGive(s_state_mutex);

    err = tef6686_iq_enter(mode, offset_hz, choice);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "IQ enter failed: %s; restoring saved state", esp_err_to_name(err));
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_iq_active = false;
        s_iq_mode = TEF_IQ_OFF;
        s_iq_offset_hz = 0;
        s_iq_am_filter = 0;
        s_iq_draft = false;
        xSemaphoreGive(s_state_mutex);
        audio_set_iq_mem_gain(false);
        audio_set_raw_passthrough(false);
        raw_restore_saved_state();
        return err;
    }

    tef_iq_status_t status = {0};
    (void)tef6686_iq_get_status(&status);
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_iq_draft = status.draft;
    s_iq_pref_mode = mode;
    s_iq_pref_offset_hz = offset_hz;
    s_iq_pref_bw_khz = bw;
    xSemaphoreGive(s_state_mutex);

    audio_set_raw_passthrough(true);
    // Only TEF_IQ_MEMORY needs the fixed x256 gain; all other IQ modes stay 1x.
    audio_set_iq_mem_gain(mode == TEF_IQ_MEMORY);
    ESP_LOGI(TAG, "IQ mode %s active (offset=%" PRId32 " Hz, bw=%u kHz, experimental=%d)",
             tef6686_iq_mode_name(mode), offset_hz, (unsigned)bw,
             status.draft ? 1 : 0);
    return ESP_OK;
}

esp_err_t tuner_controller_set_iq_mode_bw(tef_iq_mode_t mode, int32_t offset_hz,
                                          uint8_t am_filter_choice, uint8_t bw_khz)
{
    if (!s_state_mutex) {
        return ESP_ERR_INVALID_STATE;
    }
    if (mode == TEF_IQ_OFF) {
        if (s_iq_active) {
            return raw_exit_and_restore();
        }
        return ESP_OK;
    }
    return iq_enter_internal(mode, offset_hz, am_filter_choice, bw_khz, false);
}

esp_err_t tuner_controller_enter_iq_mode_bw(tef_iq_mode_t mode, int32_t offset_hz,
                                            uint8_t am_filter_choice, uint8_t bw_khz)
{
    if (!s_state_mutex) {
        return ESP_ERR_INVALID_STATE;
    }
    if (mode == TEF_IQ_OFF) {
        if (s_iq_active) {
            return raw_exit_and_restore();
        }
        return ESP_OK;
    }
    return iq_enter_internal(mode, offset_hz, am_filter_choice, bw_khz, true);
}

esp_err_t tuner_controller_set_iq_mode(tef_iq_mode_t mode, int32_t offset_hz,
                                       uint8_t am_filter_choice)
{
    return tuner_controller_set_iq_mode_bw(mode, offset_hz, am_filter_choice, 0);
}

esp_err_t tuner_controller_enter_iq_preferred(uint8_t bw_khz)
{
    if (!s_state_mutex) {
        return ESP_ERR_INVALID_STATE;
    }
    if (bw_khz != 0 && bw_khz != 12 && bw_khz != 17) {
        return ESP_ERR_INVALID_ARG;
    }
    const uint8_t target_bw = bw_khz ? bw_khz : s_iq_pref_bw_khz;
    if (s_iq_active && s_iq_mode == s_iq_pref_mode &&
        s_iq_offset_hz == s_iq_pref_offset_hz && s_iq_bw_khz == target_bw) {
        return ESP_OK;
    }
    return iq_enter_internal(s_iq_pref_mode, s_iq_pref_offset_hz, 0,
                             target_bw, true);
}

esp_err_t tuner_controller_set_iq_bw_preference(uint8_t bw_khz)
{
    if (!s_state_mutex) {
        return ESP_ERR_INVALID_STATE;
    }
    if (bw_khz != 12 && bw_khz != 17) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_iq_active) {
        return iq_enter_internal(s_iq_mode, s_iq_offset_hz, 0, bw_khz, true);
    }
    s_iq_pref_bw_khz = bw_khz;
    s_iq_bw_khz = bw_khz;
    return ESP_OK;
}

static esp_err_t disc_driver_enter(tuner_disc_profile_t profile)
{
    const audio_profile_config_t *audio_profile = audio_profile_get_active();
    if (audio_profile && audio_profile->id == AUDIO_INPUT_PROFILE_EXTERNAL_I2S) {
        ESP_LOGW(TAG, "DISC on analog profile %s: coupling caps may attenuate "
                 "low-frequency 4FSK; prefer tef-digital-i2s", audio_profile->name);
    }
    switch (profile) {
    case TUNER_DISC_PROFILE_NFM12:
        return tef6686_disc_enter(false, 13U);
    case TUNER_DISC_PROFILE_NFM17:
        return tef6686_disc_enter(false, 14U);
    case TUNER_DISC_PROFILE_FM28:
        return tef6686_disc_enter(true, 0U);
    case TUNER_DISC_PROFILE_FM32:
    case TUNER_DISC_PROFILE_FM36:
    case TUNER_DISC_PROFILE_FM42:
    case TUNER_DISC_PROFILE_FM48: {
        const uint16_t bw = profile == TUNER_DISC_PROFILE_FM32 ? 32U :
                            profile == TUNER_DISC_PROFILE_FM36 ? 36U :
                            profile == TUNER_DISC_PROFILE_FM42 ? 42U : 48U;
        esp_err_t err = tef6686_disc_enter(true, 0U);
        if (err != ESP_OK) {
            return err;
        }
        err = tef6686_disc_set_fm_bw(bw);
        if (err != ESP_OK) {
            (void)tef6686_disc_exit();
        }
        return err;
    }
    default:
        return ESP_ERR_INVALID_ARG;
    }
}

static tuner_disc_profile_t disc_resolve_auto(void)
{
    tef_band_t band = s_active_band;
    uint32_t freq_hz = s_ext_freq_hz;
    if (s_state_mutex) {
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        band = s_active_band;
        freq_hz = s_ext_freq_hz;
        xSemaphoreGive(s_state_mutex);
    }
    if (band == TEF_BAND_FM || band == TEF_BAND_OIRT) {
        return TUNER_DISC_PROFILE_FM28;
    }
    if (band == TEF_BAND_AIR || band == TEF_BAND_LW ||
        band == TEF_BAND_MW || band == TEF_BAND_SW) {
        return TUNER_DISC_PROFILE_NFM17;
    }
    if (freq_hz >= EXT_AIR_MIN_HZ) {
        return TUNER_DISC_PROFILE_NFM17;
    }
    if (freq_hz >= EXT_FM_MIN_HZ) {
        return TUNER_DISC_PROFILE_FM28;
    }
    return TUNER_DISC_PROFILE_NFM17;
}

esp_err_t tuner_controller_set_disc_profile(tuner_disc_profile_t profile)
{
    if (!s_state_mutex) {
        return ESP_ERR_INVALID_STATE;
    }
    if ((unsigned)profile > (unsigned)TUNER_DISC_PROFILE_FM48) {
        return ESP_ERR_INVALID_ARG;
    }
    if (time_signal_active()) {
        esp_err_t time_exit_err = time_signal_exit_and_restore();
        if (time_exit_err != ESP_OK) {
            return time_exit_err;
        }
    }
    if (profile == TUNER_DISC_PROFILE_OFF) {
        if (!s_disc_active) {
            return ESP_OK;
        }
        return raw_exit_and_restore();
    }
    if (profile == TUNER_DISC_PROFILE_AUTO) {
        profile = disc_resolve_auto();
    }
    if (s_disc_active && s_disc_profile == profile) {
        return ESP_OK;
    }
    if (s_seeking) {
        return ESP_ERR_INVALID_STATE;
    }
    if (tuner_spectrum_is_sweeping()) {
        tuner_spectrum_sweep_stop();
    }
    {
        bool fm_path = (profile == TUNER_DISC_PROFILE_FM28 ||
                        profile == TUNER_DISC_PROFILE_FM32 ||
                        profile == TUNER_DISC_PROFILE_FM36 ||
                        profile == TUNER_DISC_PROFILE_FM42 ||
                        profile == TUNER_DISC_PROFILE_FM48);
        uint32_t freq_hz;
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        freq_hz = s_ext_freq_hz;
        xSemaphoreGive(s_state_mutex);
        bool valid;
        if (fm_path) {
            valid = freq_hz >= EXT_FM_MIN_HZ && freq_hz <= EXT_FM_MAX_HZ &&
                    (freq_hz % 1000U) == 0;
        } else {
            bool air = freq_hz >= EXT_AIR_MIN_HZ && freq_hz <= EXT_AIR_MAX_HZ;
            bool am = freq_hz >= EXT_AM_MIN_HZ && freq_hz <= EXT_AM_MAX_HZ;
            valid = (air || am) && (air || (freq_hz % 10U) == 0);
        }
        if (!valid) {
            ESP_LOGW(TAG, "DISC profile %s not valid for %" PRIu32 " Hz",
                     tuner_disc_profile_name(profile), freq_hz);
            return ESP_ERR_INVALID_ARG;
        }
    }
    if (s_iq_active) {
        esp_err_t exit_err = raw_exit_and_restore();
        if (exit_err != ESP_OK) {
            return exit_err;
        }
    }

    if (s_disc_active) {
        // Hot profile switch inside DISC: keep the saved pre-DISC state.
        (void)tef6686_set_raw_mute(true);
        audio_flush_pipeline();
        esp_err_t exit_err = tef6686_disc_exit();
        if (exit_err != ESP_OK) {
            ESP_LOGE(TAG, "DISC profile switch exit failed: %s", esp_err_to_name(exit_err));
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            s_disc_active = false;
            s_disc_profile = TUNER_DISC_PROFILE_OFF;
            xSemaphoreGive(s_state_mutex);
            raw_restore_saved_state();
            audio_set_iq_mem_gain(false);
            audio_set_raw_passthrough(false);
            return exit_err;
        }
        (void)tef6686_set_raw_mute(true);
        esp_err_t err = disc_driver_enter(profile);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "DISC profile %s enter failed: %s; restoring saved state",
                     tuner_disc_profile_name(profile), esp_err_to_name(err));
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            s_disc_active = false;
            s_disc_profile = TUNER_DISC_PROFILE_OFF;
            xSemaphoreGive(s_state_mutex);
            raw_restore_saved_state();
            audio_set_iq_mem_gain(false);
            audio_set_raw_passthrough(false);
            return err;
        }
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_disc_active = true;
        s_disc_profile = profile;
        s_squelch_muted = false;
        xSemaphoreGive(s_state_mutex);
        ESP_LOGI(TAG, "DISC profile switched to %s", tuner_disc_profile_name(profile));
        return ESP_OK;
    }

    raw_saved_state_t saved;
    memset(&saved, 0, sizeof(saved));
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    saved.valid = true;
    saved.band = s_active_band;
    saved.freq_hz = s_ext_freq_hz;
    saved.ext_settings = s_ext_settings;
    saved.xdr_settings = s_xdr_settings;
    xSemaphoreGive(s_state_mutex);

    esp_err_t err = raw_prepare_enter(&saved);
    if (err != ESP_OK) {
        return err;
    }
    s_raw_saved = saved;

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_disc_active = true;
    s_disc_profile = profile;
    s_squelch_muted = false;
    xSemaphoreGive(s_state_mutex);

    err = disc_driver_enter(profile);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "DISC %s enter failed: %s; restoring saved state",
                 tuner_disc_profile_name(profile), esp_err_to_name(err));
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_disc_active = false;
        s_disc_profile = TUNER_DISC_PROFILE_OFF;
        xSemaphoreGive(s_state_mutex);
        audio_set_iq_mem_gain(false);
        audio_set_raw_passthrough(false);
        raw_restore_saved_state();
        return err;
    }

    audio_set_raw_passthrough(true);
    audio_set_iq_mem_gain(false);
    ESP_LOGI(TAG, "DISC active profile=%s", tuner_disc_profile_name(profile));
    return ESP_OK;
}
