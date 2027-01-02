/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  TEF6686 Headless STM32F072C8T6 Firmware with PE5PVB v3.0.0 SSB/CW/SAM/NFM + IQ DSP
 *  Derived from FM-DX Tuner (Copyright (C) 2023-2025 Konrad Kosmatka) and
 *  PE5PVB/TEF6686_ESP32 v3.0.0.
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 *
 *  - USB CDC (XDR-GTK + @ extended protocol, flow-controlled 512 B TX ring)
 *  - USB UAC2 48 kHz 16-bit stereo audio over SPI1 I2S Slave (PA4/PA5/PA7)
 *  - Bare-metal I2C1 Master on PB6/PB7 (AF1)
 *  - Dual-chip auto-detect (TEF_PATCH_AUTO=1 default: V102 + V205 in one 64 KB
 *    image) or single-chip builds (TEF_CHIP_V205 / TEF_CHIP_V102), with <= 49 B
 *    stack buffer streaming patch sender (zero 6 KB RAM buffer)
 */

#include "Config.h"
#include "src/stm32_platform.h"
#include "src/stm32_antenna.h"
#include "src/stm32_usb_cdc.h"
#include "src/stm32_i2s.h"
#include "src/tef6686_dsp.h"
#include "src/xdr_proto.h"

void setup()
{
    stm32_platform_setup();
    stm32_led_init();
    stm32_antenna_init();
    tef_setup();
    xdr_proto_init();
}

void loop()
{
    stm32_platform_post_setup();

    bool ok;
    do {
        xdr_proto_await_startup();
        ok = tef_start();
        if (!ok) {
            usb_cdc_puts("E_INIT\n");
        }
    } while (!ok);

#if AUDIO_I2S_ENABLED
    /* If WS is not ready immediately, stm32_i2s_start() arms deferred retries in stm32_i2s_loop(). */
    (void)stm32_i2s_start();
#endif

    xdr_proto_hello();

    while (xdr_proto_is_running()) {
#if AUDIO_I2S_ENABLED
        stm32_i2s_loop();
#endif
        xdr_proto_loop();
    }

#if AUDIO_I2S_ENABLED
    stm32_i2s_stop();
#endif

    tef_shutdown();
}
