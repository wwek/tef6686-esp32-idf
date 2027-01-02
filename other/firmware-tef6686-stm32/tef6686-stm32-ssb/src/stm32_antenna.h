/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  TEF6686 antenna switch control (DIY placeholder / FMDX F2972NEGK on PB6).
 */

#ifndef TEF_STM32_ANTENNA_H
#define TEF_STM32_ANTENNA_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void stm32_antenna_init(void);
uint8_t stm32_antenna_count(void);
uint8_t stm32_antenna_current(void);
bool stm32_antenna_select(uint8_t index);

#ifdef __cplusplus
}
#endif

#endif /* TEF_STM32_ANTENNA_H */
