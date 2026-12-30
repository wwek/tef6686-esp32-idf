// Layer 2 Display HAL abstraction.
// Concrete panel drivers (ILI9341, ST7789, OLED, etc.) implement this table
// and expose it via board_ui_get_display_ops(). Layer 3/4 UI modules must
// never include panel-specific headers directly.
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
    int16_t width;
    int16_t height;
    esp_err_t (*init)(uint8_t rotation, uint8_t backlight_pct);
    esp_err_t (*set_rotation)(uint8_t rotation);
    esp_err_t (*set_backlight)(uint8_t pct);
    // Async-capable DMA transfer of a w x h RGB565 rectangle at (x0, y0).
    // Implementations must wait for any previous transfer before touching bus state.
    esp_err_t (*flush_rect)(int16_t x0, int16_t y0, int16_t w, int16_t h, const uint16_t *pixels);
    void (*wait_done)(void);
    esp_err_t (*sleep)(void);
    esp_err_t (*wake)(uint8_t backlight_pct);
    void (*set_amp_mute)(bool muted);
    void (*deinit)(void);
} ui_display_ops_t;

// Provided by the active board's display driver compilation unit.
const ui_display_ops_t *board_ui_get_display_ops(void);
