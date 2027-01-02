/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  TEF6686 antenna switch control.
 *    DIY C8T6 : Z0..Z3 protocol placeholder, no GPIO touched.
 *    FMDX     : PB6 push-pull -> F2972NEGK VCTL (LOW=RF1/Z0, HIGH=RF2/Z1),
 *               50 ms settle delay and same semantics as FM-DX-Tuner
 *               AntennaBCD::cbRequest(). TEF_ANTENNA_COUNT=1 keeps PB6 low
 *               and rejects Z1.
 */

#include "stm32_antenna.h"
#include "../Config.h"
#ifndef TEF_HOST_TEST
#include <Arduino.h>
#include <stm32f0xx.h>
#else
extern void delay(unsigned long ms);
extern void stm32_antenna_hw_init(void);
extern void stm32_antenna_hw_write(bool high);
#endif

#define ANTENNA_SWITCH_DELAY_MS 50UL

static uint8_t s_antenna_current = 0U;
static bool s_antenna_initialized = false;

#if TEF_BOARD_FMDX && !TEF_HOST_TEST
#if TEF_ANTENNA_COUNT > 1
static void stm32_antenna_hw_write(bool high)
{
    if (high) {
        GPIOB->BSRR = (1UL << 6U);
    } else {
        GPIOB->BRR = (1UL << 6U);
    }
}
#endif

static void stm32_antenna_hw_init(void)
{
    RCC->AHBENR |= RCC_AHBENR_GPIOBEN;
    (void)RCC->AHBENR;

    /* PB6: general-purpose push-pull output, no pull, low speed, level low. */
    GPIOB->BRR = (1UL << 6U);
    uint32_t moder = GPIOB->MODER;
    moder &= ~(3UL << (6U * 2U));
    moder |= (1UL << (6U * 2U));
    GPIOB->MODER = moder;
    GPIOB->OTYPER &= ~(1UL << 6U);
    uint32_t pupdr = GPIOB->PUPDR;
    pupdr &= ~(3UL << (6U * 2U));
    GPIOB->PUPDR = pupdr;
    uint32_t ospeedr = GPIOB->OSPEEDR;
    ospeedr &= ~(3UL << (6U * 2U));
    GPIOB->OSPEEDR = ospeedr;
}
#endif

void stm32_antenna_init(void)
{
    s_antenna_current = 0U;
    s_antenna_initialized = true;
#if TEF_BOARD_FMDX
    /* Always drive PB6 default LOW so dual-antenna boards start on RF1. */
    stm32_antenna_hw_init();
#endif
}

uint8_t stm32_antenna_count(void)
{
    return (uint8_t)TEF_ANTENNA_COUNT;
}

uint8_t stm32_antenna_current(void)
{
    return s_antenna_current;
}

bool stm32_antenna_select(uint8_t index)
{
    if (!s_antenna_initialized) {
        stm32_antenna_init();
    }
    if (index >= (uint8_t)TEF_ANTENNA_COUNT) {
        return false;
    }
#if TEF_BOARD_FMDX
#if TEF_ANTENNA_COUNT > 1
    stm32_antenna_hw_write(index != 0U);
    delay(ANTENNA_SWITCH_DELAY_MS);
    s_antenna_current = index;
#else
    /* Single-antenna build: only Z0 is valid, PB6 stays at its default LOW. */
    (void)index;
#endif
#else
    /* DIY single-SMA placeholder: accept Z0..Z3 without touching GPIO. */
#endif
    return true;
}
