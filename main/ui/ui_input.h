// Shared ESP-IDF GPIO rotary encoder (IRAM ISR), 4-button debouncer, and ADC
// battery monitor primitives reused by PE5PVB and DP-666 input adapters.
#pragma once

#include "esp_err.h"
#include "ui_action.h"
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
    int8_t rotary_raw;    // Unaccelerated detents (for menu/list navigation)
    ui_btn_event_t key_events[UI_KEY_COUNT];
    bool keylock_combo_triggered; // MODE + BAND held together for 1.5s (PE5PVB v3 convention)
    bool mpx_combo_triggered;     // BW + BAND held together for 0.4s (FM MPX spectrum shortcut)
} ui_input_raw_poll_t;

esp_err_t ui_input_hw_init(void);
void ui_input_hw_poll_raw(ui_input_raw_poll_t *out);
void ui_input_hw_map_common_actions(ui_input_context_t ctx,
                                    const ui_input_raw_poll_t *raw,
                                    ui_action_batch_t *out);
void ui_input_hw_sample_battery(ui_battery_status_t *out);
