// display_esp32s3 hardware pin reference (ESP32-S3 N16R8: 16MB Flash + 8MB Octal PSRAM).
// Status: Experimental / Build-verified, pending physical hardware verification.
//
// Strict ESP32-S3 N16R8 exclusion zones respected:
//   - GPIO 26..37 : Octal Flash / Octal PSRAM (never touch)
//   - GPIO 43..44 : UART0 TXD / RXD console & flashing
//   - GPIO 0, 45, 46 : Boot / VDD_SPI / ROM log strapping pins (avoided)
//   - GPIO 48     : Onboard RGB LED on DevKitC-1 v1.1 (avoided)
#pragma once

// ---- I2S digital audio (100% compatible with headless_esp32s3) -------------
#define DISPLAY_S3_I2S_WS_PIN           4
#define DISPLAY_S3_I2S_BCLK_PIN         5
#define DISPLAY_S3_I2S_DATA_PIN         6
#define DISPLAY_S3_I2S_MCLK_PIN         7   // Used in external I2S ADC mode (PCM1808)

// ---- Shared I2C bus (TEF6686 + optional external RTC / PCA9555) ------------
#define DISPLAY_S3_I2C_SDA_PIN          8
#define DISPLAY_S3_I2C_SCL_PIN          9
#define DISPLAY_S3_RTC_PCF8563_ADDR     0x51
#define DISPLAY_S3_RTC_DS3231_ADDR      0x68
#define DISPLAY_S3_RTC_RX8010_ADDR      0x32
#define DISPLAY_S3_PCA9555_OPT_ADDR     0x20

// ---- Native USB-C OTG (composite CDC + UAC audio) --------------------------
#define DISPLAY_S3_USB_DM_PIN           19
#define DISPLAY_S3_USB_DP_PIN           20

// ---- 320x240 SPI TFT (SPI2_HOST / FSPI; ST7789 default or ILI9341) ---------
#define DISPLAY_S3_TFT_CS_PIN           10  // FSPICS0
#define DISPLAY_S3_TFT_MOSI_PIN         11  // FSPID
#define DISPLAY_S3_TFT_SCLK_PIN         12  // FSPICLK
#define DISPLAY_S3_TFT_DC_PIN           13
#define DISPLAY_S3_TFT_RST_PIN          14
#define DISPLAY_S3_TFT_BL_PIN           21  // LEDC PWM (5 kHz, 10-bit)

// ---- EC11 quadrature rotary encoder + push switch --------------------------
// Note: GPIO 15/16 are XTAL_32K pins; safe on standard N16R8 boards without 32kHz XTAL.
#define DISPLAY_S3_ROT_A_PIN            15
#define DISPLAY_S3_ROT_B_PIN            16
#define DISPLAY_S3_ROT_SW_PIN           17

// ---- Physical tactile buttons (active-low, internal pull-up) ---------------
// Note: GPIO 38 may drive the onboard RGB LED on older DevKitC-1 v1.0 boards.
// Note: GPIO 39..42 are external JTAG pins (MTCK/MTDO/MTDI/MTMS); safe as normal
//       GPIO when using native USB/UART0, but conflict if an external JTAG probe is attached.
#define DISPLAY_S3_BTN_BAND_PIN         1
#define DISPLAY_S3_BTN_MODE_PIN         2
#define DISPLAY_S3_BTN_BW_PIN           38
#define DISPLAY_S3_BTN_MENU_PIN         39  // MENU (Main view) / BACK (sub-views)
#define DISPLAY_S3_BTN_VOL_DOWN_PIN     40
#define DISPLAY_S3_BTN_VOL_UP_PIN       41

// ---- Audio amplifier mute / standby control --------------------------------
// High = active / unmuted, Low = muted / standby. Add a 10 kOhm pull-down on
// the amplifier mute line to prevent power-on pop during reset.
#define DISPLAY_S3_MUTE_CTRL_PIN        42
