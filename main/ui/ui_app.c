// Thin FreeRTOS UI task gluing Layer 2 HAL (ui_display_ops_t & ui_input_ops_t),
// Layer 3 Presenter (ui_presenter), and Layer 4 Layout (ui_layout_render_band).
// Strictly panel-agnostic: NEVER includes concrete panel drivers.
#include "ui_app.h"

#include "app_settings.h"
#include "board_config.h"
#include "board_rtc.h"
#include "dx_logbook.h"
#include "eibi_sync.h"
#include "logbook_service.h"
#include "presets_store.h"
#include "storage_fs.h"
#include "tef6686.h"
#include "tef6686_xtal_config.h"
#include "tuner_controller.h"
#include "tuner_spectrum.h"
#include "version.h"
#include "ui_action.h"
#include "ui_display.h"
#include "ui_gfx.h"
#include "ui_layout.h"
#include "ui_presenter.h"
#include "ui_storage.h"
#include "wifi_manager.h"
#include "xdr_tcp.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *TAG = "ui_app";

#define UI_TASK_STACK_BYTES        7168
#define UI_TASK_PRIO               3
#define UI_INPUT_POLL_MS           20
#define UI_RENDER_INTERVAL_MS      100
#define UI_MPX_CAPTURE_INTERVAL_MS 180
#define UI_DSP_RING_IQ_INTERVAL_MS     140
#define UI_DSP_RING_IQ_WF_ROWS_MIN     32U
#define UI_BAT_SAMPLE_MS           2000
#define UI_SLEEP_MUTE_SYNC_MS      500

static TaskHandle_t s_ui_task;
static volatile bool s_ui_running;
static uint16_t *s_band_buf[2];
static uint8_t *s_dsp_ring_iq_wf_buf;
static bool s_dsp_ring_iq_wf_alloc_tried;
static tuner_dsp_ring_iq_snapshot_t *s_dsp_ring_iq_snap;
static ui_dsp_ring_iq_frame_t *s_dsp_ring_iq_frame;
static const ui_display_ops_t *s_disp;
static const ui_input_ops_t *s_input;
static bool s_last_amp_muted;
// Keep large snapshots off the UI task stack (classic ESP32 has no PSRAM).
static tuner_rds_state_t s_rds_snap;
static tuner_rds_stats_t s_rds_stats_snap;
static dx_log_entry_t s_lb_rows_snap[UI_LOGBOOK_VIEW_MAX];
static uint32_t s_eibi_cache_freq_khz;
static uint8_t s_eibi_cache_band = 0xFFU;
static int s_eibi_cache_hour = -2;
static int s_eibi_cache_min = -2;
static uint32_t s_eibi_cache_records = 0xFFFFFFFFU;
static bool s_eibi_cache_hit;
static eibi_match_t s_eibi_cache_match;
static uint32_t s_lb_last_refresh_ms;

// ---- Layer 1 backend callbacks injected into ui_presenter ------------------

static bool be_tune_freq(void *ctx, uint8_t band, uint32_t freq_khz)
{
    (void)ctx;
    tuner_ext_state_t ext;
    tuner_controller_get_ext_state(&ext);
    tef_demod_t demod = ext.settings.demod;
    if (!ui_demod_is_allowed(band, (uint8_t)demod)) {
        demod = (tef_demod_t)ui_demod_default_for_band(band);
    }
    return app_settings_tune_ext(freq_khz * 1000U, demod) == ESP_OK;
}

static bool be_tune_freq_hz(void *ctx, uint8_t band, uint8_t demod, uint32_t freq_hz)
{
    (void)ctx;
    (void)band;
    // Always route through the unified extended tuning path so patch selection,
    // full-range FM (46..327.1 MHz) / AM (5..32766 kHz), and DSP 1 kHz fine
    // offset register (X[1D03]/X[1D8E]) reset remain consistent.
    return app_settings_tune_ext(freq_hz, (tef_demod_t)demod) == ESP_OK;
}

static bool be_switch_band(void *ctx, uint8_t band)
{
    (void)ctx;
    uint32_t applied_hz = 0;
    return app_settings_switch_band_ext((tef_band_t)band, &applied_hz) == ESP_OK;
}

static bool be_set_demod(void *ctx, uint8_t demod)
{
    (void)ctx;
    return app_settings_set_ext_demod((tef_demod_t)demod) == ESP_OK;
}

static bool be_set_am_filter(void *ctx, uint8_t choice)
{
    (void)ctx;
    return app_settings_set_ext_am_filter(choice) == ESP_OK;
}

static bool be_set_fm_custom_bw(void *ctx, uint16_t bw_khz)
{
    (void)ctx;
    return app_settings_set_ext_fm_custom_bw(bw_khz) == ESP_OK;
}

static bool be_set_step_hz(void *ctx, uint32_t step_hz)
{
    (void)ctx;
    return app_settings_set_ext_step_hz(step_hz) == ESP_OK;
}

static bool be_set_no_mute_tuning(void *ctx, bool enabled)
{
    (void)ctx;
    return app_settings_set_ext_no_mute_tuning(enabled) == ESP_OK;
}

static bool be_set_ssb_agc_fast(void *ctx, bool fast)
{
    (void)ctx;
    return app_settings_set_ext_ssb_agc_fast(fast) == ESP_OK;
}

static bool be_set_sam_side(void *ctx, uint8_t side)
{
    (void)ctx;
    return app_settings_set_ext_sam_side(side) == ESP_OK;
}

static bool be_set_cw_narrow(void *ctx, bool enabled)
{
    (void)ctx;
    return app_settings_set_cw_narrow(enabled) == ESP_OK;
}

static bool be_set_am_nr(void *ctx, bool enabled)
{
    (void)ctx;
    return app_settings_set_am_nr(enabled) == ESP_OK;
}

static bool be_set_am_nb(void *ctx, uint16_t start)
{
    (void)ctx;
    return app_settings_set_am_nb(start) == ESP_OK;
}

static bool be_set_am_cochannel(void *ctx, uint16_t start)
{
    (void)ctx;
    return app_settings_set_am_cochannel(start) == ESP_OK;
}

static bool be_set_rds_mode(void *ctx, uint8_t mode)
{
    (void)ctx;
    return app_settings_set_rds_mode((tuner_rds_mode_t)mode) == ESP_OK;
}

static bool be_set_polar_mode(void *ctx, uint8_t mode)
{
    (void)ctx;
    return app_settings_set_ext_polar_mode(mode) == ESP_OK;
}

static bool be_set_fmsi(void *ctx, bool enabled)
{
    (void)ctx;
    return app_settings_set_fmsi(enabled) == ESP_OK;
}

static bool be_set_pi_squelch(void *ctx, bool enabled, const char *target_pi)
{
    (void)ctx;
    if (app_settings_set_pi_squelch(enabled) != ESP_OK) {
        return false;
    }
    return tuner_controller_set_pi_squelch(enabled, target_pi) == ESP_OK;
}

static bool be_set_long_ps_mode(void *ctx, uint8_t mode)
{
    (void)ctx;
    return app_settings_set_long_ps_mode(mode) == ESP_OK;
}

static bool be_set_raw_rt(void *ctx, bool enabled)
{
    (void)ctx;
    return app_settings_set_raw_rt(enabled) == ESP_OK;
}

static bool be_set_eon_ta_enabled(void *ctx, bool enabled)
{
    (void)ctx;
    return app_settings_set_eon_ta_enabled(enabled) == ESP_OK;
}

static bool be_eon_ta_return_now(void *ctx)
{
    (void)ctx;
    return tuner_controller_eon_ta_return_now() == ESP_OK;
}

static bool be_set_squelch(void *ctx, int16_t threshold_db)
{
    (void)ctx;
    return app_settings_set_squelch(threshold_db) == ESP_OK;
}

static bool be_set_auto_squelch(void *ctx, bool enabled)
{
    (void)ctx;
    return app_settings_set_auto_squelch(enabled) == ESP_OK;
}

static bool be_set_fixed_squelch(void *ctx, bool fixed)
{
    (void)ctx;
    return app_settings_set_fixed_squelch(fixed) == ESP_OK;
}

static bool be_set_decoder(void *ctx, uint8_t decoder_mode, uint8_t rtty_mode,
                           bool reverse, uint32_t pitch_hz)
{
    (void)ctx;
    return tuner_controller_set_decoder((cw_decoder_mode_t)decoder_mode,
                                        rtty_mode, reverse, pitch_hz) == ESP_OK;
}

static bool be_set_volume(void *ctx, uint8_t volume_pct)
{
    (void)ctx;
    return app_settings_set_volume(volume_pct) == ESP_OK;
}

static bool be_set_mute(void *ctx, bool muted)
{
    (void)ctx;
    if (app_settings_set_mute(muted) == ESP_OK) {
        if (s_disp != NULL && s_disp->set_amp_mute != NULL) {
            s_disp->set_amp_mute(muted);
        }
        s_last_amp_muted = muted;
        return true;
    }
    return false;
}

static bool be_set_forced_mono(void *ctx, bool mono)
{
    (void)ctx;
    tuner_xdr_audio_mode_t mode = mono ? TUNER_XDR_AUDIO_MODE_FORCED_MONO
                                       : TUNER_XDR_AUDIO_MODE_STEREO_AUTO;
    return app_settings_set_xdr_audio_mode(mode) == ESP_OK;
}

static bool be_set_bandwidth(void *ctx, uint8_t band, uint16_t bw_khz)
{
    (void)ctx;
    if (ui_band_is_fm_like(band)) {
        return app_settings_set_bandwidth_fm(bw_khz) == ESP_OK;
    }
    return app_settings_set_bandwidth_am(bw_khz) == ESP_OK;
}

static bool be_set_deemphasis(void *ctx, uint16_t us)
{
    (void)ctx;
    return app_settings_set_deemphasis(us) == ESP_OK;
}

static bool be_set_agc(void *ctx, uint8_t idx)
{
    (void)ctx;
    return app_settings_set_agc_index(idx) == ESP_OK;
}

static bool be_set_ims_eq(void *ctx, bool ims, bool eq)
{
    (void)ctx;
    return app_settings_set_xdr_eq(ims, eq) == ESP_OK;
}

static bool be_start_or_abort_seek(void *ctx, bool up, bool am_mode, bool *started_out)
{
    (void)ctx;
    if (tuner_controller_is_seeking()) {
        (void)tuner_controller_abort_seek();
        if (started_out != NULL) *started_out = false;
        return true;
    }
    bool ok = (app_settings_start_seek(up, am_mode) == ESP_OK);
    if (started_out != NULL) *started_out = ok;
    return ok;
}

static bool be_sweep_start(void *ctx, uint8_t band)
{
    (void)ctx;
    return tuner_spectrum_sweep_start((tef_band_t)band, 0, 0, 0) == ESP_OK;
}

static bool be_sweep_start_range(void *ctx, uint8_t band, uint32_t start_khz,
                                 uint32_t end_khz, uint32_t step_khz)
{
    (void)ctx;
    return tuner_spectrum_sweep_start((tef_band_t)band, start_khz, end_khz, step_khz) == ESP_OK;
}

static void be_sweep_stop(void *ctx, bool for_tune)
{
    (void)ctx;
    if (for_tune) {
        tuner_spectrum_sweep_abort_for_tune();
    } else if (tuner_spectrum_is_sweeping()) {
        tuner_spectrum_sweep_stop();
    }
}

static bool be_save_cfg(void *ctx, const ui_display_cfg_t *cfg)
{
    (void)ctx;
    return ui_storage_save_cfg(cfg) == ESP_OK;
}

static bool be_save_preset(void *ctx, uint8_t index, uint8_t band, uint32_t freq_khz, const char *label)
{
    (void)ctx;
    return ui_storage_save_preset(index, band, freq_khz, label) == ESP_OK;
}

static bool be_save_preset_pi(void *ctx, uint8_t index, uint8_t band, uint32_t freq_khz,
                              const char *label, const char *pi)
{
    (void)ctx;
    return ui_storage_save_preset_pi(index, band, freq_khz, label, pi) == ESP_OK;
}

static bool be_clear_preset(void *ctx, uint8_t index)
{
    (void)ctx;
    return ui_storage_clear_preset(index) == ESP_OK;
}

static bool be_set_wifi_enabled(void *ctx, bool enabled)
{
    (void)ctx;
    return wifi_manager_set_enabled(enabled, true) == ESP_OK;
}

static bool be_set_tcp_enabled(void *ctx, bool enabled)
{
    (void)ctx;
    app_device_settings_t dev;
    app_settings_get_device(&dev);
    if (enabled && dev.tcp_password[0] == '\0') {
        (void)app_settings_set_tcp_password(CONFIG_WEB_ADMIN_DEFAULT_PASSWORD);
    }
    if (app_settings_set_tcp_enabled(enabled) != ESP_OK) {
        return false;
    }
    if (enabled) {
        if (!wifi_manager_is_enabled()) {
            return false;
        }
        return xdr_tcp_start() == ESP_OK;
    }
    xdr_tcp_stop();
    return true;
}

static void be_display_set_backlight(void *ctx, uint8_t pct)
{
    (void)ctx;
    if (s_disp != NULL && s_disp->set_backlight != NULL) {
        (void)s_disp->set_backlight(pct);
    }
}

static void be_display_set_rotation(void *ctx, uint8_t rot)
{
    (void)ctx;
    if (s_disp != NULL && s_disp->set_rotation != NULL) {
        (void)s_disp->set_rotation(rot);
    }
}

static void be_display_sleep(void *ctx)
{
    (void)ctx;
    if (s_disp != NULL && s_disp->sleep != NULL) {
        (void)s_disp->sleep();
    }
}

static void be_display_wake(void *ctx, uint8_t pct)
{
    (void)ctx;
    if (s_disp != NULL && s_disp->wake != NULL) {
        (void)s_disp->wake(pct);
    }
}

static bool be_log_current(void *ctx, const char *info_override)
{
    (void)ctx;
    dx_log_result_t res = DX_LOG_ERR_IO;
    esp_err_t err = logbook_service_log_current(info_override, &res);
    s_lb_last_refresh_ms = 0U; // force refresh on next logbook view render
    return err == ESP_OK && (res == DX_LOG_OK || res == DX_LOG_DUPLICATE);
}

static bool be_clear_logbook(void *ctx)
{
    (void)ctx;
    s_lb_last_refresh_ms = 0U;
    return logbook_service_clear() == ESP_OK;
}

static bool be_set_logbook_udp(void *ctx, bool enabled)
{
    (void)ctx;
    return app_settings_set_logbook_udp(enabled) == ESP_OK;
}

static bool be_start_eibi_download(void *ctx)
{
    (void)ctx;
    return eibi_sync_start(NULL) == ESP_OK;
}

static bool be_factory_reset(void *ctx)
{
    (void)ctx;
    esp_err_t err = app_settings_reset_all();
    ui_display_cfg_t def_cfg;
    ui_storage_default_cfg(&def_cfg);
    (void)ui_storage_save_cfg(&def_cfg);
    (void)presets_store_clear_all();
    return err == ESP_OK;
}

static void be_set_tone(void *ctx, bool on, int16_t amplitude, uint16_t freq_hz)
{
    (void)ctx;
    (void)tef6686_set_wavegen(on, amplitude, freq_hz);
    if (!on) {
        // Restore hardware mute state after wavegen tone finishes.
        app_tuner_settings_t tcfg;
        app_settings_get_tuner(&tcfg);
        if (s_disp != NULL && s_disp->set_amp_mute != NULL) {
            s_disp->set_amp_mute(tcfg.muted);
        }
        s_last_amp_muted = tcfg.muted;
    }
}

static bool be_save_custom_themes(void *ctx, const ui_custom_themes_t *themes)
{
    (void)ctx;
    return ui_storage_save_custom_themes(themes) == ESP_OK;
}

static void dsp_ring_iq_free_ui_buffers(ui_vm_t *vm)
{
    if (vm != NULL) {
        vm->dsp_ring_iq.wf_packed = NULL;
        vm->dsp_ring_iq.wf_capacity = 0U;
        vm->dsp_ring_iq.wf_head = 0U;
        vm->dsp_ring_iq.wf_count = 0U;
    }
    if (s_dsp_ring_iq_wf_buf != NULL) {
        heap_caps_free(s_dsp_ring_iq_wf_buf);
        s_dsp_ring_iq_wf_buf = NULL;
    }
    s_dsp_ring_iq_wf_alloc_tried = false;
    if (s_dsp_ring_iq_snap != NULL) {
        heap_caps_free(s_dsp_ring_iq_snap);
        s_dsp_ring_iq_snap = NULL;
    }
    if (s_dsp_ring_iq_frame != NULL) {
        heap_caps_free(s_dsp_ring_iq_frame);
        s_dsp_ring_iq_frame = NULL;
    }
}

static void *ui_alloc_prefer_psram(size_t size)
{
    void *ptr = heap_caps_calloc(1, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (ptr == NULL) {
        ptr = heap_caps_calloc(1, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    return ptr;
}

static void dsp_ring_iq_ensure_ui_buffers(ui_vm_t *vm)
{
    if (s_dsp_ring_iq_snap == NULL) {
        s_dsp_ring_iq_snap = ui_alloc_prefer_psram(sizeof(tuner_dsp_ring_iq_snapshot_t));
    }
    if (s_dsp_ring_iq_frame == NULL) {
        s_dsp_ring_iq_frame = ui_alloc_prefer_psram(sizeof(ui_dsp_ring_iq_frame_t));
    }
    if (s_dsp_ring_iq_wf_buf == NULL && !s_dsp_ring_iq_wf_alloc_tried) {
        s_dsp_ring_iq_wf_alloc_tried = true;
        uint16_t rows = (uint16_t)UI_DSP_RING_IQ_WF_ROWS;
        size_t bytes = (size_t)rows * (size_t)UI_DSP_RING_IQ_WF_PACKED_BYTES;
        s_dsp_ring_iq_wf_buf = ui_alloc_prefer_psram(bytes);
        if (s_dsp_ring_iq_wf_buf == NULL) {
            rows = (uint16_t)UI_DSP_RING_IQ_WF_ROWS_MIN;
            bytes = (size_t)rows * (size_t)UI_DSP_RING_IQ_WF_PACKED_BYTES;
            s_dsp_ring_iq_wf_buf = ui_alloc_prefer_psram(bytes);
        }
        if (s_dsp_ring_iq_wf_buf == NULL) {
            ESP_LOGW(TAG, "DSP Ring IQ waterfall buffer alloc failed; running spectrum-only");
            ui_dsp_ring_iq_attach_wf_buf(vm, NULL, 0U);
        } else {
            ui_dsp_ring_iq_attach_wf_buf(vm, s_dsp_ring_iq_wf_buf, rows);
        }
    }
}

static void be_dsp_ring_iq_stop(void *ctx)
{
    (void)ctx;
    tuner_spectrum_stop_dsp_ring_iq();
}

static const ui_radio_backend_t s_backend = {
    .ctx = NULL,
    .tune_freq = be_tune_freq,
    .tune_freq_hz = be_tune_freq_hz,
    .switch_band = be_switch_band,
    .set_demod = be_set_demod,
    .set_am_filter = be_set_am_filter,
    .set_fm_custom_bw = be_set_fm_custom_bw,
    .set_step_hz = be_set_step_hz,
    .set_no_mute_tuning = be_set_no_mute_tuning,
    .set_ssb_agc_fast = be_set_ssb_agc_fast,
    .set_sam_side = be_set_sam_side,
    .set_cw_narrow = be_set_cw_narrow,
    .set_am_nr = be_set_am_nr,
    .set_am_nb = be_set_am_nb,
    .set_am_cochannel = be_set_am_cochannel,
    .set_rds_mode = be_set_rds_mode,
    .set_polar_mode = be_set_polar_mode,
    .set_fmsi = be_set_fmsi,
    .set_pi_squelch = be_set_pi_squelch,
    .set_long_ps_mode = be_set_long_ps_mode,
    .set_raw_rt = be_set_raw_rt,
    .set_eon_ta_enabled = be_set_eon_ta_enabled,
    .eon_ta_return_now = be_eon_ta_return_now,
    .set_squelch = be_set_squelch,
    .set_auto_squelch = be_set_auto_squelch,
    .set_fixed_squelch = be_set_fixed_squelch,
    .set_decoder = be_set_decoder,
    .set_volume = be_set_volume,
    .set_mute = be_set_mute,
    .set_forced_mono = be_set_forced_mono,
    .set_bandwidth = be_set_bandwidth,
    .set_deemphasis = be_set_deemphasis,
    .set_agc = be_set_agc,
    .set_ims_eq = be_set_ims_eq,
    .start_or_abort_seek = be_start_or_abort_seek,
    .sweep_start = be_sweep_start,
    .sweep_start_range = be_sweep_start_range,
    .sweep_stop = be_sweep_stop,
    .save_cfg = be_save_cfg,
    .save_preset = be_save_preset,
    .save_preset_pi = be_save_preset_pi,
    .clear_preset = be_clear_preset,
    .set_wifi_enabled = be_set_wifi_enabled,
    .set_tcp_enabled = be_set_tcp_enabled,
    .display_set_backlight = be_display_set_backlight,
    .display_set_rotation = be_display_set_rotation,
    .display_sleep = be_display_sleep,
    .display_wake = be_display_wake,
    .log_current = be_log_current,
    .clear_logbook = be_clear_logbook,
    .set_logbook_udp = be_set_logbook_udp,
    .start_eibi_download = be_start_eibi_download,
    .factory_reset = be_factory_reset,
    .set_tone = be_set_tone,
    .save_custom_themes = be_save_custom_themes,
    .dsp_ring_iq_stop = be_dsp_ring_iq_stop,
};

// ---- Snapshot sync & ping-pong rendering -----------------------------------

static void snapshot_shared_state(ui_vm_t *vm)
{
    tuner_state_t t = tuner_controller_get_state();
    tuner_ext_state_t ext;
    tuner_controller_get_ext_state(&ext);
    tuner_controller_get_rds_state(&s_rds_snap);
    app_tuner_settings_t tcfg;
    app_device_settings_t dcfg;
    app_settings_get_tuner(&tcfg);
    app_settings_get_device(&dcfg);
    tef_capabilities_t caps = {0};
    (void)tef6686_get_capabilities(&caps);

    vm->radio.band = (uint8_t)t.active_band;
    vm->radio.demod = (uint8_t)ext.settings.demod;
    vm->radio.freq_khz = t.status.frequency;
    vm->radio.freq_hz = (ext.freq_hz > 0U) ? ext.freq_hz : (t.status.frequency * 1000U);
    vm->radio.stereo = t.status.stereo;
    vm->radio.seeking = t.seeking;
    vm->radio.level_db10 = t.quality.level;
    vm->radio.snr_db = t.quality.snr;
    vm->radio.wam_pct = t.quality.wam;
    vm->radio.usn_pct = t.quality.usn;
    vm->radio.mod_pct = t.quality.modulation;
    vm->radio.offset_khz = t.quality.offset;
    vm->radio.deviation_khz10 = t.deviation_khz10;

    vm->radio.volume_pct = tcfg.volume;
    vm->radio.muted = tcfg.muted;
    vm->radio.forced_mono = (tcfg.audio_mode == TUNER_XDR_AUDIO_MODE_FORCED_MONO);
    vm->radio.deemphasis_us = tcfg.deemphasis_us;
    vm->radio.agc_index = tcfg.agc_index;
    vm->radio.ims_enabled = tcfg.ims_enabled;
    vm->radio.eq_enabled = tcfg.eq_enabled;
    vm->radio.fm_bw_khz = tcfg.fm_bandwidth_khz;
    vm->radio.am_bw_khz = tcfg.am_bandwidth_khz;
    vm->radio.squelch_db = tcfg.squelch_threshold_db;
    vm->radio.auto_squelch = tcfg.auto_squelch_enabled;
    vm->radio.fixed_squelch = app_settings_get_fixed_squelch();

    vm->radio.am_filter = ext.settings.am_filter;
    vm->radio.fm_custom_bw_khz = ext.settings.fm_custom_bw_khz;
    vm->radio.step_hz = ext.settings.step_hz;
    vm->radio.no_mute_tuning = ext.settings.no_mute_tuning;
    vm->radio.ssb_agc_fast = ext.settings.ssb_agc_fast;
    vm->radio.sam_side = ext.settings.sam_side;
    vm->radio.cw_narrow = ext.cw_narrow;
    vm->radio.am_nr = ext.am_nr;
    vm->radio.am_nb = ext.am_nb;
    vm->radio.am_cochannel = ext.am_cochannel;
    vm->radio.am_nr_cut_db10 = ext.am_nr_cut_db10;
    vm->radio.rds_mode = (uint8_t)ext.rds_mode;
    vm->radio.polar_mode = ext.settings.polar_mode;
    vm->radio.polar_active = ext.polar_active;
    vm->radio.polar_locked = ext.polar_locked;
    vm->radio.fmsi_supported = caps.supports_fmsi;
    vm->radio.fmsi_unlocked = caps.fmsi_unlocked;
    vm->radio.fmsi_enabled = ext.fmsi_enabled;
    vm->radio.pi_squelch_enabled = ext.pi_squelch_enabled;
    memcpy(vm->radio.pi_squelch_target, ext.pi_squelch_target, sizeof(vm->radio.pi_squelch_target));
    vm->radio.long_ps_mode = app_settings_get_long_ps_mode();
    vm->radio.raw_rt_enabled = app_settings_get_raw_rt();
    vm->radio.eon_ta_enabled = ext.eon_ta_enabled;
    vm->radio.eon_ta_switched = ext.eon_ta_switched;
    vm->radio.eon_ta_origin_khz = ext.eon_ta_origin_khz;
    vm->radio.eon_ta_target_khz = ext.eon_ta_target_khz;
    vm->radio.eon_ta_target_pi = ext.eon_ta_target_pi;
    vm->radio.eon_ta_rem_sec = ext.eon_ta_rem_sec;

    vm->radio.decoder_running = ext.decoder_running;
    vm->radio.decoder_mode = (uint8_t)ext.decoder_mode;
    vm->radio.decoder_rtty_mode = ext.decoder_rtty_mode;
    vm->radio.decoder_reverse = ext.decoder_reverse;
    vm->radio.decoder_pitch_hz = (uint16_t)(ext.decoder_pitch_hz > 0U ? ext.decoder_pitch_hz : 700U);
    if (ext.decoder_running || ui_demod_is_text_decoder(vm->radio.demod)) {
        tuner_controller_decoder_snapshot_text(vm->radio.decoder_text, sizeof(vm->radio.decoder_text));
        cw_decoder_stats_t dstats;
        if (tuner_controller_decoder_get_stats(&dstats)) {
            vm->radio.decoder_wpm = (dstats.wpm > 0.5f && dstats.wpm < 200.0f)
                                    ? (uint16_t)(dstats.wpm + 0.5f) : 0U;
            vm->radio.decoder_baud100 = (dstats.baud > 0.1f && dstats.baud < 600.0f)
                                        ? (uint16_t)(dstats.baud * 100.0f + 0.5f) : 0U;
            vm->radio.decoder_offset_hz = (int16_t)dstats.offset_hz;
        }
    } else {
        vm->radio.decoder_text[0] = '\0';
        vm->radio.decoder_wpm = 0U;
        vm->radio.decoder_baud100 = 0U;
        vm->radio.decoder_offset_hz = 0;
    }

    vm->radio.wifi_mode = (uint8_t)wifi_manager_get_mode();
    vm->radio.tcp_enabled = dcfg.tcp_enabled;
    vm->radio.tcp_running = xdr_tcp_is_running();
    vm->radio.tcp_connected = xdr_tcp_is_client_connected();
    vm->radio.antenna_index = dcfg.antenna_index;

    vm->radio.rds_synced = s_rds_snap.synced;
    vm->radio.rds_has_pi = s_rds_snap.has_pi;
    vm->radio.rds_has_ps = s_rds_snap.has_ps;
    vm->radio.rds_has_long_ps = s_rds_snap.has_long_ps;
    vm->radio.rds_has_rt = s_rds_snap.has_rt;
    vm->radio.rds_has_pty = s_rds_snap.has_pty;
    vm->radio.rds_has_ms = s_rds_snap.has_ms;
    vm->radio.rds_has_ecc = s_rds_snap.has_ecc;
    vm->radio.rds_pi_sure = s_rds_snap.pi_sure;
    memcpy(vm->radio.rds_pi, s_rds_snap.pi, sizeof(vm->radio.rds_pi));
    memcpy(vm->radio.rds_ps, s_rds_snap.ps, sizeof(vm->radio.rds_ps));
    memcpy(vm->radio.rds_long_ps, s_rds_snap.long_ps, sizeof(vm->radio.rds_long_ps));
    memcpy(vm->radio.rds_rt, s_rds_snap.rt, sizeof(vm->radio.rds_rt));
    memcpy(vm->radio.rds_rt_raw, s_rds_snap.rt_raw, sizeof(vm->radio.rds_rt_raw));
    if (s_rds_snap.has_rtplus) {
        if (s_rds_snap.rtplus_text1[0] != '\0' && s_rds_snap.rtplus_text2[0] != '\0') {
            snprintf(vm->radio.rds_rt_plus, sizeof(vm->radio.rds_rt_plus), "%.10s: %.17s | %.10s: %.17s",
                     tuner_rds_rtplus_class_name(s_rds_snap.rtplus_tag1), s_rds_snap.rtplus_text1,
                     tuner_rds_rtplus_class_name(s_rds_snap.rtplus_tag2), s_rds_snap.rtplus_text2);
        } else if (s_rds_snap.rtplus_text1[0] != '\0') {
            snprintf(vm->radio.rds_rt_plus, sizeof(vm->radio.rds_rt_plus), "%.14s: %.44s",
                     tuner_rds_rtplus_class_name(s_rds_snap.rtplus_tag1), s_rds_snap.rtplus_text1);
        } else if (s_rds_snap.rtplus_text2[0] != '\0') {
            snprintf(vm->radio.rds_rt_plus, sizeof(vm->radio.rds_rt_plus), "%.14s: %.44s",
                     tuner_rds_rtplus_class_name(s_rds_snap.rtplus_tag2), s_rds_snap.rtplus_text2);
        } else {
            vm->radio.rds_rt_plus[0] = '\0';
        }
    } else {
        vm->radio.rds_rt_plus[0] = '\0';
    }
    vm->radio.rds_pty = s_rds_snap.pty;
    vm->radio.rds_ecc = s_rds_snap.ecc;
    vm->radio.rds_tp = s_rds_snap.tp;
    vm->radio.rds_ta = s_rds_snap.ta;
    vm->radio.rds_ms = s_rds_snap.ms;
    vm->radio.rds_af_count = s_rds_snap.af_count <= UI_RDS_AF_MAX ? s_rds_snap.af_count : UI_RDS_AF_MAX;
    vm->radio.rds_af_method_b = s_rds_snap.af_method_b;
    memcpy(vm->radio.rds_af_list_khz, s_rds_snap.af_list_khz, sizeof(vm->radio.rds_af_list_khz));
    memcpy(vm->radio.rds_af_is_regional, s_rds_snap.af_is_regional, sizeof(vm->radio.rds_af_is_regional));

    uint8_t eon_n = s_rds_snap.eon_count <= UI_RDS_EON_MAX ? s_rds_snap.eon_count : UI_RDS_EON_MAX;
    vm->radio.rds_eon_count = eon_n;
    for (uint8_t i = 0U; i < eon_n; i++) {
        vm->radio.rds_eon[i].pi = s_rds_snap.eon[i].pi;
        memcpy(vm->radio.rds_eon[i].pi_hex, s_rds_snap.eon[i].pi_hex, sizeof(vm->radio.rds_eon[i].pi_hex));
        memcpy(vm->radio.rds_eon[i].ps, s_rds_snap.eon[i].ps, sizeof(vm->radio.rds_eon[i].ps));
        vm->radio.rds_eon[i].mapped_freq_khz = s_rds_snap.eon[i].mapped_freq_khz;
        vm->radio.rds_eon[i].pty = s_rds_snap.eon[i].pty;
        vm->radio.rds_eon[i].has_pty = s_rds_snap.eon[i].has_pty;
        vm->radio.rds_eon[i].tp = s_rds_snap.eon[i].tp;
        vm->radio.rds_eon[i].ta = s_rds_snap.eon[i].ta;
    }

    // Drain any deferred SNTP -> RTC writeback and allow offline RDS CT sync.
    board_rtc_poll_pending_sync();
    if (s_rds_snap.has_ct && s_rds_snap.ct[0] != '\0') {
        board_rtc_sync_from_rds_ct(s_rds_snap.ct, s_rds_snap.ct_offset_minutes);
    }
    uint8_t clk_h = 0;
    uint8_t clk_m = 0;
    vm->radio.time_valid = board_rtc_get_clock_hm(&clk_h, &clk_m);
    vm->radio.time_hour = vm->radio.time_valid ? clk_h : 0U;
    vm->radio.time_minute = vm->radio.time_valid ? clk_m : 0U;
    strncpy(vm->radio.rtc_chip, board_rtc_get_chip_name(), sizeof(vm->radio.rtc_chip) - 1U);
    vm->radio.rtc_chip[sizeof(vm->radio.rtc_chip) - 1U] = '\0';

    // Throttled EiBi lookup for LW/MW/SW (only re-queries flash when freq/minute/DB changes).
    eibi_sync_info_t eibi_info;
    eibi_sync_get_info(&eibi_info);
    if (!ui_band_is_fm_like(vm->radio.band) && eibi_info.available) {
        int q_h = vm->radio.time_valid ? (int)vm->radio.time_hour : -1;
        int q_m = vm->radio.time_valid ? (int)vm->radio.time_minute : -1;
        if (s_eibi_cache_band != vm->radio.band ||
            s_eibi_cache_freq_khz != vm->radio.freq_khz ||
            s_eibi_cache_hour != q_h ||
            s_eibi_cache_min != q_m ||
            s_eibi_cache_records != eibi_info.record_count) {
            int dow = 0;
            if (vm->radio.time_valid) {
                time_t now_t = 0;
                struct tm tm_utc;
                if (time(&now_t) > 0 && gmtime_r(&now_t, &tm_utc) != NULL) {
                    dow = (tm_utc.tm_wday == 0) ? 7 : tm_utc.tm_wday;
                }
            }
            s_eibi_cache_hit = eibi_sync_lookup(vm->radio.freq_khz, q_h, q_m, dow, &s_eibi_cache_match);
            s_eibi_cache_band = vm->radio.band;
            s_eibi_cache_freq_khz = vm->radio.freq_khz;
            s_eibi_cache_hour = q_h;
            s_eibi_cache_min = q_m;
            s_eibi_cache_records = eibi_info.record_count;
        }
        vm->radio.eibi_has_match = s_eibi_cache_hit;
        if (s_eibi_cache_hit) {
            strncpy(vm->radio.eibi_station, s_eibi_cache_match.name, sizeof(vm->radio.eibi_station) - 1U);
            vm->radio.eibi_station[sizeof(vm->radio.eibi_station) - 1U] = '\0';
            eibi_format_window(s_eibi_cache_match.start_min, s_eibi_cache_match.end_min,
                               vm->radio.eibi_window, sizeof(vm->radio.eibi_window));
            snprintf(vm->radio.eibi_meta, sizeof(vm->radio.eibi_meta), "%s %s %s",
                     s_eibi_cache_match.itu, s_eibi_cache_match.lang, s_eibi_cache_match.tgt);
        } else {
            vm->radio.eibi_station[0] = '\0';
            vm->radio.eibi_window[0] = '\0';
            vm->radio.eibi_meta[0] = '\0';
        }
    } else {
        vm->radio.eibi_has_match = false;
        vm->radio.eibi_station[0] = '\0';
        vm->radio.eibi_window[0] = '\0';
        vm->radio.eibi_meta[0] = '\0';
    }

    if (vm->view == UI_VIEW_NETWORK || vm->view == UI_VIEW_MENU) {
        wifi_static_ip_cfg_t st_ip = {0};
        wifi_manager_get_static_ip(&st_ip);
        wifi_manager_get_sta_ssid(vm->net.ssid, sizeof(vm->net.ssid));
        wifi_manager_get_ap_ssid(vm->net.ap_ssid, sizeof(vm->net.ap_ssid));
        const char *ip4 = wifi_manager_get_ip();
        const char *ip6 = wifi_manager_get_ipv6();
        strncpy(vm->net.ip, ip4 ? ip4 : "", sizeof(vm->net.ip) - 1U);
        vm->net.ip[sizeof(vm->net.ip) - 1U] = '\0';
        strncpy(vm->net.ipv6, ip6 ? ip6 : "", sizeof(vm->net.ipv6) - 1U);
        vm->net.ipv6[sizeof(vm->net.ipv6) - 1U] = '\0';
        strncpy(vm->net.mdns_host, wifi_manager_get_mdns_host(), sizeof(vm->net.mdns_host) - 1U);
        vm->net.mdns_host[sizeof(vm->net.mdns_host) - 1U] = '\0';
        vm->net.mdns_active = wifi_manager_is_mdns_active();
        vm->net.static_ip_enabled = st_ip.enabled;
        vm->net.wifi_connected = wifi_manager_is_connected();

        size_t fs_tot = 0, fs_used = 0;
        vm->net.storage_mounted = (storage_fs_get_info(&fs_tot, &fs_used) == ESP_OK);
        vm->net.storage_total_kb = (uint16_t)(fs_tot / 1024U);
        vm->net.storage_used_kb = (uint16_t)((fs_used + 512U) / 1024U);

        vm->net.eibi_available = eibi_info.available;
        vm->net.eibi_syncing = (eibi_info.state == EIBI_SYNC_DOWNLOADING);
        vm->net.eibi_sync_pct = eibi_info.progress_pct;
        vm->net.eibi_records = eibi_info.record_count;
        strncpy(vm->net.eibi_season, eibi_info.season, sizeof(vm->net.eibi_season) - 1U);
        vm->net.eibi_season[sizeof(vm->net.eibi_season) - 1U] = '\0';
        strncpy(vm->net.eibi_error, eibi_info.last_error, sizeof(vm->net.eibi_error) - 1U);
        vm->net.eibi_error[sizeof(vm->net.eibi_error) - 1U] = '\0';
        vm->net.logbook_udp = app_settings_get_logbook_udp();

        dx_log_stats_t lbs = {0};
        dx_logbook_global_get_stats(&lbs);
        vm->logbook.mounted = vm->net.storage_mounted;
        vm->logbook.record_count = (uint16_t)lbs.entries;
        vm->logbook.max_records = (uint16_t)lbs.max_entries;
        vm->logbook.file_bytes = lbs.bytes;
        vm->logbook.max_bytes = lbs.max_bytes;
        vm->logbook.quota_full = (lbs.entries >= lbs.max_entries || lbs.bytes >= lbs.max_bytes);
    }

    if (vm->view == UI_VIEW_LOGBOOK) {
        uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);
        if (s_lb_last_refresh_ms == 0U || (now_ms - s_lb_last_refresh_ms) >= 1000U) {
            dx_log_stats_t lbs = {0};
            dx_logbook_global_get_stats(&lbs);
            vm->logbook.mounted = storage_fs_is_mounted();
            vm->logbook.record_count = (uint16_t)lbs.entries;
            vm->logbook.max_records = (uint16_t)lbs.max_entries;
            vm->logbook.file_bytes = lbs.bytes;
            vm->logbook.max_bytes = lbs.max_bytes;
            vm->logbook.quota_full = (lbs.entries >= lbs.max_entries || lbs.bytes >= lbs.max_bytes);
            size_t n = vm->logbook.mounted
                           ? dx_logbook_global_read_recent(s_lb_rows_snap, UI_LOGBOOK_VIEW_MAX)
                           : 0U;
            vm->logbook.row_count = (uint8_t)n;
            for (size_t i = 0U; i < n; i++) {
                ui_logbook_row_t *dst = &vm->logbook.rows[i];
                memset(dst, 0, sizeof(*dst));
                if (strlen(s_lb_rows_snap[i].utc) >= 16U) {
                    snprintf(dst->utc_short, sizeof(dst->utc_short), "%.5s %.5s",
                             s_lb_rows_snap[i].utc + 5, s_lb_rows_snap[i].utc + 11);
                }
                strncpy(dst->band, s_lb_rows_snap[i].band, sizeof(dst->band) - 1U);
                dst->freq_khz = s_lb_rows_snap[i].freq_khz;
                dst->level_dbf = (int16_t)(s_lb_rows_snap[i].level_db10 / 10);
                strncpy(dst->pi, s_lb_rows_snap[i].pi, sizeof(dst->pi) - 1U);
                const char *lbl = s_lb_rows_snap[i].ps[0] ? s_lb_rows_snap[i].ps
                                : (s_lb_rows_snap[i].long_ps[0] ? s_lb_rows_snap[i].long_ps
                                : s_lb_rows_snap[i].info);
                strncpy(dst->label, lbl, sizeof(dst->label) - 1U);
            }
            s_lb_last_refresh_ms = now_ms ? now_ms : 1U;
        }
    }

    if (vm->view == UI_VIEW_RDS_STATS) {
        tuner_controller_get_rds_stats(&s_rds_stats_snap);
        vm->rds_stats.total_groups = s_rds_stats_snap.total_groups;
        memcpy(vm->rds_stats.group_counts, s_rds_stats_snap.group_counts, sizeof(vm->rds_stats.group_counts));
        memcpy(vm->rds_stats.block_total, s_rds_stats_snap.block_total, sizeof(vm->rds_stats.block_total));
        memcpy(vm->rds_stats.block_err_bins, s_rds_stats_snap.block_err_bins, sizeof(vm->rds_stats.block_err_bins));
        for (uint8_t i = 0U; i < UI_RDS_GROUP_SLOTS; i++) {
            vm->rds_stats.last_frame[i].block_a = s_rds_stats_snap.last_frame[i].block_a;
            vm->rds_stats.last_frame[i].block_b = s_rds_stats_snap.last_frame[i].block_b;
            vm->rds_stats.last_frame[i].block_c = s_rds_stats_snap.last_frame[i].block_c;
            vm->rds_stats.last_frame[i].block_d = s_rds_stats_snap.last_frame[i].block_d;
            vm->rds_stats.last_frame[i].dec_error = s_rds_stats_snap.last_frame[i].dec_error;
            vm->rds_stats.last_frame[i].valid = s_rds_stats_snap.last_frame[i].valid;
        }
    }

    if (vm->view == UI_VIEW_ABOUT) {
        uint16_t model_id = caps.chip_model != 0U ? caps.chip_model : caps.active_device_id;
        const char *cname = tef6686_chip_model_name(model_id);
        strncpy(vm->about.chip_name, cname ? cname : "TEF6686", sizeof(vm->about.chip_name) - 1U);
        vm->about.chip_name[sizeof(vm->about.chip_name) - 1U] = '\0';
        vm->about.chip_model_id = caps.chip_model;
        vm->about.active_dev_id = caps.active_device_id;
        vm->about.patch_version = (uint16_t)caps.patch_version;
        vm->about.supports_fmsi = caps.supports_fmsi;
        vm->about.fmsi_unlocked = caps.fmsi_unlocked;
        vm->about.fmsi_enabled = ext.fmsi_enabled;
        strncpy(vm->about.rtc_chip, board_rtc_get_chip_name(), sizeof(vm->about.rtc_chip) - 1U);
        vm->about.rtc_chip[sizeof(vm->about.rtc_chip) - 1U] = '\0';
        strncpy(vm->about.board_id, BOARD_ID_STR, sizeof(vm->about.board_id) - 1U);
        vm->about.board_id[sizeof(vm->about.board_id) - 1U] = '\0';
        strncpy(vm->about.fw_version, FIRMWARE_VERSION, sizeof(vm->about.fw_version) - 1U);
        vm->about.fw_version[sizeof(vm->about.fw_version) - 1U] = '\0';
        strncpy(vm->about.fw_commit, FIRMWARE_COMMIT, sizeof(vm->about.fw_commit) - 1U);
        vm->about.fw_commit[sizeof(vm->about.fw_commit) - 1U] = '\0';
        strncpy(vm->about.repo_short, FIRMWARE_REPO_SHORT, sizeof(vm->about.repo_short) - 1U);
        vm->about.repo_short[sizeof(vm->about.repo_short) - 1U] = '\0';
        uint8_t xtal = tef6686_xtal_config_get_active();
        strncpy(vm->about.xtal_name, tef6686_xtal_type_name(xtal), sizeof(vm->about.xtal_name) - 1U);
        vm->about.xtal_name[sizeof(vm->about.xtal_name) - 1U] = '\0';
    }

    if (vm->view == UI_VIEW_SPECTRUM) {
        tuner_sweep_snapshot_t sw;
        tuner_spectrum_get_sweep(&sw);
        vm->sweep.running = sw.running;
        vm->sweep.band = (uint8_t)sw.band;
        vm->sweep.start_khz = sw.start_khz;
        vm->sweep.step_khz = sw.step_khz;
        vm->sweep.total_points = sw.total_points;
        vm->sweep.scanned_points = sw.scanned_points;
        memcpy(vm->sweep.levels_db10, sw.levels_db10, sizeof(vm->sweep.levels_db10));
    }

    // Keep hardware amp enable pin synchronized to user mute state (never force
    // TEF6686 core mute during DISC/IQ, and never unconditionally pull the board
    // amp pin low here because some portable PCBs share it with the 3.5 mm jack).
    if (tcfg.muted != s_last_amp_muted) {
        if (s_disp != NULL && s_disp->set_amp_mute != NULL) {
            s_disp->set_amp_mute(tcfg.muted);
        }
        s_last_amp_muted = tcfg.muted;
    }
}

// Synchronous I2C + 512-pt FFT MPX capture runs strictly in the post-input
// render path on a throttled cadence so button presses (especially exiting
// UI_VIEW_MPX) never stall on I2C and a single tick never double-captures.
static void poll_mpx_spectrum(ui_vm_t *vm)
{
    tuner_mpx_spectrum_t mpx;
    bool do_reset = vm->mpx_reset_pending;
    vm->mpx_reset_pending = false;
    if (tuner_spectrum_capture_mpx(do_reset, &mpx) == ESP_OK && mpx.valid) {
        vm->mpx.valid = true;
        vm->mpx.polar = mpx.polar;
        vm->mpx.freq_hz = mpx.freq_hz;
        vm->mpx.peak_dev_khz10 = mpx.peak_dev_khz10;
        vm->mpx.pilot_khz10 = (mpx.pilot_khz > 0.0f && mpx.pilot_khz < 100.0f)
                              ? (uint16_t)(mpx.pilot_khz * 10.0f + 0.5f) : 0U;
        vm->mpx.rds_khz10 = (mpx.rds_khz > 0.0f && mpx.rds_khz < 100.0f)
                            ? (uint16_t)(mpx.rds_khz * 10.0f + 0.5f) : 0U;
        if (!isnan(mpx.mpx_power_dbr) && mpx.mpx_power_dbr > -99.0f && mpx.mpx_power_dbr < 99.0f) {
            vm->mpx.mpx_power_valid = true;
            vm->mpx.mpx_power_dbr10 = (int16_t)(mpx.mpx_power_dbr * 10.0f +
                                                (mpx.mpx_power_dbr >= 0.0f ? 0.5f : -0.5f));
        } else {
            vm->mpx.mpx_power_valid = false;
            vm->mpx.mpx_power_dbr10 = 0;
        }
        vm->mpx.range_db = mpx.range_db;
        memcpy(vm->mpx.bins, mpx.bins, sizeof(vm->mpx.bins));
    } else {
        vm->mpx.valid = false;
        vm->mpx.freq_hz = vm->radio.freq_hz;
    }
}

static void poll_dsp_ring_iq_spectrum(ui_vm_t *vm, uint32_t now_ms)
{
    dsp_ring_iq_ensure_ui_buffers(vm);
    if (s_dsp_ring_iq_snap == NULL || s_dsp_ring_iq_frame == NULL) {
        vm->dsp_ring_iq.valid = false;
        vm->dsp_ring_iq.status = UI_DSP_RING_IQ_NO_MEM;
        return;
    }

    bool do_reset = vm->dsp_ring_iq.reset_pending;
    vm->dsp_ring_iq.reset_pending = false;

    esp_err_t err = tuner_spectrum_capture_dsp_ring_iq(do_reset,
                                                   (int)vm->dsp_ring_iq.zoom,
                                                   (int)vm->dsp_ring_iq.theme,
                                                   s_dsp_ring_iq_snap);
    vm->dsp_ring_iq.error_code = s_dsp_ring_iq_snap->error_code;
    if (s_dsp_ring_iq_snap->patch_version > 0U) {
        vm->dsp_ring_iq.patch_version = s_dsp_ring_iq_snap->patch_version;
        vm->dsp_ring_iq.experimental = s_dsp_ring_iq_snap->experimental || (s_dsp_ring_iq_snap->patch_version == 205U);
    }

    if (err == ESP_ERR_NOT_FOUND) {
        if (!vm->dsp_ring_iq.valid) {
            vm->dsp_ring_iq.status = UI_DSP_RING_IQ_PENDING;
        }
        return;
    }
    if (err == ESP_ERR_INVALID_STATE) {
        vm->dsp_ring_iq.valid = false;
        vm->dsp_ring_iq.status = UI_DSP_RING_IQ_REQUIRES_NON_WFM;
        ui_dsp_ring_iq_clear_wf(vm);
        return;
    }
    if (err == ESP_ERR_NOT_SUPPORTED) {
        vm->dsp_ring_iq.valid = false;
        vm->dsp_ring_iq.status = UI_DSP_RING_IQ_UNSUPPORTED;
        return;
    }
    if (err == ESP_ERR_NO_MEM) {
        vm->dsp_ring_iq.valid = false;
        vm->dsp_ring_iq.status = UI_DSP_RING_IQ_NO_MEM;
        return;
    }
    if (err != ESP_OK || !s_dsp_ring_iq_snap->valid) {
        vm->dsp_ring_iq.valid = false;
        vm->dsp_ring_iq.status = UI_DSP_RING_IQ_ERROR;
        return;
    }

    memset(s_dsp_ring_iq_frame, 0, sizeof(*s_dsp_ring_iq_frame));
    s_dsp_ring_iq_frame->inverted = s_dsp_ring_iq_snap->inverted;
    s_dsp_ring_iq_frame->experimental = s_dsp_ring_iq_snap->experimental;
    s_dsp_ring_iq_frame->has_view_start = true;
    s_dsp_ring_iq_frame->patch_version = s_dsp_ring_iq_snap->patch_version;
    s_dsp_ring_iq_frame->sample_rate_hz = s_dsp_ring_iq_snap->sample_rate_hz;
    s_dsp_ring_iq_frame->center_hz = s_dsp_ring_iq_snap->center_hz;
    s_dsp_ring_iq_frame->dial_hz = s_dsp_ring_iq_snap->dial_hz;
    s_dsp_ring_iq_frame->span_hz = s_dsp_ring_iq_snap->span_hz;
    s_dsp_ring_iq_frame->origin_hz = s_dsp_ring_iq_snap->origin_hz;
    s_dsp_ring_iq_frame->view_start_hz = s_dsp_ring_iq_snap->view_start_hz;
    s_dsp_ring_iq_frame->cursor_px = s_dsp_ring_iq_snap->cursor_px;
    s_dsp_ring_iq_frame->sideband = s_dsp_ring_iq_snap->sideband;
    s_dsp_ring_iq_frame->filter_hz = s_dsp_ring_iq_snap->filter_hz;
    s_dsp_ring_iq_frame->zoom = s_dsp_ring_iq_snap->zoom;
    float pk = s_dsp_ring_iq_snap->peak_snr_db;
    float fl = s_dsp_ring_iq_snap->floor_dbfs;
    if (isnan(pk) || pk < -120.0f || pk > 120.0f) pk = 0.0f;
    if (isnan(fl) || fl < -140.0f || fl > 20.0f) fl = -120.0f;
    s_dsp_ring_iq_frame->peak_snr_db10 = (int16_t)(pk * 10.0f + (pk >= 0.0f ? 0.5f : -0.5f));
    s_dsp_ring_iq_frame->floor_dbfs10 = (int16_t)(fl * 10.0f + (fl >= 0.0f ? 0.5f : -0.5f));
    memcpy(s_dsp_ring_iq_frame->wf_row, s_dsp_ring_iq_snap->wf_row, UI_DSP_RING_IQ_POINTS);
    memcpy(s_dsp_ring_iq_frame->trace, s_dsp_ring_iq_snap->trace, UI_DSP_RING_IQ_WIDTH);
    ui_dsp_ring_iq_push_frame(vm, s_dsp_ring_iq_frame, now_ms);
}

static void render_frame(const ui_vm_t *vm, uint32_t now_ms)
{
    if (s_disp == NULL || s_disp->flush_rect == NULL || vm->sleeping) {
        return;
    }
    ui_gfx_t g;
    uint8_t buf_idx = 0U;
    for (int16_t y = 0; y < s_disp->height; y = (int16_t)(y + UI_GFX_BAND_H)) {
        int16_t h = (int16_t)(s_disp->height - y);
        if (h > UI_GFX_BAND_H) {
            h = UI_GFX_BAND_H;
        }
        uint16_t *buf = s_band_buf[buf_idx];
        ui_gfx_begin_band(&g, buf, s_disp->width, y, h);
        ui_layout_render_band(vm, &g, now_ms);
        (void)s_disp->flush_rect(0, y, s_disp->width, h, buf);
        buf_idx ^= 1U;
    }
    if (s_disp->wait_done != NULL) {
        s_disp->wait_done();
    }
}

static void ui_task_fn(void *arg)
{
    (void)arg;
    ui_vm_t *vm = calloc(1, sizeof(ui_vm_t));
    if (vm == NULL) {
        ESP_LOGE(TAG, "failed to allocate UI view model");
        s_ui_running = false;
        s_ui_task = NULL;
        vTaskDelete(NULL);
        return;
    }

    ui_display_cfg_t cfg;
    ui_preset_bank_t presets;
    ui_custom_themes_t cthemes;
    ui_storage_get_cfg(&cfg);
    ui_storage_get_presets(&presets);
    ui_storage_get_custom_themes(&cthemes);
    for (uint8_t i = 0U; i < UI_THEME_CUSTOM_SLOTS; i++) {
        ui_gfx_set_custom_slot(i, &cthemes.slots[i]);
    }
    uint32_t boot_ms = (uint32_t)(esp_timer_get_time() / 1000LL);
    ui_presenter_init(vm, &cfg, &presets, boot_ms);
    vm->theme_ed.bank = cthemes;

    if (s_input != NULL && s_input->sample_battery != NULL) {
        s_input->sample_battery(&vm->battery);
    }

    uint32_t last_render_ms = 0;
    uint32_t last_mpx_ms = 0;
    uint32_t last_dsp_ring_iq_ms = 0;
    bool mpx_was_active = false;
    bool dsp_ring_iq_was_active = false;
    uint32_t last_bat_ms = boot_ms;
    uint32_t last_mute_sync_ms = boot_ms;

    while (s_ui_running) {
        uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);

        ui_action_batch_t batch;
        memset(&batch, 0, sizeof(batch));
        if (s_input != NULL && s_input->poll_actions != NULL) {
            s_input->poll_actions(ui_presenter_input_context(vm), &batch);
        }
        if (batch.count > 0U) {
            snapshot_shared_state(vm);
            for (uint8_t i = 0; i < batch.count; i++) {
                ui_presenter_handle_action(vm, &s_backend,
                                           batch.items[i].action,
                                           batch.items[i].value,
                                           now_ms);
            }
        }

        ui_presenter_tick(vm, &s_backend, now_ms);

        if ((now_ms - last_bat_ms) >= UI_BAT_SAMPLE_MS) {
            if (s_input != NULL && s_input->sample_battery != NULL) {
                s_input->sample_battery(&vm->battery);
            }
            last_bat_ms = now_ms;
        }

        if (vm->sleeping) {
            mpx_was_active = false;
            if (dsp_ring_iq_was_active) {
                tuner_spectrum_stop_dsp_ring_iq();
                dsp_ring_iq_free_ui_buffers(vm);
                dsp_ring_iq_was_active = false;
            }
            // Keep physical amp mute pin synced to remote XDR-TCP/Web mute while asleep.
            if (ui_time_reached(now_ms, last_mute_sync_ms + UI_SLEEP_MUTE_SYNC_MS)) {
                app_tuner_settings_t tcfg;
                app_settings_get_tuner(&tcfg);
                if (tcfg.muted != s_last_amp_muted) {
                    if (s_disp != NULL && s_disp->set_amp_mute != NULL) {
                        s_disp->set_amp_mute(tcfg.muted);
                    }
                    s_last_amp_muted = tcfg.muted;
                }
                last_mute_sync_ms = now_ms;
            }
        } else if (vm->force_redraw || ui_time_reached(now_ms, last_render_ms + UI_RENDER_INTERVAL_MS)) {
            snapshot_shared_state(vm);
            if (vm->view == UI_VIEW_MPX) {
                if (!mpx_was_active || vm->mpx_reset_pending ||
                    ui_time_reached(now_ms, last_mpx_ms + UI_MPX_CAPTURE_INTERVAL_MS)) {
                    poll_mpx_spectrum(vm);
                    last_mpx_ms = now_ms;
                    mpx_was_active = true;
                }
            } else {
                mpx_was_active = false;
            }
            if (vm->view == UI_VIEW_DSP_RING_IQ) {
                if (!dsp_ring_iq_was_active || vm->dsp_ring_iq.reset_pending ||
                    ui_time_reached(now_ms, last_dsp_ring_iq_ms + UI_DSP_RING_IQ_INTERVAL_MS)) {
                    poll_dsp_ring_iq_spectrum(vm, now_ms);
                    last_dsp_ring_iq_ms = now_ms;
                    dsp_ring_iq_was_active = true;
                }
            } else if (dsp_ring_iq_was_active) {
                tuner_spectrum_stop_dsp_ring_iq();
                dsp_ring_iq_free_ui_buffers(vm);
                dsp_ring_iq_was_active = false;
            }
            ui_presenter_update_peak(vm, now_ms);
            render_frame(vm, now_ms);
            vm->force_redraw = false;
            last_render_ms = now_ms;
            last_mute_sync_ms = now_ms;
        }

        vTaskDelay(pdMS_TO_TICKS(UI_INPUT_POLL_MS));
    }

    // Ensure DSP Ring IQ hook/buffers, wavegen tone, and game mute are restored on exit.
    if (dsp_ring_iq_was_active) {
        tuner_spectrum_stop_dsp_ring_iq();
        dsp_ring_iq_free_ui_buffers(vm);
    }
    ui_audiocues_stop_all(&vm->cues, s_backend.set_tone, s_backend.ctx);
    if (vm->view == UI_VIEW_GAME_PLAY) {
        ui_games_stop(&vm->games);
        if (s_backend.set_mute != NULL) {
            (void)s_backend.set_mute(s_backend.ctx, vm->game_saved_muted);
        }
        vm->radio.muted = vm->game_saved_muted;
    }

    free(vm);
    s_ui_task = NULL;
    vTaskDelete(NULL);
}

static void free_band_buffers(void)
{
    for (int i = 0; i < 2; i++) {
        if (s_band_buf[i] != NULL) {
            heap_caps_free(s_band_buf[i]);
            s_band_buf[i] = NULL;
        }
    }
}

esp_err_t ui_app_start(void)
{
    if (s_ui_running || s_ui_task != NULL) {
        return ESP_OK;
    }

    s_disp = board_ui_get_display_ops();
    s_input = board_ui_get_input_ops();
    if (s_disp == NULL || s_disp->init == NULL) {
        ESP_LOGE(TAG, "board display ops unavailable");
        return ESP_ERR_NOT_SUPPORTED;
    }

    (void)ui_storage_init();
    ui_display_cfg_t cfg;
    ui_storage_get_cfg(&cfg);

    size_t bytes = (size_t)s_disp->width * (size_t)UI_GFX_BAND_H * sizeof(uint16_t);
    for (int i = 0; i < 2; i++) {
        if (s_band_buf[i] == NULL) {
            s_band_buf[i] = heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
            if (s_band_buf[i] == NULL) {
                ESP_LOGE(TAG, "failed to allocate %u-byte DMA ping-pong buffer[%d]",
                         (unsigned)bytes, i);
                free_band_buffers();
                return ESP_ERR_NO_MEM;
            }
        }
    }

    esp_err_t err = s_disp->init(cfg.rotation, cfg.backlight_pct);
    if (err != ESP_OK) {
        free_band_buffers();
        return err;
    }

    if (s_input != NULL && s_input->init != NULL) {
        err = s_input->init();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "UI input init (%s) returned %s; continuing display-only",
                     s_input->name ? s_input->name : "unknown", esp_err_to_name(err));
        }
    }

    s_ui_running = true;
    if (xTaskCreate(ui_task_fn, "ui_app", UI_TASK_STACK_BYTES, NULL, UI_TASK_PRIO, &s_ui_task) != pdPASS) {
        s_ui_running = false;
        s_ui_task = NULL;
        free_band_buffers();
        ESP_LOGE(TAG, "failed to spawn ui_app task");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Local UI started (board=%s, display=%s, input=%s)",
             BOARD_ID_STR,
             s_disp->name ? s_disp->name : "unknown",
             (s_input && s_input->name) ? s_input->name : "none");
    return ESP_OK;
}

void ui_app_stop(void)
{
    s_ui_running = false;
}
