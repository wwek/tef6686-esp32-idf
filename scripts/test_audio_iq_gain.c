// Host tests for the TEF_IQ_MEMORY x256 saturating int16 audio gain helper.
// Build:
//   cc -std=c99 -O2 -Wall -Wextra -Werror \
//      -Icomponents/tuner_frontend scripts/test_audio_iq_gain.c \
//      -o /tmp/test_audio_iq_gain
#include "audio_iq_gain.h"

#include <stdint.h>
#include <stdio.h>

static int s_failures;

#define CHECK(cond, ...)                                                    \
    do {                                                                    \
        if (!(cond)) {                                                      \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);            \
            fprintf(stderr, __VA_ARGS__);                                   \
            fprintf(stderr, "\n");                                          \
            s_failures++;                                                   \
        }                                                                   \
    } while (0)

static void test_gain_and_saturation(void)
{
    // Typical continuous memory IQ range (+-55 LSB) maps to ~+-14080.
    CHECK(audio_iq_mem_gain_sample(0, AUDIO_IQ_MEM_GAIN) == 0, "zero");
    CHECK(audio_iq_mem_gain_sample(1, AUDIO_IQ_MEM_GAIN) == 256, "+1");
    CHECK(audio_iq_mem_gain_sample(-1, AUDIO_IQ_MEM_GAIN) == -256, "-1");
    CHECK(audio_iq_mem_gain_sample(55, AUDIO_IQ_MEM_GAIN) == 14080, "+55");
    CHECK(audio_iq_mem_gain_sample(-55, AUDIO_IQ_MEM_GAIN) == -14080, "-55");

    // Positive saturation must clamp, never wrap.
    CHECK(audio_iq_mem_gain_sample(127, AUDIO_IQ_MEM_GAIN) == 32512, "+127");
    CHECK(audio_iq_mem_gain_sample(128, AUDIO_IQ_MEM_GAIN) == INT16_MAX,
          "+128 clamp");
    CHECK(audio_iq_mem_gain_sample(200, AUDIO_IQ_MEM_GAIN) == INT16_MAX,
          "+200 clamp");
    CHECK(audio_iq_mem_gain_sample(INT16_MAX, AUDIO_IQ_MEM_GAIN) == INT16_MAX,
          "+max clamp");

    // Negative saturation must clamp at INT16_MIN (including -128 exactly).
    CHECK(audio_iq_mem_gain_sample(-128, AUDIO_IQ_MEM_GAIN) == INT16_MIN,
          "-128 clamp");
    CHECK(audio_iq_mem_gain_sample(-129, AUDIO_IQ_MEM_GAIN) == INT16_MIN,
          "-129 clamp");
    CHECK(audio_iq_mem_gain_sample(INT16_MIN, AUDIO_IQ_MEM_GAIN) == INT16_MIN,
          "min clamp");

    // Gain of 1 must be identity.
    for (int s = -300; s <= 300; s += 37) {
        CHECK(audio_iq_mem_gain_sample((int16_t)s, 1) == (int16_t)s,
              "unity gain sample %d", s);
    }
}

static void test_channel_independence(void)
{
    // Interleaved stereo frame: left positive, right negative, independent
    // saturation (left clips high, right stays below clip).
    int16_t frame[2] = {200, -30};
    frame[0] = audio_iq_mem_gain_sample(frame[0], AUDIO_IQ_MEM_GAIN);
    frame[1] = audio_iq_mem_gain_sample(frame[1], AUDIO_IQ_MEM_GAIN);
    CHECK(frame[0] == INT16_MAX, "left saturated: %d", frame[0]);
    CHECK(frame[1] == -7680, "right unsaturation: %d", frame[1]);

    // Left silent stays bit-exact zero while right is amplified.
    int16_t silent_left[2] = {0, 12};
    silent_left[0] = audio_iq_mem_gain_sample(silent_left[0], AUDIO_IQ_MEM_GAIN);
    silent_left[1] = audio_iq_mem_gain_sample(silent_left[1], AUDIO_IQ_MEM_GAIN);
    CHECK(silent_left[0] == 0, "silent left leaked: %d", silent_left[0]);
    CHECK(silent_left[1] == 3072, "right gain: %d", silent_left[1]);

    // Negative saturation on left does not affect right.
    int16_t neg_left[2] = {-500, 10};
    neg_left[0] = audio_iq_mem_gain_sample(neg_left[0], AUDIO_IQ_MEM_GAIN);
    neg_left[1] = audio_iq_mem_gain_sample(neg_left[1], AUDIO_IQ_MEM_GAIN);
    CHECK(neg_left[0] == INT16_MIN, "left negative clamp: %d", neg_left[0]);
    CHECK(neg_left[1] == 2560, "right unaffected: %d", neg_left[1]);
}

static void test_atomic_flag(void)
{
    bool flag = false;
    CHECK(!audio_iq_mem_gain_load(&flag), "default off");
    audio_iq_mem_gain_store(&flag, true);
    CHECK(audio_iq_mem_gain_load(&flag), "stored on");
    audio_iq_mem_gain_store(&flag, false);
    CHECK(!audio_iq_mem_gain_load(&flag), "stored off");
    audio_iq_mem_gain_store(&flag, false);
    CHECK(!audio_iq_mem_gain_load(&flag), "idempotent off");
}

int main(void)
{
    printf("Running audio_iq_gain host tests\n");
    test_gain_and_saturation();
    test_channel_independence();
    test_atomic_flag();

    if (s_failures != 0) {
        fprintf(stderr, "FAILED: %d check(s) failed\n", s_failures);
        return 1;
    }
    printf("All audio_iq_gain tests passed\n");
    return 0;
}
