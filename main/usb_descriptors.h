#pragma once

#include "audio_profile.h"
#include "usb_audio_desc.h"
#include <stdint.h>

// USB VID/PID for the USB device
#define USBD_VID 0x303A  // Espressif
#define USBD_PID 0x80AF  // Custom PID for TEF headless tuner
#define USBD_VER 0x0101  // Device version 1.1

#define USB_COMPOSITE_AUDIO_ENABLED 1

#if AUDIO_PROFILE_BITS_PER_SAMPLE == 24
#define USB_AUDIO_BYTES_PER_SAMPLE 3
#define USB_AUDIO_BITS_PER_SAMPLE 24
#elif AUDIO_PROFILE_BITS_PER_SAMPLE == 32
#define USB_AUDIO_BYTES_PER_SAMPLE 4
#define USB_AUDIO_BITS_PER_SAMPLE 32
#else
#define USB_AUDIO_BYTES_PER_SAMPLE 2
#define USB_AUDIO_BITS_PER_SAMPLE 16
#endif

// Endpoint assignments
#define CDC_NOTIF_EP 0x81
#define CDC_OUT_EP 0x02
#define CDC_IN_EP 0x82
#define AUDIO_IN_EP 0x83

// Interface numbering when audio is enabled: CDC control (0), CDC data (1),
// Audio control (2), Audio streaming (3)
#define ITF_NUM_CDC 0
#define ITF_NUM_CDC_DATA 1
#define ITF_NUM_AUDIO_CTL 2
#define ITF_NUM_AUDIO_STR 3
#define ITF_NUM_TOTAL 4

// Get the active configuration descriptor (CDC only or CDC + UAC2).
const uint8_t *usb_composite_get_config_desc(uint16_t *len);
uint16_t usb_composite_get_config_desc_len(void);
