/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  TEF6686 v3.0.0 Unlocked DSP Driver (WFM/AM/USB/LSB/CW/SAM/NFM/AIR/IQ).
 *  Ported from PE5PVB/TEF6686_ESP32 v3.0.0 and tef6686-esp32-idf.
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#include "tef6686_dsp.h"
#include "tef6686_patch_data.h"
#include "stm32_i2c.h"
#include "stm32_i2s.h"
#ifndef TEF_HOST_TEST
#include <Arduino.h>
#else
extern void delay(unsigned long ms);
extern void delayMicroseconds(unsigned int us);
extern uint32_t millis(void);
extern uint32_t micros(void);
#endif
#include <string.h>

/* TEF6686 module & command IDs */
enum {
    MOD_START   = 20,
    MOD_FM      = 32,
    MOD_AM      = 33,
    MOD_AUDIO   = 48,
    MOD_APPL    = 64,
};

enum {
    CMD_TUNE_TO       = 1,
    CMD_SET_BW        = 10,
    CMD_SET_RFAGC     = 11,
    CMD_SET_ANTENNA   = 12,
    CMD_SET_AM_COCH   = 14,
    CMD_SET_MPH       = 20,
    CMD_SET_EQ        = 22,
    CMD_SET_NB        = 23,
    CMD_SET_NB_OPT    = 24,
    CMD_SET_DEEMP     = 31,
    CMD_SET_SI        = 32,
    CMD_SET_LVL_STEP  = 38,
    CMD_SET_LVL_OFFS  = 39,
    CMD_SET_SM_TIME   = 40,
    CMD_SET_SM_LVL    = 42,
    CMD_SET_SM_NOISE  = 43,
    CMD_SET_SM_MPH    = 44,
    CMD_SET_SM_MAX    = 45,
    CMD_SET_HC_TIME   = 50,
    CMD_SET_HC_MOD    = 51,
    CMD_SET_HC_LVL    = 52,
    CMD_SET_HC_NOISE  = 53,
    CMD_SET_HC_MPH    = 54,
    CMD_SET_HC_MAX    = 55,
    CMD_SET_HC_MIN    = 56,
    CMD_SET_LC_MAX    = 57,
    CMD_SET_LC_MIN    = 58,
    CMD_SET_HC_OPT    = 59,
    CMD_SET_ST_TIME   = 60,
    CMD_SET_ST_MOD    = 61,
    CMD_SET_ST_LVL    = 62,
    CMD_SET_ST_NOISE  = 63,
    CMD_SET_ST_MPH    = 64,
    CMD_SET_ST_MAX    = 65,
    CMD_SET_ST_MIN    = 66,
    CMD_SET_SHB_TIME  = 70,
    CMD_SET_SHB_MOD   = 71,
    CMD_SET_SHB_LVL   = 72,
    CMD_SET_SHB_NOISE = 73,
    CMD_SET_SHB_MPH   = 74,
    CMD_SET_SHB_MAX   = 75,
    CMD_SET_SHB_MIN   = 76,
    CMD_SET_RDS       = 81,
    CMD_SET_SPECIALS  = 85,
    CMD_SET_SBB_TIME  = 90,
    CMD_SET_SBB_GAIN  = 91,
    CMD_SET_SBB_BIAS  = 92,
    CMD_GET_QUALITY   = 128,
    CMD_GET_RDS_DATA  = 131,
    CMD_GET_SIGNAL    = 133,
};

enum {
    AUD_SET_VOLUME     = 10,
    AUD_SET_MUTE       = 11,
    AUD_SET_OUTPUT_SRC = 13,
    AUD_SET_ANA_OUT    = 21,
    AUD_SET_DIG_IO     = 22,
};

#define TEF_AUDIO_SIG_IIS_SD_1 33U
#define TEF_AUDIO_SIG_DAC_LR   128U
#define TEF_AUDIO_SRC_DSP      224U

enum {
    APPL_SET_OPMODE  = 1,
    APPL_SET_REFCLK  = 4,
    APPL_ACTIVATE    = 5,
    APPL_GET_STATUS  = 128,
    APPL_GET_ID      = 130,
};

/* Chip-specific DSP data-memory cell map (matches tef6686_iq_patch.c & tef6686.c).
 * In single-chip builds only the compiled table exists and LTO constant-folds
 * every access; in TEF_PATCH_AUTO builds chip_cells() selects by s_st.chip_version. */
typedef struct {
    uint16_t shift;
    uint16_t shift_in;
    uint16_t fine_air;
    uint16_t ssb_zero_base;
    uint16_t ssb_init;
    uint16_t tone;
    uint16_t ssb_agc;       /* 0 on V102 (no dedicated SSB AGC cell) */
    uint16_t cw_narrow;
    uint16_t sam_switch;
    uint16_t fm_khz;
    uint16_t am_tap_base;
    uint16_t am_width_base;
    uint16_t aud_l_ptr;
    uint16_t aud_r_ptr;
    uint16_t aud_l_def;
    uint16_t aud_r_def;
    uint16_t iq_out_l;
    uint16_t iq_out_r;
    uint16_t lut_val_off;
    uint16_t lut_val_det;
    uint16_t lut_val_gain;
    uint16_t lut_val_half;
    uint8_t  lut_entry_det;
    uint8_t  lut_entry_nfm;
    uint8_t  lut_entry_gain;
    uint8_t  lut_entry_half;
} tef_chip_cells_t;

#if TEF_CHIP_V205
static const tef_chip_cells_t s_cells_205 = {
    .shift          = 0x17B9U,
    .shift_in       = 0x17B8U,
    .fine_air       = 0x17BAU,
    .ssb_zero_base  = 0x17BCU,
    .ssb_init       = 0x17BFU,
    .tone           = 0x17C3U,
    .ssb_agc        = 0x17C5U,
    .cw_narrow      = 0x17C6U,
    .sam_switch     = 0x17C7U,
    .fm_khz         = 0x1D03U,
    .am_tap_base    = 0x1127U,
    .am_width_base  = 0x116BU,
    .aud_l_ptr      = 0x18FCU,
    .aud_r_ptr      = 0x18FDU,
    .aud_l_def      = 0x18ADU,
    .aud_r_def      = 0x18AEU,
    .iq_out_l       = 0x1A5EU,
    .iq_out_r       = 0x1A5FU,
    .lut_val_off    = 0xDFFFU,
    .lut_val_det    = 0x824DU,
    .lut_val_gain   = 0x824BU,
    .lut_val_half   = 0xB083U,
    .lut_entry_det  = 47U,
    .lut_entry_nfm  = 48U,
    .lut_entry_gain = 46U,
    .lut_entry_half = 27U,
};
#endif

#if TEF_CHIP_V102
static const tef_chip_cells_t s_cells_102 = {
    .shift          = 0x07F9U,
    .shift_in       = 0x07F8U,
    .fine_air       = 0x07FAU,
    .ssb_zero_base  = 0x07F0U,
    .ssb_init       = 0x07F3U,
    .tone           = 0x07FEU,
    .ssb_agc        = 0U,
    .cw_narrow      = 0x0802U,
    .sam_switch     = 0x0803U,
    .fm_khz         = 0x1D8EU,
    .am_tap_base    = 0x10DFU,
    .am_width_base  = 0x1123U,
    .aud_l_ptr      = 0x0751U,
    .aud_r_ptr      = 0x0752U,
    .aud_l_def      = 0x08F9U,
    .aud_r_def      = 0x08FAU,
    .iq_out_l       = 0x0D1EU,
    .iq_out_r       = 0x0D1FU,
    .lut_val_off    = 0x3FFFU,
    .lut_val_det    = 0x421DU,
    .lut_val_gain   = 0x421BU,
    .lut_val_half   = 0x668EU,
    .lut_entry_det  = 29U,
    .lut_entry_nfm  = 36U,
    .lut_entry_gain = 33U,
    .lut_entry_half = 61U,
};
#endif

#define LUT_BASE_ADDR       0x0EA0U

static const uint16_t s_fm_bw_khz[] = {
    56, 64, 72, 84, 97, 114, 133, 151, 168, 184, 200, 217, 236, 254, 287, 311
};

#if TEF_ENABLE_AM_FILTERS
static const uint16_t s_am_widths[TEF_AM_FILTER_COUNT] = {
    30, 40, 60, 80, 18, 20, 24, 35, 47, 51, 70, 100, 120, 170
};

static const int16_t s_am_taps[TEF_AM_FILTER_COUNT][8] = {
    {-31, -93, -63, 346, 1435, 3206, 5154, 6451},
    {-64, -268, -516, -378, 751, 3075, 5910, 7890},
    {133, 202, -284, -1214, -1179, 1514, 6493, 10600},
    {-80, 152, 692, 51, -1987, -1280, 5557, 13423},
    {149, 512, 945, 1628, 2358, 3100, 3681, 4010},
    {-38, 230, 658, 1365, 2281, 3256, 4080, 4553},
    {-113, -37, 269, 967, 2062, 3375, 4573, 5290},
    {-292, -506, -484, 150, 1570, 3572, 5563, 6811},
    {1, -412, -897, -911, 349, 3087, 6426, 8741},
    {108, -190, -800, -1164, -195, 2674, 6562, 9390},
    {370, 881, 451, -1143, -2141, 320, 6211, 11435},
    {-91, -533, 175, 1335, -862, -3174, 3856, 15679},
    {614, 252, -1105, 790, 1441, -3548, 1068, 16871},
    {1046, -731, 704, -364, -451, 2034, -5372, 19517},
};
#endif

static tef_state_t s_st;

static void tef_iq_sync_audio_gain(void)
{
#if AUDIO_I2S_ENABLED
    stm32_i2s_set_iq_mem_gain(s_st.iq_active && s_st.iq_mode == TEF_IQ_MEMORY);
#endif
}

static uint16_t s_tuned_am = 0;
static int32_t s_last_fine_tuned = 0;
static uint8_t s_fm_khz = 0;
static bool s_fm_khz_valid = false;
static uint16_t s_am_slot_width[2] = {0, 0};
static uint8_t s_am_slot_last = 0;
static uint8_t s_volume_pct = 100;
static bool s_muted = false;
static uint8_t s_attenuation_db = 0U;
static uint32_t s_last_fm_hz = 0UL;
static uint32_t s_last_am_hz = 0UL;
static uint32_t s_last_sam_ms = 0;
static void tef_reset_attenuation_after_tune(void);
#if TEF_ENABLE_IQ
static uint32_t s_last_iq_ptr_ms = 0;
static bool s_ring_internal = false;
static void tef_live_reset(void);
static bool tef_ring_pending(void);
#endif

static const tef_chip_cells_t *chip_cells(void)
{
#if TEF_PATCH_AUTO
    return (s_st.chip_version == 205U) ? &s_cells_205 : &s_cells_102;
#elif TEF_CHIP_V205
    return &s_cells_205;
#else
    return &s_cells_102;
#endif
}

static bool chip_is_v205(void)
{
#if TEF_PATCH_AUTO
    return s_st.chip_version == 205U;
#elif TEF_CHIP_V205
    return true;
#else
    return false;
#endif
}

static bool tef_write_raw(const uint8_t *data, uint16_t len)
{
    return stm32_i2c_write(TEF_I2C_ADDR7, data, len);
}

static void tef_delay_ms(uint32_t ms)
{
    delay(ms);
}

bool tef_cmd_write(uint8_t module, uint8_t cmd, uint8_t n_words, const uint16_t *words)
{
    uint8_t buf[19];
    if (n_words > 8U) {
        return false;
    }
    buf[0] = module;
    buf[1] = cmd;
    buf[2] = 1U;
    for (uint8_t i = 0; i < n_words; i++) {
        buf[3U + i * 2U] = (uint8_t)(words[i] >> 8U);
        buf[4U + i * 2U] = (uint8_t)(words[i] & 0xFFU);
    }
    return tef_write_raw(buf, (uint16_t)(3U + n_words * 2U));
}

bool tef_cmd_read(uint8_t module, uint8_t cmd, uint8_t n_words, uint16_t *words)
{
    uint8_t hdr[3] = {module, cmd, 1U};
    uint8_t rx[16];
    if (n_words == 0U || n_words > 8U || !words) {
        return false;
    }
    if (!tef_write_raw(hdr, sizeof(hdr))) {
        return false;
    }
    delayMicroseconds(27);
    if (!stm32_i2c_read(TEF_I2C_ADDR7, rx, (uint16_t)(n_words * 2U))) {
        return false;
    }
    for (uint8_t i = 0; i < n_words; i++) {
        words[i] = (uint16_t)(((uint16_t)rx[i * 2U] << 8U) | rx[i * 2U + 1U]);
    }
    return true;
}

static bool cmd1(uint8_t mod, uint8_t cmd, uint16_t a)
{
    return tef_cmd_write(mod, cmd, 1U, &a);
}

static bool cmd2(uint8_t mod, uint8_t cmd, uint16_t a, uint16_t b)
{
    uint16_t w[2] = {a, b};
    return tef_cmd_write(mod, cmd, 2U, w);
}

static bool cmd3(uint8_t mod, uint8_t cmd, uint16_t a, uint16_t b, uint16_t c)
{
    uint16_t w[3] = {a, b, c};
    return tef_cmd_write(mod, cmd, 3U, w);
}

static bool cmd4(uint8_t mod, uint8_t cmd, uint16_t a, uint16_t b, uint16_t c, uint16_t d)
{
    uint16_t w[4] = {a, b, c, d};
    return tef_cmd_write(mod, cmd, 4U, w);
}

bool tef_write_mem(uint16_t addr, uint16_t value, bool fast)
{
    uint8_t cmd[9] = {
        0xFA, 0x02, 0x01, 0x00, 0x00,
        (uint8_t)(addr >> 8U), (uint8_t)(addr & 0xFFU),
        (uint8_t)(value >> 8U), (uint8_t)(value & 0xFFU),
    };
    if (!tef_write_raw(cmd, sizeof(cmd))) {
        return false;
    }
    if (!fast) {
        delay(2);
    }
    return true;
}

bool tef_read_mem(uint16_t addr, uint16_t *value)
{
    uint8_t cmd[7] = {
        0xFA, 0x82, 0x01, 0x00, 0x00,
        (uint8_t)(addr >> 8U), (uint8_t)(addr & 0xFFU),
    };
    uint8_t rx[2];
    if (!value || !tef_write_raw(cmd, sizeof(cmd))) {
        return false;
    }
    if (!stm32_i2c_read(TEF_I2C_ADDR7, rx, 2U)) {
        return false;
    }
    *value = (uint16_t)(((uint16_t)rx[0] << 8U) | rx[1]);
    return true;
}

static uint16_t read_op_state(void)
{
    uint16_t st = 0xFFFFU;
    if (!tef_cmd_read(MOD_APPL, APPL_GET_STATUS, 1U, &st)) {
        return 0xFFFFU;
    }
    return st;
}

static bool wait_op_state(uint16_t target, uint32_t timeout_ms)
{
    uint32_t start = millis();
    while ((uint32_t)(millis() - start) < timeout_ms) {
        if (read_op_state() == target) {
            return true;
        }
        delay(2);
    }
    return read_op_state() == target;
}

static bool tef_unlock_fmsi(void)
{
    static const uint8_t set6689[7] = {0xFA, 0x01, 0x01, 0x00, 0x00, 0x00, 0x03};
    const uint8_t *c0 = NULL;
    const uint8_t *c1 = NULL;
#if TEF_CHIP_V205
    static const uint8_t c0_205[7] = {0x40, 0x02, 0x01, 0x36, 0xC9, 0xAF, 0x64};
    static const uint8_t c1_205[7] = {0x40, 0x02, 0x01, 0xA1, 0xEC, 0x50, 0xF6};
    if (chip_is_v205()) {
        c0 = c0_205;
        c1 = c1_205;
    }
#endif
#if TEF_CHIP_V102
    static const uint8_t c0_102[7] = {0x40, 0x02, 0x01, 0x8B, 0x9D, 0xF1, 0xCE};
    static const uint8_t c1_102[7] = {0x40, 0x02, 0x01, 0xF0, 0x39, 0xCC, 0x1C};
    if (!c0) {
        c0 = c0_102;
        c1 = c1_102;
    }
#endif
    if (!c0 || !c1) return false;
    if (!tef_write_raw(c0, 7U)) return false;
    delay(2);
    if (!tef_write_raw(c1, 7U)) return false;
    delay(2);
    if (!tef_write_raw(set6689, sizeof(set6689))) return false;
    delay(2);
    return true;
}

/* Exact PE5PVB v3.0.0 State-1 data-memory unlock + startValues + clock init. */
static bool tef_init_clock_and_unlock(tef_patch_variant_t variant, bool fast)
{
    static const uint8_t activate[3] = {0x14, 0x00, 0x01};
    if (!tef_write_raw(activate, sizeof(activate))) {
        return false;
    }
    if (fast) {
        if (!wait_op_state(1U, 150U)) {
            return false;
        }
    } else {
        delay(50);
    }

    if (chip_is_v205()) {
#if TEF_CHIP_V205
        (void)variant;
        (void)tef_unlock_fmsi();
        static const uint8_t unlock205[7] = {0x40, 0x02, 0x01, 0x57, 0xB2, 0x2B, 0xD9};
        static const uint8_t block205[7]  = {0x40, 0x02, 0x01, 0x36, 0xC9, 0xAF, 0x64};
        if (!tef_write_raw(unlock205, sizeof(unlock205))) return false;
        if (!tef_write_raw(block205, sizeof(block205))) return false;
        delay(5);
        for (size_t i = 0; i < startValues205Count; i++) {
            if (!tef_write_mem((uint16_t)(0x178DU + i), startValues205[i], fast)) {
                return false;
            }
        }
#else
        return false;
#endif
    } else {
#if TEF_CHIP_V102
        static const uint8_t unlock102[7] = {0x40, 0x02, 0x01, 0x78, 0xE7, 0x88, 0x73};
        static const uint8_t getset102[7] = {0x40, 0x02, 0x01, 0x8B, 0x9D, 0xF1, 0xCE};
        if (!tef_write_raw(unlock102, sizeof(unlock102))) return false;
        delay(5);
        for (size_t i = 0; i < startValues102Count; i++) {
            if (!tef_write_mem(startValues102[i].address, startValues102[i].value, fast)) {
                return false;
            }
        }
        if (variant != TEF_PATCH_NORMAL) {
            if (!tef_write_mem(0x0DB3U, 0U, true)) return false;
            if (!tef_write_mem(0x0DD8U, 0U, true)) return false;
        }
        if (((unsigned)variant & (unsigned)TEF_PATCH_AIR) != 0U) {
            if (!tef_write_mem(0x0D8EU, 0x0254U, true)) return false;
            if (!tef_write_mem(0x0D8FU, 0x3880U, true)) return false;
        }
        (void)tef_unlock_fmsi();
        if (!tef_write_raw(unlock102, sizeof(unlock102))) return false;
        if (!tef_write_raw(getset102, sizeof(getset102))) return false;
        delay(5);
#else
        return false;
#endif
    }

    const uint32_t clk = TEF_REF_CLOCK_HZ;
    if (!cmd3(MOD_APPL, APPL_SET_REFCLK, (uint16_t)(clk >> 16U), (uint16_t)clk, 0U)) {
        return false;
    }
    if (!cmd1(MOD_APPL, APPL_ACTIVATE, 1U)) {
        return false;
    }
    if (fast) {
        return wait_op_state(2U, 200U);
    }
    delay(100);
    return read_op_state() >= 2U;
}

static bool tef_apply_audio_route(void)
{
    bool ok = true;
    /* Route both analog DAC L/R (128) and digital IIS_SD_1 (33) from Audio DSP (224). */
    ok = ok && cmd2(MOD_AUDIO, AUD_SET_ANA_OUT, TEF_AUDIO_SIG_DAC_LR, 1U);
    ok = ok && cmd2(MOD_AUDIO, AUD_SET_OUTPUT_SRC, TEF_AUDIO_SIG_DAC_LR, TEF_AUDIO_SRC_DSP);
#if AUDIO_I2S_ENABLED
    ok = ok && cmd2(MOD_AUDIO, AUD_SET_OUTPUT_SRC, TEF_AUDIO_SIG_IIS_SD_1, TEF_AUDIO_SRC_DSP);
    {
        uint16_t dig[5] = {
            TEF_AUDIO_SIG_IIS_SD_1,
            2U,  /* Output mode */
            16U, /* 16-bit I2S Philips */
            (uint16_t)(AUDIO_I2S_MASTER ? 256U : 0U),
            4800U /* 48.00 kHz in 10 Hz units */
        };
        ok = ok && tef_cmd_write(MOD_AUDIO, AUD_SET_DIG_IO, 5U, dig);
    }
#endif
    ok = ok && tef_set_volume(s_volume_pct);
    ok = ok && tef_set_mute(s_muted);
    return ok;
}

static bool tef_apply_base_config(void)
{
    bool ok = true;
    ok = ok && cmd3(MOD_FM, CMD_SET_NB, 1, 1000, 1000);
    ok = ok && cmd4(MOD_FM, CMD_SET_NB_OPT, 225, 112, 250, 225);
    {
        static const uint16_t lvl_step[7] = {
            (uint16_t)-1, (uint16_t)-1, (uint16_t)-1, (uint16_t)-1,
            (uint16_t)-4, (uint16_t)-8, 0
        };
        ok = ok && tef_cmd_write(MOD_FM, CMD_SET_LVL_STEP, 7U, lvl_step);
    }
    ok = ok && cmd1(MOD_FM, CMD_SET_LVL_OFFS, (uint16_t)(int16_t)TEF_FM_LEVEL_OFFSET_DB10);
    ok = ok && cmd4(MOD_FM, CMD_SET_SM_TIME, 120, 500, 10, 20);
    ok = ok && cmd3(MOD_FM, CMD_SET_SM_LVL, 1, 50, 220);
    ok = ok && cmd3(MOD_FM, CMD_SET_SM_NOISE, 1, 500, 1000);
    ok = ok && cmd3(MOD_FM, CMD_SET_SM_MPH, 1, 500, 1000);
    ok = ok && cmd2(MOD_FM, CMD_SET_SM_MAX, 1, 60);
    ok = ok && cmd4(MOD_FM, CMD_SET_HC_TIME, 100, 200, 10, 80);
    ok = ok && cmd4(MOD_FM, CMD_SET_HC_MOD, 0, 250, 130, 500);
    ok = ok && cmd3(MOD_FM, CMD_SET_HC_LVL, 1, 40, 100);
    ok = ok && cmd3(MOD_FM, CMD_SET_HC_NOISE, 0, 360, 300);
    ok = ok && cmd3(MOD_FM, CMD_SET_HC_MPH, 3, 200, 320);
    ok = ok && cmd2(MOD_FM, CMD_SET_HC_MAX, 1, 3000);
    ok = ok && cmd2(MOD_FM, CMD_SET_HC_MIN, 0, 15000);
    ok = ok && cmd2(MOD_FM, CMD_SET_LC_MAX, 1, 1);
    ok = ok && cmd2(MOD_FM, CMD_SET_LC_MIN, 1, 1);
    ok = ok && cmd1(MOD_FM, CMD_SET_HC_OPT, 1);
    ok = ok && cmd4(MOD_FM, CMD_SET_SHB_TIME, 500, 2000, 20, 20);
    ok = ok && cmd4(MOD_FM, CMD_SET_SHB_MOD, 0, 240, 120, 670);
    ok = ok && cmd3(MOD_FM, CMD_SET_SHB_LVL, 3, 600, 240);
    ok = ok && cmd3(MOD_FM, CMD_SET_SHB_NOISE, 3, 160, 140);
    ok = ok && cmd3(MOD_FM, CMD_SET_SHB_MPH, 3, 160, 140);
    ok = ok && cmd2(MOD_FM, CMD_SET_SHB_MAX, 1, 4000);
    ok = ok && cmd2(MOD_FM, CMD_SET_SHB_MIN, 0, 7000);

    ok = ok && cmd1(MOD_AM, CMD_SET_LVL_OFFS, (uint16_t)(int16_t)TEF_AM_LEVEL_OFFSET_DB10);

    if (s_st.fmsi) {
        ok = ok && cmd1(MOD_FM, CMD_SET_SI, 1);
        ok = ok && cmd4(MOD_FM, CMD_SET_ST_MOD, 0, 210, 90, 500);
        ok = ok && cmd3(MOD_FM, CMD_SET_ST_LVL, 0, 460, 240);
        ok = ok && cmd3(MOD_FM, CMD_SET_ST_NOISE, 0, 240, 200);
        ok = ok && cmd3(MOD_FM, CMD_SET_ST_MPH, 0, 240, 200);
        ok = ok && cmd1(MOD_FM, CMD_SET_ST_MAX, 0);
        ok = ok && cmd2(MOD_FM, CMD_SET_ST_MIN, 0, 400);
        ok = ok && cmd2(MOD_FM, CMD_SET_SBB_TIME, 10, 10);
        ok = ok && cmd4(MOD_FM, CMD_SET_SBB_GAIN, 700, 600, 500, 400);
        ok = ok && cmd4(MOD_FM, CMD_SET_SBB_BIAS, 100, 75, 50, 25);
    } else {
        ok = ok && cmd1(MOD_FM, CMD_SET_SI, 0);
        ok = ok && cmd4(MOD_FM, CMD_SET_ST_TIME, 200, 4000, 20, 80);
        ok = ok && cmd4(MOD_FM, CMD_SET_ST_MOD, 0, 210, 90, 500);
        ok = ok && cmd3(MOD_FM, CMD_SET_ST_LVL, 1, 460, 240);
        ok = ok && cmd3(MOD_FM, CMD_SET_ST_NOISE, 3, 240, 200);
        ok = ok && cmd3(MOD_FM, CMD_SET_ST_MPH, 3, 240, 200);
        ok = ok && cmd1(MOD_FM, CMD_SET_ST_MAX, 1);
        ok = ok && cmd2(MOD_FM, CMD_SET_ST_MIN, 0, 400);
    }

    /* Enter active operation mode BEFORE applying audio routing/I2S/unmute so
     * TEF6686 does not keep its post-standby mute asserted and IIS_SD_1 starts
     * driving 48 kHz BCLK/WS cleanly. */
    ok = ok && cmd1(MOD_APPL, APPL_SET_OPMODE, 0);
    delay(50);
    ok = ok && tef_apply_audio_route();
    delay(10);
    return ok;
}

static bool tef_patch_mode(tef_patch_variant_t variant)
{
    const tef_chip_cells_t *c = chip_cells();
    const bool ssb = ((unsigned)variant & (unsigned)TEF_PATCH_SSB) != 0U;
    const bool nfm = ((unsigned)variant & (unsigned)TEF_PATCH_NFM) != 0U;
    const bool air = ((unsigned)variant & (unsigned)TEF_PATCH_AIR) != 0U;

    const uint16_t entries[5][2] = {
        {c->lut_entry_det,  c->lut_val_off},
        {c->lut_entry_nfm,  nfm ? c->lut_val_det : c->lut_val_off},
        {c->lut_entry_gain, ssb ? c->lut_val_gain : c->lut_val_off},
        {c->lut_entry_det,  ssb ? c->lut_val_det : c->lut_val_off},
        {c->lut_entry_half, ssb ? c->lut_val_half : c->lut_val_off},
    };

    if (ssb) {
        for (uint16_t i = 0; i < 4U; i++) {
            if (!tef_write_mem((uint16_t)(c->ssb_zero_base + i), 0U, true)) {
                return false;
            }
        }
    }

    const uint8_t count = air ? 4U : 5U;
    for (uint8_t i = 0; i < count; i++) {
        if (!tef_write_mem((uint16_t)(LUT_BASE_ADDR + entries[i][0]), entries[i][1], true)) {
            return false;
        }
    }

    if (ssb && c->ssb_agc != 0U) {
        if (!tef_write_mem(c->ssb_agc, s_st.ssb_agc_fast ? 2000U : 24000U, true)) {
            return false;
        }
    }

    s_st.patch_variant = variant;
    s_tuned_am = 0;
    return true;
}

static bool tef_load_image(tef_patch_variant_t variant, tef_iq_mode_t iq_mode, bool fast)
{
    const bool restart_i2s = s_st.initialized;
    if (s_st.initialized) {
        (void)cmd1(MOD_AUDIO, AUD_SET_MUTE, 1U);
#if AUDIO_I2S_ENABLED
        /* Stop SPI1 I2S/DMA before resetting TEF6686 so BCLK/WS glitches during
         * patch download cannot trigger SPI1 OVR interrupts. */
        stm32_i2s_stop();
#endif
    }

    bool used_fast = fast;
    if (!tef_patch_stream_send_chip(s_st.chip_version, variant, iq_mode,
                                    used_fast, tef_write_raw, tef_delay_ms)) {
        if (!used_fast) {
#if AUDIO_I2S_ENABLED
            if (restart_i2s) stm32_i2s_request_restart();
#endif
            return false;
        }
        used_fast = false;
        if (!tef_patch_stream_send_chip(s_st.chip_version, variant, iq_mode,
                                        false, tef_write_raw, tef_delay_ms)) {
#if AUDIO_I2S_ENABLED
            if (restart_i2s) stm32_i2s_request_restart();
#endif
            return false;
        }
    }

    if (!tef_init_clock_and_unlock(variant, used_fast)) {
#if AUDIO_I2S_ENABLED
        if (restart_i2s) stm32_i2s_request_restart();
#endif
        return false;
    }

    s_am_slot_width[0] = 0;
    s_am_slot_width[1] = 0;
    s_fm_khz_valid = false;
    s_tuned_am = 0;
    s_last_fine_tuned = 0;
    s_attenuation_db = 0U;
    s_st.patch_variant = variant;
    s_st.patch_shared = (variant != TEF_PATCH_NORMAL && variant != TEF_PATCH_IQ);

    if (!tef_apply_base_config()) {
#if AUDIO_I2S_ENABLED
        if (restart_i2s) stm32_i2s_request_restart();
#endif
        return false;
    }

    /* TEF6686 I2S master clock is active again; re-sync slave immediately
     * (auto-arms deferred retry in stm32_i2s_loop() if WS is not ready yet). */
#if AUDIO_I2S_ENABLED
    if (restart_i2s) {
        (void)stm32_i2s_start();
    }
#endif

    if (s_st.patch_shared) {
        return tef_patch_mode(variant);
    }
    return true;
}

static bool tef_use_patch(tef_patch_variant_t variant, bool fm)
{
#if TEF_ENABLE_IQ
    /* 内部重调谐（加载 LIVE 补丁后的频点恢复）保留补丁镜像中的 LIVE 位。 */
    if (s_ring_internal) {
        variant = (tef_patch_variant_t)((unsigned)variant |
                   ((unsigned)s_st.patch_variant &
                    (unsigned)(TEF_PATCH_LIVE | TEF_PATCH_LIVE_AUDIO)));
    }
#endif
    if (s_st.patch_variant == variant && !(fm && s_st.patch_shared)) {
        return true;
    }
    if (s_st.patch_shared && !fm &&
        (((unsigned)s_st.patch_variant & (unsigned)TEF_PATCH_AIR) ==
         ((unsigned)variant & (unsigned)TEF_PATCH_AIR))) {
        if (!tef_patch_mode(variant)) {
            return false;
        }
        if (((unsigned)variant & (unsigned)TEF_PATCH_SSB) == 0U) {
            (void)cmd2(MOD_AM, CMD_SET_HC_MIN, 0, 7000);
        }
        return true;
    }
    return tef_load_image(variant, TEF_IQ_OFF, true);
}

void tef_setup(void)
{
#if TEF_ENABLE_IQ
    tef_live_reset();
#endif
    memset(&s_st, 0, sizeof(s_st));
    s_st.demod = TEF_DEMOD_WFM;
    s_st.freq_hz = 87500000UL;
    s_st.am_filter_choice = 2U; /* 4.0 kHz default */
    s_attenuation_db = 0U;
    s_last_fm_hz = 0UL;
    s_last_am_hz = 0UL;
    stm32_i2c_init(TEF_I2C_CLOCK_HZ);
}

bool tef_start(void)
{
    s_st.initialized = false;
    s_st.chip_version = 0U;
    s_st.detected_chip_version = 0U;
    s_st.chip_fallback = false;
    s_st.device_id = 0U;
    s_st.raw_id[0] = 0U;
    s_st.raw_id[1] = 0U;
    s_st.raw_id[2] = 0U;
    s_st.last_op_state = 0xFFFFU;
    s_st.init_stage = 1U;

    /* Allow TEF6686 cold power-on reset to settle before first I2C access. */
    delay(50);

    bool probed = false;
    for (uint8_t attempt = 0; attempt < 3U; attempt++) {
        if (stm32_i2c_probe(TEF_I2C_ADDR7)) {
            probed = true;
            break;
        }
        stm32_i2c_recover();
        delay(20);
    }
    if (!probed) {
        return false;
    }

    s_st.init_stage = 2U;
    uint16_t state = read_op_state();
    s_st.last_op_state = state;
    if (state == 0xFFFFU) {
        return false;
    }
    if (state == 0U) {
        /* Complete LITHIO_START sequence: exit patch control (0x1C 00 00) then START (0x14 00 01). */
        s_st.init_stage = 3U;
        static const uint8_t ctrl_idle[3] = {0x1C, 0x00, 0x00};
        static const uint8_t start_cmd[3] = {0x14, 0x00, 0x01};
        if (!tef_write_raw(ctrl_idle, sizeof(ctrl_idle))) {
            return false;
        }
        delay(5);
        if (!tef_write_raw(start_cmd, sizeof(start_cmd))) {
            return false;
        }
        delay(50);
        s_st.last_op_state = read_op_state();
    }

    s_st.init_stage = 4U;
    uint16_t id[3] = {0};
    uint16_t det_ver = 0U;
    uint8_t type = 0U;
    uint8_t var = 0U;
    for (uint8_t attempt = 0; attempt < 3U; attempt++) {
        if (tef_cmd_read(MOD_APPL, APPL_GET_ID, 3U, id)) {
            s_st.raw_id[0] = id[0];
            s_st.raw_id[1] = id[1];
            s_st.raw_id[2] = id[2];
            s_st.device_id = id[0];
            type = (uint8_t)(id[0] >> 8U);
            var = (uint8_t)(id[0] & 0xFFU);
            uint8_t hw = (uint8_t)(id[1] >> 8U);
            uint8_t sw = (uint8_t)(id[2] >> 8U);
            det_ver = ((type == 9U || type == 7U) && sw < 100U)
                          ? (uint16_t)(100U * hw + sw)
                          : 0U;
            if (det_ver != 0U) {
                break;
            }
        }
        delay(15);
    }
    s_st.detected_chip_version = det_ver;
    s_st.fmsi = (type == 9U && (var == 1U || var == 3U));

    /* Resolve detected silicon revision to a compiled patch set (exact match
     * or safe same-family fallback; rejects cross-family or unknown devices). */
    s_st.init_stage = 5U;
    s_st.chip_version = tef_patch_resolve_chip(det_ver, &s_st.chip_fallback);
    if (s_st.chip_version == 0U) {
        return false;
    }

    s_st.init_stage = 6U;
    if (!tef_load_image(TEF_PATCH_NORMAL, TEF_IQ_OFF, false)) {
        return false;
    }

    s_st.last_op_state = read_op_state();
    s_st.init_stage = 7U;
    s_st.initialized = true;
    s_st.iq_active = false;
    s_st.iq_mode = TEF_IQ_OFF;
    tef_iq_sync_audio_gain();
    return true;
}

void tef_shutdown(void)
{
    if (s_st.initialized) {
        (void)cmd1(MOD_APPL, APPL_SET_OPMODE, 1U);
    }
    s_st.initialized = false;
    s_st.iq_active = false;
    s_st.iq_mode = TEF_IQ_OFF;
    tef_iq_sync_audio_gain();
}

const tef_state_t *tef_get_state(void)
{
    return &s_st;
}

static bool tef_set_shift(int32_t shift)
{
    return cmd2(MOD_AM, CMD_TUNE_TO, 5U, (uint16_t)(16384L + shift));
}

static bool tef_tune_am_common(uint16_t freq_khz)
{
    if (!cmd2(MOD_AM, CMD_TUNE_TO, 1U, freq_khz)) {
        return false;
    }
    s_tuned_am = freq_khz;
    return true;
}

#if TEF_ENABLE_AIR
static bool tef_tune_air_am(uint32_t freq_hz)
{
    uint32_t f_khz = freq_hz / 1000UL;
    uint32_t part = f_khz % 25UL;
    uint32_t sub = freq_hz % 1000UL;
    uint32_t rest = (sub == 0UL) ? ((part == 8UL) ? 83UL : (part == 17UL) ? 167UL : part * 10UL)
                                 : (part * 10UL + (sub / 100UL));
    uint32_t total = (f_khz - part) * 10UL + rest;
    if (!tef_write_mem(chip_cells()->fine_air, (uint16_t)(total % 100UL), true)) {
        return false;
    }
    return tef_tune_am_common((uint16_t)(total / 100UL));
}
#endif

static bool tef_tune_fine(uint32_t freq_hz, tef_demod_t demod, bool air)
{
    const tef_chip_cells_t *c = chip_cells();
    const bool is_nfm = (demod == TEF_DEMOD_NFM);
    tef_patch_variant_t variant = (tef_patch_variant_t)(
        (air ? (unsigned)TEF_PATCH_AIR : (unsigned)TEF_PATCH_NORMAL) |
        (is_nfm ? (unsigned)TEF_PATCH_NFM : (unsigned)TEF_PATCH_SSB));

    if (!tef_use_patch(variant, false)) {
        return false;
    }

    int32_t half = air ? 0L : 500L;
    int32_t station = (int32_t)freq_hz;
    tef_demod_t eff = demod;
    if (eff == TEF_DEMOD_CW) {
        station -= TEF_DEFAULT_CW_PITCH;
        eff = TEF_DEMOD_USB;
    }

    bool sam = (eff == TEF_DEMOD_SAM);
    if (!tef_write_mem(c->sam_switch, sam ? 1U : 0U, true)) {
        return false;
    }
    if (sam) {
        if (!tef_write_mem((uint16_t)(c->tone - 1U), 0U, true)) return false;
        if (!tef_write_mem((uint16_t)(c->tone - 2U), 0U, true)) return false;
        if (!tef_set_cw_narrow(false)) return false;
    }

    int32_t tuned = station;
    if (eff == TEF_DEMOD_SAM) {
        int32_t side = (s_st.sam_side == 1U) ? TEF_SAM_OFFSET_HZ
                     : (s_st.sam_side == 2U) ? -TEF_SAM_OFFSET_HZ : 0L;
        tuned = (station + side - half + 500L) / 1000L * 1000L;
    } else if (eff == TEF_DEMOD_USB) {
        tuned = (station + 3000L - half) / 1000L * 1000L;
    } else if (eff == TEF_DEMOD_LSB) {
        tuned = (station - 3000L - half + 999L) / 1000L * 1000L;
    }

    if (!air) {
        if (tuned < 5000L) tuned = 5000L;
        else if (tuned > 32766000L) tuned = 32766000L;
    }

    int32_t shift = tuned + half - station;
    if (s_tuned_am == 0U && eff != TEF_DEMOD_NFM) {
        if (!tef_write_mem(c->ssb_init, 0U, true)) {
            return false;
        }
    }

    if (air || tuned >= TEF_RF_SPLIT_HZ) {
        shift = -shift;
    }
    shift = (int32_t)(((int64_t)shift * 65536LL) / (int64_t)TEF_DSP_SAMPLE_RATE);

    uint16_t am_reg = (uint16_t)(air ? (tuned / 10000L) : (tuned / 1000L));
    if (s_tuned_am == 0U || tuned != s_last_fine_tuned || s_tuned_am != am_reg) {
        if (air) {
            if (!tef_set_shift((tuned % 10000L) / 100L)) {
                return false;
            }
        }
        if (!tef_set_shift(shift)) {
            return false;
        }
        if (!tef_tune_am_common(am_reg)) {
            return false;
        }
        s_last_fine_tuned = tuned;
    } else {
        if (!tef_set_shift(shift)) {
            return false;
        }
    }
    return true;
}

bool tef_tune_hz(uint32_t freq_hz, tef_demod_t demod)
{
#if TEF_ENABLE_IQ
    if (!s_ring_internal && tef_ring_pending()) {
        tef_dsp_ring_iq_stop();
    }
#endif
    if (!s_st.initialized || s_st.iq_active) {
        return false;
    }

    if (demod == TEF_DEMOD_WFM) {
        if (freq_hz < 46000000UL || freq_hz > 327100000UL) {
            return false;
        }
        if (!tef_use_patch(TEF_PATCH_NORMAL, true)) {
            return false;
        }
        uint32_t f_khz = freq_hz / 1000UL;
        uint8_t rem_khz = (uint8_t)(f_khz % 10UL);
        if (!s_fm_khz_valid || s_fm_khz != rem_khz) {
            if (!tef_write_mem(chip_cells()->fm_khz, rem_khz, true)) {
                return false;
            }
            s_fm_khz = rem_khz;
            s_fm_khz_valid = true;
        }
        if (!cmd2(MOD_FM, CMD_TUNE_TO, 1U, (uint16_t)(f_khz / 10UL))) {
            return false;
        }
        if (!s_muted) {
            (void)cmd1(MOD_AUDIO, AUD_SET_MUTE, 0U);
        }
        s_tuned_am = 0;
        s_st.demod = TEF_DEMOD_WFM;
        s_st.freq_hz = f_khz * 1000UL;
        s_last_fm_hz = s_st.freq_hz;
        tef_reset_attenuation_after_tune();
        return true;
    }

#if TEF_ENABLE_AIR
    if (freq_hz >= 108000000UL && freq_hz <= 327100000UL) {
        bool ok;
        if (demod == TEF_DEMOD_AM) {
            ok = tef_use_patch(TEF_PATCH_AIR, false) && tef_tune_air_am(freq_hz);
        } else {
            ok = tef_tune_fine(freq_hz, demod, true);
        }
        if (ok) {
            if (!s_muted) {
                (void)cmd1(MOD_AUDIO, AUD_SET_MUTE, 0U);
            }
            s_st.demod = demod;
            s_st.freq_hz = freq_hz;
            tef_reset_attenuation_after_tune();
        }
        return ok;
    }
#endif

    if (freq_hz < 5000UL || freq_hz > 32766000UL) {
        return false;
    }

    if (demod == TEF_DEMOD_AM) {
        if (!tef_use_patch(TEF_PATCH_NORMAL, false)) {
            return false;
        }
        if (!tef_tune_am_common((uint16_t)(freq_hz / 1000UL))) {
            return false;
        }
        if (!s_muted) {
            (void)cmd1(MOD_AUDIO, AUD_SET_MUTE, 0U);
        }
        s_st.demod = TEF_DEMOD_AM;
        s_st.freq_hz = (freq_hz / 1000UL) * 1000UL;
        s_last_am_hz = s_st.freq_hz;
        tef_reset_attenuation_after_tune();
        return true;
    }

    if (!tef_tune_fine(freq_hz, demod, false)) {
        return false;
    }
    if (!s_muted) {
        (void)cmd1(MOD_AUDIO, AUD_SET_MUTE, 0U);
    }
    s_st.demod = demod;
    s_st.freq_hz = freq_hz;
    tef_reset_attenuation_after_tune();
    return true;
}

bool tef_tune_scan_khz(uint32_t freq_khz, tef_demod_t demod)
{
    if (!s_st.initialized || s_st.iq_active) {
        return false;
    }
    /* Fast Jump tune (mode=4) when stepping within WFM NORMAL patch. */
    if (demod == TEF_DEMOD_WFM && s_st.demod == TEF_DEMOD_WFM &&
        s_st.patch_variant == TEF_PATCH_NORMAL && !s_st.patch_shared) {
        if (freq_khz < 46000UL || freq_khz > 327100UL) {
            return false;
        }
        uint8_t rem_khz = (uint8_t)(freq_khz % 10UL);
        if (!s_fm_khz_valid || s_fm_khz != rem_khz) {
            if (!tef_write_mem(chip_cells()->fm_khz, rem_khz, true)) {
                return false;
            }
            s_fm_khz = rem_khz;
            s_fm_khz_valid = true;
        }
        if (!cmd2(MOD_FM, CMD_TUNE_TO, 4U, (uint16_t)(freq_khz / 10UL))) {
            return false;
        }
        s_st.freq_hz = freq_khz * 1000UL;
        return true;
    }
    return tef_tune_hz(freq_khz * 1000UL, demod);
}

bool tef_set_demod(tef_demod_t demod)
{
    if (!s_st.initialized || s_st.iq_active) {
        return false;
    }
    uint32_t f = s_st.freq_hz;
    if (demod == TEF_DEMOD_WFM) {
        if (f < 64000000UL || f > 108000000UL) {
            f = (s_last_fm_hz >= 64000000UL && s_last_fm_hz <= 108000000UL)
                ? s_last_fm_hz : 87500000UL;
        }
    } else if (demod == TEF_DEMOD_AM) {
        if (f < 5000UL || f > 32766000UL) {
            f = (s_last_am_hz >= 5000UL && s_last_am_hz <= 32766000UL)
                ? s_last_am_hz : 7050000UL;
        }
    } else {
        bool in_am = (f >= 5000UL && f <= 32766000UL);
#if TEF_ENABLE_AIR
        bool in_air = (f >= 108000000UL && f <= 327100000UL);
#else
        bool in_air = false;
#endif
        if (!in_am && !in_air) {
            f = 7050000UL; /* 40m ham band default when switching from FM to SSB/AM */
        }
    }
    return tef_tune_hz(f, demod);
}

uint16_t tef_get_am_filter_width_01khz(uint8_t choice)
{
#if TEF_ENABLE_AM_FILTERS
    if (choice >= 1U && choice <= TEF_AM_FILTER_COUNT) {
        return s_am_widths[choice - 1U];
    }
#else
    (void)choice;
#endif
    return 0;
}

bool tef_set_am_filter(uint8_t choice)
{
#if TEF_ENABLE_AM_FILTERS
    if (!s_st.initialized || choice < 1U || choice > TEF_AM_FILTER_COUNT) {
        return false;
    }
    const uint16_t width = s_am_widths[choice - 1U];
    if (width == 60U || width == 80U) {
        s_st.am_filter_choice = choice;
        s_st.bw_hz = (uint32_t)width * 100UL;
        return cmd2(MOD_AM, CMD_SET_BW, 0U, width);
    }

    uint8_t slot = (s_am_slot_width[0] == width) ? 0U
                 : (s_am_slot_width[1] == width) ? 1U : 2U;
    if (slot == 2U) {
        const tef_chip_cells_t *c = chip_cells();
        slot = s_am_slot_last ? 0U : 1U;
        uint16_t base = (uint16_t)(c->am_tap_base + 16U * slot);
        for (uint8_t i = 0; i < 16U; i++) {
            int16_t tap = s_am_taps[choice - 1U][(i < 8U) ? i : (15U - i)];
            if (!tef_write_mem((uint16_t)(base + i), (uint16_t)tap, true)) {
                return false;
            }
        }
        if (!tef_write_mem((uint16_t)(c->am_width_base + slot), width, true)) {
            return false;
        }
        s_am_slot_width[slot] = width;
    }
    s_am_slot_last = slot;
    s_st.am_filter_choice = choice;
    s_st.bw_hz = (uint32_t)width * 100UL;
    return cmd2(MOD_AM, CMD_SET_BW, 0U, slot ? 40U : 30U);
#else
    (void)choice;
    return false;
#endif
}

bool tef_set_bandwidth_hz(uint32_t bw_hz)
{
    if (!s_st.initialized || s_st.iq_active) {
        return false;
    }
    if (s_st.demod == TEF_DEMOD_WFM) {
        uint16_t mode = (bw_hz == 0UL) ? 1U : 0U;
        uint16_t khz = 236U;
        if (bw_hz > 0UL) {
            uint32_t req = bw_hz / 1000UL;
            uint32_t best_diff = 0xFFFFFFFFUL;
            khz = s_fm_bw_khz[0];
            for (size_t i = 0; i < sizeof(s_fm_bw_khz) / sizeof(s_fm_bw_khz[0]); i++) {
                uint32_t cand = s_fm_bw_khz[i];
                uint32_t diff = (cand > req) ? (cand - req) : (req - cand);
                if (diff < best_diff) {
                    best_diff = diff;
                    khz = (uint16_t)cand;
                }
            }
        }
        uint16_t w[7] = {mode, (uint16_t)(khz * 10U), 1000U, 1000U, 560U, 2360U, 300U};
        if (!tef_cmd_write(MOD_FM, CMD_SET_BW, 7U, w)) {
            return false;
        }
        s_st.bw_hz = (mode == 0U) ? ((uint32_t)khz * 1000UL) : 0UL;
        return true;
    }

    if (bw_hz == 0UL) {
        /* Standard XDR W0 (auto/default) on non-WFM bands: map to a sensible
         * demod-specific default instead of collapsing to the narrowest 1800 Hz filter. */
        if (s_st.demod == TEF_DEMOD_NFM) {
            bw_hz = 12000UL;
        } else if (s_st.demod == TEF_DEMOD_USB || s_st.demod == TEF_DEMOD_LSB ||
                   s_st.demod == TEF_DEMOD_CW) {
            bw_hz = 3000UL;
        } else {
            bw_hz = 4000UL;
        }
    }

#if TEF_ENABLE_AM_FILTERS
    uint8_t best = 1U;
    uint32_t best_diff = 0xFFFFFFFFUL;
    for (uint8_t c = 1U; c <= TEF_AM_FILTER_COUNT; c++) {
        uint32_t w_hz = (uint32_t)s_am_widths[c - 1U] * 100UL;
        uint32_t diff = (w_hz > bw_hz) ? (w_hz - bw_hz) : (bw_hz - w_hz);
        if (diff < best_diff) {
            best_diff = diff;
            best = c;
        }
    }
    return tef_set_am_filter(best);
#else
    uint16_t khz = (bw_hz <= 3000UL) ? 30U : (bw_hz <= 4000UL) ? 40U
                 : (bw_hz <= 6000UL) ? 60U : 80U;
    s_st.bw_hz = (uint32_t)khz * 100UL;
    return cmd2(MOD_AM, CMD_SET_BW, 0U, khz);
#endif
}

bool tef_set_deemphasis(uint8_t mode)
{
    uint16_t val = (mode == 0U) ? 500U : (mode == 1U) ? 750U : 0U;
    return cmd1(MOD_FM, CMD_SET_DEEMP, val);
}

bool tef_set_agc(uint8_t level)
{
    if (level > 3U) level = 3U;
    if (s_st.demod == TEF_DEMOD_WFM) {
        uint16_t agc = (uint16_t)(920U - (uint16_t)level * 26U);
        if (level == 3U) agc = 840U;
        return cmd2(MOD_FM, CMD_SET_RFAGC, agc, 0U);
    }
    uint16_t agc = (uint16_t)(1020U - (uint16_t)level * 26U);
    if (level == 3U) agc = 940U;
    return cmd1(MOD_AM, CMD_SET_RFAGC, agc);
}

bool tef_set_attenuation(uint8_t db)
{
    db = (uint8_t)(((db + 3U) / 6U) * 6U);
    if (db > 36U) db = 36U;
    bool ok = (s_st.demod == TEF_DEMOD_WFM)
        ? cmd2(MOD_FM, CMD_SET_ANTENNA, (uint16_t)(db * 10U), 420U)
        : cmd1(MOD_AM, CMD_SET_ANTENNA, (uint16_t)(db * 10U));
    if (ok) {
        s_attenuation_db = db;
    }
    return ok;
}

/* 上游 setFrequency 语义：每次 T/波段调谐后把 V 衰减归零。 */
static void tef_reset_attenuation_after_tune(void)
{
    if (s_attenuation_db != 0U) {
        s_attenuation_db = 0U;
        if (s_st.demod == TEF_DEMOD_WFM) {
            (void)cmd2(MOD_FM, CMD_SET_ANTENNA, 0U, 420U);
        } else {
            (void)cmd1(MOD_AM, CMD_SET_ANTENNA, 0U);
        }
    }
}

bool tef_set_volume(uint8_t pct)
{
    if (pct > 100U) pct = 100U;
    s_volume_pct = pct;
    int16_t vol = (int16_t)(-600 + ((int32_t)pct * 600L) / 100L);
    if (pct != 0U) {
        vol = (int16_t)(vol + TEF_VOLUME_GAIN_DB10);
    }
    return cmd1(MOD_AUDIO, AUD_SET_VOLUME, (uint16_t)vol);
}

bool tef_set_mute(bool muted)
{
    s_muted = muted;
    return cmd1(MOD_AUDIO, AUD_SET_MUTE, muted ? 1U : 0U);
}

bool tef_is_muted(void)
{
    return s_muted;
}

bool tef_set_output_mode(uint8_t mode)
{
    if (mode == 2U) {
        return cmd1(MOD_FM, CMD_SET_SPECIALS, 1U);
    }
    bool ok = cmd1(MOD_FM, CMD_SET_SPECIALS, 0U);
    ok = ok && cmd2(MOD_FM, CMD_SET_ST_MIN, (mode == 1U) ? 2U : 0U, 400U);
    return ok;
}

bool tef_set_ims_eq(bool eq_on, bool ims_on)
{
    bool ok = cmd1(MOD_FM, CMD_SET_EQ, eq_on ? 1U : 0U);
    ok = ok && cmd1(MOD_FM, CMD_SET_MPH, ims_on ? 1U : 0U);
    return ok;
}

bool tef_set_ssb_agc_fast(bool fast)
{
    s_st.ssb_agc_fast = fast;
    const tef_chip_cells_t *c = chip_cells();
    if (c->ssb_agc != 0U && s_st.initialized &&
        (((unsigned)s_st.patch_variant & (unsigned)TEF_PATCH_SSB) != 0U)) {
        return tef_write_mem(c->ssb_agc, fast ? 2000U : 24000U, true);
    }
    return true;
}

bool tef_set_sam_side(uint8_t side)
{
    if (side > 2U) {
        return false;
    }
    s_st.sam_side = side;
    if (s_st.initialized && s_st.demod == TEF_DEMOD_SAM && !s_st.iq_active) {
        return tef_tune_hz(s_st.freq_hz, TEF_DEMOD_SAM);
    }
    return true;
}

bool tef_set_cw_narrow(bool on)
{
    s_st.cw_narrow = on;
    if (s_st.initialized && (((unsigned)s_st.patch_variant & (unsigned)TEF_PATCH_SSB) != 0U)) {
        return tef_write_mem(chip_cells()->cw_narrow, on ? 1U : 0U, true);
    }
    return true;
}

#if TEF_ENABLE_SAM_FOLLOW
/* Integer fixed-point atan2 returning signed 16-bit full-turn angle
 * (-32768..+32767 corresponds to -pi..+pi). Avoids pulling libm float atan2f. */
static int16_t iatan2_turn16(int32_t y, int32_t x)
{
    if (x == 0 && y == 0) {
        return 0;
    }
    int32_t ax = (x < 0) ? -x : x;
    int32_t ay = (y < 0) ? -y : y;
    int32_t r, angle;
    if (ax >= ay) {
        r = (ay << 13) / ax; /* 0..8192 for tan in 0..1 */
        /* Polynomial approximation of atan(t)/(2*pi)*65536 on [0,1] */
        angle = (r * (10430L - ((2238L * r) >> 13))) >> 13;
    } else {
        r = (ax << 13) / ay;
        angle = 16384L - ((r * (10430L - ((2238L * r) >> 13))) >> 13);
    }
    if (x < 0) {
        angle = 32768L - angle;
    }
    if (y < 0) {
        angle = -angle;
    }
    return (int16_t)angle;
}

bool tef_sam_follow_carrier(void)
{
    if (!s_st.initialized || s_st.demod != TEF_DEMOD_SAM || s_st.iq_active) {
        return true;
    }

    const tef_chip_cells_t *c = chip_cells();
    uint16_t re1, im1, re2, im2, shift;
    uint32_t t1 = micros();
    if (!tef_read_mem(c->tone, &re1) ||
        !tef_read_mem((uint16_t)(c->tone + 1U), &im1)) {
        return false;
    }
    uint32_t t2 = micros();
    if (!tef_read_mem(c->tone, &re2) ||
        !tef_read_mem((uint16_t)(c->tone + 1U), &im2) ||
        !tef_read_mem(c->shift, &shift)) {
        return false;
    }
    uint32_t dt_us = (uint32_t)(t2 - t1);
    if (dt_us == 0UL) {
        return true;
    }

    int32_t x2 = (int16_t)re2;
    int32_t y2 = (int16_t)im2;
    if ((x2 * x2 + y2 * y2) < (500L * 500L)) {
        return true;
    }

    int16_t a2 = iatan2_turn16(y2, x2);
    int16_t a1 = iatan2_turn16((int16_t)im1, (int16_t)re1);
    int16_t da = (int16_t)(a2 - a1); /* Automatic modulo-2pi wrap in int16 */

    /* hz = (da / 65536) * (1e6 / dt_us) */
    int32_t hz = (int32_t)(((int64_t)da * 1000000LL) / ((int64_t)dt_us * 65536LL));
    int32_t trim;
    if (hz > 15L || hz < -15L) {
        /* -(hz * 1.614 * 0.7) ~= -(hz * 1130 / 1000) */
        trim = -(hz * 1130L) / 1000L;
    } else {
        /* -(angle_rad * 2.5) ~= -(a2 * 25 / 104303) -> use ~a2 / 4172 */
        trim = -((int32_t)a2 * 16L) / 65536L;
        if (trim == 0L && (a2 > 1024 || a2 < -1024)) {
            trim = (a2 > 0) ? -1L : 1L;
        }
    }

    if (trim < -400L) trim = -400L;
    else if (trim > 400L) trim = 400L;
    if (trim != 0L) {
        return tef_write_mem(c->shift, (uint16_t)(shift + (uint16_t)(int16_t)trim), true);
    }
    return true;
}
#else
bool tef_sam_follow_carrier(void) { return true; }
#endif

#if TEF_ENABLE_IQ
static bool tef_disable_postprocessing_raw(bool stereo_iq)
{
    bool ok = true;
    ok = ok && cmd2(MOD_FM, CMD_SET_SM_MAX, 0, 0);
    ok = ok && cmd2(MOD_AM, CMD_SET_SM_MAX, 0, 0);
    ok = ok && cmd2(MOD_FM, CMD_SET_HC_MAX, 0, 7000);
    ok = ok && cmd2(MOD_FM, CMD_SET_HC_MIN, 0, 7000);
    ok = ok && cmd2(MOD_AM, CMD_SET_HC_MAX, 0, 7000);
    ok = ok && cmd2(MOD_AM, CMD_SET_HC_MIN, 0, 7000);
    ok = ok && cmd2(MOD_FM, CMD_SET_LC_MAX, 0, 100);
    ok = ok && cmd2(MOD_FM, CMD_SET_LC_MIN, 0, 20);
    ok = ok && cmd2(MOD_AM, CMD_SET_LC_MAX, 0, 100);
    ok = ok && cmd2(MOD_AM, CMD_SET_LC_MIN, 0, 20);
    ok = ok && cmd3(MOD_FM, CMD_SET_NB, 0, 1000, 1000);
    ok = ok && cmd2(MOD_AM, CMD_SET_NB, 0, 1000);
    ok = ok && cmd2(MOD_AM, CMD_SET_NB_OPT, 0, 1000);
    ok = ok && cmd2(MOD_AM, CMD_SET_AM_COCH, 0, 0);
    if (!stereo_iq) {
        ok = ok && cmd2(MOD_FM, CMD_SET_ST_MIN, 2, 400);
    }
    ok = ok && cmd1(MOD_FM, CMD_SET_MPH, 0);
    ok = ok && cmd1(MOD_FM, CMD_SET_EQ, 0);
    ok = ok && cmd1(MOD_FM, CMD_SET_SI, 0);
    ok = ok && cmd1(MOD_FM, CMD_SET_DEEMP, 0);
    ok = ok && cmd1(MOD_FM, CMD_SET_SPECIALS, 0);
    ok = ok && cmd2(MOD_AUDIO, AUD_SET_ANA_OUT, TEF_AUDIO_SIG_DAC_LR, 1U);
    ok = ok && cmd2(MOD_AUDIO, AUD_SET_OUTPUT_SRC, TEF_AUDIO_SIG_DAC_LR, TEF_AUDIO_SRC_DSP);
#if AUDIO_I2S_ENABLED
    /* AUD_SET_DIG_IO is already configured by tef_load_image() -> tef_apply_audio_route()
     * before stm32_i2s_start(); avoid re-issuing it here while SPI1 I2S RX is active. */
    ok = ok && cmd2(MOD_AUDIO, AUD_SET_OUTPUT_SRC, TEF_AUDIO_SIG_IIS_SD_1, TEF_AUDIO_SRC_DSP);
#endif
    ok = ok && cmd1(MOD_AUDIO, AUD_SET_VOLUME, 0);
    ok = ok && cmd1(MOD_AUDIO, AUD_SET_MUTE, 0);
    return ok;
}

static bool s_iq_saved_valid = false;
static uint32_t s_iq_saved_freq_hz = 0UL;
static tef_demod_t s_iq_saved_demod = TEF_DEMOD_AM;
static uint32_t s_iq_saved_bw_hz = 0UL;
static bool s_iq_saved_cw_narrow = false;

static void tef_iq_clear_state(void)
{
    s_st.iq_active = false;
    s_st.iq_mode = TEF_IQ_OFF;
    s_st.iq_offset_hz = 0;
    s_st.iq_bw_khz = 0;
    s_st.iq_draft = false;
    tef_iq_sync_audio_gain();
}

static bool tef_set_audio_ptrs(uint16_t left, uint16_t right)
{
    const tef_chip_cells_t *c = chip_cells();
    return tef_write_mem(c->aud_l_ptr, left, true) &&
           tef_write_mem(c->aud_r_ptr, right, true);
}

static void tef_iq_restore_saved(void)
{
    if (!s_iq_saved_valid) {
        (void)tef_tune_hz(s_st.freq_hz, TEF_DEMOD_AM);
        return;
    }
    uint32_t freq_hz = s_iq_saved_freq_hz;
    tef_demod_t demod = s_iq_saved_demod;
    uint32_t bw_hz = s_iq_saved_bw_hz;
    bool cw_narrow = s_iq_saved_cw_narrow;
    s_iq_saved_valid = false;
    (void)tef_tune_hz(freq_hz, demod);
    if (bw_hz > 0UL) {
        (void)tef_set_bandwidth_hz(bw_hz);
    } else if (demod == TEF_DEMOD_WFM) {
        (void)tef_set_bandwidth_hz(0UL);
    } else {
        s_st.bw_hz = 0UL;
    }
    if (demod == TEF_DEMOD_CW || cw_narrow) {
        (void)tef_set_cw_narrow(cw_narrow);
    }
}

#define TEF_MEM_PTR        0x1EE2U
#define TEF_MEM_LEFT       0x1EE4U
#define TEF_MEM_FIRST      0x1EF0U
#define TEF_MEM_GUARD_L    0x2E61U
#define TEF_MEM_GUARD_R    0x52B3U
#define TEF_MEM_GAIN205    0x0ECEU
#define TEF_MEM_ICELL205   0x1EDEU
#define TEF_MEM_QCELL205   0x1EDFU

static bool s_mem_armed = false;
static uint16_t s_mem_slot = 0;
static uint16_t s_mem_inactive = 0;
static uint16_t s_mem_tap = 0;
static uint16_t s_mem_clock_cell = 0;
static uint16_t s_mem_speed = 0;
static uint32_t s_mem_pointers = 0;
static bool s_mem_gain_saved = false;
static uint16_t s_mem_old_gain = 0;
static bool s_mem_vector_saved = false;
static uint16_t s_mem_old_vector = 0;

#define TEF_RING_VECTOR205     0x1923U
#define TEF_RING_READER205_VEC 0x63A7U

static bool s_ring_active = false;
static bool s_ring_saved_valid = false;
static bool s_ring_verify_next = false;
static bool s_ring_nfm = false;
static bool s_ring_ssb = false;
static uint32_t s_ring_poll_count = 0;
static uint32_t s_ring_saved_freq = 0UL;
static tef_demod_t s_ring_saved_demod = TEF_DEMOD_AM;
static uint32_t s_ring_saved_bw = 0UL;
static bool s_ring_saved_cw = false;

static bool tef_ring_pending(void)
{
    return s_ring_active || s_ring_saved_valid;
}

static void tef_live_reset(void)
{
    s_mem_armed = false;
    s_mem_slot = 0;
    s_mem_inactive = 0;
    s_mem_tap = 0;
    s_mem_clock_cell = 0;
    s_mem_speed = 0;
    s_mem_pointers = 0;
    s_mem_gain_saved = false;
    s_mem_old_gain = 0;
    s_mem_vector_saved = false;
    s_mem_old_vector = 0;
    s_ring_active = false;
    s_ring_saved_valid = false;
    s_ring_internal = false;
    s_ring_verify_next = false;
    s_ring_poll_count = 0;
    s_ring_saved_freq = 0UL;
    s_ring_saved_demod = TEF_DEMOD_AM;
    s_ring_saved_bw = 0UL;
    s_ring_saved_cw = false;
}

static bool tef_mem_match(uint16_t addr, uint16_t expected)
{
    uint16_t got = 0;
    return tef_read_mem(addr, &got) && got == expected;
}

static bool tef_mem_put(uint16_t addr, uint16_t value)
{
    return tef_write_mem(addr, value, true) && tef_mem_match(addr, value);
}

static bool tef_mem_restore(uint16_t addr, uint16_t value)
{
    return tef_mem_put(addr, value) || tef_mem_put(addr, value) || tef_mem_put(addr, value);
}

static void tef_mem_disarm(void)
{
    if (s_mem_armed) {
        (void)tef_write_mem(TEF_MEM_LEFT, 0U, true);
        (void)tef_mem_restore(s_mem_slot, s_mem_inactive);
    }
    if (s_mem_gain_saved) {
        (void)tef_mem_restore(TEF_MEM_GAIN205, s_mem_old_gain);
    }
    if (s_mem_vector_saved) {
        (void)tef_mem_restore(TEF_RING_VECTOR205, s_mem_old_vector);
    }
    s_mem_armed = false;
    s_mem_gain_saved = false;
    s_mem_vector_saved = false;
    s_mem_slot = 0;
    s_mem_inactive = 0;
    s_mem_tap = 0;
    s_mem_old_gain = 0;
    s_mem_old_vector = 0;
    s_mem_pointers = 0;
}

static bool tef_mem_ring_table(uint16_t p, uint16_t *out_base)
{
    uint16_t v = 0;
    if (!tef_read_mem(p, &v)) {
        return false;
    }
    uint16_t base = (uint16_t)(v & 0xFFF0U);
    if ((base & 0xE000U) != 0x2000U || base < 0x2030U) {
        return false;
    }
    static const int8_t offset[] = { -6, -4, -3, -2, -1, 11 };
    static const uint8_t delta[] = { 0x30, 0x20, 0x30, 0x10, 0x20, 0 };
    for (uint8_t i = 0; i < 6U; i++) {
        uint16_t addr = (uint16_t)((int32_t)p + (int32_t)offset[i]);
        if (!tef_read_mem(addr, &v) || (v & 0xFFF0U) != (uint16_t)(base - delta[i])) {
            return false;
        }
    }
    *out_base = base;
    return true;
}

static bool tef_mem_ring_running(uint16_t cell, uint16_t base, unsigned ticks)
{
    uint16_t prev = 0;
    uint32_t prev_t = 0;
    unsigned matches = 0;
    unsigned changes = 0;
    for (unsigned i = 0; i <= 8U; i++) {
        if (i > 0U) {
            delayMicroseconds((unsigned int)((i * 300U) % 800U));
        }
        uint32_t t = micros();
        uint16_t v = 0;
        if (!tef_read_mem(cell, &v) || (v & 0xFFF0U) != base) {
            return false;
        }
        t += (uint32_t)(micros() - t) / 2U;
        if (i > 0U) {
            uint32_t dt = (uint32_t)(t - prev_t);
            if (v != prev) {
                changes++;
            }
            if (dt > 0U && dt <= 4000U) {
                const unsigned lap = 16U * 640U;
                unsigned err = ((unsigned)(v + 16U - prev) * 640U + lap - (dt * ticks) % lap) % lap;
                if (err <= 2U * 640U || err >= lap - 2U * 640U) {
                    matches++;
                }
            }
        }
        prev = v;
        prev_t = t;
    }
    return matches >= 5U && changes >= 3U;
}

static bool tef_mem_locate_v205(uint16_t *out_i, uint16_t *out_q)
{
    uint16_t speed = 0, a = 0, b = 0;
    if (!tef_read_mem(0x0CA6U, &speed) || (speed != 0x4839U && speed != 0x4B00U)) {
        return false;
    }
    if (!tef_read_mem(0x0529U, &a) || !tef_read_mem(0x053CU, &b)) {
        return false;
    }
    const uint16_t hints[3] = { a, b, 0x056CU };
    uint16_t found = 0;
    uint16_t first = 0;
    for (uint8_t i = 0; i < 3U; i++) {
        uint16_t s = hints[i];
        if (s < 0x0544U || s > 0x05D5U ||
            (i == 1U && s == a) ||
            (i == 2U && (s == a || s == b))) {
            continue;
        }
        uint16_t candidate = (uint16_t)(s + 0x13U);
        uint16_t ibase = 0, qbase = 0;
        if (!tef_mem_ring_table(candidate, &ibase) ||
            !tef_mem_ring_table((uint16_t)(candidate + 8U), &qbase) ||
            qbase != (uint16_t)(ibase + 0x80U)) {
            continue;
        }
        if (found != 0U) {
            return false;
        }
        found = candidate;
        first = ibase;
    }
    const unsigned ticks = (speed == 0x4B00U) ? 27U : 26U;
    if (found == 0U ||
        !tef_mem_ring_running(found, first, ticks) ||
        !tef_mem_ring_running((uint16_t)(found + 8U), (uint16_t)(first + 0x80U), ticks)) {
        return false;
    }
    *out_i = found;
    *out_q = (uint16_t)(found + 8U);
    return true;
}

/* 4-word 0xFA 0x81 burst read (8 bytes); V102 uses sub-command 0x10. */
static bool tef_mem_read_burst(uint16_t addr, int16_t *out)
{
    uint8_t cmd[7] = {
        0xFAU, 0x81U, 0x01U, 0x00U, chip_is_v205() ? 0x00U : 0x10U,
        (uint8_t)(addr >> 8U), (uint8_t)(addr & 0xFFU),
    };
    uint8_t rx[8];
    if (!tef_write_raw(cmd, sizeof(cmd)) ||
        !stm32_i2c_read(TEF_I2C_ADDR7, rx, sizeof(rx))) {
        return false;
    }
    for (uint8_t i = 0; i < 4U; i++) {
        out[i] = (int16_t)(((uint16_t)rx[i * 2U] << 8U) | rx[i * 2U + 1U]);
    }
    return true;
}

/* V205 0xFA 0x81 需要先把向量字指向 4-word 块读例程，并实测一次回读。 */
static bool tef_mem_check_burst_v205(void)
{
    uint16_t vec = 0;
    if (!tef_read_mem(TEF_RING_VECTOR205, &vec)) {
        return false;
    }
    if (vec != TEF_RING_READER205_VEC) {
        s_mem_old_vector = vec;
        s_mem_vector_saved = true;
        if (!tef_mem_put(TEF_RING_VECTOR205, TEF_RING_READER205_VEC)) {
            return false;
        }
    }
    static const uint16_t pattern[4] = { 0x2AA5U, 0xE315U, 0x649CU, 0x89BEU };
    for (uint16_t i = 0; i < 4U; i++) {
        if (!tef_write_mem((uint16_t)(TEF_MEM_FIRST + i), pattern[i], true)) {
            return false;
        }
    }
    int16_t actual[4] = {0};
    if (!tef_mem_read_burst(TEF_MEM_FIRST, actual)) {
        return false;
    }
    for (uint8_t i = 0; i < 4U; i++) {
        if ((uint16_t)actual[i] != pattern[i]) {
            return false;
        }
    }
    return true;
}

static bool tef_ring_capture_complete(void)
{
    return tef_mem_match(TEF_MEM_LEFT, 0U) &&
           tef_mem_match(TEF_MEM_PTR, (uint16_t)(TEF_MEM_FIRST + 2U)) &&
           tef_mem_match((uint16_t)(TEF_MEM_FIRST - 1U), TEF_MEM_GUARD_L) &&
           tef_mem_match((uint16_t)(TEF_MEM_FIRST + 256U), TEF_MEM_GUARD_R);
}

static bool tef_ring_wait_complete(uint32_t initial_ms)
{
    delay(initial_ms);
    for (uint8_t tries = 0; tries < 8U; tries++) {
        uint16_t left = 0;
        if (!tef_read_mem(TEF_MEM_LEFT, &left)) {
            return false;
        }
        if (left == 0U) {
            return tef_ring_capture_complete();
        }
        delay(1);
    }
    return tef_ring_capture_complete();
}

static bool tef_ring_wait_poll(void)
{
    const uint32_t start = micros();
    for (;;) {
        uint16_t left = 0;
        if (!tef_read_mem(TEF_MEM_LEFT, &left)) {
            return false;
        }
        if (left == 0U) {
            return true;
        }
        if ((uint32_t)(micros() - start) >= 6000UL) {
            return false;
        }
        delayMicroseconds(250U);
    }
}

/* 共享 arm：mem audio 连续挂钩与 @IQ 快照共用同一套槽位/环探测与 V205 burst 校验。 */
static bool tef_mem_arm(bool nfm, bool ssb_patch)
{
    const bool v205 = chip_is_v205();
    tef_mem_disarm();

    const uint16_t clock_cell = v205 ? 0x0CA6U : 0x0BF8U;
    const uint16_t slot = (uint16_t)(LUT_BASE_ADDR + (v205 ? 49U : (nfm ? 33U : 36U)));
    const uint16_t inactive = v205 ? 0xDFFFU : 0x3FFFU;
    const uint16_t tap = v205 ? 0x824BU : 0x4215U;
    uint16_t speed = 0;
    if (!tef_read_mem(clock_cell, &speed) || (speed != 0x4839U && speed != 0x4B00U)) {
        return false;
    }
    if (!tef_mem_match(slot, inactive)) {
        return false;
    }
    s_mem_slot = slot;
    s_mem_inactive = inactive;
    s_mem_tap = tap;
    s_mem_clock_cell = clock_cell;
    s_mem_speed = speed;

    uint16_t a = 0, b = 0;
    if (v205) {
        if (!tef_mem_match(TEF_MEM_GAIN205, ssb_patch ? tap : inactive)) {
            return false;
        }
        if (!tef_mem_locate_v205(&a, &b)) {
            delay(12);
            if (!tef_mem_locate_v205(&a, &b)) {
                return false;
            }
        }
        s_mem_pointers = ((uint32_t)a << 16U) | (uint32_t)b;
        if (!tef_mem_put(TEF_MEM_ICELL205, a) || !tef_mem_put(TEF_MEM_QCELL205, b)) {
            return false;
        }
        if (!tef_mem_check_burst_v205()) {
            return false;
        }
    } else if (!tef_read_mem(0x0566U, &a) || (a & 0xFFF0U) != 0x2230U ||
               !tef_read_mem(0x056EU, &b) || (b & 0xFFF0U) != 0x22B0U) {
        return false;
    }

    if (!tef_mem_put(TEF_MEM_LEFT, 0U) ||
        !tef_mem_put(TEF_MEM_PTR, 0U) ||
        !tef_mem_put((uint16_t)(TEF_MEM_FIRST - 1U), TEF_MEM_GUARD_L) ||
        !tef_mem_put((uint16_t)(TEF_MEM_FIRST + 256U), TEF_MEM_GUARD_R) ||
        !tef_mem_put((uint16_t)(TEF_MEM_FIRST + 4U), 0x0321U)) {
        return false;
    }

    if (v205 && ssb_patch) {
        uint16_t orig_gain = 0;
        if (!tef_read_mem(TEF_MEM_GAIN205, &orig_gain) || orig_gain != tap) {
            return false;
        }
        s_mem_old_gain = orig_gain;
        s_mem_gain_saved = true;
        if (!tef_mem_put(TEF_MEM_GAIN205, inactive)) {
            tef_mem_disarm();
            return false;
        }
    }

    s_mem_armed = true;
    if (!tef_mem_put(slot, tap)) {
        tef_mem_disarm();
        return false;
    }
    return true;
}

static int32_t tef_ring_center_hz(void)
{
    const uint32_t freq_hz = s_st.freq_hz;
    if (s_st.demod == TEF_DEMOD_AM) {
        return (int32_t)freq_hz;
    }
    const int32_t base = s_last_fine_tuned ? s_last_fine_tuned : (int32_t)freq_hz;
    if (freq_hz >= 108000000UL) {
        return base;
    }
    return base + 500L;
}

/* 退出 LIVE 补丁并恢复原解调/频点/带宽，供 stop、故障回滚与调谐切换共用。 */
static void tef_ring_restore_patch_and_tune(void)
{
    tef_mem_disarm();
    s_ring_active = false;
    const tef_patch_variant_t live_bits =
        (tef_patch_variant_t)(TEF_PATCH_LIVE | TEF_PATCH_LIVE_AUDIO);
    const tef_patch_variant_t target =
        (tef_patch_variant_t)((unsigned)s_st.patch_variant & ~(unsigned)live_bits);
    if (((unsigned)s_st.patch_variant & (unsigned)live_bits) != 0U) {
        s_ring_internal = true;
        if (!tef_load_image(target, TEF_IQ_OFF, true)) {
            (void)tef_load_image(target, TEF_IQ_OFF, false);
        }
        s_ring_internal = false;
    }
    if (s_ring_saved_valid) {
        s_ring_internal = true;
        (void)tef_tune_hz(s_ring_saved_freq, s_ring_saved_demod);
        s_ring_internal = false;
        if (s_ring_saved_bw > 0UL) {
            (void)tef_set_bandwidth_hz(s_ring_saved_bw);
        }
        if (s_ring_saved_demod == TEF_DEMOD_CW || s_ring_saved_cw) {
            (void)tef_set_cw_narrow(s_ring_saved_cw);
        }
    }
    s_ring_saved_valid = false;
}

bool tef_dsp_ring_iq_prepare(void)
{
    if (!s_st.initialized || s_st.iq_active || s_st.demod == TEF_DEMOD_WFM) {
        return false;
    }
    const bool is_air = (s_st.freq_hz >= 108000000UL);
    const bool is_nfm = (s_st.demod == TEF_DEMOD_NFM);
    const bool is_ssb = (s_st.demod != TEF_DEMOD_AM && s_st.demod != TEF_DEMOD_NFM);
    if (s_ring_active && s_mem_armed && s_ring_nfm == is_nfm && s_ring_ssb == is_ssb) {
        return true;
    }
    if (!s_ring_saved_valid) {
        s_ring_saved_freq = s_st.freq_hz;
        s_ring_saved_demod = s_st.demod;
        s_ring_saved_bw = s_st.bw_hz;
        s_ring_saved_cw = s_st.cw_narrow;
        s_ring_saved_valid = true;
    }
    if (s_ring_active || s_mem_armed) {
        tef_mem_disarm();
        s_ring_active = false;
    }
    const tef_patch_variant_t want = (tef_patch_variant_t)(
        (is_air ? (unsigned)TEF_PATCH_AIR : (unsigned)TEF_PATCH_NORMAL) |
        (is_nfm ? (unsigned)TEF_PATCH_NFM : (is_ssb ? (unsigned)TEF_PATCH_SSB : 0U)) |
        (unsigned)TEF_PATCH_LIVE);
    if (s_st.patch_variant != want) {
        s_ring_internal = true;
        bool ok = tef_load_image(want, TEF_IQ_OFF, true);
        if (!ok) {
            ok = tef_load_image(want, TEF_IQ_OFF, false);
        }
        if (ok) {
            ok = tef_tune_hz(s_ring_saved_freq, s_ring_saved_demod);
        }
        s_ring_internal = false;
        if (!ok) {
            goto fail;
        }
        if (s_ring_saved_bw > 0UL) {
            (void)tef_set_bandwidth_hz(s_ring_saved_bw);
        }
        if (s_ring_saved_demod == TEF_DEMOD_CW || s_ring_saved_cw) {
            (void)tef_set_cw_narrow(s_ring_saved_cw);
        }
        delay(15);
    }
    s_ring_nfm = is_nfm;
    s_ring_ssb = is_ssb;
    if (!tef_mem_arm(is_nfm, is_ssb)) {
        goto fail;
    }
    /* 2 对试采必须在 0x1EF4 哨兵不被破坏的前提下归零。 */
    if (!tef_write_mem(TEF_MEM_LEFT, 2U, true) ||
        !tef_ring_wait_complete(2U) ||
        !tef_mem_match((uint16_t)(TEF_MEM_FIRST + 4U), 0x0321U)) {
        goto fail;
    }
    if (chip_is_v205() && !tef_ring_capture_complete()) {
        goto fail;
    }
    s_ring_poll_count = 0;
    s_ring_verify_next = false;
    s_ring_active = true;
    return true;
fail:
    tef_ring_restore_patch_and_tune();
    return false;
}

int tef_dsp_ring_iq_capture(tef_dsp_ring_iq_raw_t *out)
{
    if (!out || !s_ring_active || !s_mem_armed || s_st.demod == TEF_DEMOD_WFM) {
        return 2;
    }
    const bool v205 = chip_is_v205();
    const bool verify_due = (s_ring_poll_count == 0U) || s_ring_verify_next ||
                            ((s_ring_poll_count % 16U) == 0U);
    s_ring_verify_next = false;
    s_ring_poll_count++;
    uint16_t speed = s_mem_speed;
    if (verify_due) {
        uint16_t got = 0;
        if (!tef_read_mem(s_mem_clock_cell, &got) ||
            (got != 0x4839U && got != 0x4B00U)) {
            goto fail;
        }
        speed = got;
        s_mem_speed = got;
        if (!tef_mem_match(s_mem_slot, s_mem_tap)) {
            goto fail;
        }
        if (v205 &&
            (!tef_mem_match(TEF_MEM_ICELL205, (uint16_t)(s_mem_pointers >> 16U)) ||
             !tef_mem_match(TEF_MEM_QCELL205, (uint16_t)(s_mem_pointers & 0xFFFFU)) ||
             !tef_mem_match(TEF_RING_VECTOR205, TEF_RING_READER205_VEC))) {
            goto fail;
        }
    } else if (speed != 0x4839U && speed != 0x4B00U) {
        goto fail;
    }
    if (!tef_mem_match(TEF_MEM_LEFT, 0U) ||
        !tef_write_mem(TEF_MEM_PTR, 0U, true) ||
        !tef_write_mem(TEF_MEM_LEFT, TEF_DSP_RING_IQ_PAIRS, true)) {
        goto fail;
    }
    if (!tef_ring_wait_poll()) {
        goto fail;
    }
    if (verify_due && !tef_ring_capture_complete()) {
        goto fail;
    }
    bool varied = false;
    for (uint8_t g = 0; g < 64U; g++) {
        int16_t b[4] = {0};
        const uint16_t addr = (uint16_t)(TEF_MEM_FIRST + (uint16_t)g * 4U);
        if (!tef_mem_read_burst(addr, b)) {
            goto fail;
        }
        const uint16_t idx = (uint16_t)(4U * (63U - g));
        out->iq[idx]      = b[2];
        out->iq[idx + 1U] = b[3];
        out->iq[idx + 2U] = b[0];
        out->iq[idx + 3U] = b[1];
        if (b[0] != b[2] || b[1] != b[3]) {
            varied = true;
        }
    }
    if (!varied) {
        s_ring_verify_next = true;
        return 1;
    }
    const int32_t center_hz = tef_ring_center_hz();
    out->center_hz = center_hz;
    out->twice_rate = (speed == 0x4B00U) ? 84375U : 81250U;
    out->inverted = (center_hz >= 2300000L);
    return 0;
fail:
    tef_ring_restore_patch_and_tune();
    return 2;
}

void tef_dsp_ring_iq_stop(void)
{
    if (!s_ring_active && !s_ring_saved_valid &&
        ((unsigned)s_st.patch_variant &
         (unsigned)(TEF_PATCH_LIVE | TEF_PATCH_LIVE_AUDIO)) == 0U) {
        return;
    }
    tef_ring_restore_patch_and_tune();
}

bool tef_dsp_ring_iq_active(void)
{
    return s_ring_active;
}

#if TEF_ENABLE_DIAG
bool tef_mem_diag_status(bool *armed, uint16_t *slot)
{
    if (!armed || !slot) {
        return false;
    }
    *armed = s_mem_armed;
    *slot = s_mem_slot;
    return true;
}
#endif

static bool tef_mem_freq_ok(uint32_t freq_hz, tef_demod_t demod)
{
    if (demod == TEF_DEMOD_WFM) {
        return false;
    }
    if (freq_hz >= 5000UL && freq_hz <= 32766000UL) {
        return true;
    }
#if TEF_ENABLE_AIR
    if (freq_hz >= 108000000UL && freq_hz <= 327100000UL) {
        return true;
    }
#endif
    return false;
}

static bool tef_iq_memory_enter(void)
{
    if (!s_st.initialized || !tef_mem_freq_ok(s_st.freq_hz, s_st.demod)) {
        return false;
    }

    const bool is_air = (s_st.freq_hz >= 108000000UL);
    const bool is_nfm = (s_st.demod == TEF_DEMOD_NFM);
    const bool is_ssb = (s_st.demod != TEF_DEMOD_AM && s_st.demod != TEF_DEMOD_NFM);
    const tef_patch_variant_t want = (tef_patch_variant_t)(
        (is_air ? (unsigned)TEF_PATCH_AIR : (unsigned)TEF_PATCH_NORMAL) |
        (is_nfm ? (unsigned)TEF_PATCH_NFM : (is_ssb ? (unsigned)TEF_PATCH_SSB : 0U)) |
        (unsigned)TEF_PATCH_LIVE_AUDIO);

    if (!s_st.iq_active) {
        s_iq_saved_valid = true;
        s_iq_saved_freq_hz = s_st.freq_hz;
        s_iq_saved_demod = s_st.demod;
        s_iq_saved_bw_hz = s_st.bw_hz;
        s_iq_saved_cw_narrow = s_st.cw_narrow;
    } else {
        s_st.iq_active = false;
        tef_iq_sync_audio_gain();
        tef_mem_disarm();
        (void)tef_set_audio_ptrs(chip_cells()->aud_l_def, chip_cells()->aud_r_def);
    }

    const uint32_t saved_freq = s_iq_saved_freq_hz;
    const tef_demod_t saved_demod = s_iq_saved_demod;

    if (!tef_load_image(want, TEF_IQ_OFF, true)) {
        tef_iq_clear_state();
        if (tef_load_image(TEF_PATCH_NORMAL, TEF_IQ_OFF, false)) {
            tef_iq_restore_saved();
        }
        return false;
    }

    /* load_image clears the tuned flag; retune before arming the live slot. */
    s_st.iq_active = false;
    tef_iq_sync_audio_gain();
    if (!tef_tune_hz(saved_freq, saved_demod)) {
        tef_mem_disarm();
        tef_iq_clear_state();
        if (tef_load_image(TEF_PATCH_NORMAL, TEF_IQ_OFF, false)) {
            tef_iq_restore_saved();
        }
        return false;
    }
    delay(15);

    if (!tef_mem_arm(is_nfm, is_ssb) ||
        !tef_disable_postprocessing_raw(true) ||
        !tef_set_audio_ptrs(TEF_MEM_FIRST, (uint16_t)(TEF_MEM_FIRST + 1U))) {
        tef_mem_disarm();
        tef_iq_clear_state();
        (void)tef_set_audio_ptrs(chip_cells()->aud_l_def, chip_cells()->aud_r_def);
        if (tef_load_image(TEF_PATCH_NORMAL, TEF_IQ_OFF, false)) {
            tef_iq_restore_saved();
        }
        return false;
    }

    s_st.iq_active = true;
    s_st.iq_mode = TEF_IQ_MEMORY;
    s_st.iq_offset_hz = 0;
    s_st.iq_bw_khz = 40U;
    s_st.iq_draft = true;
    tef_iq_sync_audio_gain();
    return true;
}

bool tef_iq_enter(tef_iq_mode_t mode, int32_t offset_hz, uint8_t bw_khz)
{
    if (!s_st.initialized) {
        return false;
    }
    if (tef_ring_pending()) {
        tef_dsp_ring_iq_stop();
    }
    if (mode == TEF_IQ_MEMORY) {
        return tef_iq_memory_enter();
    }
#if AUDIO_I2S_ENABLED
    /* Leaving (or switching out of) memory IQ must restore unity gain immediately. */
    stm32_i2s_set_iq_mem_gain(false);
#endif
    if (mode == TEF_IQ_OFF || (unsigned)mode > (unsigned)TEF_IQ_ZERO_IF) {
        return false;
    }
    if (mode != TEF_IQ_LOWIF12 && !tef_patch_stream_has_stereo_iq(s_st.chip_version)) {
        return false;
    }
    if (mode == TEF_IQ_LOWIF12) {
        offset_hz = 12000L;
    } else if (mode == TEF_IQ_ZERO_IF) {
        offset_hz = 0L;
    } else if (offset_hz != 6000L && offset_hz != 8000L && offset_hz != 12000L) {
        return false;
    }

    /* IQ reuses the AM detector; allow the full unlocked AM range (5 kHz..32.766 MHz). */
    if (s_st.freq_hz < 5000UL || s_st.freq_hz > 32766000UL) {
        return false;
    }
    uint32_t f_khz = s_st.freq_hz / 1000UL;

    const tef_chip_cells_t *c = chip_cells();

    /* Preserve non-IQ demod/freq/bw on initial entry so exit/failure restores cleanly. */
    if (!s_st.iq_active) {
        s_iq_saved_valid = true;
        s_iq_saved_freq_hz = s_st.freq_hz;
        s_iq_saved_demod = s_st.demod;
        s_iq_saved_bw_hz = s_st.bw_hz;
        s_iq_saved_cw_narrow = s_st.cw_narrow;
    } else {
        /* Allow hot-switching IQ sub-mode or bandwidth when already in IQ mode. */
        s_st.iq_active = false;
        (void)tef_set_audio_ptrs(c->aud_l_def, c->aud_r_def);
    }

    const bool mirrored = ((uint64_t)f_khz * 1000ULL >= (uint64_t)TEF_RF_SPLIT_HZ);
    int32_t eff = mirrored ? -offset_hz : offset_hz;
    int32_t shift = (int32_t)(((int64_t)eff * 65536LL) / (int64_t)TEF_DSP_SAMPLE_RATE);

    if (!tef_load_image(TEF_PATCH_IQ, mode, true)) {
        tef_iq_clear_state();
        if (tef_load_image(TEF_PATCH_NORMAL, TEF_IQ_OFF, false)) {
            tef_iq_restore_saved();
        }
        return false;
    }

    bool ok = tef_disable_postprocessing_raw(mode != TEF_IQ_LOWIF12);

    /* Enable patched AM detector in X[0EA0] LUT while keeping AGC/NFM/half off. */
    const uint16_t lut_seq[5][2] = {
        {c->lut_entry_det,  c->lut_val_off},
        {c->lut_entry_nfm,  c->lut_val_off},
        {c->lut_entry_gain, c->lut_val_off},
        {c->lut_entry_det,  c->lut_val_det},
        {c->lut_entry_half, c->lut_val_off},
    };
    for (uint8_t i = 0; ok && i < 5U; i++) {
        ok = tef_write_mem((uint16_t)(LUT_BASE_ADDR + lut_seq[i][0]), lut_seq[i][1], true);
    }

#if TEF_ENABLE_AM_FILTERS
    uint8_t filter_choice = (bw_khz == 17U) ? 14U : 13U; /* 17 kHz or 12 kHz */
    ok = ok && tef_set_am_filter(filter_choice);
#endif
    ok = ok && tef_write_mem(c->shift, (uint16_t)(int16_t)shift, true);
    ok = ok && tef_write_mem(c->shift_in, 0U, true);
    ok = ok && tef_write_mem(c->sam_switch, 0U, true);
    ok = ok && tef_tune_am_common((uint16_t)f_khz);
    if (mode == TEF_IQ_LOWIF12) {
        ok = ok && tef_set_audio_ptrs(c->aud_l_def, c->aud_r_def);
    } else {
        ok = ok && tef_set_audio_ptrs(c->iq_out_l, c->iq_out_r);
    }

    if (!ok) {
        tef_iq_clear_state();
        (void)tef_set_audio_ptrs(c->aud_l_def, c->aud_r_def);
        if (tef_load_image(TEF_PATCH_NORMAL, TEF_IQ_OFF, false)) {
            tef_iq_restore_saved();
        }
        return false;
    }

    s_st.iq_active = true;
    s_st.iq_mode = mode;
    s_st.iq_offset_hz = offset_hz;
    s_st.iq_bw_khz = (bw_khz == 17U) ? 17U : 12U;
    s_st.iq_draft = (mode != TEF_IQ_LOWIF12);
    tef_iq_sync_audio_gain();
    return true;
}

bool tef_iq_enter_auto(uint8_t req_bw_khz)
{
    tef_iq_plan_t plan;
    if (!tef_iq_plan_auto(s_st.chip_version, req_bw_khz, true, &plan)) {
        return false;
    }
    if (tef_iq_enter(plan.mode, plan.offset_hz, plan.bw_khz)) {
        return true;
    }
    /* Safe fallback: if experimental V205 stereo overlay fails, drop to lowif12. */
    if (plan.mode != TEF_IQ_LOWIF12 &&
        tef_iq_plan_auto(s_st.chip_version, req_bw_khz, false, &plan)) {
        return tef_iq_enter(plan.mode, plan.offset_hz, plan.bw_khz);
    }
    return false;
}

bool tef_iq_exit(void)
{
    if (!s_st.iq_active) {
        tef_iq_clear_state();
        s_iq_saved_valid = false;
        return true;
    }
    const tef_chip_cells_t *c = chip_cells();
    tef_mem_disarm();
    tef_iq_clear_state();
    (void)tef_set_audio_ptrs(c->aud_l_def, c->aud_r_def);
    bool ok = tef_load_image(TEF_PATCH_NORMAL, TEF_IQ_OFF, true);
    if (ok) {
        tef_iq_restore_saved();
    } else {
        s_iq_saved_valid = false;
    }
    return ok;
}
#else
bool tef_iq_enter(tef_iq_mode_t mode, int32_t offset_hz, uint8_t bw_khz)
{
    (void)mode; (void)offset_hz; (void)bw_khz;
    return false;
}
bool tef_iq_enter_auto(uint8_t req_bw_khz)
{
    (void)req_bw_khz;
    return false;
}
bool tef_iq_exit(void) { return true; }
#endif

void tef_poll(void)
{
    if (!s_st.initialized) {
        return;
    }
    uint32_t now = millis();
#if TEF_ENABLE_SAM_FOLLOW
    if (s_st.demod == TEF_DEMOD_SAM && !s_st.iq_active &&
        (uint32_t)(now - s_last_sam_ms) >= 40UL) {
        s_last_sam_ms = now;
        (void)tef_sam_follow_carrier();
    }
#endif
#if TEF_ENABLE_IQ
    if (s_st.iq_active && s_st.iq_mode != TEF_IQ_LOWIF12 &&
        (uint32_t)(now - s_last_iq_ptr_ms) >= 250UL) {
        s_last_iq_ptr_ms = now;
        if (s_st.iq_mode == TEF_IQ_MEMORY) {
            (void)tef_set_audio_ptrs(TEF_MEM_FIRST, (uint16_t)(TEF_MEM_FIRST + 1U));
        } else {
            const tef_chip_cells_t *c = chip_cells();
            (void)tef_set_audio_ptrs(c->iq_out_l, c->iq_out_r);
        }
    }
#endif
}

bool tef_read_quality(tef_quality_t *out)
{
    if (!s_st.initialized || !out) {
        return false;
    }
    uint16_t raw[7];
    uint8_t mod = (s_st.demod == TEF_DEMOD_WFM) ? MOD_FM : MOD_AM;
    if (!tef_cmd_read(mod, CMD_GET_QUALITY, 7U, raw) || raw[0] == 0xFFFAU) {
        out->valid = false;
        return false;
    }
    out->status = raw[0];
    out->level = (int16_t)raw[1];
    out->noise = raw[2];
    out->cochannel = raw[3];
    out->offset = (int16_t)raw[4];
    out->bandwidth = raw[5];
    out->modulation = raw[6];
    out->stereo = false;
    if (mod == MOD_FM) {
        uint16_t sig = 0;
        if (tef_cmd_read(MOD_FM, CMD_GET_SIGNAL, 1U, &sig)) {
            out->stereo = ((sig >> 15U) & 1U) != 0U;
        }
    }
    out->valid = (out->level >= -200 && out->level <= 1200);
    return out->valid;
}

bool tef_read_rds(tef_rds_t *out)
{
    if (!s_st.initialized || s_st.demod != TEF_DEMOD_WFM || !out) {
        return false;
    }
    uint16_t raw[6];
    if (!tef_cmd_read(MOD_FM, CMD_GET_RDS_DATA, 6U, raw)) {
        out->valid = false;
        return false;
    }
    uint8_t st = (uint8_t)(raw[0] >> 8U);
    if ((st & 0x80U) == 0U || (st & 0x20U) != 0U) {
        out->valid = false;
        return false;
    }
    uint8_t err = (uint8_t)(raw[5] >> 8U);
    out->block_a = raw[1];
    out->block_b = raw[2];
    out->block_c = raw[3];
    out->block_d = raw[4];
    out->err_a = (uint8_t)((err >> 6U) & 0x03U);
    out->err_all = (uint8_t)(((err & 0x30U) >> 4U) | (err & 0x0CU) | ((err & 0x03U) << 4U));
    out->valid = true;
    return true;
}

void tef_reset_rds(void)
{
    if (s_st.initialized && s_st.demod == TEF_DEMOD_WFM) {
        (void)cmd3(MOD_FM, CMD_SET_RDS, s_st.fmsi ? 3U : 1U, 1U, 0U);
    }
}

const char *tef_demod_name(tef_demod_t demod)
{
    static const char *const names[] = {"wfm", "am", "usb", "lsb", "cw", "sam", "nfm"};
    return ((unsigned)demod <= (unsigned)TEF_DEMOD_NFM) ? names[(unsigned)demod] : "unknown";
}

const char *tef_iq_mode_name(tef_iq_mode_t mode)
{
    static const char *const names[] = {"off", "lowif12", "offset", "iq0", "mem"};
    return ((unsigned)mode <= (unsigned)TEF_IQ_MEMORY) ? names[(unsigned)mode] : "off";
}
