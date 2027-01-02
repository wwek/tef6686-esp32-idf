/*  SPDX-License-Identifier: GPL-3.0-or-later
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#ifndef TEF_STM32_DSP_H
#define TEF_STM32_DSP_H

#include <stdbool.h>
#include <stdint.h>
#include "../Config.h"
#include "tef6686_patch_stream.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TEF_I2C_ADDR7         0x64U
#define TEF_AM_FILTER_COUNT   14U
#define TEF_DSP_SAMPLE_RATE   40612L
#define TEF_RF_SPLIT_HZ       2300000L
#define TEF_DEFAULT_CW_PITCH  700L
#define TEF_SAM_OFFSET_HZ     1500L

typedef enum {
    TEF_DEMOD_WFM = 0,
    TEF_DEMOD_AM  = 1,
    TEF_DEMOD_USB = 2,
    TEF_DEMOD_LSB = 3,
    TEF_DEMOD_CW  = 4,
    TEF_DEMOD_SAM = 5,
    TEF_DEMOD_NFM = 6,
} tef_demod_t;

typedef struct {
    uint16_t status;
    int16_t  level;       /* 0.1 dBuV */
    uint16_t noise;
    uint16_t cochannel;
    int16_t  offset;
    uint16_t bandwidth;
    uint16_t modulation;
    bool     stereo;
    bool     valid;
} tef_quality_t;

typedef struct {
    uint16_t block_a;
    uint16_t block_b;
    uint16_t block_c;
    uint16_t block_d;
    uint8_t  err_a;
    uint8_t  err_all;
    bool     valid;
} tef_rds_t;

typedef struct {
    bool                 initialized;
    uint16_t             chip_version;
    uint16_t             detected_chip_version;
    bool                 chip_fallback;
    uint16_t             device_id;
    uint16_t             raw_id[3];
    uint16_t             last_op_state;
    uint8_t              init_stage;   /* 0=idle,1=probe,2=state,3=boot,4=id,5=ver,6=patch,7=ok */
    bool                 fmsi;
    tef_patch_variant_t  patch_variant;
    bool                 patch_shared;
    tef_demod_t          demod;
    uint32_t             freq_hz;
    uint32_t             bw_hz;
    uint8_t              am_filter_choice;
    bool                 ssb_agc_fast;
    uint8_t              sam_side;     /* 0=both, 1=usb, 2=lsb */
    bool                 cw_narrow;
    bool                 iq_active;
    tef_iq_mode_t        iq_mode;
    int32_t              iq_offset_hz;
    uint8_t              iq_bw_khz;
    bool                 iq_draft;
} tef_state_t;

/* Lifecycle */
void tef_setup(void);
bool tef_start(void);
void tef_shutdown(void);
void tef_poll(void);
const tef_state_t *tef_get_state(void);

/* Low-level I2C & DSP data-memory access */
bool tef_cmd_write(uint8_t module, uint8_t cmd, uint8_t n_words, const uint16_t *words);
bool tef_cmd_read(uint8_t module, uint8_t cmd, uint8_t n_words, uint16_t *words);
bool tef_write_mem(uint16_t addr, uint16_t value, bool fast);
bool tef_read_mem(uint16_t addr, uint16_t *value);

/* Tuning, demodulation, filters, audio */
bool tef_tune_hz(uint32_t freq_hz, tef_demod_t demod);
bool tef_tune_scan_khz(uint32_t freq_khz, tef_demod_t demod);
bool tef_set_demod(tef_demod_t demod);
bool tef_set_bandwidth_hz(uint32_t bw_hz);
bool tef_set_am_filter(uint8_t choice_1_to_14);
uint16_t tef_get_am_filter_width_01khz(uint8_t choice_1_to_14);
bool tef_set_deemphasis(uint8_t mode);
bool tef_set_agc(uint8_t level);
bool tef_set_attenuation(uint8_t db);
bool tef_set_volume(uint8_t pct);
bool tef_set_mute(bool muted);
bool tef_is_muted(void);
bool tef_set_output_mode(uint8_t mode);
bool tef_set_ims_eq(bool eq_on, bool ims_on);

/* v3.0.0 SSB / CW / SAM controls */
bool tef_set_ssb_agc_fast(bool fast);
bool tef_set_sam_side(uint8_t side);
bool tef_set_cw_narrow(bool on);
bool tef_sam_follow_carrier(void);

/* IQ over soundcard (LOWIF12 on V102/V205; +STEREO_OFFSET/ZERO_IF on V205) */
bool tef_iq_enter(tef_iq_mode_t mode, int32_t offset_hz, uint8_t bw_khz);
bool tef_iq_enter_auto(uint8_t req_bw_khz);
bool tef_iq_exit(void);

/* @IQ 机内直采（DSP Ring IQ，tap=dsp_ring）：TEF_PATCH_LIVE 非侵入式挂钩，
 * 不改变音频输出指针/增益。capture 返回 0=成功，1=无变化，2=硬件失败。 */
#define TEF_DSP_RING_IQ_PAIRS 128U
typedef struct {
    int32_t center_hz;
    uint32_t twice_rate; /* 84375 (42187.5 Hz) 或 81250 (40625 Hz) */
    bool inverted;
    int16_t iq[TEF_DSP_RING_IQ_PAIRS * 2U];
} tef_dsp_ring_iq_raw_t;

bool tef_dsp_ring_iq_prepare(void);
int tef_dsp_ring_iq_capture(tef_dsp_ring_iq_raw_t *out);
void tef_dsp_ring_iq_stop(void);
bool tef_dsp_ring_iq_active(void);

#if TEF_ENABLE_DIAG
/* Diagnostic snapshot of the continuous memory IQ arm state. */
bool tef_mem_diag_status(bool *armed, uint16_t *slot);
#endif

/* Quality & RDS */
bool tef_read_quality(tef_quality_t *out);
bool tef_read_rds(tef_rds_t *out);
void tef_reset_rds(void);
const char *tef_demod_name(tef_demod_t demod);
const char *tef_iq_mode_name(tef_iq_mode_t mode);

#ifdef __cplusplus
}
#endif

#endif /* TEF_STM32_DSP_H */
