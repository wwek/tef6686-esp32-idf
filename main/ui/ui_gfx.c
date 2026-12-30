#include "ui_gfx.h"

#include <string.h>

static const ui_theme_palette_t s_themes[UI_THEME_BUILTIN_COUNT] = {
    [UI_THEME_DARK_INSTRUMENT] = {
        .bg       = UI_RGB565(10, 14, 20),
        .card     = UI_RGB565(18, 25, 35),
        .card_alt = UI_RGB565(24, 34, 48),
        .border   = UI_RGB565(40, 56, 76),
        .text     = UI_RGB565(240, 245, 250),
        .muted    = UI_RGB565(128, 146, 168),
        .accent   = UI_RGB565(56, 189, 248),
        .freq     = UI_RGB565(248, 250, 252),
        .amber    = UI_RGB565(245, 158, 11),
        .green    = UI_RGB565(34, 197, 94),
        .yellow   = UI_RGB565(234, 179, 8),
        .orange   = UI_RGB565(249, 115, 22),
        .red      = UI_RGB565(239, 68, 68),
        .indigo   = UI_RGB565(129, 140, 248),
        .bar_off  = UI_RGB565(30, 41, 56),
    },
    [UI_THEME_ESSENCE] = {
        .bg       = UI_RGB565(12, 16, 28),
        .card     = UI_RGB565(20, 28, 46),
        .card_alt = UI_RGB565(28, 40, 66),
        .border   = UI_RGB565(54, 78, 118),
        .text     = UI_RGB565(236, 244, 255),
        .muted    = UI_RGB565(138, 160, 196),
        .accent   = UI_RGB565(96, 165, 250),
        .freq     = UI_RGB565(255, 255, 255),
        .amber    = UI_RGB565(251, 191, 36),
        .green    = UI_RGB565(52, 211, 153),
        .yellow   = UI_RGB565(250, 204, 21),
        .orange   = UI_RGB565(251, 146, 60),
        .red      = UI_RGB565(248, 113, 113),
        .indigo   = UI_RGB565(165, 180, 252),
        .bar_off  = UI_RGB565(34, 48, 76),
    },
    [UI_THEME_DAYLIGHT] = {
        .bg       = UI_RGB565(238, 242, 247),
        .card     = UI_RGB565(255, 255, 255),
        .card_alt = UI_RGB565(224, 232, 242),
        .border   = UI_RGB565(156, 174, 196),
        .text     = UI_RGB565(15, 23, 42),
        .muted    = UI_RGB565(71, 85, 105),
        .accent   = UI_RGB565(2, 112, 198),
        .freq     = UI_RGB565(10, 18, 34),
        .amber    = UI_RGB565(180, 83, 9),
        .green    = UI_RGB565(21, 128, 61),
        .yellow   = UI_RGB565(161, 98, 7),
        .orange   = UI_RGB565(194, 65, 12),
        .red      = UI_RGB565(185, 28, 28),
        .indigo   = UI_RGB565(67, 56, 202),
        .bar_off  = UI_RGB565(203, 213, 225),
    },
    [UI_THEME_AMBER] = {
        .bg       = UI_RGB565(16, 10, 4),
        .card     = UI_RGB565(28, 18, 8),
        .card_alt = UI_RGB565(42, 26, 10),
        .border   = UI_RGB565(92, 58, 20),
        .text     = UI_RGB565(254, 235, 200),
        .muted    = UI_RGB565(186, 134, 72),
        .accent   = UI_RGB565(245, 158, 11),
        .freq     = UI_RGB565(255, 210, 112),
        .amber    = UI_RGB565(251, 191, 36),
        .green    = UI_RGB565(163, 230, 53),
        .yellow   = UI_RGB565(253, 224, 71),
        .orange   = UI_RGB565(251, 146, 60),
        .red      = UI_RGB565(248, 81, 73),
        .indigo   = UI_RGB565(217, 119, 6),
        .bar_off  = UI_RGB565(52, 34, 14),
    },
    [UI_THEME_GREEN_DX] = {
        .bg       = UI_RGB565(6, 16, 10),
        .card     = UI_RGB565(12, 28, 18),
        .card_alt = UI_RGB565(18, 42, 28),
        .border   = UI_RGB565(36, 84, 54),
        .text     = UI_RGB565(214, 252, 226),
        .muted    = UI_RGB565(104, 166, 128),
        .accent   = UI_RGB565(34, 197, 94),
        .freq     = UI_RGB565(134, 239, 172),
        .amber    = UI_RGB565(234, 179, 8),
        .green    = UI_RGB565(74, 222, 128),
        .yellow   = UI_RGB565(250, 204, 21),
        .orange   = UI_RGB565(249, 115, 22),
        .red      = UI_RGB565(239, 68, 68),
        .indigo   = UI_RGB565(45, 212, 191),
        .bar_off  = UI_RGB565(22, 48, 32),
    },
    [UI_THEME_HIGH_CONTRAST] = {
        .bg       = UI_RGB565(0, 0, 0),
        .card     = UI_RGB565(14, 14, 14),
        .card_alt = UI_RGB565(28, 28, 28),
        .border   = UI_RGB565(148, 148, 148),
        .text     = UI_RGB565(255, 255, 255),
        .muted    = UI_RGB565(192, 192, 192),
        .accent   = UI_RGB565(0, 229, 255),
        .freq     = UI_RGB565(255, 255, 0),
        .amber    = UI_RGB565(255, 196, 0),
        .green    = UI_RGB565(0, 255, 96),
        .yellow   = UI_RGB565(255, 255, 0),
        .orange   = UI_RGB565(255, 128, 0),
        .red      = UI_RGB565(255, 56, 56),
        .indigo   = UI_RGB565(168, 168, 255),
        .bar_off  = UI_RGB565(44, 44, 44),
    },
};

static const char *const s_theme_names[UI_THEME_COUNT] = {
    "Dark Instrument",
    "Essence",
    "Daylight",
    "Amber",
    "Green-DX",
    "High-Contrast",
    "Custom 1",
    "Custom 2",
    "Custom 3",
};

static uint8_t s_active_theme = UI_THEME_DARK_INSTRUMENT;
static bool s_has_custom_palette;
static ui_theme_palette_t s_custom_palette;
static bool s_custom_slots_inited;
static ui_custom_theme_t s_custom_slots[UI_THEME_CUSTOM_SLOTS];
static ui_theme_palette_t s_custom_slot_palettes[UI_THEME_CUSTOM_SLOTS];

uint16_t ui_gfx_rgb565_from_rgb8(uint8_t r, uint8_t g, uint8_t b)
{
    return UI_RGB565_RAW(r, g, b);
}

void ui_gfx_rgb565_to_rgb8(uint16_t raw565, uint8_t *r, uint8_t *g, uint8_t *b)
{
    uint8_t r5 = (uint8_t)((raw565 >> 11) & 0x1FU);
    uint8_t g6 = (uint8_t)((raw565 >> 5) & 0x3FU);
    uint8_t b5 = (uint8_t)(raw565 & 0x1FU);
    if (r != NULL) {
        *r = (uint8_t)((r5 << 3) | (r5 >> 2));
    }
    if (g != NULL) {
        *g = (uint8_t)((g6 << 2) | (g6 >> 4));
    }
    if (b != NULL) {
        *b = (uint8_t)((b5 << 3) | (b5 >> 2));
    }
}

uint16_t ui_gfx_swap565(uint16_t c)
{
    return (uint16_t)((c >> 8) | (c << 8));
}

static uint16_t blend_raw565(uint16_t a, uint16_t b, uint8_t b_pct)
{
    uint8_t ar, ag, ab, br, bg, bb;
    ui_gfx_rgb565_to_rgb8(a, &ar, &ag, &ab);
    ui_gfx_rgb565_to_rgb8(b, &br, &bg, &bb);
    uint16_t ap = (uint16_t)(100U - b_pct);
    uint8_t rr = (uint8_t)(((uint16_t)ar * ap + (uint16_t)br * b_pct) / 100U);
    uint8_t rg = (uint8_t)(((uint16_t)ag * ap + (uint16_t)bg * b_pct) / 100U);
    uint8_t rb = (uint8_t)(((uint16_t)ab * ap + (uint16_t)bb * b_pct) / 100U);
    return ui_gfx_rgb565_from_rgb8(rr, rg, rb);
}

void ui_gfx_default_custom_theme(uint8_t slot, ui_custom_theme_t *out)
{
    if (out == NULL) {
        return;
    }
    switch (slot % UI_THEME_CUSTOM_SLOTS) {
    case 0U: // Midnight Cyan
        out->bg     = UI_RGB565_RAW(10, 14, 24);
        out->card   = UI_RGB565_RAW(20, 28, 44);
        out->accent = UI_RGB565_RAW(0, 212, 255);
        out->text   = UI_RGB565_RAW(240, 248, 255);
        out->border = UI_RGB565_RAW(48, 72, 104);
        break;
    case 1U: // Sunset Coral
        out->bg     = UI_RGB565_RAW(22, 12, 18);
        out->card   = UI_RGB565_RAW(36, 20, 30);
        out->accent = UI_RGB565_RAW(255, 112, 136);
        out->text   = UI_RGB565_RAW(255, 240, 244);
        out->border = UI_RGB565_RAW(96, 52, 72);
        break;
    case 2U: // Studio Slate
    default:
        out->bg     = UI_RGB565_RAW(16, 20, 20);
        out->card   = UI_RGB565_RAW(28, 34, 34);
        out->accent = UI_RGB565_RAW(168, 232, 64);
        out->text   = UI_RGB565_RAW(242, 248, 240);
        out->border = UI_RGB565_RAW(64, 82, 76);
        break;
    }
}

void ui_gfx_derive_palette_from_5(const ui_custom_theme_t *core, ui_theme_palette_t *out)
{
    if (core == NULL || out == NULL) {
        return;
    }
    uint8_t br, bg, bb;
    ui_gfx_rgb565_to_rgb8(core->bg, &br, &bg, &bb);
    uint16_t luma = (uint16_t)((uint16_t)br * 30U + (uint16_t)bg * 59U + (uint16_t)bb * 11U) / 100U;
    bool is_light = luma >= 128U;

    uint16_t card_alt_raw = blend_raw565(core->card, core->accent, 14U);
    uint16_t muted_raw    = blend_raw565(core->text, core->bg, 42U);
    uint16_t freq_raw     = is_light ? blend_raw565(core->text, 0x0000U, 25U)
                                     : blend_raw565(core->text, 0xFFFFU, 30U);
    uint16_t bar_off_raw  = blend_raw565(core->card, core->border, 38U);

    out->bg       = ui_gfx_swap565(core->bg);
    out->card     = ui_gfx_swap565(core->card);
    out->card_alt = ui_gfx_swap565(card_alt_raw);
    out->border   = ui_gfx_swap565(core->border);
    out->text     = ui_gfx_swap565(core->text);
    out->muted    = ui_gfx_swap565(muted_raw);
    out->accent   = ui_gfx_swap565(core->accent);
    out->freq     = ui_gfx_swap565(freq_raw);
    out->bar_off  = ui_gfx_swap565(bar_off_raw);
    if (is_light) {
        out->amber  = UI_RGB565(180, 83, 9);
        out->green  = UI_RGB565(21, 128, 61);
        out->yellow = UI_RGB565(161, 98, 7);
        out->orange = UI_RGB565(194, 65, 12);
        out->red    = UI_RGB565(185, 28, 28);
        out->indigo = UI_RGB565(67, 56, 202);
    } else {
        out->amber  = UI_RGB565(245, 158, 11);
        out->green  = UI_RGB565(34, 197, 94);
        out->yellow = UI_RGB565(234, 179, 8);
        out->orange = UI_RGB565(249, 115, 22);
        out->red    = UI_RGB565(239, 68, 68);
        out->indigo = UI_RGB565(129, 140, 248);
    }
}

static void ensure_custom_slots_init(void)
{
    if (s_custom_slots_inited) {
        return;
    }
    s_custom_slots_inited = true;
    for (uint8_t i = 0U; i < UI_THEME_CUSTOM_SLOTS; i++) {
        ui_gfx_default_custom_theme(i, &s_custom_slots[i]);
        ui_gfx_derive_palette_from_5(&s_custom_slots[i], &s_custom_slot_palettes[i]);
    }
}

void ui_gfx_set_custom_slot(uint8_t slot, const ui_custom_theme_t *core)
{
    if (slot >= UI_THEME_CUSTOM_SLOTS || core == NULL) {
        return;
    }
    ensure_custom_slots_init();
    s_custom_slots[slot] = *core;
    ui_gfx_derive_palette_from_5(&s_custom_slots[slot], &s_custom_slot_palettes[slot]);
}

void ui_gfx_get_custom_slot(uint8_t slot, ui_custom_theme_t *out)
{
    if (out == NULL) {
        return;
    }
    ensure_custom_slots_init();
    if (slot >= UI_THEME_CUSTOM_SLOTS) {
        slot = 0U;
    }
    *out = s_custom_slots[slot];
}

const ui_theme_palette_t *ui_gfx_palette(void)
{
    if (s_has_custom_palette) {
        return &s_custom_palette;
    }
    if (s_active_theme >= UI_THEME_BUILTIN_COUNT && s_active_theme < UI_THEME_COUNT) {
        ensure_custom_slots_init();
        return &s_custom_slot_palettes[s_active_theme - UI_THEME_BUILTIN_COUNT];
    }
    return &s_themes[s_active_theme < UI_THEME_BUILTIN_COUNT ? s_active_theme : 0U];
}

void ui_gfx_set_theme(uint8_t theme_idx)
{
    if (theme_idx >= UI_THEME_COUNT) {
        theme_idx = UI_THEME_DARK_INSTRUMENT;
    }
    s_active_theme = theme_idx;
}

uint8_t ui_gfx_get_theme(void)
{
    return s_active_theme;
}

const char *ui_gfx_theme_name(uint8_t theme_idx)
{
    if (theme_idx >= UI_THEME_COUNT) {
        theme_idx = UI_THEME_DARK_INSTRUMENT;
    }
    return s_theme_names[theme_idx];
}

void ui_gfx_set_custom_palette(const ui_theme_palette_t *custom)
{
    if (custom == NULL) {
        s_has_custom_palette = false;
        return;
    }
    s_custom_palette = *custom;
    s_has_custom_palette = true;
}

// Compact 5x7(+1 descender row) ASCII bitmap font (0x20..0x7E), 5 bytes per glyph,
// column-major, LSB = top row (bit 0..6 regular, bit 7 descender for g/p/q/y).
static const uint8_t s_font5x7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00}, // ' '
    {0x00,0x00,0x5F,0x00,0x00}, // '!'
    {0x00,0x07,0x00,0x07,0x00}, // '"'
    {0x14,0x7F,0x14,0x7F,0x14}, // '#'
    {0x24,0x2A,0x7F,0x2A,0x12}, // '$'
    {0x23,0x13,0x08,0x64,0x62}, // '%'
    {0x36,0x49,0x55,0x22,0x50}, // '&'
    {0x00,0x05,0x03,0x00,0x00}, // '''
    {0x00,0x1C,0x22,0x41,0x00}, // '('
    {0x00,0x41,0x22,0x1C,0x00}, // ')'
    {0x14,0x08,0x3E,0x08,0x14}, // '*'
    {0x08,0x08,0x3E,0x08,0x08}, // '+'
    {0x00,0x50,0x30,0x00,0x00}, // ','
    {0x08,0x08,0x08,0x08,0x08}, // '-'
    {0x00,0x60,0x60,0x00,0x00}, // '.'
    {0x20,0x10,0x08,0x04,0x02}, // '/'
    {0x3E,0x51,0x49,0x45,0x3E}, // '0'
    {0x00,0x42,0x7F,0x40,0x00}, // '1'
    {0x42,0x61,0x51,0x49,0x46}, // '2'
    {0x21,0x41,0x45,0x4B,0x31}, // '3'
    {0x18,0x14,0x12,0x7F,0x10}, // '4'
    {0x27,0x45,0x45,0x45,0x39}, // '5'
    {0x3C,0x4A,0x49,0x49,0x30}, // '6'
    {0x01,0x71,0x09,0x05,0x03}, // '7'
    {0x36,0x49,0x49,0x49,0x36}, // '8'
    {0x06,0x49,0x49,0x29,0x1E}, // '9'
    {0x00,0x36,0x36,0x00,0x00}, // ':'
    {0x00,0x56,0x36,0x00,0x00}, // ';'
    {0x08,0x14,0x22,0x41,0x00}, // '<'
    {0x14,0x14,0x14,0x14,0x14}, // '='
    {0x00,0x41,0x22,0x14,0x08}, // '>'
    {0x02,0x01,0x51,0x09,0x06}, // '?'
    {0x32,0x49,0x79,0x41,0x3E}, // '@'
    {0x7E,0x11,0x11,0x11,0x7E}, // 'A'
    {0x7F,0x49,0x49,0x49,0x36}, // 'B'
    {0x3E,0x41,0x41,0x41,0x22}, // 'C'
    {0x7F,0x41,0x41,0x22,0x1C}, // 'D'
    {0x7F,0x49,0x49,0x49,0x41}, // 'E'
    {0x7F,0x09,0x09,0x09,0x01}, // 'F'
    {0x3E,0x41,0x49,0x49,0x7A}, // 'G'
    {0x7F,0x08,0x08,0x08,0x7F}, // 'H'
    {0x00,0x41,0x7F,0x41,0x00}, // 'I'
    {0x20,0x40,0x41,0x3F,0x01}, // 'J'
    {0x7F,0x08,0x14,0x22,0x41}, // 'K'
    {0x7F,0x40,0x40,0x40,0x40}, // 'L'
    {0x7F,0x02,0x0C,0x02,0x7F}, // 'M'
    {0x7F,0x04,0x08,0x10,0x7F}, // 'N'
    {0x3E,0x41,0x41,0x41,0x3E}, // 'O'
    {0x7F,0x09,0x09,0x09,0x06}, // 'P'
    {0x3E,0x41,0x51,0x21,0x5E}, // 'Q'
    {0x7F,0x09,0x19,0x29,0x46}, // 'R'
    {0x46,0x49,0x49,0x49,0x31}, // 'S'
    {0x01,0x01,0x7F,0x01,0x01}, // 'T'
    {0x3F,0x40,0x40,0x40,0x3F}, // 'U'
    {0x1F,0x20,0x40,0x20,0x1F}, // 'V'
    {0x3F,0x40,0x38,0x40,0x3F}, // 'W'
    {0x63,0x14,0x08,0x14,0x63}, // 'X'
    {0x07,0x08,0x70,0x08,0x07}, // 'Y'
    {0x61,0x51,0x49,0x45,0x43}, // 'Z'
    {0x00,0x7F,0x41,0x41,0x00}, // '['
    {0x02,0x04,0x08,0x10,0x20}, // '\'
    {0x00,0x41,0x41,0x7F,0x00}, // ']'
    {0x04,0x02,0x01,0x02,0x04}, // '^'
    {0x40,0x40,0x40,0x40,0x40}, // '_'
    {0x00,0x01,0x02,0x04,0x00}, // '`'
    {0x20,0x54,0x54,0x54,0x78}, // 'a'
    {0x7F,0x48,0x44,0x44,0x38}, // 'b'
    {0x38,0x44,0x44,0x44,0x20}, // 'c'
    {0x38,0x44,0x44,0x48,0x7F}, // 'd'
    {0x38,0x54,0x54,0x54,0x18}, // 'e'
    {0x08,0x7E,0x09,0x01,0x02}, // 'f'
    {0x18,0xA4,0xA4,0xA4,0x7C}, // 'g'
    {0x7F,0x08,0x04,0x04,0x78}, // 'h'
    {0x00,0x44,0x7D,0x40,0x00}, // 'i'
    {0x20,0x40,0x44,0x3D,0x00}, // 'j'
    {0x7F,0x10,0x28,0x44,0x00}, // 'k'
    {0x00,0x41,0x7F,0x40,0x00}, // 'l'
    {0x7C,0x04,0x18,0x04,0x78}, // 'm'
    {0x7C,0x08,0x04,0x04,0x78}, // 'n'
    {0x38,0x44,0x44,0x44,0x38}, // 'o'
    {0xFC,0x24,0x24,0x24,0x18}, // 'p'
    {0x18,0x24,0x24,0x24,0xFC}, // 'q'
    {0x7C,0x08,0x04,0x04,0x08}, // 'r'
    {0x48,0x54,0x54,0x54,0x20}, // 's'
    {0x04,0x3F,0x44,0x40,0x20}, // 't'
    {0x3C,0x40,0x40,0x20,0x7C}, // 'u'
    {0x1C,0x20,0x40,0x20,0x1C}, // 'v'
    {0x3C,0x40,0x30,0x40,0x3C}, // 'w'
    {0x44,0x28,0x10,0x28,0x44}, // 'x'
    {0x1C,0xA0,0xA0,0xA0,0x7C}, // 'y'
    {0x44,0x64,0x54,0x4C,0x44}, // 'z'
    {0x00,0x08,0x36,0x41,0x00}, // '{'
    {0x00,0x00,0x7F,0x00,0x00}, // '|'
    {0x00,0x41,0x36,0x08,0x00}, // '}'
    {0x08,0x04,0x08,0x10,0x08}, // '~'
};

void ui_gfx_begin_band(ui_gfx_t *g, uint16_t *buf, int16_t width, int16_t band_y, int16_t band_h)
{
    if (g == NULL) {
        return;
    }
    g->buf = buf;
    g->width = width;
    g->band_y = band_y;
    g->band_h = band_h;
}

void ui_gfx_clear(ui_gfx_t *g, uint16_t color)
{
    if (g == NULL || g->buf == NULL || g->width <= 0 || g->band_h <= 0) {
        return;
    }
    size_t count = (size_t)g->width * (size_t)g->band_h;
    for (size_t i = 0; i < count; i++) {
        g->buf[i] = color;
    }
}

void ui_gfx_pixel(ui_gfx_t *g, int16_t x, int16_t y, uint16_t color)
{
    if (g == NULL || g->buf == NULL) {
        return;
    }
    if (x < 0 || x >= g->width) {
        return;
    }
    int16_t ly = (int16_t)(y - g->band_y);
    if (ly < 0 || ly >= g->band_h) {
        return;
    }
    g->buf[(size_t)ly * (size_t)g->width + (size_t)x] = color;
}

void ui_gfx_fill_rect(ui_gfx_t *g, int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color)
{
    if (g == NULL || g->buf == NULL || w <= 0 || h <= 0) {
        return;
    }
    int16_t x0 = x < 0 ? 0 : x;
    int16_t x1 = (int16_t)(x + w);
    if (x1 > g->width) {
        x1 = g->width;
    }
    if (x0 >= x1) {
        return;
    }

    int16_t y0 = y < g->band_y ? g->band_y : y;
    int16_t y1 = (int16_t)(y + h);
    int16_t band_end = (int16_t)(g->band_y + g->band_h);
    if (y1 > band_end) {
        y1 = band_end;
    }
    if (y0 >= y1) {
        return;
    }

    for (int16_t py = y0; py < y1; py++) {
        uint16_t *row = g->buf + (size_t)(py - g->band_y) * (size_t)g->width + (size_t)x0;
        for (int16_t px = x0; px < x1; px++) {
            *row++ = color;
        }
    }
}

void ui_gfx_hline(ui_gfx_t *g, int16_t x, int16_t y, int16_t w, uint16_t color)
{
    ui_gfx_fill_rect(g, x, y, w, 1, color);
}

void ui_gfx_hline_dashed(ui_gfx_t *g, int16_t x, int16_t y, int16_t w,
                         int16_t dash_len, int16_t gap_len, uint16_t color)
{
    if (g == NULL || w <= 0 || dash_len <= 0 || gap_len < 0) {
        return;
    }
    int16_t step = (int16_t)(dash_len + gap_len);
    int16_t end_x = (int16_t)(x + w);
    for (int16_t cx = x; cx < end_x; cx = (int16_t)(cx + step)) {
        int16_t seg = dash_len;
        if (cx + seg > end_x) {
            seg = (int16_t)(end_x - cx);
        }
        ui_gfx_fill_rect(g, cx, y, seg, 1, color);
    }
}

void ui_gfx_vline(ui_gfx_t *g, int16_t x, int16_t y, int16_t h, uint16_t color)
{
    ui_gfx_fill_rect(g, x, y, 1, h, color);
}

void ui_gfx_draw_rect(ui_gfx_t *g, int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    ui_gfx_hline(g, x, y, w, color);
    ui_gfx_hline(g, x, (int16_t)(y + h - 1), w, color);
    ui_gfx_vline(g, x, y, h, color);
    ui_gfx_vline(g, (int16_t)(x + w - 1), y, h, color);
}

void ui_gfx_draw_char(ui_gfx_t *g, int16_t x, int16_t y, char c, uint16_t fg, uint8_t scale)
{
    if (g == NULL || scale == 0U) {
        return;
    }
    if (y + 8 * (int16_t)scale <= g->band_y || y >= g->band_y + g->band_h) {
        return;
    }
    uint8_t uc = (uint8_t)c;
    if (uc < 0x20U || uc > 0x7EU) {
        uc = '?';
    }
    const uint8_t *cols = s_font5x7[uc - 0x20U];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = cols[col];
        if (bits == 0U) {
            continue;
        }
        for (int row = 0; row < 8; row++) {
            if ((bits & (1U << row)) != 0U) {
                ui_gfx_fill_rect(g,
                                 (int16_t)(x + col * scale),
                                 (int16_t)(y + row * scale),
                                 (int16_t)scale,
                                 (int16_t)scale,
                                 fg);
            }
        }
    }
}

void ui_gfx_draw_text(ui_gfx_t *g, int16_t x, int16_t y, const char *text, uint16_t fg, uint8_t scale)
{
    if (g == NULL || text == NULL || scale == 0U) {
        return;
    }
    int16_t adv = (int16_t)(6 * scale);
    int16_t cx = x;
    while (*text != '\0') {
        ui_gfx_draw_char(g, cx, y, *text, fg, scale);
        cx = (int16_t)(cx + adv);
        text++;
    }
}

void ui_gfx_draw_text_clipped(ui_gfx_t *g, int16_t x, int16_t y, int16_t max_w,
                              const char *text, uint16_t fg, uint8_t scale)
{
    if (g == NULL || text == NULL || scale == 0U || max_w <= 0) {
        return;
    }
    int16_t adv = (int16_t)(6 * scale);
    int16_t limit = (int16_t)(x + max_w);
    int16_t cx = x;
    while (*text != '\0' && (cx + 5 * (int16_t)scale) <= limit) {
        ui_gfx_draw_char(g, cx, y, *text, fg, scale);
        cx = (int16_t)(cx + adv);
        text++;
    }
}

// Segment bitmask: a=0x01, b=0x02, c=0x04, d=0x08, e=0x10, f=0x20, g=0x40.
static uint8_t seg_mask_for_char(char c)
{
    switch (c) {
    case '0': return 0x3FU;
    case '1': return 0x06U;
    case '2': return 0x5BU;
    case '3': return 0x4FU;
    case '4': return 0x66U;
    case '5': return 0x6DU;
    case '6': return 0x7DU;
    case '7': return 0x07U;
    case '8': return 0x7FU;
    case '9': return 0x6FU;
    case '-': return 0x40U;
    default:  return 0x00U;
    }
}

int16_t ui_gfx_draw_big_freq(ui_gfx_t *g, int16_t x, int16_t y, const char *freq_str,
                             int16_t digit_w, int16_t digit_h, int16_t thick, uint16_t fg)
{
    if (g == NULL || freq_str == NULL || digit_w < 8 || digit_h < 14 || thick < 2) {
        return 0;
    }
    int16_t cx = x;
    int16_t half_h = (int16_t)(digit_h / 2);
    int16_t gap = (int16_t)(thick + 2);
    int16_t inset = 1;

    while (*freq_str != '\0') {
        char c = *freq_str++;
        if (c == '.') {
            int16_t dot = (int16_t)(thick + 1);
            ui_gfx_fill_rect(g, (int16_t)(cx + 1), (int16_t)(y + digit_h - dot), dot, dot, fg);
            cx = (int16_t)(cx + dot + 4);
            continue;
        }
        if (c == ' ') {
            cx = (int16_t)(cx + digit_w / 2);
            continue;
        }

        uint8_t mask = seg_mask_for_char(c);
        // a (top)
        if (mask & 0x01U) {
            ui_gfx_fill_rect(g, (int16_t)(cx + inset), y, (int16_t)(digit_w - 2 * inset), thick, fg);
        }
        // b (top-right)
        if (mask & 0x02U) {
            ui_gfx_fill_rect(g, (int16_t)(cx + digit_w - thick), (int16_t)(y + inset),
                             thick, (int16_t)(half_h - inset), fg);
        }
        // c (bottom-right)
        if (mask & 0x04U) {
            ui_gfx_fill_rect(g, (int16_t)(cx + digit_w - thick), (int16_t)(y + half_h),
                             thick, (int16_t)(digit_h - half_h - inset), fg);
        }
        // d (bottom)
        if (mask & 0x08U) {
            ui_gfx_fill_rect(g, (int16_t)(cx + inset), (int16_t)(y + digit_h - thick),
                             (int16_t)(digit_w - 2 * inset), thick, fg);
        }
        // e (bottom-left)
        if (mask & 0x10U) {
            ui_gfx_fill_rect(g, cx, (int16_t)(y + half_h),
                             thick, (int16_t)(digit_h - half_h - inset), fg);
        }
        // f (top-left)
        if (mask & 0x20U) {
            ui_gfx_fill_rect(g, cx, (int16_t)(y + inset),
                             thick, (int16_t)(half_h - inset), fg);
        }
        // g (middle)
        if (mask & 0x40U) {
            ui_gfx_fill_rect(g, (int16_t)(cx + inset), (int16_t)(y + half_h - thick / 2),
                             (int16_t)(digit_w - 2 * inset), thick, fg);
        }

        cx = (int16_t)(cx + digit_w + gap);
    }

    return (int16_t)(cx - x);
}

void ui_gfx_draw_segmented_bar_peak(ui_gfx_t *g, int16_t x, int16_t y, int16_t w, int16_t h,
                                    uint8_t segments, uint8_t active_segments,
                                    uint8_t peak_segment,
                                    uint16_t col_low, uint16_t col_mid, uint16_t col_high,
                                    uint16_t col_peak)
{
    if (g == NULL || segments == 0U || w <= 0 || h <= 0) {
        return;
    }
    int16_t gap = 2;
    int16_t seg_w = (int16_t)((w - (int16_t)(segments - 1U) * gap) / (int16_t)segments);
    if (seg_w < 2) {
        gap = 1;
        seg_w = (int16_t)((w - (int16_t)(segments - 1U) * gap) / (int16_t)segments);
    }
    if (seg_w < 1) {
        seg_w = 1;
    }

    for (uint8_t i = 0; i < segments; i++) {
        uint16_t col = UI_COL_BAR_OFF;
        if (peak_segment > 0U && peak_segment <= segments &&
            (uint8_t)(i + 1U) == peak_segment && peak_segment > active_segments) {
            col = col_peak;
        } else if (i < active_segments) {
            uint8_t pct = (uint8_t)(((uint32_t)(i + 1U) * 100U) / segments);
            if (pct <= 55U) {
                col = col_low;
            } else if (pct <= 80U) {
                col = col_mid;
            } else {
                col = col_high;
            }
        }
        int16_t sx = (int16_t)(x + (int16_t)i * (seg_w + gap));
        ui_gfx_fill_rect(g, sx, y, seg_w, h, col);
    }
}

void ui_gfx_draw_segmented_bar(ui_gfx_t *g, int16_t x, int16_t y, int16_t w, int16_t h,
                               uint8_t segments, uint8_t active_segments,
                               uint16_t col_low, uint16_t col_mid, uint16_t col_high)
{
    ui_gfx_draw_segmented_bar_peak(g, x, y, w, h, segments, active_segments, 0U,
                                   col_low, col_mid, col_high, UI_COL_FREQ);
}

void ui_gfx_draw_badge(ui_gfx_t *g, int16_t x, int16_t y, int16_t w, int16_t h,
                       const char *label, uint16_t bg, uint16_t fg, uint16_t border)
{
    ui_gfx_fill_rect(g, x, y, w, h, bg);
    ui_gfx_draw_rect(g, x, y, w, h, border);
    if (label != NULL) {
        int16_t text_w = (int16_t)(strlen(label) * 6U);
        int16_t tx = (int16_t)(x + (w - text_w) / 2);
        int16_t ty = (int16_t)(y + (h - 7) / 2);
        if (tx < x + 2) {
            tx = (int16_t)(x + 2);
        }
        ui_gfx_draw_text_clipped(g, tx, ty, (int16_t)(w - 4), label, fg, 1);
    }
}

void ui_gfx_draw_battery(ui_gfx_t *g, int16_t x, int16_t y, uint8_t pct, bool valid)
{
    uint16_t frame_col = valid ? UI_COL_TEXT : UI_COL_MUTED;
    ui_gfx_draw_rect(g, x, y, 22, 11, frame_col);
    ui_gfx_fill_rect(g, (int16_t)(x + 22), (int16_t)(y + 3), 2, 5, frame_col);

    if (!valid) {
        // USB/external power indicator inside battery frame
        ui_gfx_draw_text(g, (int16_t)(x + 3), (int16_t)(y + 2), "AC", UI_COL_ACCENT, 1);
        return;
    }

    if (pct > 100U) {
        pct = 100U;
    }
    uint16_t fill_col = UI_COL_GREEN;
    if (pct <= 15U) {
        fill_col = UI_COL_RED;
    } else if (pct <= 35U) {
        fill_col = UI_COL_AMBER;
    }
    int16_t fill_w = (int16_t)(((uint32_t)pct * 18U + 50U) / 100U);
    if (fill_w > 0) {
        ui_gfx_fill_rect(g, (int16_t)(x + 2), (int16_t)(y + 2), fill_w, 7, fill_col);
    }
}
