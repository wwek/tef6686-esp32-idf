/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  TEF6686 Headless STM32F072C8T6 Firmware (PE5PVB v3.0.0 SSB/IQ DSP)
 *  Derived from FM-DX Tuner (Copyright (C) 2024-2025 Konrad Kosmatka).
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#ifndef TEF_STM32_USB_CDC_H
#define TEF_STM32_USB_CDC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Minimal non-virtual USB CDC byte/text I/O replacing Arduino Stream/Print. */
uint8_t usb_cdc_rx_available(void);
uint8_t usb_cdc_rx_read(void);
void usb_cdc_rx_flush(void);
void usb_cdc_rx_pump(void);

uint16_t usb_cdc_tx_available(void);
bool usb_cdc_tx_drain(void);

void usb_cdc_putc(char c);
void usb_cdc_puts(const char *s);
void usb_cdc_put_u32(uint32_t v);
void usb_cdc_put_i32(int32_t v);
void usb_cdc_put_hex8(uint8_t v);
void usb_cdc_put_hex16(uint16_t v);
void usb_cdc_put_decimal(int16_t v, uint8_t precision);

#ifdef __cplusplus
}
#endif

#endif /* TEF_STM32_USB_CDC_H */
