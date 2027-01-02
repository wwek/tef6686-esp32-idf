// XDR-GTK protocol core (transport-agnostic). Lives on USB CDC via xdr_usb.c.
// Protocol semantics mirror kkonradpl/TEF6686_ESP32/src/comms.cpp::XDRGTKRoutine.
#pragma once

#include "esp_err.h"
#include "xdr_proto_util.h"
#include "xdr_transport.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// A connected control client (USB CDC, XDR-TCP, or BLE SPP). The transport
// pointer binds this client to its reactor primitives; perms enforces centralized
// RBAC (XDR_PERM_READ / XDR_PERM_TUNER_WRITE / XDR_PERM_LOCAL_ADMIN).
typedef struct xdr_client {
    bool     active;
    uint8_t  perms;
    uint32_t session_id;
    uint16_t last_pi;
    uint16_t last_rds_b;
    uint16_t last_rds_c;
    uint16_t last_rds_d;
    uint8_t  last_rds_err;
    bool     rds_group_seen;
    bool     last_seeking;
    bool     ext_enabled;
    bool     ext_decoder_stream;
    uint32_t ext_decoder_cursor;
    const xdr_transport_t *transport;
    bool (*tx)(struct xdr_client *self, const char *buf, size_t len, bool drop_on_overflow);
} xdr_client_t;

esp_err_t xdr_core_init(void);

// Register a transport's client slot so tune/band/output-mode changes can be
// broadcast to every attached client. Called once per transport at start.
void xdr_core_register_client(xdr_client_t *c);

void xdr_core_handle_line(xdr_client_t *c, const char *line);

void xdr_core_on_attach(xdr_client_t *c);
void xdr_core_on_detach(xdr_client_t *c);

// Run one reactor iteration for this client: detect disconnect, accept the
// 'x' handshake, dispatch established commands, and emit a timed status push.
// A transport task calls this in a loop with a short vTaskDelay between calls.
// last_push_ms tracks the 15Hz cadence across calls (pass a per-task uint32_t).
void xdr_core_drive(xdr_client_t *c, uint32_t *last_push_ms);

void xdr_core_push_status(xdr_client_t *c);

bool xdr_core_scan_active_for(const xdr_client_t *c);
uint32_t xdr_core_get_status_interval_ms(void);

// Allocate a fresh session id (1..UINT32_MAX, never 0). Bumped on each attach.
uint32_t xdr_core_next_session_id(void);

// Routed TX helpers: dispatch through c->tx. Serialized internally so concurrent
// callers (command handler / scan task / 15Hz push) do not interleave frames.
bool xdr_client_tx(xdr_client_t *c, const char *buf, size_t len);
bool xdr_client_tx_drop(xdr_client_t *c, const char *buf, size_t len);
bool xdr_client_tx_str(xdr_client_t *c, const char *str);
bool xdr_client_tx_str_drop(xdr_client_t *c, const char *str);

// Collect the single-source-of-truth capability snapshot shared by @CAP and Web /api/state.
void xdr_cap_collect_snapshot(xdr_cap_snapshot_t *out);

// @-prefixed extension namespace (Extended XDR Protocol v1). Returns true when
// the line was consumed. Pre-handshake variant enforces caller-supplied RBAC perms.
typedef void (*xdr_ext_tx_fn)(void *ctx, const char *buf);
bool xdr_core_ext_handle_session_line(xdr_client_t *c, const char *line);
bool xdr_core_ext_handle_pre_handshake_line(uint8_t perms, const char *line,
                                            xdr_ext_tx_fn tx, void *ctx);
