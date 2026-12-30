// ESP-IDF GPIO rotary encoder (ISR), button debouncer, and ADC battery monitor.
#pragma once

#include "esp_err.h"
#include "ui_input_logic.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    UI_KEY_ROTARY = 0,
    UI_KEY_BAND,
    UI_KEY_BW,
    UI_KEY_MODE,
    UI_KEY_COUNT,
} ui_key_id_t;

typedef struct {
    int16_t rotary_steps; // Accelerated tuning steps since last poll
    int8_t rotary_raw;    // Unaccelerated detents (for menu navigation)
    ui_btn_event_t key_events[UI_KEY_COUNT];
} ui_input_poll_t;

typedef struct {
    uint16_t voltage_mv;
    uint8_t percent;
    bool valid;
} ui_battery_status_t;

esp_err_t ui_input_init(void);
void ui_input_poll(ui_input_poll_t *out);
void ui_input_sample_battery(ui_battery_status_t *out);
