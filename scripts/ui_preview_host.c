// Host-side zero-hardware pixel preview renderer for the 320x240 UI profile (Batch 4).
// Compiles and executes the real ui_gfx.c, ui_storage.c, ui_presenter.c, and
// ui_layout_320x240.c sources to dump raw 320x240 RGB888 PPM frames.
#include "ui_gfx.h"
#include "ui_layout.h"
#include "ui_presenter.h"
#include "ui_storage.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void render_full_frame(const ui_vm_t *vm, uint32_t now_ms, uint16_t *fb)
{
    ui_gfx_t g;
    for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
        int16_t h = (int16_t)(UI_GFX_SCREEN_H - y);
        if (h > UI_GFX_BAND_H) {
            h = UI_GFX_BAND_H;
        }
        ui_gfx_begin_band(&g, fb + (size_t)y * (size_t)UI_GFX_SCREEN_W,
                          UI_GFX_SCREEN_W, y, h);
        ui_layout_render_band(vm, &g, now_ms);
    }
}

static int save_ppm(const char *path, const uint16_t *fb)
{
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) {
        perror(path);
        return -1;
    }
    fprintf(fp, "P6\n%d %d\n255\n", UI_GFX_SCREEN_W, UI_GFX_SCREEN_H);
    uint8_t row[UI_GFX_SCREEN_W * 3];
    for (int y = 0; y < UI_GFX_SCREEN_H; y++) {
        for (int x = 0; x < UI_GFX_SCREEN_W; x++) {
            uint16_t be = fb[y * UI_GFX_SCREEN_W + x];
            uint16_t raw = (uint16_t)((be >> 8) | (be << 8));
            uint8_t r5 = (uint8_t)((raw >> 11) & 0x1FU);
            uint8_t g6 = (uint8_t)((raw >> 5) & 0x3FU);
            uint8_t b5 = (uint8_t)(raw & 0x1FU);
            row[x * 3 + 0] = (uint8_t)((r5 << 3) | (r5 >> 2));
            row[x * 3 + 1] = (uint8_t)((g6 << 2) | (g6 >> 4));
            row[x * 3 + 2] = (uint8_t)((b5 << 3) | (b5 >> 2));
        }
        if (fwrite(row, 1, sizeof(row), fp) != sizeof(row)) {
            fclose(fp);
            return -1;
        }
    }
    fclose(fp);
    return 0;
}

static void populate_demo_presets(ui_preset_bank_t *bank)
{
    ui_storage_default_presets(bank);
    struct {
        uint8_t idx;
        uint8_t band;
        uint32_t freq_khz;
        const char *label;
        const char *pi;
    } items[] = {
        { 0, UI_BAND_FM,   103900U, "CNR-1 FM",  "C001" },
        { 1, UI_BAND_FM,    98500U, "WDR 2",     "D3A1" },
        { 2, UI_BAND_FM,    88700U, "HIT FM",    "C088" },
        { 3, UI_BAND_SW,     9550U, "CNR-1 SW",  ""     },
        { 4, UI_BAND_MW,     1008U, "CRI AM",    ""     },
    };
    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); i++) {
        ui_preset_t *slot = &bank->slots[items[i].idx];
        slot->band = items[i].band;
        slot->freq_khz = items[i].freq_khz;
        strncpy(slot->label, items[i].label, UI_PRESET_LABEL_MAX - 1U);
        slot->label[UI_PRESET_LABEL_MAX - 1U] = '\0';
        ui_storage_sanitize_pi(items[i].pi, slot->pi);
    }
}

static void init_common_vm(ui_vm_t *vm, const ui_preset_bank_t *presets)
{
    ui_display_cfg_t cfg;
    ui_storage_default_cfg(&cfg);
    cfg.fm_step_idx = 2; // 100 kHz
    cfg.am_step_idx = 1; // 5 kHz
    cfg.backlight_pct = 85;
    cfg.sleep_timeout_idx = 2; // 60s
    cfg.theme_idx = UI_THEME_DARK_INSTRUMENT;
    cfg.battery_mode = UI_BAT_DISPLAY_PCT;
    cfg.tz_offset_min = 480; // UTC+08:00
    ui_presenter_init(vm, &cfg, presets, 1000U);

    vm->battery.valid = true;
    vm->battery.percent = 84;
    vm->battery.voltage_mv = 4030;
    vm->battery.low_battery = false;

    vm->radio.volume_pct = 65;
    vm->radio.deemphasis_us = 50;
    vm->radio.agc_index = 1;
    vm->radio.ims_enabled = true;
    vm->radio.eq_enabled = true;
    vm->radio.fm_bw_khz = 114;
    vm->radio.am_bw_khz = 4;
    vm->radio.wifi_mode = 2; // STA
    vm->radio.tcp_enabled = true;
    vm->radio.tcp_running = true;
    vm->radio.tcp_connected = true;
    vm->radio.time_valid = true;
    vm->radio.time_hour = 13; // 13:45 UTC -> 21:45 UTC+08:00
    vm->radio.time_minute = 45;
    strncpy(vm->radio.rtc_chip, "DS3231", sizeof(vm->radio.rtc_chip) - 1U);
}

static void populate_demo_logbook(ui_logbook_vm_t *lb)
{
    memset(lb, 0, sizeof(*lb));
    lb->mounted = true;
    lb->record_count = 142U;
    lb->max_records = 1000U;
    lb->file_bytes = 18432U;
    lb->max_bytes = 131072U;
    lb->quota_full = false;
    struct {
        const char *utc;
        const char *band;
        uint32_t freq;
        int16_t dbf;
        const char *pi;
        const char *label;
    } rows[] = {
        { "05-12 13:44", "SW",  6070U, 46, "",     "BBC World Service" },
        { "05-12 13:41", "FM", 98500U, 62, "D3A1", "WDR 2 Rhein-Ruhr"  },
        { "05-12 13:36", "SW", 11750U, 39, "",     "Voice of Turkey"   },
        { "05-12 13:29", "FM", 88700U, 54, "C088", "HIT FM 88.7"       },
        { "05-12 13:20", "MW",   999U, 51, "",     "CNR Voice of China"},
        { "05-12 13:12", "FM",103900U, 68, "C001", "CNR-1 News Radio"  },
        { "05-12 13:05", "SW",  7250U, 34, "",     "NHK World Japan"   },
    };
    lb->row_count = (uint8_t)(sizeof(rows) / sizeof(rows[0]));
    for (uint8_t i = 0U; i < lb->row_count; i++) {
        strncpy(lb->rows[i].utc_short, rows[i].utc, sizeof(lb->rows[i].utc_short) - 1U);
        strncpy(lb->rows[i].band, rows[i].band, sizeof(lb->rows[i].band) - 1U);
        lb->rows[i].freq_khz = rows[i].freq;
        lb->rows[i].level_dbf = rows[i].dbf;
        strncpy(lb->rows[i].pi, rows[i].pi, sizeof(lb->rows[i].pi) - 1U);
        strncpy(lb->rows[i].label, rows[i].label, sizeof(lb->rows[i].label) - 1U);
    }
}

static int dump_scene(const char *out_dir, const char *name, const ui_vm_t *vm,
                      uint32_t now_ms, uint16_t *fb)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.ppm", out_dir, name);
    render_full_frame(vm, now_ms, fb);
    return save_ppm(path, fb);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <out_dir>\n", argv[0]);
        return 2;
    }
    const char *out_dir = argv[1];

    uint16_t *fb = calloc((size_t)UI_GFX_SCREEN_W * (size_t)UI_GFX_SCREEN_H, sizeof(uint16_t));
    if (fb == NULL) {
        fprintf(stderr, "Out of memory\n");
        return 1;
    }

    ui_preset_bank_t presets;
    populate_demo_presets(&presets);
    ui_vm_t *vm = calloc(1, sizeof(ui_vm_t));
    if (vm == NULL) {
        free(fb);
        return 1;
    }

    // 1) Daylight Theme + SW 49m EiBi On-Air Station Card + Local Time (UTC+08:00)
    init_common_vm(vm, &presets);
    vm->cfg.theme_idx = UI_THEME_DAYLIGHT;
    vm->cfg.battery_mode = UI_BAT_DISPLAY_PCT;
    vm->view = UI_VIEW_MAIN;
    vm->radio.band = UI_BAND_SW;
    vm->radio.demod = UI_DEMOD_AM;
    vm->radio.freq_khz = 6070U;
    vm->radio.freq_hz = 6070000U;
    vm->radio.am_filter = 2U; // 4.0 kHz
    vm->radio.am_nr = true;
    vm->radio.level_db10 = 465;
    vm->radio.snr_db = 22;
    vm->radio.wam_pct = 14;
    vm->radio.usn_pct = 11;
    vm->radio.mod_pct = 62;
    vm->radio.eibi_has_match = true;
    strncpy(vm->radio.eibi_station, "BBC World Service", sizeof(vm->radio.eibi_station) - 1U);
    strncpy(vm->radio.eibi_window, "1200-1400", sizeof(vm->radio.eibi_window) - 1U);
    strncpy(vm->radio.eibi_meta, "GBR E As", sizeof(vm->radio.eibi_meta) - 1U);
    ui_presenter_update_peak(vm, 1500U);
    if (dump_scene(out_dir, "01_theme_daylight_eibi_sw", vm, 1500U, fb) != 0) {
        free(vm);
        free(fb);
        return 1;
    }

    // 2) Amber Night Theme + Battery Voltage (3.28V) + Non-Blocking Low Battery Bar
    init_common_vm(vm, &presets);
    vm->cfg.theme_idx = UI_THEME_AMBER;
    vm->cfg.battery_mode = UI_BAT_DISPLAY_VOLT;
    vm->battery.valid = true;
    vm->battery.voltage_mv = 3280U;
    vm->battery.percent = 6U;
    vm->battery.low_battery = true;
    vm->view = UI_VIEW_MAIN;
    vm->radio.band = UI_BAND_FM;
    vm->radio.demod = UI_DEMOD_WFM;
    vm->radio.freq_khz = 98500U;
    vm->radio.freq_hz = 98500000U;
    vm->radio.stereo = true;
    vm->radio.level_db10 = 582;
    vm->radio.snr_db = 34;
    vm->radio.wam_pct = 6;
    vm->radio.usn_pct = 4;
    vm->radio.deviation_khz10 = 612;
    vm->radio.rds_synced = true;
    vm->radio.rds_has_pi = true;
    vm->radio.rds_has_ps = true;
    vm->radio.rds_has_rt = true;
    vm->radio.rds_has_pty = true;
    vm->radio.rds_has_ecc = true;
    vm->radio.rds_ecc = 0xE0U;
    strncpy(vm->radio.rds_pi, "D3A1", sizeof(vm->radio.rds_pi) - 1U);
    strncpy(vm->radio.rds_ps, "WDR 2", sizeof(vm->radio.rds_ps) - 1U);
    strncpy(vm->radio.rds_rt, "Night DX Session - Amber Low-Glare Mode", sizeof(vm->radio.rds_rt) - 1U);
    vm->radio.rds_pty = 10; // Pop M
    ui_presenter_update_peak(vm, 2000U);
    if (dump_scene(out_dir, "02_theme_amber_lowbat_volt", vm, 2000U, fb) != 0) {
        free(vm);
        free(fb);
        return 1;
    }

    // 3) DX Logbook Records List + 128 KB / 1000-Record Quota Bar
    init_common_vm(vm, &presets);
    vm->view = UI_VIEW_LOGBOOK;
    populate_demo_logbook(&vm->logbook);
    vm->logbook_cursor = 1U;
    if (dump_scene(out_dir, "03_logbook_records_quota", vm, 3000U, fb) != 0) {
        free(vm);
        free(fb);
        return 1;
    }

    // ---- Batch 5 Preview: 6 Screens (Games, Theme Editor, Audio Cues) -----

    // 1) Games Launcher Menu (6 Built-in)
    init_common_vm(vm, &presets);
    vm->view = UI_VIEW_GAMES_MENU;
    vm->games_cursor = 1U; // Highlight TEFris
    vm->games.best_score[UI_GAME_SNAKE] = 140U;
    vm->games.best_score[UI_GAME_TEFRIS] = 1200U;
    vm->games.best_score[UI_GAME_TEFMAN] = 430U;
    vm->games.best_score[UI_GAME_INVADERS] = 680U;
    vm->games.best_score[UI_GAME_BROTHERS] = 350U;
    vm->games.best_score[UI_GAME_RDS_QUIZ] = 1000U;
    if (dump_scene(out_dir, "01_games_menu", vm, 1000U, fb) != 0) {
        free(vm);
        free(fb);
        return 1;
    }

    // 2) Snake live gameplay
    init_common_vm(vm, &presets);
    vm->view = UI_VIEW_GAME_PLAY;
    ui_games_start(&vm->games, UI_GAME_SNAKE, 1000U);
    vm->games.score = 60U;
    vm->games.level = 2U;
    vm->games.st.snake.len = 7U;
    int8_t sx[7] = { 9, 8, 7, 6, 5, 5, 5 };
    int8_t sy[7] = { 4, 4, 4, 4, 4, 5, 6 };
    for (int i = 0; i < 7; i++) {
        vm->games.st.snake.body_x[i] = sx[i];
        vm->games.st.snake.body_y[i] = sy[i];
    }
    vm->games.st.snake.food_x = 12;
    vm->games.st.snake.food_y = 4;
    if (dump_scene(out_dir, "02_game_snake", vm, 2000U, fb) != 0) {
        free(vm);
        free(fb);
        return 1;
    }

    // 3) TEFris live gameplay with stack + active piece + NEXT preview
    init_common_vm(vm, &presets);
    vm->view = UI_VIEW_GAME_PLAY;
    ui_games_start(&vm->games, UI_GAME_TEFRIS, 1000U);
    vm->games.score = 700U;
    vm->games.level = 2U;
    vm->games.best_score[UI_GAME_TEFRIS] = 1200U;
    vm->games.st.tefris.lines = 6U;
    for (int x = 0; x < UI_TEFRIS_W; x++) {
        if (x != 4) vm->games.st.tefris.board[17][x] = (uint8_t)(1 + (x % 7));
        if (x != 4 && x != 5) vm->games.st.tefris.board[16][x] = (uint8_t)(1 + ((x + 2) % 7));
        if (x < 3 || x > 6) vm->games.st.tefris.board[15][x] = (uint8_t)(1 + ((x + 4) % 7));
    }
    vm->games.st.tefris.cur_type = 2U; // T piece
    vm->games.st.tefris.cur_rot = 0U;
    vm->games.st.tefris.cur_x = 4;
    vm->games.st.tefris.cur_y = 6;
    vm->games.st.tefris.next_type = 6U; // L piece
    if (dump_scene(out_dir, "03_game_tefris", vm, 3000U, fb) != 0) {
        free(vm);
        free(fb);
        return 1;
    }

    // 4) RDS Quiz interactive question
    init_common_vm(vm, &presets);
    vm->view = UI_VIEW_GAME_PLAY;
    ui_games_start(&vm->games, UI_GAME_RDS_QUIZ, 1000U);
    vm->games.score = 300U;
    vm->games.st.quiz.q_idx = 2U; // "RDS subcarrier freq?"
    vm->games.st.quiz.cursor = 2U; // "57 kHz"
    vm->games.st.quiz.correct_count = 2U;
    vm->games.st.quiz.answered = true;
    vm->games.st.quiz.last_correct = true;
    if (dump_scene(out_dir, "04_game_rds_quiz", vm, 4000U, fb) != 0) {
        free(vm);
        free(fb);
        return 1;
    }

    // 5) On-Device 3-Slot Custom Theme Editor (live previewing Custom 2 Sunset Coral)
    init_common_vm(vm, &presets);
    vm->theme_ed.slot = 1U;
    vm->theme_ed.field = 3U; // Accent color row
    vm->theme_ed.channel = 0U;
    vm->theme_ed.editing_channel = true;
    vm->cfg.theme_idx = (uint8_t)(UI_THEME_BUILTIN_COUNT + vm->theme_ed.slot);
    ui_gfx_set_custom_slot(vm->theme_ed.slot, &vm->theme_ed.bank.slots[vm->theme_ed.slot]);
    ui_gfx_set_theme(vm->cfg.theme_idx);
    vm->view = UI_VIEW_THEME_EDITOR;
    if (dump_scene(out_dir, "05_theme_editor", vm, 5000U, fb) != 0) {
        free(vm);
        free(fb);
        return 1;
    }

    // 6) Device Settings Menu showing Audio Cues: Cues+Morse & Games entry
    init_common_vm(vm, &presets);
    vm->cfg.theme_idx = UI_THEME_DARK_INSTRUMENT;
    vm->cfg.audio_cues_mode = UI_AUDIOCUES_MORSE;
    vm->view = UI_VIEW_MENU;
    vm->menu_group = UI_MENU_GRP_DEVICE;
    vm->menu_cursor = 10U; // Audio Cues row
    if (dump_scene(out_dir, "06_device_audio_cues", vm, 6000U, fb) != 0) {
        free(vm);
        free(fb);
        return 1;
    }

    free(vm);
    free(fb);
    return 0;
}
