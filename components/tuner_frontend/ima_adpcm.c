#include "ima_adpcm.h"

#include <string.h>

static const int8_t s_index_table[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8,
};

static const int16_t s_step_table[89] = {
    7,     8,     9,     10,    11,    12,    13,    14,
    16,    17,    19,    21,    23,    25,    28,    31,
    34,    37,    41,    45,    50,    55,    60,    66,
    73,    80,    88,    97,    107,   118,   130,   143,
    157,   173,   190,   209,   230,   253,   279,   307,
    337,   371,   408,   449,   494,   544,   598,   658,
    724,   796,   876,   963,   1060,  1166,  1282,  1411,
    1552,  1707,  1878,  2066,  2272,  2499,  2749,  3024,
    3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,
    7132,  7845,  8630,  9493,  10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
    32767,
};

static int32_t clamp_pred(int32_t v)
{
    if (v > 32767) {
        return 32767;
    }
    if (v < -32768) {
        return -32768;
    }
    return v;
}

static int8_t clamp_index(int v)
{
    if (v < 0) {
        return 0;
    }
    if (v > 88) {
        return 88;
    }
    return (int8_t)v;
}

void ima_adpcm_encoder_init(ima_adpcm_encoder_t *enc)
{
    if (!enc) {
        return;
    }
    ima_adpcm_encoder_reset(enc);
}

void ima_adpcm_encoder_reset(ima_adpcm_encoder_t *enc)
{
    if (!enc) {
        return;
    }
    memset(enc, 0, sizeof(*enc));
}

size_t ima_adpcm_encoded_size(size_t frames)
{
    return IMA_ADPCM_HEADER_BYTES + frames;
}

static uint8_t ima_adpcm_encode_nibble(ima_adpcm_state_t *st, int ch,
                                       int16_t sample)
{
    int32_t pred = st->pred[ch];
    int index = st->index[ch];
    int32_t step = s_step_table[index];
    int32_t diff = (int32_t)sample - pred;
    uint8_t sign = 0;
    uint8_t code = 0;

    if (diff < 0) {
        sign = 8;
        diff = -diff;
    }
    if (diff >= step) {
        code |= 4;
        diff -= step;
    }
    if (diff >= (step >> 1)) {
        code |= 2;
        diff -= step >> 1;
    }
    if (diff >= (step >> 2)) {
        code |= 1;
    }

    int32_t delta = step >> 3;
    if (code & 4) {
        delta += step;
    }
    if (code & 2) {
        delta += step >> 1;
    }
    if (code & 1) {
        delta += step >> 2;
    }
    pred = sign ? (pred - delta) : (pred + delta);
    st->pred[ch] = clamp_pred(pred);
    st->index[ch] = clamp_index(index + s_index_table[sign | code]);
    return (uint8_t)(sign | code);
}

static int16_t ima_adpcm_decode_nibble(ima_adpcm_state_t *st, int ch,
                                       uint8_t nibble)
{
    int32_t pred = st->pred[ch];
    int index = st->index[ch];
    int32_t step = s_step_table[index];
    int32_t delta = step >> 3;

    if (nibble & 4) {
        delta += step;
    }
    if (nibble & 2) {
        delta += step >> 1;
    }
    if (nibble & 1) {
        delta += step >> 2;
    }
    if (nibble & 8) {
        pred -= delta;
    } else {
        pred += delta;
    }
    st->pred[ch] = clamp_pred(pred);
    st->index[ch] = clamp_index(index + s_index_table[nibble & 0x0F]);
    return (int16_t)st->pred[ch];
}

static void put_u16le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFU);
    p[1] = (uint8_t)((v >> 8) & 0xFFU);
}

static uint16_t get_u16le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

int ima_adpcm_encode_block(ima_adpcm_encoder_t *enc, const int16_t *pcm,
                           size_t frames, uint8_t *out, size_t out_cap)
{
    if (!enc || !pcm || !out || frames == 0 || frames > IMA_ADPCM_MAX_FRAMES) {
        return IMA_ADPCM_ERR_ARG;
    }
    if (out_cap < ima_adpcm_encoded_size(frames)) {
        return IMA_ADPCM_ERR_SIZE;
    }

    // Header captures the state before encoding so each block decodes
    // independently.
    out[0] = 'I';
    out[1] = 'A';
    out[2] = 'D';
    out[3] = 'P';
    out[4] = 1;
    out[5] = 0;
    put_u16le(out + 6, (uint16_t)frames);
    put_u16le(out + 8, (uint16_t)(int16_t)enc->state.pred[0]);
    out[10] = (uint8_t)enc->state.index[0];
    out[11] = 0;
    put_u16le(out + 12, (uint16_t)(int16_t)enc->state.pred[1]);
    out[14] = (uint8_t)enc->state.index[1];
    out[15] = 0;

    uint8_t *payload = out + IMA_ADPCM_HEADER_BYTES;
    for (size_t i = 0; i < frames; i++) {
        int16_t left = pcm[i * 2];
        int16_t right = pcm[i * 2 + 1];
        uint8_t nl = ima_adpcm_encode_nibble(&enc->state, 0, left);
        uint8_t nr = ima_adpcm_encode_nibble(&enc->state, 1, right);
        payload[i] = (uint8_t)((nl & 0x0F) | ((nr & 0x0F) << 4));
    }
    return (int)ima_adpcm_encoded_size(frames);
}

int ima_adpcm_decode_block(const uint8_t *in, size_t in_len,
                           int16_t *pcm_out, size_t frames_cap)
{
    if (!in || !pcm_out) {
        return IMA_ADPCM_ERR_ARG;
    }
    if (in_len < IMA_ADPCM_HEADER_BYTES) {
        return IMA_ADPCM_ERR_FORMAT;
    }
    if (in[0] != 'I' || in[1] != 'A' || in[2] != 'D' || in[3] != 'P' ||
        in[4] != 1) {
        return IMA_ADPCM_ERR_FORMAT;
    }

    size_t frames = get_u16le(in + 6);
    if (frames == 0 || in_len < ima_adpcm_encoded_size(frames)) {
        return IMA_ADPCM_ERR_FORMAT;
    }
    if (frames > frames_cap) {
        return IMA_ADPCM_ERR_SIZE;
    }

    uint8_t idx_l = in[10];
    uint8_t idx_r = in[14];
    if (idx_l > 88 || idx_r > 88) {
        return IMA_ADPCM_ERR_FORMAT;
    }

    ima_adpcm_state_t st;
    st.pred[0] = (int16_t)get_u16le(in + 8);
    st.index[0] = (int8_t)idx_l;
    st.pred[1] = (int16_t)get_u16le(in + 12);
    st.index[1] = (int8_t)idx_r;

    const uint8_t *payload = in + IMA_ADPCM_HEADER_BYTES;
    for (size_t i = 0; i < frames; i++) {
        uint8_t b = payload[i];
        pcm_out[i * 2] = ima_adpcm_decode_nibble(&st, 0, b & 0x0F);
        pcm_out[i * 2 + 1] = ima_adpcm_decode_nibble(&st, 1, (b >> 4) & 0x0F);
    }
    return (int)frames;
}
