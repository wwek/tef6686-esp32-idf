// Host-side regression tests for the headless CW / RTTY / PSK31 decoder.
// Build: cc -std=c99 -Wall -Wextra -Werror -Icomponents/tuner_frontend \
//        scripts/test_cw_decoder.c components/tuner_frontend/cw_decoder.c -lm

#include "cw_decoder.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_PI 3.14159265358979323846
#define MAX_SEGMENTS 4096

static int g_failures = 0;

#define CHECK(cond, ...)                                                     \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);             \
            fprintf(stderr, __VA_ARGS__);                                    \
            fprintf(stderr, "\n");                                           \
            g_failures++;                                                    \
        }                                                                    \
    } while (0)

typedef struct {
    char text[4096];
    size_t len;
} capture_t;

typedef struct {
    char chars[1024];
    int char_count;
    char lines[16][CW_DECODER_LINE_MAX];
    int line_count;
} callback_capture_t;

static void capture_clear(capture_t *cap)
{
    memset(cap, 0, sizeof(*cap));
}

static void capture_drain(cw_decoder_t *dec, capture_t *cap)
{
    char tmp[128];
    size_t n;
    while ((n = cw_decoder_poll_text(dec, tmp, sizeof(tmp))) > 0) {
        if (cap->len + n < sizeof(cap->text) - 1) {
            memcpy(cap->text + cap->len, tmp, n);
            cap->len += n;
            cap->text[cap->len] = '\0';
        }
    }
}

static void cb_on_char(void *user_ctx, char c)
{
    callback_capture_t *cb = (callback_capture_t *)user_ctx;
    if (cb->char_count < (int)sizeof(cb->chars) - 1) {
        cb->chars[cb->char_count++] = c;
        cb->chars[cb->char_count] = '\0';
    }
}

static void cb_on_line(void *user_ctx, const char *line)
{
    callback_capture_t *cb = (callback_capture_t *)user_ctx;
    if (cb->line_count < 16) {
        snprintf(cb->lines[cb->line_count], CW_DECODER_LINE_MAX, "%s", line);
        cb->line_count++;
    }
}

// Deterministic xorshift PRNG + Box-Muller Gaussian noise for reproducible
// tests. Real receiver noise has a Rayleigh envelope (CV > 0.4), which the
// upstream noise-floor tracker relies on.
static uint32_t g_rng = 0x12345678U;
static bool g_has_spare = false;
static double g_spare = 0.0;

static void rng_seed(uint32_t seed)
{
    g_rng = seed ? seed : 0x12345678U;
    g_has_spare = false;
    g_spare = 0.0;
}

static uint32_t rng_next(void)
{
    uint32_t x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = x;
    return x;
}

static double rng_standard_normal(void)
{
    if (g_has_spare) {
        g_has_spare = false;
        return g_spare;
    }
    double u1 = (double)(rng_next() & 0xFFFFFFU) / 16777216.0;
    double u2 = (double)(rng_next() & 0xFFFFFFU) / 16777216.0;
    if (u1 < 1e-12) u1 = 1e-12;
    double radius = sqrt(-2.0 * log(u1));
    double angle = 2.0 * TEST_PI * u2;
    g_spare = radius * sin(angle);
    g_has_spare = true;
    return radius * cos(angle);
}

static double rng_noise(double sigma)
{
    return rng_standard_normal() * sigma;
}

typedef struct {
    uint64_t start_us;
    uint64_t end_us;
    double phase0;
    double freq_hz;
    double amp;
} tone_seg_t;

typedef struct {
    tone_seg_t segs[MAX_SEGMENTS];
    int count;
    uint64_t cursor_us;
    double phase;
} tone_schedule_t;

static void schedule_init(tone_schedule_t *sched)
{
    memset(sched, 0, sizeof(*sched));
}

static void schedule_add(tone_schedule_t *sched, double dur_us, double freq_hz,
                         double amp)
{
    if (sched->count >= MAX_SEGMENTS || dur_us <= 0.0) return;
    uint64_t dur = (uint64_t)llround(dur_us);
    tone_seg_t *seg = &sched->segs[sched->count++];
    seg->start_us = sched->cursor_us;
    seg->end_us = sched->cursor_us + dur;
    seg->phase0 = sched->phase;
    seg->freq_hz = freq_hz;
    seg->amp = amp;
    sched->phase += 2.0 * TEST_PI * freq_hz * (double)dur * 1e-6;
    sched->cursor_us += dur;
}

static int g_feed_counter = 0;

static void feed_clamped(cw_decoder_t *dec, capture_t *cap, uint64_t t_us,
                         double i_val, double q_val)
{
    if (i_val > 32767.0) i_val = 32767.0;
    if (i_val < -32768.0) i_val = -32768.0;
    if (q_val > 32767.0) q_val = 32767.0;
    if (q_val < -32768.0) q_val = -32768.0;
    (void)cw_decoder_feed_sample(dec, t_us, (int16_t)llround(i_val),
                                 (int16_t)llround(q_val));
    if (++g_feed_counter >= 16) {
        g_feed_counter = 0;
        capture_drain(dec, cap);
    }
}

static void run_schedule(cw_decoder_t *dec, capture_t *cap,
                         const tone_schedule_t *sched, uint64_t dt_us,
                         double noise_amp)
{
    int seg_idx = 0;
    for (uint64_t t = 0; t < sched->cursor_us; t += dt_us) {
        while (seg_idx < sched->count - 1 &&
               t >= sched->segs[seg_idx].end_us) {
            seg_idx++;
        }
        const tone_seg_t *seg = &sched->segs[seg_idx];
        double phase = seg->phase0 + 2.0 * TEST_PI * seg->freq_hz *
            (double)(t - seg->start_us) * 1e-6;
        double i_val = seg->amp * cos(phase) + rng_noise(noise_amp);
        double q_val = seg->amp * sin(phase) + rng_noise(noise_amp);
        feed_clamped(dec, cap, t, i_val, q_val);
    }
    capture_drain(dec, cap);
}

// ---- CW synthesis -----------------------------------------------------

static const char s_test_morse[] =
    "**ETIANMSURWDKGOHVF*L*PJBXCYZQ**54*3***2**+****16=/*****7***8*90";

static int morse_index(char c)
{
    for (int i = 1; s_test_morse[i]; i++) {
        if (s_test_morse[i] == c) return i;
    }
    return -1;
}

static void schedule_cw_text(tone_schedule_t *sched, const char *text,
                             double wpm, double tone_hz, double amp)
{
    double dot_ms = 1200.0 / wpm;
    double dot_us = dot_ms * 1000.0;
    // Leading silence so the adaptive edge detector has a stable baseline.
    schedule_add(sched, 150000.0, tone_hz, 0.0);

    for (const char *p = text; *p; p++) {
        if (*p == ' ') {
            // Seven dot gap total; previous character already added three.
            schedule_add(sched, 4.0 * dot_us, tone_hz, 0.0);
            continue;
        }
        int idx = morse_index(*p);
        if (idx < 0) continue;
        int msb = 0;
        for (int b = 0; b < 16; b++) {
            if ((idx >> b) & 1) msb = b;
        }
        int bits = msb; // bits below the leading 1, sent MSB first
        for (int b = bits - 1; b >= 0; b--) {
            int dash = (idx >> b) & 1;
            schedule_add(sched, dash ? 3.0 * dot_us : dot_us, tone_hz, amp);
            int remaining = b;
            if (remaining > 0) {
                schedule_add(sched, dot_us, tone_hz, 0.0);
            } else {
                schedule_add(sched, 3.0 * dot_us, tone_hz, 0.0);
            }
        }
    }
    schedule_add(sched, 9.0 * dot_us, tone_hz, 0.0);
}

// ---- RTTY synthesis ---------------------------------------------------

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

static int baudot_find(const char *table, char c)
{
    for (int i = 0; i < 32; i++) {
        if (table[i] == c) return i;
    }
    return -1;
}

typedef struct {
    uint8_t value;
    int units; // 1 = one bit time; start/stop durations
} rtty_symbol_t;

static void rtty_append_code(rtty_symbol_t *out, int *n, int max_out,
                             uint8_t code)
{
    if (*n + 8 > max_out) return;
    out[(*n)++] = (rtty_symbol_t){0, 1}; // start bit (space)
    for (int b = 0; b < 5; b++) {
        out[(*n)++] = (rtty_symbol_t){(uint8_t)((code >> b) & 1U), 1};
    }
    out[(*n)++] = (rtty_symbol_t){1, 2}; // stop bit (1.5-2 bit times)
}

static int build_rtty_stream(const char *text, rtty_symbol_t *out, int max_out,
                             bool with_switches, bool force_figures_toggle)
{
    int n = 0;
    bool figures = false;
    // Idle mark preamble.
    for (int i = 0; i < 10 && n < max_out; i++) {
        out[n++] = (rtty_symbol_t){1, 1};
    }
    if (with_switches) {
        rtty_append_code(out, &n, max_out, 31); // LTRS
    }
    if (force_figures_toggle) {
        rtty_append_code(out, &n, max_out, 27); // FIGS
        rtty_append_code(out, &n, max_out, 31); // LTRS
    }

    for (const char *p = text; *p; p++) {
        char c = *p;
        uint8_t code;
        if (c == ' ') {
            code = 4;
            figures = false;
        } else {
            int l = baudot_find(s_baudot_letters, c);
            int f = baudot_find(s_baudot_figures, c);
            if (l > 0) {
                if (figures) {
                    rtty_append_code(out, &n, max_out, 31); // LTRS
                    figures = false;
                }
                code = (uint8_t)l;
            } else if (f > 0) {
                if (!figures) {
                    rtty_append_code(out, &n, max_out, 27); // FIGS
                    figures = true;
                }
                code = (uint8_t)f;
            } else {
                continue;
            }
        }
        if (n + 8 > max_out) break;
        rtty_append_code(out, &n, max_out, code);
    }
    for (int i = 0; i < 10 && n < max_out; i++) {
        out[n++] = (rtty_symbol_t){1, 1};
    }
    return n;
}

static void schedule_rtty_text(tone_schedule_t *sched, const char *text,
                               uint8_t rtty_mode, bool reverse,
                               double amp, bool with_switches,
                               bool force_figures_toggle)
{
    static const uint32_t bit_us[3] = {22000U, 20000U, 13333U};
    static const double shift_hz[3] = {170.0, 450.0, 170.0};
    uint32_t bit = bit_us[rtty_mode < 3 ? rtty_mode : 0];
    double half_shift = shift_hz[rtty_mode < 3 ? rtty_mode : 0] / 2.0;
    double mark_hz = reverse ? -half_shift : half_shift;
    double space_hz = -mark_hz;

    rtty_symbol_t symbols[512];
    int n = build_rtty_stream(text, symbols, 512, with_switches,
                              force_figures_toggle);
    for (int i = 0; i < n; i++) {
        double dur = (double)bit * (double)symbols[i].units;
        schedule_add(sched, dur, symbols[i].value ? mark_hz : space_hz, amp);
    }
}

// ---- PSK31 synthesis --------------------------------------------------

static const uint16_t s_varicode[95] = {
    1, 511, 351, 501, 475, 725, 699, 383, 251, 247, 367, 479, 117, 53, 87,
    431, 183, 189, 237, 255, 375, 347, 363, 429, 427, 439, 245, 445, 493, 85,
    471, 687, 701, 125, 235, 173, 181, 119, 219, 253, 341, 127, 509, 381, 215,
    187, 221, 171, 213, 477, 175, 111, 109, 343, 437, 349, 373, 379, 685, 503,
    495, 507, 703, 365, 735, 11, 95, 47, 45, 3, 61, 91, 43, 13, 491, 191, 27,
    59, 15, 7, 63, 447, 21, 23, 5, 55, 123, 107, 223, 93, 469, 695, 443, 693,
    727
};

static void psk31_decode_text(cw_decoder_t *dec, capture_t *cap,
                              const char *text, double carrier_hz, double amp,
                              double noise_amp)
{
    uint8_t bits[1024];
    int nbits = 0;
    // Leading idle: zero bits flip the phase every symbol and let the carrier
    // offset tracker and quality estimate settle.
    for (int i = 0; i < 32 && nbits < (int)sizeof(bits); i++) bits[nbits++] = 0;
    for (const char *p = text; *p && nbits + 24 < (int)sizeof(bits); p++) {
        unsigned char c = (unsigned char)*p;
        if (c < 32 || c > 126) continue;
        uint16_t code = s_varicode[c - 32];
        int msb = 0;
        for (int b = 0; b < 16; b++) {
            if ((code >> b) & 1U) msb = b;
        }
        for (int b = msb; b >= 0; b--) bits[nbits++] = (uint8_t)((code >> b) & 1U);
        bits[nbits++] = 0;
        bits[nbits++] = 0;
    }

    double symbol_us = 32000.0;
    int total_symbols = nbits + 1;
    double total_us = (double)total_symbols * symbol_us;
    double *sym_phase = (double *)calloc((size_t)total_symbols, sizeof(double));
    if (!sym_phase) {
        CHECK(0, "calloc failed");
        return;
    }
    sym_phase[0] = 0.0;
    double phase = 0.0;
    for (int i = 0; i < nbits; i++) {
        if (bits[i] == 0) phase += TEST_PI;
        sym_phase[i + 1] = phase;
    }

    uint64_t dt_us = 2000;
    for (uint64_t t = 0; (double)t < total_us; t += dt_us) {
        int sym = (int)((double)t / symbol_us);
        if (sym >= total_symbols) sym = total_symbols - 1;
        double carrier = 2.0 * TEST_PI * carrier_hz * (double)t * 1e-6;
        double total_phase = carrier + sym_phase[sym];
        double i_val = amp * cos(total_phase) + rng_noise(noise_amp);
        double q_val = amp * sin(total_phase) + rng_noise(noise_amp);
        feed_clamped(dec, cap, t, i_val, q_val);
    }
    free(sym_phase);
    capture_drain(dec, cap);
}

// ---- Tests ------------------------------------------------------------

static void test_cw_basic(void)
{
    rng_seed(0xC0FFEEU);
    cw_decoder_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.mode = CW_DECODER_MODE_CW;

    cw_decoder_t dec;
    CHECK(cw_decoder_init(&dec, &cfg) == CW_DECODER_OK, "cw init");

    tone_schedule_t sched;
    schedule_init(&sched);
    schedule_cw_text(&sched, "CQ DE TEF", 20.0, 55.0, 8000.0);

    capture_t cap;
    capture_clear(&cap);
    g_feed_counter = 0;
    run_schedule(&dec, &cap, &sched, 2000, 150.0);

    CHECK(strstr(cap.text, "CQ DE TEF") != NULL,
          "CW decoded text mismatch: '%s'", cap.text);

    cw_decoder_stats_t st;
    cw_decoder_get_stats(&dec, &st);
    CHECK(st.mode == CW_DECODER_MODE_CW, "CW stats mode");
    CHECK(st.wpm > 17.0f && st.wpm < 23.0f, "CW wpm %.1f", (double)st.wpm);
    CHECK(fabsf(st.offset_hz - 55.0f) < 20.0f, "CW offset %.1f",
          (double)st.offset_hz);
    CHECK(st.snr_db > 5.0f, "CW snr %.1f", (double)st.snr_db);
    CHECK(st.chars_decoded >= 9, "CW chars %u",
          (unsigned)st.chars_decoded);

    char lines[CW_DECODER_LINE_SLOTS][CW_DECODER_LINE_MAX];
    int nlines = cw_decoder_get_lines(&dec, lines, CW_DECODER_LINE_SLOTS);
    CHECK(nlines >= 1, "CW lines %d", nlines);
    if (nlines > 0) {
        CHECK(strstr(lines[nlines - 1], "CQ DE TEF") != NULL,
              "CW line mismatch: '%s'", lines[nlines - 1]);
    }
    printf("  CW basic: '%s' (wpm=%.1f offset=%.0fHz snr=%.1fdB)\n",
           cap.text, (double)st.wpm, (double)st.offset_hz, (double)st.snr_db);
}

static void test_cw_mirrored(void)
{
    rng_seed(0x5151U);
    cw_decoder_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.mode = CW_DECODER_MODE_CW;
    cfg.mirrored = true;

    cw_decoder_t dec;
    CHECK(cw_decoder_init(&dec, &cfg) == CW_DECODER_OK, "cw mirrored init");

    tone_schedule_t sched;
    schedule_init(&sched);
    schedule_cw_text(&sched, "TEST", 20.0, 65.0, 8000.0);
    capture_t cap;
    capture_clear(&cap);
    g_feed_counter = 0;
    run_schedule(&dec, &cap, &sched, 2000, 120.0);

    CHECK(strstr(cap.text, "TEST") != NULL, "CW mirrored text '%s'", cap.text);
    cw_decoder_stats_t st;
    cw_decoder_get_stats(&dec, &st);
    CHECK(st.offset_hz < 0.0f && st.offset_hz > -110.0f,
          "CW mirrored offset %.1f", (double)st.offset_hz);
    printf("  CW mirrored: '%s' (offset=%.0fHz)\n", cap.text,
           (double)st.offset_hz);
}

static void run_rtty_case(const char *label, const char *expected,
                          const char *text, uint8_t rtty_mode, bool reverse,
                          bool force_toggle, double expected_shift,
                          uint64_t dt_us, double noise_amp)
{
    rng_seed(0x2200U + rtty_mode + (reverse ? 10U : 0U));
    cw_decoder_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.mode = CW_DECODER_MODE_RTTY;
    cfg.rtty_mode = rtty_mode;
    cfg.rtty_reverse = reverse;

    cw_decoder_t dec;
    CHECK(cw_decoder_init(&dec, &cfg) == CW_DECODER_OK, "%s init", label);

    tone_schedule_t sched;
    schedule_init(&sched);
    schedule_rtty_text(&sched, text, rtty_mode, reverse, 8000.0, true,
                       force_toggle);

    capture_t cap;
    capture_clear(&cap);
    g_feed_counter = 0;
    run_schedule(&dec, &cap, &sched, dt_us, noise_amp);

    CHECK(strstr(cap.text, expected) != NULL,
          "%s decoded text mismatch: '%s' (expected '%s')", label, cap.text,
          expected);
    cw_decoder_stats_t st;
    cw_decoder_get_stats(&dec, &st);
    CHECK(st.mode == CW_DECODER_MODE_RTTY, "%s stats mode", label);
    CHECK(fabsf(st.shift_hz - (float)expected_shift) <=
              (float)expected_shift * 0.12f + 5.0f,
          "%s shift %.1f", label, (double)st.shift_hz);
    CHECK(fabsf(st.snr_db) < 200.0f, "%s snr finite", label);
    printf("  %s: '%s' (baud=%.1f shift=%.0fHz snr=%.1fdB)\n", label,
           cap.text, (double)st.baud, (double)st.shift_hz, (double)st.snr_db);
}

static void test_rtty(void)
{
    // 45.45 Bd / 170 Hz, reversed mark/space, LTRS + FIGS/LTRS switch pair.
    run_rtty_case("RTTY 45.45Bd/170Hz reverse", "HELLO WORLD", "HELLO WORLD",
                  0, true, true, 170.0, 2000, 140.0);
    // Figures switching with digits and space reset.
    run_rtty_case("RTTY figures", "HELLO 73", "HELLO 73", 0, false, false,
                  170.0, 2000, 140.0);
    // 50 Bd / 450 Hz weather service profile sampled every 1 ms.
    run_rtty_case("RTTY 50Bd/450Hz", "RYRY", "RYRY", 1, false, false, 450.0,
                  1000, 140.0);
    // 75 Bd / 170 Hz sampled every 1 ms.
    run_rtty_case("RTTY 75Bd/170Hz", "TEST", "TEST", 2, true, false, 170.0,
                  1000, 140.0);
}

static void test_psk31(void)
{
    rng_seed(0x3131U);
    cw_decoder_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.mode = CW_DECODER_MODE_PSK31;

    cw_decoder_t dec;
    CHECK(cw_decoder_init(&dec, &cfg) == CW_DECODER_OK, "psk init");

    capture_t cap;
    capture_clear(&cap);
    g_feed_counter = 0;
    psk31_decode_text(&dec, &cap, "CQ 73", 40.0, 8000.0, 120.0);

    CHECK(strstr(cap.text, "CQ 73") != NULL, "PSK31 text mismatch: '%s'",
          cap.text);
    cw_decoder_stats_t st;
    cw_decoder_get_stats(&dec, &st);
    CHECK(fabsf(st.baud - 31.25f) < 0.01f, "PSK baud %.2f", (double)st.baud);
    CHECK(fabsf(st.offset_hz - 40.0f) < 10.0f, "PSK offset %.1f",
          (double)st.offset_hz);
    CHECK(st.snr_db > 5.0f, "PSK snr %.1f", (double)st.snr_db);
    printf("  PSK31: '%s' (baud=%.2f offset=%.0fHz snr=%.1fdB)\n", cap.text,
           (double)st.baud, (double)st.offset_hz, (double)st.snr_db);
}

static void test_noise_rejection(void)
{
    static const cw_decoder_mode_t modes[] = {
        CW_DECODER_MODE_CW, CW_DECODER_MODE_RTTY, CW_DECODER_MODE_PSK31
    };
    static const char *names[] = {"CW", "RTTY", "PSK31"};

    for (int m = 0; m < 3; m++) {
        rng_seed(0xBAD000U + (uint32_t)m);
        cw_decoder_config_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.mode = modes[m];
        cw_decoder_t dec;
        CHECK(cw_decoder_init(&dec, &cfg) == CW_DECODER_OK, "noise init %s",
              names[m]);
        capture_t cap;
        capture_clear(&cap);
        g_feed_counter = 0;
        for (uint64_t t = 0; t < 3000000ULL; t += 2000ULL) {
            double i_val = rng_noise(300.0);
            double q_val = rng_noise(300.0);
            feed_clamped(&dec, &cap, t, i_val, q_val);
        }
        capture_drain(&dec, &cap);
        CHECK(cap.len == 0, "%s noise produced '%s'", names[m], cap.text);
        cw_decoder_stats_t st;
        cw_decoder_get_stats(&dec, &st);
        CHECK(st.chars_decoded == 0, "%s noise chars=%u", names[m],
              (unsigned)st.chars_decoded);
        printf("  %s noise rejection: %u chars\n", names[m],
               (unsigned)st.chars_decoded);
    }
}

static void test_reset_and_config(void)
{
    rng_seed(0x7777U);
    cw_decoder_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.mode = CW_DECODER_MODE_CW;
    cw_decoder_t dec;
    CHECK(cw_decoder_init(&dec, &cfg) == CW_DECODER_OK, "reset init");

    tone_schedule_t sched;
    schedule_init(&sched);
    schedule_cw_text(&sched, "CQ", 20.0, 55.0, 8000.0);
    capture_t cap;
    capture_clear(&cap);
    g_feed_counter = 0;
    run_schedule(&dec, &cap, &sched, 2000, 100.0);
    cw_decoder_stats_t pre_st;
    cw_decoder_get_stats(&dec, &pre_st);
    CHECK(strstr(cap.text, "CQ") != NULL,
          "pre-reset decode '%s' len=%zu chars=%u wpm=%.1f snr=%.1f",
          cap.text, cap.len, (unsigned)pre_st.chars_decoded,
          (double)pre_st.wpm, (double)pre_st.snr_db);

    cw_decoder_reset(&dec);
    char drain[64];
    CHECK(cw_decoder_poll_text(&dec, drain, sizeof(drain)) == 0,
          "reset must clear pending text");
    char lines[CW_DECODER_LINE_SLOTS][CW_DECODER_LINE_MAX];
    CHECK(cw_decoder_get_lines(&dec, lines, CW_DECODER_LINE_SLOTS) == 0,
          "reset must clear lines");
    cw_decoder_stats_t st;
    cw_decoder_get_stats(&dec, &st);
    CHECK(st.chars_decoded == 0 && st.lines_emitted == 0,
          "reset must clear stats");

    schedule_init(&sched);
    schedule_cw_text(&sched, "DE", 20.0, 55.0, 8000.0);
    capture_clear(&cap);
    g_feed_counter = 0;
    run_schedule(&dec, &cap, &sched, 2000, 100.0);
    CHECK(strstr(cap.text, "DE") != NULL, "post-reset decode '%s'", cap.text);
    CHECK(strstr(cap.text, "CQ") == NULL, "old text leaked after reset");

    cw_decoder_config_t bad;
    memset(&bad, 0, sizeof(bad));
    bad.mode = CW_DECODER_MODE_RTTY;
    bad.rtty_mode = 7;
    CHECK(cw_decoder_set_config(&dec, &bad) == CW_DECODER_ERR_INVALID_ARG,
          "invalid rtty_mode rejected");

    cfg.mode = CW_DECODER_MODE_OFF;
    CHECK(cw_decoder_set_config(&dec, &cfg) == CW_DECODER_OK, "set OFF");
    capture_clear(&cap);
    for (uint64_t t = 0; t < 500000ULL; t += 2000ULL) {
        feed_clamped(&dec, &cap, t, 8000.0, 0.0);
    }
    CHECK(cap.len == 0, "OFF mode produced text");
    printf("  reset/config: pre='CQ' post='DE' OFF ignored\n");
}

static void test_line_buffer_and_callbacks(void)
{
    rng_seed(0x8888U);
    callback_capture_t cb;
    memset(&cb, 0, sizeof(cb));

    cw_decoder_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.mode = CW_DECODER_MODE_CW;
    cfg.on_char = cb_on_char;
    cfg.on_line = cb_on_line;
    cfg.user_ctx = &cb;

    cw_decoder_t dec;
    CHECK(cw_decoder_init(&dec, &cfg) == CW_DECODER_OK, "line init");

    // Repeat "E " enough times to wrap and scroll past the line ring.
    char long_text[1024];
    long_text[0] = '\0';
    for (int i = 0; i < 300; i++) {
        strcat(long_text, "E ");
    }

    tone_schedule_t sched;
    schedule_init(&sched);
    schedule_cw_text(&sched, long_text, 20.0, 50.0, 8000.0);
    capture_t cap;
    capture_clear(&cap);
    g_feed_counter = 0;
    run_schedule(&dec, &cap, &sched, 2000, 100.0);

    CHECK(cap.len > CW_DECODER_LINE_MAX, "expected wrapped output, got %zu",
          cap.len);
    CHECK(strchr(cap.text, '\n') != NULL, "expected newline at line wrap");
    CHECK(cb.char_count > CW_DECODER_LINE_MAX, "callback chars %d",
          cb.char_count);
    CHECK(strstr(cb.chars, "E") != NULL, "callback content");

    cw_decoder_stats_t st;
    cw_decoder_get_stats(&dec, &st);
    CHECK(st.lines_emitted >= 2, "lines emitted %u",
          (unsigned)st.lines_emitted);
    CHECK(cb.line_count >= 1 && cb.line_count <= 16, "line callback count %d",
          cb.line_count);
    for (int i = 0; i < cb.line_count; i++) {
        CHECK(strlen(cb.lines[i]) <= CW_DECODER_LINE_MAX - 1,
              "line callback overflow len=%zu", strlen(cb.lines[i]));
    }
    CHECK(cb.line_count == (int)st.lines_emitted ||
              cb.line_count == 16,
          "line callbacks %d vs emitted %u", cb.line_count,
          (unsigned)st.lines_emitted);

    char lines[CW_DECODER_LINE_SLOTS][CW_DECODER_LINE_MAX];
    int nlines = cw_decoder_get_lines(&dec, lines, CW_DECODER_LINE_SLOTS);
    CHECK(nlines >= 1 && nlines <= CW_DECODER_LINE_SLOTS,
          "get_lines count %d", nlines);
    for (int i = 0; i < nlines; i++) {
        size_t len = strlen(lines[i]);
        CHECK(len <= CW_DECODER_LINE_MAX - 1, "line %d too long %zu", i, len);
    }
    printf("  line buffer: %zu chars, %u lines, ring snapshot %d lines\n",
           cap.len, (unsigned)st.lines_emitted, nlines);
}

int main(void)
{
    printf("== cw_decoder host tests ==\n");
    test_cw_basic();
    test_cw_mirrored();
    test_rtty();
    test_psk31();
    test_noise_rejection();
    test_reset_and_config();
    test_line_buffer_and_callbacks();

    if (g_failures) {
        fprintf(stderr, "FAILED: %d assertion(s)\n", g_failures);
        return 1;
    }
    printf("ALL CW/RTTY/PSK31 DECODER TESTS PASSED\n");
    return 0;
}
