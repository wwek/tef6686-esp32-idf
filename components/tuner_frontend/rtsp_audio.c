// Minimal RTSP/1.0 server subset for on-demand RTP L16 push.
//
// Methods: OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN.
// SDP: RTP/AVP 96 + a=rtpmap:96 L16/48000/2.
// PLAY -> net_audio_start(client_ip, client_rtp_port)
// TEARDOWN / peer disconnect after PLAY -> net_audio_stop()
//
// Single client / single session. Not SAT>IP (no MPEG-TS / MP2 / tune).

#include "rtsp_audio.h"
#include "net_audio.h"

#include "esp_log.h"
#include "esp_random.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "lwip/sockets.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG "rtsp_audio"

#ifndef CONFIG_RTSP_AUDIO_TASK_STACK
#define CONFIG_RTSP_AUDIO_TASK_STACK 6144
#endif
#ifndef CONFIG_RTSP_AUDIO_TASK_PRIO
#define CONFIG_RTSP_AUDIO_TASK_PRIO 3
#endif

#define RTSP_RX_BUF          1536
#define RTSP_LISTEN_BACKLOG  1
#define RTSP_SERVER_RTP_PORT 6970
#define RTSP_SESSION_TIMEOUT 60

static TaskHandle_t s_task;
static volatile bool s_running;
static int s_listen_fd = -1;
static volatile int s_conn_fd = -1;  // active RTSP client; closed on stop
static uint16_t s_listen_port;

static char s_session[16];
static char s_client_ip[16];
static uint16_t s_client_rtp_port;
static bool s_session_ready;
static bool s_playing;
static bool s_owned_stream;   // true if PLAY started net_audio toward s_peer_str
static char s_peer_str[48];

// ---- helpers -----------------------------------------------------------

static void clear_session(void)
{
    s_session[0] = '\0';
    s_client_ip[0] = '\0';
    s_client_rtp_port = 0;
    s_session_ready = false;
    s_playing = false;
    s_peer_str[0] = '\0';
}

static void stop_owned_stream(void)
{
    // Only stop RTP if we still own the current destination. Fixed-push (OE)
    // may have redirected net_audio away; do not kill that stream on TEARDOWN.
    if (s_owned_stream) {
        net_audio_diagnostics_t diag = {0};
        net_audio_get_diagnostics(&diag);
        if (diag.running && s_peer_str[0] != '\0' &&
            strcmp(diag.last_peer, s_peer_str) == 0) {
            (void)net_audio_stop();
        }
        s_owned_stream = false;
    }
    s_playing = false;
}

static void close_conn_fd(void)
{
    int fd = s_conn_fd;
    s_conn_fd = -1;
    if (fd >= 0) {
        shutdown(fd, SHUT_RDWR);
        close(fd);
    }
}

static void make_session_id(char *out, size_t out_len)
{
    // Short hex session id; unique enough for a single-client LAN server.
    uint32_t r = esp_random();
    snprintf(out, out_len, "%08lx", (unsigned long)r);
}

static int send_all(int fd, const char *buf, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        int n = send(fd, buf + sent, len - sent, 0);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            return -1;
        }
        sent += (size_t)n;
    }
    return 0;
}

static const char *ltrim(const char *s)
{
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    return s;
}

static int ascii_casecmp_n(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        char ca = a[i];
        char cb = b[i];
        if (ca >= 'A' && ca <= 'Z') {
            ca = (char)(ca - 'A' + 'a');
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = (char)(cb - 'A' + 'a');
        }
        if (ca != cb) {
            return (unsigned char)ca - (unsigned char)cb;
        }
    }
    return 0;
}

static const char *find_header(const char *headers, const char *name)
{
    size_t nlen = strlen(name);
    const char *p = headers;
    while (p != NULL && *p != '\0') {
        const char *eol = strstr(p, "\r\n");
        size_t llen = (eol != NULL) ? (size_t)(eol - p) : strlen(p);
        if (llen > nlen + 1) {
            const char *colon = memchr(p, ':', llen);
            if (colon != NULL && (size_t)(colon - p) == nlen &&
                ascii_casecmp_n(p, name, nlen) == 0) {
                return ltrim(colon + 1);
            }
        }
        if (eol == NULL) {
            break;
        }
        p = eol + 2;
    }
    return NULL;
}

static int parse_cseq(const char *headers)
{
    const char *v = find_header(headers, "CSeq");
    if (v == NULL) {
        return 1;
    }
    return (int)strtol(v, NULL, 10);
}

static int parse_client_rtp_port(const char *transport)
{
    if (transport == NULL) {
        return 0;
    }
    const char *p = strstr(transport, "client_port=");
    if (p == NULL) {
        return 0;
    }
    p += strlen("client_port=");
    long port = strtol(p, NULL, 10);
    if (port < 1 || port > 65535) {
        return 0;
    }
    return (int)port;
}

static bool session_matches(const char *headers)
{
    const char *v = find_header(headers, "Session");
    if (v == NULL || s_session[0] == '\0') {
        return false;
    }
    // Session value may be followed by ";timeout=..."
    size_t slen = strlen(s_session);
    return ascii_casecmp_n(v, s_session, slen) == 0 &&
           (v[slen] == '\0' || v[slen] == ';' || v[slen] == '\r' ||
            v[slen] == ' ' || v[slen] == '\t');
}

static int read_request(int fd, char *buf, size_t bufsz)
{
    size_t off = 0;
    int partial_timeouts = 0;
    while (off + 1 < bufsz) {
        int n = recv(fd, buf + off, bufsz - 1 - off, 0);
        if (n == 0) {
            buf[off] = '\0';
            return (off > 0) ? (int)off : 0;
        }
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                // Idle with no bytes yet: soft timeout for keepalive.
                if (off == 0) {
                    return -2;
                }
                // Partial headers and timed out: fail instead of spinning.
                if (++partial_timeouts >= 2) {
                    return -1;
                }
                continue;
            }
            return -1;
        }
        partial_timeouts = 0;
        off += (size_t)n;
        buf[off] = '\0';
        if (strstr(buf, "\r\n\r\n") != NULL) {
            return (int)off;
        }
    }
    // Buffer full without end-of-headers.
    buf[bufsz - 1] = '\0';
    return -1;
}

static int reply_simple(int fd, int code, const char *reason, int cseq,
                        const char *extra_headers)
{
    char hdr[384];
    int n = snprintf(hdr, sizeof(hdr),
                     "RTSP/1.0 %d %s\r\n"
                     "CSeq: %d\r\n"
                     "%s"
                     "\r\n",
                     code, reason, cseq,
                     extra_headers ? extra_headers : "");
    if (n < 0 || n >= (int)sizeof(hdr)) {
        return -1;
    }
    return send_all(fd, hdr, (size_t)n);
}

static int handle_options(int fd, int cseq)
{
    return reply_simple(fd, 200, "OK", cseq,
                        "Public: OPTIONS, DESCRIBE, SETUP, TEARDOWN, PLAY\r\n");
}

static int handle_describe(int fd, int cseq, const char *local_ip)
{
    char sdp[320];
    int sdp_len = snprintf(sdp, sizeof(sdp),
                           "v=0\r\n"
                           "o=- 0 0 IN IP4 %s\r\n"
                           "s=TEF6686 Network Audio\r\n"
                           "c=IN IP4 %s\r\n"
                           "t=0 0\r\n"
                           "m=audio 0 RTP/AVP 96\r\n"
                           "a=rtpmap:96 L16/48000/2\r\n"
                           "a=control:track1\r\n",
                           local_ip, local_ip);
    if (sdp_len < 0 || sdp_len >= (int)sizeof(sdp)) {
        return -1;
    }

    char hdr[384];
    int n = snprintf(hdr, sizeof(hdr),
                     "RTSP/1.0 200 OK\r\n"
                     "CSeq: %d\r\n"
                     "Content-Type: application/sdp\r\n"
                     "Content-Base: rtsp://%s:%u/stream/\r\n"
                     "Content-Length: %d\r\n"
                     "\r\n",
                     cseq, local_ip, (unsigned)s_listen_port, sdp_len);
    if (n < 0 || n >= (int)sizeof(hdr)) {
        return -1;
    }
    if (send_all(fd, hdr, (size_t)n) != 0) {
        return -1;
    }
    return send_all(fd, sdp, (size_t)sdp_len);
}

static int handle_setup(int fd, int cseq, const char *transport,
                        const char *client_ip)
{
    // Require UDP unicast client_port=. Reject TCP interleaved / missing port.
    if (transport == NULL || strstr(transport, "interleaved=") != NULL) {
        return reply_simple(fd, 461, "Unsupported Transport", cseq, NULL);
    }
    int client_port = parse_client_rtp_port(transport);
    if (client_port <= 0) {
        return reply_simple(fd, 461, "Unsupported Transport", cseq, NULL);
    }

    // New SETUP replaces any prior session and stops a previous owned stream.
    if (s_playing) {
        stop_owned_stream();
    }
    make_session_id(s_session, sizeof(s_session));
    strncpy(s_client_ip, client_ip, sizeof(s_client_ip) - 1);
    s_client_ip[sizeof(s_client_ip) - 1] = '\0';
    s_client_rtp_port = (uint16_t)client_port;
    s_session_ready = true;
    snprintf(s_peer_str, sizeof(s_peer_str), "%s:%u",
             s_client_ip, (unsigned)s_client_rtp_port);

    char extra[256];
    snprintf(extra, sizeof(extra),
             "Transport: RTP/AVP;unicast;client_port=%d-%d;server_port=%d-%d\r\n"
             "Session: %s;timeout=%d\r\n",
             client_port, client_port + 1,
             RTSP_SERVER_RTP_PORT, RTSP_SERVER_RTP_PORT + 1,
             s_session, RTSP_SESSION_TIMEOUT);
    ESP_LOGI(TAG, "SETUP peer %s", s_peer_str);
    return reply_simple(fd, 200, "OK", cseq, extra);
}

static int handle_play(int fd, int cseq, const char *headers)
{
    if (!s_session_ready) {
        return reply_simple(fd, 455, "Method Not Valid in This State", cseq, NULL);
    }
    if (!session_matches(headers) && find_header(headers, "Session") != NULL) {
        return reply_simple(fd, 454, "Session Not Found", cseq, NULL);
    }

    esp_err_t err = net_audio_start(s_client_ip, s_client_rtp_port);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "net_audio_start failed: %s", esp_err_to_name(err));
        return reply_simple(fd, 500, "Internal Server Error", cseq, NULL);
    }
    s_owned_stream = true;
    s_playing = true;

    char extra[96];
    snprintf(extra, sizeof(extra),
             "Session: %s\r\n"
             "RTP-Info: url=track1\r\n",
             s_session);
    ESP_LOGI(TAG, "PLAY -> %s", s_peer_str);
    return reply_simple(fd, 200, "OK", cseq, extra);
}

static int handle_teardown(int fd, int cseq, const char *headers)
{
    if (s_session_ready && find_header(headers, "Session") != NULL &&
        !session_matches(headers)) {
        return reply_simple(fd, 454, "Session Not Found", cseq, NULL);
    }

    char extra[64];
    if (s_session[0] != '\0') {
        snprintf(extra, sizeof(extra), "Session: %s\r\n", s_session);
    } else {
        extra[0] = '\0';
    }

    stop_owned_stream();
    clear_session();
    ESP_LOGI(TAG, "TEARDOWN");
    return reply_simple(fd, 200, "OK", cseq, extra);
}

static void handle_client(int fd, const struct sockaddr_in *peer)
{
    char client_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &peer->sin_addr, client_ip, sizeof(client_ip));

    char local_ip[INET_ADDRSTRLEN] = "0.0.0.0";
    struct sockaddr_in local;
    socklen_t local_len = sizeof(local);
    if (getsockname(fd, (struct sockaddr *)&local, &local_len) == 0) {
        inet_ntop(AF_INET, &local.sin_addr, local_ip, sizeof(local_ip));
    }

    // Keepalive-friendly: block up to 30s between requests while playing.
    struct timeval tv = { .tv_sec = 30, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    s_conn_fd = fd;

    char req[RTSP_RX_BUF];
    while (s_running) {
        int n = read_request(fd, req, sizeof(req));
        if (n == 0) {
            ESP_LOGI(TAG, "client %s closed", client_ip);
            break;
        }
        if (n == -2) {
            // Soft idle: keep waiting while playing; otherwise drop idle peer.
            if (s_playing) {
                continue;
            }
            break;
        }
        if (n < 0) {
            ESP_LOGW(TAG, "client %s read error errno=%d", client_ip, errno);
            break;
        }

        // Request line: METHOD SP URI SP RTSP/1.0
        char method[16] = {0};
        char uri[128] = {0};
        if (sscanf(req, "%15s %127s", method, uri) < 2) {
            (void)reply_simple(fd, 400, "Bad Request", 1, NULL);
            break;
        }

        const char *headers = strstr(req, "\r\n");
        headers = (headers != NULL) ? headers + 2 : "";
        int cseq = parse_cseq(headers);

        ESP_LOGI(TAG, "%s %s CSeq=%d from %s", method, uri, cseq, client_ip);

        int rc = 0;
        if (strcmp(method, "OPTIONS") == 0) {
            rc = handle_options(fd, cseq);
        } else if (strcmp(method, "DESCRIBE") == 0) {
            rc = handle_describe(fd, cseq, local_ip);
        } else if (strcmp(method, "SETUP") == 0) {
            const char *transport = find_header(headers, "Transport");
            rc = handle_setup(fd, cseq, transport, client_ip);
        } else if (strcmp(method, "PLAY") == 0) {
            rc = handle_play(fd, cseq, headers);
        } else if (strcmp(method, "TEARDOWN") == 0) {
            rc = handle_teardown(fd, cseq, headers);
            // After TEARDOWN many clients close; we can exit the loop.
            if (rc == 0) {
                break;
            }
        } else {
            rc = reply_simple(fd, 501, "Not Implemented", cseq, NULL);
        }

        if (rc != 0) {
            break;
        }
    }

    // Peer gone: if we still own the stream, stop it.
    if (s_playing) {
        ESP_LOGI(TAG, "client gone while playing; stopping RTP");
        stop_owned_stream();
        clear_session();
    }

    // Close only if stop() did not already take the fd.
    if (s_conn_fd == fd) {
        s_conn_fd = -1;
        close(fd);
    }
}

static void rtsp_audio_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "RTSP listen on :%u", (unsigned)s_listen_port);

    while (s_running) {
        struct sockaddr_in src;
        socklen_t src_len = sizeof(src);
        int fd = accept(s_listen_fd, (struct sockaddr *)&src, &src_len);
        if (fd < 0) {
            if (!s_running) {
                break;
            }
            if (errno == EINTR) {
                continue;
            }
            // Listen socket closed during stop.
            if (errno == EBADF || errno == EINVAL) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        // Single client: if another session is playing, stop it first.
        if (s_playing) {
            ESP_LOGW(TAG, "new client replaces active session");
            stop_owned_stream();
            clear_session();
        }

        handle_client(fd, &src);
        // fd closed inside handle_client (or by rtsp_audio_stop).
    }

    stop_owned_stream();
    clear_session();
    ESP_LOGI(TAG, "RTSP task exit");
    s_task = NULL;
    vTaskDelete(NULL);
}

// ---- lifecycle ---------------------------------------------------------

esp_err_t rtsp_audio_start(uint16_t port)
{
    if (port == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    if (s_running && s_listen_port == port) {
        return ESP_OK;
    }
    if (s_running) {
        rtsp_audio_stop();
    }

    s_listen_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s_listen_fd < 0) {
        ESP_LOGE(TAG, "socket failed errno=%d", errno);
        return ESP_FAIL;
    }

    int yes = 1;
    setsockopt(s_listen_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (bind(s_listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "bind :%u failed errno=%d", (unsigned)port, errno);
        close(s_listen_fd);
        s_listen_fd = -1;
        return ESP_FAIL;
    }
    if (listen(s_listen_fd, RTSP_LISTEN_BACKLOG) < 0) {
        ESP_LOGE(TAG, "listen failed errno=%d", errno);
        close(s_listen_fd);
        s_listen_fd = -1;
        return ESP_FAIL;
    }

    s_listen_port = port;
    clear_session();
    s_owned_stream = false;
    s_running = true;

    if (xTaskCreateWithCaps(rtsp_audio_task, "rtsp_audio",
                            CONFIG_RTSP_AUDIO_TASK_STACK, NULL,
                            CONFIG_RTSP_AUDIO_TASK_PRIO, &s_task,
                            MALLOC_CAP_SPIRAM) != pdPASS) {
        s_running = false;
        close(s_listen_fd);
        s_listen_fd = -1;
        ESP_LOGE(TAG, "task spawn failed");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "started on :%u", (unsigned)port);
    return ESP_OK;
}

esp_err_t rtsp_audio_stop(void)
{
    if (!s_running && s_task == NULL && s_listen_fd < 0 && s_conn_fd < 0) {
        return ESP_OK;
    }

    s_running = false;
    // Unblock accept() and any in-progress client recv().
    close_conn_fd();
    if (s_listen_fd >= 0) {
        shutdown(s_listen_fd, SHUT_RDWR);
        close(s_listen_fd);
        s_listen_fd = -1;
    }

    for (int i = 0; i < 50 && s_task != NULL; i++) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (s_task != NULL) {
        ESP_LOGW(TAG, "task did not exit promptly");
    }
    s_task = NULL;

    stop_owned_stream();
    clear_session();
    s_listen_port = 0;
    ESP_LOGI(TAG, "stopped");
    return ESP_OK;
}

bool rtsp_audio_is_listening(void)
{
    return s_running;
}

bool rtsp_audio_is_playing(void)
{
    return s_playing;
}

void rtsp_audio_get_diagnostics(rtsp_audio_diagnostics_t *diag)
{
    if (!diag) {
        return;
    }
    diag->listening = s_running;
    diag->session_ready = s_session_ready;
    diag->playing = s_playing;
    diag->listen_port = s_listen_port;
    strncpy(diag->peer, s_peer_str, sizeof(diag->peer) - 1);
    diag->peer[sizeof(diag->peer) - 1] = '\0';
    strncpy(diag->session, s_session, sizeof(diag->session) - 1);
    diag->session[sizeof(diag->session) - 1] = '\0';
}
