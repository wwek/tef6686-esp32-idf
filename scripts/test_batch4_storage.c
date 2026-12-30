// Host unit tests for Batch 4 Layer 1 storage/protocol modules:
//  - eibi_db: streaming EiBi parser, compact binary packer, window/midnight/DOW lookup
//  - dx_logbook: 4 Flash-wear shields (manual/DX-only, RAM dedup, O_APPEND, 128KB/1000-row cap)
//  - rds2_rft: IEC 62106-2 RDS2 Streams 1-3 + RFT Station Logo 5B reassembly & CRC-16
#include "dx_logbook.h"
#include "eibi_db.h"
#include "rds2_rft.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int s_passed = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

typedef struct {
    char buf[1024];
    size_t len;
    bool abort_first;
} exp_ctx_t;

static bool exp_collect_cb(const char *data, size_t len, void *ctx)
{
    exp_ctx_t *ec = (exp_ctx_t *)ctx;
    if (ec->abort_first) {
        return false;
    }
    if (ec->len + len >= sizeof(ec->buf)) {
        return false;
    }
    memcpy(ec->buf + ec->len, data, len);
    ec->len += len;
    ec->buf[ec->len] = '\0';
    return true;
}

static int test_eibi_db(void)
{
    const char *path = "/tmp/test_batch4_eibi.bin";
    (void)unlink(path);

    FILE *fp = fopen(path, "wb");
    CHECK(fp != NULL);
    eibi_builder_t *b = eibi_builder_create(fp);
    CHECK(b != NULL);

    // Official eibi.txt fixed-column layout:
    // col 0..13 freq, 14..22 HHMM-HHMM, 24..29 days, 30..33 ITU, 34..56 station, 57..62 lang, 63..71 target
    //                 012345678901234567890123456789012345678901234567890123456789012345678901
    const char *lines[] = {
        "EiBi A26 Shortwave Schedule - Updated: May 12, 2026",
        "------------------------------------------------------------------------",
        "153           0000-2400       ROU Antena Satelor         RO    Eu",
        "5900          0600-0900 1-5   CHN Voice of China         M     CHN",
        "6070          0000-2400       CAN CFRX Toronto           E     NAm",
        "6070          1200-1400       GBR BBC World Service      E     As",
        "6070          2200-0200 Sa,Su D   Channel 292 \334ber       G     Eu",
        "9550          1000-1500 Mo-Fr JPN NHK World Japan        J     EAs",
        "bad line without valid frequency",
    };
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
        (void)eibi_builder_feed_line(b, lines[i], strlen(lines[i]));
    }

    uint32_t rec_cnt = 0;
    CHECK(eibi_builder_finish(b, &rec_cnt));
    eibi_builder_destroy(b);
    fclose(fp);
    CHECK(rec_cnt == 6U);

    eibi_status_t st;
    CHECK(eibi_read_status(path, &st));
    CHECK(st.available && st.records == 6U && strcmp(st.season, "A26") == 0);

    // 1) Time window match returns active broadcasters (BBC 1200-1400 & 24h CFRX)
    eibi_match_t matches[4];
    size_t n = eibi_lookup_file(path, 6070U, 13 * 60 + 15, 2, matches, 4U);
    CHECK(n == 2U);
    bool saw_bbc = false, saw_cfrx = false;
    for (size_t i = 0; i < n; i++) {
        if (strstr(matches[i].name, "BBC World Service") != NULL) {
            saw_bbc = true;
            CHECK(strcmp(matches[i].itu, "GBR") == 0);
            char wbuf[12];
            eibi_format_window(matches[i].start_min, matches[i].end_min, wbuf, sizeof(wbuf));
            CHECK(strcmp(wbuf, "1200-1400") == 0);
        }
        if (strstr(matches[i].name, "CFRX Toronto") != NULL) saw_cfrx = true;
    }
    CHECK(saw_bbc && saw_cfrx);

    // 2) Midnight wrap match on Saturday 23:30 (dow_mon0=5) & Sunday 01:15 (dow_mon0=6)
    // Latin-1 octal \334 (0xDC = U-umlaut) folded to ASCII 'U'
    n = eibi_lookup_file(path, 6070U, 23 * 60 + 30, 5, matches, 4U);
    CHECK(n >= 1U);
    bool saw_292 = false;
    for (size_t i = 0; i < n; i++) {
        if (strstr(matches[i].name, "Channel 292 Uber") != NULL) saw_292 = true;
    }
    CHECK(saw_292);

    n = eibi_lookup_file(path, 6070U, 1 * 60 + 15, 6, matches, 4U);
    saw_292 = false;
    for (size_t i = 0; i < n; i++) {
        if (strstr(matches[i].name, "Channel 292 Uber") != NULL) saw_292 = true;
    }
    CHECK(saw_292);

    // 3) On Wednesday 23:30 (dow_mon0=2), Sa,Su Channel 292 is inactive -> only 24h CFRX
    n = eibi_lookup_file(path, 6070U, 23 * 60 + 30, 2, matches, 4U);
    CHECK(n == 1U && strstr(matches[0].name, "CFRX Toronto") != NULL);

    // 4) Weekday range 1-5 & Mo-Fr
    CHECK(eibi_lookup_file(path, 5900U, 7 * 60 + 30, 0, matches, 4U) == 1U);
    CHECK(strstr(matches[0].name, "Voice of China") != NULL);
    CHECK(eibi_lookup_file(path, 5900U, 7 * 60 + 30, 5, matches, 4U) == 0U);

    CHECK(eibi_lookup_file(path, 9550U, 12 * 60, 4, matches, 4U) == 1U);
    CHECK(strstr(matches[0].name, "NHK World Japan") != NULL);
    CHECK(eibi_lookup_file(path, 9550U, 12 * 60, 6, matches, 4U) == 0U);

    // 5) Clock-unknown fallback (minute_utc < 0) still identifies frequency
    CHECK(eibi_lookup_file(path, 153U, -1, 0, matches, 4U) == 1U);
    CHECK(strstr(matches[0].name, "Antena Satelor") != NULL);

    // 6) Unknown frequency returns 0 cleanly
    CHECK(eibi_lookup_file(path, 12345U, 12 * 60, 2, matches, 4U) == 0U);

    // 7) P1-1 regression: enforce EIBI_MAX_RECORDS / EIBI_MAX_FILE_BYTES hard cap
    (void)unlink(path);
    fp = fopen(path, "wb");
    CHECK(fp != NULL);
    b = eibi_builder_create(fp);
    CHECK(b != NULL);
    bool hit_limit = false;
    for (uint32_t i = 0U; i <= EIBI_MAX_RECORDS + 10U; i++) {
        char bigline[96];
        snprintf(bigline, sizeof(bigline),
                 "%-14u0000-2400       GBR TestStation            E     Eu",
                 (unsigned)(5000U + (i % 10000U)));
        if (!eibi_builder_feed_line(b, bigline, strlen(bigline))) {
            hit_limit = eibi_builder_quota_exceeded(b);
            break;
        }
    }
    eibi_builder_destroy(b);
    fclose(fp);
    CHECK(hit_limit);

    (void)unlink(path);
    s_passed++;
    return 0;
}

static int test_dx_logbook(void)
{
    const char *path = "/tmp/test_batch4_logbook.csv";
    (void)unlink(path);

    dx_logbook_t *lb = calloc(1, sizeof(dx_logbook_t));
    CHECK(lb != NULL);
    CHECK(dx_logbook_open(lb, path));

    // Shield 2: RAM dedup skips duplicate (band, freq, pi) without extra flash write
    dx_log_entry_t e1 = {
        .utc = "2026-05-12 13:41:00",
        .band = "FM",
        .freq_khz = 98500U,
        .level_db10 = 625,
        .pi = "D3A1",
        .ps = "WDR 2",
        .long_ps = "WDR 2 Rhein-Ruhr",
        .info = "Now Playing, \"DX\" Radio",
    };
    CHECK(dx_logbook_append(lb, &e1) == DX_LOG_OK);
    dx_log_stats_t st;
    dx_logbook_stats(lb, &st);
    uint32_t bytes_after_1 = st.bytes;
    CHECK(st.entries == 1U);

    CHECK(dx_logbook_append(lb, &e1) == DX_LOG_DUPLICATE);
    dx_logbook_stats(lb, &st);
    CHECK(st.entries == 1U && st.bytes == bytes_after_1 && st.dedup_skipped == 1U);

    // Different station on SW
    dx_log_entry_t e2 = {
        .utc = "2026-05-12 13:45:00",
        .band = "SW",
        .freq_khz = 6070U,
        .level_db10 = 465,
        .pi = "",
        .ps = "",
        .long_ps = "",
        .info = "BBC World Service",
    };
    CHECK(dx_logbook_append(lb, &e2) == DX_LOG_OK);

    // Read recent returns newest first and preserves RFC 4180 escaped commas/quotes
    dx_log_entry_t recent[4];
    size_t n = dx_logbook_read_recent(lb, recent, 4U);
    CHECK(n == 2U);
    CHECK(recent[0].freq_khz == 6070U && strcmp(recent[0].band, "SW") == 0);
    CHECK(recent[1].freq_khz == 98500U && strcmp(recent[1].pi, "D3A1") == 0);
    CHECK(strcmp(recent[1].ps, "WDR 2") == 0);
    CHECK(strcmp(recent[1].info, "Now Playing, \"DX\" Radio") == 0);

    // UDP JSON payload formatting check
    char udp_json[280];
    size_t jlen = dx_logbook_format_udp_json(&e1, udp_json, sizeof(udp_json));
    CHECK(jlen > 20U);
    CHECK(strstr(udp_json, "\"pi\":\"D3A1\"") != NULL);
    CHECK(strstr(udp_json, "\"freq_khz\":98500") != NULL);

    // Shield 4a: Hard 1000-entry quota cap
    for (uint32_t i = 0U; i < DX_LOGBOOK_MAX_ENTRIES + 5U; i++) {
        dx_log_entry_t ei;
        memset(&ei, 0, sizeof(ei));
        snprintf(ei.utc, sizeof(ei.utc), "2026-05-12 14:00:00");
        snprintf(ei.band, sizeof(ei.band), "FM");
        ei.freq_khz = 87500U + i;
        ei.level_db10 = 400;
        snprintf(ei.pi, sizeof(ei.pi), "%04X", (unsigned)(0x1000U + i));
        snprintf(ei.ps, sizeof(ei.ps), "S%04u", (unsigned)i);
        dx_log_result_t r = dx_logbook_append(lb, &ei);
        if (i < DX_LOGBOOK_MAX_ENTRIES - 2U) {
            CHECK(r == DX_LOG_OK);
        } else {
            CHECK(r == DX_LOG_ERR_QUOTA);
        }
    }
    dx_logbook_stats(lb, &st);
    CHECK(st.entries == DX_LOGBOOK_MAX_ENTRIES);
    CHECK(st.bytes <= DX_LOGBOOK_MAX_BYTES);

    // Clear resets CSV & RAM dedup cache
    CHECK(dx_logbook_clear(lb));
    dx_logbook_stats(lb, &st);
    CHECK(st.entries == 0U);
    CHECK(dx_logbook_append(lb, &e1) == DX_LOG_OK);

    // Shield 4b: Hard 128 KB byte-cap with long info lines
    CHECK(dx_logbook_clear(lb));
    uint32_t added = 0;
    bool hit_byte_cap = false;
    for (uint32_t i = 0U; i < 1000U; i++) {
        dx_log_entry_t big;
        memset(&big, 0, sizeof(big));
        snprintf(big.utc, sizeof(big.utc), "2026-05-12 15:00:00");
        snprintf(big.band, sizeof(big.band), "FM");
        big.freq_khz = 88000U + i;
        big.level_db10 = 550;
        snprintf(big.pi, sizeof(big.pi), "%04X", (unsigned)(0x2000U + i));
        snprintf(big.ps, sizeof(big.ps), "BIG%04u", (unsigned)i);
        memset(big.long_ps, 'L', 30U);
        memset(big.info, 'X', 60U);
        dx_log_result_t r = dx_logbook_append(lb, &big);
        if (r == DX_LOG_ERR_QUOTA) {
            hit_byte_cap = true;
            break;
        }
        CHECK(r == DX_LOG_OK);
        added++;
    }
    CHECK(hit_byte_cap && added < DX_LOGBOOK_MAX_ENTRIES);
    dx_logbook_stats(lb, &st);
    CHECK(st.bytes <= DX_LOGBOOK_MAX_BYTES);

    // P1-2 regression: CSV formula injection neutralization on untrusted RF fields
    // while preserving negative numeric level_dbf values.
    dx_log_entry_t evil = {
        .utc = "2026-05-12 16:00:00",
        .band = "FM",
        .freq_khz = 101500U,
        .level_db10 = -55,
        .pi = "ABCD",
        .ps = "=CMD|'x'!A0",
        .long_ps = "  +1+1",
        .info = "@SUM(1,2)",
    };
    char csv_line[256];
    CHECK(dx_logbook_format_csv_line(&evil, csv_line, sizeof(csv_line)) > 0U);
    CHECK(strstr(csv_line, ",-5.5,") != NULL);
    CHECK(strstr(csv_line, ",'=CMD|'x'!A0,") != NULL);
    CHECK(strstr(csv_line, ",'  +1+1,") != NULL);
    CHECK(strstr(csv_line, ",\"'@SUM(1,2)\"\n") != NULL);

    // Leading tab/minus neutralized and quoted cleanly
    dx_log_entry_t evil2 = evil;
    strcpy(evil2.ps, "\tTAB");
    strcpy(evil2.long_ps, "-2+3");
    CHECK(dx_logbook_format_csv_line(&evil2, csv_line, sizeof(csv_line)) > 0U);
    CHECK(strstr(csv_line, ",\"'\tTAB\",") != NULL);
    CHECK(strstr(csv_line, ",'-2+3,") != NULL);

    // P1-3 regression: export CSV callback matches unified header on empty and non-empty files
    CHECK(dx_logbook_clear(lb));
    exp_ctx_t ec;
    memset(&ec, 0, sizeof(ec));
    CHECK(dx_logbook_export_csv(lb, exp_collect_cb, &ec));
    CHECK(strcmp(ec.buf, dx_logbook_csv_header()) == 0);

    CHECK(dx_logbook_append(lb, &evil) == DX_LOG_OK);
    memset(&ec, 0, sizeof(ec));
    CHECK(dx_logbook_export_csv(lb, exp_collect_cb, &ec));
    CHECK(strncmp(ec.buf, dx_logbook_csv_header(), strlen(dx_logbook_csv_header())) == 0);
    CHECK(strstr(ec.buf, "'=CMD|'x'!A0") != NULL);

    // Aborting callback stops cleanly and returns false
    memset(&ec, 0, sizeof(ec));
    ec.abort_first = true;
    CHECK(!dx_logbook_export_csv(lb, exp_collect_cb, &ec));

    free(lb);
    (void)unlink(path);
    s_passed++;
    return 0;
}

static int test_rds2_rft(void)
{
    rds2_rft_ctx_t ctx;
    rds2_rft_init(&ctx);

    // 10-byte PNG-signature payload (2 segments of 5 bytes, 1 CRC chunk)
    const uint8_t logo_payload[10] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x42, 0x99
    };
    uint16_t good_crc = rds2_rft_crc16(logo_payload, sizeof(logo_payload));

    // Step 1: Oversize file (>32 KB heap cap) is rejected safely without allocation
    uint16_t huge_hdr[4] = {
        (uint16_t)(0x0000U | 2U),
        (uint16_t)((1U << 11) | (1U << 8) | (1U << 2) | 1U),
        100U,
        RDS2_RFT_AID_LOGO,
    };
    rds2_rft_process_group(&ctx, huge_hdr, 1U);
    CHECK(ctx.payload == NULL);
    CHECK(ctx.status.stream_groups[1] == 1U);

    // Step 2: Announce valid 10-byte logo on pipe 2 with CRC enabled
    uint16_t meta_grp[4] = {
        (uint16_t)(0x0000U | 2U),
        (uint16_t)((1U << 11) | (2U << 8) | (5U << 2) | 0U),
        (uint16_t)sizeof(logo_payload),
        RDS2_RFT_AID_LOGO,
    };
    rds2_rft_process_group(&ctx, meta_grp, 1U);
    CHECK(ctx.status.logo_pipe == 2);
    CHECK(ctx.status.file_size == sizeof(logo_payload));
    CHECK(ctx.status.segments_total == 2U);

    // Step 3: Send CRC group for chunk 0
    uint16_t crc_grp[4] = {
        (uint16_t)(((0x40U | 2U) << 8) | 0x80U),
        0U,
        good_crc,
        0U,
    };
    rds2_rft_process_group(&ctx, crc_grp, 2U);
    CHECK(ctx.status.stream_groups[2] == 1U);

    // Step 4: Send corrupted segment 0 + valid segment 1 -> chunk CRC mismatch resets segments
    uint16_t bad_seg0[4] = {
        (uint16_t)((0x40U | 2U) << 8),
        (uint16_t)((0U << 8) | (logo_payload[0] ^ 0xFFU)),
        (uint16_t)((logo_payload[1] << 8) | logo_payload[2]),
        (uint16_t)((logo_payload[3] << 8) | logo_payload[4]),
    };
    uint16_t seg1[4] = {
        (uint16_t)((0x40U | 2U) << 8),
        (uint16_t)((1U << 8) | logo_payload[5]),
        (uint16_t)((logo_payload[6] << 8) | logo_payload[7]),
        (uint16_t)((logo_payload[8] << 8) | logo_payload[9]),
    };
    rds2_rft_process_group(&ctx, bad_seg0, 2U);
    rds2_rft_process_group(&ctx, seg1, 3U);
    CHECK(!ctx.status.complete);
    CHECK(ctx.status.chunks_bad == 1U);
    CHECK(ctx.status.segments_have == 0U);

    // Step 5: Re-transmit clean segment 0 & segment 1 -> chunk verified, PNG complete
    uint16_t seg0[4] = {
        (uint16_t)((0x40U | 2U) << 8),
        (uint16_t)((0U << 8) | logo_payload[0]),
        (uint16_t)((logo_payload[1] << 8) | logo_payload[2]),
        (uint16_t)((logo_payload[3] << 8) | logo_payload[4]),
    };
    rds2_rft_process_group(&ctx, seg0, 2U);
    rds2_rft_process_group(&ctx, seg1, 3U);

    rds2_rft_status_t st;
    rds2_rft_get_status(&ctx, &st);
    CHECK(st.complete);
    CHECK(st.chunks_ok == 1U);
    CHECK(strcmp(st.mime_ext, "png") == 0);
    CHECK(st.stream_groups[3] == 2U);

    size_t plen = 0U;
    const uint8_t *pdata = rds2_rft_get_payload(&ctx, &plen);
    CHECK(pdata != NULL && plen == sizeof(logo_payload));
    CHECK(memcmp(pdata, logo_payload, sizeof(logo_payload)) == 0);

    rds2_rft_reset(&ctx);
    CHECK(rds2_rft_get_payload(&ctx, &plen) == NULL && plen == 0U);
    s_passed++;
    return 0;
}

int main(void)
{
    if (test_eibi_db() != 0) return 1;
    if (test_dx_logbook() != 0) return 1;
    if (test_rds2_rft() != 0) return 1;
    printf("ALL %d Batch 4 storage/protocol unit tests PASSED\n", s_passed);
    return 0;
}
