// Host-side zero-hardware pixel preview renderer for the 320x240 UI profile.
// Compiles and executes the real ui_gfx.c, ui_storage.c, ui_presenter.c, and
// ui_layout_320x240.c sources to dump raw 320x240 RGB888 PPM frames.
#include "ui_gfx.h"
#include "ui_layout.h"
#include "ui_presenter.h"
#include "ui_storage.h"

#include <math.h>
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
    } items[] = {
        { 0, 0, 88700U,  "HIT FM" },
        { 1, 0, 98500U,  "CLASSIC" },
        { 2, 0, 103900U, "CNR-1 FM" },
        { 3, 3, 9550U,   "CNR-1 SW" },
        { 4, 3, 7050U,   "40m HAM" },
        { 5, 2, 1008U,   "CRI AM" },
        { 6, 3, 15180U,  "19m DX" },
        { 7, 1, 198U,    "BBC R4" },
    };
    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); i++) {
        ui_preset_t *slot = &bank->slots[items[i].idx];
        slot->band = items[i].band;
        slot->freq_khz = items[i].freq_khz;
        strncpy(slot->label, items[i].label, UI_PRESET_LABEL_MAX - 1U);
        slot->label[UI_PRESET_LABEL_MAX - 1U] = '\0';
    }
}

static void init_common_vm(ui_vm_t *vm, const ui_preset_bank_t *presets)
{
    ui_display_cfg_t cfg;
    ui_storage_default_cfg(&cfg);
    cfg.fm_step_idx = 2;  // 100 kHz
    cfg.am_step_idx = 1;  // 5 kHz
    cfg.backlight_pct = 80;
    cfg.sleep_timeout_idx = 2; // 5 min
    ui_presenter_init(vm, &cfg, presets, 1000U);

    vm->battery.valid = true;
    vm->battery.percent = 86;
    vm->battery.voltage_mv = 4060;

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
    vm->radio.time_hour = 8;
    vm->radio.time_minute = 30;
    strncpy(vm->radio.rtc_chip, "PCF8563", sizeof(vm->radio.rtc_chip) - 1U);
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
    ui_vm_t vm;

    // 1) FM main screen: RDS + [CN] ECC + 100k step underline + S-Meter ruler & peak hold
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_MAIN;
    vm.radio.band = 0; // FM
    vm.radio.freq_khz = 103900U;
    vm.radio.stereo = true;
    vm.radio.level_db10 = 685; // Seed peak at 68.5 dBf
    vm.radio.snr_db = 34;
    vm.radio.wam_pct = 12;
    vm.radio.usn_pct = 8;
    vm.radio.deviation_khz10 = 482;
    vm.radio.offset_khz = 0;
    vm.radio.rds_synced = true;
    vm.radio.rds_has_pi = true;
    vm.radio.rds_has_ps = true;
    vm.radio.rds_has_rt = true;
    vm.radio.rds_has_pty = true;
    vm.radio.rds_has_ms = true;
    vm.radio.rds_has_ecc = true;
    vm.radio.rds_ecc = 0xF0U; // CN (with PI Cxxx)
    strncpy(vm.radio.rds_pi, "C001", sizeof(vm.radio.rds_pi) - 1U);
    strncpy(vm.radio.rds_ps, "CNR-1 FM", sizeof(vm.radio.rds_ps) - 1U);
    strncpy(vm.radio.rds_rt, "Voice of China 103.9 MHz - Live Stereo DX",
            sizeof(vm.radio.rds_rt) - 1U);
    vm.radio.rds_pty = 1; // News
    vm.radio.rds_tp = true;
    vm.radio.rds_ta = false;
    vm.radio.rds_ms = true;
    vm.radio.rds_af_count = 6;
    ui_presenter_update_peak(&vm, 1000U);
    vm.radio.level_db10 = 548; // Current signal faded to 54.8 dBf while peak holds at 68.5 dBf
    ui_presenter_update_peak(&vm, 1800U);
    if (dump_scene(out_dir, "01_fm_main_rds", &vm, 1800U, fb) != 0) {
        free(fb);
        return 1;
    }

    // 2) SW DX main screen: 31m Broadcast + MEM #04 + 5k step underline + peak hold
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_MAIN;
    vm.radio.band = 3; // SW
    vm.radio.freq_khz = 9550U;
    vm.radio.stereo = false;
    vm.radio.level_db10 = 520; // Peak at 52.0 dBf
    vm.radio.snr_db = 22;
    vm.radio.wam_pct = 18;
    vm.radio.usn_pct = 14;
    vm.radio.mod_pct = 64;
    vm.radio.deviation_khz10 = 0;
    vm.radio.offset_khz = -1;
    ui_presenter_update_peak(&vm, 2000U);
    vm.radio.level_db10 = 382; // Current 38.2 dBf with peak-hold marker visible
    ui_presenter_update_peak(&vm, 2600U);
    if (dump_scene(out_dir, "02_sw_dx_main", &vm, 2600U, fb) != 0) {
        free(fb);
        return 1;
    }

    // 3) Presets screen (16 memory slots)
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_PRESETS;
    vm.preset_cursor = 3; // Highlight #04 SW 9550 CNR-1 SW
    if (dump_scene(out_dir, "03_presets_mem", &vm, 3000U, fb) != 0) {
        free(fb);
        return 1;
    }

    // 4) Spectrum scan screen: 5 x-axis ticks + 20/50 dBf dashed lines + * MEM #02 badge
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_SPECTRUM;
    vm.sweep.running = false;
    vm.sweep.band = 0; // FM
    vm.sweep.start_khz = 88000U;
    vm.sweep.step_khz = 100U;
    vm.sweep.total_points = 201U;
    vm.sweep.scanned_points = 201U;
    struct {
        uint16_t idx;
        int16_t peak;
    } stations[] = {
        { 7,   580 }, // 88.7 MHz
        { 32,  340 }, // 91.2 MHz
        { 54,  490 }, // 93.4 MHz
        { 76,  270 }, // 95.6 MHz
        { 105, 624 }, // 98.5 MHz (MEM #02)
        { 138, 440 }, // 101.8 MHz
        { 159, 695 }, // 103.9 MHz (MEM #03)
        { 186, 510 }, // 106.6 MHz
    };
    for (uint16_t i = 0; i < vm.sweep.total_points; i++) {
        // Gentle deterministic noise floor around 8..14 dBf
        int16_t lv = (int16_t)(85 + ((i * 29U) % 45U));
        for (size_t s = 0; s < sizeof(stations) / sizeof(stations[0]); s++) {
            int dist = (int)i - (int)stations[s].idx;
            if (dist < 0) dist = -dist;
            if (dist == 0) {
                if (stations[s].peak > lv) lv = stations[s].peak;
            } else if (dist <= 3) {
                int16_t skirt = (int16_t)(stations[s].peak - dist * 135);
                if (skirt > lv) lv = skirt;
            }
        }
        vm.sweep.levels_db10[i] = lv;
    }
    vm.spec_cursor_idx = 105U; // 98.50 MHz -> matches preset #02
    if (dump_scene(out_dir, "04_spectrum_scan", &vm, 4000U, fb) != 0) {
        free(fb);
        return 1;
    }

    // 5) Settings menu screen: showcases refined g/p/q/y descenders & RTC Clock row
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_MENU;
    vm.menu_cursor = UI_MENU_RTC_INFO; // Shows Screen Sleep, Rotation, Wi-Fi, XDR TCP, RTC Clock
    if (dump_scene(out_dir, "05_settings_menu", &vm, 5000U, fb) != 0) {
        free(fb);
        return 1;
    }

    free(fb);
    return 0;
}
