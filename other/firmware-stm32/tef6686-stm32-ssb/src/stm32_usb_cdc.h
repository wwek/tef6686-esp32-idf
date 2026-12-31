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

uint8_t usb_cdc_tx_available(void);
uint8_t usb_cdc_tx_pop(void);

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
