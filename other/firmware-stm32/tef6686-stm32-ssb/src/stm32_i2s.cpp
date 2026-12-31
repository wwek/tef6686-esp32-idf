#include "stm32_i2s.h"
#include "stm32_usb_cdc.h"
#include "../Config.h"
#include <Arduino.h>
#include <stm32f0xx_hal.h>
#include <tusb.h>

#define I2S_PIN_WS GPIO_PIN_4
#define I2S_PIN_CK GPIO_PIN_5
#define I2S_PIN_SD GPIO_PIN_7

/* 48 kHz * 2 ch * 2 bytes / 1000 ms = 192 bytes/ms = 48 stereo frames. */
#define I2S_FRAME_BYTES  192U
#define I2S_CHUNK_WORDS  (I2S_FRAME_BYTES / 4U)
#define I2S_DMA_HALFWORDS (I2S_FRAME_BYTES)
#define I2S_RING_CHUNKS  10U

static I2S_HandleTypeDef s_hi2s1;
static DMA_HandleTypeDef s_hdma_spi1_rx;

static uint16_t s_dma_buf[I2S_DMA_HALFWORDS];
static uint32_t s_audio_ring[I2S_RING_CHUNKS * I2S_CHUNK_WORDS];
static const uint32_t s_silence[I2S_CHUNK_WORDS] = {0};

static volatile uint8_t s_rd_idx = 0;
static volatile uint8_t s_wr_idx = 0;
static volatile bool s_ring_ready = false;
static volatile bool s_ring_full = false;

static bool s_started = false;
static volatile bool s_recovery_pending = false;
static uint32_t s_next_recovery_ms = 0;

#if TEF_ENABLE_DIAG
static volatile uint32_t s_dma_cb = 0;
static volatile uint32_t s_usb_cb = 0;
static volatile uint32_t s_ovr_err = 0;
static volatile uint16_t s_last_peak = 0;
#endif

static uint8_t ring_fill(void)
{
    if (s_ring_full) {
        return I2S_RING_CHUNKS;
    }
    return (uint8_t)((I2S_RING_CHUNKS + s_wr_idx - s_rd_idx) % I2S_RING_CHUNKS);
}

static void ring_clear(void)
{
    __disable_irq();
    s_rd_idx = 0;
    s_wr_idx = 0;
    s_ring_ready = false;
    s_ring_full = false;
    __enable_irq();
}

static void ring_insert(const uint32_t *src)
{
    uint32_t *dst = s_audio_ring + ((uint16_t)s_wr_idx * I2S_CHUNK_WORDS);
    s_wr_idx = (uint8_t)((s_wr_idx + 1U) % I2S_RING_CHUNKS);
    for (uint8_t i = 0; i < I2S_CHUNK_WORDS; i++) {
        dst[i] = src[i];
    }
}

static uint16_t chunk_peak(const uint32_t *data)
{
    uint16_t peak = 0;
    for (uint8_t i = 0; i < I2S_CHUNK_WORDS; i++) {
        int16_t a = (int16_t)(data[i] >> 16U);
        int16_t b = (int16_t)data[i];
        uint16_t ma = (uint16_t)(a < 0 ? -a : a);
        uint16_t mb = (uint16_t)(b < 0 ? -b : b);
        if (ma > peak) peak = ma;
        if (mb > peak) peak = mb;
    }
    return peak;
}

static void ring_push(const uint32_t *data)
{
    const uint8_t half = I2S_RING_CHUNKS / 2U;
    const uint8_t fill = ring_fill();
    const uint16_t peak = chunk_peak(data);
#if TEF_ENABLE_DIAG
    s_dma_cb++;
    s_last_peak = peak;
#endif

    if (fill == I2S_RING_CHUNKS) {
        s_rd_idx = (uint8_t)((s_rd_idx + 1U) % I2S_RING_CHUNKS);
    } else if (fill > half) {
        uint16_t thr = (uint16_t)(1U << (15U * (fill - half) / half));
        if (peak < thr) {
            return;
        }
    }

    ring_insert(data);

    if ((fill + 1U) < half) {
        uint16_t thr = (uint16_t)(1U << (15U - (15U * fill / half)));
        if (peak < thr) {
            ring_insert(s_silence);
        }
    }

    if (s_wr_idx == s_rd_idx) {
        s_ring_full = true;
    }
    if (!s_ring_ready && s_wr_idx >= half) {
        s_ring_ready = true;
    }
}

static const uint32_t *ring_pop(void)
{
    if (!s_ring_ready || (!s_ring_full && s_rd_idx == s_wr_idx)) {
        return s_silence;
    }
    const uint32_t *ret = s_audio_ring + ((uint16_t)s_rd_idx * I2S_CHUNK_WORDS);
    s_rd_idx = (uint8_t)((s_rd_idx + 1U) % I2S_RING_CHUNKS);
    s_ring_full = false;
    return ret;
}

static void i2s_cleanup(void)
{
    HAL_NVIC_DisableIRQ(SPI1_IRQn);
    __HAL_I2S_DISABLE_IT(&s_hi2s1, I2S_IT_ERR);
    HAL_DMA_DeInit(s_hi2s1.hdmarx);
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

    GPIO_InitTypeDef gpio = {0};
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

    /* STM32F072 Errata 2.13.4: wait for WS rising edge before enabling slave I2S. */
    if (!wait_for_ws(false, 2000UL) || !wait_for_ws(true, 2000UL)) {
        i2s_cleanup();
        return false;
    }

    __disable_irq();
    HAL_I2S_Init(&s_hi2s1);
    HAL_I2S_Receive_DMA(&s_hi2s1, s_dma_buf, I2S_DMA_HALFWORDS);
    HAL_NVIC_SetPriority(SPI1_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(SPI1_IRQn);
    __HAL_I2S_ENABLE_IT(&s_hi2s1, I2S_IT_ERR);
    s_started = true;
    __enable_irq();

    return true;
}

void stm32_i2s_stop(void)
{
    if (!s_started) {
        return;
    }
    HAL_I2S_DMAStop(&s_hi2s1);
    __HAL_I2S_CLEAR_OVRFLAG(&s_hi2s1);
    ring_clear();
    HAL_I2S_DeInit(&s_hi2s1);
    i2s_cleanup();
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
    stm32_i2s_stop();
    if (stm32_i2s_start()) {
        s_next_recovery_ms = 0;
    } else {
        s_recovery_pending = true;
        s_next_recovery_ms = millis() + 1000UL;
    }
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
    (void)hi2s;
#if TEF_ENABLE_DIAG
    s_ovr_err++;
#endif
    s_recovery_pending = true;
}

extern "C" void HAL_I2S_RxHalfCpltCallback(I2S_HandleTypeDef *hi2s)
{
    (void)hi2s;
    ring_push((const uint32_t *)s_dma_buf);
}

extern "C" void HAL_I2S_RxCpltCallback(I2S_HandleTypeDef *hi2s)
{
    (void)hi2s;
    ring_push((const uint32_t *)(s_dma_buf + (I2S_DMA_HALFWORDS / 2U)));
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
    uint8_t alt = (uint8_t)tu_u16_low(p_request->wValue);
    if (alt == 1U) {
        tud_audio_write(ring_pop(), I2S_FRAME_BYTES);
    }
    return true;
}
