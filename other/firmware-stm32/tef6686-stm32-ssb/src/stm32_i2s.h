/*  SPDX-License-Identifier: GPL-3.0-or-later
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#ifndef TEF_STM32_I2S_H
#define TEF_STM32_I2S_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* SPI1 I2S Slave RX (PA4=WS, PA5=BCLK, PA7=SDATA), 16-bit 48 kHz stereo -> UAC2 */
bool stm32_i2s_start(void);
void stm32_i2s_stop(void);
void stm32_i2s_loop(void);
void stm32_i2s_print_diag(void);

#ifdef __cplusplus
}
#endif

#endif /* TEF_STM32_I2S_H */
