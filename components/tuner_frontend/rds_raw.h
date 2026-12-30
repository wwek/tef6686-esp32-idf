// Pure-C weak-signal RDS raw 104-bit bitstream decoder (RdsRaw).
// Ported from PE5PVB TEF6686_ESP32 v3.0.0 rdsraw.{h,cpp}.
// Collects evidence across all 104 block-A bit phases simultaneously, performs
// differential reading-error repair with history verification, and coherently
// accumulates repeated weak-signal PI, PS, and RadioText blocks.
// Host-compilable without ESP-IDF headers.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define RDS_RAW_BLOCK_BITS  26U
#define RDS_RAW_GROUP_BITS  104U
#define RDS_RAW_SUM_BITS    27U
#define RDS_RAW_SUM_COUNT   (104U + 4U + 16U * 2U)
#define RDS_RAW_QUEUE_SIZE  32U
#define RDS_RAW_MEMORY_SIZE 128U
#define RDS_RAW_PAST_WORDS  27U

typedef struct {
    uint16_t block[4];
    // 2 bits per block, A first (bits 7..6 = A, 5..4 = B, 3..2 = C, 1..0 = D):
    // 0 = good, 1 = repaired/accumulated and verified, 2 = doubtful, 3 = no data.
    uint8_t errors;
} rds_raw_group_t;

// Repeats of the same 27-level block coherently summed.
// Exclusively 32-bit fields so ESP32 MALLOC_CAP_32BIT (IRAM heap) is safe.
typedef struct {
    volatile int32_t total[RDS_RAW_SUM_BITS];
    volatile int32_t power; // Noise variance proxy scaled by 2^20
} rds_raw_sum_t;

typedef struct {
    uint32_t shift;
    uint32_t count;
    uint32_t last_hit;
    uint32_t delivered;
    uint32_t past[RDS_RAW_PAST_WORDS];
    int16_t evidence[RDS_RAW_GROUP_BITS];
    uint32_t history;
    uint16_t memory[4][RDS_RAW_MEMORY_SIZE];
    uint8_t memory_used[4];
    uint8_t memory_next[4];
    uint16_t station;
    uint8_t station_score;
    uint16_t service;
    uint16_t service_seen;
    uint32_t levels;
    rds_raw_sum_t *positions; // 104 PI + 4 PS + 32 RT coherent accumulators
    rds_raw_sum_t *name;
    rds_raw_sum_t (*text)[2];
    uint32_t sum_count;
    uint32_t found_at;
    uint16_t found_station;
    uint16_t data_station;
    uint8_t found_position;
    uint8_t found_times;
    bool summed;
    uint8_t summed_errors;
    uint8_t summed_doubt;
    uint8_t text_flag;
    uint32_t words[4];
    uint8_t phase;
    bool locked;
    bool started;
    bool confirmed;
    rds_raw_group_t current;
    rds_raw_group_t queue[RDS_RAW_QUEUE_SIZE];
    uint8_t head;
    uint8_t tail;
} rds_raw_t;

void rds_raw_init(rds_raw_t *ctx);
void rds_raw_deinit(rds_raw_t *ctx);
// Full station clear (new frequency / band change).
void rds_raw_clear(rds_raw_t *ctx);
// Re-sync after dropped bits while retaining learned station memory & data.
void rds_raw_reset(rds_raw_t *ctx);
// Feed 32 raw demodulator bits, MSB (oldest bit) first.
void rds_raw_add(rds_raw_t *ctx, uint32_t bits);
// Pop next decoded group from internal FIFO.
bool rds_raw_get(rds_raw_t *ctx, rds_raw_group_t *group);
bool rds_raw_synced(const rds_raw_t *ctx);
// True when pi came out of multi-group coherent block-A accumulation.
bool rds_raw_pi_sure(const rds_raw_t *ctx, uint16_t pi);

// Helper for host simulation / unit tests: build a valid 26-bit RDS block
// (block_num: 0=A, 1=B, 2=C, 3=D, 4=C').
uint32_t rds_raw_make_block(uint8_t block_num, uint16_t data);
