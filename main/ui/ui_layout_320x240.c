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

    // Demod mode pill (x: 32..64, w=32): WFM / NFM / AM / SAM / USB / LSB / CW / RTTY / PSK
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
    ui_gfx_draw_badge(g, 102, 4, 34, 16, bw_buf, UI_COL_CARD_ALT, UI_COL_AMBER, UI_COL_BORDER);

    // Key-lock / Mute / Stereo / SAM-side / SSB-AGC status pill (x: 138..168, w=30)
    if (vm->key_locked) {
        bool flash = ui_time_before(now_ms, vm->lock_flash_until_ms);
        ui_gfx_draw_badge(g, 138, 4, 30, 16, "LOCK",
                          flash ? UI_COL_RED : UI_COL_AMBER,
                          flash ? UI_COL_TEXT : UI_COL_BG,
                          flash ? UI_COL_TEXT : UI_COL_AMBER);
    } else if (vm->radio.muted) {
        ui_gfx_draw_badge(g, 138, 4, 30, 16, "MUTE", UI_COL_RED, UI_COL_TEXT, UI_COL_RED);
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

    // Clock badge (x: 222..258, w=36): HH:MM when valid, "--:--" when unset (never 1970)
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
            snprintf(param_buf, sizeof(param_buf), "%u WPM  %uHz  BW:%s",
                     (unsigned)vm->radio.decoder_wpm, (unsigned)pitch, bw_buf);
        } else {
            snprintf(param_buf, sizeof(param_buf), "-- WPM  %uHz  BW:%s",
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
    ui_gfx_draw_text_clipped(g, 60, 172, 204, param_buf, UI_COL_AMBER, 1);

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
                                 "VHF/AIR 108-327MHz  ENC:8.33k/12.5k  BW:Filter",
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
    ui_gfx_draw_text_clipped(g, 10, 172, 236, band_label, UI_COL_AMBER, 1);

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
                                 "SSB FINE TUNE  ENC:100Hz/1kHz  BW:14-Step Filter",
                                 UI_COL_MUTED, 1);
    } else if (vm->radio.demod == UI_DEMOD_SAM) {
        ui_gfx_draw_text_clipped(g, 10, 208, 300,
                                 "SYNC AM (SAM)  Menu:Sideband BOTH/USB/LSB",
                                 UI_COL_MUTED, 1);
    } else {
        ui_gfx_draw_text_clipped(g, 10, 208, 300,
                                 "DX VFO  BW:14-Step  ENC:Step  MOD:Menu/Mode",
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
        ui_gfx_draw_text(g, 252, 56, vm->radio.ssb_agc_fast ? "AGC:FST" : "AGC:SLW",
                         vm->radio.ssb_agc_fast ? UI_COL_ACCENT : UI_COL_MUTED, 1);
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
        char bw[10];
        ui_format_bw_short(&vm->radio, bw, sizeof(bw));
        snprintf(meta, sizeof(meta), "BW:%s", bw);
        ui_gfx_draw_text(g, 252, 45, meta, UI_COL_ACCENT, 1);
        snprintf(meta, sizeof(meta), "AGC:%u", (unsigned)vm->radio.agc_index);
        ui_gfx_draw_text(g, 252, 56, meta, UI_COL_MUTED, 1);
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
    uint16_t card_border = vm->key_locked ? UI_COL_AMBER : (vm->vol_adjust_mode ? UI_COL_AMBER : UI_COL_BORDER);
    ui_gfx_draw_rect(g, 4, 28, 312, 66, card_border);

    if (vm->direct.active) {
        render_direct_entry_overlay(g, vm);
    } else {
        uint32_t freq_hz = ui_radio_effective_freq_hz(&vm->radio);
        char freq_str[16];
        ui_format_freq_hz_str(vm->radio.band, vm->radio.demod, freq_hz, freq_str, sizeof(freq_str));
        size_t flen = strlen(freq_str);
        const int16_t start_x = (flen >= 7U) ? 12 : 14;
        const int16_t digit_w = (flen >= 7U) ? 21 : 24;
        const int16_t digit_h = 44;
        const int16_t thick = (flen >= 7U) ? 4 : 5;
        int16_t fw = ui_gfx_draw_big_freq(g, start_x, 33, freq_str, digit_w, digit_h, thick, UI_COL_FREQ);

        // Cyan underline beneath the digit(s) matching the active tuning step
        uint32_t step_hz = ui_presenter_active_step_hz(vm);
        int8_t hl_idx = ui_freq_step_digit_index_hz(vm->radio.band, vm->radio.demod, freq_str, step_hz);
        if (vm->radio.band == UI_BAND_AIR && (step_hz == 8333U || step_hz == 8330U) &&
            flen >= 7U && hl_idx >= 1 && freq_str[hl_idx - 1] != '.') {
            // 8.33 kHz aviation channel steps vary the final two kHz digits (e.g. .4[00] -> .4[08])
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
        } else if (vm->key_locked) {
            char lbuf[36];
            snprintf(lbuf, sizeof(lbuf), "KEYS LOCKED   VOL:%u%%", (unsigned)vm->radio.volume_pct);
            ui_gfx_draw_text(g, 14, 84, lbuf, UI_COL_AMBER, 1);
        } else {
            char agc_buf[36];
            snprintf(agc_buf, sizeof(agc_buf), "AGC:%u  VOL:%u%%%s",
                     (unsigned)vm->radio.agc_index,
                     (unsigned)vm->radio.volume_pct,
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

    // ---- Bottom context card (y: 166..222) ----
    if (ui_demod_is_text_decoder(vm->radio.demod)) {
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
    } else {
        ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
        ui_gfx_draw_text_clipped(g, 6, 228, 308,
                                 "BND:Band BW:Filter MOD:Menu ENC:Step BND+MOD:Lock",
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

static void render_spectrum_view(ui_gfx_t *g, const ui_vm_t *vm)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    char hdr[48];
    snprintf(hdr, sizeof(hdr), "SPECTRUM %s (%u/%u)%s",
             ui_band_short_name(vm->sweep.band),
             (unsigned)vm->sweep.scanned_points,
             (unsigned)vm->sweep.total_points,
             vm->sweep.running ? " SCAN" : " DONE");
    ui_gfx_draw_text_clipped(g, 8, 8, 304, hdr, UI_COL_ACCENT, 1);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    const int16_t px = 10;
    const int16_t py = 30;
    const int16_t pw = 300;
    const int16_t ph = 148;
    ui_gfx_fill_rect(g, px, py, pw, ph, UI_COL_CARD);
    ui_gfx_draw_rect(g, px, py, pw, ph, UI_COL_BORDER);

    // Subtle dashed horizontal reference lines at 20 dBf and 50 dBf
    int16_t y20 = (int16_t)(py + ph - 2 - (200 * (ph - 4)) / 800);
    int16_t y50 = (int16_t)(py + ph - 2 - (500 * (ph - 4)) / 800);
    ui_gfx_hline_dashed(g, (int16_t)(px + 1), y20, (int16_t)(pw - 2), 3, 3, UI_COL_BORDER);
    ui_gfx_hline_dashed(g, (int16_t)(px + 1), y50, (int16_t)(pw - 2), 3, 3, UI_COL_BORDER);

    uint16_t total = vm->sweep.total_points;
    if (total > 0U) {
        for (int16_t x = 0; x < pw - 2; x++) {
            uint16_t idx = (uint16_t)(((uint32_t)x * total) / (uint32_t)(pw - 2));
            if (idx >= UI_SWEEP_MAX_POINTS) idx = UI_SWEEP_MAX_POINTS - 1U;
            int16_t lv = vm->sweep.levels_db10[idx];
            if (lv == UI_SWEEP_LEVEL_NONE) continue;
            int clamped = lv;
            if (clamped < 0) clamped = 0;
            if (clamped > 800) clamped = 800;
            int16_t bar_h = (int16_t)((clamped * (ph - 4)) / 800);
            if (bar_h > 0) {
                uint16_t col = (clamped > 500) ? UI_COL_GREEN : ((clamped > 250) ? UI_COL_ACCENT : UI_COL_INDIGO);
                ui_gfx_vline(g, (int16_t)(px + 1 + x), (int16_t)(py + ph - 2 - bar_h), bar_h, col);
            }
        }

        // Crisp dBf labels over dashed reference lines with dark backing
        ui_gfx_fill_rect(g, (int16_t)(px + 2), (int16_t)(y20 - 9), 14, 9, UI_COL_CARD);
        ui_gfx_draw_text(g, (int16_t)(px + 3), (int16_t)(y20 - 8), "20", UI_COL_MUTED, 1);
        ui_gfx_fill_rect(g, (int16_t)(px + 2), (int16_t)(y50 - 9), 14, 9, UI_COL_CARD);
        ui_gfx_draw_text(g, (int16_t)(px + 3), (int16_t)(y50 - 8), "50", UI_COL_MUTED, 1);

        // Five evenly-spaced horizontal frequency axis ticks & labels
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
        int16_t cx = (int16_t)(px + 1 + ((uint32_t)cur_idx * (uint32_t)(pw - 2)) / total);
        if (cx > (int16_t)(px + pw - 2)) cx = (int16_t)(px + pw - 2);
        ui_gfx_vline(g, cx, (int16_t)(py + 1), (int16_t)(ph - 2), UI_COL_AMBER);

        uint32_t sel_khz = vm->sweep.start_khz + (uint32_t)cur_idx * vm->sweep.step_khz;
        int16_t sel_lv = (cur_idx < UI_SWEEP_MAX_POINTS) ? vm->sweep.levels_db10[cur_idx] : UI_SWEEP_LEVEL_NONE;
        char fbuf[16];
        char info[48];
        ui_format_freq_str(vm->sweep.band, sel_khz, fbuf, sizeof(fbuf));
        if (sel_lv != UI_SWEEP_LEVEL_NONE) {
            snprintf(info, sizeof(info), "CUR: %s %s  %d.%d dBf",
                     fbuf, ui_band_is_fm_like(vm->sweep.band) ? "MHz" : "kHz",
                     sel_lv / 10, abs(sel_lv % 10));
        } else {
            snprintf(info, sizeof(info), "CUR: %s %s",
                     fbuf, ui_band_is_fm_like(vm->sweep.band) ? "MHz" : "kHz");
        }
        ui_gfx_draw_text_clipped(g, 10, 202, 222, info, UI_COL_AMBER, 1);

        int8_t mem_idx = ui_presenter_find_preset(&vm->presets, vm->sweep.band, sel_khz);
        if (mem_idx >= 0) {
            char mbuf[16];
            snprintf(mbuf, sizeof(mbuf), "* MEM #%02u", (unsigned)(mem_idx + 1));
            ui_gfx_draw_badge(g, 236, 198, 74, 16, mbuf, UI_COL_ACCENT, UI_COL_BG, UI_COL_TEXT);
        }
    }

    ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
    ui_gfx_draw_text_clipped(g, 6, 228, 308, "ROT:Cursor  ENC:Tune  BND:Rescan  MOD:Back", UI_COL_MUTED, 1);
}

static void format_menu_item(const ui_vm_t *vm, ui_menu_item_t item, char *buf, size_t len)
{
    static const char *const k_rot_names[4] = { "0 deg", "180 deg", "Flip-X", "Flip-Y" };
    switch (item) {
    case UI_MENU_DEMOD:
        snprintf(buf, len, "Demod Mode       : %s", ui_demod_short_name(vm->radio.demod));
        break;
    case UI_MENU_SAM_SIDE:
        snprintf(buf, len, "SAM Sideband     : %s", ui_sam_side_name(vm->radio.sam_side));
        break;
    case UI_MENU_SSB_AGC:
        snprintf(buf, len, "SSB / CW AGC     : %s", vm->radio.ssb_agc_fast ? "FAST" : "SLOW");
        break;
    case UI_MENU_KEY_LOCK:
        snprintf(buf, len, "Key Lock         : %s", vm->key_locked ? "LOCKED" : "OFF");
        break;
    case UI_MENU_VOLUME:
        snprintf(buf, len, "Volume           : %u%%", (unsigned)vm->radio.volume_pct);
        break;
    case UI_MENU_SEEK_UP:
        snprintf(buf, len, "Auto Seek UP");
        break;
    case UI_MENU_SEEK_DOWN:
        snprintf(buf, len, "Auto Seek DOWN");
        break;
    case UI_MENU_DEEMPHASIS:
        snprintf(buf, len, "De-emphasis      : %u us", (unsigned)vm->radio.deemphasis_us);
        break;
    case UI_MENU_AGC:
        snprintf(buf, len, "RF AGC Level     : %u", (unsigned)vm->radio.agc_index);
        break;
    case UI_MENU_IMS:
        snprintf(buf, len, "iMS Multipath    : %s", vm->radio.ims_enabled ? "ON" : "OFF");
        break;
    case UI_MENU_EQ:
        snprintf(buf, len, "Channel EQ       : %s", vm->radio.eq_enabled ? "ON" : "OFF");
        break;
    case UI_MENU_STEREO_MODE:
        snprintf(buf, len, "Audio Output     : %s", vm->radio.forced_mono ? "MONO" : "STEREO");
        break;
    case UI_MENU_BACKLIGHT:
        snprintf(buf, len, "Backlight        : %u%%", (unsigned)vm->cfg.backlight_pct);
        break;
    case UI_MENU_SLEEP_TIMEOUT:
        snprintf(buf, len, "Screen Sleep     : %s",
                 ui_storage_sleep_timeout_label(vm->cfg.sleep_timeout_idx));
        break;
    case UI_MENU_ROTATION:
        snprintf(buf, len, "Screen Rotation  : %s", k_rot_names[vm->cfg.rotation & 0x03U]);
        break;
    case UI_MENU_WIFI:
        snprintf(buf, len, "Wi-Fi Radio      : %s", vm->radio.wifi_mode == 0U ? "OFF" : "ON");
        break;
    case UI_MENU_XDR_TCP:
        snprintf(buf, len, "XDR TCP Server   : %s", vm->radio.tcp_enabled ? "ON" : "OFF");
        break;
    case UI_MENU_RTC_INFO: {
        const char *chip = (vm->radio.rtc_chip[0] != '\0') ? vm->radio.rtc_chip : "None";
        if (vm->radio.time_valid) {
            snprintf(buf, len, "RTC Clock        : %s (%02u:%02u)",
                     chip, (unsigned)vm->radio.time_hour, (unsigned)vm->radio.time_minute);
        } else {
            snprintf(buf, len, "RTC Clock        : %s (--:--)", chip);
        }
        break;
    }
    case UI_MENU_EXIT:
    default:
        snprintf(buf, len, "< Exit Settings >");
        break;
    }
}

static void render_menu_view(ui_gfx_t *g, const ui_vm_t *vm)
{
    ui_gfx_clear(g, UI_COL_BG);
    ui_gfx_fill_rect(g, 0, 0, UI_GFX_SCREEN_W, 24, UI_COL_CARD);
    ui_gfx_draw_text(g, 8, 8, "TUNER & SYSTEM SETTINGS", UI_COL_ACCENT, 1);
    ui_gfx_hline(g, 0, 24, UI_GFX_SCREEN_W, UI_COL_BORDER);

    const uint8_t visible = 8U;
    uint8_t top = 0U;
    if (vm->menu_cursor >= visible) {
        top = (uint8_t)(vm->menu_cursor - visible + 1U);
    }

    for (uint8_t row = 0; row < visible; row++) {
        uint8_t idx = (uint8_t)(top + row);
        if (idx >= UI_MENU_COUNT) break;
        int16_t ry = (int16_t)(30 + row * 23);
        bool sel = (idx == vm->menu_cursor);
        ui_gfx_fill_rect(g, 6, ry, 308, 20, sel ? UI_COL_ACCENT : UI_COL_CARD);
        ui_gfx_draw_rect(g, 6, ry, 308, 20, sel ? UI_COL_TEXT : UI_COL_BORDER);

        char line[48];
        format_menu_item(vm, (ui_menu_item_t)idx, line, sizeof(line));
        ui_gfx_draw_text_clipped(g, 14, (int16_t)(ry + 6), 292, line,
                                 sel ? UI_COL_BG : UI_COL_TEXT, 1);
    }

    ui_gfx_fill_rect(g, 0, 224, UI_GFX_SCREEN_W, 16, UI_COL_CARD_ALT);
    ui_gfx_draw_text_clipped(g, 6, 228, 308, "ROT:Select  ENC:Toggle/Apply  MOD:Back", UI_COL_MUTED, 1);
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
        render_spectrum_view(g, vm);
        break;
    case UI_VIEW_MENU:
        render_menu_view(g, vm);
        break;
    case UI_VIEW_MAIN:
    default:
        render_main_view(g, vm, now_ms);
        break;
    }
}
