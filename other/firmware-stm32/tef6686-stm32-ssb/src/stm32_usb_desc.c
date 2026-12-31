/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  TEF6686 Headless STM32F072C8T6 Firmware (PE5PVB v3.0.0 SSB/IQ DSP)
 *  Derived from FM-DX Tuner (Copyright (C) 2024-2025 Konrad Kosmatka).
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#include <stdbool.h>
#include <string.h>
#include "../Config.h"
#include "stm32_platform.h"
#include <tusb.h>

enum {
    ITF_NUM_AUDIO_CONTROL = 0,
    ITF_NUM_AUDIO_STREAMING,
    ITF_NUM_CDC,
    ITF_NUM_CDC_DATA,
    ITF_NUM_COUNT
};

enum {
    EP_NUM_CDC_OUT   = 0x04,
    EP_NUM_AUDIO_IN  = 0x81,
    EP_NUM_CDC_NOTIF = 0x83,
    EP_NUM_CDC_IN    = 0x84
};

enum {
    STR_IDX_LANGID = 0,
    STR_IDX_MANUFACTURER,
    STR_IDX_PRODUCT,
    STR_IDX_SERIAL_NUMBER,
    STR_IDX_NAME_CDC,
    STR_IDX_NAME_AUDIO,
    STR_IDX_COUNT
};

static const char *const s_strings[] = {
    "\x09\x04",
    "TEF-Headless",
#if TEF_CHIP_V205
    "TEF6686 STM32 SSB V205",
#else
    "TEF6686 STM32 SSB V102",
#endif
    NULL,
    "TEF6686 Control",
    "TEF6686 Audio",
};

#define CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + \
                          CFG_TUD_AUDIO * TEF_AUDIO_DESC_LEN + \
                          CFG_TUD_CDC * TUD_CDC_DESC_LEN)

#define BCD_CONVERT(x) (((x) / 10 * 16) + ((x) % 10))
#define BCD_VERSION    ((BCD_CONVERT(TEF_FW_VERSION_MAJOR) << 8) | BCD_CONVERT(TEF_FW_VERSION_MINOR))

uint8_t const *tud_descriptor_device_cb(void)
{
    static const tusb_desc_device_t device = {
        .bLength            = sizeof(tusb_desc_device_t),
        .bDescriptorType    = TUSB_DESC_DEVICE,
        .bcdUSB             = 0x0200,
        .bDeviceClass       = TUSB_CLASS_MISC,
        .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
        .bDeviceProtocol    = MISC_PROTOCOL_IAD,
        .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
        .idVendor           = 0x1209,
        .idProduct          = 0x6687,
        .bcdDevice          = BCD_VERSION,
        .iManufacturer      = STR_IDX_MANUFACTURER,
        .iProduct           = STR_IDX_PRODUCT,
        .iSerialNumber      = STR_IDX_SERIAL_NUMBER,
        .bNumConfigurations = 0x01
    };
    return (uint8_t const *)&device;
}

uint8_t const *tud_descriptor_configuration_cb(uint8_t index)
{
    (void)index;
    static const uint8_t config[] = {
        TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_COUNT, 0, CONFIG_TOTAL_LEN, 0x00, 500),
        TEF_AUDIO_DESCRIPTOR(ITF_NUM_AUDIO_CONTROL,
                             STR_IDX_NAME_AUDIO,
                             CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_TX,
                             CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_TX * 8,
                             EP_NUM_AUDIO_IN,
                             CFG_TUD_AUDIO_EP_SZ_IN),
        TUD_CDC_DESCRIPTOR(ITF_NUM_CDC,
                           STR_IDX_NAME_CDC,
                           EP_NUM_CDC_NOTIF, 8,
                           EP_NUM_CDC_OUT,
                           EP_NUM_CDC_IN, 64)
    };
    return config;
}

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
    (void)langid;
    static uint16_t buf[33];
    size_t len;

    if (index >= STR_IDX_COUNT) {
        return NULL;
    }

    if (index == STR_IDX_LANGID) {
        buf[1] = 0x0409;
        len = 1;
    } else if (index == STR_IDX_SERIAL_NUMBER) {
        len = stm32_read_serial_number(buf + 1);
    } else {
        const char *str = s_strings[index];
        len = strlen(str);
        if (len > 32U) {
            len = 32U;
        }
        for (size_t i = 0; i < len; i++) {
            buf[1 + i] = (uint8_t)str[i];
        }
    }

    buf[0] = (uint16_t)((TUSB_DESC_STRING << 8U) | (2U * (len + 1U)));
    return buf;
}
