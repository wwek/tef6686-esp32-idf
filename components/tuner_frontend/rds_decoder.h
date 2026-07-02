#pragma once

#include "tef6686.h"
#include <stdbool.h>
#include <stdint.h>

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
    char pi[5];
    char ps[33];
    char rt[193];
    char ptyn[33];
    char ct[26];
    uint8_t pty;
    int16_t ct_offset_minutes;
    bool tp;
    bool ta;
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
} tuner_rds_decoder_t;

void tuner_rds_decoder_reset(tuner_rds_decoder_t *decoder);
void tuner_rds_decoder_process(tuner_rds_decoder_t *decoder, const tef_rds_raw_t *raw);
void tuner_rds_decoder_snapshot(const tuner_rds_decoder_t *decoder, tuner_rds_state_t *state);
