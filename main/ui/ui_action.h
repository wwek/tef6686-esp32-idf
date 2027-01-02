// Layer 2 Logical Input Actions & Input HAL contract.
// Board-specific input drivers (rotary encoder, GPIO buttons, I2C keypads,
// touch controllers) translate raw hardware events into semantic ui_action_t
// messages so Layer 3 UI presenter logic stays 100% board-agnostic.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "esp_err.h"
#else
typedef int esp_err_t;
#ifndef ESP_OK
#define ESP_OK 0
#endif
#endif

typedef enum {
    UI_ACT_NONE = 0,
    UI_ACT_TUNE_DELTA,          // value = accelerated tuning steps (signed)
    UI_ACT_NAV_DELTA,           // value = raw detents for menu/list/cursor (signed)
    UI_ACT_VOL_DELTA,           // value = volume step delta (signed, e.g. +/-5)
    UI_ACT_VOL_MODE_TOGGLE,     // toggle rotary quick-volume mode on main screen
    UI_ACT_SQUELCH_MODE_TOGGLE, // toggle rotary quick-squelch threshold adjustment
    UI_ACT_MPX_TOGGLE,          // open / close FM MPX 0..73 kHz baseband spectrum view
    UI_ACT_BAND_NEXT,
    UI_ACT_DEMOD_NEXT,
    UI_ACT_STEP_NEXT,
    UI_ACT_BW_NEXT,
    UI_ACT_STEREO_TOGGLE,
    UI_ACT_KEY_LOCK_TOGGLE,
    UI_ACT_SEEK_UP,
    UI_ACT_SEEK_DOWN,
    UI_ACT_VIEW_NEXT,           // cycle Main -> Presets -> Spectrum -> Main
    UI_ACT_MENU_TOGGLE,         // open / close settings menu
    UI_ACT_CONFIRM,
    UI_ACT_BACK,
    UI_ACT_SAVE_PRESET,
    UI_ACT_CLEAR_PRESET,
    UI_ACT_PRESET_SEEK_PI,      // enable PI squelch for selected preset PI & tune/listen
    UI_ACT_RESCAN,
    UI_ACT_SPEC_SCALE_TOGGLE,   // toggle spectrum Y-axis auto-scale vs fixed 0-80 dBf
    UI_ACT_SPEC_DXSCAN_TOGGLE,  // start / advance / stop spectrum DX Scan
    UI_ACT_SW_GRID_OPEN,        // open SW shortwave meter-band quick jump grid
    UI_ACT_MUTE_TOGGLE,
    UI_ACT_WAKE,
    UI_ACT_DIGIT_0,
    UI_ACT_DIGIT_1,
    UI_ACT_DIGIT_2,
    UI_ACT_DIGIT_3,
    UI_ACT_DIGIT_4,
    UI_ACT_DIGIT_5,
    UI_ACT_DIGIT_6,
    UI_ACT_DIGIT_7,
    UI_ACT_DIGIT_8,
    UI_ACT_DIGIT_9,
    UI_ACT_DIRECT_FREQ_ENTER,
    UI_ACT_DIRECT_FREQ_BACKSPACE,
    UI_ACT_DIRECT_FREQ_CLEAR,
    UI_ACT_DSP_RING_IQ_TOGGLE,      // open / close 40 kHz DSP Ring IQ spectrum + waterfall view
    UI_ACT_INFO_CYCLE,          // cycle Main/Scope -> Signal&RDS Detail -> Band Sweep -> back
    UI_ACT_KNOB_MODE_NEXT,      // cycle single-encoder Scope context: TUNE -> ZOOM -> BW
} ui_action_t;

typedef struct {
    ui_action_t action;
    int16_t value;
} ui_action_msg_t;

#define UI_ACTION_BATCH_MAX 8U

typedef struct {
    ui_action_msg_t items[UI_ACTION_BATCH_MAX];
    uint8_t count;
} ui_action_batch_t;

typedef struct {
    uint16_t voltage_mv;
    uint8_t percent;
    bool valid;
    bool low_battery;
} ui_battery_status_t;

typedef enum {
    UI_INPUT_CTX_MAIN = 0,
    UI_INPUT_CTX_PRESETS,
    UI_INPUT_CTX_SPECTRUM,
    UI_INPUT_CTX_MPX,
    UI_INPUT_CTX_MENU,
    UI_INPUT_CTX_SW_GRID,
    UI_INPUT_CTX_RDS_STATS,
    UI_INPUT_CTX_AF_LIST,
    UI_INPUT_CTX_EON_LIST,
    UI_INPUT_CTX_ABOUT,
    UI_INPUT_CTX_LOGBOOK,
    UI_INPUT_CTX_NETWORK,
    UI_INPUT_CTX_DSP_RING_IQ,
    UI_INPUT_CTX_INFO_DETAIL,
} ui_input_context_t;

typedef struct {
    const char *name;
    esp_err_t (*init)(void);
    // Poll hardware and emit normalized semantic actions for the active UI context.
    void (*poll_actions)(ui_input_context_t ctx, ui_action_batch_t *out);
    void (*sample_battery)(ui_battery_status_t *out);
} ui_input_ops_t;

static inline void ui_action_batch_push(ui_action_batch_t *batch, ui_action_t act, int16_t value)
{
    if (batch == NULL || act == UI_ACT_NONE || batch->count >= UI_ACTION_BATCH_MAX) {
        return;
    }
    batch->items[batch->count].action = act;
    batch->items[batch->count].value = value;
    batch->count++;
}

static inline bool ui_action_is_digit(ui_action_t act, uint8_t *digit_out)
{
    if (act >= UI_ACT_DIGIT_0 && act <= UI_ACT_DIGIT_9) {
        if (digit_out != NULL) {
            *digit_out = (uint8_t)(act - UI_ACT_DIGIT_0);
        }
        return true;
    }
    return false;
}

// Provided by the active board's input adapter (PE5PVB or DP-666).
const ui_input_ops_t *board_ui_get_input_ops(void);
