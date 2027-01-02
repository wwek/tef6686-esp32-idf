/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  TEF6686 Headless STM32F072C8T6 Firmware (PE5PVB v3.0.0 SSB/IQ DSP)
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#ifndef TEF_STM32_CONFIG_H
#define TEF_STM32_CONFIG_H

/* -----------------------------------------------------------------------
 * Target chip patch selection:
 *   TEF_PATCH_AUTO = 1 (default): compile both V205 and V102 raw payloads +
 *                                 overlays into one 64 KB image and auto-detect
 *                                 hardware via Get_Identification at boot.
 *   TEF_CHIP_V205  = 1 (only)   : single-chip V205 (F8605) build
 *                                 SSB/CW/SAM/NFM + AIR + LOWIF12 + Stereo IQ
 *   TEF_CHIP_V102  = 1 (only)   : single-chip V102 (F8602) build
 *                                 SSB/CW/SAM/NFM + AIR + LOWIF12
 * ----------------------------------------------------------------------- */
#if !defined(TEF_PATCH_AUTO) && !defined(TEF_CHIP_V205) && !defined(TEF_CHIP_V102)
#define TEF_PATCH_AUTO 1
#endif

#if defined(TEF_PATCH_AUTO) && (TEF_PATCH_AUTO)
#undef TEF_CHIP_V205
#undef TEF_CHIP_V102
#define TEF_CHIP_V205 1
#define TEF_CHIP_V102 1
#else
#ifndef TEF_CHIP_V205
#define TEF_CHIP_V205 0
#endif
#ifndef TEF_CHIP_V102
#define TEF_CHIP_V102 0
#endif
#ifndef TEF_PATCH_AUTO
#if (TEF_CHIP_V205 && TEF_CHIP_V102)
#define TEF_PATCH_AUTO 1
#else
#define TEF_PATCH_AUTO 0
#endif
#endif
#endif

#if (TEF_CHIP_V205 + TEF_CHIP_V102) < 1
#error "Enable at least one of TEF_CHIP_V205 or TEF_CHIP_V102 (or set TEF_PATCH_AUTO=1)"
#endif

#if TEF_PATCH_AUTO
#define TEF_CHIP_VERSION 0U /* Runtime auto-detected (102 or 205) */
#elif TEF_CHIP_V205
#define TEF_CHIP_VERSION 205U
#else
#define TEF_CHIP_VERSION 102U
#endif

/* -----------------------------------------------------------------------
 * Feature profile switches (overridable via compiler -D flags)
 * ----------------------------------------------------------------------- */
/* Enable IQ over soundcard (LOWIF12 on V102/V205; +Stereo/Zero-IF on V205) */
#ifndef TEF_ENABLE_IQ
#define TEF_ENABLE_IQ 1
#endif

/* Enable Airband AM/NFM/SSB patch layers */
#ifndef TEF_ENABLE_AIR
#define TEF_ENABLE_AIR 1
#endif

/* Enable custom 14-step AM IF filters (required for 12/17 kHz IQ bandwidth) */
#ifndef TEF_ENABLE_AM_FILTERS
#define TEF_ENABLE_AM_FILTERS 1
#endif

/* Enable fixed-point SAM carrier lock loop */
#ifndef TEF_ENABLE_SAM_FOLLOW
#define TEF_ENABLE_SAM_FOLLOW 1
#endif

/* Enable @DIAG diagnostic snapshot command */
#ifndef TEF_ENABLE_DIAG
#define TEF_ENABLE_DIAG 1
#endif

/* Slim profile disables optional diag/air while keeping CDC+UAC2+SSB+IQ */
#ifndef TEF_SLIM_BUILD
#define TEF_SLIM_BUILD 0
#endif

#if TEF_SLIM_BUILD
#undef TEF_ENABLE_DIAG
#define TEF_ENABLE_DIAG 0
#undef TEF_ENABLE_AIR
#define TEF_ENABLE_AIR 0
#endif

/* -----------------------------------------------------------------------
 * Board selection (one board per build, DIY C8T6 is the default)
 *   TEF_BOARD_DIY_C8T6 : STM32F072C8T6 perfboard, PB6/PB7 I2C 100 kHz,
 *                        9.216 MHz crystal, single-SMA Z0..Z3 placeholder.
 *   TEF_BOARD_FMDX     : FMDX headless (F072CB, 128 KB Flash), PB8/PB9
 *                        I2C 400 kHz, 55.46667 MHz crystal, PA15/PA8 LEDs,
 *                        PB6 antenna switch (F2972NEGK, RF1=Z0 RF2=Z1).
 *                        One image covers both the single-antenna Lite board
 *                        (PB6 NC, default LOW is harmless) and dual-antenna
 *                        standard board; override TEF_ANTENNA_COUNT=1 to
 *                        disable Z1 switching on single-antenna builds.
 * ----------------------------------------------------------------------- */
#if defined(TEF_BOARD_FMDX) && TEF_BOARD_FMDX
#define TEF_BOARD_DIY_C8T6 0
#define TEF_BOARD_FMDX 1
#define TEF_BOARD_NAME "fmdx"
#else
#define TEF_BOARD_DIY_C8T6 1
#define TEF_BOARD_FMDX 0
#define TEF_BOARD_NAME "diy-c8t6"
#endif

/* FMDX antenna switch count (F2972NEGK RF1/RF2 via PB6); 1 disables Z1. */
#ifndef TEF_ANTENNA_COUNT
#if TEF_BOARD_FMDX
#define TEF_ANTENNA_COUNT 2
#else
#define TEF_ANTENNA_COUNT 4
#endif
#endif
#if TEF_BOARD_FMDX && (TEF_ANTENNA_COUNT < 1 || TEF_ANTENNA_COUNT > 2)
#error "FMDX supports TEF_ANTENNA_COUNT 1 or 2"
#endif

/* FMDX status LEDs: PA15 blue power (always on), PA8 red command pulse. */
#if TEF_BOARD_FMDX
#define TEF_BOARD_HAS_LEDS 1
#define TEF_LED_POWER_PIN 15U
#define TEF_LED_COMMAND_PIN 8U
#else
#define TEF_BOARD_HAS_LEDS 0
#endif

/* -----------------------------------------------------------------------
 * Hardware configuration
 *   I2C1 : PB6/PB7 (DIY, AF1, AFR[0]) or PB8/PB9 (FMDX, AF1, AFR[1])
 *   I2S1 : PA4 (WS), PA5 (BCLK), PA7 (SDATA), AF0, STM32 Slave RX
 *   USB  : PA11 (D-), PA12 (D+)
 * ----------------------------------------------------------------------- */
#if defined(TEF_I2C_PINS_PB8_PB9) || defined(TEF_I2C_PINS_PB6_PB7)
#if defined(TEF_I2C_PINS_PB8_PB9) && TEF_I2C_PINS_PB8_PB9
#define TEF_I2C_USE_PB8_PB9 1
#else
#define TEF_I2C_USE_PB8_PB9 0
#endif
#else
#define TEF_I2C_USE_PB8_PB9 TEF_BOARD_FMDX
#endif

#if TEF_I2C_USE_PB8_PB9
#define TEF_I2C_PINS_PB6_PB7 0
#define TEF_I2C_PINS_PB8_PB9 1
#define TEF_I2C_SCL_PIN 8U
#define TEF_I2C_SDA_PIN 9U
#define TEF_I2C_PINS_NAME "PB8/PB9"
#else
#define TEF_I2C_PINS_PB6_PB7 1
#define TEF_I2C_PINS_PB8_PB9 0
#define TEF_I2C_SCL_PIN 6U
#define TEF_I2C_SDA_PIN 7U
#define TEF_I2C_PINS_NAME "PB6/PB7"
#endif

/* Default to 100 kHz for perfboard/jumper-wire reliability (matches verified
 * DIY hardware baseline); FMDX PCBs use 400 kHz. */
#ifndef TEF_I2C_CLOCK_HZ
#if TEF_BOARD_FMDX
#define TEF_I2C_CLOCK_HZ 400000UL
#else
#define TEF_I2C_CLOCK_HZ 100000UL
#endif
#endif

/* TEF6686 reference crystal in Hz (4000000, 9216000, 12000000, 55466670) */
#ifndef TEF_REF_CLOCK_HZ
#if TEF_BOARD_FMDX
#define TEF_REF_CLOCK_HZ 55466670UL
#else
#define TEF_REF_CLOCK_HZ 9216000UL
#endif
#endif

/* 0 = external 8 MHz HSE crystal (default for F072C8T6 core board);
 * 1 = internal HSI48 with USB CRS sync (for crystal-less boards). */
#ifndef STM32_USE_INTERNAL_CLOCK
#define STM32_USE_INTERNAL_CLOCK 0
#endif

/* USB CDC + UAC2 48 kHz stereo audio over I2S1 */
#ifndef STM32_USB_ENABLED
#define STM32_USB_ENABLED 1
#endif

#ifndef AUDIO_I2S_ENABLED
#define AUDIO_I2S_ENABLED 1
#endif

#ifndef AUDIO_I2S_MASTER
#define AUDIO_I2S_MASTER 1
#endif

/* Level offsets (0.1 dB units) and audio gain (0.1 dB units) */
#ifndef TEF_FM_LEVEL_OFFSET_DB10
#define TEF_FM_LEVEL_OFFSET_DB10 (-75)
#endif

#ifndef TEF_AM_LEVEL_OFFSET_DB10
#define TEF_AM_LEVEL_OFFSET_DB10 0
#endif

#ifndef TEF_VOLUME_GAIN_DB10
#define TEF_VOLUME_GAIN_DB10 50
#endif

#define TEF_FW_VERSION_MAJOR 3
#define TEF_FW_VERSION_MINOR 0

#endif /* TEF_STM32_CONFIG_H */
