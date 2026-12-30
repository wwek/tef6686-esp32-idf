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
        { 0, UI_BAND_FM,  88700U,  "HIT FM" },
        { 1, UI_BAND_FM,  98500U,  "CLASSIC" },
        { 2, UI_BAND_FM,  103900U, "CNR-1 FM" },
        { 3, UI_BAND_SW,  9550U,   "CNR-1 SW" },
        { 4, UI_BAND_SW,  7105U,   "40m SSB" },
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

static void populate_demo_mpx(ui_mpx_vm_t *mpx)
{
    memset(mpx, 0, sizeof(*mpx));
    mpx->valid = true;
    mpx->polar = false;
    mpx->freq_hz = 103900000U;
    mpx->peak_dev_khz10 = 714U;   // 71.4 kHz
    mpx->pilot_khz10 = 68U;       // 6.8 kHz
    mpx->rds_khz10 = 21U;         // 2.1 kHz
    mpx->mpx_power_valid = true;
    mpx->mpx_power_dbr10 = -14;   // -1.4 dBr (ITU-R BS.412)
    mpx->range_db = 60U;

    for (uint16_t b = 0; b < UI_MPX_DISPLAY_BINS; b++) {
        // Realistic noise floor around -52 dB
        int val = 24 + (int)((b * 37U + (b % 7U) * 11U) % 14U);

        // 0..15 kHz L+R program audio (bins 1..60)
        if (b >= 1U && b <= 60U) {
            double norm = (double)b / 60.0;
            double env = 148.0 * exp(-1.55 * norm);
            double ripple = 22.0 * sin((double)b * 0.42) + 14.0 * cos((double)b * 0.91);
            int lv = (int)(env + ripple + 26.0);
            if (lv > val) val = lv;
        }
        // 19 kHz stereo pilot spike (bin 76)
        int d19 = abs((int)b - 76);
        if (d19 == 0) val = 176;
        else if (d19 == 1) val = 132;
        else if (d19 == 2) val = 72;

        // 23..53 kHz L-R DSB-SC stereo subcarrier centered at 38 kHz (bin 152)
        if (b >= 92U && b <= 212U) {
            double dist38 = fabs((double)b - 152.0) / 60.0;
            double env = 122.0 * exp(-1.7 * dist38);
            double ripple = 18.0 * sin((double)b * 0.37) + 12.0 * cos((double)b * 0.83);
            int lv = (int)(env + ripple + 20.0);
            if (lv > val) val = lv;
        }
        // 57 kHz RDS subcarrier (bin 228, +/-2.4 kHz)
        int d57 = abs((int)b - 228);
        if (d57 <= 9) {
            int lv = (int)(116.0 * exp(-0.14 * (double)(d57 * d57)) + 20.0);
            if (lv > val) val = lv;
        }

        if (val < 1) val = 1;
        if (val > 201) val = 201;
        mpx->bins[b] = (uint8_t)val;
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
    ui_vm_t vm;

    // 1) FM 1 kHz fine step (100.001 MHz 3-decimal + underline) + S-Meter Squelch cursor + RDS + [CN] ECC
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_MAIN;
    vm.radio.band = UI_BAND_FM;
    vm.radio.demod = UI_DEMOD_WFM;
    vm.radio.freq_khz = 100001U;
    vm.radio.freq_hz = 100001000U;
    vm.cfg.fm_step_idx = 4U; // 1 kHz
    vm.radio.step_hz = 1000U;
    vm.radio.no_mute_tuning = true;
    vm.radio.squelch_db = 28;
    vm.radio.fixed_squelch = true;
    vm.radio.stereo = true;
    vm.radio.level_db10 = 670;
    vm.radio.snr_db = 33;
    vm.radio.wam_pct = 11;
    vm.radio.usn_pct = 7;
    vm.radio.deviation_khz10 = 516;
    vm.radio.offset_khz = 0;
    vm.radio.rds_synced = true;
    vm.radio.rds_has_pi = true;
    vm.radio.rds_has_ps = true;
    vm.radio.rds_has_rt = true;
    vm.radio.rds_has_pty = true;
    vm.radio.rds_has_ms = true;
    vm.radio.rds_has_ecc = true;
    vm.radio.rds_ecc = 0xF0U;
    strncpy(vm.radio.rds_pi, "C001", sizeof(vm.radio.rds_pi) - 1U);
    strncpy(vm.radio.rds_ps, "CNR-1 FM", sizeof(vm.radio.rds_ps) - 1U);
    strncpy(vm.radio.rds_rt, "FM 1 kHz Fine Step + Fixed Squelch Threshold",
            sizeof(vm.radio.rds_rt) - 1U);
    vm.radio.rds_pty = 1;
    vm.radio.rds_tp = true;
    vm.radio.rds_ms = true;
    vm.radio.rds_af_count = 6;
    ui_presenter_update_peak(&vm, 1000U);
    vm.radio.level_db10 = 542;
    ui_presenter_update_peak(&vm, 1600U);
    if (dump_scene(out_dir, "01_fm_1khz_squelch", &vm, 1600U, fb) != 0) {
        free(fb);
        return 1;
    }

    // 2) FM MPX 0..73 kHz real-time baseband spectrum view
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_MPX;
    vm.radio.band = UI_BAND_FM;
    vm.radio.demod = UI_DEMOD_WFM;
    vm.radio.freq_khz = 103900U;
    vm.radio.freq_hz = 103900000U;
    populate_demo_mpx(&vm.mpx);
    if (dump_scene(out_dir, "02_fm_mpx_spectrum", &vm, 2000U, fb) != 0) {
        free(fb);
        return 1;
    }

    // 3) BW Live-Preview Selector Overlay (17-step FM auditioning 84 kHz, orig 114 kHz)
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_MAIN;
    vm.radio.band = UI_BAND_FM;
    vm.radio.demod = UI_DEMOD_WFM;
    vm.radio.freq_khz = 103900U;
    vm.radio.freq_hz = 103900000U;
    vm.radio.fm_bw_khz = 114U;
    vm.radio.stereo = true;
    vm.radio.level_db10 = 585;
    vm.radio.snr_db = 31;
    vm.radio.squelch_db = 22;
    ui_presenter_update_peak(&vm, 2500U);
    // Open BW preview overlay and step down two notches (114k -> 97k -> 84k)
    ui_presenter_handle_action(&vm, NULL, UI_ACT_BW_NEXT, 0, 2600U);
    ui_presenter_handle_action(&vm, NULL, UI_ACT_TUNE_DELTA, -1, 2650U);
    ui_presenter_handle_action(&vm, NULL, UI_ACT_TUNE_DELTA, -1, 2700U);
    if (dump_scene(out_dir, "03_bw_live_preview", &vm, 2700U, fb) != 0) {
        free(fb);
        return 1;
    }

    // 4) CW 200 Hz Narrow Filter + Live CW Decoder Card (7023.0 kHz)
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_MAIN;
    vm.radio.band = UI_BAND_SW;
    vm.radio.demod = UI_DEMOD_CW;
    vm.radio.freq_khz = 7023U;
    vm.radio.freq_hz = 7023000U;
    vm.ssb_step_idx = 1U; // 100 Hz
    vm.radio.step_hz = 100U;
    vm.radio.am_filter = 5U;
    vm.radio.cw_narrow = true;
    vm.radio.ssb_agc_fast = true;
    vm.radio.decoder_running = true;
    vm.radio.decoder_mode = UI_DECODER_CW;
    vm.radio.decoder_pitch_hz = 700U;
    vm.radio.decoder_wpm = 20U;
    strncpy(vm.radio.decoder_text,
            "CQ CQ DX DE BG1DX BG1DX PSE K\n"
            "BG1DX DE JA1XYZ UR RST 599 599 BK",
            sizeof(vm.radio.decoder_text) - 1U);
    vm.radio.level_db10 = 468;
    vm.radio.snr_db = 28;
    vm.radio.wam_pct = 7;
    vm.radio.usn_pct = 5;
    vm.radio.mod_pct = 74;
    ui_presenter_update_peak(&vm, 3000U);
    vm.radio.level_db10 = 405;
    ui_presenter_update_peak(&vm, 3400U);
    if (dump_scene(out_dir, "04_cw_narrow_decoder", &vm, 3400U, fb) != 0) {
        free(fb);
        return 1;
    }

    // 5) 5-Group Hierarchical Settings Menu (Root view)
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_MENU;
    vm.menu_group = UI_MENU_GRP_ROOT;
    vm.menu_cursor = 1U; // Highlight 2. FM / RDS
    if (dump_scene(out_dir, "05_menu_groups_root", &vm, 4000U, fb) != 0) {
        free(fb);
        return 1;
    }

    // 6) Hierarchical Submenu (SETTINGS > TUNER/MODE) showing No-Mute & Fixed Squelch
    init_common_vm(&vm, &presets);
    vm.view = UI_VIEW_MENU;
    vm.menu_group = UI_MENU_GRP_TUNER;
    vm.menu_cursor = 4U; // Highlight Fixed Squelch
    vm.radio.demod = UI_DEMOD_WFM;
    vm.radio.no_mute_tuning = true;
    vm.radio.squelch_db = 28;
    vm.radio.fixed_squelch = true;
    if (dump_scene(out_dir, "06_menu_tuner_sub", &vm, 5000U, fb) != 0) {
        free(fb);
        return 1;
    }

    free(fb);
    return 0;
}
