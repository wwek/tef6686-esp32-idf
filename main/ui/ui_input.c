#include "ui_input.h"

#include "board_config.h"
#include "driver/gpio.h"
#include "hal/gpio_ll.h"
#include "soc/gpio_struct.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include <string.h>

static const char *TAG = "ui_input";

static ui_rotary_sm_t s_rotary_isr_sm;
static ui_rotary_sm_t s_rotary_accel_sm;
static volatile int32_t s_detent_accum;
static portMUX_TYPE s_rot_lock = portMUX_INITIALIZER_UNLOCKED;

static ui_button_sm_t s_btn_sm[UI_KEY_COUNT];
static ui_combo_hold_sm_t s_keylock_combo_sm;
static ui_combo_hold_sm_t s_mpx_combo_sm;
#define UI_KEYLOCK_COMBO_HOLD_MS 1500U
#define UI_MPX_COMBO_HOLD_MS     400U
static const int s_key_pins[UI_KEY_COUNT] = {
    BOARD_UI_ROT_SW_PIN,
    BOARD_UI_BTN_BAND_PIN,
    BOARD_UI_BTN_BW_PIN,
    BOARD_UI_BTN_MODE_PIN,
};

static adc_oneshot_unit_handle_t s_adc_handle;
static adc_cali_handle_t s_adc_cali;
static adc_channel_t s_bat_channel;
static bool s_adc_ready;
static ui_battery_filter_t s_bat_filter;

static bool gpio_supports_pullup(int pin)
{
#if CONFIG_IDF_TARGET_ESP32
    // ESP32 GPIO 34..39 are input-only without internal pull-up resistors.
    return pin >= 0 && pin < 34;
#else
    return pin >= 0;
#endif
}

static inline uint8_t IRAM_ATTR read_rotary_ab_isr(void)
{
    // Low-level register read keeps the ISR 100% IRAM-safe (no Flash Cache access).
    uint8_t a = (uint8_t)(gpio_ll_get_level(&GPIO, (gpio_num_t)BOARD_UI_ROT_A_PIN) ? 1U : 0U);
    uint8_t b = (uint8_t)(gpio_ll_get_level(&GPIO, (gpio_num_t)BOARD_UI_ROT_B_PIN) ? 1U : 0U);
    return (uint8_t)((a << 1) | b);
}

static void IRAM_ATTR rotary_gpio_isr(void *arg)
{
    (void)arg;
    uint8_t ab = read_rotary_ab_isr();
    portENTER_CRITICAL_ISR(&s_rot_lock);
    int8_t d = ui_rotary_sm_step(&s_rotary_isr_sm, ab);
    if (d != 0) {
        s_detent_accum += d;
    }
    portEXIT_CRITICAL_ISR(&s_rot_lock);
}

static void init_battery_adc(void)
{
    ui_battery_filter_init(&s_bat_filter);
    if (BOARD_UI_BAT_ADC_PIN < 0) {
        return;
    }

    adc_unit_t unit = ADC_UNIT_1;
    esp_err_t err = adc_oneshot_io_to_channel(BOARD_UI_BAT_ADC_PIN, &unit, &s_bat_channel);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "battery GPIO %d is not a valid ADC pin: %s",
                 BOARD_UI_BAT_ADC_PIN, esp_err_to_name(err));
        return;
    }

    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = unit,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    err = adc_oneshot_new_unit(&unit_cfg, &s_adc_handle);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "ADC unit %d init failed: %s", (int)unit, esp_err_to_name(err));
        return;
    }

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    err = adc_oneshot_config_channel(s_adc_handle, s_bat_channel, &chan_cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "ADC channel config failed: %s", esp_err_to_name(err));
        return;
    }

#if ADC_CALI_SCHEME_LINE_FITTING_SUPPORTED
    adc_cali_line_fitting_config_t cali_cfg = {
        .unit_id = unit,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    if (adc_cali_create_scheme_line_fitting(&cali_cfg, &s_adc_cali) != ESP_OK) {
        s_adc_cali = NULL;
    }
#elif ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_curve_fitting_config_t cali_cfg = {
        .unit_id = unit,
        .chan = s_bat_channel,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    if (adc_cali_create_scheme_curve_fitting(&cali_cfg, &s_adc_cali) != ESP_OK) {
        s_adc_cali = NULL;
    }
#endif

    s_adc_ready = true;
    ESP_LOGI(TAG, "battery ADC ready on GPIO %d (unit=%d ch=%d)",
             BOARD_UI_BAT_ADC_PIN, (int)unit, (int)s_bat_channel);
}

esp_err_t ui_input_hw_init(void)
{
    ui_combo_hold_sm_init(&s_keylock_combo_sm);
    ui_combo_hold_sm_init(&s_mpx_combo_sm);
    for (int i = 0; i < UI_KEY_COUNT; i++) {
        ui_button_sm_init(&s_btn_sm[i]);
        int pin = s_key_pins[i];
        if (pin < 0) {
            continue;
        }
        gpio_config_t cfg = {
            .pin_bit_mask = (1ULL << (uint32_t)pin),
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = gpio_supports_pullup(pin) ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        (void)gpio_config(&cfg);
    }

    if (BOARD_UI_ROT_A_PIN >= 0 && BOARD_UI_ROT_B_PIN >= 0) {
        uint64_t rot_mask = (1ULL << (uint32_t)BOARD_UI_ROT_A_PIN) |
                            (1ULL << (uint32_t)BOARD_UI_ROT_B_PIN);
        gpio_config_t rot_cfg = {
            .pin_bit_mask = rot_mask,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = (gpio_supports_pullup(BOARD_UI_ROT_A_PIN) &&
                           gpio_supports_pullup(BOARD_UI_ROT_B_PIN))
                          ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_ANYEDGE,
        };
        esp_err_t err = gpio_config(&rot_cfg);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "rotary GPIO config failed: %s", esp_err_to_name(err));
            return err;
        }

        uint8_t init_ab = read_rotary_ab_isr();
        ui_rotary_sm_init(&s_rotary_isr_sm, init_ab);
        ui_rotary_sm_init(&s_rotary_accel_sm, init_ab);

        err = gpio_install_isr_service(0);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "gpio_install_isr_service failed: %s", esp_err_to_name(err));
            return err;
        }
        (void)gpio_isr_handler_add((gpio_num_t)BOARD_UI_ROT_A_PIN, rotary_gpio_isr, NULL);
        (void)gpio_isr_handler_add((gpio_num_t)BOARD_UI_ROT_B_PIN, rotary_gpio_isr, NULL);
    }

    init_battery_adc();
    return ESP_OK;
}

void ui_input_hw_poll_raw(ui_input_raw_poll_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));

    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);

    int32_t raw_detents = 0;
    portENTER_CRITICAL(&s_rot_lock);
    raw_detents = s_detent_accum;
    s_detent_accum = 0;
    portEXIT_CRITICAL(&s_rot_lock);

    if (raw_detents != 0) {
#if BOARD_UI_ROTARY_INVERT
        raw_detents = -raw_detents;
#endif
        int8_t clamped = (raw_detents > 16) ? 16 : (raw_detents < -16 ? -16 : (int8_t)raw_detents);
        out->rotary_raw = clamped;
        int16_t accel_total = 0;
        int8_t dir = (clamped > 0) ? 1 : -1;
        int count = (clamped > 0) ? clamped : -clamped;
        for (int i = 0; i < count; i++) {
            accel_total = (int16_t)(accel_total + ui_rotary_sm_accelerate(&s_rotary_accel_sm, dir, now_ms));
        }
        out->rotary_steps = accel_total;
    }

    bool pressed_now[UI_KEY_COUNT] = { false, false, false, false };
    for (int i = 0; i < UI_KEY_COUNT; i++) {
        int pin = s_key_pins[i];
        if (pin >= 0) {
            pressed_now[i] = (gpio_get_level((gpio_num_t)pin) == 0);
        }
    }

    // PE5PVB v3.0.0 key-lock gesture: hold BAND + MODE together for 1.5 s.
    bool suppress_lock_keys = false;
    if (s_key_pins[UI_KEY_BAND] >= 0 && s_key_pins[UI_KEY_MODE] >= 0) {
        out->keylock_combo_triggered = ui_combo_hold_sm_update(
            &s_keylock_combo_sm,
            pressed_now[UI_KEY_BAND],
            pressed_now[UI_KEY_MODE],
            now_ms,
            UI_KEYLOCK_COMBO_HOLD_MS,
            &suppress_lock_keys);
    }

    // FM MPX spectrum shortcut: hold BW + BAND together for 0.4 s.
    bool suppress_mpx_keys = false;
    if (s_key_pins[UI_KEY_BW] >= 0 && s_key_pins[UI_KEY_BAND] >= 0) {
        out->mpx_combo_triggered = ui_combo_hold_sm_update(
            &s_mpx_combo_sm,
            pressed_now[UI_KEY_BW],
            pressed_now[UI_KEY_BAND],
            now_ms,
            UI_MPX_COMBO_HOLD_MS,
            &suppress_mpx_keys);
    }

    for (int i = 0; i < UI_KEY_COUNT; i++) {
        int pin = s_key_pins[i];
        if (pin < 0) {
            continue;
        }
        bool suppressed = (suppress_lock_keys && (i == UI_KEY_BAND || i == UI_KEY_MODE)) ||
                          (suppress_mpx_keys && (i == UI_KEY_BW || i == UI_KEY_BAND));
        if (suppressed) {
            // Reset single-key button SMs while combo is active to avoid spurious edges.
            ui_button_sm_init(&s_btn_sm[i]);
            out->key_events[i] = UI_BTN_EVENT_NONE;
            continue;
        }
        out->key_events[i] = ui_button_sm_update(&s_btn_sm[i], pressed_now[i], now_ms);
    }
}

void ui_input_hw_map_common_actions(ui_input_context_t ctx,
                                    const ui_input_raw_poll_t *raw,
                                    ui_action_batch_t *out)
{
    if (raw == NULL || out == NULL) {
        return;
    }

    if (raw->keylock_combo_triggered) {
        ui_action_batch_push(out, UI_ACT_KEY_LOCK_TOGGLE, 0);
        return;
    }
    if (raw->mpx_combo_triggered) {
        ui_action_batch_push(out, UI_ACT_MPX_TOGGLE, 0);
        return;
    }

    if (ctx == UI_INPUT_CTX_MAIN) {
        if (raw->rotary_steps != 0) {
            ui_action_batch_push(out, UI_ACT_TUNE_DELTA, raw->rotary_steps);
        }
        if (raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_STEP_NEXT, 0);
        } else if (raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_MUTE_TOGGLE, 0);
        }
        if (raw->key_events[UI_KEY_BAND] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_BAND_NEXT, 0);
        } else if (raw->key_events[UI_KEY_BAND] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_SEEK_UP, 0);
        }
        if (raw->key_events[UI_KEY_BW] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_BW_NEXT, 0);
        } else if (raw->key_events[UI_KEY_BW] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_VOL_MODE_TOGGLE, 0);
        }
        if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_VIEW_NEXT, 0);
        } else if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_MENU_TOGGLE, 0);
        }
        return;
    }

    // Presets, Spectrum, Live IQ, and Menu share uniform navigation semantics.
    if (ctx == UI_INPUT_CTX_LIVE_IQ) {
        if (raw->rotary_raw != 0) {
            ui_action_batch_push(out, UI_ACT_NAV_DELTA, raw->rotary_raw);
        }
        if (raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_CONFIRM, 0); // cycle zoom 40k/20k/10k/5k
        } else if (raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_BACK, 0);
        }
        if (raw->key_events[UI_KEY_BAND] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_RESCAN, 0); // reset waterfall / retry hook
        } else if (raw->key_events[UI_KEY_BAND] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_KNOB_MODE_NEXT, 0); // TUNE -> ZOOM -> BW
        }
        if (raw->key_events[UI_KEY_BW] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_SPEC_SCALE_TOGGLE, 0); // cycle waterfall palette
        } else if (raw->key_events[UI_KEY_BW] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_DEMOD_NEXT, 0); // switch demod mode in-place
        }
        if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_INFO_CYCLE, 0); // Scope -> Detail -> Sweep
        } else if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_BACK, 0);
        }
        return;
    }

    if (ctx == UI_INPUT_CTX_INFO_DETAIL) {
        if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_SHORT) {
            ui_action_batch_push(out, UI_ACT_INFO_CYCLE, 0); // Detail -> Sweep
        } else if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_LONG ||
                   raw->key_events[UI_KEY_BAND] == UI_BTN_EVENT_SHORT ||
                   raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_SHORT ||
                   raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_LONG) {
            ui_action_batch_push(out, UI_ACT_BACK, 0);
        }
        return;
    }

    if (raw->rotary_raw != 0) {
        ui_action_batch_push(out, UI_ACT_NAV_DELTA, raw->rotary_raw);
    }
    if (raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_SHORT) {
        ui_action_batch_push(out, UI_ACT_CONFIRM, 0);
    } else if (raw->key_events[UI_KEY_ROTARY] == UI_BTN_EVENT_LONG) {
        ui_action_batch_push(out,
                             ctx == UI_INPUT_CTX_PRESETS ? UI_ACT_SAVE_PRESET : UI_ACT_BACK,
                             0);
    }
    if (raw->key_events[UI_KEY_BAND] == UI_BTN_EVENT_SHORT) {
        ui_action_batch_push(out,
                             (ctx == UI_INPUT_CTX_SPECTRUM || ctx == UI_INPUT_CTX_MPX ||
                              ctx == UI_INPUT_CTX_SW_GRID || ctx == UI_INPUT_CTX_AF_LIST ||
                              ctx == UI_INPUT_CTX_EON_LIST || ctx == UI_INPUT_CTX_LOGBOOK)
                                 ? UI_ACT_RESCAN : UI_ACT_BACK,
                             0);
    } else if (raw->key_events[UI_KEY_BAND] == UI_BTN_EVENT_LONG &&
               ctx == UI_INPUT_CTX_SPECTRUM) {
        ui_action_batch_push(out, UI_ACT_SW_GRID_OPEN, 0);
    }
    if (raw->key_events[UI_KEY_BW] == UI_BTN_EVENT_SHORT) {
        if (ctx == UI_INPUT_CTX_SPECTRUM) {
            ui_action_batch_push(out, UI_ACT_SPEC_DXSCAN_TOGGLE, 0);
        } else if (ctx == UI_INPUT_CTX_PRESETS) {
            ui_action_batch_push(out, UI_ACT_PRESET_SEEK_PI, 0);
        }
    } else if (raw->key_events[UI_KEY_BW] == UI_BTN_EVENT_LONG) {
        if (ctx == UI_INPUT_CTX_PRESETS || ctx == UI_INPUT_CTX_LOGBOOK) {
            ui_action_batch_push(out, UI_ACT_CLEAR_PRESET, 0);
        } else if (ctx == UI_INPUT_CTX_SPECTRUM) {
            ui_action_batch_push(out, UI_ACT_SPEC_SCALE_TOGGLE, 0);
        }
    }
    if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_SHORT) {
        ui_action_batch_push(out,
                             ctx == UI_INPUT_CTX_PRESETS ? UI_ACT_VIEW_NEXT : UI_ACT_BACK,
                             0);
    } else if (raw->key_events[UI_KEY_MODE] == UI_BTN_EVENT_LONG) {
        ui_action_batch_push(out, UI_ACT_BACK, 0);
    }
}

void ui_input_hw_sample_battery(ui_battery_status_t *out)
{
    if (out == NULL) {
        return;
    }
    if (s_adc_ready && s_adc_handle != NULL) {
        int raw = 0;
        if (adc_oneshot_read(s_adc_handle, s_bat_channel, &raw) == ESP_OK) {
            int mv = 0;
            if (s_adc_cali != NULL && adc_cali_raw_to_voltage(s_adc_cali, raw, &mv) == ESP_OK) {
                if (mv < 0) {
                    mv = 0;
                }
            } else {
                mv = (raw * 3300) / 4095;
            }
            ui_battery_filter_push_adc_mv(&s_bat_filter, (uint16_t)mv,
                                          BOARD_UI_BAT_DIVIDER_NUM, BOARD_UI_BAT_DIVIDER_DEN);
        }
    }
    out->voltage_mv = s_bat_filter.filtered_mv;
    out->percent = s_bat_filter.percent;
    out->valid = s_bat_filter.valid;
    out->low_battery = s_bat_filter.low_battery;
}

#if !defined(CONFIG_TEF_BOARD_DP666) && !defined(CONFIG_TEF_BOARD_ATTAKY) && !defined(CONFIG_TEF_BOARD_DISPLAY_ESP32S3)
static void pe5pvb_poll_actions(ui_input_context_t ctx, ui_action_batch_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    ui_input_raw_poll_t raw;
    ui_input_hw_poll_raw(&raw);
    ui_input_hw_map_common_actions(ctx, &raw, out);
}

static const ui_input_ops_t s_pe5pvb_input_ops = {
    .name = "pe5pvb_gpio",
    .init = ui_input_hw_init,
    .poll_actions = pe5pvb_poll_actions,
    .sample_battery = ui_input_hw_sample_battery,
};

const ui_input_ops_t *board_ui_get_input_ops(void)
{
    return &s_pe5pvb_input_ops;
}
#endif
