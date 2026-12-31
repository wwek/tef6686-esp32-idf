/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  Bare-metal STM32F072 I2C1 Master driver for TEF6686 (PB6/PB7, AF1).
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#include "stm32_i2c.h"
#include <stm32f0xx.h>

/* Timeout loop budget (~20 ms at 48 MHz) to prevent bus lockups. */
#define I2C_WAIT_LOOPS 200000UL

/* RM0091 Table 93 official TIMINGR values for I2CCLK = SYSCLK = 48 MHz. */
#define I2C_TIMING_100KHZ_48MHZ 0xB0420F13UL
#define I2C_TIMING_400KHZ_48MHZ 0x50330309UL

static uint32_t s_i2c_timing = I2C_TIMING_400KHZ_48MHZ;

static void i2c_recover_bus(void)
{
    I2C1->CR1 &= ~I2C_CR1_PE;
    /* Re-assert software reset of I2C1 peripheral state machine. */
    RCC->APB1RSTR |= RCC_APB1RSTR_I2C1RST;
    RCC->APB1RSTR &= ~RCC_APB1RSTR_I2C1RST;
    I2C1->TIMINGR = s_i2c_timing;
    I2C1->CR1 = I2C_CR1_PE;
}

static bool i2c_wait_flag_set(uint32_t mask)
{
    uint32_t loops = I2C_WAIT_LOOPS;
    while ((I2C1->ISR & mask) == 0U) {
        if ((I2C1->ISR & (I2C_ISR_NACKF | I2C_ISR_BERR | I2C_ISR_ARLO)) != 0U) {
            return false;
        }
        if (--loops == 0U) {
            return false;
        }
    }
    return true;
}

static bool i2c_wait_idle(void)
{
    uint32_t loops = I2C_WAIT_LOOPS;
    while ((I2C1->ISR & I2C_ISR_BUSY) != 0U) {
        if (--loops == 0U) {
            i2c_recover_bus();
            return (I2C1->ISR & I2C_ISR_BUSY) == 0U;
        }
    }
    return true;
}

void stm32_i2c_init(uint32_t clock_hz)
{
    s_i2c_timing = (clock_hz >= 250000UL) ? I2C_TIMING_400KHZ_48MHZ
                                          : I2C_TIMING_100KHZ_48MHZ;

    /* Route SYSCLK (48 MHz) to I2C1 so timing is independent of HSI state. */
    RCC->CFGR3 |= RCC_CFGR3_I2C1SW;
    RCC->AHBENR |= RCC_AHBENR_GPIOBEN;
    RCC->APB1ENR |= RCC_APB1ENR_I2C1EN;

    /* Configure PB6 (SCL) and PB7 (SDA): AF1, open-drain, pull-up, low speed. */
    uint32_t moder = GPIOB->MODER;
    moder &= ~((3UL << (6U * 2U)) | (3UL << (7U * 2U)));
    moder |= (2UL << (6U * 2U)) | (2UL << (7U * 2U));
    GPIOB->MODER = moder;

    GPIOB->OTYPER |= (1UL << 6U) | (1UL << 7U);

    uint32_t pupdr = GPIOB->PUPDR;
    pupdr &= ~((3UL << (6U * 2U)) | (3UL << (7U * 2U)));
    pupdr |= (1UL << (6U * 2U)) | (1UL << (7U * 2U));
    GPIOB->PUPDR = pupdr;

    GPIOB->OSPEEDR &= ~((3UL << (6U * 2U)) | (3UL << (7U * 2U)));

    uint32_t afrl = GPIOB->AFR[0];
    afrl &= ~((0xFUL << (6U * 4U)) | (0xFUL << (7U * 4U)));
    afrl |= (1UL << (6U * 4U)) | (1UL << (7U * 4U));
    GPIOB->AFR[0] = afrl;

    i2c_recover_bus();
}

bool stm32_i2c_probe(uint8_t addr7)
{
    if (!i2c_wait_idle()) {
        return false;
    }

    I2C1->ICR = I2C_ICR_STOPCF | I2C_ICR_NACKCF | I2C_ICR_BERRCF | I2C_ICR_ARLOCF;
    I2C1->CR2 = ((uint32_t)addr7 << 1U) | I2C_CR2_AUTOEND | I2C_CR2_START;

    uint32_t loops = I2C_WAIT_LOOPS;
    while ((I2C1->ISR & I2C_ISR_STOPF) == 0U) {
        if (--loops == 0U) {
            i2c_recover_bus();
            return false;
        }
    }

    bool ok = (I2C1->ISR & (I2C_ISR_NACKF | I2C_ISR_BERR | I2C_ISR_ARLO)) == 0U;
    I2C1->ICR = I2C_ICR_STOPCF | I2C_ICR_NACKCF | I2C_ICR_BERRCF | I2C_ICR_ARLOCF;
    return ok;
}

bool stm32_i2c_write(uint8_t addr7, const uint8_t *data, uint16_t len)
{
    if (len > 255U || (len > 0U && !data)) {
        return false;
    }
    if (!i2c_wait_idle()) {
        return false;
    }

    I2C1->ICR = I2C_ICR_STOPCF | I2C_ICR_NACKCF | I2C_ICR_BERRCF | I2C_ICR_ARLOCF;
    I2C1->CR2 = ((uint32_t)addr7 << 1U)
              | ((uint32_t)len << I2C_CR2_NBYTES_Pos)
              | I2C_CR2_AUTOEND
              | I2C_CR2_START;

    for (uint16_t i = 0; i < len; i++) {
        if (!i2c_wait_flag_set(I2C_ISR_TXIS)) {
            i2c_recover_bus();
            return false;
        }
        I2C1->TXDR = data[i];
    }

    if (!i2c_wait_flag_set(I2C_ISR_STOPF)) {
        i2c_recover_bus();
        return false;
    }

    bool ok = (I2C1->ISR & (I2C_ISR_NACKF | I2C_ISR_BERR | I2C_ISR_ARLO)) == 0U;
    I2C1->ICR = I2C_ICR_STOPCF | I2C_ICR_NACKCF | I2C_ICR_BERRCF | I2C_ICR_ARLOCF;
    return ok;
}

bool stm32_i2c_read(uint8_t addr7, uint8_t *data, uint16_t len)
{
    if (len == 0U || len > 255U || !data) {
        return false;
    }
    if (!i2c_wait_idle()) {
        return false;
    }

    I2C1->ICR = I2C_ICR_STOPCF | I2C_ICR_NACKCF | I2C_ICR_BERRCF | I2C_ICR_ARLOCF;
    I2C1->CR2 = ((uint32_t)addr7 << 1U)
              | I2C_CR2_RD_WRN
              | ((uint32_t)len << I2C_CR2_NBYTES_Pos)
              | I2C_CR2_AUTOEND
              | I2C_CR2_START;

    for (uint16_t i = 0; i < len; i++) {
        if (!i2c_wait_flag_set(I2C_ISR_RXNE)) {
            i2c_recover_bus();
            return false;
        }
        data[i] = (uint8_t)I2C1->RXDR;
    }

    if (!i2c_wait_flag_set(I2C_ISR_STOPF)) {
        i2c_recover_bus();
        return false;
    }

    bool ok = (I2C1->ISR & (I2C_ISR_NACKF | I2C_ISR_BERR | I2C_ISR_ARLO)) == 0U;
    I2C1->ICR = I2C_ICR_STOPCF | I2C_ICR_NACKCF | I2C_ICR_BERRCF | I2C_ICR_ARLOCF;
    return ok;
}
