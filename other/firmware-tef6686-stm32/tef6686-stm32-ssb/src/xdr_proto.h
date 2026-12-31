/*  SPDX-License-Identifier: GPL-3.0-or-later
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#ifndef TEF_STM32_XDR_PROTO_H
#define TEF_STM32_XDR_PROTO_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void xdr_proto_init(void);
void xdr_proto_await_startup(void);
bool xdr_proto_is_running(void);
void xdr_proto_hello(void);
void xdr_proto_loop(void);

#ifdef __cplusplus
}
#endif

#endif /* TEF_STM32_XDR_PROTO_H */
