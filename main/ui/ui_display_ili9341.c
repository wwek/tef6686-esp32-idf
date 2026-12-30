// Native ESP-IDF ILI9341 320x240 SPI display driver implementing ui_display_ops_t.
// Uses esp_lcd panel IO with IRAM on_color_trans_done semaphore sync for
// zero-tearing ping-pong DMA transfers, LEDC PWM backlight, and sleep/wake.
#include "ui_display.h"

#include "board_config.h"
#include "ui_gfx.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_io.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <inttypes.h>

static const char *TAG = "ui_ili9341";

#define ILI9341_CMD_SWRESET     0x01
#define ILI9341_CMD_SLPIN       0x10
#define ILI9341_CMD_SLPOUT      0x11
#define ILI9341_CMD_INVOFF      0x20
#define ILI9341_CMD_INVON       0x21
#define ILI9341_CMD_GAMMASET    0x26
#define ILI9341_CMD_DISPOFF     0x28
#define ILI9341_CMD_DISPON      0x29
#define ILI9341_CMD_CASET       0x2A
#define ILI9341_CMD_RASET       0x2B
#define ILI9341_CMD_RAMWR       0x2C
#define ILI9341_CMD_MADCTL      0x36
#define ILI9341_CMD_PIXFMT      0x3A
#define ILI9341_CMD_FRMCTR1     0xB1
#define ILI9341_CMD_DFUNCTR     0xB6
#define ILI9341_CMD_PWCTR1      0xC0
#define ILI9341_CMD_PWCTR2      0xC1
#define ILI9341_CMD_VMCTR1      0xC5
#define ILI9341_CMD_VMCTR2      0xC7
#define ILI9341_CMD_PWCTRA      0xCB
#define ILI9341_CMD_PWCTRB      0xCF
#define ILI9341_CMD_GMCTRP1     0xE0
#define ILI9341_CMD_GMCTRN1     0xE1
#define ILI9341_CMD_TIMCTRA     0xE8
#define ILI9341_CMD_TIMCTRB     0xEA
#define ILI9341_CMD_PWRSEQ      0xED
#define ILI9341_CMD_3GAMMA      0xF2
#define ILI9341_CMD_PUMPRATIO   0xF7

// MADCTL bits: MY=0x80, MX=0x40, MV=0x20, BGR=0x08
static const uint8_t s_madctl_by_rot[4] = {
    0x28, // 0: Landscape 0 deg (320x240, BGR)
    0xE8, // 1: Landscape 180 deg (inverted, DP-666 default)
    0x68, // 2: Landscape X-mirrored
    0xA8, // 3: Landscape Y-mirrored
};

#define UI_BL_LEDC_TIMER        LEDC_TIMER_0
#define UI_BL_LEDC_MODE         LEDC_LOW_SPEED_MODE
#define UI_BL_LEDC_CHANNEL      LEDC_CHANNEL_0
#define UI_BL_LEDC_DUTY_RES     LEDC_TIMER_10_BIT
#define UI_BL_LEDC_MAX_DUTY     ((1U << 10) - 1U)

static esp_lcd_panel_io_handle_t s_io;
static SemaphoreHandle_t s_tx_done_sem;
static volatile bool s_tx_inflight;
static bool s_bl_ready;
static bool s_mute_ready;
static bool s_sleeping;

typedef struct {
    uint8_t cmd;
    uint8_t data[16];
    uint8_t len;
    uint16_t delay_ms;
} ili_init_cmd_t;

static const ili_init_cmd_t s_ili9341_init_seq[] = {
    { ILI9341_CMD_PWCTRB,    {0x00, 0xC1, 0x30}, 3, 0 },
    { ILI9341_CMD_PWRSEQ,    {0x64, 0x03, 0x12, 0x81}, 4, 0 },
    { ILI9341_CMD_TIMCTRA,   {0x85, 0x00, 0x78}, 3, 0 },
    { ILI9341_CMD_PWCTRA,    {0x39, 0x2C, 0x00, 0x34, 0x02}, 5, 0 },
    { ILI9341_CMD_PUMPRATIO, {0x20}, 1, 0 },
    { ILI9341_CMD_TIMCTRB,   {0x00, 0x00}, 2, 0 },
    { ILI9341_CMD_PWCTR1,    {0x23}, 1, 0 },
    { ILI9341_CMD_PWCTR2,    {0x10}, 1, 0 },
    { ILI9341_CMD_VMCTR1,    {0x3E, 0x28}, 2, 0 },
    { ILI9341_CMD_VMCTR2,    {0x86}, 1, 0 },
    { ILI9341_CMD_PIXFMT,    {0x55}, 1, 0 }, // 16-bit RGB565
    { ILI9341_CMD_FRMCTR1,   {0x00, 0x18}, 2, 0 },
    { ILI9341_CMD_DFUNCTR,   {0x08, 0x82, 0x27}, 3, 0 },
    { ILI9341_CMD_3GAMMA,    {0x00}, 1, 0 },
    { ILI9341_CMD_GAMMASET,  {0x01}, 1, 0 },
    { ILI9341_CMD_GMCTRP1,   {0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1,
                              0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00}, 15, 0 },
    { ILI9341_CMD_GMCTRN1,   {0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1,
                              0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F}, 15, 0 },
    { ILI9341_CMD_SLPOUT,    {0}, 0, 120 },
    { ILI9341_CMD_DISPON,    {0}, 0, 20 },
};

static bool IRAM_ATTR lcd_color_trans_done_cb(esp_lcd_panel_io_handle_t panel_io,
                                              esp_lcd_panel_io_event_data_t *edata,
                                              void *user_ctx)
{
    (void)panel_io;
    (void)edata;
    (void)user_ctx;
    BaseType_t higher_prio_woken = pdFALSE;
    if (s_tx_done_sem != NULL) {
        xSemaphoreGiveFromISR(s_tx_done_sem, &higher_prio_woken);
    }
    return higher_prio_woken == pdTRUE;
}

static esp_err_t ili_set_backlight(uint8_t pct)
{
    if (!s_bl_ready) {
        return ESP_OK;
    }
    if (pct > 100U) {
        pct = 100U;
    }
    uint32_t duty = ((uint32_t)pct * UI_BL_LEDC_MAX_DUTY) / 100U;
    esp_err_t err = ledc_set_duty(UI_BL_LEDC_MODE, UI_BL_LEDC_CHANNEL, duty);
    if (err == ESP_OK) {
        err = ledc_update_duty(UI_BL_LEDC_MODE, UI_BL_LEDC_CHANNEL);
    }
    return err;
}

static void init_backlight_pwm(uint8_t pct)
{
    if (BOARD_UI_TFT_BL_PIN < 0) {
        return;
    }
    ledc_timer_config_t timer_cfg = {
        .speed_mode = UI_BL_LEDC_MODE,
        .duty_resolution = UI_BL_LEDC_DUTY_RES,
        .timer_num = UI_BL_LEDC_TIMER,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    if (ledc_timer_config(&timer_cfg) != ESP_OK) {
        ESP_LOGW(TAG, "backlight LEDC timer init failed");
        return;
    }
    ledc_channel_config_t ch_cfg = {
        .gpio_num = BOARD_UI_TFT_BL_PIN,
        .speed_mode = UI_BL_LEDC_MODE,
        .channel = UI_BL_LEDC_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = UI_BL_LEDC_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    if (ledc_channel_config(&ch_cfg) != ESP_OK) {
        ESP_LOGW(TAG, "backlight LEDC channel init failed");
        return;
    }
    s_bl_ready = true;
    (void)ili_set_backlight(pct);
}

static void init_mute_pin(void)
{
    if (BOARD_UI_MUTE_PIN < 0) {
        return;
    }
    gpio_config_t io_cfg = {
        .pin_bit_mask = (1ULL << (uint32_t)BOARD_UI_MUTE_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    if (gpio_config(&io_cfg) == ESP_OK) {
        s_mute_ready = true;
        // High = active / unmuted on PE5PVB & DP-666 reference hardware.
        gpio_set_level((gpio_num_t)BOARD_UI_MUTE_PIN, 1);
    }
}

static void ili_wait_done(void)
{
    if (!s_tx_inflight || s_tx_done_sem == NULL) {
        return;
    }
    if (xSemaphoreTake(s_tx_done_sem, pdMS_TO_TICKS(200)) != pdTRUE) {
        ESP_LOGW(TAG, "timed out waiting for LCD color DMA completion");
    }
    s_tx_inflight = false;
}

static esp_err_t ili_set_rotation(uint8_t rotation)
{
    if (s_io == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    ili_wait_done();
    uint8_t madctl = s_madctl_by_rot[rotation & 0x03U];
    return esp_lcd_panel_io_tx_param(s_io, ILI9341_CMD_MADCTL, &madctl, 1);
}

static esp_err_t ili_init(uint8_t rotation, uint8_t backlight_pct)
{
    init_mute_pin();

    spi_host_device_t host = (BOARD_UI_SPI_HOST == 1) ? SPI2_HOST : SPI3_HOST;
    spi_bus_config_t bus_cfg = {
        .mosi_io_num = BOARD_UI_TFT_MOSI_PIN,
        .miso_io_num = -1,
        .sclk_io_num = BOARD_UI_TFT_SCLK_PIN,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = UI_GFX_SCREEN_W * UI_GFX_BAND_H * (int)sizeof(uint16_t) + 64,
    };
    esp_err_t err = spi_bus_initialize(host, &bus_cfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "SPI bus init failed: %s", esp_err_to_name(err));
        return err;
    }

    if (s_tx_done_sem == NULL) {
        s_tx_done_sem = xSemaphoreCreateBinary();
        if (s_tx_done_sem == NULL) {
            ESP_LOGE(TAG, "failed to create LCD DMA sync semaphore");
            return ESP_ERR_NO_MEM;
        }
    }
    s_tx_inflight = false;
    s_sleeping = false;

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = BOARD_UI_TFT_DC_PIN,
        .cs_gpio_num = BOARD_UI_TFT_CS_PIN,
        .pclk_hz = (int)BOARD_UI_TFT_SPI_HZ,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 2,
        .on_color_trans_done = lcd_color_trans_done_cb,
    };
    err = esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)host, &io_cfg, &s_io);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_lcd SPI panel IO init failed: %s", esp_err_to_name(err));
        return err;
    }

    if (BOARD_UI_TFT_RST_PIN >= 0) {
        gpio_config_t rst_cfg = {
            .pin_bit_mask = (1ULL << (uint32_t)BOARD_UI_TFT_RST_PIN),
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        (void)gpio_config(&rst_cfg);
        gpio_set_level((gpio_num_t)BOARD_UI_TFT_RST_PIN, 0);
        vTaskDelay(pdMS_TO_TICKS(15));
        gpio_set_level((gpio_num_t)BOARD_UI_TFT_RST_PIN, 1);
        vTaskDelay(pdMS_TO_TICKS(120));
    } else {
        (void)esp_lcd_panel_io_tx_param(s_io, ILI9341_CMD_SWRESET, NULL, 0);
        vTaskDelay(pdMS_TO_TICKS(120));
    }

    for (size_t i = 0; i < sizeof(s_ili9341_init_seq) / sizeof(s_ili9341_init_seq[0]); i++) {
        const ili_init_cmd_t *c = &s_ili9341_init_seq[i];
        err = esp_lcd_panel_io_tx_param(s_io, c->cmd, c->len ? c->data : NULL, c->len);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "ILI9341 cmd 0x%02X failed: %s", c->cmd, esp_err_to_name(err));
            return err;
        }
        if (c->delay_ms > 0) {
            vTaskDelay(pdMS_TO_TICKS(c->delay_ms));
        }
    }

    // DP-666 ILI9341 glass uses inverted color polarity relative to PE5PVB.
    err = esp_lcd_panel_io_tx_param(s_io,
                                    BOARD_UI_TFT_INVERT ? ILI9341_CMD_INVON : ILI9341_CMD_INVOFF,
                                    NULL, 0);
    if (err != ESP_OK) {
        return err;
    }

    err = ili_set_rotation(rotation);
    if (err != ESP_OK) {
        return err;
    }

    init_backlight_pwm(backlight_pct);
    ESP_LOGI(TAG, "ILI9341 ready (320x240, host=%d, clk=%" PRIu32 " Hz, BL=%u%%, rot=%u, inv=%d)",
             (int)host, BOARD_UI_TFT_SPI_HZ, (unsigned)backlight_pct,
             (unsigned)rotation, BOARD_UI_TFT_INVERT);
    return ESP_OK;
}

static esp_err_t ili_flush_rect(int16_t x0, int16_t y0, int16_t w, int16_t h, const uint16_t *pixels)
{
    if (s_io == NULL || pixels == NULL ||
        x0 < 0 || y0 < 0 || w <= 0 || h <= 0 ||
        (x0 + w) > UI_GFX_SCREEN_W || (y0 + h) > UI_GFX_SCREEN_H) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_sleeping) {
        return ESP_OK;
    }

    ili_wait_done();

    uint16_t xs = (uint16_t)x0;
    uint16_t xe = (uint16_t)(x0 + w - 1);
    uint16_t ys = (uint16_t)y0;
    uint16_t ye = (uint16_t)(y0 + h - 1);

    uint8_t caset[4] = {
        (uint8_t)(xs >> 8), (uint8_t)(xs & 0xFFU),
        (uint8_t)(xe >> 8), (uint8_t)(xe & 0xFFU),
    };
    uint8_t raset[4] = {
        (uint8_t)(ys >> 8), (uint8_t)(ys & 0xFFU),
        (uint8_t)(ye >> 8), (uint8_t)(ye & 0xFFU),
    };

    esp_err_t err = esp_lcd_panel_io_tx_param(s_io, ILI9341_CMD_CASET, caset, sizeof(caset));
    if (err != ESP_OK) {
        return err;
    }
    err = esp_lcd_panel_io_tx_param(s_io, ILI9341_CMD_RASET, raset, sizeof(raset));
    if (err != ESP_OK) {
        return err;
    }
    // Drain any stale token left by a late ISR after a previous timeout.
    if (s_tx_done_sem != NULL) {
        (void)xSemaphoreTake(s_tx_done_sem, 0);
    }
    s_tx_inflight = true;
    err = esp_lcd_panel_io_tx_color(s_io, ILI9341_CMD_RAMWR, pixels,
                                    (size_t)w * (size_t)h * sizeof(uint16_t));
    if (err != ESP_OK) {
        s_tx_inflight = false;
    }
    return err;
}

static esp_err_t ili_sleep(void)
{
    if (s_io == NULL || s_sleeping) {
        return ESP_OK;
    }
    ili_wait_done();
    (void)ili_set_backlight(0U);
    (void)esp_lcd_panel_io_tx_param(s_io, ILI9341_CMD_DISPOFF, NULL, 0);
    esp_err_t err = esp_lcd_panel_io_tx_param(s_io, ILI9341_CMD_SLPIN, NULL, 0);
    s_sleeping = true;
    return err;
}

static esp_err_t ili_wake(uint8_t backlight_pct)
{
    if (s_io == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_sleeping) {
        (void)esp_lcd_panel_io_tx_param(s_io, ILI9341_CMD_SLPOUT, NULL, 0);
        vTaskDelay(pdMS_TO_TICKS(120));
        (void)esp_lcd_panel_io_tx_param(s_io, ILI9341_CMD_DISPON, NULL, 0);
        s_sleeping = false;
    }
    return ili_set_backlight(backlight_pct);
}

static void ili_set_amp_mute(bool muted)
{
    if (!s_mute_ready) {
        return;
    }
    gpio_set_level((gpio_num_t)BOARD_UI_MUTE_PIN, muted ? 0 : 1);
}

static void ili_deinit(void)
{
    ili_wait_done();
    (void)ili_set_backlight(0U);
    if (s_io != NULL) {
        (void)esp_lcd_panel_io_del(s_io);
        s_io = NULL;
    }
    s_sleeping = false;
}

static const ui_display_ops_t s_ili9341_ops = {
    .name = "ili9341_spi",
    .width = UI_GFX_SCREEN_W,
    .height = UI_GFX_SCREEN_H,
    .init = ili_init,
    .set_rotation = ili_set_rotation,
    .set_backlight = ili_set_backlight,
    .flush_rect = ili_flush_rect,
    .wait_done = ili_wait_done,
    .sleep = ili_sleep,
    .wake = ili_wake,
    .set_amp_mute = ili_set_amp_mute,
    .deinit = ili_deinit,
};

const ui_display_ops_t *board_ui_get_display_ops(void)
{
    return &s_ili9341_ops;
}
