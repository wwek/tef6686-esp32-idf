// Host-side zero-hardware pixel preview renderer for the 320x240 UI profile (Batch 2).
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
        { 0, UI_BAND_FM,  88700U,  "HIT FM" },
        { 1, UI_BAND_FM,  98500U,  "CLASSIC" },
        { 2, UI_BAND_FM,  103900U, "CNR-1 FM" },
        { 3, UI_BAND_SW,  9550U,   "CNR-1 SW" },
        { 4, UI_BAND_SW,  6000U,   "49m BC" },
        { 5, UI_BAND_SW,  7023U,   "40m CW" },
        { 6, UI_BAND_AIR, 118400U, "TWR 118.4" },
        { 7, UI_BAND_MW,  1008U,   "CRI AM" },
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
    cfg.sleep_timeout_idx = 2; // 60s
    ui_presenter_init(vm, &cfg, presets, 1000U);

    vm->battery.valid = true;
    vm->battery.percent = 88;
    vm->battery.voltage_mv = 4080;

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
    vm->radio.time_hour = 21;
    vm->radio.time_minute = 45;
    strncpy(vm->radio.rtc_chip, "PCF8563", sizeof(vm->radio.rtc_chip) - 1U);
}

static void populate_demo_fm_sweep_dxscan(ui_vm_t *vm)
{
    vm->view = UI_VIEW_SPECTRUM;
    vm->spec_autoscale = true;
    vm->sweep.running = false;
    vm->sweep.band = UI_BAND_FM;
    vm->sweep.start_khz = 87500U;
    vm->sweep.step_khz = 100U;
    vm->sweep.total_points = 206U;
    vm->sweep.scanned_points = 206U;

    for (uint16_t i = 0; i < 206U; i++) {
        // Realistic noise floor around 17..23 dBf (ideal showcase for adaptive Y-axis!)
        int base = 175 + (int)((i * 29U + (i % 5U) * 13U) % 52U);
        vm->sweep.levels_db10[i] = (int16_t)base;
    }

    // Inject realistic FM stations across 87.5..108.0 MHz
    const struct {
        uint16_t idx;
        int16_t peak;
        uint8_t mark;
    } stations[] = {
        {  12U, 485, UI_DXMARK_PI_CONFIRMED }, // 88.70 MHz
        {  34U, 360, UI_DXMARK_SIGNAL       }, // 90.90 MHz
        {  68U, 442, UI_DXMARK_PI_CONFIRMED }, // 94.30 MHz
        { 110U, 520, UI_DXMARK_PI_CONFIRMED }, // 98.50 MHz
        { 138U, 338, UI_DXMARK_SIGNAL       }, // 101.30 MHz
        { 164U, 562, UI_DXMARK_PI_CONFIRMED }, // 103.90 MHz (active DX HOLD!)
        { 191U, 415, UI_DXMARK_NONE         }, // 106.60 MHz (ahead of scan)
    };
    for (size_t s = 0; s < sizeof(stations) / sizeof(stations[0]); s++) {
        uint16_t idx = stations[s].idx;
        int16_t pk = stations[s].peak;
        vm->sweep.levels_db10[idx] = pk;
        if (idx > 0U && vm->sweep.levels_db10[idx - 1U] < pk - 95) {
            vm->sweep.levels_db10[idx - 1U] = (int16_t)(pk - 95);
        }
        if (idx + 1U < 206U && vm->sweep.levels_db10[idx + 1U] < pk - 95) {
            vm->sweep.levels_db10[idx + 1U] = (int16_t)(pk - 95);
        }
        vm->dxscan.marks[idx] = stations[s].mark;
    }

    vm->spec_cursor_idx = 164U;
    vm->dxscan.state = UI_DXSCAN_HOLD;
    vm->dxscan.cursor_idx = 164U;
    vm->dxscan.tuned_khz = 103900U;
    vm->dxscan.dwell_level_db10 = 562;
    vm->dxscan.pi_confirmed = true;
    strncpy(vm->dxscan.pi, "C001", sizeof(vm->dxscan.pi) - 1U);
    strncpy(vm->dxscan.ps, "CNR-1 FM", sizeof(vm->dxscan.ps) - 1U);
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

    // 1) AM/SW Main Screen with Dynamic NR badge (-14 dB active cut) + NB 100% + CC 75%
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_MAIN;
    vm.radio.band = UI_BAND_SW;
    vm.radio.demod = UI_DEMOD_AM;
    vm.radio.freq_khz = 6000U;
    vm.radio.freq_hz = 6000000U;
    vm.radio.am_filter = 8U; // 3.5 kHz
    vm.radio.am_nr = true;
    vm.radio.am_nr_cut_db10 = 140; // -14 dB dynamic attenuation
    vm.radio.am_nb = 100U;
    vm.radio.am_cochannel = 75U;
    vm.radio.level_db10 = 425;
    vm.radio.snr_db = 22;
    vm.radio.wam_pct = 14;
    vm.radio.usn_pct = 12;
    vm.radio.mod_pct = 62;
    ui_presenter_update_peak(&vm, 1000U);
    vm.radio.level_db10 = 368;
    ui_presenter_update_peak(&vm, 1500U);
    if (dump_scene(out_dir, "01_am_sw_nr_badge", &vm, 1500U, fb) != 0) {
        free(fb);
        return 1;
    }

    // 2) FM Weak-Signal DX with RdsRaw (RAW DX + COH-PI coherent summation badge)
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_MAIN;
    vm.radio.band = UI_BAND_FM;
    vm.radio.demod = UI_DEMOD_WFM;
    vm.radio.freq_khz = 98500U;
    vm.radio.freq_hz = 98500000U;
    vm.radio.fm_bw_khz = 64U;
    vm.radio.rds_mode = UI_RDS_MODE_RAW_DX;
    vm.radio.rds_pi_sure = true;
    vm.radio.rds_synced = true;
    vm.radio.rds_has_pi = true;
    vm.radio.rds_has_ps = true;
    vm.radio.rds_has_rt = true;
    vm.radio.rds_has_pty = true;
    vm.radio.rds_has_ms = true;
    vm.radio.rds_has_ecc = true;
    vm.radio.rds_ecc = 0xE0U;
    strncpy(vm.radio.rds_pi, "D3A1", sizeof(vm.radio.rds_pi) - 1U);
    strncpy(vm.radio.rds_ps, "WDR 2", sizeof(vm.radio.rds_ps) - 1U);
    strncpy(vm.radio.rds_rt, "RdsRaw Coherent Bit-Sum DX Decode @ 21.8 dBf",
            sizeof(vm.radio.rds_rt) - 1U);
    vm.radio.rds_pty = 10;
    vm.radio.rds_tp = true;
    vm.radio.rds_ms = true;
    vm.radio.rds_af_count = 9;
    vm.radio.level_db10 = 264;
    vm.radio.snr_db = 14;
    vm.radio.wam_pct = 28;
    vm.radio.usn_pct = 31;
    vm.radio.deviation_khz10 = 425;
    ui_presenter_update_peak(&vm, 2000U);
    vm.radio.level_db10 = 218;
    ui_presenter_update_peak(&vm, 2400U);
    if (dump_scene(out_dir, "02_fm_rds_raw_dx", &vm, 2400U, fb) != 0) {
        free(fb);
        return 1;
    }

    // 3) Band Spectrum with Adaptive Y-Axis (15..60 dBf) + DX Scan PI Confirmed Hold
    init_common_vm(&vm, &presets);
    populate_demo_fm_sweep_dxscan(&vm);
    if (dump_scene(out_dir, "03_spec_autoscale_dxscan", &vm, 3000U, fb) != 0) {
        free(fb);
        return 1;
    }

    // 4) SW 24-Meter-Band Quick Jump Grid (Broadcast Cyan + Amateur Amber, 49m selected)
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_SW_GRID;
    vm.radio.band = UI_BAND_SW;
    vm.radio.freq_khz = 9550U; // Active green dot on 31m
    vm.sw_grid_cursor = 7U;    // Highlight 49m (5900-6200 kHz)
    if (dump_scene(out_dir, "04_sw_meter_band_grid", &vm, 4000U, fb) != 0) {
        free(fb);
        return 1;
    }

    // 5) AM / SW Submenu showing NR, NB, Co-Channel, and SW Meter Band Grid launcher
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_MENU;
    vm.menu_group = UI_MENU_GRP_AM_SW;
    vm.menu_cursor = 0U;
    vm.radio.am_nr = true;
    vm.radio.am_nb = 100U;
    vm.radio.am_cochannel = 75U;
    vm.radio.cw_narrow = true;
    vm.radio.ssb_agc_fast = true;
    if (dump_scene(out_dir, "05_menu_am_sw_nr", &vm, 5000U, fb) != 0) {
        free(fb);
        return 1;
    }

    // 6) FM / RDS Submenu showing RDS Mode: RAW DX
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_MENU;
    vm.menu_group = UI_MENU_GRP_FM_RDS;
    vm.menu_cursor = 0U;
    vm.radio.rds_mode = UI_RDS_MODE_RAW_DX;
    if (dump_scene(out_dir, "06_menu_fm_rds_mode", &vm, 6000U, fb) != 0) {
        free(fb);
        return 1;
    }

    free(fb);
    return 0;
}
