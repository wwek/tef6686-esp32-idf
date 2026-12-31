#include "stm32_usb_cdc.h"
#include "stm32_platform.h"
#include "../Config.h"
#include <Arduino.h>
#include <stm32f0xx.h>
#include <tusb.h>

#define CDC_RING_MASK 0x7FU
#define CDC_RING_SIZE 128U

static volatile uint8_t s_rx_buf[CDC_RING_SIZE];
static volatile uint8_t s_rx_head = 0;
static volatile uint8_t s_rx_tail = 0;

static volatile uint8_t s_tx_buf[CDC_RING_SIZE];
static volatile uint8_t s_tx_head = 0;
static volatile uint8_t s_tx_tail = 0;

uint8_t usb_cdc_rx_available(void)
{
    return (uint8_t)((s_rx_head - s_rx_tail) & CDC_RING_MASK);
}

uint8_t usb_cdc_rx_read(void)
{
    if (s_rx_head == s_rx_tail) {
        return 0;
    }
    uint8_t v = s_rx_buf[s_rx_tail];
    s_rx_tail = (uint8_t)((s_rx_tail + 1U) & CDC_RING_MASK);
    return v;
}

void usb_cdc_rx_flush(void)
{
    s_rx_tail = s_rx_head;
}

uint8_t usb_cdc_tx_available(void)
{
    return (uint8_t)((s_tx_head - s_tx_tail) & CDC_RING_MASK);
}

uint8_t usb_cdc_tx_pop(void)
{
    if (s_tx_head == s_tx_tail) {
        return 0;
    }
    uint8_t v = s_tx_buf[s_tx_tail];
    s_tx_tail = (uint8_t)((s_tx_tail + 1U) & CDC_RING_MASK);
    return v;
}

void usb_cdc_putc(char c)
{
    uint8_t next = (uint8_t)((s_tx_head + 1U) & CDC_RING_MASK);
    /* Spin briefly if ring is full and USB is mounted; drop if host is absent. */
    if (next == s_tx_tail && tud_mounted()) {
        uint32_t start = millis();
        while (next == s_tx_tail && (uint32_t)(millis() - start) < 10U) {
            SCB->ICSR = SCB_ICSR_PENDSVSET_Msk;
        }
    }
    if (next != s_tx_tail) {
        s_tx_buf[s_tx_head] = (uint8_t)c;
        s_tx_head = next;
    }
    SCB->ICSR = SCB_ICSR_PENDSVSET_Msk;
}

void usb_cdc_puts(const char *s)
{
    while (*s) {
        usb_cdc_putc(*s++);
    }
}

void usb_cdc_put_u32(uint32_t v)
{
    char tmp[11];
    uint8_t n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10UL));
        v /= 10UL;
    } while (v != 0UL);
    while (n > 0U) {
        usb_cdc_putc(tmp[--n]);
    }
}

void usb_cdc_put_i32(int32_t v)
{
    if (v < 0) {
        usb_cdc_putc('-');
        usb_cdc_put_u32((uint32_t)(-(v + 1)) + 1UL);
    } else {
        usb_cdc_put_u32((uint32_t)v);
    }
}

static char hex_nibble(uint8_t n)
{
    n &= 0x0FU;
    return (char)((n < 10U) ? ('0' + n) : ('A' + (n - 10U)));
}

void usb_cdc_put_hex8(uint8_t v)
{
    usb_cdc_putc(hex_nibble((uint8_t)(v >> 4U)));
    usb_cdc_putc(hex_nibble(v));
}

void usb_cdc_put_hex16(uint16_t v)
{
    usb_cdc_put_hex8((uint8_t)(v >> 8U));
    usb_cdc_put_hex8((uint8_t)v);
}

void usb_cdc_put_decimal(int16_t v, uint8_t precision)
{
    int16_t mult = 1;
    for (uint8_t i = 0; i < precision; i++) {
        mult = (int16_t)(mult * 10);
    }
    int16_t integer = (int16_t)(v / mult);
    int16_t frac = (int16_t)(v % mult);
    if (frac < 0) {
        frac = (int16_t)(-frac);
        if (integer == 0) {
            usb_cdc_putc('-');
        }
    }
    usb_cdc_put_i32(integer);
    if (frac != 0) {
        usb_cdc_putc('.');
        uint8_t lead = precision;
        int16_t tmp = frac;
        while (lead > 0U && tmp != 0) {
            lead--;
            tmp = (int16_t)(tmp / 10);
        }
        while (lead-- > 0U) {
            usb_cdc_putc('0');
        }
        while ((frac % 10) == 0) {
            frac = (int16_t)(frac / 10);
        }
        usb_cdc_put_u32((uint32_t)frac);
    }
}

extern "C" void tud_cdc_rx_cb(uint8_t itf)
{
    uint8_t b;
    while (tud_cdc_n_available(itf)) {
        if (tud_cdc_n_read(itf, &b, 1)) {
            uint8_t next = (uint8_t)((s_rx_head + 1U) & CDC_RING_MASK);
            if (next != s_rx_tail) {
                s_rx_buf[s_rx_head] = b;
                s_rx_head = next;
            }
        }
    }
}

/* Preserve FM-DX-Tuner DTR/RTS 5-toggle DFU bootloader entry trigger. */
extern "C" void tud_cdc_line_state_cb(uint8_t itf, bool dtr, bool rts)
{
    (void)itf;
    static uint32_t timer = 0;
    static uint8_t state = 0;

    if (state == 0U) {
        if (dtr && !rts) {
            state = 1U;
            timer = millis();
        }
        return;
    }

    if ((uint32_t)(millis() - timer) > 500UL || ((dtr ^ rts) == 0)) {
        state = 0U;
        return;
    }

    if ((dtr && !rts && (state % 2U) == 0U) ||
        (!dtr && rts && (state % 2U) == 1U)) {
        state++;
    }

    if (state >= 5U) {
        stm32_enter_bootloader();
    }
}
