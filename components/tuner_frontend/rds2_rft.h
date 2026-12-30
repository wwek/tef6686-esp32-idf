// IEC 62106-2 RDS2 Multi-Stream (Streams 1..3) & RFT Station Logo (AID 0xFF7F)
// segment reassembly, CRC-16/CCITT chunk verification, and cache module (pure C).
//
// NOTE: TEF6686 V205 DSP RDS2 multi-stream I2C capture hook is not yet wired and
// hardware-verified, so tef_capabilities_t.supports_rds2 intentionally remains
// false until end-to-end RF reception is validated on real V205 silicon.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RDS2_RFT_AID_LOGO      0xFF7FU
#define RDS2_RFT_MAX_FILE_SIZE 32768U  // Cap at 32 KB to protect PSRAM-less ESP32 heap

typedef struct {
    uint32_t stream_groups[4]; // Complete groups seen per stream 0..3
    uint32_t file_size;
    uint16_t segments_total;
    uint16_t segments_have;
    uint16_t chunks_ok;
    uint16_t chunks_bad;
    uint8_t file_id;
    uint8_t version;
    int8_t logo_pipe;          // -1 until assignment group arrives
    bool crc_enabled;
    bool complete;
    char mime_ext[8];          // "png", "jpg", or "bin"
} rds2_rft_status_t;

typedef struct {
    rds2_rft_status_t status;
    uint8_t crc_mode;          // 1=16 segs, 2=32 segs, 3=64 segs per chunk
    uint16_t chunk_count;
    uint8_t *payload;          // Dynamically allocated (<= 32 KB) only when RFT begins
    uint8_t *seg_got;          // Bitmap of received 5-byte segments
    uint8_t *crc_known;        // Bitmap of received chunk CRCs
    uint8_t *chunk_ok;         // Bitmap of verified chunks
    uint16_t *chunk_crcs;
} rds2_rft_ctx_t;

void rds2_rft_init(rds2_rft_ctx_t *ctx);
void rds2_rft_reset(rds2_rft_ctx_t *ctx);
// Feed a complete 4-block group from RDS2 stream 1..3.
void rds2_rft_process_group(rds2_rft_ctx_t *ctx, const uint16_t blocks[4], uint8_t stream);
void rds2_rft_get_status(const rds2_rft_ctx_t *ctx, rds2_rft_status_t *out);
const uint8_t *rds2_rft_get_payload(const rds2_rft_ctx_t *ctx, size_t *out_len);
uint16_t rds2_rft_crc16(const uint8_t *data, size_t len);
