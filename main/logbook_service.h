#pragma once

#include "dx_logbook.h"
#include "esp_err.h"
#include <stdbool.h>

#define LOGBOOK_STORAGE_CSV_PATH "/storage/logbook.csv"
#define LOGBOOK_UDP_PORT         DX_LOGBOOK_UDP_PORT_DEFAULT

// Capture current tuner reception (UTC/band/freq/dBf/PI/PS/LongPS/RT or EiBi)
// and append one deduplicated record to LittleFS. Emits optional UDP broadcast
// JSON when app_settings_get_logbook_udp() is enabled and Wi-Fi is connected.
esp_err_t logbook_service_log_current(const char *info_override,
                                      dx_log_result_t *out_res);

// Clear the CSV logbook and RAM deduplication cache.
esp_err_t logbook_service_clear(void);
