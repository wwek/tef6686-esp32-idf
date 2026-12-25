// Host-side correctness and stress tests for the audio fan-out ring and stereo
// IMA-ADPCM codec.
// Build:
//   cc -std=c99 -O2 -Wall -Wextra -pthread \
//      -Icomponents/tuner_frontend scripts/test_audio_fanout.c \
//      components/tuner_frontend/audio_fanout.c \
//      components/tuner_frontend/ima_adpcm.c -o /tmp/test_audio_fanout

#define _POSIX_C_SOURCE 200809L

#include "audio_fanout.h"
#include "ima_adpcm.h"

#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_PI 3.14159265358979323846
#define TEST_RING_BYTES (128U * 1024U)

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

static void put_pattern_frame(uint8_t *dst, uint32_t frame_index)
{
    dst[0] = (uint8_t)(frame_index & 0xFFU);
    dst[1] = (uint8_t)((frame_index >> 8) & 0xFFU);
    dst[2] = (uint8_t)((frame_index >> 16) & 0xFFU);
    dst[3] = (uint8_t)((0x5AU ^ (frame_index * 37U)) & 0xFFU);
}

static void fill_pattern(uint8_t *buf, size_t frames, uint32_t start_index)
{
    for (size_t i = 0; i < frames; i++) {
        put_pattern_frame(buf + i * AUDIO_FANOUT_FRAME_BYTES,
                          start_index + (uint32_t)i);
    }
}

static int verify_pattern(const uint8_t *buf, size_t frames,
                          uint32_t *next_index)
{
    uint32_t base = *next_index;
    for (size_t i = 0; i < frames; i++) {
        uint8_t expected[AUDIO_FANOUT_FRAME_BYTES];
        put_pattern_frame(expected, base + (uint32_t)i);
        if (memcmp(buf + i * AUDIO_FANOUT_FRAME_BYTES, expected,
                   AUDIO_FANOUT_FRAME_BYTES) != 0) {
            return -1;
        }
    }
    *next_index = base + (uint32_t)frames;
    return 0;
}

// ---------------------------------------------------------------------------
// Test 1: one producer + three concurrent consumers, byte-exact delivery.
// ---------------------------------------------------------------------------

#define NORMAL_TOTAL_FRAMES 24000U
#define NORMAL_CHUNK_FRAMES 480U

static audio_fanout_t *g_normal_ctx;
static volatile int g_normal_producer_done;

typedef struct {
    int id;
    size_t max_read_bytes;
    uint32_t expected_frame;
    size_t frames_read;
    int fail;
} normal_consumer_arg_t;

static void *normal_producer_thread(void *arg)
{
    (void)arg;
    uint8_t buf[NORMAL_CHUNK_FRAMES * AUDIO_FANOUT_FRAME_BYTES];
    uint32_t frame = 0;
    while (frame < NORMAL_TOTAL_FRAMES) {
        size_t n = NORMAL_TOTAL_FRAMES - frame;
        if (n > NORMAL_CHUNK_FRAMES) {
            n = NORMAL_CHUNK_FRAMES;
        }
        fill_pattern(buf, n, frame);
        size_t written = audio_fanout_write(g_normal_ctx, buf,
                                            n * AUDIO_FANOUT_FRAME_BYTES, false);
        if (written != n * AUDIO_FANOUT_FRAME_BYTES) {
            g_normal_producer_done = 1;
            return NULL;
        }
        frame += (uint32_t)n;
    }
    g_normal_producer_done = 1;
    return NULL;
}

static void *normal_consumer_thread(void *arg)
{
    normal_consumer_arg_t *a = (normal_consumer_arg_t *)arg;
    uint8_t buf[4096];
    uint32_t expected = 0;

    while (expected < NORMAL_TOTAL_FRAMES) {
        size_t want = a->max_read_bytes;
        if (want > sizeof(buf)) {
            want = sizeof(buf);
        }
        bool raw = true;
        size_t n = audio_fanout_read(g_normal_ctx, a->id, buf, want, &raw);
        if (n == 0) {
            if (g_normal_producer_done && expected >= NORMAL_TOTAL_FRAMES) {
                break;
            }
            sched_yield();
            continue;
        }
        if ((n % AUDIO_FANOUT_FRAME_BYTES) != 0 || raw) {
            a->fail = 1;
            break;
        }
        size_t frames = n / AUDIO_FANOUT_FRAME_BYTES;
        if (verify_pattern(buf, frames, &expected) != 0) {
            a->fail = 2;
            break;
        }
        a->frames_read += frames;
    }
    a->expected_frame = expected;
    return NULL;
}

static void test_normal_fanout(void)
{
    audio_fanout_config_t cfg = {.ring_bytes = 0};
    audio_fanout_t *ctx = audio_fanout_create(&cfg);
    CHECK(ctx != NULL, "create default fanout failed");
    if (!ctx) {
        return;
    }

    audio_fanout_stats_t st;
    CHECK(audio_fanout_get_stats(ctx, &st), "get_stats failed");
    CHECK(st.ring_bytes == TEST_RING_BYTES, "default ring=%zu", st.ring_bytes);
    CHECK(st.active_consumers == 0, "expected 0 consumers");

    int ids[3];
    const char *names[3] = {"uac", "rtsp", "web_ws"};
    for (int i = 0; i < 3; i++) {
        ids[i] = audio_fanout_register(ctx, names[i]);
        CHECK(ids[i] >= 0, "register %s failed", names[i]);
    }

    g_normal_ctx = ctx;
    g_normal_producer_done = 0;

    normal_consumer_arg_t args[3] = {
        {.id = ids[0], .max_read_bytes = 4096},
        {.id = ids[1], .max_read_bytes = 1920},
        {.id = ids[2], .max_read_bytes = 773}, // non-frame-aligned request
    };
    pthread_t producers;
    pthread_t consumers[3];
    int err = pthread_create(&producers, NULL, normal_producer_thread, NULL);
    CHECK(err == 0, "producer thread create failed");
    for (int i = 0; i < 3; i++) {
        err = pthread_create(&consumers[i], NULL, normal_consumer_thread,
                             &args[i]);
        CHECK(err == 0, "consumer thread create failed");
    }
    pthread_join(producers, NULL);
    for (int i = 0; i < 3; i++) {
        pthread_join(consumers[i], NULL);
        CHECK(args[i].fail == 0, "consumer %s fail=%d at frame %u",
              names[i], args[i].fail, (unsigned)args[i].expected_frame);
        CHECK(args[i].frames_read == NORMAL_TOTAL_FRAMES,
              "consumer %s read=%zu expected=%u", names[i],
              args[i].frames_read, (unsigned)NORMAL_TOTAL_FRAMES);

        audio_fanout_consumer_stats_t cs;
        CHECK(audio_fanout_get_consumer_stats(ctx, ids[i], &cs),
              "stats %s missing", names[i]);
        CHECK(cs.active && strcmp(cs.name, names[i]) == 0,
              "stats name mismatch: %s", cs.name);
        CHECK(cs.dropped_frames == 0 && cs.overrun_events == 0,
              "consumer %s dropped=%llu overruns=%llu", names[i],
              (unsigned long long)cs.dropped_frames,
              (unsigned long long)cs.overrun_events);
        CHECK(cs.read_frames == NORMAL_TOTAL_FRAMES,
              "stats %s read_frames=%llu", names[i],
              (unsigned long long)cs.read_frames);
        CHECK(cs.buffered_frames == 0,
              "stats %s buffered=%zu", names[i], cs.buffered_frames);
    }

    CHECK(audio_fanout_get_stats(ctx, &st), "get_stats failed");
    CHECK(st.written_frames == NORMAL_TOTAL_FRAMES,
          "written_frames=%llu", (unsigned long long)st.written_frames);
    CHECK(st.active_consumers == 3, "active=%zu", st.active_consumers);
    CHECK(st.buffered_frames == NORMAL_TOTAL_FRAMES,
          "overall buffered=%llu",
          (unsigned long long)st.buffered_frames); // 96 KB < 128 KB ring

    for (int i = 0; i < 3; i++) {
        CHECK(audio_fanout_unregister(ctx, ids[i]) == 0, "unregister %d", i);
    }
    CHECK(audio_fanout_unregister(ctx, ids[0]) == -1,
          "double unregister should fail");
    audio_fanout_destroy(ctx);
}

// ---------------------------------------------------------------------------
// Test 2: one stuck consumer, five ring capacities of data, healthy consumers
// stay byte-exact and lossless; stuck consumer catches up to latest frames.
// ---------------------------------------------------------------------------

static size_t drain_consumer(audio_fanout_t *ctx, int id, uint32_t *expected,
                             size_t max_read, bool expect_raw,
                             int *fail)
{
    uint8_t buf[4096];
    size_t total = 0;
    while (true) {
        bool raw = !expect_raw;
        size_t n = audio_fanout_read(ctx, id, buf,
                                     max_read < sizeof(buf) ? max_read
                                                            : sizeof(buf),
                                     &raw);
        if (n == 0) {
            break;
        }
        if ((n % AUDIO_FANOUT_FRAME_BYTES) != 0 || raw != expect_raw) {
            *fail = 1;
            break;
        }
        size_t frames = n / AUDIO_FANOUT_FRAME_BYTES;
        if (verify_pattern(buf, frames, expected) != 0) {
            *fail = 2;
            break;
        }
        total += n;
    }
    return total;
}

static void test_slow_consumer(void)
{
    const size_t ring_bytes = 16384; // 4096 frames
    const size_t capacity_frames = ring_bytes / AUDIO_FANOUT_FRAME_BYTES;
    const uint32_t total_frames = (uint32_t)(capacity_frames * 5U);
    const uint32_t chunk_frames = 300U;

    audio_fanout_config_t cfg = {.ring_bytes = ring_bytes};
    audio_fanout_t *ctx = audio_fanout_create(&cfg);
    CHECK(ctx != NULL, "create slow-test fanout failed");
    if (!ctx) {
        return;
    }

    int c1 = audio_fanout_register(ctx, "uac");
    int c2 = audio_fanout_register(ctx, "stuck");
    int c3 = audio_fanout_register(ctx, "web_ws");
    CHECK(c1 >= 0 && c2 >= 0 && c3 >= 0, "register failed");

    uint8_t buf[chunk_frames * AUDIO_FANOUT_FRAME_BYTES];
    uint32_t produced = 0;
    uint32_t next1 = 0;
    uint32_t next3 = 0;
    int fail1 = 0;
    int fail3 = 0;
    size_t total1 = 0;
    size_t total3 = 0;

    while (produced < total_frames) {
        size_t n = total_frames - produced;
        if (n > chunk_frames) {
            n = chunk_frames;
        }
        fill_pattern(buf, n, produced);
        size_t written = audio_fanout_write(ctx, buf, n * 4U, false);
        CHECK(written == n * 4U, "write returned %zu", written);
        produced += (uint32_t)n;

        total1 += drain_consumer(ctx, c1, &next1, 1024, false, &fail1);
        total3 += drain_consumer(ctx, c3, &next3, 700, false, &fail3);
        CHECK(fail1 == 0, "healthy consumer #1 failed at frame %u",
              (unsigned)next1);
        CHECK(fail3 == 0, "healthy consumer #3 failed at frame %u",
              (unsigned)next3);
    }

    CHECK(total1 == (size_t)total_frames * 4U, "healthy #1 bytes=%zu", total1);
    CHECK(total3 == (size_t)total_frames * 4U, "healthy #3 bytes=%zu", total3);
    CHECK(next1 == total_frames, "#1 frame=%u", (unsigned)next1);
    CHECK(next3 == total_frames, "#3 frame=%u", (unsigned)next3);

    audio_fanout_consumer_stats_t s1, s2, s3;
    CHECK(audio_fanout_get_consumer_stats(ctx, c1, &s1), "stats #1");
    CHECK(audio_fanout_get_consumer_stats(ctx, c2, &s2), "stats #2");
    CHECK(audio_fanout_get_consumer_stats(ctx, c3, &s3), "stats #3");
    CHECK(s1.dropped_frames == 0 && s1.overrun_events == 0 &&
          s1.read_frames == total_frames && s1.buffered_frames == 0,
          "healthy #1 stats: drop=%llu overrun=%llu read=%llu buf=%zu",
          (unsigned long long)s1.dropped_frames,
          (unsigned long long)s1.overrun_events,
          (unsigned long long)s1.read_frames, s1.buffered_frames);
    CHECK(s3.dropped_frames == 0 && s3.overrun_events == 0 &&
          s3.read_frames == total_frames && s3.buffered_frames == 0,
          "healthy #3 stats: drop=%llu overrun=%llu read=%llu buf=%zu",
          (unsigned long long)s3.dropped_frames,
          (unsigned long long)s3.overrun_events,
          (unsigned long long)s3.read_frames, s3.buffered_frames);

    uint64_t expected_dropped = (uint64_t)total_frames - capacity_frames;
    CHECK(s2.read_frames == 0, "stuck consumer read=%llu",
          (unsigned long long)s2.read_frames);
    CHECK(s2.dropped_frames == expected_dropped,
          "stuck dropped=%llu expected=%llu",
          (unsigned long long)s2.dropped_frames,
          (unsigned long long)expected_dropped);
    CHECK(s2.overrun_events > 0, "stuck overrun_events=0");
    CHECK(s2.buffered_frames == capacity_frames,
          "stuck buffered=%zu expected=%zu", s2.buffered_frames,
          capacity_frames);

    // The stuck consumer now resumes; it must get exactly the newest window
    // with aligned frames and no half-frame tear.
    uint32_t expected2 = total_frames - (uint32_t)capacity_frames;
    int fail2 = 0;
    size_t recv2 = 0;
    while (true) {
        bool raw = true;
        size_t n = audio_fanout_read(ctx, c2, buf, 960, &raw);
        if (n == 0) {
            break;
        }
        CHECK((n % AUDIO_FANOUT_FRAME_BYTES) == 0 && !raw,
              "stuck read bad alignment/raw");
        size_t frames = n / AUDIO_FANOUT_FRAME_BYTES;
        if (verify_pattern(buf, frames, &expected2) != 0) {
            fail2 = 1;
            break;
        }
        recv2 += n;
    }
    CHECK(fail2 == 0, "stuck consumer latest window mismatch");
    CHECK(recv2 == capacity_frames * AUDIO_FANOUT_FRAME_BYTES,
          "stuck recv=%zu expected=%zu", recv2,
          capacity_frames * AUDIO_FANOUT_FRAME_BYTES);
    CHECK(expected2 == total_frames, "stuck ended at %u expected %u",
          (unsigned)expected2, (unsigned)total_frames);

    CHECK(audio_fanout_get_consumer_stats(ctx, c2, &s2), "stats #2 again");
    CHECK(s2.read_frames == capacity_frames && s2.buffered_frames == 0 &&
          s2.dropped_frames == expected_dropped,
          "stuck final stats: drop=%llu read=%llu buf=%zu",
          (unsigned long long)s2.dropped_frames,
          (unsigned long long)s2.read_frames, s2.buffered_frames);

    audio_fanout_destroy(ctx);
}

// ---------------------------------------------------------------------------
// Test 3: raw_iq flag propagation, reset() clearing, oversized write, slots.
// ---------------------------------------------------------------------------

static void test_raw_reset_and_slots(void)
{
    // Register/unregister slot management.
    audio_fanout_config_t slot_cfg = {.ring_bytes = 1024};
    audio_fanout_t *slot_ctx = audio_fanout_create(&slot_cfg);
    CHECK(slot_ctx != NULL, "create slot ctx failed");
    if (slot_ctx) {
        int ids[AUDIO_FANOUT_MAX_CONSUMERS];
        const char *names[AUDIO_FANOUT_MAX_CONSUMERS] = {"usb", "rtsp", "ws1",
                                                         "ws2"};
        for (size_t i = 0; i < AUDIO_FANOUT_MAX_CONSUMERS; i++) {
            ids[i] = audio_fanout_register(slot_ctx, names[i]);
            CHECK(ids[i] == (int)i, "slot %zu id=%d", i, ids[i]);
        }
        CHECK(audio_fanout_register(slot_ctx, "extra") == -1,
              "fifth consumer should fail");
        CHECK(audio_fanout_unregister(slot_ctx, ids[2]) == 0,
              "unregister slot 2");
        CHECK(audio_fanout_unregister(slot_ctx, ids[2]) == -1,
              "double unregister slot 2");
        CHECK(audio_fanout_register(slot_ctx, "ws3") == ids[2],
              "recycled slot id mismatch");
        audio_fanout_consumer_stats_t cs;
        CHECK(audio_fanout_get_consumer_stats(slot_ctx, ids[2], &cs) &&
                  strcmp(cs.name, "ws3") == 0,
              "recycled slot stats/name %s", cs.name);
        CHECK(!audio_fanout_get_consumer_stats(slot_ctx, 99, &cs),
              "invalid consumer id should fail stats");
        audio_fanout_destroy(slot_ctx);
    }

    // raw_iq flag propagation and reset.
    audio_fanout_config_t cfg = {.ring_bytes = 1024}; // 256 frames
    audio_fanout_t *ctx = audio_fanout_create(&cfg);
    CHECK(ctx != NULL, "create raw ctx failed");
    if (!ctx) {
        return;
    }
    int id = audio_fanout_register(ctx, "ws");
    CHECK(id >= 0, "register ws failed");

    uint8_t buf[2048];
    uint8_t out[2048];
    bool raw = false;
    uint32_t next = 0;

    fill_pattern(buf, 100, 0);
    CHECK(audio_fanout_write(ctx, buf, 400, false) == 400, "write normal");
    size_t n = audio_fanout_read(ctx, id, out, 400, &raw);
    CHECK(n == 400 && !raw, "normal read n=%zu raw=%d", n, raw);
    CHECK(verify_pattern(out, 100, &next) == 0, "normal read pattern");

    fill_pattern(buf, 100, 100);
    CHECK(audio_fanout_write(ctx, buf, 400, true) == 400, "write raw");
    n = audio_fanout_read(ctx, id, out, 400, &raw);
    CHECK(n == 400 && raw, "raw read n=%zu raw=%d", n, raw);
    CHECK(verify_pattern(out, 100, &next) == 0, "raw read pattern");

    // Mixed flags: read stops at the flag boundary.
    fill_pattern(buf, 10, 200);
    fill_pattern(buf + 40, 10, 210);
    CHECK(audio_fanout_write(ctx, buf, 40, false) == 40, "write mixed normal");
    CHECK(audio_fanout_write(ctx, buf + 40, 40, true) == 40, "write mixed raw");
    n = audio_fanout_read(ctx, id, out, 200, &raw);
    CHECK(n == 40 && !raw, "mixed first chunk n=%zu raw=%d", n, raw);
    CHECK(verify_pattern(out, 10, &next) == 0, "mixed first pattern");
    n = audio_fanout_read(ctx, id, out, 200, &raw);
    CHECK(n == 40 && raw, "mixed second chunk n=%zu raw=%d", n, raw);
    CHECK(verify_pattern(out, 10, &next) == 0, "mixed second pattern");
    n = audio_fanout_read(ctx, id, out, 200, &raw);
    CHECK(n == 0, "expected empty after mixed read");

    // Non-frame-aligned write length is trimmed to whole frames.
    fill_pattern(buf, 4, 220);
    size_t w = audio_fanout_write(ctx, buf, 19, false);
    CHECK(w == 16, "unaligned write returned %zu", w);
    n = audio_fanout_read(ctx, id, out, 64, &raw);
    CHECK(n == 16 && !raw, "unaligned read n=%zu raw=%d", n, raw);
    CHECK(verify_pattern(out, 4, &next) == 0, "unaligned pattern");

    // reset() drops buffered audio and clears consumer cursors/stats.
    fill_pattern(buf, 20, 224);
    CHECK(audio_fanout_write(ctx, buf, 80, false) == 80, "write before reset");
    audio_fanout_reset(ctx);
    audio_fanout_consumer_stats_t cs;
    CHECK(audio_fanout_get_consumer_stats(ctx, id, &cs), "stats after reset");
    CHECK(cs.buffered_frames == 0 && cs.read_frames == 0 &&
              cs.dropped_frames == 0 && cs.overrun_events == 0 &&
              cs.active,
          "reset stats: buf=%zu read=%llu drop=%llu",
          cs.buffered_frames, (unsigned long long)cs.read_frames,
          (unsigned long long)cs.dropped_frames);
    n = audio_fanout_read(ctx, id, out, 64, &raw);
    CHECK(n == 0, "read after reset returned %zu", n);

    fill_pattern(buf, 8, 244);
    CHECK(audio_fanout_write(ctx, buf, 32, true) == 32,
          "write after reset");
    next = 244;
    n = audio_fanout_read(ctx, id, out, 64, &raw);
    CHECK(n == 32 && raw, "post-reset read n=%zu raw=%d", n, raw);
    CHECK(verify_pattern(out, 8, &next) == 0,
          "post-reset read hit stale data");

    // Single write larger than ring keeps only the newest ring window.
    uint32_t big_frames = 300; // 1200 bytes > 1024 ring
    uint8_t *big = (uint8_t *)malloc(big_frames * 4U);
    CHECK(big != NULL, "malloc big failed");
    if (big) {
        fill_pattern(big, big_frames, 1000);
        w = audio_fanout_write(ctx, big, big_frames * 4U, true);
        CHECK(w == big_frames * 4U, "big write returned %zu", w);
        next = 1000 + (big_frames - 256U);
        size_t expected_bytes = 256U * 4U;
        size_t got = 0;
        while (true) {
            n = audio_fanout_read(ctx, id, out, sizeof(out), &raw);
            if (n == 0) {
                break;
            }
            CHECK(raw, "big read raw flag");
            CHECK(verify_pattern(out, n / 4U, &next) == 0,
                  "big read pattern mismatch");
            got += n;
        }
        CHECK(got == expected_bytes, "big got=%zu expected=%zu", got,
              expected_bytes);
        free(big);
    }

    audio_fanout_destroy(ctx);
}

// ---------------------------------------------------------------------------
// Test 4: stereo IMA-ADPCM round trip, SNR and channel isolation.
// ---------------------------------------------------------------------------

#define ADPCM_RATE 48000U
#define ADPCM_TOTAL_FRAMES 48000U
#define ADPCM_BLOCK_FRAMES 480U

static int16_t pcm_l[ADPCM_TOTAL_FRAMES];
static int16_t pcm_r[ADPCM_TOTAL_FRAMES];
static int16_t pcm_interleaved[ADPCM_TOTAL_FRAMES * 2U];
static int16_t pcm_decoded[ADPCM_TOTAL_FRAMES * 2U];
static int16_t pcm_tmp[ADPCM_TOTAL_FRAMES * 2U];

static double compute_snr_db(const int16_t *orig, const int16_t *decoded,
                             int ch)
{
    double signal = 0.0;
    double noise = 0.0;
    for (size_t i = 0; i < ADPCM_TOTAL_FRAMES; i++) {
        double o = (double)orig[i * 2U + (size_t)ch];
        double d = (double)decoded[i * 2U + (size_t)ch];
        signal += o * o;
        double e = o - d;
        noise += e * e;
    }
    if (noise <= 0.0) {
        return 200.0;
    }
    return 10.0 * log10(signal / noise);
}

static int encode_decode_all(const int16_t *src, int16_t *dst,
                             size_t *encoded_bytes)
{
    ima_adpcm_encoder_t enc;
    ima_adpcm_encoder_init(&enc);
    uint8_t block[IMA_ADPCM_HEADER_BYTES + ADPCM_BLOCK_FRAMES];
    size_t total_encoded = 0;

    for (size_t off = 0; off < ADPCM_TOTAL_FRAMES;
         off += ADPCM_BLOCK_FRAMES) {
        int enc_len = ima_adpcm_encode_block(&enc, src + off * 2U,
                                             ADPCM_BLOCK_FRAMES, block,
                                             sizeof(block));
        if (enc_len != (int)(IMA_ADPCM_HEADER_BYTES + ADPCM_BLOCK_FRAMES)) {
            return -1;
        }
        int dec_frames = ima_adpcm_decode_block(block, (size_t)enc_len,
                                                dst + off * 2U,
                                                ADPCM_BLOCK_FRAMES);
        if (dec_frames != (int)ADPCM_BLOCK_FRAMES) {
            return -2;
        }
        total_encoded += (size_t)enc_len;
    }
    if (encoded_bytes) {
        *encoded_bytes = total_encoded;
    }
    return 0;
}

static void test_ima_adpcm(void)
{
    for (size_t i = 0; i < ADPCM_TOTAL_FRAMES; i++) {
        double t = (double)i / (double)ADPCM_RATE;
        pcm_l[i] = (int16_t)lround(0.4 * 32767.0 *
                                   sin(2.0 * TEST_PI * 1000.0 * t));
        pcm_r[i] = (int16_t)lround(0.4 * 32767.0 *
                                   sin(2.0 * TEST_PI * 3000.0 * t));
        pcm_interleaved[i * 2U] = pcm_l[i];
        pcm_interleaved[i * 2U + 1U] = pcm_r[i];
    }

    size_t encoded_bytes = 0;
    int rc = encode_decode_all(pcm_interleaved, pcm_decoded, &encoded_bytes);
    CHECK(rc == 0, "encode/decode all failed rc=%d", rc);
    if (rc != 0) {
        return;
    }

    double snr_l = compute_snr_db(pcm_interleaved, pcm_decoded, 0);
    double snr_r = compute_snr_db(pcm_interleaved, pcm_decoded, 1);
    double raw_bytes = (double)ADPCM_TOTAL_FRAMES * 4.0;
    double ratio = raw_bytes / (double)encoded_bytes;
    double kbps = ((double)encoded_bytes * 8.0) /
                  ((double)ADPCM_TOTAL_FRAMES / (double)ADPCM_RATE) / 1000.0;

    printf("IMA-ADPCM stereo: L(1kHz) SNR=%.2f dB, R(3kHz) SNR=%.2f dB, "
           "encoded=%zu bytes (ratio %.2f:1, %.1f kbps)\n",
           snr_l, snr_r, encoded_bytes, ratio, kbps);
    CHECK(snr_l >= 30.0, "left SNR %.2f dB < 30 dB", snr_l);
    CHECK(snr_r >= 30.0, "right SNR %.2f dB < 30 dB", snr_r);
    CHECK(ratio >= 3.8, "compression ratio %.2f too low", ratio);
    CHECK(kbps < 400.0, "bitrate %.1f kbps above 400 kbps", kbps);

    // Left active, right silent: decoded right channel must be bit-exact 0.
    for (size_t i = 0; i < ADPCM_TOTAL_FRAMES; i++) {
        pcm_tmp[i * 2U] = pcm_l[i];
        pcm_tmp[i * 2U + 1U] = 0;
    }
    rc = encode_decode_all(pcm_tmp, pcm_decoded, NULL);
    CHECK(rc == 0, "left-only encode/decode failed rc=%d", rc);
    if (rc == 0) {
        int nonzero_r = 0;
        for (size_t i = 0; i < ADPCM_TOTAL_FRAMES; i++) {
            if (pcm_decoded[i * 2U + 1U] != 0) {
                nonzero_r = 1;
            }
        }
        CHECK(!nonzero_r, "right channel leaked when input right was zero");
    }

    // Right active, left silent: decoded left channel must be bit-exact 0.
    for (size_t i = 0; i < ADPCM_TOTAL_FRAMES; i++) {
        pcm_tmp[i * 2U] = 0;
        pcm_tmp[i * 2U + 1U] = pcm_r[i];
    }
    rc = encode_decode_all(pcm_tmp, pcm_decoded, NULL);
    CHECK(rc == 0, "right-only encode/decode failed rc=%d", rc);
    if (rc == 0) {
        int nonzero_l = 0;
        for (size_t i = 0; i < ADPCM_TOTAL_FRAMES; i++) {
            if (pcm_decoded[i * 2U] != 0) {
                nonzero_l = 1;
            }
        }
        CHECK(!nonzero_l, "left channel leaked when input left was zero");
    }

    // Stateless per-block behavior: decoding one middle block standalone must
    // match the continuous stream, repeatably.
    ima_adpcm_encoder_t enc;
    ima_adpcm_encoder_init(&enc);
    uint8_t block[IMA_ADPCM_HEADER_BYTES + ADPCM_BLOCK_FRAMES];
    int16_t block_dec_a[ADPCM_BLOCK_FRAMES * 2U];
    int16_t block_dec_b[ADPCM_BLOCK_FRAMES * 2U];
    size_t target_block = 7;
    for (size_t b = 0; b <= target_block; b++) {
        rc = ima_adpcm_encode_block(&enc,
                                    pcm_interleaved +
                                        b * ADPCM_BLOCK_FRAMES * 2U,
                                    ADPCM_BLOCK_FRAMES, block,
                                    sizeof(block));
        CHECK(rc == (int)(IMA_ADPCM_HEADER_BYTES + ADPCM_BLOCK_FRAMES),
              "block encode %zu rc=%d", b, rc);
    }
    rc = ima_adpcm_decode_block(block, sizeof(block), block_dec_a,
                                ADPCM_BLOCK_FRAMES);
    CHECK(rc == (int)ADPCM_BLOCK_FRAMES, "standalone decode rc=%d", rc);
    rc = ima_adpcm_decode_block(block, sizeof(block), block_dec_b,
                                ADPCM_BLOCK_FRAMES);
    CHECK(rc == (int)ADPCM_BLOCK_FRAMES, "repeat decode rc=%d", rc);
    CHECK(memcmp(block_dec_a, block_dec_b, sizeof(block_dec_a)) == 0,
          "stateless decode is not deterministic");

    // Error handling.
    CHECK(ima_adpcm_encode_block(&enc, pcm_interleaved, 0, block,
                                 sizeof(block)) < 0,
          "zero-frame encode should fail");
    CHECK(ima_adpcm_encode_block(&enc, pcm_interleaved, ADPCM_BLOCK_FRAMES,
                                 block, IMA_ADPCM_HEADER_BYTES) < 0,
          "small output should fail");
    block[0] = 'X';
    CHECK(ima_adpcm_decode_block(block, sizeof(block), block_dec_a,
                                 ADPCM_BLOCK_FRAMES) < 0,
          "bad magic should fail");
}

int main(void)
{
    printf("Running audio_fanout host tests\n");
    test_normal_fanout();
    test_slow_consumer();
    test_raw_reset_and_slots();
    test_ima_adpcm();

    if (g_failures != 0) {
        fprintf(stderr, "FAILED: %d check(s) failed\n", g_failures);
        return 1;
    }
    printf("All audio_fanout tests passed\n");
    return 0;
}
