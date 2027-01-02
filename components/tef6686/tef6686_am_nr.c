#include "tef6686_am_nr.h"

#include <math.h>
#include <string.h>

#define TEF_AM_NR_PI_F 3.14159265358979323846f

static float clampf(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static bool apply_cut(tef_am_nr_state_t *st, float next_cut)
{
    if (next_cut < 0.0f) {
        next_cut = 0.0f;
    } else if (next_cut > TEF_AM_NR_MAX_CUT_DB) {
        next_cut = TEF_AM_NR_MAX_CUT_DB;
    }
    int prev_db = (int)st->noise_cut_db;
    int next_db = (int)next_cut;
    st->noise_cut_db = next_cut;
    return prev_db != next_db;
}

void tef_am_nr_init(tef_am_nr_state_t *st)
{
    if (st == NULL) {
        return;
    }
    memset(st, 0, sizeof(*st));
}

void tef_am_nr_reset_station(tef_am_nr_state_t *st, uint16_t tuned_am,
                             uint8_t patch_variant, bool patch_changed)
{
    if (st == NULL) {
        return;
    }
    if (patch_changed) {
        st->floor_set = 0.0f;
    }
    st->last_tuned_am = tuned_am;
    st->last_patch_variant = patch_variant;
    st->real = 0.0f;
    st->imag = 0.0f;
    st->average = 0.0f;
    st->lowest = 0.0f;
    st->lowest_before = 0.0f;
    st->count = 0U;
    st->hold = 0U;
    st->ssb_open = 0U;
}

bool tef_am_nr_clear_cut(tef_am_nr_state_t *st)
{
    if (st == NULL) {
        return false;
    }
    if (st->noise_cut_db == 0.0f) {
        return false;
    }
    return apply_cut(st, 0.0f);
}

float tef_am_nr_update_carrier(tef_am_nr_state_t *st,
                               const uint16_t *phases,
                               size_t count)
{
    if (st == NULL || phases == NULL || count < 2U) {
        return 0.0f;
    }
    float c = 0.0f;
    float s = 0.0f;
    uint16_t last = phases[0];
    for (size_t i = 1; i < count; i++) {
        uint16_t phase = phases[i];
        float turn = (float)(int16_t)(phase - last) * (TEF_AM_NR_PI_F / 32768.0f);
        c += cosf(turn);
        s += sinf(turn);
        last = phase;
    }
    float denom = (float)(count - 1U);
    st->real += (c / denom - st->real) * 0.3f;
    st->imag += (s / denom - st->imag) * 0.3f;
    return sqrtf(st->real * st->real + st->imag * st->imag);
}

bool tef_am_nr_step_am_limit(tef_am_nr_state_t *st,
                             const uint16_t *phases,
                             size_t count,
                             bool nr_enabled,
                             float max_cut_db,
                             float *out_carrier,
                             float *out_cut_db)
{
    if (st == NULL) {
        return false;
    }
    if (max_cut_db < 0.0f) {
        max_cut_db = 0.0f;
    } else if (max_cut_db > TEF_AM_NR_MAX_CUT_DB) {
        max_cut_db = TEF_AM_NR_MAX_CUT_DB;
    }
    float carrier = tef_am_nr_update_carrier(st, phases, count);
    if (out_carrier != NULL) {
        *out_carrier = carrier;
    }
    if (!nr_enabled && max_cut_db <= 0.0f) {
        bool changed = tef_am_nr_clear_cut(st);
        if (out_cut_db != NULL) {
            *out_cut_db = st->noise_cut_db;
        }
        return changed;
    }

    if (carrier > 0.5f) {
        st->hold = TEF_AM_NR_AM_HOLD_TICKS;
    } else if (st->hold > 0U) {
        st->hold--;
    }

    float target = (st->hold > 0U)
                       ? 0.0f
                       : clampf((0.5f - carrier) / 0.25f, 0.0f, 1.0f) * max_cut_db;
    float next = (target > st->noise_cut_db)
                     ? fminf(target, st->noise_cut_db + TEF_AM_NR_AM_ATTACK_DB)
                     : fmaxf(target, st->noise_cut_db - TEF_AM_NR_AM_RELEASE_DB);
    bool changed = apply_cut(st, next);
    if (out_cut_db != NULL) {
        *out_cut_db = st->noise_cut_db;
    }
    return changed;
}

bool tef_am_nr_step_am(tef_am_nr_state_t *st,
                       const uint16_t *phases,
                       size_t count,
                       bool nr_enabled,
                       float *out_carrier,
                       float *out_cut_db)
{
    return tef_am_nr_step_am_limit(st, phases, count, nr_enabled,
                                   nr_enabled ? TEF_AM_NR_MAX_CUT_DB : 0.0f,
                                   out_carrier, out_cut_db);
}

bool tef_am_nr_step_ssb(tef_am_nr_state_t *st,
                        const uint16_t *phases,
                        size_t count,
                        uint16_t level,
                        uint16_t scale,
                        bool nr_enabled,
                        tef_am_nr_ssb_floor_out_t *floor_out,
                        float *out_cut_db)
{
    if (floor_out != NULL) {
        memset(floor_out, 0, sizeof(*floor_out));
    }
    if (st == NULL || scale > 15U) {
        return false;
    }

    float carrier = tef_am_nr_update_carrier(st, phases, count);
    float now = (float)level / (float)(1U << scale);
    st->average += (now - st->average) * (st->average == 0.0f ? 1.0f : 0.3f);

    bool changed = false;
    if (!nr_enabled) {
        changed = tef_am_nr_clear_cut(st);
    } else {
        float min_floor = (st->lowest_before == 0.0f)
                              ? st->lowest
                              : fminf(st->lowest, st->lowest_before);
        float ratio = (min_floor > 0.0f) ? (st->average / min_floor) : 10.0f;
        if (ratio > 1.6f || carrier > 0.5f) {
            st->ssb_open = TEF_AM_NR_SSB_OPEN_TICKS;
        } else if (st->ssb_open > 0U) {
            st->ssb_open--;
        }
        float target = (st->ssb_open > 0U)
                           ? 0.0f
                           : clampf((1.6f - ratio) / 0.4f, 0.0f, 1.0f) * TEF_AM_NR_MAX_CUT_DB;
        // Opens immediately on speech/carrier, closes slowly into noise.
        float next = (target > st->noise_cut_db)
                         ? fminf(target, st->noise_cut_db + TEF_AM_NR_SSB_ATTACK_DB)
                         : target;
        changed = apply_cut(st, next);
    }

    if (out_cut_db != NULL) {
        *out_cut_db = st->noise_cut_db;
    }

    // Track SSB noise floor for DSP gain-control floor register (X[17BF..17C0] / X[07F3..07F4]).
    if (st->count < 5U) {
        st->count++;
        return changed;
    }
    if (carrier > 0.5f) {
        return changed;
    }
    if (st->lowest == 0.0f || st->average < st->lowest) {
        st->lowest = st->average;
    }
    if (++st->count >= 35U) {
        st->count = 5U;
        st->lowest_before = st->lowest;
        st->lowest = st->average;
    }
    float floor = ((st->lowest_before == 0.0f)
                       ? st->lowest
                       : fminf(st->lowest, st->lowest_before)) * 5.0f;
    if (st->lowest_before == 0.0f && floor >= st->floor_set) {
        return changed;
    }
    if (floor > 0.0f &&
        (st->floor_set == 0.0f || floor > st->floor_set * 1.12f || floor < st->floor_set * 0.89f)) {
        uint16_t shift = 12U;
        while (shift > 0U && floor * (float)(1U << shift) > 16383.0f) {
            shift--;
        }
        float scaled = floor * (float)(1U << shift);
        if (scaled > 16383.0f) {
            scaled = 16383.0f;
        }
        st->floor_set = floor;
        if (floor_out != NULL) {
            floor_out->write_floor = true;
            floor_out->shift = shift;
            floor_out->level = (uint16_t)scaled;
        }
    }
    return changed;
}

int16_t tef_am_nr_cut_db10(const tef_am_nr_state_t *st)
{
    if (st == NULL) {
        return 0;
    }
    int cut_db = (int)st->noise_cut_db;
    if (cut_db < 0) cut_db = 0;
    if (cut_db > (int)TEF_AM_NR_MAX_CUT_DB) cut_db = (int)TEF_AM_NR_MAX_CUT_DB;
    return (int16_t)(cut_db * 10);
}
