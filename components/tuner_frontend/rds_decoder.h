#pragma once

#include "rds_raw.h"
#include <stdbool.h>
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

typedef enum {
    TUNER_RDS_MODE_STANDARD = 0,
    TUNER_RDS_MODE_FAST = 1,
    TUNER_RDS_MODE_RAW_DX = 2,
} tuner_rds_mode_t;

typedef struct {
    bool synced;
    bool has_pi;
    bool has_ps;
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
    char rt[193];
    char ptyn[33];
    char ct[26];
    uint8_t pty;
    uint8_t ecc;
    int16_t ct_offset_minutes;
    bool tp;
    bool ta;
    bool ms;
    uint8_t af_count;
} tuner_rds_state_t;

typedef struct {
    tuner_rds_state_t state;
    char ps_buffer[9];
    char ps_pending[9];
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
    uint8_t af_codes[25];
    uint32_t magic;
    tuner_rds_mode_t mode;
    rds_raw_t *raw_ctx;
} tuner_rds_decoder_t;

void tuner_rds_decoder_reset(tuner_rds_decoder_t *decoder);
void tuner_rds_decoder_deinit(tuner_rds_decoder_t *decoder);
void tuner_rds_decoder_set_mode(tuner_rds_decoder_t *decoder, tuner_rds_mode_t mode);
tuner_rds_mode_t tuner_rds_decoder_get_mode(const tuner_rds_decoder_t *decoder);
void tuner_rds_decoder_process(tuner_rds_decoder_t *decoder, const tef_rds_raw_t *raw);
bool tuner_rds_decoder_process_raw_bits(tuner_rds_decoder_t *decoder, uint16_t status, uint32_t bits);
void tuner_rds_decoder_snapshot(const tuner_rds_decoder_t *decoder, tuner_rds_state_t *state);
