// Non-blocking pure-C audio cue and Morse code generator for blind/low-vision use.
// Injects tone output via a callback (wired to tef6686_set_wavegen in ui_app.c)
// so Layer 3 stays completely decoupled from Layer 1 radio drivers.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UI_AUDIOCUES_OFF          0U
#define UI_AUDIOCUES_BEEP         1U
#define UI_AUDIOCUES_MORSE        2U
#define UI_AUDIOCUES_MODE_COUNT   3U

#define UI_AUDIOCUES_QUEUE_LEN    16U
#define UI_AUDIOCUES_MORSE_MAX    32U
#define UI_AUDIOCUES_TONE_AMP     (-5)  // dB attenuation matching wavegen safe level
#define UI_AUDIOCUES_MORSE_HZ     700U
#define UI_AUDIOCUES_MORSE_UNIT   60U   // 20 WPM dit length (ms)

// Callback turning the hardware tone generator on/off.
// freq_hz == 0 or on == false silences the generator and restores mute state if needed.
typedef void (*ui_audiocues_tone_cb_t)(void *ctx, bool on, int16_t amplitude, uint16_t freq_hz);

typedef struct {
    uint16_t freq_hz;     // 0 = silence gap
    uint16_t duration_ms;
} ui_audiocues_step_t;

typedef struct {
    uint8_t mode; // UI_AUDIOCUES_OFF / BEEP / MORSE
    // Non-blocking ring queue for short cue tones and gaps
    ui_audiocues_step_t queue[UI_AUDIOCUES_QUEUE_LEN];
    uint8_t q_head;
    uint8_t q_tail;
    uint8_t q_count;
    bool tone_active;
    bool step_running;
    uint32_t step_end_ms;
    // Non-blocking Morse state machine (runs when cue queue is empty)
    char morse_text[UI_AUDIOCUES_MORSE_MAX];
    uint8_t morse_idx;
    uint8_t morse_elem;
    bool morse_active;
    bool morse_keyed;
    uint32_t morse_next_ms;
} ui_audiocues_t;

void ui_audiocues_init(ui_audiocues_t *ac, uint8_t mode);
const char *ui_audiocues_mode_name(uint8_t mode);
// Updates mode; emits transition tick when changing mode (including going to Off).
void ui_audiocues_set_mode(ui_audiocues_t *ac, uint8_t new_mode,
                           ui_audiocues_tone_cb_t cb, void *ctx);
// Immediately clears queued cues, stops Morse playback, and guarantees tone off.
void ui_audiocues_stop_all(ui_audiocues_t *ac, ui_audiocues_tone_cb_t cb, void *ctx);

// Fixed short-tone vocabulary (mirrors PE5PVB audiocues.h semantics).
void ui_audiocues_position(ui_audiocues_t *ac, uint8_t index, uint8_t count);
void ui_audiocues_value(ui_audiocues_t *ac, bool up);
void ui_audiocues_open(ui_audiocues_t *ac);
void ui_audiocues_back(ui_audiocues_t *ac);
void ui_audiocues_on_off(ui_audiocues_t *ac, bool on);
void ui_audiocues_confirm(ui_audiocues_t *ac);
void ui_audiocues_error(ui_audiocues_t *ac);
void ui_audiocues_digit(ui_audiocues_t *ac, uint8_t digit);
void ui_audiocues_backspace(ui_audiocues_t *ac);

// Lookup Morse pattern for ASCII char (A-Z, a-z, 0-9, '.', '-', '/', '?').
// Returns "" for whitespace or unsupported characters.
const char *ui_audiocues_morse_pattern(char c);
// Enqueue Morse text (active only when mode == UI_AUDIOCUES_MORSE).
void ui_audiocues_speak_morse(ui_audiocues_t *ac, const char *text);
// Helper to format and speak current frequency in Morse (e.g. "98.5" or "720").
void ui_audiocues_speak_freq_morse(ui_audiocues_t *ac, uint8_t band, uint32_t freq_khz);

// Advances non-blocking cue queue and Morse state machine using wrap-safe ms ticks.
void ui_audiocues_tick(ui_audiocues_t *ac, uint32_t now_ms,
                       ui_audiocues_tone_cb_t cb, void *ctx);
bool ui_audiocues_is_busy(const ui_audiocues_t *ac);
