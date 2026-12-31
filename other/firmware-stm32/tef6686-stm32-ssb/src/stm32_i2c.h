/*  SPDX-License-Identifier: GPL-3.0-or-later
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#ifndef TEF_STM32_I2C_H
#define TEF_STM32_I2C_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bare-metal STM32F072 I2C1 master driver on PB6 (SCL) / PB7 (SDA), AF1.
 * Replaces Arduino Wire + STM32 HAL I2C (~8.8 KB Flash savings). */

void stm32_i2c_init(uint32_t clock_hz);
bool stm32_i2c_probe(uint8_t addr7);
bool stm32_i2c_write(uint8_t addr7, const uint8_t *data, uint16_t len);
bool stm32_i2c_read(uint8_t addr7, uint8_t *data, uint16_t len);

#ifdef __cplusplus
}
#endif

#endif /* TEF_STM32_I2C_H */
