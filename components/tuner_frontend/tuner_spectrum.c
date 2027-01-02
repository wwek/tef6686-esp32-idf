#include "tuner_spectrum.h"
#include "tuner_controller.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "tuner_spectrum";

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MPX_FFT_N         TEF6686_MPX_SAMPLES
#define MPX_FFT_HALF      (MPX_FFT_N / 2)
#define MPX_MAX_BINS      236
#define MPX_PI_F          3.14159265358979323846f

#define SWEEP_SETTLE_FM_MS 2U
#define SWEEP_READS_FM     4
#define SWEEP_SETTLE_AM_MS 11U

typedef struct {
    float second[60];
    uint16_t spectra[60];
    int64_t since_ms;
    int slot;
    uint32_t last_freq_hz;
    uint8_t range_db;
    uint8_t range_votes;
    bool first;
    int8_t samples[MPX_FFT_N];
    float re[MPX_FFT_HALF];
    float im[MPX_FFT_HALF];
    float power[MPX_MAX_BINS];
    float sorted[MPX_MAX_BINS];
} mpx_work_t;

static SemaphoreHandle_t s_mpx_mutex;
static mpx_work_t *s_mpx_work;

static SemaphoreHandle_t s_live_mutex;
static iq_scope_t *s_live_scope;
static tef_dsp_ring_iq_raw_t *s_live_raw;
static tef_dsp_ring_iq_raw_t *s_dsp_ring_iq_direct_raw;
static iq_spectrum_block_t *s_live_block;
static bool s_live_has_snapshot;
static bool s_live_last_inverted;
static uint32_t s_live_last_rate_hz;
static int8_t s_live_last_sideband;
static int32_t s_live_last_filter_hz;
static int32_t s_live_last_error_code;

static SemaphoreHandle_t s_sweep_mutex;
static TaskHandle_t s_sweep_task;
static volatile bool s_sweep_running;
static volatile bool s_sweep_abort;
static volatile bool s_sweep_skip_restore_freq;
static tuner_sweep_snapshot_t *s_sweep_snap;

static tuner_sweep_plan_t s_sweep_job;
static portMUX_TYPE s_locks_spin = portMUX_INITIALIZER_UNLOCKED;

static void ensure_one_mutex(SemaphoreHandle_t *slot)
{
    if (*slot) {
        return;
    }
    SemaphoreHandle_t created = xSemaphoreCreateMutex();
    if (!created) {
        return;
    }
    bool adopted = false;
    portENTER_CRITICAL(&s_locks_spin);
    if (!*slot) {
        *slot = created;
        adopted = true;
    }
    portEXIT_CRITICAL(&s_locks_spin);
    if (!adopted) {
        vSemaphoreDelete(created);
    }
}

static void ensure_locks(void)
{
    ensure_one_mutex(&s_mpx_mutex);
    ensure_one_mutex(&s_live_mutex);
    ensure_one_mutex(&s_sweep_mutex);
}

static void *alloc_prefer_psram(size_t size)
{
    void *ptr = heap_caps_calloc(1, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!ptr) {
        ptr = calloc(1, size);
    }
    return ptr;
}

static void *live_scope_alloc(uint32_t size)
{
    return alloc_prefer_psram((size_t)size);
}

static void live_scope_free(void *ptr)
{
    free(ptr);
}

static int compare_float_asc(const void *a, const void *b)
{
    float fa = *(const float *)a;
    float fb = *(const float *)b;
    return (fa > fb) - (fa < fb);
}

// Radix-2 Cooley-Tukey complex FFT (kept in flash, never IRAM).
static void complex_fft(float *re, float *im, int n)
{
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            float t = re[i];
            re[i] = re[j];
            re[j] = t;
            t = im[i];
            im[i] = im[j];
            im[j] = t;
        }
    }
    for (int half = 1; half < n; half <<= 1) {
        const float angle = MPX_PI_F / (float)half;
        const float step_re = cosf(angle);
        const float step_im = -sinf(angle);
        float w_re = 1.0f;
        float w_im = 0.0f;
        for (int k = 0; k < half; k++) {
            for (int a = k; a < n; a += 2 * half) {
                const int b = a + half;
                const float x = re[b] * w_re - im[b] * w_im;
                const float y = re[b] * w_im + im[b] * w_re;
                re[b] = re[a] - x;
                im[b] = im[a] - y;
                re[a] += x;
                im[a] += y;
            }
            const float next = w_re * step_re - w_im * step_im;
            w_im = w_re * step_im + w_im * step_re;
            w_re = next;
        }
    }
}

// Signal-generator-calibrated frequency response of the TEF6686 MPX path
// (PE5PVB v3.0.0 spectrum.cpp, measured on V205 at 10 kHz tone deviation).
static float mpx_response(float hz)
{
    static const float khz[] = {
        1, 2, 5, 8, 12, 15, 19, 25, 30, 38, 45, 50, 57, 62, 68, 73
    };
    static const float ratio[] = {
        1.0034f, 1.0043f, 1.0045f, 1.0030f, 1.0012f, 0.9986f, 0.9955f, 0.9955f,
        0.9949f, 0.9684f, 0.9602f, 0.9650f, 0.9646f, 0.9386f, 0.9279f, 0.9268f
    };
    const size_t points = sizeof(khz) / sizeof(khz[0]);
    const float k = hz / 1000.0f;
    if (k <= khz[0]) {
        return ratio[0];
    }
    for (size_t i = 1; i < points; i++) {
        if (k <= khz[i]) {
            return ratio[i - 1] + (ratio[i] - ratio[i - 1]) *
                                      (k - khz[i - 1]) / (khz[i] - khz[i - 1]);
        }
    }
    return ratio[points - 1];
}

static void mpx_work_reset(mpx_work_t *w, uint32_t freq_hz)
{
    memset(w->second, 0, sizeof(w->second));
    memset(w->spectra, 0, sizeof(w->spectra));
    memset(w->power, 0, sizeof(w->power));
    w->since_ms = esp_timer_get_time() / 1000LL;
    w->slot = 0;
    w->last_freq_hz = freq_hz;
    if (w->range_db < 20U || w->range_db > 80U) {
        w->range_db = 60U;
    }
    w->range_votes = 0;
    w->first = true;
}

static float mpx_band_deviation(const float *power, int bins, float bin_hz,
                                float from_hz, float to_hz)
{
    int start = (int)ceilf(from_hz / bin_hz);
    int end = (int)(to_hz / bin_hz);
    if (start < 1) start = 1;
    if (end >= bins) end = bins - 1;
    float sum = 0.0f;
    for (int k = start; k <= end; k++) {
        sum += power[k];
    }
    if (sum <= 0.0f) {
        return 0.0f;
    }
    return 75.0f * sqrtf(sum / 1.5f);
}

// Parabolic (3-point quadratic) peak frequency estimator in log-power (dB) domain.
float tuner_mpx_parabolic_peak_khz(const float *power, int bins, float bin_hz,
                                   float from_hz, float to_hz, float *out_peak_db)
{
    if (out_peak_db) {
        *out_peak_db = -100.0f;
    }
    if (!power || bins < 3 || bin_hz <= 0.0f || to_hz <= from_hz) {
        return 0.0f;
    }
    int start = (int)ceilf(from_hz / bin_hz);
    int end = (int)floorf(to_hz / bin_hz);
    if (start < 1) start = 1;
    if (end > bins - 2) end = bins - 2;
    if (start > end) {
        return 0.0f;
    }

    int best = start;
    float best_p = power[start];
    for (int k = start + 1; k <= end; k++) {
        if (power[k] > best_p) {
            best_p = power[k];
            best = k;
        }
    }
    if (best_p <= 0.0f) {
        return 0.0f;
    }

    const float y0 = 10.0f * log10f(power[best - 1] + 1e-12f);
    const float y1 = 10.0f * log10f(power[best] + 1e-12f);
    const float y2 = 10.0f * log10f(power[best + 1] + 1e-12f);
    const float denom = y0 - 2.0f * y1 + y2;
    float delta = 0.0f;
    if (fabsf(denom) > 1e-6f) {
        delta = 0.5f * (y0 - y2) / denom;
        if (delta < -0.5f) delta = -0.5f;
        if (delta > 0.5f) delta = 0.5f;
    }
    if (out_peak_db) {
        *out_peak_db = y1;
    }
    return ((float)best + delta) * bin_hz / 1000.0f;
}

// Detect hidden SCA (67 kHz) / RDS2 (66.5/71.25/76 kHz) / DARC (76 kHz) spikes
// across raw FFT bins up to the real Nyquist/table ceiling (74.6..76 kHz).
void tuner_mpx_detect_high_subcarrier(const float *power, int bins, float bin_hz,
                                      float floor_db, float *out_khz,
                                      float *out_db, float *out_prom_db,
                                      float *out_max_khz)
{
    if (out_khz) *out_khz = 0.0f;
    if (out_db) *out_db = floor_db;
    if (out_prom_db) *out_prom_db = 0.0f;
    if (out_max_khz) *out_max_khz = 0.0f;
    if (!power || bins < 4 || bin_hz <= 0.0f) {
        return;
    }

    float max_hz = (float)(bins - 1) * bin_hz;
    if (max_hz > 76500.0f) {
        max_hz = 76500.0f;
    }
    if (out_max_khz) {
        *out_max_khz = max_hz / 1000.0f;
    }
    if (max_hz < 67000.0f) {
        return;
    }

    float peak_db = floor_db;
    float peak_khz = tuner_mpx_parabolic_peak_khz(
        power, bins, bin_hz, 66500.0f, max_hz, &peak_db);
    float prom = peak_db - floor_db;
    if (prom < 0.0f) {
        prom = 0.0f;
    }
    if (out_khz) *out_khz = (prom >= 6.0f) ? peak_khz : 0.0f;
    if (out_db) *out_db = peak_db;
    if (out_prom_db) *out_prom_db = prom;
}

esp_err_t tuner_spectrum_capture_mpx(bool reset, tuner_mpx_spectrum_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    out->mpx_power_dbr = NAN;

    if (tuner_controller_is_seeking() || s_sweep_running ||
        tuner_controller_time_signal_is_active()) {
        return ESP_ERR_INVALID_STATE;
    }

    tuner_state_t state = tuner_controller_get_state();
    tuner_ext_state_t ext = {0};
    tuner_controller_get_ext_state(&ext);

    const bool is_fm_band = (state.active_band == TEF_BAND_FM ||
                             state.active_band == TEF_BAND_OIRT);
    if (!is_fm_band || ext.settings.demod != TEF_DEMOD_WFM ||
        ext.raw_mode != TUNER_RAW_MODE_OFF) {
        return ESP_ERR_INVALID_STATE;
    }

    ensure_locks();
    if (!s_mpx_mutex) {
        return ESP_ERR_NO_MEM;
    }
    if (xSemaphoreTake(s_mpx_mutex, pdMS_TO_TICKS(250)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    if (!s_mpx_work) {
        s_mpx_work = (mpx_work_t *)alloc_prefer_psram(sizeof(mpx_work_t));
        if (!s_mpx_work) {
            xSemaphoreGive(s_mpx_mutex);
            return ESP_ERR_NO_MEM;
        }
        s_mpx_work->range_db = 60U;
        mpx_work_reset(s_mpx_work, ext.freq_hz);
    }

    mpx_work_t *w = s_mpx_work;
    uint32_t freq_hz = ext.freq_hz ? ext.freq_hz : (state.status.frequency * 1000U);
    if (reset || w->last_freq_hz != freq_hz) {
        mpx_work_reset(w, freq_hz);
    }

    uint32_t rate_hz = 0;
    esp_err_t err = tef6686_mpx_capture(w->samples, &rate_hz);
    if (err != ESP_OK) {
        xSemaphoreGive(s_mpx_mutex);
        return err;
    }

    // Peak deviation is sampled at a steady 100 ms cadence by event_task
    // so MPX captures do not race on clearing the DSP min/max window.
    uint16_t peak_dev_khz10 = state.deviation_khz10;

    const int n = MPX_FFT_N;
    const int h = MPX_FFT_HALF;
    const int bins = MPX_MAX_BINS;
    const float rate = (float)rate_hz;
    const float full = (14540.0f / 256.0f) * ((float)n / 4.0f) * (168750.0f / rate);

    float mean = 0.0f;
    for (int i = 0; i < n; i++) {
        mean += (float)w->samples[i];
    }
    mean /= (float)n;

    // Pack even samples into real part and odd samples into imaginary part
    // for an N/2-point complex FFT (PE5PVB spectrum.cpp).
    const float two_pi_over_n = (2.0f * MPX_PI_F) / (float)n;
    for (int i = 0; i < h; i++) {
        float w0 = 0.5f - 0.5f * cosf(two_pi_over_n * (float)(2 * i));
        float w1 = 0.5f - 0.5f * cosf(two_pi_over_n * (float)(2 * i + 1));
        w->re[i] = ((float)w->samples[2 * i] - mean) * w0;
        w->im[i] = ((float)w->samples[2 * i + 1] - mean) * w1;
    }

    complex_fft(w->re, w->im, h);

    float total = 0.0f;
    for (int k = 0; k < bins; k++) {
        const int m = (h - k) % h;
        const float even_re = (w->re[k] + w->re[m]) * 0.5f;
        const float even_im = (w->im[k] - w->im[m]) * 0.5f;
        const float odd_re = (w->im[k] + w->im[m]) * 0.5f;
        const float odd_im = (w->re[m] - w->re[k]) * 0.5f;
        const float c = cosf(two_pi_over_n * (float)k);
        const float s = -sinf(two_pi_over_n * (float)k);
        const float re = even_re + c * odd_re - s * odd_im;
        const float im = even_im + c * odd_im + s * odd_re;
        const float loss = cosf((MPX_PI_F * 0.5f) * (float)k / (float)n);
        const float resp = mpx_response((float)k * rate / (float)n);
        const float denom = full * loss * resp;
        const float p = (denom > 0.0f) ? ((re * re + im * im) / (denom * denom)) : 0.0f;
        if (k > 0) {
            total += p;
        }
        w->power[k] = w->first ? p : (w->power[k] + (p - w->power[k]) * 0.3f);
    }
    w->first = false;

    // ITU-R BS.412 MPX power over the last 60 seconds relative to a 19 kHz sine (0 dBr).
    int64_t now_ms = esp_timer_get_time() / 1000LL;
    int64_t elapsed_sec = (now_ms >= w->since_ms) ? ((now_ms - w->since_ms) / 1000LL) : 0;
    int slot = (int)(elapsed_sec % 60LL);
    if (slot != w->slot) {
        // Clear any skipped slots if polling paused for more than 1 s.
        int64_t advance = elapsed_sec;
        if (advance >= 60) {
            memset(w->second, 0, sizeof(w->second));
            memset(w->spectra, 0, sizeof(w->spectra));
            w->since_ms = now_ms;
            slot = 0;
        } else {
            int cur = w->slot;
            while (cur != slot) {
                cur = (cur + 1) % 60;
                w->second[cur] = 0.0f;
                w->spectra[cur] = 0;
            }
        }
        w->slot = slot;
    }
    w->second[slot] += total;
    w->spectra[slot]++;

    float power_sum = 0.0f;
    uint32_t power_count = 0;
    for (int i = 0; i < 60; i++) {
        power_sum += w->second[i];
        power_count += w->spectra[i];
    }
    float mpx_power_dbr = NAN;
    if (power_count > 0U) {
        mpx_power_dbr = 10.0f * log10f(
            (75.0f * 75.0f * power_sum / (float)power_count) / (1.5f * 19.0f * 19.0f) + 1e-9f);
    }

    // Dynamic range follows the 10th-percentile noise floor with 3 dB headroom.
    float floor_db = -(float)w->range_db;
    int last = (int)(73000.0f * (float)n / rate);
    if (last > bins) last = bins;
    if (last > 12) {
        int count = last - 1;
        for (int k = 1; k < last; k++) {
            w->sorted[k - 1] = w->power[k];
        }
        qsort(w->sorted, (size_t)count, sizeof(float), compare_float_asc);
        int idx = last / 10;
        if (idx >= count) idx = count - 1;
        floor_db = 10.0f * log10f(w->sorted[idx] + 1e-9f) - 3.0f;
        int candidate = ((int)(-floor_db + 3.0f) / 4) * 4;
        if (candidate < 20) candidate = 20;
        if (candidate > 80) candidate = 80;
        if (candidate != (int)w->range_db &&
            (candidate > (int)w->range_db || -floor_db < (float)w->range_db - 7.0f)) {
            if (++w->range_votes >= 8U) {
                w->range_votes = 0;
                w->range_db = (uint8_t)candidate;
            }
        } else {
            w->range_votes = 0;
        }
    }

    const bool polar_locked = tef6686_is_polar_locked();
    const bool is_oirt = (state.active_band == TEF_BAND_OIRT);
    const bool use_polar_pilot = polar_locked || (is_oirt && !state.status.stereo);
    const float bin_hz = rate / (float)n;
    const float pilot_center = use_polar_pilot ? 31250.0f : 19000.0f;
    const float pilot_khz = mpx_band_deviation(
        w->power, bins, bin_hz,
        pilot_center - 2.5f * bin_hz, pilot_center + 2.5f * bin_hz);
    const float rds_khz = mpx_band_deviation(w->power, bins, bin_hz, 54600.0f, 59400.0f);

    float hi_sub_khz = 0.0f;
    float hi_sub_db = floor_db;
    float hi_sub_prom_db = 0.0f;
    float hi_max_khz = 0.0f;
    tuner_mpx_detect_high_subcarrier(w->power, bins, bin_hz, floor_db + 3.0f,
                                     &hi_sub_khz, &hi_sub_db,
                                     &hi_sub_prom_db, &hi_max_khz);

    // Map FFT bins onto 292 display columns at 250 Hz/column (0..73 kHz).
    const float range_f = (float)w->range_db;
    for (uint32_t k = 0; k < TUNER_MPX_DISPLAY_BINS; k++) {
        const float from = ((float)k - 0.5f) * 250.0f / bin_hz;
        const float to = ((float)k + 0.5f) * 250.0f / bin_hz;
        float p = -1.0f;
        int b_start = (int)ceilf(from);
        if (b_start < 0) b_start = 0;
        int b_end = (int)floorf(to);
        for (int b = b_start; b <= b_end && b < bins; b++) {
            if (w->power[b] > p) {
                p = w->power[b];
            }
        }
        if (p < 0.0f) {
            int b = (int)to;
            if (b < 0) b = 0;
            if (b > bins - 2) b = bins - 2;
            float frac = ((float)k * 250.0f / bin_hz) - (float)b;
            p = w->power[b] + (w->power[b + 1] - w->power[b]) * frac;
            if (p < 0.0f) p = 0.0f;
        }
        int h_val = (int)(201.0f + 10.0f * log10f(p + 1e-9f) * 200.0f / range_f);
        if (h_val < 1) h_val = 1;
        if (h_val > 201) h_val = 201;
        out->bins[k] = (uint8_t)h_val;
    }

    out->valid = true;
    out->polar = polar_locked;
    out->oirt = is_oirt;
    out->freq_hz = freq_hz;
    out->sample_rate_hz = rate_hz;
    out->peak_dev_khz10 = peak_dev_khz10;
    out->pilot_khz = pilot_khz;
    out->rds_khz = rds_khz;
    out->mpx_power_dbr = mpx_power_dbr;
    out->hi_sub_khz = hi_sub_khz;
    out->hi_sub_db = hi_sub_db;
    out->hi_sub_prom_db = hi_sub_prom_db;
    out->hi_max_khz = hi_max_khz;
    out->range_db = w->range_db;

    xSemaphoreGive(s_mpx_mutex);
    return ESP_OK;
}

// --- Non-intrusive 40 kHz live complex I/Q spectrum/waterfall (DXChat L15) ---

static int dsp_ring_iq_sideband_for_demod(tef_demod_t demod, bool cw_reverse)
{
    switch (demod) {
    case TEF_DEMOD_LSB:
        return -1;
    case TEF_DEMOD_USB:
    case TEF_DEMOD_RTTY:
    case TEF_DEMOD_PSK:
        return 1;
    case TEF_DEMOD_CW:
        return cw_reverse ? -1 : 1;
    default:
        return 0;
    }
}

static int32_t dsp_ring_iq_filter_hz(const tuner_ext_state_t *ext,
                                 const tuner_xdr_settings_t *xdr)
{
    if (ext->settings.am_filter >= 1U && ext->settings.am_filter <= TEF6686_AM_FILTER_COUNT) {
        uint16_t w10 = tef6686_get_am_filter_width(ext->settings.am_filter);
        if (w10 > 0U) {
            return (int32_t)w10 * 100L;
        }
    }
    if (xdr->am_bandwidth_khz > 0U) {
        return (int32_t)xdr->am_bandwidth_khz * 1000L;
    }
    if (ext->settings.demod == TEF_DEMOD_NFM) {
        return 12000L;
    }
    return (ext->settings.demod == TEF_DEMOD_AM) ? 6000L : 2400L;
}

static void dsp_ring_iq_fill_snapshot_locked(tuner_dsp_ring_iq_snapshot_t *out)
{
    out->valid = true;
    out->inverted = s_live_last_inverted;
    out->experimental = tef6686_dsp_ring_iq_is_experimental();
    out->sample_rate_hz = s_live_last_rate_hz;
    out->center_hz = s_live_scope->center;
    out->dial_hz = s_live_scope->dial;
    out->span_hz = iq_scope_span_hz(s_live_scope);
    out->origin_hz = s_live_scope->origin;
    out->view_start_hz = iq_scope_view_start_hz(s_live_scope);
    out->cursor_px = (int16_t)iq_scope_cursor_px(s_live_scope);
    out->sideband = s_live_last_sideband;
    out->filter_hz = s_live_last_filter_hz;
    out->zoom = (uint8_t)(s_live_scope->zoom & 3);
    out->error_code = s_live_last_error_code;
    out->patch_version = (uint16_t)tef6686_get_patch_version();
    out->floor_dbfs = s_live_scope->floor_dbfs;
    out->peak_snr_db = s_live_scope->peak_snr_db;
    memcpy(out->profile, s_live_scope->profile, TUNER_DSP_RING_IQ_POINTS);
    memcpy(out->trace, s_live_scope->trace, TUNER_DSP_RING_IQ_WIDTH);
    for (uint32_t i = 0; i < TUNER_DSP_RING_IQ_POINTS; i++) {
        out->wf_row[i] = (uint8_t)iq_scope_row_code(s_live_scope, 0, (int)i);
    }
}

static void dsp_ring_iq_free_locked(void)
{
    if (s_live_scope) {
        iq_scope_deinit(s_live_scope, live_scope_free);
        free(s_live_scope);
        s_live_scope = NULL;
    }
    if (s_live_raw) {
        free(s_live_raw);
        s_live_raw = NULL;
    }
    if (s_dsp_ring_iq_direct_raw) {
        free(s_dsp_ring_iq_direct_raw);
        s_dsp_ring_iq_direct_raw = NULL;
    }
    if (s_live_block) {
        free(s_live_block);
        s_live_block = NULL;
    }
    s_live_has_snapshot = false;
    s_live_last_inverted = false;
    s_live_last_rate_hz = 0;
    s_live_last_sideband = 0;
    s_live_last_filter_hz = 0;
}

bool tuner_spectrum_get_dsp_ring_iq(tuner_dsp_ring_iq_snapshot_t *out)
{
    if (!out) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->cursor_px = -1;
    out->experimental = tef6686_dsp_ring_iq_is_experimental();
    out->error_code = tef6686_dsp_ring_iq_last_error();

    if (!s_live_mutex) {
        return false;
    }
    if (xSemaphoreTake(s_live_mutex, pdMS_TO_TICKS(50)) != pdTRUE) {
        return false;
    }
    bool ok = false;
    if (s_live_has_snapshot && s_live_scope && s_live_scope->count > 0) {
        dsp_ring_iq_fill_snapshot_locked(out);
        ok = true;
    }
    xSemaphoreGive(s_live_mutex);
    return ok;
}

void tuner_spectrum_stop_dsp_ring_iq(void)
{
    bool reloaded = false;
    ensure_locks();
    if (s_live_mutex && xSemaphoreTake(s_live_mutex, pdMS_TO_TICKS(500)) == pdTRUE) {
        (void)tef6686_dsp_ring_iq_exit(&reloaded);
        dsp_ring_iq_free_locked();
        xSemaphoreGive(s_live_mutex);
        if (reloaded) {
            tuner_controller_reapply_active_params();
        }
        return;
    }
    (void)tef6686_dsp_ring_iq_exit(&reloaded);
    if (reloaded) {
        tuner_controller_reapply_active_params();
    }
}

esp_err_t tuner_spectrum_capture_dsp_ring_iq(bool reset, int zoom, int theme,
                                         tuner_dsp_ring_iq_snapshot_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    out->cursor_px = -1;
    out->experimental = tef6686_dsp_ring_iq_is_experimental();

    if (tuner_controller_is_seeking() || s_sweep_running ||
        tuner_controller_time_signal_is_active()) {
        return ESP_ERR_INVALID_STATE;
    }

    ensure_locks();
    if (!s_live_mutex) {
        return ESP_ERR_NO_MEM;
    }
    if (xSemaphoreTake(s_live_mutex, pdMS_TO_TICKS(300)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    // Re-check mutually exclusive states after acquiring s_live_mutex.
    if (tuner_controller_is_seeking() || s_sweep_running ||
        tuner_controller_time_signal_is_active()) {
        xSemaphoreGive(s_live_mutex);
        return ESP_ERR_INVALID_STATE;
    }
    tuner_state_t state = tuner_controller_get_state();
    tuner_ext_state_t ext = {0};
    tuner_controller_get_ext_state(&ext);
    tuner_xdr_settings_t xdr = {0};
    tuner_controller_get_xdr_settings(&xdr);

    if (state.active_band == TEF_BAND_FM || state.active_band == TEF_BAND_OIRT ||
        ext.settings.demod == TEF_DEMOD_WFM || ext.raw_mode != TUNER_RAW_MODE_OFF) {
        bool reloaded = false;
        (void)tef6686_dsp_ring_iq_exit(&reloaded);
        dsp_ring_iq_free_locked();
        xSemaphoreGive(s_live_mutex);
        if (reloaded) {
            tuner_controller_reapply_active_params();
        }
        return ESP_ERR_INVALID_STATE;
    }

    if (reset) {
        dsp_ring_iq_free_locked();
    }
    if (!s_live_scope) {
        s_live_scope = (iq_scope_t *)alloc_prefer_psram(sizeof(iq_scope_t));
        s_live_raw = (tef_dsp_ring_iq_raw_t *)alloc_prefer_psram(sizeof(tef_dsp_ring_iq_raw_t));
        s_live_block = (iq_spectrum_block_t *)alloc_prefer_psram(sizeof(iq_spectrum_block_t));
        if (!s_live_scope || !s_live_raw || !s_live_block ||
            !iq_scope_init(s_live_scope, live_scope_alloc, live_scope_free)) {
            dsp_ring_iq_free_locked();
            xSemaphoreGive(s_live_mutex);
            return ESP_ERR_NO_MEM;
        }
    }

    if (zoom < 0) zoom = 0;
    if (zoom > 3) zoom = 3;
    if (theme < 0) theme = 0;
    if (theme > 2) theme = 2;

    const int sideband = dsp_ring_iq_sideband_for_demod(ext.settings.demod, ext.decoder_reverse);
    const int32_t filter_hz = dsp_ring_iq_filter_hz(&ext, &xdr);
    const int32_t dial_hz = (int32_t)(ext.freq_hz ? ext.freq_hz : (state.status.frequency * 1000U));

    iq_scope_set_zoom(s_live_scope, (unsigned)zoom);
    iq_scope_style(s_live_scope, theme, sideband, (int)filter_hz);

    const tef_patch_variant_t before_var = tef6686_get_patch_variant();
    esp_err_t err = tef6686_dsp_ring_iq_capture(reset, s_live_raw);
    const tef_patch_variant_t after_var = tef6686_get_patch_variant();
    const int32_t live_err = tef6686_dsp_ring_iq_last_error();
    out->error_code = live_err;
    out->patch_version = (uint16_t)tef6686_get_patch_version();
    out->experimental = tef6686_dsp_ring_iq_is_experimental();
    s_live_last_error_code = live_err;

    // Reapply full AM/SSB/CW parameters whenever the TEF patch was reloaded
    // (either entering TEF_PATCH_LIVE or rolling back after a failure).
    const bool need_reapply = (before_var != after_var) || (err == ESP_ERR_INVALID_RESPONSE);

    if (err != ESP_OK) {
        if (err != ESP_ERR_NOT_FOUND) {
            dsp_ring_iq_free_locked();
        }
        xSemaphoreGive(s_live_mutex);
        if (need_reapply) {
            tuner_controller_reapply_active_params();
        }
        return err;
    }

    memset(s_live_block, 0, sizeof(*s_live_block));
    s_live_block->dial_hz = dial_hz;
    s_live_block->center_hz = s_live_raw->center_hz;
    s_live_block->twice_rate = s_live_raw->twice_rate;
    s_live_block->inverted = s_live_raw->inverted;
    s_live_block->half_block = true;
    memcpy(s_live_block->iq, s_live_raw->iq, TEF_DSP_RING_IQ_WORDS * sizeof(int16_t));

    if (!iq_scope_push(s_live_scope, s_live_block)) {
        xSemaphoreGive(s_live_mutex);
        if (need_reapply) {
            tuner_controller_reapply_active_params();
        }
        return ESP_ERR_INVALID_RESPONSE;
    }

    s_live_has_snapshot = true;
    s_live_last_inverted = s_live_raw->inverted;
    s_live_last_rate_hz = s_live_raw->twice_rate / 2U;
    s_live_last_sideband = (int8_t)sideband;
    s_live_last_filter_hz = filter_hz;
    dsp_ring_iq_fill_snapshot_locked(out);

    xSemaphoreGive(s_live_mutex);
    if (need_reapply) {
        tuner_controller_reapply_active_params();
    }
    return ESP_OK;
}

esp_err_t tuner_spectrum_capture_dsp_ring_iq_raw(tef_dsp_ring_iq_raw_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));

    if (tuner_controller_is_seeking() || s_sweep_running ||
        tuner_controller_time_signal_is_active()) {
        return ESP_ERR_INVALID_STATE;
    }

    ensure_locks();
    if (!s_live_mutex) {
        return ESP_ERR_NO_MEM;
    }
    if (xSemaphoreTake(s_live_mutex, pdMS_TO_TICKS(300)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    tuner_state_t state = tuner_controller_get_state();
    tuner_ext_state_t ext = {0};
    tuner_controller_get_ext_state(&ext);
    if (tuner_controller_is_seeking() || s_sweep_running ||
        tuner_controller_time_signal_is_active() ||
        state.active_band == TEF_BAND_FM || state.active_band == TEF_BAND_OIRT ||
        ext.settings.demod == TEF_DEMOD_WFM ||
        ext.raw_mode != TUNER_RAW_MODE_OFF || ext.iq_active) {
        xSemaphoreGive(s_live_mutex);
        return ESP_ERR_INVALID_STATE;
    }

    if (!s_dsp_ring_iq_direct_raw) {
        s_dsp_ring_iq_direct_raw =
            (tef_dsp_ring_iq_raw_t *)alloc_prefer_psram(sizeof(tef_dsp_ring_iq_raw_t));
        if (!s_dsp_ring_iq_direct_raw) {
            xSemaphoreGive(s_live_mutex);
            return ESP_ERR_NO_MEM;
        }
    }

    const tef_patch_variant_t before_var = tef6686_get_patch_variant();
    esp_err_t err = tef6686_dsp_ring_iq_capture(true, s_dsp_ring_iq_direct_raw);
    const tef_patch_variant_t after_var = tef6686_get_patch_variant();
    const bool need_reapply = (before_var != after_var) ||
                              (err == ESP_ERR_INVALID_RESPONSE);

    if (err != ESP_OK) {
        xSemaphoreGive(s_live_mutex);
        if (need_reapply) {
            tuner_controller_reapply_active_params();
        }
        return err;
    }

    memcpy(out, s_dsp_ring_iq_direct_raw, sizeof(*out));
    xSemaphoreGive(s_live_mutex);
    if (need_reapply) {
        tuner_controller_reapply_active_params();
    }
    return ESP_OK;
}

static uint32_t spectrum_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

esp_err_t tuner_spectrum_stream_dsp_ring_iq_raw(
    uint32_t blocks, tuner_dsp_ring_iq_stream_block_fn on_block, void *ctx,
    tuner_dsp_ring_iq_stream_result_t *out_result)
{
    if (!out_result) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out_result, 0, sizeof(*out_result));
    out_result->first_error = ESP_OK;

    if (blocks == 0U || blocks > 64U || !on_block) {
        out_result->failed = 1;
        out_result->first_error = ESP_ERR_INVALID_ARG;
        return ESP_ERR_INVALID_ARG;
    }
    if (tuner_controller_is_seeking() || s_sweep_running) {
        out_result->failed = 1;
        out_result->first_error = ESP_ERR_INVALID_STATE;
        return ESP_ERR_INVALID_STATE;
    }

    ensure_locks();
    if (!s_live_mutex) {
        out_result->failed = 1;
        out_result->first_error = ESP_ERR_NO_MEM;
        return ESP_ERR_NO_MEM;
    }
    if (xSemaphoreTake(s_live_mutex, pdMS_TO_TICKS(300)) != pdTRUE) {
        out_result->failed = 1;
        out_result->first_error = ESP_ERR_TIMEOUT;
        return ESP_ERR_TIMEOUT;
    }

    tuner_state_t state = tuner_controller_get_state();
    tuner_ext_state_t ext = {0};
    tuner_controller_get_ext_state(&ext);
    if (tuner_controller_is_seeking() || s_sweep_running ||
        tuner_controller_time_signal_is_active() ||
        state.active_band == TEF_BAND_FM || state.active_band == TEF_BAND_OIRT ||
        ext.settings.demod == TEF_DEMOD_WFM ||
        ext.raw_mode != TUNER_RAW_MODE_OFF || ext.iq_active) {
        xSemaphoreGive(s_live_mutex);
        out_result->failed = 1;
        out_result->first_error = ESP_ERR_INVALID_STATE;
        return ESP_ERR_INVALID_STATE;
    }

    if (!s_dsp_ring_iq_direct_raw) {
        s_dsp_ring_iq_direct_raw =
            (tef_dsp_ring_iq_raw_t *)alloc_prefer_psram(sizeof(tef_dsp_ring_iq_raw_t));
        if (!s_dsp_ring_iq_direct_raw) {
            xSemaphoreGive(s_live_mutex);
            out_result->failed = 1;
            out_result->first_error = ESP_ERR_NO_MEM;
            return ESP_ERR_NO_MEM;
        }
    }

    const tef_patch_variant_t before_var = tef6686_get_patch_variant();
    esp_err_t err = tef6686_dsp_ring_iq_stream_begin();
    const tef_patch_variant_t after_begin_var = tef6686_get_patch_variant();
    bool need_reapply = (before_var != after_begin_var) ||
                        (err == ESP_ERR_INVALID_RESPONSE);
    if (err != ESP_OK) {
        out_result->failed = 1;
        out_result->first_error = err;
        xSemaphoreGive(s_live_mutex);
        if (need_reapply) {
            tuner_controller_reapply_active_params();
        }
        return err;
    }

    const uint32_t stream_start_ms = spectrum_now_ms();
    for (uint32_t i = 0U; i < blocks; i++) {
        const uint32_t t_ms = spectrum_now_ms() - stream_start_ms;
        err = tef6686_dsp_ring_iq_stream_next(s_dsp_ring_iq_direct_raw);
        if (err != ESP_OK) {
            out_result->failed = 1;
            out_result->first_error = err;
            if (err == ESP_ERR_INVALID_RESPONSE ||
                tef6686_get_patch_variant() != after_begin_var) {
                need_reapply = true;
            }
            break;
        }
        out_result->ok++;
        on_block(ctx, i, blocks, t_ms, s_dsp_ring_iq_direct_raw);
    }
    out_result->elapsed_ms = spectrum_now_ms() - stream_start_ms;
    if (tef6686_get_patch_variant() != before_var) {
        need_reapply = true;
    }

    xSemaphoreGive(s_live_mutex);
    if (need_reapply) {
        tuner_controller_reapply_active_params();
    }
    return out_result->first_error;
}

// --- Band sweep engine (aligned with PE5PVB v3.0.0 spectrum.cpp) ---

static bool band_is_fm_sweep(tef_band_t band)
{
    return band == TEF_BAND_FM || band == TEF_BAND_OIRT;
}

esp_err_t tuner_spectrum_plan_sweep(tef_band_t band, uint32_t start_khz,
                                    uint32_t end_khz, uint32_t step_khz,
                                    tef_band_t cur_band, uint32_t cur_freq_khz,
                                    bool air_supported,
                                    tuner_sweep_plan_t *job)
{
    if (!job) {
        return ESP_ERR_INVALID_ARG;
    }

    uint32_t band_lo = 87500U, band_hi = 108000U, def_step = 100U;
    uint32_t min_step = 10U;

    switch (band) {
    case TEF_BAND_FM:
        band_lo = 87500U;
        band_hi = 108000U;
        def_step = 100U;
        min_step = 10U;
        break;
    case TEF_BAND_OIRT:
        band_lo = 65000U;
        band_hi = 74000U;
        def_step = 50U;
        min_step = 10U;
        break;
    case TEF_BAND_AIR:
        if (!air_supported) {
            return ESP_ERR_NOT_SUPPORTED;
        }
        band_lo = 108000U;
        band_hi = 327100U;
        def_step = 50U;
        min_step = 5U;
        break;
    case TEF_BAND_LW:
        band_lo = 144U;
        band_hi = 288U;
        def_step = 3U;
        min_step = 1U;
        break;
    case TEF_BAND_MW:
        band_lo = 522U;
        band_hi = 1710U;
        def_step = 9U;
        min_step = 1U;
        break;
    case TEF_BAND_SW:
        band_lo = 1711U;
        band_hi = 29999U;
        def_step = 5U;
        min_step = 1U;
        break;
    default:
        return ESP_ERR_NOT_SUPPORTED;
    }

    if (start_khz == 0U || end_khz == 0U) {
        if (band == TEF_BAND_SW) {
            // Default to a 1000 kHz window around current SW frequency or 49m band.
            uint32_t center = (cur_band == TEF_BAND_SW &&
                               cur_freq_khz >= band_lo &&
                               cur_freq_khz <= band_hi)
                                  ? cur_freq_khz
                                  : 6050U;
            start_khz = (center > band_lo + 500U) ? (center - 500U) : band_lo;
            end_khz = start_khz + 1000U;
            if (end_khz > band_hi) {
                end_khz = band_hi;
                start_khz = (end_khz > 1000U) ? (end_khz - 1000U) : band_lo;
            }
        } else if (band == TEF_BAND_AIR) {
            // Default to the civil aviation voice band (118-137 MHz, 381 pts @ 50 kHz).
            start_khz = 118000U;
            end_khz = 137000U;
        } else {
            start_khz = band_lo;
            end_khz = band_hi;
        }
    }

    if (start_khz < band_lo) start_khz = band_lo;
    if (end_khz > band_hi) end_khz = band_hi;
    if (end_khz <= start_khz) {
        return ESP_ERR_INVALID_ARG;
    }

    if (step_khz == 0U) {
        step_khz = def_step;
    }
    if (step_khz < min_step) {
        step_khz = min_step;
    }
    // Snap FM/OIRT frequencies and step to 10 kHz TEF6686 tune granularity.
    if (band_is_fm_sweep(band)) {
        start_khz = (start_khz / 10U) * 10U;
        end_khz = (end_khz / 10U) * 10U;
        step_khz = ((step_khz + 5U) / 10U) * 10U;
        if (step_khz < 10U) step_khz = 10U;
    }

    uint32_t span = end_khz - start_khz;
    uint32_t points = (span + step_khz - 1U) / step_khz + 1U;
    if (points > TUNER_SWEEP_MAX_POINTS) {
        uint32_t min_needed = (span + (TUNER_SWEEP_MAX_POINTS - 2U)) / (TUNER_SWEEP_MAX_POINTS - 1U);
        if (band_is_fm_sweep(band)) {
            min_needed = ((min_needed + 9U) / 10U) * 10U;
        } else if (band == TEF_BAND_AIR) {
            min_needed = ((min_needed + 4U) / 5U) * 5U;
        }
        step_khz = min_needed;
        points = (span + step_khz - 1U) / step_khz + 1U;
        if (points > TUNER_SWEEP_MAX_POINTS) {
            points = TUNER_SWEEP_MAX_POINTS;
        }
    }

    job->band = band;
    job->start_khz = start_khz;
    job->end_khz = end_khz;
    job->step_khz = step_khz;
    job->total_points = (uint16_t)points;
    return ESP_OK;
}

static esp_err_t normalize_sweep_params(tef_band_t band, uint32_t start_khz,
                                        uint32_t end_khz, uint32_t step_khz,
                                        tuner_sweep_plan_t *job)
{
    tuner_state_t st = tuner_controller_get_state();
    tef_capabilities_t caps = {0};
    tef6686_get_capabilities(&caps);
    return tuner_spectrum_plan_sweep(band, start_khz, end_khz, step_khz,
                                     st.active_band, st.status.frequency,
                                     caps.supports_air_band, job);
}

static void sweep_task(void *arg)
{
    (void)arg;
    tuner_sweep_plan_t job = s_sweep_job;
    const bool is_fm = band_is_fm_sweep(job.band);
    const bool is_air = (job.band == TEF_BAND_AIR);

    tuner_state_t saved_state = tuner_controller_get_state();
    tuner_ext_state_t saved_ext = {0};
    tuner_controller_get_ext_state(&saved_ext);
    tuner_xdr_settings_t saved_xdr = {0};
    tuner_controller_get_xdr_settings(&saved_xdr);

    (void)tuner_controller_set_scan_mute(true);

    // Ensure the tuner patch matches the sweep band (plain WFM or plain AM).
    if (is_fm) {
        (void)tef6686_tune_hz(job.start_khz * 1000U, TEF_DEMOD_WFM, 0, false, 0);
    } else {
        (void)tef6686_tune_hz(job.start_khz * 1000U, TEF_DEMOD_AM, 0, false, 0);
    }

    // PE5PVB sweep filter strategy:
    // FM step >= 50 kHz uses auto BW; zoomed-in steps (< 50 kHz) use 36 kHz custom filter.
    // AM bands use 3 kHz narrow filter.
    if (is_fm) {
        if (job.step_khz >= 50U) {
            (void)tef6686_set_bandwidth_fm_auto();
        } else {
            (void)tef6686_set_fm_filter_custom(36U);
        }
    } else {
        (void)tef6686_set_bandwidth_am(3U);
    }

    bool finished_all = true;
    for (uint16_t i = 0; i < job.total_points; i++) {
        if (s_sweep_abort) {
            finished_all = false;
            break;
        }

        uint32_t f = job.start_khz + (uint32_t)i * job.step_khz;
        if (f > job.end_khz) {
            f = job.end_khz;
        }

        esp_err_t tune_err = is_fm ? tef6686_tune_fm(f)
                           : is_air ? tef6686_tune_hz(f * 1000U, TEF_DEMOD_AM, 0, false, 0)
                                    : tef6686_tune_am(f);
        int16_t level_db10 = TUNER_SWEEP_LEVEL_NONE;
        if (tune_err == ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(is_fm ? SWEEP_SETTLE_FM_MS : SWEEP_SETTLE_AM_MS));
            if (s_sweep_abort) {
                finished_all = false;
                break;
            }
            if (is_fm) {
                int32_t sum = 0;
                int reads = 0;
                for (int r = 0; r < SWEEP_READS_FM; r++) {
                    tef_quality_t q = {0};
                    if (tef6686_get_quality(&q) == ESP_OK) {
                        sum += q.level;
                        reads++;
                    }
                    if (r + 1 < SWEEP_READS_FM) {
                        vTaskDelay(pdMS_TO_TICKS(2));
                    }
                }
                if (reads > 0) {
                    level_db10 = (int16_t)(sum / reads);
                }
            } else {
                tef_quality_t q = {0};
                if (tef6686_get_quality_am(&q) == ESP_OK) {
                    level_db10 = q.level;
                }
            }
        }

        xSemaphoreTake(s_sweep_mutex, portMAX_DELAY);
        if (s_sweep_snap && i < TUNER_SWEEP_MAX_POINTS) {
            s_sweep_snap->levels_db10[i] = level_db10;
            s_sweep_snap->scanned_points = (uint16_t)(i + 1U);
        }
        xSemaphoreGive(s_sweep_mutex);
    }

    // Restore original bandwidth and tuned frequency (unless aborted by a new tune).
    if (!s_sweep_skip_restore_freq) {
        uint32_t restore_hz = saved_ext.freq_hz
                                  ? saved_ext.freq_hz
                                  : (saved_state.status.frequency * 1000U);
        esp_err_t rerr = tef6686_tune_hz(restore_hz, saved_ext.settings.demod,
                                         (int32_t)saved_ext.decoder_pitch_hz,
                                         saved_ext.decoder_reverse, 0);
        if (rerr != ESP_OK) {
            ESP_LOGW(TAG, "Sweep restore tune failed: %s", esp_err_to_name(rerr));
        }
        if (saved_ext.settings.demod == TEF_DEMOD_WFM) {
            if (saved_ext.settings.fm_custom_bw_khz > 0U) {
                (void)tef6686_set_fm_filter_custom(saved_ext.settings.fm_custom_bw_khz);
            } else if (saved_xdr.fm_bandwidth_khz > 0U) {
                (void)tef6686_set_bandwidth_fm(saved_xdr.fm_bandwidth_khz);
            } else {
                (void)tef6686_set_bandwidth_fm_auto();
            }
        } else {
            if (saved_ext.settings.am_filter > 0U) {
                (void)tef6686_set_am_filter(saved_ext.settings.am_filter);
            } else if (saved_xdr.am_bandwidth_khz > 0U) {
                (void)tef6686_set_bandwidth_am(saved_xdr.am_bandwidth_khz);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(is_fm ? 6 : 9));
    }

    (void)tuner_controller_set_scan_mute(false);

    xSemaphoreTake(s_sweep_mutex, portMAX_DELAY);
    if (s_sweep_snap) {
        s_sweep_snap->running = false;
        s_sweep_snap->completed = finished_all;
    }
    s_sweep_running = false;
    s_sweep_task = NULL;
    xSemaphoreGive(s_sweep_mutex);

    vTaskDelete(NULL);
}

static void sweep_stop_internal(bool skip_restore_freq)
{
    if (!s_sweep_running && !s_sweep_task) {
        return;
    }
    s_sweep_skip_restore_freq = skip_restore_freq;
    s_sweep_abort = true;

    for (int waited = 0; waited < 600; waited += 10) {
        if (!s_sweep_running && s_sweep_task == NULL) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

esp_err_t tuner_spectrum_sweep_start(tef_band_t band, uint32_t start_khz,
                                     uint32_t end_khz, uint32_t step_khz)
{
    if (tuner_controller_is_seeking() ||
        tuner_controller_time_signal_is_active()) {
        return ESP_ERR_INVALID_STATE;
    }
    tuner_ext_state_t ext = {0};
    tuner_controller_get_ext_state(&ext);
    if (ext.raw_mode != TUNER_RAW_MODE_OFF) {
        return ESP_ERR_INVALID_STATE;
    }

    tuner_sweep_plan_t job = {0};
    esp_err_t err = normalize_sweep_params(band, start_khz, end_khz, step_khz, &job);
    if (err != ESP_OK) {
        return err;
    }

    ensure_locks();
    if (!s_sweep_mutex) {
        return ESP_ERR_NO_MEM;
    }

    // Cancel any previous sweep cleanly (restoring the true tuned frequency first).
    sweep_stop_internal(false);
    // Ensure DSP Ring IQ is stopped and any TEF_PATCH_LIVE image is unloaded before sweeping.
    tuner_spectrum_stop_dsp_ring_iq();

    xSemaphoreTake(s_sweep_mutex, portMAX_DELAY);
    if (!s_sweep_snap) {
        s_sweep_snap = (tuner_sweep_snapshot_t *)alloc_prefer_psram(sizeof(tuner_sweep_snapshot_t));
        if (!s_sweep_snap) {
            xSemaphoreGive(s_sweep_mutex);
            return ESP_ERR_NO_MEM;
        }
    }

    uint32_t next_gen = s_sweep_snap->generation + 1U;
    s_sweep_snap->running = true;
    s_sweep_snap->completed = false;
    s_sweep_snap->generation = next_gen;
    s_sweep_snap->band = job.band;
    s_sweep_snap->start_khz = job.start_khz;
    s_sweep_snap->end_khz = job.end_khz;
    s_sweep_snap->step_khz = job.step_khz;
    s_sweep_snap->total_points = job.total_points;
    s_sweep_snap->scanned_points = 0;
    for (uint32_t i = 0; i < TUNER_SWEEP_MAX_POINTS; i++) {
        s_sweep_snap->levels_db10[i] = TUNER_SWEEP_LEVEL_NONE;
    }

    s_sweep_job = job;
    s_sweep_abort = false;
    s_sweep_skip_restore_freq = false;
    s_sweep_running = true;

    BaseType_t ok = xTaskCreatePinnedToCore(
        sweep_task, "tuner_sweep", 4096, NULL, 3, &s_sweep_task, 0);
    if (ok != pdPASS) {
        s_sweep_snap->running = false;
        s_sweep_running = false;
        s_sweep_task = NULL;
        xSemaphoreGive(s_sweep_mutex);
        return ESP_ERR_NO_MEM;
    }
    xSemaphoreGive(s_sweep_mutex);
    return ESP_OK;
}

void tuner_spectrum_sweep_stop(void)
{
    sweep_stop_internal(false);
}

void tuner_spectrum_sweep_abort_for_tune(void)
{
    sweep_stop_internal(true);
}

bool tuner_spectrum_is_sweeping(void)
{
    return s_sweep_running;
}

void tuner_spectrum_get_sweep(tuner_sweep_snapshot_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    for (uint32_t i = 0; i < TUNER_SWEEP_MAX_POINTS; i++) {
        out->levels_db10[i] = TUNER_SWEEP_LEVEL_NONE;
    }
    if (!s_sweep_mutex) {
        return;
    }
    xSemaphoreTake(s_sweep_mutex, portMAX_DELAY);
    if (s_sweep_snap) {
        *out = *s_sweep_snap;
    }
    xSemaphoreGive(s_sweep_mutex);
}
