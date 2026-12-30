// Deepelec DP-666 Layer 2 input adapter.
// Combines the shared rotary encoder + 4 GPIO buttons + battery ADC base with
// the DP-666 PCA9555 (I2C 0x20, INT GPIO 14) 12-key numeric keypad, sharing
// the TEF6686 I2C bus mutex via tef6686_i2c_* helpers.
#include "board_pins.h"
#include "board_config.h"
#include "tef6686.h"
#include "ui_action.h"
#include "ui_input.h"
#include "ui_input_logic.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "dp666_input";

#define DP666_KEYPAD_MIN_INT_MS     10U
#define DP666_KEYPAD_POLL_MS        25U
#define DP666_KEYPAD_BACKOFF_MED_MS 500U
#define DP666_KEYPAD_BACKOFF_MAX_MS 2000U
#define DP666_FAIL_MED_THRESHOLD    5U
#define DP666_FAIL_MAX_THRESHOLD    10U

static void *s_pca_dev;
static bool s_pca_present;
static ui_pca9555_sm_t s_pca_sm;
static uint32_t s_last_poll_ms;
static uint8_t s_pca_fail_streak;

static bool pca9555_read_port(uint16_t *out_raw)
{
    if (!s_pca_present || s_pca_dev == NULL || out_raw == NULL) {
        return false;
    }
    uint8_t reg = DP666_PCA9555_REG_INPUT0;
    uint8_t rx[2] = {0};
    esp_err_t err = tef6686_i2c_bus_transmit_receive(s_pca_dev, &reg, 1, rx, sizeof(rx), 30);
    if (err != ESP_OK) {
        return false;
    }
    *out_raw = (uint16_t)rx[0] | ((uint16_t)rx[1] << 8);
    return true;
}

static void dp666_keypad_init(void)
{
    ui_pca9555_sm_init(&s_pca_sm);
    s_pca_present = false;
    s_last_poll_ms = 0;
    s_pca_fail_streak = 0;

    if (BOARD_UI_EXT_IRQ_PIN >= 0) {
        gpio_config_t irq_cfg = {
            .pin_bit_mask = (1ULL << (uint32_t)BOARD_UI_EXT_IRQ_PIN),
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        (void)gpio_config(&irq_cfg);
    }

    esp_err_t err = tef6686_i2c_add_bus_device(DP666_PCA9555_I2C_ADDR, 400000U, &s_pca_dev);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "PCA9555 bus add failed (%s); DP-666 keypad disabled", esp_err_to_name(err));
        s_pca_dev = NULL;
        return;
    }

    // Configure all 16 PCA9555 pins as inputs (matching PE5PVB setup).
    uint8_t cfg_cmd[3] = { DP666_PCA9555_REG_CONFIG0, 0xFF, 0xFF };
    err = tef6686_i2c_bus_transmit(s_pca_dev, cfg_cmd, sizeof(cfg_cmd), 50);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "PCA9555 @ 0x%02X not detected (%s)", DP666_PCA9555_I2C_ADDR, esp_err_to_name(err));
        s_pca_dev = NULL;
        return;
    }

    s_pca_present = true;
    vTaskDelay(pdMS_TO_TICKS(50));

    // Discard one sample to clear pending INT and learn hardware rest levels.
    uint16_t raw = 0;
    if (pca9555_read_port(&raw)) {
        uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);
        (void)ui_pca9555_sm_update(&s_pca_sm, raw, now_ms);
        ESP_LOGI(TAG, "DP-666 PCA9555 keypad ready @ 0x%02X (rest=0x%04X)",
                 DP666_PCA9555_I2C_ADDR, (unsigned)raw);
    }
}

static esp_err_t dp666_input_init(void)
{
    esp_err_t err = ui_input_hw_init();
    dp666_keypad_init();
    return err;
}

static void dp666_poll_actions(ui_input_context_t ctx, ui_action_batch_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));

    // 1. Common rotary encoder + 4 physical GPIO buttons
    ui_input_raw_poll_t raw;
    ui_input_hw_poll_raw(&raw);
    ui_input_hw_map_common_actions(ctx, &raw, out);

    // 2. DP-666 PCA9555 I2C 12-key numeric keypad with INT rate-limiting and
    //    consecutive-failure backoff to avoid starving TEF6686 I2C traffic.
    if (!s_pca_present) {
        return;
    }
    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);
    uint32_t elapsed_ms = now_ms - s_last_poll_ms;

    uint32_t required_ms = DP666_KEYPAD_POLL_MS;
    if (s_pca_fail_streak >= DP666_FAIL_MAX_THRESHOLD) {
        required_ms = DP666_KEYPAD_BACKOFF_MAX_MS;
    } else if (s_pca_fail_streak >= DP666_FAIL_MED_THRESHOLD) {
        required_ms = DP666_KEYPAD_BACKOFF_MED_MS;
    } else {
        bool irq_low = (BOARD_UI_EXT_IRQ_PIN >= 0) &&
                       (gpio_get_level((gpio_num_t)BOARD_UI_EXT_IRQ_PIN) == 0);
        if (irq_low) {
            // Even if INT is stuck low, enforce a minimum spacing to protect I2C.
            required_ms = DP666_KEYPAD_MIN_INT_MS;
        }
    }

    if (elapsed_ms < required_ms) {
        return;
    }

    s_last_poll_ms = now_ms;
    uint16_t port = 0;
    if (pca9555_read_port(&port)) {
        if (s_pca_fail_streak >= DP666_FAIL_MED_THRESHOLD) {
            ESP_LOGI(TAG, "PCA9555 I2C link recovered after %u failures", (unsigned)s_pca_fail_streak);
        }
        s_pca_fail_streak = 0U;
        ui_action_t act = ui_pca9555_sm_update(&s_pca_sm, port, now_ms);
        if (act != UI_ACT_NONE) {
            ui_action_batch_push(out, act, 0);
        }
    } else {
        if (s_pca_fail_streak < 255U) {
            s_pca_fail_streak++;
        }
        if (s_pca_fail_streak == DP666_FAIL_MED_THRESHOLD ||
            s_pca_fail_streak == DP666_FAIL_MAX_THRESHOLD) {
            ESP_LOGW(TAG, "PCA9555 I2C read failed (%u consecutive), backing off",
                     (unsigned)s_pca_fail_streak);
        }
    }
}

static const ui_input_ops_t s_dp666_input_ops = {
    .name = "dp666_gpio_pca9555",
    .init = dp666_input_init,
    .poll_actions = dp666_poll_actions,
    .sample_battery = ui_input_hw_sample_battery,
};

const ui_input_ops_t *board_ui_get_input_ops(void)
{
    return &s_dp666_input_ops;
}
