#include "usb_cdc.h"
#include "xdr_proto_util.h"
#include "tinyusb.h"
#include "tusb_cdc_acm.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdarg.h>

static const char *TAG = "usb_cdc";

static xdr_line_framer_t s_rx_framer = { .keep_dropping_on_flood = true };
static portMUX_TYPE s_rx_framer_mux = portMUX_INITIALIZER_UNLOCKED;
static bool s_connected;
static bool s_line_seen;

static void cdc_rx_cb(int itf, cdcacm_event_t *event)
{
    // Data available signal - actual reading done in read_line
}

static void cdc_line_state_cb(int itf, cdcacm_event_t *event)
{
    bool dtr = event->line_state_changed_data.dtr;
    bool rts = event->line_state_changed_data.rts;
    s_connected = dtr || rts;
    if (!s_connected) {
        s_line_seen = false;
        taskENTER_CRITICAL(&s_rx_framer_mux);
        xdr_line_framer_reset(&s_rx_framer);
        taskEXIT_CRITICAL(&s_rx_framer_mux);
    }
    ESP_LOGI(TAG, "Line state: DTR=%d RTS=%d connected=%d", dtr, rts, s_connected);
}

esp_err_t usb_cdc_interface_init(void)
{
    tinyusb_config_cdcacm_t cdc_cfg = {
        .usb_dev = TINYUSB_USBDEV_0,
        .cdc_port = TINYUSB_CDC_ACM_0,
        .rx_unread_buf_sz = 0,
        .callback_rx = cdc_rx_cb,
        .callback_rx_wanted_char = NULL,
        .callback_line_state_changed = cdc_line_state_cb,
        .callback_line_coding_changed = NULL,
    };
    esp_err_t err = tusb_cdc_acm_init(&cdc_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "CDC ACM init failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "USB CDC interface initialized");
    return ESP_OK;
}

esp_err_t usb_cdc_write(const char *data, size_t len)
{
    if (len == 0) return ESP_OK;
    size_t written = tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (const uint8_t *)data, len);
    if (written < len) {
        ESP_LOGW(TAG, "CDC TX overflow: %d/%d written", (int)written, (int)len);
    }
    return tinyusb_cdcacm_write_flush(TINYUSB_CDC_ACM_0, pdMS_TO_TICKS(100));
}

esp_err_t usb_cdc_write_str(const char *str)
{
    return usb_cdc_write(str, strlen(str));
}

esp_err_t usb_cdc_write_fmt(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (len < 0) return ESP_FAIL;
    if ((size_t)len >= sizeof(buf)) len = sizeof(buf) - 1;
    return usb_cdc_write(buf, len);
}

int usb_cdc_read_line(char *buf, int buf_size)
{
    if (buf == NULL || buf_size <= 0) return -1;

    for (;;) {
        uint8_t byte;
        size_t rx_size = 0;
        esp_err_t err = tinyusb_cdcacm_read(TINYUSB_CDC_ACM_0, &byte, 1, &rx_size);
        if (err != ESP_OK || rx_size == 0) {
            return -1;
        }

        s_line_seen = true;
        s_connected = true;

        taskENTER_CRITICAL(&s_rx_framer_mux);
        xdr_line_result_t res = xdr_line_framer_push(&s_rx_framer, (char)byte,
                                                     buf, (size_t)buf_size);
        taskEXIT_CRITICAL(&s_rx_framer_mux);
        if (res == XDR_LINE_READY) {
            return (int)strlen(buf);
        }
        if (res == XDR_LINE_EMPTY) {
            buf[0] = '\0';
            return 0;
        }
        if (res == XDR_LINE_OVERFLOW_DROPPED || res == XDR_LINE_FLOOD_DISCONNECT) {
            static const char k_err[] = "@ERR,range,line_too_long\n";
            ESP_LOGW(TAG, "overlong rx line dropped");
            (void)usb_cdc_write(k_err, sizeof(k_err) - 1U);
        }
    }
}

bool usb_cdc_connected(void)
{
    return s_connected || s_line_seen;
}

bool usb_cdc_client_tx(xdr_client_t *c, const char *buf, size_t len, bool drop_on_overflow)
{
    (void)c;
    if (len == 0) return true;

    size_t written = tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0,
                                                 (const uint8_t *)buf, len);
    if (written < len && !drop_on_overflow) {
        // Retry until delivered (command responses). Matches the previous core retry budget.
        int waited = 0;
        while (written < len && waited < 1000) {
            vTaskDelay(pdMS_TO_TICKS(5));
            waited += 5;
            written += tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0,
                                                  (const uint8_t *)(buf + written),
                                                  len - written);
        }
    }
    esp_err_t err = tinyusb_cdcacm_write_flush(TINYUSB_CDC_ACM_0, pdMS_TO_TICKS(100));

    if (written < len) {
        ESP_LOGW(TAG, "CDC TX overflow: %d/%u written", (int)written, (unsigned)len);
        return false;
    }
    return err == ESP_OK;
}
