#include "cw_decoder.h"

#include <math.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#endif

#define CW_PI 3.14159265358979323846f

#define CW_MARKS 12
#define CW_LINE_MAX (CW_DECODER_LINE_MAX - 1)
#define PSK_SYMBOL_US 32000U
#define PSK_PARTS 16
#define RTTY_BIT_US_ARRAY_COUNT 3

#ifdef ESP_PLATFORM
static const char *TAG = "cw_decoder";
#endif

static const char s_morse[] =
    "**ETIANMSURWDKGOHVF*L*PJBXCYZQ**54*3***2**+****16=/*****7***8*90";

static const char s_baudot_letters[32] = {
    0, 'E', '\n', 'A', ' ', 'S', 'I', 'U',
    '\r', 'D', 'R', 'J', 'N', 'F', 'C', 'K',
    'T', 'Z', 'L', 'W', 'H', 'Y', 'P', 'Q',
    'O', 'B', 'G', 0, 'M', 'X', 'V', 0
};

static const char s_baudot_figures[32] = {
    0, '3', '\n', '-', ' ', '\'', '8', '7',
    '\r', 0, '4', 0, ',', '!', ':', '(',
    '5', '+', ')', '2', '#', '6', '0', '1',
    '9', '?', '&', 0, '.', '/', '=', 0
};

static const uint32_t s_rtty_bit_us[RTTY_BIT_US_ARRAY_COUNT] = {
    22000U, 20000U, 13333U
};

// ' ' to '~', with the leading 1.
static const uint16_t s_varicode[95] = {
    1, 511, 351, 501, 475, 725, 699, 383, 251, 247, 367, 479, 117, 53, 87,
    431, 183, 189, 237, 255, 375, 347, 363, 429, 427, 439, 245, 445, 493, 85,
    471, 687, 701, 125, 235, 173, 181, 119, 219, 253, 341, 127, 509, 381, 215,
    187, 221, 171, 213, 477, 175, 111, 109, 343, 437, 349, 373, 379, 685, 503,
    495, 507, 703, 365, 735, 11, 95, 47, 45, 3, 61, 91, 43, 13, 491, 191, 27,
    59, 15, 7, 63, 447, 21, 23, 5, 55, 123, 107, 223, 93, 469, 695, 443, 693,
    727
};

typedef struct {
    char chars[8];
    uint8_t char_count;
    char lines[2][CW_DECODER_LINE_MAX];
    uint8_t line_count;
} cw_decoder_events_t;

// ---- Locking / small helpers -----------------------------------------

static void cw_lock(cw_decoder_t *ctx)
{
#ifdef ESP_PLATFORM
    if (ctx->lock) {
        xSemaphoreTake((SemaphoreHandle_t)ctx->lock, portMAX_DELAY);
    }
#else
    (void)ctx;
#endif
}

static void cw_unlock(cw_decoder_t *ctx)
{
#ifdef ESP_PLATFORM
    if (ctx->lock) {
        xSemaphoreGive((SemaphoreHandle_t)ctx->lock);
    }
#else
    (void)ctx;
#endif
}

static int cw_clampi(int value, int low, int high)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static uint32_t cw_rtty_bit_us(const cw_decoder_config_t *cfg)
{
    uint8_t mode = cfg->rtty_mode;
    if (mode >= RTTY_BIT_US_ARRAY_COUNT) mode = 0;
    return s_rtty_bit_us[mode];
}

static float cw_rtty_shift_hz(const cw_decoder_config_t *cfg)
{
    // 45.45 Bd and 75 Bd use 170 Hz shift, 50 Bd weather uses 450 Hz.
    return cfg->rtty_mode == 1 ? 450.0f : 170.0f;
}

static float cw_snr_db(float peak, float noise)
{
    if (peak <= 0.0f) return 0.0f;
    float floor = noise > 1.0f ? noise : 1.0f;
    return 20.0f * log10f(peak / floor);
}

// Hz of a sample against the one before, from the turn of the phase.
static float cw_turn_hz(uint64_t t_us, int16_t i, int16_t q,
                        uint64_t before_t_us, int16_t before_i, int16_t before_q,
                        bool mirrored)
{
    float re = (float)i * (float)before_i + (float)q * (float)before_q;
    float im = (float)q * (float)before_i - (float)i * (float)before_q;
    if (t_us <= before_t_us) return 0.0f;
    float dt = (float)(t_us - before_t_us);
    float hz = atan2f(im, re) / (2.0f * CW_PI) * 1e6f / dt;
    return mirrored ? -hz : hz;
}

// The strength of noise varies a lot, about half its average, a tone with
// noise much less. The floor of the noise only goes up on such varying
// strength, else a signal that fell below the threshold once would become
// the floor and never be seen again.
static bool cw_noise_like(float read, float *mean, float *square)
{
    if (*mean <= 0.0f && *square <= 0.0f) {
        *mean = read;
        *square = read * read;
        return false;
    }
    *mean += (read - *mean) * 0.05f;
    *square += (read * read - *square) * 0.05f;
    float variance = *square - *mean * *mean;
    if (variance < 0.0f) variance = 0.0f;
    return *mean > 0.0f && sqrtf(variance) > *mean * 0.4f;
}

// ---- Text line ring ---------------------------------------------------

static void cw_text_ring_put(cw_decoder_t *ctx, char c)
{
    if (ctx->text_count == CW_DECODER_TEXT_RING_SIZE) {
        ctx->text_tail = (ctx->text_tail + 1U) % CW_DECODER_TEXT_RING_SIZE;
        ctx->text_count--;
    }
    ctx->text_ring[ctx->text_head] = c;
    ctx->text_head = (ctx->text_head + 1U) % CW_DECODER_TEXT_RING_SIZE;
    ctx->text_count++;
}

static void cw_flush_line_locked(cw_decoder_t *ctx, cw_decoder_events_t *events)
{
    if (ctx->line_len == 0) return;

    ctx->line_buf[ctx->line_len] = '\0';
    uint8_t slot = ctx->line_head;
    memcpy(ctx->line_history[slot], ctx->line_buf, CW_DECODER_LINE_MAX);
    ctx->line_head = (uint8_t)((ctx->line_head + 1U) % CW_DECODER_LINE_SLOTS);
    if (ctx->line_count < CW_DECODER_LINE_SLOTS) {
        ctx->line_count++;
    }
    if (events && events->line_count < 2U) {
        memcpy(events->lines[events->line_count], ctx->line_buf,
               CW_DECODER_LINE_MAX);
        events->line_count++;
    }
    cw_text_ring_put(ctx, '\n');
    ctx->lines_emitted++;
    memset(ctx->line_buf, 0, sizeof(ctx->line_buf));
    ctx->line_len = 0;
}

// Mirrors the upstream add(): collapsed spaces, bounded line width, scrolling
// line history instead of pixel-based wrapping.
static void cw_emit_char_locked(cw_decoder_t *ctx, char c,
                                cw_decoder_events_t *events)
{
    if (c == '\r' || c == '\0') return;
    if (c == '\n') {
        cw_flush_line_locked(ctx, events);
        return;
    }
    if (c == ' ' && (ctx->line_len == 0 || ctx->line_buf[ctx->line_len - 1] == ' ')) {
        return;
    }
    if (ctx->line_len >= CW_LINE_MAX) {
        cw_flush_line_locked(ctx, events);
    }

    ctx->line_buf[ctx->line_len++] = c;
    ctx->line_buf[ctx->line_len] = '\0';
    cw_text_ring_put(ctx, c);
    ctx->chars_decoded++;
    if (events && events->char_count < 8U) {
        events->chars[events->char_count++] = c;
    }
    if (ctx->line_len >= CW_LINE_MAX) {
        cw_flush_line_locked(ctx, events);
    }
}

// ---- CW ---------------------------------------------------------------

static void cw_cw_sample(cw_decoder_t *ctx, uint64_t t_us, int16_t i_val,
                         int16_t q_val, uint64_t before_t_us, int16_t before_i,
                         int16_t before_q, bool mirrored,
                         cw_decoder_events_t *events)
{
    cw_decoder_cw_state_t *cw = &ctx->cw;

    float read = sqrtf((float)i_val * (float)i_val + (float)q_val * (float)q_val);
    cw->level += (read - cw->level) * 0.35f;
    cw->peak = cw->level > cw->peak ? cw->level : cw->peak * 0.99925f;
    float threshold = cw->peak * 0.5f;
    float noise_gate = cw->noise * 5.0f + 100.0f;
    if (noise_gate > threshold) threshold = noise_gate;
    bool key = cw->level > (cw->down ? threshold * 0.7f : threshold);
    bool noise_varies = cw_noise_like(read, &cw->mean, &cw->square);
    if (!key && !cw->down) cw->noise += (cw->level - cw->noise) * 0.01f;
    // Strong noise at startup can briefly cross the initial threshold before
    // debounce accepts a false mark. While no mark is established, also let
    // a varying noise-like magnitude raise the floor so it cannot latch.
    if (noise_varies && !cw->down) {
        cw->noise += (cw->level - cw->noise) * 0.01f;
    }
    if (key && cw->down && t_us - before_t_us < 10000ULL) {
        float hz = cw_turn_hz(t_us, i_val, q_val, before_t_us, before_i,
                              before_q, mirrored);
        cw->offset_hz += (hz - cw->offset_hz) * 0.03f;
    }

    if (key == cw->down) {
        cw->edge_us = t_us;
    } else if (t_us - cw->edge_us >=
               (uint64_t)cw_clampi(cw->limit_ms / 8, 6, 20) * 1000ULL) {
        uint32_t length_ms = (uint32_t)((cw->edge_us - cw->changed_us) / 1000ULL);
        cw->down = key;
        cw->changed_us = cw->edge_us;
        if (!cw->down && length_ms <= 1500U) {
            cw->mark_at_us = t_us;
            if (cw->mark_count == CW_MARKS) {
                memmove(cw->marks, cw->marks + 1,
                        sizeof(cw->marks[0]) * --cw->mark_count);
            }
            cw->marks[cw->mark_count++] = (uint16_t)length_ms;
            uint16_t shortest = 65535;
            uint16_t longest = 0;
            for (uint8_t k = 0; k < cw->mark_count; k++) {
                if (cw->marks[k] < shortest) shortest = cw->marks[k];
            }
            for (uint8_t k = 0; k < cw->mark_count; k++) {
                if (cw->marks[k] <= shortest * 5U && cw->marks[k] > longest) {
                    longest = cw->marks[k];
                }
            }
            if (longest >= shortest * 2U) {
                cw->limit_ms = (uint16_t)cw_clampi((shortest + longest) / 2, 40, 500);
            }
            if (cw->code < 64U) {
                cw->code = (uint8_t)(cw->code * 2U + (length_ms > cw->limit_ms));
            }
            cw->pending = true;
            cw->spaced = false;
        }
    }

    if (!cw->down && !key) {
        uint32_t gap_ms = (uint32_t)((t_us - cw->changed_us) / 1000ULL);
        if (cw->pending && gap_ms > cw->limit_ms) {
            char c = cw->code < 64U ? s_morse[cw->code] : '*';
            if (c != '*') cw_emit_char_locked(ctx, c, events);
            cw->code = 1;
            cw->pending = false;
        }
        if (!cw->spaced && !cw->pending && gap_ms > (uint32_t)cw->limit_ms * 5U / 2U) {
            cw_emit_char_locked(ctx, ' ', events);
            cw->spaced = true;
        }
    }
}

// ---- RTTY -------------------------------------------------------------

static void cw_rtty_char(cw_decoder_t *ctx, uint8_t code, uint64_t now_us,
                         cw_decoder_events_t *events)
{
    cw_decoder_rtty_state_t *rtty = &ctx->rtty;
    if (code == 31U) {
        rtty->figures = false;
        return;
    }
    if (code == 27U) {
        rtty->figures = true;
        return;
    }
    char c = rtty->figures ? s_baudot_figures[code] : s_baudot_letters[code];
    if (code == 4U) rtty->figures = false;
    if (c == '\n' || c == '\r') c = ' ';
    if (c) cw_emit_char_locked(ctx, c, events);
    rtty->char_at_us = now_us;
}

static void cw_rtty_sample(cw_decoder_t *ctx, uint64_t t_us, int16_t i_val,
                           int16_t q_val, uint64_t before_t_us, int16_t before_i,
                           int16_t before_q, bool mirrored, bool reverse,
                           cw_decoder_events_t *events)
{
    cw_decoder_rtty_state_t *rtty = &ctx->rtty;
    const uint32_t bit_us = cw_rtty_bit_us(&ctx->config);

    float read = sqrtf((float)i_val * (float)i_val + (float)q_val * (float)q_val);
    rtty->level += (read - rtty->level) * 0.35f;
    rtty->peak = rtty->level > rtty->peak ? rtty->level : rtty->peak * 0.99925f;
    bool present = rtty->level > rtty->noise * 4.0f + 100.0f;
    bool varies = cw_noise_like(read, &rtty->mean, &rtty->square);
    // Track a varying noise-like floor even before `present` has settled;
    // otherwise strong noise at startup can latch present=true forever.
    if (rtty->level < rtty->noise || varies) {
        rtty->noise += (rtty->level - rtty->noise) * 0.01f;
    }
    if (t_us - before_t_us > 10000ULL) return;

    float hz = cw_turn_hz(t_us, i_val, q_val, before_t_us, before_i,
                          before_q, mirrored);
    rtty->hz += (hz - rtty->hz) * (ctx->config.rtty_mode == 2 ? 0.7f : 0.4f);
    bool high = rtty->hz > (rtty->mark_hz + rtty->space_hz) / 2.0f;
    bool mark = high != reverse;
    if (present) {
        if (high) {
            rtty->mark_hz += (rtty->hz - rtty->mark_hz) * 0.01f;
        } else {
            rtty->space_hz += (rtty->hz - rtty->space_hz) * 0.01f;
        }
    }

    if (!rtty->receiving) {
        if (present && rtty->mark && !mark) {
            rtty->receiving = true;
            rtty->start_us = t_us - (t_us - before_t_us) / 2ULL;
            rtty->bit = -1;
            rtty->sum = 0;
            rtty->code = 0;
        }
    } else {
        uint64_t centre = rtty->start_us +
            (uint64_t)((float)(rtty->bit + 1.5f) * (float)bit_us);
        int64_t rel = (int64_t)t_us - (int64_t)centre;
        int64_t quarter = (int64_t)(bit_us / 4U);
        if (rel >= -quarter && rel <= quarter) {
            rtty->sum += mark ? 1 : -1;
        } else if (rel > quarter) {
            bool value = rtty->sum > 0;
            if (rtty->bit == -1 && value) {
                rtty->receiving = false;
            } else if (rtty->bit >= 0 && rtty->bit < 5) {
                rtty->code |= (uint8_t)((value ? 1U : 0U) << (uint8_t)rtty->bit);
            } else if (rtty->bit == 5) {
                if (value) cw_rtty_char(ctx, rtty->code, t_us, events);
                rtty->receiving = false;
            }
            rtty->bit++;
            rtty->sum = 0;
        }
    }
    rtty->mark = mark;
}

// ---- PSK31 ------------------------------------------------------------

static void cw_psk_char(cw_decoder_t *ctx, uint16_t code, uint64_t now_us,
                        cw_decoder_events_t *events)
{
    cw_decoder_psk_state_t *psk = &ctx->psk;
    char c = 0;
    if (code == 0x1DU || code == 0x1FU) c = ' '; // LF and CR
    for (uint8_t idx = 0; idx < 95U && !c; idx++) {
        if (s_varicode[idx] == code) c = (char)(' ' + idx);
    }
    if (c && psk->quality > 0.5f) {
        cw_emit_char_locked(ctx, c, events);
    }
    psk->char_at_us = now_us;
}

static void cw_psk_symbol(cw_decoder_t *ctx, uint64_t now_us,
                          cw_decoder_events_t *events)
{
    cw_decoder_psk_state_t *psk = &ctx->psk;
    bool before = psk->last;
    psk->last = psk->zi != 0.0f || psk->zq != 0.0f;
    if (!before ||
        psk->window_at_us - psk->last_window_at_us >
            (uint64_t)(PSK_SYMBOL_US * 3U / 2U)) {
        return;
    }

    float turn = -2.0f * CW_PI * psk->hz *
        (float)(psk->window_at_us - psk->last_window_at_us) * 1e-6f;
    float re = psk->zi * psk->last_i + psk->zq * psk->last_q;
    float im = psk->zq * psk->last_i - psk->zi * psk->last_q;
    float dr = re * cosf(turn) - im * sinf(turn);
    float di = re * sinf(turn) + im * cosf(turn);
    bool bit = dr > 0.0f;
    float size = dr * dr + di * di;
    if (size > 0.0f) {
        psk->quality += ((dr * dr - di * di) / size - psk->quality) * 0.1f;
    }
    psk->bits = (uint16_t)((psk->bits << 1) | (bit ? 1U : 0U));
    if ((psk->bits & 3U) == 0U) {
        if (psk->bits >> 2) cw_psk_char(ctx, (uint16_t)(psk->bits >> 2), now_us,
                                        events);
        psk->bits = 0;
    } else if (psk->bits > 0x3FFFU) {
        psk->bits &= 1U;
    }
}

static void cw_psk_sample(cw_decoder_t *ctx, uint64_t t_us, int16_t i_val,
                          int16_t q_val, uint64_t before_t_us, int16_t before_i,
                          int16_t before_q, cw_decoder_events_t *events)
{
    cw_decoder_psk_state_t *psk = &ctx->psk;

    float read = sqrtf((float)i_val * (float)i_val + (float)q_val * (float)q_val);
    psk->level += (read - psk->level) * 0.35f;
    psk->peak = psk->level > psk->peak ? psk->level : psk->peak * 0.99925f;
    bool present = psk->level > psk->noise * 4.0f + 100.0f;
    bool varies = cw_noise_like(read, &psk->mean, &psk->square);
    if (psk->level < psk->noise || (!present && varies)) {
        psk->noise += (psk->level - psk->noise) * 0.01f;
    }
    uint64_t dt_us = t_us - before_t_us;
    if (dt_us > 0ULL && dt_us < 5000ULL) {
        float i2 = (float)i_val * (float)i_val - (float)q_val * (float)q_val;
        float q2 = 2.0f * (float)i_val * (float)q_val;
        float bi = (float)before_i * (float)before_i -
            (float)before_q * (float)before_q;
        float bq = 2.0f * (float)before_i * (float)before_q;
        float hz = atan2f(q2 * bi - i2 * bq, i2 * bi + q2 * bq) /
            (4.0f * CW_PI) * 1e6f / (float)dt_us;
        psk->hz += (hz - psk->hz) * 0.01f;
    }

    uint32_t in_symbol = (uint32_t)(t_us % (uint64_t)PSK_SYMBOL_US);
    uint8_t part = (uint8_t)(in_symbol * PSK_PARTS / PSK_SYMBOL_US);
    psk->parts[part] += (read - psk->parts[part]) * 0.05f;
    int32_t rel = ((int32_t)in_symbol -
        ((int32_t)psk->border * (int32_t)PSK_SYMBOL_US / PSK_PARTS +
         (int32_t)PSK_SYMBOL_US / PSK_PARTS / 2) +
        2 * (int32_t)PSK_SYMBOL_US) % (int32_t)PSK_SYMBOL_US;
    if (rel >= (int32_t)PSK_SYMBOL_US / 4 &&
        rel < (int32_t)PSK_SYMBOL_US * 3 / 4) {
        if (!psk->summing) {
            psk->summing = true;
            psk->window_at_us = t_us - (uint64_t)(rel - (int32_t)PSK_SYMBOL_US / 4);
            psk->zi = 0.0f;
            psk->zq = 0.0f;
        }
        float turn = -2.0f * CW_PI * psk->hz *
            (float)(t_us - psk->window_at_us) * 1e-6f;
        float c = cosf(turn);
        float sn = sinf(turn);
        psk->zi += (float)i_val * c - (float)q_val * sn;
        psk->zq += (float)i_val * sn + (float)q_val * c;
    } else if (psk->summing) {
        psk->summing = false;
        cw_psk_symbol(ctx, t_us, events);
        psk->last_i = psk->zi;
        psk->last_q = psk->zq;
        psk->last_window_at_us = psk->window_at_us;
        float sum = 0.0f;
        float low = psk->parts[0];
        uint8_t lowest = 0;
        for (uint8_t idx = 0; idx < PSK_PARTS; idx++) {
            sum += psk->parts[idx];
            if (psk->parts[idx] < low) {
                low = psk->parts[idx];
                lowest = idx;
            }
        }
        if (low < sum / (float)PSK_PARTS * 0.85f) {
            psk->border = lowest;
        }
    }
}

// ---- State / stats ----------------------------------------------------

static void cw_update_stats_locked(cw_decoder_t *ctx)
{
    cw_decoder_stats_t st;
    memset(&st, 0, sizeof(st));
    st.mode = ctx->config.mode;
    st.chars_decoded = ctx->chars_decoded;
    st.lines_emitted = ctx->lines_emitted;

    switch (ctx->config.mode) {
    case CW_DECODER_MODE_CW: {
        const cw_decoder_cw_state_t *cw = &ctx->cw;
        st.snr_db = cw_snr_db(cw->peak, cw->noise);
        if (cw->limit_ms > 0) {
            st.wpm = (2400.0f + (float)cw->limit_ms / 2.0f) / (float)cw->limit_ms;
        }
        st.offset_hz = roundf(cw->offset_hz / 5.0f) * 5.0f;
        break;
    }
    case CW_DECODER_MODE_RTTY: {
        const cw_decoder_rtty_state_t *rtty = &ctx->rtty;
        st.baud = ctx->config.rtty_mode == 0 ? 45.45f
            : ctx->config.rtty_mode == 1 ? 50.0f : 75.0f;
        st.shift_hz = roundf((rtty->mark_hz - rtty->space_hz) / 5.0f) * 5.0f;
        st.tone_hz = roundf((rtty->mark_hz + rtty->space_hz) / 2.0f / 5.0f) * 5.0f;
        st.offset_hz = st.tone_hz;
        st.snr_db = cw_snr_db(rtty->peak, rtty->noise);
        break;
    }
    case CW_DECODER_MODE_PSK31: {
        const cw_decoder_psk_state_t *psk = &ctx->psk;
        st.baud = 31.25f;
        st.offset_hz = ctx->config.mirrored ? -psk->hz : psk->hz;
        st.snr_db = cw_snr_db(psk->peak, psk->noise);
        break;
    }
    default:
        break;
    }
    ctx->stats = st;
}

static void cw_reset_state_locked(cw_decoder_t *ctx)
{
    memset(&ctx->cw, 0, sizeof(ctx->cw));
    memset(&ctx->rtty, 0, sizeof(ctx->rtty));
    memset(&ctx->psk, 0, sizeof(ctx->psk));

    ctx->cw.spaced = true;
    ctx->cw.code = 1;
    ctx->cw.limit_ms = 120;

    float shift = cw_rtty_shift_hz(&ctx->config);
    ctx->rtty.mark = true;
    ctx->rtty.mark_hz = shift / 2.0f;
    ctx->rtty.space_hz = -shift / 2.0f;

    ctx->has_prev = false;
    ctx->prev_t_us = 0;
    ctx->prev_i = 0;
    ctx->prev_q = 0;
    ctx->last_t_us = 0;

    memset(ctx->line_buf, 0, sizeof(ctx->line_buf));
    ctx->line_len = 0;
    memset(ctx->line_history, 0, sizeof(ctx->line_history));
    ctx->line_head = 0;
    ctx->line_count = 0;

    memset(ctx->text_ring, 0, sizeof(ctx->text_ring));
    ctx->text_head = 0;
    ctx->text_tail = 0;
    ctx->text_count = 0;

    ctx->chars_decoded = 0;
    ctx->lines_emitted = 0;

    memset(&ctx->stats, 0, sizeof(ctx->stats));
    ctx->stats.mode = ctx->config.mode;
}

static bool cw_config_valid(const cw_decoder_config_t *cfg)
{
    if (!cfg) return false;
    if (cfg->mode != CW_DECODER_MODE_OFF &&
        cfg->mode != CW_DECODER_MODE_CW &&
        cfg->mode != CW_DECODER_MODE_RTTY &&
        cfg->mode != CW_DECODER_MODE_PSK31) {
        return false;
    }
    if (cfg->rtty_mode >= RTTY_BIT_US_ARRAY_COUNT) return false;
    return true;
}

// ---- Public API -------------------------------------------------------

int cw_decoder_init(cw_decoder_t *ctx, const cw_decoder_config_t *cfg)
{
    if (!ctx) return CW_DECODER_ERR_INVALID_ARG;

    cw_decoder_config_t initial;
    memset(&initial, 0, sizeof(initial));
    initial.mode = CW_DECODER_MODE_OFF;
    initial.rtty_mode = 0;
    if (cfg) {
        if (!cw_config_valid(cfg)) return CW_DECODER_ERR_INVALID_ARG;
        initial = *cfg;
    }

    memset(ctx, 0, sizeof(*ctx));
#ifdef ESP_PLATFORM
    ctx->lock = (void *)xSemaphoreCreateMutex();
    if (!ctx->lock) return CW_DECODER_ERR_NO_MEM;
    ctx->task_done = (void *)xSemaphoreCreateBinary();
    if (!ctx->task_done) {
        vSemaphoreDelete((SemaphoreHandle_t)ctx->lock);
        ctx->lock = NULL;
        return CW_DECODER_ERR_NO_MEM;
    }
#endif
    ctx->config = initial;
    cw_reset_state_locked(ctx);
    return CW_DECODER_OK;
}

void cw_decoder_reset(cw_decoder_t *ctx)
{
    if (!ctx) return;
    cw_lock(ctx);
    cw_reset_state_locked(ctx);
    cw_unlock(ctx);
}

int cw_decoder_set_config(cw_decoder_t *ctx, const cw_decoder_config_t *cfg)
{
    if (!ctx || !cw_config_valid(cfg)) return CW_DECODER_ERR_INVALID_ARG;
    cw_lock(ctx);
    ctx->config = *cfg;
    cw_reset_state_locked(ctx);
    cw_unlock(ctx);
    return CW_DECODER_OK;
}

int cw_decoder_feed_sample(cw_decoder_t *ctx, uint64_t t_us, int16_t i_val,
                           int16_t q_val)
{
    if (!ctx) return CW_DECODER_ERR_INVALID_ARG;

    cw_decoder_events_t events;
    memset(&events, 0, sizeof(events));
    cw_decoder_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));

    cw_lock(ctx);
    if (ctx->config.mode != CW_DECODER_MODE_OFF) {
        if (!ctx->has_prev) {
            ctx->has_prev = true;
            ctx->prev_t_us = t_us;
            ctx->prev_i = i_val;
            ctx->prev_q = q_val;
            ctx->last_t_us = t_us;
            cw_update_stats_locked(ctx);
        } else if (t_us > ctx->prev_t_us) {
            uint64_t before_t_us = ctx->prev_t_us;
            int16_t before_i = ctx->prev_i;
            int16_t before_q = ctx->prev_q;
            switch (ctx->config.mode) {
            case CW_DECODER_MODE_CW:
                cw_cw_sample(ctx, t_us, i_val, q_val, before_t_us, before_i,
                             before_q, ctx->config.mirrored, &events);
                break;
            case CW_DECODER_MODE_RTTY:
                cw_rtty_sample(ctx, t_us, i_val, q_val, before_t_us, before_i,
                               before_q, ctx->config.mirrored,
                               ctx->config.rtty_reverse, &events);
                break;
            case CW_DECODER_MODE_PSK31:
                cw_psk_sample(ctx, t_us, i_val, q_val, before_t_us, before_i,
                              before_q, &events);
                break;
            default:
                break;
            }
            ctx->prev_t_us = t_us;
            ctx->prev_i = i_val;
            ctx->prev_q = q_val;
            ctx->last_t_us = t_us;
            cw_update_stats_locked(ctx);
        } else {
            // Non-monotonic timestamp: re-anchor without feeding a bogus dt.
            ctx->prev_t_us = t_us;
            ctx->prev_i = i_val;
            ctx->prev_q = q_val;
            ctx->last_t_us = t_us;
        }
        cfg = ctx->config;
    }
    cw_unlock(ctx);

    if (cfg.mode != CW_DECODER_MODE_OFF) {
        for (uint8_t idx = 0; idx < events.char_count; idx++) {
            if (cfg.on_char) cfg.on_char(cfg.user_ctx, events.chars[idx]);
        }
        for (uint8_t idx = 0; idx < events.line_count; idx++) {
            if (cfg.on_line) cfg.on_line(cfg.user_ctx, events.lines[idx]);
        }
    }
    return CW_DECODER_OK;
}

int cw_decoder_get_lines(cw_decoder_t *ctx,
                         char lines[][CW_DECODER_LINE_MAX],
                         int max_lines)
{
    if (!ctx || !lines || max_lines <= 0) return 0;

    cw_lock(ctx);
    int total = (int)ctx->line_count + (ctx->line_len > 0 ? 1 : 0);
    int copy = total < max_lines ? total : max_lines;
    int first = total - copy;
    for (int out_idx = 0; out_idx < copy; out_idx++) {
        int logical = first + out_idx;
        if (logical < (int)ctx->line_count) {
            uint8_t oldest = (uint8_t)((ctx->line_head + CW_DECODER_LINE_SLOTS -
                                        ctx->line_count) % CW_DECODER_LINE_SLOTS);
            uint8_t slot = (uint8_t)((oldest + logical) % CW_DECODER_LINE_SLOTS);
            memcpy(lines[out_idx], ctx->line_history[slot],
                   CW_DECODER_LINE_MAX);
            lines[out_idx][CW_DECODER_LINE_MAX - 1] = '\0';
        } else {
            memcpy(lines[out_idx], ctx->line_buf, CW_DECODER_LINE_MAX);
            lines[out_idx][CW_DECODER_LINE_MAX - 1] = '\0';
        }
    }
    cw_unlock(ctx);
    return copy;
}

size_t cw_decoder_poll_text(cw_decoder_t *ctx, char *out, size_t out_size)
{
    if (!ctx || !out || out_size == 0) return 0;

    cw_lock(ctx);
    size_t written = 0;
    while (written + 1U < out_size && ctx->text_count > 0) {
        out[written++] = ctx->text_ring[ctx->text_tail];
        ctx->text_tail = (ctx->text_tail + 1U) % CW_DECODER_TEXT_RING_SIZE;
        ctx->text_count--;
    }
    out[written] = '\0';
    cw_unlock(ctx);
    return written;
}

void cw_decoder_get_stats(cw_decoder_t *ctx, cw_decoder_stats_t *out)
{
    if (!ctx || !out) return;
    cw_lock(ctx);
    *out = ctx->stats;
    cw_unlock(ctx);
}

#ifdef ESP_PLATFORM
static void cw_decoder_task_main(void *arg)
{
    cw_decoder_t *ctx = (cw_decoder_t *)arg;
    while (ctx->task_running) {
        uint64_t t_us = 0;
        int16_t i_val = 0;
        int16_t q_val = 0;
        if (ctx->sample_reader &&
            ctx->sample_reader(ctx->reader_ctx, &t_us, &i_val, &q_val)) {
            (void)cw_decoder_feed_sample(ctx, t_us, i_val, q_val);
        }
        uint32_t delay_ms = 2;
        if (ctx->config.mode == CW_DECODER_MODE_RTTY &&
            ctx->config.rtty_mode != 0) {
            delay_ms = 1;
        }
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
    }
    cw_lock(ctx);
    ctx->task_handle = NULL;
    cw_unlock(ctx);
    if (ctx->task_done) {
        xSemaphoreGive((SemaphoreHandle_t)ctx->task_done);
    }
    vTaskDelete(NULL);
}

int cw_decoder_start_task(cw_decoder_t *ctx, cw_decoder_sample_reader_t reader,
                          void *reader_ctx)
{
    if (!ctx || !reader) return CW_DECODER_ERR_INVALID_ARG;
    if (ctx->config.mode == CW_DECODER_MODE_OFF) return CW_DECODER_ERR_STATE;

    cw_lock(ctx);
    if (ctx->task_running || ctx->task_handle) {
        cw_unlock(ctx);
        return CW_DECODER_ERR_STATE;
    }
    if (ctx->task_done) {
        (void)xSemaphoreTake((SemaphoreHandle_t)ctx->task_done, 0);
    }
    ctx->sample_reader = reader;
    ctx->reader_ctx = reader_ctx;
    ctx->task_running = true;

    // Keep creation and handle publication under the lock so a concurrent
    // stop_task cannot observe task_running=true with task_handle==NULL and
    // skip waiting for the freshly created task.
    TaskHandle_t handle = NULL;
    if (xTaskCreatePinnedToCore(cw_decoder_task_main, "cw_decoder", 3584, ctx, 2,
                                &handle, 0) != pdPASS) {
        ctx->task_running = false;
        ctx->sample_reader = NULL;
        ctx->reader_ctx = NULL;
        cw_unlock(ctx);
        ESP_LOGE(TAG, "failed to spawn decoder task");
        return CW_DECODER_ERR_NO_MEM;
    }
    ctx->task_handle = (void *)handle;
    cw_unlock(ctx);
    ESP_LOGI(TAG, "decoder task started (mode=%d)", (int)ctx->config.mode);
    return CW_DECODER_OK;
}

void cw_decoder_stop_task(cw_decoder_t *ctx)
{
    if (!ctx) return;
    cw_lock(ctx);
    if (!ctx->task_running && !ctx->task_handle) {
        cw_unlock(ctx);
        return;
    }
    ctx->task_running = false;
    bool was_running = ctx->task_handle != NULL;
    cw_unlock(ctx);
    if (!was_running) return;
    if (!ctx->task_done) return;
    if (xSemaphoreTake((SemaphoreHandle_t)ctx->task_done,
                       pdMS_TO_TICKS(2000)) != pdTRUE) {
        ESP_LOGW(TAG, "decoder task stop timed out");
    }
}
#endif
