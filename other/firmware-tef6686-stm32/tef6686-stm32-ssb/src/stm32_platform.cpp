/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  TEF6686 Headless STM32F072C8T6 Firmware (PE5PVB v3.0.0 SSB/IQ DSP)
 *  Derived from FM-DX Tuner (Copyright (C) 2024-2025 Konrad Kosmatka).
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#include "stm32_platform.h"
#include "stm32_usb_cdc.h"
#include "../Config.h"
#include <Arduino.h>
#include <stm32f0xx_hal.h>
#include <tusb.h>

/* Magic tag stored in RTC->BKP0R across software reset to enter ROM DFU cleanly
 * in Thread mode rather than jumping directly from PendSV_Handler. */
#define BOOT_DFU_MAGIC 0x54454642UL

static void jump_to_rom_dfu_thread_mode(void)
{
    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL = 0;

    __HAL_SYSCFG_REMAPMEMORY_SYSTEMFLASH();

    const uint32_t addr = 0x1FFFC800UL;
    __set_MSP(*(volatile uint32_t *)addr);
    void (*bootloader)(void) = (void (*)(void))(*(volatile uint32_t *)(addr + 4UL));
    bootloader();
    while (1) {
    }
}

void stm32_platform_setup(void)
{
    __HAL_RCC_USB_CLK_ENABLE();
    HAL_NVIC_SetPriority(USB_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(USB_IRQn);
    HAL_NVIC_SetPriority(PendSV_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(PendSV_IRQn);
    tud_init(0);
}

void stm32_platform_post_setup(void)
{
    /* Lower GPIO slew rate to minimize RF interference to the TEF6686. */
    GPIOA->OSPEEDR = 0;
    GPIOB->OSPEEDR = 0;
    GPIOC->OSPEEDR = 0;
    GPIOD->OSPEEDR = 0;
}

#if TEF_BOARD_HAS_LEDS
static bool s_cmd_led_on = false;
static uint32_t s_cmd_led_off_ms = 0;

static void led_config_output(uint32_t pin)
{
    uint32_t moder = GPIOA->MODER;
    moder &= ~(3UL << (pin * 2U));
    moder |= (1UL << (pin * 2U));
    GPIOA->MODER = moder;
    GPIOA->OTYPER &= ~(1UL << pin);
    uint32_t pupdr = GPIOA->PUPDR;
    pupdr &= ~(3UL << (pin * 2U));
    GPIOA->PUPDR = pupdr;
    uint32_t ospeedr = GPIOA->OSPEEDR;
    ospeedr &= ~(3UL << (pin * 2U));
    GPIOA->OSPEEDR = ospeedr;
}

void stm32_led_init(void)
{
    RCC->AHBENR |= RCC_AHBENR_GPIOAEN;
    (void)RCC->AHBENR;

    GPIOA->BRR = (1UL << TEF_LED_POWER_PIN) | (1UL << TEF_LED_COMMAND_PIN);
    led_config_output(TEF_LED_POWER_PIN);
    led_config_output(TEF_LED_COMMAND_PIN);
    /* Power LED (PA15 blue) stays on; command LED (PA8 red) starts off. */
    GPIOA->BSRR = (1UL << TEF_LED_POWER_PIN);
    s_cmd_led_on = false;
}

void stm32_led_command_pulse(void)
{
    GPIOA->BSRR = (1UL << TEF_LED_COMMAND_PIN);
    s_cmd_led_off_ms = millis() + 40UL;
    s_cmd_led_on = true;
}

void stm32_led_poll(void)
{
    if (s_cmd_led_on && (int32_t)(millis() - s_cmd_led_off_ms) >= 0) {
        GPIOA->BRR = (1UL << TEF_LED_COMMAND_PIN);
        s_cmd_led_on = false;
    }
}
#else
void stm32_led_init(void)
{
}

void stm32_led_command_pulse(void)
{
}

void stm32_led_poll(void)
{
}
#endif

static void nibble_utf16(uint8_t value, uint16_t *out)
{
    uint8_t hi = (uint8_t)(value >> 4U);
    uint8_t lo = (uint8_t)(value & 0x0FU);
    out[0] = (uint16_t)((hi < 10U) ? ('0' + hi) : ('A' + hi - 10U));
    out[1] = (uint16_t)((lo < 10U) ? ('0' + lo) : ('A' + lo - 10U));
}

size_t stm32_read_serial_number(uint16_t *out)
{
    for (size_t i = 0; i < 3U; i++) {
        uint32_t v = ((const uint32_t *)UID_BASE)[i];
        nibble_utf16((uint8_t)(v >> 24U), out + i * 8U);
        nibble_utf16((uint8_t)(v >> 16U), out + i * 8U + 2U);
        nibble_utf16((uint8_t)(v >> 8U), out + i * 8U + 4U);
        nibble_utf16((uint8_t)v, out + i * 8U + 6U);
    }
    return 24U;
}

/* Safe from both Thread mode and PendSV Handler mode: arm RTC backup magic and
 * perform NVIC_SystemReset() so SystemClock_Config() enters ROM DFU in Thread mode. */
void stm32_enter_bootloader(void)
{
    tud_disconnect();
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    PWR->CR |= PWR_CR_DBP;
    RTC->BKP0R = BOOT_DFU_MAGIC;
    __DSB();
    NVIC_SystemReset();
    while (1) {
    }
}

extern "C" void USB_IRQHandler(void)
{
    tud_int_handler(0);
    SCB->ICSR = SCB_ICSR_PENDSVSET_Msk;
}

extern "C" void PendSV_Handler(void)
{
    tud_task_ext(0, true);
    usb_cdc_rx_pump();

    if (usb_cdc_tx_drain()) {
        tud_task_ext(0, true);
    }
}

extern "C" void SystemClock_Config(void)
{
    /* Early Thread-mode check right after software reset for DFU bootloader entry. */
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    if (RTC->BKP0R == BOOT_DFU_MAGIC) {
        PWR->CR |= PWR_CR_DBP;
        RTC->BKP0R = 0U;
        __DSB();
        jump_to_rom_dfu_thread_mode();
    }

    RCC_OscInitTypeDef osc{};
#if STM32_USE_INTERNAL_CLOCK
    osc.OscillatorType = RCC_OSCILLATORTYPE_HSI | RCC_OSCILLATORTYPE_HSI48;
    osc.HSIState = RCC_HSI_ON;
    osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    osc.HSI48State = RCC_HSI48_ON;
    osc.PLL.PLLState = RCC_PLL_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSI;
#else
    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState = RCC_HSE_ON;
    osc.PLL.PLLState = RCC_PLL_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSE;
#endif
    osc.PLL.PLLMUL = RCC_PLL_MUL6;
    osc.PLL.PREDIV = RCC_PREDIV_DIV1;

    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        Error_Handler();
    }

    RCC_ClkInitTypeDef clk{};
    clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV1;

    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_1) != HAL_OK) {
        Error_Handler();
    }

    RCC_PeriphCLKInitTypeDef periph{};
    periph.PeriphClockSelection = RCC_PERIPHCLK_USB;
    periph.UsbClockSelection = STM32_USE_INTERNAL_CLOCK ? RCC_USBCLKSOURCE_HSI48 : RCC_USBCLKSOURCE_PLL;

    if (HAL_RCCEx_PeriphCLKConfig(&periph) != HAL_OK) {
        Error_Handler();
    }

#if STM32_USE_INTERNAL_CLOCK
    RCC_CRSInitTypeDef crs{};
    crs.Prescaler = RCC_CRS_SYNC_DIV1;
    crs.Source = RCC_CRS_SYNC_SOURCE_USB;
    crs.Polarity = RCC_CRS_SYNC_POLARITY_RISING;
    crs.ReloadValue = RCC_CRS_RELOADVALUE_DEFAULT;
    crs.ErrorLimitValue = RCC_CRS_ERRORLIMIT_DEFAULT;
    crs.HSI48CalibrationValue = RCC_CRS_HSI48CALIBRATION_DEFAULT;

    __HAL_RCC_CRS_CLK_ENABLE();
    HAL_RCCEx_CRSConfig(&crs);
#endif
}
