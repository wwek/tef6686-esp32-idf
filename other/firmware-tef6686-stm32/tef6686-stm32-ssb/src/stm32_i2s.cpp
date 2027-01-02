/*  SPDX-License-Identifier: GPL-3.0-or-later
 *
 *  TEF6686 Headless STM32F072C8T6 Firmware (PE5PVB v3.0.0 SSB/IQ DSP)
 *  Derived from FM-DX Tuner (Copyright (C) 2024-2025 Konrad Kosmatka).
 *  STM32F072C8T6 + TEF6686 adaptation and modifications by wwek.
 */

#include "stm32_i2s.h"
#include "stm32_audio_gain.h"
#include "stm32_usb_cdc.h"
#include "../Config.h"
#include <Arduino.h>
#include <stm32f0xx_hal.h>
#include <string.h>
#include <tusb.h>

#define I2S_PIN_WS GPIO_PIN_4
#define I2S_PIN_CK GPIO_PIN_5
#define I2S_PIN_SD GPIO_PIN_7

/* 48 kHz * 2 ch * 2 bytes / 1000 ms = 192 bytes/ms = 48 stereo frames. */
#define I2S_FRAME_BYTES   192U
#define I2S_CHUNK_WORDS   (I2S_FRAME_BYTES / 4U)
#define I2S_DMA_HALFWORDS (I2S_FRAME_BYTES)
#define I2S_RING_CHUNKS   10U

static I2S_HandleTypeDef s_hi2s1;
static DMA_HandleTypeDef s_hdma_spi1_rx;

/* Explicit 4-byte alignment prevents Cortex-M0 unaligned 32-bit HardFaults. */
static uint16_t s_dma_buf[I2S_DMA_HALFWORDS] __attribute__((aligned(4)));
static uint32_t s_audio_ring[I2S_RING_CHUNKS * I2S_CHUNK_WORDS];
static const uint32_t s_silence[I2S_CHUNK_WORDS] = {0};

static volatile uint8_t s_rd_idx = 0;
static volatile uint8_t s_wr_idx = 0;
static volatile bool s_ring_ready = false;
static volatile bool s_ring_full = false;
/* Set by the main/DSP loop while @SIG,iq,mem is active; read under PRIMASK in ring_push(). */
static volatile bool s_iq_mem_gain = false;

static bool s_started = false;
static volatile bool s_recovery_pending = false;
static uint32_t s_next_recovery_ms = 0;
static volatile uint8_t s_uac_alt = 0;

#if TEF_ENABLE_DIAG
static volatile uint32_t s_dma_cb = 0;
static volatile uint32_t s_usb_cb = 0;
static volatile uint32_t s_ovr_err = 0;
static volatile uint32_t s_ws_timeouts = 0;
static volatile uint16_t s_last_peak = 0;
#endif

static inline uint32_t irq_save(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    __DMB();
    return primask;
}

static inline void irq_restore(uint32_t primask)
{
    __DMB();
    __set_PRIMASK(primask);
}

static uint8_t ring_fill_locked(void)
{
    if (s_ring_full) {
        return I2S_RING_CHUNKS;
    }
    return (uint8_t)((I2S_RING_CHUNKS + s_wr_idx - s_rd_idx) % I2S_RING_CHUNKS);
}

static void ring_clear(void)
{
    uint32_t pm = irq_save();
    s_rd_idx = 0;
    s_wr_idx = 0;
    s_ring_ready = false;
    s_ring_full = false;
    irq_restore(pm);
}

/* Copy full chunk BEFORE advancing s_wr_idx (caller holds PRIMASK lock). */
static void ring_insert_locked(const void *src)
{
    uint32_t *dst = s_audio_ring + ((uint16_t)s_wr_idx * I2S_CHUNK_WORDS);
    memcpy(dst, src, I2S_FRAME_BYTES);
    __DMB();
    s_wr_idx = (uint8_t)((s_wr_idx + 1U) % I2S_RING_CHUNKS);
}

/* TEF_IQ_MEMORY path: scale each int16 sample with saturation into the ring. */
static void ring_insert_gain_locked(const uint16_t *src)
{
    uint32_t *dst = s_audio_ring + ((uint16_t)s_wr_idx * I2S_CHUNK_WORDS);
    for (uint16_t i = 0; i < I2S_CHUNK_WORDS; i++) {
        uint32_t word;
        memcpy(&word, src + (i * 2U), sizeof(word));
        dst[i] = stm32_audio_gain_word_iq_mem(word);
    }
    __DMB();
    s_wr_idx = (uint8_t)((s_wr_idx + 1U) % I2S_RING_CHUNKS);
}

static uint16_t chunk_peak_u16(const uint16_t *samples)
{
    uint16_t peak = 0;
    for (uint16_t i = 0; i < (I2S_CHUNK_WORDS * 2U); i++) {
        int16_t s = (int16_t)samples[i];
        uint16_t mag = (s < 0) ? (uint16_t)(-(int32_t)s) : (uint16_t)s;
        if (mag > peak) {
            peak = mag;
        }
    }
    return peak;
}

static void ring_push(const uint16_t *half_buf)
{
    const uint8_t half = I2S_RING_CHUNKS / 2U;
    const uint16_t peak = chunk_peak_u16(half_buf);

    /* Protect shared ring indices/flags against higher-priority USB_IRQHandler (prio 0). */
    uint32_t pm = irq_save();
    const uint8_t fill = ring_fill_locked();
#if TEF_ENABLE_DIAG
    s_dma_cb++;
    s_last_peak = peak;
#endif

    if (fill == I2S_RING_CHUNKS) {
        s_rd_idx = (uint8_t)((s_rd_idx + 1U) % I2S_RING_CHUNKS);
        s_ring_full = false;
    } else if (fill > half) {
        uint16_t thr = (uint16_t)(1U << (15U * (fill - half) / half));
        if (peak < thr) {
            irq_restore(pm);
            return;
        }
    }

    if (s_iq_mem_gain) {
        ring_insert_gain_locked(half_buf);
    } else {
        ring_insert_locked(half_buf);
    }

    if ((fill + 1U) < half) {
        uint16_t thr = (uint16_t)(1U << (15U - (15U * fill / half)));
        if (peak < thr) {
            ring_insert_locked(s_silence);
        }
    }

    if (s_wr_idx == s_rd_idx) {
        s_ring_full = true;
    }
    if (!s_ring_ready && ring_fill_locked() >= half) {
        s_ring_ready = true;
    }
    irq_restore(pm);
}

static const uint32_t *ring_pop(void)
{
    uint32_t pm = irq_save();
    if (!s_ring_ready || (!s_ring_full && s_rd_idx == s_wr_idx)) {
        irq_restore(pm);
        return s_silence;
    }
    const uint32_t *ret = s_audio_ring + ((uint16_t)s_rd_idx * I2S_CHUNK_WORDS);
    s_rd_idx = (uint8_t)((s_rd_idx + 1U) % I2S_RING_CHUNKS);
    s_ring_full = false;
    irq_restore(pm);
    return ret;
}

static void i2s_cleanup(void)
{
    HAL_NVIC_DisableIRQ(SPI1_IRQn);
    __HAL_I2S_DISABLE_IT(&s_hi2s1, I2S_IT_ERR);
    HAL_DMA_DeInit(s_hi2s1.hdmarx);
    /* Force-reset SPI1 peripheral to flush STM32F072's 32-bit RX FIFO and
     * channel-side state machine so restart cannot inherit a stale halfword. */
    __HAL_RCC_SPI1_FORCE_RESET();
    __HAL_RCC_SPI1_RELEASE_RESET();
    HAL_GPIO_DeInit(GPIOA, I2S_PIN_WS | I2S_PIN_CK | I2S_PIN_SD);
    __HAL_RCC_SPI1_CLK_DISABLE();
    HAL_NVIC_DisableIRQ(DMA1_Channel2_3_IRQn);
    s_started = false;
}

static bool wait_for_ws(bool high, uint32_t timeout_us)
{
    uint32_t start = micros();
    while (((GPIOA->IDR & I2S_PIN_WS) != 0U) != high) {
        if ((uint32_t)(micros() - start) >= timeout_us) {
            return false;
        }
    }
    return true;
}

/* Tight register-only WS edge wait for IRQ-masked critical sections (no SysTick
 * dependency). 4000 iterations at 48 MHz covers ~500 us (>24 WS frames @ 48 kHz)
 * while remaining strictly bounded if the external clock disappears mid-sync. */
static bool wait_for_ws_fast(bool high)
{
    for (uint32_t i = 0; i < 4000UL; i++) {
        if (((GPIOA->IDR & I2S_PIN_WS) != 0U) == high) {
            return true;
        }
    }
    return false;
}

bool stm32_i2s_start(void)
{
    if (s_started) {
        return true;
    }

    __HAL_RCC_DMA1_CLK_ENABLE();
    HAL_NVIC_SetPriority(DMA1_Channel2_3_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel2_3_IRQn);

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_SPI1_CLK_ENABLE();
    __HAL_RCC_SPI1_FORCE_RESET();
    __HAL_RCC_SPI1_RELEASE_RESET();

    GPIO_InitTypeDef gpio{};
    gpio.Pin = I2S_PIN_WS | I2S_PIN_CK | I2S_PIN_SD;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    gpio.Alternate = GPIO_AF0_SPI1;
    HAL_GPIO_Init(GPIOA, &gpio);

    s_hdma_spi1_rx.Instance = DMA1_Channel2;
    s_hdma_spi1_rx.Init.Direction = DMA_PERIPH_TO_MEMORY;
    s_hdma_spi1_rx.Init.PeriphInc = DMA_PINC_DISABLE;
    s_hdma_spi1_rx.Init.MemInc = DMA_MINC_ENABLE;
    s_hdma_spi1_rx.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    s_hdma_spi1_rx.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    s_hdma_spi1_rx.Init.Mode = DMA_CIRCULAR;
    s_hdma_spi1_rx.Init.Priority = DMA_PRIORITY_LOW;
    HAL_DMA_Init(&s_hdma_spi1_rx);

    __HAL_LINKDMA(&s_hi2s1, hdmarx, s_hdma_spi1_rx);

    s_hi2s1.Instance = SPI1;
    s_hi2s1.Init.Mode = I2S_MODE_SLAVE_RX;
    s_hi2s1.Init.Standard = I2S_STANDARD_PHILIPS;
    s_hi2s1.Init.DataFormat = I2S_DATAFORMAT_16B;
    s_hi2s1.Init.MCLKOutput = I2S_MCLKOUTPUT_DISABLE;
    s_hi2s1.Init.AudioFreq = I2S_AUDIOFREQ_48K;
    s_hi2s1.Init.CPOL = I2S_CPOL_HIGH;

    ring_clear();

    /* Step 1 (IRQs enabled): confirm TEF6686 is actively toggling WS at 48 kHz
     * without blocking USB interrupts for up to 10 ms. */
    if (!wait_for_ws(false, 10000UL) || !wait_for_ws(true, 10000UL)) {
#if TEF_ENABLE_DIAG
        s_ws_timeouts++;
#endif
        i2s_cleanup();
        s_recovery_pending = true;
        s_next_recovery_ms = millis() + 250UL;
        return false;
    }

    /* Step 2: complete HAL_I2S_Init BEFORE the tight WS edge sync so peripheral
     * setup latency (>10.4 us half-frame) cannot slip past the WS HIGH window. */
    bool synced = false;
    for (uint8_t attempt = 0; attempt < 3U && !synced; attempt++) {
        if (attempt > 0U) {
            __HAL_RCC_SPI1_FORCE_RESET();
            __HAL_RCC_SPI1_RELEASE_RESET();
        }
        HAL_I2S_Init(&s_hi2s1);
        __HAL_I2S_CLEAR_OVRFLAG(&s_hi2s1);

        /* Step 3 (RM0091 28.7.3 & Errata 2.13.4, IRQ-masked): wait for a fresh
         * WS rising edge (LOW -> HIGH = start of Right half-frame, 10.4 us window),
         * then enable DMA + I2SE immediately and verify WS is still HIGH with no
         * overrun/frame error. Hardware then locks cleanly onto the next WS falling
         * edge so s_dma_buf[0] is guaranteed to be Left channel (no 1-halfword slip). */
        uint32_t pm = irq_save();
        if (wait_for_ws_fast(false) && wait_for_ws_fast(true)) {
            HAL_StatusTypeDef rc = HAL_I2S_Receive_DMA(&s_hi2s1, s_dma_buf, I2S_DMA_HALFWORDS);
            bool ws_still_high = (GPIOA->IDR & I2S_PIN_WS) != 0U;
            bool sr_clean = (SPI1->SR & (SPI_SR_OVR | SPI_SR_FRE)) == 0U;
            if (rc == HAL_OK && ws_still_high && sr_clean) {
                HAL_NVIC_SetPriority(SPI1_IRQn, 1, 0);
                HAL_NVIC_EnableIRQ(SPI1_IRQn);
                __HAL_I2S_ENABLE_IT(&s_hi2s1, I2S_IT_ERR);
                s_started = true;
                s_recovery_pending = false;
                s_next_recovery_ms = 0;
                synced = true;
            } else {
                HAL_I2S_DMAStop(&s_hi2s1);
                __HAL_I2S_CLEAR_OVRFLAG(&s_hi2s1);
                HAL_I2S_DeInit(&s_hi2s1);
            }
        }
        irq_restore(pm);
    }

    if (!synced) {
#if TEF_ENABLE_DIAG
        s_ws_timeouts++;
#endif
        i2s_cleanup();
        s_recovery_pending = true;
        s_next_recovery_ms = millis() + 250UL;
        return false;
    }

    return true;
}

void stm32_i2s_stop(void)
{
    s_recovery_pending = false;
    s_next_recovery_ms = 0;
    if (!s_started) {
        return;
    }
    HAL_I2S_DMAStop(&s_hi2s1);
    __HAL_I2S_CLEAR_OVRFLAG(&s_hi2s1);
    ring_clear();
    HAL_I2S_DeInit(&s_hi2s1);
    i2s_cleanup();
}

void stm32_i2s_request_restart(void)
{
    s_recovery_pending = true;
    s_next_recovery_ms = 0;
}

void stm32_i2s_set_iq_mem_gain(bool enable)
{
    s_iq_mem_gain = enable;
}

void stm32_i2s_loop(void)
{
    if (!s_recovery_pending) {
        return;
    }
    if (s_next_recovery_ms != 0U && (int32_t)(millis() - s_next_recovery_ms) < 0) {
        return;
    }
    s_recovery_pending = false;
    if (s_started) {
        stm32_i2s_stop();
    }
    if (stm32_i2s_start()) {
        s_next_recovery_ms = 0;
    } else {
        s_recovery_pending = true;
        s_next_recovery_ms = millis() + 500UL;
    }
}

void stm32_i2s_get_diag(stm32_i2s_diag_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    __HAL_RCC_GPIOA_CLK_ENABLE();
    uint32_t idr = GPIOA->IDR;
    out->started = s_started;
    out->uac_alt = s_uac_alt;
    out->pins = (uint8_t)(((idr & I2S_PIN_WS) ? 1U : 0U) |
                          ((idr & I2S_PIN_CK) ? 2U : 0U) |
                          ((idr & I2S_PIN_SD) ? 4U : 0U));
#if TEF_ENABLE_DIAG
    out->last_peak = s_last_peak;
    out->ws_timeouts = s_ws_timeouts;
    out->dma_cnt = s_dma_cb;
    out->uac_tx_cnt = s_usb_cb;
    out->ovr_err = s_ovr_err;
#endif
}

void stm32_i2s_print_diag(void)
{
#if TEF_ENABLE_DIAG
    usb_cdc_puts("DI2S,");
    usb_cdc_put_u32(s_started ? 1U : 0U);
    usb_cdc_putc(',');
    usb_cdc_put_u32(s_dma_cb);
    usb_cdc_putc(',');
    usb_cdc_put_u32(s_usb_cb);
    usb_cdc_putc(',');
    usb_cdc_put_u32(s_ovr_err);
    usb_cdc_putc(',');
    usb_cdc_put_u32(s_last_peak);
    usb_cdc_putc('\n');
#endif
}

extern "C" void DMA1_Channel2_3_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&s_hdma_spi1_rx);
}

extern "C" void SPI1_IRQHandler(void)
{
    HAL_I2S_IRQHandler(&s_hi2s1);
}

extern "C" void HAL_I2S_ErrorCallback(I2S_HandleTypeDef *hi2s)
{
    /* Mask I2S_IT_ERR immediately so an active OVR flag cannot re-enter this
     * ISR in a storm before stm32_i2s_loop() runs Stop/Clear/Start recovery
     * (which re-enables I2S_IT_ERR on restart). */
    __HAL_I2S_DISABLE_IT(hi2s, I2S_IT_ERR);
    __HAL_I2S_CLEAR_OVRFLAG(hi2s);
#if TEF_ENABLE_DIAG
    s_ovr_err++;
#endif
    s_recovery_pending = true;
}

extern "C" void HAL_I2S_RxHalfCpltCallback(I2S_HandleTypeDef *hi2s)
{
    (void)hi2s;
    ring_push(s_dma_buf);
}

extern "C" void HAL_I2S_RxCpltCallback(I2S_HandleTypeDef *hi2s)
{
    (void)hi2s;
    ring_push(s_dma_buf + (I2S_DMA_HALFWORDS / 2U));
}

extern "C" bool tud_audio_tx_done_isr(uint8_t rhport, uint16_t n_bytes_sent,
                                      uint8_t func_id, uint8_t ep_in,
                                      uint8_t cur_alt_setting)
{
    (void)rhport;
    (void)n_bytes_sent;
    (void)func_id;
    (void)ep_in;
    (void)cur_alt_setting;

#if TEF_ENABLE_DIAG
    s_usb_cb++;
#endif
    tud_audio_write(ring_pop(), I2S_FRAME_BYTES);
    return true;
}

extern "C" bool tud_audio_set_itf_cb(uint8_t rhport,
                                     tusb_control_request_t const *p_request)
{
    (void)rhport;
    /* Track host streaming alt-setting only; never write ep_in_ff from PendSV
     * (prio 1) because TinyUSB already primed EP 0x81 and USB_IRQHandler (prio 0)
     * owns ep_in_ff exclusively via tud_audio_tx_done_isr(). */
    s_uac_alt = (uint8_t)tu_u16_low(p_request->wValue);
    return true;
}

extern "C" bool tud_audio_set_itf_close_ep_cb(uint8_t rhport,
                                              tusb_control_request_t const *p_request)
{
    (void)rhport;
    (void)p_request;
    s_uac_alt = 0;
    return true;
}
