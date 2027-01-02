// Pure-C tuner frequency, bandwidth, and band/demod state-machine rules.
// Host-compilable with zero ESP-IDF dependencies so regression tests execute
// the exact same validation and transition logic used by the firmware.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Mirror tef_band_t / tef_demod_t ABI values without pulling in ESP-IDF headers.
#define TUNER_RULE_BAND_FM      0
#define TUNER_RULE_BAND_LW      1
#define TUNER_RULE_BAND_MW      2
#define TUNER_RULE_BAND_SW      3
#define TUNER_RULE_BAND_OIRT    4
#define TUNER_RULE_BAND_AIR     5
#define TUNER_RULE_BAND_COUNT   6

#define TUNER_RULE_DEMOD_WFM    0
#define TUNER_RULE_DEMOD_AM     1
#define TUNER_RULE_DEMOD_USB    2
#define TUNER_RULE_DEMOD_LSB    3
#define TUNER_RULE_DEMOD_CW     4
#define TUNER_RULE_DEMOD_RTTY   5
#define TUNER_RULE_DEMOD_PSK    6
#define TUNER_RULE_DEMOD_SAM    7
#define TUNER_RULE_DEMOD_NFM    8

// Full unlocked RX frequency bounds (spec section 4.3.5).
// Rated broadcast/airband sub-ranges are kept separate for default scans and
// EXT badge classification.
#define TUNER_RULE_LW_RATED_MIN_KHZ 144U
#define TUNER_RULE_SW_RATED_MAX_KHZ 27000U
#define TUNER_RULE_FM_RATED_MIN_KHZ 64000U
#define TUNER_RULE_FM_RATED_MAX_KHZ 108000U
#define TUNER_RULE_AIR_RATED_MIN_KHZ 108000U
#define TUNER_RULE_AIR_RATED_MAX_KHZ 137000U

#define TUNER_RULE_LW_MIN_KHZ       5U
#define TUNER_RULE_LW_MAX_KHZ       519U
#define TUNER_RULE_MW_MIN_KHZ       520U
#define TUNER_RULE_MW_MAX_KHZ       1710U
#define TUNER_RULE_SW_MIN_KHZ       1711U
#define TUNER_RULE_SW_MAX_KHZ       32766U
#define TUNER_RULE_AM_MIN_HZ        (TUNER_RULE_LW_MIN_KHZ * 1000U)
#define TUNER_RULE_AM_MAX_HZ        (TUNER_RULE_SW_MAX_KHZ * 1000U)

#define TUNER_RULE_OIRT_MIN_KHZ     65000U
#define TUNER_RULE_OIRT_MAX_KHZ     74000U
#define TUNER_RULE_FM_MIN_KHZ       46000U
#define TUNER_RULE_FM_MAX_KHZ       327100U
#define TUNER_RULE_FM_MIN_HZ        (TUNER_RULE_FM_MIN_KHZ * 1000U)
#define TUNER_RULE_FM_MAX_HZ        (TUNER_RULE_FM_MAX_KHZ * 1000U)

#define TUNER_RULE_AIR_MIN_KHZ      108000U
#define TUNER_RULE_AIR_MAX_KHZ      327100U
#define TUNER_RULE_AIR_MIN_HZ       (TUNER_RULE_AIR_MIN_KHZ * 1000U)
#define TUNER_RULE_AIR_MAX_HZ       (TUNER_RULE_AIR_MAX_KHZ * 1000U)

#define TUNER_RULE_FM_DEFAULT_HZ    87500000U
#define TUNER_RULE_OIRT_DEFAULT_HZ  67500000U
#define TUNER_RULE_AIR_DEFAULT_HZ   118000000U
#define TUNER_RULE_MW_DEFAULT_HZ    999000U

#define TUNER_RULE_SQUELCH_MIN_DB   (-1)
#define TUNER_RULE_SQUELCH_MAX_DB   120

// Strict bandwidth allowlists matching TEF6686 hardware registers.
bool tuner_rule_fm_bw_khz_valid(uint16_t bw_khz);
bool tuner_rule_am_bw_khz_valid(uint16_t bw_khz);
bool tuner_rule_fm_custom_bw_khz_valid(uint16_t bw_khz);

// Strict frequency validation by band (kHz) and by demodulator (Hz).
bool tuner_rule_band_freq_khz_valid(int band, uint32_t freq_khz);
bool tuner_rule_am_freq_khz_valid(uint32_t freq_khz);
bool tuner_rule_ext_freq_in_range(uint32_t freq_hz, int demod);

// Infer target band for a validated (freq_hz, demod) pair.
// WFM never maps to AIR; AIR is exclusively AM/SAM/NFM in 108..327.1 MHz.
int tuner_rule_infer_band(uint32_t freq_hz, int demod);

// Resolve a demodulator-only switch (without explicit band/frequency).
// Returns false if target_demod is unsupported on current_band and must be
// rejected (e.g. FM/OIRT -> NFM, AIR -> SSB/CW) rather than hijacking band.
// When switching from AIR/AM back to WFM, restores the remembered FM/OIRT
// frequency so the tuner never gets stuck in an illegal AIR + WFM state.
bool tuner_rule_resolve_demod_switch(int current_band,
                                     uint32_t current_hz,
                                     int target_demod,
                                     const uint32_t band_freq_hz[TUNER_RULE_BAND_COUNT],
                                     uint32_t *out_target_hz);

// FM bandwidth restore plan after exiting custom narrow BW or returning from
// AM/sweep. Guarantees auto mode is always selected when neither a valid custom
// filter nor a valid fixed legacy FM bandwidth is active.
typedef enum {
    TUNER_FM_BW_ACTION_AUTO = 0,
    TUNER_FM_BW_ACTION_FIXED,
    TUNER_FM_BW_ACTION_CUSTOM,
} tuner_fm_bw_action_t;

typedef struct {
    tuner_fm_bw_action_t action;
    uint16_t bw_khz;
    bool prime_wide_before_auto;
} tuner_fm_bw_plan_t;

tuner_fm_bw_plan_t tuner_rule_plan_fm_bw_restore(uint16_t fm_custom_bw_khz,
                                                 uint16_t legacy_fm_bw_khz);

// Polar stereo eligibility guard. On V102 (oirt_only=true), polar stereo is
// only valid on WFM FM/OIRT at or below polar_max_khz (74 MHz).
bool tuner_rule_polar_allowed(bool polar_supported,
                              bool oirt_only,
                              uint32_t polar_max_khz,
                              int band,
                              int demod,
                              uint32_t freq_hz);

// H 自动静噪三因子判据（对齐 FM-DX-Tuner 1a147f4）：
// FM: USN < 300、WAM < 230、|offset| < 100；AM: USN < 300、|offset| < 2。
bool tuner_rule_autosquelch_open(bool is_fm, uint16_t usn, uint16_t wam,
                                 int16_t offset);

// 32-bit 毫秒截止时间比较（有符号模差，tick 回绕安全）。
bool tuner_rule_deadline_reached(uint32_t now_ms, uint32_t deadline_ms);
