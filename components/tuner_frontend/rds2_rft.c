#include "rds2_rft.h"

#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
static void *rft_calloc(size_t n, size_t sz)
{
    void *p = heap_caps_calloc(n, sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == NULL) {
        p = calloc(n, sz);
    }
    return p;
}
#else
static void *rft_calloc(size_t n, size_t sz)
{
    return calloc(n, sz);
}
#endif

static inline bool bm_get(const uint8_t *bm, uint16_t i)
{
    return (bm[i >> 3] & (uint8_t)(1U << (i & 7U))) != 0U;
}

static inline void bm_set(uint8_t *bm, uint16_t i, bool on)
{
    if (on) {
        bm[i >> 3] |= (uint8_t)(1U << (i & 7U));
    } else {
        bm[i >> 3] &= (uint8_t)~(1U << (i & 7U));
    }
}

// IEC 62106-2 Annex D CRC-16/CCITT (preset 0xFFFF, final bitwise invert).
uint16_t rds2_rft_crc16(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFU;
    for (size_t i = 0U; i < len; i++) {
        crc = (uint16_t)((crc >> 8) | (crc << 8));
        crc ^= data[i];
        crc ^= (uint16_t)((crc & 0xFFU) >> 4);
        crc ^= (uint16_t)(crc << 12);
        crc ^= (uint16_t)((crc & 0xFFU) << 5);
    }
    return (uint16_t)(crc ^ 0xFFFFU);
}

static void rft_free_buffers(rds2_rft_ctx_t *ctx)
{
    free(ctx->payload);
    free(ctx->seg_got);
    free(ctx->crc_known);
    free(ctx->chunk_ok);
    free(ctx->chunk_crcs);
    ctx->payload = NULL;
    ctx->seg_got = NULL;
    ctx->crc_known = NULL;
    ctx->chunk_ok = NULL;
    ctx->chunk_crcs = NULL;
    ctx->chunk_count = 0U;
}

void rds2_rft_init(rds2_rft_ctx_t *ctx)
{
    if (ctx == NULL) {
        return;
    }
    memset(ctx, 0, sizeof(*ctx));
    ctx->status.logo_pipe = -1;
    ctx->crc_mode = 1U;
}

void rds2_rft_reset(rds2_rft_ctx_t *ctx)
{
    if (ctx == NULL) {
        return;
    }
    rft_free_buffers(ctx);
    memset(&ctx->status, 0, sizeof(ctx->status));
    ctx->status.logo_pipe = -1;
    ctx->crc_mode = 1U;
}

static void rft_begin_file(rds2_rft_ctx_t *ctx, uint32_t file_size,
                           uint8_t version, uint8_t file_id, bool crc_on)
{
    rft_free_buffers(ctx);
    uint32_t saved_groups[4];
    memcpy(saved_groups, ctx->status.stream_groups, sizeof(saved_groups));
    int8_t saved_pipe = ctx->status.logo_pipe;

    memset(&ctx->status, 0, sizeof(ctx->status));
    memcpy(ctx->status.stream_groups, saved_groups, sizeof(saved_groups));
    ctx->status.logo_pipe = saved_pipe;
    ctx->status.file_size = file_size;
    ctx->status.version = version;
    ctx->status.file_id = file_id;
    ctx->status.crc_enabled = crc_on;
    ctx->crc_mode = (file_size <= 40960U) ? 1U : ((file_size <= 81920U) ? 2U : 3U);

    if (file_size == 0U || file_size > RDS2_RFT_MAX_FILE_SIZE) {
        return;
    }
    uint16_t segs = (uint16_t)((file_size + 4U) / 5U);
    uint16_t span = (uint16_t)(16U << (ctx->crc_mode - 1U));
    uint16_t chunks = (uint16_t)((segs + span - 1U) / span);

    ctx->payload = (uint8_t *)rft_calloc(file_size, 1U);
    ctx->seg_got = (uint8_t *)rft_calloc((segs + 7U) / 8U, 1U);
    ctx->crc_known = (uint8_t *)rft_calloc((chunks + 7U) / 8U, 1U);
    ctx->chunk_ok = (uint8_t *)rft_calloc((chunks + 7U) / 8U, 1U);
    ctx->chunk_crcs = (uint16_t *)rft_calloc(chunks, sizeof(uint16_t));
    if (!ctx->payload || !ctx->seg_got || !ctx->crc_known || !ctx->chunk_ok || !ctx->chunk_crcs) {
        rft_free_buffers(ctx);
        return;
    }
    ctx->status.segments_total = segs;
    ctx->chunk_count = chunks;
}

static void rft_check_chunk(rds2_rft_ctx_t *ctx, uint16_t chunk)
{
    if (!ctx->status.crc_enabled || chunk >= ctx->chunk_count ||
        !bm_get(ctx->crc_known, chunk) || bm_get(ctx->chunk_ok, chunk)) {
        return;
    }
    uint16_t span = (uint16_t)(16U << (ctx->crc_mode - 1U));
    uint16_t first = (uint16_t)(chunk * span);
    uint16_t last = (uint16_t)(first + span);
    if (last > ctx->status.segments_total) {
        last = ctx->status.segments_total;
    }
    if (first >= ctx->status.segments_total) {
        return;
    }
    for (uint16_t s = first; s < last; s++) {
        if (!bm_get(ctx->seg_got, s)) {
            return;
        }
    }
    uint32_t byte_off = (uint32_t)first * 5U;
    uint32_t byte_len = (uint32_t)(last - first) * 5U;
    if (byte_off + byte_len > ctx->status.file_size) {
        byte_len = ctx->status.file_size - byte_off;
    }
    uint16_t calc = rds2_rft_crc16(ctx->payload + byte_off, byte_len);
    if (calc == ctx->chunk_crcs[chunk]) {
        bm_set(ctx->chunk_ok, chunk, true);
        ctx->status.chunks_ok++;
    } else {
        for (uint16_t s = first; s < last; s++) {
            bm_set(ctx->seg_got, s, false);
        }
        ctx->status.segments_have = (uint16_t)(ctx->status.segments_have - (last - first));
        ctx->status.chunks_bad++;
    }
}

static void rft_check_complete(rds2_rft_ctx_t *ctx)
{
    if (ctx->status.complete || ctx->status.segments_total == 0U ||
        ctx->status.segments_have < ctx->status.segments_total) {
        return;
    }
    if (ctx->status.crc_enabled && ctx->status.chunks_ok < ctx->chunk_count) {
        return;
    }
    ctx->status.complete = true;
    if (ctx->payload != NULL && ctx->status.file_size >= 2U) {
        if (ctx->payload[0] == 0x89U && ctx->payload[1] == 0x50U) {
            strcpy(ctx->status.mime_ext, "png");
        } else if (ctx->payload[0] == 0xFFU && ctx->payload[1] == 0xD8U) {
            strcpy(ctx->status.mime_ext, "jpg");
        } else {
            strcpy(ctx->status.mime_ext, "bin");
        }
    }
}

void rds2_rft_process_group(rds2_rft_ctx_t *ctx, const uint16_t blocks[4], uint8_t stream)
{
    if (ctx == NULL || blocks == NULL || stream > 3U) {
        return;
    }
    ctx->status.stream_groups[stream]++;

    // Type-C tunneling header (IEC 62106-2): MSB of block A indicates Function Header
    // Assignment group (fn = 0x00, AID in block D = 0xFF7F) binds pipe & file metadata.
    uint8_t fn = (uint8_t)((blocks[0] >> 8) & 0xFFU);
    if (fn == 0x00U && blocks[3] == RDS2_RFT_AID_LOGO) {
        int8_t pipe = (int8_t)(blocks[0] & 0x0FU);
        uint8_t variant = (uint8_t)((blocks[1] >> 12) & 0x0FU);
        ctx->status.logo_pipe = pipe;
        if (variant == 0U) {
            // Variant 0 carries file metadata: crc(1b), version(3b), file_id(6b), size(18b)
            bool crc_on = ((blocks[1] >> 11) & 0x01U) != 0U;
            uint8_t ver = (uint8_t)((blocks[1] >> 8) & 0x07U);
            uint8_t fid = (uint8_t)((blocks[1] >> 2) & 0x3FU);
            uint32_t fsize = (((uint32_t)(blocks[1] & 0x03U)) << 16) | (uint32_t)blocks[2];
            if (fsize != ctx->status.file_size || ver != ctx->status.version ||
                fid != ctx->status.file_id || ctx->payload == NULL) {
                rft_begin_file(ctx, fsize, ver, fid, crc_on);
            }
        }
        return;
    }

    // RFT pipe data / CRC group: fn == (0x40 | pipe)
    if (ctx->status.logo_pipe < 0 || ctx->payload == NULL || ctx->status.complete) {
        return;
    }
    if (fn != (uint8_t)(0x40U | (uint8_t)ctx->status.logo_pipe)) {
        return;
    }

    bool is_crc_group = ((blocks[0] & 0x80U) != 0U);
    if (is_crc_group) {
        // CRC chunk group: chunk index in blocks[1], CRC-16 in blocks[2]
        uint16_t chunk = (uint16_t)(blocks[1] & 0x03FFU);
        if (chunk < ctx->chunk_count) {
            ctx->chunk_crcs[chunk] = blocks[2];
            bm_set(ctx->crc_known, chunk, true);
            rft_check_chunk(ctx, chunk);
            rft_check_complete(ctx);
        }
        return;
    }

    // 5-byte data segment: 15-bit segment index across blocks[0] low bits + blocks[1] high bits
    uint16_t seg = (uint16_t)((((uint16_t)(blocks[0] & 0x7FU)) << 8) | (blocks[1] >> 8));
    if (seg >= ctx->status.segments_total) {
        return;
    }
    if (!bm_get(ctx->seg_got, seg)) {
        uint8_t bytes[5] = {
            (uint8_t)(blocks[1] & 0xFFU),
            (uint8_t)(blocks[2] >> 8),
            (uint8_t)(blocks[2] & 0xFFU),
            (uint8_t)(blocks[3] >> 8),
            (uint8_t)(blocks[3] & 0xFFU),
        };
        uint32_t base = (uint32_t)seg * 5U;
        for (uint32_t k = 0U; k < 5U && (base + k) < ctx->status.file_size; k++) {
            ctx->payload[base + k] = bytes[k];
        }
        bm_set(ctx->seg_got, seg, true);
        ctx->status.segments_have++;

        uint16_t span = (uint16_t)(16U << (ctx->crc_mode - 1U));
        rft_check_chunk(ctx, (uint16_t)(seg / span));
        rft_check_complete(ctx);
    }
}

void rds2_rft_get_status(const rds2_rft_ctx_t *ctx, rds2_rft_status_t *out)
{
    if (out == NULL) {
        return;
    }
    if (ctx == NULL) {
        memset(out, 0, sizeof(*out));
        out->logo_pipe = -1;
        return;
    }
    *out = ctx->status;
}

const uint8_t *rds2_rft_get_payload(const rds2_rft_ctx_t *ctx, size_t *out_len)
{
    if (out_len != NULL) {
        *out_len = 0U;
    }
    if (ctx == NULL || !ctx->status.complete || ctx->payload == NULL) {
        return NULL;
    }
    if (out_len != NULL) {
        *out_len = ctx->status.file_size;
    }
    return ctx->payload;
}
