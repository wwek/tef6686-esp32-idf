// Pure-C hardware-independent input state machines:
//  - Quadrature rotary encoder gray-code debouncer + velocity acceleration
//  - Debounced button short-press / long-press detector
//  - Li-Ion battery voltage filter and piecewise percentage curve
//  - Deepelec DP-666 PCA9555 12-key I2C keypad debouncer & adaptive rest-level tracker
#pragma once

#include "ui_action.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define UI_IRAM_ATTR IRAM_ATTR
#define UI_DRAM_ATTR DRAM_ATTR
#else
#define UI_IRAM_ATTR
#define UI_DRAM_ATTR
#endif

typedef struct {
    uint8_t prev_ab;
    int8_t quarter_accum;
    uint32_t last_detent_ms;
} ui_rotary_sm_t;

typedef enum {
    UI_BTN_EVENT_NONE = 0,
    UI_BTN_EVENT_SHORT,
    UI_BTN_EVENT_LONG,
} ui_btn_event_t;

typedef struct {
    bool stable_pressed;
    bool raw_pressed;
    bool long_fired;
    uint32_t debounce_start_ms;
    uint32_t press_start_ms;
} ui_button_sm_t;

#define UI_BAT_FILTER_SAMPLES      4U
#define UI_BAT_VALID_MIN_MV        2500U
#define UI_BAT_VALID_MAX_MV        4600U
#define UI_BAT_VALID_STREAK_REQ    3U
#define UI_BAT_LOW_WARN_MV         3350U
#define UI_BAT_LOW_CLEAR_MV        3420U

typedef struct {
    uint16_t history_mv[UI_BAT_FILTER_SAMPLES];
    uint8_t count;
    uint8_t head;
    uint8_t valid_streak;
    uint16_t filtered_mv;
    uint8_t percent;
    bool valid;
    bool low_battery;
} ui_battery_filter_t;

typedef struct {
    bool initialized;
    uint16_t rest_level;
    uint16_t stuck_mask;
    uint16_t last_active;
    uint16_t confirmed;
    uint32_t away_since_ms[16];
    // Separate debouncer for P2 (DX/Backspace) matching upstream DP-666 hardware quirk.
    bool p2_last_down;
    bool p2_stable_down;
    bool p2_armed;
    uint32_t p2_changed_ms;
} ui_pca9555_sm_t;

void ui_rotary_sm_init(ui_rotary_sm_t *sm, uint8_t initial_ab);
// Feed 2-bit (A<<1 | B) sample; returns detent delta (-1, 0, +1).
// Safe to invoke from IRAM GPIO ISRs on ESP32 (code in IRAM, table in DRAM).
int8_t UI_IRAM_ATTR ui_rotary_sm_step(ui_rotary_sm_t *sm, uint8_t ab);
// Convert detent delta and current timestamp into accelerated tuning steps.
int16_t ui_rotary_sm_accelerate(ui_rotary_sm_t *sm, int8_t detent, uint32_t now_ms);

typedef struct {
    bool holding;
    bool fired;
    bool suppress_release;
    uint32_t hold_start_ms;
} ui_combo_hold_sm_t;

void ui_button_sm_init(ui_button_sm_t *sm);
ui_btn_event_t ui_button_sm_update(ui_button_sm_t *sm, bool pressed_now, uint32_t now_ms);

void ui_combo_hold_sm_init(ui_combo_hold_sm_t *sm);
// Non-blocking dual-key hold detector (e.g. MODE+BAND held for 1500 ms -> key lock).
// Returns true once when the combo hold threshold is reached. Sets *suppress_keys
// to true while both keys are down or until both keys are released after a combo.
bool ui_combo_hold_sm_update(ui_combo_hold_sm_t *sm, bool key_a_pressed, bool key_b_pressed,
                             uint32_t now_ms, uint32_t hold_ms, bool *suppress_keys);

void ui_battery_filter_init(ui_battery_filter_t *flt);
uint8_t ui_battery_mv_to_percent(uint16_t mv);
// Feed ADC pin millivolts (pre-divider) with divider ratio num/den.
void ui_battery_filter_push_adc_mv(ui_battery_filter_t *flt, uint16_t adc_mv,
                                   uint16_t div_num, uint16_t div_den);

void ui_pca9555_sm_init(ui_pca9555_sm_t *sm);
// Feed 16-bit raw port reading from PCA9555 @ 0x20 and return semantic action.
ui_action_t ui_pca9555_sm_update(ui_pca9555_sm_t *sm, uint16_t raw_port, uint32_t now_ms);

typedef enum {
    UI_KEY_ROTARY = 0,
    UI_KEY_BAND,
    UI_KEY_BW,
    UI_KEY_MODE,
    UI_KEY_COUNT,
} ui_key_id_t;

typedef struct {
    int16_t rotary_steps; // Accelerated tuning steps since last poll
    int8_t rotary_raw;    // Unaccelerated detents (for menu/list navigation)
    ui_btn_event_t key_events[UI_KEY_COUNT];
    bool keylock_combo_triggered; // MODE + BAND held together for 1.5s (PE5PVB v3 convention)
    bool mpx_combo_triggered;     // BW + BAND held together for 0.4s (FM MPX spectrum shortcut)
} ui_input_raw_poll_t;

// Pure-C shared hardware-key to semantic-action mapping used by PE5PVB, DP-666,
// display_esp32s3, and host regression tests.
void ui_input_map_common_actions(ui_input_context_t ctx,
                                 const ui_input_raw_poll_t *raw,
                                 ui_action_batch_t *out);
