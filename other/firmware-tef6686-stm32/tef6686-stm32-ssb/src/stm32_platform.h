/*  SPDX-License-Identifier: GPL-3.0-or-later
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#ifndef TEF_STM32_PLATFORM_H
#define TEF_STM32_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void stm32_platform_setup(void);
void stm32_platform_post_setup(void);
void stm32_led_init(void);
void stm32_led_command_pulse(void);
void stm32_led_poll(void);
void stm32_enter_bootloader(void);
size_t stm32_read_serial_number(uint16_t *out);

#ifdef __cplusplus
}
#endif

#endif /* TEF_STM32_PLATFORM_H */
