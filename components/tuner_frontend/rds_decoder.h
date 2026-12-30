#pragma once

#include "rds_raw.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef ESP_PLATFORM
#include "tef6686.h"
#else
typedef struct {
    uint16_t status;
    uint16_t block_a;
    uint16_t block_b;
    uint16_t block_c;
    uint16_t block_d;
    uint16_t dec_error;
} tef_rds_raw_t;
#endif

#define TUNER_RDS_AF_MAX               50U
#define TUNER_RDS_EON_MAX              12U
#define TUNER_RDS_GROUP_SLOTS          32U
#define TUNER_EON_TA_RETURN_TIMEOUT_MS 10000U

typedef enum {
    TUNER_RDS_MODE_STANDARD = 0,
    TUNER_RDS_MODE_FAST = 1,
    TUNER_RDS_MODE_RAW_DX = 2,
} tuner_rds_mode_t;

typedef struct {
    uint16_t pi;
    char pi_hex[5];
    char ps[17];
    uint32_t mapped_freq_khz; // 0 = unknown
    uint8_t pty;
    bool has_pty;
    bool tp;
    bool ta;
} tuner_rds_eon_entry_t;

typedef struct {
    uint16_t block_a;
    uint16_t block_b;
    uint16_t block_c;
    uint16_t block_d;
    uint16_t dec_error;
    bool valid;
} tuner_rds_group_frame_t;

typedef struct {
    uint32_t total_groups;
    uint32_t group_counts[TUNER_RDS_GROUP_SLOTS];  // 0=0A, 1=0B, ..., 30=15A, 31=15B
    uint32_t block_total[4];                       // A, B, C, D total blocks observed
    uint32_t block_err_bins[4][4];                 // [block 0..3][err_level 0..3]
    tuner_rds_group_frame_t last_frame[TUNER_RDS_GROUP_SLOTS];
} tuner_rds_stats_t;

typedef struct {
    bool synced;
    bool has_pi;
    bool has_ps;
    bool has_long_ps;
    bool has_rt;
    bool has_ptyn;
    bool has_ct;
    bool has_pty;
    bool has_tp;
    bool has_ta;
    bool has_ms;
    bool has_ecc;
    bool pi_sure;
    uint8_t mode;
    char pi[5];
    char ps[33];
    char long_ps[33];
    char rt[193];
    char rt_raw[129]; // Preserves visible control-code markers (e.g. <0D>, <0A>, <0B>)
    char ptyn[33];
    char ct[26];
    uint8_t pty;
    uint8_t ecc;
    int16_t ct_offset_minutes;
    bool tp;
    bool ta;
    bool ms;
    // AF Method A / B full frequency table (kHz, up to 50 entries)
    uint8_t af_count;
    bool af_method_b;
    uint32_t af_list_khz[TUNER_RDS_AF_MAX];
    bool af_is_regional[TUNER_RDS_AF_MAX];
    // Group 14A/14B EON table & active TA switch trigger
    uint8_t eon_count;
    tuner_rds_eon_entry_t eon[TUNER_RDS_EON_MAX];
    bool eon_ta_active;
    uint32_t eon_ta_freq_khz;
    uint16_t eon_ta_pi;
} tuner_rds_state_t;

typedef enum {
    TUNER_EON_TA_IDLE = 0,
    TUNER_EON_TA_SWITCHED,
} tuner_eon_ta_state_t;

typedef enum {
    TUNER_EON_TA_ACT_NONE = 0,
    TUNER_EON_TA_ACT_TUNE_TO_TA,
    TUNER_EON_TA_ACT_RETURN_ORIGIN,
} tuner_eon_ta_action_t;

typedef struct {
    tuner_eon_ta_state_t state;
    bool enabled;
    uint8_t origin_band;
    uint32_t origin_freq_khz;
    uint32_t target_freq_khz;
    uint16_t target_pi;
    char target_ps[17];
    uint32_t last_ta_seen_ms;
} tuner_eon_ta_tracker_t;

typedef struct {
    tuner_rds_state_t state;
    tuner_rds_stats_t stats;
    uint32_t tuned_freq_khz;
    char ps_buffer[9];
    char ps_pending[9];
    char lps_buffer[33];
    char lps_pending[33];
    uint8_t lps_segments;
    char rt_buffer[65];
    char ptyn_buffer[9];
    bool ps_segments[4];
    bool ptyn_segments[2];
    uint16_t rt_segments;
    uint8_t rt_expected_segments;
    uint8_t ps_stable_count;
    bool rt_ab;
    bool rt_ab_valid;
    bool rt_is_2b;
    bool rt_group_valid;
    uint16_t previous_a;
    uint16_t previous_b;
    uint16_t previous_c;
    uint16_t previous_d;
    uint8_t af_codes[TUNER_RDS_AF_MAX];
    bool af_lf_mf_next;
    char eon_ps_buf[TUNER_RDS_EON_MAX][9];
    uint32_t magic;
    tuner_rds_mode_t mode;
    rds_raw_t *raw_ctx;
} tuner_rds_decoder_t;

void tuner_rds_decoder_reset(tuner_rds_decoder_t *decoder);
void tuner_rds_decoder_deinit(tuner_rds_decoder_t *decoder);
void tuner_rds_decoder_set_mode(tuner_rds_decoder_t *decoder, tuner_rds_mode_t mode);
tuner_rds_mode_t tuner_rds_decoder_get_mode(const tuner_rds_decoder_t *decoder);
void tuner_rds_decoder_set_tuned_freq(tuner_rds_decoder_t *decoder, uint32_t freq_khz);
void tuner_rds_decoder_process(tuner_rds_decoder_t *decoder, const tef_rds_raw_t *raw);
bool tuner_rds_decoder_process_raw_bits(tuner_rds_decoder_t *decoder, uint16_t status, uint32_t bits);
void tuner_rds_decoder_snapshot(const tuner_rds_decoder_t *decoder, tuner_rds_state_t *state);
void tuner_rds_decoder_get_stats(const tuner_rds_decoder_t *decoder, tuner_rds_stats_t *stats);
const char *tuner_rds_group_name(uint8_t group_idx);

// Pure-C, 32-bit tick wrap-safe EON TA auto-switch & 10 s return state machine.
void tuner_eon_ta_init(tuner_eon_ta_tracker_t *tr);
void tuner_eon_ta_set_enabled(tuner_eon_ta_tracker_t *tr, bool enabled);
void tuner_eon_ta_cancel(tuner_eon_ta_tracker_t *tr);
tuner_eon_ta_action_t tuner_eon_ta_step(tuner_eon_ta_tracker_t *tr,
                                        const tuner_rds_state_t *rds,
                                        uint8_t current_band,
                                        uint32_t current_freq_khz,
                                        uint32_t now_ms,
                                        uint32_t *out_target_freq_khz);
uint8_t tuner_eon_ta_remaining_sec(const tuner_eon_ta_tracker_t *tr, uint32_t now_ms);
