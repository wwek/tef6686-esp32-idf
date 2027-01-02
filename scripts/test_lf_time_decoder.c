// 长波授时解码引擎主机单测：参考编码器生成 100 Hz 包络波形，
// 覆盖全部 6 台正常双帧锁定、±20 ms 抖动 + 噪声、闰年/跨月/下午/DST、
// 单 bit 破坏校验拒收以及切台复位不串帧。

#include "lf_time_decoder.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WAVE_HIGH 1.0f
#define WAVE_LOW  0.15f
#define WAVE_T0   5000U
#define MAX_SEGS  4096
#define WAVE_PRE  1000U

static int g_pass;
static int g_fail;

#define CHECK(cond, ...)                                                     \
    do {                                                                     \
        if (cond) {                                                          \
            g_pass++;                                                        \
        } else {                                                             \
            g_fail++;                                                        \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);             \
            fprintf(stderr, __VA_ARGS__);                                    \
            fprintf(stderr, "\n");                                           \
        }                                                                    \
    } while (0)

// ---- 日期/时间辅助 ----------------------------------------------------

typedef struct {
    int y, mo, d, h, mi, s;
} dt_t;

static int64_t days_from_civil(int y, unsigned m, unsigned d)
{
    int yy = y - (m <= 2);
    int era = (yy >= 0 ? yy : yy - 399) / 400;
    unsigned yoe = (unsigned)(yy - era * 400);
    unsigned doy = (153U * (m + (m > 2 ? -3U : 9U)) + 2U) / 5U + d - 1U;
    unsigned doe = yoe * 365U + yoe / 4U - yoe / 100U + doy;
    return (int64_t)era * 146097LL + (int64_t)doe - 719468LL;
}

static void civil_from_days(int64_t z, int *y, unsigned *m, unsigned *d)
{
    z += 719468LL;
    int64_t era = (z >= 0 ? z : z - 146096LL) / 146097LL;
    unsigned doe = (unsigned)(z - era * 146097LL);
    unsigned yoe = (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
    int yy = (int)yoe + (int)era * 400;
    unsigned doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
    unsigned mp = (5U * doy + 2U) / 153U;
    unsigned dd = doy - (153U * mp + 2U) / 5U + 1U;
    unsigned mm = mp < 10U ? mp + 3U : mp - 9U;
    yy += (mm <= 2U);
    *y = yy;
    *m = mm;
    *d = dd;
}

static int64_t dt_epoch(dt_t x)
{
    return days_from_civil(x.y, (unsigned)x.mo, (unsigned)x.d) * 86400LL +
           (int64_t)x.h * 3600LL + (int64_t)x.mi * 60LL + x.s;
}

static dt_t dt_from_epoch(int64_t epoch)
{
    int64_t days = epoch >= 0 ? epoch / 86400LL : (epoch - 86399LL) / 86400LL;
    int64_t sod = epoch - days * 86400LL;
    dt_t x;
    unsigned mo, d;
    civil_from_days(days, &x.y, &mo, &d);
    x.mo = (int)mo;
    x.d = (int)d;
    x.h = (int)(sod / 3600LL);
    x.mi = (int)((sod % 3600LL) / 60LL);
    x.s = (int)(sod % 60LL);
    return x;
}

static dt_t dt_add_sec(dt_t x, int64_t secs)
{
    return dt_from_epoch(dt_epoch(x) + secs);
}

static bool is_leap(int y)
{
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

static int doy_of(dt_t x)
{
    return (int)(days_from_civil(x.y, (unsigned)x.mo, (unsigned)x.d) -
                 days_from_civil(x.y, 1, 1) + 1);
}

static int weekday_sun0(dt_t x)
{
    int64_t days = days_from_civil(x.y, (unsigned)x.mo, (unsigned)x.d);
    int w = (int)((days + 4) % 7);
    return w < 0 ? w + 7 : w;
}

// ---- 波形构造 ----------------------------------------------------------

typedef struct {
    uint32_t start_ms;
    uint32_t end_ms;
} seg_t;

typedef struct {
    seg_t seg[MAX_SEGS];
    int count;
    float baseline;
    float pulse_level;
    uint32_t pre_ms;
} sched_t;

typedef struct {
    float *samples;
    size_t count;
} wave_t;

static uint32_t g_rng = 0x12345678U;

static uint32_t rng_next(void)
{
    uint32_t x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = x;
    return x;
}

static int jitter_ms(bool enable)
{
    if (!enable) {
        return 0;
    }
    int step = (int)(rng_next() % 5U) - 2; // -2..2
    return step * 10;                      // -20..20 ms
}

static void sched_init(sched_t *s, float baseline, float pulse_level)
{
    memset(s, 0, sizeof(*s));
    s->baseline = baseline;
    s->pulse_level = pulse_level;
    s->pre_ms = WAVE_PRE;
}

static void sched_add(sched_t *s, uint32_t start, uint32_t end)
{
    if (s->count >= MAX_SEGS) {
        fprintf(stderr, "segment overflow\n");
        exit(1);
    }
    if (end <= start + 20U) {
        end = start + 20U;
    }
    s->seg[s->count].start_ms = start + s->pre_ms;
    s->seg[s->count].end_ms = end + s->pre_ms;
    s->count++;
}

static bool make_wave(const sched_t *s, uint32_t duration_ms, bool noise, wave_t *out)
{
    out->count = duration_ms / 10U;
    out->samples = (float *)malloc(out->count * sizeof(float));
    if (!out->samples) {
        return false;
    }
    for (size_t i = 0; i < out->count; i++) {
        uint32_t t = (uint32_t)(i * 10U);
        float v = s->baseline;
        for (int k = 0; k < s->count; k++) {
            if (t >= s->seg[k].start_ms && t < s->seg[k].end_ms) {
                v = s->pulse_level;
                break;
            }
        }
        if (noise) {
            int n = (int)(rng_next() % 2001U) - 1000;
            v += (float)n / 1000.0f * 0.06f;
        }
        out->samples[i] = v;
    }
    return true;
}

static void free_wave(wave_t *w)
{
    free(w->samples);
    w->samples = NULL;
    w->count = 0;
}

static void feed_wave(lf_time_decoder_t *dec, const wave_t *w)
{
    for (size_t i = 0; i < w->count; i++) {
        uint32_t now_ms = WAVE_T0 + (uint32_t)(i * 10U);
        lf_time_decoder_feed(dec, w->samples[i], now_ms);
    }
}

static bool iso_eq(int64_t epoch, int16_t tz, bool local, const char *expected)
{
    char buf[LF_TIME_ISO_MAX];
    if (lf_time_format_iso(epoch, tz, local, buf, sizeof(buf)) == 0U) {
        return false;
    }
    return strcmp(buf, expected) == 0;
}

static void set_bcd_weighted(int8_t *out, const int *pos, const int *w,
                              int count, int value)
{
    int tens = value / 10;
    int units = value % 10;
    for (int i = 0; i < count; i++) {
        if (w[i] == 0) {
            out[pos[i]] = 0;
        } else if (w[i] >= 10) {
            out[pos[i]] = (int8_t)((tens & (w[i] / 10)) ? 1 : 0);
        } else {
            out[pos[i]] = (int8_t)((units & w[i]) ? 1 : 0);
        }
    }
}

// ---- DCF77 参考编码器 --------------------------------------------------

static void dcf77_fill_bits(dt_t enc, bool cest, bool cet, int corrupt_bit,
                            int8_t bits[59])
{
    memset(bits, 0, 59);
    bits[0] = 0;
    bits[20] = 1;
    const int mi_pos[7] = {21, 22, 23, 24, 25, 26, 27};
    const int mi_w[7] = {1, 2, 4, 8, 10, 20, 40};
    set_bcd_weighted(bits, mi_pos, mi_w, 7, enc.mi);
    int p = 0;
    for (int i = 21; i <= 27; i++) p ^= bits[i];
    bits[28] = (int8_t)p;
    const int h_pos[6] = {29, 30, 31, 32, 33, 34};
    const int h_w[6] = {1, 2, 4, 8, 10, 20};
    set_bcd_weighted(bits, h_pos, h_w, 6, enc.h);
    p = 0;
    for (int i = 29; i <= 34; i++) p ^= bits[i];
    bits[35] = (int8_t)p;
    const int d_pos[6] = {36, 37, 38, 39, 40, 41};
    const int d_w[6] = {1, 2, 4, 8, 10, 20};
    set_bcd_weighted(bits, d_pos, d_w, 6, enc.d);
    int wd = weekday_sun0(enc);
    int iso_wd = (wd == 0) ? 7 : wd;
    bits[42] = iso_wd & 1;
    bits[43] = (iso_wd >> 1) & 1;
    bits[44] = (iso_wd >> 2) & 1;
    const int mo_pos[5] = {45, 46, 47, 48, 49};
    const int mo_w[5] = {1, 2, 4, 8, 10};
    set_bcd_weighted(bits, mo_pos, mo_w, 5, enc.mo);
    const int y_pos[8] = {50, 51, 52, 53, 54, 55, 56, 57};
    const int y_w[8] = {1, 2, 4, 8, 10, 20, 40, 80};
    set_bcd_weighted(bits, y_pos, y_w, 8, enc.y % 100);
    p = 0;
    for (int i = 36; i <= 57; i++) p ^= bits[i];
    bits[58] = (int8_t)p;
    bits[15] = 0;
    bits[16] = 0;
    bits[17] = cest ? 1 : 0;
    bits[18] = cet ? 1 : 0;
    bits[19] = 0;
    if (corrupt_bit >= 0 && corrupt_bit < 59) {
        bits[corrupt_bit] ^= 1;
    }
}

static bool build_dcf77_wave(dt_t enc0, bool cest, bool cet, int frames,
                             int corrupt_bit, bool jitter, bool noise, wave_t *out)
{
    sched_t s;
    sched_init(&s, WAVE_HIGH, WAVE_LOW);
    for (int f = 0; f < frames; f++) {
        dt_t enc = dt_add_sec(enc0, (int64_t)f * 60);
        int8_t bits[59];
        dcf77_fill_bits(enc, cest, cet, corrupt_bit, bits);
        uint32_t base = (uint32_t)f * 60000U;
        for (int sec = 0; sec < 59; sec++) {
            uint32_t start = base + (uint32_t)sec * 1000U;
            uint32_t width = (uint32_t)(bits[sec] ? 200 : 100) +
                             (uint32_t)jitter_ms(jitter);
            sched_add(&s, start, start + width);
        }
    }
    // 下一帧第 0 秒脉冲，用于触发上一帧收尾（bit0=0, 100ms）。
    uint32_t next = (uint32_t)frames * 60000U;
    uint32_t w = 100U + (uint32_t)jitter_ms(jitter);
    sched_add(&s, next, next + w);
    uint32_t dur = next + 2000U;
    return make_wave(&s, dur + WAVE_PRE, noise, out);
}

// ---- BPC 参考编码器 ----------------------------------------------------

static int bpc_digit_xor(int d)
{
    return (d & 1) ^ ((d >> 1) & 1);
}

static void bpc_fill_symbols(dt_t start, bool corrupt_parity, int8_t sym[19])
{
    memset(sym, 0, 19);
    int sec_seg = start.s / 20;
    int hour12 = start.h % 12;
    int pm = start.h >= 12 ? 1 : 0;
    int yy = start.y % 100;
    int wd_sun0 = weekday_sun0(start);
    int iso_wd = wd_sun0 == 0 ? 7 : wd_sun0;
    sym[0] = (int8_t)sec_seg;
    sym[1] = 0;
    sym[2] = (int8_t)(hour12 / 4);
    sym[3] = (int8_t)(hour12 % 4);
    sym[4] = (int8_t)(start.mi / 16);
    sym[5] = (int8_t)((start.mi / 4) % 4);
    sym[6] = (int8_t)(start.mi % 4);
    sym[7] = (int8_t)(iso_wd / 4);
    sym[8] = (int8_t)(iso_wd % 4);
    int xor1 = 0;
    for (int i = 0; i <= 8; i++) xor1 ^= bpc_digit_xor(sym[i]);
    sym[9] = (int8_t)(pm * 2 + xor1);
    sym[10] = (int8_t)(start.d / 16);
    sym[11] = (int8_t)((start.d / 4) % 4);
    sym[12] = (int8_t)(start.d % 4);
    sym[13] = (int8_t)(start.mo / 4);
    sym[14] = (int8_t)(start.mo % 4);
    int yl = yy % 64;
    sym[15] = (int8_t)(yl / 16);
    sym[16] = (int8_t)((yl / 4) % 4);
    sym[17] = (int8_t)(yl % 4);
    int xor2 = 0;
    for (int i = 10; i <= 17; i++) xor2 ^= bpc_digit_xor(sym[i]);
    sym[18] = (int8_t)(((yy / 64) & 1) * 2 + xor2);
    if (corrupt_parity) {
        sym[9] ^= 1;
    }
}

static bool build_bpc_wave(dt_t s0, int frames, bool corrupt_parity,
                           bool jitter, bool noise, wave_t *out)
{
    sched_t s;
    sched_init(&s, WAVE_HIGH, WAVE_LOW);
    for (int f = 0; f < frames; f++) {
        dt_t start = dt_add_sec(s0, (int64_t)f * 20);
        int8_t sym[19];
        bpc_fill_symbols(start, corrupt_parity, sym);
        uint32_t base = (uint32_t)f * 20000U;
        for (int i = 0; i < 19; i++) {
            uint32_t pstart = base + (uint32_t)(i + 1) * 1000U;
            uint32_t width = (uint32_t)((sym[i] + 1) * 100) +
                             (uint32_t)jitter_ms(jitter);
            sched_add(&s, pstart, pstart + width);
        }
    }
    // 下一帧 P1 脉冲（P0 缺失）触发上一帧收尾。
    uint32_t next = (uint32_t)frames * 20000U + 1000U;
    uint32_t w = 100U + (uint32_t)jitter_ms(jitter);
    sched_add(&s, next, next + w);
    uint32_t dur = next + 2000U;
    return make_wave(&s, dur + WAVE_PRE, noise, out);
}

// ---- WWVB 参考编码器 ---------------------------------------------------

static void wwvb_fill_symbols(dt_t enc, int dst_bits, bool corrupt_marker,
                              int8_t sym[60])
{
    memset(sym, 0, 60);
    const int markers[] = {0, 9, 19, 29, 39, 49, 59};
    for (size_t i = 0; i < sizeof(markers) / sizeof(markers[0]); i++) {
        sym[markers[i]] = 2;
    }
    const int mi_pos[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    const int mi_w[8] = {40, 20, 10, 0, 8, 4, 2, 1};
    set_bcd_weighted(sym, mi_pos, mi_w, 8, enc.mi);
    const int h_pos[7] = {12, 13, 14, 15, 16, 17, 18};
    const int h_w[7] = {20, 10, 0, 8, 4, 2, 1};
    set_bcd_weighted(sym, h_pos, h_w, 7, enc.h);
    int doy = doy_of(enc);
    int hundreds = doy / 100;
    int rest = doy % 100;
    sym[22] = (hundreds & 2) ? 1 : 0;
    sym[23] = (hundreds & 1) ? 1 : 0;
    sym[24] = 0;
    int doy_tens = rest / 10;
    int doy_units = rest % 10;
    sym[25] = (doy_tens & 8) ? 1 : 0;
    sym[26] = (doy_tens & 4) ? 1 : 0;
    sym[27] = (doy_tens & 2) ? 1 : 0;
    sym[28] = (doy_tens & 1) ? 1 : 0;
    sym[30] = (doy_units & 8) ? 1 : 0;
    sym[31] = (doy_units & 4) ? 1 : 0;
    sym[32] = (doy_units & 2) ? 1 : 0;
    sym[33] = (doy_units & 1) ? 1 : 0;
    const int year_pos[8] = {45, 46, 47, 48, 50, 51, 52, 53};
    const int year_w[8] = {80, 40, 20, 10, 8, 4, 2, 1};
    set_bcd_weighted(sym, year_pos, year_w, 8, enc.y % 100);
    sym[55] = is_leap(enc.y) ? 1 : 0;
    sym[56] = 0;
    sym[57] = (dst_bits >> 1) & 1;
    sym[58] = dst_bits & 1;
    if (corrupt_marker) {
        sym[9] = 0;
    }
}

static bool build_wwvb_wave(dt_t enc0, int frames, int dst_bits,
                            bool corrupt_marker, bool jitter, bool noise,
                            wave_t *out)
{
    sched_t s;
    sched_init(&s, WAVE_HIGH, WAVE_LOW);
    for (int f = 0; f < frames; f++) {
        dt_t enc = dt_add_sec(enc0, (int64_t)f * 60);
        int8_t sym[60];
        wwvb_fill_symbols(enc, dst_bits, corrupt_marker, sym);
        uint32_t base = (uint32_t)f * 60000U;
        for (int sec = 0; sec < 60; sec++) {
            uint32_t pstart = base + (uint32_t)sec * 1000U;
            uint32_t width = sym[sec] == 0 ? 200U : (sym[sec] == 1 ? 500U : 800U);
            width += (uint32_t)jitter_ms(jitter);
            sched_add(&s, pstart, pstart + width);
        }
    }
    // 下一帧第 0 秒标记，用于收尾。
    uint32_t next = (uint32_t)frames * 60000U;
    uint32_t w = 800U + (uint32_t)jitter_ms(jitter);
    sched_add(&s, next, next + w);
    uint32_t dur = next + 3000U;
    return make_wave(&s, dur + WAVE_PRE, noise, out);
}

// ---- JJY 参考编码器 ----------------------------------------------------

static void jjy_fill_symbols(dt_t enc, bool corrupt_parity, int8_t sym[60])
{
    memset(sym, 0, 60);
    const int markers[] = {0, 9, 19, 29, 39, 49, 59};
    for (size_t i = 0; i < sizeof(markers) / sizeof(markers[0]); i++) {
        sym[markers[i]] = 2;
    }
    const int mi_pos[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    const int mi_w[8] = {40, 20, 10, 0, 8, 4, 2, 1};
    set_bcd_weighted(sym, mi_pos, mi_w, 8, enc.mi);
    const int h_pos[7] = {12, 13, 14, 15, 16, 17, 18};
    const int h_w[7] = {20, 10, 0, 8, 4, 2, 1};
    set_bcd_weighted(sym, h_pos, h_w, 7, enc.h);
    int pa1 = 0;
    for (int i = 12; i <= 18; i++) pa1 ^= sym[i];
    sym[36] = (int8_t)pa1;
    int pa2 = 0;
    for (int i = 1; i <= 8; i++) pa2 ^= sym[i];
    sym[37] = (int8_t)pa2;
    int doy = doy_of(enc);
    int hundreds = doy / 100;
    int rest = doy % 100;
    sym[22] = (hundreds & 2) ? 1 : 0;
    sym[23] = (hundreds & 1) ? 1 : 0;
    sym[24] = 0;
    int doy_tens = rest / 10;
    int doy_units = rest % 10;
    sym[25] = (doy_tens & 8) ? 1 : 0;
    sym[26] = (doy_tens & 4) ? 1 : 0;
    sym[27] = (doy_tens & 2) ? 1 : 0;
    sym[28] = (doy_tens & 1) ? 1 : 0;
    sym[30] = (doy_units & 8) ? 1 : 0;
    sym[31] = (doy_units & 4) ? 1 : 0;
    sym[32] = (doy_units & 2) ? 1 : 0;
    sym[33] = (doy_units & 1) ? 1 : 0;
    const int year_pos[8] = {41, 42, 43, 44, 45, 46, 47, 48};
    const int year_w[8] = {80, 40, 20, 10, 8, 4, 2, 1};
    set_bcd_weighted(sym, year_pos, year_w, 8, enc.y % 100);
    int wd = weekday_sun0(enc);
    sym[50] = (wd >> 2) & 1;
    sym[51] = (wd >> 1) & 1;
    sym[52] = wd & 1;
    if (corrupt_parity) {
        sym[1] ^= 1;
    }
}

static bool build_jjy_wave(dt_t enc0, int frames, bool corrupt_parity,
                           bool jitter, bool noise, wave_t *out)
{
    sched_t s;
    sched_init(&s, WAVE_LOW, WAVE_HIGH);
    for (int f = 0; f < frames; f++) {
        dt_t enc = dt_add_sec(enc0, (int64_t)f * 60);
        int8_t sym[60];
        jjy_fill_symbols(enc, corrupt_parity, sym);
        uint32_t base = (uint32_t)f * 60000U;
        for (int sec = 0; sec < 60; sec++) {
            uint32_t pstart = base + (uint32_t)sec * 1000U;
            uint32_t width = sym[sec] == 0 ? 800U : (sym[sec] == 1 ? 500U : 200U);
            width += (uint32_t)jitter_ms(jitter);
            sched_add(&s, pstart, pstart + width);
        }
    }
    uint32_t next = (uint32_t)frames * 60000U;
    uint32_t w = 200U + (uint32_t)jitter_ms(jitter);
    sched_add(&s, next, next + w);
    uint32_t dur = next + 3000U;
    return make_wave(&s, dur + WAVE_PRE, noise, out);
}

// ---- MSF 参考编码器 ----------------------------------------------------

static void msf_set_bcd_a(int8_t a[60], int start, const int *weights,
                          int count, int value)
{
    for (int i = 0; i < count; i++) {
        int w = weights[i];
        if (w == 0) {
            a[start + i] = 0;
        } else if (w >= 10) {
            a[start + i] = (int8_t)(((value / 10) & (w / 10)) ? 1 : 0);
        } else {
            a[start + i] = (int8_t)(((value % 10) & w) ? 1 : 0);
        }
    }
}

static void msf_fill_bits(dt_t enc, bool dst, bool corrupt_parity,
                          int8_t a[60], int8_t b[60])
{
    memset(a, 0, 60);
    memset(b, 0, 60);
    // A 17..24 年 BCD
    int yy = enc.y % 100;
    const int yw[8] = {80, 40, 20, 10, 8, 4, 2, 1};
    msf_set_bcd_a(a, 17, yw, 8, yy);
    // 25..29 月 (10,8,4,2,1)
    const int mw[5] = {10, 8, 4, 2, 1};
    msf_set_bcd_a(a, 25, mw, 5, enc.mo);
    // 30..35 日 (20,10,8,4,2,1)
    const int dw[6] = {20, 10, 8, 4, 2, 1};
    msf_set_bcd_a(a, 30, dw, 6, enc.d);
    // 36..38 星期 (4,2,1), 0=周日
    int wd = weekday_sun0(enc);
    int wdw[3] = {4, 2, 1};
    msf_set_bcd_a(a, 36, wdw, 3, wd);
    // 39..44 时 (20,10,8,4,2,1)
    const int hw[6] = {20, 10, 8, 4, 2, 1};
    msf_set_bcd_a(a, 39, hw, 6, enc.h);
    // 45..51 分 (40,20,10,8,4,2,1)
    const int miw[7] = {40, 20, 10, 8, 4, 2, 1};
    msf_set_bcd_a(a, 45, miw, 7, enc.mi);
    // 固定标记 52..59 = 01111110。
    a[52] = 0;
    a[53] = 1;
    a[54] = 1;
    a[55] = 1;
    a[56] = 1;
    a[57] = 1;
    a[58] = 1;
    a[59] = 0;
    if (corrupt_parity) {
        a[21] ^= 1; // 破坏年字段奇校验
    }
    int p1 = 0;
    for (int i = 17; i <= 24; i++) p1 ^= a[i];
    b[54] = (int8_t)(p1 ^ 1);
    int p2 = 0;
    for (int i = 25; i <= 35; i++) p2 ^= a[i];
    b[55] = (int8_t)(p2 ^ 1);
    int p3 = a[36] ^ a[37] ^ a[38];
    b[56] = (int8_t)(p3 ^ 1);
    int p4 = 0;
    for (int i = 39; i <= 51; i++) p4 ^= a[i];
    b[57] = (int8_t)(p4 ^ 1);
    b[53] = 0; // STW
    b[58] = dst ? 1 : 0;
}

static bool build_msf_wave(dt_t enc0, int frames, bool dst,
                           bool corrupt_parity, bool jitter, bool noise,
                           wave_t *out)
{
    sched_t s;
    sched_init(&s, WAVE_HIGH, WAVE_LOW);
    for (int f = 0; f < frames; f++) {
        dt_t enc = dt_add_sec(enc0, (int64_t)f * 60);
        int8_t a[60], b[60];
        msf_fill_bits(enc, dst, corrupt_parity, a, b);
        uint32_t base = (uint32_t)f * 60000U;
        // 第 0 秒：500 ms 关断分钟头。
        sched_add(&s, base, base + 500U + (uint32_t)jitter_ms(jitter));
        for (int sec = 1; sec < 60; sec++) {
            uint32_t st = base + (uint32_t)sec * 1000U;
            int j1 = jitter_ms(jitter);
            // 每秒前 100 ms 关断，之后 A 窗 100-200 ms，B 窗 200-300 ms。
            if (a[sec] == 0 && b[sec] == 0) {
                sched_add(&s, st, st + 100U + (uint32_t)j1);
            } else if (a[sec] == 1 && b[sec] == 0) {
                sched_add(&s, st, st + 200U + (uint32_t)j1);
            } else if (a[sec] == 1 && b[sec] == 1) {
                sched_add(&s, st, st + 300U + (uint32_t)j1);
            } else {
                sched_add(&s, st, st + 100U + (uint32_t)j1);
                sched_add(&s, st + 200U + (uint32_t)jitter_ms(jitter),
                          st + 300U + (uint32_t)jitter_ms(jitter));
            }
        }
    }
    uint32_t next = (uint32_t)frames * 60000U;
    sched_add(&s, next, next + 500U + (uint32_t)jitter_ms(jitter));
    uint32_t dur = next + 2000U;
    return make_wave(&s, dur + WAVE_PRE, noise, out);
}

// ---- 测试用例 ----------------------------------------------------------

static void test_dcf77(void)
{
    // CEST（UTC+2）正常双帧 + 抖动 + 噪声。
    dt_t enc0 = {2024, 7, 15, 14, 35, 0};
    wave_t w;
    CHECK(build_dcf77_wave(enc0, true, false, 2, -1, true, true, &w),
          "DCF77 波形生成");
    lf_time_decoder_t dec;
    lf_time_decoder_init(&dec, LF_TIME_STATION_DCF77, WAVE_T0);
    feed_wave(&dec, &w);
    free_wave(&w);
    lf_time_snapshot_t snap;
    lf_time_decoder_get_snapshot(&dec, &snap);
    dt_t exp_local = dt_add_sec(enc0, 60);
    int64_t exp_local_epoch = dt_epoch(exp_local);
    int64_t exp_utc = exp_local_epoch - 120 * 60;
    CHECK(snap.locked, "DCF77 CEST 双帧锁定");
    CHECK(snap.frames == 2U, "DCF77 frames=%u", snap.frames);
    CHECK(snap.errors == 0U, "DCF77 errors=%u", snap.errors);
    CHECK(snap.locked_local == exp_local_epoch, "DCF77 本地时间");
    CHECK(snap.locked_utc == exp_utc, "DCF77 UTC");
    CHECK(snap.locked_tz_offset_min == 120, "DCF77 CEST tz=%d", snap.locked_tz_offset_min);
    CHECK(snap.dst, "DCF77 CEST dst 标志");
    CHECK(iso_eq(snap.locked_utc, 120, false, "2024-07-15T12:36:00Z"),
          "DCF77 ISO UTC");
    CHECK(iso_eq(snap.locked_utc, 120, true, "2024-07-15T14:36:00+02:00"),
          "DCF77 ISO local");
    CHECK(snap.locked_at_ms == WAVE_T0 + WAVE_PRE + 120000U,
          "DCF77 locked_at_ms=%u", snap.locked_at_ms);
    CHECK(snap.state == LF_TIME_STATE_LOCKED, "DCF77 state locked");

    // CET（UTC+1）冬季边界。
    dt_t enc_w = {2024, 1, 15, 10, 20, 0};
    CHECK(build_dcf77_wave(enc_w, false, true, 2, -1, false, false, &w),
          "DCF77 CET 波形生成");
    lf_time_decoder_init(&dec, LF_TIME_STATION_DCF77, WAVE_T0);
    feed_wave(&dec, &w);
    free_wave(&w);
    lf_time_decoder_get_snapshot(&dec, &snap);
    exp_local = dt_add_sec(enc_w, 60);
    exp_local_epoch = dt_epoch(exp_local);
    CHECK(snap.locked && snap.locked_local == exp_local_epoch &&
          snap.locked_utc == exp_local_epoch - 60 * 60 &&
          snap.locked_tz_offset_min == 60 && !snap.dst,
          "DCF77 CET 冬季时间");

    // 翻转分钟 bit21 破坏偶校验 -> 拒收。
    CHECK(build_dcf77_wave(enc0, true, false, 2, 21, false, false, &w),
          "DCF77 坏帧波形生成");
    lf_time_decoder_init(&dec, LF_TIME_STATION_DCF77, WAVE_T0);
    feed_wave(&dec, &w);
    free_wave(&w);
    lf_time_decoder_get_snapshot(&dec, &snap);
    CHECK(!snap.locked && snap.frames == 0U && snap.errors == 2U,
          "DCF77 校验失败拒收 frames=%u errors=%u", snap.frames, snap.errors);
}

static void test_bpc(void)
{
    // 闰年 2 月 29 日下午（PM）双帧 + 抖动 + 噪声。
    dt_t s0 = {2024, 2, 29, 13, 45, 20};
    wave_t w;
    CHECK(build_bpc_wave(s0, 2, false, true, true, &w), "BPC 波形生成");
    lf_time_decoder_t dec;
    lf_time_decoder_init(&dec, LF_TIME_STATION_BPC, WAVE_T0);
    feed_wave(&dec, &w);
    free_wave(&w);
    lf_time_snapshot_t snap;
    lf_time_decoder_get_snapshot(&dec, &snap);
    dt_t exp_local = dt_add_sec(s0, 40);
    int64_t exp_local_epoch = dt_epoch(exp_local);
    CHECK(snap.locked, "BPC 双帧锁定");
    CHECK(snap.frames == 2U && snap.errors == 0U,
          "BPC frames=%u errors=%u", snap.frames, snap.errors);
    CHECK(snap.locked_local == exp_local_epoch, "BPC 本地时间");
    CHECK(snap.locked_utc == exp_local_epoch - 480 * 60, "BPC UTC");
    CHECK(snap.locked_tz_offset_min == 480, "BPC tz");
    CHECK(iso_eq(snap.locked_utc, 480, true, "2024-02-29T13:46:00+08:00"),
          "BPC ISO local");
    CHECK(iso_eq(snap.locked_utc, 480, false, "2024-02-29T05:46:00Z"),
          "BPC ISO UTC");
    CHECK(snap.locked_at_ms == WAVE_T0 + WAVE_PRE + 40000U,
          "BPC locked_at_ms=%u", snap.locked_at_ms);

    // 跨年/跨月/跨日：2024-12-31 23:59:40 -> 2025-01-01 00:00:20 CST。
    dt_t s1 = {2024, 12, 31, 23, 59, 40};
    CHECK(build_bpc_wave(s1, 2, false, false, false, &w), "BPC 跨年波形");
    lf_time_decoder_init(&dec, LF_TIME_STATION_BPC, WAVE_T0);
    feed_wave(&dec, &w);
    free_wave(&w);
    lf_time_decoder_get_snapshot(&dec, &snap);
    CHECK(snap.locked &&
          iso_eq(snap.locked_utc, 480, true, "2025-01-01T00:00:20+08:00") &&
          iso_eq(snap.locked_utc, 480, false, "2024-12-31T16:00:20Z"),
          "BPC 跨年边界");

    // P10 偶校验位翻转 -> 拒收。
    CHECK(build_bpc_wave(s0, 2, true, false, false, &w), "BPC 坏帧波形");
    lf_time_decoder_init(&dec, LF_TIME_STATION_BPC, WAVE_T0);
    feed_wave(&dec, &w);
    free_wave(&w);
    lf_time_decoder_get_snapshot(&dec, &snap);
    CHECK(!snap.locked && snap.frames == 0U && snap.errors == 2U,
          "BPC 校验拒收 frames=%u errors=%u", snap.frames, snap.errors);
}

static void test_wwvb(void)
{
    // 闰年 12 月 31 日 DOY366 + 跨年，双帧 + 抖动 + 噪声。
    dt_t enc0 = {2024, 12, 31, 23, 59, 0};
    wave_t w;
    CHECK(build_wwvb_wave(enc0, 3, 3, false, true, true, &w), "WWVB 波形生成");
    lf_time_decoder_t dec;
    lf_time_decoder_init(&dec, LF_TIME_STATION_WWVB, WAVE_T0);
    feed_wave(&dec, &w);
    free_wave(&w);
    lf_time_snapshot_t snap;
    lf_time_decoder_get_snapshot(&dec, &snap);
    dt_t exp = dt_add_sec(enc0, 180);
    int64_t exp_epoch = dt_epoch(exp);
    CHECK(snap.locked, "WWVB 双帧锁定");
    CHECK(snap.frames == 2U && snap.errors == 0U,
          "WWVB frames=%u errors=%u", snap.frames, snap.errors);
    CHECK(snap.locked_utc == exp_epoch && snap.locked_local == exp_epoch &&
          snap.locked_tz_offset_min == 0, "WWVB UTC=本地时间");
    CHECK(snap.dst, "WWVB DST 标志");
    CHECK(iso_eq(snap.locked_utc, 0, false, "2025-01-01T00:02:00Z"),
          "WWVB 跨年 ISO");
    CHECK(snap.locked_at_ms == WAVE_T0 + WAVE_PRE + 180000U,
          "WWVB locked_at_ms=%u", snap.locked_at_ms);

    // 破坏位置标记 9 -> 拒收。
    CHECK(build_wwvb_wave(enc0, 3, 0, true, false, false, &w), "WWVB 坏帧波形");
    lf_time_decoder_init(&dec, LF_TIME_STATION_WWVB, WAVE_T0);
    feed_wave(&dec, &w);
    free_wave(&w);
    lf_time_decoder_get_snapshot(&dec, &snap);
    CHECK(!snap.locked && snap.frames == 0U && snap.errors == 2U,
          "WWVB 标记损坏拒收 frames=%u errors=%u", snap.frames, snap.errors);
}

static void test_jjy(lf_time_station_t st, const char *label)
{
    dt_t enc0 = {2024, 2, 29, 9, 0, 0}; // 闰日 DOY60 JST
    wave_t w;
    CHECK(build_jjy_wave(enc0, 3, false, true, true, &w), "%s 波形生成", label);
    lf_time_decoder_t dec;
    lf_time_decoder_init(&dec, st, WAVE_T0);
    feed_wave(&dec, &w);
    free_wave(&w);
    lf_time_snapshot_t snap;
    lf_time_decoder_get_snapshot(&dec, &snap);
    dt_t exp_local = dt_add_sec(enc0, 180);
    int64_t exp_local_epoch = dt_epoch(exp_local);
    int64_t exp_utc = exp_local_epoch - 540 * 60;
    CHECK(snap.locked, "%s 双帧锁定", label);
    CHECK(snap.frames == 2U && snap.errors == 0U,
          "%s frames=%u errors=%u", label, snap.frames, snap.errors);
    CHECK(snap.locked_local == exp_local_epoch && snap.locked_utc == exp_utc &&
          snap.locked_tz_offset_min == 540, "%s UTC+9 时间", label);
    CHECK(iso_eq(snap.locked_utc, 540, true, "2024-02-29T09:03:00+09:00"),
          "%s ISO local", label);
    CHECK(iso_eq(snap.locked_utc, 540, false, "2024-02-29T00:03:00Z"),
          "%s ISO UTC", label);
    CHECK(snap.locked_at_ms == WAVE_T0 + WAVE_PRE + 180000U,
          "%s locked_at_ms=%u", label, snap.locked_at_ms);

    // 翻转分钟 bit1 破坏 PA2 -> 拒收。
    CHECK(build_jjy_wave(enc0, 3, true, false, false, &w), "%s 坏帧波形", label);
    lf_time_decoder_init(&dec, st, WAVE_T0);
    feed_wave(&dec, &w);
    free_wave(&w);
    lf_time_decoder_get_snapshot(&dec, &snap);
    CHECK(!snap.locked && snap.frames == 0U && snap.errors == 2U,
          "%s 校验拒收 frames=%u errors=%u", label, snap.frames, snap.errors);
}

static void test_msf(void)
{
    // BST（UTC+1）正常双帧 + 抖动 + 噪声。
    dt_t enc0 = {2024, 7, 15, 14, 35, 0};
    wave_t w;
    CHECK(build_msf_wave(enc0, 2, true, false, true, true, &w), "MSF 波形生成");
    lf_time_decoder_t dec;
    lf_time_decoder_init(&dec, LF_TIME_STATION_MSF, WAVE_T0);
    feed_wave(&dec, &w);
    free_wave(&w);
    lf_time_snapshot_t snap;
    lf_time_decoder_get_snapshot(&dec, &snap);
    dt_t exp_local = dt_add_sec(enc0, 60);
    int64_t exp_local_epoch = dt_epoch(exp_local);
    CHECK(snap.locked, "MSF BST 双帧锁定");
    CHECK(snap.frames == 2U && snap.errors == 0U,
          "MSF frames=%u errors=%u", snap.frames, snap.errors);
    CHECK(snap.locked_local == exp_local_epoch &&
          snap.locked_utc == exp_local_epoch - 3600 &&
          snap.locked_tz_offset_min == 60 && snap.dst, "MSF BST 时间");
    CHECK(iso_eq(snap.locked_utc, 60, true, "2024-07-15T14:36:00+01:00"),
          "MSF BST ISO local");
    CHECK(iso_eq(snap.locked_utc, 60, false, "2024-07-15T13:36:00Z"),
          "MSF BST ISO UTC");
    CHECK(snap.locked_at_ms == WAVE_T0 + WAVE_PRE + 120000U,
          "MSF locked_at_ms=%u", snap.locked_at_ms);

    // GMT（UTC+0）冬季。
    dt_t enc_w = {2024, 1, 15, 10, 20, 0};
    CHECK(build_msf_wave(enc_w, 2, false, false, false, false, &w), "MSF GMT 波形");
    lf_time_decoder_init(&dec, LF_TIME_STATION_MSF, WAVE_T0);
    feed_wave(&dec, &w);
    free_wave(&w);
    lf_time_decoder_get_snapshot(&dec, &snap);
    exp_local = dt_add_sec(enc_w, 60);
    exp_local_epoch = dt_epoch(exp_local);
    CHECK(snap.locked && snap.locked_local == exp_local_epoch &&
          snap.locked_utc == exp_local_epoch && snap.locked_tz_offset_min == 0 &&
          !snap.dst, "MSF GMT 冬季时间");

    // 破坏年字段 A21 奇校验 -> 拒收。
    CHECK(build_msf_wave(enc0, 2, true, true, false, false, &w), "MSF 坏帧波形");
    lf_time_decoder_init(&dec, LF_TIME_STATION_MSF, WAVE_T0);
    feed_wave(&dec, &w);
    free_wave(&w);
    lf_time_decoder_get_snapshot(&dec, &snap);
    CHECK(!snap.locked && snap.frames == 0U && snap.errors == 2U,
          "MSF 校验拒收 frames=%u errors=%u", snap.frames, snap.errors);
}

static void test_station_switch_reset(void)
{
    // 先喂 DCF77 半帧，切到 BPC 再喂完整双帧，不应把旧符号带入新台。
    dt_t dcf_enc = {2024, 7, 15, 14, 35, 0};
    wave_t w;
    CHECK(build_dcf77_wave(dcf_enc, true, false, 1, -1, false, false, &w),
          "切台前 DCF77 波形");
    lf_time_decoder_t dec;
    lf_time_decoder_init(&dec, LF_TIME_STATION_DCF77, WAVE_T0);
    // 只喂前 30 秒。
    size_t half = 30000U / 10U;
    if (half > w.count) {
        half = w.count;
    }
    for (size_t i = 0; i < half; i++) {
        lf_time_decoder_feed(&dec, w.samples[i], WAVE_T0 + (uint32_t)(i * 10U));
    }
    free_wave(&w);
    lf_time_snapshot_t snap;
    lf_time_decoder_get_snapshot(&dec, &snap);
    CHECK(!snap.locked && snap.station == LF_TIME_STATION_DCF77, "切台前未锁定");

    // 切台复位并喂 BPC 双帧。
    dt_t bpc_s0 = {2024, 2, 29, 13, 45, 20};
    CHECK(build_bpc_wave(bpc_s0, 2, false, false, false, &w), "切台后 BPC 波形");
    lf_time_decoder_init(&dec, LF_TIME_STATION_BPC, WAVE_T0);
    feed_wave(&dec, &w);
    free_wave(&w);
    lf_time_decoder_get_snapshot(&dec, &snap);
    CHECK(snap.station == LF_TIME_STATION_BPC && snap.locked &&
          snap.frames == 2U && snap.errors == 0U,
          "切台后 BPC 独立锁定 frames=%u errors=%u", snap.frames, snap.errors);
    CHECK(snap.locked_at_ms == WAVE_T0 + WAVE_PRE + 40000U,
          "切台后 locked_at_ms=%u", snap.locked_at_ms);
    CHECK(snap.locked_local == dt_epoch(dt_add_sec(bpc_s0, 40)),
          "切台后时间不串帧");
}

int main(void)
{
    test_dcf77();
    test_bpc();
    test_wwvb();
    test_jjy(LF_TIME_STATION_JJY40, "JJY-40");
    test_jjy(LF_TIME_STATION_JJY60, "JJY-60");
    test_msf();
    test_station_switch_reset();

    // 元数据/ISO 辅助。
    CHECK(strcmp(lf_time_station_name(LF_TIME_STATION_BPC), "bpc") == 0, "站名映射");
    CHECK(lf_time_station_freq_hz(LF_TIME_STATION_BPC) == 68500U, "BPC 标称频率");
    CHECK(lf_time_station_freq_hz(LF_TIME_STATION_DCF77) == 77500U, "DCF 标称频率");
    CHECK(lf_time_station_freq_hz(LF_TIME_STATION_WWVB) == 60000U, "WWVB 标称频率");
    CHECK(lf_time_station_freq_hz(LF_TIME_STATION_MSF) == 60000U, "MSF 标称频率");
    CHECK(lf_time_station_freq_hz(LF_TIME_STATION_JJY40) == 40000U, "JJY40 标称频率");
    CHECK(lf_time_station_freq_hz(LF_TIME_STATION_JJY60) == 60000U, "JJY60 标称频率");
    lf_time_station_t st = LF_TIME_STATION_OFF;
    CHECK(lf_time_station_from_name("msf", &st) && st == LF_TIME_STATION_MSF,
          "站名解析");

    printf("lf_time_decoder tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
