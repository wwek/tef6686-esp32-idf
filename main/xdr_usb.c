// USB CDC transport for XDR-GTK protocol. Drives the reactor loop and
// delegates protocol semantics to xdr_core.
//
// Loop cadence: usb_cdc_read_line returns immediately when no data, then
// vTaskDelay(10ms) yields. The 15Hz status push is gated by last_push tick
// stamp, so the cadence does not need to be exactly 67ms.

#include "xdr_usb.h"

#include "xdr_core.h"
#include "usb_cdc.h"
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

#define STATUS_INTERVAL_MS  67
#define LOOP_DELAY_MS       10

static const char *TAG = "xdr_usb";

static TaskHandle_t s_task;
static volatile bool s_running;
static xdr_client_t s_client;

static void xdr_usb_task(void *arg)
{
    (void)arg;

    char line[256];
    TickType_t last_push = xTaskGetTickCount();

    ESP_LOGI(TAG, "USB XDR-GTK task started");

    while (s_running) {
        // (1) Disconnect detection (TCP close_client equivalent).
        if (s_client.active && !usb_cdc_connected()) {
            ESP_LOGI(TAG, "host disconnected");
            xdr_core_on_detach(&s_client);
        }

        // (2) Handshake: 'x\n' starts a session (no SHA1 — kkonradpl style).
        //
        // fm-dx-webserver opens SerialPort with dtr=false and rts=false, so
        // line-state alone cannot be used as a pre-handshake readiness gate.
        if (!s_client.active) {
            int n = usb_cdc_read_line(line, sizeof(line));
            if (n > 0 && line[0] == 'x') {
                memset(&s_client, 0, sizeof(s_client));
                s_client.active = true;
                s_client.session_id = xdr_core_next_session_id();
                ESP_LOGI(TAG, "client attached (session=%" PRIu32 ")",
                         s_client.session_id);
                xdr_core_on_attach(&s_client);
            }
            // Other lines pre-handshake are ignored — not in XDR-GTK mode yet.
        }

        // (3) Established session: dispatch commands.
        if (s_client.active) {
            int n = usb_cdc_read_line(line, sizeof(line));
            if (n > 0) {
                xdr_core_handle_line(&s_client, line);
                // 'X' command may have flipped active=false; respect that.
                if (!s_client.active) {
                    ESP_LOGI(TAG, "client requested disconnect");
                }
            }
        }

        // (4) ~15Hz status push (signal/RDS frame).
        if (s_client.active) {
            TickType_t now = xTaskGetTickCount();
            if ((now - last_push) >= pdMS_TO_TICKS(STATUS_INTERVAL_MS)) {
                last_push = now;
                xdr_core_push_status(&s_client);
            }
        }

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
