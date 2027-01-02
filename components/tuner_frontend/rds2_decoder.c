#include "rds2_decoder.h"

#include <math.h>
#include <string.h>

#define RDS2_PI_F 3.14159265358979323846f

static const uint16_t RDS2_OFFSETS[5] = {0x0FCU, 0x198U, 0x168U, 0x350U, 0x1B4U};
static const uint8_t RDS2_POSITION[5] = {0U, 1U, 2U, 2U, 3U};

static uint16_t rds2_check(uint16_t data)
{
    uint32_t r = (uint32_t)data << 10;
    for (int8_t i = 25; i >= 10; i--) {
        if (r & (1UL << i)) {
            r ^= 0x5B9UL << (i - 10);
        }
    }
    return (uint16_t)(r & 0x3FFU);
}

static int8_t rds2_block_type(uint32_t word)
{
    uint16_t syndrome = (uint16_t)(rds2_check((uint16_t)(word >> 10)) ^ (word & 0x3FFU));
    for (uint8_t i = 0U; i < 5U; i++) {
        if (syndrome == RDS2_OFFSETS[i]) {
            return (int8_t)i;
        }
    }
    return -1;
}

static void rds2_bit(rds2_decoder_t *d, bool bit)
{
    d->shift = ((d->shift << 1) | (bit ? 1U : 0U)) & 0x3FFFFFFU;
    d->count++;
    d->bits++;
    if (d->synced && d->count - d->last_at < 26U) {
        return;
    }
    int8_t type = rds2_block_type(d->shift);
    if (!d->synced) {
        if (type < 0) {
            return;
        }
        uint8_t position = RDS2_POSITION[type];
        uint32_t distance = d->count - d->last_at;
        if (d->last_position >= 0 && (distance % 26U) == 0U &&
            distance <= 26U * 4U &&
            ((uint8_t)(d->last_position + (int8_t)(distance / 26U)) % 4U) == position) {
            d->synced = true;
            d->bad = 0U;
            d->have = 0U;
        }
        d->last_at = d->count;
        d->last_position = (int8_t)position;
        if (!d->synced) {
            return;
        }
    } else {
        d->last_at = d->count;
        uint8_t position = (uint8_t)((d->last_position + 1) % 4);
        if (type < 0 || RDS2_POSITION[type] != position) {
            d->errors++;
            d->last_position = (int8_t)position;
            d->have = 0U;
            if (++d->bad > 20U) {
                d->synced = false;
                d->last_position = -1;
            }
            return;
        }
        if (d->bad) {
            d->bad--;
        }
    }
    d->block_counts[type]++;
    uint8_t position = RDS2_POSITION[type];
    d->last_position = (int8_t)position;
    if (position == 0U) {
        d->have = 0U;
    }
    if (d->have == position) {
        d->group[position] = (uint16_t)(d->shift >> 10);
        d->have++;
    }
    if (position == 3U && d->have == 4U) {
        d->groups++;
        if (d->on_group != 0) {
            d->on_group(d->cb_ctx, d->group, d->stream);
        }
        d->have = 0U;
    }
}

static void rds2_sample(rds2_decoder_t *d, int8_t s, int8_t e)
{
    float c = cosf(d->phase);
    float sn = sinf(d->phase);
    float re = (float)s * c + (float)e * sn;
    float im = (float)e * c - (float)s * sn;
    float size = fabsf(re) + fabsf(im) + 1.0f;
    d->level += (size - d->level) * 0.002f;
    float error = (re >= 0.0f ? im : -im) / size;
    d->speed += 0.0001f * error;
    d->phase += d->speed + 0.02f * error;
    if (d->phase > RDS2_PI_F) {
        d->phase -= 2.0f * RDS2_PI_F;
    }
    if (d->phase < -RDS2_PI_F) {
        d->phase += 2.0f * RDS2_PI_F;
    }
    d->offset_hz = d->speed * 4750.0f / (2.0f * RDS2_PI_F);

    uint8_t q = (uint8_t)(d->n & 3U);
    d->last[q] = re;
    d->n++;
    float sum = d->last[(q + 1U) & 3U] + d->last[(q + 2U) & 3U] -
                d->last[(q + 3U) & 3U] - d->last[q];
    d->metric[q] += (fabsf(sum) - d->metric[q]) * 0.01f;
    if (q == d->best) {
        bool level = sum > 0.0f;
        rds2_bit(d, level != d->before);
        d->before = level;
        uint8_t top = d->best;
        for (uint8_t i = 0U; i < 4U; i++) {
            if (d->metric[i] > d->metric[top] * 1.1f) {
                top = i;
            }
        }
        d->best = top;
        d->phase_idx = top;
        float late = d->metric[(top + 1U) & 3U];
        float early = d->metric[(top + 3U) & 3U];
        float clk_err = (late - early) / (d->metric[top] + 1.0f);
        d->clock_sum += clk_err * 0.02f;
        if (d->clock_sum < -8.0f) {
            d->clock_sum = -8.0f;
        } else if (d->clock_sum > 8.0f) {
            d->clock_sum = 8.0f;
        }
        d->clock = -(4.0f * clk_err + d->clock_sum);
    }
}

void rds2_decoder_init(rds2_decoder_t *d, rds2_group_cb_t cb, void *ctx)
{
    if (d == 0) {
        return;
    }
    memset(d, 0, sizeof(*d));
    d->last_position = -1;
    d->on_group = cb;
    d->cb_ctx = ctx;
}

void rds2_decoder_restart(rds2_decoder_t *d)
{
    if (d == 0) {
        return;
    }
    d->phase = 0.0f;
    d->speed = 0.0f;
    memset(d->metric, 0, sizeof(d->metric));
    memset(d->last, 0, sizeof(d->last));
    d->level = 0.0f;
    d->clock = 0.0f;
    d->clock_sum = 0.0f;
    d->dither = 0.0f;
    d->n = 0U;
    d->best = 0U;
    d->before = false;
    d->shift = 0U;
    d->count = 0U;
    d->last_at = 0U;
    d->last_position = -1;
    d->synced = false;
    d->bad = 0U;
    d->have = 0U;
    memset(d->group, 0, sizeof(d->group));
    d->phase_idx = 0U;
    d->offset_hz = 0.0f;
}

void rds2_decoder_reset(rds2_decoder_t *d)
{
    if (d == 0) {
        return;
    }
    rds2_group_cb_t cb = d->on_group;
    void *ctx = d->cb_ctx;
    uint8_t stream = d->stream;
    memset(d, 0, sizeof(*d));
    d->last_position = -1;
    d->on_group = cb;
    d->cb_ctx = ctx;
    d->stream = stream;
}

void rds2_decoder_set_stream(rds2_decoder_t *d, uint8_t stream)
{
    if (d == 0) {
        return;
    }
    d->stream = stream & 3U;
}

void rds2_decoder_feed_word(rds2_decoder_t *d, uint16_t word)
{
    if (d == 0) {
        return;
    }
    d->words++;
    rds2_sample(d, (int8_t)(word >> 8), (int8_t)(word & 0xFFU));
}

void rds2_decoder_get_status(const rds2_decoder_t *d, rds2_decoder_status_t *out)
{
    if (out == 0) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (d == 0) {
        return;
    }
    out->synced = d->synced;
    out->stream = d->stream;
    out->phase_idx = d->phase_idx;
    out->offset_hz = d->offset_hz;
    out->level = d->level;
    out->bits = d->bits;
    out->words = d->words;
    out->groups = d->groups;
    out->errors = d->errors;
    memcpy(out->block_counts, d->block_counts, sizeof(out->block_counts));
}

int16_t rds2_decoder_next_step(rds2_decoder_t *d, float nominal_step)
{
    if (d == 0) {
        return 0;
    }
    float step = nominal_step + d->clock;
    long whole = lroundf(step + d->dither);
    d->dither += step - (float)whole;
    if (whole > 32767L) {
        whole = 32767L;
    } else if (whole < -32768L) {
        whole = -32768L;
    }
    return (int16_t)whole;
}

float rds2_decoder_nominal_step(float frames_per_sec)
{
    if (!(frames_per_sec > 0.0f)) {
        return 0.0f;
    }
    return 4750.0f / frames_per_sec * 32768.0f;
}
