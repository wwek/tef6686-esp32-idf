// Host-side unit tests for Layer 2 RTC codec, chip signature guards,
// PCF8563 / DS3231 / RX8010SJ auto-detection state machine, and RDS CT parser.
//
// Build & run:
//   cc -Wall -Wextra -Werror -O2 -Imain \
//      scripts/test_board_rtc.c main/board_rtc_codec.c -o /tmp/test_board_rtc && /tmp/test_board_rtc

#include "board_rtc_codec.h"
#include <stdio.h>
#include <string.h>

static int s_tests_passed = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

typedef struct {
    bool has_pcf;
    uint8_t pcf_regs[9];
    bool has_ds;
    uint8_t ds_regs[19];
    bool has_rx;
    uint8_t rx_regs[16];
    int read_calls;
} mock_i2c_bus_t;

static bool mock_bus_read(void *ctx, uint8_t addr_7bit, uint8_t reg, uint8_t *buf, size_t len)
{
    mock_i2c_bus_t *bus = (mock_i2c_bus_t *)ctx;
    bus->read_calls++;
    if (addr_7bit == BOARD_RTC_ADDR_PCF8563 && reg == 0x00U && len == 9U && bus->has_pcf) {
        memcpy(buf, bus->pcf_regs, 9U);
        return true;
    }
    if (addr_7bit == BOARD_RTC_ADDR_DS3231 && reg == 0x00U && len == 19U && bus->has_ds) {
        memcpy(buf, bus->ds_regs, 19U);
        return true;
    }
    if (addr_7bit == BOARD_RTC_ADDR_RX8010 && reg == 0x10U && len == 16U && bus->has_rx) {
        memcpy(buf, bus->rx_regs, 16U);
        return true;
    }
    return false;
}

static int test_bcd_and_calendar(void)
{
    uint8_t dec = 0;
    CHECK(board_rtc_bcd_to_dec(0x00U, &dec) && dec == 0U);
    CHECK(board_rtc_bcd_to_dec(0x59U, &dec) && dec == 59U);
    CHECK(board_rtc_bcd_to_dec(0x99U, &dec) && dec == 99U);
    CHECK(!board_rtc_bcd_to_dec(0x1AU, &dec));
    CHECK(!board_rtc_bcd_to_dec(0xF0U, &dec));
    CHECK(board_rtc_dec_to_bcd(0U) == 0x00U);
    CHECK(board_rtc_dec_to_bcd(26U) == 0x26U);
    CHECK(board_rtc_dec_to_bcd(59U) == 0x59U);

    CHECK(board_rtc_is_leap_year(2024U));
    CHECK(!board_rtc_is_leap_year(2025U));
    CHECK(board_rtc_is_leap_year(2028U));
    CHECK(board_rtc_is_leap_year(2000U));
    CHECK(!board_rtc_is_leap_year(2100U));

    CHECK(board_rtc_days_in_month(2024U, 2U) == 29U);
    CHECK(board_rtc_days_in_month(2025U, 2U) == 28U);
    CHECK(board_rtc_days_in_month(2026U, 4U) == 30U);
    CHECK(board_rtc_days_in_month(2026U, 12U) == 31U);
    CHECK(board_rtc_days_in_month(2026U, 13U) == 0U);

    // Known weekdays: 2024-02-29 Thu (4), 2026-01-01 Thu (4), 2026-04-19 Sun (0)
    CHECK(board_rtc_calc_weekday(2024U, 2U, 29U) == 4U);
    CHECK(board_rtc_calc_weekday(2026U, 1U, 1U) == 4U);
    CHECK(board_rtc_calc_weekday(2026U, 4U, 19U) == 0U);

    // Epoch roundtrip for 2024-02-29 23:59:59 UTC (1709251199)
    board_rtc_datetime_t dt = {
        .year = 2024U, .month = 2U, .day = 29U,
        .hour = 23U, .minute = 59U, .second = 59U, .weekday = 4U,
    };
    int64_t epoch = 0;
    CHECK(board_rtc_datetime_to_epoch(&dt, &epoch));
    CHECK(epoch == 1709251199LL);

    board_rtc_datetime_t back = {0};
    CHECK(board_rtc_epoch_to_datetime(epoch, &back));
    CHECK(back.year == 2024U && back.month == 2U && back.day == 29U);
    CHECK(back.hour == 23U && back.minute == 59U && back.second == 59U && back.weekday == 4U);

    // Next second rolls cleanly into 2024-03-01 00:00:00 (Fri = 5)
    CHECK(board_rtc_epoch_to_datetime(epoch + 1LL, &back));
    CHECK(back.year == 2024U && back.month == 3U && back.day == 1U);
    CHECK(back.hour == 0U && back.minute == 0U && back.second == 0U && back.weekday == 5U);

    // Pre-2024 epochs must be rejected as unset clock
    CHECK(!board_rtc_epoch_to_datetime(0LL, &back));
    CHECK(!board_rtc_epoch_to_datetime(1704067199LL, &back)); // 2023-12-31 23:59:59
    CHECK(board_rtc_epoch_to_datetime(1704067200LL, &back));  // 2024-01-01 00:00:00
    CHECK(back.year == 2024U && back.month == 1U && back.day == 1U);

    // Invalid calendar date (non-leap Feb 29) rejected
    board_rtc_datetime_t bad = {
        .year = 2025U, .month = 2U, .day = 29U,
        .hour = 12U, .minute = 0U, .second = 0U, .weekday = 0U,
    };
    CHECK(!board_rtc_datetime_valid(&bad));

    s_tests_passed++;
    return 0;
}

static int test_pcf8563_codec_and_guard(void)
{
    board_rtc_datetime_t dt = {
        .year = 2026U, .month = 7U, .day = 18U,
        .hour = 14U, .minute = 35U, .second = 42U,
        .weekday = board_rtc_calc_weekday(2026U, 7U, 18U),
    };
    uint8_t regs[9] = {0};
    CHECK(board_rtc_pcf8563_encode(&dt, regs));
    CHECK(board_rtc_pcf8563_match(regs));
    CHECK((regs[0] & 0x20U) == 0U); // STOP cleared
    CHECK((regs[2] & 0x80U) == 0U); // VL cleared
    CHECK((regs[7] & 0x80U) == 0U); // Century=0

    board_rtc_datetime_t dec = {0};
    bool valid = false;
    CHECK(board_rtc_pcf8563_decode(regs, &dec, &valid));
    CHECK(valid);
    CHECK(dec.year == 2026U && dec.month == 7U && dec.day == 18U);
    CHECK(dec.hour == 14U && dec.minute == 35U && dec.second == 42U);
    CHECK(dec.weekday == dt.weekday);

    // VL=1 (voltage-low flag) marks time invalid while still identifying chip
    uint8_t regs_vl[9];
    memcpy(regs_vl, regs, sizeof(regs));
    regs_vl[2] |= 0x80U;
    CHECK(board_rtc_pcf8563_match(regs_vl));
    CHECK(board_rtc_pcf8563_decode(regs_vl, &dec, &valid));
    CHECK(!valid);

    // STOP=1 marks time invalid
    uint8_t regs_stop[9];
    memcpy(regs_stop, regs, sizeof(regs));
    regs_stop[0] |= 0x20U;
    CHECK(board_rtc_pcf8563_match(regs_stop));
    CHECK(board_rtc_pcf8563_decode(regs_stop, &dec, &valid));
    CHECK(!valid);

    // Century=1 decodes as 1926 -> rejected as invalid (< 2024)
    uint8_t regs_cent[9];
    memcpy(regs_cent, regs, sizeof(regs));
    regs_cent[7] |= 0x80U;
    CHECK(board_rtc_pcf8563_decode(regs_cent, &dec, &valid));
    CHECK(!valid);

    // Signature guards reject all-0x00, all-0xFF, and arbitrary EEPROM bytes @ 0x51
    uint8_t zeros[9] = {0};
    uint8_t ones[9];
    memset(ones, 0xFF, sizeof(ones));
    uint8_t eeprom_garbage[9] = { 0x55, 0xAA, 0xDE, 0xAD, 0xBE, 0xEF, 0x01, 0x02, 0x03 };
    CHECK(!board_rtc_pcf8563_match(zeros));
    CHECK(!board_rtc_pcf8563_match(ones));
    CHECK(!board_rtc_pcf8563_match(eeprom_garbage));

    s_tests_passed++;
    return 0;
}

static int test_ds3231_codec_and_guard(void)
{
    board_rtc_datetime_t dt = {
        .year = 2026U, .month = 11U, .day = 5U,
        .hour = 21U, .minute = 8U, .second = 59U,
        .weekday = board_rtc_calc_weekday(2026U, 11U, 5U),
    };
    uint8_t regs[19] = {0};
    CHECK(board_rtc_ds3231_encode(&dt, regs));
    regs[0x0E] = 0x1CU; // Oscillator enabled (/EOSC=0)
    regs[0x0F] = 0x08U; // OSF=0, EN32kHz=1, reserved bits 6..4 = 0
    regs[0x11] = 25U;   // 25.50 C
    regs[0x12] = 0x80U; // Temp LSB low 6 bits = 0

    CHECK(board_rtc_ds3231_match(regs));
    board_rtc_datetime_t dec = {0};
    bool valid = false;
    CHECK(board_rtc_ds3231_decode(regs, &dec, &valid));
    CHECK(valid);
    CHECK(dec.year == 2026U && dec.month == 11U && dec.day == 5U);
    CHECK(dec.hour == 21U && dec.minute == 8U && dec.second == 59U);
    CHECK(dec.weekday == dt.weekday);

    // 12-hour mode decoding: 12:00 AM -> 00:00, 12:30 PM -> 12:30, 09:15 PM -> 21:15
    uint8_t regs_12h[19];
    memcpy(regs_12h, regs, sizeof(regs));
    regs_12h[0x02] = 0x40U | 0x12U; // 12 AM
    CHECK(board_rtc_ds3231_decode(regs_12h, &dec, &valid) && valid && dec.hour == 0U);
    regs_12h[0x02] = 0x40U | 0x20U | 0x12U; // 12 PM
    CHECK(board_rtc_ds3231_decode(regs_12h, &dec, &valid) && valid && dec.hour == 12U);
    regs_12h[0x02] = 0x40U | 0x20U | 0x09U; // 9 PM
    CHECK(board_rtc_ds3231_decode(regs_12h, &dec, &valid) && valid && dec.hour == 21U);

    // OSF=1 (oscillator stop flag) & /EOSC=1 invalidate time
    uint8_t regs_osf[19];
    memcpy(regs_osf, regs, sizeof(regs));
    regs_osf[0x0F] |= 0x80U;
    CHECK(board_rtc_ds3231_match(regs_osf));
    CHECK(board_rtc_ds3231_decode(regs_osf, &dec, &valid) && !valid);

    memcpy(regs_osf, regs, sizeof(regs));
    regs_osf[0x0E] |= 0x80U;
    CHECK(board_rtc_ds3231_decode(regs_osf, &dec, &valid) && !valid);

    // Reject MPU6050 / DS1307 masquerading at 0x68 (non-zero Temp LSB low bits, Status reserved bits,
    // or invalid hour register encoding).
    uint8_t fake_imu[19];
    memcpy(fake_imu, regs, sizeof(regs));
    fake_imu[0x12] = 0x05U; // Impossible on DS3231
    CHECK(!board_rtc_ds3231_match(fake_imu));

    memcpy(fake_imu, regs, sizeof(regs));
    fake_imu[0x0F] = 0x30U; // Reserved bits 5..4 set
    CHECK(!board_rtc_ds3231_match(fake_imu));

    // Valid 12-hour mode matches, invalid hour encodings must be rejected by match()
    memcpy(fake_imu, regs, sizeof(regs));
    fake_imu[0x02] = 0x40U | 0x20U | 0x09U; // 9 PM (valid 12h)
    CHECK(board_rtc_ds3231_match(fake_imu));

    memcpy(fake_imu, regs, sizeof(regs));
    fake_imu[0x02] = 0x80U; // bit7 must be 0
    CHECK(!board_rtc_ds3231_match(fake_imu));

    memcpy(fake_imu, regs, sizeof(regs));
    fake_imu[0x02] = 0x24U; // 24h mode hour=24 (out of range)
    CHECK(!board_rtc_ds3231_match(fake_imu));

    memcpy(fake_imu, regs, sizeof(regs));
    fake_imu[0x02] = 0x40U | 0x00U; // 12h mode hour=0 (out of range)
    CHECK(!board_rtc_ds3231_match(fake_imu));

    memcpy(fake_imu, regs, sizeof(regs));
    fake_imu[0x02] = 0x40U | 0x13U; // 12h mode hour=13 (out of range)
    CHECK(!board_rtc_ds3231_match(fake_imu));

    memcpy(fake_imu, regs, sizeof(regs));
    fake_imu[0x02] = 0x1AU; // Invalid BCD nibble
    CHECK(!board_rtc_ds3231_match(fake_imu));

    s_tests_passed++;
    return 0;
}

static int test_rx8010_codec_and_guard(void)
{
    board_rtc_datetime_t dt = {
        .year = 2026U, .month = 4U, .day = 19U,
        .hour = 9U, .minute = 4U, .second = 7U,
        .weekday = 0U, // Sunday -> 1-hot 0x01
    };
    uint8_t regs[16] = {0};
    CHECK(board_rtc_rx8010_encode(&dt, regs));
    CHECK(regs[3] == 0x01U);
    regs[0x0E] = 0x00U; // FLAG: VLF=0
    regs[0x0F] = 0x00U; // CTRL: STOP=0

    CHECK(board_rtc_rx8010_match(regs));
    board_rtc_datetime_t dec = {0};
    bool valid = false;
    CHECK(board_rtc_rx8010_decode(regs, &dec, &valid));
    CHECK(valid);
    CHECK(dec.year == 2026U && dec.month == 4U && dec.day == 19U);
    CHECK(dec.hour == 9U && dec.minute == 4U && dec.second == 7U && dec.weekday == 0U);

    // VLF=1 (voltage loss after backup battery pull): still matches RX8010SJ, time invalid
    uint8_t regs_vlf[16];
    memcpy(regs_vlf, regs, sizeof(regs));
    regs_vlf[0x0E] = 0x02U;
    CHECK(board_rtc_rx8010_match(regs_vlf));
    CHECK(board_rtc_rx8010_decode(regs_vlf, &dec, &valid));
    CHECK(!valid);

    // STOP=1 invalidates time
    uint8_t regs_stop[16];
    memcpy(regs_stop, regs, sizeof(regs));
    regs_stop[0x0F] = 0x40U;
    CHECK(board_rtc_rx8010_decode(regs_stop, &dec, &valid) && !valid);

    // Reserved zero bits violated -> reject (FLAG bit7/6/2/0, WEEK bit7, CTRL bits 2..0)
    uint8_t bad[16];
    memcpy(bad, regs, sizeof(regs));
    bad[0x0E] = 0x81U;
    CHECK(!board_rtc_rx8010_match(bad));

    memcpy(bad, regs, sizeof(regs));
    bad[0x0E] = 0x04U; // FLAG bit2 is hardwired 0
    CHECK(!board_rtc_rx8010_match(bad));

    memcpy(bad, regs, sizeof(regs));
    bad[0x03] |= 0x80U; // WEEK bit7 is hardwired 0
    CHECK(!board_rtc_rx8010_match(bad));

    memcpy(bad, regs, sizeof(regs));
    bad[0x0F] = 0x01U; // CTRL bits 2..0 are hardwired 0
    CHECK(!board_rtc_rx8010_match(bad));

    s_tests_passed++;
    return 0;
}

static int test_autodetect_priority_and_fallback(void)
{
    board_rtc_datetime_t dt = {
        .year = 2026U, .month = 5U, .day = 12U,
        .hour = 16U, .minute = 22U, .second = 10U,
        .weekday = board_rtc_calc_weekday(2026U, 5U, 12U),
    };

    mock_i2c_bus_t bus;
    memset(&bus, 0, sizeof(bus));
    CHECK(board_rtc_pcf8563_encode(&dt, bus.pcf_regs));
    CHECK(board_rtc_ds3231_encode(&dt, bus.ds_regs));
    bus.ds_regs[0x0E] = 0x1CU;
    bus.ds_regs[0x0F] = 0x08U;
    bus.ds_regs[0x12] = 0x40U;
    CHECK(board_rtc_rx8010_encode(&dt, bus.rx_regs));

    board_rtc_io_t io = { .ctx = &bus, .read_regs = mock_bus_read };
    board_rtc_probe_result_t res;

    // 1) All 3 present -> priority selects PCF8563 (0x51) first
    bus.has_pcf = bus.has_ds = bus.has_rx = true;
    CHECK(board_rtc_probe_with_io(&io, &res));
    CHECK(res.chip == BOARD_RTC_CHIP_PCF8563 && res.i2c_addr == 0x51U && res.time_valid);
    CHECK(strcmp(board_rtc_chip_name(res.chip), "PCF8563") == 0);

    // 2) 0x51 responds with EEPROM garbage -> skips to DS3231 (0x68)
    memset(bus.pcf_regs, 0xA5, sizeof(bus.pcf_regs));
    CHECK(board_rtc_probe_with_io(&io, &res));
    CHECK(res.chip == BOARD_RTC_CHIP_DS3231 && res.i2c_addr == 0x68U && res.time_valid);
    CHECK(strcmp(board_rtc_chip_name(res.chip), "DS3231") == 0);

    // 3) 0x51 absent, 0x68 responds with IMU garbage -> selects DP-666 RX8010SJ (0x32)
    bus.has_pcf = false;
    bus.ds_regs[0x12] = 0x07U; // Invalid DS3231 Temp LSB
    CHECK(board_rtc_probe_with_io(&io, &res));
    CHECK(res.chip == BOARD_RTC_CHIP_RX8010 && res.i2c_addr == 0x32U && res.time_valid);
    CHECK(strcmp(board_rtc_chip_name(res.chip), "RX8010SJ") == 0);
    CHECK(res.dt.hour == 16U && res.dt.minute == 22U);

    // 4) No RTC populated -> graceful None fallback
    bus.has_pcf = bus.has_ds = bus.has_rx = false;
    CHECK(!board_rtc_probe_with_io(&io, &res));
    CHECK(res.chip == BOARD_RTC_CHIP_NONE && res.i2c_addr == 0U && !res.time_valid);
    CHECK(strcmp(board_rtc_chip_name(res.chip), "None") == 0);

    s_tests_passed++;
    return 0;
}

static int test_rds_ct_iso_parser(void)
{
    int64_t epoch = 0;
    CHECK(board_rtc_parse_iso_ct("2026-06-15T08:45:00", 480, &epoch));
    board_rtc_datetime_t dt = {0};
    CHECK(board_rtc_epoch_to_datetime(epoch, &dt));
    CHECK(dt.year == 2026U && dt.month == 6U && dt.day == 15U);
    CHECK(dt.hour == 8U && dt.minute == 45U && dt.second == 0U);

    // Invalid inputs must be rejected
    CHECK(!board_rtc_parse_iso_ct("1970-01-01T00:00:00", 0, &epoch));
    CHECK(!board_rtc_parse_iso_ct("2025-02-29T12:00:00", 0, &epoch));
    CHECK(!board_rtc_parse_iso_ct("2026-06-15T08:45:00", 1200, &epoch));
    CHECK(!board_rtc_parse_iso_ct("not-a-timestamp", 0, &epoch));
    CHECK(!board_rtc_parse_iso_ct(NULL, 0, &epoch));

    s_tests_passed++;
    return 0;
}

static int test_write_policy_throttle_and_backoff(void)
{
    const uint32_t throttle_ms = 60000U;
    const uint32_t max_errors = 5U;
    const uint32_t backoff_ms = 300000U;

    board_rtc_write_policy_t pol;
    memset(&pol, 0, sizeof(pol));

    // 1) Initial RDS-CT write is allowed.
    CHECK(board_rtc_write_policy_check(&pol, BOARD_RTC_SYNC_SOURCE_RDS_CT, 1000U,
                                       throttle_ms, max_errors) == BOARD_RTC_WRITE_ALLOW);
    board_rtc_write_policy_record_success(&pol, BOARD_RTC_SYNC_SOURCE_RDS_CT, 1000U);
    CHECK(pol.has_written_rtc && !pol.has_sntp_written_rtc);

    // 2) Subsequent RDS-CT within 60 s is throttled.
    CHECK(board_rtc_write_policy_check(&pol, BOARD_RTC_SYNC_SOURCE_RDS_CT, 10000U,
                                       throttle_ms, max_errors) == BOARD_RTC_WRITE_THROTTLED);

    // 3) First authoritative SNTP write within 60 s MUST bypass the RDS-CT throttle.
    CHECK(board_rtc_write_policy_check(&pol, BOARD_RTC_SYNC_SOURCE_SNTP, 12000U,
                                       throttle_ms, max_errors) == BOARD_RTC_WRITE_ALLOW);

    // 4) If that first SNTP write fails transiently, retry still bypasses throttle.
    board_rtc_write_policy_record_failure(&pol, 12000U, max_errors, backoff_ms);
    CHECK(!pol.has_sntp_written_rtc && pol.consecutive_errors == 1U);
    CHECK(board_rtc_write_policy_check(&pol, BOARD_RTC_SYNC_SOURCE_SNTP, 15000U,
                                       throttle_ms, max_errors) == BOARD_RTC_WRITE_ALLOW);

    // 5) Once first SNTP write succeeds, consecutive_errors resets and 60 s throttle applies.
    board_rtc_write_policy_record_success(&pol, BOARD_RTC_SYNC_SOURCE_SNTP, 15000U);
    CHECK(pol.has_sntp_written_rtc && pol.consecutive_errors == 0U);
    CHECK(board_rtc_write_policy_check(&pol, BOARD_RTC_SYNC_SOURCE_SNTP, 30000U,
                                       throttle_ms, max_errors) == BOARD_RTC_WRITE_THROTTLED);
    CHECK(board_rtc_write_policy_check(&pol, BOARD_RTC_SYNC_SOURCE_SNTP, 75000U,
                                       throttle_ms, max_errors) == BOARD_RTC_WRITE_ALLOW);

    // 6) 32-bit tick wraparound safety across 0xFFFFFFFF -> 0x00000000.
    board_rtc_write_policy_record_success(&pol, BOARD_RTC_SYNC_SOURCE_SNTP, 0xFFFFF000U);
    CHECK(board_rtc_write_policy_check(&pol, BOARD_RTC_SYNC_SOURCE_SNTP, 0x00001000U,
                                       throttle_ms, max_errors) == BOARD_RTC_WRITE_THROTTLED);
    CHECK(board_rtc_write_policy_check(&pol, BOARD_RTC_SYNC_SOURCE_SNTP, 0x0000E000U,
                                       throttle_ms, max_errors) == BOARD_RTC_WRITE_ALLOW);

    // 7) 5 consecutive failures trigger backoff even for SNTP, then recover after backoff window.
    memset(&pol, 0, sizeof(pol));
    for (uint32_t i = 0; i < max_errors; i++) {
        board_rtc_write_policy_record_failure(&pol, 0xFFFFF000U + i * 100U, max_errors, backoff_ms);
    }
    CHECK(pol.consecutive_errors == max_errors);
    CHECK(board_rtc_write_policy_check(&pol, BOARD_RTC_SYNC_SOURCE_SNTP, 0x00010000U,
                                       throttle_ms, max_errors) == BOARD_RTC_WRITE_BACKOFF);
    CHECK(board_rtc_write_policy_check(&pol, BOARD_RTC_SYNC_SOURCE_SNTP,
                                       0xFFFFF000U + (max_errors - 1U) * 100U + backoff_ms,
                                       throttle_ms, max_errors) == BOARD_RTC_WRITE_ALLOW);

    s_tests_passed++;
    return 0;
}

int main(void)
{
    if (test_bcd_and_calendar() != 0) return 1;
    if (test_pcf8563_codec_and_guard() != 0) return 1;
    if (test_ds3231_codec_and_guard() != 0) return 1;
    if (test_rx8010_codec_and_guard() != 0) return 1;
    if (test_autodetect_priority_and_fallback() != 0) return 1;
    if (test_rds_ct_iso_parser() != 0) return 1;
    if (test_write_policy_throttle_and_backoff() != 0) return 1;

    printf("Board RTC codec & auto-detect unit tests: %d passed, 0 failed\n", s_tests_passed);
    return 0;
}
