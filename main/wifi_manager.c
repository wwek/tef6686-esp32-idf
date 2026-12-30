#include "wifi_manager.h"

#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "mdns.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "wifi_mgr";

#define NVS_NAMESPACE      "wifi_mgr"
#define NVS_KEY_STA_SSID   "sta_ssid"
#define NVS_KEY_STA_PASS   "sta_pass"
#define NVS_KEY_MODE       "mode"
#define NVS_KEY_ENABLED    "enabled"
#define NVS_KEY_POWER_SAVE "power_save"
#define NVS_KEY_STATIC_IP  "st_ip"
#define WIFI_MDNS_HOSTNAME "tef"
#define WIFI_MDNS_FQDN     "tef.local"

#define STA_CONNECTED_BIT  BIT0
#define STA_FAIL_BIT       BIT1

#define MAX_SSID_LEN       32
#define MAX_PASS_LEN       64
#define AP_MAX_CONN        4
#define STA_MAX_RETRY      2
#define TRANSITION_DELAY_MS 750
#define TRANSITION_TASK_STACK 4096
#define STA_CONFIG_WRITE_COOLDOWN_MS (WIFI_MANAGER_STA_CONFIG_WRITE_COOLDOWN_SECONDS * 1000)

typedef enum {
    WIFI_TRANSITION_NONE,
    WIFI_TRANSITION_STA_ONLY,
    WIFI_TRANSITION_AP_ONLY,
    WIFI_TRANSITION_RESTORE_ACTIVE,
} wifi_transition_action_t;

static EventGroupHandle_t s_wifi_event_group;
static esp_netif_t *s_ap_netif;
static esp_netif_t *s_sta_netif;
static wifi_mgr_mode_t s_mode = WIFI_MGR_MODE_AP;
static bool s_connected;
static char s_ip_str[16];
static char s_ipv6_str[48];
static bool s_ipv6_is_global;
static StaticSemaphore_t s_mdns_mutex_buf;
static SemaphoreHandle_t s_mdns_mutex;
static bool s_mdns_active;
static wifi_static_ip_cfg_t s_static_ip;
static wifi_static_ip_cfg_t s_persisted_static_ip;
static bool s_has_persisted_static_ip;
static bool s_sta_reconnect_forever;
static char s_ap_ssid[32];
static int s_sta_retry_count;
static bool s_has_active_sta_config;
static char s_active_ssid[MAX_SSID_LEN + 1];
static char s_active_pass[MAX_PASS_LEN + 1];
static bool s_has_restore_sta_config;
static char s_restore_ssid[MAX_SSID_LEN + 1];
static char s_restore_pass[MAX_PASS_LEN + 1];
static TaskHandle_t s_transition_task;
static wifi_transition_action_t s_pending_transition = WIFI_TRANSITION_NONE;
static esp_event_handler_instance_t s_wifi_event_instance;
static esp_event_handler_instance_t s_ip_event_instance;
static bool s_wifi_inited;
static bool s_event_loop_owned;
static bool s_has_last_sta_config_write_tick;
static TickType_t s_last_sta_config_write_tick;
static uint32_t s_disconnect_count;
static bool s_wifi_enabled = true;
static bool s_wifi_power_save;
static bool s_has_saved_mode;
static wifi_mgr_mode_t s_saved_mode = WIFI_MGR_MODE_APSTA;
static bool s_has_persisted_enabled;
static bool s_persisted_enabled;
static bool s_has_persisted_power_save;
static bool s_persisted_power_save;
static volatile bool s_power_off_pending;

static wifi_mgr_event_cb_t s_event_cb;
static void *s_event_cb_ctx;

static const char *wifi_mode_name_local(wifi_mgr_mode_t mode)
{
    switch (mode) {
    case WIFI_MGR_MODE_OFF:
        return "OFF";
    case WIFI_MGR_MODE_AP:
        return "AP";
    case WIFI_MGR_MODE_STA:
        return "STA";
    case WIFI_MGR_MODE_APSTA:
        return "APSTA";
    default:
        return "UNKNOWN";
    }
}

static const char *wifi_mode_config_name(wifi_mgr_mode_t mode)
{
    switch (mode) {
    case WIFI_MGR_MODE_AP:
        return "AP";
    case WIFI_MGR_MODE_APSTA:
        return "APSTA";
    default:
        return "";
    }
}

static bool parse_persisted_mode(const char *value, wifi_mgr_mode_t *mode)
{
    if (value == NULL || mode == NULL) {
        return false;
    }
    if (strcmp(value, "AP") == 0) {
        *mode = WIFI_MGR_MODE_AP;
        return true;
    }
    if (strcmp(value, "APSTA") == 0) {
        *mode = WIFI_MGR_MODE_APSTA;
        return true;
    }
    return false;
}

#ifndef CONFIG_WIFI_AP_SSID_PREFIX
#define CONFIG_WIFI_AP_SSID_PREFIX "TEF6686"
#endif

#ifndef CONFIG_WIFI_AP_PASSWORD
#define CONFIG_WIFI_AP_PASSWORD ""
#endif

#ifndef CONFIG_WIFI_AP_CHANNEL
#define CONFIG_WIFI_AP_CHANNEL 1
#endif

#ifndef CONFIG_WIFI_STA_CONNECT_TIMEOUT_MS
#define CONFIG_WIFI_STA_CONNECT_TIMEOUT_MS 5000
#endif

static void notify_event(wifi_mgr_mode_t mode, bool connected)
{
    if (s_event_cb) {
        s_event_cb(mode, connected, s_event_cb_ctx);
    }
}

static void set_mode(wifi_mgr_mode_t mode, bool connected)
{
    s_mode = mode;
    s_connected = connected;
    if (!connected) {
        s_ip_str[0] = '\0';
        s_ipv6_str[0] = '\0';
        s_ipv6_is_global = false;
    }
    notify_event(mode, connected);
}

static inline void mdns_lock(void)
{
    if (s_mdns_mutex == NULL) {
        s_mdns_mutex = xSemaphoreCreateMutexStatic(&s_mdns_mutex_buf);
    }
    if (s_mdns_mutex != NULL) {
        xSemaphoreTake(s_mdns_mutex, portMAX_DELAY);
    }
}

static inline void mdns_unlock(void)
{
    if (s_mdns_mutex != NULL) {
        xSemaphoreGive(s_mdns_mutex);
    }
}

static void mdns_stop_service(void)
{
    mdns_lock();
    if (s_mdns_active) {
        mdns_free();
        s_mdns_active = false;
        ESP_LOGI(TAG, "mDNS stopped");
    }
    mdns_unlock();
}

static void mdns_start_service(void)
{
    mdns_lock();
    if (s_mdns_active) {
        mdns_unlock();
        return;
    }
    esp_err_t err = mdns_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mDNS init failed: %s", esp_err_to_name(err));
        mdns_unlock();
        return;
    }
    err = mdns_hostname_set(WIFI_MDNS_HOSTNAME);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mDNS hostname set failed: %s", esp_err_to_name(err));
        mdns_free();
        mdns_unlock();
        return;
    }
    (void)mdns_instance_name_set("TEF6686 ESP32 Tuner");
    (void)mdns_service_add("TEF Web UI", "_http", "_tcp", 80, NULL, 0);
    (void)mdns_service_add("TEF XDR-TCP", "_xdr", "_tcp", 7373, NULL, 0);
    s_mdns_active = true;
    ESP_LOGI(TAG, "mDNS started: http://%s/", WIFI_MDNS_FQDN);
    mdns_unlock();
}

static void zero_pad_fixed_str(char *s, size_t cap)
{
    size_t len = strnlen(s, cap - 1U);
    memset(s + len, 0, cap - len);
}

static void normalize_static_ip_cfg(wifi_static_ip_cfg_t *cfg)
{
    if (cfg == NULL) {
        return;
    }
    // Always zero tail bytes past NUL terminator for deterministic memcmp/NVS dedup.
    zero_pad_fixed_str(cfg->ip, sizeof(cfg->ip));
    zero_pad_fixed_str(cfg->netmask, sizeof(cfg->netmask));
    zero_pad_fixed_str(cfg->gateway, sizeof(cfg->gateway));
    zero_pad_fixed_str(cfg->dns, sizeof(cfg->dns));
}

static uint32_t ip4_to_host_u32(const esp_ip4_addr_t *addr)
{
    uint32_t n = addr->addr;
    const uint8_t *b = (const uint8_t *)&n;
    return ((uint32_t)b[0] << 24) |
           ((uint32_t)b[1] << 16) |
           ((uint32_t)b[2] << 8)  |
           ((uint32_t)b[3]);
}

static bool is_usable_unicast_ip4(uint32_t ip_h)
{
    uint32_t first_octet = (ip_h >> 24) & 0xFFU;
    if (first_octet == 0U || first_octet == 127U || first_octet >= 224U) {
        return false; // unspecified, loopback, multicast, reserved, or broadcast
    }
    return true;
}

static bool validate_static_ip_cfg(const wifi_static_ip_cfg_t *cfg,
                                   esp_netif_ip_info_t *out_info,
                                   esp_ip4_addr_t *out_dns,
                                   bool *out_has_dns)
{
    if (cfg == NULL || !cfg->enabled) {
        return false;
    }
    esp_netif_ip_info_t info = {0};
    if (esp_netif_str_to_ip4(cfg->ip, &info.ip) != ESP_OK ||
        esp_netif_str_to_ip4(cfg->netmask, &info.netmask) != ESP_OK ||
        esp_netif_str_to_ip4(cfg->gateway, &info.gw) != ESP_OK) {
        return false;
    }

    uint32_t ip_h = ip4_to_host_u32(&info.ip);
    uint32_t mask_h = ip4_to_host_u32(&info.netmask);
    uint32_t gw_h = ip4_to_host_u32(&info.gw);

    // Require a valid contiguous netmask (not 0.0.0.0, not 255.255.255.255, not /31).
    if (mask_h == 0U || mask_h == 0xFFFFFFFFU || mask_h == 0xFFFFFFFEU) {
        return false;
    }
    uint32_t inv_mask = ~mask_h;
    if ((inv_mask & (inv_mask + 1U)) != 0U) {
        return false;
    }

    if (!is_usable_unicast_ip4(ip_h) || !is_usable_unicast_ip4(gw_h)) {
        return false;
    }
    // Reject network and directed-broadcast addresses.
    if ((ip_h & inv_mask) == 0U || (ip_h & inv_mask) == inv_mask) {
        return false;
    }
    if ((gw_h & inv_mask) == 0U || (gw_h & inv_mask) == inv_mask) {
        return false;
    }
    // Gateway must reside in the same subnet and differ from host IP.
    if ((ip_h & mask_h) != (gw_h & mask_h) || gw_h == ip_h) {
        return false;
    }

    bool has_dns = false;
    esp_ip4_addr_t dns_addr = {0};
    if (cfg->dns[0] != '\0') {
        if (esp_netif_str_to_ip4(cfg->dns, &dns_addr) != ESP_OK ||
            !is_usable_unicast_ip4(ip4_to_host_u32(&dns_addr))) {
            return false;
        }
        has_dns = true;
    }
    if (out_info != NULL) {
        *out_info = info;
    }
    if (out_dns != NULL) {
        *out_dns = dns_addr;
    }
    if (out_has_dns != NULL) {
        *out_has_dns = has_dns;
    }
    return true;
}

static esp_err_t load_saved_static_ip(void)
{
    memset(&s_static_ip, 0, sizeof(s_static_ip));
    s_has_persisted_static_ip = false;

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        return err;
    }
    wifi_static_ip_cfg_t loaded = {0};
    size_t len = sizeof(loaded);
    err = nvs_get_blob(handle, NVS_KEY_STATIC_IP, &loaded, &len);
    nvs_close(handle);
    if (err != ESP_OK || len != sizeof(loaded)) {
        return err == ESP_OK ? ESP_ERR_INVALID_SIZE : err;
    }
    normalize_static_ip_cfg(&loaded);
    if (loaded.enabled && !validate_static_ip_cfg(&loaded, NULL, NULL, NULL)) {
        ESP_LOGW(TAG, "ignoring invalid persisted static IPv4 config; using DHCP");
        loaded.enabled = false;
    }
    s_static_ip = loaded;
    s_persisted_static_ip = loaded;
    s_has_persisted_static_ip = true;
    return ESP_OK;
}

static esp_err_t write_saved_static_ip(const wifi_static_ip_cfg_t *cfg)
{
    wifi_static_ip_cfg_t norm = *cfg;
    normalize_static_ip_cfg(&norm);
    if (s_has_persisted_static_ip &&
        memcmp(&norm, &s_persisted_static_ip, sizeof(norm)) == 0) {
        s_static_ip = norm;
        return ESP_OK;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS open for static IP failed: %s", esp_err_to_name(err));
        return err;
    }
    err = nvs_set_blob(handle, NVS_KEY_STATIC_IP, &norm, sizeof(norm));
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS write static IP failed: %s", esp_err_to_name(err));
        return err;
    }
    s_static_ip = norm;
    s_persisted_static_ip = norm;
    s_has_persisted_static_ip = true;
    return ESP_OK;
}

static esp_err_t apply_sta_ip_config(const wifi_static_ip_cfg_t *cfg)
{
    if (s_sta_netif == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_netif_ip_info_t ip_info = {0};
    esp_ip4_addr_t dns_addr = {0};
    bool has_dns = false;

    if (cfg != NULL && cfg->enabled &&
        validate_static_ip_cfg(cfg, &ip_info, &dns_addr, &has_dns)) {
        esp_err_t err = esp_netif_dhcpc_stop(s_sta_netif);
        if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED) {
            ESP_LOGW(TAG, "DHCP client stop failed: %s", esp_err_to_name(err));
        }
        err = esp_netif_set_ip_info(s_sta_netif, &ip_info);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "apply static IPv4 failed (%s); falling back to DHCP",
                     esp_err_to_name(err));
            esp_err_t dhcp_err = esp_netif_dhcpc_start(s_sta_netif);
            if (dhcp_err != ESP_OK && dhcp_err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED) {
                ESP_LOGE(TAG, "DHCP fallback restart failed: %s", esp_err_to_name(dhcp_err));
            }
            return err;
        }
        if (has_dns) {
            esp_netif_dns_info_t dns = {0};
            dns.ip.type = ESP_IPADDR_TYPE_V4;
            dns.ip.u_addr.ip4 = dns_addr;
            (void)esp_netif_set_dns_info(s_sta_netif, ESP_NETIF_DNS_MAIN, &dns);
        }
        ESP_LOGI(TAG, "STA static IPv4 configured: ip=%s mask=%s gw=%s dns=%s",
                 cfg->ip, cfg->netmask, cfg->gateway,
                 has_dns ? cfg->dns : "<none>");
        return ESP_OK;
    }

    esp_err_t err = esp_netif_dhcpc_start(s_sta_netif);
    if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED) {
        ESP_LOGW(TAG, "DHCP client start returned: %s", esp_err_to_name(err));
    }
    return ESP_OK;
}

static void clear_active_sta_state(void)
{
    s_has_active_sta_config = false;
    s_active_ssid[0] = '\0';
    s_active_pass[0] = '\0';
}

static void clear_restore_sta_state(void)
{
    s_has_restore_sta_config = false;
    s_restore_ssid[0] = '\0';
    s_restore_pass[0] = '\0';
}

static void set_active_sta_state(const char *ssid, const char *password)
{
    s_has_active_sta_config = true;
    strncpy(s_active_ssid, ssid, sizeof(s_active_ssid) - 1);
    s_active_ssid[sizeof(s_active_ssid) - 1] = '\0';
    strncpy(s_active_pass, password ? password : "", sizeof(s_active_pass) - 1);
    s_active_pass[sizeof(s_active_pass) - 1] = '\0';
}

static void set_restore_sta_state(const char *ssid, const char *password)
{
    s_has_restore_sta_config = true;
    strncpy(s_restore_ssid, ssid, sizeof(s_restore_ssid) - 1);
    s_restore_ssid[sizeof(s_restore_ssid) - 1] = '\0';
    strncpy(s_restore_pass, password ? password : "", sizeof(s_restore_pass) - 1);
    s_restore_pass[sizeof(s_restore_pass) - 1] = '\0';
}

static bool active_sta_credentials_match(const char *ssid, const char *password)
{
    const char *normalized_password = password ? password : "";

    return s_has_active_sta_config
        && strcmp(s_active_ssid, ssid) == 0
        && strcmp(s_active_pass, normalized_password) == 0;
}

static esp_err_t check_sta_config_write_cooldown(const char *action)
{
    if (!s_has_last_sta_config_write_tick) {
        return ESP_OK;
    }

    TickType_t cooldown_ticks = pdMS_TO_TICKS(STA_CONFIG_WRITE_COOLDOWN_MS);
    TickType_t now = xTaskGetTickCount();
    TickType_t elapsed = now - s_last_sta_config_write_tick;

    if (elapsed >= cooldown_ticks) {
        return ESP_OK;
    }

    uint32_t retry_ms = (uint32_t)((cooldown_ticks - elapsed) * portTICK_PERIOD_MS);
    ESP_LOGW(TAG, "Wi-Fi %s NVS write rate-limited, retry in %" PRIu32 " ms", action, retry_ms);
    return WIFI_MANAGER_ERR_RATE_LIMIT;
}

static void mark_sta_config_write(void)
{
    s_last_sta_config_write_tick = xTaskGetTickCount();
    s_has_last_sta_config_write_tick = true;
}

// Build AP SSID from prefix + last 2 bytes of MAC
static void build_ap_ssid(void)
{
    uint8_t mac[6];
    esp_err_t err = esp_wifi_get_mac(WIFI_IF_AP, mac);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "failed to read AP MAC: %s", esp_err_to_name(err));
        snprintf(s_ap_ssid, sizeof(s_ap_ssid), "%s-????", CONFIG_WIFI_AP_SSID_PREFIX);
        return;
    }
    snprintf(s_ap_ssid, sizeof(s_ap_ssid), "%s-%02X%02X",
             CONFIG_WIFI_AP_SSID_PREFIX, mac[4], mac[5]);
}

static esp_err_t stop_wifi_if_running(void)
{
    esp_err_t err = esp_wifi_stop();
    if (err == ESP_ERR_WIFI_NOT_INIT || err == ESP_ERR_WIFI_NOT_STARTED) {
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "stop Wi-Fi failed: %s", esp_err_to_name(err));
        return err;
    }
    return ESP_OK;
}

static void wifi_manager_cleanup_partial_init(void)
{
    s_pending_transition = WIFI_TRANSITION_NONE;

    if (s_wifi_event_instance) {
        esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_wifi_event_instance);
        s_wifi_event_instance = NULL;
    }
    if (s_ip_event_instance) {
        esp_event_handler_instance_unregister(IP_EVENT, ESP_EVENT_ANY_ID, s_ip_event_instance);
        s_ip_event_instance = NULL;
    }
    mdns_stop_service();
    if (s_transition_task) {
        vTaskDelete(s_transition_task);
        s_transition_task = NULL;
    }
    if (s_wifi_event_group) {
        vEventGroupDelete(s_wifi_event_group);
        s_wifi_event_group = NULL;
    }
    if (s_wifi_inited) {
        stop_wifi_if_running();
        esp_wifi_deinit();
        s_wifi_inited = false;
    }
    if (s_sta_netif) {
        esp_netif_destroy_default_wifi(s_sta_netif);
        s_sta_netif = NULL;
    }
    if (s_ap_netif) {
        esp_netif_destroy_default_wifi(s_ap_netif);
        s_ap_netif = NULL;
    }
    if (s_event_loop_owned) {
        esp_event_loop_delete_default();
        s_event_loop_owned = false;
    }
}

static esp_err_t read_sta_credentials(char *ssid, size_t ssid_len,
                                      char *password, size_t pass_len)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        return err;
    }

    err = nvs_get_str(handle, NVS_KEY_STA_SSID, ssid, &ssid_len);
    if (err != ESP_OK) {
        nvs_close(handle);
        return err;
    }

    err = nvs_get_str(handle, NVS_KEY_STA_PASS, password, &pass_len);
    nvs_close(handle);
    return err;
}

static esp_err_t load_active_sta_credentials(void)
{
    char ssid[MAX_SSID_LEN + 1] = {0};
    char password[MAX_PASS_LEN + 1] = {0};
    esp_err_t err = read_sta_credentials(ssid, sizeof(ssid), password, sizeof(password));
    if (err != ESP_OK) {
        clear_active_sta_state();
        clear_restore_sta_state();
        return err;
    }

    set_active_sta_state(ssid, password);
    return ESP_OK;
}

static esp_err_t write_active_sta_credentials(const char *ssid, const char *password)
{
    const char *normalized_password = password ? password : "";

    if (active_sta_credentials_match(ssid, normalized_password)) {
        return ESP_OK;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS open for write failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_set_str(handle, NVS_KEY_STA_SSID, ssid);
    if (err == ESP_OK) {
        err = nvs_set_str(handle, NVS_KEY_STA_PASS, normalized_password);
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS write active credentials failed: %s", esp_err_to_name(err));
        return err;
    }

    set_active_sta_state(ssid, normalized_password);
    return ESP_OK;
}

static esp_err_t erase_active_sta_credentials(void)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS open for clear failed: %s", esp_err_to_name(err));
        return err;
    }

    bool needs_commit = false;
    esp_err_t ssid_err = nvs_erase_key(handle, NVS_KEY_STA_SSID);
    esp_err_t pass_err = nvs_erase_key(handle, NVS_KEY_STA_PASS);

    if (ssid_err == ESP_OK || pass_err == ESP_OK) {
        needs_commit = true;
    }
    if (ssid_err != ESP_OK && ssid_err != ESP_ERR_NVS_NOT_FOUND) {
        err = ssid_err;
    } else if (pass_err != ESP_OK && pass_err != ESP_ERR_NVS_NOT_FOUND) {
        err = pass_err;
    } else if (needs_commit) {
        err = nvs_commit(handle);
    } else {
        err = ESP_OK;
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS commit after clear failed: %s", esp_err_to_name(err));
        return err;
    }

    clear_active_sta_state();
    clear_restore_sta_state();
    return ESP_OK;
}

static esp_err_t load_saved_mode(void)
{
    char mode_name[8] = {0};
    size_t mode_len = sizeof(mode_name);
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        s_has_saved_mode = false;
        return err;
    }

    err = nvs_get_str(handle, NVS_KEY_MODE, mode_name, &mode_len);
    nvs_close(handle);
    if (err != ESP_OK) {
        s_has_saved_mode = false;
        return err;
    }

    wifi_mgr_mode_t mode = WIFI_MGR_MODE_APSTA;
    if (!parse_persisted_mode(mode_name, &mode)) {
        ESP_LOGW(TAG, "ignoring invalid persisted Wi-Fi mode: %s", mode_name);
        s_has_saved_mode = false;
        return ESP_ERR_INVALID_ARG;
    }

    s_saved_mode = mode;
    s_has_saved_mode = true;
    return ESP_OK;
}

static esp_err_t load_saved_enabled(void)
{
    uint8_t enabled = 1;
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        s_wifi_enabled = true;
        return err;
    }

    err = nvs_get_u8(handle, NVS_KEY_ENABLED, &enabled);
    nvs_close(handle);
    if (err != ESP_OK) {
        s_wifi_enabled = true;
        return err;
    }
    if (enabled > 1) {
        ESP_LOGW(TAG, "ignoring invalid persisted Wi-Fi enabled value: %u", (unsigned)enabled);
        s_wifi_enabled = true;
        return ESP_ERR_INVALID_ARG;
    }

    s_wifi_enabled = enabled != 0;
    s_persisted_enabled = s_wifi_enabled;
    s_has_persisted_enabled = true;
    return ESP_OK;
}

static esp_err_t load_saved_power_save(void)
{
    uint8_t power_save = 0;
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        s_wifi_power_save = false;
        return err;
    }

    err = nvs_get_u8(handle, NVS_KEY_POWER_SAVE, &power_save);
    nvs_close(handle);
    if (err != ESP_OK) {
        s_wifi_power_save = false;
        return err;
    }
    if (power_save > 1) {
        ESP_LOGW(TAG, "ignoring invalid persisted Wi-Fi power-save value: %u", (unsigned)power_save);
        s_wifi_power_save = false;
        return ESP_ERR_INVALID_ARG;
    }

    s_wifi_power_save = power_save != 0;
    s_persisted_power_save = s_wifi_power_save;
    s_has_persisted_power_save = true;
    return ESP_OK;
}

static esp_err_t write_saved_mode(wifi_mgr_mode_t mode)
{
    const char *mode_name = wifi_mode_config_name(mode);
    if (mode_name[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_has_saved_mode && s_saved_mode == mode) {
        return ESP_OK;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS open for Wi-Fi mode failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_set_str(handle, NVS_KEY_MODE, mode_name);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS write Wi-Fi mode failed: %s", esp_err_to_name(err));
        return err;
    }

    s_saved_mode = mode;
    s_has_saved_mode = true;
    return ESP_OK;
}

static esp_err_t write_saved_enabled(bool enabled)
{
    if (s_has_persisted_enabled && s_persisted_enabled == enabled) {
        s_wifi_enabled = enabled;
        return ESP_OK;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS open for Wi-Fi enabled failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_set_u8(handle, NVS_KEY_ENABLED, enabled ? 1 : 0);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS write Wi-Fi enabled failed: %s", esp_err_to_name(err));
        return err;
    }

    s_wifi_enabled = enabled;
    s_persisted_enabled = enabled;
    s_has_persisted_enabled = true;
    return ESP_OK;
}

static esp_err_t write_saved_power_save(bool power_save)
{
    if (s_has_persisted_power_save && s_persisted_power_save == power_save) {
        s_wifi_power_save = power_save;
        return ESP_OK;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS open for Wi-Fi power-save failed: %s", esp_err_to_name(err));
        return err;
    }

    err = nvs_set_u8(handle, NVS_KEY_POWER_SAVE, power_save ? 1 : 0);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS write Wi-Fi power-save failed: %s", esp_err_to_name(err));
        return err;
    }

    s_wifi_power_save = power_save;
    s_persisted_power_save = power_save;
    s_has_persisted_power_save = true;
    return ESP_OK;
}

static esp_err_t apply_wifi_power_save(void)
{
    wifi_mode_t mode = WIFI_MODE_NULL;
    esp_err_t err = esp_wifi_get_mode(&mode);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "get Wi-Fi mode for power-save failed: %s", esp_err_to_name(err));
        return err;
    }

    if (mode == WIFI_MODE_AP) {
        if (s_wifi_power_save) {
            ESP_LOGW(TAG, "Wi-Fi power-save requested, but AP-only mode must keep beaconing");
        }
        return ESP_OK;
    }

    wifi_ps_type_t ps = s_wifi_power_save ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE;
    err = esp_wifi_set_ps(ps);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set Wi-Fi power-save %s failed: %s",
                 s_wifi_power_save ? "MIN_MODEM" : "NONE",
                 esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "Wi-Fi power-save: %s", s_wifi_power_save ? "MIN_MODEM" : "NONE");
    return ESP_OK;
}

static esp_err_t configure_ap_interface(void)
{
    wifi_config_t ap_cfg = {
        .ap = {
            .channel = CONFIG_WIFI_AP_CHANNEL,
            .max_connection = AP_MAX_CONN,
        },
    };
    size_t pass_len = strlen(CONFIG_WIFI_AP_PASSWORD);

    strncpy((char *)ap_cfg.ap.ssid, s_ap_ssid, sizeof(ap_cfg.ap.ssid) - 1);
    ap_cfg.ap.ssid_len = (uint8_t)strlen(s_ap_ssid);

    if (pass_len == 0) {
        ap_cfg.ap.authmode = WIFI_AUTH_OPEN;
    } else {
        if (pass_len < 8 || pass_len > sizeof(ap_cfg.ap.password) - 1) {
            ESP_LOGE(TAG, "AP password must be 8..%u characters when set", (unsigned)(sizeof(ap_cfg.ap.password) - 1));
            return ESP_ERR_INVALID_ARG;
        }
        ap_cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
        memcpy(ap_cfg.ap.password, CONFIG_WIFI_AP_PASSWORD, pass_len);
    }

    esp_err_t err = esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set AP config failed: %s", esp_err_to_name(err));
    }
    return err;
}

static esp_err_t configure_sta_interface(const char *ssid, const char *password)
{
    wifi_config_t sta_cfg = {0};
    size_t ssid_len = strnlen(ssid, sizeof(sta_cfg.sta.ssid) + 1);
    size_t pass_len = strnlen(password, sizeof(sta_cfg.sta.password) + 1);

    if (ssid_len == 0 || ssid_len > sizeof(sta_cfg.sta.ssid)) {
        ESP_LOGE(TAG, "STA SSID length must be 1..%u bytes", (unsigned)sizeof(sta_cfg.sta.ssid));
        return ESP_ERR_INVALID_ARG;
    }
    if (pass_len > sizeof(sta_cfg.sta.password)) {
        ESP_LOGE(TAG, "STA password length must be <= %u bytes", (unsigned)sizeof(sta_cfg.sta.password));
        return ESP_ERR_INVALID_ARG;
    }

    memcpy(sta_cfg.sta.ssid, ssid, ssid_len);
    memcpy(sta_cfg.sta.password, password, pass_len);

    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &sta_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set STA config failed: %s", esp_err_to_name(err));
        return err;
    }
    return apply_sta_ip_config(&s_static_ip);
}

static void prepare_sta_connection_wait(void)
{
    s_sta_reconnect_forever = false;
    xEventGroupClearBits(s_wifi_event_group, STA_CONNECTED_BIT | STA_FAIL_BIT);
    s_sta_retry_count = 0;
    s_connected = false;
    s_ip_str[0] = '\0';
}

static void prepare_persistent_sta_connection(void)
{
    s_sta_reconnect_forever = true;
    xEventGroupClearBits(s_wifi_event_group, STA_CONNECTED_BIT | STA_FAIL_BIT);
    s_sta_retry_count = 0;
    s_connected = false;
    s_ip_str[0] = '\0';
}

static esp_err_t wait_for_sta_connection(void)
{
    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group,
                                           STA_CONNECTED_BIT | STA_FAIL_BIT,
                                           pdTRUE, pdFALSE,
                                           pdMS_TO_TICKS(CONFIG_WIFI_STA_CONNECT_TIMEOUT_MS));

    if (bits & STA_CONNECTED_BIT) {
        return ESP_OK;
    }

    return ESP_ERR_TIMEOUT;
}

static esp_err_t switch_to_sta_only(void)
{
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "switch to STA-only failed: %s", esp_err_to_name(err));
        return err;
    }

    set_mode(WIFI_MGR_MODE_STA, s_connected);
    ESP_LOGI(TAG, "Wi-Fi switched to STA-only");
    return ESP_OK;
}

static esp_err_t start_ap(void)
{
    esp_err_t err = stop_wifi_if_running();
    if (err != ESP_OK) {
        return err;
    }

    err = esp_wifi_set_mode(WIFI_MODE_AP);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set AP mode failed: %s", esp_err_to_name(err));
        return err;
    }

    err = configure_ap_interface();
    if (err != ESP_OK) {
        return err;
    }

    err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "AP start failed: %s", esp_err_to_name(err));
        return err;
    }
    err = apply_wifi_power_save();
    if (err != ESP_OK) {
        return err;
    }

    set_mode(WIFI_MGR_MODE_AP, false);
    mdns_start_service();
    ESP_LOGI(TAG, "AP started: %s", s_ap_ssid);
    return ESP_OK;
}

static esp_err_t start_sta_with_credentials(const char *ssid, const char *password)
{
    esp_err_t err = stop_wifi_if_running();
    if (err != ESP_OK) {
        return err;
    }

    err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set STA mode failed: %s", esp_err_to_name(err));
        return err;
    }

    err = configure_sta_interface(ssid, password);
    if (err != ESP_OK) {
        return err;
    }

    prepare_persistent_sta_connection();
    set_mode(WIFI_MGR_MODE_STA, false);
    err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "STA start failed: %s", esp_err_to_name(err));
        return err;
    }
    err = apply_wifi_power_save();
    if (err != ESP_OK) {
        return err;
    }

    mdns_start_service();
    ESP_LOGI(TAG, "STA started, connecting to %s", ssid);
    return ESP_OK;
}

static esp_err_t start_apsta_with_credentials(const char *ssid, const char *password)
{
    esp_err_t err = stop_wifi_if_running();
    if (err != ESP_OK) {
        return err;
    }

    err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set APSTA mode failed: %s", esp_err_to_name(err));
        return err;
    }

    err = configure_ap_interface();
    if (err != ESP_OK) {
        return err;
    }

    err = configure_sta_interface(ssid, password);
    if (err != ESP_OK) {
        return err;
    }

    prepare_persistent_sta_connection();
    set_mode(WIFI_MGR_MODE_APSTA, false);
    err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "APSTA start failed: %s", esp_err_to_name(err));
        return err;
    }
    err = apply_wifi_power_save();
    if (err != ESP_OK) {
        return err;
    }

    mdns_start_service();
    ESP_LOGI(TAG, "APSTA started, connecting STA to %s", ssid);
    return ESP_OK;
}

static esp_err_t start_apsta_validation_mode(const char *ssid, const char *password)
{
    esp_err_t err = stop_wifi_if_running();
    if (err != ESP_OK) {
        return err;
    }

    err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set APSTA mode failed: %s", esp_err_to_name(err));
        return err;
    }

    err = configure_ap_interface();
    if (err != ESP_OK) {
        return err;
    }

    err = configure_sta_interface(ssid, password);
    if (err != ESP_OK) {
        return err;
    }

    prepare_sta_connection_wait();
    set_mode(WIFI_MGR_MODE_APSTA, false);
    err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "APSTA start failed: %s", esp_err_to_name(err));
        return err;
    }
    err = apply_wifi_power_save();
    if (err != ESP_OK) {
        return err;
    }

    ESP_LOGI(TAG, "APSTA started, connecting STA to %s", ssid);
    err = wait_for_sta_connection();
    if (err == ESP_OK) {
        set_mode(WIFI_MGR_MODE_APSTA, true);
        ESP_LOGI(TAG, "Candidate Wi-Fi validated via APSTA");
        return ESP_OK;
    }

    set_mode(WIFI_MGR_MODE_APSTA, false);
    ESP_LOGW(TAG, "Candidate Wi-Fi validation failed for %s", ssid);
    return ESP_ERR_TIMEOUT;
}

static esp_err_t start_apsta_or_ap_fallback(void)
{
    if (!s_has_active_sta_config) {
        ESP_LOGI(TAG, "APSTA requested without STA credentials, starting AP-only");
        return start_ap();
    }

    return start_apsta_with_credentials(s_active_ssid, s_active_pass);
}

static esp_err_t start_saved_or_default_mode(void)
{
    if (s_has_active_sta_config) {
        if (s_has_saved_mode && s_saved_mode == WIFI_MGR_MODE_APSTA) {
            esp_err_t err = start_apsta_or_ap_fallback();
            if (err == ESP_OK) {
                set_restore_sta_state(s_active_ssid, s_active_pass);
            }
            return err;
        }

        esp_err_t err = start_sta_with_credentials(s_active_ssid, s_active_pass);
        if (err == ESP_OK) {
            set_restore_sta_state(s_active_ssid, s_active_pass);
            return ESP_OK;
        }
        ESP_LOGW(TAG, "active STA start failed: %s", esp_err_to_name(err));
    }

    if (s_has_saved_mode && s_saved_mode == WIFI_MGR_MODE_APSTA) {
        return start_apsta_or_ap_fallback();
    }

    clear_restore_sta_state();
    return start_ap();
}

static void wifi_transition_task(void *arg)
{
    (void)arg;

    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        while (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(TRANSITION_DELAY_MS)) > 0) {
        }

        switch (s_pending_transition) {
        case WIFI_TRANSITION_NONE:
            break;
        case WIFI_TRANSITION_STA_ONLY:
            if (switch_to_sta_only() != ESP_OK) {
                ESP_LOGW(TAG, "deferred STA-only transition failed");
            }
            break;
        case WIFI_TRANSITION_AP_ONLY:
            if (start_ap() != ESP_OK) {
                ESP_LOGW(TAG, "deferred AP-only transition failed");
            }
            break;
        case WIFI_TRANSITION_RESTORE_ACTIVE:
            if (s_has_restore_sta_config && start_sta_with_credentials(s_restore_ssid, s_restore_pass) == ESP_OK) {
                ESP_LOGI(TAG, "restored last known good Wi-Fi");
            } else if (start_ap() != ESP_OK) {
                ESP_LOGW(TAG, "deferred restore failed and AP fallback could not start");
            }
            break;
        }
    }
}

static void cancel_transition_task(void)
{
    s_pending_transition = WIFI_TRANSITION_NONE;
}

static esp_err_t schedule_transition(wifi_transition_action_t action)
{
    if (!s_transition_task) {
        ESP_LOGE(TAG, "Wi-Fi transition worker is not available");
        return ESP_ERR_INVALID_STATE;
    }

    s_pending_transition = action;
    xTaskNotifyGive(s_transition_task);
    return ESP_OK;
}

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                                int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT) {
        if (event_id == WIFI_EVENT_STA_START) {
            s_sta_retry_count = 0;
            ESP_LOGI(TAG, "STA started, initiating connection");
            esp_err_t err = esp_wifi_connect();
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "STA initial connect failed: %s", esp_err_to_name(err));
                xEventGroupSetBits(s_wifi_event_group, STA_FAIL_BIT);
            }
        } else if (event_id == WIFI_EVENT_STA_CONNECTED) {
            if (s_sta_netif != NULL) {
                esp_err_t ip6_err = esp_netif_create_ip6_linklocal(s_sta_netif);
                if (ip6_err != ESP_OK) {
                    ESP_LOGD(TAG, "create IPv6 linklocal returned: %s", esp_err_to_name(ip6_err));
                }
            }
        } else if (event_id == WIFI_EVENT_STA_DISCONNECTED) {
            s_disconnect_count++;
            if (s_sta_reconnect_forever || s_sta_retry_count < STA_MAX_RETRY) {
                s_sta_retry_count++;
                if (s_sta_reconnect_forever) {
                    ESP_LOGI(TAG, "STA disconnected, retrying");
                } else {
                    ESP_LOGI(TAG, "STA disconnected, retrying (%d/%d)", s_sta_retry_count, STA_MAX_RETRY);
                }
                esp_err_t err = esp_wifi_connect();
                if (err != ESP_OK) {
                    ESP_LOGE(TAG, "STA reconnect failed: %s", esp_err_to_name(err));
                    xEventGroupSetBits(s_wifi_event_group, STA_FAIL_BIT);
                }
            } else {
                ESP_LOGW(TAG, "STA connect failed after %d retries", STA_MAX_RETRY);
                xEventGroupSetBits(s_wifi_event_group, STA_FAIL_BIT);
            }
            s_connected = false;
            s_ip_str[0] = '\0';
            s_ipv6_str[0] = '\0';
            s_ipv6_is_global = false;
        }
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)event_data;
        snprintf(s_ip_str, sizeof(s_ip_str), IPSTR, IP2STR(&event->ip_info.ip));
        ESP_LOGI(TAG, "STA got IP: %s", s_ip_str);
        mdns_start_service();
        set_mode(s_mode, true);
        xEventGroupSetBits(s_wifi_event_group, STA_CONNECTED_BIT);
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_GOT_IP6) {
        ip_event_got_ip6_t *event = (ip_event_got_ip6_t *)event_data;
        if (event->esp_netif == s_sta_netif) {
            esp_ip6_addr_type_t addr_type = esp_netif_ip6_get_addr_type(&event->ip6_info.ip);
            bool is_global = (addr_type == ESP_IP6_ADDR_IS_GLOBAL ||
                              addr_type == ESP_IP6_ADDR_IS_UNIQUE_LOCAL);
            if (is_global || !s_ipv6_is_global || s_ipv6_str[0] == '\0') {
                snprintf(s_ipv6_str, sizeof(s_ipv6_str), IPV6STR,
                         IPV62STR(event->ip6_info.ip));
                s_ipv6_is_global = is_global;
                ESP_LOGI(TAG, "STA got IPv6 (%s): %s",
                         is_global ? "global" : "link-local", s_ipv6_str);
            }
        }
    }
}

esp_err_t wifi_manager_init(void)
{
    if (s_mdns_mutex == NULL) {
        s_mdns_mutex = xSemaphoreCreateMutexStatic(&s_mdns_mutex_buf);
    }
    // Init NVS
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGE(TAG, "NVS partition is not readable; refusing to erase shared NVS automatically: %s", esp_err_to_name(err));
        return err;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS init failed: %s", esp_err_to_name(err));
        return err;
    }

    // Init netif
    err = esp_netif_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "netif init failed: %s", esp_err_to_name(err));
        return err;
    }

    // Create default event loop
    err = esp_event_loop_create_default();
    if (err == ESP_OK) {
        s_event_loop_owned = true;
    } else if (err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "event loop create failed: %s", esp_err_to_name(err));
        return err;
    }

    // Create netif interfaces
    s_ap_netif = esp_netif_create_default_wifi_ap();
    s_sta_netif = esp_netif_create_default_wifi_sta();
    if (!s_ap_netif || !s_sta_netif) {
        ESP_LOGE(TAG, "failed to create default Wi-Fi netifs");
        wifi_manager_cleanup_partial_init();
        return ESP_ERR_NO_MEM;
    }

    // Init WiFi with default config
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "WiFi init failed: %s", esp_err_to_name(err));
        wifi_manager_cleanup_partial_init();
        return err;
    }
    s_wifi_inited = true;

    err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "WiFi storage mode setup failed: %s", esp_err_to_name(err));
        wifi_manager_cleanup_partial_init();
        return err;
    }

    // Lock Wi-Fi to 20 MHz to make room for BLE under TDM coexistence (the
    // ESP32-S3 shares one 2.4 GHz radio between them). The tuner control path
    // and Web UI are low-throughput, so HT40 is not worth the coex cost.
    // These are best-effort: they apply once each interface starts.
    esp_err_t bw = esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW_HT20);
    if (bw != ESP_OK) {
        ESP_LOGD(TAG, "STA HT20 preset: %s", esp_err_to_name(bw));
    }
    bw = esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW_HT20);
    if (bw != ESP_OK) {
        ESP_LOGD(TAG, "AP HT20 preset: %s", esp_err_to_name(bw));
    }

    // Keep Wi-Fi low-latency until persisted settings are loaded and a mode starts.
    esp_wifi_set_ps(WIFI_PS_NONE);

    // Create event group for STA signaling
    s_wifi_event_group = xEventGroupCreate();
    if (s_wifi_event_group == NULL) {
        ESP_LOGE(TAG, "failed to create event group");
        wifi_manager_cleanup_partial_init();
        return ESP_ERR_NO_MEM;
    }

    BaseType_t task_ok = xTaskCreate(wifi_transition_task,
                                     "wifi_transition",
                                     TRANSITION_TASK_STACK,
                                     NULL,
                                     tskIDLE_PRIORITY + 1,
                                     &s_transition_task);
    if (task_ok != pdPASS) {
        s_transition_task = NULL;
        ESP_LOGE(TAG, "failed to create Wi-Fi transition worker");
        wifi_manager_cleanup_partial_init();
        return ESP_ERR_NO_MEM;
    }

    // Register event handlers
    err = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                               &wifi_event_handler, NULL, &s_wifi_event_instance);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "register WiFi event handler failed: %s", esp_err_to_name(err));
        wifi_manager_cleanup_partial_init();
        return err;
    }

    err = esp_event_handler_instance_register(IP_EVENT, ESP_EVENT_ANY_ID,
                                               &wifi_event_handler, NULL, &s_ip_event_instance);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "register IP event handler failed: %s", esp_err_to_name(err));
        wifi_manager_cleanup_partial_init();
        return err;
    }

    // Build AP SSID
    build_ap_ssid();
    (void)load_saved_mode();
    (void)load_saved_enabled();
    (void)load_saved_power_save();
    (void)load_saved_static_ip();

    if (!s_wifi_enabled) {
        clear_restore_sta_state();
        set_mode(WIFI_MGR_MODE_OFF, false);
        ESP_LOGW(TAG, "Wi-Fi disabled by persisted configuration");
        return ESP_OK;
    }

    err = load_active_sta_credentials();
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "found active STA credentials for %s", s_active_ssid);
        err = start_saved_or_default_mode();
    } else {
        ESP_LOGI(TAG, "no active STA credentials, starting AP-only");
        clear_restore_sta_state();
        err = start_saved_or_default_mode();
    }

    if (err == ESP_OK) {
        ESP_LOGI(TAG,
                 "Wi-Fi ready: mode=%s, ap_ssid=%s, connected=%s, ip=%s",
                 wifi_mode_name_local(s_mode),
                 s_ap_ssid[0] ? s_ap_ssid : "<unset>",
                 s_connected ? "yes" : "no",
                 s_ip_str[0] ? s_ip_str : "<none>");
    }

    return err;
}

const char *wifi_manager_get_ip(void)
{
    if (!s_connected) {
        return NULL;
    }
    return s_ip_str[0] ? s_ip_str : NULL;
}

const char *wifi_manager_get_ipv6(void)
{
    if (!s_connected) {
        return NULL;
    }
    return s_ipv6_str[0] ? s_ipv6_str : NULL;
}

const char *wifi_manager_get_mdns_host(void)
{
    return WIFI_MDNS_FQDN;
}

bool wifi_manager_is_mdns_active(void)
{
    mdns_lock();
    bool active = s_mdns_active;
    mdns_unlock();
    return active;
}

void wifi_manager_get_static_ip(wifi_static_ip_cfg_t *out)
{
    if (out == NULL) {
        return;
    }
    *out = s_static_ip;
}

esp_err_t wifi_manager_set_static_ip(const wifi_static_ip_cfg_t *cfg)
{
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    wifi_static_ip_cfg_t candidate = *cfg;
    normalize_static_ip_cfg(&candidate);
    if (candidate.enabled && !validate_static_ip_cfg(&candidate, NULL, NULL, NULL)) {
        return ESP_ERR_INVALID_ARG;
    }

    wifi_static_ip_cfg_t prev = s_static_ip;
    bool applied_live = false;
    if (s_sta_netif != NULL &&
        (s_mode == WIFI_MGR_MODE_STA || s_mode == WIFI_MGR_MODE_APSTA)) {
        esp_err_t apply_err = apply_sta_ip_config(&candidate);
        if (apply_err != ESP_OK) {
            s_static_ip = prev;
            return apply_err;
        }
        applied_live = true;
    }

    esp_err_t err = write_saved_static_ip(&candidate);
    if (err != ESP_OK) {
        s_static_ip = prev;
        if (applied_live) {
            (void)apply_sta_ip_config(&prev);
        }
        return err;
    }
    return ESP_OK;
}

wifi_mgr_mode_t wifi_manager_get_mode(void)
{
    return s_mode;
}

bool wifi_manager_is_enabled(void)
{
    return s_wifi_enabled;
}

bool wifi_manager_is_power_save_enabled(void)
{
    return s_wifi_power_save;
}

esp_err_t wifi_manager_set_enabled(bool enabled, bool persist)
{
    if (persist) {
        esp_err_t err = write_saved_enabled(enabled);
        if (err != ESP_OK) {
            return err;
        }
    } else {
        s_wifi_enabled = enabled;
    }

    cancel_transition_task();

    if (!enabled) {
        mdns_stop_service();
        esp_err_t err = stop_wifi_if_running();
        if (err != ESP_OK) {
            return err;
        }
        set_mode(WIFI_MGR_MODE_OFF, false);
        ESP_LOGW(TAG, "Wi-Fi disabled");
        return ESP_OK;
    }

    esp_err_t err = load_active_sta_credentials();
    if (err != ESP_OK) {
        clear_active_sta_state();
        clear_restore_sta_state();
    }
    err = start_saved_or_default_mode();
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Wi-Fi enabled");
    }
    return err;
}

static void wifi_power_off_task(void *arg)
{
    (void)arg;
    // Give the HTTP handler time to finish and flush its response first.
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_err_t err = wifi_manager_set_enabled(false, false);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "deferred Wi-Fi power off failed: %s", esp_err_to_name(err));
    } else {
        ESP_LOGW(TAG, "Wi-Fi powered off by web request");
    }
    s_power_off_pending = false;
    vTaskDelete(NULL);
}

esp_err_t wifi_manager_power_off_async(bool persist)
{
    if (persist) {
        esp_err_t err = write_saved_enabled(false);
        if (err != ESP_OK) {
            return err;
        }
    }
    if (__atomic_exchange_n(&s_power_off_pending, true, __ATOMIC_ACQ_REL)) {
        return ESP_OK;
    }
    BaseType_t ok = xTaskCreate(wifi_power_off_task, "wifi_off", 4096, NULL, 3, NULL);
    if (ok != pdPASS) {
        s_power_off_pending = false;
        ESP_LOGE(TAG, "failed to create Wi-Fi power off worker");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t wifi_manager_set_power_mode(wifi_mgr_power_mode_t mode, bool persist)
{
    switch (mode) {
    case WIFI_MGR_POWER_OFF:
        return wifi_manager_set_enabled(false, persist);
    case WIFI_MGR_POWER_ON:
    case WIFI_MGR_POWER_SAVE:
        break;
    default:
        return ESP_ERR_INVALID_ARG;
    }

    bool power_save = mode == WIFI_MGR_POWER_SAVE;
    if (persist) {
        esp_err_t err = write_saved_power_save(power_save);
        if (err != ESP_OK) {
            return err;
        }
    } else {
        s_wifi_power_save = power_save;
    }

    if (s_wifi_enabled && s_mode != WIFI_MGR_MODE_OFF) {
        if (persist) {
            esp_err_t err = write_saved_enabled(true);
            if (err != ESP_OK) {
                return err;
            }
        }
        return apply_wifi_power_save();
    }

    esp_err_t err = wifi_manager_set_enabled(true, persist);
    if (err != ESP_OK) {
        return err;
    }

    return apply_wifi_power_save();
}

esp_err_t wifi_manager_set_mode(wifi_mgr_mode_t mode, bool persist)
{
    if (mode != WIFI_MGR_MODE_AP && mode != WIFI_MGR_MODE_APSTA) {
        return ESP_ERR_INVALID_ARG;
    }

    if (persist) {
        esp_err_t err = write_saved_mode(mode);
        if (err != ESP_OK) {
            return err;
        }
        err = write_saved_enabled(true);
        if (err != ESP_OK) {
            return err;
        }
    } else {
        s_wifi_enabled = true;
    }

    cancel_transition_task();
    if (mode == WIFI_MGR_MODE_AP) {
        return start_ap();
    }

    return start_apsta_or_ap_fallback();
}

esp_err_t wifi_manager_set_sta_config(const char *ssid, const char *password)
{
    if (!ssid || !*ssid) {
        ESP_LOGE(TAG, "set_sta_config: SSID is required");
        return ESP_ERR_INVALID_ARG;
    }

    const char *normalized_password = password ? password : "";
    bool credentials_unchanged = active_sta_credentials_match(ssid, normalized_password);

    if (credentials_unchanged && s_connected) {
        set_restore_sta_state(ssid, normalized_password);
        if (s_mode == WIFI_MGR_MODE_STA) {
            return ESP_OK;
        }

        esp_err_t err = schedule_transition(WIFI_TRANSITION_STA_ONLY);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "STA-only transition scheduling failed: %s", esp_err_to_name(err));
        }
        return err;
    }

    if (!credentials_unchanged) {
        esp_err_t err = check_sta_config_write_cooldown("set");
        if (err != ESP_OK) {
            return err;
        }
    }

    bool can_restore = s_has_restore_sta_config;

    cancel_transition_task();

    esp_err_t err = start_apsta_validation_mode(ssid, normalized_password);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "candidate Wi-Fi validation failed for %s", ssid);
        if (can_restore) {
            err = schedule_transition(WIFI_TRANSITION_RESTORE_ACTIVE);
        } else {
            err = schedule_transition(WIFI_TRANSITION_AP_ONLY);
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "failed to queue recovery transition: %s", esp_err_to_name(err));
        }
        return ESP_ERR_TIMEOUT;
    }

    if (!credentials_unchanged) {
        err = write_active_sta_credentials(ssid, normalized_password);
        if (err != ESP_OK) {
            if (can_restore) {
                esp_err_t restore_err = schedule_transition(WIFI_TRANSITION_RESTORE_ACTIVE);
                if (restore_err != ESP_OK) {
                    ESP_LOGE(TAG, "failed to queue restore after NVS write failure: %s", esp_err_to_name(restore_err));
                }
            } else {
                esp_err_t ap_err = schedule_transition(WIFI_TRANSITION_AP_ONLY);
                if (ap_err != ESP_OK) {
                    ESP_LOGE(TAG, "failed to queue AP fallback after NVS write failure: %s", esp_err_to_name(ap_err));
                }
            }
            return err;
        }
        mark_sta_config_write();
    }

    set_restore_sta_state(ssid, normalized_password);

    err = schedule_transition(WIFI_TRANSITION_STA_ONLY);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "STA-only transition scheduling failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "new active STA config validated and saved: %s", ssid);
    return ESP_OK;
}

esp_err_t wifi_manager_clear_sta_config(void)
{
    bool had_config = s_has_active_sta_config || s_has_restore_sta_config;
    if (had_config) {
        esp_err_t err = check_sta_config_write_cooldown("clear");
        if (err != ESP_OK) {
            return err;
        }
    }

    cancel_transition_task();

    esp_err_t err = erase_active_sta_credentials();
    if (err != ESP_OK) {
        return err;
    }
    if (had_config) {
        mark_sta_config_write();
    }

    if (s_mode == WIFI_MGR_MODE_OFF) {
        ESP_LOGI(TAG, "active STA credentials cleared while Wi-Fi is disabled");
        return ESP_OK;
    }

    if (s_mode != WIFI_MGR_MODE_AP || s_connected) {
        err = schedule_transition(WIFI_TRANSITION_AP_ONLY);
        if (err != ESP_OK) {
            return err;
        }
    }

    ESP_LOGI(TAG, "active STA credentials cleared");
    return ESP_OK;
}

void wifi_manager_register_event_cb(wifi_mgr_event_cb_t cb, void *ctx)
{
    s_event_cb = cb;
    s_event_cb_ctx = ctx;
}

void wifi_manager_get_ap_ssid(char *buf, size_t buf_len)
{
    if (buf && buf_len > 0) {
        strncpy(buf, s_ap_ssid, buf_len - 1);
        buf[buf_len - 1] = '\0';
    }
}

bool wifi_manager_is_connected(void)
{
    return s_connected;
}

bool wifi_manager_has_sta_config(void)
{
    return s_has_active_sta_config;
}

void wifi_manager_get_sta_ssid(char *buf, size_t buf_len)
{
    if (buf == NULL || buf_len == 0) {
        return;
    }

    buf[0] = '\0';
    if (s_has_active_sta_config) {
        strncpy(buf, s_active_ssid, buf_len - 1);
        buf[buf_len - 1] = '\0';
    }
}

bool wifi_manager_can_restore_sta_config(void)
{
    return s_has_restore_sta_config;
}

esp_err_t wifi_manager_get_link_info(wifi_mgr_link_info_t *info)
{
    if (info == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    memset(info, 0, sizeof(*info));
    info->disconnect_count = s_disconnect_count;

    if (!s_connected) {
        return ESP_ERR_INVALID_STATE;
    }

    wifi_ap_record_t ap = {0};
    esp_err_t err = esp_wifi_sta_get_ap_info(&ap);
    if (err != ESP_OK) {
        return err;
    }

    uint8_t protocol_bitmap = 0;
    err = esp_wifi_get_protocol(WIFI_IF_STA, &protocol_bitmap);
    if (err != ESP_OK) {
        return err;
    }

    wifi_bandwidth_t bandwidth = WIFI_BW_HT20;
    err = esp_wifi_get_bandwidth(WIFI_IF_STA, &bandwidth);
    if (err != ESP_OK) {
        return err;
    }

    info->available = true;
    info->rssi = ap.rssi;
    info->primary_channel = ap.primary;
    info->second_channel = (uint8_t)ap.second;
    info->authmode = (uint8_t)ap.authmode;
    info->protocol_bitmap = protocol_bitmap;
    info->bandwidth = (uint8_t)bandwidth;
    return ESP_OK;
}
