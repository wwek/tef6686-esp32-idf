// Attaky Radio Series (ESP32-S3) Layer 2 input & touch adapter.
// Status: Experimental / Untested on physical hardware.
// Drives the auxiliary I2C bus (I2C_NUM_1, SDA=GPIO2, SCL=GPIO1) for:
//   - AW9523 @ 0x59 (8-key input matrix + FT6636 reset on P13)
//   - FT6636 @ 0x38 (capacitive touch via ui_touch_ops_t)
//   - INA219 @ 0x44 or MAX17048 @ 0x36 (optional battery fuel gauge)
// plus the direct BW GPIO button on GPIO 38.
#include "board_config.h"
#include "ui_action.h"
#include "ui_input.h"
#include "ui_touch.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "attaky_input";

#define ATTAKY_MAIN_SDA         2
#define ATTAKY_MAIN_SCL         1
#define ATTAKY_I2C_FREQ_HZ      400000U

#define ATTAKY_AW9523_ADDR      0x59U
#define ATTAKY_FT6636_ADDR      0x38U
#define ATTAKY_INA219_ADDR      0x44U
#define ATTAKY_MAX17048_ADDR    0x36U

#define ATTAKY_KEY_DOWN         0U
#define ATTAKY_KEY_LEFT         1U
#define ATTAKY_KEY_SELECT       2U
#define ATTAKY_KEY_RIGHT        3U
#define ATTAKY_KEY_UP           4U
#define ATTAKY_KEY_L1           5U // MODE
#define ATTAKY_KEY_R1           6U // BAND
#define ATTAKY_KEY_POWER        7U

#define ATTAKY_POLL_MS          25U
#define ATTAKY_BACKOFF_MS       1000U
#define ATTAKY_FAIL_THRESHOLD   8U

static i2c_master_bus_handle_t s_aux_bus;
static i2c_master_dev_handle_t s_aw_dev;
static i2c_master_dev_handle_t s_ft_dev;
static i2c_master_dev_handle_t s_ina_dev;
static i2c_master_dev_handle_t s_max_dev;
static bool s_aw_present;
static bool s_ft_present;
static uint8_t s_gauge_kind; // 0=none, 1=INA219, 2=MAX17048
static uint8_t s_prev_keys = 0xFFU;
static bool s_prev_bw = true;
static uint32_t s_last_poll_ms;
static uint8_t s_aw_fail_streak;
static uint32_t s_last_bat_ms;
static uint16_t s_last_bat_mv;

static bool aux_write_reg(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t val)
{
    if (dev == NULL) {
        return false;
    }
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(dev, buf, sizeof(buf), 20) == ESP_OK;
}

static bool aux_read_reg(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t *out, size_t len)
{
    if (dev == NULL || out == NULL || len == 0U) {
        return false;
    }
    return i2c_master_transmit_receive(dev, &reg, 1, out, len, 20) == ESP_OK;
}

static esp_err_t attaky_aux_bus_init(void)
{
    if (s_aux_bus != NULL) {
        return ESP_OK;
    }
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_1,
        .sda_io_num = ATTAKY_MAIN_SDA,
        .scl_io_num = ATTAKY_MAIN_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
    };
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &s_aux_bus);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "aux I2C1 bus init failed: %s", esp_err_to_name(err));
        s_aux_bus = NULL;
        return err;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .scl_speed_hz = ATTAKY_I2C_FREQ_HZ,
    };

    dev_cfg.device_address = ATTAKY_AW9523_ADDR;
    if (i2c_master_bus_add_device(s_aux_bus, &dev_cfg, &s_aw_dev) == ESP_OK) {
        if (aux_write_reg(s_aw_dev, 0x12, 0xFF) &&
            aux_write_reg(s_aw_dev, 0x04, 0xFF) &&
            aux_write_reg(s_aw_dev, 0x05, 0xF0) &&
            aux_write_reg(s_aw_dev, 0x03, 0xFF)) {
            s_aw_present = true;
            vTaskDelay(pdMS_TO_TICKS(50));
            ESP_LOGI(TAG, "AW9523 keypad detected @ 0x%02X", ATTAKY_AW9523_ADDR);
        }
    }

    dev_cfg.device_address = ATTAKY_FT6636_ADDR;
    if (i2c_master_bus_add_device(s_aux_bus, &dev_cfg, &s_ft_dev) == ESP_OK) {
        if (aux_write_reg(s_ft_dev, 0x88, 0x50) &&
            aux_write_reg(s_ft_dev, 0x89, 0x50) &&
            aux_write_reg(s_ft_dev, 0xA4, 0x00)) {
            s_ft_present = true;
            ESP_LOGI(TAG, "FT6636 touch panel detected @ 0x%02X", ATTAKY_FT6636_ADDR);
        }
    }

    dev_cfg.device_address = ATTAKY_INA219_ADDR;
    if (i2c_master_bus_add_device(s_aux_bus, &dev_cfg, &s_ina_dev) == ESP_OK) {
        uint8_t b[2] = {0};
        if (aux_read_reg(s_ina_dev, 0x02, b, 2)) {
            s_gauge_kind = 1U;
            ESP_LOGI(TAG, "INA219 fuel gauge detected @ 0x%02X", ATTAKY_INA219_ADDR);
        }
    }
    if (s_gauge_kind == 0U) {
        dev_cfg.device_address = ATTAKY_MAX17048_ADDR;
        if (i2c_master_bus_add_device(s_aux_bus, &dev_cfg, &s_max_dev) == ESP_OK) {
            uint8_t b[2] = {0};
            if (aux_read_reg(s_max_dev, 0x02, b, 2)) {
                s_gauge_kind = 2U;
                ESP_LOGI(TAG, "MAX17048 fuel gauge detected @ 0x%02X", ATTAKY_MAX17048_ADDR);
            }
        }
    }
    return ESP_OK;
}

static esp_err_t attaky_input_init(void)
{
    if (BOARD_UI_BTN_BW_PIN >= 0) {
        gpio_config_t io_cfg = {
            .pin_bit_mask = (1ULL << (uint32_t)BOARD_UI_BTN_BW_PIN),
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        (void)gpio_config(&io_cfg);
    }
    return attaky_aux_bus_init();
}

static void attaky_poll_actions(ui_input_context_t ctx, ui_action_batch_t *out)
{
    (void)ctx;
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));

    // Direct BW button (active-low GPIO 38)
    if (BOARD_UI_BTN_BW_PIN >= 0) {
        bool bw_high = (gpio_get_level((gpio_num_t)BOARD_UI_BTN_BW_PIN) != 0);
        if (s_prev_bw && !bw_high) {
            ui_action_batch_push(out, UI_ACT_BW_NEXT, 0);
        }
        s_prev_bw = bw_high;
    }

    if (!s_aw_present) {
        return;
    }
    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);
    uint32_t wait_ms = (s_aw_fail_streak >= ATTAKY_FAIL_THRESHOLD) ? ATTAKY_BACKOFF_MS : ATTAKY_POLL_MS;
    if ((uint32_t)(now_ms - s_last_poll_ms) < wait_ms) {
        return;
    }
    s_last_poll_ms = now_ms;

    uint8_t cur = 0xFFU;
    if (!aux_read_reg(s_aw_dev, 0x00, &cur, 1)) {
        if (s_aw_fail_streak < 255U) {
            s_aw_fail_streak++;
        }
        return;
    }
    s_aw_fail_streak = 0U;

    uint8_t pressed = (uint8_t)((s_prev_keys & (uint8_t)(~cur)));
    s_prev_keys = cur;

    bool nav_ctx = (ctx != UI_INPUT_CTX_MAIN);
    if (pressed & (1U << ATTAKY_KEY_LEFT))   { ui_action_batch_push(out, nav_ctx ? UI_ACT_NAV_DELTA : UI_ACT_TUNE_DELTA, -1); }
    if (pressed & (1U << ATTAKY_KEY_RIGHT))  { ui_action_batch_push(out, nav_ctx ? UI_ACT_NAV_DELTA : UI_ACT_TUNE_DELTA, 1); }
    if (pressed & (1U << ATTAKY_KEY_UP))     { ui_action_batch_push(out, nav_ctx ? UI_ACT_NAV_DELTA : UI_ACT_VOL_DELTA, nav_ctx ? -1 : 1); }
    if (pressed & (1U << ATTAKY_KEY_DOWN))   { ui_action_batch_push(out, nav_ctx ? UI_ACT_NAV_DELTA : UI_ACT_VOL_DELTA, nav_ctx ? 1 : -1); }
    if (pressed & (1U << ATTAKY_KEY_SELECT)) { ui_action_batch_push(out, UI_ACT_CONFIRM, 0); }
    if (pressed & (1U << ATTAKY_KEY_L1))     { ui_action_batch_push(out, UI_ACT_MENU_TOGGLE, 0); }
    if (pressed & (1U << ATTAKY_KEY_R1))     { ui_action_batch_push(out, UI_ACT_BAND_NEXT, 0); }
    if (pressed & (1U << ATTAKY_KEY_POWER))  { ui_action_batch_push(out, UI_ACT_BACK, 0); }
}

static void attaky_sample_battery(ui_battery_status_t *out)
{
    if (out == NULL) {
        return;
    }
    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);
    if (s_gauge_kind == 0U) {
        out->valid = false;
        out->voltage_mv = 0U;
        out->percent = 0U;
        return;
    }
    if (s_last_bat_mv == 0U || (uint32_t)(now_ms - s_last_bat_ms) >= 2000U) {
        uint8_t b[2] = {0};
        uint32_t mv = 0U;
        if (s_gauge_kind == 1U && aux_read_reg(s_ina_dev, 0x02, b, 2)) {
            mv = (((uint16_t)b[0] << 8 | b[1]) >> 3) * 4U;
        } else if (s_gauge_kind == 2U && aux_read_reg(s_max_dev, 0x02, b, 2)) {
            mv = (((uint16_t)b[0] << 8 | b[1]) * 5U) / 64U;
        }
        if (mv >= 1000U && mv <= 5500U) {
            s_last_bat_mv = (uint16_t)mv;
            s_last_bat_ms = now_ms;
        }
    }
    if (s_last_bat_mv == 0U) {
        out->valid = false;
        return;
    }
    out->valid = true;
    out->voltage_mv = s_last_bat_mv;
    if (s_last_bat_mv <= BOARD_UI_BAT_EMPTY_MV) {
        out->percent = 0U;
    } else if (s_last_bat_mv >= BOARD_UI_BAT_FULL_MV) {
        out->percent = 100U;
    } else {
        out->percent = (uint8_t)(((uint32_t)(s_last_bat_mv - BOARD_UI_BAT_EMPTY_MV) * 100U) /
                                 (uint32_t)(BOARD_UI_BAT_FULL_MV - BOARD_UI_BAT_EMPTY_MV));
    }
}

static esp_err_t attaky_touch_init(void)
{
    return attaky_aux_bus_init();
}

static bool attaky_touch_read_point(uint16_t *out_x, uint16_t *out_y, uint8_t rotation)
{
    if (!s_ft_present || out_x == NULL || out_y == NULL) {
        return false;
    }
    uint8_t status = 0U;
    if (!aux_read_reg(s_ft_dev, 0x02, &status, 1)) {
        return false;
    }
    uint8_t points = status & 0x0FU;
    if (points < 1U || points > 5U) {
        return false;
    }
    uint8_t pt[4] = {0};
    if (!aux_read_reg(s_ft_dev, 0x03, pt, 4)) {
        return false;
    }
    if ((pt[0] & 0x40U) != 0U || (pt[2] & 0xF0U) == 0xF0U) {
        return false;
    }
    uint16_t rawx = (uint16_t)(((uint16_t)(pt[0] & 0x0FU) << 8) | pt[1]);
    uint16_t rawy = (uint16_t)(((uint16_t)(pt[2] & 0x0FU) << 8) | pt[3]);
    int sx = 320 - (int)rawy;
    int sy = (int)rawx;
    if ((rotation & 1U) != 0U) {
        sx = 319 - sx;
        sy = 239 - sy;
    }
    if (sx < 0) { sx = 0; }
    if (sx > 319) { sx = 319; }
    if (sy < 0) { sy = 0; }
    if (sy > 239) { sy = 239; }
    *out_x = (uint16_t)sx;
    *out_y = (uint16_t)sy;
    return true;
}

static const ui_input_ops_t s_attaky_input_ops = {
    .name = "attaky_aw9523_gpio",
    .init = attaky_input_init,
    .poll_actions = attaky_poll_actions,
    .sample_battery = attaky_sample_battery,
};

const ui_input_ops_t *board_ui_get_input_ops(void)
{
    return &s_attaky_input_ops;
}

#if defined(CONFIG_TEF_HAS_TOUCH) && CONFIG_TEF_HAS_TOUCH
static const ui_touch_ops_t s_attaky_touch_ops = {
    .name = "ft6636_i2c",
    .init = attaky_touch_init,
    .read_point = attaky_touch_read_point,
};

const ui_touch_ops_t *board_ui_get_touch_ops(void)
{
    return &s_attaky_touch_ops;
}
#endif
