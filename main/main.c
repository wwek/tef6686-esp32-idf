#include "tef6686.h"
#include "tef6686_xtal_config.h"
#include "app_settings.h"
#include "auth_manager.h"
#include "usb_cdc.h"
#include "usb_descriptors.h"
#include "audio.h"
#include "audio_profile.h"
#include "tuner_controller.h"
#include "wifi_manager.h"
#include "web_server.h"
#include "xdr_usb.h"
#include "xdr_ble.h"
#include "xdr_tcp.h"
#include "net_audio.h"
#include "rtsp_audio.h"
#include "version.h"
#include "tinyusb.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <inttypes.h>

static const char *TAG = "main";

static const char *wifi_mode_name(wifi_mgr_mode_t mode)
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

static tusb_desc_device_t const s_device_desc = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0200,
    .bDeviceClass       = TUSB_CLASS_MISC,
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = USBD_VID,
    .idProduct          = USBD_PID,
    .bcdDevice          = USBD_VER,
    .iManufacturer      = 1,
    .iProduct           = 2,
    .iSerialNumber      = 3,
    .bNumConfigurations = 1,
};

static char const *s_string_desc[] = {
    (const char[]){0x09, 0x04},   // 0: English
    "FM ESP32 TEF6686",           // 1: Manufacturer
    "TEF668X Headless USB Tuner", // 2: Product
    "12345678",                   // 3: Serial
    "TEF668X Serial",             // 4: CDC interface
    "TEF668X Audio",              // 5: Audio interface
};

static volatile bool s_web_stop_pending;
static volatile bool s_web_server_wanted = true;

static void web_server_stop_async_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(50));
    if (__atomic_load_n(&s_web_server_wanted, __ATOMIC_ACQUIRE)) {
        s_web_stop_pending = false;
        vTaskDelete(NULL);
        return;
    }
    web_server_stop();
    s_web_stop_pending = false;
    vTaskDelete(NULL);
}

static void wifi_web_server_sync(wifi_mgr_mode_t mode, bool connected, void *ctx)
{
    (void)connected;
    (void)ctx;

    if (mode == WIFI_MGR_MODE_OFF) {
        // Never stop httpd synchronously from an httpd/Wi-Fi callback context:
        // audio sender tasks wait on queued httpd work while shutting down.
        __atomic_store_n(&s_web_server_wanted, false, __ATOMIC_RELEASE);
        if (__atomic_exchange_n(&s_web_stop_pending, true, __ATOMIC_ACQ_REL)) {
            return;
        }
        if (xTaskCreate(web_server_stop_async_task, "web_stop", 4096, NULL, 4, NULL) != pdPASS) {
            s_web_stop_pending = false;
            ESP_LOGE(TAG, "failed to create web server stop task");
        }
        return;
    }

    __atomic_store_n(&s_web_server_wanted, true, __ATOMIC_RELEASE);
    esp_err_t err = web_server_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Web server start after Wi-Fi transition failed: %s", esp_err_to_name(err));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "TEF6686 Headless Tuner v" FIRMWARE_VERSION " (" FIRMWARE_COMMIT "@" FIRMWARE_BRANCH " " FIRMWARE_BUILD_DATE ")");

    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGE(TAG, "NVS partition is not readable and will not be erased automatically: %s", esp_err_to_name(nvs_err));
    } else if (nvs_err != ESP_OK) {
        ESP_LOGE(TAG, "NVS init failed: %s", esp_err_to_name(nvs_err));
    }

    esp_err_t profile_err = audio_profile_init();
    if (profile_err != ESP_OK) {
        ESP_LOGW(TAG, "Audio profile storage unavailable, using default profile: %s", audio_profile_get_active()->name);
    }
    const audio_profile_config_t *audio_profile = audio_profile_get_active();

    esp_err_t xtal_err = tef6686_xtal_config_init();
    if (xtal_err != ESP_OK) {
        ESP_LOGW(TAG, "TEF crystal storage unavailable, using default crystal: %s",
                 tef6686_xtal_type_name(tef6686_xtal_config_get_active()));
    }
    uint8_t tef_xtal_type = tef6686_xtal_config_get_active();

    esp_err_t auth_err = auth_manager_init();
    if (auth_err != ESP_OK) {
        ESP_LOGW(TAG, "Web admin auth storage unavailable, using default password");
    }

    // Initialize TEF6686 via I2C
    esp_err_t err;
    bool tef_ready = false;
    tef_config_t tef_cfg = {
        .i2c_port = CONFIG_TEF_I2C_PORT,
        .sda_pin = CONFIG_TEF_I2C_SDA_PIN,
        .scl_pin = CONFIG_TEF_I2C_SCL_PIN,
        .i2c_freq_hz = CONFIG_TEF_I2C_FREQ_HZ,
        .chip_version = CONFIG_TEF_CHIP_VERSION,
        .xtal_type = tef_xtal_type,
    };
    ESP_LOGI(TAG, "TEF crystal config: type=%u name=%s hz=%" PRIu32,
             tef_xtal_type,
             tef6686_xtal_type_name(tef_xtal_type),
             tef6686_xtal_type_hz(tef_xtal_type));
    err = tef6686_init(&tef_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "TEF6686 init failed: %s", esp_err_to_name(err));
    } else {
        tef_ready = true;
        err = tuner_controller_set_volume(CONFIG_TUNER_DEFAULT_VOLUME);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "TEF6686 volume setup failed: %s", esp_err_to_name(err));
        }
#if AUDIO_PROFILE_TEF_I2S_OUTPUT
        err = tef6686_set_i2s_output(AUDIO_PROFILE_TEF_I2S_OUTPUT_SAMPLE_RATE);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "TEF6686 I2S output setup failed: %s", esp_err_to_name(err));
        }
#else
        ESP_LOGI(TAG, "TEF6686 digital I2S output setup skipped");
#endif
        err = tef6686_set_rds(true);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "TEF6686 RDS setup failed: %s", esp_err_to_name(err));
        }
        err = tef6686_set_deemphasis(50);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "TEF6686 deemphasis setup failed: %s", esp_err_to_name(err));
        }
        // Calibrate RSSI level offset (TEF cmd 39). Automotive TEF6686 module
        // with SMA straight to the module antenna pin has no front-end loss to
        // compensate, so both FM and AM use 0 dB. Adjust if a preamp or input
        // network is added.
        err = tef6686_set_offset(0);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "TEF6686 FM level offset setup failed: %s", esp_err_to_name(err));
        }
        err = tef6686_set_am_offset(0);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "TEF6686 AM level offset setup failed: %s", esp_err_to_name(err));
        }
#if CONFIG_TUNER_DEFAULT_BAND_FM
        tef6686_set_band(TEF_BAND_FM);
        tef6686_tune_fm(87500);
#else
        tef6686_set_band(TEF_BAND_MW);
        tef6686_tune_am(1008);
#endif
    }

    // Initialize USB composite device (CDC + UAC)
    uint16_t config_desc_len = 0;
    const uint8_t *config_desc = usb_composite_get_config_desc(&config_desc_len);
    ESP_LOGI(TAG,
             "USB config: len=%u audio=%d profile=%s sample_rate=%" PRIu32 " i2s_bits=%d usb_bits=%d ep_size=%u",
             config_desc_len,
             USB_COMPOSITE_AUDIO_ENABLED,
             audio_profile->name,
             audio_profile->sample_rate,
             audio_profile->i2s_bits_per_sample,
             audio_profile->usb_bits_per_sample,
             (unsigned)audio_profile->usb_ep_size);

    tinyusb_config_t tusb_cfg = {
        .device_descriptor = &s_device_desc,
        .string_descriptor = s_string_desc,
        .external_phy = false,
        .configuration_descriptor = config_desc,
    };
    err = tinyusb_driver_install(&tusb_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "TinyUSB install failed: %s", esp_err_to_name(err));
        ESP_ERROR_CHECK(err);
    }

    // Initialize CDC ACM interface
    err = usb_cdc_interface_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "CDC interface init failed: %s", esp_err_to_name(err));
    }

    // Initialize audio pipeline (I2S audio input -> USB UAC)
    audio_config_t audio_cfg = {
        .i2s_port = CONFIG_AUDIO_I2S_PORT,
        .clock_role = audio_profile->i2s_master ? AUDIO_CLOCK_ROLE_MASTER : AUDIO_CLOCK_ROLE_SLAVE,
        .mclk_pin = audio_profile->mclk_pin,
        .bclk_pin = CONFIG_AUDIO_BCLK_PIN,
        .ws_pin = CONFIG_AUDIO_WS_PIN,
        .data_pin = CONFIG_AUDIO_DATA_PIN,
        .sample_rate = audio_profile->sample_rate,
        .i2s_bits_per_sample = audio_profile->i2s_bits_per_sample,
        .usb_bits_per_sample = audio_profile->usb_bits_per_sample,
    };
    err = audio_init(&audio_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Audio init failed: %s", esp_err_to_name(err));
    } else {
        err = audio_start();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Audio start failed: %s", esp_err_to_name(err));
        }
    }

    // Start controller, then protocol adapters
    err = tuner_controller_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Tuner controller start failed: %s", esp_err_to_name(err));
    }

    // Initialize Wi-Fi (non-fatal if it fails)
    bool wifi_ready = false;
    err = wifi_manager_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Wi-Fi init failed: %s", esp_err_to_name(err));
    } else {
        char ap_ssid[32] = {0};

        wifi_ready = true;
        wifi_manager_register_event_cb(wifi_web_server_sync, NULL);
        wifi_manager_get_ap_ssid(ap_ssid, sizeof(ap_ssid));
        ESP_LOGI(TAG,
                 "Startup config: AP SSID=%s, Wi-Fi mode=%s, I2C SDA=%d, SCL=%d",
                 ap_ssid[0] ? ap_ssid : "<unset>",
                 wifi_mode_name(wifi_manager_get_mode()),
                 CONFIG_TEF_I2C_SDA_PIN,
                 CONFIG_TEF_I2C_SCL_PIN);
    }

    err = app_settings_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "App settings init failed: %s", esp_err_to_name(err));
    } else if (tef_ready) {
        err = app_settings_apply();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "App settings apply failed: %s", esp_err_to_name(err));
        }
    }

    // Start the Web UI only when Wi-Fi is active. USB CDC remains available
    // while Wi-Fi is in radio-off mode.
    if (wifi_ready && wifi_manager_get_mode() != WIFI_MGR_MODE_OFF) {
        err = web_server_start();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Web server start failed: %s", esp_err_to_name(err));
        }
    }

    // Start XDR-GTK USB CDC transport.
    err = xdr_usb_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "XDR USB start failed: %s", esp_err_to_name(err));
    }

    // Start XDR-GTK BLE SPP transport. Opt-in: only initializes the NimBLE
    // stack when the persisted ble_enabled flag is set. Off (the default) means
    // zero BT overhead. Toggling the flag writes NVS and requires a reboot.
    app_device_settings_t device_cfg;
    app_settings_get_device(&device_cfg);
    if (device_cfg.ble_enabled) {
        err = xdr_ble_start();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "XDR BLE start failed: %s", esp_err_to_name(err));
        }
    } else {
        ESP_LOGI(TAG, "BLE control path disabled (enable via Web UI / BI command)");
    }

    // Start XDR-GTK TCP transport (xdrd-compatible). Opt-in like BLE; only
    // useful when Wi-Fi brought the network up. Requires a non-empty password
    // (xdrd SHA1 challenge rejects empty). Reboot to apply.
    if (device_cfg.tcp_enabled && wifi_ready && device_cfg.tcp_password[0] != '\0') {
        err = xdr_tcp_start();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "XDR TCP start failed: %s", esp_err_to_name(err));
        }
    } else if (device_cfg.tcp_enabled && device_cfg.tcp_password[0] == '\0') {
        ESP_LOGW(TAG, "TCP enabled but no password set; not starting (set one via Web UI / TW)");
    } else {
        ESP_LOGI(TAG, "TCP control path disabled");
    }

    // Start network audio (RTP/UDP L16). Opt-in; requires a non-empty host and
    // Wi-Fi. Unlike BLE/TCP, this runs entirely at runtime (no reboot needed to
    // change host/port — the stream is hot-restartable).
    if (device_cfg.net_audio_enabled && wifi_ready && device_cfg.net_audio_host[0] != '\0') {
        err = net_audio_start(device_cfg.net_audio_host, device_cfg.net_audio_port);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Net audio start failed: %s", esp_err_to_name(err));
        }
    } else if (device_cfg.net_audio_enabled && device_cfg.net_audio_host[0] == '\0') {
        ESP_LOGW(TAG, "Net audio enabled but no host set");
    }

    // Minimal RTSP session control for on-demand RTP push. Opt-in; PLAY calls
    // net_audio_start() toward the RTSP client. Hot-startable like net_audio.
    if (device_cfg.rtsp_enabled && wifi_ready) {
        err = rtsp_audio_start(device_cfg.rtsp_port);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "RTSP audio start failed: %s", esp_err_to_name(err));
        }
    } else if (device_cfg.rtsp_enabled) {
        ESP_LOGW(TAG, "RTSP enabled but Wi-Fi not ready");
    }

#if USB_COMPOSITE_AUDIO_ENABLED
    if (device_cfg.ble_enabled && device_cfg.tcp_enabled) {
        ESP_LOGI(TAG, "System ready - XDR-GTK CDC + UAC + BLE + TCP + WiFi");
    } else if (device_cfg.ble_enabled) {
        ESP_LOGI(TAG, "System ready - XDR-GTK CDC + UAC + BLE + WiFi");
    } else if (device_cfg.tcp_enabled) {
        ESP_LOGI(TAG, "System ready - XDR-GTK CDC + UAC + TCP + WiFi");
    } else {
        ESP_LOGI(TAG, "System ready - XDR-GTK CDC + UAC + WiFi");
    }
#else
    if (device_cfg.ble_enabled && device_cfg.tcp_enabled) {
        ESP_LOGI(TAG, "System ready - XDR-GTK CDC + BLE + TCP + WiFi");
    } else if (device_cfg.ble_enabled) {
        ESP_LOGI(TAG, "System ready - XDR-GTK CDC + BLE + WiFi");
    } else if (device_cfg.tcp_enabled) {
        ESP_LOGI(TAG, "System ready - XDR-GTK CDC + TCP + WiFi");
    } else {
        ESP_LOGI(TAG, "System ready - XDR-GTK CDC + WiFi");
    }
#endif
}
