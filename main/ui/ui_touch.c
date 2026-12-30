#include "ui_touch.h"

static const ui_touch_numkey_t s_numpad_grid[4][3] = {
    { UI_TOUCH_KEY_1,    UI_TOUCH_KEY_2, UI_TOUCH_KEY_3  },
    { UI_TOUCH_KEY_4,    UI_TOUCH_KEY_5, UI_TOUCH_KEY_6  },
    { UI_TOUCH_KEY_7,    UI_TOUCH_KEY_8, UI_TOUCH_KEY_9  },
    { UI_TOUCH_KEY_BACK, UI_TOUCH_KEY_0, UI_TOUCH_KEY_OK },
};

ui_touch_numkey_t ui_touch_map_numpad(uint16_t x, uint16_t y)
{
    if (x < UI_TOUCH_NUMPAD_X0 || y < UI_TOUCH_NUMPAD_Y0) {
        return UI_TOUCH_KEY_NONE;
    }
    int rx = (int)x - UI_TOUCH_NUMPAD_X0;
    int ry = (int)y - UI_TOUCH_NUMPAD_Y0;
    int pitch_x = UI_TOUCH_NUMPAD_CELL_W + UI_TOUCH_NUMPAD_GAP;
    int pitch_y = UI_TOUCH_NUMPAD_CELL_H + UI_TOUCH_NUMPAD_GAP;

    int col = rx / pitch_x;
    int row = ry / pitch_y;
    if (col < 0 || col >= 3 || row < 0 || row >= 4) {
        return UI_TOUCH_KEY_NONE;
    }
    if ((rx % pitch_x) >= UI_TOUCH_NUMPAD_CELL_W || (ry % pitch_y) >= UI_TOUCH_NUMPAD_CELL_H) {
        return UI_TOUCH_KEY_NONE;
    }
    return s_numpad_grid[row][col];
}
