// Pure-C 40 kHz complex I/Q spectrum and waterfall processor.
// Ported from DXChat team L15 (IqSpectrum.h / LiveScope.h, GPL-3.0).

#include "iq_spectrum.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define IQ_LIMIT_Q ((int)(IQ_SCOPE_POINTS - 1U) * 256)

static float clampf_val(float v, float lo, float hi)
{
    return (v < lo) ? lo : (v > hi) ? hi : v;
}

static int grid_idx(int32_t hz)
{
    return (int)((hz + (hz < 0 ? -IQ_SCOPE_PITCH_HZ / 2 : IQ_SCOPE_PITCH_HZ / 2)) /
                 IQ_SCOPE_PITCH_HZ);
}

static uint16_t rgb565_blend(uint16_t a, uint16_t b, int t, int n)
{
    int u = n - t;
    uint16_t r = (uint16_t)((((a >> 11) * u + (b >> 11) * t) / n) << 11);
    uint16_t g = (uint16_t)(((((a >> 5) & 63U) * u + ((b >> 5) & 63U) * t) / n) << 5);
    uint16_t bl = (uint16_t)(((a & 31U) * u + (b & 31U) * t) / n);
    return (uint16_t)(r | g | bl);
}

static void load_palette(iq_scope_t *s)
{
    static const uint16_t colors[3][16] = {
        {
            0x0000, 0x0000, 0x000F, 0x001B, 0x015F, 0x035F, 0x045F, 0x053F,
            0x057F, 0x05DF, 0x07FA, 0x4FE4, 0xFFE0, 0xFD00, 0xFA60, 0xF800
        },
        {
            0x0002, 0x000D, 0x013F, 0x039F, 0x05DF, 0x07FC, 0x07F0, 0x27E5,
            0x47E2, 0x87E0, 0xCFE0, 0xFFE0, 0xFD80, 0xFBE0, 0xFA20, 0xF800
        },
        {
            0x0802, 0x280D, 0x4815, 0x681A, 0x881D, 0xB01B, 0xD058, 0xE8B4,
            0xF96F, 0xFAEB, 0xFC47, 0xFE23, 0xFFE4, 0xFCE0, 0xFA60, 0xF800
        },
    };
    int idx = (s->look >= 0 && s->look < 3) ? s->look : 0;
    for (int i = 0; i < 60; i++) {
        s->palette[i] = rgb565_blend(colors[idx][i >> 2], colors[idx][(i >> 2) + 1], i & 3, 4);
    }
    s->palette[60] = colors[idx][15];
    s->palette_index = idx;
}

static iq_scope_row_t *scope_row(const iq_scope_t *s, int age)
{
    int n = (s->head + age) % s->capacity;
    return &s->history[n / (int)IQ_SCOPE_PER_PAGE][n % (int)IQ_SCOPE_PER_PAGE];
}

static int row_code_raw(const iq_scope_row_t *r, int i)
{
    return (i & 1) ? (r->packed[i / 2] & 0x0F) : (r->packed[i / 2] >> 4);
}

static float floor_at(const uint8_t *spec, float hz_per_bin, int start_hz, int end_hz)
{
    uint16_t hist[128] = {0};
    int n = 0;
    const int half = (int)(IQ_SPEC_DETAIL_BINS / 2U);
    for (int k = 0; k < (int)IQ_SPEC_DETAIL_BINS; k++) {
        float hz = fabsf((float)(k - half)) * hz_per_bin;
        if (hz >= (float)start_hz && hz < (float)end_hz) {
            hist[spec[k] >> 1]++;
            n++;
        }
    }
    if (n == 0) {
        return 0.0f;
    }
    float target = (float)n * 0.35f;
    for (int i = 0; i < 128; i++) {
        if (target < (float)hist[i] && hist[i] > 0U) {
            return (float)i - 0.25f + target / (float)hist[i];
        }
        target -= (float)hist[i];
    }
    return 0.0f;
}

static int scope_offset_hz(const iq_scope_t *s)
{
    if (!s->has_bias) {
        return 0;
    }
    int bound = iq_scope_span_hz(s) / 8;
    if (s->bias < -bound) return -bound;
    if (s->bias > bound) return bound;
    return s->bias;
}

static void scope_refresh(iq_scope_t *s)
{
    const int shown = iq_scope_span_hz(s);
    const int anchor = (int)(s->dial + scope_offset_hz(s));
    const int far = IQ_SCOPE_SPAN_HZ + 2 * IQ_SCOPE_PITCH_HZ;
    int dc = anchor - (int)s->center;
    if (dc > far) dc = far;
    if (dc < -far) dc = -far;
    const int ref = IQ_LIMIT_Q / 2 + (dc * 256) / IQ_SCOPE_PITCH_HZ;

    const int move = (int)((s->dial - s->base_dial) % (2 * shown));
    const int distance = move * ((int)IQ_SCOPE_WIDTH - 1);
    const int pixels = (distance + (distance < 0 ? -shown / 2 : shown / 2)) / shown;
    const int denom = ((int)IQ_SCOPE_WIDTH - 1) << s->zoom;

    for (int age = 0; age < s->count; age++) {
        int delta = anchor - (int)scope_row(s, age)->center;
        if (delta > far) delta = far;
        if (delta < -far) delta = -far;
        int q = (delta - move) * 256;
        s->start_q[age] = IQ_LIMIT_Q / 2 + (q < 0 ? q - IQ_SCOPE_PITCH_HZ + 1 : q) / IQ_SCOPE_PITCH_HZ;
    }

    for (int x = 0; x < (int)IQ_SCOPE_WIDTH; x++) {
        int at = (2 * x - ((int)IQ_SCOPE_WIDTH - 1)) * (IQ_LIMIT_Q / 2);
        int shifted = at + pixels * IQ_LIMIT_Q;
        s->axis[x] = (shifted < 0 ? shifted - denom + 1 : shifted) / denom;
        int q = ref + at / denom;
        if (q < 0 || q > IQ_LIMIT_Q) {
            s->trace[x] = 0;
            continue;
        }
        int i = q >> 8;
        int f = q & 255;
        int a = s->profile[i];
        int b = (i + 1 < (int)IQ_SCOPE_POINTS) ? s->profile[i + 1] : a;
        s->trace[x] = (uint8_t)((a * (256 - f) + b * f + 128) >> 8);
    }

    iq_scope_style(s, s->look, s->sideband, s->filter_hz);
}

void iq_fft_complex(float *re, float *im, int n)
{
    if (!re || !im || n < 2 || (n & (n - 1)) != 0) {
        return;
    }
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (int half = 1; half < n; half <<= 1) {
        const float angle = 3.14159265358979323846f / (float)half;
        const float step_re = cosf(angle);
        const float step_im = -sinf(angle);
        float w_re = 1.0f;
        float w_im = 0.0f;
        for (int k = 0; k < half; k++) {
            for (int a = k; a < n; a += 2 * half) {
                int b = a + half;
                float x = re[b] * w_re - im[b] * w_im;
                float y = re[b] * w_im + im[b] * w_re;
                re[b] = re[a] - x;
                im[b] = im[a] - y;
                re[a] += x;
                im[a] += y;
            }
            float next = w_re * step_re - w_im * step_im;
            w_im = w_re * step_im + w_im * step_re;
            w_re = next;
        }
    }
}

void iq_spectrum_compute_detail(float *re, float *im, const int16_t *iq,
                                bool inverted, bool half_block, uint8_t *out)
{
    const int M = (int)IQ_SPEC_DETAIL_BINS;
    const int samples = half_block ? (int)(IQ_SPEC_FFT_N / 2U) : (int)IQ_SPEC_FFT_N;
    const int stride = M / samples;

    for (int i = 0; i < M; i++) {
        re[i] = (i < samples) ? (float)iq[i * 2] : 0.0f;
        im[i] = (i < samples) ? (float)iq[i * 2 + 1] : 0.0f;
    }
    iq_fft_complex(re, im, M);

    const float scale = 32768.0f * (float)samples;
    const float unit = 1.0f / (scale * scale);
    for (int k = 0; k < M; k++) {
        int left = (k + M - stride) & (M - 1);
        int right = (k + stride) & (M - 1);
        float a = re[left] + re[right];
        float b = im[left] + im[right];
        float denom = a * a + b * b;
        float projection = (denom > 0.0f) ? (re[k] * a + im[k] * b) / denom : 0.0f;
        float taper = clampf_val(projection, 0.0f, 0.5f);
        float ir = re[k] - taper * a;
        float qr = im[k] - taper * b;
        float hi = re[k] - 0.5f * a;
        float hq = im[k] - 0.5f * b;
        float power = (0.85f * (ir * ir + qr * qr) + 0.15f * (hi * hi + hq * hq)) * unit;
        int bin = ((inverted ? M - k : k) + M / 2) & (M - 1);
        if (power >= 1.0f) {
            out[bin] = 255U;
        } else if (power <= 1.9952623e-13f) {
            out[bin] = 1U;
        } else {
            out[bin] = (uint8_t)(255.5f + 20.0f * log10f(power));
        }
    }
}

bool iq_scope_init(iq_scope_t *s,
                   void *(*alloc_fn)(uint32_t size),
                   void (*free_fn)(void *ptr))
{
    if (!s) {
        return false;
    }
    memset(s, 0, sizeof(*s));
    s->look = 1; // Default cobalt dark theme matching Web UI
    s->palette_index = -1;
    s->peak_db = 7.6f;
    load_palette(s);

    const uint32_t page_bytes = (uint32_t)(IQ_SCOPE_PER_PAGE * sizeof(iq_scope_row_t));
    for (int k = 0; k < (int)IQ_SCOPE_PAGES; k++) {
        void *mem = alloc_fn ? alloc_fn(page_bytes) : calloc(IQ_SCOPE_PER_PAGE, sizeof(iq_scope_row_t));
        if (!mem) {
            break;
        }
        memset(mem, 0, page_bytes);
        s->history[k] = (iq_scope_row_t *)mem;
        s->capacity += (int)IQ_SCOPE_PER_PAGE;
    }
    (void)free_fn;
    return s->capacity > 0;
}

void iq_scope_deinit(iq_scope_t *s, void (*free_fn)(void *ptr))
{
    if (!s) {
        return;
    }
    for (int k = 0; k < (int)IQ_SCOPE_PAGES; k++) {
        if (s->history[k]) {
            if (free_fn) {
                free_fn(s->history[k]);
            } else {
                free(s->history[k]);
            }
            s->history[k] = NULL;
        }
    }
    s->capacity = 0;
    s->count = 0;
    s->head = 0;
}

int iq_scope_span_hz(const iq_scope_t *s)
{
    return IQ_SCOPE_SPAN_HZ >> (s ? (s->zoom & 3) : 0);
}

int32_t iq_scope_view_start_hz(const iq_scope_t *s)
{
    if (!s) {
        return 0;
    }
    const int shown = iq_scope_span_hz(s);
    const int anchor = (int)(s->dial + scope_offset_hz(s));
    return (int32_t)(anchor - shown / 2);
}

int iq_scope_cursor_px(const iq_scope_t *s)
{
    int shown = iq_scope_span_hz(s);
    int off = scope_offset_hz(s);
    return ((shown / 2 - off) * ((int)IQ_SCOPE_WIDTH - 1) + shown / 2) / shown;
}

void iq_scope_style(iq_scope_t *s, int theme, int sideband, int filter_hz)
{
    if (!s) {
        return;
    }
    s->look = (theme >= 0 && theme < 3) ? theme : 0;
    if (s->palette_index != s->look) {
        load_palette(s);
    }
    s->sideband = sideband;
    s->filter_hz = filter_hz;
    int shown = iq_scope_span_hz(s);
    int w = (filter_hz <= 0) ? 0
          : (filter_hz >= 2 * shown) ? 2 * (int)IQ_SCOPE_WIDTH
          : (filter_hz * ((int)IQ_SCOPE_WIDTH - 1) + shown / 2) / shown;
    s->first_px = iq_scope_cursor_px(s) - (sideband < 0 ? w : (sideband > 0 ? 0 : w / 2));
    s->last_px = s->first_px + w;
}

void iq_scope_set_zoom(iq_scope_t *s, unsigned zoom)
{
    if (!s) {
        return;
    }
    s->zoom = (int)(zoom & 3U);
    if (s->count > 0) {
        scope_refresh(s);
    }
}

bool iq_scope_pan_to(iq_scope_t *s, int32_t dial_hz)
{
    if (!s || s->count <= 0 || dial_hz < 0 || dial_hz > 350000000L || dial_hz == s->dial) {
        return false;
    }
    s->dial = dial_hz;
    scope_refresh(s);
    return true;
}

bool iq_scope_push(iq_scope_t *s, const iq_spectrum_block_t *block)
{
    if (!s || !block || s->capacity <= 0) {
        return false;
    }
    if (block->twice_rate < 2U * (uint32_t)IQ_SCOPE_SPAN_HZ || block->twice_rate > 400000U ||
        block->center_hz < 0 || block->center_hz > 350000000L ||
        block->dial_hz < 0 || block->dial_hz > 350000000L) {
        return false;
    }
    int32_t diff_hz = block->dial_hz - block->center_hz;
    if (diff_hz < 0) diff_hz = -diff_hz;
    if (diff_hz >= IQ_SCOPE_SPAN_HZ / 2) {
        return false;
    }

    uint8_t *spec = s->raw_bins;
    iq_spectrum_compute_detail(s->re, s->im, block->iq, block->inverted, block->half_block, spec);

    const bool domain = (s->count == 0) ||
                        (s->twice_rate != block->twice_rate) ||
                        (s->reverse != block->inverted);
    int32_t cdiff = block->center_hz - s->center;
    if (cdiff < 0) cdiff = -cdiff;
    const bool reset = domain || (cdiff >= IQ_SCOPE_SPAN_HZ);

    const float hz_per_bin = (float)block->twice_rate / (float)(2U * IQ_SPEC_DETAIL_BINS);
    const float mid = floor_at(spec, hz_per_bin, 0, 9000);
    const float rim = floor_at(spec, hz_per_bin, 14000, 19500);
    float depth = clampf_val((mid - rim) / 9.0f, 0.0f, 1.0f);
    depth = reset ? depth : (depth * 0.1f + s->rolloff * 0.9f);
    s->rolloff = depth;

    const int half_bins = (int)(IQ_SPEC_DETAIL_BINS / 2U);
    for (int i = 0; i < (int)IQ_SPEC_DETAIL_BINS; i++) {
        float t = clampf_val((fabsf((float)(i - half_bins)) * hz_per_bin - 7300.0f) / 12700.0f, 0.0f, 1.0f);
        int corr = (int)((8.0f * t + 21.0f * t * t) * depth + 0.5f);
        if (spec[i] != 1U) {
            spec[i] = (uint8_t)clampf_val((float)(spec[i] + corr), 1.0f, 255.0f);
        }
    }

    const float floor_db = floor_at(spec, hz_per_bin, 0, 17200) + 3.66f;
    // floor_at returns half-dB index (255.5 = 0 dBFS), so subtract 127.75 to get dBFS.
    s->floor_dbfs = clampf_val(floor_db - 127.75f, -127.0f, 0.0f);
    if (reset) {
        s->origin = block->center_hz;
        s->peak_db = 7.6f;
    }

    const int dx = reset ? 0 : (grid_idx(block->center_hz - s->origin) - grid_idx(s->center - s->origin));
    if (s->count == 0) {
        s->base_dial = block->dial_hz;
        if (!s->has_bias) {
            s->bias = (int)(block->center_hz - block->dial_hz);
            s->has_bias = true;
        }
    }

    s->center = block->center_hz;
    s->dial = block->dial_hz;
    s->reverse = block->inverted;
    s->twice_rate = block->twice_rate;
    s->head = (s->head + s->capacity - 1) % s->capacity;
    if (s->count < s->capacity) {
        s->count++;
    }

    iq_scope_row_t *recent = scope_row(s, 0);
    recent->center = s->center;
    recent->delta = (int16_t)(s->dial - s->center);

    float high = reset ? 11.0f : 7.6f;
    bool has_level = false;
    float max_level_db = 0.0f;
    for (int k = 0; k < (int)IQ_SCOPE_POINTS; k++) {
        int x = (dx < 0) ? ((int)IQ_SCOPE_POINTS - 1 - k) : k;
        int prior = x + dx;
        float bin = (float)IQ_SPEC_DETAIL_BINS * 0.5f +
                    ((float)(x - (int)IQ_SCOPE_POINTS / 2) * (float)IQ_SCOPE_PITCH_HZ) / hz_per_bin;
        int a = (int)bin & ((int)IQ_SPEC_DETAIL_BINS - 1);
        int b = (a + 1) & ((int)IQ_SPEC_DETAIL_BINS - 1);
        float db = ((float)spec[a] + (float)(spec[b] - spec[a]) * (bin - floorf(bin))) * 0.5f - floor_db;
        float power = exp2f(db * 0.33219281f);
        float last = (reset || prior < 0 || prior >= (int)IQ_SCOPE_POINTS) ? 1.0f : s->average[prior];
        float attack = clampf_val((power - 12.0f) * 0.04f, 0.0f, 0.39f);
        float rate = (power > last) ? (0.078f + attack)
                   : (last > 6.0f) ? 0.48f
                   : (last > 2.5f && power < 0.5f) ? 0.18f : 0.078f;
        float retained = (last > 10.0f * (1.0f + power)) ? (10.0f * (1.0f + power)) : last;
        float next_power = retained + (power - retained) * rate;
        s->average[x] = next_power;
        float level = log2f(next_power) * 3.0103f;
        if (!has_level || level > max_level_db) {
            max_level_db = level;
            has_level = true;
        }
        if (level + 1.3f > high) {
            high = level + 1.3f;
        }
        float detail = clampf_val(db - level, -4.0f, 4.0f);
        float mix = clampf_val((level - 2.4f) * 0.042f, 0.01f, 0.22f);
        s->profile[x] = (uint8_t)clampf_val((db + 3.0f) * 2.0f, 0.0f, 24.0f);
        s->levels[x] = (int16_t)((level + mix * detail) * 16.0f);
    }

    s->peak_snr_db = max_level_db;
    s->peak_db = (high > s->peak_db) ? high : (0.72f * s->peak_db + 0.28f * high);
    const float hot = clampf_val(s->peak_db * 0.41f, 7.75f, 10.0f);

    for (int k = 0; k < (int)IQ_SCOPE_POINTS; k++) {
        int x = (dx < 0) ? ((int)IQ_SCOPE_POINTS - 1 - k) : k;
        int prior = x + dx;
        float level = (float)s->levels[x] * (1.0f / 16.0f);
        float weak = clampf_val((level - 0.55f) * 0.22f, 0.0f, 1.0f);
        float db = clampf_val(0.20f + 0.35f * level, 0.0f, 0.5f) +
                   clampf_val(level - 0.75f, 0.0f, 128.0f) + weak * 0.85f;
        float linear = db / (s->peak_db + 0.4f);
        float gain = clampf_val((s->peak_db - 6.5f) * 0.023f, 0.0f, 0.26f);
        int grain = s->profile[x];
        s->profile[x] = (uint8_t)clampf_val(255.0f * (linear + gain * (weak - linear)) + 0.5f, 0.0f, 255.0f);

        int flanks = 0;
        if (x >= 6 && x + 6 < (int)IQ_SCOPE_POINTS) {
            for (int j = -6; j <= 6; j += 3) {
                if (j != 0) {
                    int v = s->levels[x + j];
                    flanks += (v > 48) ? 48 : v;
                }
            }
        }
        float support = clampf_val((float)(flanks - 78) * (1.0f / 72.0f), 0.0f, 1.0f);
        float local_level = level + support * clampf_val(0.55f + level * 0.65f, 0.0f, 2.4f);
        float intensity = clampf_val((local_level - 0.68f) * 2.82f, 0.0f, 8.46f) +
                          clampf_val(local_level - 3.68f, 0.0f, 128.0f) * 6.54f / (hot - 3.68f);
        int target = (int)clampf_val(intensity * 16.0f + 0.5f, 0.0f, 240.0f);
        int past = (reset || prior < 0 || prior >= (int)IQ_SCOPE_POINTS) ? 0 : s->trail[prior];
        if (target > past + 32 && level < 9.0f) {
            target = past + 32;
        }
        int decay = (past > 104) ? 2 : (past > 34) ? 6 : 4;
        s->trail[x] = (uint8_t)((target >= past) ? target : ((decay * past + (8 - decay) * target) >> 3));
        int sparkle = (grain >= 8 && level > -1.0f) ? 1 : 0;
        int code = (s->trail[x] + 8) >> 4;
        int color = code ? code : sparkle;
        if (color > 15) color = 15;
        uint8_t *slot = &recent->packed[x / 2];
        if (x & 1) {
            *slot = (uint8_t)((*slot & 0xF0U) | (uint8_t)color);
        } else {
            *slot = (uint8_t)((*slot & 0x0FU) | (uint8_t)(color << 4));
        }
    }

    scope_refresh(s);
    return true;
}

void iq_scope_render_waterfall_row(const iq_scope_t *s, uint16_t *line,
                                   int age, uint16_t background)
{
    if (!s || !line) {
        return;
    }
    if (age < 0 || age >= s->count) {
        for (int x = 0; x < (int)IQ_SCOPE_WIDTH; x++) {
            line[x] = background;
        }
        return;
    }
    const iq_scope_row_t *r = scope_row(s, age);
    int start = s->start_q[age];
    for (int x = 0; x < (int)IQ_SCOPE_WIDTH; x++) {
        int q = start + s->axis[x];
        if ((unsigned)q > (unsigned)IQ_LIMIT_Q) {
            line[x] = background;
            continue;
        }
        int i = q >> 8;
        int f = q & 255;
        int a = row_code_raw(r, i);
        int b = (i + 1 < (int)IQ_SCOPE_POINTS) ? row_code_raw(r, i + 1) : a;
        int val = (a << 8) + (b - a) * f;
        if (s->zoom == 0) {
            int near_code = (f < 128) ? a : b;
            if (val < (near_code << 8)) {
                val = (val + (near_code << 8)) >> 1;
            }
        }
        int p_idx = (val + 32) >> 6;
        if (p_idx < 0) p_idx = 0;
        if (p_idx > 60) p_idx = 60;
        line[x] = s->palette[p_idx];
    }
}

int iq_scope_row_code(const iq_scope_t *s, int age, int point_idx)
{
    if (!s || age < 0 || age >= s->count ||
        point_idx < 0 || point_idx >= (int)IQ_SCOPE_POINTS) {
        return 0;
    }
    return row_code_raw(scope_row(s, age), point_idx);
}
