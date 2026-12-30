// Pure-C RTC chip register codec, signature matcher, calendar/epoch conversion,
// and I2C auto-detection core. Host-compilable with zero ESP-IDF dependencies.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BOARD_RTC_MIN_VALID_YEAR    2024U
#define BOARD_RTC_MAX_VALID_YEAR    2099U

#define BOARD_RTC_ADDR_PCF8563      0x51U
#define BOARD_RTC_ADDR_DS3231       0x68U
#define BOARD_RTC_ADDR_RX8010       0x32U

typedef enum {
    BOARD_RTC_CHIP_NONE = 0,
    BOARD_RTC_CHIP_PCF8563,   // PCF8563 / BM8563 @ 0x51
    BOARD_RTC_CHIP_DS3231,    // DS3231 / DS3231M @ 0x68
    BOARD_RTC_CHIP_RX8010,    // Epson RX8010SJ @ 0x32 (DP-666 onboard RTC)
} board_rtc_chip_t;

// Broken-down UTC date/time structure.
typedef struct {
    uint16_t year;    // 2024..2099
    uint8_t month;    // 1..12
    uint8_t day;      // 1..31
    uint8_t hour;     // 0..23
    uint8_t minute;   // 0..59
    uint8_t second;   // 0..59
    uint8_t weekday;  // 0=Sunday .. 6=Saturday
} board_rtc_datetime_t;

typedef struct {
    void *ctx;
    bool (*read_regs)(void *ctx, uint8_t addr_7bit, uint8_t reg, uint8_t *buf, size_t len);
} board_rtc_io_t;

typedef struct {
    board_rtc_chip_t chip;
    uint8_t i2c_addr;
    bool time_valid;
    board_rtc_datetime_t dt;
} board_rtc_probe_result_t;

// Chip metadata helpers
const char *board_rtc_chip_name(board_rtc_chip_t chip);
uint8_t board_rtc_chip_i2c_addr(board_rtc_chip_t chip);

// BCD & calendar utilities
bool board_rtc_bcd_to_dec(uint8_t bcd, uint8_t *out_dec);
uint8_t board_rtc_dec_to_bcd(uint8_t dec);
bool board_rtc_is_leap_year(uint16_t year);
uint8_t board_rtc_days_in_month(uint16_t year, uint8_t month);
uint8_t board_rtc_calc_weekday(uint16_t year, uint8_t month, uint8_t day);
bool board_rtc_datetime_valid(const board_rtc_datetime_t *dt);
bool board_rtc_datetime_to_epoch(const board_rtc_datetime_t *dt, int64_t *out_epoch);
bool board_rtc_epoch_to_datetime(int64_t epoch, board_rtc_datetime_t *out_dt);

// PCF8563 / BM8563 @ 0x51 (registers 0x00..0x08, 9 bytes)
bool board_rtc_pcf8563_match(const uint8_t regs[9]);
bool board_rtc_pcf8563_decode(const uint8_t regs[9], board_rtc_datetime_t *out_dt, bool *out_valid);
bool board_rtc_pcf8563_encode(const board_rtc_datetime_t *dt, uint8_t out_regs[9]);

// DS3231 @ 0x68 (registers 0x00..0x12, 19 bytes; time write 0x00..0x06, 7 bytes)
bool board_rtc_ds3231_match(const uint8_t regs[19]);
bool board_rtc_ds3231_decode(const uint8_t regs[19], board_rtc_datetime_t *out_dt, bool *out_valid);
bool board_rtc_ds3231_encode(const board_rtc_datetime_t *dt, uint8_t out_time[7]);

// Epson RX8010SJ @ 0x32 (registers 0x10..0x1F, 16 bytes; time write 0x10..0x16, 7 bytes)
bool board_rtc_rx8010_match(const uint8_t regs[16]);
bool board_rtc_rx8010_decode(const uint8_t regs[16], board_rtc_datetime_t *out_dt, bool *out_valid);
bool board_rtc_rx8010_encode(const board_rtc_datetime_t *dt, uint8_t out_time[7]);

// Auto-probe priority: PCF8563 (0x51) -> DS3231 (0x68) -> RX8010SJ (0x32).
bool board_rtc_probe_with_io(const board_rtc_io_t *io, board_rtc_probe_result_t *out);

// Parse RDS CT ISO-8601 UTC timestamp ("YYYY-MM-DDTHH:MM:SS") to UTC epoch.
bool board_rtc_parse_iso_ct(const char *ct, int16_t offset_minutes, int64_t *out_utc_epoch);
