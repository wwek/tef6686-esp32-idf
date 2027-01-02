// Layer 4 Screen Profile: 320x240 RGB565 Precision Radio Instrument Layout.
// Shared identically by pe5pvb_esp32_ili9341 and dp666 (and any future
// 320x240 color TFT board). Zero hardware or Layer 1 header dependencies.
#include "ui_layout.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static void demod_badge_colors(uint8_t demod, uint16_t *bg, uint16_t *fg, uint16_t *border)
{
    switch (demod) {
    case UI_DEMOD_USB:
    case UI_DEMOD_LSB:
        *bg = UI_COL_GREEN;
        *fg = UI_COL_BG;
        *border = UI_COL_GREEN;
        break;
    case UI_DEMOD_CW:
    case UI_DEMOD_RTTY:
    case UI_DEMOD_PSK:
        *bg = UI_COL_INDIGO;
        *fg = UI_COL_BG;
        *border = UI_COL_ACCENT;
        break;
    case UI_DEMOD_SAM:
        *bg = UI_COL_ORANGE;
        *fg = UI_COL_BG;
        *border = UI_COL_ORANGE;
        break;
    case UI_DEMOD_AM:
        *bg = UI_COL_AMBER;
        *fg = UI_COL_BG;
        *border = UI_COL_AMBER;
        break;
    case UI_DEMOD_NFM:
        *bg = UI_COL_INDIGO;
        *fg = UI_COL_BG;
        *border = UI_COL_INDIGO;
        break;
    case UI_DEMOD_WFM:
    default:
        *bg = UI_COL_CARD_ALT;
        *fg = UI_COL_ACCENT;
        *border = UI_COL_ACCENT;
        break;
    }
}

static void render_top_bar(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    // Band pill (x: 2..30, w=28)
    ui_gfx_draw_badge(g, 2, 4, 28, 16, ui_band_short_name(vm->radio.band),
                      UI_COL_ACCENT, UI_COL_BG, UI_COL_ACCENT);

    // Demod mode pill (x: 31..61, w=30)
    uint16_t mode_bg = UI_COL_CARD_ALT;
    uint16_t mode_fg = UI_COL_ACCENT;
    uint16_t mode_bd = UI_COL_BORDER;
    demod_badge_colors(vm->radio.demod, &mode_bg, &mode_fg, &mode_bd);
    ui_gfx_draw_badge(g, 31, 4, 30, 16, ui_demod_short_name(vm->radio.demod),
                      mode_bg, mode_fg, mode_bd);

    // Step indicator (x: 62..94, w=32)
    char step_buf[12];
    ui_format_step_short(ui_presenter_active_step_hz(vm), step_buf, sizeof(step_buf));
    ui_gfx_draw_badge(g, 62, 4, 32, 16, step_buf, UI_COL_CARD_ALT, UI_COL_TEXT, UI_COL_BORDER);

    // Bandwidth indicator (x: 95..127, w=32)
    char bw_buf[12];
    ui_format_bw_short(&vm->radio, bw_buf, sizeof(bw_buf));
    uint16_t bw_fg = (vm->radio.demod == UI_DEMOD_CW && vm->radio.cw_narrow)
                     ? UI_COL_GREEN : UI_COL_AMBER;
    uint16_t bw_bd = vm->bw_preview.active ? UI_COL_ACCENT : UI_COL_BORDER;
    ui_gfx_draw_badge(g, 95, 4, 32, 16, bw_buf, UI_COL_CARD_ALT, bw_fg, bw_bd);

    // Key-lock / Mute / POLAR / Stereo / SAM-side / SSB-AGC status pill (x: 128..164, w=36)
    if (vm->key_locked) {
        bool flash = ui_time_before(now_ms, vm->lock_flash_until_ms);
        ui_gfx_draw_badge(g, 128, 4, 36, 16, "LOCK",
                          flash ? UI_COL_RED : UI_COL_AMBER,
                          flash ? UI_COL_TEXT : UI_COL_BG,
                          flash ? UI_COL_TEXT : UI_COL_AMBER);
    } else if (vm->radio.muted) {
        ui_gfx_draw_badge(g, 128, 4, 36, 16, "MUTE", UI_COL_RED, UI_COL_TEXT, UI_COL_RED);
    } else if (vm->radio.polar_active && vm->radio.demod == UI_DEMOD_WFM) {
        if (vm->radio.polar_locked) {
            ui_gfx_draw_badge(g, 128, 4, 36, 16, "POLAR", UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
        } else {
            ui_gfx_draw_badge(g, 128, 4, 36, 16, "POLAR", UI_COL_CARD_ALT, UI_COL_AMBER, UI_COL_AMBER);
        }
    } else if (vm->radio.demod == UI_DEMOD_CW && vm->radio.cw_narrow) {
        ui_gfx_draw_badge(g, 128, 4, 36, 16, "NAR", UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
    } else if (!ui_band_is_fm_like(vm->radio.band) && vm->radio.am_nr) {
        ui_gfx_draw_badge(g, 128, 4, 36, 16, "NR", UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
    } else if (vm->radio.demod == UI_DEMOD_SAM) {
        ui_gfx_draw_badge(g, 128, 4, 36, 16, ui_sam_side_name(vm->radio.sam_side),
                          UI_COL_CARD_ALT, UI_COL_ORANGE, UI_COL_ORANGE);
    } else if (ui_demod_is_ssb_family(vm->radio.demod)) {
        ui_gfx_draw_badge(g, 128, 4, 36, 16, vm->radio.ssb_agc_fast ? "FAST" : "SLOW",
                          UI_COL_CARD_ALT,
                          vm->radio.ssb_agc_fast ? UI_COL_ACCENT : UI_COL_MUTED,
                          UI_COL_BORDER);
    } else if (vm->radio.demod == UI_DEMOD_WFM && vm->radio.stereo && !vm->radio.forced_mono) {
        ui_gfx_draw_badge(g, 128, 4, 36, 16, "ST", UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
    } else {
        ui_gfx_draw_badge(g, 128, 4, 36, 16, "MONO", UI_COL_CARD_ALT, UI_COL_MUTED, UI_COL_BORDER);
    }

    // Wi-Fi status (x: 166..190, w=24)
    const char *wf_lbl = "OFF";
    uint16_t wf_col = UI_COL_MUTED;
    if (vm->radio.wifi_mode == 2U || vm->radio.wifi_mode == 3U) {
        wf_lbl = "STA";
        wf_col = UI_COL_ACCENT;
    } else if (vm->radio.wifi_mode == 1U) {
        wf_lbl = "AP";
        wf_col = UI_COL_AMBER;
    }
    ui_gfx_draw_badge(g, 166, 4, 24, 16, wf_lbl, UI_COL_CARD_ALT, wf_col, UI_COL_BORDER);

    // XDR-TCP status (x: 192..216, w=24)
    uint16_t tcp_bg = vm->radio.tcp_connected ? UI_COL_GREEN : UI_COL_CARD_ALT;
    uint16_t tcp_fg = vm->radio.tcp_connected ? UI_COL_BG : (vm->radio.tcp_running ? UI_COL_ACCENT : UI_COL_MUTED);
    ui_gfx_draw_badge(g, 192, 4, 24, 16, "TCP", tcp_bg, tcp_fg,
                      vm->radio.tcp_running ? UI_COL_ACCENT : UI_COL_BORDER);

    // Clock badge (x: 218..254, w=36) using configured local timezone offset
    char clk_buf[8];
    if (vm->radio.time_valid) {
        uint8_t lh = 0U, lm = 0U;
        ui_apply_tz_offset(vm->radio.time_hour, vm->radio.time_minute,
                           vm->cfg.tz_offset_min, &lh, &lm);
        snprintf(clk_buf, sizeof(clk_buf), "%02u:%02u", (unsigned)lh, (unsigned)lm);
    } else {
        snprintf(clk_buf, sizeof(clk_buf), "--:--");
    }
    ui_gfx_draw_badge(g, 218, 4, 36, 16, clk_buf, UI_COL_CARD_ALT,
                      vm->radio.time_valid ? UI_COL_TEXT : UI_COL_MUTED, UI_COL_BORDER);

    // Battery icon & mode readout (x: 258..318): %, x.xxV, or Off
    if (vm->cfg.battery_mode != UI_BAT_DISPLAY_OFF) {
        ui_gfx_draw_battery(g, 258, 6, vm->battery.percent, vm->battery.valid);
        if (vm->battery.valid) {
            uint16_t bcol = vm->battery.low_battery ? UI_COL_RED : UI_COL_TEXT;
            char bat_buf[10];
            if (vm->cfg.battery_mode == UI_BAT_DISPLAY_VOLT) {
                uint16_t v_whole = vm->battery.voltage_mv / 1000U;
                uint16_t v_centi = (vm->battery.voltage_mv % 1000U) / 10U;
                snprintf(bat_buf, sizeof(bat_buf), "%u.%02uV", (unsigned)v_whole, (unsigned)v_centi);
            } else {
                snprintf(bat_buf, sizeof(bat_buf), "%u%%", (unsigned)vm->battery.percent);
            }
            ui_gfx_draw_text(g, 285, 8, bat_buf, bcol, 1);
        } else {
            ui_gfx_draw_text(g, 286, 8, "USB", UI_COL_MUTED, 1);
        }
    }
}

static void render_direct_entry_overlay(ui_gfx_t *g, const ui_vm_t *vm)
{
    ui_gfx_fill_rect(g, 16, 30, 288, 62, UI_COL_CARD_ALT);
    ui_gfx_draw_rect(g, 16, 30, 288, 62, UI_COL_ACCENT);

    char hdr[36];
    snprintf(hdr, sizeof(hdr), "DIRECT FREQ (%s):", ui_band_short_name(vm->radio.band));
    ui_gfx_draw_text(g, 26, 36, hdr, UI_COL_ACCENT, 1);

    char input_line[24];
    snprintf(input_line, sizeof(input_line), "%s_", vm->direct.digits);
    ui_gfx_draw_text(g, 26, 50, input_line, UI_COL_FREQ, 2);

    char preview[32];
    if (vm->direct.preview_valid) {
        char fbuf[16];
        ui_format_freq_str(vm->radio.band, vm->direct.preview_khz, fbuf, sizeof(fbuf));
        snprintf(preview, sizeof(preview), "-> %s %s", fbuf,
                 ui_band_is_fm_like(vm->radio.band) ? "MHz" : "kHz");
        ui_gfx_draw_text(g, 166, 54, preview, UI_COL_GREEN, 1);
    } else {
        ui_gfx_draw_text(g, 166, 54, "Out of range", UI_COL_AMBER, 1);
    }

    ui_gfx_draw_text(g, 26, 78, "ENT/ENC:Tune   DX:Del   ROT:Cancel", UI_COL_MUTED, 1);
}

static void render_bw_preview_overlay(ui_gfx_t *g, const ui_vm_t *vm)
{
    const ui_bw_preview_t *bp = &vm->bw_preview;
    if (!bp->active || bp->count == 0U) {
        return;
    }

    // Floating preview card sits cleanly below the S-Meter ruler (y: 133..220)
    // so frequency, 24-segment S-Meter, and 0..80 dB scale ticks stay fully visible.
    ui_gfx_fill_rect(g, 8, 133, 304, 88, UI_COL_CARD_ALT);
    ui_gfx_draw_rect(g, 8, 133, 304, 88, UI_COL_ACCENT);
    ui_gfx_draw_rect(g, 9, 134, 302, 86, UI_COL_BORDER);

    const char *kind_hdr = (bp->kind == UI_BW_KIND_FM) ? "BW PREVIEW (FM 17-STEP)" :
                           (bp->kind == UI_BW_KIND_NFM) ? "BW PREVIEW (NFM 5-STEP)" :
                           "BW PREVIEW (AM/SSB 14-STEP)";
    ui_gfx_draw_text(g, 16, 139, kind_hdr, UI_COL_ACCENT, 1);

    char cur_lbl[12];
    ui_bw_preview_item_label(bp->kind, bp->cursor_idx, cur_lbl, sizeof(cur_lbl));
    char cur_full[16];
    if (strcmp(cur_lbl, "AUTO") == 0) {
        snprintf(cur_full, sizeof(cur_full), "AUTO");
    } else {
        snprintf(cur_full, sizeof(cur_full), "%sHz", cur_lbl);
    }
    int16_t cw = (int16_t)(strlen(cur_full) * 12U - 2U);
    ui_gfx_draw_text(g, (int16_t)(304 - cw), 137, cur_full, UI_COL_FREQ, 2);

    // 5-pill carousel centered on cursor_idx (cyclic wrap)
    const int16_t pill_w = 52;
    const int16_t pill_h = 22;
    const int16_t pill_gap = 6;
    const int16_t base_x = 18;
    const int16_t pill_y = 158;
    for (int offset = -2; offset <= 2; offset++) {
        int idx = ((int)bp->cursor_idx + offset) % (int)bp->count;
        if (idx < 0) idx += (int)bp->count;
        char lbl[12];
        ui_bw_preview_item_label(bp->kind, (uint8_t)idx, lbl, sizeof(lbl));
        int16_t px = (int16_t)(base_x + (offset + 2) * (pill_w + pill_gap));
        bool is_sel = (offset == 0);
        bool is_orig = ((uint8_t)idx == bp->orig_idx);
        uint16_t bg = is_sel ? UI_COL_ACCENT : UI_COL_CARD;
        uint16_t fg = is_sel ? UI_COL_BG : (is_orig ? UI_COL_AMBER : UI_COL_TEXT);
        uint16_t bd = is_sel ? UI_COL_FREQ : (is_orig ? UI_COL_AMBER : UI_COL_BORDER);
        ui_gfx_draw_badge(g, px, pill_y, pill_w, pill_h, lbl, bg, fg, bd);
    }

    // Index counter + original bandwidth tag + horizontal position track
    char orig_lbl[12];
    char stat_buf[36];
    ui_bw_preview_item_label(bp->kind, bp->orig_idx, orig_lbl, sizeof(orig_lbl));
    snprintf(stat_buf, sizeof(stat_buf), "%u/%u  orig:%s",
             (unsigned)(bp->cursor_idx + 1U), (unsigned)bp->count, orig_lbl);
    ui_gfx_draw_text(g, 18, 187, stat_buf, UI_COL_AMBER, 1);

    const int16_t track_x = 148;
    const int16_t track_y = 188;
    const int16_t track_w = 154;
    ui_gfx_fill_rect(g, track_x, track_y, track_w, 5, UI_COL_BG);
    ui_gfx_draw_rect(g, track_x, track_y, track_w, 5, UI_COL_BORDER);
    int16_t thumb_w = (int16_t)(track_w / (int16_t)bp->count);
    if (thumb_w < 8) thumb_w = 8;
    int16_t span = (int16_t)(track_w - thumb_w - 2);
    int16_t thumb_x = (bp->count > 1U)
        ? (int16_t)(track_x + 1 + ((int32_t)bp->cursor_idx * span) / (int32_t)(bp->count - 1U))
        : (int16_t)(track_x + 1);
    ui_gfx_fill_rect(g, thumb_x, (int16_t)(track_y + 1), thumb_w, 3, UI_COL_ACCENT);

    ui_gfx_draw_text_clipped(g, 18, 204, 286,
                             "ROT:Live Audition   ENC:Save   MOD:Revert (5s)",
                             UI_COL_MUTED, 1);
}

static int16_t big_freq_char_x(int16_t start_x, const char *freq_str, int8_t target_idx,
                               int16_t digit_w, int16_t thick)
{
    int16_t cx = start_x;
    int16_t gap = (int16_t)(thick + 2);
    int16_t dot = (int16_t)(thick + 1);
    for (int8_t i = 0; i < target_idx && freq_str[i] != '\0'; i++) {
        if (freq_str[i] == '.') {
            cx = (int16_t)(cx + dot + 4);
        } else if (freq_str[i] == ' ') {
            cx = (int16_t)(cx + digit_w / 2);
        } else {
            cx = (int16_t)(cx + digit_w + gap);
        }
    }
    return cx;
}

static uint8_t smeter_segments_for_db10(int16_t level_db10)
{
    int clamped = level_db10;
    if (clamped < 0) clamped = 0;
    if (clamped > 800) clamped = 800;
    return (uint8_t)((clamped * 24 + 400) / 800);
}

static void render_fm_rds_card(ui_gfx_t *g, const ui_vm_t *vm)
{
    ui_gfx_fill_rect(g, 4, 166, 312, 56, UI_COL_CARD);
    uint16_t card_bd = vm->radio.eon_ta_switched ? UI_COL_RED
                       : (vm->radio.rds_synced ? UI_COL_INDIGO : UI_COL_BORDER);
    ui_gfx_draw_rect(g, 4, 166, 312, 56, card_bd);

    char pi_buf[16];
    snprintf(pi_buf, sizeof(pi_buf), "PI:%s", vm->radio.rds_has_pi ? vm->radio.rds_pi : "----");
    ui_gfx_draw_text(g, 10, 172, pi_buf, vm->radio.rds_has_pi ? UI_COL_ACCENT : UI_COL_MUTED, 1);

    const char *cc = ui_rds_ecc_country_code(vm->radio.rds_has_pi ? vm->radio.rds_pi : NULL,
                                             vm->radio.rds_has_ecc,
                                             vm->radio.rds_ecc);
    int16_t ps_x = 58;
    int16_t ps_w = 180;
    if (cc != NULL) {
        char cc_buf[8];
        snprintf(cc_buf, sizeof(cc_buf), "[%s]", cc);
        ui_gfx_draw_text(g, 54, 172, cc_buf, UI_COL_GREEN, 1);
        ps_x = 82;
        ps_w = 156;
    }

    char ps_disp[48];
    ui_format_ps_display(vm, ps_disp, sizeof(ps_disp));
    bool using_long_ps = vm->radio.rds_has_long_ps &&
                         vm->radio.long_ps_mode != UI_LONG_PS_OFF &&
                         strlen(ps_disp) > 8U;
    if (using_long_ps) {
        ui_gfx_draw_text_clipped(g, ps_x, 172, ps_w, ps_disp, UI_COL_FREQ, 1);
    } else {
        ui_gfx_draw_text_clipped(g, ps_x, 170, (int16_t)(ps_w - 22), ps_disp, UI_COL_TEXT, 2);
    }

    const char *pty_str = (vm->radio.rds_has_pty && vm->radio.rds_pty < 32U)
                          ? s_pty_names[vm->radio.rds_pty] : "--";
    ui_gfx_draw_text_clipped(g, 242, 172, 68, pty_str, UI_COL_AMBER, 1);

    // Status chips row (y: 190..203)
    ui_gfx_draw_badge(g, 10, 190, 22, 13, "TP",
                      vm->radio.rds_tp ? UI_COL_ACCENT : UI_COL_CARD_ALT,
                      vm->radio.rds_tp ? UI_COL_BG : UI_COL_MUTED, UI_COL_BORDER);
    ui_gfx_draw_badge(g, 34, 190, 22, 13, "TA",
                      vm->radio.rds_ta ? UI_COL_RED : UI_COL_CARD_ALT,
                      vm->radio.rds_ta ? UI_COL_TEXT : UI_COL_MUTED, UI_COL_BORDER);
    const char *ms_lbl = vm->radio.rds_has_ms ? (vm->radio.rds_ms ? "MUS" : "SPC") : "M/S";
    ui_gfx_draw_badge(g, 58, 190, 28, 13, ms_lbl,
                      vm->radio.rds_has_ms ? UI_COL_INDIGO : UI_COL_CARD_ALT,
                      vm->radio.rds_has_ms ? UI_COL_BG : UI_COL_MUTED, UI_COL_BORDER);
    char af_buf[12];
    snprintf(af_buf, sizeof(af_buf), "AF:%u", (unsigned)vm->radio.rds_af_count);
    ui_gfx_draw_badge(g, 88, 190, 38, 13, af_buf,
                      vm->radio.rds_af_count > 0 ? UI_COL_CARD_ALT : UI_COL_BG,
                      vm->radio.rds_af_count > 0 ? UI_COL_GREEN : UI_COL_MUTED, UI_COL_BORDER);

    // RDS decode mode indicator (STD / FAST / RAW DX)
    const char *rds_lbl = ui_rds_mode_short_name(vm->radio.rds_mode);
    uint16_t rds_bg = UI_COL_CARD_ALT;
    uint16_t rds_fg = UI_COL_MUTED;
    uint16_t rds_bd = UI_COL_BORDER;
    if (vm->radio.rds_mode == UI_RDS_MODE_RAW_DX) {
        rds_bg = vm->radio.rds_pi_sure ? UI_COL_GREEN : UI_COL_ACCENT;
        rds_fg = UI_COL_BG;
        rds_bd = rds_bg;
    } else if (vm->radio.rds_mode == UI_RDS_MODE_FAST) {
        rds_bg = UI_COL_CARD_ALT;
        rds_fg = UI_COL_AMBER;
        rds_bd = UI_COL_AMBER;
    }
    ui_gfx_draw_badge(g, 128, 190, 44, 13, rds_lbl, rds_bg, rds_fg, rds_bd);

    // Right-side contextual badges (x: 174..312): TA-SW / PI-SQL / LPS / FMSI / COH-PI
    int16_t rx = 174;
    if (vm->radio.eon_ta_switched) {
        char ta_buf[12];
        snprintf(ta_buf, sizeof(ta_buf), "TA %us", (unsigned)vm->radio.eon_ta_rem_sec);
        ui_gfx_draw_badge(g, rx, 190, 44, 13, ta_buf, UI_COL_RED, UI_COL_TEXT, UI_COL_RED);
        rx = (int16_t)(rx + 46);
    }
    if (vm->radio.pi_squelch_enabled && rx + 44 <= 312) {
        ui_gfx_draw_badge(g, rx, 190, 44, 13, "PI-SQL", UI_COL_AMBER, UI_COL_BG, UI_COL_AMBER);
        rx = (int16_t)(rx + 46);
    }
    if (vm->radio.rds_has_long_ps && vm->radio.long_ps_mode != UI_LONG_PS_OFF && rx + 30 <= 312) {
        ui_gfx_draw_badge(g, rx, 190, 30, 13, "LPS", UI_COL_CARD_ALT, UI_COL_GREEN, UI_COL_GREEN);
        rx = (int16_t)(rx + 32);
    }
    if (vm->radio.fmsi_supported && vm->radio.fmsi_enabled && rx + 34 <= 312) {
        ui_gfx_draw_badge(g, rx, 190, 34, 13, "FMSI", UI_COL_CARD_ALT, UI_COL_ACCENT, UI_COL_ACCENT);
        rx = (int16_t)(rx + 36);
    }
    if (vm->radio.rds_mode == UI_RDS_MODE_RAW_DX && vm->radio.rds_pi_sure && rx + 46 <= 312) {
        ui_gfx_draw_badge(g, rx, 190, 46, 13, "COH-PI", UI_COL_CARD_ALT, UI_COL_GREEN, UI_COL_GREEN);
    }

    // RadioText line (y: 208) - raw control-code copy when enabled
    const char *rt_src = NULL;
    bool showing_raw = false;
    if (vm->radio.raw_rt_enabled && vm->radio.rds_rt_raw[0] != '\0') {
        rt_src = vm->radio.rds_rt_raw;
        showing_raw = true;
    } else if (vm->radio.rds_has_rt && vm->radio.rds_rt[0] != '\0') {
        rt_src = vm->radio.rds_rt;
    }

    if (rt_src != NULL) {
        size_t rt_len = strlen(rt_src);
        const char *rt_ptr = rt_src;
        int16_t rt_x = 10;
        int16_t rt_w = 300;
        if (showing_raw) {
            ui_gfx_draw_text(g, 10, 208, "RAW:", UI_COL_AMBER, 1);
            rt_x = 36;
            rt_w = 274;
        }
        size_t max_chars = (size_t)(rt_w / 6);
        if (rt_len > max_chars && max_chars > 0U) {
            size_t off = vm->rt_scroll_offset % rt_len;
            rt_ptr = rt_src + off;
        }
        ui_gfx_draw_text_clipped(g, rt_x, 208, rt_w, rt_ptr,
                                 showing_raw ? UI_COL_AMBER : UI_COL_TEXT, 1);
    } else {
        ui_gfx_draw_text(g, 10, 208, "RT: waiting for RDS RadioText...", UI_COL_MUTED, 1);
    }
}

static void render_decoder_card(ui_gfx_t *g, const ui_vm_t *vm)
{
    bool running = vm->radio.decoder_running;
    ui_gfx_fill_rect(g, 4, 166, 312, 56, UI_COL_CARD);
    ui_gfx_draw_rect(g, 4, 166, 312, 56, running ? UI_COL_GREEN : UI_COL_INDIGO);

    const char *badge = "CW DEC";
    if (vm->radio.demod == UI_DEMOD_RTTY) {
        badge = "RTTY";
    } else if (vm->radio.demod == UI_DEMOD_PSK) {
        badge = "PSK31";
    }
    ui_gfx_draw_badge(g, 8, 169, 48, 14, badge,
                      running ? UI_COL_GREEN : UI_COL_INDIGO,
                      running ? UI_COL_BG : UI_COL_TEXT,
                      running ? UI_COL_GREEN : UI_COL_ACCENT);

    char bw_buf[12];
    ui_format_bw_short(&vm->radio, bw_buf, sizeof(bw_buf));

    char param_buf[44];
    if (vm->radio.demod == UI_DEMOD_CW) {
        uint16_t pitch = (vm->radio.decoder_pitch_hz > 0U) ? vm->radio.decoder_pitch_hz : 700U;
        if (vm->radio.decoder_wpm > 0U) {
            snprintf(param_buf, sizeof(param_buf), "%u WPM %uHz BW:%s",
                     (unsigned)vm->radio.decoder_wpm, (unsigned)pitch, bw_buf);
        } else {
            snprintf(param_buf, sizeof(param_buf), "-- WPM %uHz BW:%s",
                     (unsigned)pitch, bw_buf);
        }
    } else if (vm->radio.demod == UI_DEMOD_RTTY) {
        static const char *const k_rtty_prof[3] = { "45.45/170", "50/450", "75/170" };
        uint8_t rm = vm->radio.decoder_rtty_mode < 3U ? vm->radio.decoder_rtty_mode : 0U;
        snprintf(param_buf, sizeof(param_buf), "%sHz %s BW:%s",
                 k_rtty_prof[rm], vm->radio.decoder_reverse ? "REV" : "NRM", bw_buf);
    } else {
        uint16_t b100 = (vm->radio.decoder_baud100 > 0U) ? vm->radio.decoder_baud100 : 3125U;
        snprintf(param_buf, sizeof(param_buf), "%u.%02u Bd  BW:%s",
                 (unsigned)(b100 / 100U), (unsigned)(b100 % 100U), bw_buf);
    }
    int16_t param_w = (vm->radio.demod == UI_DEMOD_CW && vm->radio.cw_narrow) ? 168 : 204;
    ui_gfx_draw_text_clipped(g, 60, 172, param_w, param_buf, UI_COL_AMBER, 1);

    if (vm->radio.demod == UI_DEMOD_CW && vm->radio.cw_narrow) {
        ui_gfx_draw_badge(g, 232, 169, 32, 14, "NAR", UI_COL_ACCENT, UI_COL_BG, UI_COL_ACCENT);
    }

    ui_gfx_draw_badge(g, 268, 169, 44, 14, running ? "LIVE" : "IDLE",
                      running ? UI_COL_CARD_ALT : UI_COL_BG,
                      running ? UI_COL_GREEN : UI_COL_MUTED,
                      running ? UI_COL_GREEN : UI_COL_BORDER);

    // Dark scrolling decoded text terminal area (y: 186..218)
    ui_gfx_fill_rect(g, 8, 186, 304, 32, UI_COL_BG);
    ui_gfx_draw_rect(g, 8, 186, 304, 32, UI_COL_BORDER);

    char line1[52];
    char line2[52];
    ui_decoder_format_two_lines(vm->radio.decoder_text,
                                line1, sizeof(line1),
                                line2, sizeof(line2),
                                48U);

    if (line1[0] == '\0' && line2[0] == '\0') {
        ui_gfx_draw_text_clipped(g, 13, 198, 294,
                                 "Listening for signal... (tune pitch to carrier)",
                                 UI_COL_MUTED, 1);
    } else {
        if (line1[0] != '\0') {
            ui_gfx_draw_text_clipped(g, 13, 190, 294, line1, UI_COL_TEXT, 1);
        }
        if (line2[0] != '\0') {
            ui_gfx_draw_text_clipped(g, 13, 204, 286, line2, UI_COL_ACCENT, 1);
            size_t l2 = strlen(line2);
            int16_t cur_x = (int16_t)(13 + (int16_t)(l2 * 6U) + 2);
            if (cur_x <= 304) {
                ui_gfx_fill_rect(g, cur_x, 204, 4, 8, UI_COL_GREEN);
            }
        } else {
            size_t l1 = strlen(line1);
            int16_t cur_x = (int16_t)(13 + (int16_t)(l1 * 6U) + 2);
            if (cur_x <= 304) {
                ui_gfx_fill_rect(g, cur_x, 190, 4, 8, UI_COL_GREEN);
            }
        }
    }
}

static void render_vhf_air_card(ui_gfx_t *g, const ui_vm_t *vm)
{
    int8_t mem_idx = ui_presenter_find_preset(&vm->presets, vm->radio.band, vm->radio.freq_khz);
    ui_gfx_fill_rect(g, 4, 166, 312, 56, UI_COL_CARD);
    ui_gfx_draw_rect(g, 4, 166, 312, 56, (mem_idx >= 0) ? UI_COL_ACCENT : UI_COL_BORDER);

    const char *sub_label = ui_vhf_air_subband_name(vm->radio.freq_khz);
    ui_gfx_draw_text_clipped(g, 10, 172, 236, sub_label, UI_COL_ACCENT, 1);

    if (mem_idx >= 0) {
        char mem_buf[12];
        snprintf(mem_buf, sizeof(mem_buf), "MEM #%02u", (unsigned)(mem_idx + 1));
        ui_gfx_draw_badge(g, 250, 169, 60, 15, mem_buf, UI_COL_ACCENT, UI_COL_BG, UI_COL_ACCENT);
    } else {
        ui_gfx_draw_badge(g, 250, 169, 60, 15, "VHF", UI_COL_CARD_ALT, UI_COL_AMBER, UI_COL_BORDER);
    }

    char chip_buf[20];
    char bw_buf[12];
    char stp_buf[12];
    ui_format_bw_short(&vm->radio, bw_buf, sizeof(bw_buf));
    ui_format_step_short(ui_presenter_active_step_hz(vm), stp_buf, sizeof(stp_buf));

    snprintf(chip_buf, sizeof(chip_buf), "MOD:%s", ui_demod_short_name(vm->radio.demod));
    ui_gfx_draw_badge(g, 10, 189, 66, 14, chip_buf, UI_COL_CARD_ALT, UI_COL_GREEN, UI_COL_BORDER);

    snprintf(chip_buf, sizeof(chip_buf), "STP:%s", stp_buf);
    ui_gfx_draw_badge(g, 80, 189, 68, 14, chip_buf, UI_COL_CARD_ALT, UI_COL_ACCENT, UI_COL_BORDER);

    snprintf(chip_buf, sizeof(chip_buf), "BW:%s", bw_buf);
    ui_gfx_draw_badge(g, 152, 189, 66, 14, chip_buf, UI_COL_CARD_ALT, UI_COL_AMBER, UI_COL_BORDER);

    snprintf(chip_buf, sizeof(chip_buf), "SNR:%ddB", (int)vm->radio.snr_db);
    ui_gfx_draw_badge(g, 222, 189, 88, 14, chip_buf, UI_COL_CARD_ALT, UI_COL_TEXT, UI_COL_BORDER);

    if (mem_idx >= 0) {
        char pbuf[48];
        const char *lbl = vm->presets.slots[mem_idx].label;
        snprintf(pbuf, sizeof(pbuf), "PRESET #%02u: %s",
                 (unsigned)(mem_idx + 1), (lbl[0] != '\0') ? lbl : "AIR");
        ui_gfx_draw_text_clipped(g, 10, 208, 300, pbuf, UI_COL_TEXT, 1);
    } else {
        ui_gfx_draw_text_clipped(g, 10, 208, 300,
                                 "VHF/AIR 108-327MHz  ENC:8.33k/12.5k  BW:Preview",
                                 UI_COL_MUTED, 1);
    }
}

static void render_am_sw_dx_card(ui_gfx_t *g, const ui_vm_t *vm)
{
    int8_t mem_idx = ui_presenter_find_preset(&vm->presets, vm->radio.band, vm->radio.freq_khz);
    ui_gfx_fill_rect(g, 4, 166, 312, 56, UI_COL_CARD);
    ui_gfx_draw_rect(g, 4, 166, 312, 56, (mem_idx >= 0) ? UI_COL_ACCENT : UI_COL_BORDER);

    const char *band_label = ui_am_sw_meter_band_name(vm->radio.band, vm->radio.freq_khz);
    if (band_label == NULL) {
        band_label = "AM / SW DX Band";
    }
    int16_t lbl_w = vm->radio.am_nr ? 204 : 236;
    ui_gfx_draw_text_clipped(g, 10, 172, lbl_w, band_label, UI_COL_AMBER, 1);

    if (vm->radio.am_nr) {
        ui_gfx_draw_badge(g, 218, 169, 28, 15, "NR", UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
    }

    if (mem_idx >= 0) {
        char mem_buf[12];
        snprintf(mem_buf, sizeof(mem_buf), "MEM #%02u", (unsigned)(mem_idx + 1));
        ui_gfx_draw_badge(g, 250, 169, 60, 15, mem_buf, UI_COL_ACCENT, UI_COL_BG, UI_COL_ACCENT);
    } else if (vm->radio.eibi_has_match && vm->radio.eibi_station[0] != '\0') {
        ui_gfx_draw_badge(g, 250, 169, 60, 15, "EiBi", UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
    } else {
        ui_gfx_draw_badge(g, 250, 169, 60, 15, "VFO", UI_COL_CARD_ALT, UI_COL_MUTED, UI_COL_BORDER);
    }

    char chip_buf[20];
    char bw_buf[12];
    char stp_buf[12];
    ui_format_bw_short(&vm->radio, bw_buf, sizeof(bw_buf));
    ui_format_step_short(ui_presenter_active_step_hz(vm), stp_buf, sizeof(stp_buf));

    snprintf(chip_buf, sizeof(chip_buf), "BW:%s", bw_buf);
    ui_gfx_draw_badge(g, 10, 189, 66, 14, chip_buf, UI_COL_CARD_ALT, UI_COL_AMBER, UI_COL_BORDER);

    snprintf(chip_buf, sizeof(chip_buf), "STP:%s", stp_buf);
    ui_gfx_draw_badge(g, 80, 189, 66, 14, chip_buf, UI_COL_CARD_ALT, UI_COL_ACCENT, UI_COL_BORDER);

    if (vm->radio.demod == UI_DEMOD_USB || vm->radio.demod == UI_DEMOD_LSB) {
        snprintf(chip_buf, sizeof(chip_buf), "AGC:%s", vm->radio.ssb_agc_fast ? "FAST" : "SLOW");
        ui_gfx_draw_badge(g, 150, 189, 68, 14, chip_buf, UI_COL_CARD_ALT, UI_COL_GREEN, UI_COL_BORDER);
    } else if (vm->radio.demod == UI_DEMOD_SAM) {
        snprintf(chip_buf, sizeof(chip_buf), "SB:%s", ui_sam_side_name(vm->radio.sam_side));
        ui_gfx_draw_badge(g, 150, 189, 68, 14, chip_buf, UI_COL_CARD_ALT, UI_COL_ORANGE, UI_COL_BORDER);
    } else {
        uint16_t mod_pct = vm->radio.mod_pct > 100U ? 100U : vm->radio.mod_pct;
        snprintf(chip_buf, sizeof(chip_buf), "MOD:%u%%", (unsigned)mod_pct);
        ui_gfx_draw_badge(g, 150, 189, 68, 14, chip_buf, UI_COL_CARD_ALT, UI_COL_GREEN, UI_COL_BORDER);
    }

    snprintf(chip_buf, sizeof(chip_buf), "SNR:%ddB", (int)vm->radio.snr_db);
    ui_gfx_draw_badge(g, 222, 189, 88, 14, chip_buf, UI_COL_CARD_ALT, UI_COL_TEXT, UI_COL_BORDER);

    if (mem_idx >= 0) {
        char pbuf[48];
        const char *lbl = vm->presets.slots[mem_idx].label;
        snprintf(pbuf, sizeof(pbuf), "PRESET #%02u: %s",
                 (unsigned)(mem_idx + 1), (lbl[0] != '\0') ? lbl : ui_band_short_name(vm->radio.band));
        ui_gfx_draw_text_clipped(g, 10, 208, 300, pbuf, UI_COL_TEXT, 1);
    } else if (vm->radio.eibi_has_match && vm->radio.eibi_station[0] != '\0') {
        char ebuf[96];
        if (vm->radio.eibi_window[0] != '\0' && vm->radio.eibi_meta[0] != '\0') {
            snprintf(ebuf, sizeof(ebuf), "%s [%s %s]",
                     vm->radio.eibi_station, vm->radio.eibi_window, vm->radio.eibi_meta);
        } else if (vm->radio.eibi_window[0] != '\0') {
            snprintf(ebuf, sizeof(ebuf), "%s [%s]",
                     vm->radio.eibi_station, vm->radio.eibi_window);
        } else {
            snprintf(ebuf, sizeof(ebuf), "%s", vm->radio.eibi_station);
        }
        ui_gfx_draw_text_clipped(g, 10, 208, 300, ebuf, UI_COL_GREEN, 1);
    } else if (vm->radio.demod == UI_DEMOD_USB || vm->radio.demod == UI_DEMOD_LSB) {
        ui_gfx_draw_text_clipped(g, 10, 208, 300,
                                 "SSB FINE TUNE  ENC:100Hz/1kHz  BW:Live Preview",
                                 UI_COL_MUTED, 1);
    } else if (vm->radio.demod == UI_DEMOD_SAM) {
        ui_gfx_draw_text_clipped(g, 10, 208, 300,
                                 "SYNC AM (SAM)  Menu:Sideband BOTH/USB/LSB",
                                 UI_COL_MUTED, 1);
    } else {
        ui_gfx_draw_text_clipped(g, 10, 208, 300,
                                 "DX VFO  BW:14-Step Preview  MOD:Grouped Menu",
                                 UI_COL_MUTED, 1);
    }
}

static void render_freq_card_meta(ui_gfx_t *g, const ui_vm_t *vm)
{
    char meta[24];
    if (vm->radio.demod == UI_DEMOD_WFM && ui_band_is_fm_like(vm->radio.band) &&
        vm->radio.band != UI_BAND_AIR) {
        snprintf(meta, sizeof(meta), "DE:%u", (unsigned)vm->radio.deemphasis_us);
        ui_gfx_draw_text(g, 256, 34, meta, UI_COL_MUTED, 1);
        ui_gfx_draw_text(g, 256, 45, vm->radio.ims_enabled ? "iMS:ON" : "iMS:--",
                         vm->radio.ims_enabled ? UI_COL_GREEN : UI_COL_MUTED, 1);
        ui_gfx_draw_text(g, 256, 56, vm->radio.eq_enabled ? "EQ :ON" : "EQ :--",
                         vm->radio.eq_enabled ? UI_COL_GREEN : UI_COL_MUTED, 1);
    } else if (vm->radio.demod == UI_DEMOD_USB || vm->radio.demod == UI_DEMOD_LSB) {
        snprintf(meta, sizeof(meta), "SSB:%s", ui_demod_short_name(vm->radio.demod));
        ui_gfx_draw_text(g, 252, 34, meta, UI_COL_GREEN, 1);
        ui_gfx_draw_text(g, 252, 45, vm->radio.ssb_agc_fast ? "AGC:FST" : "AGC:SLW",
                         vm->radio.ssb_agc_fast ? UI_COL_ACCENT : UI_COL_MUTED, 1);
        char stp[10];
        ui_format_step_short(ui_presenter_active_step_hz(vm), stp, sizeof(stp));
        snprintf(meta, sizeof(meta), "STP:%s", stp);
        ui_gfx_draw_text(g, 252, 56, meta, UI_COL_AMBER, 1);
    } else if (vm->radio.demod == UI_DEMOD_SAM) {
        ui_gfx_draw_text(g, 252, 34, "MOD:SAM", UI_COL_ORANGE, 1);
        snprintf(meta, sizeof(meta), "SB:%s", ui_sam_side_name(vm->radio.sam_side));
        ui_gfx_draw_text(g, 252, 45, meta, UI_COL_AMBER, 1);
        char bw[10];
        ui_format_bw_short(&vm->radio, bw, sizeof(bw));
        snprintf(meta, sizeof(meta), "BW:%s", bw);
        ui_gfx_draw_text(g, 252, 56, meta, UI_COL_ACCENT, 1);
    } else if (ui_demod_is_text_decoder(vm->radio.demod)) {
        snprintf(meta, sizeof(meta), "DEC:%s", ui_demod_short_name(vm->radio.demod));
        ui_gfx_draw_text(g, 252, 34, meta, UI_COL_GREEN, 1);
        if (vm->radio.demod == UI_DEMOD_CW) {
            uint16_t pitch = (vm->radio.decoder_pitch_hz > 0U) ? vm->radio.decoder_pitch_hz : 700U;
            snprintf(meta, sizeof(meta), "PIT:%u", (unsigned)pitch);
        } else if (vm->radio.demod == UI_DEMOD_RTTY) {
            snprintf(meta, sizeof(meta), "SHF:%s", vm->radio.decoder_rtty_mode == 1U ? "450" : "170");
        } else {
            snprintf(meta, sizeof(meta), "31.25Bd");
        }
        ui_gfx_draw_text(g, 252, 45, meta, UI_COL_AMBER, 1);
        if (vm->radio.demod == UI_DEMOD_CW && vm->radio.cw_narrow) {
            ui_gfx_draw_text(g, 252, 56, "FLT:NAR", UI_COL_GREEN, 1);
        } else {
            ui_gfx_draw_text(g, 252, 56, vm->radio.ssb_agc_fast ? "AGC:FST" : "AGC:SLW",
                             vm->radio.ssb_agc_fast ? UI_COL_ACCENT : UI_COL_MUTED, 1);
        }
    } else if (vm->radio.band == UI_BAND_AIR) {
        snprintf(meta, sizeof(meta), "VHF:%s", ui_demod_short_name(vm->radio.demod));
        ui_gfx_draw_text(g, 252, 34, meta, UI_COL_ACCENT, 1);
        char stp[10];
        ui_format_step_short(ui_presenter_active_step_hz(vm), stp, sizeof(stp));
        snprintf(meta, sizeof(meta), "CH:%s", stp);
        ui_gfx_draw_text(g, 252, 45, meta, UI_COL_AMBER, 1);
        char bw[10];
        ui_format_bw_short(&vm->radio, bw, sizeof(bw));
        snprintf(meta, sizeof(meta), "BW:%s", bw);
        ui_gfx_draw_text(g, 252, 56, meta, UI_COL_TEXT, 1);
    } else {
        snprintf(meta, sizeof(meta), "MOD:%s", ui_demod_short_name(vm->radio.demod));
        ui_gfx_draw_text(g, 252, 34, meta, UI_COL_AMBER, 1);
        if (vm->radio.am_nr) {
            if (vm->radio.am_nr_cut_db10 > 0) {
                snprintf(meta, sizeof(meta), "NR:-%ddB", (int)(vm->radio.am_nr_cut_db10 / 10));
            } else {
                snprintf(meta, sizeof(meta), "NR:ON");
            }
            ui_gfx_draw_text(g, 252, 45, meta, UI_COL_GREEN, 1);
        } else {
            char bw[10];
            ui_format_bw_short(&vm->radio, bw, sizeof(bw));
            snprintf(meta, sizeof(meta), "BW:%s", bw);
            ui_gfx_draw_text(g, 252, 45, meta, UI_COL_ACCENT, 1);
        }
        if (vm->radio.am_nb > 0U || vm->radio.am_cochannel > 0U) {
            snprintf(meta, sizeof(meta), "%s%s",
                     vm->radio.am_nb > 0U ? "NB " : "",
                     vm->radio.am_cochannel > 0U ? "CC" : "");
            ui_gfx_draw_text(g, 252, 56, meta, UI_COL_ACCENT, 1);
        } else {
            snprintf(meta, sizeof(meta), "AGC:%u", (unsigned)vm->radio.agc_index);
            ui_gfx_draw_text(g, 252, 56, meta, UI_COL_MUTED, 1);
        }
    }

    snprintf(meta, sizeof(meta), "OFF:%+d", (int)vm->radio.offset_khz);
    ui_gfx_draw_text(g, 250, 82, meta, UI_COL_MUTED, 1);
}

static void render_main_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    render_top_bar(g, vm, now_ms);

    // ---- Frequency readout card (y: 28..94) ----
    ui_gfx_fill_rect(g, 4, 28, 312, 66, UI_COL_CARD);
    uint16_t card_border = (vm->key_locked || vm->vol_adjust_mode)
                           ? UI_COL_AMBER
                           : (vm->squelch_adjust_mode ? UI_COL_ORANGE : UI_COL_BORDER);
    ui_gfx_draw_rect(g, 4, 28, 312, 66, card_border);

    if (vm->direct.active) {
        render_direct_entry_overlay(g, vm);
    } else {
        uint32_t freq_hz = ui_radio_effective_freq_hz(&vm->radio);
        uint32_t step_hz = ui_presenter_active_step_hz(vm);
        char freq_str[16];
        ui_format_freq_hz_str_step(vm->radio.band, vm->radio.demod, freq_hz,
                                   step_hz, freq_str, sizeof(freq_str));
        size_t flen = strlen(freq_str);
        const int16_t start_x = (flen >= 7U) ? 12 : 14;
        const int16_t digit_w = (flen >= 7U) ? 21 : 24;
        const int16_t digit_h = 44;
        const int16_t thick = (flen >= 7U) ? 4 : 5;
        int16_t fw = ui_gfx_draw_big_freq(g, start_x, 33, freq_str, digit_w, digit_h, thick, UI_COL_FREQ);

        // Cyan underline beneath the digit(s) matching the active tuning step
        int8_t hl_idx = ui_freq_step_digit_index_hz(vm->radio.band, vm->radio.demod, freq_str, step_hz);
        if (vm->radio.band == UI_BAND_AIR && (step_hz == 8333U || step_hz == 8330U) &&
            flen >= 7U && hl_idx >= 1 && freq_str[hl_idx - 1] != '.') {
            int16_t x0 = big_freq_char_x(start_x, freq_str, (int8_t)(hl_idx - 1), digit_w, thick);
            int16_t x1 = big_freq_char_x(start_x, freq_str, hl_idx, digit_w, thick);
            ui_gfx_fill_rect(g, (int16_t)(x0 + 1), 79, (int16_t)((x1 + digit_w - 1) - (x0 + 1)), 2, UI_COL_ACCENT);
        } else if (hl_idx >= 0 && freq_str[hl_idx] != '\0' && freq_str[hl_idx] != '.') {
            int16_t hl_x = big_freq_char_x(start_x, freq_str, hl_idx, digit_w, thick);
            ui_gfx_fill_rect(g, (int16_t)(hl_x + 1), 79, (int16_t)(digit_w - 2), 2, UI_COL_ACCENT);
        }

        const char *unit = ui_band_is_fm_like(vm->radio.band) ? "MHz" : "kHz";
        ui_gfx_draw_text(g, (int16_t)(start_x + fw + 6), 59, unit, UI_COL_ACCENT, 2);

        render_freq_card_meta(g, vm);

        if (vm->radio.seeking) {
            ui_gfx_draw_badge(g, 14, 82, 92, 10, "SEEKING...", UI_COL_AMBER, UI_COL_BG, UI_COL_AMBER);
        } else if (vm->vol_adjust_mode) {
            char vbuf[28];
            snprintf(vbuf, sizeof(vbuf), "VOL %3u%%", (unsigned)vm->radio.volume_pct);
            ui_gfx_draw_text(g, 14, 84, vbuf, UI_COL_AMBER, 1);
            ui_gfx_draw_segmented_bar(g, 72, 83, 120, 8, 10,
                                      (uint8_t)((vm->radio.volume_pct + 5U) / 10U),
                                      UI_COL_AMBER, UI_COL_YELLOW, UI_COL_GREEN);
        } else if (vm->squelch_adjust_mode) {
            char sbuf[28];
            if (vm->radio.squelch_db < 0) {
                snprintf(sbuf, sizeof(sbuf), "SQL OFF ");
            } else {
                snprintf(sbuf, sizeof(sbuf), "SQL %2ddB", (int)vm->radio.squelch_db);
            }
            ui_gfx_draw_text(g, 14, 84, sbuf, UI_COL_ORANGE, 1);
            uint8_t s_segs = (vm->radio.squelch_db < 0)
                             ? 0U : (uint8_t)(((int)vm->radio.squelch_db * 10 + 40) / 80);
            ui_gfx_draw_segmented_bar(g, 72, 83, 120, 8, 10, s_segs,
                                      UI_COL_ORANGE, UI_COL_AMBER, UI_COL_RED);
        } else if (vm->key_locked) {
            char lbuf[36];
            snprintf(lbuf, sizeof(lbuf), "KEYS LOCKED   VOL:%u%%", (unsigned)vm->radio.volume_pct);
            ui_gfx_draw_text(g, 14, 84, lbuf, UI_COL_AMBER, 1);
        } else {
            char agc_buf[36];
            snprintf(agc_buf, sizeof(agc_buf), "AGC:%u  VOL:%u%%%s%s",
                     (unsigned)vm->radio.agc_index,
                     (unsigned)vm->radio.volume_pct,
                     vm->radio.no_mute_tuning ? " NMT" : "",
                     vm->radio.muted ? " [MUTE]" : "");
            ui_gfx_draw_text(g, 14, 84, agc_buf, UI_COL_MUTED, 1);
        }
    }

    // ---- Signal & Radio Meters card (y: 98..162) ----
    ui_gfx_fill_rect(g, 4, 98, 312, 64, UI_COL_CARD);
    ui_gfx_draw_rect(g, 4, 98, 312, 64, UI_COL_BORDER);

    int level_db10 = vm->radio.level_db10;
    int level_whole = level_db10 / 10;
    int level_frac = abs(level_db10 % 10);
    char sig_buf[36];
    snprintf(sig_buf, sizeof(sig_buf), "SIG %d.%d dBf  SNR %ddB",
             level_whole, level_frac, (int)vm->radio.snr_db);
    ui_gfx_draw_text(g, 10, 101, sig_buf, UI_COL_TEXT, 1);

    // Squelch threshold readout on top-right of signal card
    if (vm->radio.auto_squelch) {
        ui_gfx_draw_text(g, 250, 101, "SQL:AUTO", UI_COL_ORANGE, 1);
    } else if (vm->radio.squelch_db >= 0) {
        char sql_txt[16];
        snprintf(sql_txt, sizeof(sql_txt), "SQL:%d%s",
                 (int)vm->radio.squelch_db, vm->radio.fixed_squelch ? "F" : "");
        ui_gfx_draw_text(g, 252, 101, sql_txt, UI_COL_AMBER, 1);
    }

    uint8_t sig_segs = smeter_segments_for_db10(vm->radio.level_db10);
    uint8_t peak_seg = 0U;
    if (vm->peak_valid && vm->peak_level_db10 > vm->radio.level_db10) {
        peak_seg = smeter_segments_for_db10(vm->peak_level_db10);
    }
    ui_gfx_draw_segmented_bar_peak(g, 10, 110, 300, 10, 24, sig_segs, peak_seg,
                                   UI_COL_GREEN, UI_COL_YELLOW, UI_COL_RED, UI_COL_FREQ);

    // S-Meter dBf scale ruler (0 / 20 / 40 / 60 / 80), aligned to exact 24-segment span
    const int16_t smeter_actual_w = 24 * 10 + 23 * 2; // 286 px
    ui_gfx_hline(g, 10, 121, smeter_actual_w, UI_COL_BAR_OFF);
    static const char *const k_smeter_ticks[5] = { "0", "20", "40", "60", "80" };
    for (int i = 0; i < 5; i++) {
        int16_t tx = (int16_t)(10 + ((smeter_actual_w - 1) * i) / 4);
        ui_gfx_vline(g, tx, 121, 2, UI_COL_MUTED);
        int16_t lw = (int16_t)(strlen(k_smeter_ticks[i]) * 6U - 1U);
        int16_t lx = (i == 0) ? 10 : ((i == 4) ? (int16_t)(10 + smeter_actual_w - lw) : (int16_t)(tx - lw / 2));
        ui_gfx_draw_text(g, lx, 124, k_smeter_ticks[i], UI_COL_MUTED, 1);
    }
    ui_gfx_draw_text(g, 298, 124, "dB", UI_COL_BORDER, 1);

    // S-Meter squelch threshold marker (crisp bar hairline + upward pointer below bar,
    // staying completely clear of the SIG/SNR text line above)
    if (vm->radio.squelch_db >= 0) {
        int clamped_sql = vm->radio.squelch_db;
        if (clamped_sql > UI_SQUELCH_MAX_DB) clamped_sql = UI_SQUELCH_MAX_DB;
        int16_t sx = (int16_t)(10 + (clamped_sql * (smeter_actual_w - 1)) / UI_SQUELCH_MAX_DB);
        uint16_t scol = vm->radio.fixed_squelch ? UI_COL_ORANGE : UI_COL_AMBER;
        ui_gfx_hline(g, (int16_t)(sx - 1), 109, 4, scol);
        ui_gfx_vline(g, sx, 110, 11, scol);
        if (sx + 1 < 10 + smeter_actual_w) {
            ui_gfx_vline(g, (int16_t)(sx + 1), 110, 11, scol);
        }
        ui_gfx_hline(g, (int16_t)(sx - 1), 121, 4, scol);
        ui_gfx_hline(g, (int16_t)(sx - 2), 122, 6, scol);
    }

    uint16_t wam_pct = vm->radio.wam_pct > 100U ? 100U : vm->radio.wam_pct;
    uint16_t usn_pct = vm->radio.usn_pct > 100U ? 100U : vm->radio.usn_pct;
    uint16_t mod_pct = vm->radio.mod_pct > 100U ? 100U : vm->radio.mod_pct;

    char meter_txt[20];
    snprintf(meter_txt, sizeof(meter_txt), "WAM %2u%%", (unsigned)wam_pct);
    ui_gfx_draw_text(g, 10, 135, meter_txt, UI_COL_MUTED, 1);
    ui_gfx_draw_segmented_bar(g, 10, 146, 92, 10, 10, (uint8_t)((wam_pct + 5U) / 10U),
                              UI_COL_ACCENT, UI_COL_AMBER, UI_COL_RED);

    snprintf(meter_txt, sizeof(meter_txt), "USN %2u%%", (unsigned)usn_pct);
    ui_gfx_draw_text(g, 112, 135, meter_txt, UI_COL_MUTED, 1);
    ui_gfx_draw_segmented_bar(g, 112, 146, 92, 10, 10, (uint8_t)((usn_pct + 5U) / 10U),
                              UI_COL_ACCENT, UI_COL_AMBER, UI_COL_RED);

    if (vm->radio.deviation_khz10 > 0U && vm->radio.demod == UI_DEMOD_WFM) {
        snprintf(meter_txt, sizeof(meter_txt), "DEV %2u.%uk",
                 (unsigned)(vm->radio.deviation_khz10 / 10U),
                 (unsigned)(vm->radio.deviation_khz10 % 10U));
        uint16_t dev_pct = (uint16_t)((vm->radio.deviation_khz10 * 100U) / 1000U);
        if (dev_pct > 100U) dev_pct = 100U;
        ui_gfx_draw_text(g, 214, 135, meter_txt, UI_COL_MUTED, 1);
        ui_gfx_draw_segmented_bar(g, 214, 146, 96, 10, 10, (uint8_t)((dev_pct + 5U) / 10U),
                                  UI_COL_GREEN, UI_COL_YELLOW, UI_COL_RED);
    } else {
        snprintf(meter_txt, sizeof(meter_txt), "MOD %2u%%", (unsigned)mod_pct);
        ui_gfx_draw_text(g, 214, 135, meter_txt, UI_COL_MUTED, 1);
        ui_gfx_draw_segmented_bar(g, 214, 146, 96, 10, 10, (uint8_t)((mod_pct + 5U) / 10U),
                                  UI_COL_GREEN, UI_COL_YELLOW, UI_COL_RED);
    }

    // ---- Bottom context card or BW live-preview overlay ----
    if (vm->bw_preview.active) {
        render_bw_preview_overlay(g, vm);
    } else if (ui_demod_is_text_decoder(vm->radio.demod)) {
        render_decoder_card(g, vm);
    } else if (vm->radio.band == UI_BAND_AIR) {
        render_vhf_air_card(g, vm);
    } else if (ui_band_is_fm_like(vm->radio.band)) {
        render_fm_rds_card(g, vm);
    } else {
        render_am_sw_dx_card(g, vm);
    }

    // ---- Footer hint, non-blocking low-battery alert, or toast (y: 224..239) ----
    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        uint16_t tbg = vm->key_locked ? UI_COL_AMBER : UI_COL_ACCENT;
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, tbg);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else if (vm->battery.valid && vm->battery.low_battery) {
        char lbat[52];
        uint16_t vw = vm->battery.voltage_mv / 1000U;
        uint16_t vc = (vm->battery.voltage_mv % 1000U) / 10U;
        snprintf(lbat, sizeof(lbat), "LOW BATTERY %u.%02uV (%u%%) - Charge Soon",
                 (unsigned)vw, (unsigned)vc, (unsigned)vm->battery.percent);
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_RED);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, lbat, UI_COL_TEXT, 1);
    } else if (vm->key_locked) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 "KEYS LOCKED  Hold BAND + MODE (1.5s) to unlock",
                                 UI_COL_AMBER, 1);
    } else if (vm->bw_preview.active) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 "BW PREVIEW: ROT/BW:Audition  ENC:Save  MOD:Revert",
                                 UI_COL_ACCENT, 1);
    } else {
        // Compact broadcast softkey bar (BAND / MODE / BW / SWEEP / MENU)
        static const char *const k_fm_keys[5] = { "BAND", "MODE", "BW", "SWEEP", "MENU" };
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_BG);
        ui_gfx_hline(g, 0, 224, UI_GFX_SCREEN_W, UI_COL_BORDER);
        for (int i = 0; i < 5; i++) {
            int16_t kx = (int16_t)(4 + i * 63);
            uint16_t kfg = (i == 4) ? UI_COL_ACCENT : UI_COL_TEXT;
            ui_gfx_draw_badge(g, kx, 225, 60, 14, k_fm_keys[i],
                              UI_COL_CARD_ALT, kfg, UI_COL_BORDER);
        }
    }
}

static void render_presets_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    uint8_t page_idx = (uint8_t)(vm->preset_cursor / 8U);
    uint8_t page_total = (uint8_t)((UI_PRESET_SLOTS + 7U) / 8U);
    char hdr[32];
    snprintf(hdr, sizeof(hdr), "PRESETS (%u) %u/%u",
             (unsigned)UI_PRESET_SLOTS,
             (unsigned)(page_idx + 1U),
             (unsigned)page_total);
    ui_gfx_draw_text(g, 8, 8, hdr, UI_COL_ACCENT, 1);

    // PI Squelch status badge on top-right (x: 204..314)
    if (vm->radio.pi_squelch_enabled) {
        char pbadge[16];
        if (vm->radio.pi_squelch_target[0] != '\0') {
            snprintf(pbadge, sizeof(pbadge), "PI-SQL:%s", vm->radio.pi_squelch_target);
        } else {
            snprintf(pbadge, sizeof(pbadge), "PI-SQL:ANY");
        }
        ui_gfx_draw_badge(g, 204, 4, 110, 16, pbadge, UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
    } else {
        ui_gfx_draw_badge(g, 232, 4, 82, 16, "PI-SQL:OFF", UI_COL_CARD_ALT, UI_COL_MUTED, UI_COL_BORDER);
    }
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    uint8_t page_start = (uint8_t)((vm->preset_cursor / 8U) * 8U);
    for (uint8_t i = 0; i < 8U; i++) {
        uint8_t idx = (uint8_t)(page_start + i);
        int16_t ry = (int16_t)(30 + i * 23);
        bool sel = (idx == vm->preset_cursor);
        ui_gfx_fill_rect(g, 6, ry, 308, 20, sel ? UI_COL_ACCENT : UI_COL_CARD);
        ui_gfx_draw_rect(g, 6, ry, 308, 20, sel ? UI_COL_TEXT : UI_COL_BORDER);

        uint16_t fg = sel ? UI_COL_BG : UI_COL_TEXT;
        const ui_preset_t *slot = &vm->presets.slots[idx];
        char line[56];
        if (ui_storage_preset_is_valid(slot)) {
            char fbuf[16];
            ui_format_freq_str(slot->band, slot->freq_khz, fbuf, sizeof(fbuf));
            if (slot->pi[0] != '\0') {
                snprintf(line, sizeof(line), "#%02u %-4s %7s [%s] %s",
                         (unsigned)(idx + 1U),
                         ui_band_short_name(slot->band),
                         fbuf,
                         slot->pi,
                         slot->label);
            } else {
                snprintf(line, sizeof(line), "#%02u %-4s %7s        %s",
                         (unsigned)(idx + 1U),
                         ui_band_short_name(slot->band),
                         fbuf,
                         slot->label);
            }
        } else {
            snprintf(line, sizeof(line), "#%02u ----  (empty)", (unsigned)(idx + 1U));
            if (!sel) fg = UI_COL_MUTED;
        }
        ui_gfx_draw_text_clipped(g, 12, (int16_t)(ry + 6), 296, line, fg, 1);
    }

    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 "ENC:Recall  BW:PI-SQL  HoldENC:Save  HoldBW:Clr",
                                 UI_COL_MUTED, 1);
    }
}

static void format_spec_tick(uint8_t band, uint32_t freq_khz, char *buf, size_t len)
{
    if (ui_band_is_fm_like(band)) {
        uint32_t mhz = freq_khz / 1000U;
        uint32_t tenth = (freq_khz % 1000U) / 100U;
        if (tenth == 0U) {
            snprintf(buf, len, "%u", (unsigned)mhz);
        } else {
            snprintf(buf, len, "%u.%u", (unsigned)mhz, (unsigned)tenth);
        }
    } else {
        snprintf(buf, len, "%u", (unsigned)freq_khz);
    }
}

static void render_spectrum_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    char hdr[48];
    snprintf(hdr, sizeof(hdr), "SPEC %s (%u/%u)%s",
             ui_band_short_name(vm->sweep.band),
             (unsigned)vm->sweep.scanned_points,
             (unsigned)vm->sweep.total_points,
             vm->sweep.running ? " SCAN" : "");
    ui_gfx_draw_text_clipped(g, 6, 8, 178, hdr, UI_COL_ACCENT, 1);

    // DX Scan status badge (x: 186..256)
    if (vm->dxscan.state == UI_DXSCAN_WAIT_PI) {
        ui_gfx_draw_badge(g, 186, 4, 68, 16, "DX WAIT", UI_COL_AMBER, UI_COL_BG, UI_COL_AMBER);
    } else if (vm->dxscan.state == UI_DXSCAN_HOLD) {
        ui_gfx_draw_badge(g, 186, 4, 68, 16, vm->dxscan.pi_confirmed ? "DX PI OK" : "DX HOLD",
                          UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
    } else if (vm->dxscan.state == UI_DXSCAN_SCANNING) {
        ui_gfx_draw_badge(g, 186, 4, 68, 16, "DX SCAN", UI_COL_ACCENT, UI_COL_BG, UI_COL_ACCENT);
    }

    // Adaptive vs fixed Y-axis scale badge (x: 258..314)
    ui_gfx_draw_badge(g, 258, 4, 56, 16, vm->spec_autoscale ? "AUTO Y" : "0-80dB",
                      vm->spec_autoscale ? UI_COL_CARD_ALT : UI_COL_BG,
                      vm->spec_autoscale ? UI_COL_ACCENT : UI_COL_MUTED,
                      vm->spec_autoscale ? UI_COL_ACCENT : UI_COL_BORDER);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    // Adaptive Y-axis bounds in 0.1 dBf
    int16_t y_min_db10 = 0;
    int16_t y_max_db10 = 800;
    ui_spectrum_compute_scale(&vm->sweep, vm->spec_autoscale, &y_min_db10, &y_max_db10);
    int32_t y_span = (int32_t)y_max_db10 - (int32_t)y_min_db10;
    if (y_span < 10) {
        y_span = 10;
    }

    // Plot box with dedicated left Y-axis label gutter (x: 0..27)
    const int16_t px = 28;
    const int16_t py = 28;
    const int16_t pw = 286;
    const int16_t ph = 148;
    ui_gfx_fill_rect(g, px, py, pw, ph, UI_COL_CARD);
    ui_gfx_draw_rect(g, px, py, pw, ph, UI_COL_BORDER);

    // Dynamic 5-level horizontal grid lines & 3 clean integer dBf axis ticks (Top/Mid/Bot)
    uint16_t y_lbl_col = vm->spec_autoscale ? UI_COL_ACCENT : UI_COL_MUTED;
    for (int i = 0; i < 5; i++) {
        int16_t gy = (int16_t)(py + 2 + ((ph - 4) * i) / 4);
        if (i > 0 && i < 4) {
            ui_gfx_hline_dashed(g, (int16_t)(px + 1), gy, (int16_t)(pw - 2), 3, 3, UI_COL_BORDER);
        }
        if ((i % 2) == 0) {
            int32_t tick_db10 = (int32_t)y_max_db10 - (y_span * i) / 4;
            int tick_db = (int)((tick_db10 >= 0 ? (tick_db10 + 5) : (tick_db10 - 5)) / 10);
            char ybuf[8];
            snprintf(ybuf, sizeof(ybuf), "%3d", tick_db);
            int16_t ty = (i == 0) ? (int16_t)(py + 2)
                                  : ((i == 4) ? (int16_t)(py + ph - 10) : (int16_t)(gy - 4));
            ui_gfx_draw_text(g, 4, ty, ybuf, y_lbl_col, 1);
        }
    }

    uint16_t total = vm->sweep.total_points;
    if (total > 0U) {
        const int16_t inner_w = (int16_t)(pw - 2);
        for (int16_t x = 0; x < inner_w; x++) {
            uint16_t idx = (uint16_t)(((uint32_t)x * total) / (uint32_t)inner_w);
            if (idx >= UI_SWEEP_MAX_POINTS) idx = UI_SWEEP_MAX_POINTS - 1U;
            int16_t lv = vm->sweep.levels_db10[idx];
            if (lv == UI_SWEEP_LEVEL_NONE) continue;
            int32_t rel = (int32_t)lv - (int32_t)y_min_db10;
            if (rel < 0) rel = 0;
            if (rel > y_span) rel = y_span;
            int16_t bar_h = (int16_t)((rel * (int32_t)(ph - 4)) / y_span);
            if (bar_h <= 0) bar_h = 1;
            uint16_t col = (lv > 500) ? UI_COL_GREEN : ((lv > 250) ? UI_COL_ACCENT : UI_COL_INDIGO);
            ui_gfx_vline(g, (int16_t)(px + 1 + x), (int16_t)(py + ph - 2 - bar_h), bar_h, col);

            // Overlay DX Scan markers along top rim (yellow=signal peak, green=PI confirmed)
            uint8_t mk = vm->dxscan.marks[idx];
            if (mk != UI_DXMARK_NONE) {
                uint16_t mcol = (mk == UI_DXMARK_PI_CONFIRMED) ? UI_COL_GREEN : UI_COL_AMBER;
                ui_gfx_fill_rect(g, (int16_t)(px + 1 + x), (int16_t)(py + 2), 2, 5, mcol);
            }
        }

        // Horizontal frequency axis ticks
        uint32_t span_khz = (total > 1U) ? ((uint32_t)(total - 1U) * vm->sweep.step_khz) : 0U;
        for (int i = 0; i < 5; i++) {
            int16_t tx = (int16_t)(px + ((pw - 1) * i) / 4);
            ui_gfx_vline(g, tx, (int16_t)(py + ph), 2, UI_COL_MUTED);
            uint32_t tick_khz = vm->sweep.start_khz + (uint32_t)(((uint64_t)span_khz * (uint64_t)i) / 4U);
            char tbuf[12];
            format_spec_tick(vm->sweep.band, tick_khz, tbuf, sizeof(tbuf));
            int16_t lw = (int16_t)(strlen(tbuf) * 6U - 1U);
            int16_t lx = (i == 0) ? px : ((i == 4) ? (int16_t)(px + pw - lw) : (int16_t)(tx - lw / 2));
            ui_gfx_draw_text(g, lx, (int16_t)(py + ph + 4), tbuf, UI_COL_MUTED, 1);
        }

        uint16_t cur_idx = vm->spec_cursor_idx;
        if (cur_idx >= total) cur_idx = (uint16_t)(total - 1U);
        int16_t cx = (int16_t)(px + 1 + ((uint32_t)cur_idx * (uint32_t)inner_w) / total);
        if (cx > (int16_t)(px + pw - 2)) cx = (int16_t)(px + pw - 2);
        uint16_t cur_col = (vm->dxscan.state == UI_DXSCAN_HOLD && vm->dxscan.pi_confirmed)
                               ? UI_COL_GREEN : UI_COL_AMBER;
        ui_gfx_vline(g, cx, (int16_t)(py + 1), (int16_t)(ph - 2), cur_col);

        // Bottom info strip (y: 192..220)
        ui_gfx_fill_rect(g, 4, 192, 312, 28, UI_COL_CARD);
        ui_gfx_draw_rect(g, 4, 192, 312, 28,
                         vm->dxscan.state != UI_DXSCAN_IDLE ? cur_col : UI_COL_BORDER);

        uint32_t sel_khz = vm->sweep.start_khz + (uint32_t)cur_idx * vm->sweep.step_khz;
        int16_t sel_lv = (cur_idx < UI_SWEEP_MAX_POINTS) ? vm->sweep.levels_db10[cur_idx] : UI_SWEEP_LEVEL_NONE;
        char fbuf[16];
        ui_format_freq_str(vm->sweep.band, sel_khz, fbuf, sizeof(fbuf));

        if (vm->dxscan.state != UI_DXSCAN_IDLE) {
            char dx_line[56];
            if (vm->dxscan.state == UI_DXSCAN_WAIT_PI) {
                snprintf(dx_line, sizeof(dx_line), "DX WAIT PI: %s %s (%d.%d dBf)",
                         fbuf, ui_band_is_fm_like(vm->sweep.band) ? "MHz" : "kHz",
                         sel_lv / 10, abs(sel_lv % 10));
                ui_gfx_draw_text_clipped(g, 10, 197, 298, dx_line, UI_COL_AMBER, 1);
                ui_gfx_draw_text_clipped(g, 10, 209, 298,
                                         "Checking RDS PI...  ENC:Stop&Listen  BW:Skip",
                                         UI_COL_MUTED, 1);
            } else {
                if (vm->dxscan.pi_confirmed) {
                    snprintf(dx_line, sizeof(dx_line), "PI:%s %-8s %s %s %d.%ddB",
                             vm->dxscan.pi,
                             vm->dxscan.ps[0] != '\0' ? vm->dxscan.ps : "--------",
                             fbuf, ui_band_is_fm_like(vm->sweep.band) ? "MHz" : "kHz",
                             sel_lv / 10, abs(sel_lv % 10));
                } else {
                    snprintf(dx_line, sizeof(dx_line), "DX HOLD: %s %s  %d.%d dBf",
                             fbuf, ui_band_is_fm_like(vm->sweep.band) ? "MHz" : "kHz",
                             sel_lv / 10, abs(sel_lv % 10));
                }
                ui_gfx_draw_text_clipped(g, 10, 197, 298, dx_line, UI_COL_GREEN, 1);
                ui_gfx_draw_text_clipped(g, 10, 209, 298,
                                         "ENC:Stop & Stay  BW:Next Peak  MOD:Abort",
                                         UI_COL_ACCENT, 1);
            }
        } else {
            char info[52];
            if (sel_lv != UI_SWEEP_LEVEL_NONE) {
                snprintf(info, sizeof(info), "CUR: %s %s  %d.%d dBf",
                         fbuf, ui_band_is_fm_like(vm->sweep.band) ? "MHz" : "kHz",
                         sel_lv / 10, abs(sel_lv % 10));
            } else {
                snprintf(info, sizeof(info), "CUR: %s %s",
                         fbuf, ui_band_is_fm_like(vm->sweep.band) ? "MHz" : "kHz");
            }
            ui_gfx_draw_text_clipped(g, 10, 202, 218, info, UI_COL_AMBER, 1);

            int8_t mem_idx = ui_presenter_find_preset(&vm->presets, vm->sweep.band, sel_khz);
            if (mem_idx >= 0) {
                char mbuf[16];
                snprintf(mbuf, sizeof(mbuf), "* MEM #%02u", (unsigned)(mem_idx + 1));
                ui_gfx_draw_badge(g, 234, 198, 76, 16, mbuf, UI_COL_ACCENT, UI_COL_BG, UI_COL_TEXT);
            } else {
                char sbuf[16];
                snprintf(sbuf, sizeof(sbuf), "%d..%ddB",
                         (int)(y_min_db10 / 10), (int)(y_max_db10 / 10));
                ui_gfx_draw_badge(g, 234, 198, 76, 16, sbuf, UI_COL_CARD_ALT, y_lbl_col, UI_COL_BORDER);
            }
        }
    }

    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else if (vm->dxscan.state != UI_DXSCAN_IDLE) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 "DX SCAN: ENC:Stop&Tune  BW:Next  HoldBW:Scale",
                                 UI_COL_GREEN, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 "ROT:Cur ENC:Tune BW:DX HoldBW:Scale HoldBND:SW",
                                 UI_COL_MUTED, 1);
    }
}

static void render_sw_grid_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    ui_gfx_draw_text(g, 6, 8, "SW METER BANDS", UI_COL_ACCENT, 1);

    const ui_sw_band_def_t *sel_sb = ui_sw_band_get(vm->sw_grid_cursor);
    if (sel_sb != NULL) {
        char rng[32];
        snprintf(rng, sizeof(rng), "%s %s %u-%uk",
                 sel_sb->label, sel_sb->amateur ? "HAM" : "BC ",
                 (unsigned)sel_sb->lo_khz, (unsigned)sel_sb->hi_khz);
        ui_gfx_draw_text_clipped(g, 114, 8, 200, rng,
                                 sel_sb->amateur ? UI_COL_AMBER : UI_COL_GREEN, 1);
    }

    int8_t active_idx = (vm->radio.band == UI_BAND_SW)
                            ? ui_sw_band_index_for_freq(vm->radio.freq_khz) : -1;

    // 5 columns x 5 rows grid (24 SW meter bands + 1 legend tile at slot 24)
    const int16_t cols = 5;
    const int16_t tile_w = 60;
    const int16_t tile_h = 35;
    const int16_t gap_x = 2;
    const int16_t gap_y = 3;
    const int16_t start_x = 6;
    const int16_t start_y = 29;

    for (uint8_t i = 0U; i < UI_SW_BAND_COUNT; i++) {
        const ui_sw_band_def_t *sb = ui_sw_band_get(i);
        if (sb == NULL) continue;
        int16_t col = (int16_t)(i % cols);
        int16_t row = (int16_t)(i / cols);
        int16_t tx = (int16_t)(start_x + col * (tile_w + gap_x));
        int16_t ty = (int16_t)(start_y + row * (tile_h + gap_y));

        bool is_sel = (i == vm->sw_grid_cursor);
        bool is_cur = ((int8_t)i == active_idx);
        uint16_t bg = is_sel ? (sb->amateur ? UI_COL_AMBER : UI_COL_ACCENT) : UI_COL_CARD;
        uint16_t fg_top = is_sel ? UI_COL_BG : (sb->amateur ? UI_COL_AMBER : UI_COL_TEXT);
        uint16_t fg_sub = is_sel ? UI_COL_BG : (sb->amateur ? UI_COL_ORANGE : UI_COL_MUTED);
        uint16_t bd = is_sel ? UI_COL_FREQ : (is_cur ? UI_COL_GREEN : UI_COL_BORDER);

        ui_gfx_fill_rect(g, tx, ty, tile_w, tile_h, bg);
        ui_gfx_draw_rect(g, tx, ty, tile_w, tile_h, bd);
        if (is_cur && !is_sel) {
            ui_gfx_fill_rect(g, (int16_t)(tx + tile_w - 6), (int16_t)(ty + 3), 3, 3, UI_COL_GREEN);
        }

        // Top line: meter band label (e.g. "49m", "40m"), centered
        int16_t lw = (int16_t)(strlen(sb->label) * 6U - 1U);
        ui_gfx_draw_text(g, (int16_t)(tx + (tile_w - lw) / 2), (int16_t)(ty + 6), sb->label, fg_top, 1);

        // Bottom line: band start kHz (e.g. "5900", "7000")
        char kbuf[10];
        snprintf(kbuf, sizeof(kbuf), "%u", (unsigned)sb->lo_khz);
        int16_t kw = (int16_t)(strlen(kbuf) * 6U - 1U);
        ui_gfx_draw_text(g, (int16_t)(tx + (tile_w - kw) / 2), (int16_t)(ty + 20), kbuf, fg_sub, 1);
    }

    // Slot 24 (bottom-right): compact color legend tile
    int16_t lx = (int16_t)(start_x + 4 * (tile_w + gap_x));
    int16_t ly = (int16_t)(start_y + 4 * (tile_h + gap_y));
    ui_gfx_fill_rect(g, lx, ly, tile_w, tile_h, UI_COL_CARD_ALT);
    ui_gfx_draw_rect(g, lx, ly, tile_w, tile_h, UI_COL_BORDER);
    ui_gfx_fill_rect(g, (int16_t)(lx + 5), (int16_t)(ly + 8), 6, 6, UI_COL_ACCENT);
    ui_gfx_draw_text(g, (int16_t)(lx + 15), (int16_t)(ly + 7), "BC", UI_COL_TEXT, 1);
    ui_gfx_fill_rect(g, (int16_t)(lx + 5), (int16_t)(ly + 21), 6, 6, UI_COL_AMBER);
    ui_gfx_draw_text(g, (int16_t)(lx + 15), (int16_t)(ly + 20), "HAM", UI_COL_AMBER, 1);

    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 "ROT:Select  ENC:Jump & Tune  BND:Sweep  MOD:Back",
                                 UI_COL_MUTED, 1);
    }
}

static void draw_mpx_vline_dashed(ui_gfx_t *g, int16_t x, int16_t y0, int16_t h, uint16_t col)
{
    for (int16_t dy = 0; dy < h; dy = (int16_t)(dy + 6)) {
        int16_t seg = (dy + 3 <= h) ? 3 : (int16_t)(h - dy);
        ui_gfx_vline(g, x, (int16_t)(y0 + dy), seg, col);
    }
}

static void render_mpx_metric_box(ui_gfx_t *g, int16_t x, int16_t y, int16_t w, int16_t h,
                                  const char *title, const char *val, const char *unit,
                                  uint16_t accent_col)
{
    ui_gfx_fill_rect(g, x, y, w, h, UI_COL_CARD);
    ui_gfx_draw_rect(g, x, y, w, h, UI_COL_BORDER);
    ui_gfx_hline(g, (int16_t)(x + 1), (int16_t)(y + 1), (int16_t)(w - 2), accent_col);
    ui_gfx_draw_text_clipped(g, (int16_t)(x + 5), (int16_t)(y + 5), (int16_t)(w - 10),
                             title, UI_COL_MUTED, 1);
    ui_gfx_draw_text_clipped(g, (int16_t)(x + 5), (int16_t)(y + 18), (int16_t)(w - 10),
                             val, accent_col, 1);
    ui_gfx_draw_text_clipped(g, (int16_t)(x + 5), (int16_t)(y + 31), (int16_t)(w - 10),
                             unit, UI_COL_MUTED, 1);
}

static void render_mpx_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    ui_gfx_draw_text(g, 6, 8, "FM MPX 0-73kHz", UI_COL_ACCENT, 1);

    char fbuf[16];
    char flbl[24];
    uint32_t fhz = vm->mpx.freq_hz > 0U ? vm->mpx.freq_hz : ui_radio_effective_freq_hz(&vm->radio);
    ui_format_freq_hz_str_step(vm->radio.band, vm->radio.demod, fhz,
                               ui_presenter_active_step_hz(vm), fbuf, sizeof(fbuf));
    snprintf(flbl, sizeof(flbl), "%s MHz", fbuf);
    ui_gfx_draw_text(g, 118, 8, flbl, UI_COL_FREQ, 1);

    uint8_t range_db = vm->mpx.range_db > 0U ? vm->mpx.range_db : 60U;
    char rbuf[10];
    snprintf(rbuf, sizeof(rbuf), "%udB", (unsigned)range_db);
    ui_gfx_draw_badge(g, 218, 4, 38, 16, rbuf, UI_COL_CARD_ALT, UI_COL_AMBER, UI_COL_BORDER);

    if (vm->mpx.valid) {
        ui_gfx_draw_badge(g, 260, 4, 54, 16, vm->mpx.polar ? "POLAR" : "LIVE",
                          UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
    } else {
        ui_gfx_draw_badge(g, 260, 4, 54, 16, "WFM",
                          UI_COL_CARD_ALT, UI_COL_AMBER, UI_COL_AMBER);
    }

    // Main 0..73 kHz baseband spectrum plot (inner 292 px = 292 bins @ 250 Hz/bin)
    const int16_t px = 12;
    const int16_t py = 28;
    const int16_t pw = 296; // 12..307, inner x: 14..305 (292 px)
    const int16_t ph = 132; // 28..159, inner y: 30..157 (128 px)
    const int16_t plot_x0 = (int16_t)(px + 2);
    const int16_t plot_y0 = (int16_t)(py + 2);
    const int16_t plot_h = (int16_t)(ph - 4);
    ui_gfx_fill_rect(g, px, py, pw, ph, UI_COL_CARD);
    ui_gfx_draw_rect(g, px, py, pw, ph, UI_COL_BORDER);

    // Horizontal reference lines at -20 dB and -40 dB
    int16_t y_m20 = (int16_t)(plot_y0 + (plot_h * 20) / (int16_t)range_db);
    int16_t y_m40 = (int16_t)(plot_y0 + (plot_h * 40) / (int16_t)range_db);
    if (y_m20 < plot_y0 + plot_h - 4) {
        ui_gfx_hline_dashed(g, plot_x0, y_m20, UI_MPX_DISPLAY_BINS, 3, 3, UI_COL_BORDER);
    }
    if (y_m40 < plot_y0 + plot_h - 4) {
        ui_gfx_hline_dashed(g, plot_x0, y_m40, UI_MPX_DISPLAY_BINS, 3, 3, UI_COL_BORDER);
    }

    // Vertical reference guides: 19 kHz pilot (bin 76), 38 kHz stereo (bin 152), 57 kHz RDS (bin 228)
    const int16_t x19 = (int16_t)(plot_x0 + 76);
    const int16_t x38 = (int16_t)(plot_x0 + 152);
    const int16_t x57 = (int16_t)(plot_x0 + 228);
    draw_mpx_vline_dashed(g, x19, plot_y0, plot_h, UI_COL_AMBER);
    draw_mpx_vline_dashed(g, x38, plot_y0, plot_h, UI_COL_BORDER);
    draw_mpx_vline_dashed(g, x57, plot_y0, plot_h, UI_COL_INDIGO);

    if (vm->mpx.valid) {
        for (uint16_t b = 0; b < UI_MPX_DISPLAY_BINS; b++) {
            uint8_t v = vm->mpx.bins[b];
            if (v == 0U) continue;
            if (v > 201U) v = 201U;
            int16_t bh = (int16_t)(((int32_t)v * (int32_t)(plot_h - 4)) / 201);
            if (bh <= 0) bh = 1;
            uint16_t col = UI_COL_MUTED;
            if (b <= 60U) {
                col = UI_COL_ACCENT;      // 0..15 kHz L+R baseband
            } else if (b >= 73U && b <= 79U) {
                col = UI_COL_AMBER;       // 19 kHz stereo pilot
            } else if (b >= 92U && b <= 212U) {
                col = UI_COL_GREEN;       // 23..53 kHz L-R stereo subcarrier
            } else if (b >= 220U && b <= 236U) {
                col = UI_COL_INDIGO;      // 57 kHz RDS subcarrier
            }
            ui_gfx_vline(g, (int16_t)(plot_x0 + b), (int16_t)(plot_y0 + plot_h - bh), bh, col);
        }
    } else {
        ui_gfx_draw_text_clipped(g, 38, 88, 250,
                                 "MPX spectrum requires WFM mode",
                                 UI_COL_AMBER, 1);
    }

    // Crisp top badges for 19 kHz Pilot and 57 kHz RDS reference lines (drawn over bars)
    ui_gfx_fill_rect(g, (int16_t)(x19 - 10), (int16_t)(plot_y0 + 1), 21, 9, UI_COL_BG);
    ui_gfx_draw_text(g, (int16_t)(x19 - 8), (int16_t)(plot_y0 + 2), "19k", UI_COL_AMBER, 1);
    ui_gfx_fill_rect(g, (int16_t)(x57 - 10), (int16_t)(plot_y0 + 1), 21, 9, UI_COL_BG);
    ui_gfx_draw_text(g, (int16_t)(x57 - 8), (int16_t)(plot_y0 + 2), "57k", UI_COL_INDIGO, 1);

    // Subtle dB labels on left edge
    if (y_m20 < plot_y0 + plot_h - 10) {
        ui_gfx_fill_rect(g, (int16_t)(plot_x0 + 1), (int16_t)(y_m20 - 8), 20, 9, UI_COL_CARD);
        ui_gfx_draw_text(g, (int16_t)(plot_x0 + 2), (int16_t)(y_m20 - 7), "-20", UI_COL_MUTED, 1);
    }
    if (y_m40 < plot_y0 + plot_h - 10) {
        ui_gfx_fill_rect(g, (int16_t)(plot_x0 + 1), (int16_t)(y_m40 - 8), 20, 9, UI_COL_CARD);
        ui_gfx_draw_text(g, (int16_t)(plot_x0 + 2), (int16_t)(y_m40 - 7), "-40", UI_COL_MUTED, 1);
    }

    // Horizontal frequency axis ticks: 0k, 19k, 38k, 57k, 73k (y: 160..172)
    static const struct {
        int16_t bin;
        const char *lbl;
    } k_mpx_ticks[5] = {
        { 0,   "0k"  },
        { 76,  "19k" },
        { 152, "38k" },
        { 228, "57k" },
        { 291, "73k" },
    };
    for (int i = 0; i < 5; i++) {
        int16_t tx = (int16_t)(plot_x0 + k_mpx_ticks[i].bin);
        ui_gfx_vline(g, tx, (int16_t)(py + ph), 2, UI_COL_MUTED);
        int16_t lw = (int16_t)(strlen(k_mpx_ticks[i].lbl) * 6U - 1U);
        int16_t lx = (i == 0) ? plot_x0 : ((i == 4) ? (int16_t)(plot_x0 + 291 - lw) : (int16_t)(tx - lw / 2));
        ui_gfx_draw_text(g, lx, 163, k_mpx_ticks[i].lbl,
                         (i == 1) ? UI_COL_AMBER : ((i == 3) ? UI_COL_INDIGO : UI_COL_MUTED), 1);
    }

    // Bottom 4 precision telemetry metric cards (y: 175..220, h=45)
    char v_pilot[16], v_rds[16], v_pwr[16], v_dev[16];
    if (vm->mpx.valid) {
        snprintf(v_pilot, sizeof(v_pilot), "%u.%u kHz",
                 (unsigned)(vm->mpx.pilot_khz10 / 10U), (unsigned)(vm->mpx.pilot_khz10 % 10U));
        snprintf(v_rds, sizeof(v_rds), "%u.%u kHz",
                 (unsigned)(vm->mpx.rds_khz10 / 10U), (unsigned)(vm->mpx.rds_khz10 % 10U));
        if (vm->mpx.mpx_power_valid) {
            int p = vm->mpx.mpx_power_dbr10;
            snprintf(v_pwr, sizeof(v_pwr), "%s%d.%d dBr",
                     (p < 0) ? "-" : "+", abs(p) / 10, abs(p) % 10);
        } else {
            snprintf(v_pwr, sizeof(v_pwr), "--.- dBr");
        }
        snprintf(v_dev, sizeof(v_dev), "%u.%u kHz",
                 (unsigned)(vm->mpx.peak_dev_khz10 / 10U), (unsigned)(vm->mpx.peak_dev_khz10 % 10U));
    } else {
        snprintf(v_pilot, sizeof(v_pilot), "--.- kHz");
        snprintf(v_rds, sizeof(v_rds), "--.- kHz");
        snprintf(v_pwr, sizeof(v_pwr), "--.- dBr");
        snprintf(v_dev, sizeof(v_dev), "--.- kHz");
    }

    uint16_t pwr_col = (vm->mpx.mpx_power_valid && vm->mpx.mpx_power_dbr10 > 0)
                       ? UI_COL_RED : UI_COL_GREEN;
    uint16_t dev_col = (vm->mpx.peak_dev_khz10 > 750U) ? UI_COL_RED : UI_COL_FREQ;

    render_mpx_metric_box(g, 4,   175, 75, 45, "PILOT 19k", v_pilot, "Stereo",   UI_COL_AMBER);
    render_mpx_metric_box(g, 83,  175, 75, 45, "RDS 57k",   v_rds,   "Subcar",   UI_COL_INDIGO);
    render_mpx_metric_box(g, 162, 175, 75, 45, "MPX PWR",   v_pwr,   "BS.412",   pwr_col);
    render_mpx_metric_box(g, 241, 175, 75, 45, "PEAK DEV",  v_dev,   "Max 75k",  dev_col);

    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 "BND/ENC:Reset 60s Avg   BW+BND/MOD:Back to Main",
                                 UI_COL_MUTED, 1);
    }
}

// 16-color waterfall palettes matching components/tuner_frontend/iq_spectrum.c
// (stored as unswapped RGB565 and byte-swapped via ui_gfx_swap565 for SPI DMA).
static uint16_t dsp_ring_iq_wf_color(uint8_t theme, uint8_t code)
{
    static const uint16_t k_pal[3][16] = {
        { // 0: Classic / Paper-like blue-yellow-red
            0x0000, 0x0000, 0x000F, 0x001B, 0x015F, 0x035F, 0x045F, 0x053F,
            0x057F, 0x05DF, 0x07FA, 0x4FE4, 0xFFE0, 0xFD00, 0xFA60, 0xF800
        },
        { // 1: Cobalt dark (default matching Web UI)
            0x0002, 0x000D, 0x013F, 0x039F, 0x05DF, 0x07FC, 0x07F0, 0x27E5,
            0x47E2, 0x87E0, 0xCFE0, 0xFFE0, 0xFD80, 0xFBE0, 0xFA20, 0xF800
        },
        { // 2: Amber / Thermal
            0x0802, 0x280D, 0x4815, 0x681A, 0x881D, 0xB01B, 0xD058, 0xE8B4,
            0xF96F, 0xFAEB, 0xFC47, 0xFE23, 0xFFE4, 0xFCE0, 0xFA60, 0xF800
        },
    };
    uint8_t t = (theme < 3U) ? theme : 1U;
    uint8_t c = (code < 16U) ? code : 15U;
    return ui_gfx_swap565(k_pal[t][c]);
}

static void render_dsp_ring_iq_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    const ui_dsp_ring_iq_vm_t *lq = &vm->dsp_ring_iq;
    ui_gfx_clear(g, UI_COL_BG);

    // ---- 1. Top Bar (28px, y: 0..27) — single crisp row, zero overlap ----
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 27, UI_COL_CARD);
    ui_gfx_hline(g, 0, 27, UI_GFX_SCREEN_W, UI_COL_BORDER);

    char fbuf[16];
    uint32_t fhz = ui_radio_effective_freq_hz(&vm->radio);
    ui_format_freq_hz_str_step(vm->radio.band, vm->radio.demod, fhz,
                               ui_presenter_active_step_hz(vm), fbuf, sizeof(fbuf));
    const char *unit = ui_band_is_fm_like(vm->radio.band) ? "MHz" : "kHz";
    size_t flen = strlen(fbuf);
    const char *dot = strchr(fbuf, '.');
    if (flen <= 5U) {
        int16_t fx = 5;
        ui_gfx_draw_text(g, fx, 6, fbuf, UI_COL_FREQ, 2);
        int16_t ux = (int16_t)(fx + (int16_t)(flen * 12U) + 1);
        ui_gfx_draw_text(g, ux, 12, unit, UI_COL_MUTED, 1);
    } else if (dot != NULL) {
        // Large integer digits (scale 2) + compact fractional part (scale 1) for readability
        size_t int_len = (size_t)(dot - fbuf);
        if (int_len <= 5U) {
            char int_part[8];
            memcpy(int_part, fbuf, int_len);
            int_part[int_len] = '\0';
            ui_gfx_draw_text(g, 5, 6, int_part, UI_COL_FREQ, 2);
            int16_t frac_x = (int16_t)(5 + (int16_t)(int_len * 12U) - 1);
            ui_gfx_draw_text_clipped(g, frac_x, 5, (int16_t)(104 - frac_x), dot, UI_COL_ACCENT, 1);
            ui_gfx_draw_text_clipped(g, frac_x, 14, (int16_t)(104 - frac_x), unit, UI_COL_MUTED, 1);
        } else {
            char ffull[24];
            snprintf(ffull, sizeof(ffull), "%s %s", fbuf, unit);
            ui_gfx_draw_text_clipped(g, 5, 10, 100, ffull, UI_COL_FREQ, 1);
        }
    } else {
        char ffull[24];
        snprintf(ffull, sizeof(ffull), "%s %s", fbuf, unit);
        ui_gfx_draw_text_clipped(g, 5, 10, 100, ffull, UI_COL_FREQ, 1);
    }

    // Band / Demod / EXT badges (x: 108..189)
    ui_gfx_draw_badge(g, 108, 6, 24, 16, ui_band_short_name(vm->radio.band),
                      UI_COL_ACCENT, UI_COL_BG, UI_COL_ACCENT);

    uint16_t mode_bg = UI_COL_CARD_ALT;
    uint16_t mode_fg = UI_COL_ACCENT;
    uint16_t mode_bd = UI_COL_BORDER;
    demod_badge_colors(vm->radio.demod, &mode_bg, &mode_fg, &mode_bd);
    ui_gfx_draw_badge(g, 134, 6, 28, 16, ui_demod_short_name(vm->radio.demod),
                      mode_bg, mode_fg, mode_bd);

    bool ext_ant = (vm->radio.antenna_index > 0U);
    ui_gfx_draw_badge(g, 164, 6, 26, 16, ext_ant ? "EXT" : "INT",
                      ext_ant ? UI_COL_CARD_ALT : UI_COL_BG,
                      ext_ant ? UI_COL_GREEN : UI_COL_MUTED,
                      ext_ant ? UI_COL_GREEN : UI_COL_BORDER);

    // Compact RF readout: dBf | SNR (x: 196..316)
    ui_gfx_vline(g, 193, 6, 16, UI_COL_BORDER);
    int lv = vm->radio.level_db10;
    char dbf_num[12];
    snprintf(dbf_num, sizeof(dbf_num), "%d.%d", lv / 10, abs(lv % 10));
    ui_gfx_draw_text(g, 197, 10, dbf_num, UI_COL_TEXT, 1);
    int16_t dbf_ux = (int16_t)(197 + (int16_t)(strlen(dbf_num) * 6U));
    ui_gfx_draw_text_clipped(g, dbf_ux, 10, (int16_t)(254 - dbf_ux), "dBf", UI_COL_MUTED, 1);

    ui_gfx_vline(g, 256, 6, 16, UI_COL_BORDER);
    char snr_val[10];
    snprintf(snr_val, sizeof(snr_val), "%ddB", (int)vm->radio.snr_db);
    ui_gfx_draw_text(g, 260, 10, "SNR", UI_COL_MUTED, 1);
    uint16_t snr_col = (vm->radio.snr_db >= 20) ? UI_COL_GREEN
                     : (vm->radio.snr_db >= 10) ? UI_COL_AMBER : UI_COL_MUTED;
    ui_gfx_draw_text_clipped(g, 281, 10, 36, snr_val, snr_col, 1);

    // ---- 2. Center Stage (170px, y: 28..197, 71% of screen height) ----
    // Spectrum plot (y: 28..92, h=65; inner x: 1..318, y: 29..91, h=63)
    const int16_t sp_x0 = 1;
    const int16_t sp_y0 = 29;
    const int16_t sp_w = (int16_t)UI_DSP_RING_IQ_WIDTH;
    const int16_t sp_h = 63;
    const int16_t sp_x_end = (int16_t)(sp_x0 + sp_w - 1);
    uint16_t wf_bg = dsp_ring_iq_wf_color(lq->theme, 0U);
    uint16_t grid_col = UI_COL_BORDER;

    ui_gfx_fill_rect(g, 0, 28, UI_GFX_SCREEN_W, 65, wf_bg);
    ui_gfx_draw_rect(g, 0, 28, UI_GFX_SCREEN_W, 65, UI_COL_BORDER);

    int32_t span_hz = (lq->span_hz > 0) ? lq->span_hz : (int32_t)ui_dsp_ring_iq_span_hz(lq->zoom);
    int16_t cur_px = (lq->cursor_px >= 0 && lq->cursor_px < (int16_t)UI_DSP_RING_IQ_WIDTH)
                     ? lq->cursor_px : (int16_t)(UI_DSP_RING_IQ_WIDTH / 2U);
    int16_t dial_x = (int16_t)(sp_x0 + cur_px);
    const int16_t tick_x[5] = {
        sp_x0,
        (int16_t)((sp_x0 + dial_x) / 2),
        dial_x, // Keep 0 kHz axis tick aligned to the exact dial cursor pixel.
        (int16_t)((dial_x + sp_x_end) / 2),
        sp_x_end,
    };

    // Subtle horizontal & vertical reference grid aligned to ticks
    ui_gfx_hline_dashed(g, sp_x0, (int16_t)(sp_y0 + sp_h / 4), sp_w, 2, 5, grid_col);
    ui_gfx_hline_dashed(g, sp_x0, (int16_t)(sp_y0 + sp_h / 2), sp_w, 2, 5, grid_col);
    ui_gfx_hline_dashed(g, sp_x0, (int16_t)(sp_y0 + (sp_h * 3) / 4), sp_w, 2, 5, grid_col);
    for (int i = 1; i <= 3; i += 2) {
        draw_mpx_vline_dashed(g, tick_x[i], sp_y0, sp_h, grid_col);
    }

    bool is_stale = (lq->status == UI_DSP_RING_IQ_LIVE && lq->valid &&
                     ui_time_reached(now_ms, lq->last_frame_ms + UI_DSP_RING_IQ_STALE_MS));

    if (lq->valid) {
        // Active IF passband shading (DXChat L15 style translucent blue band)
        int32_t fw_px = (lq->filter_hz > 0 && span_hz > 0)
                        ? (lq->filter_hz * (int32_t)(UI_DSP_RING_IQ_WIDTH - 1U) + span_hz / 2) / span_hz
                        : 0;
        if (fw_px > 0) {
            int32_t fx0 = (int32_t)cur_px - ((lq->sideband < 0) ? fw_px : ((lq->sideband > 0) ? 0 : fw_px / 2));
            int32_t fx1 = fx0 + fw_px;
            if (fx0 < 0) fx0 = 0;
            if (fx1 > (int32_t)UI_DSP_RING_IQ_WIDTH) fx1 = (int32_t)UI_DSP_RING_IQ_WIDTH;
            if (fx1 > fx0) {
                ui_gfx_fill_rect(g, (int16_t)(sp_x0 + fx0), sp_y0, (int16_t)(fx1 - fx0), sp_h,
                                 UI_RGB565(20, 44, 92));
            }
        }

        // Filled live spectrum trace with crisp bright crest
        int16_t prev_y = -1;
        uint16_t fill_col = UI_RGB565(18, 42, 88);
        uint16_t line_col = UI_RGB565(188, 240, 255);
        if (lq->theme == 2U) {
            fill_col = UI_RGB565(72, 34, 18);
            line_col = UI_COL_AMBER;
        } else if (lq->theme == 0U) {
            fill_col = UI_RGB565(16, 48, 84);
            line_col = UI_COL_FREQ;
        }
        for (int16_t i = 0; i < sp_w; i++) {
            uint8_t v = lq->trace[i];
            int16_t bh = (int16_t)(((int32_t)v * (int32_t)(sp_h - 4)) / 255);
            if (bh < 1) bh = 1;
            int16_t py = (int16_t)(sp_y0 + sp_h - bh);
            int16_t px = (int16_t)(sp_x0 + i);
            if (bh > 1) {
                ui_gfx_vline(g, px, (int16_t)(py + 1), (int16_t)(bh - 1), fill_col);
            }
            if (prev_y >= 0) {
                int16_t y0 = (prev_y < py) ? prev_y : py;
                int16_t y1 = (prev_y > py) ? prev_y : py;
                ui_gfx_vline(g, px, y0, (int16_t)(y1 - y0 + 1), line_col);
            } else {
                ui_gfx_pixel(g, px, py, line_col);
            }
            prev_y = py;
        }

        // Exact dial marker line
        ui_gfx_vline(g, dial_x, sp_y0, sp_h, UI_COL_RED);
    } else {
        char msg[48];
        uint16_t msg_col = UI_COL_AMBER;
        if (lq->status == UI_DSP_RING_IQ_REQUIRES_NON_WFM) {
            snprintf(msg, sizeof(msg), "Requires AM/SSB/CW/SAM/NFM/AIR");
        } else if (lq->status == UI_DSP_RING_IQ_UNSUPPORTED) {
            snprintf(msg, sizeof(msg), "Unsupported chip/patch version");
            msg_col = UI_COL_RED;
        } else if (lq->status == UI_DSP_RING_IQ_NO_MEM) {
            snprintf(msg, sizeof(msg), "Insufficient RAM for DSP Ring IQ");
            msg_col = UI_COL_RED;
        } else if (lq->status == UI_DSP_RING_IQ_ERROR) {
            snprintf(msg, sizeof(msg), "DSP Ring IQ error (code %ld)", (long)lq->error_code);
            msg_col = UI_COL_RED;
        } else {
            snprintf(msg, sizeof(msg), "Waiting for 40kHz I/Q block...");
            msg_col = UI_COL_ACCENT;
        }
        ui_gfx_draw_text_clipped(g, 20, 56, 280, msg, msg_col, 1);
    }

    // Minimal corner span label (top-left) & honest status badge (top-right)
    char span_tag[10];
    snprintf(span_tag, sizeof(span_tag), "%uK", (unsigned)(span_hz / 1000));
    ui_gfx_draw_text(g, 4, 32, span_tag, UI_COL_MUTED, 1);

    const char *st_lbl = ui_dsp_ring_iq_status_text(lq->status);
    uint16_t st_bg = UI_COL_CARD_ALT;
    uint16_t st_fg = UI_COL_MUTED;
    uint16_t st_bd = UI_COL_BORDER;
    if (lq->status == UI_DSP_RING_IQ_LIVE && lq->valid) {
        if (is_stale) {
            st_lbl = "STALE";
            st_fg = UI_COL_AMBER;
            st_bd = UI_COL_AMBER;
        } else if (lq->experimental) {
            st_lbl = "V205 EXP";
            st_fg = UI_COL_AMBER;
            st_bd = UI_COL_AMBER;
        } else {
            st_lbl = "LIVE";
            st_bg = UI_COL_GREEN;
            st_fg = UI_COL_BG;
            st_bd = UI_COL_GREEN;
        }
    } else if (lq->status == UI_DSP_RING_IQ_PENDING) {
        st_fg = UI_COL_ACCENT;
        st_bd = UI_COL_ACCENT;
    } else if (lq->status == UI_DSP_RING_IQ_REQUIRES_NON_WFM) {
        st_fg = UI_COL_AMBER;
        st_bd = UI_COL_AMBER;
    } else if (lq->status == UI_DSP_RING_IQ_UNSUPPORTED ||
               lq->status == UI_DSP_RING_IQ_ERROR ||
               lq->status == UI_DSP_RING_IQ_NO_MEM) {
        st_bg = UI_COL_RED;
        st_fg = UI_COL_TEXT;
        st_bd = UI_COL_RED;
    }
    int16_t st_w = (int16_t)(strlen(st_lbl) * 6U + 8U);
    if (st_w < 38) st_w = 38;
    ui_gfx_draw_badge(g, (int16_t)(UI_GFX_SCREEN_W - 4 - st_w), 31, st_w, 13,
                      st_lbl, st_bg, st_fg, st_bd);

    // Frequency offset ticks bar (y: 93..102, h=10; tick marks at y=93..94)
    static const char *const k_span_ticks[4][5] = {
        { "-20k", "-10k", "0", "+10k", "+20k" },
        { "-10k", "-5k",  "0", "+5k",  "+10k" },
        { "-5k",  "-2.5k","0", "+2.5k","+5k"  },
        { "-2.5k","-1.2k","0", "+1.2k","+2.5k"},
    };
    const uint8_t zidx = (uint8_t)(lq->zoom & 3U);
    for (int i = 0; i < 5; i++) {
        int16_t tx = tick_x[i];
        ui_gfx_vline(g, tx, 93, 2, (i == 2) ? UI_COL_RED : UI_COL_MUTED);
        const char *tl = k_span_ticks[zidx][i];
        int16_t tw = (int16_t)(strlen(tl) * 6U - 1U);
        int16_t lx = (i == 0) ? sp_x0
                   : (i == 4) ? (int16_t)(sp_x0 + sp_w - tw)
                   : (int16_t)(tx - tw / 2);
        ui_gfx_draw_text(g, lx, 95, tl, (i == 2) ? UI_COL_ACCENT : UI_COL_MUTED, 1);
    }

    // Scrolling color waterfall (x: 0..319, y: 103..197; inner x: 1..318, y: 104..197, 94 rows)
    const int16_t wf_y0 = 104;
    const int16_t wf_h = 94;
    ui_gfx_hline(g, 0, 103, UI_GFX_SCREEN_W, UI_COL_BORDER);
    ui_gfx_vline(g, 0, wf_y0, wf_h, UI_COL_BORDER);
    ui_gfx_vline(g, UI_GFX_SCREEN_W - 1, wf_y0, wf_h, UI_COL_BORDER);
    ui_gfx_fill_rect(g, sp_x0, wf_y0, sp_w, wf_h, wf_bg);

    if (lq->wf_alloc_failed || lq->wf_packed == NULL) {
        ui_gfx_draw_text_clipped(g, 64, 147, 200, "Waterfall paused: low RAM",
                                 UI_COL_AMBER, 1);
    } else if (lq->wf_count > 0U && lq->wf_capacity > 0U && g->buf != NULL &&
               g->width >= (int16_t)(sp_x0 + (int16_t)UI_DSP_RING_IQ_WIDTH)) {
        int16_t y_lo = wf_y0;
        int16_t y_hi = (int16_t)(wf_y0 + wf_h);
        if (y_lo < g->band_y) y_lo = g->band_y;
        if (y_hi > (int16_t)(g->band_y + g->band_h)) y_hi = (int16_t)(g->band_y + g->band_h);
        // Stretch compact 64-row (or 32-row fallback) 4-bit ring cleanly across 94px height.
        uint16_t src_rows = lq->wf_capacity;
        for (int16_t y = y_lo; y < y_hi; y++) {
            uint16_t age = (uint16_t)(((uint32_t)(y - wf_y0) * (uint32_t)src_rows) / (uint32_t)wf_h);
            if (age >= lq->wf_count) {
                break;
            }
            uint16_t *dst = g->buf + (size_t)(y - g->band_y) * (size_t)g->width + (size_t)sp_x0;
            for (uint16_t x = 0U; x < UI_DSP_RING_IQ_WIDTH; x++) {
                dst[x] = dsp_ring_iq_wf_color(lq->theme, ui_dsp_ring_iq_wf_code_at(vm, age, x));
            }
            if ((y & 3) == 0 && dial_x >= sp_x0 && dial_x < (int16_t)(sp_x0 + sp_w)) {
                g->buf[(size_t)(y - g->band_y) * (size_t)g->width + (size_t)dial_x] = UI_COL_RED;
            }
        }
    } else if (lq->status == UI_DSP_RING_IQ_LIVE) {
        ui_gfx_draw_text_clipped(g, 92, 147, 160, "Collecting waterfall...", UI_COL_MUTED, 1);
    }

    // ---- 3. Bottom Contextual Bar (42px, y: 198..239) ----
    ui_gfx_fill_rect(g, 0, 198, UI_GFX_SCREEN_W, 26, UI_COL_CARD);
    ui_gfx_hline(g, 0, 198, UI_GFX_SCREEN_W, UI_COL_BORDER);

    char bw_txt[12], stp_txt[12], pk_txt[14];
    ui_format_bw_short(&vm->radio, bw_txt, sizeof(bw_txt));
    ui_format_step_short(ui_presenter_active_step_hz(vm), stp_txt, sizeof(stp_txt));
    if (lq->valid) {
        int pk = lq->peak_snr_db10;
        snprintf(pk_txt, sizeof(pk_txt), "%s%d.%ddB",
                 (pk < 0) ? "-" : "+", abs(pk) / 10, abs(pk) % 10);
    } else {
        snprintf(pk_txt, sizeof(pk_txt), "--.-dB");
    }

    // BW | Step | Peak compact metric slots (x: 4..206)
    ui_gfx_draw_text(g, 6, 202, "BW", UI_COL_MUTED, 1);
    ui_gfx_draw_text_clipped(g, 6, 212, 60, bw_txt, UI_COL_AMBER, 1);
    ui_gfx_vline(g, 69, 202, 18, UI_COL_BORDER);

    ui_gfx_draw_text(g, 74, 202, "STEP", UI_COL_MUTED, 1);
    ui_gfx_draw_text_clipped(g, 74, 212, 56, stp_txt, UI_COL_ACCENT, 1);
    ui_gfx_vline(g, 134, 202, 18, UI_COL_BORDER);

    ui_gfx_draw_text(g, 139, 202, "PEAK", UI_COL_MUTED, 1);
    ui_gfx_draw_text_clipped(g, 139, 212, 68, pk_txt, UI_COL_GREEN, 1);

    // Single-encoder context pill: TUNE | ZOOM | BW (x: 211..315, h=20)
    ui_gfx_fill_rect(g, 211, 201, 105, 20, UI_COL_BG);
    ui_gfx_draw_rect(g, 211, 201, 105, 20, UI_COL_BORDER);
    static const char *const k_knob_lbl[3] = { "TUNE", "ZOOM", "BW" };
    static const int16_t k_knob_x[3] = { 213, 249, 285 };
    static const int16_t k_knob_w[3] = { 34, 34, 29 };
    const uint16_t k_knob_col[3] = { UI_COL_ACCENT, UI_COL_AMBER, UI_COL_GREEN };
    uint8_t km = (lq->knob_mode < UI_SCOPE_KNOB_COUNT) ? lq->knob_mode : 0U;
    for (int i = 0; i < 3; i++) {
        bool active = ((uint8_t)i == km);
        ui_gfx_draw_badge(g, k_knob_x[i], 203, k_knob_w[i], 16, k_knob_lbl[i],
                          active ? k_knob_col[i] : UI_COL_CARD_ALT,
                          active ? UI_COL_BG : UI_COL_MUTED,
                          active ? k_knob_col[i] : UI_COL_BORDER);
    }

    // Compact softkey strip / toast (y: 224..239)
    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else {
        static const char *const k_scope_keys[5] = { "INFO", "ZOOM", "BW", "RST", "MENU" };
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_BG);
        ui_gfx_hline(g, 0, 224, UI_GFX_SCREEN_W, UI_COL_BORDER);
        for (int i = 0; i < 5; i++) {
            int16_t kx = (int16_t)(4 + i * 63);
            uint16_t kfg = (i == 0) ? UI_COL_ACCENT : UI_COL_MUTED;
            ui_gfx_draw_badge(g, kx, 225, 60, 14, k_scope_keys[i],
                              UI_COL_CARD_ALT, kfg, UI_COL_BORDER);
        }
    }
}

// Secondary INFO cycle card (Main/Scope -> Info Detail -> Band Sweep -> back).
// Hosts all overflow RF/RDS telemetry kept off the clean 320x240 waterfall view.
static void render_info_detail_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    ui_gfx_draw_text(g, 6, 8, "INFO DETAIL", UI_COL_ACCENT, 1);

    char fbuf[16];
    char hdr_f[32];
    ui_format_freq_hz_str_step(vm->radio.band, vm->radio.demod,
                               ui_radio_effective_freq_hz(&vm->radio),
                               ui_presenter_active_step_hz(vm),
                               fbuf, sizeof(fbuf));
    snprintf(hdr_f, sizeof(hdr_f), "%s %s %s",
             ui_band_short_name(vm->radio.band),
             fbuf,
             ui_demod_short_name(vm->radio.demod));
    ui_gfx_draw_badge(g, 84, 4, 186, 16, hdr_f, UI_COL_CARD_ALT, UI_COL_FREQ, UI_COL_BORDER);
    ui_gfx_draw_badge(g, 274, 4, 42, 16, "2/3", UI_COL_ACCENT, UI_COL_BG, UI_COL_ACCENT);

    // Card 1: RF & Signal Quality (y: 28..98, h=70)
    ui_gfx_fill_rect(g, 4, 28, 312, 70, UI_COL_CARD);
    ui_gfx_draw_rect(g, 4, 28, 312, 70, UI_COL_BORDER);

    int lv = vm->radio.level_db10;
    char sig_line[48];
    snprintf(sig_line, sizeof(sig_line), "LEVEL %d.%d dBf   SNR %d dB",
             lv / 10, abs(lv % 10), (int)vm->radio.snr_db);
    ui_gfx_draw_text(g, 10, 34, sig_line, UI_COL_TEXT, 1);

    char sql_buf[16];
    if (vm->radio.auto_squelch) {
        snprintf(sql_buf, sizeof(sql_buf), "SQL:AUTO");
    } else if (vm->radio.squelch_db >= 0) {
        snprintf(sql_buf, sizeof(sql_buf), "SQL:%ddB", (int)vm->radio.squelch_db);
    } else {
        snprintf(sql_buf, sizeof(sql_buf), "SQL:OFF");
    }
    ui_gfx_draw_badge(g, 248, 31, 62, 13, sql_buf, UI_COL_CARD_ALT, UI_COL_AMBER, UI_COL_BORDER);

    uint16_t usn = vm->radio.usn_pct > 100U ? 100U : vm->radio.usn_pct;
    uint16_t wam = vm->radio.wam_pct > 100U ? 100U : vm->radio.wam_pct;
    uint16_t mod = vm->radio.mod_pct > 100U ? 100U : vm->radio.mod_pct;
    char mtxt[24];

    snprintf(mtxt, sizeof(mtxt), "USN %3u%%", (unsigned)usn);
    ui_gfx_draw_text(g, 10, 50, mtxt, UI_COL_MUTED, 1);
    ui_gfx_draw_segmented_bar(g, 64, 50, 88, 8, 10, (uint8_t)((usn + 5U) / 10U),
                              UI_COL_ACCENT, UI_COL_AMBER, UI_COL_RED);

    snprintf(mtxt, sizeof(mtxt), "WAM %3u%%", (unsigned)wam);
    ui_gfx_draw_text(g, 162, 50, mtxt, UI_COL_MUTED, 1);
    ui_gfx_draw_segmented_bar(g, 222, 50, 86, 8, 10, (uint8_t)((wam + 5U) / 10U),
                              UI_COL_ACCENT, UI_COL_AMBER, UI_COL_RED);

    snprintf(mtxt, sizeof(mtxt), "OFFSET %+d kHz", (int)vm->radio.offset_khz);
    ui_gfx_draw_text(g, 10, 68, mtxt, UI_COL_TEXT, 1);

    if (vm->radio.deviation_khz10 > 0U && vm->radio.demod == UI_DEMOD_WFM) {
        uint16_t dev_pct = (uint16_t)((vm->radio.deviation_khz10 * 100U) / 1000U);
        if (dev_pct > 100U) dev_pct = 100U;
        snprintf(mtxt, sizeof(mtxt), "DEV %u.%uk",
                 (unsigned)(vm->radio.deviation_khz10 / 10U),
                 (unsigned)(vm->radio.deviation_khz10 % 10U));
        ui_gfx_draw_text(g, 162, 68, mtxt, UI_COL_MUTED, 1);
        ui_gfx_draw_segmented_bar(g, 222, 68, 86, 8, 10, (uint8_t)((dev_pct + 5U) / 10U),
                                  UI_COL_GREEN, UI_COL_YELLOW, UI_COL_RED);
    } else {
        snprintf(mtxt, sizeof(mtxt), "MOD %3u%%", (unsigned)mod);
        ui_gfx_draw_text(g, 162, 68, mtxt, UI_COL_MUTED, 1);
        ui_gfx_draw_segmented_bar(g, 222, 68, 86, 8, 10, (uint8_t)((mod + 5U) / 10U),
                                  UI_COL_GREEN, UI_COL_YELLOW, UI_COL_RED);
    }

    char bw_b[12], stp_b[12];
    ui_format_bw_short(&vm->radio, bw_b, sizeof(bw_b));
    ui_format_step_short(ui_presenter_active_step_hz(vm), stp_b, sizeof(stp_b));
    char dsp_line[80];
    snprintf(dsp_line, sizeof(dsp_line), "BW:%s  STP:%s  AGC:%u  ANT:%s  VOL:%u%%",
             bw_b, stp_b, (unsigned)vm->radio.agc_index,
             (vm->radio.antenna_index > 0U) ? "EXT" : "INT",
             (unsigned)vm->radio.volume_pct);
    ui_gfx_draw_text_clipped(g, 10, 84, 300, dsp_line, UI_COL_MUTED, 1);

    // Card 2: RDS / RT+ / AF / DX Metadata (y: 102..220, h=118)
    ui_gfx_fill_rect(g, 4, 102, 312, 118, UI_COL_CARD);
    ui_gfx_draw_rect(g, 4, 102, 312, 118,
                     vm->radio.rds_synced ? UI_COL_INDIGO : UI_COL_BORDER);

    if (ui_band_is_fm_like(vm->radio.band) && vm->radio.band != UI_BAND_AIR) {
        ui_gfx_draw_text(g, 10, 108, "RDS & METADATA", UI_COL_ACCENT, 1);
        ui_gfx_draw_badge(g, 240, 105, 70, 13,
                          ui_rds_mode_short_name(vm->radio.rds_mode),
                          UI_COL_CARD_ALT,
                          vm->radio.rds_synced ? UI_COL_GREEN : UI_COL_MUTED,
                          UI_COL_BORDER);

        char pi_line[32];
        const char *cc = ui_rds_ecc_country_code(vm->radio.rds_has_pi ? vm->radio.rds_pi : NULL,
                                                 vm->radio.rds_has_ecc,
                                                 vm->radio.rds_ecc);
        if (cc != NULL) {
            snprintf(pi_line, sizeof(pi_line), "PI:%s [%s]",
                     vm->radio.rds_has_pi ? vm->radio.rds_pi : "----", cc);
        } else {
            snprintf(pi_line, sizeof(pi_line), "PI:%s",
                     vm->radio.rds_has_pi ? vm->radio.rds_pi : "----");
        }
        ui_gfx_draw_text(g, 10, 123, pi_line, UI_COL_FREQ, 1);

        char ps_disp[48];
        ui_format_ps_display(vm, ps_disp, sizeof(ps_disp));
        ui_gfx_draw_text_clipped(g, 102, 123, 132, ps_disp, UI_COL_TEXT, 1);

        const char *pty = (vm->radio.rds_has_pty && vm->radio.rds_pty < 32U)
                          ? s_pty_names[vm->radio.rds_pty] : "--";
        ui_gfx_draw_text_clipped(g, 240, 123, 70, pty, UI_COL_AMBER, 1);

        // Status chips row (TP / TA / MS / EON)
        ui_gfx_draw_badge(g, 10, 136, 24, 13, "TP",
                          vm->radio.rds_tp ? UI_COL_ACCENT : UI_COL_CARD_ALT,
                          vm->radio.rds_tp ? UI_COL_BG : UI_COL_MUTED, UI_COL_BORDER);
        ui_gfx_draw_badge(g, 37, 136, 24, 13, "TA",
                          vm->radio.rds_ta ? UI_COL_RED : UI_COL_CARD_ALT,
                          vm->radio.rds_ta ? UI_COL_TEXT : UI_COL_MUTED, UI_COL_BORDER);
        const char *ms_l = vm->radio.rds_has_ms ? (vm->radio.rds_ms ? "MUS" : "SPC") : "M/S";
        ui_gfx_draw_badge(g, 64, 136, 30, 13, ms_l,
                          vm->radio.rds_has_ms ? UI_COL_INDIGO : UI_COL_CARD_ALT,
                          vm->radio.rds_has_ms ? UI_COL_BG : UI_COL_MUTED, UI_COL_BORDER);
        char eon_b[16];
        snprintf(eon_b, sizeof(eon_b), "EON:%u", (unsigned)vm->radio.rds_eon_count);
        ui_gfx_draw_badge(g, 97, 136, 46, 13, eon_b,
                          UI_COL_CARD_ALT,
                          vm->radio.rds_eon_count > 0U ? UI_COL_ACCENT : UI_COL_MUTED,
                          UI_COL_BORDER);
        if (vm->radio.rds_has_ecc) {
            char ecc_b[14];
            snprintf(ecc_b, sizeof(ecc_b), "ECC:%02X", (unsigned)vm->radio.rds_ecc);
            ui_gfx_draw_badge(g, 146, 136, 48, 13, ecc_b, UI_COL_CARD_ALT, UI_COL_GREEN, UI_COL_BORDER);
        }
        if (vm->radio.pi_squelch_enabled) {
            ui_gfx_draw_badge(g, 198, 136, 46, 13, "PI-SQL", UI_COL_AMBER, UI_COL_BG, UI_COL_AMBER);
        }

        // Alternative Frequencies (AF) summary
        char af_line[96];
        if (vm->radio.rds_af_count > 0U) {
            int pos = snprintf(af_line, sizeof(af_line), "AF(%u):", (unsigned)vm->radio.rds_af_count);
            uint8_t show = vm->radio.rds_af_count < 6U ? vm->radio.rds_af_count : 6U;
            for (uint8_t i = 0; i < show && pos > 0 && (size_t)pos < sizeof(af_line) - 10U; i++) {
                uint32_t fk = vm->radio.rds_af_list_khz[i];
                pos += snprintf(af_line + pos, sizeof(af_line) - (size_t)pos,
                                " %u.%u", (unsigned)(fk / 1000U), (unsigned)((fk % 1000U) / 100U));
            }
            if (vm->radio.rds_af_count > show && (size_t)pos < sizeof(af_line) - 4U) {
                snprintf(af_line + pos, sizeof(af_line) - (size_t)pos, "...");
            }
        } else {
            snprintf(af_line, sizeof(af_line), "AF: none received");
        }
        ui_gfx_draw_text_clipped(g, 10, 155, 300, af_line,
                                 vm->radio.rds_af_count > 0U ? UI_COL_GREEN : UI_COL_MUTED, 1);

        // Two-line RadioText with word-boundary wrap
        const char *rt = vm->radio.rds_has_rt ? vm->radio.rds_rt : "";
        if (rt[0] != '\0') {
            char rt1[52], rt2[52];
            size_t rlen = strlen(rt);
            size_t c1 = rlen;
            size_t next_off = rlen;
            if (rlen > 45U) {
                c1 = 45U;
                while (c1 > 20U && rt[c1] != ' ') {
                    c1--;
                }
                if (rt[c1] == ' ') {
                    next_off = c1 + 1U;
                } else {
                    c1 = 45U;
                    next_off = 45U;
                }
            }
            memcpy(rt1, rt, c1);
            rt1[c1] = '\0';
            snprintf(rt2, sizeof(rt2), "%s", (next_off < rlen) ? (rt + next_off) : "");
            ui_gfx_draw_text(g, 10, 169, "RT:", UI_COL_MUTED, 1);
            ui_gfx_draw_text_clipped(g, 30, 169, 280, rt1, UI_COL_TEXT, 1);
            if (rt2[0] != '\0') {
                ui_gfx_draw_text_clipped(g, 30, 180, 280, rt2, UI_COL_TEXT, 1);
            }
        } else {
            ui_gfx_draw_text(g, 10, 172, "RT: waiting for RadioText...", UI_COL_MUTED, 1);
        }

        // RT+ line (honest empty state when no tags decoded)
        ui_gfx_hline(g, 10, 194, 300, UI_COL_BORDER);
        ui_gfx_draw_text(g, 10, 200, "RT+:", UI_COL_AMBER, 1);
        if (vm->radio.rds_rt_plus[0] != '\0') {
            ui_gfx_draw_text_clipped(g, 38, 200, 272, vm->radio.rds_rt_plus, UI_COL_FREQ, 1);
        } else {
            ui_gfx_draw_text_clipped(g, 38, 200, 272, "-- (no RT+ tags yet)", UI_COL_MUTED, 1);
        }
        char raw_hint[48];
        snprintf(raw_hint, sizeof(raw_hint), "Polar:%s  FMSI:%s  LongPS:%s",
                 ui_polar_mode_name(vm->radio.polar_mode),
                 vm->radio.fmsi_enabled ? "ON" : "OFF",
                 ui_long_ps_mode_name(vm->radio.long_ps_mode));
        ui_gfx_draw_text_clipped(g, 10, 210, 300, raw_hint, UI_COL_MUTED, 1);
    } else {
        // Non-FM overflow metadata (AM/LW/MW/SW/SSB/CW/SAM/AIR)
        ui_gfx_draw_text(g, 10, 108, "DX & DSP DETAIL", UI_COL_ACCENT, 1);
        const char *mband = ui_am_sw_meter_band_name(vm->radio.band, vm->radio.freq_khz);
        if (mband != NULL) {
            ui_gfx_draw_text_clipped(g, 10, 124, 300, mband, UI_COL_AMBER, 1);
        }
        char dsp2[60];
        snprintf(dsp2, sizeof(dsp2), "AM NR:%s  NB:%u%%  COCH:%u%%",
                 vm->radio.am_nr ? "ON" : "OFF",
                 (unsigned)vm->radio.am_nb,
                 (unsigned)vm->radio.am_cochannel);
        ui_gfx_draw_text_clipped(g, 10, 140, 300, dsp2, UI_COL_TEXT, 1);

        char dsp3[60];
        snprintf(dsp3, sizeof(dsp3), "SAM SB:%s  SSB AGC:%s  CW NAR:%s",
                 ui_sam_side_name(vm->radio.sam_side),
                 vm->radio.ssb_agc_fast ? "FAST" : "SLOW",
                 vm->radio.cw_narrow ? "ON" : "OFF");
        ui_gfx_draw_text_clipped(g, 10, 155, 300, dsp3, UI_COL_MUTED, 1);

        ui_gfx_hline(g, 10, 172, 300, UI_COL_BORDER);
        if (vm->radio.eibi_has_match && vm->radio.eibi_station[0] != '\0') {
            ui_gfx_draw_text(g, 10, 179, "EiBi ON AIR:", UI_COL_GREEN, 1);
            ui_gfx_draw_text_clipped(g, 10, 192, 300, vm->radio.eibi_station, UI_COL_TEXT, 1);
            char ew[48];
            snprintf(ew, sizeof(ew), "%s  %s", vm->radio.eibi_window, vm->radio.eibi_meta);
            ui_gfx_draw_text_clipped(g, 10, 205, 300, ew, UI_COL_MUTED, 1);
        } else {
            ui_gfx_draw_text(g, 10, 186, "EiBi: no matching broadcast schedule", UI_COL_MUTED, 1);
        }
    }

    // Bottom navigation strip (y: 224..239)
    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_BG);
        ui_gfx_hline(g, 0, 224, UI_GFX_SCREEN_W, UI_COL_BORDER);
        ui_gfx_draw_badge(g, 4,   225, 102, 14, "INFO:Sweep",  UI_COL_CARD_ALT, UI_COL_ACCENT, UI_COL_BORDER);
        ui_gfx_draw_badge(g, 109, 225, 102, 14, "BACK:Return", UI_COL_CARD_ALT, UI_COL_TEXT,   UI_COL_BORDER);
        ui_gfx_draw_badge(g, 214, 225, 102, 14, "MENU",        UI_COL_CARD_ALT, UI_COL_MUTED,  UI_COL_BORDER);
    }
}

static void render_rds_raw_popup(ui_gfx_t *g, const ui_vm_t *vm)
{
    uint8_t grp = vm->rds_stats_cursor;
    if (grp >= UI_RDS_GROUP_SLOTS) grp = 0U;
    const ui_rds_group_frame_t *f = &vm->rds_stats.last_frame[grp];
    uint32_t cnt = vm->rds_stats.group_counts[grp];

    // Sits cleanly over the group grid (y: 98..221) so the A/B/C/D block error
    // histogram above (y: 28..96) stays fully visible during raw inspection.
    ui_gfx_fill_rect(g, 10, 98, 300, 123, UI_COL_CARD_ALT);
    ui_gfx_draw_rect(g, 10, 98, 300, 123, UI_COL_ACCENT);
    ui_gfx_draw_rect(g, 11, 99, 298, 121, UI_COL_BORDER);

    char hdr[48];
    snprintf(hdr, sizeof(hdr), "RAW GROUP %s  (CNT:%u)",
             ui_rds_group_label(grp), (unsigned)cnt);
    ui_gfx_draw_text(g, 18, 105, hdr, UI_COL_ACCENT, 1);
    ui_gfx_draw_badge(g, 244, 102, 60, 14, f->valid ? "CAPTURED" : "NO DATA",
                      f->valid ? UI_COL_GREEN : UI_COL_CARD,
                      f->valid ? UI_COL_BG : UI_COL_MUTED,
                      f->valid ? UI_COL_GREEN : UI_COL_BORDER);
    ui_gfx_hline(g, 16, 118, 288, UI_COL_BORDER);

    if (!f->valid) {
        ui_gfx_draw_text(g, 48, 152, "No frames captured for this group", UI_COL_MUTED, 1);
        ui_gfx_draw_text(g, 40, 206, "ROT:Other Group   ENC/MOD:Close", UI_COL_MUTED, 1);
        return;
    }

    static const char *const k_err_lbl[4] = { "0:OK ", "1:SML", "2:LRG", "3:BAD" };
    const uint16_t k_err_col[4] = { UI_COL_GREEN, UI_COL_ACCENT, UI_COL_AMBER, UI_COL_RED };
    const uint16_t words[4] = { f->block_a, f->block_b, f->block_c, f->block_d };
    const char blk_ch[4] = { 'A', 'B', 'C', 'D' };
    const uint8_t errs[4] = {
        (uint8_t)((f->dec_error >> 14) & 0x03U),
        (uint8_t)((f->dec_error >> 12) & 0x03U),
        (uint8_t)((f->dec_error >> 10) & 0x03U),
        (uint8_t)((f->dec_error >> 8) & 0x03U),
    };

    for (int b = 0; b < 4; b++) {
        int16_t ry = (int16_t)(124 + b * 16);
        uint8_t hi = (uint8_t)(words[b] >> 8);
        uint8_t lo = (uint8_t)(words[b] & 0xFFU);
        char chi = (hi >= 0x20U && hi <= 0x7EU) ? (char)hi : '.';
        char clo = (lo >= 0x20U && lo <= 0x7EU) ? (char)lo : '.';

        char line[56];
        snprintf(line, sizeof(line), "BLK %c: 0x%04X  [%02X %02X]  '%c' '%c'",
                 blk_ch[b], (unsigned)words[b], (unsigned)hi, (unsigned)lo, chi, clo);
        ui_gfx_draw_text(g, 18, ry, line, UI_COL_TEXT, 1);

        uint8_t e = errs[b] & 0x03U;
        ui_gfx_draw_badge(g, 252, (int16_t)(ry - 2), 52, 13, k_err_lbl[e],
                          UI_COL_CARD, k_err_col[e], k_err_col[e]);
    }

    // Combined ASCII preview strip
    ui_gfx_fill_rect(g, 16, 190, 288, 22, UI_COL_BG);
    ui_gfx_draw_rect(g, 16, 190, 288, 22, UI_COL_BORDER);
    char ascii_buf[9];
    ui_format_rds_raw_ascii(f, ascii_buf);
    char aline[56];
    snprintf(aline, sizeof(aline), "ASCII [A..D]: \"%s\"   ERR:0x%04X",
             ascii_buf, (unsigned)f->dec_error);
    ui_gfx_draw_text_clipped(g, 22, 197, 276, aline, UI_COL_FREQ, 1);
}

static void render_rds_stats_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    ui_gfx_draw_text(g, 6, 8, "RDS STATS & RAW", UI_COL_ACCENT, 1);

    char gtot[24];
    snprintf(gtot, sizeof(gtot), "GRP:%u", (unsigned)vm->rds_stats.total_groups);
    ui_gfx_draw_badge(g, 168, 4, 78, 16, gtot, UI_COL_CARD_ALT, UI_COL_TEXT, UI_COL_BORDER);

    char selb[14];
    snprintf(selb, sizeof(selb), "SEL:%s", ui_rds_group_label(vm->rds_stats_cursor));
    ui_gfx_draw_badge(g, 250, 4, 64, 16, selb, UI_COL_ACCENT, UI_COL_BG, UI_COL_ACCENT);

    // Top card: A/B/C/D block error stacked histogram (y: 28..96)
    ui_gfx_fill_rect(g, 4, 28, 312, 68, UI_COL_CARD);
    ui_gfx_draw_rect(g, 4, 28, 312, 68, UI_COL_BORDER);
    ui_gfx_draw_text(g, 10, 32, "BLOCK ERR HIST", UI_COL_AMBER, 1);

    // Mini legend (x: 146..310)
    ui_gfx_fill_rect(g, 146, 33, 6, 6, UI_COL_GREEN);
    ui_gfx_draw_text(g, 154, 32, "OK", UI_COL_MUTED, 1);
    ui_gfx_fill_rect(g, 178, 33, 6, 6, UI_COL_ACCENT);
    ui_gfx_draw_text(g, 186, 32, "SML", UI_COL_MUTED, 1);
    ui_gfx_fill_rect(g, 216, 33, 6, 6, UI_COL_AMBER);
    ui_gfx_draw_text(g, 224, 32, "LRG", UI_COL_MUTED, 1);
    ui_gfx_fill_rect(g, 254, 33, 6, 6, UI_COL_RED);
    ui_gfx_draw_text(g, 262, 32, "BAD", UI_COL_MUTED, 1);

    static const char k_blk_lbl[4] = { 'A', 'B', 'C', 'D' };
    const uint16_t k_bin_col[4] = { UI_COL_GREEN, UI_COL_ACCENT, UI_COL_AMBER, UI_COL_RED };
    for (int b = 0; b < 4; b++) {
        int16_t by = (int16_t)(44 + b * 12);
        char bl[8];
        snprintf(bl, sizeof(bl), "BLK %c", k_blk_lbl[b]);
        ui_gfx_draw_text(g, 10, (int16_t)(by + 1), bl, UI_COL_TEXT, 1);

        const int16_t bar_x = 48;
        const int16_t bar_w = 196;
        ui_gfx_fill_rect(g, bar_x, by, bar_w, 9, UI_COL_BG);
        ui_gfx_draw_rect(g, bar_x, by, bar_w, 9, UI_COL_BORDER);

        uint32_t tot = vm->rds_stats.block_total[b];
        if (tot > 0U) {
            int16_t cx = (int16_t)(bar_x + 1);
            int16_t inner_w = (int16_t)(bar_w - 2);
            for (int lv = 0; lv < 4; lv++) {
                uint32_t c = vm->rds_stats.block_err_bins[b][lv];
                if (c == 0U) continue;
                int16_t seg_w = (int16_t)(((uint64_t)c * (uint64_t)inner_w) / tot);
                if (seg_w < 1) seg_w = 1;
                if (cx + seg_w > bar_x + bar_w - 1) {
                    seg_w = (int16_t)((bar_x + bar_w - 1) - cx);
                }
                if (seg_w > 0) {
                    ui_gfx_fill_rect(g, cx, (int16_t)(by + 1), seg_w, 7, k_bin_col[lv]);
                    cx = (int16_t)(cx + seg_w);
                }
            }
            uint32_t ok_pct = (vm->rds_stats.block_err_bins[b][0] * 100U) / tot;
            char pbuf[12];
            snprintf(pbuf, sizeof(pbuf), "%3u%% OK", (unsigned)ok_pct);
            ui_gfx_draw_text(g, 250, (int16_t)(by + 1), pbuf,
                             ok_pct >= 80U ? UI_COL_GREEN : (ok_pct >= 50U ? UI_COL_AMBER : UI_COL_RED), 1);
        } else {
            ui_gfx_draw_text(g, 250, (int16_t)(by + 1), " --% OK", UI_COL_MUTED, 1);
        }
    }

    // Bottom section: 32 group types (0A..15B) in 4 rows x 8 cols (y: 100..220)
    ui_gfx_draw_text(g, 6, 101, "GROUPS 0A-15B  (ENC:Inspect Raw Hex + ASCII)", UI_COL_MUTED, 1);

    const int16_t cols = 8;
    const int16_t cw = 37;
    const int16_t ch = 25;
    const int16_t gx = 2;
    const int16_t gy = 2;
    const int16_t sx = 5;
    const int16_t sy = 113;

    for (uint8_t i = 0U; i < UI_RDS_GROUP_SLOTS; i++) {
        int16_t col = (int16_t)(i % cols);
        int16_t row = (int16_t)(i / cols);
        int16_t tx = (int16_t)(sx + col * (cw + gx));
        int16_t ty = (int16_t)(sy + row * (ch + gy));
        uint32_t cnt = vm->rds_stats.group_counts[i];
        bool sel = (i == vm->rds_stats_cursor);

        uint16_t bg = sel ? UI_COL_ACCENT : (cnt > 0U ? UI_COL_CARD : UI_COL_BG);
        uint16_t bd = sel ? UI_COL_FREQ : (cnt > 0U ? UI_COL_INDIGO : UI_COL_BORDER);
        uint16_t fg_top = sel ? UI_COL_BG : (cnt > 0U ? UI_COL_ACCENT : UI_COL_MUTED);
        uint16_t fg_cnt = sel ? UI_COL_BG : (cnt > 0U ? UI_COL_TEXT : UI_COL_BORDER);

        ui_gfx_fill_rect(g, tx, ty, cw, ch, bg);
        ui_gfx_draw_rect(g, tx, ty, cw, ch, bd);

        const char *glbl = ui_rds_group_label(i);
        int16_t lw = (int16_t)(strlen(glbl) * 6U - 1U);
        ui_gfx_draw_text(g, (int16_t)(tx + (cw - lw) / 2), (int16_t)(ty + 3), glbl, fg_top, 1);

        char cbuf[16];
        if (cnt == 0U) {
            snprintf(cbuf, sizeof(cbuf), "-");
        } else if (cnt > 99999U) {
            snprintf(cbuf, sizeof(cbuf), "99k+");
        } else if (cnt > 999U) {
            snprintf(cbuf, sizeof(cbuf), "%uk", (unsigned)(cnt / 1000U));
        } else {
            snprintf(cbuf, sizeof(cbuf), "%u", (unsigned)cnt);
        }
        int16_t nw = (int16_t)(strlen(cbuf) * 6U - 1U);
        ui_gfx_draw_text(g, (int16_t)(tx + (cw - nw) / 2), (int16_t)(ty + 14), cbuf, fg_cnt, 1);
    }

    if (vm->rds_raw_popup) {
        render_rds_raw_popup(g, vm);
    }

    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 vm->rds_raw_popup
                                     ? "ROT:Switch Group  ENC/MOD:Close Raw Popup"
                                     : "ROT:Select Group  ENC:Raw Hex/ASCII  MOD:Back",
                                 UI_COL_MUTED, 1);
    }
}

static void render_af_list_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    ui_gfx_draw_text(g, 6, 8, "RDS AF LIST", UI_COL_ACCENT, 1);

    ui_gfx_draw_badge(g, 166, 4, 72, 16,
                      vm->af_view.method_b ? "METHOD B" : "METHOD A",
                      UI_COL_CARD_ALT,
                      vm->af_view.method_b ? UI_COL_GREEN : UI_COL_AMBER,
                      vm->af_view.method_b ? UI_COL_GREEN : UI_COL_AMBER);

    char cbuf[12];
    snprintf(cbuf, sizeof(cbuf), "%u/%u", (unsigned)vm->af_view.count, (unsigned)UI_RDS_AF_MAX);
    ui_gfx_draw_badge(g, 242, 4, 72, 16, cbuf, UI_COL_CARD_ALT, UI_COL_TEXT, UI_COL_BORDER);

    // Frozen home frequency & audition status bar (y: 28..52)
    ui_gfx_fill_rect(g, 4, 28, 312, 24, UI_COL_CARD);
    ui_gfx_draw_rect(g, 4, 28, 312, 24,
                     vm->af_view.audition_khz > 0U ? UI_COL_AMBER : UI_COL_INDIGO);
    char hf[16];
    ui_format_freq_str(vm->af_view.origin_band, vm->af_view.origin_freq_khz, hf, sizeof(hf));
    char hline[48];
    snprintf(hline, sizeof(hline), "HOME: %s [%s] %s",
             hf,
             vm->af_view.origin_pi[0] != '\0' ? vm->af_view.origin_pi : "----",
             vm->af_view.origin_ps[0] != '\0' ? vm->af_view.origin_ps : "");
    ui_gfx_draw_text_clipped(g, 10, 36, 212, hline, UI_COL_TEXT, 1);

    if (vm->af_view.audition_khz > 0U) {
        char afb[16];
        char ab[20];
        uint8_t aband = (vm->af_view.audition_khz < 46000U) ? UI_BAND_MW : UI_BAND_FM;
        ui_format_freq_str(aband, vm->af_view.audition_khz, afb, sizeof(afb));
        snprintf(ab, sizeof(ab), "AUD:%s", afb);
        ui_gfx_draw_badge(g, 226, 32, 84, 16, ab, UI_COL_AMBER, UI_COL_BG, UI_COL_AMBER);
    } else {
        ui_gfx_draw_badge(g, 226, 32, 84, 16, "ON HOME", UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
    }

    // 2 columns x 7 rows = 14 items per page (y: 56..220)
    if (vm->af_view.count == 0U) {
        ui_gfx_fill_rect(g, 16, 98, 288, 60, UI_COL_CARD);
        ui_gfx_draw_rect(g, 16, 98, 288, 60, UI_COL_BORDER);
        ui_gfx_draw_text(g, 48, 118, "No AF frequencies decoded yet", UI_COL_MUTED, 1);
        ui_gfx_draw_text(g, 40, 134, "Tune a strong FM RDS station first", UI_COL_MUTED, 1);
    } else {
        const uint8_t per_page = 14U;
        uint8_t page_start = (uint8_t)((vm->af_view.cursor / per_page) * per_page);
        for (uint8_t i = 0U; i < per_page; i++) {
            uint8_t idx = (uint8_t)(page_start + i);
            if (idx >= vm->af_view.count) break;
            int16_t col = (int16_t)(i / 7U);
            int16_t row = (int16_t)(i % 7U);
            int16_t rx = (int16_t)(6 + col * 156);
            int16_t ry = (int16_t)(57 + row * 23);

            uint32_t fk = vm->af_view.freqs_khz[idx];
            bool sel = (idx == vm->af_view.cursor);
            bool auditing = (vm->af_view.audition_khz == fk);
            bool regional = vm->af_view.is_regional[idx];

            uint16_t bg = sel ? UI_COL_ACCENT : UI_COL_CARD;
            uint16_t bd = sel ? UI_COL_FREQ : (auditing ? UI_COL_GREEN : UI_COL_BORDER);
            uint16_t fg = sel ? UI_COL_BG : (auditing ? UI_COL_GREEN : UI_COL_TEXT);

            ui_gfx_fill_rect(g, rx, ry, 152, 20, bg);
            ui_gfx_draw_rect(g, rx, ry, 152, 20, bd);

            char fbuf[16];
            uint8_t fband = (fk < 46000U) ? UI_BAND_MW : UI_BAND_FM;
            ui_format_freq_str(fband, fk, fbuf, sizeof(fbuf));
            char row_txt[28];
            snprintf(row_txt, sizeof(row_txt), "#%02u %s %s",
                     (unsigned)(idx + 1U), fbuf, (fk < 46000U) ? "kHz" : "MHz");
            ui_gfx_draw_text_clipped(g, (int16_t)(rx + 6), (int16_t)(ry + 6), 114, row_txt, fg, 1);

            if (auditing) {
                ui_gfx_draw_badge(g, (int16_t)(rx + 124), (int16_t)(ry + 3), 24, 14, "ON",
                                  UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
            } else if (regional) {
                ui_gfx_draw_badge(g, (int16_t)(rx + 128), (int16_t)(ry + 3), 20, 14, "R",
                                  sel ? UI_COL_BG : UI_COL_CARD_ALT,
                                  UI_COL_AMBER, UI_COL_AMBER);
            }
        }
    }

    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 "ROT:Select  ENC:Audition  BND:Back Home  MOD:Menu",
                                 UI_COL_MUTED, 1);
    }
}

static void render_eon_list_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    ui_gfx_draw_text(g, 6, 8, "RDS EON NETWORKS", UI_COL_ACCENT, 1);

    ui_gfx_draw_badge(g, 162, 4, 96, 16,
                      vm->radio.eon_ta_enabled ? "TA-AUTO:ON" : "TA-AUTO:OFF",
                      vm->radio.eon_ta_enabled ? UI_COL_GREEN : UI_COL_CARD_ALT,
                      vm->radio.eon_ta_enabled ? UI_COL_BG : UI_COL_MUTED,
                      vm->radio.eon_ta_enabled ? UI_COL_GREEN : UI_COL_BORDER);

    char cbuf[12];
    snprintf(cbuf, sizeof(cbuf), "%u/%u", (unsigned)vm->radio.rds_eon_count, (unsigned)UI_RDS_EON_MAX);
    ui_gfx_draw_badge(g, 262, 4, 52, 16, cbuf, UI_COL_CARD_ALT, UI_COL_TEXT, UI_COL_BORDER);

    int16_t list_y = 28;
    uint8_t visible = 8U;

    if (vm->radio.eon_ta_switched) {
        ui_gfx_fill_rect(g, 4, 28, 312, 30, UI_COL_CARD_ALT);
        ui_gfx_draw_rect(g, 4, 28, 312, 30, UI_COL_RED);

        char tf[16], of[16];
        ui_format_freq_str(UI_BAND_FM, vm->radio.eon_ta_target_khz, tf, sizeof(tf));
        ui_format_freq_str(UI_BAND_FM, vm->radio.eon_ta_origin_khz, of, sizeof(of));

        char l1[44], l2[48];
        snprintf(l1, sizeof(l1), "TA ACTIVE -> %s MHz [%04X]",
                 tf, (unsigned)vm->radio.eon_ta_target_pi);
        snprintf(l2, sizeof(l2), "Origin: %s MHz  (BND: Return Now)", of);
        ui_gfx_draw_text_clipped(g, 10, 32, 224, l1, UI_COL_RED, 1);
        ui_gfx_draw_text_clipped(g, 10, 45, 224, l2, UI_COL_AMBER, 1);

        char rbuf[16];
        if (vm->radio.eon_ta_rem_sec > 0U) {
            snprintf(rbuf, sizeof(rbuf), "RET %2us", (unsigned)vm->radio.eon_ta_rem_sec);
        } else {
            snprintf(rbuf, sizeof(rbuf), "TA LIVE");
        }
        ui_gfx_draw_badge(g, 238, 34, 72, 18, rbuf, UI_COL_RED, UI_COL_TEXT, UI_COL_FREQ);
        list_y = 62;
        visible = 7U;
    }

    if (vm->radio.rds_eon_count == 0U) {
        ui_gfx_fill_rect(g, 16, 98, 288, 60, UI_COL_CARD);
        ui_gfx_draw_rect(g, 16, 98, 288, 60, UI_COL_BORDER);
        ui_gfx_draw_text(g, 38, 118, "Waiting for Group 14A/14B EON data", UI_COL_MUTED, 1);
        ui_gfx_draw_text(g, 34, 134, "Linked networks appear automatically", UI_COL_MUTED, 1);
    } else {
        uint8_t cur = vm->eon_cursor;
        if (cur >= vm->radio.rds_eon_count) {
            cur = (uint8_t)(vm->radio.rds_eon_count - 1U);
        }
        uint8_t top = (cur >= visible) ? (uint8_t)(cur - visible + 1U) : 0U;
        for (uint8_t row = 0U; row < visible; row++) {
            uint8_t idx = (uint8_t)(top + row);
            if (idx >= vm->radio.rds_eon_count) break;
            const ui_rds_eon_item_t *e = &vm->radio.rds_eon[idx];
            int16_t ry = (int16_t)(list_y + row * 23);
            bool sel = (idx == cur);

            ui_gfx_fill_rect(g, 6, ry, 308, 20, sel ? UI_COL_ACCENT : UI_COL_CARD);
            ui_gfx_draw_rect(g, 6, ry, 308, 20,
                             sel ? UI_COL_FREQ : (e->ta ? UI_COL_RED : UI_COL_BORDER));

            char fbuf[16];
            if (e->mapped_freq_khz > 0U) {
                ui_format_freq_str(UI_BAND_FM, e->mapped_freq_khz, fbuf, sizeof(fbuf));
            } else {
                snprintf(fbuf, sizeof(fbuf), " ---.--");
            }
            const char *pty = (e->has_pty && e->pty < 32U) ? s_pty_names[e->pty] : "";
            char line[48];
            snprintf(line, sizeof(line), "%s %-8s %6sM %-7s",
                     e->pi_hex[0] != '\0' ? e->pi_hex : "----",
                     e->ps[0] != '\0' ? e->ps : "--------",
                     fbuf,
                     pty);
            ui_gfx_draw_text_clipped(g, 11, (int16_t)(ry + 6), 246, line,
                                     sel ? UI_COL_BG : UI_COL_TEXT, 1);

            ui_gfx_draw_badge(g, 260, (int16_t)(ry + 3), 24, 14, "TP",
                              e->tp ? UI_COL_ACCENT : UI_COL_CARD_ALT,
                              e->tp ? UI_COL_BG : UI_COL_MUTED, UI_COL_BORDER);
            ui_gfx_draw_badge(g, 286, (int16_t)(ry + 3), 24, 14, "TA",
                              e->ta ? UI_COL_RED : UI_COL_CARD_ALT,
                              e->ta ? UI_COL_TEXT : UI_COL_MUTED, UI_COL_BORDER);
        }
    }

    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 vm->radio.eon_ta_switched
                                     ? "ROT:Sel  ENC:Tune EON  BND:Return Origin  MOD:Back"
                                     : "ROT:Sel  ENC:Tune EON  MOD:Back to Menu",
                                 UI_COL_MUTED, 1);
    }
}

static void render_about_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    ui_gfx_draw_text(g, 8, 8, "DEVICE > ABOUT", UI_COL_ACCENT, 1);
    ui_gfx_draw_badge(g, 210, 4, 104, 16, "EARLY PREVIEW",
                      UI_COL_AMBER, UI_COL_BG, UI_COL_AMBER);

    const ui_about_info_t *ab = &vm->about;
    const char *chip = ab->chip_name[0] != '\0' ? ab->chip_name : "TEF6686";

    // Card 1: RF Tuner Silicon & DSP (y: 28..126, h=98)
    ui_gfx_fill_rect(g, 4, 28, 312, 98, UI_COL_CARD);
    ui_gfx_draw_rect(g, 4, 28, 312, 98, UI_COL_INDIGO);
    ui_gfx_draw_text(g, 12, 34, "RF TUNER & DSP SILICON", UI_COL_ACCENT, 1);
    ui_gfx_draw_badge(g, 232, 31, 78, 15, chip, UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
    ui_gfx_hline(g, 10, 49, 300, UI_COL_BORDER);

    char val[44];
    ui_gfx_draw_text(g, 12, 55, "Chip Model :", UI_COL_MUTED, 1);
    snprintf(val, sizeof(val), "%s (0x%04X -> 0x%04X)",
             chip, (unsigned)ab->chip_model_id, (unsigned)ab->active_dev_id);
    ui_gfx_draw_text_clipped(g, 92, 55, 218, val, UI_COL_FREQ, 1);

    ui_gfx_draw_text(g, 12, 72, "DSP Patch  :", UI_COL_MUTED, 1);
    if (ab->patch_version > 0U) {
        snprintf(val, sizeof(val), "V%u (Active)", (unsigned)ab->patch_version);
    } else {
        snprintf(val, sizeof(val), "AUTO / Unverified");
    }
    ui_gfx_draw_text_clipped(g, 92, 72, 218, val, UI_COL_TEXT, 1);

    ui_gfx_draw_text(g, 12, 89, "FMSI Stereo:", UI_COL_MUTED, 1);
    uint16_t fmsi_col = UI_COL_MUTED;
    if (ab->fmsi_unlocked) {
        snprintf(val, sizeof(val), "UNLOCKED (%s)", ab->fmsi_enabled ? "ON" : "OFF");
        fmsi_col = UI_COL_GREEN;
    } else if (ab->supports_fmsi) {
        snprintf(val, sizeof(val), "NATIVE (%s)", ab->fmsi_enabled ? "ON" : "OFF");
        fmsi_col = UI_COL_ACCENT;
    } else {
        snprintf(val, sizeof(val), "NOT SUPPORTED");
    }
    ui_gfx_draw_text_clipped(g, 92, 89, 218, val, fmsi_col, 1);

    ui_gfx_draw_text(g, 12, 106, "XTAL / RTC :", UI_COL_MUTED, 1);
    const char *xtal = ab->xtal_name[0] != '\0' ? ab->xtal_name : "9.216 MHz";
    const char *rtc = ab->rtc_chip[0] != '\0' ? ab->rtc_chip
                      : (vm->radio.rtc_chip[0] != '\0' ? vm->radio.rtc_chip : "None");
    snprintf(val, sizeof(val), "%s  |  RTC: %s", xtal, rtc);
    ui_gfx_draw_text_clipped(g, 92, 106, 218, val, UI_COL_AMBER, 1);

    // Card 2: Board, Firmware & GitHub Repo (y: 130..220, h=90)
    ui_gfx_fill_rect(g, 4, 130, 312, 90, UI_COL_CARD);
    ui_gfx_draw_rect(g, 4, 130, 312, 90, UI_COL_BORDER);
    ui_gfx_draw_text(g, 12, 136, "FIRMWARE & BOARD TARGET", UI_COL_ACCENT, 1);
    ui_gfx_hline(g, 10, 149, 300, UI_COL_BORDER);

    ui_gfx_draw_text(g, 12, 155, "Board      :", UI_COL_MUTED, 1);
    ui_gfx_draw_text_clipped(g, 92, 155, 218,
                             ab->board_id[0] != '\0' ? ab->board_id : "esp32_320x240",
                             UI_COL_TEXT, 1);

    ui_gfx_draw_text(g, 12, 171, "Firmware   :", UI_COL_MUTED, 1);
    snprintf(val, sizeof(val), "%s (%s)",
             ab->fw_version[0] != '\0' ? ab->fw_version : "dev",
             ab->fw_commit[0] != '\0' ? ab->fw_commit : "local");
    ui_gfx_draw_text_clipped(g, 92, 171, 218, val, UI_COL_ACCENT, 1);

    ui_gfx_draw_text(g, 12, 187, "GitHub     :", UI_COL_MUTED, 1);
    ui_gfx_draw_text_clipped(g, 92, 187, 218,
                             ab->repo_short[0] != '\0'
                                 ? ab->repo_short
                                 : "github.com/wwek/tef6686-esp32-idf",
                             UI_COL_GREEN, 1);

    ui_gfx_draw_text(g, 12, 203, "Posture    :", UI_COL_MUTED, 1);
    ui_gfx_draw_text_clipped(g, 92, 203, 218, "Experimental / RX-Only Receiver",
                             UI_COL_AMBER, 1);

    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 "ENC:Main Screen   BND/MOD:Back to Device Menu",
                                 UI_COL_MUTED, 1);
    }
}

static void format_menu_item(const ui_vm_t *vm, ui_menu_item_t item, char *buf, size_t len)
{
    static const char *const k_rot_names[4] = { "0 deg", "180 deg", "Flip-X", "Flip-Y" };
    switch (item) {
    case UI_MENU_OPEN_TUNER:
        snprintf(buf, len, "1. Tuner / Mode    (Demod/SQL/NMT)  >");
        break;
    case UI_MENU_OPEN_FM_RDS:
        snprintf(buf, len, "2. FM / RDS        (Stats/AF/EON/FM)>");
        break;
    case UI_MENU_OPEN_AM_SW:
        snprintf(buf, len, "3. AM / SW         (NR/NB/CC/SWGrid)>");
        break;
    case UI_MENU_OPEN_DISPLAY:
        snprintf(buf, len, "4. Display         (BL/Sleep/Rot)   >");
        break;
    case UI_MENU_OPEN_DEVICE:
        snprintf(buf, len, "5. Device          (About/WiFi/RTC) >");
        break;
    case UI_MENU_OPEN_PRESETS:
        snprintf(buf, len, "Presets            : Memory Banks   >");
        break;
    case UI_MENU_OPEN_SPECTRUM:
        snprintf(buf, len, "Band Spectrum      : Open / DX Scan >");
        break;
    case UI_MENU_OPEN_MPX:
        snprintf(buf, len, "FM MPX Spectrum    : Open 0-73kHz   >");
        break;
    case UI_MENU_OPEN_DSP_RING_IQ:
        snprintf(buf, len, "DSP Ring IQ 40kHz  : Spec+Waterfall >");
        break;
    case UI_MENU_OPEN_RDS_STATS:
        snprintf(buf, len, "RDS Stats & Raw    : Groups / Hex   >");
        break;
    case UI_MENU_OPEN_AF_LIST:
        snprintf(buf, len, "AF Frequency List  : %u Entries     >", (unsigned)vm->radio.rds_af_count);
        break;
    case UI_MENU_OPEN_EON_LIST:
        snprintf(buf, len, "EON Networks       : %u Linked      >", (unsigned)vm->radio.rds_eon_count);
        break;
    case UI_MENU_RDS_MODE:
        snprintf(buf, len, "RDS Mode           : %s", ui_rds_mode_short_name(vm->radio.rds_mode));
        break;
    case UI_MENU_LONG_PS_MODE:
        snprintf(buf, len, "Long PS Display    : %s", ui_long_ps_mode_name(vm->radio.long_ps_mode));
        break;
    case UI_MENU_RAW_RT:
        snprintf(buf, len, "Raw RT Codes       : %s", vm->radio.raw_rt_enabled ? "ON" : "OFF");
        break;
    case UI_MENU_EON_TA_AUTO:
        snprintf(buf, len, "EON TA Auto-Switch : %s", vm->radio.eon_ta_enabled ? "ON" : "OFF");
        break;
    case UI_MENU_PI_SQUELCH:
        if (!vm->radio.pi_squelch_enabled) {
            snprintf(buf, len, "PI Squelch Gate    : OFF");
        } else if (vm->radio.pi_squelch_target[0] != '\0') {
            snprintf(buf, len, "PI Squelch Gate    : ON [%s]", vm->radio.pi_squelch_target);
        } else {
            snprintf(buf, len, "PI Squelch Gate    : ON [ANY]");
        }
        break;
    case UI_MENU_POLAR_STEREO:
        snprintf(buf, len, "Polar Stereo (OIRT): %s", ui_polar_mode_name(vm->radio.polar_mode));
        break;
    case UI_MENU_FMSI:
        if (!vm->radio.fmsi_supported) {
            snprintf(buf, len, "FMSI Stereo        : N/A");
        } else {
            snprintf(buf, len, "FMSI Stereo        : %s%s",
                     vm->radio.fmsi_enabled ? "ON" : "OFF",
                     vm->radio.fmsi_unlocked ? " (UNLK)" : "");
        }
        break;
    case UI_MENU_OPEN_ABOUT:
        snprintf(buf, len, "About / Chip Info  : Silicon & FW   >");
        break;
    case UI_MENU_OPEN_NETWORK:
        snprintf(buf, len, "Network & Storage  : IP/mDNS/EiBi   >");
        break;
    case UI_MENU_TIMEZONE: {
        char tz[16];
        ui_format_tz_offset(vm->cfg.tz_offset_min, tz, sizeof(tz));
        snprintf(buf, len, "Local Timezone     : %s", tz);
        break;
    }
    case UI_MENU_OPEN_LOGBOOK:
        snprintf(buf, len, "DX Logbook (CSV)   : %u Records     >",
                 (unsigned)vm->logbook.record_count);
        break;
    case UI_MENU_EIBI_DOWNLOAD:
        if (vm->net.eibi_syncing) {
            snprintf(buf, len, "EiBi Schedule      : Sync %u%%...",
                     (unsigned)vm->net.eibi_sync_pct);
        } else if (vm->net.eibi_available) {
            snprintf(buf, len, "EiBi Schedule      : %s (%u) [Upd]",
                     vm->net.eibi_season[0] ? vm->net.eibi_season : "OK",
                     (unsigned)vm->net.eibi_records);
        } else {
            snprintf(buf, len, "EiBi Schedule      : Download (WiFi)");
        }
        break;
    case UI_MENU_LOGBOOK_UDP:
        snprintf(buf, len, "Logbook UDP :7374  : %s", vm->net.logbook_udp ? "ON" : "OFF");
        break;
    case UI_MENU_FACTORY_RESET:
        snprintf(buf, len, "Factory Reset      : Restore Defaults");
        break;
    case UI_MENU_THEME:
        snprintf(buf, len, "Color Theme        : %s", ui_gfx_theme_name(vm->cfg.theme_idx));
        break;
    case UI_MENU_OPEN_THEME_EDITOR:
        snprintf(buf, len, "Theme Editor       : Custom 1/2/3   >");
        break;
    case UI_MENU_AUDIO_CUES:
        snprintf(buf, len, "Audio Cues         : %s", ui_audiocues_mode_name(vm->cfg.audio_cues_mode));
        break;
    case UI_MENU_OPEN_GAMES:
        snprintf(buf, len, "Games              : 6 Built-in     >");
        break;
    case UI_MENU_BATTERY_DISPLAY:
        snprintf(buf, len, "Battery Readout    : %s", ui_battery_mode_name(vm->cfg.battery_mode));
        break;
    case UI_MENU_AM_NR:
        snprintf(buf, len, "AM Dynamic NR      : %s", vm->radio.am_nr ? "ON" : "OFF");
        break;
    case UI_MENU_AM_NB:
        if (vm->radio.am_nb == 0U) {
            snprintf(buf, len, "AM Noise Blanker   : OFF");
        } else {
            snprintf(buf, len, "AM Noise Blanker   : %u%%", (unsigned)vm->radio.am_nb);
        }
        break;
    case UI_MENU_AM_COCHANNEL:
        if (vm->radio.am_cochannel == 0U) {
            snprintf(buf, len, "AM Co-Channel      : OFF");
        } else {
            snprintf(buf, len, "AM Co-Channel      : %u%%", (unsigned)vm->radio.am_cochannel);
        }
        break;
    case UI_MENU_OPEN_SW_GRID:
        snprintf(buf, len, "SW Meter Bands     : 24-Band Grid   >");
        break;
    case UI_MENU_DEMOD:
        snprintf(buf, len, "Demod Mode         : %s", ui_demod_short_name(vm->radio.demod));
        break;
    case UI_MENU_NO_MUTE_TUNE:
        snprintf(buf, len, "No-Mute Tuning     : %s", vm->radio.no_mute_tuning ? "ON" : "OFF");
        break;
    case UI_MENU_SQUELCH_THRESH:
        if (vm->radio.squelch_db < 0) {
            snprintf(buf, len, "Squelch Threshold  : OFF");
        } else {
            snprintf(buf, len, "Squelch Threshold  : %d dBf", (int)vm->radio.squelch_db);
        }
        break;
    case UI_MENU_AUTO_SQUELCH:
        snprintf(buf, len, "Auto Squelch       : %s", vm->radio.auto_squelch ? "ON" : "OFF");
        break;
    case UI_MENU_FIXED_SQUELCH:
        snprintf(buf, len, "Fixed Squelch      : %s", vm->radio.fixed_squelch ? "ON" : "OFF");
        break;
    case UI_MENU_CW_NARROW:
        snprintf(buf, len, "CW Narrow 200Hz    : %s", vm->radio.cw_narrow ? "ON" : "OFF");
        break;
    case UI_MENU_SAM_SIDE:
        snprintf(buf, len, "SAM Sideband       : %s", ui_sam_side_name(vm->radio.sam_side));
        break;
    case UI_MENU_SSB_AGC:
        snprintf(buf, len, "SSB / CW AGC       : %s", vm->radio.ssb_agc_fast ? "FAST" : "SLOW");
        break;
    case UI_MENU_KEY_LOCK:
        snprintf(buf, len, "Key Lock           : %s", vm->key_locked ? "LOCKED" : "OFF");
        break;
    case UI_MENU_VOLUME:
        snprintf(buf, len, "Volume             : %u%%", (unsigned)vm->radio.volume_pct);
        break;
    case UI_MENU_SEEK_UP:
        snprintf(buf, len, "Auto Seek UP");
        break;
    case UI_MENU_SEEK_DOWN:
        snprintf(buf, len, "Auto Seek DOWN");
        break;
    case UI_MENU_DEEMPHASIS:
        snprintf(buf, len, "De-emphasis        : %u us", (unsigned)vm->radio.deemphasis_us);
        break;
    case UI_MENU_AGC:
        snprintf(buf, len, "RF AGC Level       : %u", (unsigned)vm->radio.agc_index);
        break;
    case UI_MENU_IMS:
        snprintf(buf, len, "iMS Multipath      : %s", vm->radio.ims_enabled ? "ON" : "OFF");
        break;
    case UI_MENU_EQ:
        snprintf(buf, len, "Channel EQ         : %s", vm->radio.eq_enabled ? "ON" : "OFF");
        break;
    case UI_MENU_STEREO_MODE:
        snprintf(buf, len, "Audio Output       : %s", vm->radio.forced_mono ? "MONO" : "STEREO");
        break;
    case UI_MENU_BACKLIGHT:
        snprintf(buf, len, "Backlight          : %u%%", (unsigned)vm->cfg.backlight_pct);
        break;
    case UI_MENU_SLEEP_TIMEOUT:
        snprintf(buf, len, "Screen Sleep       : %s",
                 ui_storage_sleep_timeout_label(vm->cfg.sleep_timeout_idx));
        break;
    case UI_MENU_ROTATION:
        snprintf(buf, len, "Screen Rotation    : %s", k_rot_names[vm->cfg.rotation & 0x03U]);
        break;
    case UI_MENU_WIFI:
        snprintf(buf, len, "Wi-Fi Radio        : %s", vm->radio.wifi_mode == 0U ? "OFF" : "ON");
        break;
    case UI_MENU_XDR_TCP:
        snprintf(buf, len, "XDR TCP Server     : %s", vm->radio.tcp_enabled ? "ON" : "OFF");
        break;
    case UI_MENU_RTC_INFO: {
        const char *chip = (vm->radio.rtc_chip[0] != '\0') ? vm->radio.rtc_chip : "None";
        if (vm->radio.time_valid) {
            snprintf(buf, len, "RTC Clock          : %s (%02u:%02u)",
                     chip, (unsigned)vm->radio.time_hour, (unsigned)vm->radio.time_minute);
        } else {
            snprintf(buf, len, "RTC Clock          : %s (--:--)", chip);
        }
        break;
    }
    case UI_MENU_BACK_ROOT:
        snprintf(buf, len, "< Back to Groups");
        break;
    case UI_MENU_EXIT:
    default:
        snprintf(buf, len, "< Exit Settings >");
        break;
    }
}

static void render_menu_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_draw_text_clipped(g, 8, 8, 212, ui_menu_group_title(vm->menu_group), UI_COL_ACCENT, 1);

    uint8_t total = ui_menu_group_item_count(vm->menu_group);
    uint8_t cur = vm->menu_cursor;
    if (total > 0U && cur >= total) {
        cur = (uint8_t)(total - 1U);
    }

    const uint8_t page_size = (vm->menu_group == UI_MENU_GRP_ROOT) ? 6U : 7U;
    uint8_t page_count = (total > 0U) ? (uint8_t)((total + page_size - 1U) / page_size) : 1U;
    uint8_t page_idx = (page_size > 0U) ? (uint8_t)(cur / page_size) : 0U;
    uint8_t page_start = (uint8_t)(page_idx * page_size);

    char pg_buf[12];
    snprintf(pg_buf, sizeof(pg_buf), "P%u/%u", (unsigned)(page_idx + 1U), (unsigned)page_count);
    ui_gfx_draw_badge(g, 224, 4, 38, 16, pg_buf, UI_COL_CARD_ALT, UI_COL_ACCENT, UI_COL_BORDER);

    char cnt_buf[12];
    snprintf(cnt_buf, sizeof(cnt_buf), "%u/%u", (unsigned)(cur + 1U), (unsigned)total);
    ui_gfx_draw_badge(g, 266, 4, 48, 16, cnt_buf, UI_COL_CARD_ALT, UI_COL_AMBER, UI_COL_BORDER);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    int16_t list_y0 = 29;
    int16_t row_h = 24;
    int16_t row_pitch = 27;
    if (vm->menu_group == UI_MENU_GRP_ROOT) {
        // Compact quick-category strip highlighting Presets / Audio&Filter / Network / System
        static const char *const k_cats[4] = { "Presets", "Audio/Filt", "Network", "System" };
        static const int16_t k_cx[4] = { 6, 84, 162, 240 };
        static const int16_t k_cw[4] = { 74, 74, 74, 74 };
        for (int i = 0; i < 4; i++) {
            ui_gfx_draw_badge(g, k_cx[i], 28, k_cw[i], 15, k_cats[i],
                              UI_COL_CARD_ALT, UI_COL_MUTED, UI_COL_BORDER);
        }
        list_y0 = 47;
        row_h = 25;
        row_pitch = 29;
    }

    for (uint8_t row = 0; row < page_size; row++) {
        uint8_t idx = (uint8_t)(page_start + row);
        if (idx >= total) break;
        int16_t ry = (int16_t)(list_y0 + row * row_pitch);
        bool sel = (idx == cur);
        ui_gfx_fill_rect(g, 6, ry, 302, row_h, sel ? UI_COL_ACCENT : UI_COL_CARD);
        ui_gfx_draw_rect(g, 6, ry, 302, row_h, sel ? UI_COL_TEXT : UI_COL_BORDER);

        char line[56];
        ui_menu_item_t item = ui_menu_group_item_at(vm->menu_group, idx);
        format_menu_item(vm, item, line, sizeof(line));
        ui_gfx_draw_text_clipped(g, 14, (int16_t)(ry + (row_h - 7) / 2), 286, line,
                                 sel ? UI_COL_BG : UI_COL_TEXT, 1);
    }

    // Right-edge compact page scrollbar
    int16_t sb_y0 = list_y0;
    int16_t sb_h = (int16_t)(219 - sb_y0);
    if (sb_h > 12) {
        ui_gfx_fill_rect(g, 312, sb_y0, 4, sb_h, UI_COL_CARD);
        int16_t thumb_h = (int16_t)(sb_h / (int16_t)page_count);
        if (thumb_h < 14) thumb_h = 14;
        int16_t thumb_y = (page_count > 1U)
                          ? (int16_t)(sb_y0 + ((sb_h - thumb_h) * (int16_t)page_idx) / (int16_t)(page_count - 1U))
                          : sb_y0;
        ui_gfx_fill_rect(g, 312, thumb_y, 4, thumb_h, UI_COL_ACCENT);
    }

    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_BG);
        ui_gfx_hline(g, 0, 224, UI_GFX_SCREEN_W, UI_COL_BORDER);
        ui_gfx_draw_badge(g, 4,   225, 76, 14, "ROT:Sel",
                          UI_COL_CARD_ALT, UI_COL_TEXT, UI_COL_BORDER);
        ui_gfx_draw_badge(g, 83,  225, 76, 14, vm->menu_group == UI_MENU_GRP_ROOT ? "ENC:Open" : "ENC:Set",
                          UI_COL_CARD_ALT, UI_COL_ACCENT, UI_COL_BORDER);
        ui_gfx_draw_badge(g, 162, 225, 76, 14, "BND:Up",
                          UI_COL_CARD_ALT, UI_COL_MUTED, UI_COL_BORDER);
        ui_gfx_draw_badge(g, 241, 225, 75, 14, "MOD:Exit",
                          UI_COL_CARD_ALT, UI_COL_MUTED, UI_COL_BORDER);
    }
}

static void render_logbook_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    ui_gfx_draw_text(g, 6, 8, "DX LOGBOOK", UI_COL_ACCENT, 1);

    char qbuf[40];
    uint16_t max_r = vm->logbook.max_records > 0U ? vm->logbook.max_records : 1000U;
    uint32_t max_kb = vm->logbook.max_bytes > 0U ? (vm->logbook.max_bytes / 1024U) : 128U;
    uint32_t used_kb = (vm->logbook.file_bytes + 512U) / 1024U;
    snprintf(qbuf, sizeof(qbuf), "%u/%u %u/%uK",
             (unsigned)vm->logbook.record_count, (unsigned)max_r,
             (unsigned)used_kb, (unsigned)max_kb);
    ui_gfx_draw_badge(g, 194, 4, 120, 16, qbuf,
                      vm->logbook.quota_full ? UI_COL_RED : UI_COL_CARD_ALT,
                      vm->logbook.quota_full ? UI_COL_TEXT : UI_COL_AMBER,
                      vm->logbook.quota_full ? UI_COL_RED : UI_COL_BORDER);

    // Quota bar (y: 28..42)
    ui_gfx_fill_rect(g, 6, 28, 308, 12, UI_COL_CARD);
    ui_gfx_draw_rect(g, 6, 28, 308, 12, UI_COL_BORDER);
    uint32_t pct_rec = (max_r > 0U) ? ((uint32_t)vm->logbook.record_count * 100U) / max_r : 0U;
    uint32_t pct_b = (vm->logbook.max_bytes > 0U)
                         ? ((vm->logbook.file_bytes * 100U) / vm->logbook.max_bytes) : 0U;
    uint32_t pct = pct_rec > pct_b ? pct_rec : pct_b;
    if (pct > 100U) pct = 100U;
    int16_t fill_w = (int16_t)((pct * 304U) / 100U);
    if (fill_w > 0) {
        uint16_t qcol = (pct >= 90U) ? UI_COL_RED : ((pct >= 70U) ? UI_COL_AMBER : UI_COL_GREEN);
        ui_gfx_fill_rect(g, 8, 30, fill_w, 8, qcol);
    }

    if (!vm->logbook.mounted) {
        ui_gfx_fill_rect(g, 16, 86, 288, 66, UI_COL_CARD);
        ui_gfx_draw_rect(g, 16, 86, 288, 66, UI_COL_AMBER);
        ui_gfx_draw_text(g, 52, 106, "LittleFS storage unavailable", UI_COL_AMBER, 1);
        ui_gfx_draw_text(g, 42, 124, "Flash 4MB storage partition first", UI_COL_MUTED, 1);
    } else if (vm->logbook.row_count == 0U) {
        ui_gfx_fill_rect(g, 16, 86, 288, 66, UI_COL_CARD);
        ui_gfx_draw_rect(g, 16, 86, 288, 66, UI_COL_BORDER);
        ui_gfx_draw_text(g, 58, 106, "No DX logbook entries yet", UI_COL_MUTED, 1);
        ui_gfx_draw_text(g, 34, 124, "Press ENC or BND to log current freq", UI_COL_ACCENT, 1);
    } else {
        uint8_t cur = vm->logbook_cursor;
        if (cur >= vm->logbook.row_count) {
            cur = (uint8_t)(vm->logbook.row_count - 1U);
        }
        uint8_t max_rows = vm->logbook.row_count < 7U ? vm->logbook.row_count : 7U;
        uint8_t top = (cur >= max_rows) ? (uint8_t)(cur - max_rows + 1U) : 0U;
        for (uint8_t r = 0U; r < max_rows; r++) {
            uint8_t idx = (uint8_t)(top + r);
            if (idx >= vm->logbook.row_count) break;
            const ui_logbook_row_t *row = &vm->logbook.rows[idx];
            int16_t ry = (int16_t)(46 + r * 25);
            bool sel = (idx == cur);

            ui_gfx_fill_rect(g, 6, ry, 308, 22, sel ? UI_COL_ACCENT : UI_COL_CARD);
            ui_gfx_draw_rect(g, 6, ry, 308, 22, sel ? UI_COL_FREQ : UI_COL_BORDER);

            char fbuf[16];
            uint8_t b_id = UI_BAND_FM;
            if (strcmp(row->band, "LW") == 0) b_id = UI_BAND_LW;
            else if (strcmp(row->band, "MW") == 0) b_id = UI_BAND_MW;
            else if (strcmp(row->band, "SW") == 0) b_id = UI_BAND_SW;
            else if (strcmp(row->band, "OIRT") == 0) b_id = UI_BAND_OIRT;
            else if (strcmp(row->band, "AIR") == 0) b_id = UI_BAND_AIR;
            ui_format_freq_str(b_id, row->freq_khz, fbuf, sizeof(fbuf));

            char l1[96];
            snprintf(l1, sizeof(l1), "%-5s %6s %2ddB %4s %s",
                     row->utc_short[0] ? (row->utc_short + (strlen(row->utc_short) >= 11U ? 6U : 0U)) : "--:--",
                     fbuf,
                     (int)row->level_dbf,
                     row->pi[0] ? row->pi : row->band,
                     row->label[0] ? row->label : "-");
            ui_gfx_draw_text_clipped(g, 10, (int16_t)(ry + 7), 300, l1,
                                     sel ? UI_COL_BG : UI_COL_TEXT, 1);
        }
    }

    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 "ENC:Log  HoldBW:Clear  Web:/logbook  MOD:Back",
                                 UI_COL_MUTED, 1);
    }
}

static void render_network_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    ui_gfx_draw_text(g, 8, 8, "DEVICE > NETWORK & STORAGE", UI_COL_ACCENT, 1);
    ui_gfx_draw_badge(g, 246, 4, 68, 16,
                      vm->net.wifi_connected ? "ONLINE" : (vm->radio.wifi_mode == 1U ? "AP MODE" : "OFFLINE"),
                      vm->net.wifi_connected ? UI_COL_GREEN : UI_COL_CARD_ALT,
                      vm->net.wifi_connected ? UI_COL_BG : UI_COL_AMBER,
                      vm->net.wifi_connected ? UI_COL_GREEN : UI_COL_BORDER);

    // Card 1: Wi-Fi, IPv4, mDNS, IPv6 (y: 28..134, h=106)
    ui_gfx_fill_rect(g, 4, 28, 312, 106, UI_COL_CARD);
    ui_gfx_draw_rect(g, 4, 28, 312, 106, UI_COL_INDIGO);
    ui_gfx_draw_text(g, 12, 34, "WI-FI & NETWORK STACK", UI_COL_ACCENT, 1);
    ui_gfx_draw_badge(g, 246, 31, 64, 15,
                      vm->net.static_ip_enabled ? "STATIC" : "DHCP",
                      UI_COL_CARD_ALT,
                      vm->net.static_ip_enabled ? UI_COL_AMBER : UI_COL_GREEN,
                      UI_COL_BORDER);
    ui_gfx_hline(g, 10, 49, 300, UI_COL_BORDER);

    char val[80];
    ui_gfx_draw_text(g, 12, 56, "SSID  :", UI_COL_MUTED, 1);
    const char *ssid = vm->net.ssid[0] ? vm->net.ssid
                       : (vm->net.ap_ssid[0] ? vm->net.ap_ssid : "<unconfigured>");
    ui_gfx_draw_text_clipped(g, 60, 56, 250, ssid, UI_COL_FREQ, 1);

    ui_gfx_draw_text(g, 12, 74, "IPv4  :", UI_COL_MUTED, 1);
    ui_gfx_draw_text_clipped(g, 60, 74, 250,
                             vm->net.ip[0] ? vm->net.ip : "0.0.0.0 (disconnected)",
                             vm->net.ip[0] ? UI_COL_GREEN : UI_COL_MUTED, 1);

    ui_gfx_draw_text(g, 12, 92, "mDNS  :", UI_COL_MUTED, 1);
    snprintf(val, sizeof(val), "http://%s/  (%s)",
             vm->net.mdns_host[0] ? vm->net.mdns_host : "tef.local",
             vm->net.mdns_active ? "active" : "idle");
    ui_gfx_draw_text_clipped(g, 60, 92, 250, val, UI_COL_ACCENT, 1);

    ui_gfx_draw_text(g, 12, 110, "IPv6  :", UI_COL_MUTED, 1);
    ui_gfx_draw_text_clipped(g, 60, 110, 250,
                             vm->net.ipv6[0] ? vm->net.ipv6 : "<pending SLAAC>",
                             vm->net.ipv6[0] ? UI_COL_TEXT : UI_COL_MUTED, 1);

    // Card 2: LittleFS Storage, EiBi & Timezone (y: 138..220, h=82)
    ui_gfx_fill_rect(g, 4, 138, 312, 82, UI_COL_CARD);
    ui_gfx_draw_rect(g, 4, 138, 312, 82, UI_COL_BORDER);
    ui_gfx_draw_text(g, 12, 144, "STORAGE, EIBI & CLOCK", UI_COL_ACCENT, 1);
    ui_gfx_hline(g, 10, 157, 300, UI_COL_BORDER);

    ui_gfx_draw_text(g, 12, 164, "Flash :", UI_COL_MUTED, 1);
    if (vm->net.storage_mounted) {
        snprintf(val, sizeof(val), "LittleFS %u / %u KB used",
                 (unsigned)vm->net.storage_used_kb, (unsigned)vm->net.storage_total_kb);
        ui_gfx_draw_text_clipped(g, 60, 164, 250, val, UI_COL_TEXT, 1);
    } else {
        ui_gfx_draw_text_clipped(g, 60, 164, 250, "Not mounted (no storage part)", UI_COL_AMBER, 1);
    }

    ui_gfx_draw_text(g, 12, 182, "EiBi  :", UI_COL_MUTED, 1);
    if (vm->net.eibi_syncing) {
        snprintf(val, sizeof(val), "Downloading %u%%...", (unsigned)vm->net.eibi_sync_pct);
        ui_gfx_draw_text_clipped(g, 60, 182, 250, val, UI_COL_AMBER, 1);
    } else if (vm->net.eibi_available) {
        snprintf(val, sizeof(val), "%s (%u stns)  ENC:Update",
                 vm->net.eibi_season[0] ? vm->net.eibi_season : "Loaded",
                 (unsigned)vm->net.eibi_records);
        ui_gfx_draw_text_clipped(g, 60, 182, 250, val, UI_COL_GREEN, 1);
    } else {
        snprintf(val, sizeof(val), "Empty%s%s  ENC:Download",
                 vm->net.eibi_error[0] ? " (" : "",
                 vm->net.eibi_error[0] ? vm->net.eibi_error : "");
        ui_gfx_draw_text_clipped(g, 60, 182, 250, val, UI_COL_MUTED, 1);
    }

    char tz[16];
    ui_format_tz_offset(vm->cfg.tz_offset_min, tz, sizeof(tz));
    ui_gfx_draw_text(g, 12, 200, "Clock :", UI_COL_MUTED, 1);
    if (vm->radio.time_valid) {
        uint8_t lh = 0U, lm = 0U;
        ui_apply_tz_offset(vm->radio.time_hour, vm->radio.time_minute,
                           vm->cfg.tz_offset_min, &lh, &lm);
        snprintf(val, sizeof(val), "%02u:%02u %s  UDP:%s",
                 (unsigned)lh, (unsigned)lm, tz,
                 vm->net.logbook_udp ? "ON" : "OFF");
    } else {
        snprintf(val, sizeof(val), "--:-- %s  UDP:%s",
                 tz, vm->net.logbook_udp ? "ON" : "OFF");
    }
    ui_gfx_draw_text_clipped(g, 60, 200, 250, val, UI_COL_AMBER, 1);

    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 "ENC:Sync EiBi  BND/MOD:Back to Device Menu",
                                 UI_COL_MUTED, 1);
    }
}

static void render_confirm_modal(ui_gfx_t *g, const ui_vm_t *vm)
{
    if (!vm->confirm.active) {
        return;
    }
    // Centered high-contrast confirmation dialog (x: 22..298, y: 62..178)
    ui_gfx_fill_rect(g, 20, 60, 280, 120, UI_COL_BG);
    ui_gfx_fill_rect(g, 22, 62, 276, 116, UI_COL_CARD_ALT);
    ui_gfx_draw_rect(g, 22, 62, 276, 116, UI_COL_RED);
    ui_gfx_draw_rect(g, 23, 63, 274, 114, UI_COL_AMBER);

    // Warning header strip
    ui_gfx_fill_rect(g, 24, 64, 272, 22, UI_COL_RED);
    ui_gfx_draw_text_clipped(g, 32, 71, 256,
                             vm->confirm.title[0] ? vm->confirm.title : "CONFIRM ACTION?",
                             UI_COL_TEXT, 1);

    // Detail text
    ui_gfx_draw_text_clipped(g, 32, 98, 256,
                             vm->confirm.detail[0] ? vm->confirm.detail : "Proceed with operation?",
                             UI_COL_FREQ, 1);
    ui_gfx_draw_text_clipped(g, 32, 114, 256,
                             "ROT:Switch NO/YES   ENC:Select   MOD:Cancel",
                             UI_COL_MUTED, 1);

    // Two clear action buttons: NO (safe default) on left, YES (destructive) on right
    bool yes_sel = vm->confirm.confirm_yes;
    ui_gfx_draw_badge(g, 36, 138, 112, 28, "NO (Cancel)",
                      !yes_sel ? UI_COL_ACCENT : UI_COL_CARD,
                      !yes_sel ? UI_COL_BG : UI_COL_TEXT,
                      !yes_sel ? UI_COL_FREQ : UI_COL_BORDER);
    ui_gfx_draw_badge(g, 172, 138, 112, 28, "YES (Confirm)",
                      yes_sel ? UI_COL_RED : UI_COL_CARD,
                      yes_sel ? UI_COL_TEXT : UI_COL_AMBER,
                      yes_sel ? UI_COL_FREQ : UI_COL_RED);
}

static void render_theme_editor_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);
    ui_gfx_draw_text(g, 8, 8, "DISPLAY > THEME EDITOR", UI_COL_ACCENT, 1);

    uint8_t slot = (vm->theme_ed.slot < UI_THEME_CUSTOM_SLOTS) ? vm->theme_ed.slot : 0U;
    char slot_badge[20];
    snprintf(slot_badge, sizeof(slot_badge), "CUSTOM %u", (unsigned)(slot + 1U));
    ui_gfx_draw_badge(g, 244, 4, 68, 16, slot_badge, UI_COL_CARD_ALT, UI_COL_FREQ, UI_COL_ACCENT);

    const ui_custom_theme_t *ct = &vm->theme_ed.bank.slots[slot];
    const uint16_t raw_cols[5] = { ct->bg, ct->card, ct->accent, ct->text, ct->border };
    static const char *const s_labels[5] = { "Background", "Card Panel", "Accent", "Main Text", "Border" };
    static const char *const s_ch_names[3] = { "R", "G", "B" };

    // Row 0: Slot switcher
    bool sel0 = (vm->theme_ed.field == 0U);
    ui_gfx_fill_rect(g, 6, 29, 308, 20, sel0 ? UI_COL_CARD_ALT : UI_COL_CARD);
    ui_gfx_draw_rect(g, 6, 29, 308, 20, sel0 ? UI_COL_ACCENT : UI_COL_BORDER);
    ui_gfx_draw_text(g, 14, 35, "Slot:", sel0 ? UI_COL_FREQ : UI_COL_MUTED, 1);
    for (uint8_t s = 0U; s < UI_THEME_CUSTOM_SLOTS; s++) {
        bool act = (s == slot);
        char lbl[16];
        snprintf(lbl, sizeof(lbl), "C%u", (unsigned)(s + 1U));
        ui_gfx_draw_badge(g, (int16_t)(60 + s * 46), 31, 40, 16, lbl,
                          act ? UI_COL_ACCENT : UI_COL_BG,
                          act ? UI_COL_BG : UI_COL_TEXT,
                          act ? UI_COL_FREQ : UI_COL_BORDER);
    }

    // Rows 1..5: 5 editable RGB565 colors with live swatches & R/G/B values
    for (uint8_t i = 0U; i < 5U; i++) {
        int16_t ry = (int16_t)(52 + i * 23);
        bool sel = (vm->theme_ed.field == (uint8_t)(i + 1U));
        ui_gfx_fill_rect(g, 6, ry, 308, 20, sel ? UI_COL_CARD_ALT : UI_COL_CARD);
        ui_gfx_draw_rect(g, 6, ry, 308, 20, sel ? UI_COL_ACCENT : UI_COL_BORDER);
        ui_gfx_fill_rect(g, 10, ry + 3, 18, 14, ui_gfx_swap565(raw_cols[i]));
        ui_gfx_draw_rect(g, 10, ry + 3, 18, 14, UI_COL_BORDER);
        ui_gfx_draw_text(g, 34, ry + 6, s_labels[i], sel ? UI_COL_FREQ : UI_COL_TEXT, 1);

        uint8_t r = 0, gr = 0, b = 0;
        ui_gfx_rgb565_to_rgb8(raw_cols[i], &r, &gr, &b);
        const uint8_t vals[3] = { r, gr, b };
        for (uint8_t ch = 0U; ch < 3U; ch++) {
            bool ch_active = (sel && vm->theme_ed.editing_channel && vm->theme_ed.channel == ch);
            char cbuf[16];
            snprintf(cbuf, sizeof(cbuf), "%s:%3u", s_ch_names[ch], (unsigned)vals[ch]);
            int16_t cx = (int16_t)(124 + ch * 60);
            if (ch_active) {
                ui_gfx_fill_rect(g, cx - 2, ry + 3, 52, 14, UI_COL_ACCENT);
                ui_gfx_draw_text(g, cx + 2, ry + 6, cbuf, UI_COL_BG, 1);
            } else {
                ui_gfx_draw_text(g, cx + 2, ry + 6, cbuf, sel ? UI_COL_AMBER : UI_COL_MUTED, 1);
            }
        }
    }

    // Live mini preview bar (y: 170..192)
    ui_gfx_fill_rect(g, 6, 170, 308, 20, UI_COL_CARD);
    ui_gfx_draw_rect(g, 6, 170, 308, 20, UI_COL_BORDER);
    ui_gfx_draw_text(g, 14, 176, "PREVIEW: 98.5 MHz", UI_COL_FREQ, 1);
    ui_gfx_draw_badge(g, 134, 173, 54, 14, "STEREO", UI_COL_ACCENT, UI_COL_BG, UI_COL_ACCENT);
    ui_gfx_draw_segmented_bar(g, 198, 176, 106, 8, 12, 9, UI_COL_GREEN, UI_COL_AMBER, UI_COL_RED);

    // Rows 6 & 7: Save & Reset action buttons (y: 194..218)
    bool sel_save = (vm->theme_ed.field == 6U);
    bool sel_reset = (vm->theme_ed.field == 7U);
    ui_gfx_draw_badge(g, 16, 195, 136, 22, "SAVE TO NVS",
                      sel_save ? UI_COL_GREEN : UI_COL_CARD,
                      sel_save ? UI_COL_BG : UI_COL_GREEN,
                      sel_save ? UI_COL_FREQ : UI_COL_BORDER);
    ui_gfx_draw_badge(g, 168, 195, 136, 22, "RESET DEFAULT",
                      sel_reset ? UI_COL_RED : UI_COL_CARD,
                      sel_reset ? UI_COL_TEXT : UI_COL_AMBER,
                      sel_reset ? UI_COL_FREQ : UI_COL_BORDER);

    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 vm->theme_ed.editing_channel
                                 ? "ROT:Adjust R/G/B  ENC:Next Ch  MOD:Done"
                                 : "ROT:Select  ENC:Edit/Act  MOD:Back",
                                 UI_COL_MUTED, 1);
    }
}

void ui_layout_render_band(const ui_vm_t *vm, ui_gfx_t *g, uint32_t now_ms)
{
    if (vm == NULL || g == NULL) {
        return;
    }
    ui_gfx_set_theme(vm->cfg.theme_idx);
    switch (vm->view) {
    case UI_VIEW_PRESETS:
        render_presets_view(g, vm, now_ms);
        break;
    case UI_VIEW_SPECTRUM:
        render_spectrum_view(g, vm, now_ms);
        break;
    case UI_VIEW_SW_GRID:
        render_sw_grid_view(g, vm, now_ms);
        break;
    case UI_VIEW_MPX:
        render_mpx_view(g, vm, now_ms);
        break;
    case UI_VIEW_DSP_RING_IQ:
        render_dsp_ring_iq_view(g, vm, now_ms);
        break;
    case UI_VIEW_INFO_DETAIL:
        render_info_detail_view(g, vm, now_ms);
        break;
    case UI_VIEW_RDS_STATS:
        render_rds_stats_view(g, vm, now_ms);
        break;
    case UI_VIEW_AF_LIST:
        render_af_list_view(g, vm, now_ms);
        break;
    case UI_VIEW_EON_LIST:
        render_eon_list_view(g, vm, now_ms);
        break;
    case UI_VIEW_ABOUT:
        render_about_view(g, vm, now_ms);
        break;
    case UI_VIEW_LOGBOOK:
        render_logbook_view(g, vm, now_ms);
        break;
    case UI_VIEW_NETWORK:
        render_network_view(g, vm, now_ms);
        break;
    case UI_VIEW_THEME_EDITOR:
        render_theme_editor_view(g, vm, now_ms);
        break;
    case UI_VIEW_GAMES_MENU:
        ui_games_render_menu_band(&vm->games, vm->games_cursor, g);
        break;
    case UI_VIEW_GAME_PLAY:
        ui_games_render_band(&vm->games, g);
        break;
    case UI_VIEW_MENU:
        render_menu_view(g, vm, now_ms);
        break;
    case UI_VIEW_MAIN:
    default:
        render_main_view(g, vm, now_ms);
        break;
    }
    if (vm->confirm.active) {
        render_confirm_modal(g, vm);
    }
}
