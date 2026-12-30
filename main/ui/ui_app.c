// Thin FreeRTOS UI task gluing Layer 2 HAL (ui_display_ops_t & ui_input_ops_t),
// Layer 3 Presenter (ui_presenter), and Layer 4 Layout (ui_layout_render_band).
// Strictly panel-agnostic: NEVER includes concrete panel drivers.
#include "ui_app.h"

#include "app_settings.h"
#include "board_config.h"
#include "board_rtc.h"
#include "tuner_controller.h"
#include "tuner_spectrum.h"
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
#include <stdlib.h>
#include <string.h>

static const char *TAG = "ui_app";

#define UI_TASK_STACK_BYTES       6144
#define UI_TASK_PRIO              3
#define UI_INPUT_POLL_MS          20
#define UI_RENDER_INTERVAL_MS     100
#define UI_MPX_CAPTURE_INTERVAL_MS 180
#define UI_BAT_SAMPLE_MS          2000
#define UI_SLEEP_MUTE_SYNC_MS     500

static TaskHandle_t s_ui_task;
static volatile bool s_ui_running;
static uint16_t *s_band_buf[2];
static const ui_display_ops_t *s_disp;
static const ui_input_ops_t *s_input;
static bool s_last_amp_muted;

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
    .clear_preset = be_clear_preset,
    .set_wifi_enabled = be_set_wifi_enabled,
    .set_tcp_enabled = be_set_tcp_enabled,
    .display_set_backlight = be_display_set_backlight,
    .display_set_rotation = be_display_set_rotation,
    .display_sleep = be_display_sleep,
    .display_wake = be_display_wake,
};

// ---- Snapshot sync & ping-pong rendering -----------------------------------

static void snapshot_shared_state(ui_vm_t *vm)
{
    tuner_state_t t = tuner_controller_get_state();
    tuner_ext_state_t ext;
    tuner_controller_get_ext_state(&ext);
    tuner_rds_state_t rds;
    tuner_controller_get_rds_state(&rds);
    app_tuner_settings_t tcfg;
    app_device_settings_t dcfg;
    app_settings_get_tuner(&tcfg);
    app_settings_get_device(&dcfg);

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

    vm->radio.rds_synced = rds.synced;
    vm->radio.rds_has_pi = rds.has_pi;
    vm->radio.rds_has_ps = rds.has_ps;
    vm->radio.rds_has_rt = rds.has_rt;
    vm->radio.rds_has_pty = rds.has_pty;
    vm->radio.rds_has_ms = rds.has_ms;
    vm->radio.rds_has_ecc = rds.has_ecc;
    vm->radio.rds_pi_sure = rds.pi_sure;
    memcpy(vm->radio.rds_pi, rds.pi, sizeof(vm->radio.rds_pi));
    memcpy(vm->radio.rds_ps, rds.ps, sizeof(vm->radio.rds_ps));
    memcpy(vm->radio.rds_rt, rds.rt, sizeof(vm->radio.rds_rt));
    vm->radio.rds_pty = rds.pty;
    vm->radio.rds_ecc = rds.ecc;
    vm->radio.rds_tp = rds.tp;
    vm->radio.rds_ta = rds.ta;
    vm->radio.rds_ms = rds.ms;
    vm->radio.rds_af_count = rds.af_count;

    // Drain any deferred SNTP -> RTC writeback and allow offline RDS CT sync.
    board_rtc_poll_pending_sync();
    if (rds.has_ct && rds.ct[0] != '\0') {
        board_rtc_sync_from_rds_ct(rds.ct, rds.ct_offset_minutes);
    }
    uint8_t clk_h = 0;
    uint8_t clk_m = 0;
    vm->radio.time_valid = board_rtc_get_clock_hm(&clk_h, &clk_m);
    vm->radio.time_hour = vm->radio.time_valid ? clk_h : 0U;
    vm->radio.time_minute = vm->radio.time_valid ? clk_m : 0U;
    strncpy(vm->radio.rtc_chip, board_rtc_get_chip_name(), sizeof(vm->radio.rtc_chip) - 1U);
    vm->radio.rtc_chip[sizeof(vm->radio.rtc_chip) - 1U] = '\0';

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

    // Keep hardware amp mute pin synchronized even when muted via Web/XDR-TCP.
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
    ui_storage_get_cfg(&cfg);
    ui_storage_get_presets(&presets);
    uint32_t boot_ms = (uint32_t)(esp_timer_get_time() / 1000LL);
    ui_presenter_init(vm, &cfg, &presets, boot_ms);

    if (s_input != NULL && s_input->sample_battery != NULL) {
        s_input->sample_battery(&vm->battery);
    }

    uint32_t last_render_ms = 0;
    uint32_t last_mpx_ms = 0;
    bool mpx_was_active = false;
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
            // Keep physical amp mute pin synced to remote XDR-TCP/Web mute while asleep.
            if ((now_ms - last_mute_sync_ms) >= UI_SLEEP_MUTE_SYNC_MS) {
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
        } else if (vm->force_redraw || (now_ms - last_render_ms) >= UI_RENDER_INTERVAL_MS) {
            snapshot_shared_state(vm);
            if (vm->view == UI_VIEW_MPX) {
                if (!mpx_was_active || vm->mpx_reset_pending ||
                    (now_ms - last_mpx_ms) >= UI_MPX_CAPTURE_INTERVAL_MS) {
                    poll_mpx_spectrum(vm);
                    last_mpx_ms = now_ms;
                    mpx_was_active = true;
                }
            } else {
                mpx_was_active = false;
            }
            ui_presenter_update_peak(vm, now_ms);
            render_frame(vm, now_ms);
            vm->force_redraw = false;
            last_render_ms = now_ms;
            last_mute_sync_ms = now_ms;
        }

        vTaskDelay(pdMS_TO_TICKS(UI_INPUT_POLL_MS));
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
