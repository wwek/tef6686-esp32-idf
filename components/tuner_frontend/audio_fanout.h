#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AUDIO_FANOUT_FRAME_BYTES 4U
#define AUDIO_FANOUT_SAMPLE_RATE 48000U
#define AUDIO_FANOUT_DEFAULT_RING_BYTES (128U * 1024U)
#define AUDIO_FANOUT_MAX_CONSUMERS 4U
#define AUDIO_FANOUT_NAME_MAX 16U

// Single-producer, multi-consumer, non-blocking PCM ring buffer.
// Data is 48 kHz / 16-bit stereo little-endian PCM, 4 bytes per frame.
// The producer never waits for consumers; slow consumers are advanced to the
// latest safe window and only their own statistics record the dropped frames.
typedef struct audio_fanout audio_fanout_t;

typedef struct {
    // Ring size in bytes. 0 selects AUDIO_FANOUT_DEFAULT_RING_BYTES.
    // Rounded down to a multiple of AUDIO_FANOUT_FRAME_BYTES.
    size_t ring_bytes;
} audio_fanout_config_t;

typedef struct {
    bool active;
    char name[AUDIO_FANOUT_NAME_MAX];
    uint64_t dropped_frames;
    uint64_t overrun_events;
    uint64_t read_frames;
    size_t buffered_frames;
} audio_fanout_consumer_stats_t;

typedef struct {
    size_t ring_bytes;
    uint64_t written_frames;
    uint64_t buffered_frames;
    size_t active_consumers;
} audio_fanout_stats_t;

// Allocate the fanout context and ring storage. On ESP-IDF the PCM ring and
// raw metadata live in PSRAM when available; on host builds they use heap.
// Returns NULL on invalid arguments or allocation failure.
audio_fanout_t *audio_fanout_create(const audio_fanout_config_t *config);
void audio_fanout_destroy(audio_fanout_t *ctx);

// Register a consumer starting at the current live write position.
// Returns a consumer id in [0, AUDIO_FANOUT_MAX_CONSUMERS) or -1 on failure.
int audio_fanout_register(audio_fanout_t *ctx, const char *name);
// Unregister a consumer id. Returns 0 on success, -1 on invalid id.
int audio_fanout_unregister(audio_fanout_t *ctx, int consumer_id);

// Non-blocking producer write. Accepts only whole 4-byte frames; trailing
// bytes that do not form a complete frame are ignored. Returns the aligned
// number of bytes accepted (which may exceed the ring size when old data is
// replaced; the newest ring-sized window is retained).
size_t audio_fanout_write(audio_fanout_t *ctx, const uint8_t *pcm_bytes,
                          size_t len, bool is_raw);

// Non-blocking consumer read. Returns whole-frame bytes copied and sets
// out_is_raw to the raw/in-order flag of the returned frames. A read stops at
// a raw flag transition so each returned chunk has a single flag value.
// Returns 0 when no data is available or the consumer id is invalid.
size_t audio_fanout_read(audio_fanout_t *ctx, int consumer_id, uint8_t *out_buf,
                         size_t max_bytes, bool *out_is_raw);

// Drop all buffered audio and reset all active consumer cursors/statistics.
void audio_fanout_reset(audio_fanout_t *ctx);

bool audio_fanout_get_consumer_stats(audio_fanout_t *ctx, int consumer_id,
                                     audio_fanout_consumer_stats_t *out);
bool audio_fanout_get_stats(audio_fanout_t *ctx, audio_fanout_stats_t *out);

#ifdef __cplusplus
}
#endif
