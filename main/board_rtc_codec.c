#include "board_rtc_codec.h"

#include <string.h>

static bool is_uniform_bytes(const uint8_t *buf, size_t len, uint8_t val)
{
    for (size_t i = 0; i < len; i++) {
        if (buf[i] != val) {
            return false;
        }
    }
    return true;
}

const char *board_rtc_chip_name(board_rtc_chip_t chip)
{
    switch (chip) {
    case BOARD_RTC_CHIP_PCF8563: return "PCF8563";
    case BOARD_RTC_CHIP_DS3231:  return "DS3231";
    case BOARD_RTC_CHIP_RX8010:  return "RX8010SJ";
    case BOARD_RTC_CHIP_NONE:
    default:                     return "None";
    }
}

uint8_t board_rtc_chip_i2c_addr(board_rtc_chip_t chip)
{
    switch (chip) {
    case BOARD_RTC_CHIP_PCF8563: return BOARD_RTC_ADDR_PCF8563;
    case BOARD_RTC_CHIP_DS3231:  return BOARD_RTC_ADDR_DS3231;
    case BOARD_RTC_CHIP_RX8010:  return BOARD_RTC_ADDR_RX8010;
    case BOARD_RTC_CHIP_NONE:
    default:                     return 0U;
    }
}

bool board_rtc_bcd_to_dec(uint8_t bcd, uint8_t *out_dec)
{
    if (out_dec == NULL) {
        return false;
    }
    uint8_t hi = (uint8_t)((bcd >> 4) & 0x0FU);
    uint8_t lo = (uint8_t)(bcd & 0x0FU);
    if (hi > 9U || lo > 9U) {
        return false;
    }
    *out_dec = (uint8_t)(hi * 10U + lo);
    return true;
}

uint8_t board_rtc_dec_to_bcd(uint8_t dec)
{
    if (dec > 99U) {
        dec = 99U;
    }
    return (uint8_t)(((dec / 10U) << 4) | (dec % 10U));
}

bool board_rtc_is_leap_year(uint16_t year)
{
    return ((year % 4U) == 0U && (year % 100U) != 0U) || ((year % 400U) == 0U);
}

uint8_t board_rtc_days_in_month(uint16_t year, uint8_t month)
{
    static const uint8_t k_days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (month < 1U || month > 12U) {
        return 0U;
    }
    if (month == 2U && board_rtc_is_leap_year(year)) {
        return 29U;
    }
    return k_days[month - 1U];
}

// Civil days since 1970-01-01 using Howard Hinnant's proleptic Gregorian algorithm.
static int64_t days_from_civil(int64_t y, unsigned m, unsigned d)
{
    y -= (m <= 2U) ? 1 : 0;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153U * (m + (m > 2U ? (unsigned)-3 : 9U)) + 2U) / 5U + d - 1U;
    const unsigned doe = yoe * 365U + yoe / 4U - yoe / 100U + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

static void civil_from_days(int64_t z, uint16_t *out_y, uint8_t *out_m, uint8_t *out_d)
{
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
    int64_t y = (int64_t)yoe + era * 400;
    const unsigned doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
    const unsigned mp = (5U * doy + 2U) / 153U;
    const unsigned d = doy - (153U * mp + 2U) / 5U + 1U;
    const unsigned m = mp + (mp < 10U ? 3U : (unsigned)-9);
    y += (m <= 2U) ? 1 : 0;
    *out_y = (uint16_t)y;
    *out_m = (uint8_t)m;
    *out_d = (uint8_t)d;
}

uint8_t board_rtc_calc_weekday(uint16_t year, uint8_t month, uint8_t day)
{
    // 1970-01-01 was Thursday (weekday = 4, where 0=Sun..6=Sat).
    int64_t days = days_from_civil((int64_t)year, month, day);
    int64_t w = (days + 4) % 7;
    if (w < 0) {
        w += 7;
    }
    return (uint8_t)w;
}

bool board_rtc_datetime_valid(const board_rtc_datetime_t *dt)
{
    if (dt == NULL) {
        return false;
    }
    if (dt->year < BOARD_RTC_MIN_VALID_YEAR || dt->year > BOARD_RTC_MAX_VALID_YEAR) {
        return false;
    }
    if (dt->month < 1U || dt->month > 12U) {
        return false;
    }
    uint8_t max_day = board_rtc_days_in_month(dt->year, dt->month);
    if (dt->day < 1U || dt->day > max_day) {
        return false;
    }
    if (dt->hour > 23U || dt->minute > 59U || dt->second > 59U || dt->weekday > 6U) {
        return false;
    }
    return true;
}

bool board_rtc_datetime_to_epoch(const board_rtc_datetime_t *dt, int64_t *out_epoch)
{
    if (out_epoch == NULL || !board_rtc_datetime_valid(dt)) {
        return false;
    }
    int64_t days = days_from_civil((int64_t)dt->year, dt->month, dt->day);
    *out_epoch = days * 86400LL +
                 (int64_t)dt->hour * 3600LL +
                 (int64_t)dt->minute * 60LL +
                 (int64_t)dt->second;
    return true;
}

bool board_rtc_epoch_to_datetime(int64_t epoch, board_rtc_datetime_t *out_dt)
{
    if (out_dt == NULL || epoch < 0) {
        return false;
    }
    int64_t days = epoch / 86400LL;
    int64_t rem = epoch % 86400LL;
    uint16_t y = 0;
    uint8_t m = 0;
    uint8_t d = 0;
    civil_from_days(days, &y, &m, &d);

    board_rtc_datetime_t dt = {
        .year = y,
        .month = m,
        .day = d,
        .hour = (uint8_t)(rem / 3600LL),
        .minute = (uint8_t)((rem % 3600LL) / 60LL),
        .second = (uint8_t)(rem % 60LL),
        .weekday = board_rtc_calc_weekday(y, m, d),
    };
    if (!board_rtc_datetime_valid(&dt)) {
        return false;
    }
    *out_dt = dt;
    return true;
}

// ---- PCF8563 / BM8563 @ 0x51 ----------------------------------------------
// Registers 0x00..0x08:
//   0x00 Control_status_1: TEST1(7) 0(6) STOP(5) 0(4) TESTC(3) 0(2) 0(1) 0(0)
//   0x01 Control_status_2: 0(7) 0(6) 0(5) TI_TP(4) AF(3) TF(2) AIE(1) TIE(0)
//   0x02 VL_seconds:       VL(7) SEC(6..0)
//   0x03 Minutes:          x(7) MIN(6..0)
//   0x04 Hours:            x(7..6) HOUR(5..0)
//   0x05 Days:             x(7..6) DAY(5..0)
//   0x06 Weekdays:         x(7..3) WDAY(2..0)
//   0x07 Century_months:   C(7) x(6..5) MONTH(4..0)
//   0x08 Years:            YEAR(7..0)

bool board_rtc_pcf8563_match(const uint8_t regs[9])
{
    if (regs == NULL) {
        return false;
    }
    if (is_uniform_bytes(regs, 9U, 0x00U) || is_uniform_bytes(regs, 9U, 0xFFU)) {
        return false;
    }
    // Control_status_1 reserved zero bits (6, 4, 2, 1, 0) & Control_status_2 bits (7, 6, 5).
    if ((regs[0] & 0x57U) != 0U || (regs[1] & 0xE0U) != 0U) {
        return false;
    }
    // Reject test modes that indicate an unrelated device (e.g. 0x51 EEPROM data).
    if ((regs[0] & 0x88U) != 0U) {
        return false;
    }
    // Time registers must decode to plausible BCD ranges.
    // Note: Per PCF8563 datasheet, time registers are undefined after power-on reset (VL=1)
    // and may theoretically contain non-BCD nibbles; requiring valid BCD here is an intentional
    // conservative trade-off to avoid misidentifying an I2C EEPROM at 0x51.
    uint8_t sec = 0, min = 0, hr = 0, day = 0, mon = 0, yr = 0;
    if (!board_rtc_bcd_to_dec((uint8_t)(regs[2] & 0x7FU), &sec) || sec > 59U) return false;
    if (!board_rtc_bcd_to_dec((uint8_t)(regs[3] & 0x7FU), &min) || min > 59U) return false;
    if (!board_rtc_bcd_to_dec((uint8_t)(regs[4] & 0x3FU), &hr)  || hr > 23U)  return false;
    if (!board_rtc_bcd_to_dec((uint8_t)(regs[5] & 0x3FU), &day) || day < 1U || day > 31U) return false;
    if (!board_rtc_bcd_to_dec((uint8_t)(regs[7] & 0x1FU), &mon) || mon < 1U || mon > 12U) return false;
    if (!board_rtc_bcd_to_dec(regs[8], &yr)) return false;
    return true;
}

bool board_rtc_pcf8563_decode(const uint8_t regs[9], board_rtc_datetime_t *out_dt, bool *out_valid)
{
    if (regs == NULL || out_dt == NULL || out_valid == NULL) {
        return false;
    }
    memset(out_dt, 0, sizeof(*out_dt));
    *out_valid = false;

    uint8_t sec = 0, min = 0, hr = 0, day = 0, mon = 0, yr = 0;
    if (!board_rtc_bcd_to_dec((uint8_t)(regs[2] & 0x7FU), &sec) ||
        !board_rtc_bcd_to_dec((uint8_t)(regs[3] & 0x7FU), &min) ||
        !board_rtc_bcd_to_dec((uint8_t)(regs[4] & 0x3FU), &hr)  ||
        !board_rtc_bcd_to_dec((uint8_t)(regs[5] & 0x3FU), &day) ||
        !board_rtc_bcd_to_dec((uint8_t)(regs[7] & 0x1FU), &mon) ||
        !board_rtc_bcd_to_dec(regs[8], &yr)) {
        return false;
    }

    bool stopped = (regs[0] & 0x20U) != 0U;
    bool vl = (regs[2] & 0x80U) != 0U;
    bool century = (regs[7] & 0x80U) != 0U;

    out_dt->year = (uint16_t)((century ? 1900U : 2000U) + yr);
    out_dt->month = mon;
    out_dt->day = day;
    out_dt->hour = hr;
    out_dt->minute = min;
    out_dt->second = sec;
    out_dt->weekday = (uint8_t)(regs[6] & 0x07U);
    if (out_dt->weekday > 6U) {
        out_dt->weekday = board_rtc_calc_weekday(out_dt->year, out_dt->month, out_dt->day);
    }

    *out_valid = (!stopped && !vl && board_rtc_datetime_valid(out_dt));
    return true;
}

bool board_rtc_pcf8563_encode(const board_rtc_datetime_t *dt, uint8_t out_regs[9])
{
    if (out_regs == NULL || !board_rtc_datetime_valid(dt)) {
        return false;
    }
    uint8_t yr = (uint8_t)(dt->year - 2000U);
    out_regs[0] = 0x00U; // Clear STOP and test bits
    out_regs[1] = 0x00U; // Clear alarm/timer flags
    out_regs[2] = (uint8_t)(board_rtc_dec_to_bcd(dt->second) & 0x7FU); // Clear VL=0
    out_regs[3] = board_rtc_dec_to_bcd(dt->minute);
    out_regs[4] = board_rtc_dec_to_bcd(dt->hour);
    out_regs[5] = board_rtc_dec_to_bcd(dt->day);
    out_regs[6] = (uint8_t)(board_rtc_calc_weekday(dt->year, dt->month, dt->day) & 0x07U);
    out_regs[7] = (uint8_t)(board_rtc_dec_to_bcd(dt->month) & 0x1FU);  // Clear C=0 (2000..2099)
    out_regs[8] = board_rtc_dec_to_bcd(yr);
    return true;
}

// ---- DS3231 @ 0x68 --------------------------------------------------------
// Registers 0x00..0x12 (19 bytes):
//   0x00 Seconds (bit7=0), 0x01 Minutes (bit7=0), 0x02 Hours (bit6=12/24h),
//   0x03 Day (1..7), 0x04 Date (1..31), 0x05 Century(7) + Month(4..0), 0x06 Year (0..99)
//   0x0E Control: /EOSC(7) ...
//   0x0F Status:  OSF(7) 0(6) 0(5) 0(4) EN32kHz(3) BSY(2) A2F(1) A1F(0)
//   0x11 Temp MSB, 0x12 Temp LSB: bits 5..0 are always 0 on DS3231.

static bool ds3231_decode_hour(uint8_t reg, uint8_t *out_hour)
{
    if ((reg & 0x80U) != 0U) {
        return false;
    }
    uint8_t hr = 0;
    if ((reg & 0x40U) != 0U) {
        // 12-hour mode: bit 5 = PM, bits 4..0 = 1..12 BCD
        if (!board_rtc_bcd_to_dec((uint8_t)(reg & 0x1FU), &hr) || hr < 1U || hr > 12U) {
            return false;
        }
        bool pm = (reg & 0x20U) != 0U;
        if (hr == 12U) {
            hr = pm ? 12U : 0U;
        } else if (pm) {
            hr = (uint8_t)(hr + 12U);
        }
    } else {
        // 24-hour mode: bits 5..0 = 0..23 BCD
        if (!board_rtc_bcd_to_dec((uint8_t)(reg & 0x3FU), &hr) || hr > 23U) {
            return false;
        }
    }
    if (out_hour != NULL) {
        *out_hour = hr;
    }
    return true;
}

bool board_rtc_ds3231_match(const uint8_t regs[19])
{
    if (regs == NULL) {
        return false;
    }
    if (is_uniform_bytes(regs, 19U, 0x00U) || is_uniform_bytes(regs, 19U, 0xFFU)) {
        return false;
    }
    if ((regs[0x00] & 0x80U) != 0U || (regs[0x01] & 0x80U) != 0U) {
        return false;
    }
    if ((regs[0x03] & 0xF8U) != 0U || (regs[0x04] & 0xC0U) != 0U || (regs[0x05] & 0x60U) != 0U) {
        return false;
    }
    // Status reserved zero bits (6..4) and Temp LSB zero bits (5..0) separate DS3231 from DS1307/MPU6050.
    if ((regs[0x0F] & 0x70U) != 0U || (regs[0x12] & 0x3FU) != 0U) {
        return false;
    }
    uint8_t sec = 0, min = 0, day = 0, mon = 0, yr = 0;
    if (!board_rtc_bcd_to_dec(regs[0x00], &sec) || sec > 59U) return false;
    if (!board_rtc_bcd_to_dec(regs[0x01], &min) || min > 59U) return false;
    if (!ds3231_decode_hour(regs[0x02], NULL)) return false;
    if (!board_rtc_bcd_to_dec(regs[0x04], &day) || day < 1U || day > 31U) return false;
    if (!board_rtc_bcd_to_dec((uint8_t)(regs[0x05] & 0x1FU), &mon) || mon < 1U || mon > 12U) return false;
    if (!board_rtc_bcd_to_dec(regs[0x06], &yr)) return false;
    return true;
}

bool board_rtc_ds3231_decode(const uint8_t regs[19], board_rtc_datetime_t *out_dt, bool *out_valid)
{
    if (regs == NULL || out_dt == NULL || out_valid == NULL) {
        return false;
    }
    memset(out_dt, 0, sizeof(*out_dt));
    *out_valid = false;

    uint8_t sec = 0, min = 0, hr = 0, day = 0, mon = 0, yr = 0;
    if (!board_rtc_bcd_to_dec((uint8_t)(regs[0x00] & 0x7FU), &sec) ||
        !board_rtc_bcd_to_dec((uint8_t)(regs[0x01] & 0x7FU), &min) ||
        !ds3231_decode_hour(regs[0x02], &hr) ||
        !board_rtc_bcd_to_dec((uint8_t)(regs[0x04] & 0x3FU), &day) ||
        !board_rtc_bcd_to_dec((uint8_t)(regs[0x05] & 0x1FU), &mon) ||
        !board_rtc_bcd_to_dec(regs[0x06], &yr)) {
        return false;
    }

    bool osc_disabled = (regs[0x0E] & 0x80U) != 0U;
    bool osf = (regs[0x0F] & 0x80U) != 0U;
    bool century = (regs[0x05] & 0x80U) != 0U;

    out_dt->year = (uint16_t)((century ? 2100U : 2000U) + yr);
    out_dt->month = mon;
    out_dt->day = day;
    out_dt->hour = hr;
    out_dt->minute = min;
    out_dt->second = sec;
    uint8_t raw_wday = (uint8_t)(regs[0x03] & 0x07U);
    out_dt->weekday = (raw_wday >= 1U && raw_wday <= 7U)
                      ? (uint8_t)(raw_wday - 1U)
                      : board_rtc_calc_weekday(out_dt->year, out_dt->month, out_dt->day);

    *out_valid = (!osc_disabled && !osf && board_rtc_datetime_valid(out_dt));
    return true;
}

bool board_rtc_ds3231_encode(const board_rtc_datetime_t *dt, uint8_t out_time[7])
{
    if (out_time == NULL || !board_rtc_datetime_valid(dt)) {
        return false;
    }
    uint8_t yr = (uint8_t)(dt->year - 2000U);
    uint8_t wday = board_rtc_calc_weekday(dt->year, dt->month, dt->day);
    out_time[0] = board_rtc_dec_to_bcd(dt->second);
    out_time[1] = board_rtc_dec_to_bcd(dt->minute);
    out_time[2] = (uint8_t)(board_rtc_dec_to_bcd(dt->hour) & 0x3FU); // 24-hour mode
    out_time[3] = (uint8_t)(wday + 1U); // DS3231 day-of-week: 1..7
    out_time[4] = board_rtc_dec_to_bcd(dt->day);
    out_time[5] = (uint8_t)(board_rtc_dec_to_bcd(dt->month) & 0x1FU); // Century=0 (2000..2099)
    out_time[6] = board_rtc_dec_to_bcd(yr);
    return true;
}

// ---- Epson RX8010SJ @ 0x32 ------------------------------------------------
// Registers 0x10..0x1F (16 bytes):
//   0x10 SEC (bit7=0), 0x11 MIN (bit7=0), 0x12 HOUR (bits7..6=0),
//   0x13 WEEK (1-hot bit0..bit6), 0x14 DAY (bits7..6=0), 0x15 MONTH (bits7..5=0), 0x16 YEAR
//   0x1E FLAG: 0(7) 0(6) UF(5) TF(4) AF(3) 0(2) VLF(1) 0(0)
//   0x1F CTRL: TEST(7) STOP(6) UIE(5) TIE(4) AIE(3) 0(2) 0(1) 0(0)

bool board_rtc_rx8010_match(const uint8_t regs[16])
{
    if (regs == NULL) {
        return false;
    }
    if (is_uniform_bytes(regs, 16U, 0x00U) || is_uniform_bytes(regs, 16U, 0xFFU)) {
        return false;
    }
    // Verify hardwired zero bits across time registers, WEEK (0x13 bit7),
    // FLAG (0x1E bits 7,6,2,0), and CTRL (0x1F bits 2..0).
    if ((regs[0x00] & 0x80U) != 0U ||
        (regs[0x01] & 0x80U) != 0U ||
        (regs[0x02] & 0xC0U) != 0U ||
        (regs[0x03] & 0x80U) != 0U ||
        (regs[0x04] & 0xC0U) != 0U ||
        (regs[0x05] & 0xE0U) != 0U ||
        (regs[0x0E] & 0xC5U) != 0U ||
        (regs[0x0F] & 0x07U) != 0U) {
        return false;
    }
    // When VLF=0 (valid voltage), verify BCD ranges; when VLF=1 (fresh backup battery),
    // RX8010SJ registers are undefined until first write, so zero-bit fingerprint suffices.
    bool vlf = (regs[0x0E] & 0x02U) != 0U;
    if (!vlf) {
        uint8_t sec = 0, min = 0, hr = 0, day = 0, mon = 0, yr = 0;
        if (!board_rtc_bcd_to_dec(regs[0x00], &sec) || sec > 59U) return false;
        if (!board_rtc_bcd_to_dec(regs[0x01], &min) || min > 59U) return false;
        if (!board_rtc_bcd_to_dec(regs[0x02], &hr)  || hr > 23U)  return false;
        if (!board_rtc_bcd_to_dec(regs[0x04], &day) || day < 1U || day > 31U) return false;
        if (!board_rtc_bcd_to_dec(regs[0x05], &mon) || mon < 1U || mon > 12U) return false;
        if (!board_rtc_bcd_to_dec(regs[0x06], &yr)) return false;
    }
    return true;
}

bool board_rtc_rx8010_decode(const uint8_t regs[16], board_rtc_datetime_t *out_dt, bool *out_valid)
{
    if (regs == NULL || out_dt == NULL || out_valid == NULL) {
        return false;
    }
    memset(out_dt, 0, sizeof(*out_dt));
    *out_valid = false;

    bool vlf = (regs[0x0E] & 0x02U) != 0U;
    bool stop = (regs[0x0F] & 0x40U) != 0U;

    uint8_t sec = 0, min = 0, hr = 0, day = 0, mon = 0, yr = 0;
    if (!board_rtc_bcd_to_dec((uint8_t)(regs[0x00] & 0x7FU), &sec) ||
        !board_rtc_bcd_to_dec((uint8_t)(regs[0x01] & 0x7FU), &min) ||
        !board_rtc_bcd_to_dec((uint8_t)(regs[0x02] & 0x3FU), &hr)  ||
        !board_rtc_bcd_to_dec((uint8_t)(regs[0x04] & 0x3FU), &day) ||
        !board_rtc_bcd_to_dec((uint8_t)(regs[0x05] & 0x1FU), &mon) ||
        !board_rtc_bcd_to_dec(regs[0x06], &yr)) {
        // When VLF is set, registers may hold power-on garbage; chip is still present, time invalid.
        return vlf;
    }

    uint8_t wday = 0;
    uint8_t wmask = (uint8_t)(regs[0x03] & 0x7FU);
    bool found_wday = false;
    for (uint8_t i = 0; i < 7U; i++) {
        if ((wmask & (1U << i)) != 0U) {
            wday = i;
            found_wday = true;
            break;
        }
    }

    out_dt->year = (uint16_t)(2000U + yr);
    out_dt->month = mon;
    out_dt->day = day;
    out_dt->hour = hr;
    out_dt->minute = min;
    out_dt->second = sec;
    out_dt->weekday = found_wday ? wday : board_rtc_calc_weekday(out_dt->year, out_dt->month, out_dt->day);

    *out_valid = (!vlf && !stop && board_rtc_datetime_valid(out_dt));
    return true;
}

bool board_rtc_rx8010_encode(const board_rtc_datetime_t *dt, uint8_t out_time[7])
{
    if (out_time == NULL || !board_rtc_datetime_valid(dt)) {
        return false;
    }
    uint8_t yr = (uint8_t)(dt->year - 2000U);
    uint8_t wday = board_rtc_calc_weekday(dt->year, dt->month, dt->day);
    out_time[0] = board_rtc_dec_to_bcd(dt->second);
    out_time[1] = board_rtc_dec_to_bcd(dt->minute);
    out_time[2] = board_rtc_dec_to_bcd(dt->hour);
    out_time[3] = (uint8_t)(1U << (wday % 7U)); // RX8010SJ 1-hot weekday bit
    out_time[4] = board_rtc_dec_to_bcd(dt->day);
    out_time[5] = board_rtc_dec_to_bcd(dt->month);
    out_time[6] = board_rtc_dec_to_bcd(yr);
    return true;
}

// ---- Auto-detection state machine -----------------------------------------

bool board_rtc_probe_with_io(const board_rtc_io_t *io, board_rtc_probe_result_t *out)
{
    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->chip = BOARD_RTC_CHIP_NONE;
    if (io == NULL || io->read_regs == NULL) {
        return false;
    }

    // 1) PCF8563 / BM8563 @ 0x51
    uint8_t pcf_regs[9] = {0};
    if (io->read_regs(io->ctx, BOARD_RTC_ADDR_PCF8563, 0x00U, pcf_regs, sizeof(pcf_regs)) &&
        board_rtc_pcf8563_match(pcf_regs)) {
        out->chip = BOARD_RTC_CHIP_PCF8563;
        out->i2c_addr = BOARD_RTC_ADDR_PCF8563;
        (void)board_rtc_pcf8563_decode(pcf_regs, &out->dt, &out->time_valid);
        return true;
    }

    // 2) DS3231 @ 0x68
    uint8_t ds_regs[19] = {0};
    if (io->read_regs(io->ctx, BOARD_RTC_ADDR_DS3231, 0x00U, ds_regs, sizeof(ds_regs)) &&
        board_rtc_ds3231_match(ds_regs)) {
        out->chip = BOARD_RTC_CHIP_DS3231;
        out->i2c_addr = BOARD_RTC_ADDR_DS3231;
        (void)board_rtc_ds3231_decode(ds_regs, &out->dt, &out->time_valid);
        return true;
    }

    // 3) Epson RX8010SJ @ 0x32 (upstream DP-666 onboard RTC)
    uint8_t rx_regs[16] = {0};
    if (io->read_regs(io->ctx, BOARD_RTC_ADDR_RX8010, 0x10U, rx_regs, sizeof(rx_regs)) &&
        board_rtc_rx8010_match(rx_regs)) {
        out->chip = BOARD_RTC_CHIP_RX8010;
        out->i2c_addr = BOARD_RTC_ADDR_RX8010;
        (void)board_rtc_rx8010_decode(rx_regs, &out->dt, &out->time_valid);
        return true;
    }

    return false;
}

// ---- RDS CT ISO-8601 UTC parser -------------------------------------------

static bool parse_u16_digits(const char *s, size_t n, uint16_t *out)
{
    uint16_t val = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return false;
        }
        val = (uint16_t)(val * 10U + (uint16_t)(s[i] - '0'));
    }
    *out = val;
    return true;
}

bool board_rtc_parse_iso_ct(const char *ct, int16_t offset_minutes, int64_t *out_utc_epoch)
{
    if (ct == NULL || out_utc_epoch == NULL) {
        return false;
    }
    if (offset_minutes < -930 || offset_minutes > 930) {
        return false;
    }
    // Expected exact format from rds_decoder: "YYYY-MM-DDTHH:MM:SS" (19 chars)
    if (strlen(ct) < 19U || ct[4] != '-' || ct[7] != '-' || ct[10] != 'T' ||
        ct[13] != ':' || ct[16] != ':') {
        return false;
    }
    uint16_t year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
    if (!parse_u16_digits(ct + 0, 4U, &year) ||
        !parse_u16_digits(ct + 5, 2U, &month) ||
        !parse_u16_digits(ct + 8, 2U, &day) ||
        !parse_u16_digits(ct + 11, 2U, &hour) ||
        !parse_u16_digits(ct + 14, 2U, &minute) ||
        !parse_u16_digits(ct + 17, 2U, &second)) {
        return false;
    }

    board_rtc_datetime_t dt = {
        .year = year,
        .month = (uint8_t)month,
        .day = (uint8_t)day,
        .hour = (uint8_t)hour,
        .minute = (uint8_t)minute,
        .second = (uint8_t)second,
        .weekday = board_rtc_calc_weekday(year, (uint8_t)month, (uint8_t)day),
    };
    return board_rtc_datetime_to_epoch(&dt, out_utc_epoch);
}

// ---- Writeback throttle & error backoff policy ----------------------------

static inline bool policy_deadline_reached(uint32_t now_ms, uint32_t deadline_ms)
{
    return (int32_t)(now_ms - deadline_ms) >= 0;
}

board_rtc_write_decision_t board_rtc_write_policy_check(
    const board_rtc_write_policy_t *policy,
    board_rtc_sync_source_t source,
    uint32_t now_ms,
    uint32_t throttle_ms,
    uint32_t max_errors)
{
    if (policy == NULL) {
        return BOARD_RTC_WRITE_ALLOW;
    }
    if (max_errors > 0U &&
        policy->consecutive_errors >= max_errors &&
        !policy_deadline_reached(now_ms, policy->backoff_until_ms)) {
        return BOARD_RTC_WRITE_BACKOFF;
    }
    // Always allow the first authoritative SNTP writeback to supersede a prior RDS-CT write.
    if (source == BOARD_RTC_SYNC_SOURCE_SNTP && !policy->has_sntp_written_rtc) {
        return BOARD_RTC_WRITE_ALLOW;
    }
    if (policy->has_written_rtc &&
        !policy_deadline_reached(now_ms, policy->last_write_ms + throttle_ms)) {
        return BOARD_RTC_WRITE_THROTTLED;
    }
    return BOARD_RTC_WRITE_ALLOW;
}

void board_rtc_write_policy_record_success(
    board_rtc_write_policy_t *policy,
    board_rtc_sync_source_t source,
    uint32_t now_ms)
{
    if (policy == NULL) {
        return;
    }
    policy->consecutive_errors = 0U;
    policy->has_written_rtc = true;
    policy->last_write_ms = now_ms;
    if (source == BOARD_RTC_SYNC_SOURCE_SNTP) {
        policy->has_sntp_written_rtc = true;
    }
}

void board_rtc_write_policy_record_failure(
    board_rtc_write_policy_t *policy,
    uint32_t now_ms,
    uint32_t max_errors,
    uint32_t backoff_ms)
{
    if (policy == NULL) {
        return;
    }
    policy->consecutive_errors++;
    if (max_errors > 0U && policy->consecutive_errors >= max_errors) {
        policy->backoff_until_ms = now_ms + backoff_ms;
    }
}
