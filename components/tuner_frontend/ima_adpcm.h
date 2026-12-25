#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Stateless-per-packet stereo IMA-ADPCM (4:1) for 48 kHz 16-bit PCM.
// Each packet starts with a 16-byte header carrying both channel predictor
// states, followed by one payload byte per stereo frame: low nibble = left,
// high nibble = right. This lets a browser AudioWorklet decode every packet
// independently without permanent desynchronization after a dropped packet.

#define IMA_ADPCM_HEADER_BYTES 16U
#define IMA_ADPCM_MAX_FRAMES 65535U

typedef enum {
    IMA_ADPCM_OK = 0,
    IMA_ADPCM_ERR_ARG = -1,
    IMA_ADPCM_ERR_SIZE = -2,
    IMA_ADPCM_ERR_FORMAT = -3,
} ima_adpcm_err_t;

typedef struct {
    int32_t pred[2];
    int8_t index[2];
} ima_adpcm_state_t;

typedef struct {
    ima_adpcm_state_t state;
} ima_adpcm_encoder_t;

void ima_adpcm_encoder_init(ima_adpcm_encoder_t *enc);
void ima_adpcm_encoder_reset(ima_adpcm_encoder_t *enc);

// Encode `frames` interleaved stereo PCM16 frames. The block header stores the
// encoder state at the start of the block; encoder state advances across calls
// for continuous streaming. Returns total block bytes (header + frames) or a
// negative ima_adpcm_err_t.
int ima_adpcm_encode_block(ima_adpcm_encoder_t *enc, const int16_t *pcm,
                           size_t frames, uint8_t *out, size_t out_cap);

// Decode one self-contained block in a stateless manner. Returns decoded
// stereo frames or a negative ima_adpcm_err_t.
int ima_adpcm_decode_block(const uint8_t *in, size_t in_len,
                           int16_t *pcm_out, size_t frames_cap);

// Total encoded block size for `frames` stereo frames.
size_t ima_adpcm_encoded_size(size_t frames);

#ifdef __cplusplus
}
#endif
