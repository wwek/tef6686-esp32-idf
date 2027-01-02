/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  Bare-metal STM32F072 I2C1 Master driver for TEF6686 (AF1, pins per board).
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#include "stm32_i2c.h"
#include "../Config.h"
#include <stm32f0xx.h>

#if TEF_I2C_PINS_PB8_PB9
#define I2C_AFR_REG GPIOB->AFR[1]
#define I2C_SCL_AFR_SHIFT ((TEF_I2C_SCL_PIN - 8U) * 4U)
#define I2C_SDA_AFR_SHIFT ((TEF_I2C_SDA_PIN - 8U) * 4U)
#else
#define I2C_AFR_REG GPIOB->AFR[0]
#define I2C_SCL_AFR_SHIFT (TEF_I2C_SCL_PIN * 4U)
#define I2C_SDA_AFR_SHIFT (TEF_I2C_SDA_PIN * 4U)
#endif

#define I2C_SCL_BIT (1UL << TEF_I2C_SCL_PIN)
#define I2C_SDA_BIT (1UL << TEF_I2C_SDA_PIN)
#define I2C_PIN_BITS (I2C_SCL_BIT | I2C_SDA_BIT)
#define I2C_MODER_MASK ((3UL << (TEF_I2C_SCL_PIN * 2U)) | (3UL << (TEF_I2C_SDA_PIN * 2U)))
#define I2C_PUPDR_MASK I2C_MODER_MASK
#define I2C_OSPEEDR_MASK I2C_MODER_MASK
#define I2C_AFR_MASK ((0xFUL << I2C_SCL_AFR_SHIFT) | (0xFUL << I2C_SDA_AFR_SHIFT))
#define I2C_AFR_AF1 ((1UL << I2C_SCL_AFR_SHIFT) | (1UL << I2C_SDA_AFR_SHIFT))

/* Timeout loop budget (~25 ms at 48 MHz) to prevent bus lockups. */
#define I2C_WAIT_LOOPS 250000UL

/* RM0091 Table 93 official TIMINGR values for I2CCLK = SYSCLK = 48 MHz. */
#define I2C_TIMING_100KHZ_48MHZ 0xB0420F13UL
#define I2C_TIMING_400KHZ_48MHZ 0x50330309UL

#define I2C_ERR_FLAGS (I2C_ISR_NACKF | I2C_ISR_BERR | I2C_ISR_ARLO)
#define I2C_ICR_ALL   (I2C_ICR_STOPCF | I2C_ICR_NACKCF | I2C_ICR_BERRCF | I2C_ICR_ARLOCF)

static uint32_t s_i2c_timing = I2C_TIMING_100KHZ_48MHZ;
static uint32_t s_i2c_clock = 100000UL;
static stm32_i2c_err_t s_last_err = STM32_I2C_OK;
static uint32_t s_last_isr = 0U;

static void i2c_bit_delay(void)
{
    /* ~5 us half-period at 48 MHz for 100 kHz GPIO bus-recovery clocking. */
    for (volatile uint32_t i = 0; i < 60U; i++) {
        __NOP();
    }
}

static void i2c_gpio_set_af1(void)
{
    /* Configured SCL/SDA pins: AF1, open-drain, pull-up, low speed. */
    uint32_t moder = GPIOB->MODER;
    moder &= ~I2C_MODER_MASK;
    moder |= (2UL << (TEF_I2C_SCL_PIN * 2U)) | (2UL << (TEF_I2C_SDA_PIN * 2U));
    GPIOB->MODER = moder;

    GPIOB->OTYPER |= I2C_PIN_BITS;

    uint32_t pupdr = GPIOB->PUPDR;
    pupdr &= ~I2C_PUPDR_MASK;
    pupdr |= (1UL << (TEF_I2C_SCL_PIN * 2U)) | (1UL << (TEF_I2C_SDA_PIN * 2U));
    GPIOB->PUPDR = pupdr;

    GPIOB->OSPEEDR &= ~I2C_OSPEEDR_MASK;

    uint32_t afr = I2C_AFR_REG;
    afr &= ~I2C_AFR_MASK;
    afr |= I2C_AFR_AF1;
    I2C_AFR_REG = afr;
}

/* Pulse 9 SCL clocks + STOP on configured SCL/SDA as open-drain GPIO. */
static void i2c_gpio_bus_clear(void)
{
    GPIOB->BSRR = I2C_PIN_BITS; /* Release SCL & SDA high */
    GPIOB->OTYPER |= I2C_PIN_BITS;

    uint32_t pupdr = GPIOB->PUPDR;
    pupdr &= ~I2C_PUPDR_MASK;
    pupdr |= (1UL << (TEF_I2C_SCL_PIN * 2U)) | (1UL << (TEF_I2C_SDA_PIN * 2U));
    GPIOB->PUPDR = pupdr;

    uint32_t moder = GPIOB->MODER;
    moder &= ~I2C_MODER_MASK;
    moder |= (1UL << (TEF_I2C_SCL_PIN * 2U)) | (1UL << (TEF_I2C_SDA_PIN * 2U)); /* GP output */
    GPIOB->MODER = moder;

    i2c_bit_delay();
    for (uint8_t i = 0; i < 9U; i++) {
        GPIOB->BRR = I2C_SCL_BIT;  /* SCL low */
        i2c_bit_delay();
        GPIOB->BSRR = I2C_SCL_BIT; /* SCL high */
        i2c_bit_delay();
    }
    /* Generate STOP: SDA low -> SCL high -> SDA high */
    GPIOB->BRR = I2C_SDA_BIT;
    i2c_bit_delay();
    GPIOB->BSRR = I2C_SCL_BIT;
    i2c_bit_delay();
    GPIOB->BSRR = I2C_SDA_BIT;
    i2c_bit_delay();

    i2c_gpio_set_af1();
}

static void i2c_reset_peripheral(bool pulse_scl)
{
    I2C1->CR1 &= ~I2C_CR1_PE;
    RCC->APB1RSTR |= RCC_APB1RSTR_I2C1RST;
    RCC->APB1RSTR &= ~RCC_APB1RSTR_I2C1RST;
    if (pulse_scl) {
        i2c_gpio_bus_clear();
    }
    I2C1->TIMINGR = s_i2c_timing;
    I2C1->CR1 = I2C_CR1_PE;
}

static stm32_i2c_err_t classify_isr_err(uint32_t isr)
{
    if ((isr & I2C_ISR_ARLO) != 0U) return STM32_I2C_ERR_ARLO;
    if ((isr & I2C_ISR_BERR) != 0U) return STM32_I2C_ERR_BERR;
    if ((isr & I2C_ISR_NACKF) != 0U) return STM32_I2C_ERR_NACK;
    return STM32_I2C_ERR_TIMEOUT;
}

static bool i2c_wait_flag_set(uint32_t mask)
{
    uint32_t loops = I2C_WAIT_LOOPS;
    while (1) {
        uint32_t isr = I2C1->ISR;
        if ((isr & mask) != 0U) {
            return true;
        }
        if ((isr & I2C_ERR_FLAGS) != 0U) {
            s_last_isr = isr;
            s_last_err = classify_isr_err(isr);
            return false;
        }
        if (--loops == 0U) {
            s_last_isr = isr;
            s_last_err = STM32_I2C_ERR_TIMEOUT;
            return false;
        }
    }
}

static bool i2c_wait_idle(void)
{
    uint32_t loops = I2C_WAIT_LOOPS;
    while ((I2C1->ISR & I2C_ISR_BUSY) != 0U) {
        if (--loops == 0U) {
            s_last_isr = I2C1->ISR;
            s_last_err = STM32_I2C_ERR_BUSY;
            i2c_reset_peripheral(true);
            return (I2C1->ISR & I2C_ISR_BUSY) == 0U;
        }
    }
    return true;
}

static void i2c_finish_error(void)
{
    /* Wait briefly for hardware AUTOEND STOP on NACK before resetting peripheral. */
    uint32_t loops = 2000U;
    while ((I2C1->ISR & I2C_ISR_STOPF) == 0U && --loops > 0U) {
    }
    bool need_pulse = ((I2C1->ISR & I2C_ISR_BUSY) != 0U) ||
                      (s_last_err == STM32_I2C_ERR_TIMEOUT) ||
                      (s_last_err == STM32_I2C_ERR_BERR) ||
                      (s_last_err == STM32_I2C_ERR_ARLO);
    I2C1->ICR = I2C_ICR_ALL;
    i2c_reset_peripheral(need_pulse);
}

void stm32_i2c_init(uint32_t clock_hz)
{
    if (clock_hz >= 250000UL) {
        s_i2c_clock = 400000UL;
        s_i2c_timing = I2C_TIMING_400KHZ_48MHZ;
    } else {
        s_i2c_clock = 100000UL;
        s_i2c_timing = I2C_TIMING_100KHZ_48MHZ;
    }
    s_last_err = STM32_I2C_OK;
    s_last_isr = 0U;

    /* Route SYSCLK (48 MHz) to I2C1 so timing is independent of HSI state. */
    RCC->CFGR3 |= RCC_CFGR3_I2C1SW;
    RCC->AHBENR |= RCC_AHBENR_GPIOBEN;
    RCC->APB1ENR |= RCC_APB1ENR_I2C1EN;
    (void)RCC->APB1ENR; /* Ensure clock gate propagates before register access */

    i2c_reset_peripheral(true);
}

void stm32_i2c_recover(void)
{
    i2c_reset_peripheral(true);
}

bool stm32_i2c_probe(uint8_t addr7)
{
    if (!i2c_wait_idle()) {
        return false;
    }

    I2C1->ICR = I2C_ICR_ALL;
    I2C1->CR2 = ((uint32_t)addr7 << 1U) | I2C_CR2_AUTOEND | I2C_CR2_START;

    uint32_t loops = I2C_WAIT_LOOPS;
    while ((I2C1->ISR & I2C_ISR_STOPF) == 0U) {
        if (--loops == 0U) {
            s_last_isr = I2C1->ISR;
            s_last_err = STM32_I2C_ERR_TIMEOUT;
            i2c_reset_peripheral(true);
            return false;
        }
    }

    uint32_t isr = I2C1->ISR;
    I2C1->ICR = I2C_ICR_ALL;
    if ((isr & I2C_ERR_FLAGS) != 0U) {
        s_last_isr = isr;
        s_last_err = classify_isr_err(isr);
        return false;
    }
    s_last_isr = isr;
    s_last_err = STM32_I2C_OK;
    return true;
}

/* Bus-scan helper that preserves the last real radio I2C error/ISR so scanning
 * empty addresses (e.g. 0x77 NACK -> 0x0031) never pollutes @DIAG / @INFO. */
bool stm32_i2c_scan_probe(uint8_t addr7)
{
    const stm32_i2c_err_t saved_err = s_last_err;
    const uint32_t saved_isr = s_last_isr;
    bool ack = stm32_i2c_probe(addr7);
    s_last_err = saved_err;
    s_last_isr = saved_isr;
    return ack;
}

bool stm32_i2c_write(uint8_t addr7, const uint8_t *data, uint16_t len)
{
    if (len > 255U || (len > 0U && !data)) {
        s_last_err = STM32_I2C_ERR_ARG;
        return false;
    }
    if (!i2c_wait_idle()) {
        return false;
    }

    /* Flush any stale TXDR byte before initiating a new transfer (RM0091). */
    I2C1->ISR = I2C_ISR_TXE;
    I2C1->ICR = I2C_ICR_ALL;
    I2C1->CR2 = ((uint32_t)addr7 << 1U)
              | ((uint32_t)len << I2C_CR2_NBYTES_Pos)
              | I2C_CR2_AUTOEND
              | I2C_CR2_START;

    for (uint16_t i = 0; i < len; i++) {
        if (!i2c_wait_flag_set(I2C_ISR_TXIS)) {
            i2c_finish_error();
            return false;
        }
        I2C1->TXDR = data[i];
    }

    if (!i2c_wait_flag_set(I2C_ISR_STOPF)) {
        i2c_finish_error();
        return false;
    }

    uint32_t isr = I2C1->ISR;
    I2C1->ICR = I2C_ICR_ALL;
    if ((isr & I2C_ERR_FLAGS) != 0U) {
        s_last_isr = isr;
        s_last_err = classify_isr_err(isr);
        return false;
    }
    s_last_isr = isr;
    s_last_err = STM32_I2C_OK;
    return true;
}

bool stm32_i2c_read(uint8_t addr7, uint8_t *data, uint16_t len)
{
    if (len == 0U || len > 255U || !data) {
        s_last_err = STM32_I2C_ERR_ARG;
        return false;
    }
    if (!i2c_wait_idle()) {
        return false;
    }

    I2C1->ICR = I2C_ICR_ALL;
    I2C1->CR2 = ((uint32_t)addr7 << 1U)
              | I2C_CR2_RD_WRN
              | ((uint32_t)len << I2C_CR2_NBYTES_Pos)
              | I2C_CR2_AUTOEND
              | I2C_CR2_START;

    for (uint16_t i = 0; i < len; i++) {
        if (!i2c_wait_flag_set(I2C_ISR_RXNE)) {
            i2c_finish_error();
            return false;
        }
        data[i] = (uint8_t)I2C1->RXDR;
    }

    if (!i2c_wait_flag_set(I2C_ISR_STOPF)) {
        i2c_finish_error();
        return false;
    }

    uint32_t isr = I2C1->ISR;
    I2C1->ICR = I2C_ICR_ALL;
    if ((isr & I2C_ERR_FLAGS) != 0U) {
        s_last_isr = isr;
        s_last_err = classify_isr_err(isr);
        return false;
    }
    s_last_isr = isr;
    s_last_err = STM32_I2C_OK;
    return true;
}

stm32_i2c_err_t stm32_i2c_last_err(void)
{
    return s_last_err;
}

const char *stm32_i2c_err_name(stm32_i2c_err_t err)
{
    static const char *const names[] = {
        "ok", "arg", "busy", "nack", "berr", "arlo", "timeout"
    };
    return ((unsigned)err <= (unsigned)STM32_I2C_ERR_TIMEOUT) ? names[(unsigned)err] : "err";
}

uint32_t stm32_i2c_last_isr(void)
{
    return s_last_isr;
}

uint32_t stm32_i2c_clock_hz(void)
{
    return s_i2c_clock;
}

uint8_t stm32_i2c_read_scl(void)
{
    return ((GPIOB->IDR & I2C_SCL_BIT) != 0U) ? 1U : 0U;
}

uint8_t stm32_i2c_read_sda(void)
{
    return ((GPIOB->IDR & I2C_SDA_BIT) != 0U) ? 1U : 0U;
}
