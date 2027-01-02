/* Host unit test for DXChat L15 DSP Ring IQ capture engine and spectrum/waterfall DSP. */
#include "iq_spectrum.h"
#include "tef6686_dsp_ring_iq.h"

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

/* ---- Mock TEF6686 DSP RAM for tef6686_dsp_ring_iq tests ---- */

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
    bool corrupt_wide_burst;
    bool corrupt_guard;
    bool constant_iq;
    bool sim_ring_running;
    bool capture_pending;
    bool never_complete;
    uint32_t capture_start_us;
    uint32_t read_calls;
    uint32_t fail_read_call;
    uint16_t read_addrs[128];
    uint16_t read_words_hist[128];
    uint32_t lock_calls;
    uint32_t unlock_calls;
    uint32_t delay_ms_calls;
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
    m->capture_pending = false;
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
    if (addr == 0x1EE4U && val == 128U) {
        m->capture_pending = true;
        m->capture_start_us = m->now_us;
    }
    return true;
}

static bool mock_read_burst(void *ctx, uint16_t addr, int16_t *out,
                            uint16_t words, bool v205)
{
    mock_dsp_t *m = (mock_dsp_t *)ctx;
    const uint32_t idx = m->read_calls;
    if (idx < 128U) {
        m->read_addrs[idx] = addr;
        m->read_words_hist[idx] = words;
    }
    m->read_calls++;
    if (m->fail_read_call != 0U && m->read_calls == m->fail_read_call) {
        return false;
    }
    if (v205 != m->v205 || words == 0U || words > 16U ||
        addr + words - 1U >= 0x2000U) {
        return false;
    }
    for (uint16_t i = 0; i < words; i++) {
        if (m->corrupt_burst) {
            out[i] = (int16_t)0xBEEFU;
        } else if (m->corrupt_wide_burst && words > 4U && i >= 4U) {
            out[i] = (int16_t)0xDEADU;
        } else {
            out[i] = (int16_t)m->mem[addr + i];
        }
    }
    return true;
}

static void mock_lock(void *ctx)
{
    ((mock_dsp_t *)ctx)->lock_calls++;
}

static void mock_unlock(void *ctx)
{
    ((mock_dsp_t *)ctx)->unlock_calls++;
}

static void mock_delay_ms(void *ctx, uint32_t ms)
{
    mock_dsp_t *m = (mock_dsp_t *)ctx;
    m->delay_ms_calls++;
    mock_advance_us(m, ms * 1000U);
    if (m->mem[0x1EE4U] > 0U) {
        uint16_t pairs = m->mem[0x1EE4U];
        mock_fill_iq_pattern(m, pairs);
    }
    m->capture_pending = false;
}

static void mock_delay_us(void *ctx, uint32_t us)
{
    mock_dsp_t *m = (mock_dsp_t *)ctx;
    mock_advance_us(m, us);
    /* During verify_rate_v205(), 1500 us leaves ~63 samples remaining. */
    if (us == 1500U && m->mem[0x1EE4U] == 128U) {
        m->mem[0x1EE4U] = 66U;
    }
    /* Emulate the ~3.15 ms DSP capture window for the poll loop. */
    if (m->capture_pending && !m->never_complete &&
        (uint32_t)(m->now_us - m->capture_start_us) >= 3150U) {
        mock_fill_iq_pattern(m, TEF_DSP_RING_IQ_PAIRS);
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

static tef_dsp_ring_iq_ops_t make_ops(mock_dsp_t *m)
{
    tef_dsp_ring_iq_ops_t ops = {
        .ctx = m,
        .read_mem = mock_read_mem,
        .write_mem = mock_write_mem,
        .write_mem_fast = mock_write_mem_fast,
        .read_burst = mock_read_burst,
        .burst_words = 0U,
        .delay_ms = mock_delay_ms,
        .delay_us = mock_delay_us,
        .now_ms = mock_now_ms,
        .now_us = mock_now_us,
        .lock = mock_lock,
        .unlock = mock_unlock,
    };
    return ops;
}

static void setup_v102_mock(mock_dsp_t *m)
{
    memset(m, 0, sizeof(*m));
    m->v205 = false;
    m->speed_word = 0x4839U;
    m->mem[0x0BF8U] = 0x4839U;
    m->mem[0x0EA0U + 36U] = 0x3FFFU;
    m->mem[0x0EA0U + 33U] = 0x3FFFU;
    m->mem[0x0566U] = 0x2234U;
    m->mem[0x056EU] = 0x22B4U;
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

static void test_dsp_ring_iq_v102_am_and_nfm(void)
{
    mock_dsp_t m;
    setup_v102_mock(&m);

    tef_dsp_ring_iq_ops_t ops = make_ops(&m);
    tef_dsp_ring_iq_ctx_t ctx;
    tef_dsp_ring_iq_init(&ctx);

    assert(tef_dsp_ring_iq_begin(&ctx, &ops, 102U, 5U, false, false));
    assert(ctx.armed && !ctx.failed);
    assert(m.mem[0x0EA0U + 36U] == 0x4215U);

    tef_dsp_ring_iq_raw_t raw;
    m.lock_calls = 0U;
    m.unlock_calls = 0U;
    m.delay_ms_calls = 0U;
    uint32_t poll_start_us = m.now_us;
    assert(tef_dsp_ring_iq_poll(&ctx, &ops, 5U, 7050000, true, &raw));
    assert(raw.twice_rate == 81250U);
    assert(raw.inverted == true);
    assert(ctx.frames == 1U);
    assert(m.read_calls == 64U);
    assert(m.lock_calls == (64U + TEF_DSP_RING_IQ_READ_BATCH - 1U) / TEF_DSP_RING_IQ_READ_BATCH);
    assert(m.unlock_calls == m.lock_calls);
    assert(m.delay_ms_calls == 0U); /* poll no longer uses blind ms sleeps */
    assert(m.now_us - poll_start_us >= 3000U && m.now_us - poll_start_us <= 4000U);

    /* Constant IQ returns false without disarming. */
    m.constant_iq = true;
    assert(!tef_dsp_ring_iq_poll(&ctx, &ops, 5U, 7050000, true, &raw));
    assert(ctx.last_error == 12 && !ctx.failed && ctx.armed);

    /* Patch generation mismatch must disarm cleanly and restore slot. */
    m.constant_iq = false;
    assert(!tef_dsp_ring_iq_poll(&ctx, &ops, 6U, 7050000, true, &raw));
    assert(ctx.last_error == 7 && ctx.failed && !ctx.armed);

    /* NFM uses slot 33. */
    tef_dsp_ring_iq_init(&ctx);
    m.corrupt_guard = false;
    m.mem[0x0EA0U + 33U] = 0x3FFFU;
    assert(tef_dsp_ring_iq_begin(&ctx, &ops, 102U, 6U, true, false));
    assert(m.mem[0x0EA0U + 33U] == 0x4215U);
    tef_dsp_ring_iq_end(&ctx, &ops, 6U);
    assert(m.mem[0x0EA0U + 33U] == 0x3FFFU);
    printf("PASS: test_dsp_ring_iq_v102_am_and_nfm\n");
}

static void test_dsp_ring_iq_v205_ssb_and_fault_rollback(void)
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

    tef_dsp_ring_iq_ops_t ops = make_ops(&m);
    tef_dsp_ring_iq_ctx_t ctx;
    tef_dsp_ring_iq_init(&ctx);

    assert(tef_dsp_ring_iq_begin(&ctx, &ops, 205U, 10U, false, true));
    assert(ctx.armed && !ctx.failed);
    assert(m.mem[0x0ECEU] == 0xDFFFU); /* gain205 paused during capture */
    assert(m.mem[0x1923U] == 0x63A7U); /* burst reader vector installed */
    assert(m.mem[0x1EDEU] == 0x057FU);
    assert(m.mem[0x1EDFU] == 0x0587U);

    tef_dsp_ring_iq_raw_t raw;
    assert(tef_dsp_ring_iq_poll(&ctx, &ops, 10U, 14200000, true, &raw));
    assert(raw.twice_rate == 84375U);
    assert(raw.inverted == true);

    tef_dsp_ring_iq_end(&ctx, &ops, 10U);
    assert(m.mem[0x0EA0U + 49U] == 0xDFFFU);
    assert(m.mem[0x0ECEU] == 0x824BU);
    assert(m.mem[0x1923U] == 0x1234U);

    /* Burst readback corruption must fail cleanly and restore vector205. */
    m.corrupt_burst = true;
    tef_dsp_ring_iq_init(&ctx);
    assert(!tef_dsp_ring_iq_begin(&ctx, &ops, 205U, 11U, false, true));
    assert(ctx.last_error == 17);
    assert(m.mem[0x1923U] == 0x1234U);
    assert(m.mem[0x0ECEU] == 0x824BU);

    /* Guard sentinel corruption during poll disarms slot and restores state. */
    m.corrupt_burst = false;
    tef_dsp_ring_iq_init(&ctx);
    assert(tef_dsp_ring_iq_begin(&ctx, &ops, 205U, 12U, false, true));
    m.corrupt_guard = true;
    assert(!tef_dsp_ring_iq_poll(&ctx, &ops, 12U, 7050000, true, &raw));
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

    printf("PASS: test_dsp_ring_iq_v205_ssb_and_fault_rollback\n");
}

static void test_dsp_ring_iq_sampled_verify_detects_fault(void)
{
    mock_dsp_t m;
    setup_v102_mock(&m);
    tef_dsp_ring_iq_ops_t ops = make_ops(&m);
    tef_dsp_ring_iq_ctx_t ctx;
    tef_dsp_ring_iq_raw_t raw;

    /* Slot corruption is detected on the next sampled verification block. */
    tef_dsp_ring_iq_init(&ctx);
    assert(tef_dsp_ring_iq_begin(&ctx, &ops, 102U, 20U, false, false));
    assert(tef_dsp_ring_iq_poll(&ctx, &ops, 20U, 7050000, true, &raw));
    m.mem[0x0EA0U + 36U] = 0x3FFFU;
    uint32_t blocks = 0U;
    bool failed = false;
    for (uint32_t i = 0U; i < TEF_DSP_RING_IQ_VERIFY_PERIOD + 2U; i++) {
        blocks++;
        if (!tef_dsp_ring_iq_poll(&ctx, &ops, 20U, 7050000, true, &raw)) {
            failed = true;
            break;
        }
    }
    assert(failed && ctx.last_error == 9 && ctx.failed && !ctx.armed);
    assert(blocks <= TEF_DSP_RING_IQ_VERIFY_PERIOD + 1U);

    /* Guard corruption is detected by the sampled capture_complete() check. */
    tef_dsp_ring_iq_init(&ctx);
    assert(tef_dsp_ring_iq_begin(&ctx, &ops, 102U, 21U, false, false));
    assert(tef_dsp_ring_iq_poll(&ctx, &ops, 21U, 7050000, true, &raw));
    m.corrupt_guard = true;
    m.mem[0x1EEFU] = 0x0000U;
    blocks = 0U;
    failed = false;
    for (uint32_t i = 0U; i < TEF_DSP_RING_IQ_VERIFY_PERIOD + 2U; i++) {
        blocks++;
        if (!tef_dsp_ring_iq_poll(&ctx, &ops, 21U, 7050000, true, &raw)) {
            failed = true;
            break;
        }
    }
    assert(failed && ctx.last_error == 10 && ctx.failed && !ctx.armed);
    assert(blocks <= TEF_DSP_RING_IQ_VERIFY_PERIOD + 1U);
    m.corrupt_guard = false;
    printf("PASS: test_dsp_ring_iq_sampled_verify_detects_fault\n");
}

static void test_dsp_ring_iq_capture_timeout_fault(void)
{
    mock_dsp_t m;
    setup_v102_mock(&m);
    tef_dsp_ring_iq_ops_t ops = make_ops(&m);
    tef_dsp_ring_iq_ctx_t ctx;
    tef_dsp_ring_iq_init(&ctx);
    assert(tef_dsp_ring_iq_begin(&ctx, &ops, 102U, 40U, false, false));

    tef_dsp_ring_iq_raw_t raw;
    m.never_complete = true;
    assert(!tef_dsp_ring_iq_poll(&ctx, &ops, 40U, 7050000, true, &raw));
    assert(ctx.last_error == 10 && ctx.failed && !ctx.armed);
    assert(m.mem[0x0EA0U + 36U] == 0x3FFFU);
    printf("PASS: test_dsp_ring_iq_capture_timeout_fault\n");
}

static void test_dsp_ring_iq_lock_release_on_read_failure(void)
{
    mock_dsp_t m;
    setup_v102_mock(&m);
    tef_dsp_ring_iq_ops_t ops = make_ops(&m);
    tef_dsp_ring_iq_ctx_t ctx;
    tef_dsp_ring_iq_init(&ctx);
    assert(tef_dsp_ring_iq_begin(&ctx, &ops, 102U, 30U, false, false));

    tef_dsp_ring_iq_raw_t raw;
    m.read_calls = 0U;
    m.fail_read_call = 20U;
    m.lock_calls = 0U;
    m.unlock_calls = 0U;
    assert(!tef_dsp_ring_iq_poll(&ctx, &ops, 30U, 7050000, true, &raw));
    assert(ctx.last_error == 11 && ctx.failed && !ctx.armed);
    assert(m.lock_calls == 2U && m.unlock_calls == 2U);
    printf("PASS: test_dsp_ring_iq_lock_release_on_read_failure\n");
}

static void test_dsp_ring_iq_burst_words_4_8_16(void)
{
    tef_dsp_ring_iq_raw_t baseline;
    memset(&baseline, 0, sizeof(baseline));

    for (uint16_t burst = 4U; burst <= 16U; burst = (uint16_t)(burst * 2U)) {
        mock_dsp_t m;
        setup_v102_mock(&m);
        tef_dsp_ring_iq_ops_t ops = make_ops(&m);
        ops.burst_words = burst;
        tef_dsp_ring_iq_ctx_t ctx;
        tef_dsp_ring_iq_init(&ctx);
        assert(tef_dsp_ring_iq_begin(&ctx, &ops, 102U, (uint32_t)(60U + burst),
                                     false, false));

        tef_dsp_ring_iq_raw_t raw;
        memset(&raw, 0, sizeof(raw));
        m.read_calls = 0U;
        m.lock_calls = 0U;
        m.unlock_calls = 0U;
        assert(tef_dsp_ring_iq_poll(&ctx, &ops, (uint32_t)(60U + burst),
                                    7050000, true, &raw));

        uint32_t main_calls = 0U;
        uint32_t ref_calls = 0U;
        uint16_t expected_addr = 0x1EF0U;
        for (uint32_t i = 0U; i < m.read_calls && i < 128U; i++) {
            if (m.read_words_hist[i] == burst) {
                assert(m.read_addrs[i] == expected_addr);
                expected_addr = (uint16_t)(expected_addr + burst);
                main_calls++;
            } else {
                assert(burst > 4U);
                assert(m.read_words_hist[i] == 4U);
                ref_calls++;
            }
        }
        assert(expected_addr == (uint16_t)(0x1EF0U + 256U));
        assert(main_calls == 256U / burst);
        assert(ref_calls == ((burst > 4U) ? 2U * (burst / 4U - 1U) : 0U));
        assert(m.lock_calls == 4U && m.unlock_calls == 4U);
        assert(ctx.frames == 1U && ctx.last_error == 0);

        if (burst == 4U) {
            baseline = raw;
        } else {
            assert(raw.twice_rate == baseline.twice_rate);
            assert(raw.center_hz == baseline.center_hz);
            assert(raw.inverted == baseline.inverted);
            assert(memcmp(raw.iq, baseline.iq, sizeof(baseline.iq)) == 0);
        }
        tef_dsp_ring_iq_end(&ctx, &ops, (uint32_t)(60U + burst));
    }
    printf("PASS: test_dsp_ring_iq_burst_words_4_8_16\n");
}

static void test_dsp_ring_iq_wide_burst_fault_rollback(void)
{
    for (uint16_t burst = 8U; burst <= 16U; burst = (uint16_t)(burst * 2U)) {
        mock_dsp_t m;
        setup_v102_mock(&m);
        tef_dsp_ring_iq_ops_t ops = make_ops(&m);
        ops.burst_words = burst;
        tef_dsp_ring_iq_ctx_t ctx;
        tef_dsp_ring_iq_init(&ctx);
        const uint32_t gen = (uint32_t)(80U + burst);
        assert(tef_dsp_ring_iq_begin(&ctx, &ops, 102U, gen, false, false));

        tef_dsp_ring_iq_raw_t raw;
        assert(tef_dsp_ring_iq_poll(&ctx, &ops, gen, 7050000, true, &raw));
        assert(m.mem[0x0EA0U + 36U] == 0x4215U);

        // I2C read failure on the second wide burst of the next block must
        // release every batch lock and roll back the patched slot.
        m.fail_read_call = m.read_calls + 2U;
        assert(!tef_dsp_ring_iq_poll(&ctx, &ops, gen, 7050000, true, &raw));
        assert(ctx.last_error == 11 && ctx.failed && !ctx.armed);
        assert(m.lock_calls == 5U && m.unlock_calls == 5U);
        assert(m.mem[0x0EA0U + 36U] == 0x3FFFU);

        // A wide burst that returns valid first 4 words but garbage beyond must
        // be caught by the sampled 4-word cross-check and rolled back.
        setup_v102_mock(&m);
        ops = make_ops(&m);
        ops.burst_words = burst;
        tef_dsp_ring_iq_init(&ctx);
        const uint32_t gen2 = (uint32_t)(100U + burst);
        assert(tef_dsp_ring_iq_begin(&ctx, &ops, 102U, gen2, false, false));
        m.corrupt_wide_burst = true;
        assert(!tef_dsp_ring_iq_poll(&ctx, &ops, gen2, 7050000, true, &raw));
        assert(ctx.last_error == 14 && ctx.failed && !ctx.armed);
        assert(m.lock_calls == 1U && m.unlock_calls == 1U);
        assert(m.mem[0x0EA0U + 36U] == 0x3FFFU);
    }
    printf("PASS: test_dsp_ring_iq_wide_burst_fault_rollback\n");
}

int main(void)
{
    test_fft_and_spectrum_peak();
    test_scope_history_pan_zoom_themes();
    test_dsp_ring_iq_v102_am_and_nfm();
    test_dsp_ring_iq_v205_ssb_and_fault_rollback();
    test_dsp_ring_iq_sampled_verify_detects_fault();
    test_dsp_ring_iq_capture_timeout_fault();
    test_dsp_ring_iq_lock_release_on_read_failure();
    test_dsp_ring_iq_burst_words_4_8_16();
    test_dsp_ring_iq_wide_burst_fault_rollback();
    printf("ALL DSP RING IQ TESTS PASSED\n");
    return 0;
}
