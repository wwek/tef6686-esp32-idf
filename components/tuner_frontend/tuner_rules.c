#include "tuner_rules.h"

#include <stddef.h>

static uint32_t align_hz_1k_clamped(uint32_t hz, uint32_t min_hz, uint32_t max_hz)
{
    uint32_t aligned = ((hz + 500U) / 1000U) * 1000U;
    if (aligned < min_hz) {
        aligned = min_hz;
    } else if (aligned > max_hz) {
        aligned = max_hz;
    }
    return aligned;
}

bool tuner_rule_fm_bw_khz_valid(uint16_t bw_khz)
{
    // 0 = Auto; remaining 16 values are the exact TEF6686 stock FM IF steps.
    static const uint16_t k_valid_fm_bw[] = {
        0U, 56U, 64U, 72U, 84U, 97U, 114U, 133U, 151U,
        168U, 184U, 200U, 217U, 236U, 254U, 287U, 311U,
    };
    for (size_t i = 0U; i < sizeof(k_valid_fm_bw) / sizeof(k_valid_fm_bw[0]); i++) {
        if (k_valid_fm_bw[i] == bw_khz) {
            return true;
        }
    }
    return false;
}

bool tuner_rule_am_bw_khz_valid(uint16_t bw_khz)
{
    return bw_khz == 3U || bw_khz == 4U || bw_khz == 6U || bw_khz == 8U;
}

bool tuner_rule_fm_custom_bw_khz_valid(uint16_t bw_khz)
{
    return bw_khz == 0U || bw_khz == 28U || bw_khz == 32U ||
           bw_khz == 36U || bw_khz == 42U || bw_khz == 48U;
}

bool tuner_rule_am_freq_khz_valid(uint32_t freq_khz)
{
    return freq_khz >= TUNER_RULE_LW_MIN_KHZ && freq_khz <= TUNER_RULE_SW_MAX_KHZ;
}

bool tuner_rule_band_freq_khz_valid(int band, uint32_t freq_khz)
{
    switch (band) {
    case TUNER_RULE_BAND_FM:
        return freq_khz >= TUNER_RULE_FM_MIN_KHZ && freq_khz <= TUNER_RULE_FM_MAX_KHZ;
    case TUNER_RULE_BAND_OIRT:
        return freq_khz >= TUNER_RULE_OIRT_MIN_KHZ && freq_khz <= TUNER_RULE_OIRT_MAX_KHZ;
    case TUNER_RULE_BAND_AIR:
        return freq_khz >= TUNER_RULE_AIR_MIN_KHZ && freq_khz <= TUNER_RULE_AIR_MAX_KHZ;
    case TUNER_RULE_BAND_LW:
        return freq_khz >= TUNER_RULE_LW_MIN_KHZ && freq_khz <= TUNER_RULE_LW_MAX_KHZ;
    case TUNER_RULE_BAND_MW:
        return freq_khz >= TUNER_RULE_MW_MIN_KHZ && freq_khz <= TUNER_RULE_MW_MAX_KHZ;
    case TUNER_RULE_BAND_SW:
        return freq_khz >= TUNER_RULE_SW_MIN_KHZ && freq_khz <= TUNER_RULE_SW_MAX_KHZ;
    default:
        return false;
    }
}

bool tuner_rule_ext_freq_in_range(uint32_t freq_hz, int demod)
{
    switch (demod) {
    case TUNER_RULE_DEMOD_WFM:
        return freq_hz >= TUNER_RULE_FM_MIN_HZ && freq_hz <= TUNER_RULE_FM_MAX_HZ;
    case TUNER_RULE_DEMOD_AM:
    case TUNER_RULE_DEMOD_SAM:
    case TUNER_RULE_DEMOD_NFM:
        return (freq_hz >= TUNER_RULE_AM_MIN_HZ && freq_hz <= TUNER_RULE_AM_MAX_HZ) ||
               (freq_hz >= TUNER_RULE_AIR_MIN_HZ && freq_hz <= TUNER_RULE_AIR_MAX_HZ);
    case TUNER_RULE_DEMOD_USB:
    case TUNER_RULE_DEMOD_LSB:
    case TUNER_RULE_DEMOD_CW:
    case TUNER_RULE_DEMOD_RTTY:
    case TUNER_RULE_DEMOD_PSK:
        return freq_hz >= TUNER_RULE_AM_MIN_HZ && freq_hz <= TUNER_RULE_AM_MAX_HZ;
    default:
        return false;
    }
}

int tuner_rule_infer_band(uint32_t freq_hz, int demod)
{
    if (demod == TUNER_RULE_DEMOD_WFM) {
        if (freq_hz >= (TUNER_RULE_OIRT_MIN_KHZ * 1000U) &&
            freq_hz <= (TUNER_RULE_OIRT_MAX_KHZ * 1000U)) {
            return TUNER_RULE_BAND_OIRT;
        }
        return TUNER_RULE_BAND_FM;
    }
    if (freq_hz >= TUNER_RULE_AIR_MIN_HZ && freq_hz <= TUNER_RULE_AIR_MAX_HZ) {
        return TUNER_RULE_BAND_AIR;
    }
    uint32_t khz = freq_hz / 1000U;
    if (khz <= TUNER_RULE_LW_MAX_KHZ) {
        return TUNER_RULE_BAND_LW;
    }
    if (khz <= TUNER_RULE_MW_MAX_KHZ) {
        return TUNER_RULE_BAND_MW;
    }
    return TUNER_RULE_BAND_SW;
}

bool tuner_rule_resolve_demod_switch(int current_band,
                                     uint32_t current_hz,
                                     int target_demod,
                                     const uint32_t band_freq_hz[TUNER_RULE_BAND_COUNT],
                                     uint32_t *out_target_hz)
{
    if (out_target_hz == NULL) {
        return false;
    }

    bool cur_is_fm = (current_band == TUNER_RULE_BAND_FM ||
                      current_band == TUNER_RULE_BAND_OIRT);
    bool cur_is_air = (current_band == TUNER_RULE_BAND_AIR);
    bool cur_is_am = (current_band == TUNER_RULE_BAND_LW ||
                      current_band == TUNER_RULE_BAND_MW ||
                      current_band == TUNER_RULE_BAND_SW);

    switch (target_demod) {
    case TUNER_RULE_DEMOD_WFM: {
        if (cur_is_fm &&
            current_hz >= TUNER_RULE_FM_MIN_HZ &&
            current_hz <= TUNER_RULE_FM_MAX_HZ) {
            *out_target_hz = align_hz_1k_clamped(current_hz,
                                                 TUNER_RULE_FM_MIN_HZ,
                                                 TUNER_RULE_FM_MAX_HZ);
            return true;
        }
        // Returning to WFM from AIR or AM restores the remembered FM frequency
        // so the tuner never remains in an illegal AIR + WFM state.
        uint32_t saved_fm = (band_freq_hz != NULL) ? band_freq_hz[TUNER_RULE_BAND_FM] : 0U;
        if (saved_fm >= TUNER_RULE_FM_MIN_HZ && saved_fm <= TUNER_RULE_FM_MAX_HZ) {
            *out_target_hz = align_hz_1k_clamped(saved_fm,
                                                 TUNER_RULE_FM_MIN_HZ,
                                                 TUNER_RULE_FM_MAX_HZ);
        } else {
            *out_target_hz = TUNER_RULE_FM_DEFAULT_HZ;
        }
        return true;
    }

    case TUNER_RULE_DEMOD_NFM: {
        // NFM is supported on AIR and AM/SW bands only; reject on FM/OIRT so
        // FM stations are never silently hijacked to AIR 118 MHz.
        if (cur_is_fm) {
            return false;
        }
        if (cur_is_air) {
            uint32_t hz = (current_hz >= TUNER_RULE_AIR_MIN_HZ &&
                           current_hz <= TUNER_RULE_AIR_MAX_HZ)
                              ? current_hz
                              : TUNER_RULE_AIR_DEFAULT_HZ;
            *out_target_hz = (hz / 10U) * 10U;
            return true;
        }
        if (cur_is_am &&
            current_hz >= TUNER_RULE_AM_MIN_HZ &&
            current_hz <= TUNER_RULE_AM_MAX_HZ) {
            *out_target_hz = (current_hz / 10U) * 10U;
            return true;
        }
        return false;
    }

    case TUNER_RULE_DEMOD_AM: {
        if (cur_is_am &&
            current_hz >= TUNER_RULE_AM_MIN_HZ &&
            current_hz <= TUNER_RULE_AM_MAX_HZ) {
            *out_target_hz = align_hz_1k_clamped(current_hz,
                                                 TUNER_RULE_AM_MIN_HZ,
                                                 TUNER_RULE_AM_MAX_HZ);
            return true;
        }
        if (cur_is_air &&
            current_hz >= TUNER_RULE_AIR_MIN_HZ &&
            current_hz <= TUNER_RULE_AIR_MAX_HZ) {
            *out_target_hz = current_hz;
            return true;
        }
        uint32_t saved_mw = (band_freq_hz != NULL) ? band_freq_hz[TUNER_RULE_BAND_MW] : 0U;
        if (saved_mw >= TUNER_RULE_AM_MIN_HZ && saved_mw <= TUNER_RULE_AM_MAX_HZ) {
            *out_target_hz = align_hz_1k_clamped(saved_mw,
                                                 TUNER_RULE_AM_MIN_HZ,
                                                 TUNER_RULE_AM_MAX_HZ);
        } else {
            *out_target_hz = TUNER_RULE_MW_DEFAULT_HZ;
        }
        return true;
    }

    case TUNER_RULE_DEMOD_SAM: {
        if (cur_is_am &&
            current_hz >= TUNER_RULE_AM_MIN_HZ &&
            current_hz <= TUNER_RULE_AM_MAX_HZ) {
            *out_target_hz = (current_hz / 10U) * 10U;
            return true;
        }
        if (cur_is_air &&
            current_hz >= TUNER_RULE_AIR_MIN_HZ &&
            current_hz <= TUNER_RULE_AIR_MAX_HZ) {
            *out_target_hz = (current_hz / 10U) * 10U;
            return true;
        }
        if (cur_is_fm) {
            return false;
        }
        return false;
    }

    case TUNER_RULE_DEMOD_USB:
    case TUNER_RULE_DEMOD_LSB:
    case TUNER_RULE_DEMOD_CW:
    case TUNER_RULE_DEMOD_RTTY:
    case TUNER_RULE_DEMOD_PSK: {
        if (cur_is_am &&
            current_hz >= TUNER_RULE_AM_MIN_HZ &&
            current_hz <= TUNER_RULE_AM_MAX_HZ) {
            *out_target_hz = (current_hz / 10U) * 10U;
            return true;
        }
        // SSB/CW/RTTY/PSK require an AM/SW band; reject on FM/OIRT/AIR rather
        // than jumping bands unexpectedly.
        return false;
    }

    default:
        return false;
    }
}

tuner_fm_bw_plan_t tuner_rule_plan_fm_bw_restore(uint16_t fm_custom_bw_khz,
                                                 uint16_t legacy_fm_bw_khz)
{
    tuner_fm_bw_plan_t plan = {
        .action = TUNER_FM_BW_ACTION_AUTO,
        .bw_khz = 0U,
        .prime_wide_before_auto = true,
    };

    if (fm_custom_bw_khz > 0U && tuner_rule_fm_custom_bw_khz_valid(fm_custom_bw_khz)) {
        plan.action = TUNER_FM_BW_ACTION_CUSTOM;
        plan.bw_khz = fm_custom_bw_khz;
        plan.prime_wide_before_auto = false;
        return plan;
    }

    if (legacy_fm_bw_khz > 0U && tuner_rule_fm_bw_khz_valid(legacy_fm_bw_khz)) {
        plan.action = TUNER_FM_BW_ACTION_FIXED;
        plan.bw_khz = legacy_fm_bw_khz;
        plan.prime_wide_before_auto = false;
        return plan;
    }

    return plan;
}

bool tuner_rule_polar_allowed(bool polar_supported,
                              bool oirt_only,
                              uint32_t polar_max_khz,
                              int band,
                              int demod,
                              uint32_t freq_hz)
{
    if (!polar_supported) {
        return false;
    }
    if (demod != TUNER_RULE_DEMOD_WFM) {
        return false;
    }
    if (band != TUNER_RULE_BAND_FM && band != TUNER_RULE_BAND_OIRT) {
        return false;
    }
    if (oirt_only && freq_hz > polar_max_khz * 1000U) {
        return false;
    }
    return true;
}

bool tuner_rule_autosquelch_open(bool is_fm, uint16_t usn, uint16_t wam,
                                 int16_t offset)
{
    if (is_fm) {
        return usn < 300U && wam < 230U && offset > -100 && offset < 100;
    }
    return usn < 300U && offset > -2 && offset < 2;
}

bool tuner_rule_deadline_reached(uint32_t now_ms, uint32_t deadline_ms)
{
    return (int32_t)(now_ms - deadline_ms) >= 0;
}
