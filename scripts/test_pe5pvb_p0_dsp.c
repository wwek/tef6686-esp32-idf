// Host-side unit tests for PE5PVB v3.0.0 P0 parity:
//   1. Real CNR estimation (MeasureStrength / MeasurePhase) numeric boundaries
//   2. AM/SSB noise reduction + SSB noise-floor tracking state machine
//   3. DSP fine-tuning range validation
//   4. RDS2 4-stream demodulator + RFT logo reassembly + station reset
//
// Build & run:
//   cc -std=c99 -Wall -Wextra -Werror -fsanitize=address,undefined -O2 \
//      -Icomponents/tef6686 -Icomponents/tuner_frontend \
//      scripts/test_pe5pvb_p0_dsp.c components/tef6686/tef6686_cnr.c \
//      components/tef6686/tef6686_am_nr.c \
//      components/tuner_frontend/rds2_decoder.c \
//      components/tuner_frontend/rds2_rft.c \
//      -lm -o /tmp/test_pe5pvb_p0_dsp && /tmp/test_pe5pvb_p0_dsp

#include "rds2_decoder.h"
#include "rds2_rft.h"
#include "tef6686_am_nr.h"
#include "tef6686_cnr.h"
#include "tef6686_dsp_tune.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int s_passed = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

static uint32_t s_rng = 0x9E3779B9UL;
static uint32_t next_u32(void)
{
    uint32_t x = s_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s_rng = x;
    return x;
}

static void fill_random_phases(uint16_t *phases, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        phases[i] = (uint16_t)(next_u32() & 0xFFFFU);
    }
}

static int test_cnr_strength_boundaries(void)
{
    tef_cnr_state_t st;
    tef_cnr_reset(&st);

    // Zero signal: noise floor never yields a false high SNR.
    int16_t zero[16] = {0};
    for (int i = 0; i < 8; i++) {
        tef_cnr_measure_strength(&st, zero, 16);
    }
    CHECK(tef_cnr_snr_db(&st) == 0);
    CHECK(st.carrier_reads >= 4);

    // Full-scale constant carrier: saturation must stay finite and clamp <= 60 dB.
    tef_cnr_reset(&st);
    int16_t sat[16];
    for (int i = 0; i < 16; i++) sat[i] = (i & 1) ? -32768 : 32767;
    for (int i = 0; i < 8; i++) {
        tef_cnr_measure_strength(&st, sat, 16);
    }
    CHECK(isfinite(st.carrier_noise));
    CHECK(st.carrier_noise >= 0.0f && st.carrier_noise <= 60.0f);
    CHECK(tef_cnr_snr_db(&st) == 60);

    // Gaussian-like full noise: 2*second^2 - fourth <= 0 -> 0 dB.
    tef_cnr_reset(&st);
    for (int r = 0; r < 12; r++) {
        int16_t noise[16];
        for (int i = 0; i < 16; i++) noise[i] = (int16_t)next_u32();
        tef_cnr_measure_strength(&st, noise, 16);
    }
    CHECK(isfinite(st.carrier_noise));
    CHECK(st.carrier_noise < 3.0f);
    CHECK(tef_cnr_snr_db(&st) <= 3);

    // Clean constant-amplitude carrier mixed with tiny noise gives high CNR.
    tef_cnr_reset(&st);
    for (int r = 0; r < 8; r++) {
        int16_t vals[16];
        for (int i = 0; i < 16; i++) vals[i] = (int16_t)(2048 + ((int)(next_u32() & 7U) - 3));
        tef_cnr_measure_strength(&st, vals, 16);
    }
    CHECK(st.carrier_noise > 30.0f);
    CHECK(tef_cnr_snr_db(&st) > 30);
    s_passed++;
    return 0;
}

static int test_cnr_phase_boundaries(void)
{
    tef_cnr_state_t st;
    tef_cnr_reset(&st);

    // Coherent phase turns (near zero residual) converge to 60 dB after 28 reads.
    float coherent[7] = {0.001f, 0.002f, -0.001f, 0.0f, 0.003f, 0.001f, 0.002f};
    for (int r = 0; r < 4; r++) {
        tef_cnr_measure_phase(&st, coherent, 7);
    }
    CHECK(st.carrier_noise >= 55.0f);
    CHECK(tef_cnr_snr_db(&st) >= 55);

    // Random full-noise turns (median ~pi/2) clamp to 0 dB and never NaN.
    tef_cnr_reset(&st);
    float noise[7];
    for (int r = 0; r < 4; r++) {
        for (int i = 0; i < 7; i++) {
            noise[i] = ((float)(next_u32() & 0xFFFFU) / 65535.0f - 0.5f) * 6.28318f;
        }
        tef_cnr_measure_phase(&st, noise, 7);
        CHECK(isfinite(st.carrier_noise));
    }
    CHECK(st.carrier_noise < 3.0f);
    CHECK(tef_cnr_snr_db(&st) <= 3);

    // Invalid NaN/inf turns are sanitized.
    float bad[7] = {NAN, INFINITY, -INFINITY, 0.0f, 0.0f, 0.0f, 0.0f};
    tef_cnr_reset(&st);
    for (int r = 0; r < 4; r++) {
        tef_cnr_measure_phase(&st, bad, 7);
        CHECK(isfinite(st.carrier_noise));
    }
    s_passed++;
    return 0;
}

static int test_nr_ssb_floor_and_am_limits(void)
{
    tef_am_nr_state_t st;
    tef_am_nr_init(&st);
    uint16_t phases[TEF_AM_NR_PHASE_READS];
    tef_am_nr_ssb_floor_out_t foot;
    float cut = 0.0f;

    // AM: NR off still applies upstream default 12 dB noise cut.
    for (int i = 0; i < 20; i++) {
        fill_random_phases(phases, TEF_AM_NR_PHASE_READS);
        (void)tef_am_nr_step_am_limit(&st, phases, TEF_AM_NR_PHASE_READS,
                                      true, 12.0f, NULL, &cut);
    }
    CHECK(cut >= 11.0f && cut <= 12.0f);

    // AM: NR enabled allows up to 20 dB.
    for (int i = 0; i < 20; i++) {
        fill_random_phases(phases, TEF_AM_NR_PHASE_READS);
        (void)tef_am_nr_step_am_limit(&st, phases, TEF_AM_NR_PHASE_READS,
                                      true, 20.0f, NULL, &cut);
    }
    CHECK(cut >= 18.0f && cut <= 20.0f);

    // SSB: with NR disabled, noise floor register tracking still runs.
    tef_am_nr_init(&st);
    bool wrote_floor = false;
    for (int i = 0; i < 50; i++) {
        fill_random_phases(phases, TEF_AM_NR_PHASE_READS);
        (void)tef_am_nr_step_ssb(&st, phases, TEF_AM_NR_PHASE_READS,
                                 400U, 4U, false, &foot, &cut);
        if (foot.write_floor) {
            wrote_floor = true;
            CHECK(foot.shift <= 12U);
            CHECK(foot.level > 0U && foot.level <= 16383U);
            CHECK(isfinite(st.average) && isfinite(st.lowest));
        }
    }
    CHECK(wrote_floor);
    CHECK(cut == 0.0f);
    CHECK(st.floor_set > 0.0f);

    // SSB amplitude ratio CNR helper: ratio 1.0 -> 0 dB, strong signal -> up to 60.
    tef_cnr_state_t cnr;
    tef_cnr_reset(&cnr);
    tef_cnr_set_amplitude_ratio(&cnr, 1.0f);
    CHECK(cnr.carrier_noise == 0.0f);
    tef_cnr_set_amplitude_ratio(&cnr, 10.0f);
    CHECK(cnr.carrier_noise > 19.0f && cnr.carrier_noise < 21.0f);
    s_passed++;
    return 0;
}

static int test_dsp_range_guards(void)
{
    tuner_dsp_settings_t d;
    tuner_dsp_settings_default(&d);
    CHECK(tuner_dsp_settings_valid(&d));
    CHECK(d.highcut_level == 70U && d.stereo_level == 40U);
    CHECK(d.lowcut_max == 100U && d.lowcut_min == 20U);

    // Boundary accepts
    d.fm_nb = 50U; CHECK(tuner_dsp_settings_valid(&d));
    d.fm_nb = 150U; CHECK(tuner_dsp_settings_valid(&d));
    d.fm_nb = 0U; CHECK(tuner_dsp_settings_valid(&d));

    // Out-of-range rejects
    d.fm_nb = 1U; CHECK(!tuner_dsp_settings_valid(&d)); d.fm_nb = 151U; CHECK(!tuner_dsp_settings_valid(&d)); d.fm_nb = 0U;
    d.highcut_level = 14U; CHECK(!tuner_dsp_settings_valid(&d)); d.highcut_level = 71U; CHECK(!tuner_dsp_settings_valid(&d)); d.highcut_level = 70U;
    d.highcut_offset = 1U; CHECK(!tuner_dsp_settings_valid(&d)); d.highcut_offset = 20U; CHECK(tuner_dsp_settings_valid(&d)); d.highcut_offset = 60U; CHECK(tuner_dsp_settings_valid(&d)); d.highcut_offset = 61U; CHECK(!tuner_dsp_settings_valid(&d)); d.highcut_offset = 0U;
    d.lowcut_min = 9U; CHECK(!tuner_dsp_settings_valid(&d)); d.lowcut_min = 20U;
    d.lowcut_max = 201U; CHECK(!tuner_dsp_settings_valid(&d)); d.lowcut_max = 100U;
    d.lowcut_max = 10U; d.lowcut_min = 20U; CHECK(!tuner_dsp_settings_valid(&d)); d.lowcut_max = 100U; d.lowcut_min = 20U;
    d.stereo_level = 1U; CHECK(!tuner_dsp_settings_valid(&d)); d.stereo_level = 30U; CHECK(tuner_dsp_settings_valid(&d)); d.stereo_level = 60U; CHECK(tuner_dsp_settings_valid(&d)); d.stereo_level = 61U; CHECK(!tuner_dsp_settings_valid(&d)); d.stereo_level = 40U;
    d.st_hiblend_level = 14U; CHECK(!tuner_dsp_settings_valid(&d)); d.st_hiblend_level = 70U; CHECK(tuner_dsp_settings_valid(&d));
    d.st_hiblend_offset = 19U; CHECK(!tuner_dsp_settings_valid(&d)); d.st_hiblend_offset = 0U; CHECK(tuner_dsp_settings_valid(&d));
    d.am_attenuation = 37U; CHECK(!tuner_dsp_settings_valid(&d)); d.am_attenuation = 36U; CHECK(tuner_dsp_settings_valid(&d)); d.am_attenuation = 0U;
    d.fm_level_offset = (int8_t)-26; CHECK(!tuner_dsp_settings_valid(&d)); d.fm_level_offset = (int8_t)-25; CHECK(tuner_dsp_settings_valid(&d)); d.fm_level_offset = 15; CHECK(tuner_dsp_settings_valid(&d)); d.fm_level_offset = 16; CHECK(!tuner_dsp_settings_valid(&d)); d.fm_level_offset = 0;
    d.am_level_offset = (int8_t)-42; CHECK(!tuner_dsp_settings_valid(&d)); d.am_level_offset = (int8_t)-41; CHECK(tuner_dsp_settings_valid(&d)); d.am_level_offset = 15; CHECK(tuner_dsp_settings_valid(&d)); d.am_level_offset = 16; CHECK(!tuner_dsp_settings_valid(&d)); d.am_level_offset = 0;
    CHECK(!tuner_dsp_settings_valid(NULL));
    s_passed++;
    return 0;
}

// --- RDS2 synthetic transmitter matching rds2.cpp Sample() ----------------

static const uint16_t RDS2_OFFSETS[5] = {0x0FCU, 0x198U, 0x168U, 0x350U, 0x1B4U};

static uint16_t tx_check(uint16_t data)
{
    uint32_t r = (uint32_t)data << 10;
    for (int8_t i = 25; i >= 10; i--) {
        if (r & (1UL << i)) r ^= 0x5B9UL << (i - 10);
    }
    return (uint16_t)(r & 0x3FFU);
}

typedef struct {
    rds2_decoder_t *dec;
    bool air_level;
    uint32_t bit_errors;
} tx_t;

static void tx_emit_bit(tx_t *tx, bool bit)
{
    tx->air_level ^= bit;
    // Base RDS2 quarter-bit waveform [+, +, -, -]; BPSK flips all four quarters.
    static const int8_t base[4] = {100, 100, -100, -100};
    for (int k = 0; k < 4; k++) {
        int8_t s = tx->air_level ? (int8_t)-base[k] : base[k];
        uint16_t word = (uint16_t)((uint16_t)(uint8_t)s << 8);
        rds2_decoder_feed_word(tx->dec, word);
    }
}

static void tx_emit_block(tx_t *tx, uint16_t data, uint8_t type)
{
    uint16_t check = (uint16_t)(tx_check(data) ^ RDS2_OFFSETS[type]);
    uint32_t word = ((uint32_t)data << 10) | check;
    for (int i = 25; i >= 0; i--) {
        tx_emit_bit(tx, (word >> i) & 1U);
    }
}

static void tx_emit_group(tx_t *tx, const uint16_t blocks[4])
{
    tx_emit_block(tx, blocks[0], 0);
    tx_emit_block(tx, blocks[1], 1);
    tx_emit_block(tx, blocks[2], 2);
    tx_emit_block(tx, blocks[3], 4);
}

static void on_group_cb(void *ctx, const uint16_t blocks[4], uint8_t stream)
{
    rds2_rft_ctx_t *rft = (rds2_rft_ctx_t *)ctx;
    rds2_rft_process_group(rft, blocks, stream);
}

static int test_rds2_stream_demod_rft_reset(void)
{
    static const uint8_t logo[20] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A,
        0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
        0x99, 0xAA, 0xBB, 0xCC,
    };
    const uint8_t pipe = 2U;
    const uint8_t stream = 1U;
    const uint32_t size = sizeof(logo);
    const uint16_t crc = rds2_rft_crc16(logo, sizeof(logo));
    const uint8_t segs = (uint8_t)((size + 4U) / 5U);
    uint16_t meta[4] = {
        (uint16_t)(0x8000U | pipe),
        0xFF7FU,
        (uint16_t)((0U << 12) | (1U << 11) | (0U << 8) | (5U << 2) | 0U),
        (uint16_t)size,
    };
    uint16_t crc_grp[4] = {
        (uint16_t)(0x8000U | pipe),
        0xFF7FU,
        (uint16_t)((1U << 12) | (1U << 9) | 0U),
        crc,
    };

    rds2_rft_ctx_t rft;
    rds2_rft_init(&rft);
    rds2_decoder_t dec;
    rds2_decoder_init(&dec, on_group_cb, &rft);
    rds2_decoder_set_stream(&dec, stream);
    rds2_decoder_restart(&dec);
    tx_t tx = {.dec = &dec, .air_level = false};

    for (int round = 0; round < 3 && !rft.status.complete; round++) {
        tx_emit_group(&tx, meta);
        for (uint8_t s = 0; s < segs; s++) {
            uint8_t b[5] = {0};
            for (uint8_t k = 0; k < 5U; k++) {
                uint32_t idx = (uint32_t)s * 5U + k;
                if (idx < size) b[k] = logo[idx];
            }
            uint16_t grp[4] = {
                (uint16_t)(0x2000U | ((uint16_t)pipe << 8) | ((uint16_t)(s >> 8) & 0x7FU)),
                (uint16_t)(((uint16_t)(s & 0xFFU) << 8) | b[0]),
                (uint16_t)(((uint16_t)b[1] << 8) | b[2]),
                (uint16_t)(((uint16_t)b[3] << 8) | b[4]),
            };
            tx_emit_group(&tx, grp);
        }
        tx_emit_group(&tx, crc_grp);
    }

    rds2_decoder_status_t ds;
    rds2_decoder_get_status(&dec, &ds);
    CHECK(ds.synced);
    CHECK(ds.groups > 0U);
    CHECK(ds.stream == stream);
    CHECK(ds.errors < ds.groups + 4U);

    rds2_rft_status_t st;
    rds2_rft_get_status(&rft, &st);
    CHECK(st.complete);
    CHECK(st.file_size == size);
    CHECK(st.segments_total == segs);
    CHECK(st.segments_have == segs);
    CHECK(st.chunks_ok == 1U);
    CHECK(st.chunks_bad == 0U);
    CHECK(st.stream_groups[stream] > 0U);
    CHECK(strcmp(st.mime_ext, "png") == 0);
    size_t plen = 0;
    const uint8_t *payload = rds2_rft_get_payload(&rft, &plen);
    CHECK(payload != NULL && plen == sizeof(logo));
    CHECK(memcmp(payload, logo, sizeof(logo)) == 0);

    // Station switch reset clears both decoder sync/statistics and RFT payload.
    rds2_decoder_reset(&dec);
    rds2_rft_reset(&rft);
    rds2_decoder_get_status(&dec, &ds);
    CHECK(!ds.synced && ds.groups == 0U && ds.words == 0U);
    rds2_rft_get_status(&rft, &st);
    CHECK(!st.complete && st.file_size == 0U);
    CHECK(rds2_rft_get_payload(&rft, &plen) == NULL && plen == 0U);

    // Nominal step math: frames 42187.5 -> 3689 (4750/42187.5*32768).
    float nominal = rds2_decoder_nominal_step(42187.5f);
    CHECK(nominal > 3600.0f && nominal < 3800.0f);
    s_passed++;
    return 0;
}

int main(void)
{
    if (test_cnr_strength_boundaries() != 0) return 1;
    if (test_cnr_phase_boundaries() != 0) return 1;
    if (test_nr_ssb_floor_and_am_limits() != 0) return 1;
    if (test_dsp_range_guards() != 0) return 1;
    if (test_rds2_stream_demod_rft_reset() != 0) return 1;
    printf("ALL %d PE5PVB P0 DSP/RDS2 host tests PASSED\n", s_passed);
    return 0;
}
