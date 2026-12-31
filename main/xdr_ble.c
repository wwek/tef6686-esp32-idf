// BLE SPP XDR-GTK transport (NimBLE). Provides a parallel control path to
// xdr_usb over a BLE GATT SPP-style characteristic. The SPP service/characteristic
// UUIDs match the ESP-IDF nimble/ble_spp example so the matching ble_spp_client
// example or a compatible central can connect.
//
// This module owns a single xdr_client_t and drives the same reactor pattern as
// xdr_usb: handshake -> read/dispatch -> 15Hz push -> disconnect. TX rides on the
// per-client routing in xdr_core via the tx callback wired here.

#include "xdr_ble.h"
#include "sdkconfig.h"

#if !CONFIG_BT_ENABLED
esp_err_t xdr_ble_start(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}

void xdr_ble_stop(void)
{
}
#else

#include "xdr_core.h"
#include "xdr_proto_util.h"
#include "esp_log.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include <string.h>
#include <inttypes.h>

#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_sm.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#ifndef CONFIG_XDR_BLE_TASK_STACK
#define CONFIG_XDR_BLE_TASK_STACK 6144
#endif

#ifndef CONFIG_XDR_BLE_TASK_PRIO
#define CONFIG_XDR_BLE_TASK_PRIO 4
#endif

#define XDR_BLE_LOOP_DELAY_MS   10
#define XDR_BLE_RX_LINE_MAX     XDR_LINE_FRAMER_CAP
// ATT MTU upper bound for a single notification. Default MTU is 23 (~20 bytes
// payload); we cap a notification at the negotiated MTU minus 3-byte ATT header.
#define XDR_BLE_NTF_PAYLOAD_MAX 512

static const char *TAG = "xdr_ble";

// SPP service/characteristic UUIDs (match ESP-IDF nimble/ble_spp example).
#define BLE_SVC_SPP_UUID16       0xABF0
#define BLE_SVC_SPP_CHR_UUID16   0xABF1

// ---- Module state -----------------------------------------------------

static TaskHandle_t s_task;
static volatile bool s_running;

// Single active BLE client (first version supports one central at a time).
static xdr_client_t s_client;
// conn_handle of the subscribed central; -1 when nobody is subscribed.
static int16_t s_conn_handle;
// val_handle of the SPP characteristic (set during GATT registration).
static uint16_t s_chr_val_handle;
// Negotiated MTU for the active connection (caps notification payload).
static uint16_t s_mtu;

// RX path: GATT write callback accumulates bytes in s_rx_buf, splits on \r/\n,
// and pushes each completed line into s_rx_queue. The reactor consumes lines
// via the read_line transport primitive. A queue (not a one-line mailbox) is
// required so that commands arriving faster than the 10ms reactor cadence are
// buffered, not dropped — matching USB's persistent CDC line buffer behavior.
#define XDR_BLE_RX_QUEUE_DEPTH  16
static xdr_line_framer_t s_rx_framer = { .keep_dropping_on_flood = true };
static uint32_t s_rx_overflow_pending;
static QueueHandle_t s_rx_queue;

// Mutex guarding s_rx_framer / s_rx_overflow_pending against the GATT write
// callback (NimBLE host task) — s_conn_handle / s_mtu are also read under it.
// The client struct itself is owned by the reactor task (gap disconnect only
// flips s_conn_handle).
static SemaphoreHandle_t s_state_mutex;

// Forward declarations.
static int xdr_ble_gap_event(struct ble_gap_event *event, void *arg);
static int xdr_ble_gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                                struct ble_gatt_access_ctxt *ctxt, void *arg);
static void xdr_ble_on_sync(void);
static void xdr_ble_on_reset(int reason);
static void xdr_ble_host_task(void *param);
static bool xdr_ble_client_tx(xdr_client_t *c, const char *buf, size_t len,
                               bool drop_on_overflow);
// Provided by the NimBLE host store util (not in a public header we include).
void ble_store_config_init(void);

// ---- GATT service definition -----------------------------------------

static const struct ble_gatt_svc_def s_svc_defs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = BLE_UUID16_DECLARE(BLE_SVC_SPP_UUID16),
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = BLE_UUID16_DECLARE(BLE_SVC_SPP_CHR_UUID16),
                .access_cb = xdr_ble_gatt_access,
                .val_handle = &s_chr_val_handle,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE
                       | BLE_GATT_CHR_F_NOTIFY
                       | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_WRITE_ENC,
            },
            { 0 },
        },
    },
    { 0 },
};

static int xdr_ble_gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                                struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr_handle;
    (void)arg;

    switch (ctxt->op) {
    case BLE_GATT_ACCESS_OP_READ_CHR:
        // No meaningful read payload; the central drives data via write/notify.
        return 0;

    case BLE_GATT_ACCESS_OP_WRITE_CHR: {
        // Accumulate received bytes into the line buffer under the mutex, then
        // publish every completed CR/LF-terminated line into s_rx_queue. The
        // reactor drains the queue via read_line; a queue (not a one-slot
        // mailbox) ensures commands arriving faster than the 10ms reactor
        // cadence are buffered instead of dropped.
        struct os_mbuf *om = ctxt->om;
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        while (om != NULL) {
            for (int i = 0; i < om->om_len; i++) {
                char line[XDR_BLE_RX_LINE_MAX];
                xdr_line_result_t res = xdr_line_framer_push(
                    &s_rx_framer, (char)om->om_data[i], line, sizeof(line));
                if (res == XDR_LINE_READY || res == XDR_LINE_EMPTY) {
                    if (res == XDR_LINE_EMPTY) {
                        line[0] = '\0';
                    }
                    // Non-blocking send: if the queue is full the central is
                    // flooding faster than the host can process; drop this line
                    // and log. Depth 16 tolerates bursts well above XDR traffic.
                    if (xQueueSend(s_rx_queue, line, 0) != pdTRUE) {
                        ESP_LOGW(TAG, "rx queue full, dropping line");
                    }
                } else if (res == XDR_LINE_OVERFLOW_DROPPED ||
                           res == XDR_LINE_FLOOD_DISCONNECT) {
                    if (s_rx_overflow_pending < UINT32_MAX) {
                        s_rx_overflow_pending++;
                    }
                }
            }
            om = SLIST_NEXT(om, om_next);
        }
        xSemaphoreGive(s_state_mutex);
        return 0;
    }

    default:
        return BLE_ATT_ERR_UNLIKELY;
    }
}

// ---- GAP / advertising ------------------------------------------------

static uint8_t s_own_addr_type;

static void xdr_ble_advertise(void)
{
    struct ble_gap_adv_params adv_params;
    struct ble_hs_adv_fields fields;
    const char *name;
    int rc;

    memset(&fields, 0, sizeof fields);
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.tx_pwr_lvl_is_present = 1;
    fields.tx_pwr_lvl = BLE_HS_ADV_TX_PWR_LVL_AUTO;

    name = ble_svc_gap_device_name();
    fields.name = (uint8_t *)name;
    fields.name_len = strlen(name);
    fields.name_is_complete = 1;

    fields.uuids16 = (ble_uuid16_t[]) {
        BLE_UUID16_INIT(BLE_SVC_SPP_UUID16)
    };
    fields.num_uuids16 = 1;
    fields.uuids16_is_complete = 1;

    rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "adv set_fields failed; rc=%d", rc);
        return;
    }

    memset(&adv_params, 0, sizeof adv_params);
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER,
                           &adv_params, xdr_ble_gap_event, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "adv start failed; rc=%d", rc);
    }
}

static int xdr_ble_gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;

    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status != 0) {
            ESP_LOGW(TAG, "connect failed; status=%d", event->connect.status);
            xdr_ble_advertise();
            return 0;
        }
        ESP_LOGI(TAG, "central connected; conn_handle=%d",
                 event->connect.conn_handle);
        // First version: accept a single connection. Detach any prior session.
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        if (s_conn_handle != -1 && s_conn_handle != event->connect.conn_handle) {
            // A second central arrived; keep the first, drop the new one.
            xSemaphoreGive(s_state_mutex);
            ble_gap_terminate(event->connect.conn_handle,
                              BLE_ERR_CONN_REJ_RESOURCES);
            return 0;
        }
        s_conn_handle = (int16_t)event->connect.conn_handle;
        s_mtu = BLE_ATT_MTU_DFLT;
        xSemaphoreGive(s_state_mutex);
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "disconnected; reason=%d conn_handle=%d",
                 event->disconnect.reason, event->disconnect.conn.conn_handle);
        // Only flip s_conn_handle here under the lock; the reactor's connected()
        // check is the single place that detaches the xdr session. This avoids
        // calling into xdr_core (which takes its own mutex) from the NimBLE host
        // task, and avoids racing the reactor on s_client.
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        if (s_conn_handle == (int16_t)event->disconnect.conn.conn_handle) {
            s_conn_handle = -1;
            s_mtu = BLE_ATT_MTU_DFLT;
        }
        xdr_line_framer_reset(&s_rx_framer);
        s_rx_overflow_pending = 0U;
        xSemaphoreGive(s_state_mutex);
        // Drain any queued lines so a future connection starts clean.
        xQueueReset(s_rx_queue);
        xdr_ble_advertise();
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        xdr_ble_advertise();
        return 0;

    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "mtu update; conn_handle=%d mtu=%u",
                 event->mtu.conn_handle, (unsigned)event->mtu.value);
        xSemaphoreTake(s_state_mutex, portMAX_DELAY);
        if (s_conn_handle == (int16_t)event->mtu.conn_handle) {
            s_mtu = event->mtu.value;
        }
        xSemaphoreGive(s_state_mutex);
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.cur_notify) {
            ESP_LOGI(TAG, "central subscribed; conn_handle=%d attr_handle=%d",
                     event->subscribe.conn_handle, event->subscribe.attr_handle);
        }
        return 0;

    default:
        return 0;
    }
}

static void xdr_ble_on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc != 0) {
        ESP_LOGE(TAG, "ensure addr failed; rc=%d", rc);
        return;
    }
    rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (rc != 0) {
        ESP_LOGE(TAG, "infer addr type failed; rc=%d", rc);
        return;
    }
    xdr_ble_advertise();
}

static void xdr_ble_on_reset(int reason)
{
    ESP_LOGW(TAG, "nimble host reset; reason=%d", reason);
}

static void xdr_ble_host_task(void *param)
{
    (void)param;
    ESP_LOGI(TAG, "BLE host task started");
    nimble_port_run();
    nimble_port_freertos_deinit();
}

// ---- Transport TX adapter --------------------------------------------

static bool xdr_ble_client_tx(xdr_client_t *c, const char *buf, size_t len,
                               bool drop_on_overflow){
    (void)c;
    if (len == 0) return true;

    int16_t conn;
    uint16_t mtu;
    uint16_t val_handle = s_chr_val_handle;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    conn = s_conn_handle;
    mtu = s_mtu;
    xSemaphoreGive(s_state_mutex);

    if (conn < 0) {
        // No central connected; nothing to deliver to.
        return false;
    }

    size_t payload_max = mtu > 3 ? (size_t)(mtu - 3) : 20;
    if (payload_max > XDR_BLE_NTF_PAYLOAD_MAX) payload_max = XDR_BLE_NTF_PAYLOAD_MAX;

    size_t off = 0;
    while (off < len) {
        size_t chunk = len - off;
        if (chunk > payload_max) chunk = payload_max;

        struct os_mbuf *om = ble_hs_mbuf_from_flat((const uint8_t *)(buf + off), chunk);
        if (om == NULL) {
            if (drop_on_overflow) {
                ESP_LOGW(TAG, "notify mbuf alloc drop; off=%u", (unsigned)off);
                return false;
            }
            // Backpressure: yield and retry the same chunk.
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        int rc = ble_gatts_notify_custom((uint16_t)conn, val_handle, om);
        if (rc != 0) {
            // Notify queue full or transient error.
            if (drop_on_overflow) {
                return false;
            }
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        off += chunk;
    }
    return true;
}

// ---- Transport primitives for the shared reactor ---------------------

static bool ble_transport_connected(xdr_client_t *c)
{
    (void)c;
    bool ok;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    ok = s_conn_handle >= 0;
    xSemaphoreGive(s_state_mutex);
    return ok;
}

static int ble_transport_read_line(xdr_client_t *c, char *buf, int buf_size)
{
    if (buf == NULL || buf_size <= 0) {
        return -1;
    }
    uint32_t overflow_count = 0U;
    xSemaphoreTake(s_state_mutex, portMAX_DELAY);
    overflow_count = s_rx_overflow_pending;
    s_rx_overflow_pending = 0U;
    xSemaphoreGive(s_state_mutex);
    if (overflow_count > 0U) {
        static const char k_err[] = "@ERR,range,line_too_long\n";
        ESP_LOGW(TAG, "overlong rx line dropped (count=%" PRIu32 ")", overflow_count);
        for (uint32_t i = 0U; i < overflow_count; i++) {
            (void)xdr_ble_client_tx(c, k_err, sizeof(k_err) - 1U, true);
        }
    }

    char line[XDR_BLE_RX_LINE_MAX];
    if (xQueueReceive(s_rx_queue, line, 0) != pdTRUE) {
        return -1;
    }
    int len = (int)strlen(line);
    if (len >= buf_size) len = buf_size - 1;
    memcpy(buf, line, (size_t)len);
    buf[len] = '\0';
    return len;
}

static const xdr_transport_t s_ble_transport = {
    .name = "ble",
    .connected = ble_transport_connected,
    .read_line = ble_transport_read_line,
    .tx = xdr_ble_client_tx,
};

// ---- Reactor task (drives the shared loop) ---------------------------

static void xdr_ble_task(void *arg)
{
    (void)arg;
    uint32_t last_push_ms = 0;

    ESP_LOGI(TAG, "BLE XDR-GTK task started");

    while (s_running) {
        // Drive the shared reactor: disconnect detect -> 'x' handshake ->
        // command dispatch -> 15Hz push. Same loop as USB, via transport.
        // The GAP callback only flips s_conn_handle; the reactor's connected()
        // check is what triggers xdr_core_on_detach, keeping all client-struct
        // mutations on this task.
        xdr_core_drive(&s_client, &last_push_ms);

        vTaskDelay(pdMS_TO_TICKS(XDR_BLE_LOOP_DELAY_MS));
    }

    if (s_client.active) {
        xdr_core_on_detach(&s_client);
    }
    ESP_LOGI(TAG, "BLE XDR-GTK task stopped");
    vTaskDelete(NULL);
}

// ---- Public API ------------------------------------------------------

esp_err_t xdr_ble_start(void)
{
    if (s_task) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_state_mutex) {
        s_state_mutex = xSemaphoreCreateMutex();
        if (!s_state_mutex) {
            ESP_LOGE(TAG, "failed to create state mutex");
            return ESP_ERR_NO_MEM;
        }
    }

    s_conn_handle = -1;
    s_mtu = BLE_ATT_MTU_DFLT;
    xdr_line_framer_reset(&s_rx_framer);
    s_rx_framer.keep_dropping_on_flood = true;
    s_rx_overflow_pending = 0U;
    if (!s_rx_queue) {
        s_rx_queue = xQueueCreate(XDR_BLE_RX_QUEUE_DEPTH, XDR_BLE_RX_LINE_MAX);
        if (!s_rx_queue) {
            ESP_LOGE(TAG, "failed to create rx queue");
            return ESP_ERR_NO_MEM;
        }
    } else {
        xQueueReset(s_rx_queue);
    }
    memset(&s_client, 0, sizeof(s_client));
    s_client.perms = XDR_PERM_REMOTE_OWNER;
    s_client.transport = &s_ble_transport;
    s_client.tx = xdr_ble_client_tx;
    xdr_core_register_client(&s_client);

    esp_err_t ret = nimble_port_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ble_hs_cfg.reset_cb = xdr_ble_on_reset;
    ble_hs_cfg.sync_cb = xdr_ble_on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;

    // Pairing (bonding) policy. The ESP32-S3 tuner is a headless device with no
    // display or keyboard, so we use Just Works (no MITM). We require LE Secure
    // Connections and bonding so that paired centrals are remembered across
    // reboots (CONFIG_BT_NIMBLE_NVS_PERSIST). The SPP characteristic also
    // carries READ_ENC/WRITE_ENC flags, so an unpaired central cannot read or
    // write until pairing completes.
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;

    // ble_svc_gap_init / ble_svc_gatt_init return void; they register the
    // mandatory GAP/GATT services. The SPP service count/add calls below are
    // the ones that can fail.
    ble_svc_gap_init();
    ble_svc_gatt_init();

    int rc = ble_gatts_count_cfg(s_svc_defs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_count_cfg failed; rc=%d", rc);
        return ESP_FAIL;
    }
    rc = ble_gatts_add_svcs(s_svc_defs);
    if (rc != 0) {
        ESP_LOGE(TAG, "ble_gatts_add_svcs failed; rc=%d", rc);
        return ESP_FAIL;
    }

    rc = ble_svc_gap_device_name_set("tef-tuner-ble");
    if (rc != 0) {
        ESP_LOGE(TAG, "device_name_set failed; rc=%d", rc);
        return ESP_FAIL;
    }

    ble_store_config_init();

    nimble_port_freertos_init(xdr_ble_host_task);

    s_running = true;
    // Task stack must stay in internal DRAM: command handlers (e.g. antenna
    // set) persist to NVS, which performs flash operations that disable the
    // cache — a PSRAM stack would assert-fail there. NimBLE buffers moved to
    // PSRAM (BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL) freed enough internal DRAM.
    if (xTaskCreate(xdr_ble_task, "xdr_ble",
                    CONFIG_XDR_BLE_TASK_STACK, NULL,
                    CONFIG_XDR_BLE_TASK_PRIO, &s_task) != pdPASS) {
        s_running = false;
        ESP_LOGE(TAG, "failed to spawn xdr_ble task");
        return ESP_FAIL;
    }

    return ESP_OK;
}

void xdr_ble_stop(void)
{
    s_running = false;
    // Task self-deletes on next loop iteration.
}
#endif // CONFIG_BT_ENABLED
