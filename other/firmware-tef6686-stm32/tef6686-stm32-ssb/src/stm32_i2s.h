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

typedef struct {
    bool     started;
    uint8_t  uac_alt;
    uint8_t  pins;        /* bit0=PA4(WS), bit1=PA5(BCLK), bit2=PA7(SD) */
    uint16_t last_peak;
    uint32_t ws_timeouts;
    uint32_t dma_cnt;
    uint32_t uac_tx_cnt;
    uint32_t ovr_err;
} stm32_i2s_diag_t;

/* SPI1 I2S Slave RX (PA4=WS, PA5=BCLK, PA7=SDATA), 16-bit 48 kHz stereo -> UAC2 */
bool stm32_i2s_start(void);
void stm32_i2s_stop(void);
void stm32_i2s_loop(void);
void stm32_i2s_request_restart(void);
/* Enable fixed digital gain for TEF_IQ_MEMORY only; all other modes pass through unchanged. */
void stm32_i2s_set_iq_mem_gain(bool enable);
void stm32_i2s_get_diag(stm32_i2s_diag_t *out);
void stm32_i2s_print_diag(void);

#ifdef __cplusplus
}
#endif

#endif /* TEF_STM32_I2S_H */
