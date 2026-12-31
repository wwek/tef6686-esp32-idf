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

/* Enable diagnostic helpers (G?, G?i, G?s) */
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
 * Hardware configuration (STM32F072C8T6 + TEF6686)
 *   I2C1 : PB6 (SCL), PB7 (SDA), AF1, Open-Drain
 *   I2S1 : PA4 (WS), PA5 (BCLK), PA7 (SDATA), AF0, STM32 Slave RX
 *   USB  : PA11 (D-), PA12 (D+)
 * ----------------------------------------------------------------------- */
/* Default to 100 kHz for perfboard/jumper-wire reliability (matches verified
 * DIY hardware baseline; 400 kHz can NACK on long/weakly pulled-up wires). */
#ifndef TEF_I2C_CLOCK_HZ
#define TEF_I2C_CLOCK_HZ 100000UL
#endif

/* TEF6686 reference crystal in Hz (4000000, 9216000, 12000000, 55466670) */
#ifndef TEF_REF_CLOCK_HZ
#define TEF_REF_CLOCK_HZ 9216000UL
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
