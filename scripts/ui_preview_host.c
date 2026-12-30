// Host-side zero-hardware pixel preview renderer for the 320x240 UI profile (Batch 3).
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
        { 3, UI_BAND_OIRT,  68480U, "RADIO 1",   "7012" },
        { 4, UI_BAND_FM,    94600U, "TRAFFIC",   "D302" },
        { 5, UI_BAND_SW,     9550U, "CNR-1 SW",  ""     },
        { 6, UI_BAND_AIR,  118400U, "TWR 118.4", ""     },
        { 7, UI_BAND_MW,     1008U, "CRI AM",    ""     },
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
    vm->radio.time_hour = 22;
    vm->radio.time_minute = 30;
    strncpy(vm->radio.rtc_chip, "DS3231", sizeof(vm->radio.rtc_chip) - 1U);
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

    // 1) RDS Stats + Block Error Histogram + Raw Group 2A Hex/ASCII Popup
    init_common_vm(vm, &presets);
    vm->view = UI_VIEW_RDS_STATS;
    vm->rds_stats.total_groups = 1482U;
    vm->rds_stats.group_counts[0] = 612U;   // 0A
    vm->rds_stats.group_counts[2] = 48U;    // 1A
    vm->rds_stats.group_counts[4] = 394U;   // 2A
    vm->rds_stats.group_counts[6] = 22U;    // 3A
    vm->rds_stats.group_counts[8] = 6U;     // 4A
    vm->rds_stats.group_counts[20] = 18U;   // 10A
    vm->rds_stats.group_counts[28] = 196U;  // 14A
    vm->rds_stats.group_counts[29] = 14U;   // 14B
    vm->rds_stats.group_counts[30] = 172U;  // 15A Long PS
    vm->rds_stats.block_total[0] = 1482U;
    vm->rds_stats.block_err_bins[0][0] = 1420U;
    vm->rds_stats.block_err_bins[0][1] = 42U;
    vm->rds_stats.block_err_bins[0][2] = 14U;
    vm->rds_stats.block_err_bins[0][3] = 6U;
    vm->rds_stats.block_total[1] = 1482U;
    vm->rds_stats.block_err_bins[1][0] = 1340U;
    vm->rds_stats.block_err_bins[1][1] = 96U;
    vm->rds_stats.block_err_bins[1][2] = 32U;
    vm->rds_stats.block_err_bins[1][3] = 14U;
    vm->rds_stats.block_total[2] = 1482U;
    vm->rds_stats.block_err_bins[2][0] = 1260U;
    vm->rds_stats.block_err_bins[2][1] = 124U;
    vm->rds_stats.block_err_bins[2][2] = 66U;
    vm->rds_stats.block_err_bins[2][3] = 32U;
    vm->rds_stats.block_total[3] = 1482U;
    vm->rds_stats.block_err_bins[3][0] = 1190U;
    vm->rds_stats.block_err_bins[3][1] = 152U;
    vm->rds_stats.block_err_bins[3][2] = 88U;
    vm->rds_stats.block_err_bins[3][3] = 52U;
    vm->rds_stats_cursor = 4U; // 2A selected
    vm->rds_stats.last_frame[4].valid = true;
    vm->rds_stats.last_frame[4].block_a = 0xD3A1U;
    vm->rds_stats.last_frame[4].block_b = 0x2084U;
    vm->rds_stats.last_frame[4].block_c = 0x5744U; // "WD"
    vm->rds_stats.last_frame[4].block_d = 0x5232U; // "R2"
    vm->rds_stats.last_frame[4].dec_error = 0x0400U; // Block C small corr (1)
    vm->rds_raw_popup = true;
    if (dump_scene(out_dir, "01_rds_stats_raw_popup", vm, 1500U, fb) != 0) {
        free(vm);
        free(fb);
        return 1;
    }

    // 2) RDS AF Method B Frequency List (with frozen home, regional [R], and audition highlight)
    init_common_vm(vm, &presets);
    vm->view = UI_VIEW_AF_LIST;
    vm->af_view.frozen = true;
    vm->af_view.origin_band = UI_BAND_FM;
    vm->af_view.origin_freq_khz = 98500U;
    strncpy(vm->af_view.origin_pi, "D3A1", sizeof(vm->af_view.origin_pi) - 1U);
    strncpy(vm->af_view.origin_ps, "WDR 2", sizeof(vm->af_view.origin_ps) - 1U);
    vm->af_view.method_b = true;
    const uint32_t af_demo[] = {
        87800U, 88600U, 91800U, 93200U, 94100U, 95700U, 99200U,
        100400U, 100800U, 101000U, 102100U, 103300U, 104700U, 106700U,
    };
    const bool af_reg[] = {
        false, true, false, false, true, false, false,
        false, true, false, false, true, false, false,
    };
    vm->af_view.count = (uint8_t)(sizeof(af_demo) / sizeof(af_demo[0]));
    for (uint8_t i = 0U; i < vm->af_view.count; i++) {
        vm->af_view.freqs_khz[i] = af_demo[i];
        vm->af_view.is_regional[i] = af_reg[i];
    }
    vm->af_view.cursor = 4U;         // 94.10 MHz [R] selected
    vm->af_view.audition_khz = 99200U; // Auditioning 99.20 MHz
    if (dump_scene(out_dir, "02_rds_af_list", vm, 2000U, fb) != 0) {
        free(vm);
        free(fb);
        return 1;
    }

    // 3) RDS EON Linked Networks + Active TA Auto-Switch 10s Countdown Banner
    init_common_vm(vm, &presets);
    vm->view = UI_VIEW_EON_LIST;
    vm->radio.eon_ta_enabled = true;
    vm->radio.eon_ta_switched = true;
    vm->radio.eon_ta_origin_khz = 98500U;
    vm->radio.eon_ta_target_khz = 94600U;
    vm->radio.eon_ta_target_pi = 0xD302U;
    vm->radio.eon_ta_rem_sec = 7U;
    vm->radio.rds_eon_count = 5U;
    const struct {
        uint16_t pi;
        const char *pi_hex;
        const char *ps;
        uint32_t freq;
        uint8_t pty;
        bool tp;
        bool ta;
    } eon_demo[5] = {
        { 0xD302U, "D302", "WDR 4",    94600U,  1, true,  true  },
        { 0xD391U, "D391", "1LIVE",   106700U, 10, true,  false },
        { 0xD393U, "D393", "WDR 3",    95100U, 14, true,  false },
        { 0xD395U, "D395", "WDR 5",    88800U,  3, true,  false },
        { 0xD396U, "D396", "COSMO",   103300U,  7, false, false },
    };
    for (uint8_t i = 0U; i < 5U; i++) {
        vm->radio.rds_eon[i].pi = eon_demo[i].pi;
        strncpy(vm->radio.rds_eon[i].pi_hex, eon_demo[i].pi_hex, 5U);
        strncpy(vm->radio.rds_eon[i].ps, eon_demo[i].ps, 16U);
        vm->radio.rds_eon[i].mapped_freq_khz = eon_demo[i].freq;
        vm->radio.rds_eon[i].pty = eon_demo[i].pty;
        vm->radio.rds_eon[i].has_pty = true;
        vm->radio.rds_eon[i].tp = eon_demo[i].tp;
        vm->radio.rds_eon[i].ta = eon_demo[i].ta;
    }
    vm->eon_cursor = 0U;
    if (dump_scene(out_dir, "03_rds_eon_ta_hold", vm, 3000U, fb) != 0) {
        free(vm);
        free(fb);
        return 1;
    }

    // 4) OIRT Polar Stereo Locked Main Screen + Group 15A Long PS (32B) + Raw RT + FMSI
    init_common_vm(vm, &presets);
    vm->view = UI_VIEW_MAIN;
    vm->radio.band = UI_BAND_OIRT;
    vm->radio.demod = UI_DEMOD_WFM;
    vm->radio.freq_khz = 68480U;
    vm->radio.freq_hz = 68480000U;
    vm->radio.polar_mode = UI_POLAR_STEREO;
    vm->radio.polar_active = true;
    vm->radio.polar_locked = true;
    vm->radio.fmsi_supported = true;
    vm->radio.fmsi_unlocked = true;
    vm->radio.fmsi_enabled = true;
    vm->radio.long_ps_mode = UI_LONG_PS_PREFER;
    vm->radio.raw_rt_enabled = true;
    vm->radio.rds_synced = true;
    vm->radio.rds_has_pi = true;
    vm->radio.rds_has_ps = true;
    vm->radio.rds_has_long_ps = true;
    vm->radio.rds_has_rt = true;
    vm->radio.rds_has_pty = true;
    vm->radio.rds_has_ms = true;
    vm->radio.rds_has_ecc = true;
    vm->radio.rds_ecc = 0xE0U;
    strncpy(vm->radio.rds_pi, "7012", sizeof(vm->radio.rds_pi) - 1U);
    strncpy(vm->radio.rds_ps, "RADIO 1", sizeof(vm->radio.rds_ps) - 1U);
    strncpy(vm->radio.rds_long_ps, "OIRT Polar Stereo 31.25kHz",
            sizeof(vm->radio.rds_long_ps) - 1U);
    strncpy(vm->radio.rds_rt, "OIRT Polar Stereo 68.48 MHz", sizeof(vm->radio.rds_rt) - 1U);
    strncpy(vm->radio.rds_rt_raw, "OIRT Polar Stereo<0B>68.48 MHz<0D>",
            sizeof(vm->radio.rds_rt_raw) - 1U);
    vm->radio.rds_pty = 14; // Classics
    vm->radio.rds_tp = true;
    vm->radio.rds_ms = true;
    vm->radio.rds_af_count = 6;
    vm->radio.level_db10 = 548;
    vm->radio.snr_db = 31;
    vm->radio.wam_pct = 9;
    vm->radio.usn_pct = 7;
    vm->radio.deviation_khz10 = 504;
    ui_presenter_update_peak(vm, 4000U);
    if (dump_scene(out_dir, "04_fm_longps_oirt_polar", vm, 4000U, fb) != 0) {
        free(vm);
        free(fb);
        return 1;
    }

    // 5) PI Squelch Memory Presets View (showing [PI] badges & active PI-SQL gate)
    init_common_vm(vm, &presets);
    vm->view = UI_VIEW_PRESETS;
    vm->preset_cursor = 1U;
    vm->radio.pi_squelch_enabled = true;
    strncpy(vm->radio.pi_squelch_target, "D3A1", sizeof(vm->radio.pi_squelch_target) - 1U);
    if (dump_scene(out_dir, "05_presets_pi_squelch", vm, 5000U, fb) != 0) {
        free(vm);
        free(fb);
        return 1;
    }

    // 6) Device > About Chip & Firmware Info Page (TEA685x / V205 / FMSI Unlocked / RTC)
    init_common_vm(vm, &presets);
    vm->view = UI_VIEW_ABOUT;
    strncpy(vm->about.chip_name, "TEA685x", sizeof(vm->about.chip_name) - 1U);
    vm->about.chip_model_id = 0x0001U;
    vm->about.active_dev_id = 0x0009U;
    vm->about.patch_version = 205U;
    vm->about.supports_fmsi = true;
    vm->about.fmsi_unlocked = true;
    vm->about.fmsi_enabled = true;
    strncpy(vm->about.rtc_chip, "DS3231", sizeof(vm->about.rtc_chip) - 1U);
    strncpy(vm->about.board_id, "dp666", sizeof(vm->about.board_id) - 1U);
    strncpy(vm->about.fw_version, "v0.1.0-preview", sizeof(vm->about.fw_version) - 1U);
    strncpy(vm->about.fw_commit, "batch3", sizeof(vm->about.fw_commit) - 1U);
    strncpy(vm->about.xtal_name, "9.216 MHz", sizeof(vm->about.xtal_name) - 1U);
    if (dump_scene(out_dir, "06_device_about_chip", vm, 6000U, fb) != 0) {
        free(vm);
        free(fb);
        return 1;
    }

    free(vm);
    free(fb);
    return 0;
}
