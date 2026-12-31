// Unified Board Support Package (BSP) abstraction.
// Exposes board identity, feature gates, and hardware pin assignments derived
// from the selected BOARD=<id> Kconfig profile.
#pragma once

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

#include <stdbool.h>
#include <stdint.h>

// ---- Board identity --------------------------------------------------------

#if defined(CONFIG_TEF_BOARD_DP666)
#define BOARD_ID_STR            "dp666"
#define BOARD_DISPLAY_NAME      "Deepelec DP-666"
#define BOARD_MCU_NAME          "ESP32"
#elif defined(CONFIG_TEF_BOARD_PE5PVB_ESP32_ILI9341)
#define BOARD_ID_STR            "pe5pvb_esp32_ili9341"
#define BOARD_DISPLAY_NAME      "PE5PVB ESP32 ILI9341"
#define BOARD_MCU_NAME          "ESP32"
#elif defined(CONFIG_TEF_BOARD_ATTAKY)
#define BOARD_ID_STR            "attaky"
#define BOARD_DISPLAY_NAME      "Attaky ESP32-S3"
#define BOARD_MCU_NAME          "ESP32-S3"
#elif defined(CONFIG_TEF_BOARD_DISPLAY_ESP32S3)
#define BOARD_ID_STR            "display_esp32s3"
#define BOARD_DISPLAY_NAME      "Display ESP32-S3"
#define BOARD_MCU_NAME          "ESP32-S3"
#else
#define BOARD_ID_STR            "headless_esp32s3"
#define BOARD_DISPLAY_NAME      "Headless ESP32-S3"
#define BOARD_MCU_NAME          "ESP32-S3"
#endif

// ---- Capability gates ------------------------------------------------------

#if defined(CONFIG_TEF_UI_ENABLED) && CONFIG_TEF_UI_ENABLED
#define BOARD_HAS_UI            1
#else
#define BOARD_HAS_UI            0
#endif

#if defined(CONFIG_SOC_USB_OTG_SUPPORTED) && CONFIG_SOC_USB_OTG_SUPPORTED \
    && !defined(CONFIG_TEF_BOARD_PE5PVB_ESP32_ILI9341) \
    && !defined(CONFIG_TEF_BOARD_DP666) \
    && !defined(CONFIG_TEF_BOARD_ATTAKY)
#define BOARD_HAS_USB_OTG       1
#else
#define BOARD_HAS_USB_OTG       0
#endif

#if defined(CONFIG_TEF_BOARD_PE5PVB_ESP32_ILI9341) || defined(CONFIG_TEF_BOARD_DP666) \
    || defined(CONFIG_TEF_BOARD_ATTAKY)
#define BOARD_HAS_I2S_AUDIO     0
#else
#define BOARD_HAS_I2S_AUDIO     1
#endif

#if defined(CONFIG_TEF_HAS_TOUCH) && CONFIG_TEF_HAS_TOUCH
#define BOARD_HAS_TOUCH         1
#else
#define BOARD_HAS_TOUCH         0
#endif

#if defined(CONFIG_BT_ENABLED) && CONFIG_BT_ENABLED
#define BOARD_HAS_BLE           1
#else
#define BOARD_HAS_BLE           0
#endif

#if defined(CONFIG_TEF_RTC_AUTODETECT) && CONFIG_TEF_RTC_AUTODETECT
#define BOARD_HAS_RTC_AUTODETECT 1
#else
#define BOARD_HAS_RTC_AUTODETECT 0
#endif

// ---- Display / Input / Power pin mapping (active when BOARD_HAS_UI == 1) ---

#define BOARD_UI_LCD_WIDTH      320
#define BOARD_UI_LCD_HEIGHT     240

#ifndef CONFIG_TEF_UI_SPI_HOST
#define CONFIG_TEF_UI_SPI_HOST          2
#endif
#ifndef CONFIG_TEF_UI_TFT_MOSI_PIN
#define CONFIG_TEF_UI_TFT_MOSI_PIN      23
#endif
#ifndef CONFIG_TEF_UI_TFT_SCLK_PIN
#define CONFIG_TEF_UI_TFT_SCLK_PIN      18
#endif
#ifndef CONFIG_TEF_UI_TFT_CS_PIN
#define CONFIG_TEF_UI_TFT_CS_PIN        5
#endif
#ifndef CONFIG_TEF_UI_TFT_DC_PIN
#define CONFIG_TEF_UI_TFT_DC_PIN        17
#endif
#ifndef CONFIG_TEF_UI_TFT_RST_PIN
#define CONFIG_TEF_UI_TFT_RST_PIN       16
#endif
#ifndef CONFIG_TEF_UI_TFT_BL_PIN
#define CONFIG_TEF_UI_TFT_BL_PIN        2
#endif
#ifndef CONFIG_TEF_UI_TFT_SPI_MHZ
#define CONFIG_TEF_UI_TFT_SPI_MHZ       20
#endif
#ifndef CONFIG_TEF_UI_DEFAULT_ROTATION
#define CONFIG_TEF_UI_DEFAULT_ROTATION  0
#endif
#ifndef CONFIG_TEF_UI_MUTE_PIN
#define CONFIG_TEF_UI_MUTE_PIN          19
#endif
#ifndef CONFIG_TEF_UI_ROT_A_PIN
#define CONFIG_TEF_UI_ROT_A_PIN         34
#endif
#ifndef CONFIG_TEF_UI_ROT_B_PIN
#define CONFIG_TEF_UI_ROT_B_PIN         36
#endif
#ifndef CONFIG_TEF_UI_ROT_SW_PIN
#define CONFIG_TEF_UI_ROT_SW_PIN        39
#endif
#ifndef CONFIG_TEF_UI_BTN_BAND_PIN
#define CONFIG_TEF_UI_BTN_BAND_PIN      4
#endif
#ifndef CONFIG_TEF_UI_BTN_BW_PIN
#define CONFIG_TEF_UI_BTN_BW_PIN        25
#endif
#ifndef CONFIG_TEF_UI_BTN_MODE_PIN
#define CONFIG_TEF_UI_BTN_MODE_PIN      26
#endif
#ifndef CONFIG_TEF_UI_BTN_MENU_PIN
#define CONFIG_TEF_UI_BTN_MENU_PIN      -1
#endif
#ifndef CONFIG_TEF_UI_BTN_VOL_DOWN_PIN
#define CONFIG_TEF_UI_BTN_VOL_DOWN_PIN  -1
#endif
#ifndef CONFIG_TEF_UI_BTN_VOL_UP_PIN
#define CONFIG_TEF_UI_BTN_VOL_UP_PIN    -1
#endif
#ifndef CONFIG_TEF_UI_BAT_ADC_PIN
#define CONFIG_TEF_UI_BAT_ADC_PIN       13
#endif
#ifndef CONFIG_TEF_UI_EXT_IRQ_PIN
#define CONFIG_TEF_UI_EXT_IRQ_PIN       -1
#endif

#if defined(CONFIG_TEF_UI_TFT_INVERT) && CONFIG_TEF_UI_TFT_INVERT
#define BOARD_UI_TFT_INVERT             1
#else
#define BOARD_UI_TFT_INVERT             0
#endif

#if defined(CONFIG_TEF_UI_ROTARY_INVERT) && CONFIG_TEF_UI_ROTARY_INVERT
#define BOARD_UI_ROTARY_INVERT          1
#else
#define BOARD_UI_ROTARY_INVERT          0
#endif

#define BOARD_UI_SPI_HOST           CONFIG_TEF_UI_SPI_HOST
#define BOARD_UI_TFT_MOSI_PIN       CONFIG_TEF_UI_TFT_MOSI_PIN
#define BOARD_UI_TFT_SCLK_PIN       CONFIG_TEF_UI_TFT_SCLK_PIN
#define BOARD_UI_TFT_CS_PIN         CONFIG_TEF_UI_TFT_CS_PIN
#define BOARD_UI_TFT_DC_PIN         CONFIG_TEF_UI_TFT_DC_PIN
#define BOARD_UI_TFT_RST_PIN        CONFIG_TEF_UI_TFT_RST_PIN
#define BOARD_UI_TFT_BL_PIN         CONFIG_TEF_UI_TFT_BL_PIN
#define BOARD_UI_TFT_SPI_HZ         ((uint32_t)CONFIG_TEF_UI_TFT_SPI_MHZ * 1000000U)
#define BOARD_UI_DEFAULT_ROTATION   CONFIG_TEF_UI_DEFAULT_ROTATION
#define BOARD_UI_MUTE_PIN           CONFIG_TEF_UI_MUTE_PIN
#define BOARD_UI_ROT_A_PIN          CONFIG_TEF_UI_ROT_A_PIN
#define BOARD_UI_ROT_B_PIN          CONFIG_TEF_UI_ROT_B_PIN
#define BOARD_UI_ROT_SW_PIN         CONFIG_TEF_UI_ROT_SW_PIN
#define BOARD_UI_BTN_BAND_PIN       CONFIG_TEF_UI_BTN_BAND_PIN
#define BOARD_UI_BTN_BW_PIN         CONFIG_TEF_UI_BTN_BW_PIN
#define BOARD_UI_BTN_MODE_PIN       CONFIG_TEF_UI_BTN_MODE_PIN
#define BOARD_UI_BTN_MENU_PIN       CONFIG_TEF_UI_BTN_MENU_PIN
#define BOARD_UI_BTN_VOL_DOWN_PIN   CONFIG_TEF_UI_BTN_VOL_DOWN_PIN
#define BOARD_UI_BTN_VOL_UP_PIN     CONFIG_TEF_UI_BTN_VOL_UP_PIN
#define BOARD_UI_BAT_ADC_PIN        CONFIG_TEF_UI_BAT_ADC_PIN
#define BOARD_UI_EXT_IRQ_PIN        CONFIG_TEF_UI_EXT_IRQ_PIN

// Half-divider resistor ratio (2x) and Li-Ion thresholds matching PE5PVB/DP-666 reference hardware.
#define BOARD_UI_BAT_DIVIDER_NUM    2U
#define BOARD_UI_BAT_DIVIDER_DEN    1U
#define BOARD_UI_BAT_EMPTY_MV       3000U
#define BOARD_UI_BAT_FULL_MV        4200U

typedef struct {
    const char *id;
    const char *name;
    const char *mcu;
    bool has_usb_otg;
    bool has_i2s_audio;
    bool has_ui;
    bool has_ble;
    bool has_rtc_autodetect;
} board_bsp_info_t;

static inline board_bsp_info_t board_bsp_get_info(void)
{
    board_bsp_info_t info = {
        .id = BOARD_ID_STR,
        .name = BOARD_DISPLAY_NAME,
        .mcu = BOARD_MCU_NAME,
        .has_usb_otg = (BOARD_HAS_USB_OTG != 0),
        .has_i2s_audio = (BOARD_HAS_I2S_AUDIO != 0),
        .has_ui = (BOARD_HAS_UI != 0),
        .has_ble = (BOARD_HAS_BLE != 0),
        .has_rtc_autodetect = (BOARD_HAS_RTC_AUTODETECT != 0),
    };
    return info;
}
