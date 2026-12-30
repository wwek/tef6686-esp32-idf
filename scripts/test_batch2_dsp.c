// Host-side pure-C DSP unit tests for Batch 2:
//   1. AM/SSB Dynamic Noise Reduction (tef6686_am_nr.c) state machine
//   2. Weak-signal RdsRaw 104-bit coherent bitstream decoder (rds_raw.c + rds_decoder.c)
//
// Build & run:
//   cc -std=c99 -Wall -Wextra -Werror -fsanitize=address,undefined -O2 \
//      -Icomponents/tef6686 -Icomponents/tuner_frontend \
//      scripts/test_batch2_dsp.c components/tef6686/tef6686_am_nr.c \
//      components/tuner_frontend/rds_raw.c components/tuner_frontend/rds_decoder.c \
//      -lm -o /tmp/test_batch2_dsp && /tmp/test_batch2_dsp

#include "rds_decoder.h"
#include "rds_raw.h"
#include "tef6686_am_nr.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int s_tests_passed = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

// Deterministic PRNG (xorshift32) for reproducible weak-signal noise simulations.
static uint32_t s_rng = 0x12345678UL;
static uint32_t next_u32(void)
{
    uint32_t x = s_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s_rng = x;
    return x;
}

static void fill_coherent_phases(uint16_t *phases, size_t n, uint16_t step)
{
    uint16_t p = 0x1000U;
    for (size_t i = 0; i < n; i++) {
        phases[i] = p;
        p = (uint16_t)(p + step);
    }
}

static void fill_random_phases(uint16_t *phases, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        phases[i] = (uint16_t)(next_u32() & 0xFFFFU);
    }
}

static int test_am_nr_state_machine(void)
{
    tef_am_nr_state_t st;
    tef_am_nr_init(&st);

    uint16_t phases[TEF_AM_NR_PHASE_READS];
    float carrier = 0.0f;
    float cut = 0.0f;

    // 1) Pure random phase noise with NR enabled ramps smoothly down to 20 dB cut (1.5 dB/step).
    for (int i = 0; i < 20; i++) {
        fill_random_phases(phases, TEF_AM_NR_PHASE_READS);
        (void)tef_am_nr_step_am(&st, phases, TEF_AM_NR_PHASE_READS, true, &carrier, &cut);
    }
    CHECK(carrier < 0.45f);
    CHECK(cut >= 18.0f && cut <= 20.0f);
    CHECK(tef_am_nr_cut_db10(&st) >= 180 && tef_am_nr_cut_db10(&st) <= 200);

    // 2) Coherent AM carrier immediately engages 2 s hold and releases fast (-4 dB/step) to 0 dB.
    fill_coherent_phases(phases, TEF_AM_NR_PHASE_READS, 4096U);
    for (int i = 0; i < 8; i++) {
        (void)tef_am_nr_step_am(&st, phases, TEF_AM_NR_PHASE_READS, true, &carrier, &cut);
    }
    CHECK(carrier > 0.85f);
    CHECK(cut == 0.0f && tef_am_nr_cut_db10(&st) == 0);
    CHECK(st.hold == TEF_AM_NR_AM_HOLD_TICKS);

    // 3) Brief fade (10 ticks < 20 hold ticks) keeps gate wide open (0 dB cut).
    for (int i = 0; i < 10; i++) {
        fill_random_phases(phases, TEF_AM_NR_PHASE_READS);
        (void)tef_am_nr_step_am(&st, phases, TEF_AM_NR_PHASE_READS, true, &carrier, &cut);
    }
    CHECK(cut == 0.0f);

    // 4) Sustained noise past 20 hold ticks gradually closes down again; disabling NR clears to 0 immediately.
    for (int i = 0; i < 30; i++) {
        fill_random_phases(phases, TEF_AM_NR_PHASE_READS);
        (void)tef_am_nr_step_am(&st, phases, TEF_AM_NR_PHASE_READS, true, &carrier, &cut);
    }
    CHECK(cut >= 15.0f);
    bool changed = tef_am_nr_step_am(&st, phases, TEF_AM_NR_PHASE_READS, false, &carrier, &cut);
    CHECK(changed && cut == 0.0f && tef_am_nr_cut_db10(&st) == 0);

    s_tests_passed++;
    return 0;
}

static int test_ssb_nr_gate_and_floor(void)
{
    tef_am_nr_state_t st;
    tef_am_nr_init(&st);

    uint16_t phases[TEF_AM_NR_PHASE_READS];
    tef_am_nr_ssb_floor_out_t floor_out;
    float cut = 0.0f;
    bool wrote_floor = false;

    // 1) Settle on steady SSB noise floor (level=400, scale=4 -> 25.0) for 45 ticks (~4.5 s).
    for (int i = 0; i < 45; i++) {
        fill_random_phases(phases, TEF_AM_NR_PHASE_READS);
        (void)tef_am_nr_step_ssb(&st, phases, TEF_AM_NR_PHASE_READS, 400U, 4U,
                                 true, &floor_out, &cut);
        if (floor_out.write_floor) {
            wrote_floor = true;
            CHECK(floor_out.shift <= 12U);
            CHECK(floor_out.level > 0U && floor_out.level <= 16383U);
        }
    }
    CHECK(wrote_floor);
    // Once floor is established and ratio == 1.0 (< 1.6), SSB NR gate closes to 20 dB cut.
    CHECK(cut >= 18.0f && cut <= 20.0f);

    // 2) Speech burst (level=1400 -> EMA ratio ~1.75 > 1.6) opens gate IMMEDIATELY in 1 step!
    fill_random_phases(phases, TEF_AM_NR_PHASE_READS);
    bool changed = tef_am_nr_step_ssb(&st, phases, TEF_AM_NR_PHASE_READS, 1400U, 4U,
                                      true, &floor_out, &cut);
    CHECK(changed && cut == 0.0f);
    CHECK(st.ssb_open == TEF_AM_NR_SSB_OPEN_TICKS);

    // 3) Invalid scale (> 15) is rejected safely without altering state.
    CHECK(!tef_am_nr_step_ssb(&st, phases, TEF_AM_NR_PHASE_READS, 400U, 16U,
                              true, &floor_out, &cut));

    s_tests_passed++;
    return 0;
}

// Helper: shift a stream of 26-bit blocks into 32-bit words (MSB first) with optional
// air-level differential bit-flip errors (simulating RF demodulator noise).
typedef struct {
    uint32_t acc;
    uint8_t bits_in_acc;
    uint8_t air_level;
    uint8_t last_rx_level;
    uint16_t status_flags;
    tuner_rds_decoder_t *dec;
} bit_feeder_t;

static void feeder_init(bit_feeder_t *f, tuner_rds_decoder_t *dec)
{
    memset(f, 0, sizeof(*f));
    f->dec = dec;
    f->status_flags = (1U << 15);
}

static void feeder_push_bit(bit_feeder_t *f, bool bit, bool flip_air_level)
{
    // Differential encoding on air: level toggles when bit == 1.
    f->air_level ^= bit ? 1U : 0U;
    uint8_t rx_level = f->air_level ^ (flip_air_level ? 1U : 0U);
    uint8_t rx_bit = rx_level ^ f->last_rx_level;
    f->last_rx_level = rx_level;

    f->acc = (f->acc << 1) | (rx_bit & 1U);
    f->bits_in_acc++;
    if (f->bits_in_acc == 32U) {
        (void)tuner_rds_decoder_process_raw_bits(f->dec, f->status_flags, f->acc);
        f->status_flags = (1U << 15);
        f->acc = 0U;
        f->bits_in_acc = 0U;
    }
}

static void feeder_push_group(bit_feeder_t *f, uint16_t a, uint16_t b, uint16_t c, uint16_t d,
                              uint32_t error_prob_pct)
{
    uint32_t blocks[4] = {
        rds_raw_make_block(0U, a),
        rds_raw_make_block(1U, b),
        rds_raw_make_block(2U, c),
        rds_raw_make_block(3U, d),
    };
    for (int blk = 0; blk < 4; blk++) {
        for (int bit = 25; bit >= 0; bit--) {
            bool bval = ((blocks[blk] >> bit) & 1UL) != 0UL;
            bool flip = (error_prob_pct > 0U) && ((next_u32() % 1000U) < (error_prob_pct * 10U));
            feeder_push_bit(f, bval, flip);
        }
    }
}

static int test_rds_raw_clean_and_repaired(void)
{
    tuner_rds_decoder_t dec;
    memset(&dec, 0, sizeof(dec));
    tuner_rds_decoder_set_mode(&dec, TUNER_RDS_MODE_RAW_DX);
    CHECK(tuner_rds_decoder_get_mode(&dec) == TUNER_RDS_MODE_RAW_DX);

    bit_feeder_t feeder;
    feeder_init(&feeder, &dec);

    // Lead-in with 13 random phase offset bits so RdsRaw must find arbitrary bit phase (0..103).
    for (int i = 0; i < 13; i++) {
        feeder_push_bit(&feeder, (next_u32() & 1U) != 0U, false);
    }

    const uint16_t pi = 0xC001U;
    const char *ps = "CNR-1 FM";
    const char *rt = "RAW DX WEAK RDS\r";

    // Send Group 0A (PS) and Group 2A (RT) cleanly.
    for (int rep = 0; rep < 6; rep++) {
        for (uint16_t seg = 0; seg < 4U; seg++) {
            uint16_t b0a = (uint16_t)(0x0420U | seg); // Group 0A, TP=1, PTY=1
            uint16_t d0a = (uint16_t)(((uint16_t)(uint8_t)ps[seg * 2U] << 8) | (uint8_t)ps[seg * 2U + 1U]);
            feeder_push_group(&feeder, pi, b0a, 0xE0E0U, d0a, 0U);
        }
        for (uint16_t seg = 0; seg < 4U; seg++) {
            uint16_t b2a = (uint16_t)(0x2420U | seg); // Group 2A, TP=1, PTY=1, A/B=0
            uint16_t c2a = (uint16_t)(((uint16_t)(uint8_t)rt[seg * 4U] << 8) | (uint8_t)rt[seg * 4U + 1U]);
            uint16_t d2a = (uint16_t)(((uint16_t)(uint8_t)rt[seg * 4U + 2U] << 8) | (uint8_t)rt[seg * 4U + 3U]);
            feeder_push_group(&feeder, pi, b2a, c2a, d2a, 0U);
        }
    }

    tuner_rds_state_t st;
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.synced);
    CHECK(st.has_pi && strcmp(st.pi, "C001") == 0);
    CHECK(st.has_ps && strcmp(st.ps, "CNR-1 FM") == 0);
    CHECK(st.has_rt && strcmp(st.rt, "RAW DX WEAK RDS") == 0);
    CHECK(st.mode == TUNER_RDS_MODE_RAW_DX);

    // Simulate lost-bits flag (bit 14): RdsRaw re-syncs cleanly without crashing or leaking.
    feeder.status_flags = (uint16_t)((1U << 15) | (1U << 14));
    for (int rep = 0; rep < 3; rep++) {
        feeder_push_group(&feeder, pi, 0x0420U, 0xE0E0U, 0x434EU, 0U);
    }
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.has_pi && strcmp(st.pi, "C001") == 0);

    tuner_rds_decoder_deinit(&dec);
    s_tests_passed++;
    return 0;
}

static int test_rds_raw_weak_signal_coherent_summation(void)
{
    // Simulate severe weak-signal FM DX (~8% air-level BER -> ~2.1 errors per 26-bit block,
    // where a standard hardware RDS decoder outputs virtually zero clean blocks!).
    // RdsRaw coherent summation across repeated groups must still lock PI + PS!
    s_rng = 0x5A3C91E7UL;
    tuner_rds_decoder_t dec;
    memset(&dec, 0, sizeof(dec));
    tuner_rds_decoder_set_mode(&dec, TUNER_RDS_MODE_RAW_DX);

    bit_feeder_t feeder;
    feeder_init(&feeder, &dec);

    // Arbitrary bit phase offset
    for (int i = 0; i < 47; i++) {
        feeder_push_bit(&feeder, (next_u32() & 1U) != 0U, false);
    }

    const uint16_t pi = 0xD3A1U;
    const char *ps = "WDR 2   ";

    for (int rep = 0; rep < 80; rep++) {
        for (uint16_t seg = 0; seg < 4U; seg++) {
            uint16_t b0a = (uint16_t)(0x04A0U | seg); // Group 0A, TP=1, PTY=5
            uint16_t d0a = (uint16_t)(((uint16_t)(uint8_t)ps[seg * 2U] << 8) | (uint8_t)ps[seg * 2U + 1U]);
            feeder_push_group(&feeder, pi, b0a, 0xE0E0U, d0a, 8U); // 8% BER!
        }
    }

    tuner_rds_state_t st;
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.synced);
    CHECK(st.has_pi && strcmp(st.pi, "D3A1") == 0);
    CHECK(st.pi_sure); // Confirmed via coherent multi-group Block-A summation
    CHECK(st.has_ps && strcmp(st.ps, "WDR 2") == 0);

    tuner_rds_decoder_deinit(&dec);
    s_tests_passed++;
    return 0;
}

int main(void)
{
    if (test_am_nr_state_machine() != 0) return 1;
    if (test_ssb_nr_gate_and_floor() != 0) return 1;
    if (test_rds_raw_clean_and_repaired() != 0) return 1;
    if (test_rds_raw_weak_signal_coherent_summation() != 0) return 1;

    printf("Batch 2 DSP unit tests (AM/SSB NR + RdsRaw weak-signal): %d passed, 0 failed\n",
           s_tests_passed);
    return 0;
}
