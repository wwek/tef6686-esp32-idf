#pragma once

#include "eibi_db.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define EIBI_STORAGE_BIN_PATH   "/storage/eibi.bin"
#define EIBI_STORAGE_TMP_PATH   "/storage/eibi.tmp"
#define EIBI_DEFAULT_URL        "http://eibispace.de/dx/eibi.txt"
#define EIBI_MAX_URL_LEN        160U
#define EIBI_MAX_DOWNLOAD_BYTES (2U * 1024U * 1024U)

typedef enum {
    EIBI_SYNC_IDLE = 0,
    EIBI_SYNC_DOWNLOADING = 1,
    EIBI_SYNC_OK = 2,
    EIBI_SYNC_ERROR = 3,
} eibi_sync_state_t;

typedef struct {
    bool available;
    eibi_sync_state_t state;
    uint8_t progress_pct;
    uint32_t record_count;
    uint32_t file_bytes;
    char season[16];
    char last_error[48];
} eibi_sync_info_t;

// Scan existing /storage/eibi.bin header into cached metadata (non-fatal).
void eibi_sync_init(void);

// Validate that url is a strict allowlisted EiBi HTTP URL (no SSRF/truncation).
bool eibi_sync_validate_url(const char *url);

// Start asynchronous Wi-Fi streaming download & binary packing of EiBi schedule.
// Passing NULL or empty string uses EIBI_DEFAULT_URL.
esp_err_t eibi_sync_start(const char *url_opt);

void eibi_sync_get_info(eibi_sync_info_t *out);

// Thread-safe lookup against /storage/eibi.bin (serialized against atomic replace).
bool eibi_sync_lookup(uint32_t freq_khz, int utc_hour, int utc_min, int dow_1_7,
                      eibi_match_t *out);
