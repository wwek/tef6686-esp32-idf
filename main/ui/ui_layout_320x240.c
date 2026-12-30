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

    // Demod mode pill (x: 32..64, w=32)
    uint16_t mode_bg = UI_COL_CARD_ALT;
    uint16_t mode_fg = UI_COL_ACCENT;
    uint16_t mode_bd = UI_COL_BORDER;
    demod_badge_colors(vm->radio.demod, &mode_bg, &mode_fg, &mode_bd);
    ui_gfx_draw_badge(g, 32, 4, 32, 16, ui_demod_short_name(vm->radio.demod),
                      mode_bg, mode_fg, mode_bd);

    // Step indicator (x: 66..100, w=34)
    char step_buf[12];
    ui_format_step_short(ui_presenter_active_step_hz(vm), step_buf, sizeof(step_buf));
    ui_gfx_draw_badge(g, 66, 4, 34, 16, step_buf, UI_COL_CARD_ALT, UI_COL_TEXT, UI_COL_BORDER);

    // Bandwidth indicator (x: 102..136, w=34)
    char bw_buf[12];
    ui_format_bw_short(&vm->radio, bw_buf, sizeof(bw_buf));
    uint16_t bw_fg = (vm->radio.demod == UI_DEMOD_CW && vm->radio.cw_narrow)
                     ? UI_COL_GREEN : UI_COL_AMBER;
    uint16_t bw_bd = vm->bw_preview.active ? UI_COL_ACCENT : UI_COL_BORDER;
    ui_gfx_draw_badge(g, 102, 4, 34, 16, bw_buf, UI_COL_CARD_ALT, bw_fg, bw_bd);

    // Key-lock / Mute / Stereo / SAM-side / SSB-AGC status pill (x: 138..168, w=30)
    if (vm->key_locked) {
        bool flash = ui_time_before(now_ms, vm->lock_flash_until_ms);
        ui_gfx_draw_badge(g, 138, 4, 30, 16, "LOCK",
                          flash ? UI_COL_RED : UI_COL_AMBER,
                          flash ? UI_COL_TEXT : UI_COL_BG,
                          flash ? UI_COL_TEXT : UI_COL_AMBER);
    } else if (vm->radio.muted) {
        ui_gfx_draw_badge(g, 138, 4, 30, 16, "MUTE", UI_COL_RED, UI_COL_TEXT, UI_COL_RED);
    } else if (vm->radio.demod == UI_DEMOD_CW && vm->radio.cw_narrow) {
        ui_gfx_draw_badge(g, 138, 4, 30, 16, "NAR", UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
    } else if (!ui_band_is_fm_like(vm->radio.band) && vm->radio.am_nr) {
        ui_gfx_draw_badge(g, 138, 4, 30, 16, "NR", UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
    } else if (vm->radio.demod == UI_DEMOD_SAM) {
        ui_gfx_draw_badge(g, 138, 4, 30, 16, ui_sam_side_name(vm->radio.sam_side),
                          UI_COL_CARD_ALT, UI_COL_ORANGE, UI_COL_ORANGE);
    } else if (ui_demod_is_ssb_family(vm->radio.demod)) {
        ui_gfx_draw_badge(g, 138, 4, 30, 16, vm->radio.ssb_agc_fast ? "FAST" : "SLOW",
                          UI_COL_CARD_ALT,
                          vm->radio.ssb_agc_fast ? UI_COL_ACCENT : UI_COL_MUTED,
                          UI_COL_BORDER);
    } else if (vm->radio.demod == UI_DEMOD_WFM && vm->radio.stereo && !vm->radio.forced_mono) {
        ui_gfx_draw_badge(g, 138, 4, 30, 16, "ST", UI_COL_GREEN, UI_COL_BG, UI_COL_GREEN);
    } else {
        ui_gfx_draw_badge(g, 138, 4, 30, 16, "MONO", UI_COL_CARD_ALT, UI_COL_MUTED, UI_COL_BORDER);
    }

    // Wi-Fi status (x: 170..194, w=24)
    const char *wf_lbl = "OFF";
    uint16_t wf_col = UI_COL_MUTED;
    if (vm->radio.wifi_mode == 2U || vm->radio.wifi_mode == 3U) {
        wf_lbl = "STA";
        wf_col = UI_COL_ACCENT;
    } else if (vm->radio.wifi_mode == 1U) {
        wf_lbl = "AP";
        wf_col = UI_COL_AMBER;
    }
    ui_gfx_draw_badge(g, 170, 4, 24, 16, wf_lbl, UI_COL_CARD_ALT, wf_col, UI_COL_BORDER);

    // XDR-TCP status (x: 196..220, w=24)
    uint16_t tcp_bg = vm->radio.tcp_connected ? UI_COL_GREEN : UI_COL_CARD_ALT;
    uint16_t tcp_fg = vm->radio.tcp_connected ? UI_COL_BG : (vm->radio.tcp_running ? UI_COL_ACCENT : UI_COL_MUTED);
    ui_gfx_draw_badge(g, 196, 4, 24, 16, "TCP", tcp_bg, tcp_fg,
                      vm->radio.tcp_running ? UI_COL_ACCENT : UI_COL_BORDER);

    // Clock badge (x: 222..258, w=36)
    char clk_buf[8];
    if (vm->radio.time_valid) {
        snprintf(clk_buf, sizeof(clk_buf), "%02u:%02u",
                 (unsigned)vm->radio.time_hour, (unsigned)vm->radio.time_minute);
    } else {
        snprintf(clk_buf, sizeof(clk_buf), "--:--");
    }
    ui_gfx_draw_badge(g, 222, 4, 36, 16, clk_buf, UI_COL_CARD_ALT,
                      vm->radio.time_valid ? UI_COL_TEXT : UI_COL_MUTED, UI_COL_BORDER);

    // Battery icon & percent (x: 261..318)
    ui_gfx_draw_battery(g, 261, 6, vm->battery.percent, vm->battery.valid);
    if (vm->battery.valid) {
        char bat_buf[8];
        snprintf(bat_buf, sizeof(bat_buf), "%u%%", (unsigned)vm->battery.percent);
        ui_gfx_draw_text(g, 288, 8, bat_buf, UI_COL_TEXT, 1);
    } else {
        ui_gfx_draw_text(g, 288, 8, "USB", UI_COL_MUTED, 1);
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
    ui_gfx_draw_rect(g, 4, 166, 312, 56, vm->radio.rds_synced ? UI_COL_INDIGO : UI_COL_BORDER);

    char pi_buf[16];
    snprintf(pi_buf, sizeof(pi_buf), "PI:%s", vm->radio.rds_has_pi ? vm->radio.rds_pi : "----");
    ui_gfx_draw_text(g, 10, 172, pi_buf, vm->radio.rds_has_pi ? UI_COL_ACCENT : UI_COL_MUTED, 1);

    const char *cc = ui_rds_ecc_country_code(vm->radio.rds_has_pi ? vm->radio.rds_pi : NULL,
                                             vm->radio.rds_has_ecc,
                                             vm->radio.rds_ecc);
    int16_t ps_x = 64;
    int16_t ps_w = 122;
    if (cc != NULL) {
        char cc_buf[8];
        snprintf(cc_buf, sizeof(cc_buf), "[%s]", cc);
        ui_gfx_draw_text(g, 54, 172, cc_buf, UI_COL_GREEN, 1);
        ps_x = 84;
        ps_w = 102;
    }

    const char *ps_str = vm->radio.rds_has_ps ? vm->radio.rds_ps : "--------";
    ui_gfx_draw_text_clipped(g, ps_x, 170, ps_w, ps_str, UI_COL_TEXT, 2);

    const char *pty_str = (vm->radio.rds_has_pty && vm->radio.rds_pty < 32U)
                          ? s_pty_names[vm->radio.rds_pty] : "--";
    ui_gfx_draw_text_clipped(g, 192, 172, 118, pty_str, UI_COL_AMBER, 1);

    ui_gfx_draw_badge(g, 10, 190, 26, 13, "TP",
                      vm->radio.rds_tp ? UI_COL_ACCENT : UI_COL_CARD_ALT,
                      vm->radio.rds_tp ? UI_COL_BG : UI_COL_MUTED, UI_COL_BORDER);
    ui_gfx_draw_badge(g, 40, 190, 26, 13, "TA",
                      vm->radio.rds_ta ? UI_COL_RED : UI_COL_CARD_ALT,
                      vm->radio.rds_ta ? UI_COL_TEXT : UI_COL_MUTED, UI_COL_BORDER);
    const char *ms_lbl = vm->radio.rds_has_ms ? (vm->radio.rds_ms ? "MUS" : "SPC") : "M/S";
    ui_gfx_draw_badge(g, 70, 190, 32, 13, ms_lbl,
                      vm->radio.rds_has_ms ? UI_COL_INDIGO : UI_COL_CARD_ALT,
                      vm->radio.rds_has_ms ? UI_COL_BG : UI_COL_MUTED, UI_COL_BORDER);
    char af_buf[12];
    snprintf(af_buf, sizeof(af_buf), "AF:%u", (unsigned)vm->radio.rds_af_count);
    ui_gfx_draw_badge(g, 106, 190, 42, 13, af_buf,
                      vm->radio.rds_af_count > 0 ? UI_COL_CARD_ALT : UI_COL_BG,
                      vm->radio.rds_af_count > 0 ? UI_COL_GREEN : UI_COL_MUTED, UI_COL_BORDER);

    // RDS decode mode indicator (STD / FAST / RAW DX, green highlight on coherent RdsRaw PI lock)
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
    ui_gfx_draw_badge(g, 152, 190, 50, 13, rds_lbl, rds_bg, rds_fg, rds_bd);
    if (vm->radio.rds_mode == UI_RDS_MODE_RAW_DX && vm->radio.rds_pi_sure) {
        ui_gfx_draw_badge(g, 206, 190, 48, 13, "COH-PI", UI_COL_CARD_ALT, UI_COL_GREEN, UI_COL_GREEN);
    }

    if (vm->radio.rds_has_rt && vm->radio.rds_rt[0] != '\0') {
        size_t rt_len = strlen(vm->radio.rds_rt);
        const char *rt_ptr = vm->radio.rds_rt;
        if (rt_len > 48U) {
            size_t off = vm->rt_scroll_offset % rt_len;
            rt_ptr = vm->radio.rds_rt + off;
        }
        ui_gfx_draw_text_clipped(g, 10, 208, 300, rt_ptr, UI_COL_TEXT, 1);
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

    // ---- Footer hint or toast (y: 224..239) ----
    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        uint16_t tbg = vm->key_locked ? UI_COL_AMBER : UI_COL_ACCENT;
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, tbg);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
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
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 "BND:Band BW:Filt MOD:Menu BW+BND:MPX BND+MOD:Lock",
                                 UI_COL_MUTED, 1);
    }
}

static void render_presets_view(ui_gfx_t *g, const ui_vm_t *vm, uint32_t now_ms)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_draw_text(g, 8, 8, "MEMORY PRESETS (16 SLOTS)", UI_COL_ACCENT, 1);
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
        char line[48];
        if (ui_storage_preset_is_valid(slot)) {
            char fbuf[16];
            ui_format_freq_str(slot->band, slot->freq_khz, fbuf, sizeof(fbuf));
            snprintf(line, sizeof(line), "#%02u %-4s %8s  %s",
                     (unsigned)(idx + 1U),
                     ui_band_short_name(slot->band),
                     fbuf,
                     slot->label);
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
                                 "ENC:Recall  HoldENC:Save  HoldBW:Clear  MOD:Spec",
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

static void format_menu_item(const ui_vm_t *vm, ui_menu_item_t item, char *buf, size_t len)
{
    static const char *const k_rot_names[4] = { "0 deg", "180 deg", "Flip-X", "Flip-Y" };
    switch (item) {
    case UI_MENU_OPEN_TUNER:
        snprintf(buf, len, "1. Tuner / Mode    (Demod/SQL/NMT)  >");
        break;
    case UI_MENU_OPEN_FM_RDS:
        snprintf(buf, len, "2. FM / RDS        (RDS Mode/MPX/DE)>");
        break;
    case UI_MENU_OPEN_AM_SW:
        snprintf(buf, len, "3. AM / SW         (NR/NB/CC/SWGrid)>");
        break;
    case UI_MENU_OPEN_DISPLAY:
        snprintf(buf, len, "4. Display         (BL/Sleep/Rot)   >");
        break;
    case UI_MENU_OPEN_DEVICE:
        snprintf(buf, len, "5. Device          (WiFi/TCP/RTC)   >");
        break;
    case UI_MENU_OPEN_SPECTRUM:
        snprintf(buf, len, "Band Spectrum      : Open / DX Scan >");
        break;
    case UI_MENU_OPEN_MPX:
        snprintf(buf, len, "FM MPX Spectrum    : Open 0-73kHz   >");
        break;
    case UI_MENU_RDS_MODE:
        snprintf(buf, len, "RDS Mode           : %s", ui_rds_mode_short_name(vm->radio.rds_mode));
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
    ui_gfx_draw_text_clipped(g, 8, 8, 250, ui_menu_group_title(vm->menu_group), UI_COL_ACCENT, 1);

    uint8_t total = ui_menu_group_item_count(vm->menu_group);
    uint8_t cur = vm->menu_cursor;
    if (total > 0U && cur >= total) {
        cur = (uint8_t)(total - 1U);
    }
    char cnt_buf[12];
    snprintf(cnt_buf, sizeof(cnt_buf), "%u/%u", (unsigned)(cur + 1U), (unsigned)total);
    ui_gfx_draw_badge(g, 266, 4, 46, 16, cnt_buf, UI_COL_CARD_ALT, UI_COL_AMBER, UI_COL_BORDER);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    const uint8_t visible = 8U;
    uint8_t top = 0U;
    if (cur >= visible) {
        top = (uint8_t)(cur - visible + 1U);
    }

    for (uint8_t row = 0; row < visible; row++) {
        uint8_t idx = (uint8_t)(top + row);
        if (idx >= total) break;
        int16_t ry = (int16_t)(30 + row * 23);
        bool sel = (idx == cur);
        ui_gfx_fill_rect(g, 6, ry, 308, 20, sel ? UI_COL_ACCENT : UI_COL_CARD);
        ui_gfx_draw_rect(g, 6, ry, 308, 20, sel ? UI_COL_TEXT : UI_COL_BORDER);

        char line[56];
        ui_menu_item_t item = ui_menu_group_item_at(vm->menu_group, idx);
        format_menu_item(vm, item, line, sizeof(line));
        ui_gfx_draw_text_clipped(g, 14, (int16_t)(ry + 6), 292, line,
                                 sel ? UI_COL_BG : UI_COL_TEXT, 1);
    }

    if (vm->toast[0] != '\0' && ui_time_before(now_ms, vm->toast_until_ms)) {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_ACCENT);
        ui_gfx_draw_text_clipped(g, 8, 228, 304, vm->toast, UI_COL_BG, 1);
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 vm->menu_group == UI_MENU_GRP_ROOT
                                     ? "ROT:Select  ENC:Open Group  MOD:Exit"
                                     : "ROT:Select  ENC:Toggle/Apply  BND:Up  MOD:Exit",
                                 UI_COL_MUTED, 1);
    }
}

void ui_layout_render_band(const ui_vm_t *vm, ui_gfx_t *g, uint32_t now_ms)
{
    if (vm == NULL || g == NULL) {
        return;
    }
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
    case UI_VIEW_MENU:
        render_menu_view(g, vm, now_ms);
        break;
    case UI_VIEW_MAIN:
    default:
        render_main_view(g, vm, now_ms);
        break;
    }
}
