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

typedef enum {
    STM32_I2C_OK = 0,
    STM32_I2C_ERR_ARG,
    STM32_I2C_ERR_BUSY,
    STM32_I2C_ERR_NACK,
    STM32_I2C_ERR_BERR,
    STM32_I2C_ERR_ARLO,
    STM32_I2C_ERR_TIMEOUT,
} stm32_i2c_err_t;

void stm32_i2c_init(uint32_t clock_hz);
void stm32_i2c_recover(void);
bool stm32_i2c_probe(uint8_t addr7);
bool stm32_i2c_scan_probe(uint8_t addr7);
bool stm32_i2c_write(uint8_t addr7, const uint8_t *data, uint16_t len);
bool stm32_i2c_read(uint8_t addr7, uint8_t *data, uint16_t len);

/* Diagnostics helpers */
stm32_i2c_err_t stm32_i2c_last_err(void);
const char *stm32_i2c_err_name(stm32_i2c_err_t err);
uint32_t stm32_i2c_last_isr(void);
uint32_t stm32_i2c_clock_hz(void);
uint8_t stm32_i2c_read_scl(void);
uint8_t stm32_i2c_read_sda(void);

#ifdef __cplusplus
}
#endif

#endif /* TEF_STM32_I2C_H */
