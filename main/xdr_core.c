// XDR-GTK protocol core for the headless USB control path. Handles the command
// set needed by fm-dx-webserver/xdr-gtk (handshake 'x', A/B/C/D/F/G/H/I/J/K/M/
// Q/S/T/V/W/Y/Z, 15Hz S/P/R status push, spectral scan via S* commands). This
// intentionally excludes reference-firmware UI, screen, preset, and logbook
// management commands.
//
// Transport: USB CDC primitives from usb_cdc.{c,h}. The xdr_usb module drives
// the reactor loop (read task + 15Hz tick + attach/detach) and calls into
// xdr_core_handle_line / xdr_core_push_status.

#include "xdr_core.h"

#include "app_settings.h"
#include "audio_profile.h"
#include "board_config.h"
#include "board_rtc.h"
#include "firmware_info.h"
#include "quality_history.h"
#include "tef6686.h"
#include "tef6686_xtal_config.h"
#include "tuner_controller.h"
#include "tuner_rules.h"
#include "tuner_spectrum.h"
#include "version.h"
#include "wifi_manager.h"
#include "xdr_sys.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <ctype.h>
#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <inttypes.h>

#ifndef CONFIG_XDR_USB_TASK_PRIO
#define CONFIG_XDR_USB_TASK_PRIO 4
#endif

#define STATUS_INTERVAL_MS  67
#define XDR_SCAN_LINE_MAX   16384
#define XDR_SCAN_QUALITY_DELAY_TICKS 20U
#define XDR_SCAN_QUALITY_TIMEOUT_MS  8U
#define XDR_SCAN_AM_SETTLE_MS        8U
#define XDR_SCAN_SAMPLE_GAP_MS       2U
#define XDR_SCAN_ABORT_WAIT_MS       1500U
#define XDR_SCAN_ABORT_POLL_MS       20U

static const char *TAG = "xdr_core";

static bool xdr_scan_is_active_any(void);
static bool xdr_raw_mode_active(void);
static uint32_t active_audio_fs_hz(void);

typedef struct {
    bool autosquelch_enabled;
    uint32_t status_interval_ms;
    bool dx_scan_enabled;
    uint8_t scan_hold;
    int16_t squelch;
    uint32_t scanner_start_khz;
    uint32_t scanner_end_khz;
    uint32_t scanner_step_khz;
    uint16_t scanner_bandwidth_khz;
    int scanner_filter;
    uint8_t alignment_db;
} xdr_runtime_t;

typedef struct {
    TaskHandle_t task;
    bool active;
    bool repeat;
    uint32_t owner_session_id;
    uint32_t start_khz;
    uint32_t end_khz;
    uint32_t step_khz;
    uint16_t bandwidth_khz;
    int filter;
} xdr_scan_state_t;

static SemaphoreHandle_t s_state_mutex;

// Registry of all transport client slots (USB/TCP/BLE each register one on
// start). Enumerated by broadcast_to_others() so a tune/band/output change by
// one client is mirrored to every other attached client. The array holds
// pointers to each transport's file-static s_client, which lives for the whole
// firmware run; attach/detach only flips c->active, it never frees the slot,
// so the pointers stay valid. Guarded by s_state_mutex.
#define XDR_CLIENT_MAX 4
static xdr_client_t *s_clients[XDR_CLIENT_MAX];
static int s_client_count;

static xdr_runtime_t s_xdr_runtime = {
    .autosquelch_enabled = false,
    .status_interval_ms = 67,
    .dx_scan_enabled = false,
    .scan_hold = 5,
    .squelch = -1,
    .scanner_start_khz = 87500,
    .scanner_end_khz = 108000,
    .scanner_step_khz = 100,
    .scanner_bandwidth_khz = 0,
    .scanner_filter = 0,
    .alignment_db = 0,
};

static xdr_scan_state_t s_scan_state;
static uint32_t s_next_session_id = 1;

static bool xdr_reset_alignment_on_tune(void)
{
    if (s_xdr_runtime.alignment_db == 0U) {
        return true;
    }
    esp_err_t err = tef6686_set_attenuation(0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Reset RF attenuation on tune failed: %s", esp_err_to_name(err));
        return false;
    }
    s_xdr_runtime.alignment_db = 0U;
    return true;
}
static tef_band_t s_last_am_band = TEF_BAND_MW;
static uint32_t s_ext_decoder_owner_session;

// ---- TX helpers ------------------------------------------------------
// A single TX mutex serializes all outbound writes across every transport
// (USB CDC / BLE SPP) so that concurrent callers (command handler, scan task,
// 15Hz push tick) do not interleave frames on the same client.

static SemaphoreHandle_t s_tx_mutex;

static void xdr_tx_lock(void)
{
    if (s_tx_mutex) {
        xSemaphoreTake(s_tx_mutex, portMAX_DELAY);
    }
}

static void xdr_tx_unlock(void)
{
    if (s_tx_mutex) {
        xSemaphoreGive(s_tx_mutex);
    }
}

// Dispatch a frame through the client's transport. drop_on_overflow selects
// between retry-until-delivered (command responses) and drop-when-full (the
// periodic 15Hz status push).
static bool xdr_client_tx_dispatch(xdr_client_t *c, const char *buf, size_t len,
                                   bool drop_on_overflow)
{
    if (len == 0) return true;
    if (!c || !c->tx) return false;

    xdr_tx_lock();
    bool ok = c->tx(c, buf, len, drop_on_overflow);
    xdr_tx_unlock();
    return ok;
}

bool xdr_client_tx(xdr_client_t *c, const char *buf, size_t len)
{
    return xdr_client_tx_dispatch(c, buf, len, false);
}

bool xdr_client_tx_drop(xdr_client_t *c, const char *buf, size_t len)
{
    return xdr_client_tx_dispatch(c, buf, len, true);
}

bool xdr_client_tx_str(xdr_client_t *c, const char *str)
{
    return xdr_client_tx_dispatch(c, str, strlen(str), false);
}

bool xdr_client_tx_str_drop(xdr_client_t *c, const char *str)
{
    return xdr_client_tx_dispatch(c, str, strlen(str), true);
}

// ---- Helpers ---------------------------------------------------------

static bool band_mode_is_am(tef_band_t band)
{
    return band == TEF_BAND_LW || band == TEF_BAND_MW || band == TEF_BAND_SW;
}

static int16_t xdr_level_tenth_dbf(int16_t tef_level)
{
    return (int16_t)(((int32_t)tef_level * 100 + 10875) / 100);
}

static void format_signal_level(char *buf, size_t size, int16_t level_tenth_db)
{
    int32_t abs_level = level_tenth_db;
    if (abs_level < 0) abs_level = -abs_level;

    snprintf(buf, size, "%s%d.%d",
             level_tenth_db < 0 ? "-" : "",
             (int)(abs_level / 10),
             (int)(abs_level % 10));
}

static uint16_t bandwidth_from_index(int index)
{
    static const uint16_t s_bandwidths_khz[] = {
        56, 64, 72, 84, 97, 114, 133, 151,
        168, 184, 200, 217, 236, 254, 287, 311,
    };
    if (index < 0) return 0;
    if (index >= (int)(sizeof(s_bandwidths_khz) / sizeof(s_bandwidths_khz[0]))) {
        return UINT16_MAX;
    }
    return s_bandwidths_khz[index];
}

static uint16_t bandwidth_from_filter_code(int filter_code)
{
    switch (filter_code) {
    case 0:  return 56;
    case 26: return 64;
    case 1:  return 72;
    case 2:  return 77;
    case 28: return 84;
    case 29: return 97;
    case 3:  return 114;
    case 4:  return 133;
    case 6:  return 142;
    case 5:  return 151;
    case 7:  return 168;
    case 8:  return 184;
    case 9:  return 200;
    case 10: return 217;
    case 11: return 236;
    case 12: return 254;
    case 13: return 287;
    case 14: return 269;
    case 15: return 311;
    default: return UINT16_MAX;
    }
}

static bool scan_uses_fm(uint32_t start_khz, uint32_t end_khz)
{
    if (start_khz >= 64000 || end_khz >= 64000) return true;
    return false;
}

static bool fm_bandwidth_valid(uint16_t bandwidth_khz)
{
    return bandwidth_khz == 0 || (bandwidth_khz >= 56 && bandwidth_khz <= 311);
}

static bool am_bandwidth_valid(uint16_t bandwidth_khz)
{
    return bandwidth_khz == 3 || bandwidth_khz == 4 || bandwidth_khz == 6 || bandwidth_khz == 8;
}

static uint16_t scan_bandwidth_for_mode(bool scan_is_fm,
                                        uint16_t requested_bandwidth_khz,
                                        const tuner_xdr_settings_t *saved_settings)
{
    if (scan_is_fm) {
        if (fm_bandwidth_valid(requested_bandwidth_khz)) {
            return requested_bandwidth_khz;
        }
        return saved_settings->fm_bandwidth_khz;
    }

    if (am_bandwidth_valid(requested_bandwidth_khz)) {
        return requested_bandwidth_khz;
    }
    return saved_settings->am_bandwidth_khz;
}

static int xdr_scan_level_from_quality(const tef_quality_t *quality)
{
    return (int)(xdr_level_tenth_dbf(quality->level) / 10);
}

static uint32_t xdr_step_for_band(tef_band_t band)
{
    return band_mode_is_am(band) ? 1U : 10U;
}

static bool read_scan_quality(bool scan_is_fm, tef_quality_t *quality)
{
    quality_history_t history = {0};

    if (!quality) {
        return false;
    }

    quality_history_reset(&history);
    if (!scan_is_fm) {
        vTaskDelay(pdMS_TO_TICKS(XDR_SCAN_AM_SETTLE_MS));
        for (size_t i = 0; i < 2; i++) {
            tef_quality_t sample = {0};
            if (tef6686_get_quality_am(&sample) == ESP_OK) {
                (void)quality_history_add(&history, &sample);
            }
            if (i == 0) {
                vTaskDelay(pdMS_TO_TICKS(XDR_SCAN_SAMPLE_GAP_MS));
            }
        }
        return quality_history_average(&history, quality);
    }

    TickType_t start = xTaskGetTickCount();

    while ((xTaskGetTickCount() - start) <= pdMS_TO_TICKS(XDR_SCAN_QUALITY_TIMEOUT_MS)) {
        tef_quality_t sample = {0};
        esp_err_t err = tef6686_get_quality(&sample);
        if (err == ESP_OK
            && (sample.status & 0x01FFU) >= XDR_SCAN_QUALITY_DELAY_TICKS) {
            (void)quality_history_add(&history, &sample);
            if (quality_history_count(&history) >= 2) {
                return quality_history_average(&history, quality);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }

    return quality_history_average(&history, quality);
}

static uint16_t scan_bandwidth_from_filter_code(int filter_code,
                                                uint32_t start_khz,
                                                uint32_t end_khz)
{
    if (start_khz < 64000 && end_khz < 64000 && filter_code == 0) {
        return 3;
    }
    return bandwidth_from_filter_code(filter_code);
}

// ---- State dumpers ---------------------------------------------------

static void send_xdr_tune_state_client(xdr_client_t *c)
{
    tuner_state_t state = tuner_controller_get_state();
    char buf[32];
    int len = snprintf(buf, sizeof(buf), "T%" PRIu32 ",%" PRIu32 "\n",
                       state.status.frequency,
                       xdr_step_for_band(state.active_band));
    (void)xdr_client_tx(c, buf, (size_t)len);
}

static void send_xdr_b_state_client(xdr_client_t *c)
{
    tuner_xdr_settings_t settings = {0};
    char buf[8];
    tuner_controller_get_xdr_settings(&settings);
    int value = (settings.audio_mode == TUNER_XDR_AUDIO_MODE_STEREO_AUTO) ? 0 :
                (settings.audio_mode == TUNER_XDR_AUDIO_MODE_FORCED_MONO) ? 1 : 2;
    int len = snprintf(buf, sizeof(buf), "B%d\n", value);
    (void)xdr_client_tx(c, buf, (size_t)len);
}

// ---- Client registry / broadcast -------------------------------------

void xdr_core_register_client(xdr_client_t *c)
{
    if (!c) return;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    // Idempotent: skip if this slot is already registered (a transport may be
    // started more than once across a re-init without a matching stop).
    for (int i = 0; i < s_client_count; i++) {
        if (s_clients[i] == c) {
            xSemaphoreGive(s_state_mutex);
            return;
        }
    }
    if (s_client_count < XDR_CLIENT_MAX) {
        s_clients[s_client_count++] = c;
    } else {
        ESP_LOGE(TAG, "client registry full (XDR_CLIENT_MAX=%d); transport not registered",
                 XDR_CLIENT_MAX);
    }
    xSemaphoreGive(s_state_mutex);
}

// Send buf to every active client EXCEPT the sender. Used by T/M/B handlers so
// a tune/band/output change by one client is mirrored to all other attached
// clients; the sender already received its own single-cast reply. Cross-task
// tx is safe: xdr_client_tx serializes all transports via s_tx_mutex, and the
// per-transport tx callbacks read their link state under their own locks.
static void broadcast_to_others(const xdr_client_t *sender, const char *buf, size_t len)
{
    if (len == 0) return;
    // Snapshot the registry under the lock, then release before tx: xdr_client_tx
    // takes s_tx_mutex and may block on retries; holding s_state_mutex across it
    // would stall scan ownership changes for the whole broadcast.
    xdr_client_t *snap[XDR_CLIENT_MAX];
    int n;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    n = s_client_count;
    memcpy(snap, s_clients, sizeof(xdr_client_t *) * (size_t)n);
    xSemaphoreGive(s_state_mutex);

    for (int i = 0; i < n; i++) {
        xdr_client_t *c = snap[i];
        if (c == sender) continue;
        // Re-check active per client: a peer may have detached between the
        // snapshot and the send. xdr_client_tx does not check active itself.
        if (!c->active) continue;
        (void)xdr_client_tx(c, buf, len);
    }
}

// ---- Scan task -------------------------------------------------------

static bool scan_owner_is(const xdr_client_t *c)
{
    bool ok;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    ok = s_scan_state.active
        && s_scan_state.owner_session_id == c->session_id
        && c->active;
    xSemaphoreGive(s_state_mutex);
    return ok;
}

static void scan_finish(void)
{
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_scan_state.active = false;
    s_scan_state.owner_session_id = 0;
    s_scan_state.task = NULL;
    xSemaphoreGive(s_state_mutex);
}

static void scan_mark_task_idle(void)
{
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_scan_state.task = NULL;
    xSemaphoreGive(s_state_mutex);
}

static bool abort_active_scan_and_wait(bool *aborted)
{
    bool had_scan = false;

    if (aborted) {
        *aborted = false;
    }

    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    if (s_scan_state.active) {
        s_scan_state.active = false;
        s_scan_state.owner_session_id = 0;
        had_scan = true;
    }
    xSemaphoreGive(s_state_mutex);

    if (!had_scan) {
        return true;
    }

    if (aborted) {
        *aborted = true;
    }

    uint32_t waited_ms = 0;
    while (waited_ms < XDR_SCAN_ABORT_WAIT_MS) {
        bool scan_done;

        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        scan_done = s_scan_state.task == NULL;
        xSemaphoreGive(s_state_mutex);

        if (scan_done) {
            return true;
        }

        vTaskDelay(pdMS_TO_TICKS(XDR_SCAN_ABORT_POLL_MS));
        waited_ms += XDR_SCAN_ABORT_POLL_MS;
    }

    return false;
}

static bool abort_scan_for_command(xdr_client_t *c)
{
    bool aborted = false;
    if (!abort_active_scan_and_wait(&aborted)) {
        (void)xdr_client_tx_str(c, "E_BUSY\n");
        return false;
    }
    if (aborted) {
        (void)xdr_client_tx_str(c, "\n");
    }
    return true;
}

static void cancel_async_operations_silent(xdr_client_t *c)
{
    (void)abort_active_scan_and_wait(NULL);
    (void)tuner_controller_abort_seek();
    if (c) {
        c->last_seeking = false;
    }
}

static void xdr_scan_task(void *arg)
{
    xdr_client_t *owner = (xdr_client_t *)arg;
    uint32_t owner_session_id = owner->session_id;

    tuner_state_t saved_state = tuner_controller_get_state();
    tuner_xdr_settings_t saved_settings = {0};
    tuner_controller_get_xdr_settings(&saved_settings);

    const bool scan_is_fm = scan_uses_fm(s_scan_state.start_khz,
                                         s_scan_state.end_khz);
    const uint32_t step_khz = s_scan_state.step_khz == 0
        ? (scan_is_fm ? 100U : 9U)
        : s_scan_state.step_khz;
    const uint16_t scan_bandwidth_khz = scan_bandwidth_for_mode(scan_is_fm,
                                                                s_scan_state.bandwidth_khz,
                                                                &saved_settings);

    esp_err_t err = tuner_controller_set_scan_mute(true);

    if (err == ESP_OK) {
        if (scan_is_fm) {
            (void)tuner_controller_set_bandwidth_fm(scan_bandwidth_khz);
        } else if (scan_bandwidth_khz > 0) {
            (void)tuner_controller_set_bandwidth_am(scan_bandwidth_khz);
        }
    }

    if (err != ESP_OK || owner->session_id != owner_session_id) {
        err = err == ESP_OK ? ESP_FAIL : err;
    }

    bool scan_started = false;
    bool scan_result_error = false;
    size_t scan_result_count = 0;

    if (err == ESP_OK) {
        if (scan_owner_is(owner)) {
            scan_started = xdr_client_tx_str(owner, "U");
            if (!scan_started) {
                scan_result_error = true;
            }
        }

        bool repeat_scan = s_scan_state.repeat;
        bool first_cycle = true;
        while (scan_started && scan_owner_is(owner)) {
            if (!first_cycle) {
                if (!xdr_client_tx_str(owner, "\nU")) {
                    scan_result_error = true;
                    break;
                }
                scan_result_count = 0;
            }

            for (uint32_t freq_khz = s_scan_state.start_khz;
                 freq_khz <= s_scan_state.end_khz;
                 freq_khz += step_khz) {
                if (!scan_started || !scan_owner_is(owner)) {
                    break;
                }

                err = scan_is_fm
                    ? tuner_controller_tune_fm(freq_khz)
                    : tuner_controller_tune_am(freq_khz);
                if (err != ESP_OK) {
                    continue;
                }

                tef_quality_t quality = {0};
                if (!read_scan_quality(scan_is_fm, &quality)) {
                    continue;
                }

                char chunk[48];
                int len = snprintf(chunk,
                                   sizeof(chunk),
                                   "%s%" PRIu32 "=%d",
                                   scan_result_count > 0 ? "," : "",
                                   freq_khz,
                                   xdr_scan_level_from_quality(&quality));
                // Hold session_id stable across this write so a re-attach mid-scan
                // doesn't corrupt a new client's stream.
                if (owner->session_id != owner_session_id) {
                    break;
                }
                if (len > 0 && len < (int)sizeof(chunk) && scan_owner_is(owner)) {
                    if (xdr_client_tx(owner, chunk, (size_t)len)) {
                        scan_result_count++;
                    } else {
                        scan_result_error = true;
                        break;
                    }
                }

                if (freq_khz > UINT32_MAX - step_khz) {
                    break;
                }
            }

            if (!repeat_scan || !scan_owner_is(owner)) {
                break;
            }
            first_cycle = false;
        }
    } else {
        scan_result_error = true;
    }

    esp_err_t restore_err;
    if (scan_is_fm) {
        restore_err = tuner_controller_set_bandwidth_fm(saved_settings.fm_bandwidth_khz);
    } else {
        restore_err = tuner_controller_set_bandwidth_am(saved_settings.am_bandwidth_khz);
    }
    if (restore_err != ESP_OK) {
        ESP_LOGW(TAG, "scan bandwidth restore failed: %s", esp_err_to_name(restore_err));
    }

    if (band_mode_is_am(saved_state.active_band)) {
        restore_err = tuner_controller_tune_am(saved_state.status.frequency);
    } else {
        restore_err = tuner_controller_tune_fm(saved_state.status.frequency);
    }
    if (restore_err != ESP_OK) {
        ESP_LOGW(TAG, "scan frequency restore failed: %s", esp_err_to_name(restore_err));
        scan_result_error = true;
    }

    restore_err = tuner_controller_set_scan_mute(false);
    if (restore_err != ESP_OK) {
        ESP_LOGW(TAG, "scan mute restore failed: %s", esp_err_to_name(restore_err));
    }
    app_settings_end_busy(APP_SETTINGS_BUSY_OWNER_XDR_SCAN);

    scan_mark_task_idle();
    if (scan_owner_is(owner)) {
        if (scan_started) {
            (void)xdr_client_tx_str(owner, "\n");
        } else if (scan_result_error) {
            (void)xdr_client_tx_str(owner, "E_SCAN\n");
        }
    }

    scan_finish();
    vTaskDelete(NULL);
}

// ---- Phase 2C @ extension namespace ---------------------------------

typedef struct {
    xdr_client_t *client;
    uint8_t perms;
    xdr_ext_tx_fn tx;
    void *ctx;
} xdr_ext_ctx_t;

static void ext_tx_raw(xdr_ext_ctx_t *e, const char *buf)
{
    if (e && e->tx && buf) {
        e->tx(e->ctx, buf);
    }
}

static void ext_printf(xdr_ext_ctx_t *e, const char *fmt, ...)
{
    char buf[448];
    va_list args;
    va_start(args, fmt);
    int len = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (len <= 0) {
        return;
    }
    if (len >= (int)sizeof(buf)) {
        len = (int)sizeof(buf) - 1;
        buf[len - 1] = '\n';
        buf[len] = '\0';
    }
    ext_tx_raw(e, buf);
}

static void ext_send_error_detail(xdr_ext_ctx_t *e, const char *code, const char *detail)
{
    if (detail != NULL && detail[0] != '\0') {
        ext_printf(e, "@ERR,%s,%s\n", code ? code : "unknown", detail);
    } else {
        ext_printf(e, "@ERR,%s\n", code ? code : "unknown");
    }
}

static void ext_send_error(xdr_ext_ctx_t *e, const char *code)
{
    ext_send_error_detail(e, code, NULL);
}

static void ext_send_esp_error(xdr_ext_ctx_t *e, esp_err_t err)
{
    if (err == ESP_ERR_INVALID_ARG) {
        ext_send_error(e, "range");
    } else if (err == ESP_ERR_INVALID_STATE) {
        ext_send_error(e, "state");
    } else if (err == ESP_ERR_NOT_SUPPORTED) {
        ext_send_error(e, "unsupported");
    } else if (err == ESP_ERR_NO_MEM) {
        ext_send_error_detail(e, "failed", "nomem");
    } else if (err == ESP_ERR_TIMEOUT) {
        ext_send_error(e, "timeout");
    } else {
        ext_send_error_detail(e, "failed", esp_err_to_name(err));
    }
}

static bool ext_parse_u32(const char *text, uint32_t max_value, uint32_t *out)
{
    if (!text || !text[0] || !out) {
        return false;
    }
    uint64_t value = 0;
    for (const char *p = text; *p; p++) {
        if (*p < '0' || *p > '9') {
            return false;
        }
        value = value * 10U + (uint64_t)(*p - '0');
        if (value > max_value) {
            return false;
        }
    }
    *out = (uint32_t)value;
    return true;
}

static int ext_split_tokens(char *buf, char **tokens, int max_tokens)
{
    int count = 0;
    char *p = buf;
    while (count < max_tokens) {
        tokens[count++] = p;
        char *comma = strchr(p, ',');
        if (!comma) {
            break;
        }
        *comma = '\0';
        p = comma + 1;
    }
    // Any leftover comma means extra tokens; reject in callers via count==max.
    if (count == max_tokens) {
        char *comma = strchr(tokens[count - 1], ',');
        if (comma) {
            return -1;
        }
    }
    return count;
}

static bool ext_mode_from_atom(const char *atom, cw_decoder_mode_t *out)
{
    if (!atom || !out) return false;
    if (strcasecmp(atom, "off") == 0) { *out = CW_DECODER_MODE_OFF; return true; }
    if (strcasecmp(atom, "cw") == 0) { *out = CW_DECODER_MODE_CW; return true; }
    if (strcasecmp(atom, "rtty") == 0) { *out = CW_DECODER_MODE_RTTY; return true; }
    if (strcasecmp(atom, "psk") == 0 || strcasecmp(atom, "psk31") == 0) {
        *out = CW_DECODER_MODE_PSK31;
        return true;
    }
    return false;
}

static void ext_decode_set_stream_state(xdr_ext_ctx_t *e, cw_decoder_mode_t mode)
{
    xdr_client_t *c = e->client;
    if (mode == CW_DECODER_MODE_OFF) {
        if (c) {
            c->ext_decoder_stream = false;
            c->ext_decoder_cursor = tuner_controller_decoder_line_seq();
        }
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        if (c && s_ext_decoder_owner_session == c->session_id) {
            s_ext_decoder_owner_session = 0;
        }
        xSemaphoreGive(s_state_mutex);
        return;
    }

    uint32_t cursor = tuner_controller_decoder_line_seq();
    if (c) {
        c->ext_enabled = true;
        c->ext_decoder_stream = true;
        c->ext_decoder_cursor = cursor;
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_ext_decoder_owner_session = c->session_id;
        xSemaphoreGive(s_state_mutex);
    }
    // Pre-handshake @OPT,decoder only controls the decoder task; future XDR
    // sessions must explicitly request @OPT,decoder before receiving @OPT,decoder_text frames.
}

void xdr_cap_collect_snapshot(xdr_cap_snapshot_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));

    tef_capabilities_t caps = {0};
    (void)tef6686_get_capabilities(&caps);
    tef_iq_caps_t iq = {0};
    bool have_iq = caps.supports_iq &&
                   tef6686_iq_get_caps((uint16_t)caps.patch_version, &iq) == ESP_OK;

    app_device_settings_t dev = {0};
    app_settings_get_device(&dev);

    const audio_profile_config_t *audio_prof = audio_profile_get_active();

    out->fw_version = FIRMWARE_VERSION;
    out->board_id = BOARD_ID_STR;
    out->chip_model = tef6686_chip_model_name(caps.chip_model);
    out->patch_version = (uint16_t)caps.patch_version;
    out->rtc_chip = board_rtc_get_chip_name();

    out->has_oirt = (caps.oirt_max_khz > 0U);
    out->has_air = caps.supports_air_band;
    out->has_ssb = caps.supports_ssb;
    out->has_sam = caps.supports_sam;
    out->has_nfm = caps.supports_nfm;
    out->has_polar = caps.supports_polar_stereo;
    out->has_rds2 = caps.supports_rds2;
    out->has_fmsi = caps.supports_fmsi;
    out->fmsi_unlocked = caps.fmsi_unlocked;
    out->has_mpx_spectrum = caps.supports_mpx_spectrum;
    out->has_band_sweep = true;
    out->has_decoder = true;
    out->has_dsp_ring_iq = caps.supports_dsp_ring_iq;
    out->am_filter_count = (uint8_t)caps.am_filter_count;
    out->fm_filter_custom_count = (uint8_t)caps.fm_filter_custom_count;

    out->has_i2s = (BOARD_HAS_I2S_AUDIO != 0) && (audio_prof != NULL && audio_prof->i2s_enabled);
    out->sample_rate_hz = (audio_prof && audio_prof->sample_rate > 0U)
                          ? audio_prof->sample_rate : 48000U;
    out->iq_mem = have_iq && iq.memory_iq_supported;
    out->iq_lowif12 = have_iq && iq.lowif12_supported;
    out->iq_stereo_offset = have_iq && iq.stereo_offset_supported;
    out->iq_zero_if = have_iq && iq.zero_if_supported;
    out->iq_draft_q = have_iq && iq.stereo_modes_draft_on_silicon;

    bool wifi_on = (wifi_manager_get_mode() != WIFI_MGR_MODE_OFF);
    bool net_audio_avail = out->has_i2s && wifi_manager_is_enabled();
    out->http_port = wifi_on ? 80U : 0U;
    out->audio_ws = net_audio_avail ? "/ws/audio" : "";
    out->rtsp_port = (net_audio_avail && dev.rtsp_enabled)
                     ? (dev.rtsp_port ? dev.rtsp_port : APP_RTSP_PORT_DEFAULT)
                     : 0U;
    out->rtp_push = net_audio_avail;
    out->rtp_port = dev.net_audio_port ? dev.net_audio_port : APP_NET_AUDIO_PORT_DEFAULT;
    out->rtp_fmt = "l16_48k_2ch";
}

static void ext_handle_cap(xdr_ext_ctx_t *e)
{
    xdr_cap_snapshot_t snap;
    xdr_cap_collect_snapshot(&snap);

    char lines[XDR_CAP_LINE_COUNT][XDR_CAP_LINE_MAX];
    if (!xdr_cap_format_lines(&snap, lines)) {
        ext_send_error_detail(e, "failed", "cap_format");
        return;
    }
    for (size_t i = 0; i < XDR_CAP_LINE_COUNT; i++) {
        ext_tx_raw(e, lines[i]);
    }
}

static uint32_t ext_effective_bw_hz(const tuner_ext_state_t *ext,
                                      const tuner_xdr_settings_t *xdr)
{
    if (ext->raw_mode == TUNER_RAW_MODE_DISC) {
        return xdr_disc_profile_bw_hz(tuner_disc_profile_name(ext->disc_profile));
    }
    if (ext->raw_mode == TUNER_RAW_MODE_IQ || ext->iq_active) {
        uint8_t khz = ext->iq_bw_khz ? ext->iq_bw_khz : 12U;
        return (uint32_t)khz * 1000U;
    }
    if (ext->settings.demod == TEF_DEMOD_WFM) {
        if (ext->settings.fm_custom_bw_khz > 0U) {
            return (uint32_t)ext->settings.fm_custom_bw_khz * 1000U;
        }
        return (uint32_t)xdr->fm_bandwidth_khz * 1000U;
    }
    if (ext->settings.demod == TEF_DEMOD_CW && ext->cw_narrow) {
        return 200U;
    }
    if (ext->settings.am_filter >= 1U && ext->settings.am_filter <= TEF6686_AM_FILTER_COUNT) {
        return (uint32_t)tef6686_get_am_filter_width(ext->settings.am_filter) * 100U;
    }
    return (uint32_t)xdr->am_bandwidth_khz * 1000U;
}

static void ext_handle_info(xdr_ext_ctx_t *e)
{
    // Dynamic runtime snapshot only (never duplicates static @CAP fields, never pushed unsolicited).
    tuner_state_t state = tuner_controller_get_state();
    tuner_xdr_settings_t xdr = {0};
    tuner_controller_get_xdr_settings(&xdr);
    tuner_ext_state_t ext = {0};
    tuner_controller_get_ext_state(&ext);

    uint32_t freq_hz = ext.freq_hz ? ext.freq_hz : (state.status.frequency * 1000U);
    uint32_t bw_hz = ext_effective_bw_hz(&ext, &xdr);

    const char *sig = "off";
    const char *fmt = "off";
    int draft = 0;
    if (ext.raw_mode == TUNER_RAW_MODE_DISC) {
        sig = "disc";
        fmt = "real_disc";
    } else if (ext.raw_mode == TUNER_RAW_MODE_IQ || ext.iq_active) {
        if (ext.iq_mode == TEF_IQ_LOWIF12) {
            sig = "if";
            fmt = "real_if";
        } else {
            sig = "iq";
            fmt = "complex_iq";
            draft = ext.iq_draft ? 1 : 0;
        }
    }

    char info_line[192];
    if (xdr_info_format_line(tef_band_name(state.active_band),
                             tuner_demod_name(ext.settings.demod),
                             freq_hz,
                             bw_hz,
                             sig,
                             fmt,
                             draft != 0,
                             (int)state.status.snr,
                             info_line,
                             sizeof(info_line)) == 0U) {
        ext_send_error_detail(e, "failed", "info_format");
        return;
    }
    ext_tx_raw(e, info_line);
}

static void ext_handle_diag(xdr_ext_ctx_t *e)
{
    tef_debug_snapshot_t snapshot = {0};
    esp_err_t err = tef6686_get_debug_snapshot(&snapshot);
    if (err != ESP_OK) {
        ext_send_error_detail(e, "failed", esp_err_to_name(err));
        return;
    }
    char fw_info[320] = {0};
    firmware_info_format_line(fw_info, sizeof(fw_info), "INFO");
    const char *fw_kv = (strncmp(fw_info, "INFO ", 5) == 0) ? (fw_info + 5) : fw_info;
    ext_printf(e,
               "@DIAG,op=%04X,id=%04X/%04X/%04X,q=%04X,%04X,%04X,%04X,%04X,%04X,%04X,%s\n",
               snapshot.op_status,
               snapshot.device,
               snapshot.hw_ver,
               snapshot.sw_ver,
               snapshot.fm_quality[0],
               snapshot.fm_quality[1],
               snapshot.fm_quality[2],
               snapshot.fm_quality[3],
               snapshot.fm_quality[4],
               snapshot.fm_quality[5],
               snapshot.fm_quality[6],
               fw_kv);
}

static uint32_t active_audio_fs_hz(void)
{
    const audio_profile_config_t *prof = audio_profile_get_active();
    return (prof && prof->sample_rate > 0U) ? prof->sample_rate : 48000U;
}

static void broadcast_sig_off_ext(const xdr_client_t *skip)
{
    char buf[96];
    int len = snprintf(buf, sizeof(buf),
                       "@SIG,off,fmt=off,fs=%" PRIu32 ",center=0,bw=0,draft=0\n",
                       active_audio_fs_hz());
    if (len <= 0) {
        return;
    }

    xdr_client_t *snap[XDR_CLIENT_MAX];
    int n;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    n = s_client_count;
    memcpy(snap, s_clients, sizeof(xdr_client_t *) * (size_t)n);
    xSemaphoreGive(s_state_mutex);

    for (int i = 0; i < n; i++) {
        xdr_client_t *cl = snap[i];
        if (cl == skip || !cl->active || !cl->ext_enabled) {
            continue;
        }
        (void)xdr_client_tx(cl, buf, (size_t)len);
    }
}

static void ext_handle_mode(xdr_ext_ctx_t *e, char **tokens, int count)
{
    if (count > 2) {
        ext_send_error(e, "arg");
        return;
    }
    tef_demod_t demod;
    if (!tuner_demod_from_name(tokens[1], &demod)) {
        ext_send_error(e, "mode");
        return;
    }
    bool was_raw = xdr_raw_mode_active();
    // app_settings_set_ext_demod() exits active @SIG baseband mode before switching demod.
    esp_err_t err = app_settings_set_ext_demod(demod);
    if (err != ESP_OK) {
        if (err == ESP_ERR_NOT_SUPPORTED) {
            // Demodulator is implemented, but disallowed on the active band (e.g. NFM/SSB on FM).
            ext_send_error_detail(e, "band", "demod_band_mismatch");
        } else {
            ext_send_esp_error(e, err);
        }
        return;
    }
    if (was_raw && !xdr_raw_mode_active()) {
        broadcast_sig_off_ext(e->client);
    }
    ext_printf(e, "@MODE,%s\n", tuner_demod_name(demod));
}

static void ext_handle_band(xdr_ext_ctx_t *e, const char *arg)
{
    tef_band_t band;
    if (strcasecmp(arg, "FM") == 0) {
        band = TEF_BAND_FM;
    } else if (strcasecmp(arg, "LW") == 0) {
        band = TEF_BAND_LW;
    } else if (strcasecmp(arg, "MW") == 0 || strcasecmp(arg, "AM") == 0) {
        band = TEF_BAND_MW;
    } else if (strcasecmp(arg, "SW") == 0) {
        band = TEF_BAND_SW;
    } else if (strcasecmp(arg, "OIRT") == 0) {
        band = TEF_BAND_OIRT;
    } else if (strcasecmp(arg, "AIR") == 0) {
        band = TEF_BAND_AIR;
    } else {
        ext_send_error(e, "band");
        return;
    }

    uint32_t applied_hz = 0;
    esp_err_t err = app_settings_switch_band_ext(band, &applied_hz);
    if (err != ESP_OK) {
        ext_send_esp_error(e, err);
        return;
    }
    (void)xdr_reset_alignment_on_tune();
    tuner_state_t state = tuner_controller_get_state();
    if (band_mode_is_am(state.active_band)) {
        s_last_am_band = state.active_band;
    }
    ext_printf(e, "@BAND,%s,%" PRIu32 "\n", tef_band_name(band), applied_hz);
}

static void ext_handle_tune(xdr_ext_ctx_t *e, const char *arg)
{
    uint32_t freq_hz = 0;
    if (!ext_parse_u32(arg, UINT32_MAX, &freq_hz)) {
        ext_send_error(e, "range");
        return;
    }
    tuner_ext_state_t ext_state;
    tuner_controller_get_ext_state(&ext_state);
    tef_demod_t demod = ext_state.settings.demod;
    esp_err_t err = app_settings_tune_ext(freq_hz, demod);
    if (err != ESP_OK) {
        if (err == ESP_ERR_INVALID_ARG) {
            ext_send_error(e, "range");
        } else {
            ext_send_esp_error(e, err);
        }
        return;
    }
    (void)xdr_reset_alignment_on_tune();
    tuner_state_t state = tuner_controller_get_state();
    if (band_mode_is_am(state.active_band)) {
        s_last_am_band = state.active_band;
    }
    tuner_controller_get_ext_state(&ext_state);
    ext_printf(e, "@TUNE,%" PRIu32 "\n", ext_state.freq_hz);
}

static void ext_handle_bw(xdr_ext_ctx_t *e, const char *arg)
{
    uint32_t hz = 0;
    if (!ext_parse_u32(arg, UINT32_MAX, &hz)) {
        ext_send_error(e, "range");
        return;
    }
    tuner_ext_state_t ext_state = {0};
    tuner_controller_get_ext_state(&ext_state);
    tef_demod_t demod = ext_state.settings.demod;
    esp_err_t err = ESP_OK;
    uint32_t effective_hz = 0;

    if (demod == TEF_DEMOD_WFM) {
        if (hz == 0U) {
            err = app_settings_set_bandwidth_fm(0U);
            effective_hz = 0U;
        } else {
            static const uint16_t k_all_fm_khz[] = {
                28U, 32U, 36U, 42U, 48U,
                56U, 64U, 72U, 84U, 97U, 114U, 133U, 151U,
                168U, 184U, 200U, 217U, 236U, 254U, 287U, 311U,
            };
            uint16_t best_khz = k_all_fm_khz[0];
            uint32_t best_diff = UINT32_MAX;
            for (size_t i = 0U; i < sizeof(k_all_fm_khz) / sizeof(k_all_fm_khz[0]); i++) {
                uint32_t cand_hz = (uint32_t)k_all_fm_khz[i] * 1000U;
                uint32_t diff = (cand_hz > hz) ? (cand_hz - hz) : (hz - cand_hz);
                if (diff < best_diff) {
                    best_diff = diff;
                    best_khz = k_all_fm_khz[i];
                }
            }
            if (best_khz <= 48U) {
                err = app_settings_set_ext_fm_custom_bw(best_khz);
            } else {
                err = app_settings_set_bandwidth_fm(best_khz);
            }
            effective_hz = (uint32_t)best_khz * 1000U;
        }
    } else if (demod == TEF_DEMOD_CW && hz > 0U && hz <= 300U) {
        err = tuner_controller_set_cw_narrow(true);
        effective_hz = 200U;
    } else {
        if (demod == TEF_DEMOD_CW && ext_state.cw_narrow) {
            err = tuner_controller_set_cw_narrow(false);
            if (err != ESP_OK) {
                ext_send_esp_error(e, err);
                return;
            }
        }
        uint32_t target_hz = hz;
        if (target_hz == 0U) {
            if (demod == TEF_DEMOD_NFM) {
                target_hz = 12000U;
            } else if (demod == TEF_DEMOD_USB || demod == TEF_DEMOD_LSB ||
                       demod == TEF_DEMOD_CW || demod == TEF_DEMOD_RTTY ||
                       demod == TEF_DEMOD_PSK) {
                target_hz = 3000U;
            } else {
                target_hz = 4000U;
            }
        }
        uint8_t best_choice = 1U;
        uint32_t best_diff = UINT32_MAX;
        uint32_t best_hz = 0U;
        for (uint8_t choice = 1U; choice <= TEF6686_AM_FILTER_COUNT; choice++) {
            uint32_t cand_hz = (uint32_t)tef6686_get_am_filter_width(choice) * 100U;
            uint32_t diff = (cand_hz > target_hz) ? (cand_hz - target_hz) : (target_hz - cand_hz);
            if (diff < best_diff) {
                best_diff = diff;
                best_choice = choice;
                best_hz = cand_hz;
            }
        }
        err = app_settings_set_ext_am_filter(best_choice);
        effective_hz = best_hz;
    }
    if (err != ESP_OK) {
        ext_send_esp_error(e, err);
        return;
    }
    ext_printf(e, "@BW,%" PRIu32 "\n", effective_hz);
}

static void ext_handle_decoder(xdr_ext_ctx_t *e, char **tokens, int count)
{
    if (count < 2) {
        tuner_ext_state_t st = {0};
        tuner_controller_get_ext_state(&st);
        if (st.decoder_mode == CW_DECODER_MODE_OFF) {
            ext_printf(e, "@OPT,decoder,off\n");
        } else {
            ext_printf(e, "@OPT,decoder,%s,%u,%u,%" PRIu32 "\n",
                       tuner_decoder_mode_name(st.decoder_mode),
                       (unsigned)st.decoder_rtty_mode,
                       st.decoder_reverse ? 1U : 0U,
                       st.decoder_pitch_hz ? st.decoder_pitch_hz : 700U);
        }
        return;
    }
    cw_decoder_mode_t mode;
    if (!ext_mode_from_atom(tokens[1], &mode)) {
        ext_send_error(e, "arg");
        return;
    }
    if (mode == CW_DECODER_MODE_OFF) {
        esp_err_t err = tuner_controller_set_decoder(CW_DECODER_MODE_OFF, 0, false, 700);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_decode_set_stream_state(e, CW_DECODER_MODE_OFF);
        ext_printf(e, "@OPT,decoder,off\n");
        return;
    }

    tuner_ext_state_t ext_state;
    tuner_controller_get_ext_state(&ext_state);
    uint32_t rtty_mode = ext_state.decoder_rtty_mode;
    uint32_t reverse = ext_state.decoder_reverse ? 1U : 0U;
    uint32_t pitch_hz = ext_state.decoder_pitch_hz ? ext_state.decoder_pitch_hz : 700U;
    if (count > 2) {
        if (!ext_parse_u32(tokens[2], 2, &rtty_mode)) {
            ext_send_error(e, "arg");
            return;
        }
    }
    if (count > 3) {
        if (!ext_parse_u32(tokens[3], 1, &reverse)) {
            ext_send_error(e, "arg");
            return;
        }
    }
    if (count > 4) {
        if (!ext_parse_u32(tokens[4], 5000, &pitch_hz) || pitch_hz < 50) {
            ext_send_error(e, "arg");
            return;
        }
    }
    esp_err_t err = tuner_controller_set_decoder(mode, (uint8_t)rtty_mode,
                                                 reverse != 0, pitch_hz);
    if (err != ESP_OK) {
        ext_send_esp_error(e, err);
        return;
    }
    ext_decode_set_stream_state(e, mode);
    ext_printf(e, "@OPT,decoder,%s,%" PRIu32 ",%" PRIu32 ",%" PRIu32 "\n",
               tuner_decoder_mode_name(mode), rtty_mode, reverse, pitch_hz);
}

static bool ext_opt_parse_bool(const char *val, bool *out)
{
    if (!val || !out) {
        return false;
    }
    if (strcmp(val, "0") == 0) {
        *out = false;
        return true;
    }
    if (strcmp(val, "1") == 0) {
        *out = true;
        return true;
    }
    return false;
}

static bool ext_opt_parse_i32(const char *text, int32_t lo, int32_t hi, int32_t *out)
{
    if (!text || !text[0] || !out) {
        return false;
    }
    bool neg = false;
    const char *p = text;
    if (*p == '-') {
        neg = true;
        p++;
        if (!*p) {
            return false;
        }
    }
    int64_t value = 0;
    for (; *p; p++) {
        if (*p < '0' || *p > '9') {
            return false;
        }
        value = value * 10 + (*p - '0');
        if (value > 2147483647LL) {
            return false;
        }
    }
    if (neg) {
        value = -value;
    }
    if (value < (int64_t)lo || value > (int64_t)hi) {
        return false;
    }
    *out = (int32_t)value;
    return true;
}

static void ext_handle_opt(xdr_ext_ctx_t *e, char **tokens, int count)
{
    if (count < 2 || !tokens[1][0]) {
        ext_send_error(e, "arg");
        return;
    }
    const char *key = tokens[1];
    if (strcasecmp(key, "decoder") == 0) {
        ext_handle_decoder(e, tokens + 1, count - 1);
        return;
    }
    if (count > 3) {
        ext_send_error(e, "arg");
        return;
    }
    const char *val = (count == 3) ? tokens[2] : NULL;

    if (strcasecmp(key, "step") == 0) {
        if (!val) {
            tuner_ext_state_t st = {0};
            tuner_controller_get_ext_state(&st);
            ext_printf(e, "@OPT,step,%" PRIu32 "\n", st.settings.step_hz);
            return;
        }
        uint32_t hz = 0;
        if (!ext_parse_u32(val, 1000000, &hz)) {
            ext_send_error(e, "range");
            return;
        }
        esp_err_t err = app_settings_set_ext_step_hz(hz);
        if (err == ESP_ERR_INVALID_ARG) {
            ext_send_error(e, "range");
            return;
        }
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,step,%" PRIu32 "\n", hz);
    } else if (strcasecmp(key, "mute_tune") == 0) {
        if (!val) {
            tuner_ext_state_t st = {0};
            tuner_controller_get_ext_state(&st);
            ext_printf(e, "@OPT,mute_tune,%d\n", st.settings.no_mute_tuning ? 1 : 0);
            return;
        }
        if (strcmp(val, "0") != 0 && strcmp(val, "1") != 0) {
            ext_send_error(e, "arg");
            return;
        }
        bool no_mute = (val[0] == '1');
        esp_err_t err = app_settings_set_ext_no_mute_tuning(no_mute);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,mute_tune,%d\n", no_mute ? 1 : 0);
    } else if (strcasecmp(key, "ssb_agc") == 0) {
        if (!val) {
            tuner_ext_state_t st = {0};
            tuner_controller_get_ext_state(&st);
            ext_printf(e, "@OPT,ssb_agc,%s\n", st.settings.ssb_agc_fast ? "fast" : "slow");
            return;
        }
        bool fast;
        if (strcasecmp(val, "fast") == 0) {
            fast = true;
        } else if (strcasecmp(val, "slow") == 0) {
            fast = false;
        } else {
            ext_send_error(e, "arg");
            return;
        }
        esp_err_t err = app_settings_set_ext_ssb_agc_fast(fast);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,ssb_agc,%s\n", fast ? "fast" : "slow");
    } else if (strcasecmp(key, "sam_side") == 0) {
        if (!val) {
            tuner_ext_state_t st = {0};
            tuner_controller_get_ext_state(&st);
            uint8_t s = st.settings.sam_side;
            ext_printf(e, "@OPT,sam_side,%s\n", s == 0 ? "both" : s == 1 ? "usb" : "lsb");
            return;
        }
        uint8_t side;
        if (strcasecmp(val, "both") == 0) side = 0;
        else if (strcasecmp(val, "usb") == 0) side = 1;
        else if (strcasecmp(val, "lsb") == 0) side = 2;
        else {
            ext_send_error(e, "arg");
            return;
        }
        esp_err_t err = app_settings_set_ext_sam_side(side);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,sam_side,%s\n", side == 0 ? "both" : side == 1 ? "usb" : "lsb");
    } else if (strcasecmp(key, "polar") == 0) {
        if (!val) {
            tuner_ext_state_t st = {0};
            tuner_controller_get_ext_state(&st);
            uint8_t m = st.settings.polar_mode;
            ext_printf(e, "@OPT,polar,%s\n", m == 0 ? "0" : m == 1 ? "1" : "mono");
            return;
        }
        uint8_t mode;
        if (strcmp(val, "0") == 0) mode = 0;
        else if (strcmp(val, "1") == 0) mode = 1;
        else if (strcasecmp(val, "mono") == 0) mode = 2;
        else {
            ext_send_error(e, "arg");
            return;
        }
        esp_err_t err = app_settings_set_ext_polar_mode(mode);
        if (err != ESP_OK) {
            if (err == ESP_ERR_INVALID_STATE) {
                ext_send_error(e, "mode");
            } else {
                ext_send_esp_error(e, err);
            }
            return;
        }
        ext_printf(e, "@OPT,polar,%s\n", mode == 0 ? "0" : mode == 1 ? "1" : "mono");
    } else if (strcasecmp(key, "fmsi") == 0) {
        if (!val) {
            ext_printf(e, "@OPT,fmsi,%d\n", tuner_controller_get_fmsi() ? 1 : 0);
            return;
        }
        bool enabled;
        if (strcmp(val, "0") == 0) {
            enabled = false;
        } else if (strcmp(val, "1") == 0) {
            enabled = true;
        } else {
            ext_send_error(e, "arg");
            return;
        }
        esp_err_t err = app_settings_set_fmsi(enabled);
        if (err != ESP_OK) {
            if (err == ESP_ERR_NOT_SUPPORTED) {
                ext_send_error(e, "unsupported");
            } else if (err == ESP_ERR_INVALID_STATE) {
                ext_send_error(e, "state");
            } else {
                ext_send_esp_error(e, err);
            }
            return;
        }
        ext_printf(e, "@OPT,fmsi,%d\n", enabled ? 1 : 0);
    } else if (strcasecmp(key, "cw_narrow") == 0) {
        if (!val) {
            ext_printf(e, "@OPT,cw_narrow,%d\n", tuner_controller_get_cw_narrow() ? 1 : 0);
            return;
        }
        bool on;
        if (!ext_opt_parse_bool(val, &on)) {
            ext_send_error(e, "arg");
            return;
        }
        esp_err_t err = app_settings_set_cw_narrow(on);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,cw_narrow,%d\n", on ? 1 : 0);
    } else if (strcasecmp(key, "am_nr") == 0) {
        if (!val) {
            ext_printf(e, "@OPT,am_nr,%d\n", app_settings_get_am_nr() ? 1 : 0);
            return;
        }
        bool on;
        if (!ext_opt_parse_bool(val, &on)) {
            ext_send_error(e, "arg");
            return;
        }
        esp_err_t err = app_settings_set_am_nr(on);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,am_nr,%d\n", on ? 1 : 0);
    } else if (strcasecmp(key, "am_nb") == 0) {
        if (!val) {
            ext_printf(e, "@OPT,am_nb,%u\n", (unsigned)app_settings_get_am_nb());
            return;
        }
        int32_t v = 0;
        if (!ext_opt_parse_i32(val, 0, 150, &v) || (v != 0 && (v < 50 || v > 150))) {
            ext_send_error(e, "range");
            return;
        }
        esp_err_t err = app_settings_set_am_nb((uint16_t)v);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,am_nb,%d\n", (int)v);
    } else if (strcasecmp(key, "am_cochannel") == 0) {
        if (!val) {
            ext_printf(e, "@OPT,am_cochannel,%u\n", (unsigned)app_settings_get_am_cochannel());
            return;
        }
        int32_t v = 0;
        if (!ext_opt_parse_i32(val, 0, 150, &v) || (v != 0 && (v < 50 || v > 150))) {
            ext_send_error(e, "range");
            return;
        }
        esp_err_t err = app_settings_set_am_cochannel((uint16_t)v);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,am_cochannel,%d\n", (int)v);
    } else if (strcasecmp(key, "rds_raw") == 0) {
        if (!val) {
            ext_printf(e, "@OPT,rds_raw,%d\n",
                       app_settings_get_rds_mode() == TUNER_RDS_MODE_RAW_DX ? 1 : 0);
            return;
        }
        bool on;
        if (!ext_opt_parse_bool(val, &on)) {
            ext_send_error(e, "arg");
            return;
        }
        esp_err_t err = app_settings_set_rds_mode(on ? TUNER_RDS_MODE_RAW_DX
                                                     : TUNER_RDS_MODE_STANDARD);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,rds_raw,%d\n", on ? 1 : 0);
    } else if (strcasecmp(key, "pi_squelch") == 0) {
        if (!val) {
            ext_printf(e, "@OPT,pi_squelch,%d\n", app_settings_get_pi_squelch() ? 1 : 0);
            return;
        }
        bool on;
        if (!ext_opt_parse_bool(val, &on)) {
            ext_send_error(e, "arg");
            return;
        }
        esp_err_t err = app_settings_set_pi_squelch(on);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,pi_squelch,%d\n", on ? 1 : 0);
    } else if (strcasecmp(key, "eon_ta") == 0) {
        if (!val) {
            ext_printf(e, "@OPT,eon_ta,%d\n", app_settings_get_eon_ta_enabled() ? 1 : 0);
            return;
        }
        bool on;
        if (!ext_opt_parse_bool(val, &on)) {
            ext_send_error(e, "arg");
            return;
        }
        esp_err_t err = app_settings_set_eon_ta_enabled(on);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,eon_ta,%d\n", on ? 1 : 0);
    } else if (strcasecmp(key, "fm_nb") == 0) {
        tuner_dsp_settings_t dsp;
        app_settings_get_dsp_settings(&dsp);
        if (!val) {
            ext_printf(e, "@OPT,fm_nb,%u\n", (unsigned)dsp.fm_nb);
            return;
        }
        int32_t v = 0;
        if (!ext_opt_parse_i32(val, 0, 150, &v) || (v != 0 && (v < 50 || v > 150))) {
            ext_send_error(e, "range");
            return;
        }
        dsp.fm_nb = (uint16_t)v;
        esp_err_t err = app_settings_set_dsp_settings(&dsp);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,fm_nb,%d\n", (int)v);
    } else if (strcasecmp(key, "highcut_level") == 0) {
        tuner_dsp_settings_t dsp;
        app_settings_get_dsp_settings(&dsp);
        if (!val) {
            ext_printf(e, "@OPT,highcut_level,%u\n", (unsigned)dsp.highcut_level);
            return;
        }
        int32_t v = 0;
        if (!ext_opt_parse_i32(val, 0, 255, &v)) {
            ext_send_error(e, "range");
            return;
        }
        dsp.highcut_level = (uint8_t)v;
        esp_err_t err = app_settings_set_dsp_settings(&dsp);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,highcut_level,%d\n", (int)v);
    } else if (strcasecmp(key, "highcut_offset") == 0) {
        tuner_dsp_settings_t dsp;
        app_settings_get_dsp_settings(&dsp);
        if (!val) {
            ext_printf(e, "@OPT,highcut_offset,%u\n", (unsigned)dsp.highcut_offset);
            return;
        }
        int32_t v = 0;
        if (!ext_opt_parse_i32(val, 0, 255, &v)) {
            ext_send_error(e, "range");
            return;
        }
        dsp.highcut_offset = (uint8_t)v;
        esp_err_t err = app_settings_set_dsp_settings(&dsp);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,highcut_offset,%d\n", (int)v);
    } else if (strcasecmp(key, "lowcut_on") == 0) {
        tuner_dsp_settings_t dsp;
        app_settings_get_dsp_settings(&dsp);
        if (!val) {
            ext_printf(e, "@OPT,lowcut_on,%d\n", dsp.lowcut_on ? 1 : 0);
            return;
        }
        bool on;
        if (!ext_opt_parse_bool(val, &on)) {
            ext_send_error(e, "arg");
            return;
        }
        dsp.lowcut_on = on;
        esp_err_t err = app_settings_set_dsp_settings(&dsp);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,lowcut_on,%d\n", on ? 1 : 0);
    } else if (strcasecmp(key, "lowcut_max") == 0) {
        tuner_dsp_settings_t dsp;
        app_settings_get_dsp_settings(&dsp);
        if (!val) {
            ext_printf(e, "@OPT,lowcut_max,%u\n", (unsigned)dsp.lowcut_max);
            return;
        }
        int32_t v = 0;
        if (!ext_opt_parse_i32(val, 0, 255, &v)) {
            ext_send_error(e, "range");
            return;
        }
        dsp.lowcut_max = (uint8_t)v;
        esp_err_t err = app_settings_set_dsp_settings(&dsp);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,lowcut_max,%d\n", (int)v);
    } else if (strcasecmp(key, "lowcut_min") == 0) {
        tuner_dsp_settings_t dsp;
        app_settings_get_dsp_settings(&dsp);
        if (!val) {
            ext_printf(e, "@OPT,lowcut_min,%u\n", (unsigned)dsp.lowcut_min);
            return;
        }
        int32_t v = 0;
        if (!ext_opt_parse_i32(val, 0, 255, &v)) {
            ext_send_error(e, "range");
            return;
        }
        dsp.lowcut_min = (uint8_t)v;
        esp_err_t err = app_settings_set_dsp_settings(&dsp);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,lowcut_min,%d\n", (int)v);
    } else if (strcasecmp(key, "stereo_level") == 0) {
        tuner_dsp_settings_t dsp;
        app_settings_get_dsp_settings(&dsp);
        if (!val) {
            ext_printf(e, "@OPT,stereo_level,%u\n", (unsigned)dsp.stereo_level);
            return;
        }
        int32_t v = 0;
        if (!ext_opt_parse_i32(val, 0, 255, &v)) {
            ext_send_error(e, "range");
            return;
        }
        dsp.stereo_level = (uint8_t)v;
        esp_err_t err = app_settings_set_dsp_settings(&dsp);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,stereo_level,%d\n", (int)v);
    } else if (strcasecmp(key, "st_hiblend_level") == 0) {
        tuner_dsp_settings_t dsp;
        app_settings_get_dsp_settings(&dsp);
        if (!val) {
            ext_printf(e, "@OPT,st_hiblend_level,%u\n", (unsigned)dsp.st_hiblend_level);
            return;
        }
        int32_t v = 0;
        if (!ext_opt_parse_i32(val, 0, 255, &v)) {
            ext_send_error(e, "range");
            return;
        }
        dsp.st_hiblend_level = (uint8_t)v;
        esp_err_t err = app_settings_set_dsp_settings(&dsp);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,st_hiblend_level,%d\n", (int)v);
    } else if (strcasecmp(key, "st_hiblend_offset") == 0) {
        tuner_dsp_settings_t dsp;
        app_settings_get_dsp_settings(&dsp);
        if (!val) {
            ext_printf(e, "@OPT,st_hiblend_offset,%u\n", (unsigned)dsp.st_hiblend_offset);
            return;
        }
        int32_t v = 0;
        if (!ext_opt_parse_i32(val, 0, 255, &v)) {
            ext_send_error(e, "range");
            return;
        }
        dsp.st_hiblend_offset = (uint8_t)v;
        esp_err_t err = app_settings_set_dsp_settings(&dsp);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,st_hiblend_offset,%d\n", (int)v);
    } else if (strcasecmp(key, "am_attenuation") == 0) {
        tuner_dsp_settings_t dsp;
        app_settings_get_dsp_settings(&dsp);
        if (!val) {
            ext_printf(e, "@OPT,am_attenuation,%u\n", (unsigned)dsp.am_attenuation);
            return;
        }
        int32_t v = 0;
        if (!ext_opt_parse_i32(val, 0, 255, &v)) {
            ext_send_error(e, "range");
            return;
        }
        dsp.am_attenuation = (uint8_t)v;
        esp_err_t err = app_settings_set_dsp_settings(&dsp);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,am_attenuation,%d\n", (int)v);
    } else if (strcasecmp(key, "fm_level_offset") == 0) {
        tuner_dsp_settings_t dsp;
        app_settings_get_dsp_settings(&dsp);
        if (!val) {
            ext_printf(e, "@OPT,fm_level_offset,%d\n", (int)dsp.fm_level_offset);
            return;
        }
        int32_t v = 0;
        if (!ext_opt_parse_i32(val, -128, 127, &v)) {
            ext_send_error(e, "range");
            return;
        }
        dsp.fm_level_offset = (int8_t)v;
        esp_err_t err = app_settings_set_dsp_settings(&dsp);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,fm_level_offset,%d\n", (int)v);
    } else if (strcasecmp(key, "am_level_offset") == 0) {
        tuner_dsp_settings_t dsp;
        app_settings_get_dsp_settings(&dsp);
        if (!val) {
            ext_printf(e, "@OPT,am_level_offset,%d\n", (int)dsp.am_level_offset);
            return;
        }
        int32_t v = 0;
        if (!ext_opt_parse_i32(val, -128, 127, &v)) {
            ext_send_error(e, "range");
            return;
        }
        dsp.am_level_offset = (int8_t)v;
        esp_err_t err = app_settings_set_dsp_settings(&dsp);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,am_level_offset,%d\n", (int)v);
    } else if (strcasecmp(key, "fm_extend_bw") == 0) {
        tuner_dsp_settings_t dsp;
        app_settings_get_dsp_settings(&dsp);
        if (!val) {
            ext_printf(e, "@OPT,fm_extend_bw,%d\n", dsp.fm_extend_bw ? 1 : 0);
            return;
        }
        bool on;
        if (!ext_opt_parse_bool(val, &on)) {
            ext_send_error(e, "arg");
            return;
        }
        dsp.fm_extend_bw = on;
        esp_err_t err = app_settings_set_dsp_settings(&dsp);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@OPT,fm_extend_bw,%d\n", on ? 1 : 0);
    } else {
        ext_send_error_detail(e, "unsupported", key);
    }
}

static bool xdr_scan_is_active_any(void)
{
    bool active;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    active = s_scan_state.active;
    xSemaphoreGive(s_state_mutex);
    return active;
}

static bool xdr_raw_mode_active(void)
{
    tuner_ext_state_t ext_state = {0};
    tuner_controller_get_ext_state(&ext_state);
    return ext_state.raw_mode != TUNER_RAW_MODE_OFF || ext_state.iq_active;
}

static bool parse_iq_bw_token(const char *text, uint8_t *out)
{
    uint32_t value = 0;
    if (!ext_parse_u32(text, 1000, &value)) {
        return false;
    }
    if (value != 12 && value != 17) {
        return false;
    }
    *out = (uint8_t)value;
    return true;
}

static bool ext_enter_iq_common(xdr_ext_ctx_t *e, tef_iq_mode_t mode,
                                int32_t offset_hz, uint8_t bw_khz,
                                tef_iq_status_t *out_status, uint32_t *out_bw_hz)
{
    tef_capabilities_t caps = {0};
    (void)tef6686_get_capabilities(&caps);
    tef_iq_caps_t iq_caps = {0};
    bool have_iq = caps.supports_iq &&
                   tef6686_iq_get_caps((uint16_t)caps.patch_version, &iq_caps) == ESP_OK;

    if (tuner_controller_is_seeking() || xdr_scan_is_active_any()) {
        ext_send_error(e, "busy");
        return false;
    }
    tuner_state_t tuner_state = tuner_controller_get_state();
    if (mode == TEF_IQ_MEMORY) {
        if (tuner_state.active_band == TEF_BAND_FM ||
            tuner_state.active_band == TEF_BAND_OIRT) {
            ext_send_error_detail(e, "band", "iq_memory_not_fm");
            return false;
        }
    } else if (!band_mode_is_am(tuner_state.active_band)) {
        ext_send_error_detail(e, "band", "iq_am_band_only");
        return false;
    }
    if (!have_iq) {
        ext_send_error_detail(e, "unsupported", "chip");
        return false;
    }
    if (mode == TEF_IQ_MEMORY) {
        if (!iq_caps.memory_iq_supported) {
            ext_send_error_detail(e, "unsupported", "chip");
            return false;
        }
    } else if (mode == TEF_IQ_STEREO_OFFSET) {
        if (!iq_caps.stereo_offset_supported) {
            ext_send_error_detail(e, "unsupported", "chip");
            return false;
        }
        bool offset_ok = false;
        for (uint8_t i = 0; i < iq_caps.offset_choice_count; i++) {
            if (iq_caps.offset_choices_hz[i] == offset_hz) {
                offset_ok = true;
                break;
            }
        }
        if (!offset_ok) {
            ext_send_error(e, "range");
            return false;
        }
    } else if (mode == TEF_IQ_ZERO_IF) {
        if (!iq_caps.zero_if_supported) {
            ext_send_error_detail(e, "unsupported", "chip");
            return false;
        }
        const audio_profile_config_t *profile = audio_profile_get_active();
        if (profile && profile->id == AUDIO_INPUT_PROFILE_EXTERNAL_I2S) {
            ext_send_error_detail(e, "unsupported", "profile");
            return false;
        }
    } else if (!iq_caps.lowif12_supported) {
        ext_send_error_detail(e, "unsupported", "chip");
        return false;
    }

    // Auto-switch non-AM demods on LW/MW/SW to plain AM and restore prior demod+Hz on exit.
    esp_err_t err = tuner_controller_enter_iq_mode_bw(mode, offset_hz, 0, bw_khz);
    if (err != ESP_OK) {
        if (err == ESP_ERR_NOT_SUPPORTED) {
            if (mode == TEF_IQ_ZERO_IF) {
                const audio_profile_config_t *profile = audio_profile_get_active();
                if (profile && profile->id == AUDIO_INPUT_PROFILE_EXTERNAL_I2S) {
                    ext_send_error_detail(e, "unsupported", "profile");
                    return false;
                }
            }
            ext_send_error_detail(e, "unsupported", "chip");
        } else {
            ext_send_esp_error(e, err);
        }
        return false;
    }
    if (out_status != NULL) {
        memset(out_status, 0, sizeof(*out_status));
        (void)tef6686_iq_get_status(out_status);
    }
    if (out_bw_hz != NULL) {
        tuner_ext_state_t st = {0};
        tuner_controller_get_ext_state(&st);
        uint8_t eff_khz = st.iq_bw_khz ? st.iq_bw_khz : (bw_khz ? bw_khz : 17U);
        *out_bw_hz = (uint32_t)eff_khz * 1000U;
    }
    return true;
}

// Unified flat baseband signal output command (max 3 argument tokens):
//   @SIG,off
//   @SIG,disc,<nfm12|nfm17|fm28|fm32|fm36|fm42|fm48>
//   @SIG,if[,<bw_khz>]
//   @SIG,iq,<mem|zero_if|offset6|offset8|offset12>[,<bw_khz>]
static void ext_handle_sig(xdr_ext_ctx_t *e, char **tokens, int count)
{
    if (count < 2 || !tokens[1][0]) {
        ext_send_error_detail(e, "arg", "usage=@SIG,<off|disc|if|iq>");
        return;
    }
    const char *kind = tokens[1];
    if (strcasecmp(kind, "off") == 0) {
        if (count > 2) {
            ext_send_error(e, "arg");
            return;
        }
        tuner_ext_state_t st = {0};
        tuner_controller_get_ext_state(&st);
        esp_err_t err = ESP_OK;
        if (st.raw_mode == TUNER_RAW_MODE_DISC) {
            err = tuner_controller_set_disc_profile(TUNER_DISC_PROFILE_OFF);
        } else if (st.raw_mode == TUNER_RAW_MODE_IQ || st.iq_active) {
            err = tuner_controller_set_iq_mode(TEF_IQ_OFF, 0, 0);
        }
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        ext_printf(e, "@SIG,off,fmt=off,fs=%" PRIu32 ",center=0,bw=0,draft=0\n",
                   active_audio_fs_hz());
        return;
    }

    if (strcasecmp(kind, "disc") == 0) {
        tuner_disc_profile_t profile;
        if (count != 3 || !tuner_disc_profile_from_name(tokens[2], &profile) ||
            profile == TUNER_DISC_PROFILE_OFF || profile == TUNER_DISC_PROFILE_AUTO) {
            ext_send_error(e, "arg");
            return;
        }
        bool aborted = false;
        if (!abort_active_scan_and_wait(&aborted) || !tuner_controller_abort_seek()) {
            ext_send_error(e, "busy");
            return;
        }
        // Distinguish band mismatch from frequency alignment / invalid range.
        bool fm_path = (profile == TUNER_DISC_PROFILE_FM28 ||
                        profile == TUNER_DISC_PROFILE_FM32 ||
                        profile == TUNER_DISC_PROFILE_FM36 ||
                        profile == TUNER_DISC_PROFILE_FM42 ||
                        profile == TUNER_DISC_PROFILE_FM48);
        tuner_ext_state_t ext_state = {0};
        tuner_controller_get_ext_state(&ext_state);
        uint32_t freq_hz = ext_state.freq_hz;
        if (fm_path) {
            if (freq_hz < TUNER_RULE_FM_MIN_HZ || freq_hz > TUNER_RULE_FM_MAX_HZ) {
                ext_send_error_detail(e, "band", "disc_fm_only");
                return;
            }
        } else {
            bool in_am = (freq_hz >= TUNER_RULE_AM_MIN_HZ && freq_hz <= TUNER_RULE_AM_MAX_HZ);
            bool in_air = (freq_hz >= TUNER_RULE_AIR_MIN_HZ && freq_hz <= TUNER_RULE_AIR_MAX_HZ);
            if (!in_am && !in_air) {
                ext_send_error_detail(e, "band", "disc_am_only");
                return;
            }
        }
        esp_err_t err = tuner_controller_set_disc_profile(profile);
        if (err != ESP_OK) {
            ext_send_esp_error(e, err);
            return;
        }
        const char *pname = tuner_disc_profile_name(profile);
        ext_printf(e,
                   "@SIG,disc,%s,fmt=real_disc,fs=%" PRIu32 ",center=0,bw=%" PRIu32 ",draft=0\n",
                   pname, active_audio_fs_hz(), xdr_disc_profile_bw_hz(pname));
        return;
    }

    if (strcasecmp(kind, "if") == 0) {
        uint8_t bw_khz = 17U; // Omit bw_khz => chip max supported bandwidth.
        if (count > 3) {
            ext_send_error(e, "arg");
            return;
        }
        if (count == 3 && !parse_iq_bw_token(tokens[2], &bw_khz)) {
            ext_send_error(e, "range");
            return;
        }
        tef_iq_status_t status = {0};
        uint32_t bw_hz = (uint32_t)bw_khz * 1000U;
        if (!ext_enter_iq_common(e, TEF_IQ_LOWIF12, TEF6686_IQ_LOWIF12_OFFSET_HZ,
                                 bw_khz, &status, &bw_hz)) {
            return;
        }
        ext_printf(e,
                   "@SIG,if,fmt=real_if,fs=%" PRIu32 ",center=%" PRId32 ",bw=%" PRIu32 ",draft=0\n",
                   active_audio_fs_hz(), (int32_t)TEF6686_IQ_LOWIF12_OFFSET_HZ, bw_hz);
        return;
    }

    if (strcasecmp(kind, "iq") == 0) {
        if (count < 3 || count > 4 || !tokens[2][0]) {
            ext_send_error_detail(e, "arg", "usage=@SIG,iq,<mem|zero_if|offset6|offset8|offset12>[,<bw_khz>]");
            return;
        }
        const char *sub = tokens[2];
        tef_iq_mode_t mode;
        int32_t offset_hz = 0;
        uint8_t bw_khz = 17U; // Omit bw_khz => chip max supported bandwidth.
        const char *sub_name = NULL;
        if (strcasecmp(sub, "mem") == 0) {
            mode = TEF_IQ_MEMORY;
            offset_hz = 0;
            sub_name = "mem";
        } else if (strcasecmp(sub, "zero_if") == 0) {
            mode = TEF_IQ_ZERO_IF;
            offset_hz = 0;
            sub_name = "zero_if";
        } else if (strcasecmp(sub, "offset6") == 0) {
            mode = TEF_IQ_STEREO_OFFSET;
            offset_hz = 6000;
            sub_name = "offset6";
        } else if (strcasecmp(sub, "offset8") == 0) {
            mode = TEF_IQ_STEREO_OFFSET;
            offset_hz = 8000;
            sub_name = "offset8";
        } else if (strcasecmp(sub, "offset12") == 0) {
            mode = TEF_IQ_STEREO_OFFSET;
            offset_hz = 12000;
            sub_name = "offset12";
        } else {
            ext_send_error_detail(e, "arg", "iq_sub");
            return;
        }
        if (count == 4 && !parse_iq_bw_token(tokens[3], &bw_khz)) {
            ext_send_error(e, "range");
            return;
        }
        if (mode == TEF_IQ_MEMORY && count == 4) {
            ext_send_error_detail(e, "arg", "memory IQ has no bandwidth option");
            return;
        }
        tef_iq_status_t status = {0};
        uint32_t bw_hz = (uint32_t)bw_khz * 1000U;
        if (!ext_enter_iq_common(e, mode, offset_hz, bw_khz, &status, &bw_hz)) {
            return;
        }
        if (mode == TEF_IQ_MEMORY) {
            bw_hz = 40000U;
        }
        // 使用纯 C 格式化辅助函数输出 @SIG,iq 回显，确保 mem 携带 tap=i2s_mem
        char sig_line[160];
        if (xdr_sig_format_iq_echo(sub_name, mode == TEF_IQ_MEMORY,
                                   active_audio_fs_hz(), offset_hz, bw_hz,
                                   status.draft, sig_line, sizeof(sig_line)) == 0U) {
            ext_send_error_detail(e, "failed", "format");
            return;
        }
        ext_tx_raw(e, sig_line);
        return;
    }

    ext_send_error_detail(e, "arg", "sig_kind");
}

static uint32_t s_iq_seq;

static bool ext_iq_check_ready(xdr_ext_ctx_t *e)
{
    tuner_state_t state = tuner_controller_get_state();
    tuner_ext_state_t ext = {0};
    tuner_controller_get_ext_state(&ext);
    if (ext.raw_mode != TUNER_RAW_MODE_OFF || ext.iq_active) {
        ext_send_error_detail(e, "state", "dsp_ring_iq_raw_active");
        return false;
    }
    if (state.active_band == TEF_BAND_FM || state.active_band == TEF_BAND_OIRT ||
        ext.settings.demod == TEF_DEMOD_WFM) {
        ext_send_error_detail(e, "state", "dsp_ring_iq_requires_non_wfm");
        return false;
    }
    if (tuner_controller_is_seeking() || tuner_spectrum_is_sweeping() ||
        xdr_scan_is_active_any()) {
        ext_send_error(e, "busy");
        return false;
    }
    if (!tef6686_dsp_ring_iq_is_supported()) {
        ext_send_error_detail(e, "unsupported", "chip");
        return false;
    }
    return true;
}

static void ext_send_iq_capture_error(xdr_ext_ctx_t *e, esp_err_t err, const char *op)
{
    if (err == ESP_ERR_INVALID_STATE) {
        ext_send_error_detail(e, "state", "dsp_ring_iq_requires_non_wfm");
    } else if (err == ESP_ERR_NOT_SUPPORTED) {
        ext_send_error_detail(e, "unsupported", "chip");
    } else if (err == ESP_ERR_NOT_FOUND) {
        ext_send_error_detail(e, "failed", "no_variation");
    } else if (err == ESP_ERR_INVALID_RESPONSE) {
        ext_send_error_detail(e, "failed", "hw");
    } else {
        ext_send_esp_error(e, err);
    }
    ESP_LOGW(TAG, "%s failed: %s dsp_ring_iq_code=%d",
             op, esp_err_to_name(err), tef6686_dsp_ring_iq_last_error());
}

static void ext_iq_emit_block_merged(xdr_ext_ctx_t *e,
                                     const tef_dsp_ring_iq_raw_t *raw,
                                     uint32_t seq, uint32_t block_idx,
                                     uint32_t blocks, uint32_t t_ms,
                                     char *block_buf, size_t block_cap)
{
    const uint32_t pairs = TEF_DSP_RING_IQ_PAIRS;
    const uint32_t fs_hz = raw->twice_rate / 2U;
    // Assemble meta + all data lines + END and issue one transport write.
    if (xdr_iq_format_stream_block(seq, block_idx, blocks, t_ms, raw->iq,
                                   pairs, fs_hz, raw->center_hz,
                                   raw->inverted, block_buf,
                                   block_cap) == 0U) {
        ext_send_error_detail(e, "failed", "format");
        return;
    }
    ext_tx_raw(e, block_buf);
}

static void ext_iq_emit_block_lines(xdr_ext_ctx_t *e,
                                    const tef_dsp_ring_iq_raw_t *raw,
                                    uint32_t seq, uint32_t block_idx,
                                    uint32_t blocks, uint32_t t_ms)
{
    const uint32_t pairs = TEF_DSP_RING_IQ_PAIRS;
    const uint32_t fs_hz = raw->twice_rate / 2U;
    char line[XDR_IQ_LINE_MAX];
    if (xdr_iq_format_stream_meta_line(seq, block_idx, blocks, t_ms, pairs, fs_hz,
                                       raw->center_hz, raw->inverted,
                                       line, sizeof(line)) == 0U) {
        ext_send_error_detail(e, "failed", "format");
        return;
    }
    ext_tx_raw(e, line);

    uint32_t chunk_idx = 0;
    for (uint32_t first = 0; first < pairs; first += XDR_IQ_PAIRS_PER_LINE) {
        uint32_t chunk_pairs = pairs - first;
        if (chunk_pairs > XDR_IQ_PAIRS_PER_LINE) {
            chunk_pairs = XDR_IQ_PAIRS_PER_LINE;
        }
        if (xdr_iq_format_data_line(seq, chunk_idx, raw->iq, first, chunk_pairs,
                                    line, sizeof(line)) == 0U) {
            ext_send_error_detail(e, "failed", "format");
            return;
        }
        ext_tx_raw(e, line);
        chunk_idx++;
    }

    if (xdr_iq_format_end_line(seq, line, sizeof(line)) == 0U) {
        ext_send_error_detail(e, "failed", "format");
        return;
    }
    ext_tx_raw(e, line);
}

typedef struct {
    xdr_ext_ctx_t *e;
    char *tx_buf;
    size_t tx_cap;
} xdr_iq_stream_ctx_t;

static void ext_iq_stream_on_block(void *ctx, uint32_t block_idx, uint32_t blocks,
                                   uint32_t t_ms, const tef_dsp_ring_iq_raw_t *raw)
{
    xdr_iq_stream_ctx_t *sctx = (xdr_iq_stream_ctx_t *)ctx;
    if (!sctx || !sctx->e || !raw) {
        return;
    }
    const uint32_t seq = ++s_iq_seq;
    if (sctx->tx_buf != NULL && sctx->tx_cap > 0U) {
        ext_iq_emit_block_merged(sctx->e, raw, seq, block_idx, blocks, t_ms,
                                 sctx->tx_buf, sctx->tx_cap);
    } else {
        ext_iq_emit_block_lines(sctx->e, raw, seq, block_idx, blocks, t_ms);
    }
}

static void ext_handle_iq_stream(xdr_ext_ctx_t *e, char **tokens, int count)
{
    if (count > 3) {
        ext_send_error(e, "arg");
        return;
    }
    uint32_t blocks = XDR_IQ_STREAM_DEFAULT_BLOCKS;
    if (!xdr_iq_parse_stream_blocks((count == 3) ? tokens[2] : NULL, &blocks)) {
        ext_send_error(e, "range");
        return;
    }
    if (!ext_iq_check_ready(e)) {
        return;
    }

    // One contiguous buffer per stream so every block reaches the transport
    // in a single write instead of ten line-sized writes. Falls back to the
    // per-line path if allocation fails.
    char *tx_buf = (char *)malloc(XDR_IQ_BLOCK_TX_MAX);
    xdr_iq_stream_ctx_t sctx = {
        .e = e,
        .tx_buf = tx_buf,
        .tx_cap = tx_buf ? XDR_IQ_BLOCK_TX_MAX : 0U,
    };
    tuner_dsp_ring_iq_stream_result_t result;
    memset(&result, 0, sizeof(result));
    esp_err_t err = tuner_spectrum_stream_dsp_ring_iq_raw(
        blocks, ext_iq_stream_on_block, &sctx, &result);
    free(tx_buf);
    if (err != ESP_OK) {
        ext_send_iq_capture_error(e, err, "@IQ stream");
    }

    char line[XDR_IQ_LINE_MAX];
    if (xdr_iq_format_stream_end_line(result.ok, result.failed,
                                      result.elapsed_ms, blocks,
                                      line, sizeof(line)) == 0U) {
        ext_send_error_detail(e, "failed", "format");
        return;
    }
    ext_tx_raw(e, line);
}

static void ext_handle_iq(xdr_ext_ctx_t *e, char **tokens, int count)
{
    if (count < 2 || !tokens[1][0]) {
        ext_send_error_detail(e, "arg", "usage=@IQ,<read|stream|stop>[,<pairs|blocks>]");
        return;
    }

    if (strcasecmp(tokens[1], "stop") == 0) {
        if (count != 2) {
            ext_send_error(e, "arg");
            return;
        }
        tuner_ext_state_t st = {0};
        tuner_controller_get_ext_state(&st);
        if (st.raw_mode != TUNER_RAW_MODE_OFF || st.iq_active) {
            ext_send_error_detail(e, "state", "dsp_ring_iq_raw_active");
            return;
        }
        tuner_spectrum_stop_dsp_ring_iq();
        ext_printf(e, "@IQ,stop\n");
        return;
    }

    if (strcasecmp(tokens[1], "stream") == 0) {
        ext_handle_iq_stream(e, tokens, count);
        return;
    }

    if (strcasecmp(tokens[1], "read") != 0) {
        ext_send_error_detail(e, "arg", "usage=@IQ,<read|stream|stop>[,<pairs|blocks>]");
        return;
    }
    if (count > 3) {
        ext_send_error(e, "arg");
        return;
    }
    uint8_t pairs = (uint8_t)XDR_IQ_MAX_PAIRS;
    if (!xdr_iq_parse_pairs((count == 3) ? tokens[2] : NULL, &pairs)) {
        ext_send_error(e, "range");
        return;
    }
    if (!ext_iq_check_ready(e)) {
        return;
    }

    tef_dsp_ring_iq_raw_t raw;
    esp_err_t err = tuner_spectrum_capture_dsp_ring_iq_raw(&raw);
    if (err != ESP_OK) {
        ext_send_iq_capture_error(e, err, "@IQ read");
        return;
    }

    const uint32_t seq = ++s_iq_seq;
    const uint32_t fs_hz = raw.twice_rate / 2U;
    char line[XDR_IQ_LINE_MAX];
    if (xdr_iq_format_meta_line(seq, pairs, fs_hz, raw.center_hz, raw.inverted,
                                line, sizeof(line)) == 0U) {
        ext_send_error_detail(e, "failed", "format");
        return;
    }
    ext_tx_raw(e, line);

    uint32_t chunk_idx = 0;
    for (uint32_t first = 0; first < pairs; first += XDR_IQ_PAIRS_PER_LINE) {
        uint32_t chunk_pairs = pairs - first;
        if (chunk_pairs > XDR_IQ_PAIRS_PER_LINE) {
            chunk_pairs = XDR_IQ_PAIRS_PER_LINE;
        }
        if (xdr_iq_format_data_line(seq, chunk_idx, raw.iq, first, chunk_pairs,
                                    line, sizeof(line)) == 0U) {
            ext_send_error_detail(e, "failed", "format");
            return;
        }
        ext_tx_raw(e, line);
        chunk_idx++;
    }

    if (xdr_iq_format_end_line(seq, line, sizeof(line)) == 0U) {
        ext_send_error_detail(e, "failed", "format");
        return;
    }
    ext_tx_raw(e, line);
}

static void ext_send_time_status(xdr_ext_ctx_t *e)
{
    lf_time_snapshot_t snap;
    memset(&snap, 0, sizeof(snap));
    (void)tuner_controller_time_signal_get_snapshot(&snap);

    char utc_text[LF_TIME_ISO_MAX];
    char local_text[LF_TIME_ISO_MAX];
    if (snap.frame_valid || snap.locked) {
        int64_t utc = snap.locked ? snap.locked_utc : snap.last_utc;
        int16_t tz = snap.locked ? snap.locked_tz_offset_min : snap.tz_offset_min;
        (void)lf_time_format_iso(utc, tz, false, utc_text, sizeof(utc_text));
        (void)lf_time_format_iso(utc, tz, true, local_text, sizeof(local_text));
    } else {
        snprintf(utc_text, sizeof(utc_text), "-");
        snprintf(local_text, sizeof(local_text), "-");
    }

    xdr_time_status_t st = {
        .station = snap.station_name,
        .freq_hz = snap.freq_hz,
        .state = snap.state_name,
        .sec = snap.sec_index,
        .frame_len = snap.frame_len,
        .locked = snap.locked,
        .frames = snap.frames,
        .err = snap.errors,
        .utc = utc_text,
        .local = local_text,
    };
    char line[320];
    if (xdr_time_format_status(&st, line, sizeof(line)) == 0U) {
        ext_send_error_detail(e, "failed", "time_format");
        return;
    }
    ext_tx_raw(e, line);
}

static void ext_handle_time(xdr_ext_ctx_t *e, const char *arg)
{
    char action[16];
    if (!arg || !xdr_time_parse_action(arg, action, sizeof(action))) {
        ext_send_error_detail(e, "arg",
                              "usage=@TIME,<off|bpc|dcf77|wwvb|msf|jjy40|jjy60|status|sync>");
        return;
    }

    if (strcmp(action, "status") == 0) {
        ext_send_time_status(e);
        return;
    }
    if (strcmp(action, "sync") == 0) {
        uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);
        int64_t utc_epoch = 0;
        esp_err_t err = tuner_controller_time_signal_compute_utc(now_ms, &utc_epoch);
        if (err != ESP_OK) {
            ext_send_error_detail(e, "state", "not_locked");
            return;
        }
        struct timeval tv = {
            .tv_sec = (time_t)utc_epoch,
            .tv_usec = 0,
        };
        if (settimeofday(&tv, NULL) != 0) {
            ext_send_error_detail(e, "failed", "settimeofday");
            return;
        }
        esp_err_t rtc_err = board_rtc_sync_from_epoch(utc_epoch, "LF-TIME");
        if (rtc_err != ESP_OK) {
            ESP_LOGW(TAG, "LF time RTC sync failed: %s", esp_err_to_name(rtc_err));
        }
        ext_send_time_status(e);
        return;
    }

    lf_time_station_t station = LF_TIME_STATION_OFF;
    if (!lf_time_station_from_name(action, &station)) {
        ext_send_error_detail(e, "arg", "station");
        return;
    }
    esp_err_t err = tuner_controller_time_signal_set(station);
    if (err != ESP_OK) {
        if (err == ESP_ERR_INVALID_STATE) {
            ext_send_error_detail(e, "state", "time_signal");
        } else if (err == ESP_ERR_INVALID_ARG) {
            ext_send_error(e, "arg");
        } else if (err == ESP_ERR_NOT_SUPPORTED) {
            ext_send_error_detail(e, "unsupported", "time_signal");
        } else {
            ext_send_error(e, "failed");
        }
        return;
    }
    ext_send_time_status(e);
}

static void ext_handle_line(xdr_ext_ctx_t *e, const char *line)
{
    if (e->client) {
        e->client->ext_enabled = true;
    }

    // Dispatch @SYS before ext_split_tokens so passwords containing commas stay intact.
    if (line != NULL && strncasecmp(line, "@SYS", 4) == 0 &&
        (line[4] == '\0' || line[4] == ',')) {
        if ((e->perms & XDR_PERM_LOCAL_ADMIN) == 0U) {
            ext_send_error_detail(e, "denied", "local_admin_only");
            return;
        }
        xdr_sys_handle_line(line, e->tx, e->ctx);
        return;
    }

    char local[256];
    strncpy(local, line ? line : "", sizeof(local) - 1U);
    local[sizeof(local) - 1U] = '\0';
    char *tokens[6] = {0};
    int count = ext_split_tokens(local, tokens, 6);
    if (count <= 0 || !tokens[0][0]) {
        ext_send_error(e, "arg");
        return;
    }
    const char *cmd = tokens[0];
    const char *arg = count >= 2 ? tokens[1] : NULL;

    // Centralized RBAC gate for all @ commands.
    // For @OPT,<key>[,<val>], only calls supplying <val> (count >= 3) require TUNER_WRITE.
    bool perm_is_write = (strcasecmp(cmd, "@OPT") == 0) ? (count >= 3) : (count >= 2);
    uint8_t req_perm = xdr_ext_required_perm(cmd, perm_is_write);
    if (req_perm == 0U) {
        ext_send_error(e, "unknown");
        return;
    }
    if ((e->perms & req_perm) != req_perm) {
        ext_send_error(e, "denied");
        return;
    }

    const bool is_opt_query = (strcasecmp(cmd, "@OPT") == 0 && count == 2);
    const bool raw_control_cmd = strcasecmp(cmd, "@SIG") == 0 ||
                                 strcasecmp(cmd, "@IQ") == 0 ||
                                 strcasecmp(cmd, "@TIME") == 0 ||
                                 strcasecmp(cmd, "@CAP") == 0 ||
                                 strcasecmp(cmd, "@INFO") == 0 ||
                                 strcasecmp(cmd, "@DIAG") == 0 ||
                                 strcasecmp(cmd, "@MODE") == 0 ||
                                 is_opt_query;
    if (!raw_control_cmd && xdr_raw_mode_active()) {
        ext_send_error(e, "state");
        return;
    }

    if (strcasecmp(cmd, "@CAP") == 0) {
        ext_handle_cap(e);
    } else if (strcasecmp(cmd, "@INFO") == 0) {
        ext_handle_info(e);
    } else if (strcasecmp(cmd, "@DIAG") == 0) {
        ext_handle_diag(e);
    } else if (strcasecmp(cmd, "@SIG") == 0) {
        ext_handle_sig(e, tokens, count);
    } else if (strcasecmp(cmd, "@IQ") == 0) {
        ext_handle_iq(e, tokens, count);
    } else if (strcasecmp(cmd, "@TIME") == 0) {
        ext_handle_time(e, arg);
    } else if (strcasecmp(cmd, "@MODE") == 0) {
        if (!arg) ext_send_error(e, "arg");
        else ext_handle_mode(e, tokens, count);
    } else if (strcasecmp(cmd, "@BAND") == 0) {
        if (!arg) ext_send_error(e, "arg");
        else ext_handle_band(e, arg);
    } else if (strcasecmp(cmd, "@TUNE") == 0) {
        if (!arg) ext_send_error(e, "range");
        else ext_handle_tune(e, arg);
    } else if (strcasecmp(cmd, "@BW") == 0) {
        if (!arg) ext_send_error(e, "range");
        else ext_handle_bw(e, arg);
    } else if (strcasecmp(cmd, "@OPT") == 0) {
        ext_handle_opt(e, tokens, count);
    } else {
        ext_send_error(e, "unknown");
    }
}

static void session_ext_tx(void *ctx, const char *buf)
{
    xdr_client_t *c = (xdr_client_t *)ctx;
    (void)xdr_client_tx_str(c, buf);
}

bool xdr_core_ext_handle_session_line(xdr_client_t *c, const char *line)
{
    if (!c || !line || line[0] != '@') {
        return false;
    }
    xdr_ext_ctx_t e = {
        .client = c,
        .perms = c->perms,
        .tx = session_ext_tx,
        .ctx = c,
    };
    ext_handle_line(&e, line);
    return true;
}

bool xdr_core_ext_handle_pre_handshake_line(uint8_t perms, const char *line,
                                            xdr_ext_tx_fn tx, void *ctx)
{
    if (!line || line[0] != '@') {
        return false;
    }
    xdr_ext_ctx_t e = {
        .client = NULL,
        .perms = perms,
        .tx = tx,
        .ctx = ctx,
    };
    ext_handle_line(&e, line);
    return true;
}

static void push_decoder_lines(xdr_client_t *c)
{
    if (!c || !c->ext_decoder_stream) {
        return;
    }
    for (int i = 0; i < 4; i++) {
        char line[CW_DECODER_LINE_MAX];
        cw_decoder_mode_t mode = CW_DECODER_MODE_OFF;
        if (!tuner_controller_decoder_poll_line(&c->ext_decoder_cursor, line,
                                                sizeof(line), &mode)) {
            break;
        }
        char buf[CW_DECODER_LINE_MAX + 40];
        int len = snprintf(buf, sizeof(buf), "@OPT,decoder_text,%s,%s\n",
                           tuner_decoder_mode_name(mode), line);
        if (len > 0 && len < (int)sizeof(buf)) {
            (void)xdr_client_tx_drop(c, buf, (size_t)len);
        }
    }
}

static void ext_stop_decoder_stream_for_client(xdr_client_t *c)
{
    if (!c) {
        return;
    }
    bool stop_decoder = false;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    if (c->ext_decoder_stream && s_ext_decoder_owner_session == c->session_id) {
        s_ext_decoder_owner_session = 0;
        stop_decoder = true;
    } else if (s_ext_decoder_owner_session == c->session_id) {
        s_ext_decoder_owner_session = 0;
    }
    c->ext_decoder_stream = false;
    c->ext_decoder_cursor = 0;
    xSemaphoreGive(s_state_mutex);
    if (stop_decoder) {
        (void)tuner_controller_set_decoder(CW_DECODER_MODE_OFF, 0, false, 700);
    }
}

// ---- Command dispatcher ---------------------------------------------

static void handle_xdr_command(xdr_client_t *c, const char *line)
{
    if (!c || !line || !line[0]) return;

    char cmd = line[0];
    const char *arg = line + 1;

    // Centralized RBAC gate for standard XDR commands.
    uint8_t req_perm = xdr_std_required_perm(cmd);
    if ((c->perms & req_perm) != req_perm) {
        return;
    }

    switch (cmd) {
    case 'A': {
        int32_t agc = 0;
        if (!xdr_parse_strict_i32(arg, false, 0, 3, &agc)) break;
        if (!abort_scan_for_command(c)) break;
        if (app_settings_set_agc_index((uint8_t)agc) == ESP_OK) {
            char resp[8];
            int len = snprintf(resp, sizeof(resp), "A%" PRId32 "\n", agc);
            (void)xdr_client_tx(c, resp, (size_t)len);
        }
        break;
    }
    case 'B': {
        int32_t mode = 0;
        if (!xdr_parse_strict_i32(arg, false, 0, 2, &mode)) break;
        if (!abort_scan_for_command(c)) break;
        tuner_xdr_audio_mode_t audio_mode;
        if (mode == 0) {
            audio_mode = TUNER_XDR_AUDIO_MODE_STEREO_AUTO;
        } else if (mode == 1) {
            audio_mode = TUNER_XDR_AUDIO_MODE_FORCED_MONO;
        } else {
            audio_mode = TUNER_XDR_AUDIO_MODE_MPX;
        }
        if (app_settings_set_xdr_audio_mode(audio_mode) == ESP_OK) {
            char resp[8];
            int len = snprintf(resp, sizeof(resp), "B%" PRId32 "\n", mode);
            (void)xdr_client_tx(c, resp, (size_t)len);
            // Mirror the output-mode change to every other attached client.
            broadcast_to_others(c, resp, (size_t)len);
        }
        break;
    }
    case 'T': {
        int32_t freq = 0;
        if (!xdr_parse_strict_i32(arg, false, 1, 108000, &freq)) break;
        if (!abort_scan_for_command(c)) break;

        bool was_raw = xdr_raw_mode_active();
        tuner_state_t before = tuner_controller_get_state();
        esp_err_t err;
        if (freq >= 64000 && freq <= 108000) {
            err = app_settings_tune_fm((uint32_t)freq);
        } else if (freq >= 144 && freq <= 27000) {
            err = app_settings_tune_am((uint32_t)freq);
        } else {
            break;
        }
        if (err != ESP_OK) break;
        if (was_raw && !xdr_raw_mode_active()) {
            broadcast_sig_off_ext(NULL);
        }

        tuner_state_t after = tuner_controller_get_state();
        if (band_mode_is_am(after.active_band)) {
            s_last_am_band = after.active_band;
        }
        c->rds_group_seen = false;

        char resp[32];
        int len;
        bool band_class_changed =
            band_mode_is_am(before.active_band) != band_mode_is_am(after.active_band);
        if (band_class_changed) {
            len = snprintf(resp, sizeof(resp), "M%d\n",
                           band_mode_is_am(after.active_band) ? 1 : 0);
            (void)xdr_client_tx(c, resp, (size_t)len);
            // Mirror the band-class change to other attached clients.
            broadcast_to_others(c, resp, (size_t)len);
        }
        bool v_reset_ok = xdr_reset_alignment_on_tune();
        len = snprintf(resp, sizeof(resp), "T%" PRIu32 ",%" PRIu32 "\n",
                       after.status.frequency,
                       xdr_step_for_band(after.active_band));
        (void)xdr_client_tx(c, resp, (size_t)len);
        // Mirror the tuned frequency to other attached clients. V0 (alignment
        // marker) is sender-local, so it is not broadcast.
        broadcast_to_others(c, resp, (size_t)len);
        if (v_reset_ok) {
            (void)xdr_client_tx_str(c, "V0\n");
        }
        break;
    }
    case 'M': {
        int32_t mode = 0;
        if (!xdr_parse_strict_i32(arg, false, 0, 1, &mode)) break;
        uint32_t applied_freq = 0;
        esp_err_t err;
        if (!abort_scan_for_command(c)) break;
        bool was_raw = xdr_raw_mode_active();
        if (mode == 0) {
            err = app_settings_switch_band(TEF_BAND_FM, &applied_freq);
        } else {
            err = app_settings_switch_band(s_last_am_band, &applied_freq);
        }
        if (err == ESP_OK) {
            if (was_raw && !xdr_raw_mode_active()) {
                broadcast_sig_off_ext(NULL);
            }
            (void)xdr_reset_alignment_on_tune();
            c->rds_group_seen = false;
            char resp[32];
            tuner_state_t state = tuner_controller_get_state();
            int len = snprintf(resp, sizeof(resp), "M%" PRId32 "\nT%" PRIu32 ",%" PRIu32 "\n",
                               mode,
                               applied_freq,
                               xdr_step_for_band(state.active_band));
            (void)xdr_client_tx(c, resp, (size_t)len);
            // Mirror band switch + resulting frequency to other attached clients.
            broadcast_to_others(c, resp, (size_t)len);
        }
        break;
    }
    case 'Y': {
        int32_t volume = 0;
        if (!xdr_parse_strict_i32(arg, false, 0, 100, &volume)) break;
        if (!abort_scan_for_command(c)) break;
        if (volume == 0) {
            if (app_settings_set_mute(true) == ESP_OK) {
                (void)xdr_client_tx_str(c, "Y0\n");
            }
            break;
        }

        if (app_settings_set_mute(false) == ESP_OK
            && app_settings_set_volume((uint8_t)volume) == ESP_OK) {
            char resp[16];
            int len = snprintf(resp, sizeof(resp), "Y%" PRId32 "\n", volume);
            (void)xdr_client_tx(c, resp, (size_t)len);
        }
        break;
    }
    case 'D': {
        int32_t val = 0;
        if (!xdr_parse_strict_i32(arg, false, 0, 2, &val)) break;
        if (!abort_scan_for_command(c)) break;
        uint16_t deemp;
        if (val == 0) deemp = 50;
        else if (val == 1) deemp = 75;
        else deemp = 0;
        if (app_settings_set_deemphasis(deemp) == ESP_OK) {
            char resp[8];
            int len = snprintf(resp, sizeof(resp), "D%" PRId32 "\n", val);
            (void)xdr_client_tx(c, resp, (size_t)len);
        }
        break;
    }
    case 'F': {
        int32_t index = 0;
        if (!xdr_parse_strict_i32(arg, true, -1, 15, &index)) break;
        if (!abort_scan_for_command(c)) break;
        uint16_t bandwidth_khz = bandwidth_from_index((int)index);
        if (bandwidth_khz == UINT16_MAX) break;
        if (app_settings_set_bandwidth_fm(bandwidth_khz) == ESP_OK) {
            char resp[16];
            int len = snprintf(resp, sizeof(resp), "F%" PRId32 "\n", index);
            (void)xdr_client_tx(c, resp, (size_t)len);
        }
        break;
    }
    case 'G': {
        // Strictly accept only 2-bit binary G<eq><ims> (G00/G01/G10/G11).
        if ((arg[0] != '0' && arg[0] != '1') ||
            (arg[1] != '0' && arg[1] != '1') ||
            arg[2] != '\0') {
            break;
        }
        bool eq_enabled = (arg[0] == '1');
        bool ims_enabled = (arg[1] == '1');
        if (!abort_scan_for_command(c)) break;
        if (app_settings_set_xdr_eq(ims_enabled, eq_enabled) == ESP_OK) {
            char resp[8];
            int len = snprintf(resp, sizeof(resp), "G%c%c\n", arg[0], arg[1]);
            (void)xdr_client_tx(c, resp, (size_t)len);
        }
        break;
    }
    case 'V': {
        // Legacy V?/VQ diagnostic shorthands are removed; use @INFO / @DIAG under RBAC.
        int32_t requested = 0;
        if (!xdr_parse_strict_i32(arg, false, 0, 100, &requested)) break;
        if (!abort_scan_for_command(c)) break;
        uint8_t aligned = xdr_align_attenuation_db(requested);
        esp_err_t verr = tef6686_set_attenuation(aligned);
        if (verr != ESP_OK) {
            ESP_LOGW(TAG, "Apply V%u RF attenuation failed: %s",
                     (unsigned)aligned, esp_err_to_name(verr));
            break;
        }
        s_xdr_runtime.alignment_db = aligned;

        char resp[8];
        int len = snprintf(resp, sizeof(resp), "V%u\n",
                           (unsigned)s_xdr_runtime.alignment_db);
        (void)xdr_client_tx(c, resp, (size_t)len);
        break;
    }
    case 'H': {
        int32_t value = 2; // Bare "H" toggles autosquelch (matches TEFDeck / legacy XDR)
        if (arg[0] != '\0' && !xdr_parse_strict_i32(arg, false, 0, 2, &value)) break;
        if (!abort_scan_for_command(c)) break;
        bool enabled;
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        if (value == 0) enabled = false;
        else if (value == 1) enabled = true;
        else enabled = !s_xdr_runtime.autosquelch_enabled;
        xSemaphoreGive(s_state_mutex);

        esp_err_t err = app_settings_set_auto_squelch(enabled);
        if (err == ESP_OK) {
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            s_xdr_runtime.autosquelch_enabled = enabled;
            xSemaphoreGive(s_state_mutex);
            char resp[8];
            int len = snprintf(resp, sizeof(resp), "H%d\n", enabled ? 1 : 0);
            (void)xdr_client_tx(c, resp, (size_t)len);
        }
        break;
    }
    case 'I': {
        // Strictly accept only Layer A status push interval (31..1000 ms).
        int32_t value = 0;
        if (!xdr_parse_strict_i32(arg, false, 31, 1000, &value)) break;
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_xdr_runtime.status_interval_ms = (uint32_t)value;
        unsigned current = (unsigned)s_xdr_runtime.status_interval_ms;
        xSemaphoreGive(s_state_mutex);
        char resp[16];
        int len = snprintf(resp, sizeof(resp), "I%u\n", current);
        (void)xdr_client_tx(c, resp, (size_t)len);
        break;
    }
    case 'J': {
        int32_t value = -1; // Bare "J" toggles DX-scan (matches TEFDeck / legacy XDR)
        if (arg[0] != '\0' && !xdr_parse_strict_i32(arg, false, 0, 1, &value)) break;
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        if (value == 0) s_xdr_runtime.dx_scan_enabled = false;
        else if (value == 1) s_xdr_runtime.dx_scan_enabled = true;
        else s_xdr_runtime.dx_scan_enabled = !s_xdr_runtime.dx_scan_enabled;
        bool enabled = s_xdr_runtime.dx_scan_enabled;
        xSemaphoreGive(s_state_mutex);
        char resp[8];
        int len = snprintf(resp, sizeof(resp), "J%d\n", enabled ? 1 : 0);
        (void)xdr_client_tx(c, resp, (size_t)len);
        break;
    }
    case 'K': {
        int32_t value = 0;
        if (!xdr_parse_strict_i32(arg, false, 0, 30, &value)) break;
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        s_xdr_runtime.scan_hold = (uint8_t)value;
        unsigned current = (unsigned)s_xdr_runtime.scan_hold;
        xSemaphoreGive(s_state_mutex);
        char resp[8];
        int len = snprintf(resp, sizeof(resp), "K%u\n", current);
        (void)xdr_client_tx(c, resp, (size_t)len);
        break;
    }
    case 'W': {
        int32_t bandwidth = 0;
        if (!xdr_parse_strict_i32(arg, false, 0, 1000000, &bandwidth)) break;
        if (!abort_scan_for_command(c)) break;
        tuner_ext_state_t ext_state = {0};
        tuner_controller_get_ext_state(&ext_state);
        bool is_wfm = (ext_state.settings.demod == TEF_DEMOD_WFM);
        uint16_t bandwidth_khz;
        if (bandwidth == 0) bandwidth_khz = 0;
        else if (bandwidth >= 1000) bandwidth_khz = (uint16_t)(bandwidth / 1000);
        else bandwidth_khz = (uint16_t)bandwidth;

        esp_err_t err = ESP_ERR_INVALID_ARG;
        if (is_wfm) {
            if (bandwidth_khz == 0U) {
                err = app_settings_set_bandwidth_fm(0U);
            } else if (bandwidth_khz == 28U || bandwidth_khz == 32U ||
                       bandwidth_khz == 36U || bandwidth_khz == 42U ||
                       bandwidth_khz == 48U) {
                err = app_settings_set_ext_fm_custom_bw(bandwidth_khz);
            } else if (fm_bandwidth_valid(bandwidth_khz)) {
                err = app_settings_set_bandwidth_fm(bandwidth_khz);
            }
        } else if (bandwidth_khz == 0U || am_bandwidth_valid(bandwidth_khz)) {
            uint16_t am_bw = (bandwidth_khz == 0U) ? 4U : bandwidth_khz;
            err = app_settings_set_bandwidth_am(am_bw);
        }
        if (err == ESP_OK) {
            char resp[16];
            int len = snprintf(resp, sizeof(resp), "W%" PRId32 "\n", bandwidth);
            (void)xdr_client_tx(c, resp, (size_t)len);
        }
        break;
    }
    case 'Q': {
        int32_t value = 0;
        if (!xdr_parse_strict_i32(arg, true, -120, 1000, &value)) break;
        if (!abort_scan_for_command(c)) break;
        esp_err_t qerr;
        if (value < 0) {
            // Q<0: 立体声静噪（无导频强制单声道），关闭普通信号静噪。
            qerr = app_settings_set_squelch(-1);
            if (qerr == ESP_OK) {
                qerr = tuner_controller_set_stereo_squelch(true);
            }
        } else {
            qerr = tuner_controller_set_stereo_squelch(false);
            if (qerr == ESP_OK) {
                int16_t applied_squelch = (value == 0) ? -1 : (int16_t)value;
                qerr = app_settings_set_squelch(applied_squelch);
            }
        }
        if (qerr == ESP_OK) {
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            s_xdr_runtime.squelch = (int16_t)value;
            xSemaphoreGive(s_state_mutex);
            char resp[16];
            int len = snprintf(resp, sizeof(resp), "Q%" PRId32 "\n", value);
            (void)xdr_client_tx(c, resp, (size_t)len);
        }
        break;
    }
    case 'S': {
        switch (arg[0]) {
        case 'a': {
            int32_t v = 0;
            if (!xdr_parse_strict_i32(arg + 1, false, 0, INT32_MAX, &v)) break;
            if (!abort_scan_for_command(c)) break;
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            s_xdr_runtime.scanner_start_khz = (uint32_t)v;
            xSemaphoreGive(s_state_mutex);
            break;
        }
        case 'b': {
            int32_t v = 0;
            if (!xdr_parse_strict_i32(arg + 1, false, 0, INT32_MAX, &v)) break;
            if (!abort_scan_for_command(c)) break;
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            s_xdr_runtime.scanner_end_khz = (uint32_t)v;
            xSemaphoreGive(s_state_mutex);
            break;
        }
        case 'c': {
            int32_t v = 0;
            if (!xdr_parse_strict_i32(arg + 1, false, 0, INT32_MAX, &v)) break;
            if (!abort_scan_for_command(c)) break;
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            s_xdr_runtime.scanner_step_khz = (uint32_t)v;
            xSemaphoreGive(s_state_mutex);
            break;
        }
        case 'f': {
            int32_t filter_code = 0;
            if (!xdr_parse_strict_i32(arg + 1, true, -1, 100, &filter_code)) break;
            if (!abort_scan_for_command(c)) break;
            uint32_t start_khz;
            uint32_t end_khz;
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            start_khz = s_xdr_runtime.scanner_start_khz;
            end_khz = s_xdr_runtime.scanner_end_khz;
            xSemaphoreGive(s_state_mutex);
            uint16_t bandwidth_khz = scan_bandwidth_from_filter_code((int)filter_code,
                                                                      start_khz,
                                                                      end_khz);
            if (bandwidth_khz != UINT16_MAX) {
                xSemaphoreTake(s_state_mutex, portMAX_DELAY);
                s_xdr_runtime.scanner_filter = (int)filter_code;
                s_xdr_runtime.scanner_bandwidth_khz = bandwidth_khz;
                xSemaphoreGive(s_state_mutex);
            }
            break;
        }
        case 'w': {
            int32_t bandwidth_hz = 0;
            if (!xdr_parse_strict_i32(arg + 1, false, 1000, INT32_MAX, &bandwidth_hz)) break;
            if (!abort_scan_for_command(c)) break;
            uint16_t bandwidth_khz = (uint16_t)((uint32_t)bandwidth_hz / 1000U);
            if (bandwidth_khz > 0) {
                xSemaphoreTake(s_state_mutex, portMAX_DELAY);
                s_xdr_runtime.scanner_bandwidth_khz = bandwidth_khz;
                xSemaphoreGive(s_state_mutex);
            }
            break;
        }
        case 'z': {
            int32_t antenna = 0;
            if (!xdr_parse_strict_i32(arg + 1, false, 0, 3, &antenna)) break;
            if (!abort_scan_for_command(c)) break;
            (void)app_settings_set_antenna((uint8_t)antenna);
            break;
        }
        case 'm':
            if (arg[1] != '\0') break;
            // fall through
        case '\0':
            if (!abort_scan_for_command(c)) break;
            if (xdr_raw_mode_active() || tuner_controller_time_signal_is_active()) {
                (void)xdr_client_tx_str(c, "E_BUSY\n");
                break;
            }
            if (tuner_spectrum_is_sweeping()) {
                tuner_spectrum_sweep_stop();
            }
            if (app_settings_begin_busy(APP_SETTINGS_BUSY_OWNER_XDR_SCAN) != ESP_OK) {
                (void)xdr_client_tx_str(c, "E_BUSY\n");
                break;
            }
            xSemaphoreTake(s_state_mutex, portMAX_DELAY);
            if (!s_scan_state.active) {
                s_scan_state.active = true;
                s_scan_state.owner_session_id = c->session_id;
                s_scan_state.start_khz = s_xdr_runtime.scanner_start_khz;
                s_scan_state.end_khz = s_xdr_runtime.scanner_end_khz;
                s_scan_state.step_khz = s_xdr_runtime.scanner_step_khz;
                s_scan_state.bandwidth_khz = s_xdr_runtime.scanner_bandwidth_khz;
                s_scan_state.filter = s_xdr_runtime.scanner_filter;
                s_scan_state.repeat = (arg[0] == 'm');
                xSemaphoreGive(s_state_mutex);
                if (xTaskCreate(xdr_scan_task, "xdr_scan", 4096, c,
                                CONFIG_XDR_USB_TASK_PRIO,
                                &s_scan_state.task) != pdPASS) {
                    app_settings_end_busy(APP_SETTINGS_BUSY_OWNER_XDR_SCAN);
                    scan_finish();
                    (void)xdr_client_tx_str(c, "E_SCAN\n");
                }
            } else {
                xSemaphoreGive(s_state_mutex);
                app_settings_end_busy(APP_SETTINGS_BUSY_OWNER_XDR_SCAN);
                (void)xdr_client_tx_str(c, "E_BUSY\n");
            }
            break;
        default:
            break;
        }
        break;
    }
    case 'Z': {
        int32_t antenna = 0;
        if (!xdr_parse_strict_i32(arg, false, 0, 3, &antenna)) break;
        if (!abort_scan_for_command(c)) break;
        if (app_settings_set_antenna((uint8_t)antenna) == ESP_OK) {
            char resp[8];
            int len = snprintf(resp, sizeof(resp), "Z%" PRId32 "\n", antenna);
            (void)xdr_client_tx(c, resp, (size_t)len);
        }
        break;
    }
    case 'C': {
        // XDR-GTK 原生 C0/C1/C2 为天线旋转器停止/顺时针/逆时针；本机无旋转器引脚，
        // 仅按上游语义接受并回显，绝不触发 seek 或调走当前频率。
        int32_t rotator = 0;
        if (!xdr_parse_strict_i32(arg, false, 0, 2, &rotator)) break;
        char resp[8];
        int len = snprintf(resp, sizeof(resp), "C%" PRId32 "\n", rotator);
        (void)xdr_client_tx(c, resp, (size_t)len);
        break;
    }
    case 'x': {
        if (arg[0] != '\0') break;
        // Re-dump kkonradpl XDR-GTK USB state on demand.
        (void)xdr_client_tx_str(c, "OK\n");
        send_xdr_tune_state_client(c);
        send_xdr_b_state_client(c);
        break;
    }
    case 'X': {
        if (arg[0] != '\0') break;
        // Client requested disconnect -- detach locally; transport layer will
        // see active=false and stop reading.
        c->active = false;
        break;
    }
    default:
        break;
    }
}

// ---- Status push (~15 Hz) -------------------------------------------

static void push_status(xdr_client_t *c)
{
    if (!c->active) return;
    if (xdr_core_scan_active_for(c)) return;

    tuner_state_t state = tuner_controller_get_state();
    tuner_xdr_settings_t settings = {0};
    tef_rds_raw_t raw = {0};
    char level_buf[16];
    char buf[128];

    tuner_controller_get_xdr_settings(&settings);

    bool is_am = band_mode_is_am(state.active_band);
    if (is_am) {
        s_last_am_band = state.active_band;
    }
    char stereo_ch = xdr_stereo_flag_char(
        is_am,
        settings.audio_mode == TUNER_XDR_AUDIO_MODE_FORCED_MONO,
        settings.audio_mode == TUNER_XDR_AUDIO_MODE_MPX,
        state.status.stereo);

    format_signal_level(level_buf, sizeof(level_buf), xdr_level_tenth_dbf(state.quality.level));
    int len = snprintf(buf, sizeof(buf), "S%c%s,%u,%u,%u\n",
                       stereo_ch,
                       level_buf,
                       (unsigned)(state.quality.wam / 10U),
                       (unsigned)(state.quality.usn / 10U),
                       (unsigned)state.quality.bandwidth);
    if (len > 0) {
        (void)xdr_client_tx_drop(c, buf, (size_t)len);
    }

    if ((state.active_band == TEF_BAND_FM || state.active_band == TEF_BAND_OIRT)
        && tuner_controller_get_rds_data(&raw) == ESP_OK
        && (raw.status & 0x8000U) != 0
        && (raw.status & 0x2000U) == 0) {
        uint8_t packed_error = xdr_rds_pack_error_bits(raw.dec_error);
        if (xdr_rds_block_a_valid(raw.dec_error)
            && (!c->rds_group_seen
                || raw.block_a != c->last_pi
                || xdr_rds_group_changed(raw.block_b, raw.block_c, raw.block_d,
                                         packed_error,
                                         c->last_rds_b, c->last_rds_c,
                                         c->last_rds_d, c->last_rds_err))) {
            char p_line[8];
            char r_line[20];
            size_t p_len = xdr_rds_format_pi_line(raw.block_a, p_line, sizeof(p_line));
            size_t r_len = xdr_rds_format_group_line(raw.block_b, raw.block_c,
                                                     raw.block_d, packed_error,
                                                     r_line, sizeof(r_line));
            if (p_len > 0U && r_len > 0U) {
                c->last_pi = raw.block_a;
                c->last_rds_b = raw.block_b;
                c->last_rds_c = raw.block_c;
                c->last_rds_d = raw.block_d;
                c->last_rds_err = packed_error;
                c->rds_group_seen = true;
                // 每组 R 前都伴发对应 P，满足 fm-dx-webserver 的 legacy R/P 配对缓存。
                (void)xdr_client_tx_drop(c, p_line, p_len);
                (void)xdr_client_tx_drop(c, r_line, r_len);
            }
        }
    }
}

// ---- Public API -----------------------------------------------------

esp_err_t xdr_core_init(void)
{
    if (!s_state_mutex) {
        s_state_mutex = xSemaphoreCreateMutex();
        if (!s_state_mutex) {
            ESP_LOGE(TAG, "failed to create state mutex");
            return ESP_ERR_NO_MEM;
        }
    }
    if (!s_tx_mutex) {
        s_tx_mutex = xSemaphoreCreateMutex();
        if (!s_tx_mutex) {
            ESP_LOGE(TAG, "failed to create tx mutex");
            return ESP_ERR_NO_MEM;
        }
    }
    return ESP_OK;
}

void xdr_core_handle_line(xdr_client_t *c, const char *line)
{
    if (!line) return;
    if (!line[0]) {
        cancel_async_operations_silent(c);
        return;
    }
    if (line[0] == '@') {
        (void)xdr_core_ext_handle_session_line(c, line);
        return;
    }
    handle_xdr_command(c, line);
    if (c && !c->active && c->ext_decoder_stream) {
        ext_stop_decoder_stream_for_client(c);
    }
}

void xdr_core_drive(xdr_client_t *c, uint32_t *last_push_ms)
{
    if (!c || !c->transport) return;

    char line[256];

    // (1) Disconnect detection.
    if (c->active && !c->transport->connected(c)) {
        ESP_LOGI(TAG, "%s peer disconnected", c->transport->name);
        xdr_core_on_detach(c);
    }

    // (2) Handshake: 'x' starts a session (kkonradpl style, no SHA1).
    if (!c->active) {
        int n = c->transport->read_line(c, line, sizeof(line));
        if (n > 0 && line[0] == 'x' && line[1] == '\0') {
            // Preserve the transport, tx wiring, and RBAC perms across session reset.
            const xdr_transport_t *t = c->transport;
            bool (*tx)(struct xdr_client *, const char *, size_t, bool) = c->tx;
            uint8_t perms = c->perms;
            memset(c, 0, sizeof(*c));
            c->transport = t;
            c->tx = tx;
            c->perms = perms;
            c->active = true;
            c->session_id = xdr_core_next_session_id();
            ESP_LOGI(TAG, "%s client attached (session=%" PRIu32 ", perms=0x%02x)",
                     t->name, c->session_id, (unsigned)c->perms);
            xdr_core_on_attach(c);
        } else if (n > 0 && line[0] == '@') {
            // Pre-handshake @ extensions routed uniformly with RBAC enforcement.
            (void)xdr_core_ext_handle_pre_handshake_line(c->perms, line, session_ext_tx, c);
        }
    }

    // (3) Established session: dispatch commands (n == 0 delivers blank-line cancel).
    if (c->active) {
        int n = c->transport->read_line(c, line, sizeof(line));
        if (n >= 0) {
            xdr_core_handle_line(c, line);
        }
    }

    // (4) ~15Hz status push (signal/RDS frame), time-gated.
    if (c->active) {
        uint32_t now_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
        uint32_t interval_ms = xdr_core_get_status_interval_ms();
        if (last_push_ms == NULL || (now_ms - *last_push_ms) >= interval_ms) {
            if (last_push_ms) *last_push_ms = now_ms;
            xdr_core_push_status(c);
        }
        if (c->ext_decoder_stream) {
            push_decoder_lines(c);
        }
    }
}

void xdr_core_on_attach(xdr_client_t *c)
{
    // kkonradpl-style handshake response. No SHA1 challenge.
    // Do NOT force a band switch here: with multiple transports (USB + BLE)
    // sharing one tuner, a fresh attach must inherit the current band/frequency
    // rather than yanking both back to FM. The client learns current state via
    // the tune/B dump below and the ongoing 15Hz status push.
    (void)xdr_client_tx_str(c, "OK\n");
    send_xdr_tune_state_client(c);
    send_xdr_b_state_client(c);

    c->ext_decoder_cursor = tuner_controller_decoder_line_seq();
}

void xdr_core_on_detach(xdr_client_t *c)
{
    // Abort any scan owned by this session so xdr_scan_task exits cleanly.
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    if (s_scan_state.active && s_scan_state.owner_session_id == c->session_id) {
        s_scan_state.active = false;
        s_scan_state.owner_session_id = 0;
    }
    xSemaphoreGive(s_state_mutex);

    ext_stop_decoder_stream_for_client(c);
    c->active = false;
    c->last_pi = 0;
    c->last_rds_b = 0;
    c->last_rds_c = 0;
    c->last_rds_d = 0;
    c->last_rds_err = 0;
    c->rds_group_seen = false;
    c->last_seeking = false;
    c->ext_enabled = false;
    c->ext_decoder_stream = false;
    c->ext_decoder_cursor = 0;
}

void xdr_core_push_status(xdr_client_t *c)
{
    push_status(c);
}

bool xdr_core_scan_active_for(const xdr_client_t *c)
{
    bool active;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    active = s_scan_state.active && s_scan_state.owner_session_id == c->session_id;
    xSemaphoreGive(s_state_mutex);
    return active;
}

uint32_t xdr_core_get_status_interval_ms(void)
{
    uint32_t interval_ms;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    interval_ms = s_xdr_runtime.status_interval_ms;
    xSemaphoreGive(s_state_mutex);
    return interval_ms;
}

uint32_t xdr_core_next_session_id(void)
{
    uint32_t id;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    s_next_session_id = (s_next_session_id == UINT32_MAX) ? 1 : s_next_session_id + 1;
    id = s_next_session_id;
    xSemaphoreGive(s_state_mutex);
    return id;
}
