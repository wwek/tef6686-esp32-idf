#include "ui_audiocues.h"

#include <stdio.h>
#include <string.h>

static bool time_reached_ms(uint32_t now_ms, uint32_t deadline_ms)
{
    return (int32_t)(now_ms - deadline_ms) >= 0;
}

static void emit_tone(ui_audiocues_t *ac, bool on, uint16_t freq_hz,
                      ui_audiocues_tone_cb_t cb, void *ctx)
{
    if (on && freq_hz > 0U) {
        if (!ac->tone_active) {
            ac->tone_active = true;
            if (cb != NULL) {
                cb(ctx, true, UI_AUDIOCUES_TONE_AMP, freq_hz);
            }
        } else if (cb != NULL) {
            cb(ctx, true, UI_AUDIOCUES_TONE_AMP, freq_hz);
        }
    } else {
        if (ac->tone_active) {
            ac->tone_active = false;
            if (cb != NULL) {
                cb(ctx, false, 0, 0U);
            }
        }
    }
}

static void clear_queue(ui_audiocues_t *ac)
{
    ac->q_head = 0U;
    ac->q_tail = 0U;
    ac->q_count = 0U;
    ac->step_running = false;
}

static void stop_morse_state(ui_audiocues_t *ac)
{
    ac->morse_active = false;
    ac->morse_keyed = false;
    ac->morse_idx = 0U;
    ac->morse_elem = 0U;
    ac->morse_text[0] = '\0';
}

static void queue_push(ui_audiocues_t *ac, uint16_t freq_hz, uint16_t duration_ms)
{
    if (ac == NULL || duration_ms == 0U) {
        return;
    }
    if (ac->q_count >= UI_AUDIOCUES_QUEUE_LEN) {
        // Drop oldest step to keep audio feedback responsive on rapid input.
        ac->q_head = (uint8_t)((ac->q_head + 1U) % UI_AUDIOCUES_QUEUE_LEN);
        ac->q_count--;
    }
    ac->queue[ac->q_tail].freq_hz = freq_hz;
    ac->queue[ac->q_tail].duration_ms = duration_ms;
    ac->q_tail = (uint8_t)((ac->q_tail + 1U) % UI_AUDIOCUES_QUEUE_LEN);
    ac->q_count++;
}

static void queue_single(ui_audiocues_t *ac, uint16_t freq_hz, uint16_t duration_ms)
{
    stop_morse_state(ac);
    clear_queue(ac);
    queue_push(ac, freq_hz, duration_ms);
}

static void queue_pair(ui_audiocues_t *ac, uint16_t first_hz, uint16_t second_hz)
{
    stop_morse_state(ac);
    clear_queue(ac);
    queue_push(ac, first_hz, 35U);
    queue_push(ac, 0U, 12U);
    queue_push(ac, second_hz, 45U);
}

void ui_audiocues_init(ui_audiocues_t *ac, uint8_t mode)
{
    if (ac == NULL) {
        return;
    }
    memset(ac, 0, sizeof(*ac));
    ac->mode = (mode < UI_AUDIOCUES_MODE_COUNT) ? mode : UI_AUDIOCUES_OFF;
}

const char *ui_audiocues_mode_name(uint8_t mode)
{
    switch (mode) {
    case UI_AUDIOCUES_BEEP:  return "Cues";
    case UI_AUDIOCUES_MORSE: return "Cues+Morse";
    case UI_AUDIOCUES_OFF:
    default:                 return "Off";
    }
}

void ui_audiocues_stop_all(ui_audiocues_t *ac, ui_audiocues_tone_cb_t cb, void *ctx)
{
    if (ac == NULL) {
        return;
    }
    clear_queue(ac);
    stop_morse_state(ac);
    emit_tone(ac, false, 0U, cb, ctx);
}

void ui_audiocues_set_mode(ui_audiocues_t *ac, uint8_t new_mode,
                           ui_audiocues_tone_cb_t cb, void *ctx)
{
    if (ac == NULL) {
        return;
    }
    if (new_mode >= UI_AUDIOCUES_MODE_COUNT) {
        new_mode = UI_AUDIOCUES_OFF;
    }
    uint8_t prev = ac->mode;
    ac->mode = new_mode;

    if (new_mode == UI_AUDIOCUES_OFF) {
        if (prev == UI_AUDIOCUES_OFF) {
            ui_audiocues_stop_all(ac, cb, ctx);
        } else {
            // Emit one final low transition tick before silencing.
            emit_tone(ac, false, 0U, cb, ctx);
            queue_single(ac, 600U, 25U);
        }
        return;
    }
    emit_tone(ac, false, 0U, cb, ctx);
    queue_single(ac, (uint16_t)(600U + 600U * (uint16_t)new_mode), 25U);
}

void ui_audiocues_position(ui_audiocues_t *ac, uint8_t index, uint8_t count)
{
    if (ac == NULL || ac->mode == UI_AUDIOCUES_OFF) {
        return;
    }
    if (count == 0U) {
        count = 1U;
    }
    if (index >= count) {
        index = (uint8_t)(count - 1U);
    }
    uint16_t hz = (count > 1U)
                  ? (uint16_t)(600U + ((uint32_t)1200U * index) / (uint32_t)(count - 1U))
                  : 1200U;
    queue_single(ac, hz, 25U);
}

void ui_audiocues_value(ui_audiocues_t *ac, bool up)
{
    if (ac == NULL || ac->mode == UI_AUDIOCUES_OFF) {
        return;
    }
    queue_single(ac, up ? 1500U : 900U, 25U);
}

void ui_audiocues_open(ui_audiocues_t *ac)
{
    if (ac == NULL || ac->mode == UI_AUDIOCUES_OFF) {
        return;
    }
    queue_pair(ac, 800U, 1200U);
}

void ui_audiocues_back(ui_audiocues_t *ac)
{
    if (ac == NULL || ac->mode == UI_AUDIOCUES_OFF) {
        return;
    }
    queue_pair(ac, 1200U, 800U);
}

void ui_audiocues_on_off(ui_audiocues_t *ac, bool on)
{
    if (ac == NULL || ac->mode == UI_AUDIOCUES_OFF) {
        return;
    }
    if (on) {
        queue_pair(ac, 700U, 1800U);
    } else {
        queue_pair(ac, 1800U, 700U);
    }
}

void ui_audiocues_confirm(ui_audiocues_t *ac)
{
    if (ac == NULL || ac->mode == UI_AUDIOCUES_OFF) {
        return;
    }
    queue_single(ac, 1500U, 80U);
}

void ui_audiocues_error(ui_audiocues_t *ac)
{
    if (ac == NULL || ac->mode == UI_AUDIOCUES_OFF) {
        return;
    }
    queue_single(ac, 300U, 120U);
}

void ui_audiocues_digit(ui_audiocues_t *ac, uint8_t digit)
{
    if (ac == NULL || ac->mode == UI_AUDIOCUES_OFF || digit > 9U) {
        return;
    }
    if (ac->mode == UI_AUDIOCUES_MORSE) {
        char buf[2] = { (char)('0' + digit), '\0' };
        ui_audiocues_speak_morse(ac, buf);
    } else {
        queue_single(ac, (uint16_t)(600U + 140U * (uint16_t)digit), 25U);
    }
}

void ui_audiocues_backspace(ui_audiocues_t *ac)
{
    if (ac == NULL || ac->mode == UI_AUDIOCUES_OFF) {
        return;
    }
    queue_single(ac, 450U, 25U);
}

const char *ui_audiocues_morse_pattern(char c)
{
    static const char *const s_digits[10] = {
        "-----", ".----", "..---", "...--", "....-",
        ".....", "-....", "--...", "---..", "----.",
    };
    static const char *const s_letters[26] = {
        ".-",   "-...", "-.-.", "-..",  ".",    "..-.", "--.",  "....", "..",
        ".---", "-.-",  ".-..", "--",   "-.",   "---",  ".--.", "--.-", ".-.",
        "...",  "-",    "..-",  "...-", ".--",  "-..-", "-.--", "--..",
    };

    if (c >= '0' && c <= '9') {
        return s_digits[c - '0'];
    }
    if (c >= 'A' && c <= 'Z') {
        return s_letters[c - 'A'];
    }
    if (c >= 'a' && c <= 'z') {
        return s_letters[c - 'a'];
    }
    switch (c) {
    case '.': return ".-.-.-";
    case '-': return "-....-";
    case '/': return "-..-.";
    case '?': return "..--..";
    default:  return "";
    }
}

void ui_audiocues_speak_morse(ui_audiocues_t *ac, const char *text)
{
    if (ac == NULL || text == NULL || ac->mode != UI_AUDIOCUES_MORSE) {
        return;
    }
    clear_queue(ac);
    stop_morse_state(ac);
    size_t n = strlen(text);
    if (n == 0U) {
        return;
    }
    if (n >= UI_AUDIOCUES_MORSE_MAX) {
        n = UI_AUDIOCUES_MORSE_MAX - 1U;
    }
    memcpy(ac->morse_text, text, n);
    ac->morse_text[n] = '\0';
    ac->morse_idx = 0U;
    ac->morse_elem = 0U;
    ac->morse_active = true;
    ac->morse_keyed = false;
    ac->morse_next_ms = 0U; // Start immediately on next tick
}

void ui_audiocues_speak_freq_morse(ui_audiocues_t *ac, uint8_t band, uint32_t freq_khz)
{
    if (ac == NULL || ac->mode != UI_AUDIOCUES_MORSE) {
        return;
    }
    char buf[24];
    // FM-like bands (FM=0, OIRT=4, AIR=5) read out in MHz; AM bands in kHz.
    if (band == 0U || band == 4U || band == 5U) {
        uint32_t mhz = freq_khz / 1000U;
        uint32_t frac = (freq_khz % 1000U) / 10U;
        if ((frac % 10U) == 0U) {
            snprintf(buf, sizeof(buf), "%lu.%lu", (unsigned long)mhz, (unsigned long)(frac / 10U));
        } else {
            snprintf(buf, sizeof(buf), "%lu.%02lu", (unsigned long)mhz, (unsigned long)frac);
        }
    } else {
        snprintf(buf, sizeof(buf), "%lu", (unsigned long)freq_khz);
    }
    ui_audiocues_speak_morse(ac, buf);
}

void ui_audiocues_tick(ui_audiocues_t *ac, uint32_t now_ms,
                       ui_audiocues_tone_cb_t cb, void *ctx)
{
    if (ac == NULL) {
        return;
    }

    // 1. Short cue queue has priority over Morse playback.
    if (ac->step_running) {
        if (!time_reached_ms(now_ms, ac->step_end_ms)) {
            return;
        }
        ac->step_running = false;
        emit_tone(ac, false, 0U, cb, ctx);
    }

    if (ac->q_count > 0U) {
        ui_audiocues_step_t step = ac->queue[ac->q_head];
        ac->q_head = (uint8_t)((ac->q_head + 1U) % UI_AUDIOCUES_QUEUE_LEN);
        ac->q_count--;
        ac->step_running = true;
        ac->step_end_ms = now_ms + (uint32_t)step.duration_ms;
        if (step.freq_hz > 0U) {
            emit_tone(ac, true, step.freq_hz, cb, ctx);
        } else {
            emit_tone(ac, false, 0U, cb, ctx);
        }
        return;
    }

    // 2. Non-blocking Morse state machine.
    if (!ac->morse_active) {
        // Safety guarantee: never leave wavegen stuck on when idle.
        if (ac->tone_active) {
            emit_tone(ac, false, 0U, cb, ctx);
        }
        return;
    }

    if (ac->morse_next_ms != 0U && !time_reached_ms(now_ms, ac->morse_next_ms)) {
        return;
    }

    if (ac->morse_keyed) {
        // Element finished: emit inter-element 1-unit gap.
        emit_tone(ac, false, 0U, cb, ctx);
        ac->morse_keyed = false;
        ac->morse_elem++;
        ac->morse_next_ms = now_ms + UI_AUDIOCUES_MORSE_UNIT;
        return;
    }

    // Advance past finished characters / whitespace.
    for (;;) {
        char ch = ac->morse_text[ac->morse_idx];
        if (ch == '\0') {
            stop_morse_state(ac);
            emit_tone(ac, false, 0U, cb, ctx);
            return;
        }
        if (ch == ' ') {
            ac->morse_idx++;
            ac->morse_elem = 0U;
            ac->morse_next_ms = now_ms + 6U * UI_AUDIOCUES_MORSE_UNIT;
            return;
        }
        const char *pat = ui_audiocues_morse_pattern(ch);
        if (pat[0] == '\0') {
            // Skip unknown characters cleanly without stalling.
            ac->morse_idx++;
            ac->morse_elem = 0U;
            continue;
        }
        char sym = pat[ac->morse_elem];
        if (sym == '\0') {
            ac->morse_idx++;
            ac->morse_elem = 0U;
            if (ac->morse_text[ac->morse_idx] == '\0') {
                stop_morse_state(ac);
                emit_tone(ac, false, 0U, cb, ctx);
                return;
            }
            if (ac->morse_text[ac->morse_idx] == ' ') {
                ac->morse_idx++;
                ac->morse_next_ms = now_ms + 6U * UI_AUDIOCUES_MORSE_UNIT;
            } else {
                // 1 unit already passed after the final element -> add 2 more (= 3 total).
                ac->morse_next_ms = now_ms + 2U * UI_AUDIOCUES_MORSE_UNIT;
            }
            return;
        }
        uint32_t units = (sym == '-') ? 3U : 1U;
        ac->morse_keyed = true;
        ac->morse_next_ms = now_ms + units * UI_AUDIOCUES_MORSE_UNIT;
        emit_tone(ac, true, UI_AUDIOCUES_MORSE_HZ, cb, ctx);
        return;
    }
}

bool ui_audiocues_is_busy(const ui_audiocues_t *ac)
{
    if (ac == NULL) {
        return false;
    }
    return ac->step_running || ac->q_count > 0U || ac->morse_active || ac->tone_active;
}
