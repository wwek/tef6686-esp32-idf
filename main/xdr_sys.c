// Local-admin @SYS,<domain>,<op>[,...] command handler (USB CDC only via RBAC).
// Consolidates audio, xtal, settings, auth, wifi, ble, tcp, net_audio, and rtsp
// management under the collision-free @ namespace with unified @ERR,<code>[,<detail>].

#include "xdr_sys.h"

#include "app_settings.h"
#include "audio.h"
#include "audio_profile.h"
#include "auth_manager.h"
#include "board_config.h"
#include "net_audio.h"
#include "rtsp_audio.h"
#include "tef6686.h"
#include "tef6686_xtal_config.h"
#include "wifi_manager.h"
#include "xdr_proto_util.h"
#include "net_audio_guard.h"
#include "esp_err.h"
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define SYS_WIFI_MAX_SSID_LEN   32U
#define SYS_WIFI_MAX_PASS_LEN   64U

static void sys_printf(xdr_ext_tx_fn tx, void *ctx, const char *fmt, ...)
{
    if (tx == NULL) {
        return;
    }
    char buf[384];
    va_list args;
    va_start(args, fmt);
    int len = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (len <= 0) {
        return;
    }
    if (len >= (int)sizeof(buf)) {
        len = (int)sizeof(buf) - 1;
        buf[len - 1] = '\n';
        buf[len] = '\0';
    }
    tx(ctx, buf);
}

static void sys_err(xdr_ext_tx_fn tx, void *ctx, const char *code, const char *detail)
{
    if (detail != NULL && detail[0] != '\0') {
        sys_printf(tx, ctx, "@ERR,%s,%s\n", code ? code : "failed", detail);
    } else {
        sys_printf(tx, ctx, "@ERR,%s\n", code ? code : "failed");
    }
}

static const char *wifi_mode_str(wifi_mgr_mode_t mode)
{
    switch (mode) {
    case WIFI_MGR_MODE_OFF:   return "OFF";
    case WIFI_MGR_MODE_AP:    return "AP";
    case WIFI_MGR_MODE_STA:   return "STA";
    case WIFI_MGR_MODE_APSTA: return "APSTA";
    default:                  return "UNKNOWN";
    }
}

static void send_wifi_status(xdr_ext_tx_fn tx, void *ctx)
{
    char ap_ssid[33] = {0};
    const char *ip = wifi_manager_get_ip();
    wifi_manager_get_ap_ssid(ap_ssid, sizeof(ap_ssid));
    sys_printf(tx, ctx,
               "@SYS,wifi,mode=%s,connected=%d,saved=%d,ip=%s,ap_ssid=%s,enabled=%d,ps=%d\n",
               wifi_mode_str(wifi_manager_get_mode()),
               wifi_manager_is_connected() ? 1 : 0,
               wifi_manager_has_sta_config() ? 1 : 0,
               ip ? ip : "",
               ap_ssid,
               wifi_manager_is_enabled() ? 1 : 0,
               wifi_manager_is_power_save_enabled() ? 1 : 0);
}

static void send_wifi_err(xdr_ext_tx_fn tx, void *ctx, esp_err_t err)
{
    if (err == WIFI_MANAGER_ERR_RATE_LIMIT) {
        sys_err(tx, ctx, "rate_limited", "wifi_cooldown");
    } else if (err == ESP_ERR_TIMEOUT) {
        sys_err(tx, ctx, "timeout",
                wifi_manager_can_restore_sta_config() ? "rollback_available" : "validation_failed");
    } else if (err == ESP_ERR_INVALID_ARG) {
        sys_err(tx, ctx, "arg", "wifi");
    } else {
        sys_err(tx, ctx, "failed", esp_err_to_name(err));
    }
}

static void handle_audio_domain(xdr_ext_tx_fn tx, void *ctx, const char *op, const char *rest)
{
#if !BOARD_HAS_I2S_AUDIO
    (void)op;
    (void)rest;
    sys_err(tx, ctx, "unsupported", "no_i2s");
    return;
#else
    if (strcasecmp(op, "get") == 0) {
        const audio_profile_config_t *active = audio_profile_get_active();
        sys_printf(tx, ctx,
                   "@SYS,audio,profile=%s,enabled=%d,sample_rate=%" PRIu32
                   ",i2s_bits=%d,usb_bits=%d,role=%s,bclk=%d,ws=%d,din=%d,mclk=%d\n",
                   active->name,
                   active->i2s_enabled ? 1 : 0,
                   active->sample_rate,
                   active->i2s_bits_per_sample,
                   active->usb_bits_per_sample,
                   !active->i2s_enabled ? "off" : (active->i2s_master ? "master" : "slave"),
                   active->bclk_pin,
                   active->ws_pin,
                   active->data_pin,
                   active->mclk_pin);
        return;
    }
    if (strcasecmp(op, "diag") == 0) {
        audio_diagnostics_t diag = {0};
        audio_get_diagnostics(&diag);
        sys_printf(tx, ctx,
                   "@SYS,audio,running=%d,loops=%" PRIu32 ",reads=%" PRIu32 ",timeouts=%" PRIu32
                   ",errors=%" PRIu32 ",last_bytes=%" PRIu32 ",raw_nonzero=%" PRIu32
                   ",raw_peak_hi16=%" PRId32 ",raw_peak_lo16=%" PRId32
                   ",usb_nonzero=%" PRIu32 ",usb_peak_i16=%" PRId32 ",usb_feeds=%" PRIu32 "\n",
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
        return;
    }
    if (strcasecmp(op, "set") == 0) {
        if (rest == NULL) {
            sys_err(tx, ctx, "arg", "usage=@SYS,audio,set,<disabled|tef-digital-i2s|tef-analog-adc|custom|default>");
            return;
        }
        if (rest[0] == '\0' || strcasecmp(rest, "default") == 0) {
            esp_err_t err = audio_profile_clear_saved();
            if (err == ESP_OK) {
                sys_printf(tx, ctx, "@SYS,audio,profile=default,reboot_required=1\n");
            } else {
                sys_err(tx, ctx, "failed", esp_err_to_name(err));
            }
            return;
        }
        audio_input_profile_t profile;
        if (!audio_profile_parse_name(rest, &profile)) {
            sys_err(tx, ctx, "arg", "allowed=disabled|tef-digital-i2s|tef-analog-adc|custom|default");
            return;
        }
        esp_err_t err = audio_profile_save(profile);
        if (err == ESP_OK) {
            sys_printf(tx, ctx, "@SYS,audio,profile=%s,reboot_required=1\n",
                       audio_profile_name(profile));
        } else {
            sys_err(tx, ctx, "failed", esp_err_to_name(err));
        }
        return;
    }
    sys_err(tx, ctx, "arg", "audio_op");
#endif
}

static void send_xtal_status(xdr_ext_tx_fn tx, void *ctx)
{
    uint8_t saved_xtal = 0;
    bool has_saved_xtal = tef6686_xtal_config_get_saved(&saved_xtal);
    uint8_t active_xtal = tef6686_xtal_config_get_active();
    uint8_t next_xtal = has_saved_xtal ? saved_xtal : tef6686_xtal_config_get_default();
    sys_printf(tx, ctx,
               "@SYS,xtal,xtal=%u,name=%s,hz=%" PRIu32 ",saved=%u,next=%u,next_name=%s,reboot_required=%u\n",
               (unsigned)active_xtal,
               tef6686_xtal_type_name(active_xtal),
               tef6686_xtal_type_hz(active_xtal),
               has_saved_xtal ? 1U : 0U,
               (unsigned)next_xtal,
               tef6686_xtal_type_name(next_xtal),
               next_xtal != active_xtal ? 1U : 0U);
}

static void handle_xtal_domain(xdr_ext_tx_fn tx, void *ctx, const char *op, const char *rest)
{
    if (strcasecmp(op, "get") == 0) {
        send_xtal_status(tx, ctx);
        return;
    }
    if (strcasecmp(op, "set") == 0) {
        if (rest == NULL) {
            sys_err(tx, ctx, "arg", "usage=@SYS,xtal,set,<0|1|2|3|default>");
            return;
        }
        esp_err_t err;
        if (rest[0] == '\0' || strcasecmp(rest, "default") == 0) {
            err = tef6686_xtal_config_clear_saved();
        } else {
            int32_t xtal = 0;
            if (!xdr_parse_strict_i32(rest, false, 0, 3, &xtal)) {
                sys_err(tx, ctx, "range", "xtal_0_to_3");
                return;
            }
            err = tef6686_xtal_config_save((uint8_t)xtal);
        }
        if (err == ESP_OK) {
            send_xtal_status(tx, ctx);
        } else {
            sys_err(tx, ctx, "failed", esp_err_to_name(err));
        }
        return;
    }
    sys_err(tx, ctx, "arg", "xtal_op");
}

static void send_settings_status(xdr_ext_tx_fn tx, void *ctx)
{
    app_tuner_settings_t tuner = {0};
    app_device_settings_t device = {0};
    app_settings_get_tuner(&tuner);
    app_settings_get_device(&device);
    sys_printf(tx, ctx,
               "@SYS,settings,band=%s,fm=%" PRIu32 ",mw=%" PRIu32 ",volume=%u,agc=%u,antenna=%u\n",
               tef_band_name(tuner.active_band),
               tuner.fm_freq_khz,
               tuner.mw_freq_khz,
               (unsigned)tuner.volume,
               (unsigned)tuner.agc_index,
               (unsigned)device.antenna_index);
}

static void handle_settings_domain(xdr_ext_tx_fn tx, void *ctx, const char *op)
{
    if (strcasecmp(op, "get") == 0) {
        send_settings_status(tx, ctx);
        return;
    }
    if (strcasecmp(op, "reset") == 0) {
        esp_err_t err = app_settings_reset_all();
        if (err == ESP_OK) {
            send_settings_status(tx, ctx);
        } else {
            sys_err(tx, ctx, "failed", esp_err_to_name(err));
        }
        return;
    }
    sys_err(tx, ctx, "arg", "settings_op");
}

static void send_auth_status(xdr_ext_tx_fn tx, void *ctx)
{
    auth_manager_status_t status = {0};
    auth_manager_get_status(&status);
    sys_printf(tx, ctx, "@SYS,auth,changed=%d,auth=%s,failed=%" PRIu32 "\n",
               status.password_changed ? 1 : 0,
               status.default_password_active ? "default" : "user",
               status.failed_attempts);
}

static void handle_auth_domain(xdr_ext_tx_fn tx, void *ctx, const char *op)
{
    if (strcasecmp(op, "get") == 0) {
        send_auth_status(tx, ctx);
        return;
    }
    if (strcasecmp(op, "reset") == 0) {
        esp_err_t err = auth_manager_reset_password();
        if (err == ESP_OK) {
            send_auth_status(tx, ctx);
        } else {
            sys_err(tx, ctx, "failed", esp_err_to_name(err));
        }
        return;
    }
    sys_err(tx, ctx, "arg", "auth_op");
}

static void handle_wifi_domain(xdr_ext_tx_fn tx, void *ctx, const char *op, const char *rest)
{
    if (strcasecmp(op, "get") == 0) {
        send_wifi_status(tx, ctx);
        return;
    }
    if (strcasecmp(op, "power") == 0) {
        int32_t val = 0;
        if (!xdr_parse_strict_i32(rest, false, 0, 2, &val)) {
            sys_err(tx, ctx, "arg", "usage=@SYS,wifi,power,<0|1|2>");
            return;
        }
        wifi_mgr_power_mode_t mode = (val == 1) ? WIFI_MGR_POWER_ON :
                                     (val == 2) ? WIFI_MGR_POWER_SAVE : WIFI_MGR_POWER_OFF;
        esp_err_t err = wifi_manager_set_power_mode(mode, true);
        if (err == ESP_OK) {
            send_wifi_status(tx, ctx);
        } else {
            send_wifi_err(tx, ctx, err);
        }
        return;
    }
    if (strcasecmp(op, "mode") == 0) {
        wifi_mgr_mode_t mode;
        if (rest != NULL && strcasecmp(rest, "AP") == 0) {
            mode = WIFI_MGR_MODE_AP;
        } else if (rest != NULL && strcasecmp(rest, "APSTA") == 0) {
            mode = WIFI_MGR_MODE_APSTA;
        } else {
            sys_err(tx, ctx, "arg", "usage=@SYS,wifi,mode,<AP|APSTA>");
            return;
        }
        esp_err_t err = wifi_manager_set_mode(mode, true);
        if (err == ESP_OK) {
            send_wifi_status(tx, ctx);
        } else {
            send_wifi_err(tx, ctx, err);
        }
        return;
    }
    if (strcasecmp(op, "clear") == 0) {
        esp_err_t err = wifi_manager_clear_sta_config();
        if (err == ESP_OK) {
            send_wifi_status(tx, ctx);
        } else {
            send_wifi_err(tx, ctx, err);
        }
        return;
    }
    if (strcasecmp(op, "sta") == 0) {
        if (rest == NULL) {
            sys_err(tx, ctx, "arg", "usage=@SYS,wifi,sta,<ssid>,<password>");
            return;
        }
        const char *comma = strchr(rest, ',');
        if (comma == NULL) {
            sys_err(tx, ctx, "arg", "usage=@SYS,wifi,sta,<ssid>,<password>");
            return;
        }
        size_t ssid_len = (size_t)(comma - rest);
        const char *pass = comma + 1;
        size_t pass_len = strlen(pass);
        if (ssid_len == 0U || ssid_len > SYS_WIFI_MAX_SSID_LEN ||
            pass_len > SYS_WIFI_MAX_PASS_LEN) {
            sys_err(tx, ctx, "range", "ssid_or_password_len");
            return;
        }
        char ssid[SYS_WIFI_MAX_SSID_LEN + 1U];
        memcpy(ssid, rest, ssid_len);
        ssid[ssid_len] = '\0';
        esp_err_t err = wifi_manager_set_sta_config(ssid, pass);
        if (err == ESP_OK) {
            send_wifi_status(tx, ctx);
        } else {
            send_wifi_err(tx, ctx, err);
        }
        return;
    }
    sys_err(tx, ctx, "arg", "wifi_op");
}

static void handle_ble_domain(xdr_ext_tx_fn tx, void *ctx, const char *op, const char *rest)
{
    if (strcasecmp(op, "get") == 0) {
        app_device_settings_t dev;
        app_settings_get_device(&dev);
        sys_printf(tx, ctx, "@SYS,ble,enabled=%d,reboot_to_apply=1\n",
                   dev.ble_enabled ? 1 : 0);
        return;
    }
    if (strcasecmp(op, "set") == 0) {
        int32_t val = 0;
        if (!xdr_parse_strict_i32(rest, false, 0, 1, &val)) {
            sys_err(tx, ctx, "arg", "usage=@SYS,ble,set,<0|1>");
            return;
        }
        esp_err_t err = app_settings_set_ble_enabled(val != 0);
        if (err == ESP_OK) {
            sys_printf(tx, ctx, "@SYS,ble,enabled=%d,reboot_to_apply=1\n", (int)val);
        } else {
            sys_err(tx, ctx, "failed", esp_err_to_name(err));
        }
        return;
    }
    sys_err(tx, ctx, "arg", "ble_op");
}

static void handle_tcp_domain(xdr_ext_tx_fn tx, void *ctx, const char *op, const char *rest)
{
    if (strcasecmp(op, "get") == 0) {
        app_device_settings_t dev;
        app_settings_get_device(&dev);
        sys_printf(tx, ctx, "@SYS,tcp,enabled=%d,password_set=%d,port=%u,reboot_to_apply=1\n",
                   dev.tcp_enabled ? 1 : 0,
                   dev.tcp_password[0] != '\0' ? 1 : 0,
                   (unsigned)dev.tcp_port);
        return;
    }
    if (strcasecmp(op, "enable") == 0) {
        int32_t val = 0;
        if (!xdr_parse_strict_i32(rest, false, 0, 1, &val)) {
            sys_err(tx, ctx, "arg", "usage=@SYS,tcp,enable,<0|1>");
            return;
        }
        esp_err_t err = app_settings_set_tcp_enabled(val != 0);
        if (err == ESP_OK) {
            sys_printf(tx, ctx, "@SYS,tcp,enabled=%d,reboot_to_apply=1\n", (int)val);
        } else {
            sys_err(tx, ctx, "failed", esp_err_to_name(err));
        }
        return;
    }
    if (strcasecmp(op, "pass") == 0) {
        if (rest == NULL || rest[0] == '\0') {
            sys_err(tx, ctx, "arg", "usage=@SYS,tcp,pass,<password>");
            return;
        }
        esp_err_t err = app_settings_set_tcp_password(rest);
        if (err == ESP_OK) {
            sys_printf(tx, ctx, "@SYS,tcp,password_set=1,reboot_to_apply=1\n");
        } else {
            sys_err(tx, ctx, "failed", esp_err_to_name(err));
        }
        return;
    }
    if (strcasecmp(op, "port") == 0) {
        int32_t port = 0;
        if (!xdr_parse_strict_i32(rest, false, 1, 65535, &port)) {
            sys_err(tx, ctx, "range", "port_1_to_65535");
            return;
        }
        esp_err_t err = app_settings_set_tcp_port((uint16_t)port);
        if (err == ESP_OK) {
            sys_printf(tx, ctx, "@SYS,tcp,port=%" PRId32 ",reboot_to_apply=1\n", port);
        } else {
            sys_err(tx, ctx, "failed", esp_err_to_name(err));
        }
        return;
    }
    sys_err(tx, ctx, "arg", "tcp_op");
}

static void handle_net_audio_domain(xdr_ext_tx_fn tx, void *ctx, const char *op, const char *rest)
{
#if !BOARD_HAS_I2S_AUDIO
    (void)op;
    (void)rest;
    sys_err(tx, ctx, "unsupported", "no_i2s");
    return;
#else
    if (strcasecmp(op, "get") == 0) {
        app_device_settings_t dev;
        app_settings_get_device(&dev);
        net_audio_diagnostics_t diag = {0};
        net_audio_get_diagnostics(&diag);
        sys_printf(tx, ctx,
                   "@SYS,net_audio,enabled=%d,host=%s,port=%u,running=%d,test_tone=%d,"
                   "sent=%" PRIu32 ",err=%" PRIu32 ",drops=%" PRIu32 "\n",
                   dev.net_audio_enabled ? 1 : 0,
                   dev.net_audio_host[0] ? dev.net_audio_host : "",
                   (unsigned)dev.net_audio_port,
                   diag.running ? 1 : 0,
                   diag.test_tone ? 1 : 0,
                   diag.packets_sent,
                   diag.send_errors,
                   diag.ring_drops);
        return;
    }
    if (strcasecmp(op, "enable") == 0) {
        int32_t val = 0;
        if (!xdr_parse_strict_i32(rest, false, 0, 1, &val)) {
            sys_err(tx, ctx, "arg", "usage=@SYS,net_audio,enable,<0|1>");
            return;
        }
        bool enabled = (val != 0);
        esp_err_t err = app_settings_set_net_audio_enabled(enabled);
        if (err != ESP_OK) {
            sys_err(tx, ctx, "failed", esp_err_to_name(err));
            return;
        }
        app_device_settings_t dev;
        app_settings_get_device(&dev);
        if (enabled && dev.net_audio_host[0] != '\0') {
            err = net_audio_start(dev.net_audio_host, dev.net_audio_port);
            if (err != ESP_OK) {
                sys_err(tx, ctx, "failed", esp_err_to_name(err));
                return;
            }
        } else {
            net_audio_stop();
        }
        sys_printf(tx, ctx, "@SYS,net_audio,enabled=%d,running=%d\n",
                   enabled ? 1 : 0, net_audio_is_running() ? 1 : 0);
        return;
    }
    if (strcasecmp(op, "host") == 0) {
        if (rest == NULL) {
            sys_err(tx, ctx, "arg", "usage=@SYS,net_audio,host,<ipv4>");
            return;
        }
        if (rest[0] != '\0') {
            uint32_t octets[4] = {0};
            char copy[64];
            size_t rlen = strlen(rest);
            if (rlen >= sizeof(copy)) {
                sys_err(tx, ctx, "range", "invalid_ipv4");
                return;
            }
            memcpy(copy, rest, rlen + 1U);
            char *p = copy;
            bool ok = true;
            for (int i = 0; i < 4; i++) {
                char *dot = (i < 3) ? strchr(p, '.') : NULL;
                if (i < 3 && dot == NULL) {
                    ok = false;
                    break;
                }
                if (dot != NULL) {
                    *dot = '\0';
                }
                int32_t v = 0;
                if (!xdr_parse_strict_i32(p, false, 0, 255, &v)) {
                    ok = false;
                    break;
                }
                octets[i] = (uint32_t)v;
                p = dot ? (dot + 1) : p;
            }
            uint32_t ipv4 = (octets[0] << 24) | (octets[1] << 16) |
                            (octets[2] << 8) | octets[3];
            if (!ok || !net_audio_ipv4_dest_is_allowed(ipv4)) {
                sys_err(tx, ctx, "range", "invalid_ipv4");
                return;
            }
        }
        esp_err_t err = app_settings_set_net_audio_host(rest);
        if (err != ESP_OK) {
            sys_err(tx, ctx, "failed", esp_err_to_name(err));
            return;
        }
        sys_printf(tx, ctx, "@SYS,net_audio,host=%s\n", rest);
        return;
    }
    if (strcasecmp(op, "port") == 0) {
        int32_t port = 0;
        if (!xdr_parse_strict_i32(rest, false, 1, 65535, &port)) {
            sys_err(tx, ctx, "range", "port_1_to_65535");
            return;
        }
        esp_err_t err = app_settings_set_net_audio_port((uint16_t)port);
        if (err != ESP_OK) {
            sys_err(tx, ctx, "failed", esp_err_to_name(err));
            return;
        }
        sys_printf(tx, ctx, "@SYS,net_audio,port=%" PRId32 "\n", port);
        return;
    }
    if (strcasecmp(op, "tone") == 0) {
        int32_t val = 0;
        if (!xdr_parse_strict_i32(rest, false, 0, 1, &val)) {
            sys_err(tx, ctx, "arg", "usage=@SYS,net_audio,tone,<0|1>");
            return;
        }
        net_audio_set_test_tone(val != 0);
        sys_printf(tx, ctx, "@SYS,net_audio,test_tone=%d\n",
                   net_audio_test_tone_enabled() ? 1 : 0);
        return;
    }
    sys_err(tx, ctx, "arg", "net_audio_op");
#endif
}

static void handle_rtsp_domain(xdr_ext_tx_fn tx, void *ctx, const char *op, const char *rest)
{
#if !BOARD_HAS_I2S_AUDIO
    (void)op;
    (void)rest;
    sys_err(tx, ctx, "unsupported", "no_i2s");
    return;
#else
    if (strcasecmp(op, "get") == 0) {
        app_device_settings_t dev;
        app_settings_get_device(&dev);
        rtsp_audio_diagnostics_t diag = {0};
        rtsp_audio_get_diagnostics(&diag);
        sys_printf(tx, ctx,
                   "@SYS,rtsp,enabled=%d,port=%u,listening=%d,playing=%d,peer=%s,session=%s\n",
                   dev.rtsp_enabled ? 1 : 0,
                   (unsigned)dev.rtsp_port,
                   diag.listening ? 1 : 0,
                   diag.playing ? 1 : 0,
                   diag.peer[0] ? diag.peer : "none",
                   diag.session[0] ? diag.session : "none");
        return;
    }
    if (strcasecmp(op, "enable") == 0) {
        int32_t val = 0;
        if (!xdr_parse_strict_i32(rest, false, 0, 1, &val)) {
            sys_err(tx, ctx, "arg", "usage=@SYS,rtsp,enable,<0|1>");
            return;
        }
        bool enabled = (val != 0);
        esp_err_t err = app_settings_set_rtsp_enabled(enabled);
        if (err != ESP_OK) {
            sys_err(tx, ctx, "failed", esp_err_to_name(err));
            return;
        }
        app_device_settings_t dev;
        app_settings_get_device(&dev);
        if (enabled) {
            err = rtsp_audio_start(dev.rtsp_port);
            if (err != ESP_OK) {
                sys_err(tx, ctx, "failed", esp_err_to_name(err));
                return;
            }
        } else {
            (void)rtsp_audio_stop();
        }
        sys_printf(tx, ctx, "@SYS,rtsp,enabled=%d,listening=%d\n",
                   enabled ? 1 : 0, rtsp_audio_is_listening() ? 1 : 0);
        return;
    }
    if (strcasecmp(op, "port") == 0) {
        int32_t port = 0;
        if (!xdr_parse_strict_i32(rest, false, 1, 65535, &port)) {
            sys_err(tx, ctx, "range", "port_1_to_65535");
            return;
        }
        esp_err_t err = app_settings_set_rtsp_port((uint16_t)port);
        if (err != ESP_OK) {
            sys_err(tx, ctx, "failed", esp_err_to_name(err));
            return;
        }
        app_device_settings_t dev;
        app_settings_get_device(&dev);
        if (dev.rtsp_enabled) {
            err = rtsp_audio_start((uint16_t)port);
            if (err != ESP_OK) {
                sys_err(tx, ctx, "failed", esp_err_to_name(err));
                return;
            }
        }
        sys_printf(tx, ctx, "@SYS,rtsp,port=%" PRId32 ",listening=%d\n",
                   port, rtsp_audio_is_listening() ? 1 : 0);
        return;
    }
    sys_err(tx, ctx, "arg", "rtsp_op");
#endif
}

void xdr_sys_handle_line(const char *line, xdr_ext_tx_fn tx, void *tx_ctx)
{
    if (line == NULL || strncasecmp(line, "@SYS", 4) != 0 || line[4] != ',') {
        sys_err(tx, tx_ctx, "arg", "usage=@SYS,<domain>,<op>[,args]");
        return;
    }

    const char *p = line + 5;
    const char *c1 = strchr(p, ',');
    if (c1 == NULL || c1 == p) {
        sys_err(tx, tx_ctx, "arg", "usage=@SYS,<domain>,<op>[,args]");
        return;
    }

    char domain[24];
    size_t dlen = (size_t)(c1 - p);
    if (dlen >= sizeof(domain)) {
        sys_err(tx, tx_ctx, "arg", "domain");
        return;
    }
    memcpy(domain, p, dlen);
    domain[dlen] = '\0';

    const char *op_start = c1 + 1;
    const char *c2 = strchr(op_start, ',');
    char op[24];
    size_t olen = (c2 != NULL) ? (size_t)(c2 - op_start) : strlen(op_start);
    if (olen == 0U || olen >= sizeof(op)) {
        sys_err(tx, tx_ctx, "arg", "op");
        return;
    }
    memcpy(op, op_start, olen);
    op[olen] = '\0';

    const char *rest = (c2 != NULL) ? (c2 + 1) : NULL;

    if (strcasecmp(domain, "audio") == 0) {
        handle_audio_domain(tx, tx_ctx, op, rest);
    } else if (strcasecmp(domain, "xtal") == 0) {
        handle_xtal_domain(tx, tx_ctx, op, rest);
    } else if (strcasecmp(domain, "settings") == 0) {
        handle_settings_domain(tx, tx_ctx, op);
    } else if (strcasecmp(domain, "auth") == 0) {
        handle_auth_domain(tx, tx_ctx, op);
    } else if (strcasecmp(domain, "wifi") == 0) {
        handle_wifi_domain(tx, tx_ctx, op, rest);
    } else if (strcasecmp(domain, "ble") == 0) {
        handle_ble_domain(tx, tx_ctx, op, rest);
    } else if (strcasecmp(domain, "tcp") == 0) {
        handle_tcp_domain(tx, tx_ctx, op, rest);
    } else if (strcasecmp(domain, "net_audio") == 0) {
        handle_net_audio_domain(tx, tx_ctx, op, rest);
    } else if (strcasecmp(domain, "rtsp") == 0) {
        handle_rtsp_domain(tx, tx_ctx, op, rest);
    } else {
        sys_err(tx, tx_ctx, "unknown", "domain");
    }
}
