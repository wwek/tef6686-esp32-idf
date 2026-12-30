#include "logbook_service.h"

#include "app_settings.h"
#include "board_rtc.h"
#include "eibi_sync.h"
#include "storage_fs.h"
#include "tuner_controller.h"
#include "wifi_manager.h"

#include "esp_log.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *TAG = "logbook_svc";

static const char *band_short_name(tef_band_t band)
{
    switch (band) {
    case TEF_BAND_FM:   return "FM";
    case TEF_BAND_OIRT: return "OIRT";
    case TEF_BAND_AIR:  return "AIR";
    case TEF_BAND_LW:   return "LW";
    case TEF_BAND_MW:   return "MW";
    case TEF_BAND_SW:   return "SW";
    default:            return "RF";
    }
}

static void broadcast_udp_entry(const dx_log_entry_t *entry)
{
    if (!app_settings_get_logbook_udp() || !wifi_manager_is_connected()) {
        return;
    }

    char payload[280];
    size_t n = dx_logbook_format_udp_json(entry, payload, sizeof(payload));
    if (n == 0U) {
        return;
    }

    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        return;
    }
    int enable = 1;
    (void)setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &enable, sizeof(enable));

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons(LOGBOOK_UDP_PORT);
    dst.sin_addr.s_addr = htonl(INADDR_BROADCAST);

    (void)sendto(sock, payload, n, MSG_DONTWAIT,
                 (const struct sockaddr *)&dst, sizeof(dst));
    close(sock);
}

esp_err_t logbook_service_log_current(const char *info_override,
                                      dx_log_result_t *out_res)
{
    if (out_res != NULL) {
        *out_res = DX_LOG_ERR_IO;
    }
    if (!storage_fs_is_mounted()) {
        return ESP_ERR_NOT_SUPPORTED;
    }

    tuner_state_t st = tuner_controller_get_state();
    dx_log_entry_t entry;
    memset(&entry, 0, sizeof(entry));

    time_t now = 0;
    struct tm tm_utc;
    uint8_t dummy_h = 0U, dummy_m = 0U;
    bool clock_ok = board_rtc_get_clock_hm(&dummy_h, &dummy_m) &&
                    time(&now) > 0 && gmtime_r(&now, &tm_utc) != NULL;
    if (clock_ok) {
        char ts[32];
        snprintf(ts, sizeof(ts), "%04u-%02u-%02u %02u:%02u:%02u",
                 (unsigned)(tm_utc.tm_year + 1900) % 10000U,
                 (unsigned)(tm_utc.tm_mon + 1) % 100U,
                 (unsigned)tm_utc.tm_mday % 100U,
                 (unsigned)tm_utc.tm_hour % 100U,
                 (unsigned)tm_utc.tm_min % 100U,
                 (unsigned)tm_utc.tm_sec % 100U);
        strncpy(entry.utc, ts, sizeof(entry.utc) - 1U);
    } else {
        snprintf(entry.utc, sizeof(entry.utc), "--");
    }

    strncpy(entry.band, band_short_name(st.active_band), sizeof(entry.band) - 1U);
    entry.freq_khz = st.status.frequency;
    entry.level_db10 = st.quality.level;

    if (st.active_band == TEF_BAND_FM || st.active_band == TEF_BAND_OIRT) {
        tuner_rds_state_t *rds = (tuner_rds_state_t *)calloc(1, sizeof(tuner_rds_state_t));
        if (rds != NULL) {
            tuner_controller_get_rds_state(rds);
            if (rds->has_pi) {
                strncpy(entry.pi, rds->pi, sizeof(entry.pi) - 1U);
            }
            if (rds->has_ps) {
                strncpy(entry.ps, rds->ps, sizeof(entry.ps) - 1U);
            }
            if (rds->has_long_ps) {
                strncpy(entry.long_ps, rds->long_ps, sizeof(entry.long_ps) - 1U);
            }
            if (info_override != NULL && info_override[0] != '\0') {
                strncpy(entry.info, info_override, sizeof(entry.info) - 1U);
            } else if (rds->has_rt && rds->rt[0] != '\0') {
                strncpy(entry.info, rds->rt, sizeof(entry.info) - 1U);
            }
            free(rds);
        }
    } else {
        if (info_override != NULL && info_override[0] != '\0') {
            strncpy(entry.info, info_override, sizeof(entry.info) - 1U);
        } else if (st.active_band == TEF_BAND_LW ||
                   st.active_band == TEF_BAND_MW ||
                   st.active_band == TEF_BAND_SW) {
            int hour = -1, minute = -1, dow = 0;
            if (clock_ok) {
                hour = tm_utc.tm_hour;
                minute = tm_utc.tm_min;
                dow = (tm_utc.tm_wday == 0) ? 7 : tm_utc.tm_wday;
            }
            eibi_match_t m;
            if (eibi_sync_lookup(st.status.frequency, hour, minute, dow, &m)) {
                snprintf(entry.info, sizeof(entry.info), "%s (%s %s)",
                         m.name, m.itu, m.lang);
            }
        }
    }

    dx_log_result_t res = dx_logbook_global_add(&entry);
    if (out_res != NULL) {
        *out_res = res;
    }

    if (res == DX_LOG_OK) {
        broadcast_udp_entry(&entry);
        ESP_LOGI(TAG, "Logged %s %" PRIu32 " kHz (%d.%d dBf, PI=%s, PS=%s)",
                 entry.band, entry.freq_khz,
                 (int)(entry.level_db10 / 10), (int)(entry.level_db10 >= 0 ? (entry.level_db10 % 10) : -(entry.level_db10 % 10)),
                 entry.pi[0] ? entry.pi : "-", entry.ps[0] ? entry.ps : "-");
        return ESP_OK;
    }
    if (res == DX_LOG_DUPLICATE) {
        return ESP_OK;
    }
    if (res == DX_LOG_ERR_QUOTA) {
        ESP_LOGW(TAG, "Logbook quota full (128 KB / 1000 records)");
        return ESP_ERR_NO_MEM;
    }
    return ESP_FAIL;
}

esp_err_t logbook_service_clear(void)
{
    if (!storage_fs_is_mounted()) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    return dx_logbook_global_clear() ? ESP_OK : ESP_FAIL;
}
