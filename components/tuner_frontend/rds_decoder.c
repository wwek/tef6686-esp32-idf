#include "rds_decoder.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#define RDS_STATUS_SYNC      (1U << 15)
#define RDS_STATUS_RAW_LOST  (1U << 14)
#define RDS_STATUS_DATA_LOST (1U << 13)
#define RDS_STATUS_DATA_AVAIL (1U << 9)
#define RDS_PS_STABLE_REQUIRED 2U
#define RDS_DECODER_MAGIC    0x52445332UL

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

static void sync_rt_context(tuner_rds_decoder_t *decoder, bool ab, bool is_2b)
{
    if (!decoder->rt_ab_valid) {
        decoder->rt_ab = ab;
        decoder->rt_ab_valid = true;
    } else if (decoder->rt_ab != ab) {
        reset_rt_buffer(decoder);
        decoder->rt_ab = ab;
        decoder->state.rt[0] = '\0';
        decoder->state.has_rt = false;
    }

    if (!decoder->rt_group_valid) {
        decoder->rt_is_2b = is_2b;
        decoder->rt_group_valid = true;
    } else if (decoder->rt_is_2b != is_2b) {
        reset_rt_buffer(decoder);
        decoder->rt_is_2b = is_2b;
        decoder->state.rt[0] = '\0';
        decoder->state.has_rt = false;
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

static void record_af_code(tuner_rds_decoder_t *decoder, uint8_t code)
{
    // IEC 62106 FM AF codes: 1..204 map to 87.6..107.9 MHz.
    if (code < 1U || code > 204U) {
        return;
    }
    uint8_t count = decoder->state.af_count;
    for (uint8_t i = 0; i < count; i++) {
        if (decoder->af_codes[i] == code) {
            return;
        }
    }
    if (count < sizeof(decoder->af_codes)) {
        decoder->af_codes[count] = code;
        decoder->state.af_count = (uint8_t)(count + 1U);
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

static void reset_decoded_fields_only(tuner_rds_decoder_t *decoder)
{
    bool initialized = (decoder->magic == RDS_DECODER_MAGIC);
    tuner_rds_mode_t saved_mode = initialized ? decoder->mode : TUNER_RDS_MODE_STANDARD;
    rds_raw_t *saved_raw = initialized ? decoder->raw_ctx : NULL;
    memset(decoder, 0, sizeof(*decoder));
    decoder->magic = RDS_DECODER_MAGIC;
    decoder->mode = saved_mode;
    decoder->raw_ctx = saved_raw;
    decoder->state.mode = (uint8_t)saved_mode;
    reset_rt_buffer(decoder);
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

void tuner_rds_decoder_process(tuner_rds_decoder_t *decoder, const tef_rds_raw_t *raw)
{
    if (decoder == NULL || raw == NULL) {
        return;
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

        // Group 0A (group == 0) carries two AF codes in block C.
        if (group == 0 && c_ok) {
            record_af_code(decoder, (uint8_t)(raw->block_c >> 8));
            record_af_code(decoder, (uint8_t)(raw->block_c & 0xFFU));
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
        // Group 1A (version A) Slow Labeling Code variant 0 carries Extended Country Code (ECC).
        if (c_ok && (((raw->block_c >> 12) & 0x07U) == 0U)) {
            uint8_t ecc = (uint8_t)(raw->block_c & 0xFFU);
            if (ecc != 0x00U) {
                decoder->state.ecc = ecc;
                decoder->state.has_ecc = true;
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
                decoder->state.has_rt = decoder->state.rt[0] != '\0';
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
                decoder->state.has_rt = decoder->state.rt[0] != '\0';
            }
        }
        break;
    }
    case 8: {
        if (c_ok && d_ok) {
            decode_clock_time(decoder, raw);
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
    default:
        break;
    }
}

bool tuner_rds_decoder_process_raw_bits(tuner_rds_decoder_t *decoder, uint16_t status, uint32_t bits)
{
    if (decoder == NULL || (status & RDS_STATUS_SYNC) == 0U) {
        return false;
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

    *state = decoder->state;
}
