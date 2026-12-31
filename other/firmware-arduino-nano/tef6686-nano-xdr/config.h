#ifndef TEF6686_NANO_XDR_CONFIG_H
#define TEF6686_NANO_XDR_CONFIG_H

// ============================================================================
// tef6686-nano-xdr build configuration
// All options can be edited here or overridden via arduino-cli --build-property
// compiler.cpp.extra_flags="-D..." without modifying source files.
// ============================================================================

// 1. DSP patch revision (select exactly one):
//    TEF_PATCH_V102 -> F8602 / V102 p224 (default, hardware-verified)
//    TEF_PATCH_V205 -> F8605 / V205 p512
#if !defined(TEF_PATCH_V102) && !defined(TEF_PATCH_V205)
#define TEF_PATCH_V102 1
#endif

#if defined(TEF_PATCH_V102) && (TEF_PATCH_V102 == 0)
#undef TEF_PATCH_V102
#endif
#if defined(TEF_PATCH_V205) && (TEF_PATCH_V205 == 0)
#undef TEF_PATCH_V205
#endif

#if defined(TEF_PATCH_V102) && defined(TEF_PATCH_V205)
#error "Define only one of TEF_PATCH_V102 or TEF_PATCH_V205"
#endif
#if !defined(TEF_PATCH_V102) && !defined(TEF_PATCH_V205)
#error "Define either TEF_PATCH_V102 or TEF_PATCH_V205"
#endif

// 2. TEF6686 reference crystal frequency in kHz.
//    Common modules use 9216 kHz (default, hardware-verified), 4000 kHz, or 12000 kHz.
//    TEF_XTAL_TYPE: 0 = crystal oscillator (default), 1 = external clock signal.
#ifndef TEF_XTAL_KHZ
#define TEF_XTAL_KHZ 9216UL
#endif

#ifndef TEF_XTAL_TYPE
#define TEF_XTAL_TYPE 0
#endif

// 3. Protocol semantics for 'G' and 'Z' commands:
//    TEF_G_CMD_MODE_IF_RF (0, default): F8602-plus / classic TEF-GTK mode
//      - G<rf><if> -> IF+/RF+ level offset (FM/AM cmd 39)
//      - Z0..Z3    -> load INIT_SET1..4 preset groups
//    TEF_G_CMD_MODE_EQ_IMS (1): fm-dx-webserver / canonical XDR mode
//      - G<eq><ims> -> FM_Set_ChannelEqualizer (0x16) + FM_Set_MphSuppression (0x14)
//      - Z0..Z3     -> antenna protocol placeholder (echo only, no HW action)
#define TEF_G_CMD_MODE_IF_RF  0
#define TEF_G_CMD_MODE_EQ_IMS 1

#ifndef TEF_G_CMD_MODE
#define TEF_G_CMD_MODE TEF_G_CMD_MODE_IF_RF
#endif

#if (TEF_G_CMD_MODE != TEF_G_CMD_MODE_IF_RF) && (TEF_G_CMD_MODE != TEF_G_CMD_MODE_EQ_IMS)
#error "TEF_G_CMD_MODE must be TEF_G_CMD_MODE_IF_RF (0) or TEF_G_CMD_MODE_EQ_IMS (1)"
#endif

// 4. Optional I2S digital audio output on IIS_SD_1 (TEF6686 master, 16-bit I2S, 48 kHz).
//    Disabled (0) by default so analog-only Nano boards never drive unused I2S pins.
#ifndef ENABLE_I2S_OUT
#define ENABLE_I2S_OUT 0
#endif

// 5. Hardware & timing defaults.
#ifndef TEF_I2C_ADDR
#define TEF_I2C_ADDR 0x64U
#endif

#ifndef TEF_I2C_TIMEOUT_US
#define TEF_I2C_TIMEOUT_US 10000UL
#endif

#ifndef SERIAL_PORT_SPEED
#define SERIAL_PORT_SPEED 115200UL
#endif

#ifndef TIMER_INTERVAL_DEFAULT
#define TIMER_INTERVAL_DEFAULT 66U
#endif

#ifndef RDS_TIMER_INTERVAL
#define RDS_TIMER_INTERVAL 87U
#endif

#ifndef AM_VOL_SCALE
#define AM_VOL_SCALE -1
#endif

#endif // TEF6686_NANO_XDR_CONFIG_H
