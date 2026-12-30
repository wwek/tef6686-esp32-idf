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

// Runtime themeable RGB565 palette (6 built-in themes + custom override hook
// for future on-device theme editor).
#define UI_THEME_COUNT 6U

typedef enum {
    UI_THEME_DARK_INSTRUMENT = 0,
    UI_THEME_ESSENCE         = 1,
    UI_THEME_DAYLIGHT        = 2,
    UI_THEME_AMBER           = 3,
    UI_THEME_GREEN_DX        = 4,
    UI_THEME_HIGH_CONTRAST   = 5,
} ui_theme_id_t;

typedef struct {
    uint16_t bg;
    uint16_t card;
    uint16_t card_alt;
    uint16_t border;
    uint16_t text;
    uint16_t muted;
    uint16_t accent;
    uint16_t freq;
    uint16_t amber;
    uint16_t green;
    uint16_t yellow;
    uint16_t orange;
    uint16_t red;
    uint16_t indigo;
    uint16_t bar_off;
} ui_theme_palette_t;

const ui_theme_palette_t *ui_gfx_palette(void);
void ui_gfx_set_theme(uint8_t theme_idx);
uint8_t ui_gfx_get_theme(void);
const char *ui_gfx_theme_name(uint8_t theme_idx);
// Pass non-NULL to install a runtime custom palette, or NULL to return to built-in theme.
void ui_gfx_set_custom_palette(const ui_theme_palette_t *custom);

#define UI_COL_BG           (ui_gfx_palette()->bg)
#define UI_COL_CARD         (ui_gfx_palette()->card)
#define UI_COL_CARD_ALT     (ui_gfx_palette()->card_alt)
#define UI_COL_BORDER       (ui_gfx_palette()->border)
#define UI_COL_TEXT         (ui_gfx_palette()->text)
#define UI_COL_MUTED        (ui_gfx_palette()->muted)
#define UI_COL_ACCENT       (ui_gfx_palette()->accent)
#define UI_COL_FREQ         (ui_gfx_palette()->freq)
#define UI_COL_AMBER        (ui_gfx_palette()->amber)
#define UI_COL_GREEN        (ui_gfx_palette()->green)
#define UI_COL_YELLOW       (ui_gfx_palette()->yellow)
#define UI_COL_ORANGE       (ui_gfx_palette()->orange)
#define UI_COL_RED          (ui_gfx_palette()->red)
#define UI_COL_INDIGO       (ui_gfx_palette()->indigo)
#define UI_COL_BAR_OFF      (ui_gfx_palette()->bar_off)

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
