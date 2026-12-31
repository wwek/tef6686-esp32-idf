// display_esp32s3 Layer 2 input adapter.
// Status: Experimental / Build-verified, pending physical hardware test.
// Reuses the shared IRAM-safe EC11 rotary encoder ISR + 4 common GPIO buttons
// (ROT_SW, BAND, BW, MODE) + optional battery ADC from main/ui/ui_input.c, and
// adds the three dedicated direct-GPIO buttons on display_esp32s3:
//   - BTN_MENU/BACK (GPIO 39)
//   - BTN_VOL_DOWN  (GPIO 40)
//   - BTN_VOL_UP    (GPIO 41)
#include "board_pins.h"
#include "board_config.h"
#include "ui_action.h"
#include "ui_input.h"
#include "ui_input_logic.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <string.h>

static const char *TAG = "display_s3_input";

#define DISPLAY_S3_VOL_SHORT_STEP   5
#define DISPLAY_S3_VOL_LONG_STEP    15

enum {
    EXTRA_KEY_MENU = 0,
    EXTRA_KEY_VOL_DOWN,
    EXTRA_KEY_VOL_UP,
    EXTRA_KEY_COUNT,
};

static const int s_extra_pins[EXTRA_KEY_COUNT] = {
    BOARD_UI_BTN_MENU_PIN,
    BOARD_UI_BTN_VOL_DOWN_PIN,
    BOARD_UI_BTN_VOL_UP_PIN,
};

static ui_button_sm_t s_extra_btn_sm[EXTRA_KEY_COUNT];

static esp_err_t display_s3_input_init(void)
{
    esp_err_t err = ui_input_hw_init();
    if (err != ESP_OK) {
        return err;
    }

    for (int i = 0; i < EXTRA_KEY_COUNT; i++) {
        ui_button_sm_init(&s_extra_btn_sm[i]);
        int pin = s_extra_pins[i];
        if (pin < 0) {
            continue;
        }
        gpio_config_t cfg = {
            .pin_bit_mask = (1ULL << (uint32_t)pin),
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        esp_err_t cfg_err = gpio_config(&cfg);
        if (cfg_err != ESP_OK) {
            ESP_LOGW(TAG, "extra button GPIO %d config failed: %s",
                     pin, esp_err_to_name(cfg_err));
        }
    }

    ESP_LOGI(TAG, "display_esp32s3 input ready (ROT=%d/%d SW=%d BAND=%d MODE=%d BW=%d MENU=%d VOL-=%d VOL+=%d)",
             BOARD_UI_ROT_A_PIN, BOARD_UI_ROT_B_PIN, BOARD_UI_ROT_SW_PIN,
             BOARD_UI_BTN_BAND_PIN, BOARD_UI_BTN_MODE_PIN, BOARD_UI_BTN_BW_PIN,
             BOARD_UI_BTN_MENU_PIN, BOARD_UI_BTN_VOL_DOWN_PIN, BOARD_UI_BTN_VOL_UP_PIN);
    return ESP_OK;
}

static void display_s3_poll_actions(ui_input_context_t ctx, ui_action_batch_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));

    // 1. Common EC11 rotary encoder + ROT_SW / BAND / BW / MODE + combos.
    ui_input_raw_poll_t raw;
    ui_input_hw_poll_raw(&raw);
    ui_input_hw_map_common_actions(ctx, &raw, out);

    // 2. Dedicated display_esp32s3 buttons (MENU/BACK, VOL-, VOL+).
    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);
    ui_btn_event_t ev[EXTRA_KEY_COUNT] = {
        UI_BTN_EVENT_NONE,
        UI_BTN_EVENT_NONE,
        UI_BTN_EVENT_NONE,
    };

    for (int i = 0; i < EXTRA_KEY_COUNT; i++) {
        int pin = s_extra_pins[i];
        if (pin < 0) {
            continue;
        }
        bool pressed_now = (gpio_get_level((gpio_num_t)pin) == 0);
        ev[i] = ui_button_sm_update(&s_extra_btn_sm[i], pressed_now, now_ms);
    }

    if (ev[EXTRA_KEY_MENU] == UI_BTN_EVENT_SHORT) {
        ui_action_batch_push(out,
                             ctx == UI_INPUT_CTX_MAIN ? UI_ACT_MENU_TOGGLE : UI_ACT_BACK,
                             0);
    } else if (ev[EXTRA_KEY_MENU] == UI_BTN_EVENT_LONG) {
        ui_action_batch_push(out, UI_ACT_MENU_TOGGLE, 0);
    }

    if (ev[EXTRA_KEY_VOL_DOWN] == UI_BTN_EVENT_SHORT) {
        ui_action_batch_push(out, UI_ACT_VOL_DELTA, -DISPLAY_S3_VOL_SHORT_STEP);
    } else if (ev[EXTRA_KEY_VOL_DOWN] == UI_BTN_EVENT_LONG) {
        ui_action_batch_push(out, UI_ACT_VOL_DELTA, -DISPLAY_S3_VOL_LONG_STEP);
    }

    if (ev[EXTRA_KEY_VOL_UP] == UI_BTN_EVENT_SHORT) {
        ui_action_batch_push(out, UI_ACT_VOL_DELTA, DISPLAY_S3_VOL_SHORT_STEP);
    } else if (ev[EXTRA_KEY_VOL_UP] == UI_BTN_EVENT_LONG) {
        ui_action_batch_push(out, UI_ACT_VOL_DELTA, DISPLAY_S3_VOL_LONG_STEP);
    }
}

static const ui_input_ops_t s_display_s3_input_ops = {
    .name = "display_esp32s3_gpio",
    .init = display_s3_input_init,
    .poll_actions = display_s3_poll_actions,
    .sample_battery = ui_input_hw_sample_battery,
};

const ui_input_ops_t *board_ui_get_input_ops(void)
{
    return &s_display_s3_input_ops;
}
