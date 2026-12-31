/* Host unit test for DXChat L15 live I/Q capture engine and spectrum/waterfall DSP. */
#include "iq_spectrum.h"
#include "tef6686_live_iq.h"

#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int s_allocs;
static int s_frees;

static void *tracked_alloc(uint32_t size)
{
    s_allocs++;
    return calloc(1, size);
}

static void tracked_free(void *ptr)
{
    if (ptr) {
        s_frees++;
        free(ptr);
    }
}

/* ---- Spectrum & waterfall tests ---- */

static void test_fft_and_spectrum_peak(void)
{
    float re[IQ_SPEC_DETAIL_BINS];
    float im[IQ_SPEC_DETAIL_BINS];
    uint8_t bins[IQ_SPEC_DETAIL_BINS];
    uint8_t bins_inv[IQ_SPEC_DETAIL_BINS];
    int16_t iq[2U * IQ_SPEC_FFT_N];
    memset(iq, 0, sizeof(iq));

    /* Half-block complex tone at k = +16 cycles over 128 samples (~+5.08 kHz @ 40.625 kHz). */
    const int tone_cycles = 16;
    for (int i = 0; i < 128; i++) {
        double phase = 2.0 * M_PI * (double)tone_cycles * (double)i / 128.0;
        iq[i * 2] = (int16_t)llround(12000.0 * cos(phase));
        iq[i * 2 + 1] = (int16_t)llround(12000.0 * sin(phase));
    }

    iq_spectrum_compute_detail(re, im, iq, false, true, bins);
    iq_spectrum_compute_detail(re, im, iq, true, true, bins_inv);

    int peak = 0, peak_inv = 0;
    for (int i = 1; i < (int)IQ_SPEC_DETAIL_BINS; i++) {
        if (bins[i] > bins[peak]) peak = i;
        if (bins_inv[i] > bins_inv[peak_inv]) peak_inv = i;
    }

    /* With 4x zero-padding, bin 256 is DC and +16 cycles maps near 256 + 64 = 320. */
    assert(peak >= 318 && peak <= 322);
    /* Inverted spectrum mirrors the tone to the opposite sideband near 256 - 64 = 192. */
    assert(peak_inv >= 190 && peak_inv <= 194);
    assert(bins[peak] > 180);

    /* Zero input must stay finite and >= 1. */
    memset(iq, 0, sizeof(iq));
    iq_spectrum_compute_detail(re, im, iq, false, true, bins);
    for (int i = 0; i < (int)IQ_SPEC_DETAIL_BINS; i++) {
        assert(bins[i] >= 1);
    }
    printf("PASS: test_fft_and_spectrum_peak (peak=%d, inv=%d)\n", peak, peak_inv);
}

static void test_scope_history_pan_zoom_themes(void)
{
    s_allocs = 0;
    s_frees = 0;
    iq_scope_t *scope = (iq_scope_t *)calloc(1, sizeof(iq_scope_t));
    assert(scope != NULL);
    assert(iq_scope_init(scope, tracked_alloc, tracked_free));
    assert(s_allocs == (int)IQ_SCOPE_PAGES);

    iq_spectrum_block_t blk;
    memset(&blk, 0, sizeof(blk));
    blk.center_hz = 7050000;
    blk.dial_hz = 7050000;
    blk.twice_rate = 81250U;
    blk.inverted = true;
    blk.half_block = true;
    for (int i = 0; i < 128; i++) {
        double p1 = 2.0 * M_PI * 10.0 * (double)i / 128.0;
        double p2 = -2.0 * M_PI * 10.0 * (double)i / 128.0;
        blk.iq[i * 2] = (int16_t)llround(9000.0 * (cos(p1) + 0.5 * cos(p2)));
        blk.iq[i * 2 + 1] = (int16_t)llround(9000.0 * (sin(p1) + 0.5 * sin(p2)));
    }

    iq_scope_set_zoom(scope, 0U);
    iq_scope_style(scope, 1, 0, 6000);
    assert(iq_scope_span_hz(scope) == 40000);
    assert(iq_scope_push(scope, &blk));
    assert(scope->count == 1);

    /* Retuning slightly inside span keeps waterfall history and shifts cursor cleanly. */
    assert(iq_scope_pan_to(scope, 7054000));
    int cursor_mid = iq_scope_cursor_px(scope);
    assert(cursor_mid > 150 && cursor_mid < 220);

    blk.center_hz = 7054000;
    blk.dial_hz = 7054000;
    assert(iq_scope_push(scope, &blk));
    assert(scope->count == 2);

    /* Dial outside +-20 kHz of center must be rejected. */
    iq_spectrum_block_t bad = blk;
    bad.dial_hz = blk.center_hz + 25000;
    assert(!iq_scope_push(scope, &bad));

    /* Zoom levels 0..3 -> 40k/20k/10k/5k. */
    static const int expected_span[4] = { 40000, 20000, 10000, 5000 };
    for (unsigned z = 0; z < 4U; z++) {
        iq_scope_set_zoom(scope, z);
        assert(iq_scope_span_hz(scope) == expected_span[z]);
    }
    iq_scope_set_zoom(scope, 0U);

    /* Row color indices must remain within 4-bit bounds (0..15). */
    for (int i = 0; i < (int)IQ_SCOPE_POINTS; i++) {
        int code = iq_scope_row_code(scope, 0, i);
        assert(code >= 0 && code <= 15);
    }

    /* Themes produce distinct RGB565 waterfall rows. */
    uint16_t row0[IQ_SCOPE_WIDTH], row1[IQ_SCOPE_WIDTH], row2[IQ_SCOPE_WIDTH];
    iq_scope_style(scope, 0, 0, 6000);
    iq_scope_render_waterfall_row(scope, row0, 0, 0x0000U);
    iq_scope_style(scope, 1, 0, 6000);
    iq_scope_render_waterfall_row(scope, row1, 0, 0x0000U);
    iq_scope_style(scope, 2, 0, 6000);
    iq_scope_render_waterfall_row(scope, row2, 0, 0x0000U);
    assert(memcmp(row0, row1, sizeof(row0)) != 0);
    assert(memcmp(row1, row2, sizeof(row1)) != 0);

    /* Zero-input block below noise floor must report negative peak SNR (not clamped to 0.0 dB). */
    iq_spectrum_block_t silent;
    memset(&silent, 0, sizeof(silent));
    silent.center_hz = 7100000;
    silent.dial_hz = 7100000;
    silent.twice_rate = 81250U;
    silent.half_block = true;
    iq_scope_set_zoom(scope, 0U);
    assert(iq_scope_push(scope, &silent));
    assert(scope->peak_snr_db < 0.0f);

    /* Ensure view_start_hz stays centered and consistent across zooms. */
    iq_scope_set_zoom(scope, 0U);
    assert(iq_scope_view_start_hz(scope) == 7100000 - 20000);

    iq_scope_deinit(scope, tracked_free);
    assert(s_frees == (int)IQ_SCOPE_PAGES);
    free(scope);
    printf("PASS: test_scope_history_pan_zoom_themes\n");
}

/* ---- Mock TEF6686 DSP RAM for tef6686_live_iq tests ---- */

typedef struct {
    uint16_t mem[0x2000];
    uint32_t now_us;
    uint16_t ring_base_i;
    uint16_t ring_base_q;
    uint16_t ring_i_cell;
    uint16_t ring_q_cell;
    uint16_t speed_word;
    bool v205;
    bool corrupt_burst;
    bool corrupt_guard;
    bool constant_iq;
    bool sim_ring_running;
    uint32_t read_four_calls;
} mock_dsp_t;

static void mock_advance_us(mock_dsp_t *m, uint32_t us)
{
    m->now_us += us;
    if (m->sim_ring_running && m->ring_i_cell && m->ring_q_cell) {
        const uint32_t ticks = (m->speed_word == 0x4B00U) ? 27U : 26U;
        uint32_t step = (m->now_us * ticks / 640U) & 0x0FU;
        m->mem[m->ring_i_cell] = (uint16_t)(m->ring_base_i | step);
        m->mem[m->ring_q_cell] = (uint16_t)(m->ring_base_q | step);
    }
}

static bool mock_read_mem(void *ctx, uint16_t addr, uint16_t *out)
{
    mock_dsp_t *m = (mock_dsp_t *)ctx;
    if (addr >= 0x2000U) return false;
    *out = m->mem[addr];
    return true;
}

static void mock_fill_iq_pattern(mock_dsp_t *m, uint16_t pairs)
{
    for (uint16_t i = 0; i < pairs; i++) {
        uint16_t addr = (uint16_t)(0x1EF0U + i * 2U);
        if (m->constant_iq) {
            m->mem[addr] = 0x1111U;
            m->mem[addr + 1] = 0x2222U;
        } else {
            double p = 2.0 * M_PI * 8.0 * (double)i / 128.0;
            m->mem[addr] = (uint16_t)(int16_t)llround(8000.0 * cos(p));
            m->mem[addr + 1] = (uint16_t)(int16_t)llround(8000.0 * sin(p));
        }
    }
    m->mem[0x1EE2U] = (uint16_t)(0x1EF0U + 2U);
    m->mem[0x1EE4U] = 0U;
    if (m->corrupt_guard) {
        m->mem[0x1EEFU] = 0x0000U;
    }
}

static bool mock_write_mem(void *ctx, uint16_t addr, uint16_t val)
{
    mock_dsp_t *m = (mock_dsp_t *)ctx;
    if (addr >= 0x2000U) return false;
    m->mem[addr] = val;
    if (addr == 0x1EE4U && val > 0U && val <= 128U) {
        /* Simulate immediate completion for 2-pair trial or normal write. */
        if (val == 2U) {
            mock_fill_iq_pattern(m, 2U);
        }
    }
    return true;
}

static bool mock_write_mem_fast(void *ctx, uint16_t addr, uint16_t val)
{
    mock_dsp_t *m = (mock_dsp_t *)ctx;
    if (addr >= 0x2000U) return false;
    m->mem[addr] = val;
    return true;
}

static bool mock_read_four(void *ctx, uint16_t addr, int16_t out[4], bool v205)
{
    mock_dsp_t *m = (mock_dsp_t *)ctx;
    m->read_four_calls++;
    if (v205 != m->v205 || addr + 3U >= 0x2000U) return false;
    for (int i = 0; i < 4; i++) {
        out[i] = (int16_t)(m->corrupt_burst ? 0xBEEFU : m->mem[addr + i]);
    }
    return true;
}

static void mock_delay_ms(void *ctx, uint32_t ms)
{
    mock_dsp_t *m = (mock_dsp_t *)ctx;
    mock_advance_us(m, ms * 1000U);
    if (m->mem[0x1EE4U] > 0U) {
        mock_fill_iq_pattern(m, m->mem[0x1EE4U]);
    }
}

static void mock_delay_us(void *ctx, uint32_t us)
{
    mock_dsp_t *m = (mock_dsp_t *)ctx;
    mock_advance_us(m, us);
    /* During verify_rate_v205(), 1500 us leaves ~63 samples remaining. */
    if (us == 1500U && m->mem[0x1EE4U] == 128U) {
        m->mem[0x1EE4U] = 66U;
    }
}

static uint32_t mock_now_ms(void *ctx)
{
    return ((mock_dsp_t *)ctx)->now_us / 1000U;
}

static uint32_t mock_now_us(void *ctx)
{
    return ((mock_dsp_t *)ctx)->now_us;
}

static tef_live_iq_ops_t make_ops(mock_dsp_t *m)
{
    tef_live_iq_ops_t ops = {
        .ctx = m,
        .read_mem = mock_read_mem,
        .write_mem = mock_write_mem,
        .write_mem_fast = mock_write_mem_fast,
        .read_four = mock_read_four,
        .delay_ms = mock_delay_ms,
        .delay_us = mock_delay_us,
        .now_ms = mock_now_ms,
        .now_us = mock_now_us,
    };
    return ops;
}

static void setup_v205_rings(mock_dsp_t *m, uint16_t s_hint)
{
    const uint16_t p = (uint16_t)(s_hint + 0x13U);
    const uint16_t ibase = 0x2230U;
    const uint16_t qbase = (uint16_t)(ibase + 0x80U);
    static const int8_t offset[] = { -6, -4, -3, -2, -1, 11 };
    static const uint8_t delta[] = { 0x30, 0x20, 0x30, 0x10, 0x20, 0 };

    m->mem[0x0529U] = s_hint;
    m->mem[0x053CU] = 0x0000U;
    for (size_t i = 0; i < sizeof(offset); i++) {
        m->mem[(uint16_t)((int32_t)p + offset[i])] = (uint16_t)(ibase - delta[i]);
        m->mem[(uint16_t)((int32_t)(p + 8U) + offset[i])] = (uint16_t)(qbase - delta[i]);
    }
    m->mem[p] = ibase;
    m->mem[p + 8U] = qbase;
    m->ring_base_i = ibase;
    m->ring_base_q = qbase;
    m->ring_i_cell = p;
    m->ring_q_cell = (uint16_t)(p + 8U);
    m->sim_ring_running = true;
}

static void test_live_iq_v102_am_and_nfm(void)
{
    mock_dsp_t m;
    memset(&m, 0, sizeof(m));
    m.v205 = false;
    m.speed_word = 0x4839U;
    m.mem[0x0BF8U] = 0x4839U;
    m.mem[0x0EA0U + 36U] = 0x3FFFU;
    m.mem[0x0EA0U + 33U] = 0x3FFFU;
    m.mem[0x0566U] = 0x2234U;
    m.mem[0x056EU] = 0x22B4U;

    tef_live_iq_ops_t ops = make_ops(&m);
    tef_live_iq_ctx_t ctx;
    tef_live_iq_init(&ctx);

    assert(tef_live_iq_begin(&ctx, &ops, 102U, 5U, false, false));
    assert(ctx.armed && !ctx.failed);
    assert(m.mem[0x0EA0U + 36U] == 0x4215U);

    tef_live_iq_raw_t raw;
    assert(tef_live_iq_poll(&ctx, &ops, 5U, 7050000, true, &raw));
    assert(raw.twice_rate == 81250U);
    assert(raw.inverted == true);
    assert(ctx.frames == 1U);
    assert(m.read_four_calls == 64U);

    /* Constant IQ returns false without disarming. */
    m.constant_iq = true;
    assert(!tef_live_iq_poll(&ctx, &ops, 5U, 7050000, true, &raw));
    assert(ctx.last_error == 12 && !ctx.failed && ctx.armed);

    /* Patch generation mismatch must disarm cleanly and restore slot. */
    m.constant_iq = false;
    assert(!tef_live_iq_poll(&ctx, &ops, 6U, 7050000, true, &raw));
    assert(ctx.last_error == 7 && ctx.failed && !ctx.armed);

    /* NFM uses slot 33. */
    tef_live_iq_init(&ctx);
    m.corrupt_guard = false;
    m.mem[0x0EA0U + 33U] = 0x3FFFU;
    assert(tef_live_iq_begin(&ctx, &ops, 102U, 6U, true, false));
    assert(m.mem[0x0EA0U + 33U] == 0x4215U);
    tef_live_iq_end(&ctx, &ops, 6U);
    assert(m.mem[0x0EA0U + 33U] == 0x3FFFU);
    printf("PASS: test_live_iq_v102_am_and_nfm\n");
}

static void test_live_iq_v205_ssb_and_fault_rollback(void)
{
    mock_dsp_t m;
    memset(&m, 0, sizeof(m));
    m.v205 = true;
    m.speed_word = 0x4B00U;
    m.mem[0x0CA6U] = 0x4B00U;
    m.mem[0x0EA0U + 49U] = 0xDFFFU;
    m.mem[0x0ECEU] = 0x824BU; /* SSB gain hook present before begin */
    m.mem[0x1923U] = 0x1234U; /* Original FA 81 vector */
    setup_v205_rings(&m, 0x056CU);

    tef_live_iq_ops_t ops = make_ops(&m);
    tef_live_iq_ctx_t ctx;
    tef_live_iq_init(&ctx);

    assert(tef_live_iq_begin(&ctx, &ops, 205U, 10U, false, true));
    assert(ctx.armed && !ctx.failed);
    assert(m.mem[0x0ECEU] == 0xDFFFU); /* gain205 paused during capture */
    assert(m.mem[0x1923U] == 0x63A7U); /* burst reader vector installed */
    assert(m.mem[0x1EDEU] == 0x057FU);
    assert(m.mem[0x1EDFU] == 0x0587U);

    tef_live_iq_raw_t raw;
    assert(tef_live_iq_poll(&ctx, &ops, 10U, 14200000, true, &raw));
    assert(raw.twice_rate == 84375U);
    assert(raw.inverted == true);

    tef_live_iq_end(&ctx, &ops, 10U);
    assert(m.mem[0x0EA0U + 49U] == 0xDFFFU);
    assert(m.mem[0x0ECEU] == 0x824BU);
    assert(m.mem[0x1923U] == 0x1234U);

    /* Burst readback corruption must fail cleanly and restore vector205. */
    m.corrupt_burst = true;
    tef_live_iq_init(&ctx);
    assert(!tef_live_iq_begin(&ctx, &ops, 205U, 11U, false, true));
    assert(ctx.last_error == 17);
    assert(m.mem[0x1923U] == 0x1234U);
    assert(m.mem[0x0ECEU] == 0x824BU);

    /* Guard sentinel corruption during poll disarms slot and restores state. */
    m.corrupt_burst = false;
    tef_live_iq_init(&ctx);
    assert(tef_live_iq_begin(&ctx, &ops, 205U, 12U, false, true));
    m.corrupt_guard = true;
    assert(!tef_live_iq_poll(&ctx, &ops, 12U, 7050000, true, &raw));
    assert(ctx.last_error == 10 && ctx.failed);
    assert(m.mem[0x0EA0U + 49U] == 0xDFFFU);
    assert(m.mem[0x0ECEU] == 0x824BU);
    assert(m.mem[0x1923U] == 0x1234U);

    /* View-start helper must center around dial+bias, never use origin as left edge. */
    iq_scope_t scope;
    assert(iq_scope_init(&scope, NULL, NULL));
    iq_spectrum_block_t blk;
    memset(&blk, 0, sizeof(blk));
    blk.center_hz = 7050000;
    blk.dial_hz = 7050000;
    blk.twice_rate = 81250U;
    blk.half_block = true;
    assert(iq_scope_push(&scope, &blk));
    assert(scope.origin == 7050000);
    assert(iq_scope_view_start_hz(&scope) == 7030000);
    iq_scope_set_zoom(&scope, 1U);
    assert(iq_scope_view_start_hz(&scope) == 7040000);
    iq_scope_deinit(&scope, NULL);

    /* Invalid FFT inputs must return safely without crashing. */
    iq_fft_complex(NULL, NULL, 16);
    float tmp_re[6] = {0}, tmp_im[6] = {0};
    iq_fft_complex(tmp_re, tmp_im, 6);

    printf("PASS: test_live_iq_v205_ssb_and_fault_rollback\n");
}

int main(void)
{
    test_fft_and_spectrum_peak();
    test_scope_history_pan_zoom_themes();
    test_live_iq_v102_am_and_nfm();
    test_live_iq_v205_ssb_and_fault_rollback();
    printf("ALL LIVE IQ TESTS PASSED\n");
    return 0;
}
