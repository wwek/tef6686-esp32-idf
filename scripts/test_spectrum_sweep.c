// Host unit tests for tuner_spectrum_plan_sweep() across FM, OIRT, AIR, LW, MW, SW.
//
// Build & run:
//   cc -std=c11 -Wall -Wextra -Werror -O2 scripts/test_spectrum_sweep.c -lm -o /tmp/test_spectrum_sweep && /tmp/test_spectrum_sweep

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Minimal ESP-IDF / FreeRTOS shims to compile tuner_spectrum.c on host.
typedef int esp_err_t;
#define ESP_OK                0
#define ESP_ERR_NO_MEM        0x101
#define ESP_ERR_INVALID_ARG   0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_TIMEOUT       0x107
#define MALLOC_CAP_SPIRAM     0
#define MALLOC_CAP_8BIT       0
#define portMAX_DELAY         0
#define pdPASS                1
#define pdTRUE                1
#define pdMS_TO_TICKS(ms)     (ms)

typedef void *SemaphoreHandle_t;
typedef void *TaskHandle_t;
typedef int BaseType_t;

#define esp_err_to_name(err) ((void)(err), "err")
static inline void *heap_caps_calloc(size_t n, size_t sz, uint32_t caps) { (void)caps; return calloc(n, sz); }
static inline int64_t esp_timer_get_time(void) { return 0; }
static inline SemaphoreHandle_t xSemaphoreCreateMutex(void) { static int d; return &d; }
static inline BaseType_t xSemaphoreTake(SemaphoreHandle_t s, uint32_t t) { (void)s; (void)t; return pdTRUE; }
static inline void xSemaphoreGive(SemaphoreHandle_t s) { (void)s; }
static inline void vTaskDelay(uint32_t t) { (void)t; }
static inline void vTaskDelete(TaskHandle_t t) { (void)t; }
static inline BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *name,
                                                 uint32_t stack, void *arg, int prio,
                                                 TaskHandle_t *out, int core)
{
    (void)fn; (void)name; (void)stack; (void)arg; (void)prio; (void)out; (void)core;
    return 0;
}
#define ESP_LOGW(tag, fmt, ...) ((void)(tag))

// Minimal tef6686 / tuner_controller shims matching header definitions.
#define TEF6686_MPX_SAMPLES 512U

typedef enum {
    TEF_BAND_FM = 0,
    TEF_BAND_LW = 1,
    TEF_BAND_MW = 2,
    TEF_BAND_SW = 3,
    TEF_BAND_OIRT = 4,
    TEF_BAND_AIR = 5,
} tef_band_t;

typedef enum {
    TEF_DEMOD_WFM = 0,
    TEF_DEMOD_AM = 1,
} tef_demod_t;

typedef struct {
    bool supports_air_band;
} tef_capabilities_t;

typedef struct {
    int16_t level;
} tef_quality_t;

typedef struct {
    uint32_t frequency;
} tef_status_t;

typedef struct {
    tef_band_t active_band;
    tef_status_t status;
    uint16_t deviation_khz10;
} tuner_state_t;

typedef struct {
    tef_demod_t demod;
    uint16_t fm_custom_bw_khz;
    uint8_t am_filter;
} tuner_ext_settings_t;

typedef enum {
    TUNER_RAW_MODE_OFF = 0,
} tuner_raw_mode_t;

typedef struct {
    tuner_raw_mode_t raw_mode;
    uint32_t freq_hz;
    uint16_t decoder_pitch_hz;
    bool decoder_reverse;
    bool polar_active;
    tuner_ext_settings_t settings;
} tuner_ext_state_t;

typedef struct {
    uint16_t fm_bandwidth_khz;
    uint16_t am_bandwidth_khz;
} tuner_xdr_settings_t;

static tef_capabilities_t s_mock_caps = { .supports_air_band = true };
static tuner_state_t s_mock_state = { .active_band = TEF_BAND_FM, .status = { .frequency = 97500U } };

static void tef6686_get_capabilities(tef_capabilities_t *out) { *out = s_mock_caps; }
static tuner_state_t tuner_controller_get_state(void) { return s_mock_state; }
static bool tuner_controller_is_seeking(void) { return false; }
static void tuner_controller_get_ext_state(tuner_ext_state_t *out) { memset(out, 0, sizeof(*out)); }
static void tuner_controller_get_xdr_settings(tuner_xdr_settings_t *out) { memset(out, 0, sizeof(*out)); }
static esp_err_t tuner_controller_set_scan_mute(bool m) { (void)m; return ESP_OK; }
static esp_err_t tef6686_tune_hz(uint32_t f, tef_demod_t d, int32_t p, bool r, int32_t s) { (void)f; (void)d; (void)p; (void)r; (void)s; return ESP_OK; }
static esp_err_t tef6686_tune_fm(uint32_t f) { (void)f; return ESP_OK; }
static esp_err_t tef6686_tune_am(uint32_t f) { (void)f; return ESP_OK; }
static esp_err_t tef6686_set_bandwidth_fm_auto(void) { return ESP_OK; }
static esp_err_t tef6686_set_bandwidth_fm(uint16_t b) { (void)b; return ESP_OK; }
static esp_err_t tef6686_set_fm_filter_custom(uint16_t b) { (void)b; return ESP_OK; }
static esp_err_t tef6686_set_bandwidth_am(uint16_t b) { (void)b; return ESP_OK; }
static esp_err_t tef6686_set_am_filter(uint8_t f) { (void)f; return ESP_OK; }
static esp_err_t tef6686_get_quality(tef_quality_t *q) { memset(q, 0, sizeof(*q)); return ESP_OK; }
static esp_err_t tef6686_get_quality_am(tef_quality_t *q) { memset(q, 0, sizeof(*q)); return ESP_OK; }
static esp_err_t tef6686_mpx_capture(int8_t *buf, uint32_t *rate_hz)
{
    (void)buf; (void)rate_hz;
    return ESP_ERR_NOT_SUPPORTED;
}
static bool tef6686_is_polar_locked(void) { return false; }

// Guard out real IDF headers via host stub include dir when compiling on host.
#include "tuner_spectrum.c"

static int s_passed = 0;
static int s_failed = 0;

#define CHECK(cond) do { \
    if (cond) { \
        s_passed++; \
    } else { \
        s_failed++; \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    } \
} while (0)

static void test_air_band_defaults_and_bounds(void)
{
    tuner_sweep_plan_t plan;

    // 1. Default AIR sweep covers 118-137 MHz at 50 kHz (381 points <= 512).
    CHECK(tuner_spectrum_plan_sweep(TEF_BAND_AIR, 0, 0, 0,
                                    TEF_BAND_AIR, 121500U, true, &plan) == ESP_OK);
    CHECK(plan.band == TEF_BAND_AIR);
    CHECK(plan.start_khz == 118000U);
    CHECK(plan.end_khz == 137000U);
    CHECK(plan.step_khz == 50U);
    CHECK(plan.total_points == 381U);
    CHECK(plan.total_points <= TUNER_SWEEP_MAX_POINTS);

    // 2. AIR rejected cleanly when chip does not support AIR band.
    CHECK(tuner_spectrum_plan_sweep(TEF_BAND_AIR, 118000U, 137000U, 50U,
                                    TEF_BAND_FM, 97500U, false, &plan) == ESP_ERR_NOT_SUPPORTED);

    // 3. Requesting 25 kHz across full 118-137 MHz (761 pts > 512) clamps step safely to 5 kHz multiple.
    CHECK(tuner_spectrum_plan_sweep(TEF_BAND_AIR, 118000U, 137000U, 25U,
                                    TEF_BAND_AIR, 121500U, true, &plan) == ESP_OK);
    CHECK(plan.start_khz == 118000U);
    CHECK(plan.end_khz == 137000U);
    CHECK((plan.step_khz % 5U) == 0U);
    CHECK(plan.step_khz == 40U);
    CHECK(plan.total_points == 476U);
    CHECK(plan.total_points <= TUNER_SWEEP_MAX_POINTS);

    // 4. Zoomed AIR windows (6 MHz / 25 kHz = 241 pts; 1 MHz / 10 kHz = 101 pts).
    CHECK(tuner_spectrum_plan_sweep(TEF_BAND_AIR, 118500U, 124500U, 25U,
                                    TEF_BAND_AIR, 121500U, true, &plan) == ESP_OK);
    CHECK(plan.step_khz == 25U);
    CHECK(plan.total_points == 241U);

    CHECK(tuner_spectrum_plan_sweep(TEF_BAND_AIR, 121000U, 122000U, 10U,
                                    TEF_BAND_AIR, 121500U, true, &plan) == ESP_OK);
    CHECK(plan.step_khz == 10U);
    CHECK(plan.total_points == 101U);

    // 5. Extended AIR navigation/VHF sub-bands (108-118 MHz and >137 MHz) are accepted and clamped to [108000, 327100].
    CHECK(tuner_spectrum_plan_sweep(TEF_BAND_AIR, 107000U, 118000U, 25U,
                                    TEF_BAND_AIR, 112000U, true, &plan) == ESP_OK);
    CHECK(plan.start_khz == 108000U);
    CHECK(plan.end_khz == 118000U);
    CHECK(plan.step_khz == 25U);
    CHECK(plan.total_points == 401U);

    // 6. Invalid inverted range is rejected.
    CHECK(tuner_spectrum_plan_sweep(TEF_BAND_AIR, 130000U, 120000U, 25U,
                                    TEF_BAND_AIR, 121500U, true, &plan) == ESP_ERR_INVALID_ARG);
}

static void test_existing_bands_regression(void)
{
    tuner_sweep_plan_t plan;

    CHECK(tuner_spectrum_plan_sweep(TEF_BAND_FM, 0, 0, 0,
                                    TEF_BAND_FM, 97500U, true, &plan) == ESP_OK);
    CHECK(plan.start_khz == 87500U && plan.end_khz == 108000U &&
          plan.step_khz == 100U && plan.total_points == 206U);

    CHECK(tuner_spectrum_plan_sweep(TEF_BAND_OIRT, 0, 0, 0,
                                    TEF_BAND_OIRT, 70000U, true, &plan) == ESP_OK);
    CHECK(plan.start_khz == 65000U && plan.end_khz == 74000U &&
          plan.step_khz == 50U && plan.total_points == 181U);

    CHECK(tuner_spectrum_plan_sweep(TEF_BAND_LW, 0, 0, 0,
                                    TEF_BAND_LW, 198U, true, &plan) == ESP_OK);
    CHECK(plan.start_khz == 144U && plan.end_khz == 288U &&
          plan.step_khz == 3U && plan.total_points == 49U);

    CHECK(tuner_spectrum_plan_sweep(TEF_BAND_MW, 0, 0, 0,
                                    TEF_BAND_MW, 999U, true, &plan) == ESP_OK);
    CHECK(plan.start_khz == 522U && plan.end_khz == 1710U &&
          plan.step_khz == 9U && plan.total_points == 133U);

    CHECK(tuner_spectrum_plan_sweep(TEF_BAND_SW, 0, 0, 0,
                                    TEF_BAND_SW, 9500U, true, &plan) == ESP_OK);
    CHECK(plan.start_khz == 9000U && plan.end_khz == 10000U &&
          plan.step_khz == 5U && plan.total_points == 201U);
}

int main(void)
{
    test_air_band_defaults_and_bounds();
    test_existing_bands_regression();
    printf("test_spectrum_sweep: %d passed, %d failed\n", s_passed, s_failed);
    return s_failed ? 1 : 0;
}
