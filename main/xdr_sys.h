// Local-admin @SYS,<domain>,<op>[,...] command handler.
// Replaces the legacy 25 bare two-letter USB management commands with a
// collision-safe @-prefixed namespace gated by XDR_PERM_LOCAL_ADMIN.
#pragma once

#include "xdr_core.h"

// Handle a full "@SYS,..." line (caller has already verified XDR_PERM_LOCAL_ADMIN).
void xdr_sys_handle_line(const char *line, xdr_ext_tx_fn tx, void *tx_ctx);
