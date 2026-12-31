// XDR-GTK TCP transport (xdrd-compatible). Exposes the tuner over TCP:7373 so
// XDR-GTK's Network(TCP) mode can connect directly to the ESP32 without a
// separate xdrd proxy. Single client; SHA1(salt+password) handshake mirrors the
// xdrd protocol. After auth, the client's 'x' and commands flow through the
// shared xdr_core reactor like USB/BLE.
#pragma once

#include "esp_err.h"
#include <stdbool.h>

esp_err_t xdr_tcp_start(void);
void xdr_tcp_stop(void);
bool xdr_tcp_is_running(void);
bool xdr_tcp_is_listening(void);
bool xdr_tcp_is_client_connected(void);
