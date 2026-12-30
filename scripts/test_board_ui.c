// Host-side unit tests for multi-board BSP config, PE5PVB UI input state
// machines, battery filter, band-buffered RGB565 renderer, UI storage rules,
// and RDS MS/AF decoding.
//
// Build & run:
//   cc -Wall -Wextra -Werror -O2 -Imain -Imain/ui -Icomponents/tef6686 \
//      -Icomponents/tuner_frontend scripts/test_board_ui.c \
//      main/ui/ui_input_logic.c main/ui/ui_gfx.c main/ui/ui_storage.c \
//      components/tuner_frontend/rds_decoder.c -o /tmp/test_board_ui && /tmp/test_board_ui

#include "board_config.h"
#include "rds_decoder.h"
#include "ui_gfx.h"
#include "ui_input_logic.h"
#include "ui_storage.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int s_tests_passed = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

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

    // 4-step clockwise quadrature sequence: 00 -> 10 -> 11 -> 01 -> 00 => +1 detent
    CHECK(ui_rotary_sm_step(&sm, 0x02) == 0);
    CHECK(ui_rotary_sm_step(&sm, 0x03) == 0);
    CHECK(ui_rotary_sm_step(&sm, 0x01) == 0);
    CHECK(ui_rotary_sm_step(&sm, 0x00) == +1);

    // Contact bounce (00 -> 10 -> 00) must produce zero detents
    CHECK(ui_rotary_sm_step(&sm, 0x02) == 0);
    CHECK(ui_rotary_sm_step(&sm, 0x00) == 0);
    CHECK(sm.quarter_accum == 0);

    // Invalid 2-bit jump (00 -> 11) must be ignored
    CHECK(ui_rotary_sm_step(&sm, 0x03) == 0);

    // 4-step counter-clockwise sequence from 11: 11 -> 10 -> 00 -> 01 -> 11 => -1 detent
    ui_rotary_sm_init(&sm, 0x03);
    CHECK(ui_rotary_sm_step(&sm, 0x02) == 0);
    CHECK(ui_rotary_sm_step(&sm, 0x00) == 0);
    CHECK(ui_rotary_sm_step(&sm, 0x01) == 0);
    CHECK(ui_rotary_sm_step(&sm, 0x03) == -1);

    // Velocity acceleration curve
    CHECK(ui_rotary_sm_accelerate(&sm, +1, 1000) == +1); // First detent -> x1
    CHECK(ui_rotary_sm_accelerate(&sm, +1, 1200) == +1); // Slow (200ms) -> x1
    CHECK(ui_rotary_sm_accelerate(&sm, +1, 1260) == +2); // Medium (60ms) -> x2
    CHECK(ui_rotary_sm_accelerate(&sm, -1, 1280) == -5); // Fast (20ms) -> x5
    s_tests_passed++;
    return 0;
}

static int test_button_sm(void)
{
    ui_button_sm_t btn;
    ui_button_sm_init(&btn);

    // Short glitch (<25ms) ignored
    CHECK(ui_button_sm_update(&btn, true, 100) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, false, 115) == UI_BTN_EVENT_NONE);

    // Clean short press (~150ms)
    CHECK(ui_button_sm_update(&btn, true, 200) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, true, 230) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, false, 350) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, false, 380) == UI_BTN_EVENT_SHORT);

    // Long press (>=650ms): fires LONG once while held, never fires SHORT on release
    CHECK(ui_button_sm_update(&btn, true, 1000) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, true, 1030) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, true, 1600) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, true, 1700) == UI_BTN_EVENT_LONG);
    CHECK(ui_button_sm_update(&btn, true, 1900) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, false, 2000) == UI_BTN_EVENT_NONE);
    CHECK(ui_button_sm_update(&btn, false, 2040) == UI_BTN_EVENT_NONE);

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

    // Floating / USB-only (<500 mV scaled)
    ui_battery_filter_push_adc_mv(&flt, 100, 2, 1);
    CHECK(!flt.valid);

    // 4 samples around 1960 mV pin => 3920 mV battery => 75%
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
    CHECK(ui_storage_fm_step_khz(cfg.fm_step_idx) == 100U);
    CHECK(ui_storage_am_step_khz(cfg.am_step_idx) == 9U);

    // Corrupt version resets cleanly to defaults
    cfg.version = 99;
    cfg.backlight_pct = 1;
    cfg.rotation = 99;
    ui_storage_sanitize_cfg(&cfg);
    CHECK(cfg.version == UI_STORAGE_VERSION);
    CHECK(cfg.backlight_pct == UI_BACKLIGHT_DEFAULT_PCT);
    CHECK(cfg.rotation == 0);

    // Out-of-range values with valid version clamp/fallback safely
    cfg.backlight_pct = 0;
    cfg.rotation = 7;
    cfg.fm_step_idx = 20;
    ui_storage_sanitize_cfg(&cfg);
    CHECK(cfg.backlight_pct == UI_BACKLIGHT_DEFAULT_PCT);
    CHECK(cfg.rotation == 0);
    CHECK(cfg.fm_step_idx == 2);

    ui_preset_t p = { .freq_khz = 101100, .band = 0, .label = "FM101" };
    CHECK(ui_storage_preset_is_valid(&p));
    p.freq_khz = 0;
    CHECK(!ui_storage_preset_is_valid(&p));
    p.freq_khz = 999999;
    CHECK(!ui_storage_preset_is_valid(&p));

    s_tests_passed++;
    return 0;
}

static int test_gfx_band_renderer(void)
{
    static uint16_t band[2][UI_GFX_SCREEN_W * UI_GFX_BAND_H];
    ui_gfx_t g;

    CHECK(UI_GFX_BAND_H == 20);

    // Ping-pong band 0 covers y = 0..19
    ui_gfx_begin_band(&g, band[0], UI_GFX_SCREEN_W, 0, UI_GFX_BAND_H);
    ui_gfx_clear(&g, UI_COL_BG);
    ui_gfx_fill_rect(&g, 10, 5, 20, 10, UI_COL_ACCENT);
    CHECK(band[0][5 * UI_GFX_SCREEN_W + 10] == UI_COL_ACCENT);
    CHECK(band[0][4 * UI_GFX_SCREEN_W + 10] == UI_COL_BG);
    CHECK(band[0][14 * UI_GFX_SCREEN_W + 29] == UI_COL_ACCENT);
    CHECK(band[0][15 * UI_GFX_SCREEN_W + 29] == UI_COL_BG);

    // Alternate ping-pong band covering y = 40..59 clips properly and renders big freq digits
    ui_gfx_begin_band(&g, band[1], UI_GFX_SCREEN_W, 40, UI_GFX_BAND_H);
    ui_gfx_clear(&g, UI_COL_BG);
    int16_t w = ui_gfx_draw_big_freq(&g, 16, 42, "101.10", 24, 44, 5, UI_COL_FREQ);
    CHECK(w > 120);
    // Verify foreground pixels were plotted inside band y=40..59
    size_t lit = 0;
    for (size_t i = 0; i < (size_t)(UI_GFX_SCREEN_W * UI_GFX_BAND_H); i++) {
        if (band[1][i] == UI_COL_FREQ) {
            lit++;
        }
    }
    CHECK(lit > 100);

    // Segmented bar renders active vs inactive segments inside band y=100..119
    ui_gfx_begin_band(&g, band[0], UI_GFX_SCREEN_W, 100, UI_GFX_BAND_H);
    ui_gfx_clear(&g, UI_COL_BG);
    ui_gfx_draw_segmented_bar(&g, 10, 106, 240, 10, 12, 6, UI_COL_GREEN, UI_COL_YELLOW, UI_COL_RED);
    CHECK(band[0][8 * UI_GFX_SCREEN_W + 12] == UI_COL_GREEN);
    CHECK(band[0][8 * UI_GFX_SCREEN_W + 235] == UI_COL_BAR_OFF);

    // Text rendering draws non-background pixels inside band y=120..139
    ui_gfx_begin_band(&g, band[1], UI_GFX_SCREEN_W, 120, UI_GFX_BAND_H);
    ui_gfx_clear(&g, UI_COL_BG);
    ui_gfx_draw_text(&g, 10, 124, "TEF6686", UI_COL_TEXT, 1);
    size_t txt_lit = 0;
    for (int y = 4; y < 12; y++) {
        for (int x = 10; x < 60; x++) {
            if (band[1][y * UI_GFX_SCREEN_W + x] == UI_COL_TEXT) {
                txt_lit++;
            }
        }
    }
    CHECK(txt_lit > 30);

    s_tests_passed++;
    return 0;
}

static int test_rds_ms_and_af_count(void)
{
    tuner_rds_decoder_t dec;
    tuner_rds_decoder_reset(&dec);

    // Group 0A: group=0 (bits 15..11 = 0), TP=1 (bit 10), PTY=10 (Pop M), TA=1 (bit 4), MS=1 (bit 3)
    // Block C carries two AF codes: 25 (90.0 MHz) and 135 (101.0 MHz)
    tef_rds_raw_t raw = {
        .status = (1U << 15) | (1U << 9),
        .block_a = 0x1234,
        .block_b = (uint16_t)((1U << 10) | (10U << 5) | (1U << 4) | (1U << 3) | 0U),
        .block_c = (uint16_t)((25U << 8) | 135U),
        .block_d = (uint16_t)(('T' << 8) | 'E'),
        .dec_error = 0,
    };
    tuner_rds_decoder_process(&dec, &raw);

    // Duplicate AF 135 + new AF 204 (107.9 MHz) + non-frequency marker 226 (2 AFs follow)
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
    CHECK(st.af_count == 3U); // 25, 135, 204 (deduped, marker 226 ignored)

    s_tests_passed++;
    return 0;
}

int main(void)
{
    if (test_board_bsp_defaults() != 0) return 1;
    if (test_rotary_encoder_sm() != 0) return 1;
    if (test_button_sm() != 0) return 1;
    if (test_battery_filter() != 0) return 1;
    if (test_ui_storage_rules() != 0) return 1;
    if (test_gfx_band_renderer() != 0) return 1;
    if (test_rds_ms_and_af_count() != 0) return 1;

    printf("Board & UI unit tests: %d passed, 0 failed\n", s_tests_passed);
    return 0;
}
