#include "tef6686_cnr.h"

#include <math.h>
#include <string.h>

static void cnr_set_ratio(tef_cnr_state_t *st, float ratio)
{
    if (st == 0) {
        return;
    }
    if (!isfinite(ratio) || ratio < 3.0f) {
        st->carrier_noise = 0.0f;
        return;
    }
    if (ratio > 60.0f) {
        ratio = 60.0f;
    }
    st->carrier_noise = ratio;
}

void tef_cnr_reset(tef_cnr_state_t *st)
{
    if (st == 0) {
        return;
    }
    memset(st, 0, sizeof(*st));
}

void tef_cnr_measure_strength(tef_cnr_state_t *st, const int16_t *values, size_t count)
{
    if (st == 0 || values == 0 || count == 0U) {
        return;
    }
    double s = 0.0;
    double f = 0.0;
    for (size_t i = 0U; i < count; i++) {
        double x = (double)values[i] / 1024.0;
        double x2 = x * x;
        s += x2;
        f += x2 * x2;
    }
    if (st->carrier_reads == 0U) {
        st->second = 0.0;
        st->fourth = 0.0;
        st->carrier_noise = 0.0f;
    }
    if (st->carrier_reads < 12U) {
        st->carrier_reads++;
    }
    const double reads = (double)count;
    const double inv = 1.0 / (double)st->carrier_reads;
    st->second += (s / reads - st->second) * inv;
    st->fourth += (f / reads - st->fourth) * inv;
    if (st->carrier_reads < 4U) {
        return;
    }
    double carrier_sq = 2.0 * st->second * st->second - st->fourth;
    double carrier = carrier_sq > 0.0 ? sqrt(carrier_sq) : 0.0;
    double noise = st->second - carrier;
    float ratio;
    if (!(carrier > 0.0) || !isfinite(carrier)) {
        ratio = 0.0f;
    } else if (noise <= carrier * 1e-6) {
        ratio = 60.0f;
    } else if (!isfinite(noise)) {
        ratio = 0.0f;
    } else {
        ratio = (float)(10.0 * log10(carrier / noise));
    }
    cnr_set_ratio(st, ratio);
}

void tef_cnr_measure_phase(tef_cnr_state_t *st, const float *turns, size_t count)
{
    if (st == 0 || turns == 0 || count == 0U) {
        return;
    }
    if (st->carrier_reads == 0U) {
        st->phase_next = 0U;
        st->phase_used = 0U;
        st->carrier_noise = 0.0f;
    }
    st->carrier_reads = 1U;
    for (size_t i = 0U; i < count; i++) {
        float v = turns[i];
        if (!isfinite(v)) {
            v = 0.0f;
        }
        v = fabsf(v);
        st->phase_last[st->phase_next] = v;
        st->phase_next = (uint8_t)((st->phase_next + 1U) & (TEF_CNR_PHASE_RING - 1U));
        if (st->phase_used < TEF_CNR_PHASE_RING) {
            st->phase_used++;
        }
    }
    if (st->phase_used < TEF_CNR_PHASE_MIN_USED) {
        return;
    }
    float sorted[TEF_CNR_PHASE_RING];
    const size_t used = st->phase_used;
    memcpy(sorted, st->phase_last, used * sizeof(float));
    // Insertion sort: at most 64 elements, deterministic and no qsort stack.
    for (size_t i = 1U; i < used; i++) {
        float key = sorted[i];
        size_t j = i;
        while (j > 0U && sorted[j - 1U] > key) {
            sorted[j] = sorted[j - 1U];
            j--;
        }
        sorted[j] = key;
    }
    float med = sorted[used / 2U] * 1.4826f;
    if (!(med > 1e-3f)) {
        med = 1e-3f;
    }
    float ratio = 2.0f - 20.0f * log10f(med);
    cnr_set_ratio(st, ratio);
}

void tef_cnr_note_ssb_read(tef_cnr_state_t *st)
{
    if (st == 0) {
        return;
    }
    if (st->carrier_reads == 0U) {
        st->carrier_noise = 0.0f;
    }
    st->carrier_reads = 1U;
}

void tef_cnr_set_amplitude_ratio(tef_cnr_state_t *st, float ratio)
{
    if (st == 0) {
        return;
    }
    tef_cnr_note_ssb_read(st);
    if (ratio > 1.1f && isfinite(ratio)) {
        float r = 10.0f * log10f(ratio * ratio - 1.0f);
        cnr_set_ratio(st, r);
    } else {
        cnr_set_ratio(st, 0.0f);
    }
}

int8_t tef_cnr_snr_db(const tef_cnr_state_t *st)
{
    if (st == 0) {
        return 0;
    }
    float v = st->carrier_noise;
    if (!isfinite(v) || v < 0.0f) {
        v = 0.0f;
    } else if (v > 60.0f) {
        v = 60.0f;
    }
    return (int8_t)(v + 0.5f);
}
