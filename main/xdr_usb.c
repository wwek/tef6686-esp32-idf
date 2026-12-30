// USB CDC transport for XDR-GTK protocol. Drives the reactor loop and
// delegates protocol semantics to xdr_core.
//
// Loop cadence: usb_cdc_read_line returns immediately when no data, then
// vTaskDelay(10ms) yields. The 15Hz status push is gated by last_push tick
// stamp, so the cadence does not need to be exactly 67ms.

#include "xdr_usb.h"

#include "xdr_core.h"
#include "app_settings.h"
#include "net_audio.h"
#include "rtsp_audio.h"
#include "audio.h"
#include "audio_profile.h"
#include "auth_manager.h"
#include "firmware_info.h"
#include "tef6686.h"
#include "tef6686_xtal_config.h"
#include "usb_cdc.h"
#include "wifi_manager.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <inttypes.h>
#include <string.h>

#ifndef CONFIG_XDR_USB_TASK_STACK
#define CONFIG_XDR_USB_TASK_STACK 6144
#endif
#ifndef CONFIG_XDR_USB_TASK_PRIO
#define CONFIG_XDR_USB_TASK_PRIO 4
#endif

#define LOOP_DELAY_MS       10
#define WIFI_MGMT_MAX_SSID_LEN 32
#define WIFI_MGMT_MAX_PASS_LEN 64

static const char *TAG = "xdr_usb";

// Forward declarations for management command handlers defined later in this file.
static bool version_mgmt_handle_line(const char *line);
static bool auth_mgmt_handle_line(const char *line);
static bool tef_config_mgmt_handle_line(const char *line);
static bool app_settings_mgmt_handle_line(const char *line);
static bool audio_profile_mgmt_handle_line(const char *line);
static bool wifi_mgmt_handle_line(const char *line);
static bool ble_mgmt_handle_line(const char *line);
static bool tcp_mgmt_handle_line(const char *line);
static bool net_audio_mgmt_handle_line(const char *line);
static bool rtsp_audio_mgmt_handle_line(const char *line);

static TaskHandle_t s_task;
static volatile bool s_running;
static xdr_client_t s_client;

// ---- Transport primitives for the shared reactor ---------------------

static bool usb_transport_connected(xdr_client_t *c)
{
    (void)c;
    return usb_cdc_connected();
}

static int usb_transport_read_line(xdr_client_t *c, char *buf, int buf_size)
{
    (void)c;
    return usb_cdc_read_line(buf, buf_size);
}

static void usb_ext_ext_tx(void *ctx, const char *buf)
{
    (void)ctx;
    (void)usb_cdc_write_str(buf);
}

static bool usb_transport_pre_handshake(xdr_client_t *c, const char *line)
{
    (void)c;
    if (line && line[0] == '@') {
        (void)xdr_core_ext_handle_pre_handshake_line(line, usb_ext_ext_tx, NULL);
        return true;
    }
    if (auth_mgmt_handle_line(line)) {
        return true;
    }
    if (version_mgmt_handle_line(line)) {
        return true;
    }
    if (tef_config_mgmt_handle_line(line)) {
        return true;
    }
    if (app_settings_mgmt_handle_line(line)) {
        return true;
    }
    if (audio_profile_mgmt_handle_line(line)) {
        return true;
    }
    if (ble_mgmt_handle_line(line)) {
        return true;
    }
    if (tcp_mgmt_handle_line(line)) {
        return true;
    }
    if (net_audio_mgmt_handle_line(line)) {
        return true;
    }
    if (rtsp_audio_mgmt_handle_line(line)) {
        return true;
    }
    return wifi_mgmt_handle_line(line);
}

static const xdr_transport_t s_usb_transport = {
    .name = "usb",
    .connected = usb_transport_connected,
    .read_line = usb_transport_read_line,
    .tx = usb_cdc_client_tx,
    .pre_handshake_line = usb_transport_pre_handshake,
};

static const char *wifi_mgmt_mode_name(wifi_mgr_mode_t mode)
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

static bool version_mgmt_handle_line(const char *line)
{
    if (strcmp(line, "VI") != 0) {
        return false;
    }

    char resp[320];
    firmware_info_format_line(resp, sizeof(resp), "VI");
    (void)usb_cdc_write_fmt("%s\n", resp);
    return true;
}

static void wifi_mgmt_send_status(const char *prefix)
{
    char ap_ssid[33] = {0};
    const char *ip = wifi_manager_get_ip();

    wifi_manager_get_ap_ssid(ap_ssid, sizeof(ap_ssid));
    (void)usb_cdc_write_fmt("%s,mode=%s,connected=%d,saved=%d,ip=%s,ap_ssid=%s,enabled=%d,ps=%d\n",
                            prefix,
                            wifi_mgmt_mode_name(wifi_manager_get_mode()),
                            wifi_manager_is_connected() ? 1 : 0,
                            wifi_manager_has_sta_config() ? 1 : 0,
                            ip ? ip : "",
                            ap_ssid,
                            wifi_manager_is_enabled() ? 1 : 0,
                            wifi_manager_is_power_save_enabled() ? 1 : 0);
}

static void wifi_mgmt_send_error(const char *prefix, esp_err_t err)
{
    if (err == WIFI_MANAGER_ERR_RATE_LIMIT) {
        (void)usb_cdc_write_fmt("%s,ERR,rate_limited,retry_after_s=%d\n",
                                prefix,
                                WIFI_MANAGER_STA_CONFIG_WRITE_COOLDOWN_SECONDS);
    } else if (err == ESP_ERR_TIMEOUT) {
        (void)usb_cdc_write_fmt("%s,ERR,validation_failed,rollback=%d\n",
                                prefix,
                                wifi_manager_can_restore_sta_config() ? 1 : 0);
    } else if (err == ESP_ERR_INVALID_ARG) {
        (void)usb_cdc_write_fmt("%s,ERR,invalid_arg\n", prefix);
    } else {
        (void)usb_cdc_write_fmt("%s,ERR,%s\n", prefix, esp_err_to_name(err));
    }
}

static void audio_profile_mgmt_send_status(const char *prefix)
{
    const audio_profile_config_t *active = audio_profile_get_active();

    (void)usb_cdc_write_fmt("%s,profile=%s,sample_rate=%" PRIu32 ",i2s_bits=%d,usb_bits=%d,bits=%d,role=%s,mclk=%d\n",
                            prefix,
                            active->name,
                            active->sample_rate,
                            active->i2s_bits_per_sample,
                            active->usb_bits_per_sample,
                            active->usb_bits_per_sample,
                            active->i2s_master ? "master" : "slave",
                            active->mclk_pin);
}

static void audio_profile_mgmt_send_error(const char *prefix, esp_err_t err)
{
    if (err == ESP_ERR_INVALID_ARG) {
        (void)usb_cdc_write_fmt("%s,ERR,invalid_arg,allowed=tef-digital-i2s|tef-analog-adc|empty\n", prefix);
    } else {
        (void)usb_cdc_write_fmt("%s,ERR,%s\n", prefix, esp_err_to_name(err));
    }
}

static bool audio_profile_mgmt_handle_line(const char *line)
{
    if (strcmp(line, "AD") == 0) {
        audio_diagnostics_t diag = {0};
        audio_get_diagnostics(&diag);
        (void)usb_cdc_write_fmt("AD,running=%d,loops=%" PRIu32 ",reads=%" PRIu32 ",timeouts=%" PRIu32 ",errors=%" PRIu32 ",last_bytes=%" PRIu32 ",raw_nonzero=%" PRIu32 ",raw_peak_hi16=%" PRId32 ",raw_peak_lo16=%" PRId32 ",usb_nonzero=%" PRIu32 ",usb_peak_i16=%" PRId32 ",usb_feeds=%" PRIu32 "\n",
                                diag.running ? 1 : 0,
                                diag.loop_count,
                                diag.i2s_read_count,
                                diag.i2s_read_timeout_count,
                                diag.i2s_read_error_count,
                                diag.i2s_last_bytes_read,
                                diag.i2s_raw_nonzero_frames,
                                diag.i2s_raw_peak_hi16,
                                diag.i2s_raw_peak_lo16,
                                diag.usb_nonzero_frames,
                                diag.usb_peak_i16,
                                diag.usb_feed_count);
        return true;
    }

    if (strcmp(line, "AI") == 0) {
        audio_profile_mgmt_send_status("AI");
        return true;
    }

    if (strncmp(line, "AS", 2) == 0) {
        if (line[2] != ',') {
            (void)usb_cdc_write_str("AS,ERR,usage=AS,<tef-digital-i2s|tef-analog-adc|empty>\n");
            return true;
        }

        if (line[3] == '\0') {
            esp_err_t err = audio_profile_clear_saved();
            if (err == ESP_OK) {
                (void)usb_cdc_write_str("AS,OK,profile=default,reboot_required=1\n");
            } else {
                audio_profile_mgmt_send_error("AS", err);
            }
            return true;
        }

        audio_input_profile_t profile;
        if (!audio_profile_parse_name(line + 3, &profile)) {
            audio_profile_mgmt_send_error("AS", ESP_ERR_INVALID_ARG);
            return true;
        }

        esp_err_t err = audio_profile_save(profile);
        if (err == ESP_OK) {
            (void)usb_cdc_write_fmt("AS,OK,profile=%s,reboot_required=1\n", audio_profile_name(profile));
        } else {
            audio_profile_mgmt_send_error("AS", err);
        }
        return true;
    }

    return false;
}

static void tef_config_mgmt_send_status(const char *prefix)
{
    uint8_t saved_xtal = 0;
    bool has_saved_xtal = tef6686_xtal_config_get_saved(&saved_xtal);
    uint8_t active_xtal = tef6686_xtal_config_get_active();
    uint8_t next_xtal = has_saved_xtal ? saved_xtal : tef6686_xtal_config_get_default();

    (void)usb_cdc_write_fmt("%s,xtal=%u,name=%s,hz=%" PRIu32 ",saved=%u,next=%u,next_name=%s,reboot_required=%u\n",
                            prefix,
                            active_xtal,
                            tef6686_xtal_type_name(active_xtal),
                            tef6686_xtal_type_hz(active_xtal),
                            has_saved_xtal ? 1 : 0,
                            next_xtal,
                            tef6686_xtal_type_name(next_xtal),
                            next_xtal != active_xtal ? 1 : 0);
}

static void tef_config_mgmt_send_error(const char *prefix, esp_err_t err)
{
    if (err == ESP_ERR_INVALID_ARG) {
        (void)usb_cdc_write_fmt("%s,ERR,invalid_arg,allowed=0|1|2|3|empty\n", prefix);
    } else {
        (void)usb_cdc_write_fmt("%s,ERR,%s\n", prefix, esp_err_to_name(err));
    }
}

static bool tef_config_mgmt_handle_line(const char *line)
{
    if (strcmp(line, "TI") == 0) {
        tef_config_mgmt_send_status("TI");
        return true;
    }

    if (strncmp(line, "TS", 2) == 0) {
        if (line[2] != ',') {
            (void)usb_cdc_write_str("TS,ERR,usage=TS,<0|1|2|3|empty>\n");
            return true;
        }

        esp_err_t err;
        if (line[3] == '\0') {
            err = tef6686_xtal_config_clear_saved();
        } else if (line[4] == '\0' && line[3] >= '0' && line[3] <= '3') {
            err = tef6686_xtal_config_save((uint8_t)(line[3] - '0'));
        } else {
            tef_config_mgmt_send_error("TS", ESP_ERR_INVALID_ARG);
            return true;
        }

        if (err == ESP_OK) {
            tef_config_mgmt_send_status("TS,OK");
        } else {
            tef_config_mgmt_send_error("TS", err);
        }
        return true;
    }

    return false;
}

static void auth_mgmt_send_status(const char *prefix)
{
    auth_manager_status_t status = {0};
    auth_manager_get_status(&status);

    (void)usb_cdc_write_fmt("%s,changed=%d,auth=%s,failed=%" PRIu32 "\n",
                            prefix,
                            status.password_changed ? 1 : 0,
                            status.default_password_active ? "default" : "user",
                            status.failed_attempts);
}

static bool auth_mgmt_handle_line(const char *line)
{
    if (strcmp(line, "PI") == 0) {
        auth_mgmt_send_status("PI");
        return true;
    }

    if (strcmp(line, "PR") == 0) {
        esp_err_t err = auth_manager_reset_password();
        if (err == ESP_OK) {
            auth_mgmt_send_status("PR,OK");
        } else {
            (void)usb_cdc_write_fmt("PR,ERR,%s\n", esp_err_to_name(err));
        }
        return true;
    }

    return false;
}

static void app_settings_mgmt_send_status(const char *prefix)
{
    app_tuner_settings_t tuner = {0};
    app_device_settings_t device = {0};
    app_settings_get_tuner(&tuner);
    app_settings_get_device(&device);

    (void)usb_cdc_write_fmt("%s,band=%s,fm=%" PRIu32 ",mw=%" PRIu32 ",volume=%u,agc=%u,antenna=%u\n",
                            prefix,
                            tef_band_name(tuner.active_band),
                            tuner.fm_freq_khz,
                            tuner.mw_freq_khz,
                            (unsigned)tuner.volume,
                            (unsigned)tuner.agc_index,
                            (unsigned)device.antenna_index);
}

static bool app_settings_mgmt_handle_line(const char *line)
{
    if (strcmp(line, "SI") == 0) {
        app_settings_mgmt_send_status("SI");
        return true;
    }

    if (strcmp(line, "SR") == 0) {
        esp_err_t err = app_settings_reset_all();
        if (err == ESP_OK) {
            app_settings_mgmt_send_status("SR,OK");
        } else {
            (void)usb_cdc_write_fmt("SR,ERR,%s\n", esp_err_to_name(err));
        }
        return true;
    }

    return false;
}

static bool wifi_mgmt_handle_line(const char *line)
{
    if (strcmp(line, "WI") == 0) {
        wifi_mgmt_send_status("WI");
        return true;
    }

    if (strncmp(line, "WE", 2) == 0) {
        if (line[2] != ',' || (line[3] != '0' && line[3] != '1' && line[3] != '2') || line[4] != '\0') {
            (void)usb_cdc_write_str("WE,ERR,usage=WE,<0|1|2>\n");
            return true;
        }

        wifi_mgr_power_mode_t mode = WIFI_MGR_POWER_OFF;
        if (line[3] == '1') {
            mode = WIFI_MGR_POWER_ON;
        } else if (line[3] == '2') {
            mode = WIFI_MGR_POWER_SAVE;
        }

        esp_err_t err = wifi_manager_set_power_mode(mode, true);
        if (err == ESP_OK) {
            wifi_mgmt_send_status("WE,OK");
        } else {
            wifi_mgmt_send_error("WE", err);
        }
        return true;
    }

    if (strncmp(line, "WM", 2) == 0) {
        if (line[2] != ',') {
            (void)usb_cdc_write_str("WM,ERR,usage=WM,<AP|APSTA>\n");
            return true;
        }

        wifi_mgr_mode_t mode;
        if (strcmp(line + 3, "AP") == 0) {
            mode = WIFI_MGR_MODE_AP;
        } else if (strcmp(line + 3, "APSTA") == 0) {
            mode = WIFI_MGR_MODE_APSTA;
        } else {
            (void)usb_cdc_write_str("WM,ERR,usage=WM,<AP|APSTA>\n");
            return true;
        }

        esp_err_t err = wifi_manager_set_mode(mode, true);
        if (err == ESP_OK) {
            wifi_mgmt_send_status("WM,OK");
        } else {
            wifi_mgmt_send_error("WM", err);
        }
        return true;
    }

    if (strcmp(line, "WC") == 0) {
        esp_err_t err = wifi_manager_clear_sta_config();
        if (err == ESP_OK) {
            wifi_mgmt_send_status("WC,OK");
        } else {
            wifi_mgmt_send_error("WC", err);
        }
        return true;
    }

    if (strncmp(line, "WF", 2) == 0) {
        if (line[2] != ',') {
            (void)usb_cdc_write_str("WF,ERR,usage=WF,<ssid>,<password>\n");
            return true;
        }

        const char *ssid_start = line + 3;
        const char *ssid_end = strchr(ssid_start, ',');
        if (!ssid_end) {
            (void)usb_cdc_write_str("WF,ERR,usage=WF,<ssid>,<password>\n");
            return true;
        }

        size_t ssid_len = (size_t)(ssid_end - ssid_start);
        const char *pass_start = ssid_end + 1;
        size_t pass_len = strlen(pass_start);
        if (ssid_len == 0 || ssid_len > WIFI_MGMT_MAX_SSID_LEN ||
            pass_len > WIFI_MGMT_MAX_PASS_LEN) {
            (void)usb_cdc_write_str("WF,ERR,invalid_arg\n");
            return true;
        }

        char ssid[WIFI_MGMT_MAX_SSID_LEN + 1];
        char password[WIFI_MGMT_MAX_PASS_LEN + 1];
        memcpy(ssid, ssid_start, ssid_len);
        ssid[ssid_len] = '\0';
        memcpy(password, pass_start, pass_len);
        password[pass_len] = '\0';

        esp_err_t err = wifi_manager_set_sta_config(ssid, password);
        if (err == ESP_OK) {
            wifi_mgmt_send_status("WF,OK");
        } else {
            wifi_mgmt_send_error("WF", err);
        }
        return true;
    }

    return false;
}

static bool ble_mgmt_handle_line(const char *line)
{
    // BI  — query BLE control-path state.
    // BE,0|1 — set BLE enabled (persists; takes effect after reboot).
    if (strcmp(line, "BI") == 0) {
        app_device_settings_t dev;
        app_settings_get_device(&dev);
        (void)usb_cdc_write_fmt("BI,enabled=%d,reboot_to_apply=1\n",
                                dev.ble_enabled ? 1 : 0);
        return true;
    }

    if (strncmp(line, "BE", 2) == 0) {
        if (line[2] != ',' || (line[3] != '0' && line[3] != '1') || line[4] != '\0') {
            (void)usb_cdc_write_str("BE,ERR,usage=BE,<0|1>\n");
            return true;
        }
        bool enabled = (line[3] == '1');
        esp_err_t err = app_settings_set_ble_enabled(enabled);
        if (err == ESP_OK) {
            (void)usb_cdc_write_fmt("BI,enabled=%d,reboot_to_apply=1\n",
                                    enabled ? 1 : 0);
        } else {
            (void)usb_cdc_write_fmt("BE,ERR,%s\n", esp_err_to_name(err));
        }
        return true;
    }

    return false;
}

static bool tcp_mgmt_handle_line(const char *line)
{
    // NI  — query TCP control-path state.
    // NE,0|1 — set TCP enabled (persists; takes effect after reboot).
    // NP,<password> — set TCP password (xdrd SHA1 challenge; reboot to apply).
    // NT,<port> — set TCP listen port (1..65535; reboot to apply).
    if (strcmp(line, "NI") == 0) {
        app_device_settings_t dev;
        app_settings_get_device(&dev);
        (void)usb_cdc_write_fmt("NI,enabled=%d,password_set=%d,port=%u,reboot_to_apply=1\n",
                                dev.tcp_enabled ? 1 : 0,
                                dev.tcp_password[0] != '\0' ? 1 : 0,
                                (unsigned)dev.tcp_port);
        return true;
    }

    if (strncmp(line, "NE", 2) == 0) {
        if (line[2] != ',' || (line[3] != '0' && line[3] != '1') || line[4] != '\0') {
            (void)usb_cdc_write_str("NE,ERR,usage=NE,<0|1>\n");
            return true;
        }
        bool enabled = (line[3] == '1');
        esp_err_t err = app_settings_set_tcp_enabled(enabled);
        if (err == ESP_OK) {
            (void)usb_cdc_write_fmt("NI,enabled=%d,reboot_to_apply=1\n", enabled ? 1 : 0);
        } else {
            (void)usb_cdc_write_fmt("NE,ERR,%s\n", esp_err_to_name(err));
        }
        return true;
    }

    if (strncmp(line, "NP", 2) == 0) {
        if (line[2] != ',') {
            (void)usb_cdc_write_str("NP,ERR,usage=NP,<password>\n");
            return true;
        }
        const char *pw = line + 3;
        esp_err_t err = app_settings_set_tcp_password(pw);
        if (err == ESP_OK) {
            (void)usb_cdc_write_str("NI,password_set=1,reboot_to_apply=1\n");
        } else {
            (void)usb_cdc_write_fmt("NP,ERR,%s\n", esp_err_to_name(err));
        }
        return true;
    }

    if (strncmp(line, "NT", 2) == 0) {
        if (line[2] != ',') {
            (void)usb_cdc_write_str("NT,ERR,usage=NT,<port 1..65535>\n");
            return true;
        }
        long port = strtol(line + 3, NULL, 10);
        if (port < 1 || port > 65535) {
            (void)usb_cdc_write_str("NT,ERR,invalid_port\n");
            return true;
        }
        esp_err_t err = app_settings_set_tcp_port((uint16_t)port);
        if (err == ESP_OK) {
            (void)usb_cdc_write_fmt("NI,port=%ld,reboot_to_apply=1\n", port);
        } else {
            (void)usb_cdc_write_fmt("NT,ERR,%s\n", esp_err_to_name(err));
        }
        return true;
    }

    return false;
}

static bool net_audio_mgmt_handle_line(const char *line)
{
    // OI  — query network audio state.
    // OE,0|1 — enable/disable (applies immediately, hot restart).
    // OH,<host> — set receiver host (empty allowed = off).
    // OP,<port> — set receiver port.
    if (strcmp(line, "OI") == 0) {
        app_device_settings_t dev;
        app_settings_get_device(&dev);
        net_audio_diagnostics_t diag = {0};
        net_audio_get_diagnostics(&diag);
        (void)usb_cdc_write_fmt("OI,enabled=%d,host=%s,port=%u,running=%d,test_tone=%d,sent=%u,err=%u,drops=%u\n",
                                dev.net_audio_enabled ? 1 : 0,
                                dev.net_audio_host[0] ? dev.net_audio_host : "<unset>",
                                (unsigned)dev.net_audio_port,
                                diag.running ? 1 : 0,
                                diag.test_tone ? 1 : 0,
                                (unsigned)diag.packets_sent,
                                (unsigned)diag.send_errors,
                                (unsigned)diag.ring_drops);
        return true;
    }

    if (strncmp(line, "OE", 2) == 0) {
        if (line[2] != ',' || (line[3] != '0' && line[3] != '1') || line[4] != '\0') {
            (void)usb_cdc_write_str("OE,ERR,usage=OE,<0|1>\n");
            return true;
        }
        bool enabled = (line[3] == '1');
        esp_err_t err = app_settings_set_net_audio_enabled(enabled);
        if (err != ESP_OK) {
            (void)usb_cdc_write_fmt("OE,ERR,%s\n", esp_err_to_name(err));
            return true;
        }
        // Apply immediately.
        app_device_settings_t dev;
        app_settings_get_device(&dev);
        if (enabled && dev.net_audio_host[0] != '\0') {
            net_audio_start(dev.net_audio_host, dev.net_audio_port);
        } else {
            net_audio_stop();
        }
        (void)usb_cdc_write_fmt("OI,enabled=%d,running=%d\n",
                                enabled ? 1 : 0, net_audio_is_running() ? 1 : 0);
        return true;
    }

    if (strncmp(line, "OH", 2) == 0) {
        if (line[2] != ',') {
            (void)usb_cdc_write_str("OH,ERR,usage=OH,<host>\n");
            return true;
        }
        esp_err_t err = app_settings_set_net_audio_host(line + 3);
        if (err != ESP_OK) {
            (void)usb_cdc_write_fmt("OH,ERR,%s\n", esp_err_to_name(err));
            return true;
        }
        (void)usb_cdc_write_str("OI,host_updated\n");
        return true;
    }

    if (strncmp(line, "OP", 2) == 0) {
        if (line[2] != ',') {
            (void)usb_cdc_write_str("OP,ERR,usage=OP,<port>\n");
            return true;
        }
        long port = strtol(line + 3, NULL, 10);
        if (port < 1 || port > 65535) {
            (void)usb_cdc_write_str("OP,ERR,invalid_port\n");
            return true;
        }
        esp_err_t err = app_settings_set_net_audio_port((uint16_t)port);
        if (err != ESP_OK) {
            (void)usb_cdc_write_fmt("OP,ERR,%s\n", esp_err_to_name(err));
        } else {
            (void)usb_cdc_write_fmt("OI,port=%ld\n", port);
        }
        return true;
    }

    // OT,0|1 — toggle test tone (instant; emits a calibration signal instead of
    // tuner audio, for verifying the RTP chain without an FM station).
    if (strncmp(line, "OT", 2) == 0) {
        if (line[2] != ',' || (line[3] != '0' && line[3] != '1') || line[4] != '\0') {
            (void)usb_cdc_write_str("OT,ERR,usage=OT,<0|1>\n");
            return true;
        }
        bool on = (line[3] == '1');
        net_audio_set_test_tone(on);
        (void)usb_cdc_write_fmt("OI,test_tone=%d\n", net_audio_test_tone_enabled() ? 1 : 0);
        return true;
    }

    return false;
}

static bool rtsp_audio_mgmt_handle_line(const char *line)
{
    // RI — query RTSP listen / session state.
    // RE,0|1 — enable/disable RTSP server (hot apply).
    // RP,<port> — set RTSP listen port (hot rebind when enabled).
    if (strcmp(line, "RI") == 0) {
        app_device_settings_t dev;
        app_settings_get_device(&dev);
        rtsp_audio_diagnostics_t diag = {0};
        rtsp_audio_get_diagnostics(&diag);
        (void)usb_cdc_write_fmt(
            "RI,enabled=%d,port=%u,listening=%d,playing=%d,peer=%s,session=%s\n",
            dev.rtsp_enabled ? 1 : 0,
            (unsigned)dev.rtsp_port,
            diag.listening ? 1 : 0,
            diag.playing ? 1 : 0,
            diag.peer[0] ? diag.peer : "<none>",
            diag.session[0] ? diag.session : "<none>");
        return true;
    }

    if (strncmp(line, "RE", 2) == 0) {
        if (line[2] != ',' || (line[3] != '0' && line[3] != '1') || line[4] != '\0') {
            (void)usb_cdc_write_str("RE,ERR,usage=RE,<0|1>\n");
            return true;
        }
        bool enabled = (line[3] == '1');
        esp_err_t err = app_settings_set_rtsp_enabled(enabled);
        if (err != ESP_OK) {
            (void)usb_cdc_write_fmt("RE,ERR,%s\n", esp_err_to_name(err));
            return true;
        }
        app_device_settings_t dev;
        app_settings_get_device(&dev);
        if (enabled) {
            err = rtsp_audio_start(dev.rtsp_port);
            if (err != ESP_OK) {
                (void)usb_cdc_write_fmt("RE,ERR,%s\n", esp_err_to_name(err));
                return true;
            }
        } else {
            (void)rtsp_audio_stop();
        }
        (void)usb_cdc_write_fmt("RI,enabled=%d,listening=%d\n",
                                enabled ? 1 : 0,
                                rtsp_audio_is_listening() ? 1 : 0);
        return true;
    }

    if (strncmp(line, "RP", 2) == 0) {
        if (line[2] != ',') {
            (void)usb_cdc_write_str("RP,ERR,usage=RP,<port>\n");
            return true;
        }
        long port = strtol(line + 3, NULL, 10);
        if (port < 1 || port > 65535) {
            (void)usb_cdc_write_str("RP,ERR,invalid_port\n");
            return true;
        }
        esp_err_t err = app_settings_set_rtsp_port((uint16_t)port);
        if (err != ESP_OK) {
            (void)usb_cdc_write_fmt("RP,ERR,%s\n", esp_err_to_name(err));
            return true;
        }
        app_device_settings_t dev;
        app_settings_get_device(&dev);
        if (dev.rtsp_enabled) {
            err = rtsp_audio_start((uint16_t)port);
            if (err != ESP_OK) {
                (void)usb_cdc_write_fmt("RP,ERR,%s\n", esp_err_to_name(err));
                return true;
            }
        }
        (void)usb_cdc_write_fmt("RI,port=%ld,listening=%d\n",
                                port, rtsp_audio_is_listening() ? 1 : 0);
        return true;
    }

    return false;
}

static void xdr_usb_task(void *arg)
{
    (void)arg;
    uint32_t last_push_ms = 0;

    ESP_LOGI(TAG, "USB XDR-GTK task started");

    while (s_running) {
        xdr_core_drive(&s_client, &last_push_ms);
        vTaskDelay(pdMS_TO_TICKS(LOOP_DELAY_MS));
    }

    if (s_client.active) {
        xdr_core_on_detach(&s_client);
    }
    ESP_LOGI(TAG, "USB XDR-GTK task stopped");
    vTaskDelete(NULL);
}

esp_err_t xdr_usb_start(void)
{
    if (s_task) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = xdr_core_init();
    if (err != ESP_OK) {
        return err;
    }

    s_running = true;
    memset(&s_client, 0, sizeof(s_client));
    s_client.transport = &s_usb_transport;
    s_client.tx = usb_cdc_client_tx;
    xdr_core_register_client(&s_client);

    if (xTaskCreate(xdr_usb_task, "xdr_usb",
                    CONFIG_XDR_USB_TASK_STACK, NULL,
                    CONFIG_XDR_USB_TASK_PRIO, &s_task) != pdPASS) {
        s_running = false;
        ESP_LOGE(TAG, "failed to spawn xdr_usb task");
        return ESP_FAIL;
    }

    return ESP_OK;
}

void xdr_usb_stop(void)
{
    s_running = false;
    // Task self-deletes on next loop iteration.
}
