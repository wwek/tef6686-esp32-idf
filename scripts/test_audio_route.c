// Host unit test for TEF6686 dual-output (analog L/R DAC + digital I2S) routing
// policy across AF, DISC, lowif12, and stereo IQ transitions.
#include "tef6686_audio_route.h"
#include <stdio.h>

static int s_passed;
static int s_failed;

#define CHECK(cond) do { \
    if (cond) { \
        s_passed++; \
    } else { \
        s_failed++; \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    } \
} while (0)

static void test_i2s_board_dual_output(void)
{
    tef_audio_route_plan_t p;

    // 1. Normal AF (unmuted & muted)
    tef_audio_route_compute(TEF_ROUTE_MODE_AF, 48000U, false, &p);
    CHECK(p.analog_enabled && p.analog_signal == 33U && p.analog_source == 224U);
    CHECK(p.i2s_enabled && p.i2s_rate_hz == 48000U);
    CHECK(!p.chip_mute && !p.bypass_postproc && !p.stereo_iq_ptrs);

    tef_audio_route_compute(TEF_ROUTE_MODE_AF, 48000U, true, &p);
    CHECK(p.analog_enabled && p.i2s_enabled);
    CHECK(p.chip_mute);

    // 2. DISC: both analog DAC and digital I2S stay active and unmuted even if AF was muted
    tef_audio_route_compute(TEF_ROUTE_MODE_DISC, 48000U, true, &p);
    CHECK(p.analog_enabled && p.analog_signal == 33U && p.analog_source == 224U);
    CHECK(p.i2s_enabled && p.i2s_rate_hz == 48000U);
    CHECK(!p.chip_mute && p.bypass_postproc && !p.stereo_iq_ptrs);

    // 3. lowif12: both analog DAC and digital I2S stay active and unmuted
    tef_audio_route_compute(TEF_ROUTE_MODE_LOWIF12, 48000U, true, &p);
    CHECK(p.analog_enabled && p.i2s_enabled && p.i2s_rate_hz == 48000U);
    CHECK(!p.chip_mute && p.bypass_postproc && !p.stereo_iq_ptrs);

    // 4. Stereo IQ (stereo_offset / zero_if): both paths active, stereo pointers enabled
    tef_audio_route_compute(TEF_ROUTE_MODE_IQ_STEREO, 48000U, true, &p);
    CHECK(p.analog_enabled && p.analog_signal == 33U && p.analog_source == 224U);
    CHECK(p.i2s_enabled && p.i2s_rate_hz == 48000U);
    CHECK(!p.chip_mute && p.bypass_postproc && p.stereo_iq_ptrs);

    // 5. Return to AF restores user mute state while keeping both outputs enabled
    tef_audio_route_compute(TEF_ROUTE_MODE_AF, 48000U, true, &p);
    CHECK(p.analog_enabled && p.i2s_enabled && p.chip_mute && !p.bypass_postproc && !p.stereo_iq_ptrs);
}

static void test_analog_only_board(void)
{
    tef_audio_route_plan_t p;

    // On BOARD_HAS_I2S_AUDIO == 0 boards (DP-666, PE5PVB, Attaky), i2s_rate_hz is 0.
    // Analog DAC stays enabled and unmuted for 3.5mm jack while absent I2S pins stay untouched.
    const tef_audio_route_mode_t modes[] = {
        TEF_ROUTE_MODE_DISC,
        TEF_ROUTE_MODE_LOWIF12,
        TEF_ROUTE_MODE_IQ_STEREO,
    };
    for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
        tef_audio_route_compute(modes[i], 0U, true, &p);
        CHECK(p.analog_enabled && p.analog_signal == 33U && p.analog_source == 224U);
        CHECK(!p.i2s_enabled && p.i2s_rate_hz == 0U);
        CHECK(!p.chip_mute && p.bypass_postproc);
    }

    // Returning to AF restores mute without touching I2S pins.
    tef_audio_route_compute(TEF_ROUTE_MODE_AF, 0U, true, &p);
    CHECK(p.analog_enabled && !p.i2s_enabled && p.chip_mute && !p.bypass_postproc);
}

int main(void)
{
    test_i2s_board_dual_output();
    test_analog_only_board();
    printf("test_audio_route: %d passed, %d failed\n", s_passed, s_failed);
    return s_failed == 0 ? 0 : 1;
}
