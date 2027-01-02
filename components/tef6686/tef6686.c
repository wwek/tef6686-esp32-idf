#include "tef6686.h"
#include "tef6686_am_nr.h"
#include "tef6686_audio_route.h"
#include "tef6686_cnr.h"
#include "tef6686_dsp_tune.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

// The low-level path uses the ESP32-S3 I2C LL command register layout only.
#if defined(CONFIG_IDF_TARGET_ESP32S3) && \
    defined(CONFIG_TEF_I2C_FAST_PATH) && CONFIG_TEF_I2C_FAST_PATH
#define TEF_I2C_FAST_PATH_ENABLED 1
#include "esp_clk_tree.h"
#include "hal/i2c_ll.h"
#include "soc/i2c_struct.h"
#else
#define TEF_I2C_FAST_PATH_ENABLED 0
#endif

#include "tef6686_patch.h"

static const char *TAG = "tef6686";

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// Full unlocked frequency limits (spec section 4.3.5); rated bounds kept separate.
#define TEF_FREQ_AM_MIN_HZ        5000UL
#define TEF_FREQ_AM_MAX_HZ        32766000UL
#define TEF_FREQ_FM_MIN_HZ        46000000UL
#define TEF_FREQ_FM_MAX_HZ        327100000UL
#define TEF_FREQ_FM_RATED_MAX_KHZ 108000UL
#define TEF_FREQ_AIR_MIN_HZ       108000000UL
#define TEF_FREQ_AIR_MAX_HZ       327100000UL
#define TEF_FREQ_OIRT_MIN_KHZ     65000UL
#define TEF_FREQ_OIRT_MAX_KHZ     74000UL
#define TEF_RF_SPLIT_HZ           2300000L
#define TEF_SAMPLE_RATE           40612
#define TEF_PSK_TONE_HZ           1000
#define TEF_RTTY_CENTER_HZ        1000
#define TEF_DEFAULT_CW_PITCH_HZ   700
#define TEF_DEFAULT_RTTY_SHIFT_HZ 170
#define TEF_SAM_OFFSET_HZ         1300
#define TEF_SAM_FOLLOW            25
#define TEF_PI_F                  3.14159265358979323846f

// TEF6686 module IDs (from NXP TEF6686 API)
#define MOD_FM    0x20
#define MOD_AM    0x21
#define MOD_AUDIO 0x30
#define MOD_APPL  0x40

// APPL commands
#define APPL_SET_OP_MODE      1
#define APPL_SET_GPIO         3
#define APPL_GET_OP_STATUS    128
#define APPL_GET_IDENT        130

// FM/AM radio commands
#define RADIO_TUNE_TO         1
#define RADIO_SET_BANDWIDTH   10
#define RADIO_SET_RFAGC       11
#define RADIO_SET_ANTENNA     12
#define RADIO_SET_COCHAN      14
#define RADIO_SET_MPH_SUP     20
#define RADIO_SET_CHAN_EQ     22
#define RADIO_SET_NB          23
#define RADIO_SET_NB_AUDIO    24
#define RADIO_SET_DEEMPH      31
#define RADIO_SET_SI          32
#define RADIO_SET_LEVEL_OFF   39
#define RADIO_SET_SOFTMUTE    45
#define RADIO_SET_HC_LEVEL    52
#define RADIO_SET_HC_NOISE    53
#define RADIO_SET_HC_MPH      54
#define RADIO_SET_HC_MAX      55
#define RADIO_SET_HC_MIN      56
#define RADIO_SET_LC_MAX      57
#define RADIO_SET_LC_MIN      58
#define RADIO_SET_ST_LEVEL    62
#define RADIO_SET_ST_NOISE    63
#define RADIO_SET_ST_MPH      64
#define RADIO_SET_ST_MIN      66
#define RADIO_SET_STHB_LEVEL  72
#define RADIO_SET_STHB_NOISE  73
#define RADIO_SET_STHB_MPH    74
#define RADIO_SET_STHB_MAX    75
#define RADIO_SET_RDS         81
#define RADIO_SET_SPECIALS    85
#define RADIO_SET_BW_OPTIONS  86
#define RADIO_SET_STB_TIME    90
#define RADIO_SET_STB_GAIN    91
#define RADIO_SET_STB_BIAS    92
#define RADIO_GET_QUAL_STATUS 128
#define RADIO_GET_QUAL_DATA   129
#define RADIO_GET_RDS_STATUS  130
#define RADIO_GET_RDS_DATA    131
#define RADIO_GET_SIG_STATUS  133
#define RADIO_GET_PROC_STATUS 134

// Audio commands
#define AUDIO_SET_VOLUME      10
#define AUDIO_SET_MUTE        11
#define AUDIO_SET_INPUT       12
#define AUDIO_SET_OUTPUT_SRC  13
#define AUDIO_SET_DIG_IO      22
#define AUDIO_SET_WAVEGEN     24

// Init table (from PE5PVB reference, configures FM parameters)
static const uint8_t s_init_tab[][18] = {
    {17, 0x20, 0x26, 0x01, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfc, 0xff, 0xf8, 0x00, 0x00},
    { 9, 0x20, 0x36, 0x01, 0x00, 0x00, 0x01, 0x68, 0x01, 0x2C},
    { 7, 0x20, 0x37, 0x01, 0x00, 0x00, 0x0F, 0xA0},
    { 7, 0x20, 0x39, 0x01, 0x00, 0x01, 0x00, 0x01},
    { 7, 0x20, 0x3A, 0x01, 0x00, 0x01, 0x00, 0x01},
    {11, 0x20, 0x3C, 0x01, 0x00, 0x3C, 0x00, 0x78, 0x00, 0x64, 0x00, 0xC8},
    {11, 0x20, 0x46, 0x01, 0x01, 0xF4, 0x07, 0xD0, 0x00, 0xC8, 0x00, 0xC8},
    { 9, 0x20, 0x48, 0x01, 0x00, 0x00, 0x02, 0x58, 0x00, 0xF0},
    { 9, 0x20, 0x49, 0x01, 0x00, 0x00, 0x00, 0xA0, 0x00, 0x8C},
    { 9, 0x20, 0x4A, 0x01, 0x00, 0x00, 0x00, 0xA0, 0x00, 0x8C},
    { 7, 0x20, 0x4B, 0x01, 0x00, 0x00, 0x0F, 0xA0},
    { 7, 0x30, 0x15, 0x01, 0x00, 0x80, 0x00, 0x01}, // AUDIO_SET_ANA_OUT(128 DAC L/R, 1 on)
    // AUDIO_SET_DIG_IO(33 IIS_SD_1, ...) is intentionally omitted here and
    // configured exclusively by main.c / tef_apply_audio_route() when
    // s_i2s_output_rate != 0 so non-I2S boards never drive absent I2S pins.
    { 7, 0x30, 0x0d, 0x01, 0x00, 0x80, 0x00, 0xe0}, // AUDIO_SET_OUTPUT_SRC(128 DAC L/R, 224 audio proc)
    {0}, // end marker
};

// Clock configuration data
static const uint8_t s_clock_4000[]  = {0x00, 0x3D, 0x09, 0x00, 0x00, 0x00};
static const uint8_t s_clock_9216[]  = {0x00, 0x8C, 0xA0, 0x00, 0x00, 0x00};
static const uint8_t s_clock_12000[] = {0x00, 0xB7, 0x1B, 0x00, 0x00, 0x00};
static const uint8_t s_clock_55000[] = {0x03, 0x4E, 0x5A, 0xAE, 0x00, 0x01};

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static SemaphoreHandle_t s_i2c_mutex;
static SemaphoreHandle_t s_state_mutex;
static portMUX_TYPE s_state_lock_spin = portMUX_INITIALIZER_UNLOCKED;
static tef_band_t s_current_band = TEF_BAND_FM;
static uint32_t s_current_freq = 87500;
static tef_version_t s_patch_version = TEF_VERSION_AUTO;
static tef_patch_variant_t s_patch_variant = TEF_PATCH_NORMAL;
static bool s_patch_shared;
static uint32_t s_patch_generation;
static tef_dsp_ring_iq_ctx_t s_dsp_ring_iq;
static volatile int s_dsp_ring_iq_last_error;
static bool s_mpx_mode;
static bool s_initialized;
static uint8_t s_xtal_type;
static bool s_muted;
static int16_t s_volume_db10;
static uint32_t s_i2s_output_rate;
static uint16_t s_specials_value;
static uint16_t s_original_device_id;
static uint16_t s_active_device_id;
static bool s_fmsi_supported;
static bool s_fmsi_unlocked;
static bool s_fmsi_enabled;
static bool s_stereo_level_configured;
static uint8_t s_stereo_level_start;

// Extended tuning and filter state.
static tef_demod_t s_demod = TEF_DEMOD_WFM;
static bool s_mute_on_tune = true;
static uint8_t s_fm_khz_value;
static bool s_fm_khz_valid;
static int16_t s_fm_own_width;
static uint16_t s_fm_record[2];
static uint8_t s_fm_record_last;
static uint16_t s_am_set[2];
static uint8_t s_am_set_last;
static uint16_t s_tuned_am;
static long s_last_fine_tuned;
static unsigned int s_station_fine;
static uint8_t s_fine;
static bool s_lower_side;
static bool s_cw_narrow;
static bool s_sam_mode;
static bool s_mirrored;
static uint8_t s_sam_side;
static bool s_ssb_agc_fast;
static uint32_t s_current_freq_hz;
static int32_t s_last_cw_pitch_hz;
static bool s_last_cw_reverse;
static int32_t s_last_rtty_shift_hz;
static bool s_am_nr_enabled;
static tef_am_nr_state_t s_am_nr_state;
static int64_t s_am_nr_last_us;
static tef_cnr_state_t s_cnr_state;
static bool s_ssb_agc_cell_written;

// RDS2 (IEC 62106-2 multi-stream / RFT) DSP decoder state.
typedef struct {
    uint16_t mode, turn, step, sum_s, sum_e, place, pointer, ring;
    uint8_t sub;
} tef_rds2_cells_t;

static const tef_rds2_cells_t s_rds2_cells205 = {
    0x1A43U, 0x1A49U, 0x1A56U, 0x1A5BU, 0x1A5CU, 0x1A5DU, 0x1A4EU, 0x1D80U, 0x00U,
};
static const tef_rds2_cells_t s_rds2_cells102 = {
    0x1D71U, 0x1D76U, 0x1D7AU, 0x1D77U, 0x1D78U, 0x1D79U, 0x1D7BU, 0x1F80U, 0x10U,
};
static const tef_rds2_cells_t *s_rds2_cells = &s_rds2_cells205;
static const uint16_t TEF_RDS2_POLAR_KQ = 0x1A54U;
static const uint16_t TEF_RDS2_POLAR_KP = 0x1A55U;
static const uint16_t TEF_RDS2_POLAR_COEF = 0x1F00U;
static const uint16_t TEF_RDS2_RDS102 = 0x1D70U;
static const uint16_t TEF_RDS2_RING_SIZE = 128U;
static const uint8_t TEF_RDS2_READ_LIMIT_LATE = 24U;
static const int16_t s_rds2_coef[32] = {
    5530, 3017, 3754, 4550, 5389, 6259, 7133, 7994,
    8822, 9608, 10320, 10942, 11467, 11865, 12142, 12280,
    12280, 12142, 11865, 11467, 10942, 10320, 9608, 8822,
    7994, 7133, 6259, 5389, 4550, 3754, 3017, 5530,
};
static const int16_t s_rds2_filter102[2][4][16] = {
    {
        {-5207, 22670, -4640, -25992, -7156, 22588, 17167, -19259,
         18715, -14139, -23466, 3560, 25239, 7873, -20472, 2542},
        {-582, 15676, -13916, -18678, 10533, 19458, -7089, -5815,
         15378, -17425, -16436, 15705, 22012, -9230, -22341, 14248},
        {1325, 12134, -16856, -13105, 17017, 13910, -15865, 1699,
         13873, -18617, -11810, 19561, 16273, -15169, -15560, 13833},
        {2957, 8596, -18570, -6942, 21001, 6895, -20326, 7466,
         12394, -19418, -6882, 21732, 8911, -18565, -6149, 10325},
    },
    {
        {-6113, 23789, -2195, -26420, -11251, 21239, 22105, -20253,
         19466, -13482, -24318, 370, 23907, 12045, -16095, -2475},
        {-1102, 16519, -11824, -20624, 5923, 21142, -191, -10356,
         16216, -17149, -18258, 13150, 23732, -5117, -23810, 12528},
        {988, 12897, -15182, -15695, 13095, 16998, -10214, -3024,
         14699, -18374, -14111, 17585, 19598, -11860, -19990, 14418},
        {2777, 9356, -17458, -10042, 18362, 11079, -17143, 3611,
         13172, -19168, -9565, 20493, 13552, -16539, -12692, 12968},
    },
};
static bool s_rds2_on;
static uint8_t s_rds2_stream;
static uint8_t s_rds2_read;
static float s_rds2_nominal_step;
static uint32_t s_rds2_late;
static bool s_am_agc_valid;
static uint8_t s_am_agc_value;
static uint8_t s_attenuation_db;
static bool s_am_offset_valid;
static int8_t s_am_offset_value;
static bool s_softmute_am_valid;
static bool s_softmute_am_value;

// Experimental IQ mode state. Never persisted; off after every boot.
static bool s_iq_active;
static tef_iq_mode_t s_iq_mode = TEF_IQ_OFF;
static int32_t s_iq_offset_hz;
static uint8_t s_iq_am_filter_choice;
static int32_t s_iq_shift;
static bool s_iq_draft;

// Discriminator tap state. Never persisted; off after every boot.
static bool s_disc_active;
static bool s_disc_fm_path;
static uint16_t s_disc_fm_bw_khz;
static uint16_t s_disc_am_filter_choice;

// Polar stereo decoder state.
typedef struct {
    uint16_t state, buf, coef, tab, brows, trows, audio, sound;
} tef_polar_tuner_t;

static const tef_polar_tuner_t s_polar205 = {
    0x1A50, 0x1E40, 0x1F00, 0x1F20, 0x1F9C, 0x1FB8, 0x18FC, 0x18AD,
};
static const tef_polar_tuner_t s_polar102 = {
    0x0D10, 0x01C0, 0x0280, 0x02E0, 0x02A0, 0x0080, 0x0751, 0x08F9,
};
static const tef_polar_tuner_t *s_polar_tuner;
static const int16_t s_polar_coef[32] = {
    -436, -300, -349, -355, -298, -164, 55, 362, 746, 1191, 1668, 2146,
    2586, 2955, 3220, 3358, 3358, 3220, 2955, 2586, 2146, 1668, 1191, 746,
    362, 55, -164, -298, -355, -349, -300, -436,
};
static const uint16_t TEF_POLAR_REF = 0x1A50;
static const uint16_t TEF_POLAR_DC = 0x1A50 - 6;
static const uint16_t TEF_POLAR_KK = 0x1A50 + 2;
static const uint16_t TEF_POLAR_KD = 0x1A50 + 3;
static const uint16_t TEF_POLAR_E = 0x1A50 + 9;
static const uint16_t TEF_POLAR_OUT = 0x1A50 + 14;
static bool s_polar_active;
static bool s_polar_mono;
static bool s_polar_routed;
static bool s_polar_locked;
static uint8_t s_polar_period;
static uint8_t s_polar_cycles;
static uint8_t s_table_cycles;
static uint8_t s_polar_count;
static float s_polar_noise;
static float s_polar_level;
static float s_polar_blend;

typedef struct {
    uint16_t control;
    uint16_t rate;
    uint16_t hook;
    uint8_t sub;
} tef_mpx_tuner_t;

static const tef_mpx_tuner_t s_mpx205 = {0x1D30, 0x0CA6, 0x998E, 0x00};
static const tef_mpx_tuner_t s_mpx102 = {0x1ECB, 0x0BF8, 0x5753, 0x10};
static bool s_mpx_hook_armed;
static int64_t s_deviation_quiet_until_us;

static const char *band_names[] = {"FM", "LW", "MW", "SW", "OIRT", "AIR"};

static const uint16_t s_am_widths[TEF6686_AM_FILTER_COUNT] = {
    30, 40, 60, 80, 18, 20, 24, 35, 47, 51, 70, 100, 120, 170,
};

static const int16_t s_am_taps[TEF6686_AM_FILTER_COUNT][8] = {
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

static const uint16_t s_fm_own_widths[TEF6686_FM_FILTER_CUSTOM_COUNT] = {
    48, 42, 36, 32, 28,
};

static const int16_t s_fm_own[TEF6686_FM_FILTER_CUSTOM_COUNT][28] = {
    {61, -9, -58, -151, -295, -496, -753, -1055, -1381, -1700, -1968, -2134, -2137, -1920,
     -1426, -612, 549, 2063, 3907, 6033, 8363, 10799, 13221, 15504, 17519, 19148, 20293, 20884},
    {-107, -168, -284, -436, -623, -836, -1064, -1285, -1474, -1599, -1625, -1512, -1226, -732,
     -8, 963, 2179, 3626, 5273, 7072, 8962, 10870, 12716, 14416, 15891, 17067, 17887, 18307},
    {-120, -164, -262, -383, -523, -671, -814, -935, -1009, -1011, -915, -691, -315, 234,
     970, 1899, 3014, 4299, 5724, 7250, 8828, 10398, 11901, 13274, 14456, 15394, 16045, 16378},
    {-114, -144, -221, -313, -412, -511, -594, -646, -648, -578, -413, -132, 283, 849,
     1572, 2455, 3490, 4660, 5938, 7289, 8672, 10037, 11335, 12513, 13524, 14323, 14877, 15160},
    {-93, -105, -152, -204, -251, -287, -299, -273, -194, -45, 189, 524, 973, 1543,
     2239, 3058, 3991, 5023, 6129, 7282, 8446, 9585, 10658, 11626, 12452, 13102, 13551, 13781},
};

static esp_err_t tef_read_cmd(uint8_t module, uint8_t cmd, uint16_t *data, int num_words);
static esp_err_t tef_init_clock(uint8_t xtal_type, bool fast);
static esp_err_t tef_load_init_tab(void);
static esp_err_t tef_patch_load_raw(tef_patch_variant_t variant, bool fast);
static esp_err_t tef_use_patch(tef_patch_variant_t variant, bool fm);
static esp_err_t tef_apply_tune_mute(bool fm);
static esp_err_t tef_send_antenna_attenuation_locked(uint8_t db);

const char *tef_band_name(tef_band_t band)
{
    if (band >= 0 && band <= TEF_BAND_AIR) {
        return band_names[band];
    }
    return "UNKNOWN";
}

// --- Low-level I2C communication ---

static void tef_state_lock_ensure(void)
{
    if (s_state_mutex) {
        return;
    }
    SemaphoreHandle_t created = xSemaphoreCreateRecursiveMutex();
    if (!created) {
        return;
    }
    bool adopted = false;
    portENTER_CRITICAL(&s_state_lock_spin);
    if (!s_state_mutex) {
        s_state_mutex = created;
        adopted = true;
    }
    portEXIT_CRITICAL(&s_state_lock_spin);
    if (!adopted) {
        vSemaphoreDelete(created);
    }
}

// Strict lock ordering: s_state_mutex -> s_i2c_mutex. Never acquire
// s_state_mutex while holding s_i2c_mutex.
static void tef_state_lock(void)
{
    tef_state_lock_ensure();
    if (s_state_mutex) {
        xSemaphoreTakeRecursive(s_state_mutex, portMAX_DELAY);
    }
}

static void tef_state_unlock(void)
{
    if (s_state_mutex) {
        xSemaphoreGiveRecursive(s_state_mutex);
    }
}

static void tef_dsp_ring_iq_stop_locked(void);
static esp_err_t tef_patch_load_locked(tef_patch_variant_t variant, bool fast);
static esp_err_t tef_patch_mode_locked(tef_patch_variant_t variant);
static esp_err_t tef_tune_hz_locked(uint32_t freq_hz, tef_demod_t demod,
                                    int32_t cw_pitch_hz, bool cw_reverse,
                                    int32_t rtty_shift_hz, bool preserve_live_patch);

static void tef_i2c_lock(void)
{
    if (s_i2c_mutex) {
        xSemaphoreTakeRecursive(s_i2c_mutex, portMAX_DELAY);
    }
}

static void tef_i2c_unlock(void)
{
    if (s_i2c_mutex) {
        xSemaphoreGiveRecursive(s_i2c_mutex);
    }
}

static esp_err_t tef_write_raw(const uint8_t *buf, uint16_t len)
{
    tef_i2c_lock();
    esp_err_t err = i2c_master_transmit(s_dev, buf, len, pdMS_TO_TICKS(100));
    tef_i2c_unlock();
    if (err == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    return err;
}

// Bulk memory writes skip the 2 ms command pause, matching the upstream
// Data_Accelerator path for filter, polar and decoder state programming.
static esp_err_t tef_write_memory_now(uint16_t addr, uint16_t value)
{
    uint8_t cmd[9] = {
        0xFA, 0x02, 0x01, 0x00, 0x00,
        (uint8_t)(addr >> 8), (uint8_t)(addr & 0xFF),
        (uint8_t)(value >> 8), (uint8_t)(value & 0xFF),
    };
    tef_i2c_lock();
    esp_err_t err = i2c_master_transmit(s_dev, cmd, sizeof(cmd), pdMS_TO_TICKS(100));
    tef_i2c_unlock();
    return err;
}

static esp_err_t tef_wait_state(uint8_t state)
{
    for (int i = 0; i < 100; i++) {
        uint16_t data = 0;
        esp_err_t err = tef_read_cmd(MOD_APPL, APPL_GET_OP_STATUS, &data, 1);
        if (err == ESP_OK && (data & 0xFF00U) == 0 && (data & 0x00FFU) >= state) {
            return ESP_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return ESP_ERR_TIMEOUT;
}

static void tef_own_filters_gone(void)
{
    s_fm_record[0] = 0;
    s_fm_record[1] = 0;
    s_fm_record_last = 0;
    s_fm_own_width = 0;
    s_am_set[0] = 30;
    s_am_set[1] = 40;
    s_am_set_last = 0;
}

static bool tef_fm_demod_path(void)
{
    if (s_current_band == TEF_BAND_FM || s_current_band == TEF_BAND_OIRT) {
        return true;
    }
    return s_current_band == TEF_BAND_AIR && s_demod == TEF_DEMOD_WFM;
}

static uint16_t tef_tone_cell_value(void)
{
    return (s_patch_version == TEF_VERSION_V102) ? 0x07FE : 0x17C3;
}

static void tef_polar_reset_state(void)
{
    s_polar_tuner = NULL;
    s_polar_active = false;
    s_polar_routed = false;
    s_polar_locked = false;
    s_polar_period = 0;
    s_polar_cycles = 5;
    s_table_cycles = 0;
    s_polar_count = 0;
    s_polar_noise = 0.0f;
    s_polar_level = 0.0f;
    s_polar_blend = 0.0f;
    s_rds2_on = false;
    s_rds2_stream = 0U;
    s_rds2_read = 0U;
    s_rds2_nominal_step = 0.0f;
    s_rds2_late = 0U;
}

static const tef_mpx_tuner_t *tef_mpx_tuner_for_chip(void)
{
    if (s_patch_version == TEF_VERSION_V205) {
        return &s_mpx205;
    }
    if (s_patch_version == TEF_VERSION_V102) {
        return &s_mpx102;
    }
    return NULL;
}

static esp_err_t tef_mpx_hook_arm_locked(void)
{
    const tef_mpx_tuner_t *mpx = tef_mpx_tuner_for_chip();
    if (!mpx || s_iq_active || s_disc_active ||
        (s_patch_variant != TEF_PATCH_NORMAL && s_patch_variant != TEF_PATCH_POLAR)) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = tef_write_memory_now((uint16_t)(mpx->control - 2U), 0x8000);
    if (err == ESP_OK) err = tef_write_memory_now((uint16_t)(mpx->control - 1U), 0x7FFF);
    if (err == ESP_OK) err = tef_write_memory_now(mpx->control, 0);
    if (err == ESP_OK) err = tef_write_memory_now((uint16_t)(mpx->control + 1U), 0);
    if (err == ESP_OK && s_patch_version == TEF_VERSION_V205) {
        // Point FA 81 vector to 4-word block read routine.
        err = tef_write_memory_now(0x1923, 0x63A7);
    }
    if (err == ESP_OK && s_patch_version == TEF_VERSION_V102) {
        // Keep V102 RDS2 ring disabled so MPX capture owns the shared RAM.
        err = tef_write_memory_now(0x1D71, 0);
    }
    if (err == ESP_OK) {
        err = tef_write_memory_now(0x0EA0, mpx->hook);
    }
    if (err == ESP_OK) {
        s_mpx_hook_armed = true;
    }
    return err;
}

static tef_band_t tef_infer_am_band(uint32_t freq_khz)
{
    if (freq_khz < 520) {
        return TEF_BAND_LW;
    }

    if (freq_khz <= 1710) {
        return TEF_BAND_MW;
    }

    return TEF_BAND_SW;
}

// Send command with data: [module, cmd, 0x01, data_words...]
static esp_err_t tef_send_cmd(uint8_t module, uint8_t cmd, int num_words, ...)
{
    uint8_t buf[20];
    int len = 3 + num_words * 2;
    if (len > (int)sizeof(buf)) return ESP_ERR_INVALID_ARG;

    buf[0] = module;
    buf[1] = cmd;
    buf[2] = 0x01;

    va_list args;
    va_start(args, num_words);
    for (int i = 0; i < num_words; i++) {
        uint16_t word = (uint16_t)va_arg(args, int);
        buf[3 + i * 2] = (uint8_t)(word >> 8);
        buf[4 + i * 2] = (uint8_t)(word & 0xFF);
    }
    va_end(args);

    tef_i2c_lock();
    esp_err_t err = tef_write_raw(buf, len);
    tef_i2c_unlock();
    return err;
}

// Send command header, then read response words. TEF6686 reference drivers
// issue these as separate I2C transactions rather than a repeated-start read.
static esp_err_t tef_read_cmd(uint8_t module, uint8_t cmd, uint16_t *data, int num_words)
{
    uint8_t header[3] = {module, cmd, 0x01};
    int byte_count = num_words * 2;
    uint8_t buf[16];
    if (byte_count > (int)sizeof(buf)) return ESP_ERR_INVALID_ARG;

    tef_i2c_lock();
    esp_err_t err = tef_write_raw(header, sizeof(header));
    if (err != ESP_OK) {
        tef_i2c_unlock();
        return err;
    }

    err = i2c_master_receive(s_dev, buf, byte_count, pdMS_TO_TICKS(100));
    tef_i2c_unlock();
    if (err != ESP_OK) return err;

    if (data) {
        for (int i = 0; i < num_words; i++) {
            data[i] = (uint16_t)((buf[i * 2] << 8) | buf[i * 2 + 1]);
        }
    }
    return ESP_OK;
}

// --- ESP32-S3 low-level I2C fast path for 4-word 0xFA 0x81 reads ---
//
// The new IDF i2c_master driver runs every transaction through its ISR,
// command semaphore, task wakeup and per-transaction timing setup. For the
// 64 back-to-back 4-word burst reads of an @IQ block that fixed overhead
// dwarfs the bus time. Once tef_i2c_lock() is held the bus is exclusively
// ours, so program the S3 I2C command registers and FIFO directly, poll the
// raw interrupt bits with a timeout, and leave the IDF driver untouched.
// Any failure latches the fast path off, resets the controller through the
// public i2c_master_bus_reset() API and lets the caller retry with the
// original i2c_master_transmit_receive() path.

#if TEF_I2C_FAST_PATH_ENABLED

#define TEF_I2C_FAST_XFER_TIMEOUT_US     10000U
#define TEF_I2C_FAST_BUS_IDLE_TIMEOUT_US 1000U
#define TEF_I2C_FAST_FAIL_LATCH_COUNT    3U
#define TEF_I2C_FAST_WRITE_ADDR          (uint8_t)((TEF6686_I2C_ADDR << 1) | 0U)
#define TEF_I2C_FAST_READ_ADDR       (uint8_t)((TEF6686_I2C_ADDR << 1) | 1U)

typedef enum {
    TEF_I2C_FAST_OK = 0,
    TEF_I2C_FAST_SKIP,   // not initialized or already latched off
    TEF_I2C_FAST_FAIL,   // hardware/bus error; caller must reset bus and fall back
} tef_i2c_fast_result_t;

typedef struct {
    bool enabled;
    bool disabled;
    i2c_dev_t *hw;
    i2c_hal_clk_config_t timing;
    uint32_t ok_reads;
    uint32_t fallbacks;
    uint8_t fail_streak;
} tef_i2c_fast_state_t;

static tef_i2c_fast_state_t s_i2c_fast;

// A previous transaction's STOP can take a few microseconds to release the
// bus after its completion interrupt bit appears. Wait briefly instead of
// treating that tail as a hardware fault.
static bool tef_i2c_fast_wait_bus_idle(i2c_dev_t *hw)
{
    if (!i2c_ll_is_bus_busy(hw)) {
        return true;
    }
    const uint32_t t0 = (uint32_t)esp_timer_get_time();
    while (i2c_ll_is_bus_busy(hw)) {
        if ((uint32_t)((uint32_t)esp_timer_get_time() - t0) >=
            TEF_I2C_FAST_BUS_IDLE_TIMEOUT_US) {
            return false;
        }
    }
    return true;
}

static void tef_i2c_fast_init(const tef_config_t *config)
{
    memset(&s_i2c_fast, 0, sizeof(s_i2c_fast));
    if (!config || config->i2c_port < 0 || config->i2c_port >= I2C_NUM_MAX) {
        ESP_LOGW(TAG, "I2C fast path disabled: invalid port");
        return;
    }
    if (config->i2c_freq_hz == 0U) {
        ESP_LOGW(TAG, "I2C fast path disabled: zero SCL frequency");
        return;
    }
    uint32_t clk_hz = 0;
    esp_err_t err = esp_clk_tree_src_get_freq_hz(
        (soc_module_clk_t)I2C_CLK_SRC_DEFAULT,
        ESP_CLK_TREE_SRC_FREQ_PRECISION_APPROX, &clk_hz);
    if (err != ESP_OK || clk_hz == 0U) {
        ESP_LOGW(TAG, "I2C fast path disabled: clock query failed (%s)",
                 esp_err_to_name(err));
        return;
    }
    i2c_dev_t *hw = I2C_LL_GET_HW(config->i2c_port);
    if (hw == NULL) {
        ESP_LOGW(TAG, "I2C fast path disabled: no controller for port %d",
                 (int)config->i2c_port);
        return;
    }
    i2c_ll_master_cal_bus_clk(clk_hz, config->i2c_freq_hz, &s_i2c_fast.timing);
    s_i2c_fast.hw = hw;
    s_i2c_fast.enabled = true;
    ESP_LOGI(TAG, "I2C fast path enabled: port=%d scl=%" PRIu32 " clk=%" PRIu32,
             (int)config->i2c_port, config->i2c_freq_hz, clk_hz);
}

// Complete one 7-byte write + repeated START + 8-byte read on the port.
// Caller holds tef_i2c_lock(); response bytes are left in rx[0..7].
static tef_i2c_fast_result_t tef_i2c_fast_read8(uint8_t sub, uint16_t addr,
                                                uint8_t rx[8])
{
    if (!s_i2c_fast.enabled || s_i2c_fast.disabled || s_i2c_fast.hw == NULL) {
        return TEF_I2C_FAST_SKIP;
    }
    i2c_dev_t *hw = s_i2c_fast.hw;
    if (!tef_i2c_fast_wait_bus_idle(hw)) {
        s_i2c_fast.fallbacks++;
        ESP_LOGW(TAG, "I2C fast path saw busy bus before read");
        return TEF_I2C_FAST_FAIL;
    }

    // Keep the IDF driver ISR out of this transfer. It only runs while its
    // own command mask is enabled, which is canceled once each synchronous
    // call returns; restore the exact saved mask afterwards.
    const uint32_t saved_int_ena = hw->int_ena.val;
    hw->int_ena.val = 0U;
    hw->int_clr.val = UINT32_MAX;

    // Other devices (RTC, PCA9555) reprogram bus timing on their own IDF
    // transactions, so re-apply the TEF timing before taking over.
    i2c_ll_set_source_clk(hw, I2C_CLK_SRC_DEFAULT);
    i2c_ll_master_set_bus_timing(hw, &s_i2c_fast.timing);
    i2c_ll_master_set_fractional_divider(hw, 0, 0);
    i2c_ll_update(hw);

    // FIFO order: device write address + 7 command bytes, then read address.
    const uint8_t tx[9] = {
        TEF_I2C_FAST_WRITE_ADDR,
        0xFA, 0x81, 0x01, 0x00, sub,
        (uint8_t)(addr >> 8), (uint8_t)(addr & 0xFF),
        TEF_I2C_FAST_READ_ADDR,
    };
    i2c_ll_txfifo_rst(hw);
    i2c_ll_rxfifo_rst(hw);
    i2c_ll_write_txfifo(hw, tx, (uint8_t)sizeof(tx));

    const i2c_ll_hw_cmd_t cmds[8] = {
        { .op_code = I2C_LL_CMD_RESTART },
        { .op_code = I2C_LL_CMD_WRITE, .byte_num = 8, .ack_en = 1, .ack_exp = 0 },
        { .op_code = I2C_LL_CMD_RESTART },
        { .op_code = I2C_LL_CMD_WRITE, .byte_num = 1, .ack_en = 1, .ack_exp = 0 },
        { .op_code = I2C_LL_CMD_READ, .byte_num = 7, .ack_val = 0 },
        { .op_code = I2C_LL_CMD_READ, .byte_num = 1, .ack_val = 1 },
        { .op_code = I2C_LL_CMD_STOP },
        // Terminate the 8-entry list so no stale command can follow STOP.
        { .op_code = I2C_LL_CMD_END },
    };
    for (int i = 0; i < 8; i++) {
        i2c_ll_master_write_cmd_reg(hw, cmds[i], i);
    }

    i2c_ll_update(hw);
    i2c_ll_master_trans_start(hw);

    bool done = false;
    bool failed = false;
    uint32_t spins = 0;
    const uint32_t t0 = (uint32_t)esp_timer_get_time();
    for (;;) {
        if (hw->int_raw.nack_int_raw || hw->int_raw.time_out_int_raw ||
            hw->int_raw.arbitration_lost_int_raw) {
            failed = true;
            break;
        }
        if (hw->int_raw.trans_complete_int_raw || hw->int_raw.end_detect_int_raw) {
            done = true;
            break;
        }
        if ((++spins & 63U) == 0U &&
            (uint32_t)(esp_timer_get_time() - (int64_t)t0) >=
                TEF_I2C_FAST_XFER_TIMEOUT_US) {
            failed = true;
            break;
        }
    }

    bool ok = false;
    if (done && !failed && tef_i2c_fast_wait_bus_idle(hw)) {
        if (hw->sr.rxfifo_cnt == 8U) {
            i2c_ll_read_rxfifo(hw, rx, 8);
            ok = true;
        } else {
            ESP_LOGW(TAG, "I2C fast path short RX FIFO: %" PRIu32,
                     (uint32_t)hw->sr.rxfifo_cnt);
        }
    }

    if (ok) {
        s_i2c_fast.ok_reads++;
        s_i2c_fast.fail_streak = 0U;
    } else {
        s_i2c_fast.fallbacks++;
        ESP_LOGW(TAG, "I2C fast path transfer failed (%s)",
                 failed ? "nack/timeout" : "incomplete");
    }

    hw->int_clr.val = UINT32_MAX;
    i2c_ll_txfifo_rst(hw);
    i2c_ll_rxfifo_rst(hw);
    hw->int_ena.val = saved_int_ena;
    return ok ? TEF_I2C_FAST_OK : TEF_I2C_FAST_FAIL;
}

#else

typedef enum {
    TEF_I2C_FAST_OK = 0,
    TEF_I2C_FAST_SKIP,
    TEF_I2C_FAST_FAIL,
} tef_i2c_fast_result_t;

#endif // TEF_I2C_FAST_PATH_ENABLED

// --- Initialization helpers ---

static esp_err_t tef_patch_transport_write(void *ctx, const uint8_t *data, uint16_t len)
{
    (void)ctx;
    return tef_write_raw(data, len);
}

static void tef_patch_transport_delay(void *ctx, uint32_t ms)
{
    (void)ctx;
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static esp_err_t tef_apply_stereo_level_hw(void);
static esp_err_t tef_apply_fmsi_hw(bool enabled);

// One ROM serves every TEF668x and TEA685x; the model ID selects which DSP
// commands are accepted. Ported from PE5PVB/TEF6686_ESP32 v3.0.0
// Tuner_Enable_All(): unlocks TEF6689 (0x0903) feature set (including FMSI)
// between patch activation (state 1) and clock setup.
static esp_err_t tef_enable_all(void)
{
    uint16_t ident[3] = {0};
    esp_err_t err = tef_read_cmd(MOD_APPL, APPL_GET_IDENT, ident, 3);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "TEF pre-unlock identification failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t type = (uint8_t)(ident[0] >> 8);
    uint16_t detected = (uint16_t)((uint8_t)(ident[1] >> 8) * 100U +
                                   (uint8_t)(ident[2] >> 8));
    if ((type != 9U && type != 7U) || detected != (uint16_t)s_patch_version) {
        ESP_LOGW(TAG, "Skip TEF unlock: unexpected ident device=%04X detected=%u expected=%u",
                 ident[0], detected, (unsigned)s_patch_version);
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (s_original_device_id == 0) {
        s_original_device_id = ident[0];
    }
    if (ident[0] == 0x0903U) {
        return ESP_OK;
    }

    static const uint8_t codes102[2][7] = {
        {0x40, 0x02, 0x01, 0x8B, 0x9D, 0xF1, 0xCE},
        {0x40, 0x02, 0x01, 0xF0, 0x39, 0xCC, 0x1C},
    };
    static const uint8_t codes205[2][7] = {
        {0x40, 0x02, 0x01, 0x36, 0xC9, 0xAF, 0x64},
        {0x40, 0x02, 0x01, 0xA1, 0xEC, 0x50, 0xF6},
    };
    static const uint8_t set_tef6689[7] = {0xFA, 0x01, 0x01, 0x00, 0x00, 0x00, 0x03};

    const uint8_t (*codes)[7] = (s_patch_version == TEF_VERSION_V102) ? codes102 : codes205;
    for (int i = 0; i < 2; i++) {
        err = tef_write_raw(codes[i], sizeof(codes[i]));
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "TEF unlock code %d failed: %s", i, esp_err_to_name(err));
            return err;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    err = tef_write_raw(set_tef6689, sizeof(set_tef6689));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "TEF set TEF6689 model failed: %s", esp_err_to_name(err));
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(2));
    return ESP_OK;
}

static esp_err_t tef_init_clock(uint8_t xtal_type, bool fast)
{
    esp_err_t err;

    // Activate
    uint8_t activate[3] = {0x14, 0x00, 0x01};
    err = tef_write_raw(activate, sizeof(activate));
    if (err != ESP_OK) {
        return err;
    }
    if (fast) {
        err = tef_wait_state(1);
        if (err != ESP_OK) {
            return err;
        }
    } else {
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    // Unlock data-memory writes and TEF6689 feature set (FMSI) only in state 1,
    // following the exact upstream PE5PVB v3.0.0 V102/V205 ordering before clock init.
    if (s_patch_version == TEF_VERSION_V102) {
        static const uint8_t unlock102[] = {0x40, 0x02, 0x01, 0x78, 0xE7, 0x88, 0x73};
        err = tef_write_raw(unlock102, sizeof(unlock102));
        if (err != ESP_OK) {
            return err;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
        for (size_t i = 0; i < startValues102Count; i++) {
            err = fast ? tef_write_memory_now(startValues102[i].address, startValues102[i].value)
                       : tef6686_write_memory(startValues102[i].address, startValues102[i].value);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "V102 start value %u (0x%04X) write failed: %s",
                         (unsigned)i, startValues102[i].address, esp_err_to_name(err));
                return err;
            }
        }
        if (s_patch_variant != TEF_PATCH_NORMAL) {
            // The shared variant lists reuse the room these two pointers used.
            err = tef_write_memory_now(0x0DB3, 0);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "V102 variant cell 0x0DB3 write failed: %s", esp_err_to_name(err));
                return err;
            }
            err = tef_write_memory_now(0x0DD8, 0);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "V102 variant cell 0x0DD8 write failed: %s", esp_err_to_name(err));
                return err;
            }
        }
        if (s_patch_variant & TEF_PATCH_AIR) {
            // Air band frequency limits count in 10 kHz like FM.
            err = tef_write_memory_now(0x0D8E, 0x0254);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "V102 AIR lower limit write failed: %s", esp_err_to_name(err));
                return err;
            }
            err = tef_write_memory_now(0x0D8F, 0x3880);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "V102 AIR upper limit write failed: %s", esp_err_to_name(err));
                return err;
            }
        }

        // Unlock FMSI after startValues102, then re-send unlock102 + getset102
        // so data-memory write and FA 81 block read remain active.
        (void)tef_enable_all();

        err = tef_write_raw(unlock102, sizeof(unlock102));
        if (err != ESP_OK) {
            return err;
        }
        static const uint8_t getset102[] = {0x40, 0x02, 0x01, 0x8B, 0x9D, 0xF1, 0xCE};
        err = tef_write_raw(getset102, sizeof(getset102));
        if (err != ESP_OK) {
            return err;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    } else if (s_patch_version == TEF_VERSION_V205) {
        (void)tef_enable_all();

        static const uint8_t unlock205[] = {0x40, 0x02, 0x01, 0x57, 0xB2, 0x2B, 0xD9};
        static const uint8_t block205[] = {0x40, 0x02, 0x01, 0x36, 0xC9, 0xAF, 0x64};
        err = tef_write_raw(unlock205, sizeof(unlock205));
        if (err != ESP_OK) {
            return err;
        }
        err = tef_write_raw(block205, sizeof(block205));
        if (err != ESP_OK) {
            return err;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
        for (size_t i = 0; i < startValues205Count; i++) {
            err = fast ? tef_write_memory_now((uint16_t)(0x178D + i), startValues205[i])
                       : tef6686_write_memory((uint16_t)(0x178D + i), startValues205[i]);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "V205 start value %u (0x%04X) write failed: %s",
                         (unsigned)i, (uint16_t)(0x178D + i), esp_err_to_name(err));
                return err;
            }
        }
    }

    // Set clock
    const uint8_t *clock_data;
    switch (xtal_type) {
        case 1: clock_data = s_clock_9216; break;
        case 2: clock_data = s_clock_12000; break;
        case 3: clock_data = s_clock_55000; break;
        default: clock_data = s_clock_4000; break;
    }

    uint8_t clock_cmd[9] = {0x40, 0x04, 0x01};
    memcpy(&clock_cmd[3], clock_data, 6);
    err = tef_write_raw(clock_cmd, sizeof(clock_cmd));
    if (err != ESP_OK) {
        return err;
    }

    // Enable
    uint8_t enable[5] = {0x40, 0x05, 0x01, 0x00, 0x01};
    err = tef_write_raw(enable, sizeof(enable));
    if (err != ESP_OK) {
        return err;
    }
    if (fast) {
        return tef_wait_state(2);
    }
    vTaskDelay(pdMS_TO_TICKS(100));

    return ESP_OK;
}

static esp_err_t tef_load_init_tab(void)
{
    for (int i = 0; s_init_tab[i][0] != 0; i++) {
        esp_err_t err = tef_write_raw(&s_init_tab[i][1], s_init_tab[i][0]);
        if (err != ESP_OK) {
            return err;
        }
    }

    return ESP_OK;
}

static esp_err_t tef_start_if_boot(void)
{
    uint16_t state_word[1] = {0};
    esp_err_t err = tef_read_cmd(MOD_APPL, APPL_GET_OP_STATUS, state_word, 1);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "TEF operation status before patch failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t state = (uint8_t)state_word[0];
    ESP_LOGI(TAG, "TEF pre-patch operation state=%u", state);
    if (state != 0) {
        return ESP_OK;
    }

    uint8_t control_idle[3] = {0x1c, 0x00, 0x00};
    err = tef_write_raw(control_idle, sizeof(control_idle));
    if (err != ESP_OK) {
        return err;
    }

    uint8_t start[3] = {0x14, 0x00, 0x01};
    err = tef_write_raw(start, sizeof(start));
    if (err != ESP_OK) {
        return err;
    }

    vTaskDelay(pdMS_TO_TICKS(50));
    return ESP_OK;
}

static esp_err_t tef_detect_patch_version(tef_version_t *version)
{
    uint16_t ident[3] = {0};
    esp_err_t err = tef_read_cmd(MOD_APPL, APPL_GET_IDENT, ident, 3);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "TEF identification before patch failed: %s", esp_err_to_name(err));
        return err;
    }

    uint16_t device = ident[0];
    uint16_t hw_ver = ident[1];
    uint16_t sw_ver = ident[2];
    uint8_t type = (uint8_t)(device >> 8);
    uint8_t hw_major = (uint8_t)(hw_ver >> 8);
    uint8_t sw_major = (uint8_t)(sw_ver >> 8);
    uint16_t detected = (uint16_t)(hw_major * 100U + sw_major);

    ESP_LOGI(TAG, "TEF pre-patch identification device=%04X hw=%04X sw=%04X detected=%u",
             device, hw_ver, sw_ver, detected);

    if ((type == 9 || type == 7) && detected == TEF_VERSION_V102) {
        *version = TEF_VERSION_V102;
        return ESP_OK;
    }
    if ((type == 9 || type == 7) && detected == TEF_VERSION_V205) {
        *version = TEF_VERSION_V205;
        return ESP_OK;
    }

    ESP_LOGE(TAG, "Unsupported TEF patch version from identification: device=%04X detected=%u",
             device, detected);
    return ESP_ERR_NOT_SUPPORTED;
}

// --- Public API: Initialization and power ---

esp_err_t tef6686_init(const tef_config_t *config)
{
    if (!config) {
        return ESP_ERR_INVALID_ARG;
    }

    if (!s_i2c_mutex) {
        s_i2c_mutex = xSemaphoreCreateRecursiveMutex();
        if (!s_i2c_mutex) {
            return ESP_ERR_NO_MEM;
        }
    }
    tef_state_lock_ensure();
    if (!s_state_mutex) {
        return ESP_ERR_NO_MEM;
    }

    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = config->i2c_port,
        .sda_io_num = config->sda_pin,
        .scl_io_num = config->scl_pin,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
    };
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus create failed: %s", esp_err_to_name(err));
        return err;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = TEF6686_I2C_ADDR,
        .scl_speed_hz = config->i2c_freq_hz,
    };
    err = i2c_master_bus_add_device(s_bus, &dev_cfg, &s_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C device add failed: %s", esp_err_to_name(err));
        return err;
    }
#if TEF_I2C_FAST_PATH_ENABLED
    tef_i2c_fast_init(config);
#endif

    vTaskDelay(pdMS_TO_TICKS(50));

    tef_version_t patch_version = config->chip_version;
    if (patch_version == TEF_VERSION_AUTO) {
        err = tef_start_if_boot();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "TEF pre-patch start failed: %s", esp_err_to_name(err));
            return err;
        }

        err = tef_detect_patch_version(&patch_version);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "TEF patch auto-detection failed: %s", esp_err_to_name(err));
            return err;
        }
    }
    if (patch_version != TEF_VERSION_V102 && patch_version != TEF_VERSION_V205) {
        ESP_LOGE(TAG, "Unsupported configured TEF patch version: %d", patch_version);
        return ESP_ERR_INVALID_ARG;
    }

    s_patch_version = patch_version;
    s_xtal_type = config->xtal_type;
    s_polar_mono = false;
    tef_own_filters_gone();
    tef_polar_reset_state();
    s_demod = TEF_DEMOD_WFM;
    s_mute_on_tune = true;
    s_fm_khz_value = 0;
    s_fm_khz_valid = false;
    s_tuned_am = 0;
    s_last_fine_tuned = 0;
    s_station_fine = 0;
    s_fine = 0;
    s_lower_side = false;
    s_cw_narrow = false;
    s_sam_mode = false;
    s_mirrored = false;
    s_sam_side = 0;
    s_ssb_agc_fast = false;
    s_am_nr_enabled = false;
    tef_am_nr_init(&s_am_nr_state);
    tef_cnr_reset(&s_cnr_state);
    s_am_nr_last_us = 0;
    s_ssb_agc_cell_written = false;
    s_am_agc_valid = false;
    s_am_agc_value = 0;
    s_attenuation_db = 0;
    s_am_offset_valid = false;
    s_am_offset_value = 0;
    s_softmute_am_valid = false;
    s_softmute_am_value = false;
    s_muted = false;
    s_volume_db10 = 0;
    s_i2s_output_rate = 0;
    s_specials_value = 0;
    s_original_device_id = 0;
    s_active_device_id = 0;
    s_fmsi_supported = false;
    s_fmsi_unlocked = false;
    s_fmsi_enabled = false;
    s_stereo_level_configured = false;
    s_stereo_level_start = 0;
    s_current_freq_hz = 87500U * 1000U;
    s_iq_active = false;
    s_iq_mode = TEF_IQ_OFF;
    s_iq_offset_hz = 0;
    s_iq_am_filter_choice = 0;
    s_iq_shift = 0;
    s_iq_draft = false;
    s_disc_active = false;
    s_disc_fm_path = false;
    s_disc_fm_bw_khz = 0;
    s_disc_am_filter_choice = 0;
    s_patch_generation = 0;
    s_dsp_ring_iq_last_error = 0;
    tef_dsp_ring_iq_init(&s_dsp_ring_iq);

    err = tef_patch_load_raw(TEF_PATCH_NORMAL, false);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Patch load failed: %s", esp_err_to_name(err));
        return err;
    }

    err = tef_init_clock(config->xtal_type, false);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Clock init failed: %s", esp_err_to_name(err));
        return err;
    }

    err = tef6686_set_power(true);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Power on failed: %s", esp_err_to_name(err));
        return err;
    }

    vTaskDelay(pdMS_TO_TICKS(100));

    err = tef_load_init_tab();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Init table load failed: %s", esp_err_to_name(err));
        return err;
    }

    s_initialized = true;
    s_mpx_hook_armed = false;
    s_deviation_quiet_until_us = 0;

    esp_err_t dev_err = tef6686_deviation_start();
    if (dev_err != ESP_OK) {
        ESP_LOGW(TAG, "Initial FM deviation/MPX hook arm skipped: %s", esp_err_to_name(dev_err));
    }

    uint16_t device, hw_ver, sw_ver;
    if (tef6686_get_identification(&device, &hw_ver, &sw_ver) == ESP_OK) {
        s_active_device_id = device;
        if (s_original_device_id == 0) {
            s_original_device_id = device;
        }
        uint8_t active_lo = (uint8_t)(device & 0xFFU);
        uint8_t orig_lo = (uint8_t)(s_original_device_id & 0xFFU);
        s_fmsi_supported = (active_lo == 0x01U || active_lo == 0x03U);
        s_fmsi_unlocked = s_fmsi_supported && !(orig_lo == 0x01U || orig_lo == 0x03U);
        ESP_LOGI(TAG, "TEF chip=%s (orig=%04X active=%04X) hw=%04X sw=%04X fmsi=%s",
                 tef6686_chip_model_name(s_original_device_id),
                 s_original_device_id, device, hw_ver, sw_ver,
                 s_fmsi_unlocked ? "unlocked" : (s_fmsi_supported ? "native" : "unavailable"));
    }

    ESP_LOGI(TAG, "Initialized (I2C port %d, SDA=%d, SCL=%d, patch V%d)",
             config->i2c_port, config->sda_pin, config->scl_pin, s_patch_version);
    return ESP_OK;
}

const char *tef6686_chip_model_name(uint16_t device_id)
{
    switch (device_id) {
    case 0x090EU: return "TEF6686";
    case 0x0901U: return "TEF6687";
    case 0x0909U: return "TEF6688";
    case 0x0903U: return "TEF6689";
    default:
        if ((device_id >> 8) == 0x07U) {
            return "TEA685x";
        }
        return "unknown";
    }
}

bool tef6686_fmsi_supported(void)
{
    return s_fmsi_supported;
}

bool tef6686_fmsi_unlocked(void)
{
    return s_fmsi_unlocked;
}

tef_version_t tef6686_get_patch_version(void)
{
    return s_patch_version;
}

tef_version_t tef6686_get_chip_version(void)
{
    return s_patch_version;
}

tef_patch_variant_t tef6686_get_patch_variant(void)
{
    return s_patch_variant;
}

static esp_err_t tef_patch_load_raw(tef_patch_variant_t variant, bool fast)
{
    if (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = tef_patch_variant_check((uint16_t)s_patch_version, variant);
    if (err != ESP_OK) {
        return err;
    }

    tef_patch_transport_t transport = {
        .ctx = NULL,
        .write = tef_patch_transport_write,
        .delay_ms = tef_patch_transport_delay,
    };
    tef_i2c_lock();
    err = tef_patch_send((uint16_t)s_patch_version, variant, fast, &transport);
    tef_i2c_unlock();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Patch load failed: version=V%d variant=0x%X fast=%d err=%s",
                 s_patch_version, (unsigned)variant, fast ? 1 : 0, esp_err_to_name(err));
        return err;
    }
    s_patch_variant = variant;
    s_patch_shared = (variant != TEF_PATCH_NORMAL && variant != TEF_PATCH_POLAR);
    s_patch_generation++;
    tef_dsp_ring_iq_init(&s_dsp_ring_iq);
    tef_own_filters_gone();
    tef_polar_reset_state();
    s_mpx_hook_armed = false;
    s_tuned_am = 0;
    s_last_fine_tuned = 0;
    s_station_fine = 0;
    s_fine = 0;
    s_fm_khz_valid = false;
    s_sam_mode = false;
    s_lower_side = false;
    s_mirrored = false;
    tef_am_nr_init(&s_am_nr_state);
    tef_cnr_reset(&s_cnr_state);
    s_am_nr_last_us = 0;
    s_ssb_agc_cell_written = false;
    return ESP_OK;
}

static esp_err_t tef_apply_audio_route(tef_audio_route_mode_t mode, bool normal_muted)
{
    tef_audio_route_plan_t plan;
    tef_audio_route_compute(mode, s_i2s_output_rate, normal_muted, &plan);

    // Always keep analog L/R DAC (signal=128, source=224) enabled. Only configure
    // IIS_SD_1 (signal=33) output source and Set_Dig_IO when s_i2s_output_rate != 0
    // so non-I2S boards (DP-666, PE5PVB, Attaky) never drive absent I2S pins.
    esp_err_t err = ESP_OK;
    if (plan.analog_enabled) {
        err = tef6686_set_output_source(plan.analog_signal, plan.analog_source);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Ensure analog DAC output source failed: %s", esp_err_to_name(err));
        }
    }
    if (plan.i2s_enabled) {
        esp_err_t src_err = tef6686_set_output_source(plan.i2s_signal, plan.i2s_source);
        if (src_err != ESP_OK) {
            ESP_LOGW(TAG, "Ensure IIS_SD_1 output source failed: %s", esp_err_to_name(src_err));
            if (err == ESP_OK) {
                err = src_err;
            }
        }
        esp_err_t i2s_err = tef6686_set_i2s_output(plan.i2s_rate_hz);
        if (i2s_err != ESP_OK) {
            ESP_LOGW(TAG, "Ensure I2S output failed: %s", esp_err_to_name(i2s_err));
            if (err == ESP_OK) {
                err = i2s_err;
            }
        }
    }
    esp_err_t mute_err = tef_send_cmd(MOD_AUDIO, AUDIO_SET_MUTE, 1, plan.chip_mute ? 1 : 0);
    if (mute_err != ESP_OK && err == ESP_OK) {
        err = mute_err;
    }
    return err;
}

static void tef_restore_audio_after_reload(void)
{
    esp_err_t err = tef6686_set_volume_db10(s_volume_db10);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Restore volume failed: %s", esp_err_to_name(err));
    }
    if (s_mpx_mode) {
        err = tef_send_cmd(MOD_FM, RADIO_SET_SPECIALS, 1, s_muted ? 0 : s_specials_value);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Restore specials mode failed: %s", esp_err_to_name(err));
        }
    } else if (s_specials_value != 0) {
        err = tef_send_cmd(MOD_FM, RADIO_SET_SPECIALS, 1, s_specials_value);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Restore specials failed: %s", esp_err_to_name(err));
        }
    }
    err = tef_apply_audio_route(TEF_ROUTE_MODE_AF, s_muted);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Restore dual audio route failed: %s", esp_err_to_name(err));
    }
    if (!s_iq_active && !s_disc_active && s_patch_variant == TEF_PATCH_NORMAL &&
        s_fmsi_enabled && s_fmsi_supported) {
        err = tef_apply_fmsi_hw(true);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Restore FMSI after patch reload failed: %s", esp_err_to_name(err));
        }
    }
    if (!s_iq_active && !s_disc_active) {
        if (s_am_agc_valid) {
            err = tef_send_cmd(MOD_AM, RADIO_SET_RFAGC, 2, (int)(s_am_agc_value * 10), 0);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "Restore AM AGC failed: %s", esp_err_to_name(err));
            }
        }
        if (s_am_offset_valid) {
            err = tef_send_cmd(MOD_AM, RADIO_SET_LEVEL_OFF, 1, (int)(s_am_offset_value * 10));
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "Restore AM offset failed: %s", esp_err_to_name(err));
            }
        }
        if (s_softmute_am_valid) {
            err = tef_send_cmd(MOD_AM, RADIO_SET_SOFTMUTE, 2, s_softmute_am_value ? 1 : 0, 250);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "Restore AM softmute failed: %s", esp_err_to_name(err));
            }
        }
        if (s_attenuation_db != 0U) {
            err = tef_send_antenna_attenuation_locked(s_attenuation_db);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "Restore RF attenuation failed: %s", esp_err_to_name(err));
            }
        }
    }
}

static esp_err_t tef_patch_load_locked(tef_patch_variant_t variant, bool fast)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_iq_active || s_disc_active) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = tef_patch_variant_check((uint16_t)s_patch_version, variant);
    if (err != ESP_OK) {
        return err;
    }

    tef_dsp_ring_iq_stop_locked();

    tef_i2c_lock();
    err = tef_send_cmd(MOD_AUDIO, AUDIO_SET_MUTE, 1, 1);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Patch reload pre-mute failed: %s", esp_err_to_name(err));
        goto out;
    }
    if (s_mpx_mode) {
        err = tef_send_cmd(MOD_FM, RADIO_SET_SPECIALS, 1, 0);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Patch reload pre-mute specials failed: %s", esp_err_to_name(err));
            goto out;
        }
    }

    err = tef_patch_load_raw(variant, fast);
    if (err != ESP_OK) {
        goto out;
    }

    err = tef_init_clock(s_xtal_type, fast);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Patch reload clock init failed: variant=0x%X fast=%d err=%s",
                 (unsigned)variant, fast ? 1 : 0, esp_err_to_name(err));
        goto out;
    }
    err = tef6686_set_power(true);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Patch reload power on failed: variant=0x%X err=%s",
                 (unsigned)variant, esp_err_to_name(err));
        goto out;
    }
    vTaskDelay(pdMS_TO_TICKS(fast ? 10 : 100));
    err = tef_load_init_tab();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Patch reload init table failed: variant=0x%X err=%s",
                 (unsigned)variant, esp_err_to_name(err));
        goto out;
    }
    if (s_patch_shared) {
        err = tef_patch_mode_locked(variant);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Patch mode init failed: variant=0x%X err=%s",
                     (unsigned)variant, esp_err_to_name(err));
            goto out;
        }
    } else {
        tef_send_cmd(MOD_FM, RADIO_TUNE_TO, 2, 1, 10000);
        vTaskDelay(pdMS_TO_TICKS(30));
        if (variant == TEF_PATCH_NORMAL) {
            esp_err_t dev_err = tef_mpx_hook_arm_locked();
            if (dev_err != ESP_OK) {
                ESP_LOGW(TAG, "Post-reload FM deviation/MPX hook failed: %s",
                         esp_err_to_name(dev_err));
            }
        }
    }
    tef_restore_audio_after_reload();
    ESP_LOGI(TAG, "Loaded patch V%d variant=0x%X fast=%d",
             s_patch_version, (unsigned)variant, fast ? 1 : 0);
out:
    tef_i2c_unlock();
    return err;
}

esp_err_t tef6686_patch_load(tef_patch_variant_t variant, bool fast)
{
    tef_state_lock();
    esp_err_t err = tef_patch_load_locked(variant, fast);
    tef_state_unlock();
    return err;
}

static esp_err_t tef_patch_mode_locked(tef_patch_variant_t variant)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_iq_active || s_disc_active) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = tef_patch_variant_check((uint16_t)s_patch_version, variant);
    if (err != ESP_OK) {
        return err;
    }
    if ((variant & TEF_PATCH_POLAR) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_patch_shared) {
        return ESP_ERR_INVALID_STATE;
    }
    if ((s_patch_variant & TEF_PATCH_AIR) != (variant & TEF_PATCH_AIR)) {
        return ESP_ERR_INVALID_ARG;
    }
    tef_dsp_ring_iq_stop_locked();

    const bool v102 = (s_patch_version == TEF_VERSION_V102);
    const uint16_t off = v102 ? 0x3FFF : 0xDFFF;
    const uint16_t detector = v102 ? 0x421D : 0x824D;
    const uint16_t gain = v102 ? 0x421B : 0x824B;
    const uint16_t half = v102 ? 0x668E : 0xB083;
    const bool ssb = (variant & TEF_PATCH_SSB) != 0;
    const bool nfm = (variant & TEF_PATCH_NFM) != 0;
    const bool air = (variant & TEF_PATCH_AIR) != 0;
    const uint16_t entries[5][2] = {
        {(uint16_t)(v102 ? 29 : 47), off},
        {(uint16_t)(v102 ? 36 : 48), nfm ? detector : off},
        {(uint16_t)(v102 ? 33 : 46), ssb ? gain : off},
        {(uint16_t)(v102 ? 29 : 47), ssb ? detector : off},
        {(uint16_t)(v102 ? 61 : 27), ssb ? half : off},
    };

    if (ssb) {
        for (int i = 0; i < 4; i++) {
            err = tef_write_memory_now((uint16_t)((v102 ? 0x07F0 : 0x17BC) + i), 0);
            if (err != ESP_OK) {
                return err;
            }
        }
    }
    const int count = air ? 4 : 5;
    for (int i = 0; i < count; i++) {
        err = tef_write_memory_now((uint16_t)(0x0EA0 + entries[i][0]), entries[i][1]);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Patch mode write failed: entry=%d addr=0x%04X err=%s",
                     i, 0x0EA0 + entries[i][0], esp_err_to_name(err));
            return err;
        }
    }

    if (ssb && s_patch_version == TEF_VERSION_V205) {
        err = tef_write_memory_now(0x17C5, s_ssb_agc_fast ? 2000 : 24000);
        if (err != ESP_OK) {
            return err;
        }
    }

    s_patch_variant = variant;
    s_tuned_am = 0;
    return ESP_OK;
}

esp_err_t tef6686_patch_mode(tef_patch_variant_t variant)
{
    tef_state_lock();
    esp_err_t err = tef_patch_mode_locked(variant);
    tef_state_unlock();
    return err;
}

static esp_err_t tef_use_patch(tef_patch_variant_t variant, bool fm)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_patch_variant == variant && !(fm && s_patch_shared)) {
        return ESP_OK;
    }
    // DSP Ring IQ patch layers differ between AM/NFM (V102) and AM/SSB (V205), so
    // never fast-switch across those bits via tef6686_patch_mode().
    const tef_patch_variant_t live_bits =
        (tef_patch_variant_t)(TEF_PATCH_LIVE | TEF_PATCH_LIVE_AUDIO);
    const bool live_layout_change =
        (((s_patch_variant | variant) & live_bits) != 0) &&
        (((s_patch_variant ^ variant) & (live_bits | TEF_PATCH_SSB | TEF_PATCH_NFM)) != 0);
    if (!live_layout_change && s_patch_shared && !fm &&
        (s_patch_variant & TEF_PATCH_AIR) == (variant & TEF_PATCH_AIR)) {
        esp_err_t err = tef_patch_mode_locked(variant);
        if (err != ESP_OK) {
            return err;
        }
        if ((variant & TEF_PATCH_SSB) == 0) {
            tef_send_cmd(MOD_AM, RADIO_SET_HC_MIN, 2, 0, 7000);
        }
        s_tuned_am = 0;
        return ESP_OK;
    }
    esp_err_t err = tef_patch_load_locked(variant, true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Fast patch load failed (variant=0x%X), retrying: %s",
                 (unsigned)variant, esp_err_to_name(err));
        err = tef_patch_load_locked(variant, false);
    }
    return err;
}

// --- DSP data-memory access ---

esp_err_t tef6686_write_memory(uint16_t addr, uint16_t value)
{
    uint8_t cmd[9] = {
        0xFA, 0x02, 0x01, 0x00, 0x00,
        (uint8_t)(addr >> 8), (uint8_t)(addr & 0xFF),
        (uint8_t)(value >> 8), (uint8_t)(value & 0xFF),
    };
    tef_i2c_lock();
    esp_err_t err = i2c_master_transmit(s_dev, cmd, sizeof(cmd), pdMS_TO_TICKS(100));
    if (err == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    tef_i2c_unlock();
    return err;
}

esp_err_t tef6686_read_memory(uint16_t addr, uint16_t *value)
{
    if (!value) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t cmd[7] = {
        0xFA, 0x82, 0x01, 0x00, 0x00,
        (uint8_t)(addr >> 8), (uint8_t)(addr & 0xFF),
    };
    uint8_t answer[2] = {0};

    tef_i2c_lock();
    esp_err_t err = i2c_master_transmit(s_dev, cmd, sizeof(cmd), pdMS_TO_TICKS(100));
    if (err == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(2));
        err = i2c_master_receive(s_dev, answer, sizeof(answer), pdMS_TO_TICKS(100));
    }
    tef_i2c_unlock();
    if (err != ESP_OK) {
        return err;
    }
    *value = (uint16_t)((answer[0] << 8) | answer[1]);
    return ESP_OK;
}

esp_err_t tef6686_read_memory_now(uint16_t addr, uint16_t *value)
{
    if (!value) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t cmd[7] = {
        0xFA, 0x82, 0x01, 0x00, 0x00,
        (uint8_t)(addr >> 8), (uint8_t)(addr & 0xFF),
    };
    uint8_t answer[2] = {0};

    tef_i2c_lock();
    esp_err_t err = i2c_master_transmit(s_dev, cmd, sizeof(cmd), pdMS_TO_TICKS(100));
    if (err == ESP_OK) {
        err = i2c_master_receive(s_dev, answer, sizeof(answer), pdMS_TO_TICKS(100));
    }
    tef_i2c_unlock();
    if (err != ESP_OK) {
        return err;
    }
    *value = (uint16_t)((answer[0] << 8) | answer[1]);
    return ESP_OK;
}

esp_err_t tef6686_read_memory_block4(uint16_t addr, uint16_t *values)
{
    if (!values) {
        return ESP_ERR_INVALID_ARG;
    }

    const uint8_t sub = (s_patch_version == TEF_VERSION_V102) ? 0x10 : 0x00;
    uint8_t cmd[7] = {
        0xFA, 0x81, 0x01, 0x00, sub,
        (uint8_t)(addr >> 8), (uint8_t)(addr & 0xFF),
    };
    uint8_t answer[8] = {0};

    tef_i2c_lock();
    esp_err_t err = i2c_master_transmit(s_dev, cmd, sizeof(cmd), pdMS_TO_TICKS(100));
    if (err == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(2));
        err = i2c_master_receive(s_dev, answer, sizeof(answer), pdMS_TO_TICKS(100));
    }
    tef_i2c_unlock();
    if (err != ESP_OK) {
        return err;
    }
    for (int i = 0; i < 4; i++) {
        values[i] = (uint16_t)((answer[i * 2] << 8) | answer[i * 2 + 1]);
    }
    return ESP_OK;
}

esp_err_t tef6686_set_power(bool on)
{
    if (!on) {
        // Park the demodulator at 10 MHz on power off
        tef_send_cmd(MOD_FM, RADIO_TUNE_TO, 2, 1, 10000);
    }

    // TEF APPL operation mode uses 0 for run and 1 for standby.
    return tef_send_cmd(MOD_APPL, APPL_SET_OP_MODE, 1, on ? 0 : 1);
}

esp_err_t tef6686_get_op_status(uint8_t *bootstatus)
{
    if (!bootstatus) return ESP_ERR_INVALID_ARG;
    uint16_t data[1] = {0};
    esp_err_t err = tef_read_cmd(MOD_APPL, APPL_GET_OP_STATUS, data, 1);
    if (err != ESP_OK) return err;
    *bootstatus = (uint8_t)data[0];
    return ESP_OK;
}

// --- Public API: Tuning ---

static esp_err_t tef_set_fm_khz_internal(uint8_t khz, bool force);

static bool tef_dsp_ring_iq_armed_on_current_patch(void)
{
    return s_dsp_ring_iq.armed && s_dsp_ring_iq.generation == s_patch_generation;
}

esp_err_t tef6686_tune_fm(uint32_t freq_khz)
{
    tef_state_lock();
    esp_err_t err = ESP_OK;
    if (!s_initialized || s_iq_active || s_disc_active) {
        err = ESP_ERR_INVALID_STATE;
        goto out;
    }
    if (s_patch_shared ||
        (s_patch_variant & (TEF_PATCH_LIVE | TEF_PATCH_LIVE_AUDIO)) != 0) {
        tef_patch_variant_t target = (s_patch_variant & TEF_PATCH_POLAR) ? TEF_PATCH_POLAR : TEF_PATCH_NORMAL;
        err = tef_use_patch(target, true);
        if (err != ESP_OK) {
            goto out;
        }
    }
    uint8_t fine_khz = (uint8_t)(freq_khz % 10U);
    if ((s_fm_khz_valid && s_fm_khz_value != fine_khz) || fine_khz != 0U) {
        err = tef_set_fm_khz_internal(fine_khz, false);
        if (err != ESP_OK) {
            goto out;
        }
    }
    if (!s_mute_on_tune) {
        err = tef_apply_tune_mute(true);
        if (err != ESP_OK) {
            goto out;
        }
    }
    uint16_t tef_freq = (uint16_t)(freq_khz / 10U);
    uint16_t tune_mode = (s_current_band == TEF_BAND_FM) ? 4 : 1;
    err = tef_send_cmd(MOD_FM, RADIO_TUNE_TO, 2, tune_mode, tef_freq);
    if (err == ESP_OK) {
        s_current_band = TEF_BAND_FM;
        s_current_freq = freq_khz;
        s_current_freq_hz = freq_khz * 1000U;
        s_tuned_am = 0;
        s_sam_mode = false;
        s_lower_side = false;
        s_mirrored = false;
        s_deviation_quiet_until_us = esp_timer_get_time() + 150000LL;
        tef_cnr_reset(&s_cnr_state);
    }
out:
    tef_state_unlock();
    return err;
}

esp_err_t tef6686_tune_am(uint32_t freq_khz)
{
    tef_state_lock();
    esp_err_t err = ESP_OK;
    if (!s_initialized || s_iq_active || s_disc_active) {
        err = ESP_ERR_INVALID_STATE;
        goto out;
    }
    if ((s_patch_variant & (TEF_PATCH_LIVE | TEF_PATCH_LIVE_AUDIO)) != 0 ||
        s_patch_variant != TEF_PATCH_NORMAL) {
        err = tef_use_patch(TEF_PATCH_NORMAL, false);
        if (err != ESP_OK) {
            goto out;
        }
    }
    if (!s_mute_on_tune) {
        err = tef_apply_tune_mute(false);
        if (err != ESP_OK) {
            goto out;
        }
    }
    err = tef_send_cmd(MOD_AM, RADIO_TUNE_TO, 2, 1, (uint16_t)freq_khz);
    if (err == ESP_OK) {
        s_current_band = tef_infer_am_band(freq_khz);
        s_current_freq = freq_khz;
        s_current_freq_hz = freq_khz * 1000U;
        s_tuned_am = (uint16_t)freq_khz;
        s_sam_mode = false;
        s_lower_side = false;
        s_mirrored = false;
        tef_cnr_reset(&s_cnr_state);
    }
out:
    tef_state_unlock();
    return err;
}

esp_err_t tef6686_set_band(tef_band_t band)
{
    if (band < TEF_BAND_FM || band > TEF_BAND_AIR) {
        return ESP_ERR_INVALID_ARG;
    }
    s_current_band = band;
    return ESP_OK;
}

// --- Extended modes and tuning ---

static esp_err_t tef_apply_tune_mute(bool fm)
{
    if (s_mute_on_tune) {
        return ESP_OK;
    }
    const bool v102 = (s_patch_version == TEF_VERSION_V102);
    uint16_t open = 0;
    esp_err_t err = tef6686_read_memory_now(v102 ? 0x0754 : 0x18A0, &open);
    if (err != ESP_OK) {
        return err;
    }
    uint16_t fade = (open == 0x7FFF) ? (uint16_t)-807 : 807;
    err = tef_write_memory_now(v102 ? 0x0750 : 0x189E, fade);
    if (err != ESP_OK) {
        return err;
    }
    if (fm) {
        return tef_write_memory_now(v102 ? 0x0C19 : 0x1C9E, v102 ? 2 : 0x63FC);
    }
    return tef_write_memory_now(v102 ? 0x0506 : 0x051F, 3000);
}

static esp_err_t tef_tune_to_am_common(uint16_t freq)
{
    esp_err_t err = tef_apply_tune_mute(false);
    if (err != ESP_OK) {
        return err;
    }
    err = tef_send_cmd(MOD_AM, RADIO_TUNE_TO, 2, 1, freq);
    if (err == ESP_OK) {
        s_tuned_am = freq;
        tef_cnr_reset(&s_cnr_state);
    }
    return err;
}

// Tune_To with mode 5, which the shared SSB/NFM patch adds.
static esp_err_t tef_set_shift(int value)
{
    return tef_send_cmd(MOD_AM, RADIO_TUNE_TO, 2, 5, (uint16_t)(16384 + value));
}

static esp_err_t tef_set_fm_khz_internal(uint8_t khz, bool force)
{
    if (!force && s_fm_khz_valid && s_fm_khz_value == khz) {
        return ESP_OK;
    }
    uint16_t cell = (s_patch_version == TEF_VERSION_V102) ? 0x1D8E : 0x1D03;
    esp_err_t err = tef_write_memory_now(cell, khz);
    if (err == ESP_OK) {
        s_fm_khz_value = khz;
        s_fm_khz_valid = true;
    }
    return err;
}

static esp_err_t tef_tune_fm_common(uint32_t freq_khz)
{
    esp_err_t err = tef_set_fm_khz_internal((uint8_t)(freq_khz % 10U), false);
    if (err != ESP_OK) {
        return err;
    }
    err = tef_apply_tune_mute(true);
    if (err != ESP_OK) {
        return err;
    }
    uint16_t tef_freq = (uint16_t)(freq_khz / 10U);
    err = tef_send_cmd(MOD_FM, RADIO_TUNE_TO, 2, 1, tef_freq);
    if (err == ESP_OK) {
        s_deviation_quiet_until_us = esp_timer_get_time() + 150000LL;
        tef_cnr_reset(&s_cnr_state);
    }
    return err;
}

// Air band AM encoding: 5 kHz step count plus X[17BA]/X[07FA] in 100 Hz.
static esp_err_t tef_tune_air_am(uint32_t freq_hz)
{
    uint32_t frequency_khz = freq_hz / 1000U;
    uint32_t part = frequency_khz % 25U;
    uint32_t sub_hz = freq_hz % 1000U;
    uint32_t rest;
    uint8_t fine = 0;
    if (sub_hz == 0) {
        rest = (part == 8U) ? 83U : (part == 17U) ? 167U : part * 10U;
    } else {
        uint32_t tens = sub_hz / 10U;
        rest = part * 10U + tens / 10U;
        fine = (uint8_t)((tens / 10U) * 10U);
    }
    unsigned long total = (unsigned long)(frequency_khz - part) * 10UL + rest;
    uint16_t cell = (s_patch_version == TEF_VERSION_V102) ? 0x07FA : 0x17BA;
    esp_err_t err = tef_write_memory_now(cell, (uint16_t)(total % 100UL));
    if (err != ESP_OK) {
        return err;
    }
    s_fine = fine;
    return tef_tune_to_am_common((uint16_t)(total / 100UL));
}

static esp_err_t tef_set_freq_fine(unsigned int frequency_khz, uint8_t hundredths,
                                   tef_demod_t demod, bool air, int32_t cw_pitch_hz,
                                   bool cw_reverse, int32_t rtty_shift_hz,
                                   bool preserve_live_patch)
{
    const bool is_nfm = (demod == TEF_DEMOD_NFM);
    tef_patch_variant_t variant = (air ? TEF_PATCH_AIR : TEF_PATCH_NORMAL) |
                                  (is_nfm ? TEF_PATCH_NFM : TEF_PATCH_SSB);
    if (preserve_live_patch || tef_dsp_ring_iq_armed_on_current_patch()) {
        const tef_patch_variant_t live_bits =
            (tef_patch_variant_t)(TEF_PATCH_LIVE | TEF_PATCH_LIVE_AUDIO);
        const tef_patch_variant_t current_live = s_patch_variant & live_bits;
        if (current_live != 0 && ((s_patch_variant & ~live_bits) == variant)) {
            variant |= current_live;
        }
    }
    esp_err_t err = tef_use_patch(variant, false);
    if (err != ESP_OK) {
        return err;
    }

    const int32_t pitch = (cw_pitch_hz > 0) ? cw_pitch_hz : TEF_DEFAULT_CW_PITCH_HZ;
    const int32_t rtty_shift = (rtty_shift_hz > 0) ? rtty_shift_hz : TEF_DEFAULT_RTTY_SHIFT_HZ;
    uint8_t mode = (uint8_t)demod;

    s_fine = hundredths;
    s_station_fine = frequency_khz;
    long half = air ? 0 : 500;
    long station = (long)frequency_khz * 1000L + (long)hundredths * 10L;
    if (mode == TEF_DEMOD_CW || mode == TEF_DEMOD_RTTY || mode == TEF_DEMOD_PSK) {
        long tone = (mode == TEF_DEMOD_CW) ? pitch :
                    (mode == TEF_DEMOD_PSK) ? TEF_PSK_TONE_HZ :
                    TEF_RTTY_CENTER_HZ + rtty_shift / 2;
        bool lower = (mode == TEF_DEMOD_CW) && cw_reverse;
        station += lower ? tone : -tone;
        mode = lower ? TEF_DEMOD_LSB : TEF_DEMOD_USB;
    }
    s_lower_side = (mode == TEF_DEMOD_LSB);
    s_sam_mode = (mode == TEF_DEMOD_SAM);

    if (s_patch_version == TEF_VERSION_V102 || s_patch_version == TEF_VERSION_V205) {
        err = tef_write_memory_now(
            s_patch_version == TEF_VERSION_V102 ? 0x0803 : 0x17C7, s_sam_mode ? 1 : 0);
        if (err != ESP_OK) {
            return err;
        }
        if (s_sam_mode) {
            uint16_t tone = tef_tone_cell_value();
            err = tef_write_memory_now((uint16_t)(tone - 1), 0);
            if (err != ESP_OK) {
                return err;
            }
            err = tef_write_memory_now((uint16_t)(tone - 2), 0);
            if (err != ESP_OK) {
                return err;
            }
            err = tef6686_set_cw_narrow(false);
            if (err != ESP_OK) {
                return err;
            }
        }
    }

    long tuned = station;
    if (mode == TEF_DEMOD_SAM) {
        long side = (s_sam_side == 1) ? TEF_SAM_OFFSET_HZ :
                    (s_sam_side == 2) ? -TEF_SAM_OFFSET_HZ : 0;
        tuned = (station + side - half + 500) / 1000 * 1000;
    } else if (mode == TEF_DEMOD_USB) {
        tuned = (station + 3000 - half) / 1000 * 1000;
    } else if (mode == TEF_DEMOD_LSB) {
        tuned = (station - 3000 - half + 999) / 1000 * 1000;
    }
    if (!air) {
        if (tuned < 5000L) {
            tuned = 5000L;
        } else if (tuned > (long)TEF_FREQ_AM_MAX_HZ) {
            tuned = (long)TEF_FREQ_AM_MAX_HZ;
        }
    }
    long shift = tuned + half - station;
    if (s_tuned_am == 0 && mode != TEF_DEMOD_NFM) {
        err = tef_write_memory_now(
            s_patch_version == TEF_VERSION_V102 ? 0x07F3 : 0x17BF, 0);
        if (err != ESP_OK) {
            return err;
        }
    }
    s_mirrored = air || tuned >= TEF_RF_SPLIT_HZ;
    if (s_mirrored) {
        shift = -shift;
    }
    shift = shift * 65536L / TEF_SAMPLE_RATE;

    if (s_tuned_am == 0 || tuned != s_last_fine_tuned ||
        s_tuned_am != (air ? tuned / 10000 : tuned / 1000)) {
        if (air) {
            err = tef_set_shift((int)((tuned % 10000) / 100));
            if (err != ESP_OK) {
                return err;
            }
        }
        err = tef_set_shift((int)shift);
        if (err != ESP_OK) {
            return err;
        }
        err = tef_tune_to_am_common((uint16_t)(air ? tuned / 10000 : tuned / 1000));
        if (err != ESP_OK) {
            return err;
        }
        s_last_fine_tuned = tuned;
    } else {
        err = tef_set_shift((int)shift);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

esp_err_t tef6686_set_demod(tef_demod_t demod)
{
    if (demod < TEF_DEMOD_WFM || demod > TEF_DEMOD_NFM) {
        return ESP_ERR_INVALID_ARG;
    }
    s_demod = demod;
    return ESP_OK;
}

tef_demod_t tef6686_get_demod(void)
{
    return s_demod;
}

static esp_err_t tef_tune_hz_locked(uint32_t freq_hz, tef_demod_t demod,
                                    int32_t cw_pitch_hz, bool cw_reverse,
                                    int32_t rtty_shift_hz, bool preserve_live_patch)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_iq_active || s_disc_active) {
        return ESP_ERR_INVALID_STATE;
    }
    if (demod < TEF_DEMOD_WFM || demod > TEF_DEMOD_NFM) {
        ESP_LOGE(TAG, "Invalid demodulator: %d", (int)demod);
        return ESP_ERR_INVALID_ARG;
    }

    if (demod == TEF_DEMOD_WFM) {
        if (freq_hz < TEF_FREQ_FM_MIN_HZ || freq_hz > TEF_FREQ_FM_MAX_HZ ||
            (freq_hz % 1000U) != 0) {
            ESP_LOGE(TAG, "WFM frequency out of range or not 1 kHz aligned: %" PRIu32,
                     freq_hz);
            return ESP_ERR_INVALID_ARG;
        }
        uint32_t freq_khz = freq_hz / 1000U;
        bool keep_polar = (s_patch_variant & TEF_PATCH_POLAR) != 0;
        esp_err_t err = tef_use_patch(keep_polar ? TEF_PATCH_POLAR : TEF_PATCH_NORMAL, true);
        if (err != ESP_OK) {
            return err;
        }
        err = tef_tune_fm_common(freq_khz);
        if (err != ESP_OK) {
            return err;
        }
        s_current_freq = freq_khz;
        if (freq_khz >= TEF_FREQ_OIRT_MIN_KHZ && freq_khz <= TEF_FREQ_OIRT_MAX_KHZ) {
            s_current_band = TEF_BAND_OIRT;
        } else {
            s_current_band = TEF_BAND_FM;
        }
        s_tuned_am = 0;
        s_sam_mode = false;
        s_lower_side = false;
        s_mirrored = false;
        s_current_freq_hz = freq_hz;
        s_demod = demod;
        return ESP_OK;
    }

    if (freq_hz >= TEF_FREQ_AIR_MIN_HZ && freq_hz <= TEF_FREQ_AIR_MAX_HZ) {
        if (demod == TEF_DEMOD_AM) {
            tef_patch_variant_t air_var = TEF_PATCH_AIR;
            const tef_patch_variant_t live_bits =
                (tef_patch_variant_t)(TEF_PATCH_LIVE | TEF_PATCH_LIVE_AUDIO);
            if ((preserve_live_patch || tef_dsp_ring_iq_armed_on_current_patch()) &&
                (s_patch_variant & ~live_bits) == TEF_PATCH_AIR &&
                (s_patch_variant & live_bits) != 0) {
                air_var |= s_patch_variant & live_bits;
            }
            esp_err_t err = tef_use_patch(air_var, false);
            if (err != ESP_OK) {
                return err;
            }
            err = tef_tune_air_am(freq_hz);
            if (err != ESP_OK) {
                return err;
            }
            s_current_band = TEF_BAND_AIR;
            s_current_freq = freq_hz / 1000U;
            s_current_freq_hz = freq_hz;
            s_demod = demod;
            s_sam_mode = false;
            s_lower_side = false;
            return ESP_OK;
        }
        uint32_t freq_khz = freq_hz / 1000U;
        uint8_t hundredths = (uint8_t)((freq_hz % 1000U) / 10U);
        if (demod == TEF_DEMOD_NFM) {
            if (hundredths == 0 && (freq_khz % 25U) == 12U) {
                hundredths = 50;
            }
            esp_err_t err = tef_set_freq_fine((unsigned int)freq_khz, hundredths,
                                              TEF_DEMOD_NFM, true,
                                              cw_pitch_hz, cw_reverse, rtty_shift_hz,
                                              preserve_live_patch);
            if (err != ESP_OK) {
                return err;
            }
        } else {
            if ((freq_hz % 10U) != 0) {
                return ESP_ERR_INVALID_ARG;
            }
            esp_err_t err = tef_set_freq_fine((unsigned int)freq_khz, hundredths,
                                              demod, true,
                                              cw_pitch_hz, cw_reverse, rtty_shift_hz,
                                              preserve_live_patch);
            if (err != ESP_OK) {
                return err;
            }
        }
        s_current_band = TEF_BAND_AIR;
        s_current_freq = freq_khz;
        s_current_freq_hz = freq_hz;
        s_demod = demod;
        s_last_cw_pitch_hz = cw_pitch_hz;
        s_last_cw_reverse = cw_reverse;
        s_last_rtty_shift_hz = rtty_shift_hz;
        return ESP_OK;
    }

    if (freq_hz < TEF_FREQ_AM_MIN_HZ || freq_hz > TEF_FREQ_AM_MAX_HZ) {
        ESP_LOGE(TAG, "Frequency out of supported AM/AIR ranges: %" PRIu32, freq_hz);
        return ESP_ERR_INVALID_ARG;
    }
    uint32_t freq_khz = freq_hz / 1000U;
    if (demod == TEF_DEMOD_AM) {
        if ((freq_hz % 1000U) != 0) {
            return ESP_ERR_INVALID_ARG;
        }
        tef_patch_variant_t am_var = TEF_PATCH_NORMAL;
        const tef_patch_variant_t live_bits =
            (tef_patch_variant_t)(TEF_PATCH_LIVE | TEF_PATCH_LIVE_AUDIO);
        if ((preserve_live_patch || tef_dsp_ring_iq_armed_on_current_patch()) &&
            (s_patch_variant & ~live_bits) == TEF_PATCH_NORMAL &&
            (s_patch_variant & live_bits) != 0) {
            am_var |= s_patch_variant & live_bits;
        }
        esp_err_t err = tef_use_patch(am_var, false);
        if (err != ESP_OK) {
            return err;
        }
        err = tef_tune_to_am_common((uint16_t)freq_khz);
        if (err != ESP_OK) {
            return err;
        }
        s_current_band = tef_infer_am_band(freq_khz);
        s_current_freq = freq_khz;
        s_current_freq_hz = freq_hz;
        s_demod = demod;
        s_sam_mode = false;
        s_lower_side = false;
        s_mirrored = false;
        return ESP_OK;
    }

    if ((freq_hz % 10U) != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t hundredths = (uint8_t)((freq_hz % 1000U) / 10U);
    esp_err_t err = tef_set_freq_fine((unsigned int)freq_khz, hundredths, demod, false,
                                      cw_pitch_hz, cw_reverse, rtty_shift_hz,
                                      preserve_live_patch);
    if (err != ESP_OK) {
        return err;
    }
    s_current_band = tef_infer_am_band(freq_khz);
    s_current_freq = freq_khz;
    s_current_freq_hz = freq_hz;
    s_demod = demod;
    s_last_cw_pitch_hz = cw_pitch_hz;
    s_last_cw_reverse = cw_reverse;
    s_last_rtty_shift_hz = rtty_shift_hz;
    return ESP_OK;
}

esp_err_t tef6686_tune_hz(uint32_t freq_hz, tef_demod_t demod,
                          int32_t cw_pitch_hz, bool cw_reverse,
                          int32_t rtty_shift_hz)
{
    tef_state_lock();
    esp_err_t err = tef_tune_hz_locked(freq_hz, demod, cw_pitch_hz, cw_reverse, rtty_shift_hz, false);
    tef_state_unlock();
    return err;
}

esp_err_t tef6686_set_fm_khz_offset(uint8_t khz)
{
    if (khz > 9) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_iq_active || s_disc_active) {
        return ESP_ERR_INVALID_STATE;
    }
    return tef_set_fm_khz_internal(khz, true);
}

esp_err_t tef6686_set_mute_while_tuning(bool mute_on_tune)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    bool was = s_mute_on_tune;
    s_mute_on_tune = mute_on_tune;
    if (mute_on_tune && !was) {
        // Restore the normal fade speed (upstream stock value) when leaving
        // the no-mute tuning mode.
        uint16_t cell = (s_patch_version == TEF_VERSION_V102) ? 0x0750 : 0x189E;
        return tef_write_memory_now(cell, 81);
    }
    return ESP_OK;
}

esp_err_t tef6686_sam_follow_carrier(void)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (!s_sam_mode && (s_patch_variant & TEF_PATCH_SSB) == 0) {
        return ESP_OK;
    }
    const uint16_t tone = tef_tone_cell_value();
    const uint16_t shift_cell = (s_patch_version == TEF_VERSION_V102) ? 0x07F9 : 0x17B9;
    uint16_t re1 = 0, im1 = 0, re2 = 0, im2 = 0, shift = 0;

    int64_t t1 = esp_timer_get_time();
    esp_err_t err = tef6686_read_memory_now(tone, &re1);
    if (err == ESP_OK) {
        err = tef6686_read_memory_now((uint16_t)(tone + 1), &im1);
    }
    int64_t t2 = esp_timer_get_time();
    if (err == ESP_OK) {
        err = tef6686_read_memory_now(tone, &re2);
    }
    if (err == ESP_OK) {
        err = tef6686_read_memory_now((uint16_t)(tone + 1), &im2);
    }
    if (err == ESP_OK) {
        err = tef6686_read_memory_now(shift_cell, &shift);
    }
    if (err != ESP_OK) {
        return err;
    }
    if (t2 <= t1) {
        return ESP_ERR_INVALID_STATE;
    }
    float x = (float)(int16_t)re2;
    float y = (float)(int16_t)im2;
    if (x * x + y * y < 500.0f * 500.0f) {
        return ESP_OK;
    }
    float angle = atan2f(y, x);
    float prev = atan2f((float)(int16_t)im1, (float)(int16_t)re1);
    float hz = remainderf(angle - prev, 2.0f * TEF_PI_F) / (2.0f * TEF_PI_F) *
               1e6f / (float)(t2 - t1);
    int trim = (fabsf(hz) > 15.0f) ? -(int)lroundf(hz * 1.614f * 0.7f)
                                   : -(int)lroundf(angle * TEF_SAM_FOLLOW);
    if (trim < -400) {
        trim = -400;
    } else if (trim > 400) {
        trim = 400;
    }
    if (trim != 0) {
        err = tef_write_memory_now(shift_cell, (uint16_t)(shift + trim));
    }
    return err;
}

esp_err_t tef6686_set_sam_sideband(uint8_t side)
{
    if (side > 2) {
        return ESP_ERR_INVALID_ARG;
    }
    s_sam_side = side;
    return ESP_OK;
}

esp_err_t tef6686_set_ssb_agc_fast(bool fast)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    s_ssb_agc_fast = fast;
    if (s_patch_version == TEF_VERSION_V205 && (s_patch_variant & TEF_PATCH_SSB)) {
        esp_err_t err = tef_write_memory_now(0x17C5, fast ? 2000 : 24000);
        if (err != ESP_OK) {
            return err;
        }
    }
    return ESP_OK;
}

esp_err_t tef6686_set_tone_step(int hz)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if ((s_patch_variant & TEF_PATCH_SSB) == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    uint16_t oscillator = 0;
    esp_err_t err = tef6686_read_memory_now(
        s_patch_version == TEF_VERSION_V102 ? 0x0CDC : 0x0D75, &oscillator);
    if (err != ESP_OK) {
        return err;
    }
    long step = (long)hz * 65536L / (oscillator == 1 ? 42187 : 40625);
    if (s_mirrored != s_lower_side) {
        step = -step;
    }
    const uint16_t tone = tef_tone_cell_value();
    err = tef_write_memory_now((uint16_t)(tone - 1), (uint16_t)step);
    if (err != ESP_OK) {
        return err;
    }
    return tef_write_memory_now(
        s_patch_version == TEF_VERSION_V102 ? 0x0802 : 0x17C6, s_cw_narrow ? 1 : 0);
}

bool tef6686_is_tone_mirrored(void)
{
    return s_mirrored != s_lower_side;
}

esp_err_t tef6686_set_cw_narrow(bool on)
{
    s_cw_narrow = on;
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if ((s_patch_variant & TEF_PATCH_SSB) == 0) {
        return ESP_OK;
    }
    return tef_write_memory_now(
        s_patch_version == TEF_VERSION_V102 ? 0x0802 : 0x17C6, on ? 1 : 0);
}

esp_err_t tef6686_get_tone_cell(uint16_t *addr)
{
    if (!addr) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized ||
        (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205)) {
        return ESP_ERR_INVALID_STATE;
    }
    *addr = tef_tone_cell_value();
    return ESP_OK;
}

esp_err_t tef6686_lf_time_enter(uint32_t freq_hz)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (freq_hz < TEF_FREQ_AM_MIN_HZ || freq_hz > 143000UL ||
        (freq_hz % 10U) != 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    tef_state_lock();
    if (s_iq_active || s_disc_active) {
        tef_state_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    // 授时频点不是整 kHz：必须走 SSB/USB 的 SetFreqFine 10 Hz 精调路径，
    // 绝不能在纯 AM 模式下直接调用 1 kHz 对齐的 Tune_To。
    // USB 通带在 0 Hz 附近有高通滚降：调谐到载波下方 700 Hz，让目标载波
    // 落在音频通带最平坦的 700 Hz 中心（与 PE5PVB cw.cpp 黄金工作点一致）。
    uint32_t tune_hz = freq_hz > 700U ? freq_hz - 700U : TEF_FREQ_AM_MIN_HZ;
    if (tune_hz < TEF_FREQ_AM_MIN_HZ) {
        tune_hz = TEF_FREQ_AM_MIN_HZ;
    }
    esp_err_t err = tef6686_tune_hz(tune_hz, TEF_DEMOD_USB, 0, false, 0);
    if (err == ESP_OK) {
        // tone_step=700 Hz 把约 200 Hz 窄带滤波器对准 700 Hz 音频中心。
        err = tef6686_set_tone_step(700);
    }
    if (err == ESP_OK) {
        err = tef6686_set_cw_narrow(false);
    }
    tef_state_unlock();
    return err;
}

esp_err_t tef6686_lf_time_read(float *envelope, uint8_t *source)
{
    if (!envelope || !source) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    tef_state_lock();
    tef_patch_variant_t variant = s_patch_variant;
    tef_version_t version = s_patch_version;
    tef_state_unlock();

    if ((variant & TEF_PATCH_SSB) != 0 &&
        (version == TEF_VERSION_V102 || version == TEF_VERSION_V205)) {
        uint16_t tone = tef_tone_cell_value();
        uint16_t re = 0;
        uint16_t im = 0;
        esp_err_t err = tef6686_read_memory_now(tone, &re);
        if (err == ESP_OK) {
            err = tef6686_read_memory_now((uint16_t)(tone + 1U), &im);
        }
        if (err == ESP_OK) {
            float x = (float)(int16_t)re;
            float y = (float)(int16_t)im;
            *envelope = sqrtf(x * x + y * y);
            *source = 0U;
            return ESP_OK;
        }
    }

    // 回退 1：AM 检测器瞬时幅度单元。
    uint16_t amp_cell = (version == TEF_VERSION_V102) ? 0x051AU : 0x0533U;
    uint16_t amp = 0;
    if (tef6686_read_memory_now(amp_cell, &amp) == ESP_OK) {
        *envelope = fabsf((float)(int16_t)amp);
        *source = 1U;
        return ESP_OK;
    }

    // 回退 2：Get_Quality_Status 电平。
    tef_quality_t quality = {0};
    esp_err_t qerr = tef6686_get_quality_am(&quality);
    if (qerr == ESP_OK) {
        float level = (float)quality.level;
        *envelope = level < 0.0f ? -level : level;
        *source = 2U;
        return ESP_OK;
    }
    return qerr;
}

static uint16_t tef_polar_cell(uint16_t cell)
{
    return (uint16_t)(cell - TEF_POLAR_REF + s_polar_tuner->state);
}

static esp_err_t tef_polar_table(void)
{
    if (!s_polar_tuner) {
        return ESP_ERR_INVALID_STATE;
    }
    const tef_polar_tuner_t *p = s_polar_tuner;
    uint16_t speed = 0;
    esp_err_t err = tef6686_read_memory_now(
        s_patch_version == TEF_VERSION_V102 ? 0x0BF8 : 0x0CA6, &speed);
    if (err != ESP_OK) {
        return err;
    }
    if (speed == 0) {
        speed = 19200;
    }
    float rate = speed * 1125.0f / 64.0f;
    uint8_t P = (uint8_t)lroundf(rate * 5.0f / 31250.0f);
    if ((P == s_polar_period && s_polar_cycles == s_table_cycles) ||
        (P != 52 && P != 54)) {
        return ESP_OK;
    }
    s_polar_period = P;
    s_table_cycles = s_polar_cycles;
    for (uint8_t n = 0; n < (uint8_t)(P + 8); n++) {
        float a = 2.0f * TEF_PI_F * (float)s_polar_cycles * (float)n / (float)P;
        err = tef_write_memory_now(
            (uint16_t)(p->tab + 2 * n), (uint16_t)(int16_t)lroundf(32767.0f * sinf(a)));
        if (err != ESP_OK) {
            return err;
        }
        err = tef_write_memory_now(
            (uint16_t)(p->tab + 2 * n + 1), (uint16_t)(int16_t)lroundf(32767.0f * cosf(a)));
        if (err != ESP_OK) {
            return err;
        }
    }
    uint8_t rows = (uint8_t)(P / 2 / ((P % 4) ? 1 : 2));
    for (uint8_t j = 0; j < rows; j++) {
        err = tef_write_memory_now((uint16_t)(p->trows + 2 * j),
                                   (uint16_t)(p->tab + 2 * ((8 * j) % P)));
        if (err != ESP_OK) {
            return err;
        }
        err = tef_write_memory_now((uint16_t)(p->trows + 2 * j + 1),
                                   (uint16_t)(p->trows + 2 * ((j + 1) % rows)));
        if (err != ESP_OK) {
            return err;
        }
    }
    float frames = rate / 8.0f;
    err = tef_write_memory_now(
        tef_polar_cell(TEF_POLAR_KK),
        (uint16_t)lroundf(32768.0f * (1.0f - expf(-2.0f * TEF_PI_F * 156.25f / frames))));
    if (err != ESP_OK) {
        return err;
    }
    return tef_write_memory_now(
        tef_polar_cell(TEF_POLAR_KD),
        (uint16_t)lroundf(32768.0f * (1.0f - expf(-1.0f / (frames * 50e-6f)))));
}

static esp_err_t tef_polar_setup_locked(bool mono)
{
    const bool v102 = (s_patch_version == TEF_VERSION_V102);
    if ((s_patch_variant & TEF_PATCH_POLAR) == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    s_polar_active = false;
    s_polar_tuner = v102 ? &s_polar102 : &s_polar205;
    s_polar_mono = mono;
    s_polar_period = 0;
    s_polar_cycles = 5;
    s_table_cycles = 0;
    s_polar_routed = false;
    s_polar_count = 0;
    s_polar_noise = 0.0f;
    s_polar_level = 0.0f;
    s_polar_blend = 0.0f;

    const tef_polar_tuner_t *p = s_polar_tuner;
    const uint16_t control = v102 ? 0x1ECB : 0x1D30;
    esp_err_t err;
    err = tef_write_memory_now((uint16_t)(control - 2), 0x8000);
    if (err == ESP_OK) err = tef_write_memory_now((uint16_t)(control - 1), 0x7FFF);
    if (err == ESP_OK) err = tef_write_memory_now(control, 0);
    if (err == ESP_OK) err = tef_write_memory_now((uint16_t)(control + 1), 0);
    if (err == ESP_OK && !v102) err = tef_write_memory_now(0x1923, 0x63A7);
    if (err != ESP_OK) {
        return err;
    }

    for (uint16_t i = 0; i < 192; i++) {
        err = tef_write_memory_now((uint16_t)(p->buf + i), 0);
        if (err != ESP_OK) {
            return err;
        }
    }
    for (uint8_t i = 0; i < 32; i++) {
        err = tef_write_memory_now((uint16_t)(p->coef + i), (uint16_t)s_polar_coef[i]);
        if (err != ESP_OK) {
            return err;
        }
    }
    for (uint8_t k = 0; k < 4; k++) {
        const uint16_t lo = (uint16_t)(p->buf + 8 * k);
        const uint16_t row[7] = {
            lo, (uint16_t)(lo + 32), (uint16_t)(lo + 64), (uint16_t)(lo + 96),
            (uint16_t)(lo + 128), (uint16_t)(lo + 160),
            (uint16_t)(p->brows + 7 * ((k + 1) % 4)),
        };
        for (uint8_t i = 0; i < 7; i++) {
            err = tef_write_memory_now((uint16_t)(p->brows + 7 * k + i), row[i]);
            if (err != ESP_OK) {
                return err;
            }
        }
    }
    const int16_t state[32] = {
        0, (int16_t)p->brows, (int16_t)p->trows, 0, 0, 32767, 0, 0,
        0, 0, 0, 0, 0, 0, -17367, 0,
        0, 0, 783, 12741, 1000, 2700, 128, 0,
        0, 0, 128, 0, 0, 0, 0, 0,
    };
    for (uint8_t i = 0; i < 32; i++) {
        if (i == 1) {
            continue;
        }
        err = tef_write_memory_now((uint16_t)(p->state - 16 + i), (uint16_t)state[i]);
        if (err != ESP_OK) {
            return err;
        }
    }
    err = tef_polar_table();
    if (err != ESP_OK) {
        return err;
    }
    // Last: the V102 decoder waits for this cell before it runs.
    err = tef_write_memory_now((uint16_t)(p->state - 15), (uint16_t)state[1]);
    if (err != ESP_OK) {
        return err;
    }
    if (v102) {
        err = tef_write_memory_now(0x1D71, 0);
        if (err != ESP_OK) {
            return err;
        }
    }
    err = tef_write_memory_now(0x0EA0, v102 ? 0x5753 : 0x998E);
    if (err != ESP_OK) {
        return err;
    }
    s_mpx_hook_armed = true;
    return ESP_OK;
}


esp_err_t tef6686_polar_start(bool mono)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if ((s_patch_variant & TEF_PATCH_POLAR) == 0) {
        ESP_LOGE(TAG, "Polar stereo requires TEF_PATCH_POLAR");
        return ESP_ERR_INVALID_STATE;
    }
    const bool v102 = (s_patch_version == TEF_VERSION_V102);
    if (v102 && s_current_freq > TEF_FREQ_OIRT_MAX_KHZ) {
        ESP_LOGE(TAG, "V102 polar stereo is OIRT-only (<= 74 MHz) and conflicts with RDS2");
        return ESP_ERR_NOT_SUPPORTED;
    }
    esp_err_t err = tef_polar_setup_locked(mono);
    if (err == ESP_OK) {
        s_polar_active = true;
    }
    return err;
}

esp_err_t tef6686_polar_poll(bool *locked)
{
    if (locked) {
        *locked = false;
    }
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_polar_active || !s_polar_tuner ||
        (s_patch_variant & TEF_PATCH_POLAR) == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = tef_polar_table();
    if (err != ESP_OK) {
        return err;
    }

    uint16_t dc = 0, e = 0;
    long error = 0;
    bool ok = (tef6686_read_memory_now(tef_polar_cell(TEF_POLAR_DC), &dc) == ESP_OK);
    for (uint8_t i = 0; i < 8 && ok; i++) {
        if (tef6686_read_memory_now(tef_polar_cell(TEF_POLAR_E), &e) != ESP_OK) {
            ok = false;
            break;
        }
        error += abs((int16_t)e);
    }
    int carrier = (int16_t)dc + 128;
    bool seen = ok && s_polar_period && carrier > 400 &&
                (error / 8) * 2 < carrier;
    if (seen) {
        s_polar_count = (s_polar_count < 3) ? (uint8_t)(s_polar_count + 1) : 3;
    } else {
        s_polar_count = (s_polar_count > 0) ? (uint8_t)(s_polar_count - 1) : 0;
    }
    bool lock = (s_polar_count == 3) || (s_polar_routed && s_polar_count > 0);
    s_polar_locked = lock;
    bool route = lock && !s_polar_mono;
    if (route || s_polar_routed) {
        uint16_t left = route ? tef_polar_cell(TEF_POLAR_OUT) : s_polar_tuner->sound;
        uint16_t right = route ? (uint16_t)(left + 1) : (uint16_t)(s_polar_tuner->sound + 1);
        err = tef_write_memory_now(s_polar_tuner->audio, left);
        if (err != ESP_OK) {
            return err;
        }
        err = tef_write_memory_now((uint16_t)(s_polar_tuner->audio + 1), right);
        if (err != ESP_OK) {
            return err;
        }
    }
    s_polar_routed = route;

    if (!lock) {
        s_polar_noise = 0.0f;
        s_polar_level = 0.0f;
        s_polar_blend = 0.0f;
    } else if (ok) {
        float noise = (float)(error / 8);
        s_polar_noise = (s_polar_noise != 0.0f)
                            ? s_polar_noise + (noise - s_polar_noise) / 4.0f
                            : noise;
        s_polar_level = (s_polar_level != 0.0f)
                            ? s_polar_level + ((float)carrier - s_polar_level) / 4.0f
                            : (float)carrier;
        float target = (s_polar_level / (s_polar_noise + 1.0f) - 2.0f) / 6.0f;
        if (target < 0.0f) target = 0.0f;
        if (target > 1.0f) target = 1.0f;
        float delta = target - s_polar_blend;
        if (delta < -0.1f) delta = -0.1f;
        if (delta > 0.1f) delta = 0.1f;
        s_polar_blend += delta;
        int16_t gain = (int16_t)lroundf(20431.0f * s_polar_blend);
        err = tef_write_memory_now(tef_polar_cell(TEF_POLAR_REF), (uint16_t)(-gain));
        if (err != ESP_OK) {
            return err;
        }
        err = tef_write_memory_now((uint16_t)(tef_polar_cell(TEF_POLAR_REF) + 1), (uint16_t)gain);
        if (err != ESP_OK) {
            return err;
        }
    }
    if (locked) {
        *locked = lock;
    }
    return ESP_OK;
}

bool tef6686_is_polar_locked(void)
{
    return s_polar_active && s_polar_locked;
}

// --- RDS2 DSP decoder ring (PE5PVB v3.0.0 Tuner_Rds2_*) -----------------

static esp_err_t tef_rds2_apply_carrier102(uint8_t stream)
{
    uint16_t speed = 0;
    esp_err_t err = tef6686_read_memory_now(0x0BF8U, &speed);
    if (err != ESP_OK) {
        return err;
    }
    if (speed == 0U) {
        speed = 19200U;
    }
    float rate = (float)speed * 1125.0f / 64.0f;
    const int16_t *filter = s_rds2_filter102[rate > 331000.0f ? 1 : 0][stream & 3U];
    for (uint8_t n = 0U; n < 8U; n++) {
        err = tef_write_memory_now((uint16_t)(TEF_RDS2_RDS102 - 15U + n),
                                   (uint16_t)filter[n]);
        if (err != ESP_OK) {
            return err;
        }
        err = tef_write_memory_now((uint16_t)(TEF_RDS2_RDS102 - 7U + n),
                                   (uint16_t)filter[8U + n]);
        if (err != ESP_OK) {
            return err;
        }
    }
    float carrier = 57000.0f + 4750.0f * (float)(stream ? (uint8_t)(stream + 1U) : 0U);
    float frame = 8.0f * carrier / rate;
    err = tef_write_memory_now(s_rds2_cells102.turn,
                               (uint16_t)lroundf((frame - floorf(frame)) * 65536.0f));
    if (err != ESP_OK) {
        return err;
    }
    s_rds2_nominal_step = 4750.0f / (rate / 8.0f) * 32768.0f;
    return ESP_OK;
}

static esp_err_t tef_rds2_apply_carrier205(uint8_t stream)
{
    if (s_polar_tuner == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    s_polar_cycles = (stream == 0U) ? 9U : (stream == 3U) ? 12U : 11U;
    esp_err_t err = tef_polar_table();
    if (err != ESP_OK) {
        return err;
    }
    uint16_t speed = 0;
    err = tef6686_read_memory_now(0x0CA6U, &speed);
    if (err != ESP_OK) {
        return err;
    }
    if (speed == 0U) {
        speed = 19200U;
    }
    float frames = (float)speed * 1125.0f / 64.0f / 8.0f;
    float carrier = 57000.0f + 4750.0f * (float)(stream ? (uint8_t)(stream + 1U) : 0U);
    long turn = lroundf((carrier - 6250.0f * (float)s_polar_cycles) / frames * 65536.0f);
    err = tef_write_memory_now(TEF_RDS2_POLAR_KQ, 0U);
    if (err == ESP_OK) err = tef_write_memory_now(TEF_RDS2_POLAR_KP, 32767U);
    if (err == ESP_OK) {
        err = tef_write_memory_now(s_rds2_cells205.turn,
                                   (uint16_t)(turn > 0 ? turn + 1 : turn));
    }
    if (err != ESP_OK) {
        return err;
    }
    s_rds2_nominal_step = 4750.0f / frames * 32768.0f;
    return tef_write_memory_now(s_rds2_cells205.step,
                                (uint16_t)lroundf(s_rds2_nominal_step));
}

static esp_err_t tef_write_block4_now(uint16_t addr, uint8_t sub, uint16_t values[4])
{
    uint8_t cmd[7] = {
        0xFA, 0x81, 0x01, 0x00, sub,
        (uint8_t)(addr >> 8), (uint8_t)(addr & 0xFF),
    };
    uint8_t answer[8] = {0};
    tef_i2c_lock();
    esp_err_t err = i2c_master_transmit(s_dev, cmd, sizeof(cmd), 100);
    if (err == ESP_OK) {
        err = i2c_master_receive(s_dev, answer, sizeof(answer), 100);
    }
    tef_i2c_unlock();
    if (err != ESP_OK) {
        return err;
    }
    for (int i = 0; i < 4; i++) {
        values[i] = (uint16_t)((answer[i * 2] << 8) | answer[i * 2 + 1]);
    }
    return ESP_OK;
}

esp_err_t tef6686_rds2_start(uint8_t stream)
{
    if (!s_initialized || stream > 3U) {
        return ESP_ERR_INVALID_ARG;
    }
    tef_state_lock();
    esp_err_t ret = ESP_OK;
    if (s_iq_active || s_disc_active || s_polar_active) {
        ret = ESP_ERR_INVALID_STATE;
        goto out;
    }
    if (s_rds2_on) {
        goto out;
    }
    if (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205) {
        ret = ESP_ERR_NOT_SUPPORTED;
        goto out;
    }
    const bool v102 = (s_patch_version == TEF_VERSION_V102);
    if (!v102) {
        if ((s_patch_variant & TEF_PATCH_POLAR) == 0) {
            uint32_t freq_hz = s_current_freq_hz ? s_current_freq_hz
                                                 : s_current_freq * 1000U;
            ret = tef_patch_load_locked(TEF_PATCH_POLAR, true);
            if (ret != ESP_OK) {
                goto out;
            }
            if (freq_hz > 0U) {
                ret = tef_tune_hz_locked(freq_hz, TEF_DEMOD_WFM, 0, false, 0, false);
                if (ret != ESP_OK) {
                    goto out;
                }
            }
        }
        if (s_polar_tuner == NULL || s_polar_period == 0U) {
            ret = tef_polar_setup_locked(false);
            if (ret != ESP_OK) {
                goto out;
            }
        }
        s_rds2_cells = &s_rds2_cells205;
        ret = tef_write_memory_now(s_rds2_cells->mode, 0U);
        if (ret != ESP_OK) {
            goto out;
        }
        if (s_polar_routed) {
            (void)tef_write_memory_now(0x18FCU, 0x18ADU);
            (void)tef_write_memory_now(0x18FDU, 0x18AEU);
            s_polar_routed = false;
        }
        s_polar_locked = false;
        for (uint8_t i = 0U; i < 32U; i++) {
            ret = tef_write_memory_now((uint16_t)(TEF_RDS2_POLAR_COEF + i),
                                       (uint16_t)s_rds2_coef[i]);
            if (ret != ESP_OK) {
                goto out;
            }
        }
        ret = tef_rds2_apply_carrier205(stream);
        if (ret != ESP_OK) {
            goto out;
        }
        ret = tef_write_memory_now(s_rds2_cells->sum_s, 0U);
        if (ret == ESP_OK) ret = tef_write_memory_now(s_rds2_cells->sum_e, 0U);
        if (ret == ESP_OK) ret = tef_write_memory_now(s_rds2_cells->place, 0U);
        if (ret == ESP_OK) ret = tef_write_memory_now(s_rds2_cells->pointer,
                                                      s_rds2_cells->ring);
        if (ret != ESP_OK) {
            goto out;
        }
    } else {
        s_rds2_cells = &s_rds2_cells102;
        ret = tef_write_memory_now(s_rds2_cells->mode, 0U);
        if (ret != ESP_OK) {
            goto out;
        }
        (void)tef_write_memory_now(0x1ECCU, 0U);
        ret = tef_rds2_apply_carrier102(stream);
        if (ret != ESP_OK) {
            goto out;
        }
        ret = tef_write_memory_now((uint16_t)(TEF_RDS2_RDS102 + 3U), 32767U);
        if (ret == ESP_OK) ret = tef_write_memory_now((uint16_t)(TEF_RDS2_RDS102 + 4U), 0U);
        if (ret == ESP_OK) ret = tef_write_memory_now((uint16_t)(TEF_RDS2_RDS102 + 5U), 0U);
        if (ret == ESP_OK) ret = tef_write_memory_now(
            s_rds2_cells->step, (uint16_t)lroundf(s_rds2_nominal_step));
        if (ret == ESP_OK) ret = tef_write_memory_now(s_rds2_cells->sum_s, 0U);
        if (ret == ESP_OK) ret = tef_write_memory_now(s_rds2_cells->sum_e, 0U);
        if (ret == ESP_OK) ret = tef_write_memory_now(s_rds2_cells->place, 0U);
        if (ret == ESP_OK) ret = tef_write_memory_now(s_rds2_cells->pointer,
                                                      s_rds2_cells->ring);
        if (ret != ESP_OK) {
            goto out;
        }
    }
    s_rds2_stream = stream;
    s_rds2_read = 0U;
    s_rds2_late = 0U;
    ret = tef_write_memory_now(s_rds2_cells->mode, 1U);
    if (ret != ESP_OK) {
        goto out;
    }
    s_rds2_on = true;
out:
    tef_state_unlock();
    return ret;
}

esp_err_t tef6686_rds2_stop(void)
{
    tef_state_lock();
    esp_err_t ret = ESP_OK;
    if (!s_rds2_on) {
        tef_state_unlock();
        return ESP_OK;
    }
    ret = tef_write_memory_now(s_rds2_cells->mode, 0U);
    if (s_rds2_cells == &s_rds2_cells205) {
        s_polar_locked = false;
        // The polar patch stays loaded for normal FM; user polar stereo
        // reinitializes its cells through tef6686_polar_start().
    }
    s_rds2_on = false;
    s_rds2_read = 0U;
    tef_state_unlock();
    return ret;
}

bool tef6686_rds2_is_active(void)
{
    return s_rds2_on;
}

float tef6686_rds2_nominal_step(void)
{
    return s_rds2_nominal_step;
}

esp_err_t tef6686_rds2_switch(uint8_t stream)
{
    if (stream > 3U) {
        return ESP_ERR_INVALID_ARG;
    }
    tef_state_lock();
    esp_err_t ret = ESP_ERR_INVALID_STATE;
    if (!s_rds2_on) {
        goto out;
    }
    if (s_rds2_cells == &s_rds2_cells102) {
        ret = tef_rds2_apply_carrier102(stream);
    } else {
        ret = tef_rds2_apply_carrier205(stream);
    }
    if (ret == ESP_OK) {
        s_rds2_stream = stream;
    }
out:
    tef_state_unlock();
    return ret;
}

esp_err_t tef6686_rds2_step(uint16_t step)
{
    tef_state_lock();
    esp_err_t ret = ESP_OK;
    if (s_rds2_on) {
        ret = tef_write_memory_now(s_rds2_cells->step, step);
    }
    tef_state_unlock();
    return ret;
}

uint16_t tef6686_rds2_read(uint16_t *words, uint16_t max_words)
{
    if (words == NULL || max_words < 4U) {
        return 0U;
    }
    tef_state_lock();
    if (!s_rds2_on) {
        tef_state_unlock();
        return 0U;
    }
    uint16_t pointer = 0U;
    esp_err_t err = tef6686_read_memory_now(s_rds2_cells->pointer, &pointer);
    if (err != ESP_OK || pointer < s_rds2_cells->ring ||
        pointer >= (uint16_t)(s_rds2_cells->ring + TEF_RDS2_RING_SIZE)) {
        tef_state_unlock();
        return 0U;
    }
    uint16_t ready = (uint16_t)((pointer - s_rds2_cells->ring - s_rds2_read) &
                                (TEF_RDS2_RING_SIZE - 1U));
    if (ready > (uint16_t)(TEF_RDS2_RING_SIZE - TEF_RDS2_READ_LIMIT_LATE)) {
        s_rds2_late++;
    }
    if (ready < 4U) {
        tef_state_unlock();
        return 0U;
    }
    uint16_t count = 0U;
    while ((uint16_t)(ready - count) >= 4U && (uint16_t)(count + 4U) <= max_words) {
        uint16_t addr = (uint16_t)(s_rds2_cells->ring + s_rds2_read);
        uint16_t block[4] = {0};
        err = tef_write_block4_now(addr, s_rds2_cells->sub, block);
        if (err != ESP_OK) {
            break;
        }
        for (uint8_t i = 0U; i < 4U; i++) {
            words[count++] = block[i];
        }
        s_rds2_read = (uint8_t)((s_rds2_read + 4U) & (TEF_RDS2_RING_SIZE - 1U));
    }
    tef_state_unlock();
    return count;
}

esp_err_t tef6686_deviation_start(void)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    tef_i2c_lock();
    esp_err_t err = tef_mpx_hook_arm_locked();
    tef_i2c_unlock();
    return err;
}

esp_err_t tef6686_get_deviation(uint16_t *deviation_khz10)
{
    if (!deviation_khz10) {
        return ESP_ERR_INVALID_ARG;
    }
    *deviation_khz10 = 0;

    if (!s_initialized || s_iq_active || s_disc_active ||
        (s_patch_variant != TEF_PATCH_NORMAL && s_patch_variant != TEF_PATCH_POLAR)) {
        return ESP_ERR_INVALID_STATE;
    }
    const tef_mpx_tuner_t *mpx = tef_mpx_tuner_for_chip();
    if (!mpx) {
        return ESP_ERR_NOT_SUPPORTED;
    }

    uint16_t high = 0;
    uint16_t low = 0;
    uint16_t speed = 0;

    tef_i2c_lock();
    if (!s_mpx_hook_armed) {
        esp_err_t arm_err = tef_mpx_hook_arm_locked();
        if (arm_err != ESP_OK) {
            tef_i2c_unlock();
            return arm_err;
        }
    }
    esp_err_t err = tef6686_read_memory_now((uint16_t)(mpx->control - 2U), &high);
    if (err == ESP_OK) {
        err = tef6686_read_memory_now((uint16_t)(mpx->control - 1U), &low);
    }
    if (err == ESP_OK) {
        err = tef6686_read_memory_now(mpx->rate, &speed);
    }
    if (err == ESP_OK) {
        (void)tef_write_memory_now((uint16_t)(mpx->control - 2U), 0x8000);
        (void)tef_write_memory_now((uint16_t)(mpx->control - 1U), 0x7FFF);
    }
    tef_i2c_unlock();

    if (err != ESP_OK) {
        return err;
    }

    if (esp_timer_get_time() < s_deviation_quiet_until_us) {
        *deviation_khz10 = 0;
        return ESP_OK;
    }

    int32_t span = (int32_t)(int16_t)high - (int32_t)(int16_t)low;
    if (span <= 0 || speed == 0) {
        *deviation_khz10 = 0;
        return ESP_OK;
    }

    // Calibrated with a signal generator on V205 by PE5PVB v3.0.0:
    // 75.0 kHz peak deviation corresponds to 14540 at speed=0x4B00.
    int64_t dev = ((int64_t)span * 750LL / (2LL * 14540LL)) * (int64_t)speed / 0x4B00LL;
    if (dev < 0) dev = 0;
    if (dev > 2500) dev = 2500;
    *deviation_khz10 = (uint16_t)dev;
    return ESP_OK;
}

esp_err_t tef6686_mpx_capture(int8_t *samples, uint32_t *sample_rate_hz)
{
    if (!samples || !sample_rate_hz) {
        return ESP_ERR_INVALID_ARG;
    }
    *sample_rate_hz = 0;

    if (!s_initialized || s_iq_active || s_disc_active ||
        (s_patch_variant != TEF_PATCH_NORMAL && s_patch_variant != TEF_PATCH_POLAR)) {
        return ESP_ERR_INVALID_STATE;
    }
    const tef_mpx_tuner_t *mpx = tef_mpx_tuner_for_chip();
    if (!mpx) {
        return ESP_ERR_NOT_SUPPORTED;
    }

    // Arm the frame hook if needed and trigger a single 512-sample (~3.2 ms) capture.
    tef_i2c_lock();
    esp_err_t err = ESP_OK;
    if (!s_mpx_hook_armed) {
        err = tef_mpx_hook_arm_locked();
    }
    if (err == ESP_OK) {
        err = tef_write_memory_now(mpx->control, (uint16_t)(mpx->control + 2U));
    }
    if (err == ESP_OK) {
        err = tef_write_memory_now((uint16_t)(mpx->control + 1U),
                                   (uint16_t)(TEF6686_MPX_SAMPLES / 4U));
    }
    tef_i2c_unlock();
    if (err != ESP_OK) {
        return err;
    }

    // Capture takes ~3.2 ms in the DSP; wait without holding the I2C mutex.
    vTaskDelay(pdMS_TO_TICKS(4));

    bool ready = false;
    uint16_t speed = 0;
    for (int attempt = 0; attempt < 8; attempt++) {
        uint16_t left = 0xFFFF;
        err = tef6686_read_memory_now((uint16_t)(mpx->control + 1U), &left);
        if (err != ESP_OK) {
            return err;
        }
        if (left == 0) {
            err = tef6686_read_memory_now(mpx->rate, &speed);
            if (err != ESP_OK) {
                return err;
            }
            ready = true;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }

    if (!ready) {
        // Re-arm hook in case the tuner was restarted externally.
        tef_i2c_lock();
        (void)tef_mpx_hook_arm_locked();
        tef_i2c_unlock();
        return ESP_ERR_TIMEOUT;
    }

    uint32_t rate = (uint32_t)(((uint64_t)speed * 1125ULL) / 128ULL);
    if (rate <= 150000U || rate >= 180000U) {
        ESP_LOGW(TAG, "Unexpected MPX sample rate: %" PRIu32 " Hz (speed=0x%04X)",
                 rate, speed);
        return ESP_ERR_INVALID_RESPONSE;
    }

    // Read 512 samples in 64 blocks of 8 bytes (4 DSP words) via 0xFA 0x81.
    // Release the I2C mutex per block so tuning/status commands are never starved.
    for (uint16_t i = 0; i < TEF6686_MPX_SAMPLES; i += 8U) {
        const uint16_t addr = (uint16_t)(mpx->control + 2U + (i / 2U));
        uint8_t cmd[7] = {
            0xFA, 0x81, 0x01, 0x00, mpx->sub,
            (uint8_t)(addr >> 8), (uint8_t)(addr & 0xFF),
        };
        tef_i2c_lock();
        err = i2c_master_transmit(s_dev, cmd, sizeof(cmd), 100);
        if (err == ESP_OK) {
            err = i2c_master_receive(s_dev, (uint8_t *)(samples + i), 8, 100);
        }
        tef_i2c_unlock();
        if (err != ESP_OK) {
            return err;
        }
        if (((i >> 3) & 0x0FU) == 0x0FU) {
            taskYIELD();
        }
    }

    *sample_rate_hz = rate;
    return ESP_OK;
}

// --- Non-intrusive 40 kHz live complex I/Q spectrum capture (DXChat L15) ---

static bool tef_live_op_read_mem(void *ctx, uint16_t addr, uint16_t *out)
{
    (void)ctx;
    return tef6686_read_memory_now(addr, out) == ESP_OK;
}

static bool tef_live_op_write_mem(void *ctx, uint16_t addr, uint16_t value)
{
    (void)ctx;
    return tef6686_write_memory(addr, value) == ESP_OK;
}

static bool tef_live_op_write_mem_fast(void *ctx, uint16_t addr, uint16_t value)
{
    (void)ctx;
    return tef_write_memory_now(addr, value) == ESP_OK;
}

static bool tef_live_op_read_burst(void *ctx, uint16_t addr, int16_t *out,
                                   uint16_t words, bool v205)
{
    (void)ctx;
    if (!out || (words != 4U && words != 8U && words != 16U)) {
        return false;
    }
    uint8_t cmd[7] = {
        0xFA, 0x81, 0x01, 0x00, v205 ? 0x00U : 0x10U,
        (uint8_t)(addr >> 8), (uint8_t)(addr & 0xFF),
    };
    uint8_t rx[32] = {0};
    const uint16_t rx_len = (uint16_t)(words * 2U);
    tef_i2c_lock();
#if TEF_I2C_FAST_PATH_ENABLED
    if (words == 4U) {
        const tef_i2c_fast_result_t fast =
            tef_i2c_fast_read8(cmd[4], addr, rx);
        if (fast == TEF_I2C_FAST_OK) {
            tef_i2c_unlock();
            for (uint16_t i = 0; i < words; i++) {
                out[i] = (int16_t)((uint16_t)(((uint16_t)rx[i * 2] << 8) |
                                              rx[i * 2 + 1]));
            }
            return true;
        }
        if (fast == TEF_I2C_FAST_FAIL) {
            if (s_i2c_fast.fail_streak < TEF_I2C_FAST_FAIL_LATCH_COUNT) {
                s_i2c_fast.fail_streak++;
            }
            if (s_i2c_fast.fail_streak >= TEF_I2C_FAST_FAIL_LATCH_COUNT) {
                s_i2c_fast.disabled = true;
            }
            esp_err_t reset_err = i2c_master_bus_reset(s_bus);
            if (reset_err != ESP_OK) {
                ESP_LOGE(TAG, "I2C fast path bus reset failed: %s",
                         esp_err_to_name(reset_err));
            }
            ESP_LOGW(TAG, "I2C fast path failed (%u/%u, %" PRIu32
                     " reads); using IDF driver fallback",
                     (unsigned)s_i2c_fast.fail_streak,
                     (unsigned)TEF_I2C_FAST_FAIL_LATCH_COUNT,
                     s_i2c_fast.ok_reads);
        }
    }
#endif
    // ESP-IDF i2c_master timeout parameter is in milliseconds.
    // TEF6686 reference drivers issue the command header and response as two
    // separate I2C transactions (STOP then START), not a repeated-START read.
    esp_err_t err = i2c_master_transmit(s_dev, cmd, sizeof(cmd), 100);
    if (err == ESP_OK) {
        err = i2c_master_receive(s_dev, rx, rx_len, 100);
    }
    tef_i2c_unlock();
    if (err != ESP_OK) {
        return false;
    }
    for (uint16_t i = 0; i < words; i++) {
        out[i] = (int16_t)((uint16_t)(((uint16_t)rx[i * 2] << 8) | rx[i * 2 + 1]));
    }
    return true;
}

static void tef_live_op_lock(void *ctx)
{
    (void)ctx;
    tef_i2c_lock();
}

static void tef_live_op_unlock(void *ctx)
{
    (void)ctx;
    tef_i2c_unlock();
}

static void tef_live_op_delay_ms(void *ctx, uint32_t ms)
{
    (void)ctx;
    if (ms == 0U) {
        return;
    }
    // Add one extra tick so vTaskDelay guarantees at least ms milliseconds
    // regardless of phase within the current FreeRTOS tick.
    vTaskDelay(pdMS_TO_TICKS(ms) + 1U);
}

static void tef_live_op_delay_us(void *ctx, uint32_t us)
{
    (void)ctx;
    esp_rom_delay_us(us);
}

static uint32_t tef_live_op_now_ms(void *ctx)
{
    (void)ctx;
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

static uint32_t tef_live_op_now_us(void *ctx)
{
    (void)ctx;
    return (uint32_t)esp_timer_get_time();
}

static const tef_dsp_ring_iq_ops_t s_dsp_ring_iq_ops = {
    .ctx = NULL,
    .read_mem = tef_live_op_read_mem,
    .write_mem = tef_live_op_write_mem,
    .write_mem_fast = tef_live_op_write_mem_fast,
    .read_burst = tef_live_op_read_burst,
    .delay_ms = tef_live_op_delay_ms,
    .delay_us = tef_live_op_delay_us,
    .now_ms = tef_live_op_now_ms,
    .now_us = tef_live_op_now_us,
    .lock = tef_live_op_lock,
    .unlock = tef_live_op_unlock,
};

bool tef6686_dsp_ring_iq_is_supported(void)
{
    return s_patch_version == TEF_VERSION_V102 || s_patch_version == TEF_VERSION_V205;
}

bool tef6686_dsp_ring_iq_is_experimental(void)
{
    return s_patch_version == TEF_VERSION_V205;
}

int tef6686_dsp_ring_iq_last_error(void)
{
    return s_dsp_ring_iq_last_error;
}

static void tef_dsp_ring_iq_stop_locked(void)
{
    if (!s_initialized) {
        tef_dsp_ring_iq_init(&s_dsp_ring_iq);
        return;
    }
    if (s_dsp_ring_iq.armed || s_dsp_ring_iq.vector_saved || s_dsp_ring_iq.gain_saved) {
        tef_dsp_ring_iq_end(&s_dsp_ring_iq, &s_dsp_ring_iq_ops, s_patch_generation);
        if (s_dsp_ring_iq.last_error != 0) {
            s_dsp_ring_iq_last_error = s_dsp_ring_iq.last_error;
            ESP_LOGW(TAG, "DSP Ring IQ disarm warning: code=%d", s_dsp_ring_iq.last_error);
        }
    }
}

void tef6686_dsp_ring_iq_stop(void)
{
    tef_state_lock();
    tef_dsp_ring_iq_stop_locked();
    tef_state_unlock();
}

static esp_err_t tef_dsp_ring_iq_restore_patch_locked(bool *out_reloaded)
{
    if (out_reloaded) {
        *out_reloaded = false;
    }
    tef_dsp_ring_iq_stop_locked();
    if (!s_initialized || s_iq_active || s_disc_active) {
        return ESP_OK;
    }
    if ((s_patch_variant & TEF_PATCH_LIVE) == 0) {
        return ESP_OK;
    }

    const uint32_t saved_freq_hz = s_current_freq_hz ? s_current_freq_hz : (s_current_freq * 1000U);
    const tef_demod_t saved_demod = s_demod;
    const int32_t saved_pitch = s_last_cw_pitch_hz;
    const bool saved_rev = s_last_cw_reverse;
    const int32_t saved_shift = s_last_rtty_shift_hz;
    const tef_patch_variant_t target_var = (tef_patch_variant_t)(s_patch_variant & ~TEF_PATCH_LIVE);

    esp_err_t err = tef_patch_load_locked(target_var, true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "DSP Ring IQ exit fast restore failed (var=0x%X), retrying slow: %s",
                 (unsigned)target_var, esp_err_to_name(err));
        err = tef_patch_load_locked(target_var, false);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "DSP Ring IQ exit restore patch failed (var=0x%X): %s",
                 (unsigned)target_var, esp_err_to_name(err));
        return err;
    }
    if (out_reloaded) {
        *out_reloaded = true;
    }
    if (saved_freq_hz > 0U) {
        esp_err_t terr = tef_tune_hz_locked(saved_freq_hz, saved_demod,
                                            saved_pitch, saved_rev, saved_shift, false);
        if (terr != ESP_OK) {
            ESP_LOGW(TAG, "DSP Ring IQ exit re-tune failed (freq=%" PRIu32 " demod=%d): %s",
                     saved_freq_hz, (int)saved_demod, esp_err_to_name(terr));
            return terr;
        }
    }
    ESP_LOGI(TAG, "DSP Ring IQ exited: restored patch var=0x%X chip=V%d",
             (unsigned)s_patch_variant, (int)s_patch_version);
    return ESP_OK;
}

esp_err_t tef6686_dsp_ring_iq_exit(bool *out_reloaded)
{
    tef_state_lock();
    esp_err_t err = tef_dsp_ring_iq_restore_patch_locked(out_reloaded);
    tef_state_unlock();
    return err;
}

static int32_t tef_dsp_ring_iq_center_hz(void)
{
    const uint32_t freq_hz = s_current_freq_hz ? s_current_freq_hz : (s_current_freq * 1000U);
    if (s_current_band == TEF_BAND_AIR) {
        if (s_demod == TEF_DEMOD_AM) {
            return (int32_t)freq_hz;
        }
        return (int32_t)(s_last_fine_tuned ? s_last_fine_tuned : (long)freq_hz);
    }
    if (s_demod == TEF_DEMOD_AM) {
        return (int32_t)freq_hz;
    }
    // Non-AIR fine-tuned modes place the hardware LO at tuned + 500 Hz.
    return (int32_t)((s_last_fine_tuned ? s_last_fine_tuned : (long)freq_hz) + 500L);
}

static void tef_dsp_ring_iq_rollback_locked(bool reloaded_for_live, int saved_code)
{
    if (reloaded_for_live || (s_patch_variant & TEF_PATCH_LIVE) != 0) {
        (void)tef_dsp_ring_iq_restore_patch_locked(NULL);
        s_dsp_ring_iq_last_error = saved_code;
    }
}

static esp_err_t tef_dsp_ring_iq_prepare_locked(void)
{
    if (!s_initialized || !tef6686_dsp_ring_iq_is_supported()) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (tef_fm_demod_path() || s_polar_active || s_iq_active || s_disc_active) {
        tef_dsp_ring_iq_stop_locked();
        if ((s_patch_variant & TEF_PATCH_LIVE) != 0 && !s_iq_active && !s_disc_active) {
            (void)tef_dsp_ring_iq_restore_patch_locked(NULL);
        }
        return ESP_ERR_INVALID_STATE;
    }

    const bool is_air = (s_current_band == TEF_BAND_AIR);
    const bool is_nfm = (s_demod == TEF_DEMOD_NFM);
    const bool is_ssb = (s_demod != TEF_DEMOD_AM && s_demod != TEF_DEMOD_NFM);
    const bool is_v205 = (s_patch_version == TEF_VERSION_V205);
    const tef_patch_variant_t want_var =
        (is_air ? TEF_PATCH_AIR : TEF_PATCH_NORMAL) |
        (is_nfm ? TEF_PATCH_NFM : (is_ssb ? TEF_PATCH_SSB : 0)) |
        TEF_PATCH_LIVE;

    const uint32_t saved_freq_hz = s_current_freq_hz ? s_current_freq_hz : (s_current_freq * 1000U);
    const tef_demod_t saved_demod = s_demod;
    const int32_t saved_pitch = s_last_cw_pitch_hz;
    const bool saved_rev = s_last_cw_reverse;
    const int32_t saved_shift = s_last_rtty_shift_hz;
    bool reloaded_for_live = false;

    if (s_patch_variant != want_var) {
        tef_dsp_ring_iq_stop_locked();
        esp_err_t err = tef_patch_load_locked(want_var, true);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "DSP Ring IQ fast patch load failed (var=0x%X), retrying slow: %s",
                     (unsigned)want_var, esp_err_to_name(err));
            err = tef_patch_load_locked(want_var, false);
        }
        if (err != ESP_OK) {
            s_dsp_ring_iq_last_error = 1;
            tef_dsp_ring_iq_rollback_locked(reloaded_for_live, 1);
            return err;
        }
        reloaded_for_live = true;
        err = tef_tune_hz_locked(saved_freq_hz, saved_demod, saved_pitch, saved_rev, saved_shift, true);
        if (err != ESP_OK) {
            s_dsp_ring_iq_last_error = 1;
            tef_dsp_ring_iq_rollback_locked(reloaded_for_live, 1);
            return err;
        }
        if (s_patch_variant != want_var) {
            ESP_LOGE(TAG, "DSP Ring IQ patch invariant broken after tune: got=0x%X want=0x%X",
                     (unsigned)s_patch_variant, (unsigned)want_var);
            s_dsp_ring_iq_last_error = 1;
            tef_dsp_ring_iq_rollback_locked(reloaded_for_live, 1);
            return ESP_ERR_INVALID_STATE;
        }
        vTaskDelay(pdMS_TO_TICKS(15) + 1U);
    }

    if (!s_dsp_ring_iq.armed || s_dsp_ring_iq.generation != s_patch_generation ||
        s_dsp_ring_iq.nfm != is_nfm || s_dsp_ring_iq.ssb_patch != is_ssb) {
        if (!tef_dsp_ring_iq_begin(&s_dsp_ring_iq, &s_dsp_ring_iq_ops, (uint16_t)s_patch_version,
                               s_patch_generation, is_nfm, is_ssb)) {
            int code = s_dsp_ring_iq.last_error;
            s_dsp_ring_iq_last_error = code;
            ESP_LOGW(TAG, "DSP Ring IQ begin failed: code=%d chip=V%d var=0x%X%s",
                     code, (int)s_patch_version, (unsigned)s_patch_variant,
                     is_v205 ? " [EXPERIMENTAL/UNVERIFIED_ON_V205_SILICON]" : "");
            tef_dsp_ring_iq_rollback_locked(reloaded_for_live, code);
            return ESP_ERR_INVALID_RESPONSE;
        }
        s_dsp_ring_iq_last_error = 0;
        ESP_LOGI(TAG, "DSP Ring IQ armed: chip=V%d var=0x%X nfm=%d ssb=%d%s",
                 (int)s_patch_version, (unsigned)s_patch_variant,
                 is_nfm ? 1 : 0, is_ssb ? 1 : 0,
                 is_v205 ? " [EXPERIMENTAL/UNVERIFIED_ON_V205_SILICON]" : "");
    }
    return ESP_OK;
}

static esp_err_t tef_dsp_ring_iq_poll_locked(bool force_now, tef_dsp_ring_iq_raw_t *out)
{
    const bool is_v205 = (s_patch_version == TEF_VERSION_V205);
    const int32_t center_hz = tef_dsp_ring_iq_center_hz();
    if (!tef_dsp_ring_iq_poll(&s_dsp_ring_iq, &s_dsp_ring_iq_ops, s_patch_generation,
                          center_hz, force_now, out)) {
        int code = s_dsp_ring_iq.last_error;
        s_dsp_ring_iq_last_error = code;
        if (s_dsp_ring_iq.failed) {
            ESP_LOGW(TAG, "DSP Ring IQ poll fault: code=%d%s",
                     code, is_v205 ? " [EXPERIMENTAL/UNVERIFIED_ON_V205_SILICON]" : "");
            if (code == 13 || (s_patch_variant & TEF_PATCH_LIVE) != 0) {
                (void)tef_dsp_ring_iq_restore_patch_locked(NULL);
                s_dsp_ring_iq_last_error = code;
            }
            return ESP_ERR_INVALID_RESPONSE;
        }
        return ESP_ERR_NOT_FOUND;
    }
    s_dsp_ring_iq_last_error = 0;
    return ESP_OK;
}

esp_err_t tef6686_dsp_ring_iq_capture(bool force_now, tef_dsp_ring_iq_raw_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));

    tef_state_lock();
    esp_err_t ret = tef_dsp_ring_iq_prepare_locked();
    if (ret == ESP_OK) {
        ret = tef_dsp_ring_iq_poll_locked(force_now, out);
    }
    tef_state_unlock();
    return ret;
}

esp_err_t tef6686_dsp_ring_iq_stream_begin(void)
{
    tef_state_lock();
    esp_err_t err = tef_dsp_ring_iq_prepare_locked();
    tef_state_unlock();
    return err;
}

esp_err_t tef6686_dsp_ring_iq_stream_next(tef_dsp_ring_iq_raw_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));

    tef_state_lock();
    esp_err_t ret = ESP_OK;
    if (!s_initialized || !tef6686_dsp_ring_iq_is_supported()) {
        ret = ESP_ERR_NOT_SUPPORTED;
        goto out;
    }
    if (tef_fm_demod_path() || s_polar_active || s_iq_active || s_disc_active) {
        tef_dsp_ring_iq_stop_locked();
        if ((s_patch_variant & TEF_PATCH_LIVE) != 0 && !s_iq_active && !s_disc_active) {
            (void)tef_dsp_ring_iq_restore_patch_locked(NULL);
        }
        ret = ESP_ERR_INVALID_STATE;
        goto out;
    }

    // Keep per-block state safety checks if tuning/demod changed mid-stream.
    const bool is_air = (s_current_band == TEF_BAND_AIR);
    const bool is_nfm = (s_demod == TEF_DEMOD_NFM);
    const bool is_ssb = (s_demod != TEF_DEMOD_AM && s_demod != TEF_DEMOD_NFM);
    const tef_patch_variant_t want_var =
        (is_air ? TEF_PATCH_AIR : TEF_PATCH_NORMAL) |
        (is_nfm ? TEF_PATCH_NFM : (is_ssb ? TEF_PATCH_SSB : 0)) |
        TEF_PATCH_LIVE;
    if (s_patch_variant != want_var ||
        !s_dsp_ring_iq.armed || s_dsp_ring_iq.generation != s_patch_generation ||
        s_dsp_ring_iq.nfm != is_nfm || s_dsp_ring_iq.ssb_patch != is_ssb) {
        tef_dsp_ring_iq_stop_locked();
        if ((s_patch_variant & TEF_PATCH_LIVE) != 0) {
            int saved_code = s_dsp_ring_iq_last_error;
            (void)tef_dsp_ring_iq_restore_patch_locked(NULL);
            s_dsp_ring_iq_last_error = saved_code;
        }
        ret = ESP_ERR_INVALID_STATE;
        goto out;
    }

    ret = tef_dsp_ring_iq_poll_locked(true, out);
out:
    tef_state_unlock();
    return ret;
}

esp_err_t tef6686_get_capabilities(tef_capabilities_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    const bool v102 = (s_patch_version == TEF_VERSION_V102);
    const bool v205 = (s_patch_version == TEF_VERSION_V205);
    const bool valid = v102 || v205;

    out->patch_version = s_patch_version;
    out->supports_air_band = valid;
    out->supports_ssb = valid;
    out->supports_nfm = valid;
    out->supports_sam = valid;
    out->supports_sam_follow_carrier = valid;
    out->supports_tone_filter = valid;
    out->supports_custom_am_filters = valid;
    out->supports_custom_fm_filters = valid;
    out->supports_fm_1khz_step = valid;
    out->supports_polar_stereo = valid;
    out->polar_stereo_oirt_only = v102;
    out->polar_stereo_max_khz = v102 ? TEF_FREQ_OIRT_MAX_KHZ : TEF_FREQ_FM_RATED_MAX_KHZ;
    out->supports_rds2 = true;
    out->rds2_mutex_with_polar = true;
    tef_iq_caps_t iq_caps;
    if (valid && tef6686_iq_get_caps((uint16_t)s_patch_version, &iq_caps) == ESP_OK) {
        out->supports_iq = iq_caps.supported_modes_mask != 0;
    } else {
        out->supports_iq = false;
    }
    out->supports_fmsi = s_fmsi_supported;
    out->fmsi_unlocked = s_fmsi_unlocked;
    out->supports_mpx_spectrum = valid;
    out->supports_dsp_ring_iq = valid;
    out->dsp_ring_iq_experimental = v205;
    out->chip_model = s_original_device_id;
    out->active_device_id = s_active_device_id;
    out->am_filter_count = TEF6686_AM_FILTER_COUNT;
    out->am_filter_stock_count = 4;
    out->fm_filter_custom_count = TEF6686_FM_FILTER_CUSTOM_COUNT;
    out->am_min_hz = TEF_FREQ_AM_MIN_HZ;
    out->am_max_hz = TEF_FREQ_AM_MAX_HZ;
    out->fm_min_hz = TEF_FREQ_FM_MIN_HZ;
    out->fm_max_hz = TEF_FREQ_FM_MAX_HZ;
    out->air_min_hz = TEF_FREQ_AIR_MIN_HZ;
    out->air_max_hz = TEF_FREQ_AIR_MAX_HZ;
    out->oirt_min_khz = TEF_FREQ_OIRT_MIN_KHZ;
    out->oirt_max_khz = TEF_FREQ_OIRT_MAX_KHZ;
    return ESP_OK;
}

// --- Public API: Audio control ---

static esp_err_t tef_apply_effective_volume(int16_t base_db10)
{
    int32_t eff = (int32_t)base_db10 - (int32_t)tef_am_nr_cut_db10(&s_am_nr_state);
    if (eff < TEF6686_VOLUME_MIN_DB10) {
        eff = TEF6686_VOLUME_MIN_DB10;
    } else if (eff > TEF6686_VOLUME_MAX_DB10) {
        eff = TEF6686_VOLUME_MAX_DB10;
    }
    return tef_send_cmd(MOD_AUDIO, AUDIO_SET_VOLUME, 1, (int16_t)eff);
}

esp_err_t tef6686_set_volume_db10(int16_t volume_db10)
{
    if (volume_db10 < TEF6686_VOLUME_MIN_DB10) {
        volume_db10 = TEF6686_VOLUME_MIN_DB10;
    } else if (volume_db10 > TEF6686_VOLUME_MAX_DB10) {
        volume_db10 = TEF6686_VOLUME_MAX_DB10;
    }
    esp_err_t err = tef_apply_effective_volume(volume_db10);
    if (err == ESP_OK) {
        s_volume_db10 = volume_db10;
    }
    return err;
}

esp_err_t tef6686_set_mute(bool mute)
{
    if (s_mpx_mode) {
        tef_send_cmd(MOD_FM, RADIO_SET_SPECIALS, 1, mute ? 0 : 1);
    }
    esp_err_t err = tef_send_cmd(MOD_AUDIO, AUDIO_SET_MUTE, 1, mute ? 1 : 0);
    if (err == ESP_OK) {
        s_muted = mute;
    }
    return err;
}

esp_err_t tef6686_set_specials(uint16_t audio)
{
    esp_err_t err = tef_send_cmd(MOD_FM, RADIO_SET_SPECIALS, 1, audio);
    if (err == ESP_OK) {
        s_mpx_mode = (audio != 0);
        s_specials_value = audio;
    }
    return err;
}

esp_err_t tef6686_set_wavegen(bool on, int16_t amplitude, uint16_t freq)
{
    if (on) {
        tef_send_cmd(MOD_AUDIO, AUDIO_SET_INPUT, 1, 240);
        return tef_send_cmd(MOD_AUDIO, AUDIO_SET_WAVEGEN, 6, 5, 0, (int)(amplitude * 10), freq, (int)(amplitude * 10), freq);
    }
    tef_send_cmd(MOD_AUDIO, AUDIO_SET_INPUT, 1, 0);
    return tef_send_cmd(MOD_AUDIO, AUDIO_SET_WAVEGEN, 6, 0, 0, 0, 0, 0, 0);
}

esp_err_t tef6686_set_i2s_input(bool on)
{
    return tef_send_cmd(MOD_AUDIO, AUDIO_SET_INPUT, 1, on ? 32 : 0);
}

esp_err_t tef6686_set_i2s_output(uint32_t sample_rate_hz)
{
    uint16_t tef_sample_rate;

    switch (sample_rate_hz) {
        case 44100:
            tef_sample_rate = 4410;
            break;
        case 48000:
            tef_sample_rate = 4800;
            break;
        default:
            ESP_LOGE(TAG, "unsupported TEF I2S output sample rate: %" PRIu32, sample_rate_hz);
            return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = tef_send_cmd(
        MOD_AUDIO,
        AUDIO_SET_DIG_IO,
        5,
        TEF_AUDIO_SIG_IIS_SD_1,   // signal=33: I2S digital audio output IIS_SD_1
        TEF_AUDIO_DIG_MODE_OUT,   // mode=2: output
        TEF_AUDIO_DIG_FMT_I2S_16, // format=16: 16-bit I2S
        TEF_AUDIO_DIG_OP_MASTER,  // operation=256: master (drives BCK/WS)
        tef_sample_rate           // TEF API uses sample rate in 10 Hz units
    );
    if (err == ESP_OK) {
        s_i2s_output_rate = sample_rate_hz;
    }
    return err;
}

// --- Raw post-processing controls (Phase 3 IQ bypass helpers) ---

esp_err_t tef6686_set_highcut_max_fm(uint8_t mode, uint16_t limit)
{
    return tef_send_cmd(MOD_FM, RADIO_SET_HC_MAX, 2, mode, limit);
}

esp_err_t tef6686_set_highcut_min_fm(uint8_t mode, uint16_t limit)
{
    return tef_send_cmd(MOD_FM, RADIO_SET_HC_MIN, 2, mode, limit);
}

esp_err_t tef6686_set_highcut_max_am(uint8_t mode, uint16_t limit)
{
    return tef_send_cmd(MOD_AM, RADIO_SET_HC_MAX, 2, mode, limit);
}

esp_err_t tef6686_set_highcut_min_am(uint8_t mode, uint16_t limit)
{
    return tef_send_cmd(MOD_AM, RADIO_SET_HC_MIN, 2, mode, limit);
}

static bool tef_lowcut_args_valid(uint8_t mode, uint16_t limit)
{
    return mode <= 3U && tuner_dsp_lowcut_valid(limit);
}

esp_err_t tef6686_set_lowcut_max_fm(uint8_t mode, uint16_t limit)
{
    if (!tef_lowcut_args_valid(mode, limit)) {
        return ESP_ERR_INVALID_ARG;
    }
    return tef_send_cmd(MOD_FM, RADIO_SET_LC_MAX, 2, mode, limit);
}

esp_err_t tef6686_set_lowcut_min_fm(uint8_t mode, uint16_t limit)
{
    if (!tef_lowcut_args_valid(mode, limit)) {
        return ESP_ERR_INVALID_ARG;
    }
    return tef_send_cmd(MOD_FM, RADIO_SET_LC_MIN, 2, mode, limit);
}

esp_err_t tef6686_set_lowcut_max_am(uint8_t mode, uint16_t limit)
{
    if (!tef_lowcut_args_valid(mode, limit)) {
        return ESP_ERR_INVALID_ARG;
    }
    return tef_send_cmd(MOD_AM, RADIO_SET_LC_MAX, 2, mode, limit);
}

esp_err_t tef6686_set_lowcut_min_am(uint8_t mode, uint16_t limit)
{
    if (!tef_lowcut_args_valid(mode, limit)) {
        return ESP_ERR_INVALID_ARG;
    }
    return tef_send_cmd(MOD_AM, RADIO_SET_LC_MIN, 2, mode, limit);
}

esp_err_t tef6686_set_noise_blanker_am(uint8_t mode, uint16_t start)
{
    return tef_send_cmd(MOD_AM, RADIO_SET_NB, 2, mode, start);
}

esp_err_t tef6686_set_noise_blanker_audio_am(uint8_t mode, uint16_t start)
{
    return tef_send_cmd(MOD_AM, RADIO_SET_NB_AUDIO, 2, mode, start);
}

esp_err_t tef6686_set_output_source(uint16_t signal, uint16_t source)
{
    return tef_send_cmd(MOD_AUDIO, AUDIO_SET_OUTPUT_SRC, 2, signal, source);
}

esp_err_t tef6686_set_raw_volume_db10(int16_t db10)
{
    if (db10 < -600 || db10 > 240) {
        return ESP_ERR_INVALID_ARG;
    }
    return tef_send_cmd(MOD_AUDIO, AUDIO_SET_VOLUME, 1, db10);
}

esp_err_t tef6686_set_raw_mute(bool muted)
{
    return tef_send_cmd(MOD_AUDIO, AUDIO_SET_MUTE, 1, muted ? 1 : 0);
}

esp_err_t tef6686_set_audio_source_ptrs(uint16_t left_addr, uint16_t right_addr)
{
    if (!s_initialized ||
        (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205)) {
        return ESP_ERR_INVALID_STATE;
    }
    const bool v102 = (s_patch_version == TEF_VERSION_V102);
    const uint16_t audio = v102 ? 0x0751 : 0x18FC;
    esp_err_t err = tef_write_memory_now(audio, left_addr);
    if (err != ESP_OK) {
        return err;
    }
    return tef_write_memory_now((uint16_t)(audio + 1), right_addr);
}

esp_err_t tef6686_restore_audio_source_ptrs(void)
{
    if (!s_initialized ||
        (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205)) {
        return ESP_ERR_INVALID_STATE;
    }
    const bool v102 = (s_patch_version == TEF_VERSION_V102);
    return tef6686_set_audio_source_ptrs(v102 ? 0x08F9 : 0x18AD,
                                         v102 ? 0x08FA : 0x18AE);
}

// --- Experimental IQ over soundcard (Phase 3) ---

static esp_err_t tef_iq_patch_load_raw(tef_iq_mode_t mode, bool fast)
{
    if (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205) {
        return ESP_ERR_INVALID_STATE;
    }
    tef_patch_transport_t transport = {
        .ctx = NULL,
        .write = tef_patch_transport_write,
        .delay_ms = tef_patch_transport_delay,
    };
    tef_i2c_lock();
    esp_err_t err = tef_patch_send_iq((uint16_t)s_patch_version, mode, fast, &transport);
    tef_i2c_unlock();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "IQ patch load failed: version=V%d mode=%s fast=%d err=%s",
                 s_patch_version, tef6686_iq_mode_name(mode), fast ? 1 : 0,
                 esp_err_to_name(err));
        return err;
    }
    s_patch_variant = TEF_PATCH_IQ;
    s_patch_shared = false;
    s_patch_generation++;
    tef_dsp_ring_iq_init(&s_dsp_ring_iq);
    tef_own_filters_gone();
    tef_polar_reset_state();
    s_mpx_hook_armed = false;
    s_tuned_am = 0;
    s_last_fine_tuned = 0;
    s_station_fine = 0;
    s_fine = 0;
    s_fm_khz_valid = false;
    s_sam_mode = false;
    s_lower_side = false;
    s_mirrored = false;
    tef_am_nr_init(&s_am_nr_state);
    tef_cnr_reset(&s_cnr_state);
    s_am_nr_last_us = 0;
    s_ssb_agc_cell_written = false;
    return ESP_OK;
}

static esp_err_t tef_iq_rollback_normal(void)
{
    esp_err_t err = tef_patch_load_locked(TEF_PATCH_NORMAL, true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "IQ rollback fast NORMAL reload failed (%s), retrying slow",
                 esp_err_to_name(err));
        err = tef_patch_load_locked(TEF_PATCH_NORMAL, false);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "IQ rollback NORMAL reload failed: %s", esp_err_to_name(err));
    }
    return err;
}

static esp_err_t tef_iq_load_image(tef_iq_mode_t mode)
{
    tef_i2c_lock();
    esp_err_t err = tef_send_cmd(MOD_AUDIO, AUDIO_SET_MUTE, 1, 1);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "IQ pre-mute failed: %s", esp_err_to_name(err));
        goto out;
    }
    bool fast = true;
    err = tef_iq_patch_load_raw(mode, true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "IQ fast patch load failed, retrying slow: %s", esp_err_to_name(err));
        fast = false;
        err = tef_iq_patch_load_raw(mode, false);
        if (err != ESP_OK) {
            goto out;
        }
    }
    err = tef_init_clock(s_xtal_type, fast);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "IQ clock init failed: %s", esp_err_to_name(err));
        goto out;
    }
    err = tef6686_set_power(true);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "IQ power on failed: %s", esp_err_to_name(err));
        goto out;
    }
    vTaskDelay(pdMS_TO_TICKS(fast ? 10 : 100));
    err = tef_load_init_tab();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "IQ init table failed: %s", esp_err_to_name(err));
        goto out;
    }
    // Dual audio route (DAC L/R + optional IIS_SD_1 Set_Output_Source/Set_Dig_IO)
    // is applied once in tef_disable_postprocessing_for_raw() right after image load.
    err = ESP_OK;
out:
    tef_i2c_unlock();
    return err;
}

// Enable the patched AM detector in the X[0EA0] LUT vector table while keeping
// SSB AGC/NFM/tone/half entries off, mirroring upstream Tuner_Patch_Mode().
static esp_err_t tef_iq_enable_detector(const tef_iq_cells_t *cells)
{
    const bool v102 = (cells->chip_version == 102);
    const uint16_t entries[5][2] = {
        {cells->lut_detector_entry, cells->lut_off},
        {(uint16_t)(v102 ? 36 : 48), cells->lut_off},
        {cells->lut_gain_entry, cells->lut_off},
        {cells->lut_detector_entry, cells->lut_detector_on},
        {(uint16_t)(v102 ? 61 : 27), cells->lut_off},
    };
    for (int i = 0; i < 5; i++) {
        esp_err_t err = tef_write_memory_now((uint16_t)(cells->lut_base + entries[i][0]),
                                             entries[i][1]);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "IQ detector LUT write failed: entry=%u addr=0x%04X err=%s",
                     (unsigned)entries[i][0], cells->lut_base + entries[i][0],
                     esp_err_to_name(err));
            return err;
        }
    }
    return ESP_OK;
}

// Shared by IQ and DISC: bypass all TEF audio post-processing, set 0 dB and
// keep both analog L/R DAC and digital I2S (when configured) simultaneously
// unmuted. Raw writes are used so tracked legacy state survives for exit.
static esp_err_t tef_disable_postprocessing_for_raw(tef_audio_route_mode_t route_mode)
{
    esp_err_t err;

    err = tef6686_set_softmute_fm(false);
    if (err != ESP_OK) return err;
    // Raw write so cached s_softmute_am_value survives IQ/DISC exit restore.
    err = tef_send_cmd(MOD_AM, RADIO_SET_SOFTMUTE, 2, 0, 250);
    if (err != ESP_OK) return err;
    err = tef6686_set_highcut_max_fm(0, 7000);
    if (err != ESP_OK) return err;
    err = tef6686_set_highcut_min_fm(0, 7000);
    if (err != ESP_OK) return err;
    err = tef6686_set_highcut_max_am(0, 7000);
    if (err != ESP_OK) return err;
    err = tef6686_set_highcut_min_am(0, 7000);
    if (err != ESP_OK) return err;
    err = tef6686_set_lowcut_max_fm(0, 100);
    if (err != ESP_OK) return err;
    err = tef6686_set_lowcut_min_fm(0, 20);
    if (err != ESP_OK) return err;
    err = tef6686_set_lowcut_max_am(0, 100);
    if (err != ESP_OK) return err;
    err = tef6686_set_lowcut_min_am(0, 20);
    if (err != ESP_OK) return err;
    err = tef6686_set_fm_noise_blanker(0);
    if (err != ESP_OK) return err;
    err = tef6686_set_noise_blanker_am(0, 1000);
    if (err != ESP_OK) return err;
    err = tef6686_set_noise_blanker_audio_am(0, 1000);
    if (err != ESP_OK) return err;
    err = tef6686_set_am_cochannel(0, 0);
    if (err != ESP_OK) return err;
    if (route_mode != TEF_ROUTE_MODE_IQ_STEREO) {
        err = tef6686_set_mono(true);
        if (err != ESP_OK) return err;
    }
    err = tef6686_set_mph_suppression(false);
    if (err != ESP_OK) return err;
    err = tef6686_set_channel_eq(false);
    if (err != ESP_OK) return err;
    err = tef6686_set_high_cut_offset(0);
    if (err != ESP_OK) return err;
    // Bypass stereo blend and FMSI directly without overwriting tracked state.
    err = tef_send_cmd(MOD_FM, RADIO_SET_ST_LEVEL, 3, 0, 0, 60);
    if (err != ESP_OK) return err;
    err = tef_send_cmd(MOD_FM, RADIO_SET_ST_NOISE, 3, 0, 240, 200);
    if (err != ESP_OK) return err;
    err = tef_send_cmd(MOD_FM, RADIO_SET_ST_MPH, 3, 0, 240, 200);
    if (err != ESP_OK) return err;
    err = tef6686_set_st_hi_blend_offset(0);
    if (err != ESP_OK) return err;
    err = tef_send_cmd(MOD_FM, RADIO_SET_SI, 1, 0);
    if (err != ESP_OK) return err;
    err = tef6686_set_deemphasis(0);
    if (err != ESP_OK) return err;
    err = tef6686_set_raw_volume_db10(0);
    if (err != ESP_OK) return err;
    err = tef_apply_audio_route(route_mode, false);
    if (err != ESP_OK) return err;
    // Raw write so tracked MPX specials state survives for exit restore.
    err = tef_send_cmd(MOD_FM, RADIO_SET_SPECIALS, 1, 0);
    if (err != ESP_OK) return err;
    return ESP_OK;
}

static bool tef_iq_offset_choice_valid(const tef_iq_caps_t *caps, int32_t offset_hz)
{
    for (uint8_t i = 0; i < caps->offset_choice_count; i++) {
        if (caps->offset_choices_hz[i] == offset_hz) {
            return true;
        }
    }
    return false;
}

static esp_err_t tef_iq_memory_enter_locked(void)
{
    // Continuous memory-IQ mode uses the L15 live-hook slot with the
    // continuous variant table and routes X[1EF0]=I / X[1EF1]=Q to audio.
    if (!s_initialized ||
        (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205)) {
        return ESP_ERR_INVALID_STATE;
    }
    if (tef_fm_demod_path() || s_polar_active) {
        return ESP_ERR_INVALID_STATE;
    }
    const bool is_air = (s_current_band == TEF_BAND_AIR);
    const bool is_nfm = (s_demod == TEF_DEMOD_NFM);
    const bool is_ssb = (s_demod != TEF_DEMOD_AM && s_demod != TEF_DEMOD_NFM);
    const tef_patch_variant_t want_var =
        (tef_patch_variant_t)((is_air ? TEF_PATCH_AIR : TEF_PATCH_NORMAL) |
                              (is_nfm ? TEF_PATCH_NFM : (is_ssb ? TEF_PATCH_SSB : 0)) |
                              TEF_PATCH_LIVE_AUDIO);
    const uint32_t saved_freq_hz = s_current_freq_hz ? s_current_freq_hz : (s_current_freq * 1000U);
    const tef_demod_t saved_demod = s_demod;
    const int32_t saved_pitch = s_last_cw_pitch_hz;
    const bool saved_rev = s_last_cw_reverse;
    const int32_t saved_shift = s_last_rtty_shift_hz;
    bool reloaded = false;

    tef_dsp_ring_iq_stop_locked();
    if (s_patch_variant != want_var) {
        esp_err_t err = tef_patch_load_locked(want_var, true);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Memory IQ fast patch load failed (var=0x%X), retrying slow: %s",
                     (unsigned)want_var, esp_err_to_name(err));
            err = tef_patch_load_locked(want_var, false);
        }
        if (err != ESP_OK) {
            return err;
        }
        reloaded = true;
        err = tef_tune_hz_locked(saved_freq_hz, saved_demod, saved_pitch, saved_rev,
                                 saved_shift, true);
        if (err != ESP_OK) {
            goto rollback;
        }
        if (s_patch_variant != want_var) {
            ESP_LOGE(TAG, "Memory IQ patch invariant broken: got=0x%X want=0x%X",
                     (unsigned)s_patch_variant, (unsigned)want_var);
            goto rollback;
        }
        vTaskDelay(pdMS_TO_TICKS(15) + 1U);
    }
    if (!s_dsp_ring_iq.armed || s_dsp_ring_iq.generation != s_patch_generation ||
        s_dsp_ring_iq.nfm != is_nfm || s_dsp_ring_iq.ssb_patch != is_ssb) {
        if (!tef_dsp_ring_iq_audio_begin(&s_dsp_ring_iq, &s_dsp_ring_iq_ops,
                                     (uint16_t)s_patch_version, s_patch_generation,
                                     is_nfm, is_ssb)) {
            ESP_LOGW(TAG, "Memory IQ arm failed: code=%d chip=V%d var=0x%X",
                     s_dsp_ring_iq.last_error, (int)s_patch_version, (unsigned)s_patch_variant);
            goto rollback;
        }
    }
    {
        tef_iq_cells_t cells;
        esp_err_t err = tef6686_iq_get_state_cells((uint16_t)s_patch_version, &cells);
        if (err != ESP_OK) {
            goto rollback;
        }
        err = tef_disable_postprocessing_for_raw(TEF_ROUTE_MODE_IQ_STEREO);
        if (err == ESP_OK) {
            err = tef6686_set_audio_source_ptrs(cells.memory_iq_i_cell,
                                                cells.memory_iq_q_cell);
        }
        if (err != ESP_OK) {
            tef_dsp_ring_iq_stop_locked();
            goto rollback;
        }
    }
    ESP_LOGI(TAG, "Memory IQ audio entered: chip=V%d var=0x%X nfm=%d ssb=%d "
             "[continuous hook, UNVERIFIED_ON_SILICON]",
             (int)s_patch_version, (unsigned)s_patch_variant,
             is_nfm ? 1 : 0, is_ssb ? 1 : 0);
    return ESP_OK;

rollback:
    tef_dsp_ring_iq_stop_locked();
    if (reloaded || (s_patch_variant & TEF_PATCH_LIVE_AUDIO) != 0) {
        (void)tef_iq_rollback_normal();
    }
    return ESP_ERR_INVALID_RESPONSE;
}

static esp_err_t tef_iq_enter_locked(tef_iq_mode_t mode, int32_t offset_hz, uint8_t am_filter_choice)
{
    if (!s_initialized ||
        (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205)) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_iq_active || s_disc_active) {
        return ESP_ERR_INVALID_STATE;
    }
    tef_dsp_ring_iq_stop_locked();
    if (mode == TEF_IQ_OFF || (unsigned)mode > (unsigned)TEF_IQ_MEMORY) {
        return ESP_ERR_INVALID_ARG;
    }
    if (am_filter_choice > TEF6686_AM_FILTER_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    tef_iq_caps_t caps;
    esp_err_t err = tef6686_iq_get_caps((uint16_t)s_patch_version, &caps);
    if (err != ESP_OK) {
        return err;
    }
    if ((caps.supported_modes_mask & TEF_IQ_MODE_BIT(mode)) == 0) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (mode == TEF_IQ_MEMORY) {
        if (offset_hz != 0) {
            return ESP_ERR_INVALID_ARG;
        }
        err = tef_iq_memory_enter_locked();
        if (err != ESP_OK) {
            return err;
        }
        s_iq_active = true;
        s_iq_mode = mode;
        s_iq_offset_hz = 0;
        s_iq_am_filter_choice = am_filter_choice;
        s_iq_shift = 0;
        // Continuous memory IQ has not been measured on silicon yet.
        s_iq_draft = true;
        return ESP_OK;
    }
    if (mode == TEF_IQ_LOWIF12) {
        if (offset_hz != TEF6686_IQ_LOWIF12_OFFSET_HZ) {
            return ESP_ERR_INVALID_ARG;
        }
    } else if (mode == TEF_IQ_STEREO_OFFSET) {
        if (!tef_iq_offset_choice_valid(&caps, offset_hz)) {
            return ESP_ERR_INVALID_ARG;
        }
    } else if (offset_hz != 0) {
        return ESP_ERR_INVALID_ARG;
    }
    // IQ reuses the AM detector; only LW/MW/SW (plain AM) is a valid entry.
    if (s_current_band != TEF_BAND_LW && s_current_band != TEF_BAND_MW &&
        s_current_band != TEF_BAND_SW) {
        ESP_LOGE(TAG, "IQ requires an AM/LW/MW/SW band (current band=%s)",
                 tef_band_name(s_current_band));
        return ESP_ERR_INVALID_STATE;
    }

    tef_iq_patch_tables_t tables;
    err = tef6686_iq_get_patch_tables((uint16_t)s_patch_version, mode, &tables);
    if (err != ESP_OK) {
        return err;
    }
    tef_iq_cells_t cells;
    err = tef6686_iq_get_state_cells((uint16_t)s_patch_version, &cells);
    if (err != ESP_OK) {
        return err;
    }

    const bool mirrored = ((uint64_t)s_current_freq * 1000ULL >= (uint64_t)TEF_RF_SPLIT_HZ);
    const int32_t shift = tef6686_iq_calc_shift_for_offset_hz(offset_hz, TEF_SAMPLE_RATE,
                                                              mirrored);
    if (shift == TEF6686_IQ_PHASE_SHIFT_INVALID) {
        ESP_LOGE(TAG, "IQ shift invalid: offset=%" PRId32 " Hz mirrored=%d",
                 offset_hz, mirrored ? 1 : 0);
        return ESP_ERR_INVALID_ARG;
    }
    const uint32_t saved_freq_khz = s_current_freq;

    err = tef_iq_load_image(mode);
    if (err != ESP_OK) {
        (void)tef_iq_rollback_normal();
        return err;
    }

    tef_audio_route_mode_t route_mode = (mode == TEF_IQ_LOWIF12)
                                        ? TEF_ROUTE_MODE_LOWIF12
                                        : TEF_ROUTE_MODE_IQ_STEREO;
    err = tef_disable_postprocessing_for_raw(route_mode);
    if (err == ESP_OK) {
        err = tef_iq_enable_detector(&cells);
    }
    if (err == ESP_OK) {
        const uint8_t filter_choice = am_filter_choice ? am_filter_choice
                                                       : (uint8_t)13; // 12 kHz row
        err = tef6686_set_am_filter(filter_choice);
    }
    if (err == ESP_OK) {
        // ROM Tune_To(mode=5) validates 16384+shift as a frequency, which
        // rejects +/-12 kHz low-IF shifts; write the detector cell directly.
        err = tef_write_memory_now(cells.shift_cell, (uint16_t)(int16_t)shift);
    }
    if (err == ESP_OK) {
        err = tef_write_memory_now(cells.shift_input, 0);
    }
    if (err == ESP_OK) {
        err = tef_write_memory_now(cells.sam_switch, 0);
    }
    if (err == ESP_OK) {
        err = tef_tune_to_am_common((uint16_t)saved_freq_khz);
    }
    if (err == ESP_OK) {
        if (mode == TEF_IQ_LOWIF12) {
            // Real low-IF uses the normal detector sound cell path.
            err = tef6686_restore_audio_source_ptrs();
        } else {
            // Stereo IQ: L = I output cell, R = Q output cell.
            err = tef6686_set_audio_source_ptrs(cells.iq_out_l, cells.iq_out_r);
        }
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "IQ enter failed (mode=%s offset=%" PRId32 "), rolling back NORMAL: %s",
                 tef6686_iq_mode_name(mode), offset_hz, esp_err_to_name(err));
        (void)tef_iq_rollback_normal();
        return err;
    }

    s_current_freq = saved_freq_khz;
    s_mirrored = mirrored;
    s_iq_active = true;
    s_iq_mode = mode;
    s_iq_offset_hz = offset_hz;
    s_iq_am_filter_choice = am_filter_choice;
    s_iq_shift = shift;
    s_iq_draft = tables.draft;
    ESP_LOGI(TAG, "IQ entered: mode=%s offset=%" PRId32 " Hz shift=%" PRId32
             " filter=%u draft=%d (experimental)%s",
             tef6686_iq_mode_name(mode), offset_hz, shift,
             am_filter_choice ? (unsigned)am_filter_choice : 13U,
             tables.draft ? 1 : 0,
             tables.draft ? " [DRAFT/UNVERIFIED_ON_SILICON]" : "");
    return ESP_OK;
}

esp_err_t tef6686_iq_enter(tef_iq_mode_t mode, int32_t offset_hz, uint8_t am_filter_choice)
{
    tef_state_lock();
    esp_err_t err = tef_iq_enter_locked(mode, offset_hz, am_filter_choice);
    tef_state_unlock();
    return err;
}

esp_err_t tef6686_iq_exit(void)
{
    tef_state_lock();
    if (!s_iq_active) {
        tef_state_unlock();
        return ESP_OK;
    }
    // Clear first so patch reload is allowed and the event task stops reasserting pointers.
    s_iq_active = false;
    esp_err_t first_err = ESP_OK;
    esp_err_t err = tef6686_restore_audio_source_ptrs();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "IQ audio pointer restore failed: %s", esp_err_to_name(err));
        first_err = err;
    }
    err = tef_patch_load_locked(TEF_PATCH_NORMAL, true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "IQ exit fast NORMAL reload failed (%s), retrying slow",
                 esp_err_to_name(err));
        err = tef_patch_load_locked(TEF_PATCH_NORMAL, false);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "IQ exit NORMAL reload failed: %s", esp_err_to_name(err));
        if (first_err == ESP_OK) {
            first_err = err;
        }
    }
    s_iq_mode = TEF_IQ_OFF;
    s_iq_offset_hz = 0;
    s_iq_am_filter_choice = 0;
    s_iq_shift = 0;
    s_iq_draft = false;
    ESP_LOGI(TAG, "IQ exited: restored NORMAL patch (err=%s)", esp_err_to_name(first_err));
    tef_state_unlock();
    return first_err;
}

esp_err_t tef6686_iq_get_status(tef_iq_status_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    out->active = s_iq_active;
    out->mode = s_iq_mode;
    out->offset_hz = s_iq_offset_hz;
    out->am_filter_choice = s_iq_am_filter_choice;
    out->shift = s_iq_shift;
    out->draft = s_iq_active && s_iq_draft;
    return ESP_OK;
}

esp_err_t tef6686_iq_poll_ptrs(void)
{
    if (!s_iq_active) {
        return ESP_OK;
    }
    const bool memory = (s_iq_mode == TEF_IQ_MEMORY);
    if (!memory && s_iq_mode != TEF_IQ_STEREO_OFFSET && s_iq_mode != TEF_IQ_ZERO_IF) {
        return ESP_OK;
    }
    if (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205) {
        return ESP_ERR_INVALID_STATE;
    }
    tef_iq_cells_t cells;
    esp_err_t err = tef6686_iq_get_state_cells((uint16_t)s_patch_version, &cells);
    if (err != ESP_OK) {
        return err;
    }
    const uint16_t want_l = memory ? cells.memory_iq_i_cell : cells.iq_out_l;
    const uint16_t want_r = memory ? cells.memory_iq_q_cell : cells.iq_out_r;
    uint16_t left = 0;
    uint16_t right = 0;
    err = tef6686_read_memory_now(cells.audio_left_ptr, &left);
    if (err != ESP_OK) {
        return err;
    }
    err = tef6686_read_memory_now(cells.audio_right_ptr, &right);
    if (err != ESP_OK) {
        return err;
    }
    if (left == want_l && right == want_r) {
        return ESP_OK;
    }
    return tef6686_set_audio_source_ptrs(want_l, want_r);
}

// --- Discriminator tap (DISC) ---

static esp_err_t tef_disc_rollback_normal(void)
{
    esp_err_t err = tef_patch_load_locked(TEF_PATCH_NORMAL, true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "DISC rollback fast NORMAL reload failed (%s), retrying slow",
                 esp_err_to_name(err));
        err = tef_patch_load_locked(TEF_PATCH_NORMAL, false);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "DISC rollback NORMAL reload failed: %s", esp_err_to_name(err));
    }
    return err;
}

static bool tef_disc_fm_bw_valid(uint16_t bw_khz)
{
    return bw_khz == 28 || bw_khz == 32 || bw_khz == 36 ||
           bw_khz == 42 || bw_khz == 48;
}

static esp_err_t tef_disc_enter_locked(bool use_fm_28k_path, uint16_t am_bw_choice)
{
    if (!s_initialized ||
        (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205)) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_iq_active || s_disc_active) {
        return ESP_ERR_INVALID_STATE;
    }
    tef_dsp_ring_iq_stop_locked();

    const uint32_t freq_hz = s_current_freq_hz ? s_current_freq_hz
                                               : s_current_freq * 1000U;
    if (freq_hz == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    const uint16_t am_choice = am_bw_choice ? am_bw_choice : 13U;
    if (!use_fm_28k_path) {
        if (am_choice < 1 || am_choice > TEF6686_AM_FILTER_COUNT) {
            return ESP_ERR_INVALID_ARG;
        }
        const bool air = freq_hz >= TEF_FREQ_AIR_MIN_HZ &&
                         freq_hz <= TEF_FREQ_AIR_MAX_HZ;
        const bool am = freq_hz >= TEF_FREQ_AM_MIN_HZ &&
                        freq_hz <= TEF_FREQ_AM_MAX_HZ;
        if (!air && !am) {
            ESP_LOGE(TAG, "DISC NFM path unsupported for %" PRIu32 " Hz", freq_hz);
            return ESP_ERR_INVALID_ARG;
        }
        if (!air && (freq_hz % 10U) != 0) {
            return ESP_ERR_INVALID_ARG;
        }
    } else {
        if (freq_hz < TEF_FREQ_FM_MIN_HZ || freq_hz > TEF_FREQ_FM_MAX_HZ ||
            (freq_hz % 1000U) != 0) {
            ESP_LOGE(TAG, "DISC FM path unsupported for %" PRIu32 " Hz", freq_hz);
            return ESP_ERR_INVALID_ARG;
        }
    }

    esp_err_t err = tef_send_cmd(MOD_AUDIO, AUDIO_SET_MUTE, 1, 1);
    if (err != ESP_OK) {
        return err;
    }
    err = tef_send_cmd(MOD_FM, RADIO_SET_SPECIALS, 1, 0);
    if (err != ESP_OK) {
        goto fail;
    }
    if ((s_patch_variant & TEF_PATCH_POLAR) != 0) {
        err = tef_patch_load_locked(TEF_PATCH_NORMAL, true);
        if (err != ESP_OK) {
            goto fail;
        }
    }

    if (!use_fm_28k_path) {
        err = tef6686_tune_hz(freq_hz, TEF_DEMOD_NFM, 0, false, 0);
        if (err != ESP_OK) {
            goto fail;
        }
        err = tef_disable_postprocessing_for_raw(TEF_ROUTE_MODE_DISC);
        if (err != ESP_OK) {
            goto fail;
        }
        err = tef6686_set_am_filter(am_choice);
        if (err != ESP_OK) {
            goto fail;
        }
    } else {
        err = tef6686_tune_hz(freq_hz, TEF_DEMOD_WFM, 0, false, 0);
        if (err != ESP_OK) {
            goto fail;
        }
        err = tef6686_set_fm_filter_custom(28);
        if (err != ESP_OK) {
            goto fail;
        }
        err = tef_disable_postprocessing_for_raw(TEF_ROUTE_MODE_DISC);
        if (err != ESP_OK) {
            goto fail;
        }
    }

    s_disc_active = true;
    s_disc_fm_path = use_fm_28k_path;
    s_disc_fm_bw_khz = use_fm_28k_path ? 28U : 0U;
    s_disc_am_filter_choice = use_fm_28k_path ? 0U : am_choice;
    ESP_LOGI(TAG, "DISC entered: path=%s bw=%u kHz freq=%" PRIu32 " Hz",
             use_fm_28k_path ? "fm" : "nfm",
             use_fm_28k_path ? 28U
                             : (unsigned)(tef6686_get_am_filter_width(am_choice) / 10U),
             freq_hz);
    return ESP_OK;

fail:
    ESP_LOGE(TAG, "DISC enter failed (%s path, freq=%" PRIu32 " Hz): %s; rolling back NORMAL",
             use_fm_28k_path ? "fm" : "nfm", freq_hz, esp_err_to_name(err));
    (void)tef_disc_rollback_normal();
    return err;
}

esp_err_t tef6686_disc_enter(bool use_fm_28k_path, uint16_t am_bw_choice)
{
    tef_state_lock();
    esp_err_t err = tef_disc_enter_locked(use_fm_28k_path, am_bw_choice);
    tef_state_unlock();
    return err;
}

esp_err_t tef6686_disc_set_fm_bw(uint16_t fm_bw_khz)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_disc_active || !s_disc_fm_path) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!tef_disc_fm_bw_valid(fm_bw_khz)) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = tef6686_set_fm_filter_custom(fm_bw_khz);
    if (err == ESP_OK) {
        s_disc_fm_bw_khz = fm_bw_khz;
        ESP_LOGI(TAG, "DISC FM filter set to %u kHz", fm_bw_khz);
    }
    return err;
}

esp_err_t tef6686_disc_exit(void)
{
    tef_state_lock();
    if (!s_disc_active) {
        tef_state_unlock();
        return ESP_OK;
    }
    s_disc_active = false;
    esp_err_t err = tef_patch_load_locked(TEF_PATCH_NORMAL, true);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "DISC exit fast NORMAL reload failed (%s), retrying slow",
                 esp_err_to_name(err));
        err = tef_patch_load_locked(TEF_PATCH_NORMAL, false);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "DISC exit NORMAL reload failed: %s", esp_err_to_name(err));
    }
    s_disc_fm_path = false;
    s_disc_fm_bw_khz = 0;
    s_disc_am_filter_choice = 0;
    ESP_LOGI(TAG, "DISC exited: restored NORMAL patch (err=%s)", esp_err_to_name(err));
    tef_state_unlock();
    return err;
}

bool tef6686_is_disc_active(void)
{
    return s_disc_active;
}

// --- Public API: FM signal processing ---

esp_err_t tef6686_set_bandwidth_fm(uint16_t bandwidth_khz)
{
    esp_err_t err = tef_send_cmd(MOD_FM, RADIO_SET_BANDWIDTH, 2, 0, (int)(bandwidth_khz * 10));
    if (err == ESP_OK) {
        s_fm_own_width = 0;
    }
    return err;
}

esp_err_t tef6686_set_bandwidth_fm_auto(void)
{
    // Prime the FM IF filter to nominal 236 kHz fixed bandwidth before enabling
    // automatic control. Exiting custom narrow slots (0x0B3B/0x0B4D) or tuning
    // into a strong +/-75 kHz modulated FM station while still at 56 kHz creates
    // self-induced WAM/USN clipping that latches TEF6686 auto-BW at 56 kHz.
    esp_err_t err = tef_send_cmd(MOD_FM, RADIO_SET_BANDWIDTH, 2, 0, 2360);
    if (err != ESP_OK) {
        return err;
    }
    s_fm_own_width = 0;
    vTaskDelay(pdMS_TO_TICKS(12));
    err = tef_send_cmd(MOD_FM, RADIO_SET_BANDWIDTH, 4, 1, 3110, 1000, 1000);
    return err;
}

esp_err_t tef6686_set_fm_filter_custom(uint16_t bw_khz)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    uint8_t own = 0;
    while (own < TEF6686_FM_FILTER_CUSTOM_COUNT && s_fm_own_widths[own] != bw_khz) {
        own++;
    }
    if (own == TEF6686_FM_FILTER_CUSTOM_COUNT) {
        s_fm_own_width = 0;
        uint16_t stock_bw = (bw_khz < 56) ? 56 : bw_khz;
        return tef6686_set_bandwidth_fm(stock_bw);
    }

    const bool v102 = (s_patch_version == TEF_VERSION_V102);
    uint8_t record = (s_fm_record[0] == bw_khz) ? 0 :
                     (s_fm_record[1] == bw_khz) ? 1 : 2;
    esp_err_t err = ESP_OK;
    if (record == 2) {
        record = s_fm_record_last ? 0 : 1;
        uint16_t address = (uint16_t)((v102 ? 0x114C : 0x1209) + 30 * (17 + record));
        err = tef_write_memory_now(address, 0);
        if (err != ESP_OK) {
            return err;
        }
        for (uint8_t i = 0; i < 28; i++) {
            err = tef_write_memory_now((uint16_t)(address + 1 + i),
                                       (uint16_t)s_fm_own[own][i]);
            if (err != ESP_OK) {
                return err;
            }
        }
        s_fm_record[record] = bw_khz;
    }
    s_fm_record_last = record;

    if (s_fm_own_width == 0) {
        // The tuner sets its own choice shortly after the bandwidth command;
        // start from a known stock record before selecting the custom one.
        err = tef_send_cmd(MOD_FM, RADIO_SET_BANDWIDTH, 2, 0, 560);
        if (err != ESP_OK) {
            return err;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    const uint16_t choice = v102 ? 0x0B4D : 0x0BC2;
    const uint16_t request = v102 ? 0x0B3B : 0x0BAF;
    const uint16_t wanted = (uint16_t)(17 + record);
    uint16_t now = 0;
    for (int i = 0; i < 3 && now != wanted; i++) {
        err = tef_write_memory_now(request, wanted);
        if (err != ESP_OK) {
            return err;
        }
        err = tef_write_memory_now(choice, wanted);
        if (err != ESP_OK) {
            return err;
        }
        vTaskDelay(pdMS_TO_TICKS(3));
        err = tef6686_read_memory_now(choice, &now);
        if (err != ESP_OK) {
            return err;
        }
    }
    if (now != wanted) {
        ESP_LOGW(TAG, "Custom FM filter %u kHz selection readback=0x%04X wanted=%u",
                 bw_khz, now, wanted);
    }
    s_fm_own_width = (int16_t)bw_khz;
    return ESP_OK;
}

esp_err_t tef6686_extend_bandwidth(bool on)
{
    return tef_send_cmd(MOD_FM, RADIO_SET_BW_OPTIONS, 1, on ? 660 : 950);
}

esp_err_t tef6686_set_deemphasis(uint16_t timeconstant)
{
    return tef_send_cmd(MOD_FM, RADIO_SET_DEEMPH, 1, (int)(timeconstant * 10U));
}

esp_err_t tef6686_set_agc(uint8_t agc)
{
    return tef_send_cmd(MOD_FM, RADIO_SET_RFAGC, 2, (int)(agc * 10), 0);
}

esp_err_t tef6686_set_softmute_fm(bool on)
{
    return tef_send_cmd(MOD_FM, RADIO_SET_SOFTMUTE, 2, on ? 1 : 0, 200);
}

esp_err_t tef6686_set_mono(bool mono)
{
    return tef_send_cmd(MOD_FM, RADIO_SET_ST_MIN, 1, mono ? 2 : 0);
}

static esp_err_t tef_send_antenna_attenuation_locked(uint8_t db)
{
    if (s_demod == TEF_DEMOD_WFM) {
        return tef_send_cmd(MOD_FM, RADIO_SET_ANTENNA, 2, (int)db * 10, 420);
    }
    return tef_send_cmd(MOD_AM, RADIO_SET_ANTENNA, 1, (int)db * 10);
}

esp_err_t tef6686_set_attenuation(uint8_t db)
{
    uint8_t aligned = (uint8_t)(((unsigned)db + 3U) / 6U * 6U);
    if (aligned > 36U) {
        aligned = 36U;
    }
    tef_state_lock();
    esp_err_t err;
    if (!s_initialized || s_iq_active || s_disc_active) {
        err = ESP_ERR_INVALID_STATE;
    } else {
        err = tef_send_antenna_attenuation_locked(aligned);
        if (err == ESP_OK) {
            s_attenuation_db = aligned;
        }
    }
    tef_state_unlock();
    return err;
}

esp_err_t tef6686_set_offset(int8_t offset)
{
    if (!tuner_dsp_fm_level_offset_valid(offset)) {
        return ESP_ERR_INVALID_ARG;
    }
    // Upstream devTEF_Radio_Set_LevelOffset(offset * 10) sends (offset - 7 dB).
    return tef_send_cmd(MOD_FM, RADIO_SET_LEVEL_OFF, 1, (int)(offset * 10) - 70);
}

esp_err_t tef6686_set_fm_noise_blanker(uint16_t start)
{
    if (!tuner_dsp_fm_nb_valid(start)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (start == 0) {
        return tef_send_cmd(MOD_FM, RADIO_SET_NB, 2, 0, 1000);
    }
    return tef_send_cmd(MOD_FM, RADIO_SET_NB, 2, 1, (int)(start * 10));
}

esp_err_t tef6686_set_high_cut_level(uint16_t limit)
{
    if (!tuner_dsp_highcut_level_valid(limit)) {
        return ESP_ERR_INVALID_ARG;
    }
    return tef_send_cmd(MOD_FM, RADIO_SET_HC_MAX, 2, 1, (int)(limit * 100));
}

esp_err_t tef6686_set_high_cut_offset(uint8_t start)
{
    if (!tuner_dsp_highcut_offset_valid(start)) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t mode = (start == 0) ? 0 : 3;
    tef_send_cmd(MOD_FM, RADIO_SET_HC_LEVEL, 3, mode, (int)(start * 10), 300);
    tef_send_cmd(MOD_FM, RADIO_SET_HC_NOISE, 3, mode, 360, 300);
    return tef_send_cmd(MOD_FM, RADIO_SET_HC_MPH, 3, mode, 360, 300);
}

static esp_err_t tef_apply_stereo_level_hw(void)
{
    uint8_t mode;
    int start_param;
    if (s_fmsi_enabled) {
        // FMSI performs 4-band stereo blending; disable full-band stereo blend
        // so weak signals are not collapsed to mono before FMSI engages.
        mode = 0;
        start_param = s_stereo_level_configured ? (int)(s_stereo_level_start * 10U) : 0;
    } else if (s_stereo_level_configured) {
        mode = (s_stereo_level_start == 0) ? 0 : 3;
        start_param = (int)(s_stereo_level_start * 10U);
    } else {
        // Chip reset default: automatic stereo blend from 40.0 dBuV, slope 6.0 dB.
        mode = 3;
        start_param = 400;
    }
    esp_err_t err = tef_send_cmd(MOD_FM, RADIO_SET_ST_LEVEL, 3, mode, start_param, 60);
    if (err != ESP_OK) {
        return err;
    }
    err = tef_send_cmd(MOD_FM, RADIO_SET_ST_NOISE, 3, mode, 240, 200);
    if (err != ESP_OK) {
        return err;
    }
    return tef_send_cmd(MOD_FM, RADIO_SET_ST_MPH, 3, mode, 240, 200);
}

static esp_err_t tef_apply_fmsi_hw(bool enabled)
{
    esp_err_t err = tef_send_cmd(MOD_FM, RADIO_SET_SI, 1, enabled ? 1 : 0);
    if (err != ESP_OK) {
        return err;
    }
    if (enabled) {
        // PE5PVB v3.0.0 FMSI 4-band stereo blend parameters.
        err = tef_send_cmd(MOD_FM, RADIO_SET_STB_TIME, 2, 10, 10);
        if (err != ESP_OK) {
            return err;
        }
        err = tef_send_cmd(MOD_FM, RADIO_SET_STB_GAIN, 4, 700, 600, 500, 400);
        if (err != ESP_OK) {
            return err;
        }
        err = tef_send_cmd(MOD_FM, RADIO_SET_STB_BIAS, 4, 100, 75, 50, 25);
        if (err != ESP_OK) {
            return err;
        }
    }
    return tef_apply_stereo_level_hw();
}

esp_err_t tef6686_set_stereo_level(uint8_t start)
{
    if (!tuner_dsp_stereo_level_valid(start)) {
        return ESP_ERR_INVALID_ARG;
    }
    tef_i2c_lock();
    s_stereo_level_configured = true;
    s_stereo_level_start = start;
    esp_err_t err = tef_apply_stereo_level_hw();
    tef_i2c_unlock();
    return err;
}

esp_err_t tef6686_set_st_hi_blend_level(uint16_t limit)
{
    if (!tuner_dsp_sthiblend_level_valid(limit)) {
        return ESP_ERR_INVALID_ARG;
    }
    return tef_send_cmd(MOD_FM, RADIO_SET_STHB_MAX, 2, 1, (int)(limit * 100));
}

esp_err_t tef6686_set_st_hi_blend_offset(uint8_t start)
{
    if (!tuner_dsp_sthiblend_offset_valid(start)) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t mode = (start == 0) ? 0 : 3;
    tef_send_cmd(MOD_FM, RADIO_SET_STHB_LEVEL, 3, mode, (int)(start * 10), 300);
    tef_send_cmd(MOD_FM, RADIO_SET_STHB_NOISE, 3, mode, 360, 300);
    return tef_send_cmd(MOD_FM, RADIO_SET_STHB_MPH, 3, mode, 360, 300);
}

esp_err_t tef6686_set_mph_suppression(bool on)
{
    return tef_send_cmd(MOD_FM, RADIO_SET_MPH_SUP, 1, on ? 1 : 0);
}

esp_err_t tef6686_set_channel_eq(bool on)
{
    return tef_send_cmd(MOD_FM, RADIO_SET_CHAN_EQ, 1, on ? 1 : 0);
}

esp_err_t tef6686_set_stereo_improvement(uint8_t mode)
{
    if (mode == 2) {
        return tef_send_cmd(MOD_FM, RADIO_SET_SI, 1, 1);
    }
    return tef_send_cmd(MOD_FM, RADIO_SET_SI, 1, 0);
}

esp_err_t tef6686_set_fmsi(bool enabled)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (enabled && !s_fmsi_supported) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    tef_i2c_lock();
    bool prev = s_fmsi_enabled;
    s_fmsi_enabled = enabled;
    esp_err_t err = ESP_OK;
    if (!s_iq_active && !s_disc_active && s_patch_variant == TEF_PATCH_NORMAL) {
        err = tef_apply_fmsi_hw(enabled);
        if (err != ESP_OK) {
            s_fmsi_enabled = prev;
        }
    }
    tef_i2c_unlock();
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "FMSI %s", enabled ? "enabled" : "disabled");
    }
    return err;
}

bool tef6686_get_fmsi(void)
{
    return s_fmsi_enabled;
}

esp_err_t tef6686_set_si_blend_time(uint16_t attack, uint16_t decay)
{
    return tef_send_cmd(MOD_FM, RADIO_SET_STB_TIME, 2, attack, decay);
}

esp_err_t tef6686_set_si_blend_gain(uint16_t b1, uint16_t b2, uint16_t b3, uint16_t b4)
{
    return tef_send_cmd(MOD_FM, RADIO_SET_STB_GAIN, 4, (int)(b1 * 10), (int)(b2 * 10), (int)(b3 * 10), (int)(b4 * 10));
}

esp_err_t tef6686_set_si_blend_bias(int16_t b1, int16_t b2, int16_t b3, int16_t b4)
{
    return tef_send_cmd(MOD_FM, RADIO_SET_STB_BIAS, 4, b1 - 250, b2 - 250, b3 - 250, b4 - 250);
}

esp_err_t tef6686_set_rds(bool full_search)
{
    if (full_search) {
        return tef_send_cmd(MOD_FM, RADIO_SET_RDS, 3, 3, 1, 0);
    }
    return tef_send_cmd(MOD_FM, RADIO_SET_RDS, 3, 1, 1, 0);
}

esp_err_t tef6686_set_rds_raw_mode(bool enabled, bool full_search_fallback)
{
    if (enabled) {
        // Mode 2: raw 32-bit demodulator bitstream instead of TEF-decoded groups.
        return tef_send_cmd(MOD_FM, RADIO_SET_RDS, 3, 2, 1, 0);
    }
    return tef6686_set_rds(full_search_fallback);
}

esp_err_t tef6686_get_rds_raw_bits(uint16_t *status, uint32_t *bits)
{
    if (!status || !bits) {
        return ESP_ERR_INVALID_ARG;
    }
    *status = 0;
    *bits = 0;
    if (!s_initialized || s_dev == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t header[3] = { MOD_FM, RADIO_GET_RDS_DATA, 0x01 };
    uint8_t buf[6] = { 0 };
    tef_i2c_lock();
    esp_err_t err = i2c_master_transmit(s_dev, header, sizeof(header), 100);
    if (err == ESP_OK) {
        err = i2c_master_receive(s_dev, buf, sizeof(buf), 100);
    }
    tef_i2c_unlock();
    if (err != ESP_OK) {
        return err;
    }
    *status = (uint16_t)((buf[0] << 8) | buf[1]);
    *bits = ((uint32_t)buf[2] << 24) | ((uint32_t)buf[3] << 16) |
            ((uint32_t)buf[4] << 8) | (uint32_t)buf[5];
    return ESP_OK;
}

// --- Public API: AM signal processing ---

esp_err_t tef6686_set_bandwidth_am(uint16_t bandwidth_khz)
{
    return tef_send_cmd(MOD_AM, RADIO_SET_BANDWIDTH, 2, 0, (int)(bandwidth_khz * 10));
}

esp_err_t tef6686_set_am_filter(uint8_t choice)
{
    if (choice < 1 || choice > TEF6686_AM_FILTER_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    const uint16_t width = s_am_widths[choice - 1];
    if (width == 60 || width == 80) {
        return tef_send_cmd(MOD_AM, RADIO_SET_BANDWIDTH, 2, 0, width);
    }

    uint8_t set = (s_am_set[0] == width) ? 0 : (s_am_set[1] == width) ? 1 : 2;
    esp_err_t err = ESP_OK;
    if (set == 2) {
        set = s_am_set_last ? 0 : 1;
        const bool v102 = (s_patch_version == TEF_VERSION_V102);
        const uint16_t base = (uint16_t)((v102 ? 0x10DF : 0x1127) + 16 * set);
        for (uint8_t i = 0; i < 16; i++) {
            int16_t tap = s_am_taps[choice - 1][(i < 8) ? i : (15 - i)];
            err = tef_write_memory_now((uint16_t)(base + i), (uint16_t)tap);
            if (err != ESP_OK) {
                return err;
            }
        }
        err = tef_write_memory_now(
            (uint16_t)((v102 ? 0x1123 : 0x116B) + set), width);
        if (err != ESP_OK) {
            return err;
        }
        s_am_set[set] = width;
    }
    s_am_set_last = set;
    return tef_send_cmd(MOD_AM, RADIO_SET_BANDWIDTH, 2, 0, set ? 40 : 30);
}

uint16_t tef6686_get_am_filter_width(uint8_t choice)
{
    if (choice < 1 || choice > TEF6686_AM_FILTER_COUNT) {
        return 0;
    }
    return s_am_widths[choice - 1];
}

esp_err_t tef6686_set_am_agc(uint8_t agc)
{
    esp_err_t err = tef_send_cmd(MOD_AM, RADIO_SET_RFAGC, 2, (int)(agc * 10), 0);
    if (err == ESP_OK) {
        s_am_agc_valid = true;
        s_am_agc_value = agc;
    }
    return err;
}

esp_err_t tef6686_set_am_offset(int8_t offset)
{
    if (!tuner_dsp_am_level_offset_valid(offset)) {
        return ESP_ERR_INVALID_ARG;
    }
    int value = (int)offset * 10 - 70;
    if (value < -480) {
        value = -480;
    } else if (value > 150) {
        value = 150;
    }
    esp_err_t err = tef_send_cmd(MOD_AM, RADIO_SET_LEVEL_OFF, 1, value);
    if (err == ESP_OK) {
        s_am_offset_valid = true;
        s_am_offset_value = offset;
    }
    return err;
}

esp_err_t tef6686_set_softmute_am(bool on)
{
    esp_err_t err = tef_send_cmd(MOD_AM, RADIO_SET_SOFTMUTE, 2, on ? 1 : 0, 250);
    if (err == ESP_OK) {
        s_softmute_am_valid = true;
        s_softmute_am_value = on;
    }
    return err;
}

esp_err_t tef6686_set_am_noise_blanker(uint16_t start)
{
    if (!tuner_dsp_fm_nb_valid(start)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (start == 0) {
        tef_send_cmd(MOD_AM, RADIO_SET_NB, 2, 0, 1000);
        return tef_send_cmd(MOD_AM, RADIO_SET_NB_AUDIO, 2, 0, 1000);
    }
    tef_send_cmd(MOD_AM, RADIO_SET_NB, 2, 1, (int)(start * 10));
    return tef_send_cmd(MOD_AM, RADIO_SET_NB_AUDIO, 2, 1, 1000);
}

esp_err_t tef6686_set_am_cochannel(uint16_t start, uint8_t level)
{
    if (start != 0U && (start < 50U || start > 150U)) {
        return ESP_ERR_INVALID_ARG;
    }
    // AM_Set_CoChannelDet takes 4 16-bit words: mode, sens=2, threshold (0.1%), counter.
    uint8_t cnt = (level >= 1U && level <= 15U) ? level : 3U;
    if (start == 0) {
        return tef_send_cmd(MOD_AM, RADIO_SET_COCHAN, 4, 0, 2, 0, cnt);
    }
    return tef_send_cmd(MOD_AM, RADIO_SET_COCHAN, 4, 1, 2, (int)(start * 10U), cnt);
}

esp_err_t tef6686_set_am_attenuation(uint16_t start)
{
    if (!tuner_dsp_am_attenuation_valid(start)) {
        return ESP_ERR_INVALID_ARG;
    }
    return tef_send_cmd(MOD_AM, RADIO_SET_ANTENNA, 1, (int)(start * 10));
}

esp_err_t tef6686_set_am_nr(bool enabled)
{
    s_am_nr_enabled = enabled;
    if (!enabled && tef_am_nr_clear_cut(&s_am_nr_state) &&
        s_initialized && !s_iq_active && !s_disc_active) {
        return tef_apply_effective_volume(s_volume_db10);
    }
    return ESP_OK;
}

bool tef6686_get_am_nr(void)
{
    return s_am_nr_enabled;
}

int16_t tef6686_get_am_nr_cut_db10(void)
{
    return tef_am_nr_cut_db10(&s_am_nr_state);
}

static esp_err_t tef_cnr_measure_strength_regs(uint16_t base_addr, uint8_t cells)
{
    int16_t values[TEF_CNR_STRENGTH_READS];
    for (uint8_t i = 0U; i < TEF_CNR_STRENGTH_READS; i++) {
        uint16_t raw = 0;
        uint16_t addr = (uint16_t)(base_addr + (i % cells));
        esp_err_t err = tef6686_read_memory_now(addr, &raw);
        if (err != ESP_OK) {
            return err;
        }
        values[i] = (int16_t)raw;
    }
    tef_cnr_measure_strength(&s_cnr_state, values, TEF_CNR_STRENGTH_READS);
    return ESP_OK;
}

static esp_err_t tef_am_nr_update_locked(void)
{
    // Raw IQ/DISC owns the DSP image and audio path: never inject I2C reads or
    // touch volume/AGC cells while it is active.
    if (!s_initialized || s_iq_active || s_disc_active) {
        return ESP_OK;
    }
    if (s_patch_version != TEF_VERSION_V102 && s_patch_version != TEF_VERSION_V205) {
        return ESP_OK;
    }

    int64_t now_us = esp_timer_get_time();
    if (s_am_nr_last_us != 0 && (now_us - s_am_nr_last_us) < 90000LL) {
        return ESP_OK;
    }
    s_am_nr_last_us = now_us;
    const bool v102 = (s_patch_version == TEF_VERSION_V102);

    // FM/NFM: no dynamic AM attenuation, only carrier-to-noise measurement.
    if (s_tuned_am == 0 || (s_patch_variant & TEF_PATCH_NFM) != 0) {
        s_am_nr_state.last_patch_variant = (uint8_t)s_patch_variant;
        bool cut_changed = tef_am_nr_clear_cut(&s_am_nr_state);
        esp_err_t err;
        if (s_tuned_am != 0) {
            err = tef_cnr_measure_strength_regs(v102 ? 0x051AU : 0x0533U, 1U);
        } else {
            err = tef_cnr_measure_strength_regs(v102 ? 0x0498U : 0x04A8U, 8U);
        }
        if (cut_changed) {
            return tef_apply_effective_volume(s_volume_db10);
        }
        return err;
    }

    if (s_am_nr_state.last_tuned_am != s_tuned_am ||
        s_am_nr_state.last_patch_variant != (uint8_t)s_patch_variant) {
        bool patch_changed = (s_am_nr_state.last_patch_variant != (uint8_t)s_patch_variant);
        tef_am_nr_reset_station(&s_am_nr_state, s_tuned_am,
                                (uint8_t)s_patch_variant, patch_changed);
        if (patch_changed) {
            s_ssb_agc_cell_written = false;
        }
    }

    const uint16_t phase_addr = v102 ? 0x04F6U : 0x050FU;
    uint16_t phases[TEF_AM_NR_PHASE_READS] = { 0 };
    for (size_t i = 0; i < TEF_AM_NR_PHASE_READS; i++) {
        esp_err_t err = tef6686_read_memory_now(phase_addr, &phases[i]);
        if (err != ESP_OK) {
            return err;
        }
    }

    if ((s_patch_variant & TEF_PATCH_SSB) == 0) {
        // Plain AM: upstream default 12 dB noise cut, 20 dB when NR is enabled.
        float max_cut = s_am_nr_enabled ? TEF_AM_NR_MAX_CUT_DB : 12.0f;
        bool cut_changed = tef_am_nr_step_am_limit(&s_am_nr_state, phases,
                                                  TEF_AM_NR_PHASE_READS,
                                                  true, max_cut, NULL, NULL);
        // Phase-jitter CNR uses the same updated carrier phase reference.
        float turns[TEF_AM_NR_PHASE_READS - 1U];
        float expected = atan2f(s_am_nr_state.imag, s_am_nr_state.real);
        for (size_t i = 1U; i < TEF_AM_NR_PHASE_READS; i++) {
            float turn = (float)(int16_t)(phases[i] - phases[i - 1U]) *
                         (TEF_PI_F / 32768.0f);
            turns[i - 1U] = remainderf(turn - expected, 2.0f * TEF_PI_F);
        }
        tef_cnr_measure_phase(&s_cnr_state, turns, TEF_AM_NR_PHASE_READS - 1U);
        if (cut_changed) {
            return tef_apply_effective_volume(s_volume_db10);
        }
        return ESP_OK;
    }

    // SSB / CW / RTTY / PSK: SSB AGC floor tracking always runs, even with NR off.
    bool cut_changed = false;
    if (!s_am_nr_enabled && s_am_nr_state.noise_cut_db != 0.0f) {
        cut_changed = tef_am_nr_clear_cut(&s_am_nr_state);
    }
    if (!s_ssb_agc_cell_written && !v102) {
        esp_err_t err = tef_write_memory_now(0x17C5U, s_ssb_agc_fast ? 2000U : 24000U);
        if (err != ESP_OK) {
            return err;
        }
    }
    s_ssb_agc_cell_written = true;
    if (s_sam_mode) {
        (void)tef6686_sam_follow_carrier();
    }

    uint16_t level = 0;
    uint16_t scale = 0;
    esp_err_t err = tef6686_read_memory_now(v102 ? 0x050DU : 0x0526U, &level);
    if (err == ESP_OK) {
        err = tef6686_read_memory_now(v102 ? 0x051FU : 0x0538U, &scale);
    }
    if (err != ESP_OK || scale > 15U) {
        return err;
    }

    float prev_lowest = s_am_nr_state.lowest;
    float prev_lowest_before = s_am_nr_state.lowest_before;
    tef_am_nr_ssb_floor_out_t floor_out;
    memset(&floor_out, 0, sizeof(floor_out));
    bool step_cut_changed = tef_am_nr_step_ssb(&s_am_nr_state, phases, TEF_AM_NR_PHASE_READS,
                                               level, scale, s_am_nr_enabled,
                                               &floor_out, NULL);
    cut_changed = cut_changed || step_cut_changed;

    // SSB CNR: compare current sound level with the lowest recent noise floor.
    tef_cnr_note_ssb_read(&s_cnr_state);
    if (prev_lowest > 0.0f) {
        float min_floor = (prev_lowest_before == 0.0f)
                              ? prev_lowest
                              : fminf(prev_lowest, prev_lowest_before);
        if (min_floor > 0.0f) {
            float ratio = s_am_nr_state.average / min_floor;
            tef_cnr_set_amplitude_ratio(&s_cnr_state, ratio);
        }
    }

    if (floor_out.write_floor) {
        (void)tef_write_memory_now(v102 ? 0x07F4U : 0x17C0U, floor_out.shift);
        (void)tef_write_memory_now(v102 ? 0x07F3U : 0x17BFU, floor_out.level);
    }
    if (cut_changed) {
        return tef_apply_effective_volume(s_volume_db10);
    }
    return ESP_OK;
}

esp_err_t tef6686_am_nr_update(void)
{
    // Serialize with the DSP Ring IQ / tune state lock so CNR and NR I2C reads
    // never interleave inside a high-speed burst.
    tef_state_lock();
    esp_err_t err = tef_am_nr_update_locked();
    tef_state_unlock();
    return err;
}

// --- Public API: Hardware ---

esp_err_t tef6686_set_gpio(uint8_t mode)
{
    switch (mode) {
        case 0: return tef_send_cmd(MOD_APPL, APPL_SET_GPIO, 3, 0, 33, 2);
        case 1: return tef_send_cmd(MOD_APPL, APPL_SET_GPIO, 3, 0, 33, 3);
        case 2: return tef_send_cmd(MOD_APPL, APPL_SET_GPIO, 3, 0, 32, 2);
        case 3: return tef_send_cmd(MOD_APPL, APPL_SET_GPIO, 3, 0, 32, 3);
        default: return ESP_ERR_INVALID_ARG;
    }
}

// --- Public API: Status reads ---

esp_err_t tef6686_get_quality(tef_quality_t *quality)
{
    if (!quality) return ESP_ERR_INVALID_ARG;

    uint16_t data[7] = {0};
    esp_err_t err = tef_read_cmd(MOD_FM, RADIO_GET_QUAL_STATUS, data, 7);
    if (err != ESP_OK) return err;
    if (data[0] == 0xFFFA) return ESP_ERR_INVALID_STATE;

    int16_t level = (int16_t)data[1];
    if (level < -200 || level > 1200) return ESP_ERR_INVALID_STATE;

    quality->status = data[0];
    quality->level = level;
    quality->usn = data[2];
    quality->wam = data[3];
    quality->offset = (int16_t)data[4];
    quality->bandwidth = data[5] / 10;
    if (s_fm_own_width > 0) {
        // The tuner does not know the custom filter widths.
        quality->bandwidth = (uint16_t)s_fm_own_width;
    }
    quality->modulation = data[6] / 10;

    quality->snr = tef_cnr_snr_db(&s_cnr_state);

    return ESP_OK;
}

esp_err_t tef6686_get_quality_am(tef_quality_t *quality)
{
    if (!quality) return ESP_ERR_INVALID_ARG;

    uint16_t data[7] = {0};
    esp_err_t err = tef_read_cmd(MOD_AM, RADIO_GET_QUAL_STATUS, data, 7);
    if (err != ESP_OK) return err;
    if (data[0] == 0xFFFA) return ESP_ERR_INVALID_STATE;

    int16_t level = (int16_t)data[1];
    if (level < -200 || level > 1200) return ESP_ERR_INVALID_STATE;

    quality->status = data[0];
    quality->level = level;
    quality->usn = data[2];
    quality->wam = data[3];
    quality->offset = (int16_t)data[4];
    quality->bandwidth = data[5] / 10;
    quality->modulation = data[6] / 10;

    quality->snr = tef_cnr_snr_db(&s_cnr_state);

    return ESP_OK;
}

esp_err_t tef6686_get_stereo_pilot(bool *pilot)
{
    if (!pilot) return ESP_ERR_INVALID_ARG;
    uint16_t data[1] = {0};
    esp_err_t err = tef_read_cmd(MOD_FM, RADIO_GET_SIG_STATUS, data, 1);
    if (err != ESP_OK) return err;
    *pilot = (data[0] & 0x8000U) != 0;
    return ESP_OK;
}

esp_err_t tef6686_get_stereo_status(tef_stereo_status_t *st)
{
    if (!st) return ESP_ERR_INVALID_ARG;

    uint16_t data[1] = {0};
    esp_err_t err = tef_read_cmd(MOD_FM, RADIO_GET_SIG_STATUS, data, 1);
    if (err != ESP_OK) return err;

    st->stereo = (data[0] & 0x8000) != 0;

    // Read stereo blend from processing status
    tef_processing_t proc;
    if (tef6686_get_processing(&proc) == ESP_OK) {
        st->stereo_blend = proc.stereo;
    } else {
        st->stereo_blend = 0;
    }
    return ESP_OK;
}

esp_err_t tef6686_get_processing(tef_processing_t *proc)
{
    if (!proc) return ESP_ERR_INVALID_ARG;

    uint16_t data[6] = {0};
    esp_err_t err = tef_read_cmd(MOD_FM, RADIO_GET_PROC_STATUS, data, 6);
    if (err != ESP_OK) return err;

    proc->highcut = data[1] / 10;
    proc->stereo = data[2] / 10;
    proc->st_hi_blend = data[3] / 10;
    proc->st_band[0] = (uint8_t)(data[4] >> 8);
    proc->st_band[1] = (uint8_t)(data[4] & 0xFF);
    proc->st_band[2] = (uint8_t)(data[5] >> 8);
    proc->st_band[3] = (uint8_t)(data[5] & 0xFF);

    return ESP_OK;
}

esp_err_t tef6686_get_rds_status(tef_rds_raw_t *rds)
{
    if (!rds) return ESP_ERR_INVALID_ARG;

    uint16_t data[6] = {0};
    esp_err_t err = tef_read_cmd(MOD_FM, RADIO_GET_RDS_STATUS, data, 6);
    if (err != ESP_OK) return err;

    rds->status = data[0];
    rds->block_a = data[1];
    rds->block_b = data[2];
    rds->block_c = data[3];
    rds->block_d = data[4];
    rds->dec_error = data[5];
    return ESP_OK;
}

esp_err_t tef6686_get_rds_data(tef_rds_raw_t *rds)
{
    if (!rds) return ESP_ERR_INVALID_ARG;

    uint16_t data[6] = {0};
    esp_err_t err = tef_read_cmd(MOD_FM, RADIO_GET_RDS_DATA, data, 6);
    if (err != ESP_OK) return err;

    rds->status = data[0];
    rds->block_a = data[1];
    rds->block_b = data[2];
    rds->block_c = data[3];
    rds->block_d = data[4];
    rds->dec_error = data[5];
    return ESP_OK;
}

esp_err_t tef6686_get_status(tef_status_t *status)
{
    if (!status) return ESP_ERR_INVALID_ARG;

    memset(status, 0, sizeof(*status));
    status->band = s_current_band;
    status->frequency = s_current_freq;
    status->tuned = s_current_freq > 0;

    if (tef_fm_demod_path()) {
        tef_quality_t q;
        if (tef6686_get_quality(&q) == ESP_OK) {
            status->level = q.level;
            status->snr = q.snr;
            status->bandwidth = q.bandwidth;
        }

        tef_stereo_status_t st;
        if (tef6686_get_stereo_status(&st) == ESP_OK) {
            status->stereo = st.stereo;
        }

        tef_rds_raw_t rds;
        if (tef6686_get_rds_status(&rds) == ESP_OK) {
            status->rds_sync = (rds.status & 0x8000U) != 0;
        }
    } else {
        tef_quality_t q;
        if (tef6686_get_quality_am(&q) == ESP_OK) {
            status->level = q.level;
            status->snr = q.snr;
            status->bandwidth = q.bandwidth;
        }
    }

    return ESP_OK;
}

esp_err_t tef6686_get_identification(uint16_t *device, uint16_t *hw_ver, uint16_t *sw_ver)
{
    uint16_t data[3] = {0};
    esp_err_t err = tef_read_cmd(MOD_APPL, APPL_GET_IDENT, data, 3);
    if (err != ESP_OK) return err;

    if (device) *device = data[0];
    if (hw_ver) *hw_ver = data[1];
    if (sw_ver) *sw_ver = data[2];
    return ESP_OK;
}

esp_err_t tef6686_get_debug_snapshot(tef_debug_snapshot_t *snapshot)
{
    if (!snapshot) return ESP_ERR_INVALID_ARG;
    memset(snapshot, 0, sizeof(*snapshot));

    uint16_t op_status[1] = {0};
    esp_err_t err = tef_read_cmd(MOD_APPL, APPL_GET_OP_STATUS, op_status, 1);
    if (err != ESP_OK) return err;
    snapshot->op_status = op_status[0];

    uint16_t ident[3] = {0};
    err = tef_read_cmd(MOD_APPL, APPL_GET_IDENT, ident, 3);
    if (err != ESP_OK) return err;
    snapshot->device = ident[0];
    snapshot->hw_ver = ident[1];
    snapshot->sw_ver = ident[2];

    return tef_read_cmd(MOD_FM, RADIO_GET_QUAL_STATUS, snapshot->fm_quality, 7);
}

esp_err_t tef6686_i2c_add_bus_device(uint16_t addr_7bit, uint32_t scl_hz, void **out_dev)
{
    if (out_dev == NULL || s_bus == NULL) {
        return s_bus == NULL ? ESP_ERR_INVALID_STATE : ESP_ERR_INVALID_ARG;
    }
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr_7bit,
        .scl_speed_hz = scl_hz > 0U ? scl_hz : 400000U,
    };
    i2c_master_dev_handle_t handle = NULL;
    tef_i2c_lock();
    esp_err_t err = i2c_master_bus_add_device(s_bus, &dev_cfg, &handle);
    tef_i2c_unlock();
    if (err == ESP_OK) {
        *out_dev = (void *)handle;
    }
    return err;
}

esp_err_t tef6686_i2c_remove_bus_device(void *dev)
{
    if (dev == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    tef_i2c_lock();
    esp_err_t err = i2c_master_bus_rm_device((i2c_master_dev_handle_t)dev);
    tef_i2c_unlock();
    return err;
}

esp_err_t tef6686_i2c_bus_transmit(void *dev, const uint8_t *tx, size_t tx_len, int timeout_ms)
{
    if (dev == NULL || tx == NULL || tx_len == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    tef_i2c_lock();
    // ESP-IDF v5 i2c_master_transmit takes xfer_timeout_ms directly in milliseconds.
    esp_err_t err = i2c_master_transmit((i2c_master_dev_handle_t)dev, tx, tx_len,
                                        timeout_ms > 0 ? timeout_ms : 50);
    tef_i2c_unlock();
    return err;
}

esp_err_t tef6686_i2c_bus_transmit_receive(void *dev, const uint8_t *tx, size_t tx_len,
                                           uint8_t *rx, size_t rx_len, int timeout_ms)
{
    if (dev == NULL || tx == NULL || tx_len == 0U || rx == NULL || rx_len == 0U) {
        return ESP_ERR_INVALID_ARG;
    }
    tef_i2c_lock();
    // ESP-IDF v5 i2c_master_transmit_receive takes xfer_timeout_ms directly in milliseconds.
    esp_err_t err = i2c_master_transmit_receive((i2c_master_dev_handle_t)dev, tx, tx_len,
                                                rx, rx_len,
                                                timeout_ms > 0 ? timeout_ms : 50);
    tef_i2c_unlock();
    return err;
}
