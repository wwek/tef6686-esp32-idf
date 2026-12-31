/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#ifndef HAL_CONF_EXTRA_H
#define HAL_CONF_EXTRA_H

/* Disable unused STM32 HAL modules to reclaim Flash on STM32F072C8T6 (64 KB).
 * Keep RCC, GPIO, DMA, CORTEX, FLASH, PWR, and I2S (for 48 kHz SPI1 slave). */
#define HAL_ADC_MODULE_DISABLED
#define HAL_CRC_MODULE_DISABLED
#define HAL_DAC_MODULE_DISABLED
#define HAL_EXTI_MODULE_DISABLED
#define HAL_I2C_MODULE_DISABLED
#define HAL_RTC_MODULE_DISABLED
#define HAL_SPI_MODULE_DISABLED
#define HAL_TIM_MODULE_DISABLED

#endif /* HAL_CONF_EXTRA_H */
