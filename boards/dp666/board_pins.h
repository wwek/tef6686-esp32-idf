// Deepelec DP-666 hardware pin reference.
// Verified against upstream PE5PVB/TEF6686_ESP32:
//   - src/pins.h (non-ATTAKY ESP32 reference layout)
//   - TFT_eSPI_DynamicSpeed User_Setup.h (ILI9341 SPI + XPT2046 touch)
//   - TEF6686_ESP32.ino lines 964-977, 5696-5700, 6480-6583 (PCA9555 @ 0x20,
//     DEEPELEC_DP_66X defaults: rotarymode=1, invertdisplay=0->INVON, displayflip=1)
#pragma once

// TEF6686 & PCA9555 shared I2C bus (400 kHz)
#define DP666_I2C_SDA_PIN           21
#define DP666_I2C_SCL_PIN           22
#define DP666_PCA9555_I2C_ADDR      0x20
#define DP666_PCA9555_REG_INPUT0    0x00
#define DP666_PCA9555_REG_CONFIG0   0x06
#define DP666_PCA9555_INT_PIN       14  // EXT_IRQ (active-low, internal pull-up)

// ILI9341 320x240 SPI TFT (VSPI / SPI3_HOST)
#define DP666_TFT_MOSI_PIN          23
#define DP666_TFT_SCLK_PIN          18
#define DP666_TFT_CS_PIN            5
#define DP666_TFT_DC_PIN            17
#define DP666_TFT_RST_PIN           16
#define DP666_TFT_BL_PIN            2   // CONTRASTPIN (LEDC PWM; boot strapping pin)

// Rotary encoder & side/front GPIO buttons
#define DP666_ROT_A_PIN             34  // Input-only (external pull-up)
#define DP666_ROT_B_PIN             36  // Input-only (external pull-up)
#define DP666_ROT_SW_PIN            39  // Input-only (external pull-up)
#define DP666_BTN_BAND_PIN          4
#define DP666_BTN_BW_PIN            25
#define DP666_BTN_MODE_PIN          26

// Audio amp mute/standby & battery voltage divider
#define DP666_MUTE_PIN              19  // STANDBYLED (High = active, Low = muted)
#define DP666_BAT_ADC_PIN           13  // 1:1 divider (ESP32 ADC2: unavailable while Wi-Fi TX active)

// Optional external RTC auto-detection on shared I2C bus (SDA=21, SCL=22):
//   - Auto-probed at boot in order: PCF8563/BM8563 (0x51) -> DS3231 (0x68) -> RX8010SJ (0x32)
//   - Gracefully degrades to None when unpopulated
#define DP666_RTC_PCF8563_I2C_ADDR  0x51
#define DP666_RTC_DS3231_I2C_ADDR   0x68
#define DP666_RTC_RX8010_I2C_ADDR   0x32

// Secondary peripherals documented from upstream reference, not yet enabled:
//   - XPT2046 resistive touch controller on VSPI: TOUCH_CS=32, TOUCH_IRQ=33
#define DP666_TOUCH_CS_PIN          32
#define DP666_TOUCH_IRQ_PIN         33
