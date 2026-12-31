#include "rds_decoder.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#define RDS_STATUS_SYNC        (1U << 15)
#define RDS_STATUS_RAW_LOST    (1U << 14)
#define RDS_STATUS_DATA_LOST   (1U << 13)
#define RDS_STATUS_DATA_AVAIL  (1U << 9)
#define RDS_PS_STABLE_REQUIRED 2U
#define RDS_DECODER_MAGIC      0x52445332UL

static const char *const s_rds_utf8_ext[128] = {
    "á", "à", "é", "è", "í", "ì", "ó", "ò",
    "ú", "ù", "Ñ", "Ç", "Ş", "β", "¡", "Ĳ",
    "â", "ä", "ê", "ë", "î", "ï", "ô", "ö",
    "û", "ü", "ñ", "ç", "ş", "ǧ", "ı", "ĳ",
    "ª", "α", "©", "‰", "Ǧ", "ě", "ň", "ő",
    "π", "€", "£", "$", "←", "↑", "→", "↓",
    "º", "¹", "²", "³", "±", "İ", "ń", "ű",
    "µ", "¿", "÷", "°", "¼", "½", "¾", "§",
    "Á", "À", "É", "È", "Í", "Ì", "Ó", "Ò",
    "Ú", "Ù", "Ř", "Č", "Š", "Ž", "Ð", "Ŀ",
    "Â", "Ä", "Ê", "Ë", "Î", "Ï", "Ô", "Ö",
    "Û", "Ü", "ř", "č", "š", "ž", "đ", "ŀ",
    "Ã", "Å", "Æ", "Œ", "ŷ", "Ý", "Õ", "Ø",
    "Þ", "Ŋ", "Ŕ", "Ć", "Ś", "Ź", "Ŧ", "ð",
    "ã", "å", "æ", "œ", "ŵ", "ý", "õ", "ø",
    "þ", "ŋ", "ŕ", "ć", "ś", "ź", "ŧ", " "
};

static const char *const s_rds_group_names[TUNER_RDS_GROUP_SLOTS] = {
    "0A",  "0B",  "1A",  "1B",  "2A",  "2B",  "3A",  "3B",
    "4A",  "4B",  "5A",  "5B",  "6A",  "6B",  "7A",  "7B",
    "8A",  "8B",  "9A",  "9B",  "10A", "10B", "11A", "11B",
    "12A", "12B", "13A", "13B", "14A", "14B", "15A", "15B",
};

const char *tuner_rds_group_name(uint8_t group_idx)
{
    if (group_idx >= TUNER_RDS_GROUP_SLOTS) {
        return "--";
    }
    return s_rds_group_names[group_idx];
}

const char *tuner_rds_oda_name(uint16_t aid)
{
    switch (aid) {
    case 0x0093U: return "DAB Cross-Ref";
    case 0x0C24U: return "TMC (iTMC)";
    case 0x0CC1U: return "Wireless Info";
    case 0x0D45U: return "TMC (ALERT-C)";
    case 0x0D8BU: return "RASANT";
    case 0x1BDAU: return "RFT";
    case 0x1DC2U: return "Enhanced TMC";
    case 0x4400U: return "RDS-Light";
    case 0x4AA1U: return "RASANT";
    case 0x4AB7U: return "RT+ (Legacy)";
    case 0x4BD7U: return "RT+";
    case 0x4BD8U: return "RT+ for eRT";
    case 0x4C59U: return "Citizen Emergency";
    case 0x4D87U: return "RCS";
    case 0x4D95U: return "EWS";
    case 0x4D9AU: return "EWS (Geo)";
    case 0x5757U: return "Personal Radio";
    case 0x6363U: return "HybRadio";
    case 0x6365U: return "RDS2 6365";
    case 0x6552U: return "eRT";
    case 0x6A7AU: return "Warning";
    case 0xA911U: return "Data FM";
    case 0xC350U: return "NRSC Song/Artist";
    case 0xC3A1U: return "Personal Radio";
    case 0xC3B0U: return "iTunes Tagging";
    case 0xC3C3U: return "NAVTEQ Traffic";
    case 0xC4D4U: return "eRT+";
    case 0xC549U: return "SmartGrid";
    case 0xC563U: return "ID Logic";
    case 0xC6A7U: return "Veil";
    case 0xC737U: return "UMC";
    case 0xCB73U: return "HD Radio";
    case 0xCB97U: return "Alert-Plus";
    case 0xCC21U: return "CIT";
    case 0xCD46U: return "TMC (ALERT-C)";
    case 0xCD47U: return "TMC (Encrypted)";
    case 0xCD9EU: return "EWS";
    case 0xE123U: return "APS Gateway";
    case 0xE1C1U: return "Action Code";
    case 0xE319U: return "TMC";
    case 0xE411U: return "Beacon";
    case 0xE440U: return "eRT";
    case 0xE4A6U: return "Traffic";
    case 0xE5D7U: return "TMC";
    case 0xE911U: return "EAS";
    case 0xFF70U: return "Internet Conn";
    case 0xFF7FU: return "RFT Logo";
    case 0xFF80U: return "RFT Journaline";
    case 0xFF81U: return "RFT Slideshow";
    default:      return "ODA";
    }
}

const char *tuner_rds_rtplus_class_name(uint8_t content_type)
{
    static const char *const k_rtplus_names[64] = {
        "Dummy",          "Title",          "Album",          "Track",
        "Artist",         "Composition",    "Movement",       "Conductor",
        "Composer",       "Band",           "Comment",        "Genre",
        "News",           "Local News",     "Stockmarket",    "Sport",
        "Lottery",        "Horoscope",      "Daily Div.",     "Health",
        "Event",          "Scene",          "Cinema",         "TV",
        "Date/Time",      "Weather",        "Traffic",        "Alarm",
        "Ad",             "URL",            "Other",          "Station Short",
        "Station Long",   "Program Now",    "Program Next",   "Part",
        "Host",           "Editorial",      "Freq",           "Homepage",
        "Subchannel",     "Hotline",        "Studio Phone",   "Phone Other",
        "SMS Studio",     "SMS Other",      "Email Hotline",  "Email Studio",
        "Email Other",    "MMS Other",      "Chat",           "Chat Centre",
        "Vote Question",  "Vote Centre",    "Reserved 54",    "Reserved 55",
        "Private 56",     "Private 57",     "Private 58",     "Place",
        "Appointment",    "Identifier",     "Purchase",       "Get Data"
    };
    if (content_type >= 64U) {
        return "Unknown";
    }
    return k_rtplus_names[content_type];
}

static uint8_t block_error(uint16_t dec_error, unsigned shift)
{
    return (uint8_t)((dec_error >> shift) & 0x03U);
}

static bool block_ok(uint16_t dec_error, unsigned shift)
{
    return block_error(dec_error, shift) <= 1U;
}

static const char *rds_utf8_char(uint8_t value)
{
    if (value == 0x0dU) {
        return NULL;
    }
    if (value == 0x0aU || value == 0x20U || value == 0x7fU) {
        return " ";
    }
    if (value < 0x20U) {
        return " ";
    }
    if (value >= 0x21U && value <= 0x5dU) {
        static char ascii[2];
        ascii[0] = (char)value;
        ascii[1] = '\0';
        return ascii;
    }
    if (value == 0x5eU) {
        return "―";
    }
    if (value >= 0x5fU && value <= 0x7dU) {
        static char ascii[2];
        ascii[0] = (char)value;
        ascii[1] = '\0';
        return ascii;
    }
    if (value == 0x7eU) {
        return "¯";
    }

    return s_rds_utf8_ext[value - 0x80U];
}

static void trim_right(char *text)
{
    size_t len = strlen(text);
    while (len > 0 && text[len - 1] == ' ') {
        text[len - 1] = '\0';
        len--;
    }
}

static void copy_clean_text(char *dst, size_t dst_size, const char *src, size_t src_len)
{
    if (dst == NULL || dst_size == 0 || src == NULL) {
        return;
    }

    size_t out = 0;
    for (size_t i = 0; i < src_len && out + 1 < dst_size; i++) {
        const char *text = rds_utf8_char((uint8_t)src[i]);
        if (text == NULL) {
            break;
        }
        size_t text_len = strlen(text);
        if (out + text_len >= dst_size) {
            break;
        }
        memcpy(&dst[out], text, text_len);
        out += text_len;
    }
    dst[out] = '\0';
    trim_right(dst);
}

// Preserve raw RT bytes with explicit control-code markers (<0D>, <0A>, <0B>, etc.).
static void copy_raw_rt_text(char *dst, size_t dst_size, const char *src, size_t src_len)
{
    if (dst == NULL || dst_size == 0 || src == NULL) {
        return;
    }
    size_t effective_len = src_len;
    while (effective_len > 0U && src[effective_len - 1U] == ' ') {
        effective_len--;
    }
    size_t out = 0U;
    for (size_t i = 0U; i < effective_len && out + 1U < dst_size; i++) {
        uint8_t b = (uint8_t)src[i];
        if (b < 0x20U || b == 0x7FU) {
            char tok[6];
            int n = snprintf(tok, sizeof(tok), "<%02X>", (unsigned)b);
            if (n > 0 && out + (size_t)n < dst_size) {
                memcpy(&dst[out], tok, (size_t)n);
                out += (size_t)n;
            } else {
                break;
            }
            if (b == 0x0DU) {
                break;
            }
        } else if (b < 0x80U) {
            dst[out++] = (char)b;
        } else {
            const char *utf8 = s_rds_utf8_ext[b - 0x80U];
            size_t ulen = strlen(utf8);
            if (out + ulen < dst_size) {
                memcpy(&dst[out], utf8, ulen);
                out += ulen;
            } else {
                break;
            }
        }
    }
    dst[out] = '\0';
}

// Group 15A Long PS carries UTF-8 bytes directly (up to 32 bytes, terminated by 0x0D or NUL).
// Validates multi-byte UTF-8 boundaries and strips any truncated or malformed trailing sequence.
static void copy_long_ps_utf8(char *dst, size_t dst_size, const char *src, size_t max_bytes)
{
    if (dst == NULL || dst_size == 0U || src == NULL) {
        return;
    }
    size_t out = 0U;
    size_t i = 0U;
    while (i < max_bytes && out + 1U < dst_size) {
        uint8_t b0 = (uint8_t)src[i];
        if (b0 == 0x0DU || b0 == 0x00U) {
            break;
        }
        if (b0 < 0x80U) {
            dst[out++] = (b0 < 0x20U || b0 == 0x7FU) ? ' ' : (char)b0;
            i++;
            continue;
        }

        size_t seq_len = 0U;
        if (b0 >= 0xC2U && b0 <= 0xDFU) {
            seq_len = 2U;
        } else if (b0 >= 0xE0U && b0 <= 0xEFU) {
            seq_len = 3U;
        } else if (b0 >= 0xF0U && b0 <= 0xF4U) {
            seq_len = 4U;
        } else {
            // Stray continuation or invalid lead byte: skip.
            i++;
            continue;
        }

        // Truncated at max_bytes or dst_size boundary: stop without emitting partial sequence.
        if (i + seq_len > max_bytes || out + seq_len >= dst_size) {
            break;
        }

        bool valid = true;
        for (size_t k = 1U; k < seq_len; k++) {
            uint8_t bk = (uint8_t)src[i + k];
            if ((bk & 0xC0U) != 0x80U) {
                valid = false;
                break;
            }
        }
        if (valid && seq_len == 3U) {
            uint8_t b1 = (uint8_t)src[i + 1U];
            if ((b0 == 0xE0U && b1 < 0xA0U) || (b0 == 0xEDU && b1 >= 0xA0U)) {
                valid = false;
            }
        } else if (valid && seq_len == 4U) {
            uint8_t b1 = (uint8_t)src[i + 1U];
            if ((b0 == 0xF0U && b1 < 0x90U) || (b0 == 0xF4U && b1 >= 0x90U)) {
                valid = false;
            }
        }

        if (!valid) {
            i++;
            continue;
        }

        memcpy(&dst[out], &src[i], seq_len);
        out += seq_len;
        i += seq_len;
    }
    dst[out] = '\0';
    trim_right(dst);
}

static bool raw_text_has_end(const char *src, size_t src_len)
{
    for (size_t i = 0; i < src_len; i++) {
        if ((uint8_t)src[i] == 0x0dU) {
            return true;
        }
    }
    return false;
}

static bool all_ps_segments_ready(const tuner_rds_decoder_t *decoder)
{
    return decoder->ps_segments[0] && decoder->ps_segments[1]
        && decoder->ps_segments[2] && decoder->ps_segments[3];
}

static bool all_ptyn_segments_ready(const tuner_rds_decoder_t *decoder)
{
    return decoder->ptyn_segments[0] && decoder->ptyn_segments[1];
}

static bool all_rt_segments_ready(const tuner_rds_decoder_t *decoder)
{
    if (decoder->rt_expected_segments == 0) {
        return false;
    }
    uint16_t mask = (uint16_t)((1U << decoder->rt_expected_segments) - 1U);
    return (decoder->rt_segments & mask) == mask;
}

static void reset_rt_buffer(tuner_rds_decoder_t *decoder)
{
    memset(decoder->rt_buffer, ' ', 64);
    decoder->rt_buffer[64] = '\0';
    decoder->rt_segments = 0;
    decoder->rt_expected_segments = 0;
}

static void reset_lps_buffer(tuner_rds_decoder_t *decoder)
{
    memset(decoder->lps_buffer, ' ', 32);
    decoder->lps_buffer[32] = '\0';
    memset(decoder->lps_pending, 0, sizeof(decoder->lps_pending));
    decoder->lps_segments = 0U;
}

static void clear_rtplus_texts(tuner_rds_decoder_t *decoder)
{
    decoder->state.rtplus_tag1 = 0U;
    decoder->state.rtplus_tag2 = 0U;
    decoder->state.rtplus_text1[0] = '\0';
    decoder->state.rtplus_text2[0] = '\0';
    decoder->rtplus_markers_valid = false;
}

static void apply_rtplus_slice(tuner_rds_decoder_t *decoder)
{
    if (!decoder->rtplus_markers_valid || !decoder->state.has_rt) {
        return;
    }
    const size_t rt_cap = decoder->rt_is_2b ? 32U : 64U;

    decoder->state.rtplus_tag1 = 0U;
    decoder->state.rtplus_text1[0] = '\0';
    if (decoder->rtplus_m_tag1 != 0U && decoder->rtplus_m_start1 < rt_cap) {
        size_t len = (size_t)decoder->rtplus_m_len1 + 1U;
        if ((size_t)decoder->rtplus_m_start1 + len > rt_cap) {
            len = rt_cap - (size_t)decoder->rtplus_m_start1;
        }
        char out[65] = { 0 };
        copy_clean_text(out, sizeof(out), &decoder->rt_buffer[decoder->rtplus_m_start1], len);
        if (out[0] != '\0') {
            decoder->state.rtplus_tag1 = decoder->rtplus_m_tag1;
            strncpy(decoder->state.rtplus_text1, out, sizeof(decoder->state.rtplus_text1) - 1U);
            decoder->state.rtplus_text1[sizeof(decoder->state.rtplus_text1) - 1U] = '\0';
        }
    }

    decoder->state.rtplus_tag2 = 0U;
    decoder->state.rtplus_text2[0] = '\0';
    if (decoder->rtplus_m_tag2 != 0U && decoder->rtplus_m_start2 < rt_cap) {
        size_t len = (size_t)decoder->rtplus_m_len2 + 1U;
        if ((size_t)decoder->rtplus_m_start2 + len > rt_cap) {
            len = rt_cap - (size_t)decoder->rtplus_m_start2;
        }
        char out[65] = { 0 };
        copy_clean_text(out, sizeof(out), &decoder->rt_buffer[decoder->rtplus_m_start2], len);
        if (out[0] != '\0') {
            decoder->state.rtplus_tag2 = decoder->rtplus_m_tag2;
            strncpy(decoder->state.rtplus_text2, out, sizeof(decoder->state.rtplus_text2) - 1U);
            decoder->state.rtplus_text2[sizeof(decoder->state.rtplus_text2) - 1U] = '\0';
        }
    }
}

static void sync_rt_context(tuner_rds_decoder_t *decoder, bool ab, bool is_2b)
{
    if (!decoder->rt_ab_valid) {
        decoder->rt_ab = ab;
        decoder->rt_ab_valid = true;
    } else if (decoder->rt_ab != ab) {
        reset_rt_buffer(decoder);
        decoder->rt_ab = ab;
        decoder->state.rt[0] = '\0';
        decoder->state.rt_raw[0] = '\0';
        decoder->state.has_rt = false;
        clear_rtplus_texts(decoder);
    }

    if (!decoder->rt_group_valid) {
        decoder->rt_is_2b = is_2b;
        decoder->rt_group_valid = true;
    } else if (decoder->rt_is_2b != is_2b) {
        reset_rt_buffer(decoder);
        decoder->rt_is_2b = is_2b;
        decoder->state.rt[0] = '\0';
        decoder->state.rt_raw[0] = '\0';
        decoder->state.has_rt = false;
        clear_rtplus_texts(decoder);
    }
}

static void set_text_if_not_empty(char *dst, size_t dst_size, const char *src)
{
    if (dst == NULL || dst_size == 0 || src == NULL || src[0] == '\0') {
        return;
    }
    strncpy(dst, src, dst_size - 1);
    dst[dst_size - 1] = '\0';
}

static bool mjd_to_ymd(uint32_t mjd, uint16_t *year, uint8_t *month, uint8_t *day)
{
    int32_t j = (int32_t)mjd + 2400001 + 68569;
    int32_t c = 4 * j / 146097;
    j -= (146097 * c + 3) / 4;
    int32_t y = 4000 * (j + 1) / 1461001;
    j = j - 1461 * y / 4 + 31;
    int32_t m = 80 * j / 2447;
    int32_t d = j - 2447 * m / 80;
    j = m / 11;
    m = m + 2 - 12 * j;
    y = 100 * (c - 49) + y + j;

    if (y < 2024 || y > 2099 || m < 1 || m > 12 || d < 1 || d > 31) {
        return false;
    }

    *year = (uint16_t)y;
    *month = (uint8_t)m;
    *day = (uint8_t)d;
    return true;
}

static void decode_clock_time(tuner_rds_decoder_t *decoder, const tef_rds_raw_t *raw)
{
    uint32_t mjd = (uint32_t)(raw->block_b & 0x03U) << 15;
    mjd |= (uint32_t)((raw->block_c >> 1) & 0x7FFFU);

    uint16_t year = 0;
    uint8_t month = 0;
    uint8_t day = 0;
    if (!mjd_to_ymd(mjd, &year, &month, &day)) {
        return;
    }

    uint8_t hour = (uint8_t)(((raw->block_c << 4) & 0x10U) | ((raw->block_d >> 12) & 0x0FU));
    uint8_t minute = (uint8_t)((raw->block_d >> 6) & 0x3FU);
    int16_t offset_minutes = (int16_t)(raw->block_d & 0x1FU) * 30;
    if ((raw->block_d & (1U << 5)) != 0) {
        offset_minutes = (int16_t)-offset_minutes;
    }

    if (hour > 23 || minute > 59 || offset_minutes < -930 || offset_minutes > 930) {
        return;
    }

    snprintf(decoder->state.ct, sizeof(decoder->state.ct),
             "%04u-%02u-%02uT%02u:%02u:00",
             (unsigned)year, (unsigned)month, (unsigned)day,
             (unsigned)hour, (unsigned)minute);
    decoder->state.ct_offset_minutes = offset_minutes;
    decoder->state.has_ct = true;
}

static uint32_t af_code_to_khz(uint8_t code)
{
    if (code < 1U || code > 204U) {
        return 0U;
    }
    return 87500U + (uint32_t)code * 100U;
}

static uint32_t af_lf_mf_code_to_khz(uint8_t code)
{
    if (code >= 1U && code <= 15U) {
        return 153U + (uint32_t)(code - 1U) * 9U;
    }
    if (code >= 16U && code <= 135U) {
        return 531U + (uint32_t)(code - 16U) * 9U;
    }
    return 0U;
}

static void record_af_freq(tuner_rds_decoder_t *decoder, uint32_t freq_khz, bool is_regional)
{
    bool valid_fm = (freq_khz >= 87600U && freq_khz <= 107900U);
    bool valid_am = (freq_khz >= 153U && freq_khz <= 1602U);
    if (!valid_fm && !valid_am) {
        return;
    }
    // Skip duplicates; update regional tag if seen again in Method B.
    uint8_t count = decoder->state.af_count;
    for (uint8_t i = 0U; i < count; i++) {
        if (decoder->state.af_list_khz[i] == freq_khz) {
            if (is_regional) {
                decoder->state.af_is_regional[i] = true;
            }
            return;
        }
    }
    if (count >= TUNER_RDS_AF_MAX) {
        return;
    }
    // Insert sorted ascending by frequency for clean UI presentation.
    uint8_t pos = count;
    while (pos > 0U && decoder->state.af_list_khz[pos - 1U] > freq_khz) {
        decoder->state.af_list_khz[pos] = decoder->state.af_list_khz[pos - 1U];
        decoder->state.af_is_regional[pos] = decoder->state.af_is_regional[pos - 1U];
        decoder->af_codes[pos] = decoder->af_codes[pos - 1U];
        pos--;
    }
    decoder->state.af_list_khz[pos] = freq_khz;
    decoder->state.af_is_regional[pos] = is_regional;
    decoder->af_codes[pos] = valid_fm ? (uint8_t)((freq_khz - 87500U) / 100U) : 0U;
    decoder->state.af_count = (uint8_t)(count + 1U);
}

static void decode_af_pair(tuner_rds_decoder_t *decoder, uint8_t hi, uint8_t lo)
{
    // Code 250 marks that the next byte is an LF/MF frequency (IEC 62106 Table 10).
    if (decoder->af_lf_mf_next) {
        decoder->af_lf_mf_next = false;
        uint32_t am_khz = af_lf_mf_code_to_khz(hi);
        if (am_khz > 0U) {
            record_af_freq(decoder, am_khz, false);
        }
        hi = 0U;
    }
    if (hi == 250U) {
        uint32_t am_khz = af_lf_mf_code_to_khz(lo);
        if (am_khz > 0U) {
            record_af_freq(decoder, am_khz, false);
        }
        return;
    }
    if (lo == 250U) {
        decoder->af_lf_mf_next = true;
    }

    uint32_t f1 = af_code_to_khz(hi);
    uint32_t f2 = af_code_to_khz(lo);
    uint32_t tuned = decoder->tuned_freq_khz;

    // IEC 62106 Method B detection: pairs include the tuned frequency (100 kHz snapped)
    // alongside each AF. When f1 == tuned && f2 > f1: same program; when f2 == tuned && f1 < f2: regional variant.
    if (tuned >= 87500U && tuned <= 108000U && f1 > 0U && f2 > 0U && f1 != f2) {
        uint32_t tuned_100 = ((tuned + 50U) / 100U) * 100U;
        if (f1 == tuned_100) {
            decoder->state.af_method_b = true;
            record_af_freq(decoder, f2, f2 < f1);
            return;
        }
        if (f2 == tuned_100) {
            decoder->state.af_method_b = true;
            record_af_freq(decoder, f1, f1 > f2);
            return;
        }
    }

    if (f1 > 0U && (tuned == 0U || f1 != ((tuned + 50U) / 100U) * 100U)) {
        record_af_freq(decoder, f1, false);
    }
    if (f2 > 0U && (tuned == 0U || f2 != ((tuned + 50U) / 100U) * 100U)) {
        record_af_freq(decoder, f2, false);
    }
}

static int find_or_add_eon(tuner_rds_decoder_t *decoder, uint16_t on_pi)
{
    if (on_pi == 0U) {
        return -1;
    }
    for (uint8_t i = 0U; i < decoder->state.eon_count; i++) {
        if (decoder->state.eon[i].pi == on_pi) {
            return (int)i;
        }
    }
    if (decoder->state.eon_count >= TUNER_RDS_EON_MAX) {
        return -1;
    }
    uint8_t idx = decoder->state.eon_count++;
    tuner_rds_eon_entry_t *e = &decoder->state.eon[idx];
    memset(e, 0, sizeof(*e));
    e->pi = on_pi;
    snprintf(e->pi_hex, sizeof(e->pi_hex), "%04X", (unsigned)on_pi);
    memset(decoder->eon_ps_buf[idx], ' ', 8);
    decoder->eon_ps_buf[idx][8] = '\0';
    return (int)idx;
}

static void decode_eon_14a(tuner_rds_decoder_t *decoder, const tef_rds_raw_t *raw,
                           bool a_ok, bool c_ok, bool d_ok)
{
    if (!a_ok || !c_ok || !d_ok || raw->block_d == 0U || raw->block_d == raw->block_a) {
        return;
    }
    bool clean = (raw->dec_error & 0xFF00U) == 0U;
    int idx = find_or_add_eon(decoder, raw->block_d);
    if (idx < 0) {
        return;
    }

    tuner_rds_eon_entry_t *e = &decoder->state.eon[idx];
    if ((raw->block_b & (1U << 4)) != 0U) {
        e->tp = true;
    }

    uint8_t variant = (uint8_t)(raw->block_b & 0x0FU);
    if (variant < 4U) {
        size_t pos = (size_t)variant * 2U;
        decoder->eon_ps_buf[idx][pos] = (char)(raw->block_c >> 8);
        decoder->eon_ps_buf[idx][pos + 1U] = (char)(raw->block_c & 0xFFU);
        decoder->eon_ps_buf[idx][8] = '\0';
        copy_clean_text(e->ps, sizeof(e->ps), decoder->eon_ps_buf[idx], 8);
    } else if (variant == 4U) {
        // AF Method A list for other network (take first valid FM code if mapped freq empty)
        uint32_t f1 = af_code_to_khz((uint8_t)(raw->block_c >> 8));
        uint32_t f2 = af_code_to_khz((uint8_t)(raw->block_c & 0xFFU));
        if (e->mapped_freq_khz == 0U) {
            if (f1 > 0U) e->mapped_freq_khz = f1;
            else if (f2 > 0U) e->mapped_freq_khz = f2;
        }
    } else if (variant >= 5U && variant <= 8U && clean) {
        // Mapped frequency pair: high byte = tuned TN frequency, low byte = ON mapped frequency.
        uint32_t tn_khz = af_code_to_khz((uint8_t)(raw->block_c >> 8));
        uint32_t on_khz = af_code_to_khz((uint8_t)(raw->block_c & 0xFFU));
        uint32_t tuned_100 = (decoder->tuned_freq_khz > 0U)
                                 ? (((decoder->tuned_freq_khz + 50U) / 100U) * 100U) : 0U;
        if (on_khz > 0U && (tuned_100 == 0U || tn_khz == tuned_100)) {
            e->mapped_freq_khz = on_khz;
        }
    } else if (variant == 13U) {
        e->pty = (uint8_t)((raw->block_c >> 11) & 0x1FU);
        e->has_pty = true;
        e->ta = (raw->block_c & 0x01U) != 0U;
        if (clean && e->tp && (e->ta || e->pty == 31U) && e->mapped_freq_khz > 0U) {
            decoder->state.eon_ta_active = true;
            decoder->state.eon_ta_freq_khz = e->mapped_freq_khz;
            decoder->state.eon_ta_pi = e->pi;
        } else if (decoder->state.eon_ta_active && decoder->state.eon_ta_pi == e->pi && !e->ta) {
            decoder->state.eon_ta_active = false;
        }
    }
}

static void decode_eon_14b(tuner_rds_decoder_t *decoder, const tef_rds_raw_t *raw,
                           bool a_ok, bool d_ok)
{
    if (!a_ok || !d_ok || raw->block_d == 0U || raw->block_d == raw->block_a) {
        return;
    }
    bool clean = (raw->dec_error & 0xFF00U) == 0U;
    int idx = find_or_add_eon(decoder, raw->block_d);
    if (idx < 0) {
        return;
    }
    tuner_rds_eon_entry_t *e = &decoder->state.eon[idx];
    e->tp = (raw->block_b & (1U << 4)) != 0U;
    e->ta = (raw->block_b & (1U << 3)) != 0U;
    if (clean && e->tp && e->ta && e->mapped_freq_khz > 0U) {
        decoder->state.eon_ta_active = true;
        decoder->state.eon_ta_freq_khz = e->mapped_freq_khz;
        decoder->state.eon_ta_pi = e->pi;
    } else if (decoder->state.eon_ta_active && decoder->state.eon_ta_pi == e->pi && !e->ta) {
        decoder->state.eon_ta_active = false;
    }
}

static void decode_long_ps_15a(tuner_rds_decoder_t *decoder, const tef_rds_raw_t *raw,
                               bool c_ok, bool d_ok)
{
    if (!c_ok || !d_ok) {
        return;
    }
    uint8_t seg = (uint8_t)(raw->block_b & 0x07U);
    size_t offset = (size_t)seg * 4U;
    decoder->lps_buffer[offset + 0U] = (char)(raw->block_c >> 8);
    decoder->lps_buffer[offset + 1U] = (char)(raw->block_c & 0xFFU);
    decoder->lps_buffer[offset + 2U] = (char)(raw->block_d >> 8);
    decoder->lps_buffer[offset + 3U] = (char)(raw->block_d & 0xFFU);
    decoder->lps_buffer[32] = '\0';
    decoder->lps_segments |= (uint8_t)(1U << seg);

    // Find the earliest received segment containing a 0x0D terminator.
    // All segments 0..cr_seg MUST be received before committing to avoid
    // publishing truncated/garbled text when 15A segments arrive out of order.
    int cr_seg = -1;
    for (uint8_t s = 0U; s < 8U; s++) {
        if ((decoder->lps_segments & (uint8_t)(1U << s)) == 0U) {
            continue;
        }
        if (raw_text_has_end(&decoder->lps_buffer[(size_t)s * 4U], 4U)) {
            cr_seg = (int)s;
            break;
        }
    }

    bool ready = false;
    size_t valid_bytes = 32U;
    if (cr_seg >= 0) {
        uint8_t req_mask = (uint8_t)((1U << ((unsigned)cr_seg + 1U)) - 1U);
        if ((decoder->lps_segments & req_mask) == req_mask) {
            ready = true;
            valid_bytes = (size_t)(cr_seg + 1) * 4U;
        }
    } else if (decoder->lps_segments == 0xFFU) {
        ready = true;
    }

    if (!ready) {
        return;
    }

    char candidate[33] = { 0 };
    copy_long_ps_utf8(candidate, sizeof(candidate), decoder->lps_buffer, valid_bytes);
    if (candidate[0] == '\0') {
        return;
    }
    if (decoder->mode == TUNER_RDS_MODE_STANDARD) {
        if (strcmp(decoder->lps_pending, candidate) == 0) {
            strncpy(decoder->state.long_ps, candidate, sizeof(decoder->state.long_ps) - 1U);
            decoder->state.long_ps[sizeof(decoder->state.long_ps) - 1U] = '\0';
            decoder->state.has_long_ps = true;
        } else {
            strncpy(decoder->lps_pending, candidate, sizeof(decoder->lps_pending) - 1U);
            decoder->lps_pending[sizeof(decoder->lps_pending) - 1U] = '\0';
        }
    } else {
        strncpy(decoder->state.long_ps, candidate, sizeof(decoder->state.long_ps) - 1U);
        decoder->state.long_ps[sizeof(decoder->state.long_ps) - 1U] = '\0';
        decoder->state.has_long_ps = true;
    }
}

static rds_raw_t *rds_raw_alloc(void)
{
#ifdef ESP_PLATFORM
    rds_raw_t *ctx = (rds_raw_t *)heap_caps_calloc(1, sizeof(rds_raw_t),
                                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (ctx == NULL) {
        ctx = (rds_raw_t *)calloc(1, sizeof(rds_raw_t));
    }
    return ctx;
#else
    return (rds_raw_t *)calloc(1, sizeof(rds_raw_t));
#endif
}

static void rds_raw_free(rds_raw_t *ctx)
{
    if (ctx == NULL) {
        return;
    }
    rds_raw_deinit(ctx);
#ifdef ESP_PLATFORM
    heap_caps_free(ctx);
#else
    free(ctx);
#endif
}

static void decode_oda_3a(tuner_rds_decoder_t *decoder, const tef_rds_raw_t *raw,
                          bool c_ok, bool d_ok)
{
    if (!d_ok || raw->block_d == 0U) {
        return;
    }
    const uint16_t aid = raw->block_d;
    const uint8_t agt = (uint8_t)(raw->block_b & 0x1FU);
    // Group code 0x00 (not carried in an ODA group) or 0x1F (temporary/reserved).
    const uint8_t group_idx = (agt == 0U || agt == 0x1FU) ? 0xFFU : agt;
    const uint16_t msg_bits = c_ok ? raw->block_c : 0U;

    int found = -1;
    for (uint8_t i = 0U; i < decoder->state.oda_count; i++) {
        if (decoder->state.oda[i].aid == aid) {
            found = (int)i;
            break;
        }
    }
    if (found >= 0) {
        if (group_idx != 0xFFU) {
            decoder->state.oda[found].group_idx = group_idx;
        }
        if (c_ok) {
            decoder->state.oda[found].msg_bits = msg_bits;
        }
    } else if (decoder->state.oda_count < TUNER_RDS_ODA_MAX) {
        uint8_t idx = decoder->state.oda_count++;
        decoder->state.oda[idx].aid = aid;
        decoder->state.oda[idx].group_idx = group_idx;
        decoder->state.oda[idx].msg_bits = msg_bits;
    }

    if (aid == TUNER_RDS_AID_RTPLUS) {
        decoder->state.has_rtplus = true;
        if (group_idx != 0xFFU && (group_idx & 1U) == 0U) {
            decoder->rtplus_carrier_group = group_idx;
            decoder->state.rtplus_group = group_idx;
        }
    } else if (aid == TUNER_RDS_AID_TMC) {
        decoder->state.has_tmc = true;
        if (group_idx != 0xFFU && (group_idx & 1U) == 0U) {
            decoder->tmc_carrier_group = group_idx;
        }
    }
}

static void decode_rtplus_group(tuner_rds_decoder_t *decoder, const tef_rds_raw_t *raw,
                                bool c_ok, bool d_ok)
{
    if (!c_ok || !d_ok) {
        return;
    }
    const bool toggle = (raw->block_b & (1U << 4)) != 0U;
    const bool running = (raw->block_b & (1U << 3)) != 0U;
    const uint8_t tag1 = (uint8_t)(((raw->block_b & 0x07U) << 3) | ((raw->block_c >> 13) & 0x07U));
    const uint8_t start1 = (uint8_t)((raw->block_c >> 7) & 0x3FU);
    const uint8_t len1 = (uint8_t)((raw->block_c >> 1) & 0x3FU);
    const uint8_t tag2 = (uint8_t)(((raw->block_c & 0x01U) << 5) | ((raw->block_d >> 11) & 0x1FU));
    const uint8_t start2 = (uint8_t)((raw->block_d >> 5) & 0x3FU);
    const uint8_t len2 = (uint8_t)(raw->block_d & 0x1FU);

    decoder->state.has_rtplus = true;
    decoder->state.rtplus_running = running;
    decoder->state.rtplus_toggle = toggle;
    decoder->rtplus_m_tag1 = tag1;
    decoder->rtplus_m_start1 = start1;
    decoder->rtplus_m_len1 = len1;
    decoder->rtplus_m_tag2 = tag2;
    decoder->rtplus_m_start2 = start2;
    decoder->rtplus_m_len2 = len2;
    decoder->rtplus_markers_valid = true;

    apply_rtplus_slice(decoder);
}

static void decode_tmc_group(tuner_rds_decoder_t *decoder, const tef_rds_raw_t *raw,
                             bool c_ok, bool d_ok)
{
    decoder->state.has_tmc = true;
    decoder->state.tmc_group_count++;

    if (!c_ok || !d_ok) {
        return;
    }
    const bool tuning_info = (raw->block_b & (1U << 4)) != 0U;
    const bool single_group = (raw->block_b & (1U << 3)) != 0U;
    const bool clean = (raw->dec_error & 0xFF00U) == 0U;
    // ALERT-C single-group user message (T=0, F=1) carries 11-bit event & 16-bit location.
    if (!tuning_info && single_group && clean) {
        const uint16_t event = (uint16_t)(raw->block_c & 0x07FFU);
        const uint16_t location = raw->block_d;
        if (event != 0U && location != 0U) {
            decoder->state.tmc_last_event = event;
            decoder->state.tmc_last_location = location;
            decoder->state.tmc_last_extent = (uint8_t)((raw->block_c >> 11) & 0x07U);
            decoder->state.tmc_last_direction = (raw->block_c & (1U << 14)) != 0U;
            decoder->state.tmc_has_msg = true;
        }
    }
}

static void reset_decoded_fields_only(tuner_rds_decoder_t *decoder)
{
    bool initialized = (decoder->magic == RDS_DECODER_MAGIC);
    tuner_rds_mode_t saved_mode = initialized ? decoder->mode : TUNER_RDS_MODE_STANDARD;
    rds_raw_t *saved_raw = initialized ? decoder->raw_ctx : NULL;
    uint32_t saved_freq = initialized ? decoder->tuned_freq_khz : 0U;
    memset(decoder, 0, sizeof(*decoder));
    decoder->magic = RDS_DECODER_MAGIC;
    decoder->mode = saved_mode;
    decoder->raw_ctx = saved_raw;
    decoder->tuned_freq_khz = saved_freq;
    decoder->state.mode = (uint8_t)saved_mode;
    decoder->rtplus_carrier_group = 0xFFU;
    decoder->tmc_carrier_group = 16U; // Default Group 8A
    reset_rt_buffer(decoder);
    reset_lps_buffer(decoder);
}

void tuner_rds_decoder_reset(tuner_rds_decoder_t *decoder)
{
    if (decoder == NULL) {
        return;
    }

    reset_decoded_fields_only(decoder);
    if (decoder->raw_ctx != NULL) {
        rds_raw_clear(decoder->raw_ctx);
    }
}

void tuner_rds_decoder_deinit(tuner_rds_decoder_t *decoder)
{
    if (decoder == NULL) {
        return;
    }
    if (decoder->magic == RDS_DECODER_MAGIC && decoder->raw_ctx != NULL) {
        rds_raw_free(decoder->raw_ctx);
        decoder->raw_ctx = NULL;
    }
    memset(decoder, 0, sizeof(*decoder));
    reset_rt_buffer(decoder);
    reset_lps_buffer(decoder);
}

void tuner_rds_decoder_set_mode(tuner_rds_decoder_t *decoder, tuner_rds_mode_t mode)
{
    if (decoder == NULL) {
        return;
    }
    if (decoder->magic != RDS_DECODER_MAGIC) {
        tuner_rds_decoder_reset(decoder);
    }
    if (mode > TUNER_RDS_MODE_RAW_DX) {
        mode = TUNER_RDS_MODE_STANDARD;
    }
    if (mode == TUNER_RDS_MODE_RAW_DX && decoder->raw_ctx == NULL) {
        decoder->raw_ctx = rds_raw_alloc();
        if (decoder->raw_ctx != NULL) {
            rds_raw_init(decoder->raw_ctx);
        }
    }
    if (decoder->mode != mode) {
        decoder->mode = mode;
        tuner_rds_decoder_reset(decoder);
    } else {
        decoder->state.mode = (uint8_t)mode;
    }
}

tuner_rds_mode_t tuner_rds_decoder_get_mode(const tuner_rds_decoder_t *decoder)
{
    if (decoder == NULL || decoder->magic != RDS_DECODER_MAGIC) {
        return TUNER_RDS_MODE_STANDARD;
    }
    return decoder->mode;
}

void tuner_rds_decoder_set_tuned_freq(tuner_rds_decoder_t *decoder, uint32_t freq_khz)
{
    if (decoder == NULL) {
        return;
    }
    if (decoder->magic != RDS_DECODER_MAGIC) {
        tuner_rds_decoder_reset(decoder);
    }
    decoder->tuned_freq_khz = freq_khz;
}

void tuner_rds_decoder_process(tuner_rds_decoder_t *decoder, const tef_rds_raw_t *raw)
{
    if (decoder == NULL || raw == NULL) {
        return;
    }
    if (decoder->magic != RDS_DECODER_MAGIC) {
        tuner_rds_decoder_reset(decoder);
    }

    if ((raw->status & RDS_STATUS_SYNC) == 0) {
        reset_decoded_fields_only(decoder);
        return;
    }

    decoder->state.synced = true;
    decoder->state.mode = (uint8_t)decoder->mode;
    if ((raw->status & RDS_STATUS_DATA_AVAIL) == 0 || (raw->status & RDS_STATUS_DATA_LOST) != 0) {
        return;
    }

    if (raw->block_a == decoder->previous_a
        && raw->block_b == decoder->previous_b
        && raw->block_c == decoder->previous_c
        && raw->block_d == decoder->previous_d) {
        return;
    }

    decoder->previous_a = raw->block_a;
    decoder->previous_b = raw->block_b;
    decoder->previous_c = raw->block_c;
    decoder->previous_d = raw->block_d;

    uint8_t err_a = block_error(raw->dec_error, 14);
    uint8_t err_b = block_error(raw->dec_error, 12);
    uint8_t err_c = block_error(raw->dec_error, 10);
    uint8_t err_d = block_error(raw->dec_error, 8);

    // Record per-block error histogram (0=clean, 1=repaired, 2=doubtful, 3=uncorrectable)
    decoder->stats.total_groups++;
    decoder->stats.block_total[0]++;
    decoder->stats.block_total[1]++;
    decoder->stats.block_total[2]++;
    decoder->stats.block_total[3]++;
    decoder->stats.block_err_bins[0][err_a & 3U]++;
    decoder->stats.block_err_bins[1][err_b & 3U]++;
    decoder->stats.block_err_bins[2][err_c & 3U]++;
    decoder->stats.block_err_bins[3][err_d & 3U]++;

    bool a_ok = block_ok(raw->dec_error, 14);
    bool b_ok = block_ok(raw->dec_error, 12);
    bool c_ok = block_ok(raw->dec_error, 10);
    bool d_ok = block_ok(raw->dec_error, 8);

    if (a_ok) {
        snprintf(decoder->state.pi, sizeof(decoder->state.pi), "%04X", raw->block_a);
        decoder->state.has_pi = true;
    }

    if (!b_ok) {
        return;
    }

    uint8_t group = (uint8_t)(raw->block_b >> 11);
    if (group < TUNER_RDS_GROUP_SLOTS) {
        decoder->stats.group_counts[group]++;
        tuner_rds_group_frame_t *frm = &decoder->stats.last_frame[group];
        frm->block_a = raw->block_a;
        frm->block_b = raw->block_b;
        frm->block_c = raw->block_c;
        frm->block_d = raw->block_d;
        frm->dec_error = raw->dec_error;
        frm->valid = true;
    }

    switch (group) {
    case 0:
    case 1: {
        decoder->state.pty = (uint8_t)((raw->block_b >> 5) & 0x1FU);
        decoder->state.has_pty = true;
        decoder->state.ta = (raw->block_b & (1U << 4)) != 0;
        decoder->state.has_ta = true;
        decoder->state.ms = (raw->block_b & (1U << 3)) != 0;
        decoder->state.has_ms = true;
        decoder->state.tp = (raw->block_b & (1U << 10)) != 0;
        decoder->state.has_tp = true;

        // Group 0A/0B Decoder Identification (DI) bit in block B bit 2, muxed by offset 0..3:
        // offset 0 -> Dynamic PTY (d3), 1 -> Compressed (d2), 2 -> Artificial Head (d1), 3 -> Stereo (d0).
        {
            uint8_t di_off = (uint8_t)(raw->block_b & 0x03U);
            uint8_t di_bit = (uint8_t)(1U << (3U - di_off));
            decoder->state.di_seen_mask |= di_bit;
            if ((raw->block_b & (1U << 2)) != 0U) {
                decoder->state.di_flags |= di_bit;
            } else {
                decoder->state.di_flags &= (uint8_t)~di_bit;
            }
        }

        // Group 0A (group == 0) carries two AF codes in block C (Method A or Method B).
        if (group == 0 && c_ok) {
            decode_af_pair(decoder, (uint8_t)(raw->block_c >> 8), (uint8_t)(raw->block_c & 0xFFU));
        }

        if (d_ok) {
            uint8_t offset = (uint8_t)(raw->block_b & 0x03U);
            if (offset == 0) {
                memset(decoder->ps_segments, 0, sizeof(decoder->ps_segments));
            }
            size_t pos = (size_t)offset * 2U;
            decoder->ps_buffer[pos] = (char)(raw->block_d >> 8);
            decoder->ps_buffer[pos + 1] = (char)(raw->block_d & 0xffU);
            decoder->ps_buffer[8] = '\0';
            decoder->ps_segments[offset] = true;

            if (all_ps_segments_ready(decoder)) {
                char ps[33] = {0};
                copy_clean_text(ps, sizeof(ps), decoder->ps_buffer, 8);
                if (ps[0] != '\0') {
                    if (strncmp(decoder->ps_pending, decoder->ps_buffer, 8) == 0) {
                        if (decoder->ps_stable_count < UINT8_MAX) {
                            decoder->ps_stable_count++;
                        }
                    } else {
                        memcpy(decoder->ps_pending, decoder->ps_buffer, 8);
                        decoder->ps_pending[8] = '\0';
                        decoder->ps_stable_count = 1;
                    }

                    uint8_t required_stable = (decoder->mode == TUNER_RDS_MODE_STANDARD)
                                                  ? RDS_PS_STABLE_REQUIRED : 1U;
                    if (decoder->ps_stable_count >= required_stable) {
                        copy_clean_text(decoder->state.ps, sizeof(decoder->state.ps), decoder->ps_buffer, 8);
                        decoder->state.has_ps = decoder->state.ps[0] != '\0';
                    }
                }
            }
        }
        break;
    }
    case 2: {
        // Group 1A Slow Labeling Codes: variant 0 = ECC, variant 1 = TMC ID;
        // Block D carries Program Item Number (PIN: day 1..31, hour 0..23, min 0..59).
        if (c_ok) {
            uint8_t variant = (uint8_t)((raw->block_c >> 12) & 0x07U);
            if (variant == 0U) {
                uint8_t ecc = (uint8_t)(raw->block_c & 0xFFU);
                if (ecc != 0x00U) {
                    decoder->state.ecc = ecc;
                    decoder->state.has_ecc = true;
                }
            } else if (variant == 1U) {
                decoder->state.has_tmc = true;
            }
        }
        if (d_ok) {
            uint8_t day = (uint8_t)((raw->block_d >> 11) & 0x1FU);
            uint8_t hour = (uint8_t)((raw->block_d >> 6) & 0x1FU);
            uint8_t min = (uint8_t)(raw->block_d & 0x3FU);
            if (day >= 1U && day <= 31U && hour <= 23U && min <= 59U) {
                decoder->state.pin_day = day;
                decoder->state.pin_hour = hour;
                decoder->state.pin_min = min;
                decoder->state.has_pin = true;
            }
        }
        break;
    }
    case 4: {
        if (!c_ok || !d_ok) {
            break;
        }

        bool ab = (raw->block_b & (1U << 4)) != 0;
        sync_rt_context(decoder, ab, false);

        size_t pos = (size_t)(raw->block_b & 0x0FU) * 4U;
        if (pos + 3U < 64U) {
            decoder->rt_buffer[pos] = (char)(raw->block_c >> 8);
            decoder->rt_buffer[pos + 1] = (char)(raw->block_c & 0xffU);
            decoder->rt_buffer[pos + 2] = (char)(raw->block_d >> 8);
            decoder->rt_buffer[pos + 3] = (char)(raw->block_d & 0xffU);
            decoder->rt_expected_segments = 16;
            decoder->rt_segments |= (uint16_t)(1U << (pos / 4U));
            if (raw_text_has_end(decoder->rt_buffer, pos + 4U) || all_rt_segments_ready(decoder)) {
                copy_clean_text(decoder->state.rt, sizeof(decoder->state.rt), decoder->rt_buffer, 64);
                copy_raw_rt_text(decoder->state.rt_raw, sizeof(decoder->state.rt_raw), decoder->rt_buffer, 64);
                decoder->state.has_rt = decoder->state.rt[0] != '\0';
                if (decoder->state.has_rt) {
                    apply_rtplus_slice(decoder);
                }
            }
        }
        break;
    }
    case 5: {
        if (!d_ok) {
            break;
        }

        bool ab = (raw->block_b & (1U << 4)) != 0;
        sync_rt_context(decoder, ab, true);

        size_t pos = (size_t)(raw->block_b & 0x0FU) * 2U;
        if (pos + 1U < 32U) {
            decoder->rt_buffer[pos] = (char)(raw->block_d >> 8);
            decoder->rt_buffer[pos + 1] = (char)(raw->block_d & 0xffU);
            decoder->rt_buffer[32] = '\0';
            decoder->rt_expected_segments = 16;
            decoder->rt_segments |= (uint16_t)(1U << (pos / 2U));
            if (raw_text_has_end(decoder->rt_buffer, pos + 2U) || all_rt_segments_ready(decoder)) {
                copy_clean_text(decoder->state.rt, sizeof(decoder->state.rt), decoder->rt_buffer, 32);
                copy_raw_rt_text(decoder->state.rt_raw, sizeof(decoder->state.rt_raw), decoder->rt_buffer, 32);
                decoder->state.has_rt = decoder->state.rt[0] != '\0';
                if (decoder->state.has_rt) {
                    apply_rtplus_slice(decoder);
                }
            }
        }
        break;
    }
    case 6: {
        // Group 3A: Open Data Applications (ODA) identification and group assignment.
        decode_oda_3a(decoder, raw, c_ok, d_ok);
        break;
    }
    case 8: {
        if (c_ok && d_ok) {
            decode_clock_time(decoder, raw);
        }
        break;
    }
    case 10: // 5A
    case 12: // 6A
    case 14: // 7A
    case 16: // 8A
    case 18: // 9A
    case 22: // 11A
    case 24: // 12A
    case 26: { // 13A
        // ODA carrier A-groups: RT+ (Group 11A or 3A-assigned group) and TMC (Group 8A).
        if (decoder->rtplus_carrier_group == group) {
            decode_rtplus_group(decoder, raw, c_ok, d_ok);
        }
        if (group == decoder->tmc_carrier_group) {
            // Avoid misclassifying 8A as TMC if 3A explicitly assigned 8A to another non-TMC ODA.
            bool claimed_by_other = false;
            for (uint8_t i = 0U; i < decoder->state.oda_count; i++) {
                if (decoder->state.oda[i].group_idx == group &&
                    decoder->state.oda[i].aid != TUNER_RDS_AID_TMC) {
                    claimed_by_other = true;
                    break;
                }
            }
            if (!claimed_by_other) {
                decode_tmc_group(decoder, raw, c_ok, d_ok);
            }
        }
        break;
    }
    case 20: {
        if (!c_ok || !d_ok) {
            break;
        }

        uint8_t offset = (uint8_t)(raw->block_b & 0x01U);
        if (offset == 0) {
            memset(decoder->ptyn_segments, 0, sizeof(decoder->ptyn_segments));
        }
        size_t pos = (size_t)offset * 4U;
        decoder->ptyn_buffer[pos] = (char)(raw->block_c >> 8);
        decoder->ptyn_buffer[pos + 1] = (char)(raw->block_c & 0xffU);
        decoder->ptyn_buffer[pos + 2] = (char)(raw->block_d >> 8);
        decoder->ptyn_buffer[pos + 3] = (char)(raw->block_d & 0xffU);
        decoder->ptyn_buffer[8] = '\0';
        decoder->ptyn_segments[offset] = true;

        if (all_ptyn_segments_ready(decoder)) {
            char ptyn[33] = {0};
            copy_clean_text(ptyn, sizeof(ptyn), decoder->ptyn_buffer, 8);
            set_text_if_not_empty(decoder->state.ptyn, sizeof(decoder->state.ptyn), ptyn);
            decoder->state.has_ptyn = decoder->state.ptyn[0] != '\0';
        }
        break;
    }
    case 28: {
        // Group 14A: Enhanced Other Networks (EON)
        decode_eon_14a(decoder, raw, a_ok, c_ok, d_ok);
        break;
    }
    case 29: {
        // Group 14B: EON fast TA switching
        decode_eon_14b(decoder, raw, a_ok, d_ok);
        break;
    }
    case 30: {
        // Group 15A: Long PS (32-byte UTF-8)
        decode_long_ps_15a(decoder, raw, c_ok, d_ok);
        break;
    }
    default:
        break;
    }
}

bool tuner_rds_decoder_process_raw_bits(tuner_rds_decoder_t *decoder, uint16_t status, uint32_t bits)
{
    if (decoder == NULL || (status & RDS_STATUS_SYNC) == 0U) {
        return false;
    }
    if (decoder->magic != RDS_DECODER_MAGIC) {
        tuner_rds_decoder_reset(decoder);
    }
    if (decoder->raw_ctx == NULL) {
        decoder->raw_ctx = rds_raw_alloc();
        if (decoder->raw_ctx == NULL) {
            return false;
        }
        rds_raw_init(decoder->raw_ctx);
    }
    if ((status & RDS_STATUS_RAW_LOST) != 0U) {
        rds_raw_reset(decoder->raw_ctx);
    }
    rds_raw_add(decoder->raw_ctx, bits);
    decoder->state.mode = (uint8_t)decoder->mode;
    if (rds_raw_synced(decoder->raw_ctx)) {
        decoder->state.synced = true;
    }

    bool emitted = false;
    rds_raw_group_t grp;
    while (rds_raw_get(decoder->raw_ctx, &grp)) {
        tef_rds_raw_t raw = {0};
        raw.status = RDS_STATUS_SYNC | RDS_STATUS_DATA_AVAIL;
        raw.block_a = grp.block[0];
        raw.block_b = grp.block[1];
        raw.block_c = grp.block[2];
        raw.block_d = grp.block[3];
        raw.dec_error = (uint16_t)((uint16_t)grp.errors << 8);
        if (rds_raw_pi_sure(decoder->raw_ctx, grp.block[0])) {
            raw.dec_error &= 0x3FFFU;
            decoder->state.pi_sure = true;
        }
        tuner_rds_decoder_process(decoder, &raw);
        emitted = true;
    }
    return emitted;
}

void tuner_rds_decoder_snapshot(const tuner_rds_decoder_t *decoder, tuner_rds_state_t *state)
{
    if (decoder == NULL || state == NULL) {
        return;
    }
    if (decoder->magic != RDS_DECODER_MAGIC) {
        memset(state, 0, sizeof(*state));
        return;
    }

    *state = decoder->state;
}

void tuner_rds_decoder_get_stats(const tuner_rds_decoder_t *decoder, tuner_rds_stats_t *stats)
{
    if (decoder == NULL || stats == NULL) {
        return;
    }
    if (decoder->magic != RDS_DECODER_MAGIC) {
        memset(stats, 0, sizeof(*stats));
        return;
    }
    *stats = decoder->stats;
}

// ---- EON TA auto-switch & 10-second return state machine -------------------

void tuner_eon_ta_init(tuner_eon_ta_tracker_t *tr)
{
    if (tr == NULL) {
        return;
    }
    memset(tr, 0, sizeof(*tr));
}

void tuner_eon_ta_set_enabled(tuner_eon_ta_tracker_t *tr, bool enabled)
{
    if (tr == NULL) {
        return;
    }
    tr->enabled = enabled;
    if (!enabled) {
        tr->state = TUNER_EON_TA_IDLE;
    }
}

void tuner_eon_ta_cancel(tuner_eon_ta_tracker_t *tr)
{
    if (tr == NULL) {
        return;
    }
    tr->state = TUNER_EON_TA_IDLE;
    tr->origin_freq_khz = 0U;
    tr->target_freq_khz = 0U;
    tr->target_pi = 0U;
    tr->target_ps[0] = '\0';
}

tuner_eon_ta_action_t tuner_eon_ta_step(tuner_eon_ta_tracker_t *tr,
                                        const tuner_rds_state_t *rds,
                                        uint8_t current_band,
                                        uint32_t current_freq_khz,
                                        uint32_t now_ms,
                                        uint32_t *out_target_freq_khz)
{
    if (out_target_freq_khz != NULL) {
        *out_target_freq_khz = 0U;
    }
    if (tr == NULL || rds == NULL) {
        return TUNER_EON_TA_ACT_NONE;
    }

    if (tr->state == TUNER_EON_TA_IDLE) {
        if (!tr->enabled || !rds->eon_ta_active || rds->eon_ta_freq_khz == 0U ||
            rds->eon_ta_freq_khz == current_freq_khz) {
            return TUNER_EON_TA_ACT_NONE;
        }
        tr->state = TUNER_EON_TA_SWITCHED;
        tr->origin_band = current_band;
        tr->origin_freq_khz = current_freq_khz;
        tr->target_freq_khz = rds->eon_ta_freq_khz;
        tr->target_pi = rds->eon_ta_pi;
        tr->target_ps[0] = '\0';
        for (uint8_t i = 0U; i < rds->eon_count; i++) {
            if (rds->eon[i].pi == rds->eon_ta_pi && rds->eon[i].ps[0] != '\0') {
                strncpy(tr->target_ps, rds->eon[i].ps, sizeof(tr->target_ps) - 1U);
                tr->target_ps[sizeof(tr->target_ps) - 1U] = '\0';
                break;
            }
        }
        tr->last_ta_seen_ms = now_ms;
        if (out_target_freq_khz != NULL) {
            *out_target_freq_khz = tr->target_freq_khz;
        }
        return TUNER_EON_TA_ACT_TUNE_TO_TA;
    }

    // TUNER_EON_TA_SWITCHED: refresh timer while TA flag stays asserted on target station.
    if (rds->has_ta && rds->ta) {
        tr->last_ta_seen_ms = now_ms;
        if (rds->has_ps && rds->ps[0] != '\0') {
            strncpy(tr->target_ps, rds->ps, sizeof(tr->target_ps) - 1U);
            tr->target_ps[sizeof(tr->target_ps) - 1U] = '\0';
        }
        return TUNER_EON_TA_ACT_NONE;
    }

    // Unsigned modular subtraction is 32-bit tick wrap-safe.
    if ((uint32_t)(now_ms - tr->last_ta_seen_ms) >= TUNER_EON_TA_RETURN_TIMEOUT_MS) {
        uint32_t origin = tr->origin_freq_khz;
        tr->state = TUNER_EON_TA_IDLE;
        tr->origin_freq_khz = 0U;
        tr->target_freq_khz = 0U;
        tr->target_pi = 0U;
        tr->target_ps[0] = '\0';
        if (out_target_freq_khz != NULL) {
            *out_target_freq_khz = origin;
        }
        return origin > 0U ? TUNER_EON_TA_ACT_RETURN_ORIGIN : TUNER_EON_TA_ACT_NONE;
    }

    return TUNER_EON_TA_ACT_NONE;
}

uint8_t tuner_eon_ta_remaining_sec(const tuner_eon_ta_tracker_t *tr, uint32_t now_ms)
{
    if (tr == NULL || tr->state != TUNER_EON_TA_SWITCHED) {
        return 0U;
    }
    uint32_t elapsed = (uint32_t)(now_ms - tr->last_ta_seen_ms);
    if (elapsed >= TUNER_EON_TA_RETURN_TIMEOUT_MS) {
        return 0U;
    }
    uint32_t rem_ms = TUNER_EON_TA_RETURN_TIMEOUT_MS - elapsed;
    return (uint8_t)((rem_ms + 999U) / 1000U);
}
