#include "ui_input_logic.h"

#include <string.h>

#define UI_BTN_DEBOUNCE_MS      25U
#define UI_BTN_LONG_PRESS_MS    650U
#define UI_ROT_ACCEL_FAST_MS    35U
#define UI_ROT_ACCEL_MED_MS     80U

#define UI_PCA_USABLE_MASK      0x0FFBU // P0..P11 excluding noisy P2 (handled separately)
#define UI_PCA_P2_MASK          0x0004U // DX / Backspace key
#define UI_PCA_STUCK_MS         2000U
#define UI_PCA_RELEARN_MS       10000U
#define UI_PCA_P2_DEBOUNCE_MS   20U

// Standard 16-state quadrature gray-code transition table:
// index = (prev_ab << 2) | curr_ab. Kept in DRAM for IRAM ISR safety.
static const UI_DRAM_ATTR int8_t s_quad_table[16] = {
     0, -1, +1,  0,
    +1,  0,  0, -1,
    -1,  0,  0, +1,
     0, +1, -1,  0,
};

// Authoritative Deepelec DP-666 PCA9555 bit -> logical action table
// (aligned with PE5PVB/TEF6686_ESP32 numval[16]: {2,3,127,5,6,0,9,13,8,7,4,1,...}).
static const ui_action_t s_dp666_key_actions[16] = {
    UI_ACT_DIGIT_2,                // bit 0
    UI_ACT_DIGIT_3,                // bit 1
    UI_ACT_DIRECT_FREQ_BACKSPACE,  // bit 2 (DX / Backspace)
    UI_ACT_DIGIT_5,                // bit 3
    UI_ACT_DIGIT_6,                // bit 4
    UI_ACT_DIGIT_0,                // bit 5
    UI_ACT_DIGIT_9,                // bit 6
    UI_ACT_DIRECT_FREQ_ENTER,      // bit 7 (Confirm / Enter)
    UI_ACT_DIGIT_8,                // bit 8
    UI_ACT_DIGIT_7,                // bit 9
    UI_ACT_DIGIT_4,                // bit 10
    UI_ACT_DIGIT_1,                // bit 11
    UI_ACT_NONE,                   // bit 12 (NC)
    UI_ACT_NONE,                   // bit 13 (NC)
    UI_ACT_NONE,                   // bit 14 (NC)
    UI_ACT_NONE,                   // bit 15 (NC)
};

void ui_rotary_sm_init(ui_rotary_sm_t *sm, uint8_t initial_ab)
{
    if (sm == NULL) {
        return;
    }
    memset(sm, 0, sizeof(*sm));
    sm->prev_ab = (uint8_t)(initial_ab & 0x03U);
}

int8_t UI_IRAM_ATTR ui_rotary_sm_step(ui_rotary_sm_t *sm, uint8_t ab)
{
    if (sm == NULL) {
        return 0;
    }
    uint8_t cur = (uint8_t)(ab & 0x03U);
    uint8_t idx = (uint8_t)((sm->prev_ab << 2) | cur);
    sm->prev_ab = cur;

    int8_t delta = s_quad_table[idx];
    if (delta == 0) {
        return 0;
    }

    int16_t next = (int16_t)sm->quarter_accum + delta;
    if (next >= 4) {
        sm->quarter_accum = 0;
        return +1;
    }
    if (next <= -4) {
        sm->quarter_accum = 0;
        return -1;
    }
    sm->quarter_accum = (int8_t)next;
    return 0;
}

int16_t ui_rotary_sm_accelerate(ui_rotary_sm_t *sm, int8_t detent, uint32_t now_ms)
{
    if (sm == NULL || detent == 0) {
        return 0;
    }

    int16_t mult = 1;
    if (sm->last_detent_ms != 0U) {
        uint32_t dt = now_ms - sm->last_detent_ms;
        if (dt <= UI_ROT_ACCEL_FAST_MS) {
            mult = 5;
        } else if (dt <= UI_ROT_ACCEL_MED_MS) {
            mult = 2;
        }
    }
    sm->last_detent_ms = (now_ms == 0U) ? 1U : now_ms;
    return (int16_t)(detent * mult);
}

void ui_button_sm_init(ui_button_sm_t *sm)
{
    if (sm == NULL) {
        return;
    }
    memset(sm, 0, sizeof(*sm));
}

ui_btn_event_t ui_button_sm_update(ui_button_sm_t *sm, bool pressed_now, uint32_t now_ms)
{
    if (sm == NULL) {
        return UI_BTN_EVENT_NONE;
    }

    if (pressed_now != sm->raw_pressed) {
        sm->raw_pressed = pressed_now;
        sm->debounce_start_ms = now_ms;
    }

    if ((now_ms - sm->debounce_start_ms) >= UI_BTN_DEBOUNCE_MS) {
        if (sm->raw_pressed != sm->stable_pressed) {
            sm->stable_pressed = sm->raw_pressed;
            if (sm->stable_pressed) {
                sm->press_start_ms = now_ms;
                sm->long_fired = false;
            } else if (!sm->long_fired) {
                return UI_BTN_EVENT_SHORT;
            }
        }
    }

    if (sm->stable_pressed && !sm->long_fired) {
        if ((now_ms - sm->press_start_ms) >= UI_BTN_LONG_PRESS_MS) {
            sm->long_fired = true;
            return UI_BTN_EVENT_LONG;
        }
    }

    return UI_BTN_EVENT_NONE;
}

void ui_combo_hold_sm_init(ui_combo_hold_sm_t *sm)
{
    if (sm == NULL) {
        return;
    }
    memset(sm, 0, sizeof(*sm));
}

bool ui_combo_hold_sm_update(ui_combo_hold_sm_t *sm, bool key_a_pressed, bool key_b_pressed,
                             uint32_t now_ms, uint32_t hold_ms, bool *suppress_keys)
{
    if (sm == NULL) {
        if (suppress_keys != NULL) {
            *suppress_keys = false;
        }
        return false;
    }

    bool triggered = false;
    bool both_down = key_a_pressed && key_b_pressed;
    bool any_down = key_a_pressed || key_b_pressed;

    if (both_down) {
        sm->suppress_release = true;
        if (!sm->holding) {
            sm->holding = true;
            sm->fired = false;
            sm->hold_start_ms = now_ms;
        } else if (!sm->fired && (now_ms - sm->hold_start_ms) >= hold_ms) {
            sm->fired = true;
            triggered = true;
        }
    } else {
        sm->holding = false;
        if (!any_down) {
            sm->fired = false;
            sm->suppress_release = false;
        }
    }

    if (suppress_keys != NULL) {
        *suppress_keys = both_down || sm->suppress_release;
    }
    return triggered;
}

void ui_battery_filter_init(ui_battery_filter_t *flt)
{
    if (flt == NULL) {
        return;
    }
    memset(flt, 0, sizeof(*flt));
}

uint8_t ui_battery_mv_to_percent(uint16_t mv)
{
    static const struct {
        uint16_t mv;
        uint8_t pct;
    } k_curve[] = {
        { 3000U,   0U },
        { 3450U,  10U },
        { 3650U,  25U },
        { 3780U,  50U },
        { 3920U,  75U },
        { 4080U,  90U },
        { 4200U, 100U },
    };

    if (mv <= k_curve[0].mv) {
        return 0U;
    }
    const size_t n = sizeof(k_curve) / sizeof(k_curve[0]);
    if (mv >= k_curve[n - 1U].mv) {
        return 100U;
    }

    for (size_t i = 0; i + 1U < n; i++) {
        if (mv >= k_curve[i].mv && mv <= k_curve[i + 1U].mv) {
            uint32_t span_mv = (uint32_t)(k_curve[i + 1U].mv - k_curve[i].mv);
            uint32_t span_pct = (uint32_t)(k_curve[i + 1U].pct - k_curve[i].pct);
            uint32_t delta = (uint32_t)(mv - k_curve[i].mv);
            return (uint8_t)(k_curve[i].pct + (delta * span_pct + span_mv / 2U) / span_mv);
        }
    }
    return 100U;
}

void ui_battery_filter_push_adc_mv(ui_battery_filter_t *flt, uint16_t adc_mv,
                                   uint16_t div_num, uint16_t div_den)
{
    if (flt == NULL || div_den == 0U) {
        return;
    }

    uint32_t scaled = ((uint32_t)adc_mv * (uint32_t)div_num) / (uint32_t)div_den;
    if (scaled > 65535U) {
        scaled = 65535U;
    }
    // Floating-pin debounce: reject out-of-range Li-Ion readings (<2.50V or >4.60V)
    // and require UI_BAT_VALID_STREAK_REQ consecutive valid readings before reporting valid.
    if (scaled < UI_BAT_VALID_MIN_MV || scaled > UI_BAT_VALID_MAX_MV) {
        flt->valid = false;
        flt->low_battery = false;
        flt->valid_streak = 0U;
        flt->count = 0U;
        flt->head = 0U;
        flt->filtered_mv = (uint16_t)scaled;
        flt->percent = 0U;
        return;
    }

    if (flt->valid_streak < UI_BAT_VALID_STREAK_REQ) {
        flt->valid_streak++;
    }

    flt->history_mv[flt->head] = (uint16_t)scaled;
    flt->head = (uint8_t)((flt->head + 1U) % UI_BAT_FILTER_SAMPLES);
    if (flt->count < UI_BAT_FILTER_SAMPLES) {
        flt->count++;
    }

    uint32_t sum = 0U;
    for (uint8_t i = 0; i < flt->count; i++) {
        sum += flt->history_mv[i];
    }
    flt->filtered_mv = (uint16_t)(sum / flt->count);
    flt->percent = ui_battery_mv_to_percent(flt->filtered_mv);
    flt->valid = (flt->valid_streak >= UI_BAT_VALID_STREAK_REQ);
    if (!flt->valid) {
        flt->low_battery = false;
    } else if (flt->filtered_mv < UI_BAT_LOW_WARN_MV) {
        flt->low_battery = true;
    } else if (flt->filtered_mv >= UI_BAT_LOW_CLEAR_MV) {
        flt->low_battery = false;
    }
}

void ui_pca9555_sm_init(ui_pca9555_sm_t *sm)
{
    if (sm == NULL) {
        return;
    }
    memset(sm, 0, sizeof(*sm));
    sm->p2_last_down = true;
    sm->p2_stable_down = true;
}

ui_action_t ui_pca9555_sm_update(ui_pca9555_sm_t *sm, uint16_t raw_port, uint32_t now_ms)
{
    if (sm == NULL) {
        return UI_ACT_NONE;
    }
    if (now_ms == 0U) {
        now_ms = 1U;
    }

    if (!sm->initialized) {
        sm->initialized = true;
        sm->rest_level = raw_port;
        return UI_ACT_NONE;
    }

    uint16_t away = (uint16_t)(raw_port ^ sm->rest_level);
    for (uint8_t b = 0; b < 16U; b++) {
        uint16_t bit = (uint16_t)(1U << b);
        if ((away & bit) != 0U) {
            if (sm->away_since_ms[b] == 0U) {
                sm->away_since_ms[b] = now_ms;
            } else if ((now_ms - sm->away_since_ms[b]) > UI_PCA_RELEARN_MS) {
                sm->rest_level ^= bit;
                away &= (uint16_t)(~bit);
                sm->away_since_ms[b] = 0U;
                sm->stuck_mask &= (uint16_t)(~bit);
            } else if ((now_ms - sm->away_since_ms[b]) > UI_PCA_STUCK_MS) {
                sm->stuck_mask |= bit;
            }
        } else {
            sm->away_since_ms[b] = 0U;
            sm->stuck_mask &= (uint16_t)(~bit);
        }
    }
    away &= (uint16_t)(~sm->stuck_mask);

    uint16_t active = (uint16_t)(away & UI_PCA_USABLE_MASK);

    // P2 (DX/Backspace) separate debounced press-release click
    bool p2_down = ((away & UI_PCA_P2_MASK) != 0U) && (active == 0U);
    if (p2_down != sm->p2_last_down) {
        sm->p2_last_down = p2_down;
        sm->p2_changed_ms = now_ms;
    }
    bool p2_click = false;
    if ((now_ms - sm->p2_changed_ms) >= UI_PCA_P2_DEBOUNCE_MS && p2_down != sm->p2_stable_down) {
        sm->p2_stable_down = p2_down;
        if (p2_down) {
            sm->p2_armed = true;
        } else if (sm->p2_armed) {
            sm->p2_armed = false;
            p2_click = true;
        }
    }

    // Require two consecutive identical samples for glitch rejection on digit keys.
    if (active != sm->last_active) {
        sm->last_active = active;
        return p2_click ? UI_ACT_DIRECT_FREQ_BACKSPACE : UI_ACT_NONE;
    }

    uint16_t new_keys = (uint16_t)(active & (uint16_t)(~sm->confirmed));
    sm->confirmed = active;

    // Accept exactly one newly pressed key.
    if (new_keys != 0U && (new_keys & (uint16_t)(new_keys - 1U)) == 0U) {
        uint8_t key = 0;
        while ((new_keys & (uint16_t)(1U << key)) == 0U) {
            key++;
        }
        return s_dp666_key_actions[key];
    }

    return p2_click ? UI_ACT_DIRECT_FREQ_BACKSPACE : UI_ACT_NONE;
}

void ui_input_map_common_actions(ui_input_context_t ctx,
                                 const ui_input_raw_poll_t *raw,
                                 ui_action_batch_t *out)
{
    if (raw == NULL || out == NULL) {
        return;
    }

    if (raw->keylock_combo_triggered) {
        ui_action_batch_push(out, UI_ACT_KEY_LOCK_TOGGLE, 0);
        return;
    }
    if (raw->mpx_combo_triggered) {
        ui_action_batch_push(out, UI_ACT_MPX_TOGGLE, 0);
        return;
    }

    if (ctx == UI_INPUT_CTX_MAIN) {
        if (raw->rotary_steps != 0) {
            ui_action_batch_push(out, UI_ACT_TUNE_DELTA, raw->rotary_steps);
        }
        if (raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_STEP_NEXT, 0);
        } else if (raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_MUTE_TOGGLE, 0);
        }
        if (raw->key_events[UI_KEY_BAND] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_BAND_NEXT, 0);
        } else if (raw->key_events[UI_KEY_BAND] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_SEEK_UP, 0);
        }
        if (raw->key_events[UI_KEY_BW] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_BW_NEXT, 0);
        } else if (raw->key_events[UI_KEY_BW] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_VOL_MODE_TOGGLE, 0);
        }
        if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_INFO_CYCLE, 0); // Main -> Detail -> Sweep -> Main
        } else if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_MENU_TOGGLE, 0);
        }
        return;
    }

    // Presets, Spectrum, DSP Ring IQ, Info Detail, and Menu share uniform navigation semantics.
    if (ctx == UI_INPUT_CTX_DSP_RING_IQ) {
        if (raw->rotary_raw != 0) {
            ui_action_batch_push(out, UI_ACT_NAV_DELTA, raw->rotary_raw);
        }
        if (raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_CONFIRM, 0); // cycle zoom 40k/20k/10k/5k
        } else if (raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_BACK, 0);
        }
        if (raw->key_events[UI_KEY_BAND] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_RESCAN, 0); // reset waterfall / retry hook
        } else if (raw->key_events[UI_KEY_BAND] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_KNOB_MODE_NEXT, 0); // TUNE -> ZOOM -> BW
        }
        if (raw->key_events[UI_KEY_BW] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_SPEC_SCALE_TOGGLE, 0); // cycle waterfall palette
        } else if (raw->key_events[UI_KEY_BW] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_DEMOD_NEXT, 0); // switch demod mode in-place
        }
        if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_INFO_CYCLE, 0); // Scope -> Detail -> Sweep -> Scope
        } else if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_BACK, 0);
        }
        return;
    }

    if (ctx == UI_INPUT_CTX_INFO_DETAIL) {
        if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_INFO_CYCLE, 0); // Detail -> Sweep
        } else if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_LONG ||
                   raw->key_events[UI_KEY_BAND] == UI_BTN_EVENT_SHORT ||
                   raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_SHORT ||
                   raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_BACK, 0);
        }
        return;
    }

    if (raw->rotary_raw != 0) {
        ui_action_batch_push(out, UI_ACT_NAV_DELTA, raw->rotary_raw);
    }
    if (raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_SHORT) {
        ui_action_batch_push(out, UI_ACT_CONFIRM, 0);
    } else if (raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_LONG) {
        ui_action_batch_push(out,
                             ctx == UI_INPUT_CTX_PRESETS ? UI_ACT_SAVE_PRESET : UI_ACT_BACK,
                             0);
    }
    if (raw->key_events[UI_KEY_BAND] == UI_BTN_EVENT_SHORT) {
        ui_action_batch_push(out,
                             (ctx == UI_INPUT_CTX_SPECTRUM || ctx == UI_INPUT_CTX_MPX ||
                              ctx == UI_INPUT_CTX_SW_GRID || ctx == UI_INPUT_CTX_AF_LIST ||
                              ctx == UI_INPUT_CTX_EON_LIST || ctx == UI_INPUT_CTX_LOGBOOK)
                                 ? UI_ACT_RESCAN : UI_ACT_BACK,
                             0);
    } else if (raw->key_events[UI_KEY_BAND] == UI_BTN_EVENT_LONG &&
               ctx == UI_INPUT_CTX_SPECTRUM) {
        ui_action_batch_push(out, UI_ACT_SW_GRID_OPEN, 0);
    }
    if (raw->key_events[UI_KEY_BW] == UI_BTN_EVENT_SHORT) {
        if (ctx == UI_INPUT_CTX_SPECTRUM) {
            ui_action_batch_push(out, UI_ACT_SPEC_DXSCAN_TOGGLE, 0);
        } else if (ctx == UI_INPUT_CTX_PRESETS) {
            ui_action_batch_push(out, UI_ACT_PRESET_SEEK_PI, 0);
        }
    } else if (raw->key_events[UI_KEY_BW] == UI_BTN_EVENT_LONG) {
        if (ctx == UI_INPUT_CTX_PRESETS || ctx == UI_INPUT_CTX_LOGBOOK) {
            ui_action_batch_push(out, UI_ACT_CLEAR_PRESET, 0);
        } else if (ctx == UI_INPUT_CTX_SPECTRUM) {
            ui_action_batch_push(out, UI_ACT_SPEC_SCALE_TOGGLE, 0);
        }
    }
    if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_SHORT) {
        if (ctx == UI_INPUT_CTX_PRESETS) {
            ui_action_batch_push(out, UI_ACT_VIEW_NEXT, 0);
        } else if (ctx == UI_INPUT_CTX_SPECTRUM) {
            ui_action_batch_push(out, UI_ACT_INFO_CYCLE, 0); // Sweep -> Main/Scope
        } else {
            ui_action_batch_push(out, UI_ACT_BACK, 0);
        }
    } else if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_LONG) {
        ui_action_batch_push(out, UI_ACT_BACK, 0);
    }
}
