// XDR-GTK protocol core (transport-agnostic). Lives on USB CDC via xdr_usb.c.
// Protocol semantics mirror kkonradpl/TEF6686_ESP32/src/comms.cpp::XDRGTKRoutine.
#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool     active;
    uint32_t session_id;
    uint16_t last_pi;
    uint16_t last_rds_b;
    uint16_t last_rds_c;
    uint16_t last_rds_d;
    uint8_t  last_rds_err;
    bool     last_seeking;
} xdr_client_t;

esp_err_t xdr_core_init(void);

void xdr_core_handle_line(xdr_client_t *c, const char *line);

void xdr_core_on_attach(xdr_client_t *c);
void xdr_core_on_detach(xdr_client_t *c);

void xdr_core_push_status(xdr_client_t *c);

bool xdr_core_scan_active_for(const xdr_client_t *c);
uint32_t xdr_core_get_status_interval_ms(void);

// Allocate a fresh session id (1..UINT32_MAX, never 0). Bumped on each attach.
uint32_t xdr_core_next_session_id(void);
