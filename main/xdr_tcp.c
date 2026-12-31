// XDR-GTK TCP transport. Mirrors the xdrd TCP protocol so XDR-GTK's Network(TCP)
// mode connects directly to the ESP32. Handshake: server sends a 16-char salt,
// client replies with 40-hex SHA1(salt+password); on match the connection enters
// the shared xdr_core reactor. Single authenticated client at a time.

#include "xdr_tcp.h"

#include "xdr_core.h"
#include "xdr_proto_util.h"
#include "app_settings.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "sdkconfig.h"
#include "lwip/sockets.h"
#include "mbedtls/sha1.h"
#include <string.h>
#include <inttypes.h>
#include <stdbool.h>
#include <errno.h>

#ifndef CONFIG_XDR_TCP_TASK_STACK
#define CONFIG_XDR_TCP_TASK_STACK 6144
#endif
#ifndef CONFIG_XDR_TCP_TASK_PRIO
#define CONFIG_XDR_TCP_TASK_PRIO 4
#endif

// Listen port comes from app_settings (NVS-persisted), not a compile-time
// constant, so it can be changed via Web UI / USB without rebuilding.
static uint16_t s_listen_port = APP_TCP_PORT_DEFAULT;

#define XDR_TCP_LISTEN_BACKLOG   2
#define XDR_TCP_RX_LINE_MAX      XDR_LINE_FRAMER_CAP
#define XDR_TCP_RX_QUEUE_DEPTH   16
#define XDR_TCP_RX_PUMP_BUDGET   512
#define XDR_TCP_SALT_LEN         16
#define XDR_TCP_SALT_CHARS       "QWERTYUIOPASDFGHJKLZXCVBNMqwertyuiopasdfghjklzxcvbnm0123456789_-"
#define XDR_TCP_SHA1_HEX_LEN     40
#define XDR_TCP_AUTH_REPLY_LEN   41   // 40 hex + trailing byte xdrd reads
#define XDR_TCP_LOOP_DELAY_MS    10
#define XDR_TCP_KEEPIDLE_SEC     30
#define XDR_TCP_KEEPINTVL_SEC    10
#define XDR_TCP_KEEPCNT          3

static const char *TAG = "xdr_tcp";

static TaskHandle_t s_task;
static volatile bool s_running;
static int s_listen_fd = -1;

// Single active TCP client state. The accept loop blocks until a peer connects,
// runs the SHA1 handshake, then drives the reactor until disconnect.
static xdr_client_t s_client;
static int s_conn_fd = -1;

// RX queue: lwip recv callback (this transport polls recv directly, so a queue
// is not strictly needed, but it keeps the read_line primitive uniform with BLE
// and buffers lines arriving faster than the 10ms reactor cadence).
static QueueHandle_t s_rx_queue;
// Overflow-safe line accumulator for the recv side.
static xdr_line_framer_t s_rx_framer;
// Non-blocking per-peer auth failure backoff so bad peers never stall accept().
static xdr_auth_backoff_t s_auth_backoff;

static uint32_t tcp_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

static void tcp_enable_keepalive(int fd)
{
    int keepalive = 1;
    int keepidle = XDR_TCP_KEEPIDLE_SEC;
    int keepintvl = XDR_TCP_KEEPINTVL_SEC;
    int keepcnt = XDR_TCP_KEEPCNT;
    (void)setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &keepalive, sizeof(keepalive));
#ifdef TCP_KEEPIDLE
    (void)setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &keepidle, sizeof(keepidle));
#endif
#ifdef TCP_KEEPINTVL
    (void)setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &keepintvl, sizeof(keepintvl));
#endif
#ifdef TCP_KEEPCNT
    (void)setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &keepcnt, sizeof(keepcnt));
#endif
}

// ---- SHA1(salt+password) verification --------------------------------

static bool tcp_verify_auth(const char *salt, const char *password, const char *client_hex)
{
    if (password == NULL || password[0] == '\0') {
        return false;
    }

    size_t salt_len = strlen(salt);
    size_t pass_len = strlen(password);
    uint8_t concat[XDR_TCP_SALT_LEN + 64];   // salt(16) + max password room
    if (salt_len + pass_len > sizeof(concat)) {
        return false;
    }
    memcpy(concat, salt, salt_len);
    memcpy(concat + salt_len, password, pass_len);

    uint8_t digest[20];
    if (mbedtls_sha1(concat, salt_len + pass_len, digest) != 0) {
        return false;
    }

    char hex[XDR_TCP_SHA1_HEX_LEN + 1];
    for (int i = 0; i < 20; i++) {
        snprintf(hex + i * 2, 3, "%02x", digest[i]);
    }
    hex[XDR_TCP_SHA1_HEX_LEN] = '\0';

    return xdr_ct_hex_equal_40(client_hex, hex);
}

// Generate a 16-char salt from the xdrd charset, NUL-terminated into out[17].
static void tcp_make_salt(char *out)
{
    static const char chars[] = XDR_TCP_SALT_CHARS;
    const int n = (int)(sizeof(chars) - 1);
    for (int i = 0; i < XDR_TCP_SALT_LEN; i++) {
        out[i] = chars[esp_random() % n];
    }
    out[XDR_TCP_SALT_LEN] = '\0';
}

// ---- Transport primitives for the shared reactor ---------------------

// Connection liveness is driven by recv return values: 0 = orderly close,
// <0 with EAGAIN/EWOULDBLOCK = no data (transient), any other <0 = error/RST.
// connected() reports s_conn_alive so the reactor's step (1) detects a dead
// peer and detaches — the same path USB/BLE use.
static bool s_conn_alive;

static bool tcp_transport_connected(xdr_client_t *c)
{
    (void)c;
    return s_conn_alive;
}

static bool tcp_transport_tx(xdr_client_t *c, const char *buf, size_t len, bool drop_on_overflow);

static void tcp_pump_recv(void)
{
    // Non-blocking drain of the socket into the overflow-safe line framer.
    // Bounded per reactor tick so a flooding peer cannot starve other tasks,
    // and never stops calling recv() on overlong lines (prevents deadlock/DoS).
    if (!s_conn_alive) return;

    int budget = XDR_TCP_RX_PUMP_BUDGET;
    while (budget-- > 0 && s_conn_alive) {
        char byte;
        int n = recv(s_conn_fd, &byte, 1, MSG_DONTWAIT);
        if (n == 0) {
            // Peer orderly shutdown.
            s_conn_alive = false;
            ESP_LOGI(TAG, "peer closed (EOF)");
            break;
        }
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break;  // No data right now; normal.
            }
            // Hard error (RST, timeout, etc.) — connection is dead.
            s_conn_alive = false;
            ESP_LOGW(TAG, "recv error: errno=%d", errno);
            break;
        }

        char line[XDR_TCP_RX_LINE_MAX];
        xdr_line_result_t res = xdr_line_framer_push(&s_rx_framer, byte, line, sizeof(line));
        if (res == XDR_LINE_READY) {
            if (xQueueSend(s_rx_queue, line, 0) != pdTRUE) {
                ESP_LOGW(TAG, "rx queue full, dropping line");
            }
        } else if (res == XDR_LINE_OVERFLOW_DROPPED) {
            static const char k_err[] = "@ERR,line_too_long\n";
            ESP_LOGW(TAG, "overlong rx line dropped");
            (void)tcp_transport_tx(&s_client, k_err, sizeof(k_err) - 1U, true);
        } else if (res == XDR_LINE_FLOOD_DISCONNECT) {
            static const char k_err[] = "@ERR,line_too_long\n";
            ESP_LOGW(TAG, "rx line flood without newline; disconnecting peer");
            (void)tcp_transport_tx(&s_client, k_err, sizeof(k_err) - 1U, true);
            s_conn_alive = false;
            break;
        }
    }
}

static int tcp_transport_read_line(xdr_client_t *c, char *buf, int buf_size)
{
    (void)c;
    tcp_pump_recv();
    char line[XDR_TCP_RX_LINE_MAX];
    if (xQueueReceive(s_rx_queue, line, 0) != pdTRUE) {
        return 0;
    }
    int len = (int)strlen(line);
    if (len >= buf_size) len = buf_size - 1;
    memcpy(buf, line, (size_t)len);
    buf[len] = '\0';
    return len;
}

static bool tcp_transport_tx(xdr_client_t *c, const char *buf, size_t len, bool drop_on_overflow)
{
    (void)c;
    if (len == 0) return true;
    if (!s_conn_alive) return false;

    size_t sent = 0;
    // Cap how long a command response waits on a full send buffer. Without this
    // a slow client (not draining TCP) blocks the TX mutex forever, starving
    // the reactor and stalling the connection. ~100ms is enough for a
    // well-behaved client; beyond that the frame is dropped.
    int retries = drop_on_overflow ? 0 : 50;
    while (sent < len) {
        int n = send(s_conn_fd, buf + sent, len - sent, MSG_DONTWAIT);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                if (retries <= 0) {
                    if (!drop_on_overflow) {
                        ESP_LOGW(TAG, "send buffer full after retries, dropping %u bytes",
                                 (unsigned)(len - sent));
                    }
                    return false;
                }
                retries--;
                vTaskDelay(pdMS_TO_TICKS(2));
                continue;
            }
            // Hard error (EPIPE/ECONNRESET) — peer is gone.
            s_conn_alive = false;
            ESP_LOGW(TAG, "send error: errno=%d", errno);
            return false;
        }
        sent += (size_t)n;
    }
    return true;
}

static bool tcp_transport_pre_handshake(xdr_client_t *c, const char *line)
{
    // TCP exposes only the core tuner commands after auth; management commands
    // (VI/WI/BI/...) stay USB-only.
    (void)c;
    (void)line;
    return false;
}

static const xdr_transport_t s_tcp_transport = {
    .name = "tcp",
    .connected = tcp_transport_connected,
    .read_line = tcp_transport_read_line,
    .tx = tcp_transport_tx,
    .pre_handshake_line = tcp_transport_pre_handshake,
};

// ---- Handshake --------------------------------------------------------

// Returns true on auth success. On failure the peer is rejected and the socket
// closed. Mirrors xdrd.c server_conn lines 495-516.
static bool tcp_handshake(int fd)
{
    // Bound the handshake so a peer that connects but never sends its SHA1
    // reply cannot block the acceptor forever (DoS). The reactor phase uses
    // non-blocking recv, so it does not need this timeout.
    struct timeval hsto = { .tv_sec = 3, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &hsto, sizeof(hsto));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &hsto, sizeof(hsto));

    char salt[XDR_TCP_SALT_LEN + 1];
    tcp_make_salt(salt);

    char line[64];
    int slen = snprintf(line, sizeof(line), "%s\n", salt);
    if (send(fd, line, (size_t)slen, 0) != slen) {
        return false;
    }

    // xdrd reads exactly 41 bytes; the client sends 40 hex SHA1 + newline.
    char reply[XDR_TCP_AUTH_REPLY_LEN + 1];
    int total = 0;
    while (total < XDR_TCP_AUTH_REPLY_LEN) {
        int n = recv(fd, reply + total, XDR_TCP_AUTH_REPLY_LEN - total, 0);
        if (n <= 0) {
            return false;
        }
        total += n;
    }
    reply[XDR_TCP_SHA1_HEX_LEN] = '\0';

    // Verify the client's SHA1(salt+password) against the persisted password.
    app_device_settings_t dev;
    app_settings_get_device(&dev);

    if (!tcp_verify_auth(salt, dev.tcp_password, reply)) {
        send(fd, "a0\n", 3, 0);
        ESP_LOGW(TAG, "auth failed");
        return false;
    }

    // xdrd sends "a1\n" for guest; for a fully authenticated user it sends
    // nothing and proceeds. We follow that: silent success.
    return true;
}

// ---- Acceptor / reactor task ------------------------------------------

static void xdr_tcp_task(void *arg)
{
    (void)arg;
    uint32_t last_push_ms = 0;

    ESP_LOGI(TAG, "TCP XDR-GTK task started (port %d)", s_listen_port);

    while (s_running) {
        struct sockaddr_in src;
        socklen_t src_len = sizeof(src);
        int fd = accept(s_listen_fd, (struct sockaddr *)&src, &src_len);
        if (fd < 0) {
            if (s_running) {
                ESP_LOGW(TAG, "accept failed: errno=%d", errno);
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            continue;
        }
        if (!s_running) {
            close(fd);
            break;
        }

        uint32_t peer_ipv4 = src.sin_addr.s_addr;
        uint32_t now_ms = tcp_now_ms();
        if (xdr_auth_backoff_is_blocked(&s_auth_backoff, peer_ipv4, now_ms)) {
            ESP_LOGW(TAG, "rejecting rate-limited peer without blocking accept");
            (void)send(fd, "a0\n", 3, MSG_DONTWAIT);
            close(fd);
            continue;
        }

        ESP_LOGI(TAG, "peer connected");

        // SHA1 handshake. On failure, close immediately and record per-peer
        // non-blocking backoff so bad peers never stall accept() for others.
        if (!tcp_handshake(fd)) {
            uint32_t backoff_ms = xdr_auth_backoff_record_failure(&s_auth_backoff,
                                                                  peer_ipv4,
                                                                  tcp_now_ms());
            ESP_LOGW(TAG, "auth failed; peer backed off for %" PRIu32 " ms", backoff_ms);
            close(fd);
            continue;
        }

        xdr_auth_backoff_record_success(&s_auth_backoff, peer_ipv4);
        tcp_enable_keepalive(fd);
        ESP_LOGI(TAG, "peer authenticated");

        // xdrd protocol: after auth, notify the client of the online user count
        // so it knows it is the first (and only) authenticated user. fm-dx-
        // webserver waits for this "o1,0" before sending its 'x' handshake and
        // initial frequency; without it the client stalls and reconnects.
        s_conn_fd = fd;
        s_conn_alive = true;
        xdr_line_framer_reset(&s_rx_framer);
        {
            const char *online = "o1,0\n";
            if (send(fd, online, 5, 0) != 5) {
                ESP_LOGW(TAG, "failed to send online notice");
                close(fd);
                s_conn_fd = -1;
                s_conn_alive = false;
                continue;
            }
        }

        // Wire up the client and drive the reactor until the peer disconnects.
        // The client's 'x' (XDR_P_STARTUP) flows through the standard reactor
        // handshake, so USB/BLE/TCP all share one attach path.
        s_conn_fd = fd;
        s_conn_alive = true;
        memset(&s_client, 0, sizeof(s_client));
        s_client.perms = XDR_PERM_REMOTE_OWNER;
        s_client.transport = &s_tcp_transport;
        s_client.tx = tcp_transport_tx;
        xdr_core_register_client(&s_client);
        xdr_line_framer_reset(&s_rx_framer);
        xQueueReset(s_rx_queue);

        // Liveness is driven purely by recv return values inside pump_recv
        // (called from read_line). When the peer closes or errors, s_conn_alive
        // flips false and the reactor's connected() check detaches the session.
        // No SO_RCVTIMEO: pump_recv uses MSG_DONTWAIT so it never blocks.
        last_push_ms = 0;
        while (s_running && s_conn_alive) {
            xdr_core_drive(&s_client, &last_push_ms);
            vTaskDelay(pdMS_TO_TICKS(XDR_TCP_LOOP_DELAY_MS));
        }

        if (s_client.active) {
            xdr_core_on_detach(&s_client);
        }
        close(fd);
        s_conn_fd = -1;
        s_conn_alive = false;
        xdr_line_framer_reset(&s_rx_framer);
        xQueueReset(s_rx_queue);
        ESP_LOGI(TAG, "peer disconnected");
    }

    ESP_LOGI(TAG, "TCP XDR-GTK task stopped");
    s_task = NULL;
    vTaskDelete(NULL);
}

// ---- Public API ------------------------------------------------------

esp_err_t xdr_tcp_start(void)
{
    if (s_task) {
        return ESP_ERR_INVALID_STATE;
    }

    // Read the listen port from persisted device settings (default 7373).
    app_device_settings_t dev;
    app_settings_get_device(&dev);
    s_listen_port = dev.tcp_port ? dev.tcp_port : APP_TCP_PORT_DEFAULT;

    if (!s_rx_queue) {
#if CONFIG_SPIRAM
        s_rx_queue = xQueueCreateWithCaps(XDR_TCP_RX_QUEUE_DEPTH, XDR_TCP_RX_LINE_MAX,
                                          MALLOC_CAP_SPIRAM);
        if (!s_rx_queue) {
            ESP_LOGW(TAG, "PSRAM rx queue allocation failed, falling back to internal DRAM");
        }
#endif
        if (!s_rx_queue) {
            s_rx_queue = xQueueCreate(XDR_TCP_RX_QUEUE_DEPTH, XDR_TCP_RX_LINE_MAX);
        }
        if (!s_rx_queue) {
            ESP_LOGE(TAG, "failed to create rx queue");
            return ESP_ERR_NO_MEM;
        }
    }

    s_listen_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (s_listen_fd < 0) {
        ESP_LOGE(TAG, "socket failed: errno=%d", errno);
        return ESP_FAIL;
    }

    int opt = 1;
    setsockopt(s_listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(s_listen_port);
    if (bind(s_listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        ESP_LOGE(TAG, "bind failed: errno=%d", errno);
        close(s_listen_fd);
        s_listen_fd = -1;
        return ESP_FAIL;
    }
    if (listen(s_listen_fd, XDR_TCP_LISTEN_BACKLOG) != 0) {
        ESP_LOGE(TAG, "listen failed: errno=%d", errno);
        close(s_listen_fd);
        s_listen_fd = -1;
        return ESP_FAIL;
    }

    xdr_auth_backoff_reset(&s_auth_backoff);
    xdr_line_framer_reset(&s_rx_framer);
    s_running = true;
    // Stack in internal DRAM (see xdr_ble: flash/NVS during command handling
    // forbids PSRAM stacks).
    if (xTaskCreate(xdr_tcp_task, "xdr_tcp",
                    CONFIG_XDR_TCP_TASK_STACK, NULL,
                    CONFIG_XDR_TCP_TASK_PRIO, &s_task) != pdPASS) {
        s_running = false;
        close(s_listen_fd);
        s_listen_fd = -1;
        ESP_LOGE(TAG, "failed to spawn xdr_tcp task");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "listening on TCP %d", s_listen_port);
    return ESP_OK;
}

void xdr_tcp_stop(void)
{
    s_running = false;
    if (s_listen_fd >= 0) {
        close(s_listen_fd);
        s_listen_fd = -1;
    }
    if (s_conn_fd >= 0) {
        close(s_conn_fd);
        s_conn_fd = -1;
    }
    // Wait briefly for xdr_tcp_task to exit and clear s_task so a rapid
    // OFF -> ON toggle from the local menu can restart immediately.
    for (int i = 0; i < 20 && s_task != NULL; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

bool xdr_tcp_is_running(void)
{
    return s_running;
}

bool xdr_tcp_is_listening(void)
{
    return s_running && s_listen_fd >= 0;
}

bool xdr_tcp_is_client_connected(void)
{
    return s_running && s_conn_fd >= 0;
}
