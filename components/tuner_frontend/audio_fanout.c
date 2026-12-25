#include "audio_fanout.h"

#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

#ifdef ESP_PLATFORM
static const char *TAG = "audio_fanout";

typedef portMUX_TYPE audio_fanout_lock_t;
#define AUDIO_FANOUT_LOCK_INIT(lock) portMUX_INITIALIZE(&(lock))
#define AUDIO_FANOUT_LOCK_ENTER(lock) portENTER_CRITICAL(&(lock))
#define AUDIO_FANOUT_LOCK_EXIT(lock) portEXIT_CRITICAL(&(lock))
#define AUDIO_FANOUT_LOCK_DESTROY(lock) ((void)(lock))
#else
#include <pthread.h>

typedef pthread_mutex_t audio_fanout_lock_t;
#define AUDIO_FANOUT_LOCK_INIT(lock) pthread_mutex_init(&(lock), NULL)
#define AUDIO_FANOUT_LOCK_ENTER(lock) pthread_mutex_lock(&(lock))
#define AUDIO_FANOUT_LOCK_EXIT(lock) pthread_mutex_unlock(&(lock))
#define AUDIO_FANOUT_LOCK_DESTROY(lock) pthread_mutex_destroy(&(lock))
#endif

typedef struct {
    bool active;
    bool inflight_active;
    uint64_t read_pos;
    uint64_t inflight_start;
    size_t inflight_frames;
    char name[AUDIO_FANOUT_NAME_MAX];
    uint64_t dropped_frames;
    uint64_t overrun_events;
    uint64_t read_frames;
} audio_fanout_consumer_t;

struct audio_fanout {
    uint8_t *ring;
    uint8_t *raw_flags;
    size_t ring_bytes;
    size_t capacity_frames;
    uint64_t write_pos;
    uint64_t written_frames;
    audio_fanout_consumer_t consumers[AUDIO_FANOUT_MAX_CONSUMERS];
    audio_fanout_lock_t lock;
};

static void *audio_fanout_alloc_internal(size_t size)
{
#ifdef ESP_PLATFORM
    return heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#else
    return calloc(1, size);
#endif
}

static void *audio_fanout_alloc_ring(size_t size)
{
#ifdef ESP_PLATFORM
    void *ptr = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!ptr) {
        ptr = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (ptr) {
            ESP_LOGW(TAG, "PSRAM allocation of %u bytes failed, fell back to internal RAM",
                     (unsigned)size);
        }
    }
    if (ptr) {
        memset(ptr, 0, size);
    }
    return ptr;
#else
    return calloc(1, size);
#endif
}

static void audio_fanout_free(void *ptr)
{
#ifdef ESP_PLATFORM
    heap_caps_free(ptr);
#else
    free(ptr);
#endif
}

// Scan the contiguous run of identical raw flags starting at `start_idx`.
// Uses an incrementing wrap index and byte-wide skips to keep the spinlock
// critical section short (no per-frame 64-bit modulo or PSRAM byte reads).
static size_t audio_fanout_raw_run_locked(const audio_fanout_t *ctx,
                                          size_t start_idx,
                                          size_t want_frames,
                                          bool *out_raw)
{
    const size_t cap = ctx->capacity_frames;
    const bool raw = ((ctx->raw_flags[start_idx >> 3] >> (start_idx & 7U)) & 1U) != 0;
    *out_raw = raw;
    size_t frames = 1;
    if (want_frames <= 1) {
        return frames;
    }
    size_t remaining = want_frames - 1;
    size_t idx = start_idx + 1;
    if (idx == cap) {
        idx = 0;
    }
    while (remaining > 0) {
        if ((idx & 7U) == 0 && remaining >= 8 && idx + 8 <= cap) {
            uint8_t byte = ctx->raw_flags[idx >> 3];
            bool uniform = raw ? (byte == 0xFFU) : (byte == 0x00U);
            if (uniform) {
                idx += 8;
                if (idx == cap) {
                    idx = 0;
                }
                frames += 8;
                remaining -= 8;
                continue;
            }
        }
        bool bit = ((ctx->raw_flags[idx >> 3] >> (idx & 7U)) & 1U) != 0;
        if (bit != raw) {
            break;
        }
        frames++;
        remaining--;
        idx++;
        if (idx == cap) {
            idx = 0;
        }
    }
    return frames;
}

static void audio_fanout_copy_name(char *dst, const char *src)
{
    size_t i = 0;
    if (src) {
        for (; i + 1 < AUDIO_FANOUT_NAME_MAX && src[i] != '\0'; i++) {
            dst[i] = src[i];
        }
    }
    dst[i] = '\0';
}

// Called under the lock before the producer overwrites the oldest ring region.
// Advances only lagging consumers and revokes in-flight reads that overlap the
// overwrite window. The producer itself never waits on any consumer.
static void audio_fanout_advance_consumers_locked(audio_fanout_t *ctx,
                                                  uint64_t new_write_pos)
{
    uint64_t oldest = new_write_pos > ctx->ring_bytes
                          ? new_write_pos - ctx->ring_bytes
                          : 0;

    for (size_t i = 0; i < AUDIO_FANOUT_MAX_CONSUMERS; i++) {
        audio_fanout_consumer_t *c = &ctx->consumers[i];
        if (!c->active) {
            continue;
        }

        if (c->inflight_active && oldest > c->inflight_start) {
            c->inflight_active = false;
            c->dropped_frames += c->inflight_frames;
            c->overrun_events++;
        }

        if (c->read_pos < oldest) {
            uint64_t skipped = oldest - c->read_pos;
            c->read_pos = oldest;
            c->dropped_frames += skipped / AUDIO_FANOUT_FRAME_BYTES;
            c->overrun_events++;
        }
    }
}

audio_fanout_t *audio_fanout_create(const audio_fanout_config_t *config)
{
    size_t ring_bytes = (config && config->ring_bytes != 0)
                            ? config->ring_bytes
                            : AUDIO_FANOUT_DEFAULT_RING_BYTES;
    ring_bytes -= ring_bytes % AUDIO_FANOUT_FRAME_BYTES;
    if (ring_bytes < AUDIO_FANOUT_FRAME_BYTES * 4U) {
        return NULL;
    }

    audio_fanout_t *ctx = (audio_fanout_t *)audio_fanout_alloc_internal(sizeof(*ctx));
    if (!ctx) {
#ifdef ESP_PLATFORM
        ESP_LOGE(TAG, "failed to allocate fanout context");
#endif
        return NULL;
    }
    memset(ctx, 0, sizeof(*ctx));

    ctx->ring_bytes = ring_bytes;
    ctx->capacity_frames = ring_bytes / AUDIO_FANOUT_FRAME_BYTES;
    ctx->ring = (uint8_t *)audio_fanout_alloc_ring(ring_bytes);
    ctx->raw_flags = (uint8_t *)audio_fanout_alloc_ring(
        (ctx->capacity_frames + 7U) / 8U);
    if (!ctx->ring || !ctx->raw_flags) {
#ifdef ESP_PLATFORM
        ESP_LOGE(TAG, "failed to allocate %u byte audio ring", (unsigned)ring_bytes);
#endif
        audio_fanout_free(ctx->ring);
        audio_fanout_free(ctx->raw_flags);
        audio_fanout_free(ctx);
        return NULL;
    }

    AUDIO_FANOUT_LOCK_INIT(ctx->lock);
    return ctx;
}

void audio_fanout_destroy(audio_fanout_t *ctx)
{
    if (!ctx) {
        return;
    }
    AUDIO_FANOUT_LOCK_DESTROY(ctx->lock);
    audio_fanout_free(ctx->ring);
    audio_fanout_free(ctx->raw_flags);
    audio_fanout_free(ctx);
}

int audio_fanout_register(audio_fanout_t *ctx, const char *name)
{
    if (!ctx) {
        return -1;
    }

    int id = -1;
    AUDIO_FANOUT_LOCK_ENTER(ctx->lock);
    for (size_t i = 0; i < AUDIO_FANOUT_MAX_CONSUMERS; i++) {
        if (!ctx->consumers[i].active) {
            audio_fanout_consumer_t *c = &ctx->consumers[i];
            memset(c, 0, sizeof(*c));
            c->active = true;
            c->read_pos = ctx->write_pos;
            audio_fanout_copy_name(c->name, name);
            id = (int)i;
            break;
        }
    }
    AUDIO_FANOUT_LOCK_EXIT(ctx->lock);
    return id;
}

int audio_fanout_unregister(audio_fanout_t *ctx, int consumer_id)
{
    if (!ctx || consumer_id < 0 ||
        consumer_id >= (int)AUDIO_FANOUT_MAX_CONSUMERS) {
        return -1;
    }

    AUDIO_FANOUT_LOCK_ENTER(ctx->lock);
    audio_fanout_consumer_t *c = &ctx->consumers[consumer_id];
    if (!c->active) {
        AUDIO_FANOUT_LOCK_EXIT(ctx->lock);
        return -1;
    }
    c->active = false;
    c->inflight_active = false;
    AUDIO_FANOUT_LOCK_EXIT(ctx->lock);
    return 0;
}

size_t audio_fanout_write(audio_fanout_t *ctx, const uint8_t *pcm_bytes,
                          size_t len, bool is_raw)
{
    if (!ctx || !pcm_bytes || len < AUDIO_FANOUT_FRAME_BYTES) {
        return 0;
    }

    size_t aligned_len = len - (len % AUDIO_FANOUT_FRAME_BYTES);
    if (aligned_len == 0) {
        return 0;
    }

    // If the producer writes more than the ring capacity in one call, only the
    // newest ring-sized window can survive. The skipped prefix still advances
    // absolute positions so lagging consumers are accounted for correctly.
    size_t keep_bytes = aligned_len;
    size_t skipped = 0;
    if (keep_bytes > ctx->ring_bytes) {
        skipped = keep_bytes - ctx->ring_bytes;
        keep_bytes = ctx->ring_bytes;
    }
    const uint8_t *src = pcm_bytes + skipped;

    uint64_t start_pos = ctx->write_pos + skipped;
    uint64_t new_write_pos = start_pos + keep_bytes;

    AUDIO_FANOUT_LOCK_ENTER(ctx->lock);
    audio_fanout_advance_consumers_locked(ctx, new_write_pos);
    AUDIO_FANOUT_LOCK_EXIT(ctx->lock);

    // PCM copy and raw-flag update happen outside the critical section.
    size_t offset = (size_t)(start_pos % ctx->ring_bytes);
    size_t first = ctx->ring_bytes - offset;
    if (first > keep_bytes) {
        first = keep_bytes;
    }
    memcpy(ctx->ring + offset, src, first);
    if (keep_bytes > first) {
        memcpy(ctx->ring, src + first, keep_bytes - first);
    }

    uint64_t start_frame = start_pos / AUDIO_FANOUT_FRAME_BYTES;
    size_t frames = keep_bytes / AUDIO_FANOUT_FRAME_BYTES;
    size_t raw_idx = (size_t)(start_frame % ctx->capacity_frames);
    for (size_t i = 0; i < frames; i++) {
        uint8_t mask = (uint8_t)(1U << (raw_idx & 7U));
        if (is_raw) {
            ctx->raw_flags[raw_idx >> 3] |= mask;
        } else {
            ctx->raw_flags[raw_idx >> 3] &= (uint8_t)~mask;
        }
        raw_idx++;
        if (raw_idx == ctx->capacity_frames) {
            raw_idx = 0;
        }
    }

    AUDIO_FANOUT_LOCK_ENTER(ctx->lock);
    ctx->write_pos = new_write_pos;
    ctx->written_frames += aligned_len / AUDIO_FANOUT_FRAME_BYTES;
    AUDIO_FANOUT_LOCK_EXIT(ctx->lock);

    return aligned_len;
}

size_t audio_fanout_read(audio_fanout_t *ctx, int consumer_id, uint8_t *out_buf,
                         size_t max_bytes, bool *out_is_raw)
{
    if (out_is_raw) {
        *out_is_raw = false;
    }
    if (!ctx || !out_buf || max_bytes < AUDIO_FANOUT_FRAME_BYTES ||
        consumer_id < 0 || consumer_id >= (int)AUDIO_FANOUT_MAX_CONSUMERS) {
        return 0;
    }

    uint64_t start_pos = 0;
    size_t read_bytes = 0;
    bool raw_flag = false;

    AUDIO_FANOUT_LOCK_ENTER(ctx->lock);
    audio_fanout_consumer_t *c = &ctx->consumers[consumer_id];
    if (!c->active) {
        AUDIO_FANOUT_LOCK_EXIT(ctx->lock);
        return 0;
    }

    uint64_t available = ctx->write_pos > c->read_pos
                             ? ctx->write_pos - c->read_pos
                             : 0;
    size_t available_frames = (size_t)(available / AUDIO_FANOUT_FRAME_BYTES);
    size_t want_frames = max_bytes / AUDIO_FANOUT_FRAME_BYTES;
    if (available_frames == 0 || want_frames == 0) {
        AUDIO_FANOUT_LOCK_EXIT(ctx->lock);
        return 0;
    }
    if (want_frames > available_frames) {
        want_frames = available_frames;
    }

    uint64_t start_frame = c->read_pos / AUDIO_FANOUT_FRAME_BYTES;
    size_t start_idx = (size_t)(start_frame % ctx->capacity_frames);
    size_t frames = audio_fanout_raw_run_locked(ctx, start_idx, want_frames,
                                                &raw_flag);

    start_pos = c->read_pos;
    read_bytes = frames * AUDIO_FANOUT_FRAME_BYTES;
    c->read_pos = start_pos + read_bytes;
    c->inflight_active = true;
    c->inflight_start = start_pos;
    c->inflight_frames = frames;
    AUDIO_FANOUT_LOCK_EXIT(ctx->lock);

    // PCM copy happens outside the critical section.
    size_t offset = (size_t)(start_pos % ctx->ring_bytes);
    size_t first = ctx->ring_bytes - offset;
    if (first > read_bytes) {
        first = read_bytes;
    }
    memcpy(out_buf, ctx->ring + offset, first);
    if (read_bytes > first) {
        memcpy(out_buf + first, ctx->ring, read_bytes - first);
    }

    AUDIO_FANOUT_LOCK_ENTER(ctx->lock);
    c = &ctx->consumers[consumer_id];
    bool valid = c->active && c->inflight_active &&
                 c->inflight_start == start_pos;
    if (valid) {
        c->inflight_active = false;
        c->read_frames += frames;
    }
    AUDIO_FANOUT_LOCK_EXIT(ctx->lock);

    if (!valid) {
        // Producer lapped this in-flight read and already counted the frames as
        // dropped; discard the possibly torn copy.
        return 0;
    }
    if (out_is_raw) {
        *out_is_raw = raw_flag;
    }
    return read_bytes;
}

void audio_fanout_reset(audio_fanout_t *ctx)
{
    if (!ctx) {
        return;
    }

    AUDIO_FANOUT_LOCK_ENTER(ctx->lock);
    ctx->write_pos = 0;
    ctx->written_frames = 0;
    for (size_t i = 0; i < AUDIO_FANOUT_MAX_CONSUMERS; i++) {
        audio_fanout_consumer_t *c = &ctx->consumers[i];
        if (!c->active) {
            continue;
        }
        c->read_pos = 0;
        c->inflight_active = false;
        c->inflight_start = 0;
        c->inflight_frames = 0;
        c->dropped_frames = 0;
        c->overrun_events = 0;
        c->read_frames = 0;
    }
    AUDIO_FANOUT_LOCK_EXIT(ctx->lock);
}

bool audio_fanout_get_consumer_stats(audio_fanout_t *ctx, int consumer_id,
                                     audio_fanout_consumer_stats_t *out)
{
    if (!ctx || !out || consumer_id < 0 ||
        consumer_id >= (int)AUDIO_FANOUT_MAX_CONSUMERS) {
        return false;
    }

    bool ok = false;
    AUDIO_FANOUT_LOCK_ENTER(ctx->lock);
    const audio_fanout_consumer_t *c = &ctx->consumers[consumer_id];
    if (c->active) {
        memset(out, 0, sizeof(*out));
        out->active = true;
        memcpy(out->name, c->name, sizeof(out->name));
        out->name[AUDIO_FANOUT_NAME_MAX - 1] = '\0';
        out->dropped_frames = c->dropped_frames;
        out->overrun_events = c->overrun_events;
        out->read_frames = c->read_frames;
        uint64_t buffered = ctx->write_pos > c->read_pos
                                ? ctx->write_pos - c->read_pos
                                : 0;
        out->buffered_frames = (size_t)(buffered / AUDIO_FANOUT_FRAME_BYTES);
        ok = true;
    }
    AUDIO_FANOUT_LOCK_EXIT(ctx->lock);
    return ok;
}

bool audio_fanout_get_stats(audio_fanout_t *ctx, audio_fanout_stats_t *out)
{
    if (!ctx || !out) {
        return false;
    }

    AUDIO_FANOUT_LOCK_ENTER(ctx->lock);
    memset(out, 0, sizeof(*out));
    out->ring_bytes = ctx->ring_bytes;
    out->written_frames = ctx->written_frames;
    uint64_t retained = ctx->write_pos;
    if (retained > ctx->ring_bytes) {
        retained = ctx->ring_bytes;
    }
    out->buffered_frames = (size_t)(retained / AUDIO_FANOUT_FRAME_BYTES);
    for (size_t i = 0; i < AUDIO_FANOUT_MAX_CONSUMERS; i++) {
        if (ctx->consumers[i].active) {
            out->active_consumers++;
        }
    }
    AUDIO_FANOUT_LOCK_EXIT(ctx->lock);
    return true;
}
