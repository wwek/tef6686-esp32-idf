#include "board_rtc.h"

#include "board_config.h"
#include "esp_log.h"
#include <sys/time.h>
#include <time.h>

#if BOARD_HAS_RTC_AUTODETECT

#include "tef6686.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "board_rtc";

#define RTC_I2C_FREQ_HZ             100000U
#define RTC_I2C_TIMEOUT_MS          40
#define RTC_WRITE_THROTTLE_MS       60000U
#define RTC_MAX_CONSECUTIVE_ERRORS  5U
#define RTC_ERROR_BACKOFF_MS        300000U
#define RTC_SNTP_SYNC_TASK_STACK    3072

static board_rtc_status_t s_status;
static void *s_rtc_dev;
static bool s_sntp_started;
static bool s_has_written_rtc;
static uint32_t s_last_write_ms;
static uint32_t s_backoff_until_ms;
static int64_t s_last_rds_ct_epoch;
static volatile bool s_sntp_writeback_pending;
static volatile bool s_sntp_task_running;

static inline uint32_t now_ms_u32(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

static inline bool deadline_reached(uint32_t now_ms, uint32_t deadline_ms)
{
    return (int32_t)(now_ms - deadline_ms) >= 0;
}

static bool probe_read_regs_cb(void *ctx, uint8_t addr_7bit, uint8_t reg, uint8_t *buf, size_t len)
{
    (void)ctx;
    void *dev = NULL;
    if (tef6686_i2c_add_bus_device(addr_7bit, RTC_I2C_FREQ_HZ, &dev) != ESP_OK || dev == NULL) {
        return false;
    }
    esp_err_t err = tef6686_i2c_bus_transmit_receive(dev, &reg, 1U, buf, len, RTC_I2C_TIMEOUT_MS);
    (void)tef6686_i2c_remove_bus_device(dev);
    return err == ESP_OK;
}

static esp_err_t rtc_write_reg(uint8_t reg, uint8_t val)
{
    uint8_t tx[2] = { reg, val };
    return tef6686_i2c_bus_transmit(s_rtc_dev, tx, sizeof(tx), RTC_I2C_TIMEOUT_MS);
}

static esp_err_t rtc_write_block(uint8_t start_reg, const uint8_t *data, size_t len)
{
    if (data == NULL || len == 0U || len > 16U) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t tx[17];
    tx[0] = start_reg;
    memcpy(&tx[1], data, len);
    return tef6686_i2c_bus_transmit(s_rtc_dev, tx, len + 1U, RTC_I2C_TIMEOUT_MS);
}

static esp_err_t rtc_hw_write_datetime(const board_rtc_datetime_t *dt)
{
    if (s_rtc_dev == NULL || s_status.chip == BOARD_RTC_CHIP_NONE) {
        return ESP_ERR_NOT_FOUND;
    }

    esp_err_t err = ESP_ERR_NOT_SUPPORTED;
    switch (s_status.chip) {
    case BOARD_RTC_CHIP_PCF8563: {
        uint8_t regs[9];
        if (!board_rtc_pcf8563_encode(dt, regs)) {
            return ESP_ERR_INVALID_ARG;
        }
        err = rtc_write_block(0x00U, regs, sizeof(regs));
        break;
    }
    case BOARD_RTC_CHIP_DS3231: {
        uint8_t time_regs[7];
        if (!board_rtc_ds3231_encode(dt, time_regs)) {
            return ESP_ERR_INVALID_ARG;
        }
        err = rtc_write_block(0x00U, time_regs, sizeof(time_regs));
        if (err == ESP_OK) {
            // Read-modify-write Control (0x0E) & Status (0x0F) to clear /EOSC and OSF.
            uint8_t reg_addr = 0x0EU;
            uint8_t cs[2] = {0};
            if (tef6686_i2c_bus_transmit_receive(s_rtc_dev, &reg_addr, 1U, cs, sizeof(cs),
                                                 RTC_I2C_TIMEOUT_MS) == ESP_OK) {
                cs[0] &= (uint8_t)~0x80U; // Clear /EOSC (enable oscillator)
                cs[1] &= (uint8_t)~0x80U; // Clear OSF (oscillator stop flag)
                err = rtc_write_block(0x0EU, cs, sizeof(cs));
            }
        }
        break;
    }
    case BOARD_RTC_CHIP_RX8010: {
        uint8_t time_regs[7];
        if (!board_rtc_rx8010_encode(dt, time_regs)) {
            return ESP_ERR_INVALID_ARG;
        }
        // Per Epson RX8010SJ datasheet & upstream DP-666 init sequence:
        // set STOP=1, initialize reserved/control regs, write 0x10..0x16, clear VLF, clear STOP.
        err = rtc_write_reg(0x1FU, 0x40U); // STOP = 1
        if (err == ESP_OK) err = rtc_write_reg(0x17U, 0xD8U);
        if (err == ESP_OK) err = rtc_write_reg(0x30U, 0x00U);
        if (err == ESP_OK) err = rtc_write_reg(0x31U, 0x08U);
        if (err == ESP_OK) err = rtc_write_reg(0x32U, 0x00U);
        if (err == ESP_OK) err = rtc_write_block(0x10U, time_regs, sizeof(time_regs));
        if (err == ESP_OK) err = rtc_write_reg(0x1EU, 0x00U); // Clear VLF and flags
        if (err == ESP_OK) err = rtc_write_reg(0x1FU, 0x00U); // STOP = 0 (start counting)
        break;
    }
    default:
        break;
    }

    return err;
}

static void sntp_writeback_task(void *arg)
{
    (void)arg;
    board_rtc_poll_pending_sync();
    __atomic_store_n(&s_sntp_task_running, false, __ATOMIC_RELEASE);
    vTaskDelete(NULL);
}

// Runs inside LWIP tcpip_thread: NEVER perform blocking I2C here.
static void sntp_sync_notification_cb(struct timeval *tv)
{
    (void)tv;
    s_status.sntp_synced = true;
    __atomic_store_n(&s_sntp_writeback_pending, true, __ATOMIC_RELEASE);
    if (!__atomic_exchange_n(&s_sntp_task_running, true, __ATOMIC_ACQ_REL)) {
        if (xTaskCreate(sntp_writeback_task, "rtc_sntp_sync", RTC_SNTP_SYNC_TASK_STACK,
                        NULL, 2, NULL) != pdPASS) {
            __atomic_store_n(&s_sntp_task_running, false, __ATOMIC_RELEASE);
        }
    }
}

esp_err_t board_rtc_init(void)
{
    memset(&s_status, 0, sizeof(s_status));
    s_status.chip = BOARD_RTC_CHIP_NONE;
    s_status.initialized = true;

    board_rtc_io_t io = {
        .ctx = NULL,
        .read_regs = probe_read_regs_cb,
    };
    board_rtc_probe_result_t res;
    if (!board_rtc_probe_with_io(&io, &res) || res.chip == BOARD_RTC_CHIP_NONE) {
        ESP_LOGI(TAG, "No external I2C RTC detected (probed PCF8563@0x51, DS3231@0x68, RX8010SJ@0x32)");
        return ESP_OK;
    }

    void *dev = NULL;
    esp_err_t err = tef6686_i2c_add_bus_device(res.i2c_addr, RTC_I2C_FREQ_HZ, &dev);
    if (err != ESP_OK || dev == NULL) {
        ESP_LOGW(TAG, "Detected %s @ 0x%02X but failed to attach I2C handle: %s",
                 board_rtc_chip_name(res.chip), res.i2c_addr, esp_err_to_name(err));
        return ESP_OK;
    }

    s_rtc_dev = dev;
    s_status.chip = res.chip;
    s_status.i2c_addr = res.i2c_addr;
    s_status.time_valid = res.time_valid;

    if (res.time_valid) {
        int64_t epoch = 0;
        if (board_rtc_datetime_to_epoch(&res.dt, &epoch)) {
            struct timeval tv = {
                .tv_sec = (time_t)epoch,
                .tv_usec = 0,
            };
            if (settimeofday(&tv, NULL) == 0) {
                ESP_LOGI(TAG, "Detected RTC %s @ 0x%02X, synced system clock: %04u-%02u-%02u %02u:%02u:%02u UTC",
                         board_rtc_chip_name(res.chip), res.i2c_addr,
                         (unsigned)res.dt.year, (unsigned)res.dt.month, (unsigned)res.dt.day,
                         (unsigned)res.dt.hour, (unsigned)res.dt.minute, (unsigned)res.dt.second);
            }
        }
    } else {
        ESP_LOGW(TAG, "Detected RTC %s @ 0x%02X (power-loss flag or unset time; waiting for SNTP/RDS CT)",
                 board_rtc_chip_name(res.chip), res.i2c_addr);
    }

    return ESP_OK;
}

void board_rtc_on_wifi_connected(bool connected)
{
    if (!connected || s_sntp_started) {
        return;
    }
    s_sntp_started = true;
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.nist.gov");
    sntp_set_time_sync_notification_cb(sntp_sync_notification_cb);
    esp_sntp_init();
    ESP_LOGI(TAG, "SNTP time sync started (RTC=%s)", board_rtc_chip_name(s_status.chip));
}

esp_err_t board_rtc_sync_from_epoch(int64_t utc_epoch, const char *source)
{
    board_rtc_datetime_t dt;
    if (!board_rtc_epoch_to_datetime(utc_epoch, &dt)) {
        return ESP_ERR_INVALID_ARG;
    }

    // Update ESP32 system clock immediately when called from non-SNTP sources (e.g. RDS CT).
    if (source == NULL || strcmp(source, "SNTP") != 0) {
        struct timeval tv = {
            .tv_sec = (time_t)utc_epoch,
            .tv_usec = 0,
        };
        (void)settimeofday(&tv, NULL);
    }

    if (s_status.chip == BOARD_RTC_CHIP_NONE || s_rtc_dev == NULL) {
        return ESP_OK;
    }

    uint32_t now_ms = now_ms_u32();
    if (s_status.consecutive_errors >= RTC_MAX_CONSECUTIVE_ERRORS &&
        !deadline_reached(now_ms, s_backoff_until_ms)) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_has_written_rtc && !deadline_reached(now_ms, s_last_write_ms + RTC_WRITE_THROTTLE_MS)) {
        return ESP_OK;
    }

    esp_err_t err = rtc_hw_write_datetime(&dt);
    if (err == ESP_OK) {
        s_status.consecutive_errors = 0;
        s_status.time_valid = true;
        s_has_written_rtc = true;
        s_last_write_ms = now_ms;
        ESP_LOGI(TAG, "Updated RTC %s from %s: %04u-%02u-%02u %02u:%02u:%02u UTC",
                 board_rtc_chip_name(s_status.chip),
                 source ? source : "external",
                 (unsigned)dt.year, (unsigned)dt.month, (unsigned)dt.day,
                 (unsigned)dt.hour, (unsigned)dt.minute, (unsigned)dt.second);
    } else {
        s_status.consecutive_errors++;
        if (s_status.consecutive_errors >= RTC_MAX_CONSECUTIVE_ERRORS) {
            s_backoff_until_ms = now_ms + RTC_ERROR_BACKOFF_MS;
            ESP_LOGW(TAG, "RTC %s write failed %u times (%s); backing off for %u s",
                     board_rtc_chip_name(s_status.chip),
                     (unsigned)s_status.consecutive_errors,
                     esp_err_to_name(err),
                     (unsigned)(RTC_ERROR_BACKOFF_MS / 1000U));
        } else {
            ESP_LOGW(TAG, "RTC %s write failed (%s)",
                     board_rtc_chip_name(s_status.chip), esp_err_to_name(err));
        }
    }
    return err;
}

void board_rtc_sync_from_rds_ct(const char *ct_iso, int16_t offset_minutes)
{
    if (s_status.sntp_synced || ct_iso == NULL || ct_iso[0] == '\0') {
        return;
    }
    int64_t utc_epoch = 0;
    if (!board_rtc_parse_iso_ct(ct_iso, offset_minutes, &utc_epoch)) {
        return;
    }
    // Avoid repeatedly resetting system seconds back to :00 for the same RDS CT minute.
    if (utc_epoch == s_last_rds_ct_epoch) {
        return;
    }
    s_last_rds_ct_epoch = utc_epoch;
    (void)board_rtc_sync_from_epoch(utc_epoch, "RDS-CT");
}

void board_rtc_poll_pending_sync(void)
{
    if (!__atomic_exchange_n(&s_sntp_writeback_pending, false, __ATOMIC_ACQ_REL)) {
        return;
    }
    struct timeval tv = {0};
    if (gettimeofday(&tv, NULL) == 0) {
        (void)board_rtc_sync_from_epoch((int64_t)tv.tv_sec, "SNTP");
    }
}

void board_rtc_get_status(board_rtc_status_t *out)
{
    if (out != NULL) {
        *out = s_status;
    }
}

const char *board_rtc_get_chip_name(void)
{
    return board_rtc_chip_name(s_status.chip);
}

#else // !BOARD_HAS_RTC_AUTODETECT

esp_err_t board_rtc_init(void)
{
    return ESP_OK;
}

void board_rtc_on_wifi_connected(bool connected)
{
    (void)connected;
}

esp_err_t board_rtc_sync_from_epoch(int64_t utc_epoch, const char *source)
{
    (void)utc_epoch;
    (void)source;
    return ESP_OK;
}

void board_rtc_sync_from_rds_ct(const char *ct_iso, int16_t offset_minutes)
{
    (void)ct_iso;
    (void)offset_minutes;
}

void board_rtc_poll_pending_sync(void)
{
}

void board_rtc_get_status(board_rtc_status_t *out)
{
    if (out != NULL) {
        out->chip = BOARD_RTC_CHIP_NONE;
        out->i2c_addr = 0U;
        out->initialized = false;
        out->time_valid = false;
        out->sntp_synced = false;
        out->consecutive_errors = 0U;
    }
}

const char *board_rtc_get_chip_name(void)
{
    return "None";
}

#endif // BOARD_HAS_RTC_AUTODETECT

bool board_rtc_get_clock_hm(uint8_t *out_hour, uint8_t *out_minute)
{
    struct timeval tv = {0};
    if (gettimeofday(&tv, NULL) != 0) {
        return false;
    }
#if BOARD_HAS_RTC_AUTODETECT
    board_rtc_datetime_t dt;
    if (!board_rtc_epoch_to_datetime((int64_t)tv.tv_sec, &dt)) {
        return false;
    }
    if (out_hour != NULL) {
        *out_hour = dt.hour;
    }
    if (out_minute != NULL) {
        *out_minute = dt.minute;
    }
    return true;
#else
    struct tm tm_utc;
    if (gmtime_r(&tv.tv_sec, &tm_utc) == NULL) {
        return false;
    }
    int year = tm_utc.tm_year + 1900;
    if (year < (int)BOARD_RTC_MIN_VALID_YEAR || year > (int)BOARD_RTC_MAX_VALID_YEAR) {
        return false;
    }
    if (out_hour != NULL) {
        *out_hour = (uint8_t)tm_utc.tm_hour;
    }
    if (out_minute != NULL) {
        *out_minute = (uint8_t)tm_utc.tm_min;
    }
    return true;
#endif
}
