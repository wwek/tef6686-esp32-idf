// Flash-safe DX Logbook (pure C, host-testable & LittleFS-backed).
// Enforces 4 Flash wear shields:
//  1. Explicit manual log or confirmed DX Scan hit only (never high-frequency auto-logging).
//  2. In-RAM deduplication ring (band + freq_khz + PI) preventing duplicate writes.
//  3. Single sequential O_APPEND CSV write per unique station (never full-file rewrite).
//  4. Hard quota cap: 128 KB (131072 bytes) and 1000 entries max to protect EiBi space.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DX_LOGBOOK_MAX_BYTES        131072U  // 128 KB hard cap
#define DX_LOGBOOK_MAX_ENTRIES      1000U    // 1000 records hard cap
#define DX_LOGBOOK_DEDUP_SLOTS      128U     // In-RAM session dedup ring
#define DX_LOGBOOK_UDP_PORT_DEFAULT 7374U

typedef enum {
    DX_LOG_OK = 0,
    DX_LOG_DUPLICATE,
    DX_LOG_ERR_QUOTA,
    DX_LOG_ERR_NOT_READY,
    DX_LOG_ERR_IO,
} dx_log_result_t;

typedef struct {
    char utc[20];        // "YYYY-MM-DD HH:MM:SS" or "--"
    char band[6];        // "FM", "OIRT", "LW", "MW", "SW", "AIR"
    uint32_t freq_khz;
    int16_t level_db10;  // 0.1 dBf
    char pi[5];          // 4-hex PI or ""
    char ps[17];         // RDS PS or ""
    char long_ps[33];    // Group 15A Long PS or ""
    char info[64];       // RT or EiBi station detail
} dx_log_entry_t;

typedef struct {
    bool ready;
    uint32_t entries;
    uint32_t max_entries;
    uint32_t bytes;
    uint32_t max_bytes;
    uint32_t dedup_skipped;
} dx_log_stats_t;

typedef struct {
    char path[96];
    bool ready;
    uint32_t entries;
    uint32_t bytes;
    uint32_t dedup_skipped;
    uint32_t dedup_count;
    uint32_t dedup_head;
    struct {
        char band[6];
        uint32_t freq_khz;
        char pi[5];
    } dedup[DX_LOGBOOK_DEDUP_SLOTS];
} dx_logbook_t;

// Instance API (host-testable with any temporary path).
bool dx_logbook_open(dx_logbook_t *lb, const char *csv_path);
dx_log_result_t dx_logbook_append(dx_logbook_t *lb, const dx_log_entry_t *entry);
void dx_logbook_stats(const dx_logbook_t *lb, dx_log_stats_t *out);
bool dx_logbook_clear(dx_logbook_t *lb);
// Read up to max_out most recent entries (newest first).
size_t dx_logbook_read_recent(const dx_logbook_t *lb, dx_log_entry_t *out, size_t max_out);
// Format single CSV line (RFC 4180 escaped) or UDP broadcast payload.
const char *dx_logbook_csv_header(void);
size_t dx_logbook_format_csv_line(const dx_log_entry_t *entry, char *buf, size_t len);
size_t dx_logbook_format_udp_json(const dx_log_entry_t *entry, char *buf, size_t len);

// Streaming CSV export callback; return false to abort transfer.
typedef bool (*dx_log_export_cb_t)(const char *data, size_t len, void *ctx);
bool dx_logbook_export_csv(const dx_logbook_t *lb, dx_log_export_cb_t cb, void *ctx);

// Global singleton convenience wrappers for firmware (thread-safe under internal mutex on ESP32).
bool dx_logbook_global_init(const char *csv_path);
dx_log_result_t dx_logbook_global_add(const dx_log_entry_t *entry);
void dx_logbook_global_get_stats(dx_log_stats_t *out);
size_t dx_logbook_global_read_recent(dx_log_entry_t *out, size_t max_out);
bool dx_logbook_global_export_csv(dx_log_export_cb_t cb, void *ctx);
bool dx_logbook_global_clear(void);
const char *dx_logbook_global_path(void);
