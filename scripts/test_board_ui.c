// Host-side unit tests for multi-board BSP config, PE5PVB/DP-666 input state
// machines (rotary, buttons, PCA9555 keypad), battery curve, UI storage rules,
// Layer 3 ui_presenter (volume, auto-sleep/wake, direct digit frequency entry),
// Layer 4 320x240 band-buffered layout rendering, and RDS MS/AF decoding.
//
// Build & run:
//   cc -Wall -Wextra -Werror -O2 -Imain -Imain/ui -Icomponents/tuner_frontend \
//      scripts/test_board_ui.c main/ui/ui_input_logic.c main/ui/ui_gfx.c \
//      main/ui/ui_storage.c main/ui/ui_presenter.c main/ui/ui_layout_320x240.c \
//      components/tuner_frontend/rds_decoder.c -o /tmp/test_board_ui && /tmp/test_board_ui

#include "board_config.h"
#include "rds_decoder.h"
#include "ui_action.h"
#include "ui_gfx.h"
#include "ui_input_logic.h"
#include "ui_layout.h"
#include "ui_presenter.h"
#include "ui_storage.h"
#include <stdio.h>
#include <string.h>

static int s_tests_passed = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

typedef struct {
    uint32_t last_freq_khz;
    uint8_t last_band;
    uint8_t volume_pct;
    bool muted;
    int sleep_calls;
    int wake_calls;
    uint8_t last_wake_bl;
    int save_cfg_calls;
} mock_be_t;

static bool mock_tune(void *ctx, uint8_t band, uint32_t freq_khz)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_band = band;
    m->last_freq_khz = freq_khz;
    return true;
}

static bool mock_switch_band(void *ctx, uint8_t band)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_band = band;
    return true;
}

static bool mock_set_vol(void *ctx, uint8_t vol)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->volume_pct = vol;
    return true;
}

static bool mock_set_mute(void *ctx, bool muted)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->muted = muted;
    return true;
}

static bool mock_save_cfg(void *ctx, const ui_display_cfg_t *cfg)
{
    (void)cfg;
    mock_be_t *m = (mock_be_t *)ctx;
    m->save_cfg_calls++;
    return true;
}

static void mock_sleep(void *ctx)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->sleep_calls++;
}

static void mock_wake(void *ctx, uint8_t pct)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->wake_calls++;
    m->last_wake_bl = pct;
}

static int test_board_bsp_defaults(void)
{
    board_bsp_info_t info = board_bsp_get_info();
    CHECK(info.id != NULL && info.id[0] != '\0');
    CHECK(info.name != NULL && info.name[0] != '\0');
    CHECK(info.mcu != NULL && info.mcu[0] != '\0');
    CHECK(BOARD_UI_LCD_WIDTH == 320);
    CHECK(BOARD_UI_LCD_HEIGHT == 240);
    CHECK(BOARD_UI_TFT_MOSI_PIN == 23);
    CHECK(BOARD_UI_TFT_SCLK_PIN == 18);
    CHECK(BOARD_UI_TFT_CS_PIN == 5);
    CHECK(BOARD_UI_TFT_DC_PIN == 17);
    CHECK(BOARD_UI_TFT_RST_PIN == 16);
    CHECK(BOARD_UI_TFT_BL_PIN == 2);
    CHECK(BOARD_UI_ROT_A_PIN == 34);
    CHECK(BOARD_UI_ROT_B_PIN == 36);
    CHECK(BOARD_UI_ROT_SW_PIN == 39);
    CHECK(BOARD_UI_BTN_BAND_PIN == 4);
    CHECK(BOARD_UI_BTN_BW_PIN == 25);
    CHECK(BOARD_UI_BTN_MODE_PIN == 26);
    CHECK(BOARD_UI_BAT_ADC_PIN == 13);
    s_tests_passed++;
    return 0;
}

static int test_rotary_encoder_sm(void)
{
    ui_rotary_sm_t sm;
    ui_rotary_sm_init(&sm, 0x00);

    CHECK(ui_rotary_sm_step(&sm, 0x02) == 0);
    CHECK(ui_rotary_sm_step(&sm, 0x03) == 0);
    CHECK(ui_rotary_sm_step(&sm, 0x01) == 0);
    CHECK(ui_rotary_sm_step(&sm, 0x00) == +1);

    // Bounce produces zero detents
    CHECK(ui_rotary_sm_step(&sm, 0x02) == 0);
    CHECK(ui_rotary_sm_step(&sm, 0x00) == 0);
    CHECK(sm.quarter_accum == 0);

    // Invalid jump ignored
    CHECK(ui_rotary_sm_step(&sm, 0x03) == 0);

    ui_rotary_sm_init(&sm, 0x03);
    CHECK(ui_rotary_sm_step(&sm, 0x02) == 0);
    CHECK(ui_rotary_sm_step(&sm, 0x00) == 0);
    CHECK(ui_rotary_sm_step(&sm, 0x01) == 0);
    CHECK(ui_rotary_sm_step(&sm, 0x03) == -1);

    CHECK(ui_rotary_sm_accelerate(&sm, +1, 1000) == +1);
    CHECK(ui_rotary_sm_accelerate(&sm, +1, 1200) == +1);
    CHECK(ui_rotary_sm_accelerate(&sm, +1, 1260) == +2);
    CHECK(ui_rotary_sm_accelerate(&sm, -1, 1280) == -5);
    s_tests_passed++;
    return 0;
}

static int test_button_sm(void)
{
    ui_button_sm_t btn;
    ui_button_sm_init(&btn);

    CHECK(ui_button_sm_update(&btn, true, 100) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, false, 115) == UI_BTN_EVENT_NONE);

    CHECK(ui_button_sm_update(&btn, true, 200) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, true, 230) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, false, 350) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, false, 380) == UI_BTN_EVENT_SHORT);

    CHECK(ui_button_sm_update(&btn, true, 1000) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, true, 1030) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, true, 1600) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, true, 1700) == UI_BTN_EVENT_LONG);
    CHECK(ui_button_sm_update(&btn, false, 2000) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, false, 2040) == UI_BTN_EVENT_NONE);

    s_tests_passed++;
    return 0;
}

static int test_pca9555_dp666_keypad(void)
{
    ui_pca9555_sm_t sm;
    ui_pca9555_sm_init(&sm);

    // Mixed rest level (some pins high, some low — real DP-666 hardware quirk)
    const uint16_t rest = 0xAA55;
    CHECK(ui_pca9555_sm_update(&sm, rest, 10) == UI_ACT_NONE);

    // Press bit 6 ('9'): single sample glitch ignored, second identical sample confirms
    uint16_t press_9 = (uint16_t)(rest ^ (1U << 6));
    CHECK(ui_pca9555_sm_update(&sm, press_9, 35) == UI_ACT_NONE);
    CHECK(ui_pca9555_sm_update(&sm, press_9, 60) == UI_ACT_DIGIT_9);
    // Holding still must not re-fire
    CHECK(ui_pca9555_sm_update(&sm, press_9, 85) == UI_ACT_NONE);
    // Release
    CHECK(ui_pca9555_sm_update(&sm, rest, 110) == UI_ACT_NONE);
    CHECK(ui_pca9555_sm_update(&sm, rest, 135) == UI_ACT_NONE);

    // Press bit 7 (ENTER)
    uint16_t press_ent = (uint16_t)(rest ^ (1U << 7));
    CHECK(ui_pca9555_sm_update(&sm, press_ent, 160) == UI_ACT_NONE);
    CHECK(ui_pca9555_sm_update(&sm, press_ent, 185) == UI_ACT_DIRECT_FREQ_ENTER);
    CHECK(ui_pca9555_sm_update(&sm, rest, 210) == UI_ACT_NONE);
    CHECK(ui_pca9555_sm_update(&sm, rest, 235) == UI_ACT_NONE);

    // Press bit 11 ('1')
    uint16_t press_1 = (uint16_t)(rest ^ (1U << 11));
    CHECK(ui_pca9555_sm_update(&sm, press_1, 260) == UI_ACT_NONE);
    CHECK(ui_pca9555_sm_update(&sm, press_1, 285) == UI_ACT_DIGIT_1);
    CHECK(ui_pca9555_sm_update(&sm, rest, 310) == UI_ACT_NONE);
    CHECK(ui_pca9555_sm_update(&sm, rest, 335) == UI_ACT_NONE);

    // P2 (bit 2, DX/Backspace) debounced press + release click
    uint16_t press_p2 = (uint16_t)(rest ^ (1U << 2));
    CHECK(ui_pca9555_sm_update(&sm, rest, 400) == UI_ACT_NONE);
    CHECK(ui_pca9555_sm_update(&sm, rest, 430) == UI_ACT_NONE);
    CHECK(ui_pca9555_sm_update(&sm, press_p2, 460) == UI_ACT_NONE);
    CHECK(ui_pca9555_sm_update(&sm, press_p2, 490) == UI_ACT_NONE);
    CHECK(ui_pca9555_sm_update(&sm, rest, 520) == UI_ACT_NONE);
    CHECK(ui_pca9555_sm_update(&sm, rest, 550) == UI_ACT_DIRECT_FREQ_BACKSPACE);

    // Unconnected P12..P15 ignored
    uint16_t press_nc = (uint16_t)(rest ^ (1U << 14));
    CHECK(ui_pca9555_sm_update(&sm, press_nc, 600) == UI_ACT_NONE);
    CHECK(ui_pca9555_sm_update(&sm, press_nc, 625) == UI_ACT_NONE);

    s_tests_passed++;
    return 0;
}

static int test_battery_filter(void)
{
    CHECK(ui_battery_mv_to_percent(2900) == 0);
    CHECK(ui_battery_mv_to_percent(3000) == 0);
    CHECK(ui_battery_mv_to_percent(3780) == 50);
    CHECK(ui_battery_mv_to_percent(4200) == 100);
    CHECK(ui_battery_mv_to_percent(4350) == 100);

    ui_battery_filter_t flt;
    ui_battery_filter_init(&flt);

    ui_battery_filter_push_adc_mv(&flt, 100, 2, 1);
    CHECK(!flt.valid);

    ui_battery_filter_push_adc_mv(&flt, 1950, 2, 1);
    ui_battery_filter_push_adc_mv(&flt, 1970, 2, 1);
    ui_battery_filter_push_adc_mv(&flt, 1960, 2, 1);
    ui_battery_filter_push_adc_mv(&flt, 1960, 2, 1);
    CHECK(flt.valid);
    CHECK(flt.filtered_mv == 3920);
    CHECK(flt.percent == 75);

    s_tests_passed++;
    return 0;
}

static int test_ui_storage_rules(void)
{
    ui_display_cfg_t cfg;
    ui_storage_default_cfg(&cfg);
    CHECK(cfg.version == UI_STORAGE_VERSION);
    CHECK(cfg.backlight_pct == UI_BACKLIGHT_DEFAULT_PCT);
    CHECK(cfg.sleep_timeout_idx == 0U);
    CHECK(ui_storage_sleep_timeout_sec(0) == 0U);
    CHECK(ui_storage_sleep_timeout_sec(1) == 30U);
    CHECK(ui_storage_sleep_timeout_sec(2) == 60U);
    CHECK(ui_storage_sleep_timeout_sec(3) == 300U);
    CHECK(ui_storage_fm_step_khz(cfg.fm_step_idx) == 100U);
    CHECK(ui_storage_am_step_khz(cfg.am_step_idx) == 9U);

    cfg.version = 99;
    cfg.backlight_pct = 1;
    cfg.rotation = 99;
    cfg.sleep_timeout_idx = 99;
    ui_storage_sanitize_cfg(&cfg);
    CHECK(cfg.version == UI_STORAGE_VERSION);
    CHECK(cfg.backlight_pct == UI_BACKLIGHT_DEFAULT_PCT);
    CHECK(cfg.sleep_timeout_idx == 0U);

    cfg.backlight_pct = 0;
    cfg.rotation = 7;
    cfg.fm_step_idx = 20;
    cfg.sleep_timeout_idx = 9;
    ui_storage_sanitize_cfg(&cfg);
    CHECK(cfg.backlight_pct == UI_BACKLIGHT_DEFAULT_PCT);
    CHECK(cfg.fm_step_idx == 2);
    CHECK(cfg.sleep_timeout_idx == 0U);

    ui_preset_t p = { .freq_khz = 101100, .band = 0, .label = "FM101" };
    CHECK(ui_storage_preset_is_valid(&p));
    p.freq_khz = 0;
    CHECK(!ui_storage_preset_is_valid(&p));
    p.freq_khz = 999999;
    CHECK(!ui_storage_preset_is_valid(&p));

    s_tests_passed++;
    return 0;
}

static int test_direct_freq_parser(void)
{
    uint32_t khz = 0;
    // FM (band 0: 65..108 MHz)
    CHECK(ui_direct_freq_parse(0, "985", &khz) && khz == 98500U);
    CHECK(ui_direct_freq_parse(0, "1039", &khz) && khz == 103900U);
    CHECK(ui_direct_freq_parse(0, "10110", &khz) && khz == 101100U);
    CHECK(ui_direct_freq_parse(0, "98", &khz) && khz == 98000U);
    CHECK(ui_direct_freq_parse(0, "8750", &khz) && khz == 87500U);
    CHECK(!ui_direct_freq_parse(0, "500", &khz));   // 50.0 MHz out of FM band
    CHECK(!ui_direct_freq_parse(0, "1150", &khz));  // 115.0 MHz out of FM band
    CHECK(!ui_direct_freq_parse(0, "0", &khz));

    // MW (band 2: 520..1720 kHz) & SW (band 3: 1700..27000 kHz)
    CHECK(ui_direct_freq_parse(2, "1008", &khz) && khz == 1008U);
    CHECK(!ui_direct_freq_parse(2, "200", &khz));
    CHECK(ui_direct_freq_parse(3, "7205", &khz) && khz == 7205U);
    CHECK(!ui_direct_freq_parse(3, "35000", &khz));

    s_tests_passed++;
    return 0;
}

static int test_presenter_sleep_volume_and_digits(void)
{
    mock_be_t mock = { .volume_pct = 50U, .last_freq_khz = 87500U };
    ui_radio_backend_t be = {
        .ctx = &mock,
        .tune_freq = mock_tune,
        .switch_band = mock_switch_band,
        .set_volume = mock_set_vol,
        .set_mute = mock_set_mute,
        .save_cfg = mock_save_cfg,
        .display_sleep = mock_sleep,
        .display_wake = mock_wake,
    };

    ui_display_cfg_t cfg;
    ui_storage_default_cfg(&cfg);
    cfg.sleep_timeout_idx = 1U; // 30s
    cfg.backlight_pct = 75U;

    ui_vm_t vm;
    ui_presenter_init(&vm, &cfg, NULL, 1000U);
    vm.radio.band = 0U;
    vm.radio.freq_khz = 87500U;
    vm.radio.volume_pct = 50U;

    // 1. Auto-sleep triggers after 30s idle
    ui_presenter_tick(&vm, &be, 25000U);
    CHECK(!vm.sleeping && mock.sleep_calls == 0);
    ui_presenter_tick(&vm, &be, 31000U);
    CHECK(vm.sleeping && mock.sleep_calls == 1);

    // 2. First rotary turn while asleep ONLY wakes display, does NOT retune!
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, 32000U);
    CHECK(!vm.sleeping && mock.wake_calls == 1 && mock.last_wake_bl == 75U);
    CHECK(vm.radio.freq_khz == 87500U && mock.last_freq_khz == 87500U);

    // 3. Second turn while awake tunes by FM step (100 kHz)
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, 32100U);
    CHECK(vm.radio.freq_khz == 87600U && mock.last_freq_khz == 87600U);

    // 4. Quick volume mode: rotary adjusts volume instead of tuning, then auto-exits
    ui_presenter_handle_action(&vm, &be, UI_ACT_VOL_MODE_TOGGLE, 0, 32200U);
    CHECK(vm.vol_adjust_mode);
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, 32300U);
    CHECK(vm.radio.volume_pct == 55U && mock.volume_pct == 55U);
    CHECK(vm.radio.freq_khz == 87600U);
    ui_presenter_tick(&vm, &be, 36000U);
    CHECK(!vm.vol_adjust_mode);

    // 5. Global mute toggle
    ui_presenter_handle_action(&vm, &be, UI_ACT_MUTE_TOGGLE, 0, 36100U);
    CHECK(vm.radio.muted && mock.muted);

    // 6. Direct numeric frequency entry: 1 -> 0 -> 3 -> 9 -> Backspace -> 9 -> Enter => 103.90 MHz
    ui_presenter_handle_action(&vm, &be, UI_ACT_DIGIT_1, 0, 36200U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_DIGIT_0, 0, 36300U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_DIGIT_3, 0, 36400U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_DIGIT_8, 0, 36500U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_DIRECT_FREQ_BACKSPACE, 0, 36600U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_DIGIT_9, 0, 36700U);
    CHECK(vm.direct.active && strcmp(vm.direct.digits, "1039") == 0);
    CHECK(vm.direct.preview_valid && vm.direct.preview_khz == 103900U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_DIRECT_FREQ_ENTER, 0, 36800U);
    CHECK(!vm.direct.active);
    CHECK(vm.radio.freq_khz == 103900U && mock.last_freq_khz == 103900U);

    s_tests_passed++;
    return 0;
}

static int test_gfx_and_layout_320x240(void)
{
    static uint16_t band[2][UI_GFX_SCREEN_W * UI_GFX_BAND_H];
    ui_gfx_t g;

    CHECK(UI_GFX_BAND_H == 20);

    // Render all 4 views across all 12 bands (240 / 20) to verify zero OOB & non-blank output
    ui_vm_t vm;
    ui_presenter_init(&vm, NULL, NULL, 100U);
    vm.radio.band = 0U;
    vm.radio.freq_khz = 101100U;
    vm.radio.level_db10 = 542;
    vm.radio.rds_synced = true;
    vm.radio.rds_has_pi = true;
    strcpy(vm.radio.rds_pi, "1234");
    vm.radio.rds_has_ps = true;
    strcpy(vm.radio.rds_ps, "TEST FM");
    vm.sweep.total_points = 100U;
    vm.sweep.start_khz = 87500U;
    vm.sweep.step_khz = 200U;
    vm.spec_cursor_idx = 500U; // Deliberately out-of-range to test render clamp

    const ui_view_t views[4] = { UI_VIEW_MAIN, UI_VIEW_PRESETS, UI_VIEW_SPECTRUM, UI_VIEW_MENU };
    for (int v = 0; v < 4; v++) {
        vm.view = views[v];
        size_t non_bg = 0;
        uint8_t bidx = 0;
        for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
            ui_gfx_begin_band(&g, band[bidx], UI_GFX_SCREEN_W, y, UI_GFX_BAND_H);
            ui_layout_render_band(&vm, &g, 200U);
            for (size_t i = 0; i < (size_t)(UI_GFX_SCREEN_W * UI_GFX_BAND_H); i++) {
                if (band[bidx][i] != UI_COL_BG) non_bg++;
            }
            bidx ^= 1U;
        }
        CHECK(non_bg > 5000U);
    }

    // Also render Main view with Direct Frequency Entry overlay active
    vm.view = UI_VIEW_MAIN;
    vm.direct.active = true;
    strcpy(vm.direct.digits, "985");
    vm.direct.len = 3;
    vm.direct.preview_valid = true;
    vm.direct.preview_khz = 98500U;
    ui_gfx_begin_band(&g, band[0], UI_GFX_SCREEN_W, 40, UI_GFX_BAND_H);
    ui_layout_render_band(&vm, &g, 200U);
    size_t lit = 0;
    for (size_t i = 0; i < (size_t)(UI_GFX_SCREEN_W * UI_GFX_BAND_H); i++) {
        if (band[0][i] == UI_COL_FREQ || band[0][i] == UI_COL_GREEN) lit++;
    }
    CHECK(lit > 50U);

    s_tests_passed++;
    return 0;
}

static int test_rds_ms_and_af_count(void)
{
    tuner_rds_decoder_t dec;
    tuner_rds_decoder_reset(&dec);

    tef_rds_raw_t raw = {
        .status = (1U << 15) | (1U << 9),
        .block_a = 0x1234,
        .block_b = (uint16_t)((1U << 10) | (10U << 5) | (1U << 4) | (1U << 3) | 0U),
        .block_c = (uint16_t)((25U << 8) | 135U),
        .block_d = (uint16_t)(('T' << 8) | 'E'),
        .dec_error = 0,
    };
    tuner_rds_decoder_process(&dec, &raw);

    raw.block_b = (uint16_t)((1U << 10) | (10U << 5) | (0U << 4) | (0U << 3) | 1U);
    raw.block_c = (uint16_t)((135U << 8) | 204U);
    raw.block_d = (uint16_t)(('F' << 8) | ' ');
    tuner_rds_decoder_process(&dec, &raw);

    raw.block_b = (uint16_t)((1U << 10) | (10U << 5) | (0U << 4) | (0U << 3) | 2U);
    raw.block_c = (uint16_t)((226U << 8) | 0U);
    raw.block_d = (uint16_t)(('F' << 8) | 'M');
    tuner_rds_decoder_process(&dec, &raw);

    tuner_rds_state_t st;
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.synced);
    CHECK(st.has_pi && strcmp(st.pi, "1234") == 0);
    CHECK(st.has_tp && st.tp);
    CHECK(st.has_ms && !st.ms);
    CHECK(st.af_count == 3U);

    s_tests_passed++;
    return 0;
}

static int test_tick_wraparound_safety(void)
{
    mock_be_t mock = { .volume_pct = 40U };
    ui_radio_backend_t be = {
        .ctx = &mock,
        .set_volume = mock_set_vol,
    };

    ui_vm_t vm;
    const uint32_t t0 = UINT32_MAX - 500U;
    ui_presenter_init(&vm, NULL, NULL, t0);
    vm.radio.volume_pct = 40U;

    // Enter quick-volume mode 500 ms before 32-bit wrap:
    // toast_until_ms wraps to ~999, vol_mode_until_ms wraps to ~2999.
    ui_presenter_handle_action(&vm, &be, UI_ACT_VOL_MODE_TOGGLE, 0, t0);
    CHECK(vm.vol_adjust_mode);
    CHECK(vm.toast[0] != '\0');
    CHECK(ui_time_before(t0, vm.toast_until_ms));
    CHECK(!ui_time_reached(t0, vm.vol_mode_until_ms));

    // 20 ms later (still before wrap): neither toast nor vol_adjust_mode may expire
    ui_presenter_tick(&vm, &be, t0 + 20U);
    CHECK(vm.vol_adjust_mode);
    CHECK(vm.toast[0] != '\0');
    CHECK(ui_time_before(t0 + 20U, vm.toast_until_ms));

    // 700 ms later (now wrapped past 0 to ~199): still active
    uint32_t t_wrapped_active = t0 + 700U;
    CHECK(t_wrapped_active < t0);
    ui_presenter_tick(&vm, &be, t_wrapped_active);
    CHECK(vm.vol_adjust_mode);
    CHECK(vm.toast[0] != '\0');
    CHECK(ui_time_before(t_wrapped_active, vm.toast_until_ms));

    // 1600 ms after t0: toast (1500 ms) must expire and clear; vol mode (3500 ms) still active
    ui_presenter_tick(&vm, &be, t0 + 1600U);
    CHECK(vm.toast[0] == '\0');
    CHECK(vm.vol_adjust_mode);

    // 3600 ms after t0: vol_adjust_mode must expire cleanly
    ui_presenter_tick(&vm, &be, t0 + 3600U);
    CHECK(!vm.vol_adjust_mode);

    s_tests_passed++;
    return 0;
}

static int test_clock_and_rtc_menu(void)
{
    static uint16_t band_unset[UI_GFX_SCREEN_W * UI_GFX_BAND_H];
    static uint16_t band_synced[UI_GFX_SCREEN_W * UI_GFX_BAND_H];
    ui_gfx_t g;

    ui_vm_t vm;
    ui_presenter_init(&vm, NULL, NULL, 100U);
    vm.view = UI_VIEW_MAIN;
    vm.radio.time_valid = false;
    strcpy(vm.radio.rtc_chip, "None");

    // Top bar with unset clock renders "--:--" (never 1970)
    ui_gfx_begin_band(&g, band_unset, UI_GFX_SCREEN_W, 0, UI_GFX_BAND_H);
    ui_layout_render_band(&vm, &g, 200U);

    // Top bar with synced UTC clock (14:28) must differ in the clock badge region (x: 200..238)
    vm.radio.time_valid = true;
    vm.radio.time_hour = 14U;
    vm.radio.time_minute = 28U;
    strcpy(vm.radio.rtc_chip, "RX8010SJ");
    ui_gfx_begin_band(&g, band_synced, UI_GFX_SCREEN_W, 0, UI_GFX_BAND_H);
    ui_layout_render_band(&vm, &g, 200U);

    size_t clk_diff = 0;
    for (int y = 4; y < 20; y++) {
        for (int x = 200; x < 238; x++) {
            if (band_unset[y * UI_GFX_SCREEN_W + x] != band_synced[y * UI_GFX_SCREEN_W + x]) {
                clk_diff++;
            }
        }
    }
    CHECK(clk_diff > 20U);

    // Menu confirm on UI_MENU_RTC_INFO surfaces detected chip name & time in toast
    vm.view = UI_VIEW_MENU;
    vm.menu_cursor = UI_MENU_RTC_INFO;
    ui_presenter_handle_action(&vm, NULL, UI_ACT_CONFIRM, 0, 500U);
    CHECK(strstr(vm.toast, "RX8010SJ") != NULL);
    CHECK(strstr(vm.toast, "14:28") != NULL);

    // Unsynced state toast reports chip without bogus 1970 year
    vm.radio.time_valid = false;
    strcpy(vm.radio.rtc_chip, "PCF8563");
    ui_presenter_handle_action(&vm, NULL, UI_ACT_CONFIRM, 0, 600U);
    CHECK(strstr(vm.toast, "PCF8563") != NULL);
    CHECK(strstr(vm.toast, "unsynced") != NULL);
    CHECK(strstr(vm.toast, "1970") == NULL);

    // Menu view scrolls cleanly to UI_MENU_RTC_INFO and renders non-blank
    size_t menu_lit = 0;
    for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
        ui_gfx_begin_band(&g, band_synced, UI_GFX_SCREEN_W, y, UI_GFX_BAND_H);
        ui_layout_render_band(&vm, &g, 650U);
        for (size_t i = 0; i < (size_t)(UI_GFX_SCREEN_W * UI_GFX_BAND_H); i++) {
            if (band_synced[i] != UI_COL_BG) menu_lit++;
        }
    }
    CHECK(menu_lit > 5000U);

    s_tests_passed++;
    return 0;
}

static int test_dx_polish_features(void)
{
    // 1) S-Meter 1.5s peak hold, smooth decay, retune reset & 32-bit wrap safety
    ui_vm_t vm;
    ui_presenter_init(&vm, NULL, NULL, 100U);
    vm.radio.band = 0;
    vm.radio.freq_khz = 103900U;
    vm.radio.level_db10 = 680;
    uint32_t t0 = 0xFFFFFF00U; // 256 ms before uint32_t wrap
    ui_presenter_update_peak(&vm, t0);
    CHECK(vm.peak_valid);
    CHECK(vm.peak_level_db10 == 680);

    // Signal drops across uint32_t wrap; within 1500 ms peak must hold steady
    vm.radio.level_db10 = 400;
    uint32_t t_hold = t0 + 1200U;
    CHECK(t_hold < t0);
    ui_presenter_update_peak(&vm, t_hold);
    CHECK(vm.peak_level_db10 == 680);

    // After 1500 ms hold expires, peak decays smoothly toward current level
    ui_presenter_update_peak(&vm, t0 + 1500U);
    CHECK(vm.peak_level_db10 < 680);
    CHECK(vm.peak_level_db10 >= 400);

    // Sufficiently later, peak settles at current signal floor (never below)
    ui_presenter_update_peak(&vm, t0 + 4000U);
    CHECK(vm.peak_level_db10 == 400);

    // Retuning immediately resets peak to the new station's level
    vm.radio.level_db10 = 700;
    ui_presenter_update_peak(&vm, t0 + 4100U);
    CHECK(vm.peak_level_db10 == 700);
    vm.radio.freq_khz = 98500U;
    vm.radio.level_db10 = 250;
    ui_presenter_update_peak(&vm, t0 + 4200U);
    CHECK(vm.peak_level_db10 == 250);

    // 2) AM/SW meter-band lookup
    CHECK(ui_am_sw_meter_band_name(0, 98500U) == NULL);
    CHECK(strstr(ui_am_sw_meter_band_name(1, 198U), "LW Broadcast") != NULL);
    CHECK(strstr(ui_am_sw_meter_band_name(2, 1008U), "MW Broadcast") != NULL);
    CHECK(strstr(ui_am_sw_meter_band_name(3, 9550U), "31m Broadcast") != NULL);
    CHECK(strstr(ui_am_sw_meter_band_name(3, 7050U), "40m Amateur") != NULL);
    CHECK(strstr(ui_am_sw_meter_band_name(3, 6000U), "49m Broadcast") != NULL);
    CHECK(strstr(ui_am_sw_meter_band_name(3, 15180U), "19m Broadcast") != NULL);
    CHECK(strstr(ui_am_sw_meter_band_name(3, 8123U), "Utility") != NULL);

    // 3) IEC 62106 ECC region code lookup & RDS Group 1A variant-0 decoding
    CHECK(ui_rds_ecc_country_code("C001", false, 0xF0U) == NULL);
    CHECK(ui_rds_ecc_country_code("C001", true, 0x00U) == NULL);
    CHECK(ui_rds_ecc_country_code("0001", true, 0xF0U) == NULL);
    CHECK(strcmp(ui_rds_ecc_country_code("C001", true, 0xF0U), "CN") == 0);
    CHECK(strcmp(ui_rds_ecc_country_code("9001", true, 0xF2U), "JP") == 0);
    CHECK(strcmp(ui_rds_ecc_country_code("54A1", true, 0xA0U), "US") == 0);
    CHECK(strcmp(ui_rds_ecc_country_code("D3A1", true, 0xE0U), "DE") == 0);
    CHECK(strcmp(ui_rds_ecc_country_code("C201", true, 0xE1U), "GB") == 0);
    CHECK(strcmp(ui_rds_ecc_country_code("F201", true, 0xE1U), "FR") == 0);
    CHECK(strcmp(ui_rds_ecc_country_code("E101", true, 0xF1U), "KR") == 0);
    CHECK(strcmp(ui_rds_ecc_country_code("7001", true, 0xE0U), "RU") == 0);

    tuner_rds_decoder_t dec;
    tuner_rds_decoder_reset(&dec);
    tef_rds_raw_t g1a = {
        .status = (uint16_t)((1U << 15) | (1U << 9)),
        .block_a = 0xC001U,
        .block_b = (uint16_t)(2U << 11), // Group 1A
        .block_c = 0x00F0U,              // Variant 0, ECC = 0xF0 (CN)
        .block_d = 0x0000U,
        .dec_error = 0U,
    };
    tuner_rds_decoder_process(&dec, &g1a);
    tuner_rds_state_t rstate;
    tuner_rds_decoder_snapshot(&dec, &rstate);
    CHECK(rstate.has_pi && strcmp(rstate.pi, "C001") == 0);
    CHECK(rstate.has_ecc && rstate.ecc == 0xF0U);
    CHECK(strcmp(ui_rds_ecc_country_code(rstate.pi, rstate.has_ecc, rstate.ecc), "CN") == 0);

    // 4) Step-digit underline index for FM & AM/SW
    CHECK(ui_freq_step_digit_index(0, "103.90", 10U) == 5);   // '0'
    CHECK(ui_freq_step_digit_index(0, "103.90", 100U) == 4);  // '9'
    CHECK(ui_freq_step_digit_index(0, "103.90", 50U) == 4);   // '9'
    CHECK(ui_freq_step_digit_index(0, "103.90", 1000U) == 2); // '3'
    CHECK(ui_freq_step_digit_index(3, "9550", 5U) == 3);      // '0'
    CHECK(ui_freq_step_digit_index(3, "9550", 10U) == 2);     // '5'
    CHECK(ui_freq_step_digit_index(3, "9550", 100U) == 1);    // '5'
    CHECK(ui_freq_step_digit_index(0, "", 100U) == -1);

    // 5) Preset slot matching & AM/SW DX card + Spectrum MEM rendering sanity
    ui_preset_bank_t bank;
    ui_storage_default_presets(&bank);
    bank.slots[3].band = 3;
    bank.slots[3].freq_khz = 9550U;
    strcpy(bank.slots[3].label, "CNR-1 SW");
    CHECK(ui_presenter_find_preset(&bank, 3, 9550U) == 3);
    CHECK(ui_presenter_find_preset(&bank, 2, 9550U) == -1);
    CHECK(ui_presenter_find_preset(&bank, 3, 9555U) == -1);

    // Verify SW DX bottom card renders differently when preset matches vs VFO,
    // and font descender row (bit 7) emits pixels for 'g'/'p'/'q'/'y'.
    static uint16_t band_a[UI_GFX_SCREEN_W * UI_GFX_BAND_H];
    static uint16_t band_b[UI_GFX_SCREEN_W * UI_GFX_BAND_H];
    ui_gfx_t g;
    ui_gfx_begin_band(&g, band_a, UI_GFX_SCREEN_W, 0, UI_GFX_BAND_H);
    ui_gfx_clear(&g, UI_COL_BG);
    ui_gfx_draw_text(&g, 4, 2, "gpqy", UI_COL_TEXT, 1);
    size_t desc_px = 0;
    for (int x = 0; x < 32; x++) {
        if (band_a[9 * UI_GFX_SCREEN_W + x] == UI_COL_TEXT) { // y=2 + row=7 = 9
            desc_px++;
        }
    }
    CHECK(desc_px >= 6U);

    vm.presets = bank;
    vm.view = UI_VIEW_MAIN;
    vm.radio.band = 3;
    vm.radio.freq_khz = 9550U;
    vm.radio.am_bw_khz = 4;
    ui_gfx_begin_band(&g, band_a, UI_GFX_SCREEN_W, 166, UI_GFX_BAND_H);
    ui_layout_render_band(&vm, &g, 1000U);
    vm.radio.freq_khz = 9555U; // VFO (unmatched)
    ui_gfx_begin_band(&g, band_b, UI_GFX_SCREEN_W, 166, UI_GFX_BAND_H);
    ui_layout_render_band(&vm, &g, 1000U);
    size_t diff_px = 0;
    for (size_t i = 0; i < (size_t)(UI_GFX_SCREEN_W * UI_GFX_BAND_H); i++) {
        if (band_a[i] != band_b[i]) diff_px++;
    }
    CHECK(diff_px > 200U);

    s_tests_passed++;
    return 0;
}

int main(void)
{
    if (test_board_bsp_defaults() != 0) return 1;
    if (test_rotary_encoder_sm() != 0) return 1;
    if (test_button_sm() != 0) return 1;
    if (test_pca9555_dp666_keypad() != 0) return 1;
    if (test_battery_filter() != 0) return 1;
    if (test_ui_storage_rules() != 0) return 1;
    if (test_direct_freq_parser() != 0) return 1;
    if (test_presenter_sleep_volume_and_digits() != 0) return 1;
    if (test_tick_wraparound_safety() != 0) return 1;
    if (test_gfx_and_layout_320x240() != 0) return 1;
    if (test_clock_and_rtc_menu() != 0) return 1;
    if (test_rds_ms_and_af_count() != 0) return 1;
    if (test_dx_polish_features() != 0) return 1;

    printf("Board & 4-layer UI unit tests: %d passed, 0 failed\n", s_tests_passed);
    return 0;
}
