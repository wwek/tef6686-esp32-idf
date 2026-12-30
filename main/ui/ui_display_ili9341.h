// Native ESP-IDF SPI ILI9341 display driver (esp_lcd panel IO) + LEDC PWM
// backlight + PE5PVB standby/mute GPIO control. Zero Arduino dependencies.
#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

esp_err_t ui_display_init(uint8_t rotation, uint8_t backlight_pct);
esp_err_t ui_display_set_rotation(uint8_t rotation);
esp_err_t ui_display_set_backlight(uint8_t pct);
void ui_display_set_amp_mute(bool muted);
esp_err_t ui_display_flush_band(int16_t y0, int16_t h, const uint16_t *pixels);
void ui_display_wait_done(void);
