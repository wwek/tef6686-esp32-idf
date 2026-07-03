// BLE SPP (NimBLE) XDR-GTK transport. Mirrors xdr_usb: spawns a task that
//   - accepts 'x\n' handshake from a central on the SPP GATT characteristic
//   - dispatches subsequent lines to xdr_core_handle_line
//   - emits ~15Hz status push via xdr_core_push_status
//   - detaches on BLE disconnect
// Shares the tuner with the USB transport via the global xdr_core state.
#pragma once

#include "esp_err.h"

esp_err_t xdr_ble_start(void);
void xdr_ble_stop(void);
