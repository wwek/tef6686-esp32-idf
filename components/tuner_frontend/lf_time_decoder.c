#include "lf_time_decoder.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

// 载波包络二值化参数。
#define LF_ENV_ATTACK_ALPHA   0.70f
#define LF_ENV_RELEASE_ALPHA  0.001f
#define LF_HYST_HIGH          0.65f
#define LF_HYST_LOW           0.35f
#define LF_DEBOUNCE_MS        20U      // 连续 3 个 10 ms 样本确认，滤掉 <30 ms 毛刺
#define LF_MIN_MOD_DEPTH      0.12f

// 各协议脉宽容差（按任务规格）。
#define DCF_BIT0_MIN  55U
#define DCF_BIT0_MAX  145U
#define DCF_BIT1_MIN  155U
#define DCF_BIT1_MAX  245U

#define BPC_D0_MIN  55U
#define BPC_D0_MAX  145U
#define BPC_D1_MIN  155U
#define BPC_D1_MAX  245U
#define BPC_D2_MIN  255U
#define BPC_D2_MAX  345U
#define BPC_D3_MIN  355U
#define BPC_D3_MAX  445U

#define WWVB_BIT0_MIN 110U
#define WWVB_BIT0_MAX 290U
#define WWVB_BIT1_MIN 410U
#define WWVB_BIT1_MAX 590U
#define WWVB_MARK_MIN 680U
#define WWVB_MARK_MAX 920U

#define JJY_BIT0_MIN 690U
#define JJY_BIT0_MAX 910U
#define JJY_BIT1_MIN 390U
#define JJY_BIT1_MAX 610U
#define JJY_MARK_MIN 110U
#define JJY_MARK_MAX 290U

#define LF_SLOT_GAP_MIN   1500U
#define LF_SLOT_GAP_MAX   2600U
#define LF_SLOT_STEP_MIN  800U
#define LF_SLOT_STEP_MAX  1200U

#define LF_SYM_INVALID (-1)
#define LF_SYM_MARKER  2

// ---- 历法与 ISO 格式化 ------------------------------------------------

static bool lf_is_leap_year(int year)
{
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

static int lf_days_in_month(int year, int month)
{
    static const uint8_t k_days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) {
        return 0;
    }
    if (month == 2 && lf_is_leap_year(year)) {
        return 29;
    }
    return k_days[month - 1];
}

static bool lf_valid_date(int year, int month, int day)
{
    if (year < 2000 || year > 2099 || month < 1 || month > 12) {
        return false;
    }
    int dim = lf_days_in_month(year, month);
    return day >= 1 && day <= dim;
}

// Howard Hinnant civil-from-days/days-from-civil 算法，纯整数无时区依赖。
static int64_t lf_days_from_civil(int year, unsigned month, unsigned day)
{
    int y = year - (month <= 2);
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153U * (month + (month > 2 ? -3U : 9U)) + 2U) / 5U + day - 1U;
    unsigned doe = yoe * 365U + yoe / 4U - yoe / 100U + doy;
    return (int64_t)era * 146097LL + (int64_t)doe - 719468LL;
}

static void lf_civil_from_days(int64_t z, int *year, unsigned *month, unsigned *day)
{
    z += 719468LL;
    int64_t era = (z >= 0 ? z : z - 146096LL) / 146097LL;
    unsigned doe = (unsigned)(z - era * 146097LL);
    unsigned yoe = (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
    int y = (int)yoe + (int)era * 400;
    unsigned doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
    unsigned mp = (5U * doy + 2U) / 153U;
    unsigned d = doy - (153U * mp + 2U) / 5U + 1U;
    unsigned m = mp < 10U ? mp + 3U : mp - 9U;
    y += (m <= 2U);
    *year = y;
    *month = m;
    *day = d;
}

static int64_t lf_epoch_from_fields(int year, int month, int day,
                                    int hour, int minute, int second)
{
    int64_t days = lf_days_from_civil(year, (unsigned)month, (unsigned)day);
    return days * 86400LL + (int64_t)hour * 3600LL +
           (int64_t)minute * 60LL + (int64_t)second;
}

static bool lf_doy_to_month_day(int year, int doy, bool leap_hint, int *month, int *day)
{
    if (doy < 1 || doy > 366) {
        return false;
    }
    int max_days = (lf_is_leap_year(year) || leap_hint) ? 366 : 365;
    if (doy > max_days) {
        return false;
    }
    for (int m = 1; m <= 12; m++) {
        int dim = lf_days_in_month(year, m);
        if (m == 2 && leap_hint) {
            dim = 29;
        }
        if (doy <= dim) {
            *month = m;
            *day = doy;
            return true;
        }
        doy -= dim;
    }
    return false;
}

size_t lf_time_format_iso(int64_t utc_epoch, int16_t offset_min, bool local,
                          char *out, size_t out_size)
{
    if (!out || out_size == 0) {
        return 0;
    }
    int64_t epoch = utc_epoch;
    if (local) {
        epoch += (int64_t)offset_min * 60LL;
    }
    int64_t days = epoch >= 0 ? epoch / 86400LL : (epoch - 86399LL) / 86400LL;
    int64_t sec_of_day = epoch - days * 86400LL;
    int year = 0;
    unsigned month = 0, day = 0;
    lf_civil_from_days(days, &year, &month, &day);
    int hour = (int)(sec_of_day / 3600LL);
    int minute = (int)((sec_of_day % 3600LL) / 60LL);
    int second = (int)(sec_of_day % 60LL);
    int n;
    if (!local) {
        n = snprintf(out, out_size, "%04d-%02u-%02uT%02d:%02d:%02dZ",
                     year, month, day, hour, minute, second);
    } else {
        int off = offset_min;
        char sign = off < 0 ? '-' : '+';
        if (off < 0) {
            off = -off;
        }
        n = snprintf(out, out_size, "%04d-%02u-%02uT%02d:%02d:%02d%c%02d:%02d",
                     year, month, day, hour, minute, second,
                     sign, off / 60, off % 60);
    }
    if (n <= 0 || (size_t)n >= out_size) {
        out[0] = '\0';
        return 0;
    }
    return (size_t)n;
}

// ---- 台站元数据 --------------------------------------------------------

const char *lf_time_station_name(lf_time_station_t station)
{
    switch (station) {
    case LF_TIME_STATION_BPC:   return "bpc";
    case LF_TIME_STATION_DCF77: return "dcf77";
    case LF_TIME_STATION_WWVB:  return "wwvb";
    case LF_TIME_STATION_MSF:   return "msf";
    case LF_TIME_STATION_JJY40: return "jjy40";
    case LF_TIME_STATION_JJY60: return "jjy60";
    default:                    return "off";
    }
}

bool lf_time_station_from_name(const char *name, lf_time_station_t *out)
{
    if (!name || !out) {
        return false;
    }
    if (strcmp(name, "off") == 0) {
        *out = LF_TIME_STATION_OFF;
        return true;
    }
    if (strcmp(name, "bpc") == 0) {
        *out = LF_TIME_STATION_BPC;
        return true;
    }
    if (strcmp(name, "dcf77") == 0) {
        *out = LF_TIME_STATION_DCF77;
        return true;
    }
    if (strcmp(name, "wwvb") == 0) {
        *out = LF_TIME_STATION_WWVB;
        return true;
    }
    if (strcmp(name, "msf") == 0) {
        *out = LF_TIME_STATION_MSF;
        return true;
    }
    if (strcmp(name, "jjy40") == 0) {
        *out = LF_TIME_STATION_JJY40;
        return true;
    }
    if (strcmp(name, "jjy60") == 0) {
        *out = LF_TIME_STATION_JJY60;
        return true;
    }
    return false;
}

uint32_t lf_time_station_freq_hz(lf_time_station_t station)
{
    switch (station) {
    case LF_TIME_STATION_BPC:   return 68500U;
    case LF_TIME_STATION_DCF77: return 77500U;
    case LF_TIME_STATION_WWVB:  return 60000U;
    case LF_TIME_STATION_MSF:   return 60000U;
    case LF_TIME_STATION_JJY40: return 40000U;
    case LF_TIME_STATION_JJY60: return 60000U;
    default:                    return 0U;
    }
}

int16_t lf_time_station_tz_offset_min(lf_time_station_t station)
{
    switch (station) {
    case LF_TIME_STATION_BPC:   return 480;
    case LF_TIME_STATION_DCF77: return 60;
    case LF_TIME_STATION_WWVB:  return 0;
    case LF_TIME_STATION_MSF:   return 0;
    case LF_TIME_STATION_JJY40: return 540;
    case LF_TIME_STATION_JJY60: return 540;
    default:                    return 0;
    }
}

const char *lf_time_state_name(lf_time_state_t state)
{
    switch (state) {
    case LF_TIME_STATE_IDLE:      return "idle";
    case LF_TIME_STATE_SEARCHING: return "searching";
    case LF_TIME_STATE_SYNCING:   return "syncing";
    case LF_TIME_STATE_RECEIVING: return "receiving";
    case LF_TIME_STATE_LOCKED:    return "locked";
    default:                      return "idle";
    }
}

static uint32_t lf_frame_period_sec(lf_time_station_t station)
{
    return station == LF_TIME_STATION_BPC ? 20U : 60U;
}

static uint16_t lf_frame_display_len(lf_time_station_t station)
{
    return station == LF_TIME_STATION_BPC ? 20U : 60U;
}

// ---- 历史记录辅助 ------------------------------------------------------

static void lf_push_symbol(lf_time_decoder_t *dec, int8_t symbol)
{
    if (!dec) {
        return;
    }
    uint8_t slot = dec->recent_symbol_head;
    dec->recent_symbols[slot] = symbol;
    dec->recent_symbol_head = (uint8_t)((slot + 1U) % LF_TIME_RECENT_MAX);
    if (dec->recent_symbol_count < LF_TIME_RECENT_MAX) {
        dec->recent_symbol_count++;
    }
}

static void lf_push_pulse(lf_time_decoder_t *dec, uint16_t width_ms, int8_t symbol)
{
    if (!dec) {
        return;
    }
    uint8_t slot = dec->recent_pulse_head;
    dec->recent_pulses[slot].width_ms = width_ms;
    dec->recent_pulses[slot].symbol = symbol;
    dec->recent_pulse_head = (uint8_t)((slot + 1U) % LF_TIME_RECENT_MAX);
    if (dec->recent_pulse_count < LF_TIME_RECENT_MAX) {
        dec->recent_pulse_count++;
    }
}

// ---- 帧确认与锁定 ------------------------------------------------------

static void lf_accept_frame(lf_time_decoder_t *dec, int64_t utc_epoch,
                            int64_t local_naive, int16_t tz_offset_min,
                            uint32_t event_ms, bool dst)
{
    if (!dec) {
        return;
    }
    const int64_t period = (int64_t)lf_frame_period_sec(dec->station);
    const bool had_frame = dec->frame_valid;
    const int64_t prev_utc = dec->candidate_utc;
    const bool matched = had_frame && (utc_epoch == prev_utc + period);

    dec->frames++;
    dec->dst = dst;
    dec->candidate_utc = utc_epoch;
    dec->candidate_local = local_naive;
    dec->candidate_tz_offset_min = tz_offset_min;
    dec->last_utc = utc_epoch;
    dec->last_local = local_naive;
    dec->tz_offset_min = tz_offset_min;
    (void)lf_time_format_iso(utc_epoch, tz_offset_min, false,
                             dec->last_time_text, sizeof(dec->last_time_text));

    if (matched) {
        dec->locked = true;
        dec->locked_frames++;
        dec->locked_utc = utc_epoch;
        dec->locked_local = local_naive;
        dec->locked_tz_offset_min = tz_offset_min;
        dec->locked_at_ms = event_ms;
    } else if (dec->locked) {
        // 与上一帧时间不连续：撤销锁定，等待新的连续双帧。
        dec->locked = false;
    }
    dec->frame_valid = true;
}

static void lf_reject_frame(lf_time_decoder_t *dec)
{
    if (dec) {
        dec->errors++;
    }
}

// ---- DCF77 帧解码 ------------------------------------------------------

static void lf_finalize_dcf77(lf_time_decoder_t *dec, uint32_t event_ms)
{
    if (!dec || dec->dcf_count != 59) {
        return;
    }
    for (int i = 0; i < 59; i++) {
        if (dec->dcf_bits[i] < 0 || dec->dcf_bits[i] > 1) {
            lf_reject_frame(dec);
            return;
        }
    }
    const int8_t *b = dec->dcf_bits;
    if (b[0] != 0 || b[20] != 1) {
        lf_reject_frame(dec);
        return;
    }
    int p1 = 0, p2 = 0, p3 = 0;
    for (int i = 21; i <= 28; i++) p1 ^= b[i];
    for (int i = 29; i <= 35; i++) p2 ^= b[i];
    for (int i = 36; i <= 58; i++) p3 ^= b[i];
    if (p1 != 0 || p2 != 0 || p3 != 0) {
        lf_reject_frame(dec);
        return;
    }
    int minute = b[21] + b[22] * 2 + b[23] * 4 + b[24] * 8 +
                 b[25] * 10 + b[26] * 20 + b[27] * 40;
    int hour = b[29] + b[30] * 2 + b[31] * 4 + b[32] * 8 +
               b[33] * 10 + b[34] * 20;
    int day = b[36] + b[37] * 2 + b[38] * 4 + b[39] * 8 +
              b[40] * 10 + b[41] * 20;
    int weekday = b[42] + b[43] * 2 + b[44] * 4;
    int month = b[45] + b[46] * 2 + b[47] * 4 + b[48] * 8 + b[49] * 10;
    int year = b[50] + b[51] * 2 + b[52] * 4 + b[53] * 8 +
               b[54] * 10 + b[55] * 20 + b[56] * 40 + b[57] * 80;
    int full_year = 2000 + year;
    if (minute < 0 || minute > 59 || hour < 0 || hour > 23 ||
        weekday < 1 || weekday > 7 || month < 1 || month > 12 ||
        year < 0 || year > 99 || !lf_valid_date(full_year, month, day)) {
        lf_reject_frame(dec);
        return;
    }
    const bool z1 = b[17] != 0; // CEST 标志
    const bool z2 = b[18] != 0; // CET 标志
    bool dst = z1;
    int16_t tz = dst ? 120 : 60;
    if (!z1 && z2) {
        dst = false;
        tz = 60;
    }
    // DCF77 编码的是下一分钟时间，帧结束时正好到达该时间。
    int64_t local_naive = lf_epoch_from_fields(full_year, month, day, hour, minute, 0);
    int64_t utc = local_naive - (int64_t)tz * 60LL;
    lf_accept_frame(dec, utc, local_naive, tz, event_ms, dst);
}

static int8_t lf_classify_dcf(uint16_t width)
{
    if (width >= DCF_BIT0_MIN && width <= DCF_BIT0_MAX) return 0;
    if (width >= DCF_BIT1_MIN && width <= DCF_BIT1_MAX) return 1;
    return LF_SYM_INVALID;
}

static void lf_handle_dcf_pulse(lf_time_decoder_t *dec, uint32_t start_ms,
                                uint16_t width_ms)
{
    int8_t sym = lf_classify_dcf(width_ms);
    lf_push_pulse(dec, width_ms, sym);
    lf_push_symbol(dec, sym);

    if (dec->have_last_pulse) {
        uint32_t delta = start_ms - dec->last_pulse_start_ms;
        if (delta >= LF_SLOT_GAP_MIN && delta <= LF_SLOT_GAP_MAX) {
            if (dec->dcf_count == 59) {
                lf_finalize_dcf77(dec, start_ms);
            }
            dec->dcf_count = 0;
            dec->dcf_bpc_synced = true;
        } else if (delta < LF_SLOT_STEP_MIN || delta > LF_SLOT_STEP_MAX) {
            dec->dcf_count = 0;
            dec->dcf_bpc_synced = false;
        }
    }
    if (dec->dcf_count >= 0 && dec->dcf_count < 59) {
        dec->dcf_bits[dec->dcf_count++] = sym;
    }
    dec->last_pulse_start_ms = start_ms;
    dec->have_last_pulse = true;
}

// ---- BPC 帧解码 --------------------------------------------------------

static int8_t lf_classify_bpc(uint16_t width)
{
    if (width >= BPC_D0_MIN && width <= BPC_D0_MAX) return 0;
    if (width >= BPC_D1_MIN && width <= BPC_D1_MAX) return 1;
    if (width >= BPC_D2_MIN && width <= BPC_D2_MAX) return 2;
    if (width >= BPC_D3_MIN && width <= BPC_D3_MAX) return 3;
    return LF_SYM_INVALID;
}

static int lf_bpc_digit_xor(int8_t digit)
{
    return (digit & 1) ^ ((digit >> 1) & 1);
}

static void lf_finalize_bpc(lf_time_decoder_t *dec, uint32_t event_ms)
{
    if (!dec || dec->bpc_count != 19) {
        return;
    }
    for (int i = 0; i < 19; i++) {
        if (dec->bpc_syms[i] < 0 || dec->bpc_syms[i] > 3) {
            lf_reject_frame(dec);
            return;
        }
    }
    const int8_t *s = dec->bpc_syms;
    int sec_seg = s[0];
    if (sec_seg < 0 || sec_seg > 2) {
        lf_reject_frame(dec);
        return;
    }
    int hour12 = s[2] * 4 + s[3];
    int minute = s[4] * 16 + s[5] * 4 + s[6];
    int weekday = s[7] * 4 + s[8];
    int pm = (s[9] >> 1) & 1;
    int parity1 = s[9] & 1;
    int day = s[10] * 16 + s[11] * 4 + s[12];
    int month = s[13] * 4 + s[14];
    int year_low = s[15] * 16 + s[16] * 4 + s[17];
    int year_bit6 = (s[18] >> 1) & 1;
    int parity2 = s[18] & 1;
    int year = year_low + year_bit6 * 64;
    int hour = hour12 + (pm ? 12 : 0);
    int full_year = 2000 + year;

    int xor1 = 0;
    for (int i = 0; i <= 8; i++) xor1 ^= lf_bpc_digit_xor(s[i]);
    int xor2 = 0;
    for (int i = 10; i <= 17; i++) xor2 ^= lf_bpc_digit_xor(s[i]);
    if (parity1 != xor1 || parity2 != xor2) {
        lf_reject_frame(dec);
        return;
    }
    if (hour12 < 0 || hour12 > 11 || minute < 0 || minute > 59 ||
        weekday < 1 || weekday > 7 || month < 1 || month > 12 ||
        year < 0 || year > 99 || !lf_valid_date(full_year, month, day)) {
        lf_reject_frame(dec);
        return;
    }
    int second = sec_seg * 20;
    int64_t frame_start_local = lf_epoch_from_fields(full_year, month, day,
                                                     hour, minute, second);
    // BPC 编码的是当前 20 秒块起点，帧结束于下一块起点。
    int64_t local_naive = frame_start_local + 20LL;
    int64_t utc = local_naive - 480LL * 60LL;
    lf_accept_frame(dec, utc, local_naive, 480, event_ms, false);
}

static void lf_handle_bpc_pulse(lf_time_decoder_t *dec, uint32_t start_ms,
                                uint16_t width_ms)
{
    int8_t sym = lf_classify_bpc(width_ms);
    lf_push_pulse(dec, width_ms, sym);
    lf_push_symbol(dec, sym);

    if (dec->have_last_pulse) {
        uint32_t delta = start_ms - dec->last_pulse_start_ms;
        if (delta >= LF_SLOT_GAP_MIN && delta <= LF_SLOT_GAP_MAX) {
            if (dec->bpc_count == 19) {
                // P1 比缺失的 P0 晚 1 秒，事件时刻对齐到新帧 P0 起点。
                uint32_t event_ms = start_ms >= 1000U ? start_ms - 1000U : 0U;
                lf_finalize_bpc(dec, event_ms);
            }
            dec->bpc_count = 0;
            dec->dcf_bpc_synced = true;
        } else if (delta < LF_SLOT_STEP_MIN || delta > LF_SLOT_STEP_MAX) {
            dec->bpc_count = 0;
            dec->dcf_bpc_synced = false;
        }
    }
    if (dec->bpc_count >= 0 && dec->bpc_count < 19) {
        dec->bpc_syms[dec->bpc_count++] = sym;
    }
    dec->last_pulse_start_ms = start_ms;
    dec->have_last_pulse = true;
}

// ---- WWVB / JJY 连续槽帧解码 ------------------------------------------

static void lf_finalize_wwvb(lf_time_decoder_t *dec, uint32_t event_ms)
{
    if (!dec || dec->wj_count != 60) {
        return;
    }
    const int8_t *s = dec->wj_syms;
    for (int i = 0; i < 60; i++) {
        bool marker_pos = (i == 0 || i == 9 || i == 19 || i == 29 ||
                           i == 39 || i == 49 || i == 59);
        if (marker_pos) {
            if (s[i] != LF_SYM_MARKER) {
                lf_reject_frame(dec);
                return;
            }
        } else if (s[i] < 0 || s[i] > 1) {
            lf_reject_frame(dec);
            return;
        }
    }
    int minute = s[1] * 40 + s[2] * 20 + s[3] * 10 + s[5] * 8 +
                 s[6] * 4 + s[7] * 2 + s[8];
    int hour = s[12] * 20 + s[13] * 10 + s[15] * 8 + s[16] * 4 +
               s[17] * 2 + s[18];
    int doy = s[22] * 200 + s[23] * 100 + s[25] * 80 + s[26] * 40 +
              s[27] * 20 + s[28] * 10 + s[30] * 8 + s[31] * 4 +
              s[32] * 2 + s[33];
    int year = s[45] * 80 + s[46] * 40 + s[47] * 20 + s[48] * 10 +
               s[50] * 8 + s[51] * 4 + s[52] * 2 + s[53];
    bool lyi = s[55] != 0;
    int dst_bits = s[57] * 2 + s[58];
    int full_year = 2000 + year;
    if (minute < 0 || minute > 59 || hour < 0 || hour > 23 ||
        year < 0 || year > 99 || doy < 1 || doy > 366) {
        lf_reject_frame(dec);
        return;
    }
    int month = 0, day = 0;
    if (!lf_doy_to_month_day(full_year, doy, lyi, &month, &day) ||
        !lf_valid_date(full_year, month, day)) {
        lf_reject_frame(dec);
        return;
    }
    // WWVB 帧编码本分钟起点时间，下一分钟起点帧结束时当前时间 +60 s。
    int64_t local_naive = lf_epoch_from_fields(full_year, month, day, hour, minute, 0) + 60LL;
    lf_accept_frame(dec, local_naive, local_naive, 0, event_ms, dst_bits != 0);
}

static void lf_finalize_jjy(lf_time_decoder_t *dec, uint32_t event_ms)
{
    if (!dec || dec->wj_count != 60) {
        return;
    }
    const int8_t *s = dec->wj_syms;
    for (int i = 0; i < 60; i++) {
        bool marker_pos = (i == 0 || i == 9 || i == 19 || i == 29 ||
                           i == 39 || i == 49 || i == 59);
        if (marker_pos) {
            if (s[i] != LF_SYM_MARKER) {
                lf_reject_frame(dec);
                return;
            }
        } else if (s[i] < 0 || s[i] > 1) {
            lf_reject_frame(dec);
            return;
        }
    }
    int pa1 = 0;
    for (int i = 12; i <= 18; i++) pa1 ^= s[i];
    pa1 ^= s[36];
    int pa2 = 0;
    for (int i = 1; i <= 8; i++) pa2 ^= s[i];
    pa2 ^= s[37];
    if (pa1 != 0 || pa2 != 0) {
        lf_reject_frame(dec);
        return;
    }
    int minute = s[1] * 40 + s[2] * 20 + s[3] * 10 + s[5] * 8 +
                 s[6] * 4 + s[7] * 2 + s[8];
    int hour = s[12] * 20 + s[13] * 10 + s[15] * 8 + s[16] * 4 +
               s[17] * 2 + s[18];
    int doy = s[22] * 200 + s[23] * 100 + s[25] * 80 + s[26] * 40 +
              s[27] * 20 + s[28] * 10 + s[30] * 8 + s[31] * 4 +
              s[32] * 2 + s[33];
    int year = s[41] * 80 + s[42] * 40 + s[43] * 20 + s[44] * 10 +
               s[45] * 8 + s[46] * 4 + s[47] * 2 + s[48];
    int weekday = s[50] * 4 + s[51] * 2 + s[52];
    int full_year = 2000 + year;
    if (minute < 0 || minute > 59 || hour < 0 || hour > 23 ||
        year < 0 || year > 99 || doy < 1 || doy > 366 ||
        weekday < 0 || weekday > 6) {
        lf_reject_frame(dec);
        return;
    }
    int month = 0, day = 0;
    if (!lf_doy_to_month_day(full_year, doy, false, &month, &day) ||
        !lf_valid_date(full_year, month, day)) {
        lf_reject_frame(dec);
        return;
    }
    int64_t local_naive = lf_epoch_from_fields(full_year, month, day, hour, minute, 0) + 60LL;
    int64_t utc = local_naive - 540LL * 60LL;
    lf_accept_frame(dec, utc, local_naive, 540, event_ms, false);
}

static int8_t lf_classify_wwvb(uint16_t width)
{
    if (width >= WWVB_BIT0_MIN && width <= WWVB_BIT0_MAX) return 0;
    if (width >= WWVB_BIT1_MIN && width <= WWVB_BIT1_MAX) return 1;
    if (width >= WWVB_MARK_MIN && width <= WWVB_MARK_MAX) return LF_SYM_MARKER;
    return LF_SYM_INVALID;
}

static int8_t lf_classify_jjy(uint16_t width)
{
    if (width >= JJY_BIT0_MIN && width <= JJY_BIT0_MAX) return 0;
    if (width >= JJY_BIT1_MIN && width <= JJY_BIT1_MAX) return 1;
    if (width >= JJY_MARK_MIN && width <= JJY_MARK_MAX) return LF_SYM_MARKER;
    return LF_SYM_INVALID;
}

static void lf_handle_wj_pulse(lf_time_decoder_t *dec, uint32_t start_ms,
                               uint16_t width_ms)
{
    bool is_jjy = (dec->station == LF_TIME_STATION_JJY40 ||
                   dec->station == LF_TIME_STATION_JJY60);
    int8_t sym = is_jjy ? lf_classify_jjy(width_ms) : lf_classify_wwvb(width_ms);
    lf_push_pulse(dec, width_ms, sym);
    lf_push_symbol(dec, sym);

    bool have_prev = dec->wj_have_prev;
    uint32_t prev_start = dec->wj_prev_start_ms;
    int8_t prev_sym = dec->wj_prev_sym;

    if (have_prev) {
        uint32_t delta = start_ms - prev_start;
        if (prev_sym == LF_SYM_MARKER && sym == LF_SYM_MARKER &&
            delta >= LF_SLOT_STEP_MIN && delta <= LF_SLOT_STEP_MAX) {
            // 双标记：当前为第 0 秒，上一帧在此刻结束。
            if (dec->wj_count == 60) {
                if (is_jjy) {
                    lf_finalize_jjy(dec, start_ms);
                } else {
                    lf_finalize_wwvb(dec, start_ms);
                }
            }
            dec->wj_count = 0;
            dec->wj_syms[dec->wj_count++] = sym;
        } else if (delta < LF_SLOT_STEP_MIN || delta > LF_SLOT_STEP_MAX) {
            dec->wj_count = 0;
        } else if (dec->wj_count > 0 && dec->wj_count < 60) {
            dec->wj_syms[dec->wj_count++] = sym;
        }
    }
    dec->wj_prev_start_ms = start_ms;
    dec->wj_prev_sym = sym;
    dec->wj_have_prev = true;
}

// ---- MSF 帧解码 --------------------------------------------------------

static void lf_finalize_msf(lf_time_decoder_t *dec, uint32_t event_ms)
{
    if (!dec || dec->msf_count != 59) {
        return;
    }
    int8_t *a = dec->msf_a;
    int8_t *b = dec->msf_b;
    for (int i = 1; i <= 59; i++) {
        if (a[i] < 0 || a[i] > 1 || b[i] < 0 || b[i] > 1) {
            lf_reject_frame(dec);
            return;
        }
    }
    // 标准 52A..59A = 01111110；同时兼容按任务规格 53A..59A = 0111110 的布局。
    bool sync_std = (a[52] == 0 && a[53] == 1 && a[54] == 1 && a[55] == 1 &&
                     a[56] == 1 && a[57] == 1 && a[58] == 1 && a[59] == 0);
    bool sync_alt = (a[53] == 0 && a[54] == 1 && a[55] == 1 && a[56] == 1 &&
                     a[57] == 1 && a[58] == 1 && a[59] == 0);
    if (!sync_std && !sync_alt) {
        lf_reject_frame(dec);
        return;
    }
    int year_tens = a[17] * 8 + a[18] * 4 + a[19] * 2 + a[20];
    int year_units = a[21] * 8 + a[22] * 4 + a[23] * 2 + a[24];
    int month_tens = a[25];
    int month_units = a[26] * 8 + a[27] * 4 + a[28] * 2 + a[29];
    int day_tens = a[30] * 2 + a[31];
    int day_units = a[32] * 8 + a[33] * 4 + a[34] * 2 + a[35];
    int dow = a[36] * 4 + a[37] * 2 + a[38];
    int hour_tens = a[39] * 2 + a[40];
    int hour_units = a[41] * 8 + a[42] * 4 + a[43] * 2 + a[44];
    int min_tens = a[45] * 4 + a[46] * 2 + a[47];
    int min_units = a[48] * 8 + a[49] * 4 + a[50] * 2 + a[51];
    int year = year_tens * 10 + year_units;
    int month = month_tens * 10 + month_units;
    int day = day_tens * 10 + day_units;
    int hour = hour_tens * 10 + hour_units;
    int minute = min_tens * 10 + min_units;
    int full_year = 2000 + year;
    if (year_tens > 9 || year_units > 9 || month_tens > 1 || month_units > 9 ||
        day_tens > 3 || day_units > 9 || hour_tens > 2 || hour_units > 9 ||
        min_tens > 5 || min_units > 9 || dow > 6 ||
        month < 1 || month > 12 || hour < 0 || hour > 23 ||
        minute < 0 || minute > 59 || !lf_valid_date(full_year, month, day)) {
        lf_reject_frame(dec);
        return;
    }
    int p1 = 0;
    for (int i = 17; i <= 24; i++) p1 ^= a[i];
    p1 ^= b[54];
    int p2 = 0;
    for (int i = 25; i <= 35; i++) p2 ^= a[i];
    p2 ^= b[55];
    int p3 = a[36] ^ a[37] ^ a[38] ^ b[56];
    int p4 = 0;
    for (int i = 39; i <= 51; i++) p4 ^= a[i];
    p4 ^= b[57];
    if (p1 != 1 || p2 != 1 || p3 != 1 || p4 != 1) {
        lf_reject_frame(dec);
        return;
    }
    bool dst = b[58] != 0;
    int16_t tz = dst ? 60 : 0;
    // MSF 编码下一分钟时间，帧结束（下一分钟标记）时正好到达该时间。
    int64_t local_naive = lf_epoch_from_fields(full_year, month, day, hour, minute, 0);
    int64_t utc = local_naive - (int64_t)tz * 60LL;
    lf_accept_frame(dec, utc, local_naive, tz, event_ms, dst);
}

static void lf_msf_handle_edge(lf_time_decoder_t *dec, bool new_high,
                               uint32_t edge_ms, uint32_t dur_ms)
{
    if (!new_high) {
        // 高电平 -> 低电平：判断是否秒边界（前导高电平 >= ~500 ms）。
        bool boundary = !dec->msf_have_boundary || dur_ms >= 380U;
        if (boundary) {
            if (dec->msf_in_second && !dec->msf_sec_marker) {
                if (dec->msf_count < 59) {
                    dec->msf_count++;
                    dec->msf_a[dec->msf_count] = dec->msf_a_seen ? dec->msf_a_bit : -1;
                    dec->msf_b[dec->msf_count] = dec->msf_b_seen ? dec->msf_b_bit : -1;
                } else {
                    dec->msf_count = 0;
                }
            }
            dec->msf_in_second = true;
            dec->msf_have_boundary = true;
            dec->msf_boundary_ms = edge_ms;
            dec->msf_sec_marker = false;
            dec->msf_a_seen = false;
            dec->msf_b_seen = false;
            dec->msf_a_bit = -1;
            dec->msf_b_bit = -1;
        }
    } else {
        // 低电平 -> 高电平：如果正好结束秒边界脉冲且长达 ~500 ms，则是分钟头。
        uint32_t low_start = edge_ms - dur_ms;
        if (dec->msf_in_second && low_start == dec->msf_boundary_ms) {
            if (dur_ms >= 380U && dur_ms <= 650U) {
                if (dec->msf_count == 59) {
                    lf_finalize_msf(dec, dec->msf_boundary_ms);
                }
                dec->msf_count = 0;
                dec->msf_sec_marker = true;
                dec->msf_synced = true;
            }
            lf_push_pulse(dec, (uint16_t)dur_ms, -1);
        }
    }
}

// ---- 采样与边沿处理 ----------------------------------------------------

static bool lf_station_uses_low_pulse(lf_time_station_t st)
{
    return st == LF_TIME_STATION_DCF77 || st == LF_TIME_STATION_BPC ||
           st == LF_TIME_STATION_WWVB || st == LF_TIME_STATION_MSF;
}

static void lf_handle_pulse(lf_time_decoder_t *dec, uint32_t start_ms,
                            uint16_t width_ms)
{
    switch (dec->station) {
    case LF_TIME_STATION_DCF77:
        lf_handle_dcf_pulse(dec, start_ms, width_ms);
        break;
    case LF_TIME_STATION_BPC:
        lf_handle_bpc_pulse(dec, start_ms, width_ms);
        break;
    case LF_TIME_STATION_WWVB:
    case LF_TIME_STATION_JJY40:
    case LF_TIME_STATION_JJY60:
        lf_handle_wj_pulse(dec, start_ms, width_ms);
        break;
    default:
        break;
    }
}

static void lf_on_edge(lf_time_decoder_t *dec, bool new_high,
                       uint32_t edge_ms, uint32_t dur_ms)
{
    if (dec->station == LF_TIME_STATION_MSF) {
        lf_msf_handle_edge(dec, new_high, edge_ms, dur_ms);
        return;
    }
    const bool low_pulse = lf_station_uses_low_pulse(dec->station);
    const bool jjy = (dec->station == LF_TIME_STATION_JJY40 ||
                      dec->station == LF_TIME_STATION_JJY60);
    const bool start_active = low_pulse ? !new_high : new_high;
    if (start_active) {
        dec->pulse_active = true;
        dec->pulse_start_ms = edge_ms;
    } else if (dec->pulse_active) {
        uint32_t width = edge_ms - dec->pulse_start_ms;
        dec->pulse_active = false;
        if (width >= 50U && width <= 1000U) {
            (void)jjy;
            lf_handle_pulse(dec, dec->pulse_start_ms, (uint16_t)width);
        }
    }
}

static void lf_msf_sample(lf_time_decoder_t *dec, uint32_t now_ms)
{
    if (!dec->msf_in_second || dec->msf_sec_marker) {
        return;
    }
    uint32_t elapsed = now_ms - dec->msf_boundary_ms;
    if (elapsed >= 150U && elapsed < 350U && !dec->msf_a_seen) {
        dec->msf_a_bit = dec->carrier_high ? 0 : 1;
        dec->msf_a_seen = true;
    }
    if (elapsed >= 250U && elapsed < 450U && !dec->msf_b_seen) {
        dec->msf_b_bit = dec->carrier_high ? 0 : 1;
        dec->msf_b_seen = true;
    }
}

void lf_time_decoder_reset(lf_time_decoder_t *dec)
{
    if (!dec) {
        return;
    }
    lf_time_station_t station = dec->station;
    uint32_t freq = dec->freq_hz;
    memset(dec, 0, sizeof(*dec));
    dec->station = station;
    dec->freq_hz = freq;
    dec->initialized = (station != LF_TIME_STATION_OFF);
    dec->msf_a_bit = -1;
    dec->msf_b_bit = -1;
    for (int i = 0; i < 60; i++) {
        dec->dcf_bits[i] = LF_SYM_INVALID;
        dec->wj_syms[i] = LF_SYM_INVALID;
        dec->msf_a[i] = LF_SYM_INVALID;
        dec->msf_b[i] = LF_SYM_INVALID;
    }
    for (int i = 0; i < 20; i++) {
        dec->bpc_syms[i] = LF_SYM_INVALID;
        dec->recent_symbols[i] = LF_SYM_INVALID;
        dec->recent_pulses[i].symbol = LF_SYM_INVALID;
    }
}

void lf_time_decoder_init(lf_time_decoder_t *dec, lf_time_station_t station,
                          uint32_t now_ms)
{
    if (!dec) {
        return;
    }
    memset(dec, 0, sizeof(*dec));
    dec->station = station;
    dec->freq_hz = lf_time_station_freq_hz(station);
    dec->initialized = (station != LF_TIME_STATION_OFF);
    dec->last_ms = now_ms;
    dec->msf_a_bit = -1;
    dec->msf_b_bit = -1;
    for (int i = 0; i < 60; i++) {
        dec->dcf_bits[i] = LF_SYM_INVALID;
        dec->wj_syms[i] = LF_SYM_INVALID;
        dec->msf_a[i] = LF_SYM_INVALID;
        dec->msf_b[i] = LF_SYM_INVALID;
    }
    for (int i = 0; i < 20; i++) {
        dec->bpc_syms[i] = LF_SYM_INVALID;
        dec->recent_symbols[i] = LF_SYM_INVALID;
        dec->recent_pulses[i].symbol = LF_SYM_INVALID;
    }
}

void lf_time_decoder_feed(lf_time_decoder_t *dec, float env_sample, uint32_t now_ms)
{
    if (!dec || !dec->initialized || dec->station == LF_TIME_STATION_OFF) {
        return;
    }
    if (dec->have_sample && (int32_t)(now_ms - dec->last_ms) <= 0) {
        return;
    }
    dec->last_ms = now_ms;

    if (!dec->have_sample) {
        dec->have_sample = true;
        dec->env_high = env_sample;
        dec->env_low = env_sample;
    } else {
        if (env_sample > dec->env_high) {
            dec->env_high += (env_sample - dec->env_high) * LF_ENV_ATTACK_ALPHA;
        } else {
            dec->env_high += (env_sample - dec->env_high) * LF_ENV_RELEASE_ALPHA;
        }
        if (env_sample < dec->env_low) {
            dec->env_low += (env_sample - dec->env_low) * LF_ENV_ATTACK_ALPHA;
        } else {
            dec->env_low += (env_sample - dec->env_low) * LF_ENV_RELEASE_ALPHA;
        }
    }
    float high = dec->env_high > 1e-6f ? dec->env_high : 1e-6f;
    float span = high - dec->env_low;
    if (span < 0.0f) {
        span = 0.0f;
    }
    dec->mod_depth = span / high;
    float low_floor = dec->env_low > 1e-4f ? dec->env_low : 1e-4f;
    float ratio = high / low_floor;
    dec->snr_db = ratio > 1.0f ? 20.0f * log10f(ratio) : 0.0f;

    if (dec->mod_depth < LF_MIN_MOD_DEPTH) {
        dec->pending = false;
        return;
    }

    float high_th = dec->env_low + span * LF_HYST_HIGH;
    float low_th = dec->env_low + span * LF_HYST_LOW;
    bool raw;
    if (!dec->bin_init) {
        raw = env_sample > (dec->env_low + span * 0.5f);
        dec->bin_init = true;
        dec->raw_high = raw;
        dec->carrier_high = raw;
        dec->last_edge_ms = now_ms;
        dec->pending = false;
        const bool baseline_high = (dec->station != LF_TIME_STATION_JJY40 &&
                                    dec->station != LF_TIME_STATION_JJY60);
        if (raw != baseline_high) {
            lf_on_edge(dec, raw, now_ms, 0U);
        }
    } else {
        if (dec->raw_high) {
            raw = env_sample > low_th;
        } else {
            raw = env_sample > high_th;
        }
        dec->raw_high = raw;
        if (raw == dec->carrier_high) {
            dec->pending = false;
        } else if (!dec->pending || dec->pending_state != raw) {
            dec->pending = true;
            dec->pending_state = raw;
            dec->pending_since_ms = now_ms;
        } else if ((uint32_t)(now_ms - dec->pending_since_ms) >= LF_DEBOUNCE_MS) {
            uint32_t edge_ms = dec->pending_since_ms;
            uint32_t dur_ms = edge_ms - dec->last_edge_ms;
            dec->carrier_high = dec->pending_state;
            dec->pending = false;
            dec->last_edge_ms = edge_ms;
            lf_on_edge(dec, dec->carrier_high, edge_ms, dur_ms);
        }
    }

    if (dec->station == LF_TIME_STATION_MSF) {
        lf_msf_sample(dec, now_ms);
    }
}

void lf_time_decoder_get_snapshot(const lf_time_decoder_t *dec,
                                  lf_time_snapshot_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (!dec) {
        out->station = LF_TIME_STATION_OFF;
        out->station_name = "off";
        out->state = LF_TIME_STATE_IDLE;
        out->state_name = "idle";
        return;
    }
    out->station = dec->station;
    out->station_name = lf_time_station_name(dec->station);
    out->freq_hz = dec->freq_hz;
    out->env_high = dec->env_high;
    out->env_low = dec->env_low;
    out->mod_depth = dec->mod_depth;
    out->snr_db = dec->snr_db;
    out->carrier_high = dec->carrier_high;
    out->frame_valid = dec->frame_valid;
    out->locked = dec->locked;
    out->dst = dec->dst;
    out->frames = dec->frames;
    out->locked_frames = dec->locked_frames;
    out->errors = dec->errors;
    out->candidate_utc = dec->candidate_utc;
    out->candidate_local = dec->candidate_local;
    out->candidate_tz_offset_min = dec->candidate_tz_offset_min;
    out->last_utc = dec->last_utc;
    out->last_local = dec->last_local;
    out->tz_offset_min = dec->tz_offset_min;
    out->locked_utc = dec->locked_utc;
    out->locked_local = dec->locked_local;
    out->locked_tz_offset_min = dec->locked_tz_offset_min;
    out->locked_at_ms = dec->locked_at_ms;
    memcpy(out->last_time_text, dec->last_time_text, sizeof(out->last_time_text));
    out->frame_len = lf_frame_display_len(dec->station);

    if (dec->station == LF_TIME_STATION_OFF) {
        out->state = LF_TIME_STATE_IDLE;
    } else if (dec->locked) {
        out->state = LF_TIME_STATE_LOCKED;
    } else if (dec->frame_valid) {
        out->state = LF_TIME_STATE_RECEIVING;
    } else if (dec->dcf_bpc_synced || dec->wj_count > 0 || dec->msf_synced ||
               dec->recent_symbol_count > 0) {
        out->state = LF_TIME_STATE_SYNCING;
    } else {
        out->state = LF_TIME_STATE_SEARCHING;
    }
    out->state_name = lf_time_state_name(out->state);

    // 当前帧进度。
    uint32_t sec = 0;
    if (dec->station == LF_TIME_STATION_BPC) {
        sec = (uint32_t)dec->bpc_count;
    } else if (dec->station == LF_TIME_STATION_DCF77) {
        sec = (uint32_t)dec->dcf_count;
    } else if (dec->station == LF_TIME_STATION_MSF) {
        sec = (uint32_t)dec->msf_count;
    } else {
        sec = (uint32_t)dec->wj_count;
    }
    if (sec > out->frame_len) {
        sec = out->frame_len;
    }
    out->sec_index = (uint16_t)sec;

    // 最近符号按时间顺序展开。
    uint8_t scount = dec->recent_symbol_count;
    out->symbol_count = scount;
    for (uint8_t i = 0; i < scount; i++) {
        uint8_t idx = (uint8_t)((dec->recent_symbol_head + LF_TIME_RECENT_MAX - scount + i) %
                                LF_TIME_RECENT_MAX);
        out->symbols[i] = dec->recent_symbols[idx];
    }
    uint8_t pcount = dec->recent_pulse_count;
    out->pulse_count = pcount;
    for (uint8_t i = 0; i < pcount; i++) {
        uint8_t idx = (uint8_t)((dec->recent_pulse_head + LF_TIME_RECENT_MAX - pcount + i) %
                                LF_TIME_RECENT_MAX);
        out->pulses[i] = dec->recent_pulses[idx];
    }
}
