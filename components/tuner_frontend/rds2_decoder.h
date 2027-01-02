// Pure-C RDS2 stream demodulator ported from PE5PVB v3.0.0 rds2.cpp.
// Takes high/low bytes (S/E) read from the DSP RDS2 ring, recovers BPSK bits,
// synchronizes 26-bit RDS blocks, and emits complete 4-block groups per stream.
// Host-compilable without ESP-IDF headers.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RDS2_STREAM_COUNT 4U

typedef void (*rds2_group_cb_t)(void *ctx, const uint16_t blocks[4], uint8_t stream);

typedef struct {
    // Costas carrier + bit-clock tracker (upstream Sample()).
    float phase;
    float speed;
    float metric[4];
    float last[4];
    float level;
    float clock;
    float clock_sum;
    float dither;
    uint32_t n;
    uint8_t best;
    bool before;
    // Block synchronizer (upstream Bit()).
    uint32_t shift;
    uint32_t count;
    uint32_t last_at;
    int8_t last_position;
    bool synced;
    uint8_t bad;
    uint8_t have;
    uint16_t group[4];
    // Diagnostic status.
    uint8_t stream;
    uint8_t phase_idx;
    float offset_hz;
    uint32_t bits;
    uint32_t words;
    uint32_t groups;
    uint32_t errors;
    uint32_t block_counts[5];
    // Callback.
    rds2_group_cb_t on_group;
    void *cb_ctx;
} rds2_decoder_t;

typedef struct {
    bool synced;
    uint8_t stream;
    uint8_t phase_idx;
    float offset_hz;
    float level;
    uint32_t bits;
    uint32_t words;
    uint32_t groups;
    uint32_t errors;
    uint32_t block_counts[5];
} rds2_decoder_status_t;

void rds2_decoder_init(rds2_decoder_t *d, rds2_group_cb_t cb, void *ctx);
// Full reset (station change): demod, block sync and statistics.
void rds2_decoder_reset(rds2_decoder_t *d);
// Soft restart (stream switch): clear Costas/block sync, keep stream and counters.
void rds2_decoder_restart(rds2_decoder_t *d);
void rds2_decoder_set_stream(rds2_decoder_t *d, uint8_t stream);
void rds2_decoder_feed_word(rds2_decoder_t *d, uint16_t word);
void rds2_decoder_get_status(const rds2_decoder_t *d, rds2_decoder_status_t *out);
// Compute next nominal+tracked bit-clock step command (upstream dither logic).
int16_t rds2_decoder_next_step(rds2_decoder_t *d, float nominal_step);
// Nominal step from MPX frame rate (speed*1125/64/8 frames/s).
float rds2_decoder_nominal_step(float frames_per_sec);
