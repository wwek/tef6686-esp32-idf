// Lightweight pure-C band-buffered RGB565 renderer for 320x240 instruments.
// Renders into a caller-supplied horizontal strip buffer (width x band_h) with
// automatic clipping so a full 320x240 screen needs only ~15-25 KB RAM.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UI_GFX_SCREEN_W     320
#define UI_GFX_SCREEN_H     240
#define UI_GFX_BAND_H       20

// Pre-swapped big-endian RGB565 macro suitable for direct SPI DMA to ILI9341.
#define UI_RGB565_RAW(r, g, b) \
    ((uint16_t)((((uint16_t)(r) & 0xF8U) << 8) | (((uint16_t)(g) & 0xFCU) << 3) | (((uint16_t)(b) & 0xF8U) >> 3)))
#define UI_RGB565(r, g, b) \
    ((uint16_t)((UI_RGB565_RAW((r), (g), (b)) >> 8) | (UI_RGB565_RAW((r), (g), (b)) << 8)))

// Precision radio instrument color palette (dark studio theme)
#define UI_COL_BG           UI_RGB565(10, 14, 20)
#define UI_COL_CARD         UI_RGB565(18, 25, 35)
#define UI_COL_CARD_ALT     UI_RGB565(24, 34, 48)
#define UI_COL_BORDER       UI_RGB565(40, 56, 76)
#define UI_COL_TEXT         UI_RGB565(240, 245, 250)
#define UI_COL_MUTED        UI_RGB565(128, 146, 168)
#define UI_COL_ACCENT       UI_RGB565(56, 189, 248)   // Sky cyan
#define UI_COL_FREQ         UI_RGB565(248, 250, 252)  // High-contrast white
#define UI_COL_AMBER        UI_RGB565(245, 158, 11)
#define UI_COL_GREEN        UI_RGB565(34, 197, 94)
#define UI_COL_YELLOW       UI_RGB565(234, 179, 8)
#define UI_COL_ORANGE       UI_RGB565(249, 115, 22)
#define UI_COL_RED          UI_RGB565(239, 68, 68)
#define UI_COL_INDIGO       UI_RGB565(129, 140, 248)
#define UI_COL_BAR_OFF      UI_RGB565(30, 41, 56)

typedef struct {
    uint16_t *buf;
    int16_t width;
    int16_t band_y;
    int16_t band_h;
} ui_gfx_t;

void ui_gfx_begin_band(ui_gfx_t *g, uint16_t *buf, int16_t width, int16_t band_y, int16_t band_h);
void ui_gfx_clear(ui_gfx_t *g, uint16_t color);
void ui_gfx_pixel(ui_gfx_t *g, int16_t x, int16_t y, uint16_t color);
void ui_gfx_fill_rect(ui_gfx_t *g, int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
void ui_gfx_draw_rect(ui_gfx_t *g, int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
void ui_gfx_hline(ui_gfx_t *g, int16_t x, int16_t y, int16_t w, uint16_t color);
void ui_gfx_hline_dashed(ui_gfx_t *g, int16_t x, int16_t y, int16_t w,
                         int16_t dash_len, int16_t gap_len, uint16_t color);
void ui_gfx_vline(ui_gfx_t *g, int16_t x, int16_t y, int16_t h, uint16_t color);

void ui_gfx_draw_char(ui_gfx_t *g, int16_t x, int16_t y, char c, uint16_t fg, uint8_t scale);
void ui_gfx_draw_text(ui_gfx_t *g, int16_t x, int16_t y, const char *text, uint16_t fg, uint8_t scale);
void ui_gfx_draw_text_clipped(ui_gfx_t *g, int16_t x, int16_t y, int16_t max_w,
                              const char *text, uint16_t fg, uint8_t scale);

// Draw large precision 7-segment style frequency digits (0-9, '.', '-').
// Returns pixel width drawn.
int16_t ui_gfx_draw_big_freq(ui_gfx_t *g, int16_t x, int16_t y, const char *freq_str,
                             int16_t digit_w, int16_t digit_h, int16_t thick, uint16_t fg);

// Segmented signal/meter bar (e.g. S-Meter, WAM, USN, modulation).
void ui_gfx_draw_segmented_bar(ui_gfx_t *g, int16_t x, int16_t y, int16_t w, int16_t h,
                               uint8_t segments, uint8_t active_segments,
                               uint16_t col_low, uint16_t col_mid, uint16_t col_high);

// Segmented signal/meter bar with optional 1-based peak-hold marker segment.
void ui_gfx_draw_segmented_bar_peak(ui_gfx_t *g, int16_t x, int16_t y, int16_t w, int16_t h,
                                    uint8_t segments, uint8_t active_segments,
                                    uint8_t peak_segment,
                                    uint16_t col_low, uint16_t col_mid, uint16_t col_high,
                                    uint16_t col_peak);

// Pill badge with centered text.
void ui_gfx_draw_badge(ui_gfx_t *g, int16_t x, int16_t y, int16_t w, int16_t h,
                       const char *label, uint16_t bg, uint16_t fg, uint16_t border);

// Battery icon (24x11 px) showing fill level and charging/USB state.
void ui_gfx_draw_battery(ui_gfx_t *g, int16_t x, int16_t y, uint8_t pct, bool valid);
