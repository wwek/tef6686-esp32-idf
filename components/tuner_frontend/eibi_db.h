// Compact binary EiBi shortwave schedule builder & binary-search lookup (pure C).
// Format aligns with PE5PVB eibi.bin (11-byte frequency-sorted records + 4 deduplicated
// string tables + 48-byte "EIBI" v1 trailer), fitting the entire global schedule in
// ~160-220 KB inside the 448 KB LittleFS storage partition.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define EIBI_MAX_MATCHES       8U
#define EIBI_MAX_RECORDS       24000U
#define EIBI_MAX_FILE_BYTES    (280U * 1024U)
#define EIBI_NAME_MAX          24U
#define EIBI_ITU_MAX           4U
#define EIBI_LANG_MAX          6U
#define EIBI_TGT_MAX           4U
#define EIBI_SEASON_MAX        8U
#define EIBI_UPDATED_MAX       16U

typedef struct {
    char name[EIBI_NAME_MAX];
    char itu[EIBI_ITU_MAX];
    char lang[EIBI_LANG_MAX];
    char tgt[EIBI_TGT_MAX];
    uint16_t start_min; // 0..1440 UTC
    uint16_t end_min;   // 0..1440 UTC
} eibi_match_t;

typedef struct {
    bool available;
    uint32_t records;
    char season[EIBI_SEASON_MAX + 1U];
    char updated[EIBI_UPDATED_MAX + 1U];
} eibi_status_t;

typedef struct eibi_builder eibi_builder_t;

// Streaming builder: consumes eibi.txt line-by-line without holding the text in RAM.
eibi_builder_t *eibi_builder_create(FILE *out_fp);
bool eibi_builder_feed_line(eibi_builder_t *b, const char *line, size_t len);
bool eibi_builder_finish(eibi_builder_t *b, uint32_t *out_records);
bool eibi_builder_quota_exceeded(const eibi_builder_t *b);
void eibi_builder_destroy(eibi_builder_t *b);

// Lookup & status on any POSIX/VFS path (host or ESP32 LittleFS /storage/eibi.bin).
bool eibi_read_status(const char *path, eibi_status_t *out);
// minute_utc: 0..1439 or <0 when clock is unset (returns all stations on freq).
// dow_mon0: 0=Monday .. 6=Sunday.
size_t eibi_lookup_file(const char *path, uint16_t freq_khz,
                        int minute_utc, int dow_mon0,
                        eibi_match_t *out, size_t max_out);

// Helpers exposed for formatting and unit testing.
uint8_t eibi_parse_days(const char *s);
void eibi_fold_latin1(char *s);
void eibi_format_window(uint16_t start_min, uint16_t end_min, char *buf, size_t len);
