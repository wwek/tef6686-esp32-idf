// Layer 2 Board BSP HAL: Shared-I2C RTC auto-detection and time synchronization.
// Shares the TEF6686 I2C bus via tef6686_i2c_bus_* helpers (thread-safe under tef_i2c_lock).
// Supports PCF8563/BM8563 (0x51), DS3231 (0x68), and Epson RX8010SJ (0x32) with
// graceful fallback to BOARD_RTC_CHIP_NONE when absent or unresponsive.
#pragma once

#include "board_rtc_codec.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    board_rtc_chip_t chip;
    uint8_t i2c_addr;
    bool initialized;
    bool time_valid;
    bool sntp_synced;
    uint32_t consecutive_errors;
} board_rtc_status_t;

// Probe shared I2C bus for an external RTC chip and load valid UTC time into ESP32 system clock.
// Non-fatal: returns ESP_OK even when no RTC chip is populated (status.chip == BOARD_RTC_CHIP_NONE).
esp_err_t board_rtc_init(void);

// Notify Wi-Fi STA connectivity so SNTP can start/sync and schedule non-blocking RTC writeback.
void board_rtc_on_wifi_connected(bool connected);

// Synchronize system clock and (when present) external RTC from a UTC epoch timestamp.
// Throttled internally to avoid redundant I2C writes.
esp_err_t board_rtc_sync_from_epoch(int64_t utc_epoch, const char *source);

// Opportunistic offline time sync from RDS Clock Time (group 4A) when SNTP has not synced yet.
void board_rtc_sync_from_rds_ct(const char *ct_iso, int16_t offset_minutes);

// Drain any deferred SNTP -> RTC writeback from a safe non-LWIP task context (e.g. UI/main loop).
void board_rtc_poll_pending_sync(void);

// Query detected RTC hardware and synchronization state.
void board_rtc_get_status(board_rtc_status_t *out);
const char *board_rtc_get_chip_name(void);

// Get current UTC HH:MM from ESP32 system clock. Returns false if clock is unset (< 2024).
bool board_rtc_get_clock_hm(uint8_t *out_hour, uint8_t *out_minute);
