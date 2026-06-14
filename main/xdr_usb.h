// USB CDC XDR-GTK transport. Spawns the read task that:
//   - waits for 'x\n' handshake on a freshly connected host
//   - dispatches subsequent lines to xdr_core_handle_line
//   - emits 15Hz status push via xdr_core_push_status
//   - detects host disconnect via usb_cdc_connected() and detaches
#pragma once

#include "esp_err.h"

esp_err_t xdr_usb_start(void);
void xdr_usb_stop(void);
