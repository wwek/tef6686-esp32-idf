#include "ui_app.h"

#include "app_settings.h"
#include "board_config.h"
#include "tef6686.h"
#include "tuner_controller.h"
#include "tuner_spectrum.h"
#include "ui_display_ili9341.h"
#include "ui_gfx.h"
#include "ui_input.h"
#include "ui_storage.h"
#include "wifi_manager.h"
#include "xdr_tcp.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "ui_app";

#define UI_TASK_STACK_BYTES     6144
#define UI_TASK_PRIO            3
#define UI_INPUT_POLL_MS        20
#define UI_RENDER_INTERVAL_MS   100
#define UI_BAT_SAMPLE_MS        2000

typedef enum {
    UI_VIEW_MAIN = 0,
    UI_VIEW_PRESETS,
    UI_VIEW_SPECTRUM,
    UI_VIEW_MENU,
} ui_view_t;

typedef enum {
    MENU_ITEM_SEEK_UP = 0,
    MENU_ITEM_SEEK_DOWN,
    MENU_ITEM_DEEMPHASIS,
    MENU_ITEM_AGC,
    MENU_ITEM_IMS,
    MENU_ITEM_EQ,
    MENU_ITEM_STEREO_MODE,
    MENU_ITEM_BACKLIGHT,
    MENU_ITEM_ROTATION,
    MENU_ITEM_WIFI,
    MENU_ITEM_XDR_TCP,
    MENU_ITEM_EXIT,
    MENU_ITEM_COUNT,
} ui_menu_item_t;

static const char *const s_pty_names[32] = {
    "None", "News", "Affairs", "Info",
    "Sport", "Educate", "Drama", "Culture",
    "Science", "Varied", "Pop M", "Rock M",
    "Easy M", "Light M", "Classics", "Other M",
    "Weather", "Finance", "Children", "Social",
    "Religion", "Phone In", "Travel", "Leisure",
    "Jazz", "Country", "Nation M", "Oldies",
    "Folk M", "Document", "Alarm T", "Alarm"
};

static const uint16_t s_fm_bw_steps[] = { 0, 311, 254, 200, 151, 114, 84, 56 };
static const uint16_t s_am_bw_steps[] = { 8, 6, 4, 3 };
static const tef_band_t s_band_cycle[] = {
    TEF_BAND_FM, TEF_BAND_LW, TEF_BAND_MW, TEF_BAND_SW
};

typedef struct {
    ui_view_t view;
    ui_display_cfg_t cfg;
    ui_preset_bank_t presets;
    ui_battery_status_t battery;
    tuner_state_t tuner;
    tuner_rds_state_t rds;
    app_tuner_settings_t tuner_cfg;
    app_device_settings_t dev_cfg;
    tuner_sweep_snapshot_t sweep;
    wifi_mgr_mode_t wifi_mode;
    bool tcp_running;
    bool tcp_connected;
    uint8_t menu_cursor;
    uint8_t preset_cursor;
    uint16_t spec_cursor_idx;
    uint16_t rt_scroll_offset;
    uint32_t rt_scroll_tick;
    char toast[32];
    uint32_t toast_until_ms;
    bool last_amp_muted;
    bool force_redraw;
} ui_ctx_t;

static TaskHandle_t s_ui_task;
static volatile bool s_ui_running;
static uint16_t *s_band_buf[2];

static bool is_fm_like_band(tef_band_t band)
{
    return band == TEF_BAND_FM || band == TEF_BAND_OIRT || band == TEF_BAND_AIR;
}

static void show_toast(ui_ctx_t *ctx, const char *msg, uint32_t now_ms)
{
    if (msg == NULL) {
        return;
    }
    strncpy(ctx->toast, msg, sizeof(ctx->toast) - 1U);
    ctx->toast[sizeof(ctx->toast) - 1U] = '\0';
    ctx->toast_until_ms = now_ms + 1500U;
    ctx->force_redraw = true;
}

static void band_limits_khz(tef_band_t band, uint32_t *min_khz, uint32_t *max_khz)
{
    switch (band) {
    case TEF_BAND_FM:
        *min_khz = 65000U;
        *max_khz = 108000U;
        break;
    case TEF_BAND_OIRT:
        *min_khz = 65000U;
        *max_khz = 74000U;
        break;
    case TEF_BAND_AIR:
        *min_khz = 108000U;
        *max_khz = 137000U;
        break;
    case TEF_BAND_LW:
        *min_khz = 144U;
        *max_khz = 513U;
        break;
    case TEF_BAND_MW:
        *min_khz = 520U;
        *max_khz = 1720U;
        break;
    case TEF_BAND_SW:
    default:
        *min_khz = 1700U;
        *max_khz = 27000U;
        break;
    }
}

static void format_freq_str(tef_band_t band, uint32_t freq_khz, char *buf, size_t len)
{
    if (is_fm_like_band(band)) {
        uint32_t mhz = freq_khz / 1000U;
        uint32_t rem = (freq_khz % 1000U) / 10U;
        snprintf(buf, len, "%u.%02u", (unsigned)mhz, (unsigned)rem);
    } else {
        snprintf(buf, len, "%u", (unsigned)freq_khz);
    }
}

static void tune_by_steps(ui_ctx_t *ctx, int16_t steps)
{
    if (steps == 0) {
        return;
    }
    tef_band_t band = ctx->tuner.active_band;
    uint32_t cur = ctx->tuner.status.frequency;
    uint32_t min_khz = 0;
    uint32_t max_khz = 0;
    band_limits_khz(band, &min_khz, &max_khz);

    uint32_t step = is_fm_like_band(band)
                    ? ui_storage_fm_step_khz(ctx->cfg.fm_step_idx)
                    : ui_storage_am_step_khz(ctx->cfg.am_step_idx);

    int64_t next = (int64_t)cur + (int64_t)steps * (int64_t)step;
    if (next < (int64_t)min_khz) {
        next = (int64_t)max_khz;
    } else if (next > (int64_t)max_khz) {
        next = (int64_t)min_khz;
    }

    if (is_fm_like_band(band)) {
        (void)app_settings_tune_fm((uint32_t)next);
    } else {
        (void)app_settings_tune_am((uint32_t)next);
    }
    ctx->force_redraw = true;
}

static void cycle_band(ui_ctx_t *ctx, uint32_t now_ms)
{
    size_t n = sizeof(s_band_cycle) / sizeof(s_band_cycle[0]);
    size_t idx = 0;
    for (size_t i = 0; i < n; i++) {
        if (s_band_cycle[i] == ctx->tuner.active_band) {
            idx = (i + 1U) % n;
            break;
        }
    }
    uint32_t applied = 0;
    if (app_settings_switch_band(s_band_cycle[idx], &applied) == ESP_OK) {
        char msg[24];
        snprintf(msg, sizeof(msg), "Band: %s", tef_band_name(s_band_cycle[idx]));
        show_toast(ctx, msg, now_ms);
    }
}

static void cycle_bandwidth(ui_ctx_t *ctx, uint32_t now_ms)
{
    if (is_fm_like_band(ctx->tuner.active_band)) {
        size_t n = sizeof(s_fm_bw_steps) / sizeof(s_fm_bw_steps[0]);
        size_t idx = 0;
        for (size_t i = 0; i < n; i++) {
            if (s_fm_bw_steps[i] == ctx->tuner_cfg.fm_bandwidth_khz) {
                idx = (i + 1U) % n;
                break;
            }
        }
        uint16_t bw = s_fm_bw_steps[idx];
        if (app_settings_set_bandwidth_fm(bw) == ESP_OK) {
            char msg[24];
            if (bw == 0U) {
                snprintf(msg, sizeof(msg), "FM BW: AUTO");
            } else {
                snprintf(msg, sizeof(msg), "FM BW: %u kHz", (unsigned)bw);
            }
            show_toast(ctx, msg, now_ms);
        }
    } else {
        size_t n = sizeof(s_am_bw_steps) / sizeof(s_am_bw_steps[0]);
        size_t idx = 0;
        for (size_t i = 0; i < n; i++) {
            if (s_am_bw_steps[i] == ctx->tuner_cfg.am_bandwidth_khz) {
                idx = (i + 1U) % n;
                break;
            }
        }
        uint16_t bw = s_am_bw_steps[idx];
        if (app_settings_set_bandwidth_am(bw) == ESP_OK) {
            char msg[24];
            snprintf(msg, sizeof(msg), "AM BW: %u kHz", (unsigned)bw);
            show_toast(ctx, msg, now_ms);
        }
    }
}

static void cycle_step(ui_ctx_t *ctx, uint32_t now_ms)
{
    char msg[24];
    if (is_fm_like_band(ctx->tuner.active_band)) {
        ctx->cfg.fm_step_idx = (uint8_t)((ctx->cfg.fm_step_idx + 1U) % 4U);
        snprintf(msg, sizeof(msg), "Step: %u kHz",
                 (unsigned)ui_storage_fm_step_khz(ctx->cfg.fm_step_idx));
    } else {
        ctx->cfg.am_step_idx = (uint8_t)((ctx->cfg.am_step_idx + 1U) % 4U);
        snprintf(msg, sizeof(msg), "Step: %u kHz",
                 (unsigned)ui_storage_am_step_khz(ctx->cfg.am_step_idx));
    }
    (void)ui_storage_save_cfg(&ctx->cfg);
    show_toast(ctx, msg, now_ms);
}

static void toggle_mute(ui_ctx_t *ctx, uint32_t now_ms)
{
    bool next = !ctx->tuner_cfg.muted;
    if (app_settings_set_mute(next) == ESP_OK) {
        ui_display_set_amp_mute(next);
        ctx->last_amp_muted = next;
        show_toast(ctx, next ? "Audio: MUTED" : "Audio: ON", now_ms);
    }
}

static void toggle_stereo_mode(ui_ctx_t *ctx, uint32_t now_ms)
{
    tuner_xdr_audio_mode_t next = (ctx->tuner_cfg.audio_mode == TUNER_XDR_AUDIO_MODE_FORCED_MONO)
                                  ? TUNER_XDR_AUDIO_MODE_STEREO_AUTO
                                  : TUNER_XDR_AUDIO_MODE_FORCED_MONO;
    if (app_settings_set_xdr_audio_mode(next) == ESP_OK) {
        show_toast(ctx, next == TUNER_XDR_AUDIO_MODE_FORCED_MONO ? "Mode: MONO" : "Mode: STEREO", now_ms);
    }
}

static void trigger_seek(ui_ctx_t *ctx, bool up, uint32_t now_ms)
{
    if (tuner_controller_is_seeking()) {
        (void)tuner_controller_abort_seek();
        show_toast(ctx, "Seek aborted", now_ms);
        return;
    }
    bool am_mode = !is_fm_like_band(ctx->tuner.active_band);
    if (app_settings_start_seek(up, am_mode) == ESP_OK) {
        show_toast(ctx, up ? "Seek UP..." : "Seek DOWN...", now_ms);
    }
}

static void toggle_xdr_tcp(ui_ctx_t *ctx, uint32_t now_ms)
{
    bool next = !ctx->dev_cfg.tcp_enabled;
    if (next && ctx->dev_cfg.tcp_password[0] == '\0') {
        // Provide a default non-empty password so XDR TCP can start immediately.
        (void)app_settings_set_tcp_password(CONFIG_WEB_ADMIN_DEFAULT_PASSWORD);
    }
    if (app_settings_set_tcp_enabled(next) != ESP_OK) {
        show_toast(ctx, "TCP save failed", now_ms);
        return;
    }
    if (next) {
        if (wifi_manager_is_enabled()) {
            esp_err_t err = xdr_tcp_start();
            show_toast(ctx, err == ESP_OK ? "XDR TCP: ON" : "XDR TCP: ERR", now_ms);
        } else {
            show_toast(ctx, "Enable Wi-Fi first", now_ms);
        }
    } else {
        xdr_tcp_stop();
        show_toast(ctx, "XDR TCP: OFF", now_ms);
    }
}

static void handle_menu_action(ui_ctx_t *ctx, uint32_t now_ms)
{
    switch ((ui_menu_item_t)ctx->menu_cursor) {
    case MENU_ITEM_SEEK_UP:
        ctx->view = UI_VIEW_MAIN;
        trigger_seek(ctx, true, now_ms);
        break;
    case MENU_ITEM_SEEK_DOWN:
        ctx->view = UI_VIEW_MAIN;
        trigger_seek(ctx, false, now_ms);
        break;
    case MENU_ITEM_DEEMPHASIS: {
        uint16_t next = (ctx->tuner_cfg.deemphasis_us == 50U) ? 75U : 50U;
        (void)app_settings_set_deemphasis(next);
        break;
    }
    case MENU_ITEM_AGC: {
        uint8_t next = (uint8_t)((ctx->tuner_cfg.agc_index + 1U) % 4U);
        (void)app_settings_set_agc_index(next);
        break;
    }
    case MENU_ITEM_IMS:
        (void)app_settings_set_xdr_eq(!ctx->tuner_cfg.ims_enabled, ctx->tuner_cfg.eq_enabled);
        break;
    case MENU_ITEM_EQ:
        (void)app_settings_set_xdr_eq(ctx->tuner_cfg.ims_enabled, !ctx->tuner_cfg.eq_enabled);
        break;
    case MENU_ITEM_STEREO_MODE:
        toggle_stereo_mode(ctx, now_ms);
        break;
    case MENU_ITEM_BACKLIGHT: {
        uint8_t next = (uint8_t)(ctx->cfg.backlight_pct + 10U);
        if (next > UI_BACKLIGHT_MAX_PCT) {
            next = UI_BACKLIGHT_MIN_PCT;
        }
        ctx->cfg.backlight_pct = next;
        (void)ui_display_set_backlight(next);
        (void)ui_storage_save_cfg(&ctx->cfg);
        break;
    }
    case MENU_ITEM_ROTATION: {
        ctx->cfg.rotation = (uint8_t)((ctx->cfg.rotation + 1U) % UI_ROTATION_COUNT);
        (void)ui_display_set_rotation(ctx->cfg.rotation);
        (void)ui_storage_save_cfg(&ctx->cfg);
        break;
    }
    case MENU_ITEM_WIFI: {
        bool next = !wifi_manager_is_enabled();
        (void)wifi_manager_set_enabled(next, true);
        show_toast(ctx, next ? "Wi-Fi: ON" : "Wi-Fi: OFF", now_ms);
        break;
    }
    case MENU_ITEM_XDR_TCP:
        toggle_xdr_tcp(ctx, now_ms);
        break;
    case MENU_ITEM_EXIT:
    default:
        ctx->view = UI_VIEW_MAIN;
        break;
    }
    ctx->force_redraw = true;
}

static void handle_input(ui_ctx_t *ctx, const ui_input_poll_t *in, uint32_t now_ms)
{
    if (ctx->view == UI_VIEW_MAIN) {
        if (in->rotary_steps != 0) {
            tune_by_steps(ctx, in->rotary_steps);
        }
        if (in->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_SHORT) {
            cycle_step(ctx, now_ms);
        } else if (in->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_LONG) {
            toggle_mute(ctx, now_ms);
        }
        if (in->key_events[UI_KEY_BAND] == UI_BTN_EVENT_SHORT) {
            cycle_band(ctx, now_ms);
        } else if (in->key_events[UI_KEY_BAND] == UI_BTN_EVENT_LONG) {
            trigger_seek(ctx, true, now_ms);
        }
        if (in->key_events[UI_KEY_BW] == UI_BTN_EVENT_SHORT) {
            cycle_bandwidth(ctx, now_ms);
        } else if (in->key_events[UI_KEY_BW] == UI_BTN_EVENT_LONG) {
            toggle_stereo_mode(ctx, now_ms);
        }
        if (in->key_events[UI_KEY_MODE] == UI_BTN_EVENT_SHORT) {
            ui_storage_get_presets(&ctx->presets);
            ctx->view = UI_VIEW_PRESETS;
            ctx->force_redraw = true;
        } else if (in->key_events[UI_KEY_MODE] == UI_BTN_EVENT_LONG) {
            ctx->view = UI_VIEW_MENU;
            ctx->force_redraw = true;
        }
        return;
    }

    if (ctx->view == UI_VIEW_PRESETS) {
        if (in->rotary_raw != 0) {
            int next = (int)ctx->preset_cursor + (int)in->rotary_raw;
            while (next < 0) next += (int)UI_PRESET_SLOTS;
            ctx->preset_cursor = (uint8_t)(next % (int)UI_PRESET_SLOTS);
            ctx->force_redraw = true;
        }
        if (in->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_SHORT) {
            const ui_preset_t *slot = &ctx->presets.slots[ctx->preset_cursor];
            if (ui_storage_preset_is_valid(slot)) {
                uint32_t dummy = 0;
                (void)app_settings_switch_band((tef_band_t)slot->band, &dummy);
                if (is_fm_like_band((tef_band_t)slot->band)) {
                    (void)app_settings_tune_fm(slot->freq_khz);
                } else {
                    (void)app_settings_tune_am(slot->freq_khz);
                }
                ctx->view = UI_VIEW_MAIN;
                show_toast(ctx, "Preset recalled", now_ms);
            } else {
                show_toast(ctx, "Empty slot (hold=save)", now_ms);
            }
        } else if (in->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_LONG) {
            const char *lbl = ctx->rds.has_ps ? ctx->rds.ps : tef_band_name(ctx->tuner.active_band);
            if (ui_storage_save_preset(ctx->preset_cursor,
                                       (uint8_t)ctx->tuner.active_band,
                                       ctx->tuner.status.frequency,
                                       lbl) == ESP_OK) {
                ui_storage_get_presets(&ctx->presets);
                show_toast(ctx, "Preset saved!", now_ms);
            }
        }
        if (in->key_events[UI_KEY_BW] == UI_BTN_EVENT_LONG) {
            (void)ui_storage_clear_preset(ctx->preset_cursor);
            ui_storage_get_presets(&ctx->presets);
            show_toast(ctx, "Preset cleared", now_ms);
        }
        if (in->key_events[UI_KEY_MODE] == UI_BTN_EVENT_SHORT) {
            ctx->view = UI_VIEW_SPECTRUM;
            ctx->spec_cursor_idx = 0;
            (void)tuner_spectrum_sweep_start(ctx->tuner.active_band, 0, 0, 0);
            ctx->force_redraw = true;
        } else if (in->key_events[UI_KEY_MODE] == UI_BTN_EVENT_LONG ||
                   in->key_events[UI_KEY_BAND] == UI_BTN_EVENT_SHORT) {
            ctx->view = UI_VIEW_MAIN;
            ctx->force_redraw = true;
        }
        return;
    }

    if (ctx->view == UI_VIEW_SPECTRUM) {
        if (ctx->sweep.total_points > 0 && ctx->spec_cursor_idx >= ctx->sweep.total_points) {
            ctx->spec_cursor_idx = (uint16_t)(ctx->sweep.total_points - 1U);
        }
        if (in->rotary_raw != 0 && ctx->sweep.total_points > 0) {
            int next = (int)ctx->spec_cursor_idx + (int)in->rotary_raw * 2;
            if (next < 0) next = 0;
            if (next >= (int)ctx->sweep.total_points) next = (int)ctx->sweep.total_points - 1;
            ctx->spec_cursor_idx = (uint16_t)next;
            ctx->force_redraw = true;
        }
        if (in->key_events[UI_KEY_BAND] == UI_BTN_EVENT_SHORT) {
            ctx->spec_cursor_idx = 0;
            (void)tuner_spectrum_sweep_start(ctx->tuner.active_band, 0, 0, 0);
            show_toast(ctx, "Scanning band...", now_ms);
        }
        if (in->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_SHORT && ctx->sweep.total_points > 0) {
            uint16_t cur_idx = ctx->spec_cursor_idx;
            if (cur_idx >= ctx->sweep.total_points) {
                cur_idx = (uint16_t)(ctx->sweep.total_points - 1U);
            }
            uint32_t target_khz = ctx->sweep.start_khz + (uint32_t)cur_idx * ctx->sweep.step_khz;
            tuner_spectrum_sweep_abort_for_tune();
            if (is_fm_like_band(ctx->sweep.band)) {
                (void)app_settings_tune_fm(target_khz);
            } else {
                (void)app_settings_tune_am(target_khz);
            }
            ctx->view = UI_VIEW_MAIN;
            ctx->force_redraw = true;
        }
        if (in->key_events[UI_KEY_MODE] == UI_BTN_EVENT_SHORT ||
            in->key_events[UI_KEY_MODE] == UI_BTN_EVENT_LONG) {
            if (tuner_spectrum_is_sweeping()) {
                tuner_spectrum_sweep_stop();
            }
            ctx->view = UI_VIEW_MAIN;
            ctx->force_redraw = true;
        }
        return;
    }

    if (ctx->view == UI_VIEW_MENU) {
        if (in->rotary_raw != 0) {
            int next = (int)ctx->menu_cursor + (int)in->rotary_raw;
            while (next < 0) next += (int)MENU_ITEM_COUNT;
            ctx->menu_cursor = (uint8_t)(next % (int)MENU_ITEM_COUNT);
            ctx->force_redraw = true;
        }
        if (in->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_SHORT) {
            handle_menu_action(ctx, now_ms);
        }
        if (in->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_LONG ||
            in->key_events[UI_KEY_MODE] == UI_BTN_EVENT_SHORT ||
            in->key_events[UI_KEY_MODE] == UI_BTN_EVENT_LONG ||
            in->key_events[UI_KEY_BAND] == UI_BTN_EVENT_SHORT) {
            ctx->view = UI_VIEW_MAIN;
            ctx->force_redraw = true;
        }
    }
}

// ---- Band-buffered scene rendering -----------------------------------------

static void render_top_bar(ui_gfx_t *g, const ui_ctx_t *ctx)
{
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    // Band pill
    ui_gfx_draw_badge(g, 4, 4, 38, 16, tef_band_name(ctx->tuner.active_band),
                      UI_COL_ACCENT, UI_COL_BG, UI_COL_ACCENT);

    // Step indicator
    char step_buf[12];
    uint32_t step = is_fm_like_band(ctx->tuner.active_band)
                    ? ui_storage_fm_step_khz(ctx->cfg.fm_step_idx)
                    : ui_storage_am_step_khz(ctx->cfg.am_step_idx);
    snprintf(step_buf, sizeof(step_buf), "%uk", (unsigned)step);
    ui_gfx_draw_badge(g, 46, 4, 34, 16, step_buf, UI_COL_CARD_ALT, UI_COL_TEXT, UI_COL_BORDER);

    // Bandwidth indicator
    char bw_buf[12];
    if (is_fm_like_band(ctx->tuner.active_band)) {
        if (ctx->tuner_cfg.fm_bandwidth_khz == 0U) {
            snprintf(bw_buf, sizeof(bw_buf), "AUTO");
        } else {
            snprintf(bw_buf, sizeof(bw_buf), "%uk", (unsigned)ctx->tuner_cfg.fm_bandwidth_khz);
        }
    } else {
        snprintf(bw_buf, sizeof(bw_buf), "%uk", (unsigned)ctx->tuner_cfg.am_bandwidth_khz);
    }
    ui_gfx_draw_badge(g, 84, 4, 38, 16, bw_buf, UI_COL_CARD_ALT, UI_COL_AMBER, UI_COL_BORDER);

    // Stereo / Mono / Mute badge
    if (ctx->tuner_cfg.muted) {
        ui_gfx_draw_badge(g, 126, 4, 36, 16, "MUTE", UI_COL_RED, UI_COL_TEXT, UI_COL_RED);
    } else if (ctx->tuner.status.stereo && ctx->tuner_cfg.audio_mode != TUNER_XDR_AUDIO_MODE_FORCED_MONO) {
        ui_gfx_draw_badge(g, 126, 4, 36, 16, "ST", UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
    } else {
        ui_gfx_draw_badge(g, 126, 4, 36, 16, "MONO", UI_COL_CARD_ALT, UI_COL_MUTED, UI_COL_BORDER);
    }

    // Wi-Fi status
    const char *wf_lbl = "OFF";
    uint16_t wf_col = UI_COL_MUTED;
    if (ctx->wifi_mode == WIFI_MGR_MODE_STA || ctx->wifi_mode == WIFI_MGR_MODE_APSTA) {
        wf_lbl = "STA";
        wf_col = UI_COL_ACCENT;
    } else if (ctx->wifi_mode == WIFI_MGR_MODE_AP) {
        wf_lbl = "AP";
        wf_col = UI_COL_AMBER;
    }
    ui_gfx_draw_badge(g, 168, 4, 32, 16, wf_lbl, UI_COL_CARD_ALT, wf_col, UI_COL_BORDER);

    // XDR-TCP status (TEFDeck link)
    uint16_t tcp_bg = ctx->tcp_connected ? UI_COL_GREEN : UI_COL_CARD_ALT;
    uint16_t tcp_fg = ctx->tcp_connected ? UI_COL_BG : (ctx->tcp_running ? UI_COL_ACCENT : UI_COL_MUTED);
    ui_gfx_draw_badge(g, 204, 4, 34, 16, "TCP", tcp_bg, tcp_fg,
                      ctx->tcp_running ? UI_COL_ACCENT : UI_COL_BORDER);

    // Battery icon & percent
    ui_gfx_draw_battery(g, 246, 6, ctx->battery.percent, ctx->battery.valid);
    if (ctx->battery.valid) {
        char bat_buf[8];
        snprintf(bat_buf, sizeof(bat_buf), "%u%%", (unsigned)ctx->battery.percent);
        ui_gfx_draw_text(g, 274, 8, bat_buf, UI_COL_TEXT, 1);
    } else {
        ui_gfx_draw_text(g, 274, 8, "USB", UI_COL_MUTED, 1);
    }
}

static void render_main_view(ui_gfx_t *g, const ui_ctx_t *ctx, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    render_top_bar(g, ctx);

    // ---- Frequency readout card (y: 28..94) ----
    ui_gfx_fill_rect(g, 4, 28, 312, 66, UI_COL_CARD);
    ui_gfx_draw_rect(g, 4, 28, 312, 66, UI_COL_BORDER);

    char freq_str[16];
    format_freq_str(ctx->tuner.active_band, ctx->tuner.status.frequency, freq_str, sizeof(freq_str));
    int16_t fw = ui_gfx_draw_big_freq(g, 14, 36, freq_str, 24, 44, 5, UI_COL_FREQ);

    const char *unit = is_fm_like_band(ctx->tuner.active_band) ? "MHz" : "kHz";
    ui_gfx_draw_text(g, (int16_t)(14 + fw + 6), 62, unit, UI_COL_ACCENT, 2);

    // Right-side DSP mini flags (DE, iMS, EQ, Offset)
    char meta[24];
    snprintf(meta, sizeof(meta), "DE:%u", (unsigned)ctx->tuner_cfg.deemphasis_us);
    ui_gfx_draw_text(g, 260, 34, meta, UI_COL_MUTED, 1);
    ui_gfx_draw_text(g, 260, 45, ctx->tuner_cfg.ims_enabled ? "iMS:ON" : "iMS:--",
                     ctx->tuner_cfg.ims_enabled ? UI_COL_GREEN : UI_COL_MUTED, 1);
    ui_gfx_draw_text(g, 260, 56, ctx->tuner_cfg.eq_enabled ? "EQ :ON" : "EQ :--",
                     ctx->tuner_cfg.eq_enabled ? UI_COL_GREEN : UI_COL_MUTED, 1);
    snprintf(meta, sizeof(meta), "OFF:%+d", (int)ctx->tuner.quality.offset);
    ui_gfx_draw_text(g, 250, 82, meta, UI_COL_MUTED, 1);

    if (ctx->tuner.seeking) {
        ui_gfx_draw_badge(g, 14, 82, 92, 10, "SEEKING...", UI_COL_AMBER, UI_COL_BG, UI_COL_AMBER);
    } else {
        char agc_buf[24];
        snprintf(agc_buf, sizeof(agc_buf), "AGC:%u  VOL:%u%%",
                 (unsigned)ctx->tuner_cfg.agc_index, (unsigned)ctx->tuner_cfg.volume);
        ui_gfx_draw_text(g, 14, 84, agc_buf, UI_COL_MUTED, 1);
    }

    // ---- Signal & Radio Meters card (y: 98..162) ----
    ui_gfx_fill_rect(g, 4, 98, 312, 64, UI_COL_CARD);
    ui_gfx_draw_rect(g, 4, 98, 312, 64, UI_COL_BORDER);

    // S-Meter dBf (level is dBf * 10, typical range 0..900 -> 0..90 dBf)
    int level_db10 = ctx->tuner.quality.level;
    int level_whole = level_db10 / 10;
    int level_frac = abs(level_db10 % 10);
    char sig_buf[32];
    snprintf(sig_buf, sizeof(sig_buf), "SIG %d.%d dBf  SNR %ddB",
             level_whole, level_frac, (int)ctx->tuner.quality.snr);
    ui_gfx_draw_text(g, 10, 103, sig_buf, UI_COL_TEXT, 1);

    int clamped_lvl = level_db10;
    if (clamped_lvl < 0) clamped_lvl = 0;
    if (clamped_lvl > 800) clamped_lvl = 800;
    uint8_t sig_segs = (uint8_t)((clamped_lvl * 24 + 400) / 800);
    ui_gfx_draw_segmented_bar(g, 10, 114, 300, 12, 24, sig_segs,
                              UI_COL_GREEN, UI_COL_YELLOW, UI_COL_RED);

    // WAM / USN / DEV (or MOD) compact row
    uint16_t wam_pct = ctx->tuner.quality.wam > 100U ? 100U : ctx->tuner.quality.wam;
    uint16_t usn_pct = ctx->tuner.quality.usn > 100U ? 100U : ctx->tuner.quality.usn;
    uint16_t mod_pct = ctx->tuner.quality.modulation > 100U ? 100U : ctx->tuner.quality.modulation;

    char meter_txt[20];
    snprintf(meter_txt, sizeof(meter_txt), "WAM %2u%%", (unsigned)wam_pct);
    ui_gfx_draw_text(g, 10, 132, meter_txt, UI_COL_MUTED, 1);
    ui_gfx_draw_segmented_bar(g, 10, 143, 92, 10, 10, (uint8_t)((wam_pct + 5U) / 10U),
                              UI_COL_ACCENT, UI_COL_AMBER, UI_COL_RED);

    snprintf(meter_txt, sizeof(meter_txt), "USN %2u%%", (unsigned)usn_pct);
    ui_gfx_draw_text(g, 112, 132, meter_txt, UI_COL_MUTED, 1);
    ui_gfx_draw_segmented_bar(g, 112, 143, 92, 10, 10, (uint8_t)((usn_pct + 5U) / 10U),
                              UI_COL_ACCENT, UI_COL_AMBER, UI_COL_RED);

    if (ctx->tuner.deviation_khz10 > 0U) {
        snprintf(meter_txt, sizeof(meter_txt), "DEV %2u.%uk",
                 (unsigned)(ctx->tuner.deviation_khz10 / 10U),
                 (unsigned)(ctx->tuner.deviation_khz10 % 10U));
        uint16_t dev_pct = (uint16_t)((ctx->tuner.deviation_khz10 * 100U) / 1000U);
        if (dev_pct > 100U) dev_pct = 100U;
        ui_gfx_draw_text(g, 214, 132, meter_txt, UI_COL_MUTED, 1);
        ui_gfx_draw_segmented_bar(g, 214, 143, 96, 10, 10, (uint8_t)((dev_pct + 5U) / 10U),
                                  UI_COL_GREEN, UI_COL_YELLOW, UI_COL_RED);
    } else {
        snprintf(meter_txt, sizeof(meter_txt), "MOD %2u%%", (unsigned)mod_pct);
        ui_gfx_draw_text(g, 214, 132, meter_txt, UI_COL_MUTED, 1);
        ui_gfx_draw_segmented_bar(g, 214, 143, 96, 10, 10, (uint8_t)((mod_pct + 5U) / 10U),
                                  UI_COL_GREEN, UI_COL_YELLOW, UI_COL_RED);
    }

    // ---- RDS panel (y: 166..222) ----
    ui_gfx_fill_rect(g, 4, 166, 312, 56, UI_COL_CARD);
    ui_gfx_draw_rect(g, 4, 166, 312, 56, ctx->rds.synced ? UI_COL_INDIGO : UI_COL_BORDER);

    char pi_buf[16];
    snprintf(pi_buf, sizeof(pi_buf), "PI:%s", ctx->rds.has_pi ? ctx->rds.pi : "----");
    ui_gfx_draw_text(g, 10, 172, pi_buf, ctx->rds.has_pi ? UI_COL_ACCENT : UI_COL_MUTED, 1);

    const char *ps_str = ctx->rds.has_ps ? ctx->rds.ps : "--------";
    ui_gfx_draw_text_clipped(g, 66, 170, 120, ps_str, UI_COL_TEXT, 2);

    const char *pty_str = (ctx->rds.has_pty && ctx->rds.pty < 32U) ? s_pty_names[ctx->rds.pty] : "--";
    ui_gfx_draw_text_clipped(g, 196, 172, 114, pty_str, UI_COL_AMBER, 1);

    // RDS flags row: TP, TA, M/S, AF count
    ui_gfx_draw_badge(g, 10, 190, 26, 13, "TP",
                      ctx->rds.tp ? UI_COL_ACCENT : UI_COL_CARD_ALT,
                      ctx->rds.tp ? UI_COL_BG : UI_COL_MUTED, UI_COL_BORDER);
    ui_gfx_draw_badge(g, 40, 190, 26, 13, "TA",
                      ctx->rds.ta ? UI_COL_RED : UI_COL_CARD_ALT,
                      ctx->rds.ta ? UI_COL_TEXT : UI_COL_MUTED, UI_COL_BORDER);
    const char *ms_lbl = ctx->rds.has_ms ? (ctx->rds.ms ? "MUS" : "SPC") : "M/S";
    ui_gfx_draw_badge(g, 70, 190, 32, 13, ms_lbl,
                      ctx->rds.has_ms ? UI_COL_INDIGO : UI_COL_CARD_ALT,
                      ctx->rds.has_ms ? UI_COL_BG : UI_COL_MUTED, UI_COL_BORDER);
    char af_buf[12];
    snprintf(af_buf, sizeof(af_buf), "AF:%u", (unsigned)ctx->rds.af_count);
    ui_gfx_draw_badge(g, 106, 190, 42, 13, af_buf,
                      ctx->rds.af_count > 0 ? UI_COL_CARD_ALT : UI_COL_BG,
                      ctx->rds.af_count > 0 ? UI_COL_GREEN : UI_COL_MUTED, UI_COL_BORDER);

    // Scrolling RadioText line
    if (ctx->rds.has_rt && ctx->rds.rt[0] != '\0') {
        size_t rt_len = strlen(ctx->rds.rt);
        const char *rt_ptr = ctx->rds.rt;
        if (rt_len > 48U) {
            size_t off = ctx->rt_scroll_offset % rt_len;
            rt_ptr = ctx->rds.rt + off;
        }
        ui_gfx_draw_text_clipped(g, 10, 208, 300, rt_ptr, UI_COL_TEXT, 1);
    } else {
        ui_gfx_draw_text(g, 10, 208, "RT: waiting for RDS RadioText...", UI_COL_MUTED, 1);
    }

    // ---- Footer hint or toast (y: 225..239) ----
    if (now_ms < ctx->toast_until_ms && ctx->toast[0] != '\0') {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, ctx->toast, UI_COL_BG, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 "BND:Band/Seek  BW:BW/St  MOD:Mem/Menu  ENC:Step/Mute",
                                 UI_COL_MUTED, 1);
    }
}

static void render_presets_view(ui_gfx_t *g, const ui_ctx_t *ctx, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_draw_text(g, 8, 8, "MEMORY PRESETS (16 SLOTS)", UI_COL_ACCENT, 1);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    uint8_t page_start = (uint8_t)((ctx->preset_cursor / 8U) * 8U);
    for (uint8_t i = 0; i < 8U; i++) {
        uint8_t idx = (uint8_t)(page_start + i);
        int16_t ry = (int16_t)(30 + i * 23);
        bool sel = (idx == ctx->preset_cursor);
        ui_gfx_fill_rect(g, 6, ry, 308, 20, sel ? UI_COL_ACCENT : UI_COL_CARD);
        ui_gfx_draw_rect(g, 6, ry, 308, 20, sel ? UI_COL_TEXT : UI_COL_BORDER);

        uint16_t fg = sel ? UI_COL_BG : UI_COL_TEXT;
        const ui_preset_t *slot = &ctx->presets.slots[idx];
        char line[48];
        if (ui_storage_preset_is_valid(slot)) {
            char fbuf[16];
            format_freq_str((tef_band_t)slot->band, slot->freq_khz, fbuf, sizeof(fbuf));
            snprintf(line, sizeof(line), "#%02u %-4s %8s  %s",
                     (unsigned)(idx + 1U),
                     tef_band_name((tef_band_t)slot->band),
                     fbuf,
                     slot->label);
        } else {
            snprintf(line, sizeof(line), "#%02u ----  (empty)", (unsigned)(idx + 1U));
            if (!sel) fg = UI_COL_MUTED;
        }
        ui_gfx_draw_text_clipped(g, 12, (int16_t)(ry + 6), 296, line, fg, 1);
    }

    if (now_ms < ctx->toast_until_ms && ctx->toast[0] != '\0') {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, ctx->toast, UI_COL_BG, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 "ENC:Recall  HoldENC:Save  HoldBW:Clear  MOD:Spec",
                                 UI_COL_MUTED, 1);
    }
}

static void render_spectrum_view(ui_gfx_t *g, const ui_ctx_t *ctx)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    char hdr[48];
    snprintf(hdr, sizeof(hdr), "SPECTRUM %s (%u/%u)%s",
             tef_band_name(ctx->sweep.band),
             (unsigned)ctx->sweep.scanned_points,
             (unsigned)ctx->sweep.total_points,
             ctx->sweep.running ? " SCAN" : " DONE");
    ui_gfx_draw_text_clipped(g, 8, 8, 304, hdr, UI_COL_ACCENT, 1);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    // Spectrum plot frame (x: 10..310, y: 32..192, h=160)
    const int16_t px = 10;
    const int16_t py = 32;
    const int16_t pw = 300;
    const int16_t ph = 158;
    ui_gfx_fill_rect(g, px, py, pw, ph, UI_COL_CARD);
    ui_gfx_draw_rect(g, px, py, pw, ph, UI_COL_BORDER);

    // Horizontal grid lines
    for (int i = 1; i < 4; i++) {
        ui_gfx_hline(g, (int16_t)(px + 1), (int16_t)(py + (ph * i) / 4), (int16_t)(pw - 2), UI_COL_CARD_ALT);
    }

    uint16_t total = ctx->sweep.total_points;
    if (total > 0U) {
        for (int16_t x = 0; x < pw - 2; x++) {
            uint16_t idx = (uint16_t)(((uint32_t)x * total) / (uint32_t)(pw - 2));
            if (idx >= TUNER_SWEEP_MAX_POINTS) {
                idx = TUNER_SWEEP_MAX_POINTS - 1U;
            }
            int16_t lv = ctx->sweep.levels_db10[idx];
            if (lv == TUNER_SWEEP_LEVEL_NONE) {
                continue;
            }
            int clamped = lv;
            if (clamped < 0) clamped = 0;
            if (clamped > 800) clamped = 800;
            int16_t bar_h = (int16_t)((clamped * (ph - 4)) / 800);
            if (bar_h > 0) {
                uint16_t col = (clamped > 500) ? UI_COL_GREEN : ((clamped > 250) ? UI_COL_ACCENT : UI_COL_INDIGO);
                ui_gfx_vline(g, (int16_t)(px + 1 + x), (int16_t)(py + ph - 2 - bar_h), bar_h, col);
            }
        }

        // Draw cursor line and selected frequency readout (clamped to sweep bounds)
        uint16_t cur_idx = ctx->spec_cursor_idx;
        if (cur_idx >= total) {
            cur_idx = (uint16_t)(total - 1U);
        }
        int16_t cx = (int16_t)(px + 1 + ((uint32_t)cur_idx * (uint32_t)(pw - 2)) / total);
        if (cx > (int16_t)(px + pw - 2)) {
            cx = (int16_t)(px + pw - 2);
        }
        ui_gfx_vline(g, cx, (int16_t)(py + 1), (int16_t)(ph - 2), UI_COL_AMBER);

        uint32_t sel_khz = ctx->sweep.start_khz + (uint32_t)cur_idx * ctx->sweep.step_khz;
        int16_t sel_lv = (cur_idx < TUNER_SWEEP_MAX_POINTS)
                         ? ctx->sweep.levels_db10[cur_idx]
                         : TUNER_SWEEP_LEVEL_NONE;
        char fbuf[16];
        char info[48];
        format_freq_str(ctx->sweep.band, sel_khz, fbuf, sizeof(fbuf));
        if (sel_lv != TUNER_SWEEP_LEVEL_NONE) {
            snprintf(info, sizeof(info), "CUR: %s %s  %d.%d dBf",
                     fbuf, is_fm_like_band(ctx->sweep.band) ? "MHz" : "kHz",
                     sel_lv / 10, abs(sel_lv % 10));
        } else {
            snprintf(info, sizeof(info), "CUR: %s %s",
                     fbuf, is_fm_like_band(ctx->sweep.band) ? "MHz" : "kHz");
        }
        ui_gfx_draw_text(g, 10, 200, info, UI_COL_AMBER, 1);
    }

    ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
    ui_gfx_draw_text_clipped(g, 6, 228, 308, "ROT:Cursor  ENC:Tune  BND:Rescan  MOD:Back", UI_COL_MUTED, 1);
}

static void format_menu_item(const ui_ctx_t *ctx, ui_menu_item_t item, char *buf, size_t len)
{
    static const char *const k_rot_names[4] = { "0 deg", "180 deg", "Flip-X", "Flip-Y" };
    switch (item) {
    case MENU_ITEM_SEEK_UP:
        snprintf(buf, len, "Auto Seek UP");
        break;
    case MENU_ITEM_SEEK_DOWN:
        snprintf(buf, len, "Auto Seek DOWN");
        break;
    case MENU_ITEM_DEEMPHASIS:
        snprintf(buf, len, "De-emphasis      : %u us", (unsigned)ctx->tuner_cfg.deemphasis_us);
        break;
    case MENU_ITEM_AGC:
        snprintf(buf, len, "RF AGC Level     : %u", (unsigned)ctx->tuner_cfg.agc_index);
        break;
    case MENU_ITEM_IMS:
        snprintf(buf, len, "iMS Multipath    : %s", ctx->tuner_cfg.ims_enabled ? "ON" : "OFF");
        break;
    case MENU_ITEM_EQ:
        snprintf(buf, len, "Channel EQ       : %s", ctx->tuner_cfg.eq_enabled ? "ON" : "OFF");
        break;
    case MENU_ITEM_STEREO_MODE:
        snprintf(buf, len, "Audio Output     : %s",
                 ctx->tuner_cfg.audio_mode == TUNER_XDR_AUDIO_MODE_FORCED_MONO ? "MONO" : "STEREO");
        break;
    case MENU_ITEM_BACKLIGHT:
        snprintf(buf, len, "Backlight        : %u%%", (unsigned)ctx->cfg.backlight_pct);
        break;
    case MENU_ITEM_ROTATION:
        snprintf(buf, len, "Screen Rotation  : %s", k_rot_names[ctx->cfg.rotation & 0x03U]);
        break;
    case MENU_ITEM_WIFI:
        snprintf(buf, len, "Wi-Fi Radio      : %s",
                 ctx->wifi_mode == WIFI_MGR_MODE_OFF ? "OFF" : "ON");
        break;
    case MENU_ITEM_XDR_TCP:
        snprintf(buf, len, "XDR TCP Server   : %s", ctx->dev_cfg.tcp_enabled ? "ON" : "OFF");
        break;
    case MENU_ITEM_EXIT:
    default:
        snprintf(buf, len, "< Exit Settings >");
        break;
    }
}

static void render_menu_view(ui_gfx_t *g, const ui_ctx_t *ctx)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_draw_text(g, 8, 8, "TUNER & SYSTEM SETTINGS", UI_COL_ACCENT, 1);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    const uint8_t visible = 8U;
    uint8_t top = 0U;
    if (ctx->menu_cursor >= visible) {
        top = (uint8_t)(ctx->menu_cursor - visible + 1U);
    }

    for (uint8_t row = 0; row < visible; row++) {
        uint8_t idx = (uint8_t)(top + row);
        if (idx >= MENU_ITEM_COUNT) {
            break;
        }
        int16_t ry = (int16_t)(30 + row * 23);
        bool sel = (idx == ctx->menu_cursor);
        ui_gfx_fill_rect(g, 6, ry, 308, 20, sel ? UI_COL_ACCENT : UI_COL_CARD);
        ui_gfx_draw_rect(g, 6, ry, 308, 20, sel ? UI_COL_TEXT : UI_COL_BORDER);

        char line[48];
        format_menu_item(ctx, (ui_menu_item_t)idx, line, sizeof(line));
        ui_gfx_draw_text_clipped(g, 14, (int16_t)(ry + 6), 292, line,
                                 sel ? UI_COL_BG : UI_COL_TEXT, 1);
    }

    ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
    ui_gfx_draw_text_clipped(g, 6, 228, 308, "ROT:Select  ENC:Toggle/Apply  MOD:Back", UI_COL_MUTED, 1);
}

static void render_frame(const ui_ctx_t *ctx, uint32_t now_ms)
{
    ui_gfx_t g;
    uint8_t buf_idx = 0U;
    for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
        int16_t h = (int16_t)(UI_GFX_SCREEN_H - y);
        if (h > UI_GFX_BAND_H) {
            h = UI_GFX_BAND_H;
        }
        uint16_t *buf = s_band_buf[buf_idx];
        ui_gfx_begin_band(&g, buf, UI_GFX_SCREEN_W, y, h);

        switch (ctx->view) {
        case UI_VIEW_PRESETS:
            render_presets_view(&g, ctx, now_ms);
            break;
        case UI_VIEW_SPECTRUM:
            render_spectrum_view(&g, ctx);
            break;
        case UI_VIEW_MENU:
            render_menu_view(&g, ctx);
            break;
        case UI_VIEW_MAIN:
        default:
            render_main_view(&g, ctx, now_ms);
            break;
        }

        // Wait for the previous band's async SPI DMA to finish inside flush,
        // then start DMA on `buf` while the next iteration renders into the
        // alternate ping-pong buffer.
        (void)ui_display_flush_band(y, h, buf);
        buf_idx ^= 1U;
    }
    ui_display_wait_done();
}

static void snapshot_shared_state(ui_ctx_t *ctx)
{
    ctx->tuner = tuner_controller_get_state();
    tuner_controller_get_rds_state(&ctx->rds);
    app_settings_get_tuner(&ctx->tuner_cfg);
    app_settings_get_device(&ctx->dev_cfg);
    ctx->wifi_mode = wifi_manager_get_mode();
    ctx->tcp_running = xdr_tcp_is_running();
    ctx->tcp_connected = xdr_tcp_is_client_connected();

    if (ctx->view == UI_VIEW_SPECTRUM) {
        tuner_spectrum_get_sweep(&ctx->sweep);
    }

    // Keep hardware amp mute pin synchronized even when muted via Web/XDR-TCP.
    if (ctx->tuner_cfg.muted != ctx->last_amp_muted) {
        ui_display_set_amp_mute(ctx->tuner_cfg.muted);
        ctx->last_amp_muted = ctx->tuner_cfg.muted;
    }
}

static void ui_task_fn(void *arg)
{
    (void)arg;
    ui_ctx_t *ctx = calloc(1, sizeof(ui_ctx_t));
    if (ctx == NULL) {
        ESP_LOGE(TAG, "failed to allocate UI context");
        s_ui_running = false;
        s_ui_task = NULL;
        vTaskDelete(NULL);
        return;
    }

    ui_storage_get_cfg(&ctx->cfg);
    ui_storage_get_presets(&ctx->presets);
    ui_input_sample_battery(&ctx->battery);
    ctx->force_redraw = true;

    uint32_t last_render_ms = 0;
    uint32_t last_bat_ms = 0;

    while (s_ui_running) {
        uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);

        ui_input_poll_t in;
        ui_input_poll(&in);
        bool had_input = (in.rotary_raw != 0 || in.rotary_steps != 0);
        for (int i = 0; i < UI_KEY_COUNT; i++) {
            if (in.key_events[i] != UI_BTN_EVENT_NONE) {
                had_input = true;
            }
        }
        if (had_input) {
            snapshot_shared_state(ctx);
            handle_input(ctx, &in, now_ms);
        }

        if (now_ms - last_bat_ms >= UI_BAT_SAMPLE_MS) {
            ui_input_sample_battery(&ctx->battery);
            last_bat_ms = now_ms;
        }

        if (ctx->force_redraw || (now_ms - last_render_ms >= UI_RENDER_INTERVAL_MS)) {
            snapshot_shared_state(ctx);
            if ((now_ms - ctx->rt_scroll_tick) >= 350U) {
                ctx->rt_scroll_offset++;
                ctx->rt_scroll_tick = now_ms;
            }
            render_frame(ctx, now_ms);
            ctx->force_redraw = false;
            last_render_ms = now_ms;
        }

        vTaskDelay(pdMS_TO_TICKS(UI_INPUT_POLL_MS));
    }

    free(ctx);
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

    (void)ui_storage_init();
    ui_display_cfg_t cfg;
    ui_storage_get_cfg(&cfg);

    size_t bytes = (size_t)UI_GFX_SCREEN_W * (size_t)UI_GFX_BAND_H * sizeof(uint16_t);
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

    esp_err_t err = ui_display_init(cfg.rotation, cfg.backlight_pct);
    if (err != ESP_OK) {
        free_band_buffers();
        return err;
    }

    err = ui_input_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "UI input init returned %s; continuing with display only", esp_err_to_name(err));
    }

    s_ui_running = true;
    if (xTaskCreate(ui_task_fn, "ui_app", UI_TASK_STACK_BYTES, NULL, UI_TASK_PRIO, &s_ui_task) != pdPASS) {
        s_ui_running = false;
        s_ui_task = NULL;
        free_band_buffers();
        ESP_LOGE(TAG, "failed to spawn ui_app task");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Local TFT UI started (%s)", BOARD_DISPLAY_NAME);
    return ESP_OK;
}

void ui_app_stop(void)
{
    s_ui_running = false;
}
