// Pure-C hardware-independent input state machines:
//  - Quadrature rotary encoder gray-code debouncer + velocity acceleration
//  - Debounced button short-press / long-press detector
//  - Li-Ion battery voltage filter and piecewise percentage curve
#pragma once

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

#define UI_BAT_FILTER_SAMPLES 4U

typedef struct {
    uint16_t history_mv[UI_BAT_FILTER_SAMPLES];
    uint8_t count;
    uint8_t head;
    uint16_t filtered_mv;
    uint8_t percent;
    bool valid;
} ui_battery_filter_t;

void ui_rotary_sm_init(ui_rotary_sm_t *sm, uint8_t initial_ab);
// Feed 2-bit (A<<1 | B) sample; returns detent delta (-1, 0, +1).
// Safe to invoke from IRAM GPIO ISRs on ESP32 (code in IRAM, table in DRAM).
int8_t UI_IRAM_ATTR ui_rotary_sm_step(ui_rotary_sm_t *sm, uint8_t ab);
// Convert detent delta and current timestamp into accelerated tuning steps.
int16_t ui_rotary_sm_accelerate(ui_rotary_sm_t *sm, int8_t detent, uint32_t now_ms);

void ui_button_sm_init(ui_button_sm_t *sm);
ui_btn_event_t ui_button_sm_update(ui_button_sm_t *sm, bool pressed_now, uint32_t now_ms);

void ui_battery_filter_init(ui_battery_filter_t *flt);
uint8_t ui_battery_mv_to_percent(uint16_t mv);
// Feed ADC pin millivolts (pre-divider) with divider ratio num/den.
void ui_battery_filter_push_adc_mv(ui_battery_filter_t *flt, uint16_t adc_mv,
                                   uint16_t div_num, uint16_t div_den);
