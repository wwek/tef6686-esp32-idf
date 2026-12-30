// Optional Layer 2 Touch HAL abstraction (enabled when BOARD_HAS_TOUCH == 1).
// Zero overhead on non-touch boards (DP-666, PE5PVB, headless_esp32s3).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef ESP_PLATFORM
#include "esp_err.h"
#else
typedef int esp_err_t;
#ifndef ESP_OK
#define ESP_OK 0
#endif
#endif

typedef struct {
    const char *name;
    esp_err_t (*init)(void);
    // Returns true when a finger is currently down; populates 320x240 logical coords.
    bool (*read_point)(uint16_t *out_x, uint16_t *out_y, uint8_t rotation);
} ui_touch_ops_t;

// Virtual 3x4 numeric keypad geometry (matches direct-entry overlay on 320x240).
#define UI_TOUCH_NUMPAD_X0      20
#define UI_TOUCH_NUMPAD_Y0      52
#define UI_TOUCH_NUMPAD_CELL_W  92
#define UI_TOUCH_NUMPAD_CELL_H  42
#define UI_TOUCH_NUMPAD_GAP     4

// Key codes returned by ui_touch_map_numpad().
typedef enum {
    UI_TOUCH_KEY_NONE = -1,
    UI_TOUCH_KEY_0    = 0,
    UI_TOUCH_KEY_1    = 1,
    UI_TOUCH_KEY_2    = 2,
    UI_TOUCH_KEY_3    = 3,
    UI_TOUCH_KEY_4    = 4,
    UI_TOUCH_KEY_5    = 5,
    UI_TOUCH_KEY_6    = 6,
    UI_TOUCH_KEY_7    = 7,
    UI_TOUCH_KEY_8    = 8,
    UI_TOUCH_KEY_9    = 9,
    UI_TOUCH_KEY_BACK = 10,
    UI_TOUCH_KEY_OK   = 11,
} ui_touch_numkey_t;

// Maps a 320x240 touch point onto the virtual 3x4 numeric keypad.
ui_touch_numkey_t ui_touch_map_numpad(uint16_t x, uint16_t y);

#if defined(CONFIG_TEF_HAS_TOUCH) && CONFIG_TEF_HAS_TOUCH
// Provided by the active board's touch controller compilation unit.
const ui_touch_ops_t *board_ui_get_touch_ops(void);
#endif
