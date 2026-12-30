#include "rds_raw.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#define HOLD_BLOCKS      13U
#define LOST_BLOCKS      66U      // ~1.5 seconds without a good block
#define SYNC_EVIDENCE    140
#define MAX_EVIDENCE     250
#define REPAIR_LIMIT     130
#define STATION_LEAK     32U
#define DATA_LEAK        8U
#define STATION_QUALITY  1.95f
#define DATA_QUALITY     1.8f
#define B_ERRORS         3U
#define SERVICE_BITS     0x07E0U
#define NO_REPAIR        255U
#define POWER_SCALE      1048576.0f

typedef enum {
    REPAIR_CLEAN = 0,
    REPAIR_SINGLE = 1,
    REPAIR_DOUBLE = 2,
    REPAIR_NONE = 3,
} rds_repair_t;

static const int16_t s_evidence_delta[4] = { 53, 22, 6, -7 };
static const uint16_t s_offsets[5] = { 0x0FCU, 0x198U, 0x168U, 0x1B4U, 0x350U };
static uint8_t s_repairs[1024];
static bool s_repairs_ready;
static uint32_t s_type_levels[32];
static uint32_t s_low_levels[32];
static bool s_match_tables_ready;

static uint16_t compute_syndrome(uint32_t word)
{
    for (int i = (int)RDS_RAW_BLOCK_BITS - 1; i >= 10; i--) {
        if ((word & (1UL << i)) != 0UL) {
            word ^= 0x5B9UL << (i - 10);
        }
    }
    return (uint16_t)word;
}

static uint32_t reading_error_mask(uint8_t place)
{
    return ((3UL << place) >> 1) & 0x3FFFFFFUL;
}

static void build_repairs(void)
{
    if (s_repairs_ready) {
        return;
    }
    memset(s_repairs, NO_REPAIR, sizeof(s_repairs));
    s_repairs[0] = 0U;
    for (uint8_t i = 0; i < 27U; i++) {
        s_repairs[compute_syndrome(reading_error_mask(i))] = (uint8_t)(1U + i);
    }
    for (uint8_t dist = 1U; dist <= 3U; dist++) {
        for (uint8_t i = 0; (uint8_t)(i + dist) < 27U; i++) {
            uint16_t syn = compute_syndrome(reading_error_mask(i) ^ reading_error_mask((uint8_t)(i + dist)));
            if (s_repairs[syn] == NO_REPAIR) {
                s_repairs[syn] = (uint8_t)(1U + 27U * dist + i);
            }
        }
    }
    s_repairs_ready = true;
}

uint32_t rds_raw_make_block(uint8_t block_num, uint16_t data)
{
    if (block_num > 4U) {
        block_num = 0U;
    }
    uint32_t word = (uint32_t)data << 10;
    return word | (uint32_t)(compute_syndrome(word) ^ s_offsets[block_num]);
}

static uint32_t to_levels(uint32_t word)
{
    uint32_t result = 0U;
    uint32_t level = 0U;
    for (int i = (int)RDS_RAW_BLOCK_BITS - 1; i >= 0; i--) {
        level ^= (word >> i) & 1U;
        result = (result << 1) | level;
    }
    return result;
}

static uint8_t reading_errors(uint32_t one, uint32_t other)
{
    uint8_t errs = (uint8_t)__builtin_popcount(to_levels(one ^ other));
    return (errs <= 13U) ? errs : (uint8_t)(27U - errs);
}

static rds_raw_sum_t *alloc_sums(void)
{
    const size_t bytes = (size_t)RDS_RAW_SUM_COUNT * sizeof(rds_raw_sum_t);
#ifdef ESP_PLATFORM
    // Prefer PSRAM when available; fall back to 32-bit IRAM heap (freeing 8-bit
    // DRAM on classic ESP32), then internal 8-bit DRAM as a final fallback.
    rds_raw_sum_t *p = (rds_raw_sum_t *)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == NULL) {
        p = (rds_raw_sum_t *)heap_caps_malloc(bytes, MALLOC_CAP_32BIT);
    }
    if (p == NULL) {
        p = (rds_raw_sum_t *)heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    return p;
#else
    return (rds_raw_sum_t *)malloc(bytes);
#endif
}

static void free_sums(rds_raw_sum_t *p)
{
    if (p == NULL) {
        return;
    }
#ifdef ESP_PLATFORM
    heap_caps_free(p);
#else
    free(p);
#endif
}

static void sum_clear(rds_raw_sum_t *sum)
{
    for (uint8_t i = 0; i < RDS_RAW_SUM_BITS; i++) {
        sum->total[i] = 0;
    }
    sum->power = 0;
}

static uint32_t sum_add(rds_raw_sum_t *sum, uint32_t levels, uint8_t leak)
{
    int32_t same = 0;
    for (uint8_t i = 0; i < RDS_RAW_SUM_BITS; i++) {
        int32_t v = sum->total[i];
        same += ((levels >> i) & 1U) ? v : -v;
    }
    if (same < 0) {
        levels = ~levels;
    }
    uint32_t result = 0U;
    for (int i = (int)RDS_RAW_SUM_BITS - 1; i >= 0; i--) {
        int32_t v = sum->total[i];
        v += (((levels >> i) & 1U) ? 128 : -128) - (v / (int32_t)leak);
        sum->total[i] = v;
        result = (result << 1) | (v > 0 ? 1U : 0U);
    }
    float keep = 1.0f - (1.0f / (float)leak);
    sum->power = (int32_t)((float)sum->power * keep * keep + POWER_SCALE);
    return (result ^ (result >> 1)) & 0x3FFFFFFU;
}

static float sum_quality(const rds_raw_sum_t *sum)
{
    float noise = (float)sum->power / POWER_SCALE;
    if (noise <= 0.0f) {
        return 0.0f;
    }
    int32_t acc = 0;
    for (uint8_t i = 0; i < RDS_RAW_SUM_BITS; i++) {
        int32_t v = sum->total[i];
        acc += (v < 0) ? -v : v;
    }
    return (float)acc / ((float)RDS_RAW_SUM_BITS * 128.0f * sqrtf(noise));
}

static void clear_positions(rds_raw_t *ctx)
{
    if (ctx->positions != NULL) {
        for (uint8_t i = 0; i < RDS_RAW_GROUP_BITS; i++) {
            sum_clear(&ctx->positions[i]);
        }
    }
    ctx->sum_count = 0U;
    ctx->found_times = 0U;
    ctx->summed_errors = 0U;
    ctx->summed_doubt = 0U;
    ctx->summed = false;
}

static void clear_data(rds_raw_t *ctx)
{
    ctx->text_flag = 2U;
    if (ctx->positions == NULL) {
        return;
    }
    for (uint8_t i = 0; i < 4U; i++) {
        sum_clear(&ctx->name[i]);
    }
    for (uint8_t i = 0; i < 16U; i++) {
        for (uint8_t j = 0; j < 2U; j++) {
            sum_clear(&ctx->text[i][j]);
        }
    }
}

static rds_repair_t repair_block(uint8_t number, uint16_t syndrome, uint32_t *wrong)
{
    uint8_t entry = s_repairs[syndrome ^ s_offsets[number]];
    if (number == 2U) {
        // Version B groups use offset word C' in block C.
        uint8_t other = s_repairs[syndrome ^ s_offsets[4]];
        if (other < entry) {
            entry = other;
        }
    }
    *wrong = 0U;
    if (entry == 0U) {
        return REPAIR_CLEAN;
    }
    if (entry == NO_REPAIR) {
        return REPAIR_NONE;
    }
    uint8_t dist = (uint8_t)((entry - 1U) / 27U);
    uint8_t place = (uint8_t)((entry - 1U) % 27U);
    *wrong = reading_error_mask(place);
    if (dist == 0U) {
        return REPAIR_SINGLE;
    }
    *wrong ^= reading_error_mask((uint8_t)(place + dist));
    return REPAIR_DOUBLE;
}

static bool is_known(const rds_raw_t *ctx, uint8_t number, uint16_t data)
{
    if (number == 0U) {
        return data == ctx->station && ctx->station_score >= 2U;
    }
    for (uint8_t i = 0; i < ctx->memory_used[number]; i++) {
        if (ctx->memory[number][i] == data) {
            return true;
        }
    }
    return false;
}

static uint32_t word_at(const rds_raw_t *ctx, uint32_t end)
{
    uint32_t word = 0U;
    for (uint32_t i = end - RDS_RAW_BLOCK_BITS; i != end; i++) {
        uint8_t filled = ((i / 32U) == ((ctx->count - 1U) / 32U))
                             ? (uint8_t)(((ctx->count - 1U) % 32U) + 1U)
                             : 32U;
        uint32_t bit = (ctx->past[(i / 32U) % RDS_RAW_PAST_WORDS] >> (filled - 1U - (i % 32U))) & 1U;
        word = (word << 1) | bit;
    }
    return word;
}

static bool match_b(rds_raw_t *ctx)
{
    if (ctx->service == 0xFFFFU || ctx->words[1] == 0U) {
        return false;
    }
    if (!s_match_tables_ready) {
        uint32_t base = rds_raw_make_block(1U, 0U);
        for (uint8_t i = 0; i < 32U; i++) {
            s_type_levels[i] = to_levels(rds_raw_make_block(1U, (uint16_t)(i << 11)) ^ base);
            s_low_levels[i] = to_levels(rds_raw_make_block(1U, i) ^ base);
        }
        s_match_tables_ready = true;
    }

    uint32_t possible[32];
    for (uint8_t i = 0; i < 32U; i++) {
        possible[i] = (i <= 1U || i == 4U) ? 0xFFFFFFFFUL : 0UL;
    }
    for (uint8_t i = 0; i < ctx->memory_used[1]; i++) {
        uint16_t data = ctx->memory[1][i];
        if ((data & SERVICE_BITS) == ctx->service) {
            possible[data >> 11] |= 1UL << (data & 0x1FU);
        }
    }

    uint32_t received = to_levels(ctx->words[1] ^ rds_raw_make_block(1U, ctx->service));
    uint8_t best = 27U;
    uint8_t second = 27U;
    uint8_t other = 27U;
    uint16_t found = 0U;
    for (uint8_t i = 0; i < 32U; i++) {
        for (uint8_t j = 0; j < 32U; j++) {
            uint8_t errs = (uint8_t)__builtin_popcount(received ^ s_type_levels[i] ^ s_low_levels[j]);
            if (errs > 13U) {
                errs = (uint8_t)(27U - errs);
            }
            if (((possible[i] >> j) & 1UL) == 0UL) {
                if (errs < other) {
                    other = errs;
                }
            } else if (errs < best) {
                second = best;
                best = errs;
                found = (uint16_t)(ctx->service | ((uint16_t)i << 11) | j);
            } else if (errs < second) {
                second = errs;
            }
        }
    }
    if (best > B_ERRORS || second < (uint8_t)(best + 2U) || other <= best) {
        return false;
    }
    ctx->current.block[1] = found;
    ctx->current.errors = (uint8_t)((ctx->current.errors & 0xCFU) | (1U << 4));
    return true;
}

static void sum_data(rds_raw_t *ctx, uint8_t number, rds_raw_sum_t *sum)
{
    uint8_t place = (uint8_t)(6U - 2U * number);
    uint8_t level = (uint8_t)((ctx->current.errors >> place) & 3U);
    uint32_t word = sum_add(sum, to_levels(ctx->words[number]), DATA_LEAK);
    bool usable = (compute_syndrome(word) == s_offsets[number]) &&
                  (sum_quality(sum) >= DATA_QUALITY);
    if (level <= (usable ? 0U : 1U)) {
        uint32_t good = rds_raw_make_block(number, ctx->current.block[number]);
        if (word != good) {
            if (number == 3U && (ctx->current.block[1] >> 12) == 0U &&
                sum_quality(sum) > DATA_QUALITY) {
                for (uint8_t i = 0; i < 4U; i++) {
                    sum_clear(&ctx->name[i]);
                }
            }
            sum_clear(sum);
            (void)sum_add(sum, to_levels(good), DATA_LEAK);
            (void)sum_add(sum, to_levels(good), DATA_LEAK);
        }
        return;
    }
    if (!usable) {
        return;
    }
    ctx->current.block[number] = (uint16_t)(word >> 10);
    ctx->current.errors = (uint8_t)((ctx->current.errors & ~(3U << place)) | (1U << place));
}

static void finish_group(rds_raw_t *ctx)
{
    if (ctx->summed && ctx->phase == ctx->found_position && (ctx->current.errors >> 6) > 1U) {
        ctx->current.block[0] = ctx->found_station;
        ctx->current.errors = (uint8_t)((ctx->current.errors & 0x3FU) | (1U << 6));
    } else if (ctx->summed && ctx->phase == ctx->found_position &&
               ctx->current.block[0] != ctx->found_station) {
        ctx->current.errors = (uint8_t)((ctx->current.errors & 0x3FU) | (2U << 6));
    }
    if ((((ctx->current.errors >> 4) & 3U) > 1U && !match_b(ctx)) || ctx->positions == NULL) {
        return;
    }
    uint16_t b = ctx->current.block[1];
    uint8_t type = (uint8_t)(b >> 12);
    if (type == 0U) {
        sum_data(ctx, 3U, &ctx->name[b & 3U]);
    } else if (type == 2U && (b & 0x0800U) == 0U) {
        uint8_t flag = (uint8_t)((b >> 4) & 1U);
        if (flag != ctx->text_flag) {
            for (uint8_t i = 0; i < 16U; i++) {
                for (uint8_t j = 0; j < 2U; j++) {
                    sum_clear(&ctx->text[i][j]);
                }
            }
            ctx->text_flag = flag;
        }
        sum_data(ctx, 2U, &ctx->text[b & 15U][0]);
        sum_data(ctx, 3U, &ctx->text[b & 15U][1]);
    }
}

static void add_block(rds_raw_t *ctx, uint8_t number, uint32_t word, uint32_t end)
{
    uint32_t wrong = 0U;
    rds_repair_t result = repair_block(number, compute_syndrome(word), &wrong);
    uint16_t data = (uint16_t)((word ^ wrong) >> 10);
    ctx->history = (ctx->history << 1) | (result == REPAIR_CLEAN ? 1U : 0U);

    uint8_t level = 3U;
    if (result != REPAIR_NONE) {
        bool seen = is_known(ctx, number, data);
        switch (result) {
        case REPAIR_CLEAN:
            level = (seen || __builtin_popcount(ctx->history) >= 4) ? 0U : 1U;
            break;
        case REPAIR_SINGLE:
            level = seen ? 1U : 2U;
            break;
        default:
            level = seen ? 1U : 3U;
            break;
        }
        if (number == 0U) {
            uint8_t weight = (result == REPAIR_CLEAN) ? 3U : 1U;
            if (data == ctx->station) {
                ctx->station_score = (ctx->station_score + weight < 20U)
                                         ? (uint8_t)(ctx->station_score + weight)
                                         : 20U;
            } else if (ctx->station_score > weight) {
                ctx->station_score = (uint8_t)(ctx->station_score - weight);
            } else {
                ctx->station = data;
                ctx->station_score = weight;
            }
            if (seen) {
                ctx->confirmed = true;
            }
        }
        if (number == 1U && (result == REPAIR_CLEAN || (result == REPAIR_SINGLE && seen))) {
            if ((data & SERVICE_BITS) == ctx->service_seen) {
                ctx->service = ctx->service_seen;
            }
            ctx->service_seen = (uint16_t)(data & SERVICE_BITS);
        }
        if (number > 0U &&
            (result == REPAIR_CLEAN || (result == REPAIR_SINGLE && (seen || number > 1U)))) {
            uint8_t i = 0U;
            while (i < ctx->memory_used[number] && ctx->memory[number][i] != data) {
                i++;
            }
            if (i == ctx->memory_used[number]) {
                ctx->memory[number][ctx->memory_next[number]] = data;
                ctx->memory_next[number] = (uint8_t)((ctx->memory_next[number] + 1U) % RDS_RAW_MEMORY_SIZE);
                if (ctx->memory_used[number] < RDS_RAW_MEMORY_SIZE) {
                    ctx->memory_used[number]++;
                }
            }
        }
    }

    if (number == 0U && ctx->summed && result == REPAIR_CLEAN) {
        if (data == ctx->found_station) {
            ctx->summed_doubt = 0U;
        } else if (++ctx->summed_doubt >= 2U) {
            clear_positions(ctx);
        }
    }

    if (!ctx->started) {
        ctx->current.errors = 0xFFU;
        memset(ctx->current.block, 0, sizeof(ctx->current.block));
        memset(ctx->words, 0, sizeof(ctx->words));
        ctx->started = true;
    }
    uint8_t place = (uint8_t)(6U - 2U * number);
    ctx->current.block[number] = (level < 3U) ? data : 0U;
    ctx->current.errors = (uint8_t)((ctx->current.errors & ~(3U << place)) | (level << place));

    ctx->words[number] = word;
    if (number == 3U) {
        ctx->started = false;
        finish_group(ctx);
        if (ctx->current.errors == 0xFFU) {
            return;
        }
        ctx->delivered = end;
        ctx->queue[ctx->head] = ctx->current;
        ctx->head = (uint8_t)((ctx->head + 1U) % RDS_RAW_QUEUE_SIZE);
        if (ctx->head == ctx->tail) {
            ctx->tail = (uint8_t)((ctx->tail + 1U) % RDS_RAW_QUEUE_SIZE);
        }
    }
}

static void lock_phase(rds_raw_t *ctx, uint8_t position)
{
    ctx->locked = true;
    ctx->started = false;
    ctx->confirmed = false;
    ctx->phase = position;
    ctx->last_hit = ctx->count;
    ctx->history = 0U;
    uint32_t back = (RDS_RAW_PAST_WORDS - 1U) * 32U;
    uint32_t first = (ctx->count > back) ? (ctx->count - back) : 0U;
    if (first < ctx->delivered) {
        first = ctx->delivered;
    }
    uint32_t end = ctx->count - ((ctx->count - first) / RDS_RAW_BLOCK_BITS) * RDS_RAW_BLOCK_BITS +
                   RDS_RAW_BLOCK_BITS;
    for (; end < ctx->count; end += RDS_RAW_BLOCK_BITS) {
        uint8_t blk = (uint8_t)(((end + RDS_RAW_GROUP_BITS - ctx->phase) % RDS_RAW_GROUP_BITS) /
                                RDS_RAW_BLOCK_BITS);
        add_block(ctx, blk, word_at(ctx, end), end);
    }
}

static void sum_position(rds_raw_t *ctx)
{
    if (ctx->positions == NULL || ++ctx->sum_count < RDS_RAW_SUM_BITS) {
        return;
    }
    uint8_t position = (uint8_t)(ctx->count % RDS_RAW_GROUP_BITS);
    rds_raw_sum_t *sum = &ctx->positions[position];
    uint32_t word = sum_add(sum, ctx->levels, STATION_LEAK);

    if (ctx->summed && position == ctx->found_position) {
        uint8_t errs = reading_errors(ctx->shift, rds_raw_make_block(0U, ctx->found_station));
        ctx->summed_errors = (uint8_t)(ctx->summed_errors - (ctx->summed_errors / 8U) + errs);
        if (ctx->summed_errors > 78U) {
            clear_positions(ctx);
            return;
        }
    }
    if (ctx->sum_count < 4U * RDS_RAW_GROUP_BITS || compute_syndrome(word) != s_offsets[0]) {
        return;
    }
    float quality = sum_quality(sum);
    if (quality < STATION_QUALITY) {
        return;
    }
    uint16_t pi = (uint16_t)(word >> 10);
    if (pi < 0x1000U) {
        return;
    }
    if (ctx->found_times && position == ctx->found_position && pi == ctx->found_station) {
        if (ctx->found_times < 255U) {
            ctx->found_times++;
        }
    } else {
        if (ctx->found_times && (ctx->count - ctx->found_at) < 3U * RDS_RAW_GROUP_BITS) {
            uint8_t after = (uint8_t)((position + RDS_RAW_GROUP_BITS - ctx->found_position) %
                                      RDS_RAW_GROUP_BITS);
            float needed = sum_quality(&ctx->positions[ctx->found_position]);
            if (after > 0U && after <= 16U) {
                needed *= 1.15f;
            } else if (after >= (uint8_t)(RDS_RAW_GROUP_BITS - 16U)) {
                needed *= 0.92f;
            }
            if (quality < needed) {
                return;
            }
        }
        ctx->found_times = 1U;
        ctx->found_position = position;
        ctx->found_station = pi;
        ctx->summed = false;
    }
    ctx->found_at = ctx->count;
    if (ctx->found_times < 2U || ctx->summed) {
        return;
    }
    for (uint8_t back = 7U; ctx->found_times < 6U && back <= 16U; back++) {
        uint8_t prev_pos = (uint8_t)((position + RDS_RAW_GROUP_BITS - back) % RDS_RAW_GROUP_BITS);
        if (sum_quality(&ctx->positions[prev_pos]) > 0.95f * quality) {
            return;
        }
    }
    if (ctx->locked && ctx->phase != position &&
        (ctx->count - ctx->last_hit) <= HOLD_BLOCKS * RDS_RAW_BLOCK_BITS) {
        return;
    }
    ctx->summed = true;
    ctx->summed_errors = 0U;
    ctx->summed_doubt = 0U;
    if (ctx->station != pi && ctx->data_station != pi) {
        clear_data(ctx);
    }
    ctx->data_station = pi;
    ctx->station = pi;
    ctx->station_score = 20U;
    if (!ctx->locked || ctx->phase != position) {
        lock_phase(ctx, position);
    }
    ctx->confirmed = true;
}

static void add_bit(rds_raw_t *ctx, bool bit)
{
    ctx->shift = ((ctx->shift << 1) | (bit ? 1U : 0U)) & 0x3FFFFFFU;
    uint32_t *store = &ctx->past[(ctx->count / 32U) % RDS_RAW_PAST_WORDS];
    *store = (*store << 1) | (bit ? 1U : 0U);
    ctx->levels = ((ctx->levels << 1) | ((ctx->levels & 1U) ^ (bit ? 1U : 0U))) & 0x7FFFFFFU;
    if (++ctx->count < RDS_RAW_BLOCK_BITS) {
        return;
    }

    uint16_t syndrome = compute_syndrome(ctx->shift);
    for (uint8_t number = 0; number < 4U; number++) {
        uint32_t wrong = 0U;
        rds_repair_t result = repair_block(number, syndrome, &wrong);
        uint8_t pos = (uint8_t)((ctx->count + RDS_RAW_GROUP_BITS - number * RDS_RAW_BLOCK_BITS) %
                                RDS_RAW_GROUP_BITS);
        int16_t val = ctx->evidence[pos];
        if (result == REPAIR_CLEAN || (val + s_evidence_delta[result]) <= REPAIR_LIMIT) {
            val = (int16_t)(val + s_evidence_delta[result]);
        } else if (val > REPAIR_LIMIT) {
            val = (int16_t)(val + s_evidence_delta[REPAIR_NONE]);
        }
        if (val < 0) val = 0;
        if (val > MAX_EVIDENCE) val = MAX_EVIDENCE;
        ctx->evidence[pos] = val;

        if (ctx->locked && pos == ctx->phase) {
            if (result == REPAIR_CLEAN) {
                ctx->last_hit = ctx->count;
            }
        } else if (val > SYNC_EVIDENCE &&
                   (!ctx->locked || val > (int16_t)(ctx->evidence[ctx->phase] + SYNC_EVIDENCE / 2))) {
            if (ctx->found_times && pos != ctx->found_position) {
                clear_positions(ctx);
            }
            lock_phase(ctx, pos);
        }
    }

    sum_position(ctx);

    if (ctx->locked && !ctx->summed &&
        (ctx->count - ctx->last_hit) > LOST_BLOCKS * RDS_RAW_BLOCK_BITS) {
        ctx->locked = false;
        ctx->evidence[ctx->phase] = 0;
    }
    if (!ctx->locked) {
        return;
    }
    uint8_t dist = (uint8_t)((ctx->count + RDS_RAW_GROUP_BITS - ctx->phase) % RDS_RAW_GROUP_BITS);
    if ((dist % RDS_RAW_BLOCK_BITS) == 0U) {
        add_block(ctx, (uint8_t)(dist / RDS_RAW_BLOCK_BITS), ctx->shift, ctx->count);
    }
}

void rds_raw_init(rds_raw_t *ctx)
{
    if (ctx == NULL) {
        return;
    }
    memset(ctx, 0, sizeof(*ctx));
    rds_raw_clear(ctx);
}

void rds_raw_deinit(rds_raw_t *ctx)
{
    if (ctx == NULL) {
        return;
    }
    if (ctx->positions != NULL) {
        free_sums(ctx->positions);
        ctx->positions = NULL;
        ctx->name = NULL;
        ctx->text = NULL;
    }
    memset(ctx, 0, sizeof(*ctx));
}

void rds_raw_reset(rds_raw_t *ctx)
{
    if (ctx == NULL) {
        return;
    }
    build_repairs();
    if (ctx->positions == NULL) {
        ctx->positions = alloc_sums();
        if (ctx->positions != NULL) {
            ctx->name = ctx->positions + RDS_RAW_GROUP_BITS;
            ctx->text = (rds_raw_sum_t (*)[2])(ctx->name + 4U);
            clear_data(ctx);
        }
    }
    ctx->shift = 0U;
    ctx->count = 0U;
    ctx->last_hit = 0U;
    ctx->delivered = 0U;
    ctx->history = 0U;
    ctx->phase = 0U;
    ctx->head = 0U;
    ctx->tail = 0U;
    ctx->locked = false;
    ctx->started = false;
    ctx->confirmed = false;
    memset(ctx->evidence, 0, sizeof(ctx->evidence));
    memset(ctx->past, 0, sizeof(ctx->past));
    ctx->levels = 0U;
    memset(ctx->words, 0, sizeof(ctx->words));
    clear_positions(ctx);
}

void rds_raw_clear(rds_raw_t *ctx)
{
    if (ctx == NULL) {
        return;
    }
    rds_raw_reset(ctx);
    clear_data(ctx);
    ctx->data_station = 0U;
    ctx->service = 0xFFFFU;
    ctx->service_seen = 0xFFFFU;
    ctx->station = 0U;
    ctx->station_score = 0U;
    memset(ctx->memory_used, 0, sizeof(ctx->memory_used));
    memset(ctx->memory_next, 0, sizeof(ctx->memory_next));
}

void rds_raw_add(rds_raw_t *ctx, uint32_t bits)
{
    if (ctx == NULL) {
        return;
    }
    if (!s_repairs_ready) {
        build_repairs();
    }
    for (int i = 31; i >= 0; i--) {
        add_bit(ctx, ((bits >> i) & 1U) != 0U);
    }
}

bool rds_raw_get(rds_raw_t *ctx, rds_raw_group_t *group)
{
    if (ctx == NULL || group == NULL || ctx->head == ctx->tail) {
        return false;
    }
    *group = ctx->queue[ctx->tail];
    ctx->tail = (uint8_t)((ctx->tail + 1U) % RDS_RAW_QUEUE_SIZE);
    return true;
}

bool rds_raw_synced(const rds_raw_t *ctx)
{
    return ctx != NULL && ctx->locked && ctx->confirmed;
}

bool rds_raw_pi_sure(const rds_raw_t *ctx, uint16_t pi)
{
    return ctx != NULL && ctx->summed && pi == ctx->found_station;
}
