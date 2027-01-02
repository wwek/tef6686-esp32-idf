// Non-intrusive 40 kHz pre-channel-filter complex I/Q capture engine.
// Ported from DXChat team L15 (LiveLocate.h / LiveRadio.cpp, GPL-3.0).

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#include "tef6686_dsp_ring_iq.h"

#include <stddef.h>
#include <string.h>

#if (TEF_DSP_RING_IQ_BURST_WORDS != 4) && (TEF_DSP_RING_IQ_BURST_WORDS != 8) && \
    (TEF_DSP_RING_IQ_BURST_WORDS != 16)
#error "TEF_DSP_RING_IQ_BURST_WORDS must be 4, 8, or 16"
#endif

#define LIVE_CELL_PTR        0x1EE2U
#define LIVE_CELL_LEFT       0x1EE4U
#define LIVE_CELL_FIRST      0x1EF0U
#define LIVE_CELL_GAIN205    0x0ECEU
#define LIVE_CELL_VECTOR205  0x1923U
#define LIVE_READER205_VEC   0x63A7U
#define LIVE_CELL_ICELL205   0x1EDEU
#define LIVE_CELL_QCELL205   0x1EDFU
#define LIVE_PERIOD_MS       45U
#define LIVE_GROUPS          64U
#define LIVE_POLL_INTERVAL_US    250U
#define LIVE_CAPTURE_TIMEOUT_US  6000U

static bool matches_word(const tef_dsp_ring_iq_ops_t *ops, uint16_t addr, uint16_t expected)
{
    uint16_t got = 0;
    return ops->read_mem(ops->ctx, addr, &got) && got == expected;
}

static bool put_verified(const tef_dsp_ring_iq_ops_t *ops, uint16_t addr, uint16_t value)
{
    if (!ops->write_mem(ops->ctx, addr, value)) {
        return false;
    }
    return matches_word(ops, addr, value);
}

static bool restore_word(const tef_dsp_ring_iq_ops_t *ops, uint16_t addr, uint16_t value)
{
    return put_verified(ops, addr, value) ||
           put_verified(ops, addr, value) ||
           put_verified(ops, addr, value);
}

static bool ring_is_running(const tef_dsp_ring_iq_ops_t *ops, uint16_t cell,
                            uint16_t base, unsigned ticks)
{
    uint16_t prev = 0;
    uint32_t prev_t = 0;
    unsigned matches = 0;
    unsigned changes = 0;
    for (unsigned i = 0; i <= 8U; i++) {
        if (i > 0U) {
            ops->delay_us(ops->ctx, (i * 300U) % 800U);
        }
        uint32_t t = ops->now_us(ops->ctx);
        uint16_t v = 0;
        if (!ops->read_mem(ops->ctx, cell, &v) || (v & 0xFFF0U) != base) {
            return false;
        }
        t += (uint32_t)(ops->now_us(ops->ctx) - t) / 2U;
        if (i > 0U) {
            uint32_t dt = (uint32_t)(t - prev_t);
            if (v != prev) {
                changes++;
            }
            if (dt > 0U && dt <= 4000U) {
                const unsigned lap = 16U * 640U;
                unsigned err = ((unsigned)(v + 16U - prev) * 640U + lap - (dt * ticks) % lap) % lap;
                if (err <= 2U * 640U || err >= lap - 2U * 640U) {
                    matches++;
                }
            }
        }
        prev = v;
        prev_t = t;
    }
    return matches >= 5U && changes >= 3U;
}

static bool check_ring_table(const tef_dsp_ring_iq_ops_t *ops, uint16_t p, uint16_t *out_base)
{
    uint16_t v = 0;
    if (!ops->read_mem(ops->ctx, p, &v)) {
        return false;
    }
    uint16_t base = (uint16_t)(v & 0xFFF0U);
    if ((base & 0xE000U) != 0x2000U || base < 0x2030U) {
        return false;
    }
    static const int8_t offset[] = { -6, -4, -3, -2, -1, 11 };
    static const uint8_t delta[] = { 0x30, 0x20, 0x30, 0x10, 0x20, 0 };
    for (size_t i = 0; i < sizeof(offset); i++) {
        uint16_t addr = (uint16_t)((int32_t)p + (int32_t)offset[i]);
        if (!ops->read_mem(ops->ctx, addr, &v) ||
            (v & 0xFFF0U) != (uint16_t)(base - delta[i])) {
            return false;
        }
    }
    *out_base = base;
    return true;
}

bool tef_dsp_ring_iq_locate_v205(const tef_dsp_ring_iq_ops_t *ops,
                             uint16_t *out_i_cell, uint16_t *out_q_cell)
{
    if (!ops || !out_i_cell || !out_q_cell) {
        return false;
    }
    *out_i_cell = 0;
    *out_q_cell = 0;

    uint16_t speed = 0, a = 0, b = 0;
    if (!ops->read_mem(ops->ctx, 0x0CA6U, &speed) ||
        (speed != 0x4839U && speed != 0x4B00U)) {
        return false;
    }
    if (!ops->read_mem(ops->ctx, 0x0529U, &a) ||
        !ops->read_mem(ops->ctx, 0x053CU, &b)) {
        return false;
    }

    const uint16_t hints[3] = { a, b, 0x056CU };
    uint16_t found = 0;
    uint16_t first = 0;
    for (size_t i = 0; i < 3U; i++) {
        uint16_t s = hints[i];
        if (s < 0x0544U || s > 0x05D5U ||
            (i == 1U && s == a) ||
            (i == 2U && (s == a || s == b))) {
            continue;
        }
        uint16_t candidate = (uint16_t)(s + 0x13U);
        uint16_t ibase = 0, qbase = 0;
        if (!check_ring_table(ops, candidate, &ibase) ||
            !check_ring_table(ops, (uint16_t)(candidate + 8U), &qbase) ||
            qbase != (uint16_t)(ibase + 0x80U)) {
            continue;
        }
        if (found != 0U) {
            return false; // Ambiguous decimator layout.
        }
        found = candidate;
        first = ibase;
    }

    const unsigned ticks = (speed == 0x4B00U) ? 27U : 26U;
    if (found == 0U ||
        !ring_is_running(ops, found, first, ticks) ||
        !ring_is_running(ops, (uint16_t)(found + 8U), (uint16_t)(first + 0x80U), ticks)) {
        return false;
    }

    *out_i_cell = found;
    *out_q_cell = (uint16_t)(found + 8U);
    return true;
}

static bool capture_complete(const tef_dsp_ring_iq_ops_t *ops)
{
    return matches_word(ops, LIVE_CELL_LEFT, 0U) &&
           matches_word(ops, LIVE_CELL_PTR, (uint16_t)(LIVE_CELL_FIRST + 2U)) &&
           matches_word(ops, (uint16_t)(LIVE_CELL_FIRST - 1U), TEF_DSP_RING_IQ_GUARD_LEFT) &&
           matches_word(ops, (uint16_t)(LIVE_CELL_FIRST + 256U), TEF_DSP_RING_IQ_GUARD_RIGHT);
}

static bool wait_capture_complete(const tef_dsp_ring_iq_ops_t *ops, uint32_t initial_ms)
{
    ops->delay_ms(ops->ctx, initial_ms);
    for (int tries = 0; tries < 8; tries++) {
        uint16_t left = 0;
        if (!ops->read_mem(ops->ctx, LIVE_CELL_LEFT, &left)) {
            return false;
        }
        if (left == 0U) {
            return capture_complete(ops);
        }
        ops->delay_ms(ops->ctx, 1U);
    }
    return capture_complete(ops);
}

// Poll LEFT==0 instead of sleeping a full fixed interval so the 128-pair
// capture (~3.15 ms) can be read back immediately when the hook finishes.
static bool wait_capture_poll(const tef_dsp_ring_iq_ops_t *ops)
{
    const uint32_t start = ops->now_us(ops->ctx);
    for (;;) {
        uint16_t left = 0;
        if (!ops->read_mem(ops->ctx, LIVE_CELL_LEFT, &left)) {
            return false;
        }
        if (left == 0U) {
            return true;
        }
        if ((uint32_t)(ops->now_us(ops->ctx) - start) >= LIVE_CAPTURE_TIMEOUT_US) {
            return false;
        }
        ops->delay_us(ops->ctx, LIVE_POLL_INTERVAL_US);
    }
}

static bool verify_rate_v205(const tef_dsp_ring_iq_ops_t *ops, uint16_t speed)
{
    for (int attempt = 0; attempt < 2; attempt++) {
        if (!ops->write_mem_fast(ops->ctx, LIVE_CELL_LEFT, TEF_DSP_RING_IQ_PAIRS)) {
            return false;
        }
        uint32_t start = ops->now_us(ops->ctx);
        ops->delay_us(ops->ctx, 1500U);
        uint32_t before = (uint32_t)(ops->now_us(ops->ctx) - start);
        uint16_t remaining = 0;
        if (!ops->read_mem(ops->ctx, LIVE_CELL_LEFT, &remaining)) {
            return false;
        }
        uint32_t after = (uint32_t)(ops->now_us(ops->ctx) - start);
        if (!wait_capture_complete(ops, 5U)) {
            return false;
        }
        if (after > 2600U || (after - before) > 800U) {
            continue; // Scheduler pause; retry once.
        }
        const unsigned ticks = (speed == 0x4B00U) ? 27U : 26U;
        const unsigned elapsed = (remaining <= TEF_DSP_RING_IQ_PAIRS)
                                 ? (unsigned)(TEF_DSP_RING_IQ_PAIRS - remaining) * 640U
                                 : 0U;
        if (remaining != 0U &&
            elapsed + 220U * ticks >= before * ticks &&
            elapsed <= (after + 220U) * ticks) {
            return true;
        }
    }
    return false;
}

static bool check_burst_v205(tef_dsp_ring_iq_ctx_t *ctx, const tef_dsp_ring_iq_ops_t *ops)
{
    if (!ops->read_mem(ops->ctx, LIVE_CELL_VECTOR205, &ctx->old_vector)) {
        return false;
    }
    ctx->vector_saved = (ctx->old_vector != LIVE_READER205_VEC);
    if (ctx->vector_saved && !put_verified(ops, LIVE_CELL_VECTOR205, LIVE_READER205_VEC)) {
        return false;
    }
    static const uint16_t pattern[4] = { 0x2AA5U, 0xE315U, 0x649CU, 0x89BEU };
    for (uint16_t i = 0; i < 4U; i++) {
        (void)ops->write_mem(ops->ctx, (uint16_t)(LIVE_CELL_FIRST + i), pattern[i]);
    }
    int16_t actual[4] = {0};
    if (!ops->read_burst(ops->ctx, LIVE_CELL_FIRST, actual, 4U, true)) {
        return false;
    }
    for (int i = 0; i < 4; i++) {
        if ((uint16_t)actual[i] != pattern[i]) {
            return false;
        }
    }
    return true;
}

static bool fail_and_end(tef_dsp_ring_iq_ctx_t *ctx, const tef_dsp_ring_iq_ops_t *ops, int code)
{
    ctx->last_error = code;
    ctx->failed = true;
    tef_dsp_ring_iq_end(ctx, ops, ctx->generation);
    return false;
}

void tef_dsp_ring_iq_init(tef_dsp_ring_iq_ctx_t *ctx)
{
    if (ctx) {
        memset(ctx, 0, sizeof(*ctx));
    }
}

void tef_dsp_ring_iq_end(tef_dsp_ring_iq_ctx_t *ctx, const tef_dsp_ring_iq_ops_t *ops,
                     uint32_t active_generation)
{
    if (!ctx) {
        return;
    }
    if (ops && ctx->generation == active_generation) {
        bool stopped = true;
        if (ctx->armed) {
            (void)ops->write_mem(ops->ctx, LIVE_CELL_LEFT, 0U);
            stopped = restore_word(ops, ctx->slot, ctx->inactive);
            if (!stopped) {
                ctx->last_error = 13;
            }
        }
        if (ctx->gain_saved && stopped &&
            !restore_word(ops, LIVE_CELL_GAIN205, ctx->old_gain)) {
            ctx->last_error = 13;
        }
        if (ctx->vector_saved && !restore_word(ops, LIVE_CELL_VECTOR205, ctx->old_vector)) {
            ctx->last_error = 13;
        }
    }
    ctx->armed = false;
    ctx->vector_saved = false;
    ctx->gain_saved = false;
    ctx->old_gain = 0;
    ctx->slot = 0;
    ctx->nfm = false;
    ctx->ssb_patch = false;
    ctx->center_hz = 0;
    ctx->rate_word = 0;
}

static bool begin_prepare(tef_dsp_ring_iq_ctx_t *ctx, const tef_dsp_ring_iq_ops_t *ops,
                          uint16_t chip_version, uint32_t generation,
                          bool nfm, bool ssb_patch, uint16_t *out_speed)
{
    if (!ctx || !ops) {
        return false;
    }
    if (ctx->armed || ctx->vector_saved || ctx->gain_saved) {
        tef_dsp_ring_iq_end(ctx, ops, generation);
    }

    ctx->failed = false;
    ctx->last_error = 0;
    ctx->chip_version = chip_version;
    ctx->generation = generation;
    ctx->nfm = nfm;
    ctx->ssb_patch = ssb_patch;
    ctx->v205 = (chip_version == 205U);
    ctx->pointers = 0;
    ctx->slot = (uint16_t)(0x0EA0U + (ctx->v205 ? 49U : (nfm ? 33U : 36U)));
    ctx->inactive = ctx->v205 ? 0xDFFFU : 0x3FFFU;
    ctx->tap = ctx->v205 ? 0x824BU : 0x4215U;
    ctx->clock_cell = ctx->v205 ? 0x0CA6U : 0x0BF8U;
    ctx->next_ms = ops->now_ms(ops->ctx);
    ctx->poll_count = 0;
    ctx->verify_next = false;
    ctx->rate_word = 0;

    if (chip_version != 102U && chip_version != 205U) {
        return fail_and_end(ctx, ops, 1);
    }

    uint16_t speed = 0;
    if (!ops->read_mem(ops->ctx, ctx->clock_cell, &speed) ||
        (speed != 0x4839U && speed != 0x4B00U)) {
        return fail_and_end(ctx, ops, 8);
    }
    ctx->rate_word = speed;
    if (!matches_word(ops, ctx->slot, ctx->inactive)) {
        return fail_and_end(ctx, ops, 2);
    }

    uint16_t a = 0, b = 0;
    if (ctx->v205) {
        if (!matches_word(ops, LIVE_CELL_GAIN205, ssb_patch ? ctx->tap : ctx->inactive)) {
            return fail_and_end(ctx, ops, 18);
        }
        if (!tef_dsp_ring_iq_locate_v205(ops, &a, &b)) {
            ops->delay_ms(ops->ctx, 12U);
            if (!tef_dsp_ring_iq_locate_v205(ops, &a, &b)) {
                return fail_and_end(ctx, ops, 16);
            }
        }
        ctx->pointers = ((uint32_t)a << 16) | (uint32_t)b;
        if (!put_verified(ops, LIVE_CELL_ICELL205, a) ||
            !put_verified(ops, LIVE_CELL_QCELL205, b)) {
            return fail_and_end(ctx, ops, 3);
        }
        if (!check_burst_v205(ctx, ops)) {
            return fail_and_end(ctx, ops, 17);
        }
    } else {
        if (!ops->read_mem(ops->ctx, 0x0566U, &a) || (a & 0xFFF0U) != 0x2230U ||
            !ops->read_mem(ops->ctx, 0x056EU, &b) || (b & 0xFFF0U) != 0x22B0U) {
            return fail_and_end(ctx, ops, 4);
        }
    }

    if (!put_verified(ops, LIVE_CELL_LEFT, 0U) ||
        !put_verified(ops, LIVE_CELL_PTR, 0U) ||
        !put_verified(ops, (uint16_t)(LIVE_CELL_FIRST - 1U), TEF_DSP_RING_IQ_GUARD_LEFT) ||
        !put_verified(ops, (uint16_t)(LIVE_CELL_FIRST + 256U), TEF_DSP_RING_IQ_GUARD_RIGHT) ||
        !put_verified(ops, (uint16_t)(LIVE_CELL_FIRST + 4U), 0x0321U)) {
        return fail_and_end(ctx, ops, 3);
    }

    if (ctx->v205 && ssb_patch) {
        // Save the original V205 SSB gain hook word before pausing 0x0ECE for the
        // duration of the live capture session so tef_dsp_ring_iq_end() restores it
        // cleanly on exit or any error path.
        uint16_t orig_gain = 0;
        if (!ops->read_mem(ops->ctx, LIVE_CELL_GAIN205, &orig_gain) || orig_gain != ctx->tap) {
            return fail_and_end(ctx, ops, 18);
        }
        ctx->old_gain = orig_gain;
        ctx->gain_saved = true;
        if (!put_verified(ops, LIVE_CELL_GAIN205, ctx->inactive)) {
            return fail_and_end(ctx, ops, 18);
        }
    }

    ctx->armed = true;
    if (!put_verified(ops, ctx->slot, ctx->tap)) {
        return fail_and_end(ctx, ops, 5);
    }
    if (out_speed) {
        *out_speed = speed;
    }
    return true;
}

bool tef_dsp_ring_iq_begin(tef_dsp_ring_iq_ctx_t *ctx, const tef_dsp_ring_iq_ops_t *ops,
                       uint16_t chip_version, uint32_t generation,
                       bool nfm, bool ssb_patch)
{
    uint16_t speed = 0;
    if (!ctx || !ops) {
        return false;
    }
    if (!begin_prepare(ctx, ops, chip_version, generation, nfm, ssb_patch, &speed)) {
        return false;
    }

    // Two-pair trial must stop at zero without corrupting either sentinel.
    if (!ops->write_mem(ops->ctx, LIVE_CELL_LEFT, 2U) ||
        !wait_capture_complete(ops, 2U) ||
        !matches_word(ops, (uint16_t)(LIVE_CELL_FIRST + 4U), 0x0321U)) {
        return fail_and_end(ctx, ops, 6);
    }
    if (ctx->v205 &&
        (!put_verified(ops, LIVE_CELL_PTR, 0U) ||
         !verify_rate_v205(ops, speed) ||
         !capture_complete(ops))) {
        return fail_and_end(ctx, ops, 19);
    }
    return true;
}

bool tef_dsp_ring_iq_audio_begin(tef_dsp_ring_iq_ctx_t *ctx, const tef_dsp_ring_iq_ops_t *ops,
                             uint16_t chip_version, uint32_t generation,
                             bool nfm, bool ssb_patch)
{
    if (!ctx || !ops) {
        return false;
    }
    if (!begin_prepare(ctx, ops, chip_version, generation, nfm, ssb_patch, NULL)) {
        return false;
    }
    // The continuous hook ignores the snapshot count and stop branch, so it
    // starts writing fixed cells immediately after slot arming.
    return true;
}

bool tef_dsp_ring_iq_poll(tef_dsp_ring_iq_ctx_t *ctx, const tef_dsp_ring_iq_ops_t *ops,
                      uint32_t active_generation, int32_t center_hz,
                      bool force_now, tef_dsp_ring_iq_raw_t *out)
{
    if (!ctx || !ops || !out || ctx->failed || !ctx->armed) {
        return false;
    }
    uint32_t now = ops->now_ms(ops->ctx);
    if (!force_now && center_hz == ctx->center_hz && (int32_t)(now - ctx->next_ms) < 0) {
        return false;
    }
    if (ctx->generation != active_generation) {
        return fail_and_end(ctx, ops, 7);
    }

    // Slow checks (clock, slot, V205 ring cells/vector, guard sentinels) run on
    // the first block, after any anomaly, and every VERIFY_PERIOD blocks.
    const bool verify_due = (ctx->poll_count == 0U) || ctx->verify_next ||
                            ((ctx->poll_count % TEF_DSP_RING_IQ_VERIFY_PERIOD) == 0U);
    ctx->verify_next = false;
    ctx->poll_count++;

    uint16_t speed = ctx->rate_word;
    if (verify_due) {
        speed = 0;
        if (!ops->read_mem(ops->ctx, ctx->clock_cell, &speed) ||
            (speed != 0x4839U && speed != 0x4B00U)) {
            return fail_and_end(ctx, ops, 8);
        }
        if (!matches_word(ops, ctx->slot, ctx->tap)) {
            return fail_and_end(ctx, ops, 9);
        }
        if (ctx->v205 &&
            (!matches_word(ops, LIVE_CELL_ICELL205, (uint16_t)(ctx->pointers >> 16)) ||
             !matches_word(ops, LIVE_CELL_QCELL205, (uint16_t)(ctx->pointers & 0xFFFFU)) ||
             !matches_word(ops, LIVE_CELL_VECTOR205, LIVE_READER205_VEC))) {
            return fail_and_end(ctx, ops, 17);
        }
        ctx->rate_word = speed;
    } else if (speed != 0x4839U && speed != 0x4B00U) {
        return fail_and_end(ctx, ops, 8);
    }
    if (!matches_word(ops, LIVE_CELL_LEFT, 0U) ||
        !ops->write_mem_fast(ops->ctx, LIVE_CELL_PTR, 0U)) {
        return fail_and_end(ctx, ops, 9);
    }

    ctx->next_ms = now + LIVE_PERIOD_MS;
    ctx->center_hz = center_hz;

    if (!ops->write_mem_fast(ops->ctx, LIVE_CELL_LEFT, TEF_DSP_RING_IQ_PAIRS)) {
        return fail_and_end(ctx, ops, 10);
    }
    if (!wait_capture_poll(ops)) {
        return fail_and_end(ctx, ops, 10);
    }
    if (verify_due && !capture_complete(ops)) {
        return fail_and_end(ctx, ops, 10);
    }

    const uint16_t burst_words = ops->burst_words ? ops->burst_words
                                                  : (uint16_t)TEF_DSP_RING_IQ_BURST_WORDS;
    if (burst_words != 4U && burst_words != 8U && burst_words != 16U) {
        return fail_and_end(ctx, ops, 14);
    }
    const uint32_t groups_per_burst = (uint32_t)burst_words / 4U;
    const uint32_t total_bursts = LIVE_GROUPS / groups_per_burst;
    uint32_t bursts_per_lock = TEF_DSP_RING_IQ_READ_BATCH / groups_per_burst;
    if (bursts_per_lock == 0U) {
        bursts_per_lock = 1U;
    }

    bool varied = false;
    bool read_ok = true;
    bool burst_mismatch = false;
    for (uint32_t b = 0; b < total_bursts && read_ok && !burst_mismatch;
         b += bursts_per_lock) {
        const uint32_t b_end = (b + bursts_per_lock > total_bursts)
                                   ? total_bursts
                                   : b + bursts_per_lock;
        if (ops->lock) {
            ops->lock(ops->ctx);
        }
        for (uint32_t bi = b; bi < b_end; bi++) {
            const uint32_t g = bi * groups_per_burst;
            const uint16_t addr = (uint16_t)(LIVE_CELL_FIRST + g * 4U);
            int16_t burst[16] = {0};
            if (!ops->read_burst(ops->ctx, addr, burst, burst_words, ctx->v205)) {
                read_ok = false;
                break;
            }
            // Wide bursts need silicon validation: on sampled verify blocks,
            // cross-check the first and last bursts against 4-word reads so a
            // TEF that silently truncates or pads >4-word responses is caught
            // and rolled back instead of feeding wrong IQ data.
            if (verify_due && burst_words > 4U &&
                (bi == 0U || bi == total_bursts - 1U)) {
                for (uint32_t off = 4U; off < burst_words; off += 4U) {
                    int16_t ref[4] = {0};
                    if (!ops->read_burst(ops->ctx, (uint16_t)(addr + off), ref, 4U,
                                         ctx->v205)) {
                        read_ok = false;
                        break;
                    }
                    for (uint32_t k = 0; k < 4U; k++) {
                        if (burst[off + k] != ref[k]) {
                            burst_mismatch = true;
                            break;
                        }
                    }
                    if (!read_ok || burst_mismatch) {
                        break;
                    }
                }
                if (!read_ok || burst_mismatch) {
                    break;
                }
            }
            for (uint32_t j = 0; j < burst_words; j += 4U) {
                const uint32_t gg = g + j / 4U;
                const uint32_t idx = 4U * (LIVE_GROUPS - 1U - gg);
                out->iq[idx]     = burst[j + 2U];
                out->iq[idx + 1] = burst[j + 3U];
                out->iq[idx + 2] = burst[j + 0U];
                out->iq[idx + 3] = burst[j + 1U];
                if (burst[j] != burst[j + 2U] || burst[j + 1U] != burst[j + 3U]) {
                    varied = true;
                }
            }
        }
        if (ops->unlock) {
            ops->unlock(ops->ctx);
        }
    }
    if (!read_ok) {
        return fail_and_end(ctx, ops, 11);
    }
    if (burst_mismatch) {
        return fail_and_end(ctx, ops, 14);
    }

    if (!varied) {
        ctx->verify_next = true;
        ctx->last_error = 12;
        return false;
    }

    out->center_hz = center_hz;
    out->twice_rate = (speed == 0x4B00U) ? 84375U : 81250U;
    out->inverted = (center_hz >= 2300000L);
    ctx->frames++;
    ctx->last_error = 0;
    return true;
}
