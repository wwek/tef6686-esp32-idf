#include "quality_history.h"

#include <stdint.h>
#include <string.h>

void quality_history_reset(quality_history_t *history)
{
    if (!history) {
        return;
    }

    memset(history, 0, sizeof(*history));
}

bool quality_history_add(quality_history_t *history, const tef_quality_t *sample)
{
    if (!history || !sample) {
        return false;
    }

    history->samples[history->next] = *sample;
    history->next = (history->next + 1U) % QUALITY_HISTORY_MAX_SAMPLES;
    if (history->count < QUALITY_HISTORY_MAX_SAMPLES) {
        history->count++;
    }

    return true;
}

size_t quality_history_count(const quality_history_t *history)
{
    return history ? history->count : 0;
}

bool quality_history_latest(const quality_history_t *history, tef_quality_t *out)
{
    if (!history || !out || history->count == 0) {
        return false;
    }

    size_t index = history->next == 0 ? QUALITY_HISTORY_MAX_SAMPLES - 1U : history->next - 1U;
    *out = history->samples[index];
    return true;
}

bool quality_history_average(const quality_history_t *history, tef_quality_t *out)
{
    if (!history || !out || history->count == 0) {
        return false;
    }

    tef_quality_t latest = {0};
    if (!quality_history_latest(history, &latest)) {
        return false;
    }

    int32_t level_sum = 0;
    int32_t offset_sum = 0;
    uint32_t usn_sum = 0;
    uint32_t wam_sum = 0;
    uint32_t bandwidth_sum = 0;
    uint32_t modulation_sum = 0;
    uint32_t snr_sum = 0;

    for (size_t i = 0; i < history->count; i++) {
        const tef_quality_t *sample = &history->samples[i];
        level_sum += sample->level;
        usn_sum += sample->usn;
        wam_sum += sample->wam;
        offset_sum += sample->offset;
        bandwidth_sum += sample->bandwidth;
        modulation_sum += sample->modulation;
        snr_sum += sample->snr;
    }

    const int32_t count = (int32_t)history->count;
    *out = latest;
    out->status = latest.status;
    out->level = (int16_t)(level_sum / count);
    out->usn = (uint16_t)(usn_sum / history->count);
    out->wam = (uint16_t)(wam_sum / history->count);
    out->offset = (int16_t)(offset_sum / count);
    out->bandwidth = (uint16_t)(bandwidth_sum / history->count);
    out->modulation = (uint16_t)(modulation_sum / history->count);
    out->snr = (uint16_t)(snr_sum / history->count);
    return true;
}
