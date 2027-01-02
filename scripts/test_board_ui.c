// Host-side unit tests for multi-board BSP config, PE5PVB/DP-666 input state
// machines (rotary, buttons, PCA9555 keypad), battery curve, UI storage rules,
// Layer 3 ui_presenter (volume, auto-sleep/wake, direct digit frequency entry),
// Layer 4 320x240 band-buffered layout rendering, and RDS MS/AF decoding.
//
// Build & run:
//   cc -Wall -Wextra -Werror -O2 -Imain -Imain/ui -Icomponents/tuner_frontend \
//      scripts/test_board_ui.c main/ui/ui_input_logic.c main/ui/ui_gfx.c \
//      main/ui/ui_storage.c main/ui/ui_presenter.c main/ui/ui_layout_320x240.c \
//      components/tuner_frontend/rds_decoder.c components/tuner_frontend/rds_raw.c \
//      -lm -o /tmp/test_board_ui && /tmp/test_board_ui

#include "board_config.h"
#include "rds_decoder.h"
#include "ui_action.h"
#include "ui_gfx.h"
#include "ui_input_logic.h"
#include "ui_layout.h"
#include "ui_presenter.h"
#include "ui_storage.h"
#include <stdio.h>
#include <stdlib.h>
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
    uint32_t last_freq_hz;
    uint8_t last_band;
    uint8_t last_demod;
    uint8_t last_am_filter;
    uint16_t last_fm_bw;
    uint16_t last_fm_custom_bw;
    uint32_t last_step_hz;
    bool last_no_mute_tuning;
    bool last_ssb_agc_fast;
    uint8_t last_sam_side;
    bool last_cw_narrow;
    bool last_am_nr;
    uint16_t last_am_nb;
    uint16_t last_am_cochannel;
    uint8_t last_rds_mode;
    uint8_t last_sweep_band;
    uint32_t last_sweep_start;
    uint32_t last_sweep_end;
    uint32_t last_sweep_step;
    int sweep_stop_calls;
    int16_t last_squelch_db;
    bool last_auto_squelch;
    bool last_fixed_squelch;
    uint8_t last_decoder_mode;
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
    m->last_freq_hz = freq_khz * 1000U;
    return true;
}

static bool mock_tune_hz(void *ctx, uint8_t band, uint8_t demod, uint32_t freq_hz)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_band = band;
    m->last_demod = demod;
    m->last_freq_hz = freq_hz;
    m->last_freq_khz = (freq_hz + 500U) / 1000U;
    return true;
}

static bool mock_set_demod(void *ctx, uint8_t demod)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_demod = demod;
    return true;
}

static bool mock_set_am_filter(void *ctx, uint8_t choice)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_am_filter = choice;
    return true;
}

static bool mock_set_fm_custom_bw(void *ctx, uint16_t bw_khz)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_fm_custom_bw = bw_khz;
    return true;
}

static bool mock_set_step_hz(void *ctx, uint32_t step_hz)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_step_hz = step_hz;
    return true;
}

static bool mock_set_no_mute_tuning(void *ctx, bool enabled)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_no_mute_tuning = enabled;
    return true;
}

static bool mock_set_bandwidth(void *ctx, uint8_t band, uint16_t bw_khz)
{
    (void)band;
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_fm_bw = bw_khz;
    return true;
}

static bool mock_set_cw_narrow(void *ctx, bool enabled)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_cw_narrow = enabled;
    return true;
}

static bool mock_set_am_nr(void *ctx, bool enabled)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_am_nr = enabled;
    return true;
}

static bool mock_set_am_nb(void *ctx, uint16_t start)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_am_nb = start;
    return true;
}

static bool mock_set_am_cochannel(void *ctx, uint16_t start)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_am_cochannel = start;
    return true;
}

static bool mock_set_rds_mode(void *ctx, uint8_t mode)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_rds_mode = mode;
    return true;
}

static bool mock_sweep_start_range(void *ctx, uint8_t band, uint32_t start_khz,
                                   uint32_t end_khz, uint32_t step_khz)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_sweep_band = band;
    m->last_sweep_start = start_khz;
    m->last_sweep_end = end_khz;
    m->last_sweep_step = step_khz;
    return true;
}

static void mock_sweep_stop(void *ctx, bool for_tune)
{
    (void)for_tune;
    mock_be_t *m = (mock_be_t *)ctx;
    m->sweep_stop_calls++;
}

static bool mock_set_squelch(void *ctx, int16_t threshold_db)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_squelch_db = threshold_db;
    return true;
}

static bool mock_set_auto_squelch(void *ctx, bool enabled)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_auto_squelch = enabled;
    return true;
}

static bool mock_set_fixed_squelch(void *ctx, bool fixed)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_fixed_squelch = fixed;
    return true;
}

static bool mock_set_ssb_agc_fast(void *ctx, bool fast)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_ssb_agc_fast = fast;
    return true;
}

static bool mock_set_sam_side(void *ctx, uint8_t side)
{
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_sam_side = side;
    return true;
}

static bool mock_set_decoder(void *ctx, uint8_t decoder_mode, uint8_t rtty_mode,
                             bool reverse, uint32_t pitch_hz)
{
    (void)rtty_mode;
    (void)reverse;
    (void)pitch_hz;
    mock_be_t *m = (mock_be_t *)ctx;
    m->last_decoder_mode = decoder_mode;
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
    // FM (band 0: full 46..327.1 MHz coverage)
    CHECK(ui_direct_freq_parse(0, "985", &khz) && khz == 98500U);
    CHECK(ui_direct_freq_parse(0, "1039", &khz) && khz == 103900U);
    CHECK(ui_direct_freq_parse(0, "10110", &khz) && khz == 101100U);
    CHECK(ui_direct_freq_parse(0, "98", &khz) && khz == 98000U);
    CHECK(ui_direct_freq_parse(0, "8750", &khz) && khz == 87500U);
    CHECK(ui_direct_freq_parse(0, "500", &khz) && khz == 50000U);    // 50.0 MHz valid in 46..327.1 MHz
    CHECK(ui_direct_freq_parse(0, "1455", &khz) && khz == 145500U);  // 145.5 MHz valid
    CHECK(!ui_direct_freq_parse(0, "400", &khz));   // 40.0 MHz below 46 MHz
    CHECK(!ui_direct_freq_parse(0, "3500", &khz));  // 350.0 MHz above 327.1 MHz
    CHECK(!ui_direct_freq_parse(0, "0", &khz));

    // LW (band 1: 5..519 kHz VLF/LF), MW (520..1710 kHz), SW (1711..32766 kHz)
    CHECK(ui_direct_freq_parse(1, "60", &khz) && khz == 60U);
    CHECK(!ui_direct_freq_parse(1, "4", &khz));
    CHECK(ui_direct_freq_parse(2, "1008", &khz) && khz == 1008U);
    CHECK(!ui_direct_freq_parse(2, "200", &khz));
    CHECK(ui_direct_freq_parse(3, "7205", &khz) && khz == 7205U);
    CHECK(ui_direct_freq_parse(3, "29600", &khz) && khz == 29600U);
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

    // Top bar with synced UTC clock (14:28) must differ in the clock badge region (x: 222..258)
    vm.radio.time_valid = true;
    vm.radio.time_hour = 14U;
    vm.radio.time_minute = 28U;
    strcpy(vm.radio.rtc_chip, "RX8010SJ");
    ui_gfx_begin_band(&g, band_synced, UI_GFX_SCREEN_W, 0, UI_GFX_BAND_H);
    ui_layout_render_band(&vm, &g, 200U);

    size_t clk_diff = 0;
    for (int y = 4; y < 20; y++) {
        for (int x = 222; x < 258; x++) {
            if (band_unset[y * UI_GFX_SCREEN_W + x] != band_synced[y * UI_GFX_SCREEN_W + x]) {
                clk_diff++;
            }
        }
    }
    CHECK(clk_diff > 20U);

    // Menu confirm on UI_MENU_RTC_INFO (Device group index 2) surfaces detected chip & time
    vm.view = UI_VIEW_MENU;
    vm.menu_group = UI_MENU_GRP_DEVICE;
    vm.menu_cursor = 2U;
    CHECK(ui_menu_group_item_at(vm.menu_group, vm.menu_cursor) == UI_MENU_RTC_INFO);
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

static int test_v3_modes_airband_decoder_and_keylock(void)
{
    mock_be_t mock;
    memset(&mock, 0, sizeof(mock));
    mock.volume_pct = 60U;

    ui_radio_backend_t be = {
        .ctx = &mock,
        .tune_freq = mock_tune,
        .tune_freq_hz = mock_tune_hz,
        .switch_band = mock_switch_band,
        .set_demod = mock_set_demod,
        .set_am_filter = mock_set_am_filter,
        .set_fm_custom_bw = mock_set_fm_custom_bw,
        .set_step_hz = mock_set_step_hz,
        .set_ssb_agc_fast = mock_set_ssb_agc_fast,
        .set_sam_side = mock_set_sam_side,
        .set_decoder = mock_set_decoder,
        .set_volume = mock_set_vol,
        .set_mute = mock_set_mute,
        .save_cfg = mock_save_cfg,
    };

    ui_vm_t vm;
    ui_presenter_init(&vm, NULL, NULL, 1000U);
    vm.radio.band = UI_BAND_FM;
    vm.radio.demod = UI_DEMOD_WFM;
    vm.radio.freq_khz = 103900U;
    vm.radio.freq_hz = 103900000U;

    // 1) All 6 bands cycle cleanly including OIRT and VHF/Airband
    const uint8_t expected_bands[6] = {
        UI_BAND_OIRT, UI_BAND_LW, UI_BAND_MW, UI_BAND_SW, UI_BAND_AIR, UI_BAND_FM
    };
    for (size_t i = 0; i < 6U; i++) {
        ui_presenter_handle_action(&vm, &be, UI_ACT_BAND_NEXT, 0, (uint32_t)(1100U + i * 50U));
        CHECK(vm.radio.band == expected_bands[i]);
        CHECK(mock.last_band == expected_bands[i]);
    }

    // 2) SW cycles all 8 modes in PE5PVB v3 order: AM -> SAM -> USB -> LSB -> CW -> RTTY -> PSK -> NFM -> AM
    vm.radio.band = UI_BAND_SW;
    vm.radio.demod = UI_DEMOD_AM;
    vm.radio.freq_khz = 7105U;
    vm.radio.freq_hz = 7105000U;
    const uint8_t sw_modes[8] = {
        UI_DEMOD_SAM, UI_DEMOD_USB, UI_DEMOD_LSB, UI_DEMOD_CW,
        UI_DEMOD_RTTY, UI_DEMOD_PSK, UI_DEMOD_NFM, UI_DEMOD_AM
    };
    for (size_t i = 0; i < 8U; i++) {
        ui_presenter_handle_action(&vm, &be, UI_ACT_DEMOD_NEXT, 0, (uint32_t)(2000U + i * 50U));
        CHECK(vm.radio.demod == sw_modes[i]);
        CHECK(mock.last_demod == sw_modes[i]);
        if (sw_modes[i] == UI_DEMOD_CW) {
            CHECK(vm.radio.decoder_running && mock.last_decoder_mode == UI_DECODER_CW);
        } else if (sw_modes[i] == UI_DEMOD_RTTY) {
            CHECK(vm.radio.decoder_running && mock.last_decoder_mode == UI_DECODER_RTTY);
        } else if (sw_modes[i] == UI_DEMOD_PSK) {
            CHECK(vm.radio.decoder_running && mock.last_decoder_mode == UI_DECODER_PSK31);
        } else {
            CHECK(!vm.radio.decoder_running && mock.last_decoder_mode == UI_DECODER_OFF);
        }
    }

    // 3) 14-step AM/SSB filter cycle via BW live-preview overlay covers 1.8 kHz .. 17.0 kHz
    vm.radio.demod = UI_DEMOD_USB;
    vm.radio.am_filter = 14U; // Start at 17.0 kHz so first step wraps cleanly to 1.8 kHz
    ui_presenter_handle_action(&vm, &be, UI_ACT_BW_NEXT, 0, 2950U);
    CHECK(vm.bw_preview.active && vm.bw_preview.kind == UI_BW_KIND_AM && vm.bw_preview.count == UI_AM_FILTER_COUNT);
    uint16_t prev_w10 = 0U;
    for (size_t i = 0; i < UI_AM_FILTER_COUNT; i++) {
        ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, (uint32_t)(3000U + i * 50U));
        uint16_t w10 = ui_am_filter_width_x10(vm.radio.am_filter);
        CHECK(w10 > prev_w10);
        CHECK(mock.last_am_filter == vm.radio.am_filter);
        prev_w10 = w10;
    }
    CHECK(prev_w10 == 170U); // 17.0 kHz max
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, 3800U);
    CHECK(ui_am_filter_width_x10(vm.radio.am_filter) == 18U); // wraps back to 1.8 kHz
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 3850U);
    CHECK(!vm.bw_preview.active);

    // 4) 5-step NFM filter cycle via BW live-preview overlay covers 28 -> 32 -> 36 -> 42 -> 48 -> 28 kHz
    vm.radio.demod = UI_DEMOD_NFM;
    vm.radio.fm_custom_bw_khz = 48U;
    ui_presenter_handle_action(&vm, &be, UI_ACT_BW_NEXT, 0, 3950U);
    CHECK(vm.bw_preview.active && vm.bw_preview.kind == UI_BW_KIND_NFM && vm.bw_preview.count == UI_NFM_FILTER_COUNT);
    const uint16_t nfm_bws[6] = { 28U, 32U, 36U, 42U, 48U, 28U };
    for (size_t i = 0; i < 6U; i++) {
        ui_presenter_handle_action(&vm, &be, UI_ACT_BW_NEXT, 0, (uint32_t)(4000U + i * 50U));
        CHECK(vm.radio.fm_custom_bw_khz == nfm_bws[i]);
        CHECK(mock.last_fm_custom_bw == nfm_bws[i]);
    }
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 4350U);
    CHECK(!vm.bw_preview.active);

    // 5) SW USB 100 Hz fine tuning & step underline index
    vm.radio.band = UI_BAND_SW;
    vm.radio.demod = UI_DEMOD_USB;
    vm.radio.freq_hz = 7105000U;
    vm.radio.freq_khz = 7105U;
    vm.ssb_step_idx = 1U; // 100 Hz
    vm.radio.step_hz = 100U;
    char fbuf[16];
    ui_format_freq_hz_str(UI_BAND_SW, UI_DEMOD_USB, 7105000U, fbuf, sizeof(fbuf));
    CHECK(strcmp(fbuf, "7105.0") == 0);
    CHECK(ui_freq_step_digit_index_hz(UI_BAND_SW, UI_DEMOD_USB, fbuf, 100U) == 5);  // '.0'
    CHECK(ui_freq_step_digit_index_hz(UI_BAND_SW, UI_DEMOD_USB, fbuf, 1000U) == 3); // '5'
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +3, 4500U);
    CHECK(vm.radio.freq_hz == 7105300U && mock.last_freq_hz == 7105300U);

    // 6) VHF / Airband (108-327 MHz) exact 8.33 kHz aviation channel raster + step underline
    vm.radio.band = UI_BAND_AIR;
    vm.radio.demod = UI_DEMOD_AM;
    vm.radio.freq_hz = 118400000U;
    vm.radio.freq_khz = 118400U;
    vm.air_step_idx = 0U; // 8.33 kHz
    vm.radio.step_hz = 8333U;
    CHECK(strstr(ui_vhf_air_subband_name(118400U), "Civil Airband") != NULL);
    CHECK(strstr(ui_vhf_air_subband_name(243000U), "UHF Mil") != NULL);
    ui_format_freq_hz_str(UI_BAND_AIR, UI_DEMOD_AM, 118400000U, fbuf, sizeof(fbuf));
    CHECK(strcmp(fbuf, "118.400") == 0);
    CHECK(ui_freq_step_digit_index_hz(UI_BAND_AIR, UI_DEMOD_AM, fbuf, 8333U) == 6);
    CHECK(ui_freq_step_digit_index_hz(UI_BAND_AIR, UI_DEMOD_AM, fbuf, 25000U) == 5);
    CHECK(ui_freq_step_digit_index_hz(UI_BAND_AIR, UI_DEMOD_AM, fbuf, 100000U) == 4);
    CHECK(ui_freq_step_digit_index_hz(UI_BAND_AIR, UI_DEMOD_AM, fbuf, 1000000U) == 2);

    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, 4600U);
    CHECK(vm.radio.freq_hz == 118408000U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, 4650U);
    CHECK(vm.radio.freq_hz == 118417000U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, 4700U);
    CHECK(vm.radio.freq_hz == 118425000U); // Exact 25 kHz convergence after 3 steps!

    // 7) SAM sideband & SSB AGC toggles inside AM/SW submenu
    vm.view = UI_VIEW_MENU;
    vm.menu_group = UI_MENU_GRP_AM_SW;
    vm.menu_cursor = 5U; // UI_MENU_SAM_SIDE
    CHECK(ui_menu_group_item_at(vm.menu_group, vm.menu_cursor) == UI_MENU_SAM_SIDE);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 5000U);
    CHECK(vm.radio.sam_side == UI_SAM_SIDE_USB && mock.last_sam_side == UI_SAM_SIDE_USB);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 5050U);
    CHECK(vm.radio.sam_side == UI_SAM_SIDE_LSB && mock.last_sam_side == UI_SAM_SIDE_LSB);
    vm.menu_cursor = 6U; // UI_MENU_SSB_AGC
    CHECK(ui_menu_group_item_at(vm.menu_group, vm.menu_cursor) == UI_MENU_SSB_AGC);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 5100U);
    CHECK(vm.radio.ssb_agc_fast && mock.last_ssb_agc_fast);

    // 8) CW / RTTY / PSK31 two-line rolling formatter + live decoder card rendering
    char l1[64], l2[64];
    ui_decoder_format_two_lines("LINE ONE\nCQ DE BG1DX\nUR RST 599 K", l1, sizeof(l1), l2, sizeof(l2), 48U);
    CHECK(strcmp(l1, "CQ DE BG1DX") == 0);
    CHECK(strcmp(l2, "UR RST 599 K") == 0);

    static uint16_t band_idle[UI_GFX_SCREEN_W * UI_GFX_BAND_H];
    static uint16_t band_live[UI_GFX_SCREEN_W * UI_GFX_BAND_H];
    ui_gfx_t g;
    vm.view = UI_VIEW_MAIN;
    vm.radio.band = UI_BAND_SW;
    vm.radio.demod = UI_DEMOD_CW;
    vm.radio.decoder_running = true;
    vm.radio.decoder_wpm = 20U;
    vm.radio.decoder_text[0] = '\0';
    ui_gfx_begin_band(&g, band_idle, UI_GFX_SCREEN_W, 186, UI_GFX_BAND_H);
    ui_layout_render_band(&vm, &g, 5200U);
    strcpy(vm.radio.decoder_text, "CQ CQ DE BG1DX K\nDE JA1XYZ 599");
    ui_gfx_begin_band(&g, band_live, UI_GFX_SCREEN_W, 186, UI_GFX_BAND_H);
    ui_layout_render_band(&vm, &g, 5250U);
    size_t dec_diff = 0;
    for (size_t i = 0; i < (size_t)(UI_GFX_SCREEN_W * UI_GFX_BAND_H); i++) {
        if (band_idle[i] != band_live[i]) dec_diff++;
    }
    CHECK(dec_diff > 100U);

    // 9) Key-lock combo detector (MODE+BAND 1500 ms) + presenter lock interception
    ui_combo_hold_sm_t combo;
    ui_combo_hold_sm_init(&combo);
    bool suppress = false;
    CHECK(!ui_combo_hold_sm_update(&combo, true, true, 1000U, 1500U, &suppress) && suppress);
    CHECK(!ui_combo_hold_sm_update(&combo, true, true, 2400U, 1500U, &suppress) && suppress);
    CHECK(ui_combo_hold_sm_update(&combo, true, true, 2500U, 1500U, &suppress) && suppress);
    // Holding further does not re-fire; releasing one key keeps suppressing until both released
    CHECK(!ui_combo_hold_sm_update(&combo, true, true, 2800U, 1500U, &suppress) && suppress);
    CHECK(!ui_combo_hold_sm_update(&combo, true, false, 2900U, 1500U, &suppress) && suppress);
    CHECK(!ui_combo_hold_sm_update(&combo, false, false, 2950U, 1500U, &suppress) && !suppress);

    uint32_t locked_freq_hz = vm.radio.freq_hz;
    uint8_t locked_band = vm.radio.band;
    ui_presenter_handle_action(&vm, &be, UI_ACT_KEY_LOCK_TOGGLE, 0, 6000U);
    CHECK(vm.key_locked);
    // All local inputs swallowed while locked
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +5, 6100U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_BAND_NEXT, 0, 6150U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_MENU_TOGGLE, 0, 6200U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_DIGIT_9, 0, 6250U);
    CHECK(vm.radio.freq_hz == locked_freq_hz);
    CHECK(vm.radio.band == locked_band);
    CHECK(vm.view == UI_VIEW_MAIN);
    CHECK(!vm.direct.active);
    CHECK(ui_time_before(6250U, vm.lock_flash_until_ms));

    // Unlock restores normal control
    ui_presenter_handle_action(&vm, &be, UI_ACT_KEY_LOCK_TOGGLE, 0, 6400U);
    CHECK(!vm.key_locked);
    ui_presenter_handle_action(&vm, &be, UI_ACT_MENU_TOGGLE, 0, 6450U);
    CHECK(vm.view == UI_VIEW_MENU && vm.menu_group == UI_MENU_GRP_ROOT);
    // Enter Display group and confirm UI_MENU_KEY_LOCK -> locks and returns to main view
    vm.menu_group = UI_MENU_GRP_DISPLAY;
    vm.menu_cursor = 3U;
    CHECK(ui_menu_group_item_at(vm.menu_group, vm.menu_cursor) == UI_MENU_KEY_LOCK);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 6500U);
    CHECK(vm.key_locked && vm.view == UI_VIEW_MAIN);

    // Render all 6 modes/views full-frame to ensure zero OOB / sanitizer warnings
    const uint8_t render_modes[6] = {
        UI_DEMOD_WFM, UI_DEMOD_NFM, UI_DEMOD_SAM, UI_DEMOD_USB, UI_DEMOD_RTTY, UI_DEMOD_PSK
    };
    for (size_t m = 0; m < 6U; m++) {
        vm.radio.demod = render_modes[m];
        vm.radio.band = (render_modes[m] == UI_DEMOD_WFM) ? UI_BAND_FM :
                        (render_modes[m] == UI_DEMOD_NFM) ? UI_BAND_AIR : UI_BAND_SW;
        for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
            ui_gfx_begin_band(&g, band_live, UI_GFX_SCREEN_W, y, UI_GFX_BAND_H);
            ui_layout_render_band(&vm, &g, 6550U);
        }
    }

    s_tests_passed++;
    return 0;
}

static int test_batch1_mpx_bw_preview_squelch_and_grouped_menu(void)
{
    mock_be_t mock;
    memset(&mock, 0, sizeof(mock));
    mock.last_squelch_db = UI_SQUELCH_OFF;
    mock.volume_pct = 65U;

    ui_radio_backend_t be = {
        .ctx = &mock,
        .tune_freq = mock_tune,
        .tune_freq_hz = mock_tune_hz,
        .switch_band = mock_switch_band,
        .set_demod = mock_set_demod,
        .set_am_filter = mock_set_am_filter,
        .set_fm_custom_bw = mock_set_fm_custom_bw,
        .set_bandwidth = mock_set_bandwidth,
        .set_step_hz = mock_set_step_hz,
        .set_no_mute_tuning = mock_set_no_mute_tuning,
        .set_ssb_agc_fast = mock_set_ssb_agc_fast,
        .set_sam_side = mock_set_sam_side,
        .set_cw_narrow = mock_set_cw_narrow,
        .set_squelch = mock_set_squelch,
        .set_auto_squelch = mock_set_auto_squelch,
        .set_fixed_squelch = mock_set_fixed_squelch,
        .set_decoder = mock_set_decoder,
        .set_volume = mock_set_vol,
        .set_mute = mock_set_mute,
        .save_cfg = mock_save_cfg,
    };

    ui_vm_t vm;
    ui_presenter_init(&vm, NULL, NULL, 1000U);
    vm.radio.band = UI_BAND_FM;
    vm.radio.demod = UI_DEMOD_WFM;
    vm.radio.freq_khz = 100000U;
    vm.radio.freq_hz = 100000000U;
    vm.radio.fm_bw_khz = 114U;

    // 1) Full-band frequency limits + FM 1 kHz step + 3-decimal formatting & underline
    uint32_t min_k = 0, max_k = 0;
    ui_band_limits_khz(UI_BAND_FM, &min_k, &max_k);
    CHECK(min_k == 46000U && max_k == 327100U);
    ui_band_limits_khz(UI_BAND_LW, &min_k, &max_k);
    CHECK(min_k == 5U && max_k == 519U);
    ui_band_limits_khz(UI_BAND_MW, &min_k, &max_k);
    CHECK(min_k == 520U && max_k == 1710U);
    ui_band_limits_khz(UI_BAND_SW, &min_k, &max_k);
    CHECK(min_k == 1711U && max_k == 32766U);

    // Cycle FM step from default idx=2 (100k) -> 3 (200k) -> 4 (1k)
    ui_presenter_handle_action(&vm, &be, UI_ACT_STEP_NEXT, 0, 1100U);
    CHECK(ui_presenter_active_step_hz(&vm) == 200000U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_STEP_NEXT, 0, 1150U);
    CHECK(ui_presenter_active_step_hz(&vm) == 1000U && mock.last_step_hz == 1000U);

    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, 1200U);
    CHECK(vm.radio.freq_hz == 100001000U && mock.last_freq_hz == 100001000U);
    char fbuf[16];
    ui_format_freq_hz_str_step(UI_BAND_FM, UI_DEMOD_WFM, vm.radio.freq_hz, 1000U, fbuf, sizeof(fbuf));
    CHECK(strcmp(fbuf, "100.001") == 0);
    CHECK(ui_freq_step_digit_index_hz(UI_BAND_FM, UI_DEMOD_WFM, fbuf, 1000U) == 6);

    // 2) BW Live-Preview Selector: 17-step FM audition -> revert on BACK & revert on 5s timeout (wrap-safe)
    vm.radio.fm_bw_khz = 114U;
    uint32_t t_wrap = 0xFFFFF800U;
    ui_presenter_handle_action(&vm, &be, UI_ACT_BW_NEXT, 0, t_wrap);
    CHECK(vm.bw_preview.active && vm.bw_preview.kind == UI_BW_KIND_FM && vm.bw_preview.count == UI_FM_FILTER_COUNT);
    CHECK(ui_fm_filter_khz_at(vm.bw_preview.cursor_idx) == 114U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, -1, t_wrap + 50U);
    CHECK(vm.radio.fm_bw_khz == 97U && mock.last_fm_bw == 97U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, -1, t_wrap + 100U);
    CHECK(vm.radio.fm_bw_khz == 84U && mock.last_fm_bw == 84U);
    // Cancel reverts cleanly to 114 kHz
    ui_presenter_handle_action(&vm, &be, UI_ACT_BACK, 0, t_wrap + 150U);
    CHECK(!vm.bw_preview.active);
    CHECK(vm.radio.fm_bw_khz == 114U && mock.last_fm_bw == 114U);

    // Timeout auto-revert across 32-bit wrap
    ui_presenter_handle_action(&vm, &be, UI_ACT_BW_NEXT, 0, t_wrap + 200U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, t_wrap + 250U);
    CHECK(vm.radio.fm_bw_khz == 133U);
    ui_presenter_tick(&vm, &be, t_wrap + 4000U); // Still within 5s window (wrapped past 0)
    CHECK(vm.bw_preview.active && vm.radio.fm_bw_khz == 133U);
    ui_presenter_tick(&vm, &be, t_wrap + 5300U); // Past 5s -> auto-revert
    CHECK(!vm.bw_preview.active && vm.radio.fm_bw_khz == 114U && mock.last_fm_bw == 114U);

    // 3) Squelch quick adjust + Fixed Squelch persistence semantics on manual tune
    ui_presenter_handle_action(&vm, &be, UI_ACT_SQUELCH_MODE_TOGGLE, 0, 10000U);
    CHECK(vm.squelch_adjust_mode);
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, 10050U); // OFF -> 0 dBf
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, 10100U); // 0 -> 2 dBf
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, 10150U); // 2 -> 4 dBf
    CHECK(vm.radio.squelch_db == 4 && mock.last_squelch_db == 4);
    ui_presenter_handle_action(&vm, &be, UI_ACT_SQUELCH_MODE_TOGGLE, 0, 10200U);
    CHECK(!vm.squelch_adjust_mode);

    // Fixed Squelch OFF: manual tuning resets squelch to OFF (-1)
    vm.radio.fixed_squelch = false;
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, 10250U);
    CHECK(vm.radio.squelch_db == UI_SQUELCH_OFF && mock.last_squelch_db == UI_SQUELCH_OFF);

    // Fixed Squelch ON: manual tuning preserves squelch threshold
    vm.radio.squelch_db = 28;
    mock.last_squelch_db = 28;
    vm.radio.fixed_squelch = true;
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, 10300U);
    CHECK(vm.radio.squelch_db == 28 && mock.last_squelch_db == 28);

    // 4) 5-Group Hierarchical Settings Menu + No-Mute Tuning + CW Narrow + MPX launcher
    ui_presenter_handle_action(&vm, &be, UI_ACT_MENU_TOGGLE, 0, 11000U);
    CHECK(vm.view == UI_VIEW_MENU && vm.menu_group == UI_MENU_GRP_ROOT);
    CHECK(ui_menu_group_item_count(UI_MENU_GRP_ROOT) == 6U);

    // Open Group 1: Tuner / Mode -> toggle No-Mute Tuning & Fixed Squelch
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 11050U);
    CHECK(vm.menu_group == UI_MENU_GRP_TUNER);
    vm.menu_cursor = 2U; // UI_MENU_NO_MUTE_TUNE
    CHECK(ui_menu_group_item_at(vm.menu_group, vm.menu_cursor) == UI_MENU_NO_MUTE_TUNE);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 11100U);
    CHECK(vm.radio.no_mute_tuning && mock.last_no_mute_tuning);

    vm.menu_cursor = 5U; // UI_MENU_FIXED_SQUELCH
    CHECK(ui_menu_group_item_at(vm.menu_group, vm.menu_cursor) == UI_MENU_FIXED_SQUELCH);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 11150U);
    CHECK(!vm.radio.fixed_squelch && !mock.last_fixed_squelch);

    // BACK from submenu returns to ROOT (not Main)
    ui_presenter_handle_action(&vm, &be, UI_ACT_BACK, 0, 11200U);
    CHECK(vm.view == UI_VIEW_MENU && vm.menu_group == UI_MENU_GRP_ROOT);

    // Open Group 3: AM / SW -> toggle CW Narrow 200Hz
    vm.menu_cursor = 2U; // UI_MENU_OPEN_AM_SW
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 11250U);
    CHECK(vm.menu_group == UI_MENU_GRP_AM_SW);
    vm.menu_cursor = 4U; // UI_MENU_CW_NARROW
    CHECK(ui_menu_group_item_at(vm.menu_group, vm.menu_cursor) == UI_MENU_CW_NARROW);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 11300U);
    CHECK(vm.radio.cw_narrow && mock.last_cw_narrow);
    vm.radio.demod = UI_DEMOD_CW;
    char bw_s[12];
    ui_format_bw_short(&vm.radio, bw_s, sizeof(bw_s));
    CHECK(strcmp(bw_s, "0.2k") == 0);

    // Open Group 2: FM / RDS -> launch FM MPX view
    ui_presenter_handle_action(&vm, &be, UI_ACT_BACK, 0, 11350U);
    vm.menu_cursor = 1U; // UI_MENU_OPEN_FM_RDS
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 11400U);
    CHECK(vm.menu_group == UI_MENU_GRP_FM_RDS);
    vm.menu_cursor = 1U; // UI_MENU_OPEN_MPX
    CHECK(ui_menu_group_item_at(vm.menu_group, vm.menu_cursor) == UI_MENU_OPEN_MPX);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 11450U);
    CHECK(vm.view == UI_VIEW_MPX && vm.mpx_reset_pending);

    // MPX view reset & full-frame render sanity
    vm.mpx.valid = true;
    vm.mpx.freq_hz = 103900000U;
    vm.mpx.pilot_khz10 = 68U;
    vm.mpx.rds_khz10 = 21U;
    vm.mpx.mpx_power_valid = true;
    vm.mpx.mpx_power_dbr10 = -14;
    vm.mpx.peak_dev_khz10 = 714U;
    vm.mpx.range_db = 60U;
    for (uint16_t b = 0; b < UI_MPX_DISPLAY_BINS; b++) {
        vm.mpx.bins[b] = (uint8_t)(20U + (b % 120U));
    }

    static uint16_t band_buf[UI_GFX_SCREEN_W * UI_GFX_BAND_H];
    ui_gfx_t g;
    size_t mpx_non_bg = 0;
    for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
        ui_gfx_begin_band(&g, band_buf, UI_GFX_SCREEN_W, y, UI_GFX_BAND_H);
        ui_layout_render_band(&vm, &g, 11500U);
        for (size_t i = 0; i < (size_t)(UI_GFX_SCREEN_W * UI_GFX_BAND_H); i++) {
            if (band_buf[i] != UI_COL_BG) mpx_non_bg++;
        }
    }
    CHECK(mpx_non_bg > 8000U);

    // Global MPX toggle exits back to Main
    ui_presenter_handle_action(&vm, &be, UI_ACT_MPX_TOGGLE, 0, 11600U);
    CHECK(vm.view == UI_VIEW_MAIN);

    // 5) P1-1 regression: FM 1 kHz fine offset returning to 10 kHz integer & out-of-legacy
    //    46..64 / 109..327.1 MHz frequencies always route through tune_freq_hz with exact Hz.
    vm.radio.band = UI_BAND_FM;
    vm.radio.demod = UI_DEMOD_WFM;
    vm.cfg.fm_step_idx = 4U; // 1 kHz
    vm.radio.step_hz = 1000U;
    vm.radio.freq_hz = 100003000U;
    vm.radio.freq_khz = 100003U;
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, -3, 12000U);
    CHECK(vm.radio.freq_hz == 100000000U && mock.last_freq_hz == 100000000U && mock.last_demod == UI_DEMOD_WFM);
    // Direct entry into extended FM band (50.0 MHz and 145.5 MHz) routes via tune_freq_hz
    ui_presenter_handle_action(&vm, &be, UI_ACT_DIGIT_5, 0, 12050U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_DIGIT_0, 0, 12100U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_DIGIT_0, 0, 12150U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_DIRECT_FREQ_ENTER, 0, 12200U);
    CHECK(vm.radio.freq_hz == 50000000U && mock.last_freq_hz == 50000000U);

    // 6) P2-1 regression: entering VOL / SQL / Direct while BW preview is active cleanly
    //    reverts BW preview first so two rotary-owning transient modes never coexist.
    vm.radio.fm_bw_khz = 114U;
    ui_presenter_handle_action(&vm, &be, UI_ACT_BW_NEXT, 0, 12300U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, -1, 12350U);
    CHECK(vm.bw_preview.active && vm.radio.fm_bw_khz == 97U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_VOL_MODE_TOGGLE, 0, 12400U);
    CHECK(!vm.bw_preview.active && vm.radio.fm_bw_khz == 114U && vm.vol_adjust_mode);

    ui_presenter_handle_action(&vm, &be, UI_ACT_BW_NEXT, 0, 12500U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, 12550U);
    CHECK(vm.bw_preview.active && vm.radio.fm_bw_khz == 133U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_SQUELCH_MODE_TOGGLE, 0, 12600U);
    CHECK(!vm.bw_preview.active && vm.radio.fm_bw_khz == 114U && vm.squelch_adjust_mode);

    ui_presenter_handle_action(&vm, &be, UI_ACT_BW_NEXT, 0, 12700U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_TUNE_DELTA, +1, 12750U);
    CHECK(vm.bw_preview.active && vm.radio.fm_bw_khz == 133U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_DIGIT_9, 0, 12800U);
    CHECK(!vm.bw_preview.active && vm.radio.fm_bw_khz == 114U && vm.direct.active);

    s_tests_passed++;
    return 0;
}

static int test_batch2_am_nr_rds_mode_dxscan_and_sw_grid(void)
{
    mock_be_t mock;
    memset(&mock, 0, sizeof(mock));
    mock.volume_pct = 65U;

    ui_radio_backend_t be = {
        .ctx = &mock,
        .tune_freq = mock_tune,
        .tune_freq_hz = mock_tune_hz,
        .switch_band = mock_switch_band,
        .set_demod = mock_set_demod,
        .set_am_nr = mock_set_am_nr,
        .set_am_nb = mock_set_am_nb,
        .set_am_cochannel = mock_set_am_cochannel,
        .set_rds_mode = mock_set_rds_mode,
        .sweep_start_range = mock_sweep_start_range,
        .sweep_stop = mock_sweep_stop,
        .save_cfg = mock_save_cfg,
    };

    ui_vm_t vm;
    ui_presenter_init(&vm, NULL, NULL, 1000U);
    CHECK(vm.spec_autoscale);

    // 1) AM/SW menu controls: AM NR, AM NB, AM Co-Channel
    vm.view = UI_VIEW_MENU;
    vm.menu_group = UI_MENU_GRP_AM_SW;
    vm.menu_cursor = 0U; // UI_MENU_AM_NR
    CHECK(ui_menu_group_item_at(vm.menu_group, 0U) == UI_MENU_AM_NR);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 1100U);
    CHECK(vm.radio.am_nr && mock.last_am_nr);

    vm.menu_cursor = 1U; // UI_MENU_AM_NB (0 -> 50 -> 75 -> 100)
    CHECK(ui_menu_group_item_at(vm.menu_group, 1U) == UI_MENU_AM_NB);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 1150U);
    CHECK(vm.radio.am_nb == 50U && mock.last_am_nb == 50U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 1200U);
    CHECK(vm.radio.am_nb == 75U && mock.last_am_nb == 75U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 1250U);
    CHECK(vm.radio.am_nb == 100U && mock.last_am_nb == 100U);

    vm.menu_cursor = 2U; // UI_MENU_AM_COCHANNEL (0 -> 50 -> 75)
    CHECK(ui_menu_group_item_at(vm.menu_group, 2U) == UI_MENU_AM_COCHANNEL);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 1300U);
    CHECK(vm.radio.am_cochannel == 50U && mock.last_am_cochannel == 50U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 1350U);
    CHECK(vm.radio.am_cochannel == 75U && mock.last_am_cochannel == 75U);

    // 2) FM/RDS menu: RDS Mode cycle STD -> FAST -> RAW DX -> STD
    vm.menu_group = UI_MENU_GRP_FM_RDS;
    vm.menu_cursor = 0U;
    CHECK(ui_menu_group_item_at(vm.menu_group, 0U) == UI_MENU_RDS_MODE);
    CHECK(strcmp(ui_rds_mode_short_name(vm.radio.rds_mode), "STD") == 0);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 1400U);
    CHECK(vm.radio.rds_mode == UI_RDS_MODE_FAST && mock.last_rds_mode == UI_RDS_MODE_FAST);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 1450U);
    CHECK(vm.radio.rds_mode == UI_RDS_MODE_RAW_DX && mock.last_rds_mode == UI_RDS_MODE_RAW_DX);
    CHECK(strcmp(ui_rds_mode_short_name(vm.radio.rds_mode), "RAW DX") == 0);

    // 3) Adaptive spectrum Y-axis scale computation (min/max + minimum 15 dB span)
    vm.view = UI_VIEW_SPECTRUM;
    vm.sweep.band = UI_BAND_FM;
    vm.sweep.start_khz = 87500U;
    vm.sweep.step_khz = 100U;
    vm.sweep.total_points = 206U;
    vm.sweep.scanned_points = 206U;
    for (uint16_t i = 0; i < 206U; i++) {
        vm.sweep.levels_db10[i] = 180; // 18.0 dBf floor
    }
    vm.sweep.levels_db10[40] = 430;  // Peak 1: 91.50 MHz (no RDS)
    vm.sweep.levels_db10[110] = 562; // Peak 2: 98.50 MHz (has PI)
    vm.sweep.levels_db10[164] = 618; // Peak 3: 103.90 MHz

    int16_t y_min = 0, y_max = 0;
    ui_spectrum_compute_scale(&vm.sweep, true, &y_min, &y_max);
    CHECK(y_min == 150 && y_max == 650); // Snapped to 5 dB steps: 15..65 dBf
    ui_spectrum_compute_scale(&vm.sweep, false, &y_min, &y_max);
    CHECK(y_min == 0 && y_max == 800);

    // Flat noise floor must maintain >= 15 dB span (150 tenths)
    ui_sweep_vm_t flat;
    memset(&flat, 0, sizeof(flat));
    flat.total_points = 10U;
    for (uint16_t i = 0; i < 10U; i++) flat.levels_db10[i] = 220;
    ui_spectrum_compute_scale(&flat, true, &y_min, &y_max);
    CHECK((y_max - y_min) >= 150);

    // Toggle autoscale action
    ui_presenter_handle_action(&vm, &be, UI_ACT_SPEC_SCALE_TOGGLE, 0, 2000U);
    CHECK(!vm.spec_autoscale);
    ui_presenter_handle_action(&vm, &be, UI_ACT_SPEC_SCALE_TOGGLE, 0, 2050U);
    CHECK(vm.spec_autoscale);

    // 4) DX Scan state machine: Peak 1 waits PI -> timeout advances -> Peak 2 confirms PI -> hold -> ENC stops & tunes
    ui_presenter_handle_action(&vm, &be, UI_ACT_SPEC_DXSCAN_TOGGLE, 0, 3000U);
    CHECK(vm.dxscan.state == UI_DXSCAN_WAIT_PI);
    CHECK(vm.dxscan.cursor_idx == 40U && vm.dxscan.tuned_khz == 91500U);
    CHECK(mock.last_freq_hz == 91500000U);
    CHECK(vm.dxscan.marks[40] == UI_DXMARK_SIGNAL);

    // Timeout waiting for PI at Peak 1 advances automatically to Peak 2 (idx=110)
    ui_presenter_tick(&vm, &be, 3000U + UI_DXSCAN_PI_WAIT_MS);
    CHECK(vm.dxscan.state == UI_DXSCAN_WAIT_PI);
    CHECK(vm.dxscan.cursor_idx == 110U && vm.dxscan.tuned_khz == 98500U);

    // RDS PI arrives on Peak 2 -> marks green & enters HOLD
    vm.radio.rds_has_pi = true;
    strcpy(vm.radio.rds_pi, "C001");
    vm.radio.rds_has_ps = true;
    strcpy(vm.radio.rds_ps, "CNR-1 FM");
    ui_presenter_tick(&vm, &be, 3000U + UI_DXSCAN_PI_WAIT_MS + 300U);
    CHECK(vm.dxscan.state == UI_DXSCAN_HOLD && vm.dxscan.pi_confirmed);
    CHECK(strcmp(vm.dxscan.pi, "C001") == 0);
    CHECK(vm.dxscan.marks[110] == UI_DXMARK_PI_CONFIRMED);

    // One-press BW advances immediately to Peak 3 (idx=164)
    ui_presenter_handle_action(&vm, &be, UI_ACT_SPEC_DXSCAN_TOGGLE, 0, 6000U);
    CHECK(vm.dxscan.state == UI_DXSCAN_WAIT_PI && vm.dxscan.cursor_idx == 164U);
    // ENC stops DX Scan and stays tuned on Peak 3 in Main view
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 6100U);
    CHECK(vm.dxscan.state == UI_DXSCAN_IDLE && vm.view == UI_VIEW_MAIN);
    CHECK(vm.radio.freq_khz == 103900U);

    // 5) SW 24-meter-band quick jump grid (all broadcast + amateur bands)
    CHECK(ui_sw_band_get(0U)->meters == 160U && ui_sw_band_get(0U)->amateur);
    CHECK(ui_sw_band_get(7U)->meters == 49U && !ui_sw_band_get(7U)->amateur);
    CHECK(ui_sw_band_get(23U)->meters == 10U && ui_sw_band_get(23U)->amateur);
    CHECK(ui_sw_band_index_for_freq(6000U) == 7);   // 49m
    CHECK(ui_sw_band_index_for_freq(7074U) == 8);   // 40m HAM
    CHECK(ui_sw_band_index_for_freq(9550U) == 10);  // 31m
    CHECK(ui_sw_band_index_for_freq(15300U) == 15); // 19m
    CHECK(ui_sw_band_index_for_freq(28400U) == 23); // 10m HAM

    // Open SW Grid from Spectrum, navigate to 31m (idx=10), press BAND -> sweeps 9400..9900 kHz
    vm.view = UI_VIEW_SPECTRUM;
    ui_presenter_handle_action(&vm, &be, UI_ACT_SW_GRID_OPEN, 0, 7000U);
    CHECK(vm.view == UI_VIEW_SW_GRID && ui_presenter_input_context(&vm) == UI_INPUT_CTX_SW_GRID);
    CHECK(vm.sw_grid_cursor == 7U); // default 49m when coming from FM
    ui_presenter_handle_action(&vm, &be, UI_ACT_NAV_DELTA, +3, 7050U);
    CHECK(vm.sw_grid_cursor == 10U); // 31m
    ui_presenter_handle_action(&vm, &be, UI_ACT_RESCAN, 0, 7100U);
    CHECK(vm.view == UI_VIEW_SPECTRUM);
    CHECK(vm.radio.band == UI_BAND_SW && vm.radio.freq_khz == 9550U);
    CHECK(mock.last_sweep_band == UI_BAND_SW && mock.last_sweep_start == 9400U &&
          mock.last_sweep_end == 9900U && mock.last_sweep_step == 5U);

    // Re-open SW Grid from SW 9550 kHz -> cursor auto-highlights 31m; jump to 20m HAM via ENC
    ui_presenter_handle_action(&vm, &be, UI_ACT_SW_GRID_OPEN, 0, 7200U);
    CHECK(vm.view == UI_VIEW_SW_GRID && vm.sw_grid_cursor == 10U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_NAV_DELTA, +4, 7250U); // idx 14 = 20m HAM
    CHECK(vm.sw_grid_cursor == 14U);
    ui_presenter_handle_action(&vm, &be, UI_ACT_CONFIRM, 0, 7300U);
    CHECK(vm.view == UI_VIEW_MAIN && vm.radio.band == UI_BAND_SW && vm.radio.freq_khz == 14074U);

    // Full-frame rendering sanity for SW Grid, DX Scan Spectrum, AM NR Main, and Raw DX FM Main
    static uint16_t band_buf[UI_GFX_SCREEN_W * UI_GFX_BAND_H];
    ui_gfx_t g;
    const ui_view_t views[3] = { UI_VIEW_SW_GRID, UI_VIEW_SPECTRUM, UI_VIEW_MAIN };
    for (size_t v = 0; v < 3U; v++) {
        vm.view = views[v];
        size_t lit = 0;
        for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
            ui_gfx_begin_band(&g, band_buf, UI_GFX_SCREEN_W, y, UI_GFX_BAND_H);
            ui_layout_render_band(&vm, &g, 7400U);
            for (size_t i = 0; i < (size_t)(UI_GFX_SCREEN_W * UI_GFX_BAND_H); i++) {
                if (band_buf[i] != UI_COL_BG) lit++;
            }
        }
        CHECK(lit > 6000U);
    }

    s_tests_passed++;
    return 0;
}

typedef struct {
    uint8_t last_polar_mode;
    bool last_fmsi;
    bool last_pi_sql_en;
    char last_pi_sql_tgt[5];
    uint8_t last_long_ps_mode;
    bool last_raw_rt;
    bool last_eon_ta_en;
    int eon_return_calls;
    uint32_t last_freq_hz;
    uint8_t last_band;
    char saved_pi[5];
    char saved_label[UI_PRESET_LABEL_MAX];
    int save_pi_calls;
} mock_b3_t;

static bool b3_tune_hz(void *ctx, uint8_t band, uint8_t demod, uint32_t freq_hz)
{
    mock_b3_t *m = (mock_b3_t *)ctx;
    (void)demod;
    m->last_band = band;
    m->last_freq_hz = freq_hz;
    return true;
}

static bool b3_switch_band(void *ctx, uint8_t band)
{
    mock_b3_t *m = (mock_b3_t *)ctx;
    m->last_band = band;
    return true;
}

static bool b3_set_polar(void *ctx, uint8_t mode)
{
    ((mock_b3_t *)ctx)->last_polar_mode = mode;
    return true;
}

static bool b3_set_fmsi(void *ctx, bool enabled)
{
    ((mock_b3_t *)ctx)->last_fmsi = enabled;
    return true;
}

static bool b3_set_pi_sql(void *ctx, bool enabled, const char *target_pi)
{
    mock_b3_t *m = (mock_b3_t *)ctx;
    m->last_pi_sql_en = enabled;
    ui_storage_sanitize_pi(target_pi, m->last_pi_sql_tgt);
    return true;
}

static bool b3_set_lps(void *ctx, uint8_t mode)
{
    ((mock_b3_t *)ctx)->last_long_ps_mode = mode;
    return true;
}

static bool b3_set_raw_rt(void *ctx, bool enabled)
{
    ((mock_b3_t *)ctx)->last_raw_rt = enabled;
    return true;
}

static bool b3_set_eon_ta(void *ctx, bool enabled)
{
    ((mock_b3_t *)ctx)->last_eon_ta_en = enabled;
    return true;
}

static bool b3_eon_ret(void *ctx)
{
    ((mock_b3_t *)ctx)->eon_return_calls++;
    return true;
}

static bool b3_save_preset_pi(void *ctx, uint8_t index, uint8_t band, uint32_t freq_khz,
                              const char *label, const char *pi)
{
    mock_b3_t *m = (mock_b3_t *)ctx;
    (void)index;
    (void)band;
    (void)freq_khz;
    m->save_pi_calls++;
    strncpy(m->saved_label, label ? label : "", sizeof(m->saved_label) - 1U);
    m->saved_label[sizeof(m->saved_label) - 1U] = '\0';
    ui_storage_sanitize_pi(pi, m->saved_pi);
    return true;
}

static int test_batch3_rds_suite_pi_squelch_polar_fmsi_about(void)
{
    // 1) Backward-compatible v1 -> v2 NVS preset blob migration & PI sanitize
    ui_preset_bank_v1_t v1;
    memset(&v1, 0, sizeof(v1));
    v1.version = UI_STORAGE_PRESETS_VERSION_V1;
    v1.slots[0].band = UI_BAND_FM;
    v1.slots[0].freq_khz = 103900U;
    strcpy(v1.slots[0].label, "CNR-1 FM");
    v1.slots[2].band = UI_BAND_SW;
    v1.slots[2].freq_khz = 9550U;
    strcpy(v1.slots[2].label, "31m BC");
    v1.slots[5].band = 99U; // Invalid band must be sanitized to empty
    v1.slots[5].freq_khz = 10000U;

    ui_preset_bank_t decoded;
    CHECK(ui_storage_decode_presets_blob(&v1, sizeof(v1), &decoded));
    CHECK(decoded.version == UI_STORAGE_PRESETS_VERSION);
    CHECK(decoded.slots[0].freq_khz == 103900U && strcmp(decoded.slots[0].label, "CNR-1 FM") == 0);
    CHECK(decoded.slots[0].pi[0] == '\0');
    CHECK(decoded.slots[2].freq_khz == 9550U && strcmp(decoded.slots[2].label, "31m BC") == 0);
    CHECK(decoded.slots[5].freq_khz == 0U);

    // v2 roundtrip preserves uppercase PI and rejects malformed PI
    ui_storage_sanitize_pi("c0a1", decoded.slots[0].pi);
    CHECK(strcmp(decoded.slots[0].pi, "C0A1") == 0);
    ui_preset_bank_t v2_copy;
    CHECK(ui_storage_decode_presets_blob(&decoded, sizeof(decoded), &v2_copy));
    CHECK(strcmp(v2_copy.slots[0].pi, "C0A1") == 0);

    // Invalid size / version must return false
    uint8_t bogus[16] = {0};
    CHECK(!ui_storage_decode_presets_blob(bogus, sizeof(bogus), &v2_copy));
    v1.version = 99U;
    CHECK(!ui_storage_decode_presets_blob(&v1, sizeof(v1), &v2_copy));

    // 2) Presenter state machine for Batch 3 views & controls
    mock_b3_t mock;
    memset(&mock, 0, sizeof(mock));
    ui_radio_backend_t be = {
        .ctx = &mock,
        .tune_freq_hz = b3_tune_hz,
        .switch_band = b3_switch_band,
        .set_polar_mode = b3_set_polar,
        .set_fmsi = b3_set_fmsi,
        .set_pi_squelch = b3_set_pi_sql,
        .set_long_ps_mode = b3_set_lps,
        .set_raw_rt = b3_set_raw_rt,
        .set_eon_ta_enabled = b3_set_eon_ta,
        .eon_ta_return_now = b3_eon_ret,
        .save_preset_pi = b3_save_preset_pi,
    };

    ui_vm_t *vm = calloc(1, sizeof(ui_vm_t));
    CHECK(vm != NULL);
    ui_presenter_init(vm, NULL, &v2_copy, 1000U);
    vm->radio.band = UI_BAND_FM;
    vm->radio.demod = UI_DEMOD_WFM;
    vm->radio.freq_khz = 98500U;
    vm->radio.freq_hz = 98500000U;
    vm->radio.fmsi_supported = true;
    vm->radio.fmsi_unlocked = true;
    vm->radio.rds_has_pi = true;
    strcpy(vm->radio.rds_pi, "D3A1");
    vm->radio.rds_has_ps = true;
    strcpy(vm->radio.rds_ps, "WDR 2");
    vm->radio.rds_has_long_ps = true;
    strcpy(vm->radio.rds_long_ps, "Westdeutscher Rundfunk 2");
    vm->radio.rds_af_method_b = true;
    vm->radio.rds_af_count = 3U;
    vm->radio.rds_af_list_khz[0] = 91800U;
    vm->radio.rds_af_is_regional[0] = true;
    vm->radio.rds_af_list_khz[1] = 94100U;
    vm->radio.rds_af_list_khz[2] = 99200U;

    // Long PS display policy formatting (PS ONLY / LONG PS / PS+LPS scroll)
    char ps_out[48];
    vm->radio.long_ps_mode = UI_LONG_PS_OFF;
    ui_format_ps_display(vm, ps_out, sizeof(ps_out));
    CHECK(strcmp(ps_out, "WDR 2") == 0);
    vm->radio.long_ps_mode = UI_LONG_PS_PREFER;
    ui_format_ps_display(vm, ps_out, sizeof(ps_out));
    CHECK(strcmp(ps_out, "Westdeutscher Rundfunk 2") == 0);
    vm->radio.long_ps_mode = UI_LONG_PS_SCROLL;
    ui_format_ps_display(vm, ps_out, sizeof(ps_out));
    CHECK(strstr(ps_out, "WDR 2 - Westdeutscher") != NULL);

    // Menu FM/RDS: Open RDS Stats -> inspect raw popup -> close -> back
    vm->view = UI_VIEW_MENU;
    vm->menu_group = UI_MENU_GRP_FM_RDS;
    vm->rds_stats.total_groups = 10U;
    vm->rds_stats.group_counts[4] = 7U; // 2A
    vm->rds_stats.last_frame[4].valid = true;
    vm->rds_stats.last_frame[4].block_a = 0xD3A1U;
    vm->rds_stats.last_frame[4].block_b = 0x2084U;
    vm->rds_stats.last_frame[4].block_c = 0x4142U;
    vm->rds_stats.last_frame[4].block_d = 0x4344U;
    vm->menu_cursor = 2U;
    CHECK(ui_menu_group_item_at(vm->menu_group, vm->menu_cursor) == UI_MENU_OPEN_RDS_STATS);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1100U);
    CHECK(vm->view == UI_VIEW_RDS_STATS && ui_presenter_input_context(vm) == UI_INPUT_CTX_RDS_STATS);
    CHECK(vm->rds_stats_cursor == 4U && !vm->rds_raw_popup);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1150U);
    CHECK(vm->rds_raw_popup);
    char raw_asc[9];
    ui_format_rds_raw_ascii(&vm->rds_stats.last_frame[4], raw_asc);
    CHECK(strstr(raw_asc, "ABCD") != NULL);
    ui_presenter_handle_action(vm, &be, UI_ACT_BACK, 0, 1200U);
    CHECK(!vm->rds_raw_popup && vm->view == UI_VIEW_RDS_STATS);
    ui_presenter_handle_action(vm, &be, UI_ACT_BACK, 0, 1250U);
    CHECK(vm->view == UI_VIEW_MENU);

    // Menu FM/RDS: Open AF List -> freeze snapshot -> audition 94.1 MHz -> return home 98.5 MHz
    vm->menu_cursor = 3U;
    CHECK(ui_menu_group_item_at(vm->menu_group, vm->menu_cursor) == UI_MENU_OPEN_AF_LIST);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1300U);
    CHECK(vm->view == UI_VIEW_AF_LIST && vm->af_view.frozen && vm->af_view.count == 3U);
    CHECK(vm->af_view.origin_freq_khz == 98500U);
    ui_presenter_handle_action(vm, &be, UI_ACT_NAV_DELTA, +1, 1350U);
    CHECK(vm->af_view.cursor == 1U);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1400U);
    CHECK(mock.last_freq_hz == 94100000U && vm->af_view.audition_khz == 94100U);
    CHECK(vm->af_view.count == 3U); // Frozen list preserved across retune!
    ui_presenter_handle_action(vm, &be, UI_ACT_RESCAN, 0, 1450U);
    CHECK(mock.last_freq_hz == 98500000U && vm->af_view.audition_khz == 0U);
    ui_presenter_handle_action(vm, &be, UI_ACT_BACK, 0, 1500U);
    CHECK(vm->view == UI_VIEW_MENU);

    // Menu FM/RDS: Open EON List -> TA return now -> tune linked EON
    vm->radio.rds_eon_count = 1U;
    vm->radio.rds_eon[0].pi = 0xD302U;
    strcpy(vm->radio.rds_eon[0].pi_hex, "D302");
    strcpy(vm->radio.rds_eon[0].ps, "WDR 4");
    vm->radio.rds_eon[0].mapped_freq_khz = 94600U;
    vm->radio.eon_ta_switched = true;
    vm->radio.eon_ta_origin_khz = 98500U;
    vm->radio.eon_ta_target_khz = 94600U;
    vm->radio.eon_ta_rem_sec = 6U;
    vm->menu_cursor = 4U;
    CHECK(ui_menu_group_item_at(vm->menu_group, vm->menu_cursor) == UI_MENU_OPEN_EON_LIST);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1550U);
    CHECK(vm->view == UI_VIEW_EON_LIST && ui_presenter_input_context(vm) == UI_INPUT_CTX_EON_LIST);
    ui_presenter_handle_action(vm, &be, UI_ACT_RESCAN, 0, 1600U);
    CHECK(mock.eon_return_calls == 1 && !vm->radio.eon_ta_switched);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1650U);
    CHECK(mock.last_freq_hz == 94600000U && vm->view == UI_VIEW_MAIN);

    // Menu FM/RDS: Polar Stereo (OFF->STEREO->MONO) & FMSI toggle & PI Squelch & Long PS & Raw RT & EON TA
    vm->view = UI_VIEW_MENU;
    vm->menu_group = UI_MENU_GRP_FM_RDS;
    vm->menu_cursor = 5U; // UI_MENU_LONG_PS_MODE
    CHECK(ui_menu_group_item_at(vm->menu_group, 5U) == UI_MENU_LONG_PS_MODE);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1700U);
    CHECK(mock.last_long_ps_mode == UI_LONG_PS_OFF);
    vm->menu_cursor = 6U; // UI_MENU_RAW_RT
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1710U);
    CHECK(mock.last_raw_rt && vm->radio.raw_rt_enabled);
    vm->menu_cursor = 7U; // UI_MENU_EON_TA_AUTO
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1720U);
    CHECK(mock.last_eon_ta_en && vm->radio.eon_ta_enabled);
    vm->menu_cursor = 8U; // UI_MENU_PI_SQUELCH
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1730U);
    CHECK(mock.last_pi_sql_en && vm->radio.pi_squelch_enabled);
    vm->menu_cursor = 9U; // UI_MENU_POLAR_STEREO
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1740U);
    CHECK(mock.last_polar_mode == UI_POLAR_STEREO && vm->radio.polar_active);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1750U);
    CHECK(mock.last_polar_mode == UI_POLAR_MONO);
    vm->menu_cursor = 10U; // UI_MENU_FMSI
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1760U);
    CHECK(mock.last_fmsi && vm->radio.fmsi_enabled);

    // Presets PI save & PI-SQL monitor activation
    vm->view = UI_VIEW_PRESETS;
    vm->preset_cursor = 1U;
    vm->radio.band = UI_BAND_FM;
    vm->radio.freq_khz = 98500U;
    ui_presenter_handle_action(vm, &be, UI_ACT_SAVE_PRESET, 0, 1800U);
    CHECK(mock.save_pi_calls == 1 && strcmp(mock.saved_pi, "D3A1") == 0);
    CHECK(strcmp(vm->presets.slots[1].pi, "D3A1") == 0);
    ui_presenter_handle_action(vm, &be, UI_ACT_PRESET_SEEK_PI, 0, 1850U);
    CHECK(vm->view == UI_VIEW_MAIN && vm->radio.pi_squelch_enabled);
    CHECK(strcmp(vm->radio.pi_squelch_target, "D3A1") == 0);
    CHECK(strcmp(mock.last_pi_sql_tgt, "D3A1") == 0);

    // Device > About screen & full-frame render sanity for all 4 new views + Polar badge
    vm->view = UI_VIEW_MENU;
    vm->menu_group = UI_MENU_GRP_DEVICE;
    vm->menu_cursor = 3U;
    CHECK(ui_menu_group_item_at(vm->menu_group, 3U) == UI_MENU_OPEN_ABOUT);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1900U);
    CHECK(vm->view == UI_VIEW_ABOUT && ui_presenter_input_context(vm) == UI_INPUT_CTX_ABOUT);

    strcpy(vm->about.chip_name, "TEA685x");
    vm->about.patch_version = 205U;
    vm->about.supports_fmsi = true;
    vm->about.fmsi_unlocked = true;
    vm->about.fmsi_enabled = true;
    strcpy(vm->about.board_id, "dp666");
    strcpy(vm->about.fw_version, "v0.1.0");

    static uint16_t band_buf[UI_GFX_SCREEN_W * UI_GFX_BAND_H];
    ui_gfx_t g;
    const ui_view_t b3_views[5] = {
        UI_VIEW_RDS_STATS, UI_VIEW_AF_LIST, UI_VIEW_EON_LIST, UI_VIEW_ABOUT, UI_VIEW_MAIN
    };
    vm->rds_raw_popup = true;
    vm->radio.polar_active = true;
    vm->radio.polar_locked = true;
    for (size_t v = 0; v < 5U; v++) {
        vm->view = b3_views[v];
        size_t lit = 0;
        for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
            ui_gfx_begin_band(&g, band_buf, UI_GFX_SCREEN_W, y, UI_GFX_BAND_H);
            ui_layout_render_band(vm, &g, 2000U);
            for (size_t i = 0; i < (size_t)(UI_GFX_SCREEN_W * UI_GFX_BAND_H); i++) {
                if (band_buf[i] != UI_COL_BG) lit++;
            }
        }
        CHECK(lit > 6000U);
    }

    free(vm);
    s_tests_passed++;
    return 0;
}

typedef struct {
    int log_calls;
    int clear_lb_calls;
    int eibi_calls;
    int factory_calls;
    int udp_calls;
    bool udp_val;
    int clear_preset_calls;
    int save_preset_calls;
} b4_mock_t;

static bool b4_log_current(void *ctx, const char *info) { (void)info; ((b4_mock_t *)ctx)->log_calls++; return true; }
static bool b4_clear_lb(void *ctx) { ((b4_mock_t *)ctx)->clear_lb_calls++; return true; }
static bool b4_set_udp(void *ctx, bool en) { b4_mock_t *m = (b4_mock_t *)ctx; m->udp_calls++; m->udp_val = en; return true; }
static bool b4_start_eibi(void *ctx) { ((b4_mock_t *)ctx)->eibi_calls++; return true; }
static bool b4_factory(void *ctx) { ((b4_mock_t *)ctx)->factory_calls++; return true; }
static bool b4_clear_preset(void *ctx, uint8_t idx) { (void)idx; ((b4_mock_t *)ctx)->clear_preset_calls++; return true; }
static bool b4_save_preset_pi(void *ctx, uint8_t idx, uint8_t band, uint32_t f, const char *l, const char *pi)
{ (void)idx; (void)band; (void)f; (void)l; (void)pi; ((b4_mock_t *)ctx)->save_preset_calls++; return true; }

static int test_batch4_themes_battery_tz_modal_views(void)
{
    // 1) Runtime palette switching across all 6 built-in themes + custom override hook
    uint16_t dark_bg = ui_gfx_palette()->bg;
    ui_gfx_set_theme(UI_THEME_DAYLIGHT);
    CHECK(ui_gfx_get_theme() == UI_THEME_DAYLIGHT);
    CHECK(ui_gfx_palette()->bg != dark_bg);
    CHECK(strcmp(ui_gfx_theme_name(UI_THEME_AMBER), "Amber") == 0);
    ui_theme_palette_t custom = *ui_gfx_palette();
    custom.accent = UI_RGB565(255, 0, 255);
    ui_gfx_set_custom_palette(&custom);
    CHECK(UI_COL_ACCENT == UI_RGB565(255, 0, 255));
    ui_gfx_set_custom_palette(NULL);
    ui_gfx_set_theme(UI_THEME_DARK_INSTRUMENT);

    // 2) ui_display_cfg_t v1 -> v2 lossless migration + sanitization
    ui_display_cfg_v1_t v1 = {
        .version = UI_STORAGE_VERSION_V1,
        .backlight_pct = 70U,
        .rotation = 1U,
        .fm_step_idx = 3U,
        .am_step_idx = 1U,
        .sleep_timeout_idx = 2U,
        .reserved = 0U,
    };
    ui_display_cfg_t cfg;
    CHECK(ui_storage_decode_cfg_blob(&v1, sizeof(v1), &cfg));
    CHECK(cfg.version == UI_STORAGE_VERSION);
    CHECK(cfg.backlight_pct == 70U && cfg.rotation == 1U && cfg.sleep_timeout_idx == 2U);
    CHECK(cfg.theme_idx == 0U && cfg.battery_mode == UI_BAT_DISPLAY_PCT && cfg.tz_offset_min == 0);

    cfg.theme_idx = 99U;
    cfg.battery_mode = 9U;
    cfg.tz_offset_min = 123; // not multiple of 30
    ui_storage_sanitize_cfg(&cfg);
    CHECK(cfg.theme_idx == 0U && cfg.battery_mode == UI_BAT_DISPLAY_PCT && cfg.tz_offset_min == 0);

    // 3) Battery floating-pin debounce & low-battery hysteresis (<3.35V on, >=3.42V off)
    ui_battery_filter_t bflt;
    ui_battery_filter_init(&bflt);
    ui_battery_filter_push_adc_mv(&bflt, 900U, 2U, 1U);   // 1800 mV floating -> rejected
    CHECK(!bflt.valid && !bflt.low_battery);
    ui_battery_filter_push_adc_mv(&bflt, 2400U, 2U, 1U);  // 4800 mV overrange -> rejected
    CHECK(!bflt.valid);
    ui_battery_filter_push_adc_mv(&bflt, 1650U, 2U, 1U);  // 3300 mV (1/3)
    CHECK(!bflt.valid);
    ui_battery_filter_push_adc_mv(&bflt, 1650U, 2U, 1U);  // 3300 mV (2/3)
    CHECK(!bflt.valid);
    ui_battery_filter_push_adc_mv(&bflt, 1650U, 2U, 1U);  // 3300 mV (3/3) -> valid & low!
    CHECK(bflt.valid && bflt.low_battery);
    // Rising slightly to 3380 mV stays in low-battery hysteresis band
    for (int i = 0; i < 4; i++) ui_battery_filter_push_adc_mv(&bflt, 1690U, 2U, 1U);
    CHECK(bflt.valid && bflt.low_battery);
    // Rising to 3440 mV clears low-battery warning
    for (int i = 0; i < 4; i++) ui_battery_filter_push_adc_mv(&bflt, 1720U, 2U, 1U);
    CHECK(bflt.valid && !bflt.low_battery);

    // 4) Local timezone offset wraparound & formatting
    uint8_t lh = 0U, lm = 0U;
    ui_apply_tz_offset(20U, 15U, 480, &lh, &lm); // 20:15 UTC + 8h -> 04:15
    CHECK(lh == 4U && lm == 15U);
    ui_apply_tz_offset(2U, 10U, -300, &lh, &lm); // 02:10 UTC - 5h -> 21:10
    CHECK(lh == 21U && lm == 10U);
    char tz_str[16];
    ui_format_tz_offset(330, tz_str, sizeof(tz_str));
    CHECK(strcmp(tz_str, "UTC+05:30") == 0);
    ui_format_tz_offset(-240, tz_str, sizeof(tz_str));
    CHECK(strcmp(tz_str, "UTC-04:00") == 0);

    // 5) Modal confirmation dialog for overwrite preset, clear preset, clear logbook, factory reset
    ui_vm_t *vm = calloc(1, sizeof(ui_vm_t));
    CHECK(vm != NULL);
    ui_preset_bank_t presets;
    ui_storage_default_presets(&presets);
    presets.slots[0].band = UI_BAND_FM;
    presets.slots[0].freq_khz = 101100U;
    strcpy(presets.slots[0].label, "OLD");
    ui_storage_default_cfg(&cfg);
    ui_presenter_init(vm, &cfg, &presets, 1000U);

    b4_mock_t m = {0};
    ui_radio_backend_t be = {
        .ctx = &m,
        .log_current = b4_log_current,
        .clear_logbook = b4_clear_lb,
        .set_logbook_udp = b4_set_udp,
        .start_eibi_download = b4_start_eibi,
        .factory_reset = b4_factory,
        .clear_preset = b4_clear_preset,
        .save_preset_pi = b4_save_preset_pi,
    };

    // Overwrite non-empty preset triggers modal (safe default NO -> cancel)
    vm->view = UI_VIEW_PRESETS;
    vm->preset_cursor = 0U;
    vm->radio.band = UI_BAND_FM;
    vm->radio.freq_khz = 99900U;
    ui_presenter_handle_action(vm, &be, UI_ACT_SAVE_PRESET, 0, 1100U);
    CHECK(vm->confirm.active && vm->confirm.kind == UI_CONFIRM_OVERWRITE_PRESET && !vm->confirm.confirm_yes);
    CHECK(ui_presenter_input_context(vm) == UI_INPUT_CTX_MENU);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1110U); // NO -> cancelled
    CHECK(!vm->confirm.active && m.save_preset_calls == 0);

    // Clear non-empty preset -> rotate to YES -> confirm executes
    ui_presenter_handle_action(vm, &be, UI_ACT_CLEAR_PRESET, 0, 1120U);
    CHECK(vm->confirm.active && vm->confirm.kind == UI_CONFIRM_CLEAR_PRESET);
    ui_presenter_handle_action(vm, &be, UI_ACT_NAV_DELTA, 1, 1130U);
    CHECK(vm->confirm.confirm_yes);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1140U);
    CHECK(!vm->confirm.active && m.clear_preset_calls == 1 && vm->presets.slots[0].freq_khz == 0U);

    // Logbook view: manual log + modal clear
    vm->view = UI_VIEW_LOGBOOK;
    vm->logbook.mounted = true;
    vm->logbook.record_count = 3U;
    vm->logbook.max_records = 1000U;
    vm->logbook.max_bytes = 131072U;
    ui_presenter_handle_action(vm, &be, UI_ACT_RESCAN, 0, 1200U);
    CHECK(m.log_calls == 1);
    ui_presenter_handle_action(vm, &be, UI_ACT_CLEAR_PRESET, 0, 1210U);
    CHECK(vm->confirm.active && vm->confirm.kind == UI_CONFIRM_CLEAR_LOGBOOK);
    ui_presenter_handle_action(vm, &be, UI_ACT_NAV_DELTA, 1, 1220U);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1230U);
    CHECK(!vm->confirm.active && m.clear_lb_calls == 1 && vm->logbook.record_count == 0U);

    // Device menu: Network view, Timezone, EiBi download, Logbook UDP, Factory Reset modal
    vm->view = UI_VIEW_MENU;
    vm->menu_group = UI_MENU_GRP_DEVICE;
    vm->menu_cursor = 5U; // UI_MENU_TIMEZONE
    CHECK(ui_menu_group_item_at(UI_MENU_GRP_DEVICE, 5U) == UI_MENU_TIMEZONE);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1300U);
    CHECK(vm->cfg.tz_offset_min == 30);
    vm->menu_cursor = 7U; // UI_MENU_EIBI_DOWNLOAD
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1310U);
    CHECK(m.eibi_calls == 1);
    vm->menu_cursor = 8U; // UI_MENU_LOGBOOK_UDP
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1320U);
    CHECK(m.udp_calls == 1 && m.udp_val);
    vm->menu_cursor = 9U; // UI_MENU_FACTORY_RESET
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1330U);
    CHECK(vm->confirm.active && vm->confirm.kind == UI_CONFIRM_FACTORY_RESET);
    ui_presenter_handle_action(vm, &be, UI_ACT_NAV_DELTA, 1, 1340U);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1350U);
    CHECK(!vm->confirm.active && m.factory_calls == 1 && vm->cfg.tz_offset_min == 0);

    // 6) Full-frame render sanity for Logbook, Network, Modal, and all 6 themes
    static uint16_t band_buf[UI_GFX_SCREEN_W * UI_GFX_BAND_H];
    ui_gfx_t g;
    vm->battery.valid = true;
    vm->battery.voltage_mv = 3280U;
    vm->battery.percent = 6U;
    vm->battery.low_battery = true;
    vm->cfg.battery_mode = UI_BAT_DISPLAY_VOLT;
    vm->radio.band = UI_BAND_SW;
    vm->radio.freq_khz = 6070U;
    vm->radio.eibi_has_match = true;
    strcpy(vm->radio.eibi_station, "BBC World Service");
    strcpy(vm->radio.eibi_window, "1200-1400");
    const ui_view_t views[3] = { UI_VIEW_MAIN, UI_VIEW_LOGBOOK, UI_VIEW_NETWORK };
    for (uint8_t t = 0U; t < UI_THEME_COUNT; t++) {
        vm->cfg.theme_idx = t;
        vm->view = views[t % 3U];
        vm->confirm.active = (t == 5U);
        size_t lit = 0;
        for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
            ui_gfx_begin_band(&g, band_buf, UI_GFX_SCREEN_W, y, UI_GFX_BAND_H);
            ui_layout_render_band(vm, &g, 2000U);
            uint16_t bg_c = UI_COL_BG;
            for (size_t i = 0; i < (size_t)(UI_GFX_SCREEN_W * UI_GFX_BAND_H); i++) {
                if (band_buf[i] != bg_c) lit++;
            }
        }
        CHECK(lit > 4000U);
    }

    free(vm);
    s_tests_passed++;
    return 0;
}

static int s_mock_dsp_ring_iq_stops;
static void mock_dsp_ring_iq_stop(void *ctx)
{
    (void)ctx;
    s_mock_dsp_ring_iq_stops++;
}

static int test_dsp_ring_iq_waterfall_view_and_states(void)
{
    ui_vm_t *vm = (ui_vm_t *)calloc(1, sizeof(ui_vm_t));
    CHECK(vm != NULL);
    ui_display_cfg_t cfg;
    ui_preset_bank_t presets;
    ui_storage_default_cfg(&cfg);
    ui_storage_default_presets(&presets);
    ui_presenter_init(vm, &cfg, &presets, 1000U);

    mock_be_t mb;
    memset(&mb, 0, sizeof(mb));
    ui_radio_backend_t be = {
        .ctx = &mb,
        .tune_freq = mock_tune,
        .tune_freq_hz = mock_tune_hz,
        .set_demod = mock_set_demod,
        .dsp_ring_iq_stop = mock_dsp_ring_iq_stop,
    };
    s_mock_dsp_ring_iq_stops = 0;

    // 1. Existing menu indices stay intact; UI_MENU_OPEN_DSP_RING_IQ reachable from Tuner & AM/SW.
    uint8_t tuner_n = ui_menu_group_item_count(UI_MENU_GRP_TUNER);
    uint8_t am_n = ui_menu_group_item_count(UI_MENU_GRP_AM_SW);
    CHECK(tuner_n >= 2U && ui_menu_group_item_at(UI_MENU_GRP_TUNER, (uint8_t)(tuner_n - 2U)) == UI_MENU_OPEN_DSP_RING_IQ);
    CHECK(am_n >= 2U && ui_menu_group_item_at(UI_MENU_GRP_AM_SW, (uint8_t)(am_n - 2U)) == UI_MENU_OPEN_DSP_RING_IQ);

    // 2. Opening from FM WFM honestly reports REQUIRES_NON_WFM.
    vm->radio.band = UI_BAND_FM;
    vm->radio.demod = UI_DEMOD_WFM;
    vm->radio.freq_hz = 98100000U;
    vm->view = UI_VIEW_MENU;
    vm->menu_group = UI_MENU_GRP_TUNER;
    vm->menu_cursor = (uint8_t)(tuner_n - 2U);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, 1100U);
    CHECK(vm->view == UI_VIEW_DSP_RING_IQ);
    CHECK(ui_presenter_input_context(vm) == UI_INPUT_CTX_DSP_RING_IQ);
    CHECK(vm->dsp_ring_iq.status == UI_DSP_RING_IQ_REQUIRES_NON_WFM);
    CHECK(vm->dsp_ring_iq.reset_pending);

    // Exit stops hook cleanly.
    ui_presenter_handle_action(vm, &be, UI_ACT_BACK, 0, 1200U);
    CHECK(vm->view == UI_VIEW_MAIN);
    CHECK(s_mock_dsp_ring_iq_stops == 1);

    // 3. Re-enter in SW USB mode using global toggle, test zoom/theme/tune/rescan.
    vm->radio.band = UI_BAND_SW;
    vm->radio.demod = UI_DEMOD_USB;
    vm->radio.freq_khz = 7050U;
    vm->radio.freq_hz = 7050000U;
    ui_presenter_handle_action(vm, &be, UI_ACT_DSP_RING_IQ_TOGGLE, 0, 1300U);
    CHECK(vm->view == UI_VIEW_DSP_RING_IQ);
    CHECK(vm->dsp_ring_iq.status == UI_DSP_RING_IQ_PENDING);
    CHECK(vm->dsp_ring_iq.zoom == 0U);

    // Attach compact waterfall buffer (4-bit packed: 64 * 159 = 10,176 bytes).
    uint8_t *wf_buf = (uint8_t *)calloc(UI_DSP_RING_IQ_WF_ROWS, UI_DSP_RING_IQ_WF_PACKED_BYTES);
    CHECK(wf_buf != NULL);
    ui_dsp_ring_iq_attach_wf_buf(vm, wf_buf, UI_DSP_RING_IQ_WF_ROWS);
    CHECK(!vm->dsp_ring_iq.wf_alloc_failed);

    // Push more frames than capacity to verify ring wraparound with zero corruption.
    ui_dsp_ring_iq_frame_t frame;
    memset(&frame, 0, sizeof(frame));
    frame.patch_version = 205U;
    frame.experimental = true;
    frame.has_view_start = true;
    frame.sample_rate_hz = 40625U;
    frame.center_hz = 7050000;
    frame.dial_hz = 7050000;
    frame.span_hz = 40000;
    frame.origin_hz = 7050000;
    frame.view_start_hz = 7030000;
    frame.cursor_px = (int16_t)(UI_DSP_RING_IQ_WIDTH / 2U); // 159 -> screen x=160
    frame.sideband = 1;
    frame.filter_hz = 2400;
    frame.zoom = 0U;
    frame.inverted = true;
    frame.peak_snr_db10 = 214;
    frame.floor_dbfs10 = -952;

    for (uint32_t f = 0; f < UI_DSP_RING_IQ_WF_ROWS + 10U; f++) {
        uint8_t marker = (uint8_t)((f % 15U) + 1U);
        for (uint16_t i = 0; i < UI_DSP_RING_IQ_POINTS; i++) {
            if (i == 0U) {
                frame.wf_row[i] = 13U; // -20 kHz left edge sentinel
            } else if (i == 250U) {
                frame.wf_row[i] = marker;
            } else if (i == 500U) {
                frame.wf_row[i] = 9U;  // +20 kHz right edge sentinel
            } else {
                frame.wf_row[i] = (uint8_t)(i % 4U);
            }
        }
        for (uint16_t x = 0; x < UI_DSP_RING_IQ_WIDTH; x++) {
            frame.trace[x] = (uint8_t)((x == 159U) ? 240U : ((x + f) % 80U));
        }
        ui_dsp_ring_iq_push_frame(vm, &frame, 0xFFFFFFF0U + f * 100U);
    }
    CHECK(vm->dsp_ring_iq.valid);
    CHECK(vm->dsp_ring_iq.experimental);
    CHECK(vm->dsp_ring_iq.wf_count == UI_DSP_RING_IQ_WF_ROWS);
    // Exact full 318px edge-to-edge mapping: x=0 -> bin 0 (13), x=317 -> bin 500 (9).
    CHECK(ui_dsp_ring_iq_wf_code_at(vm, 0U, 0U) == 13U);
    CHECK(ui_dsp_ring_iq_wf_code_at(vm, 0U, UI_DSP_RING_IQ_WIDTH - 1U) == 9U);
    // Newest row (age=0) holds marker from last frame (73 % 15 + 1 = 14).
    uint8_t newest_center = ui_dsp_ring_iq_wf_code_at(vm, 0U, (uint16_t)(UI_DSP_RING_IQ_WIDTH / 2U));
    CHECK(newest_center == (uint8_t)(((UI_DSP_RING_IQ_WF_ROWS + 9U) % 15U) + 1U));
    // Oldest retained row (age=63) holds marker from frame 10 (10 % 15 + 1 = 11).
    uint8_t oldest_center = ui_dsp_ring_iq_wf_code_at(vm, (uint16_t)(UI_DSP_RING_IQ_WF_ROWS - 1U),
                                                  (uint16_t)(UI_DSP_RING_IQ_WIDTH / 2U));
    CHECK(oldest_center == (uint8_t)((10U % 15U) + 1U));
    // Out-of-bounds read returns 0 safely.
    CHECK(ui_dsp_ring_iq_wf_code_at(vm, UI_DSP_RING_IQ_WF_ROWS, 10U) == 0U);
    CHECK(ui_dsp_ring_iq_wf_code_at(vm, 0U, UI_DSP_RING_IQ_WIDTH) == 0U);

    // 4. Full 320x240 band rendering across live V205 EXP, stale wrap-safe, tick alignment.
    uint16_t band_buf[UI_GFX_SCREEN_W * UI_GFX_BAND_H];
    ui_gfx_t g;
    const uint32_t last_ms = vm->dsp_ring_iq.last_frame_ms; // post-wrap past 0xFFFFFFFF
    uint32_t test_times[2] = { last_ms + 100U, last_ms + UI_DSP_RING_IQ_STALE_MS + 50U };
    for (int ti = 0; ti < 2; ti++) {
        size_t lit = 0U;
        uint16_t bg_c = UI_COL_BG;
        for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
            ui_gfx_begin_band(&g, band_buf, UI_GFX_SCREEN_W, y, UI_GFX_BAND_H);
            ui_layout_render_band(vm, &g, test_times[ti]);
            for (size_t i = 0; i < (size_t)(UI_GFX_SCREEN_W * UI_GFX_BAND_H); i++) {
                if (band_buf[i] != bg_c) lit++;
            }
        }
        CHECK(lit > 5000U);
    }

    // Verify 0 kHz axis tick (y=94) aligns to exact dial cursor pixel (1 + cursor_px).
    int16_t test_cursors[2] = { 159, 120 };
    for (int ci = 0; ci < 2; ci++) {
        vm->dsp_ring_iq.cursor_px = test_cursors[ci];
        int16_t expect_x = (int16_t)(1 + test_cursors[ci]);
        ui_gfx_begin_band(&g, band_buf, UI_GFX_SCREEN_W, 80, UI_GFX_BAND_H);
        ui_layout_render_band(vm, &g, last_ms + 50U);
        const uint16_t *tick_row = band_buf + (size_t)(94 - 80) * (size_t)UI_GFX_SCREEN_W;
        CHECK(tick_row[expect_x] == UI_COL_RED);
        CHECK(tick_row[expect_x - 1] != UI_COL_RED);
        CHECK(tick_row[expect_x + 1] != UI_COL_RED);
    }
    vm->dsp_ring_iq.cursor_px = 159;

    // Verify negative / sub-floor peak SNR is preserved (never clamped to 0.0 dB).
    frame.peak_snr_db10 = -32;
    frame.floor_dbfs10 = -1085;
    ui_dsp_ring_iq_push_frame(vm, &frame, last_ms + 120U);
    CHECK(vm->dsp_ring_iq.peak_snr_db10 == -32);
    CHECK(vm->dsp_ring_iq.floor_dbfs10 == -1085);
    ui_gfx_begin_band(&g, band_buf, UI_GFX_SCREEN_W, 180, UI_GFX_BAND_H);
    ui_layout_render_band(vm, &g, last_ms + 120U);

    // Zoom cycle 40k -> 20k -> 10k -> 5k -> 40k clears waterfall and updates span.
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, last_ms + 200U);
    CHECK(vm->dsp_ring_iq.zoom == 1U && vm->dsp_ring_iq.span_hz == 20000 && vm->dsp_ring_iq.wf_count == 0U);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, last_ms + 210U);
    CHECK(vm->dsp_ring_iq.zoom == 2U && vm->dsp_ring_iq.span_hz == 10000);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, last_ms + 220U);
    CHECK(vm->dsp_ring_iq.zoom == 3U && vm->dsp_ring_iq.span_hz == 5000);
    ui_presenter_handle_action(vm, &be, UI_ACT_CONFIRM, 0, last_ms + 230U);
    CHECK(vm->dsp_ring_iq.zoom == 0U && vm->dsp_ring_iq.span_hz == 40000);

    // Theme cycle Cobalt -> Amber -> Classic -> Cobalt.
    CHECK(vm->dsp_ring_iq.theme == 1U);
    ui_presenter_handle_action(vm, &be, UI_ACT_SPEC_SCALE_TOGGLE, 0, last_ms + 240U);
    CHECK(vm->dsp_ring_iq.theme == 2U);
    ui_presenter_handle_action(vm, &be, UI_ACT_SPEC_SCALE_TOGGLE, 0, last_ms + 250U);
    CHECK(vm->dsp_ring_iq.theme == 0U);
    ui_presenter_handle_action(vm, &be, UI_ACT_SPEC_SCALE_TOGGLE, 0, last_ms + 260U);
    CHECK(vm->dsp_ring_iq.theme == 1U);

    // Verify shifted view_start_hz (non-centered anchor) matches Layer 1 axis formula.
    frame.has_view_start = true;
    frame.view_start_hz = 7030000 + 800; // anchor shifted +800 Hz (+10 bins)
    frame.zoom = 0U;
    for (uint16_t i = 0; i < UI_DSP_RING_IQ_POINTS; i++) {
        frame.wf_row[i] = (i == 260U) ? 12U : 1U;
    }
    ui_dsp_ring_iq_push_frame(vm, &frame, last_ms + 265U);
    CHECK(ui_dsp_ring_iq_wf_code_at(vm, 0U, (uint16_t)(UI_DSP_RING_IQ_WIDTH / 2U)) == 12U);
    // Out-of-range right edge (+20.8 kHz > +20 kHz) must be 0.
    CHECK(ui_dsp_ring_iq_wf_code_at(vm, 0U, UI_DSP_RING_IQ_WIDTH - 1U) == 0U);

    // Rotary tuning adjusts frequency, clears stale waterfall rows, and flags reset.
    vm->dsp_ring_iq.reset_pending = false;
    CHECK(vm->dsp_ring_iq.wf_count > 0U);
    uint32_t before_hz = vm->radio.freq_hz;
    ui_presenter_handle_action(vm, &be, UI_ACT_NAV_DELTA, 2, last_ms + 270U);
    CHECK(vm->view == UI_VIEW_DSP_RING_IQ);
    CHECK(vm->radio.freq_hz > before_hz);
    CHECK(vm->dsp_ring_iq.wf_count == 0U);
    CHECK(vm->dsp_ring_iq.reset_pending);
    CHECK(vm->dsp_ring_iq.dial_hz == (int32_t)vm->radio.freq_hz);

    // Rescan resets waterfall and flags re-arm.
    ui_dsp_ring_iq_push_frame(vm, &frame, last_ms + 280U);
    CHECK(vm->dsp_ring_iq.wf_count == 1U);
    ui_presenter_handle_action(vm, &be, UI_ACT_RESCAN, 0, last_ms + 290U);
    CHECK(vm->dsp_ring_iq.reset_pending);
    CHECK(vm->dsp_ring_iq.wf_count == 0U);
    CHECK(!vm->dsp_ring_iq.valid);

    // Fallback states (wf_alloc_failed, ERROR, UNSUPPORTED, NO_MEM) render cleanly.
    ui_dsp_ring_iq_attach_wf_buf(vm, NULL, 0U);
    CHECK(vm->dsp_ring_iq.wf_alloc_failed);
    ui_dsp_ring_iq_push_frame(vm, &frame, last_ms + 300U); // must not crash with NULL buffer
    CHECK(vm->dsp_ring_iq.valid && vm->dsp_ring_iq.wf_count == 0U);

    ui_dsp_ring_iq_status_t err_states[3] = {
        UI_DSP_RING_IQ_ERROR,
        UI_DSP_RING_IQ_UNSUPPORTED,
        UI_DSP_RING_IQ_NO_MEM,
    };
    for (int si = 0; si < 3; si++) {
        vm->dsp_ring_iq.valid = false;
        vm->dsp_ring_iq.status = err_states[si];
        vm->dsp_ring_iq.error_code = 16;
        for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
            ui_gfx_begin_band(&g, band_buf, UI_GFX_SCREEN_W, y, UI_GFX_BAND_H);
            ui_layout_render_band(vm, &g, last_ms + 310U);
        }
    }

    // Switching to MPX via global shortcut stops DSP Ring IQ hook.
    ui_presenter_handle_action(vm, &be, UI_ACT_MPX_TOGGLE, 0, last_ms + 320U);
    CHECK(vm->view == UI_VIEW_MPX);
    CHECK(s_mock_dsp_ring_iq_stops == 2);

    // Re-enter via global toggle and trigger auto-sleep to verify clean hook stop.
    ui_presenter_handle_action(vm, &be, UI_ACT_DSP_RING_IQ_TOGGLE, 0, last_ms + 330U);
    CHECK(vm->view == UI_VIEW_DSP_RING_IQ);
    vm->cfg.sleep_timeout_idx = 1U; // 30 s
    vm->last_activity_ms = last_ms + 330U;
    ui_presenter_tick(vm, &be, last_ms + 330U + 31000U);
    CHECK(vm->sleeping);
    CHECK(s_mock_dsp_ring_iq_stops == 3);
    CHECK(vm->dsp_ring_iq.reset_pending);

    // Wake back up before testing Scope 3-layer bounds, knob modes, and INFO cycle.
    vm->sleeping = false;
    vm->view = UI_VIEW_DSP_RING_IQ;
    vm->last_activity_ms = last_ms + 330U;

    // Verify Scope 3-layer geometry bounds: Top bar (0..27 = 28px),
    // Center stage (28..197 = 170px), Bottom bar (198..239 = 42px).
    {
        vm->dsp_ring_iq.status = UI_DSP_RING_IQ_LIVE;
        vm->dsp_ring_iq.valid = true;
        vm->dsp_ring_iq.knob_mode = UI_SCOPE_KNOB_TUNE;
        ui_gfx_begin_band(&g, band_buf, UI_GFX_SCREEN_W, 20, UI_GFX_BAND_H);
        ui_layout_render_band(vm, &g, last_ms + 60U);
        // Top bar divider line at y=27
        const uint16_t *top_div = band_buf + (size_t)(27 - 20) * (size_t)UI_GFX_SCREEN_W;
        CHECK(top_div[0] == UI_COL_BORDER && top_div[160] == UI_COL_BORDER);

        ui_gfx_begin_band(&g, band_buf, UI_GFX_SCREEN_W, 190, UI_GFX_BAND_H);
        ui_layout_render_band(vm, &g, last_ms + 60U);
        // Bottom bar divider line at y=198
        const uint16_t *bot_div = band_buf + (size_t)(198 - 190) * (size_t)UI_GFX_SCREEN_W;
        CHECK(bot_div[0] == UI_COL_BORDER && bot_div[160] == UI_COL_BORDER);
    }

    // Verify single-encoder knob context cycling: TUNE -> ZOOM -> BW -> TUNE.
    CHECK(vm->dsp_ring_iq.knob_mode == UI_SCOPE_KNOB_TUNE);
    CHECK(strcmp(ui_dsp_ring_iq_knob_mode_name(UI_SCOPE_KNOB_TUNE), "TUNE") == 0);
    CHECK(strcmp(ui_dsp_ring_iq_knob_mode_name(UI_SCOPE_KNOB_ZOOM), "ZOOM") == 0);
    CHECK(strcmp(ui_dsp_ring_iq_knob_mode_name(UI_SCOPE_KNOB_BW), "BW") == 0);
    ui_presenter_handle_action(vm, &be, UI_ACT_KNOB_MODE_NEXT, 0, last_ms + 331U);
    CHECK(vm->dsp_ring_iq.knob_mode == UI_SCOPE_KNOB_ZOOM);
    ui_presenter_handle_action(vm, &be, UI_ACT_NAV_DELTA, 1, last_ms + 332U);
    CHECK(vm->dsp_ring_iq.zoom == 1U && vm->dsp_ring_iq.span_hz == 20000);
    ui_presenter_handle_action(vm, &be, UI_ACT_NAV_DELTA, -1, last_ms + 333U);
    CHECK(vm->dsp_ring_iq.zoom == 0U && vm->dsp_ring_iq.span_hz == 40000);

    ui_presenter_handle_action(vm, &be, UI_ACT_KNOB_MODE_NEXT, 0, last_ms + 334U);
    CHECK(vm->dsp_ring_iq.knob_mode == UI_SCOPE_KNOB_BW);
    uint8_t prev_am_filt = vm->radio.am_filter;
    ui_presenter_handle_action(vm, &be, UI_ACT_NAV_DELTA, 1, last_ms + 335U);
    CHECK(vm->radio.am_filter != prev_am_filt);

    ui_presenter_handle_action(vm, &be, UI_ACT_KNOB_MODE_NEXT, 0, last_ms + 336U);
    CHECK(vm->dsp_ring_iq.knob_mode == UI_SCOPE_KNOB_TUNE);

    // Render all 3 knob-mode states for visual/buffer safety.
    for (uint8_t km = 0U; km < UI_SCOPE_KNOB_COUNT; km++) {
        vm->dsp_ring_iq.knob_mode = km;
        ui_gfx_begin_band(&g, band_buf, UI_GFX_SCREEN_W, 200, UI_GFX_BAND_H);
        ui_layout_render_band(vm, &g, last_ms + 337U);
    }
    vm->dsp_ring_iq.knob_mode = UI_SCOPE_KNOB_TUNE;

    // Verify INFO cycling from Scope: DSP Ring IQ -> Info Detail -> Band Sweep -> DSP Ring IQ.
    vm->sleeping = false;
    vm->view = UI_VIEW_DSP_RING_IQ;
    ui_presenter_handle_action(vm, &be, UI_ACT_INFO_CYCLE, 0, last_ms + 340U);
    CHECK(vm->view == UI_VIEW_INFO_DETAIL);
    CHECK(ui_presenter_input_context(vm) == UI_INPUT_CTX_INFO_DETAIL);
    // Render Info Detail in both FM and AM/SW states.
    vm->radio.band = UI_BAND_FM;
    vm->radio.demod = UI_DEMOD_WFM;
    strcpy(vm->radio.rds_rt_plus, "TITLE: Test");
    for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
        ui_gfx_begin_band(&g, band_buf, UI_GFX_SCREEN_W, y, UI_GFX_BAND_H);
        ui_layout_render_band(vm, &g, last_ms + 341U);
    }
    vm->radio.band = UI_BAND_SW;
    vm->radio.demod = UI_DEMOD_USB;
    for (int16_t y = 0; y < UI_GFX_SCREEN_H; y = (int16_t)(y + UI_GFX_BAND_H)) {
        ui_gfx_begin_band(&g, band_buf, UI_GFX_SCREEN_W, y, UI_GFX_BAND_H);
        ui_layout_render_band(vm, &g, last_ms + 342U);
    }
    ui_presenter_handle_action(vm, &be, UI_ACT_INFO_CYCLE, 0, last_ms + 343U);
    CHECK(vm->view == UI_VIEW_SPECTRUM);
    ui_presenter_handle_action(vm, &be, UI_ACT_INFO_CYCLE, 0, last_ms + 344U);
    CHECK(vm->view == UI_VIEW_DSP_RING_IQ);

    // Verify INFO cycling from Main: Main -> Info Detail -> Band Sweep -> Main.
    vm->view = UI_VIEW_MAIN;
    ui_presenter_handle_action(vm, &be, UI_ACT_INFO_CYCLE, 0, last_ms + 345U);
    CHECK(vm->view == UI_VIEW_INFO_DETAIL);
    ui_presenter_handle_action(vm, &be, UI_ACT_INFO_CYCLE, 0, last_ms + 346U);
    CHECK(vm->view == UI_VIEW_SPECTRUM);
    ui_presenter_handle_action(vm, &be, UI_ACT_INFO_CYCLE, 0, last_ms + 347U);
    CHECK(vm->view == UI_VIEW_MAIN);

    free(wf_buf);
    free(vm);
    s_tests_passed++;
    return 0;
}

static void dispatch_hw_key(ui_vm_t *vm, const ui_radio_backend_t *be,
                            ui_key_id_t key, ui_btn_event_t ev, uint32_t now_ms)
{
    ui_input_raw_poll_t raw;
    ui_action_batch_t batch;
    memset(&raw, 0, sizeof(raw));
    memset(&batch, 0, sizeof(batch));
    raw.key_events[key] = ev;
    ui_input_map_common_actions(ui_presenter_input_context(vm), &raw, &batch);
    for (uint8_t i = 0; i < batch.count; i++) {
        ui_presenter_handle_action(vm, be, batch.items[i].action, batch.items[i].value, now_ms);
    }
}

static int test_hw_input_info_cycle_and_back(void)
{
    ui_vm_t *vm = (ui_vm_t *)calloc(1, sizeof(*vm));
    CHECK(vm != NULL);
    ui_display_cfg_t cfg;
    ui_storage_default_cfg(&cfg);
    ui_preset_bank_t presets;
    ui_storage_default_presets(&presets);
    ui_presenter_init(vm, &cfg, &presets, 1000U);

    mock_be_t mock;
    memset(&mock, 0, sizeof(mock));
    ui_radio_backend_t be;
    memset(&be, 0, sizeof(be));
    be.ctx = &mock;
    vm->radio.band = UI_BAND_FM;
    vm->radio.demod = UI_DEMOD_WFM;

    // 1. Hardware MODE short cycle from MAIN: Main -> Info Detail -> Spectrum -> Main.
    CHECK(vm->view == UI_VIEW_MAIN);
    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_SHORT, 1010U);
    CHECK(vm->view == UI_VIEW_INFO_DETAIL);
    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_SHORT, 1020U);
    CHECK(vm->view == UI_VIEW_SPECTRUM);
    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_SHORT, 1030U);
    CHECK(vm->view == UI_VIEW_MAIN);

    // 2. Hardware MODE short cycle from Scope: DSP Ring IQ -> Info Detail -> Spectrum -> DSP Ring IQ.
    vm->radio.band = UI_BAND_SW;
    vm->radio.demod = UI_DEMOD_USB;
    ui_presenter_handle_action(vm, &be, UI_ACT_DSP_RING_IQ_TOGGLE, 0, 1040U);
    CHECK(vm->view == UI_VIEW_DSP_RING_IQ);
    dispatch_hw_key(vm, &be, UI_KEY_BAND, UI_BTN_EVENT_LONG, 1045U);
    CHECK(vm->dsp_ring_iq.knob_mode == UI_SCOPE_KNOB_ZOOM);
    dispatch_hw_key(vm, &be, UI_KEY_BAND, UI_BTN_EVENT_LONG, 1046U);
    CHECK(vm->dsp_ring_iq.knob_mode == UI_SCOPE_KNOB_BW);
    dispatch_hw_key(vm, &be, UI_KEY_BAND, UI_BTN_EVENT_LONG, 1047U);
    CHECK(vm->dsp_ring_iq.knob_mode == UI_SCOPE_KNOB_TUNE);

    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_SHORT, 1050U);
    CHECK(vm->view == UI_VIEW_INFO_DETAIL);
    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_SHORT, 1060U);
    CHECK(vm->view == UI_VIEW_SPECTRUM);
    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_SHORT, 1070U);
    CHECK(vm->view == UI_VIEW_DSP_RING_IQ);

    // 3. Hardware BACK (MODE long) returns secondary pages cleanly to Scope.
    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_SHORT, 1080U);
    CHECK(vm->view == UI_VIEW_INFO_DETAIL);
    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_LONG, 1090U);
    CHECK(vm->view == UI_VIEW_DSP_RING_IQ);

    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_SHORT, 1100U);
    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_SHORT, 1110U);
    CHECK(vm->view == UI_VIEW_SPECTRUM);
    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_LONG, 1120U);
    CHECK(vm->view == UI_VIEW_DSP_RING_IQ);

    // 4. Opening Spectrum via Menu after a Scope cycle must reset return target to MAIN.
    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_LONG, 1130U); // exit DSP Ring IQ -> MAIN
    CHECK(vm->view == UI_VIEW_MAIN);
    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_LONG, 1140U); // MAIN -> MENU
    CHECK(vm->view == UI_VIEW_MENU && vm->menu_group == UI_MENU_GRP_ROOT);
    dispatch_hw_key(vm, &be, UI_KEY_ROTARY, UI_BTN_EVENT_SHORT, 1150U); // open TUNER group
    CHECK(vm->menu_group == UI_MENU_GRP_TUNER);
    vm->menu_cursor = 1U; // UI_MENU_OPEN_SPECTRUM
    CHECK(ui_menu_group_item_at(UI_MENU_GRP_TUNER, vm->menu_cursor) == UI_MENU_OPEN_SPECTRUM);
    dispatch_hw_key(vm, &be, UI_KEY_ROTARY, UI_BTN_EVENT_SHORT, 1160U);
    CHECK(vm->view == UI_VIEW_SPECTRUM);
    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_SHORT, 1170U);
    CHECK(vm->view == UI_VIEW_MAIN);

    // 5. Presets remain reachable from hardware keys via MENU -> TUNER -> Presets.
    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_LONG, 1180U);
    CHECK(vm->view == UI_VIEW_MENU);
    dispatch_hw_key(vm, &be, UI_KEY_ROTARY, UI_BTN_EVENT_SHORT, 1190U);
    CHECK(vm->menu_group == UI_MENU_GRP_TUNER);
    vm->menu_cursor = 9U; // UI_MENU_OPEN_PRESETS
    CHECK(ui_menu_group_item_at(UI_MENU_GRP_TUNER, vm->menu_cursor) == UI_MENU_OPEN_PRESETS);
    dispatch_hw_key(vm, &be, UI_KEY_ROTARY, UI_BTN_EVENT_SHORT, 1200U);
    CHECK(vm->view == UI_VIEW_PRESETS);
    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_SHORT, 1210U); // Presets -> Spectrum
    CHECK(vm->view == UI_VIEW_SPECTRUM);
    dispatch_hw_key(vm, &be, UI_KEY_MODE, UI_BTN_EVENT_SHORT, 1220U); // Spectrum -> Main
    CHECK(vm->view == UI_VIEW_MAIN);

    free(vm);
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
    if (test_v3_modes_airband_decoder_and_keylock() != 0) return 1;
    if (test_batch1_mpx_bw_preview_squelch_and_grouped_menu() != 0) return 1;
    if (test_batch2_am_nr_rds_mode_dxscan_and_sw_grid() != 0) return 1;
    if (test_batch3_rds_suite_pi_squelch_polar_fmsi_about() != 0) return 1;
    if (test_batch4_themes_battery_tz_modal_views() != 0) return 1;
    if (test_dsp_ring_iq_waterfall_view_and_states() != 0) return 1;
    if (test_hw_input_info_cycle_and_back() != 0) return 1;

    printf("Board & 4-layer UI unit tests: %d passed, 0 failed\n", s_tests_passed);
    return 0;
}
