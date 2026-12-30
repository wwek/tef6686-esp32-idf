// USB CDC transport for XDR-GTK + Extended XDR Protocol v1.
// Drives the shared xdr_core reactor with XDR_PERM_USB_ALL (READ | TUNER_WRITE
// | LOCAL_ADMIN) so @SYS, @DBG, and @INFO are available before and after the
// 'x' handshake exclusively over the physical USB CDC link.
//
// Legacy bare two-letter USB management commands (VI/AI/WI/...) have been
// retired to eliminate in-session collisions with standard XDR commands.

#include "xdr_usb.h"

#include "xdr_core.h"
#include "usb_cdc.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

#ifndef CONFIG_XDR_USB_TASK_STACK
#define CONFIG_XDR_USB_TASK_STACK 6144
#endif
#ifndef CONFIG_XDR_USB_TASK_PRIO
#define CONFIG_XDR_USB_TASK_PRIO 4
#endif

#define LOOP_DELAY_MS       10

static const char *TAG = "xdr_usb";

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

static bool usb_transport_pre_handshake(xdr_client_t *c, const char *line)
{
    // All @-prefixed extensions (@CAP, @INFO, @DBG, @SYS, ...) are handled
    // uniformly by xdr_core_drive() under c->perms. Bare two-letter commands
    // are intentionally retired.
    (void)c;
    (void)line;
    return false;
}

static const xdr_transport_t s_usb_transport = {
    .name = "usb",
    .connected = usb_transport_connected,
    .read_line = usb_transport_read_line,
    .tx = usb_cdc_client_tx,
    .pre_handshake_line = usb_transport_pre_handshake,
};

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
    s_task = NULL;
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
    s_client.perms = XDR_PERM_USB_ALL;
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
}
