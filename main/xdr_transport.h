// Transport interface for the XDR-GTK reactor. The reactor (xdr_core_drive)
// runs the shared connect/handshake/dispatch/15Hz-push loop; a transport only
// needs to supply the RX/ready primitives and a TX callback. Adding a new
// transport (USB CDC / BLE SPP / future TCP) means implementing this struct,
// not copying the reactor loop.
#pragma once

#include <stdbool.h>
#include <stddef.h>

struct xdr_client;

typedef struct {
    // Short label for logging ("usb" / "ble").
    const char *name;

    // True while the peer is reachable. The reactor uses this to detect a
    // dropped host and detach the session.
    bool (*connected)(struct xdr_client *c);

    // Non-blocking read of one CR/LF-terminated line into buf. Returns the
    // line length (>0) when a full line is ready, 0 when no line is available.
    int (*read_line)(struct xdr_client *c, char *buf, int buf_size);

    // Write a frame back to the peer. drop_on_overflow selects retry-until-
    // delivered (command responses) vs drop-when-full (15Hz status push).
    bool (*tx)(struct xdr_client *c, const char *buf, size_t len, bool drop_on_overflow);

    // Handle an out-of-band management line (VI/WI/BI/...) received before the
    // 'x' handshake. Return true if recognized. Transports that do not expose
    // management commands return false.
    bool (*pre_handshake_line)(struct xdr_client *c, const char *line);
} xdr_transport_t;
