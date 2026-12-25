#pragma once

#include "esp_err.h"
#include <stddef.h>
#include <stdbool.h>

#define WIFI_MANAGER_STA_CONFIG_WRITE_COOLDOWN_SECONDS 10
#define WIFI_MANAGER_ERR_RATE_LIMIT ((esp_err_t)0x7F01)

typedef enum {
    WIFI_MGR_MODE_OFF,
    WIFI_MGR_MODE_AP,
    WIFI_MGR_MODE_STA,
    WIFI_MGR_MODE_APSTA,
} wifi_mgr_mode_t;

typedef enum {
    WIFI_MGR_POWER_OFF,
    WIFI_MGR_POWER_ON,
    WIFI_MGR_POWER_SAVE,
} wifi_mgr_power_mode_t;

typedef void (*wifi_mgr_event_cb_t)(wifi_mgr_mode_t mode, bool connected, void *ctx);

typedef struct {
    bool available;
    int rssi;
    uint8_t primary_channel;
    uint8_t second_channel;
    uint8_t authmode;
    uint8_t protocol_bitmap;
    uint8_t bandwidth;
    uint32_t disconnect_count;
} wifi_mgr_link_info_t;

esp_err_t wifi_manager_init(void);
const char *wifi_manager_get_ip(void);
wifi_mgr_mode_t wifi_manager_get_mode(void);
bool wifi_manager_is_enabled(void);
bool wifi_manager_is_power_save_enabled(void);
esp_err_t wifi_manager_set_enabled(bool enabled, bool persist);
esp_err_t wifi_manager_set_power_mode(wifi_mgr_power_mode_t mode, bool persist);
// Persist the disabled intent immediately and stop Wi-Fi from a detached task
// so HTTP handlers never block or deadlock while the web server shuts down.
esp_err_t wifi_manager_power_off_async(bool persist);
esp_err_t wifi_manager_set_mode(wifi_mgr_mode_t mode, bool persist);
esp_err_t wifi_manager_set_sta_config(const char *ssid, const char *password);
esp_err_t wifi_manager_clear_sta_config(void);
void wifi_manager_register_event_cb(wifi_mgr_event_cb_t cb, void *ctx);
void wifi_manager_get_ap_ssid(char *buf, size_t buf_len);
bool wifi_manager_is_connected(void);
bool wifi_manager_has_sta_config(void);
void wifi_manager_get_sta_ssid(char *buf, size_t buf_len);
bool wifi_manager_can_restore_sta_config(void);
esp_err_t wifi_manager_get_link_info(wifi_mgr_link_info_t *info);
