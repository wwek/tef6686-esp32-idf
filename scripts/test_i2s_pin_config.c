#include "i2s_pin_config.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static i2s_board_pin_policy_t make_headless_s3_policy(void)
{
    i2s_board_pin_policy_t p;
    memset(&p, 0, sizeof(p));
    p.chip_family = I2S_CHIP_FAMILY_ESP32S3;
    p.has_i2s_audio = true;
    p.has_usb_otg = true;
    p.has_octal_psram = true;
    p.i2c_sda_pin = 8;
    p.i2c_scl_pin = 9;
    p.default_bclk_pin = 5;
    p.default_ws_pin = 4;
    p.default_din_pin = 6;
    p.default_ext_mclk_pin = 7;
    return p;
}

static i2s_board_pin_policy_t make_dp666_policy(bool pretend_has_i2s)
{
    i2s_board_pin_policy_t p;
    memset(&p, 0, sizeof(p));
    p.chip_family = I2S_CHIP_FAMILY_ESP32;
    p.has_i2s_audio = pretend_has_i2s;
    p.has_usb_otg = false;
    p.has_octal_psram = false;
    p.i2c_sda_pin = 21;
    p.i2c_scl_pin = 22;
    p.default_bclk_pin = 5;
    p.default_ws_pin = 4;
    p.default_din_pin = 6;
    p.default_ext_mclk_pin = 7;
    const int8_t reserved[] = { 23, 18, 5, 17, 16, 2, 19, 34, 36, 39, 4, 25, 26, 13, 14 };
    p.board_reserved_count = sizeof(reserved) / sizeof(reserved[0]);
    memcpy(p.board_reserved_pins, reserved, sizeof(reserved));
    return p;
}

static void test_profile_names_and_templates(void)
{
    i2s_board_pin_policy_t s3 = make_headless_s3_policy();
    audio_input_profile_t prof;

    // Backward-compatible name parsing.
    assert(i2s_profile_parse_name("default", &prof) && prof == AUDIO_INPUT_PROFILE_TEF6686_I2S);
    assert(i2s_profile_parse_name("tef-digital-i2s", &prof) && prof == AUDIO_INPUT_PROFILE_TEF6686_I2S);
    assert(i2s_profile_parse_name("tef-analog-adc", &prof) && prof == AUDIO_INPUT_PROFILE_EXTERNAL_I2S);
    assert(i2s_profile_parse_name("disabled", &prof) && prof == AUDIO_INPUT_PROFILE_DISABLED);
    assert(i2s_profile_parse_name("custom", &prof) && prof == AUDIO_INPUT_PROFILE_CUSTOM);
    assert(!i2s_profile_parse_name("bogus", &prof));
    assert(!i2s_profile_parse_name(NULL, &prof));

    assert(strcmp(i2s_profile_name(AUDIO_INPUT_PROFILE_DISABLED), "disabled") == 0);
    assert(strcmp(i2s_profile_name(AUDIO_INPUT_PROFILE_CUSTOM), "custom") == 0);

    // Template pin resolution on headless_esp32s3.
    i2s_pin_set_t p_dig = i2s_pin_resolve_for_profile(&s3, AUDIO_INPUT_PROFILE_TEF6686_I2S, NULL);
    assert(p_dig.bclk == 5 && p_dig.ws == 4 && p_dig.din == 6 && p_dig.mclk == -1);
    assert(!i2s_profile_is_master(AUDIO_INPUT_PROFILE_TEF6686_I2S, &p_dig));
    assert(i2s_profile_is_enabled(&s3, AUDIO_INPUT_PROFILE_TEF6686_I2S));

    i2s_pin_set_t p_adc = i2s_pin_resolve_for_profile(&s3, AUDIO_INPUT_PROFILE_EXTERNAL_I2S, NULL);
    assert(p_adc.bclk == 5 && p_adc.ws == 4 && p_adc.din == 6 && p_adc.mclk == 7);
    assert(i2s_profile_is_master(AUDIO_INPUT_PROFILE_EXTERNAL_I2S, &p_adc));

    i2s_pin_set_t p_off = i2s_pin_resolve_for_profile(&s3, AUDIO_INPUT_PROFILE_DISABLED, NULL);
    assert(p_off.bclk == -1 && p_off.ws == -1 && p_off.din == -1 && p_off.mclk == -1);
    assert(!i2s_profile_is_enabled(&s3, AUDIO_INPUT_PROFILE_DISABLED));

    i2s_pin_set_t custom_slave = { .bclk = 10, .ws = 11, .din = 12, .mclk = -1 };
    i2s_pin_set_t custom_master = { .bclk = 10, .ws = 11, .din = 12, .mclk = 13 };
    assert(!i2s_profile_is_master(AUDIO_INPUT_PROFILE_CUSTOM, &custom_slave));
    assert(i2s_profile_is_master(AUDIO_INPUT_PROFILE_CUSTOM, &custom_master));

    // Non-I2S board resolves all templates as disabled.
    i2s_board_pin_policy_t dp = make_dp666_policy(false);
    i2s_pin_set_t dp_pins = i2s_pin_resolve_for_profile(&dp, AUDIO_INPUT_PROFILE_TEF6686_I2S, NULL);
    assert(dp_pins.bclk == -1 && dp_pins.ws == -1 && dp_pins.din == -1 && dp_pins.mclk == -1);
    assert(!i2s_profile_is_enabled(&dp, AUDIO_INPUT_PROFILE_TEF6686_I2S));

    int lo = -1, hi = -1;
    i2s_pin_gpio_range(I2S_CHIP_FAMILY_ESP32S3, &lo, &hi);
    assert(lo == 0 && hi == 48);
    i2s_pin_gpio_range(I2S_CHIP_FAMILY_ESP32, &lo, &hi);
    assert(lo == 0 && hi == 39);
}

static void test_s3_validation_and_conflicts(void)
{
    i2s_board_pin_policy_t s3 = make_headless_s3_policy();

    // Valid default and custom combinations.
    i2s_pin_set_t ok1 = { 5, 4, 6, -1 };
    assert(i2s_pin_validate_custom(&s3, &ok1).err == I2S_PIN_ERR_NONE);
    i2s_pin_set_t ok2 = { 10, 11, 12, 13 };
    assert(i2s_pin_validate_custom(&s3, &ok2).err == I2S_PIN_ERR_NONE);
    i2s_pin_set_t ok3 = { 38, 39, 40, 41 };
    assert(i2s_pin_validate_custom(&s3, &ok3).err == I2S_PIN_ERR_NONE);

    // Negative values: only mclk == -1 is permitted.
    i2s_pin_set_t neg_bclk = { -1, 4, 6, -1 };
    assert(i2s_pin_validate_custom(&s3, &neg_bclk).err == I2S_PIN_ERR_REQUIRED);
    i2s_pin_set_t neg_ws = { 5, -2, 6, -1 };
    assert(i2s_pin_validate_custom(&s3, &neg_ws).err == I2S_PIN_ERR_OUT_OF_RANGE);
    i2s_pin_set_t neg_din = { 5, 4, -1, -1 };
    assert(i2s_pin_validate_custom(&s3, &neg_din).err == I2S_PIN_ERR_REQUIRED);
    i2s_pin_set_t neg_mclk = { 5, 4, 6, -2 };
    assert(i2s_pin_validate_custom(&s3, &neg_mclk).err == I2S_PIN_ERR_OUT_OF_RANGE);

    // Out-of-range and unbonded ESP32-S3 GPIOs (22..25, >48).
    i2s_pin_set_t oor_hi = { 49, 4, 6, -1 };
    assert(i2s_pin_validate_custom(&s3, &oor_hi).err == I2S_PIN_ERR_OUT_OF_RANGE);
    i2s_pin_set_t unbonded = { 22, 4, 6, -1 };
    assert(i2s_pin_validate_custom(&s3, &unbonded).err == I2S_PIN_ERR_OUT_OF_RANGE);

    // Duplicate pins.
    i2s_pin_set_t dup1 = { 5, 5, 6, -1 };
    i2s_pin_validation_t v = i2s_pin_validate_custom(&s3, &dup1);
    assert(v.err == I2S_PIN_ERR_DUPLICATE && v.conflict_pin == 5);
    i2s_pin_set_t dup2 = { 5, 4, 6, 6 };
    v = i2s_pin_validate_custom(&s3, &dup2);
    assert(v.err == I2S_PIN_ERR_DUPLICATE && v.conflict_pin == 6);

    // I2C conflict (SDA=8, SCL=9).
    i2s_pin_set_t i2c_sda = { 8, 4, 6, -1 };
    v = i2s_pin_validate_custom(&s3, &i2c_sda);
    assert(v.err == I2S_PIN_ERR_CONFLICT_I2C && v.conflict_pin == 8);
    assert(strcmp(i2s_pin_err_code(v.err), "i2s_pin_conflict_i2c") == 0);
    i2s_pin_set_t i2c_scl = { 5, 9, 6, -1 };
    v = i2s_pin_validate_custom(&s3, &i2c_scl);
    assert(v.err == I2S_PIN_ERR_CONFLICT_I2C && v.conflict_pin == 9);

    // USB D-/D+ conflict (19, 20).
    i2s_pin_set_t usb_dm = { 19, 4, 6, -1 };
    v = i2s_pin_validate_custom(&s3, &usb_dm);
    assert(v.err == I2S_PIN_ERR_CONFLICT_USB && v.conflict_pin == 19);
    i2s_pin_set_t usb_dp = { 5, 4, 20, -1 };
    v = i2s_pin_validate_custom(&s3, &usb_dp);
    assert(v.err == I2S_PIN_ERR_CONFLICT_USB && v.conflict_pin == 20);

    // Flash (26..32) and Octal PSRAM (33..37) conflict.
    i2s_pin_set_t flash_pin = { 26, 4, 6, -1 };
    assert(i2s_pin_validate_custom(&s3, &flash_pin).err == I2S_PIN_ERR_CONFLICT_FLASH_PSRAM);
    i2s_pin_set_t psram_pin = { 5, 4, 6, 35 };
    assert(i2s_pin_validate_custom(&s3, &psram_pin).err == I2S_PIN_ERR_CONFLICT_FLASH_PSRAM);

    // UART0 conflict (43, 44).
    i2s_pin_set_t uart_tx = { 43, 4, 6, -1 };
    assert(i2s_pin_validate_custom(&s3, &uart_tx).err == I2S_PIN_ERR_CONFLICT_UART);
    i2s_pin_set_t uart_rx = { 5, 44, 6, -1 };
    assert(i2s_pin_validate_custom(&s3, &uart_rx).err == I2S_PIN_ERR_CONFLICT_UART);
}

static void test_esp32_board_conflicts(void)
{
    // Real DP-666 has no I2S audio -> must reject with NOT_SUPPORTED.
    i2s_board_pin_policy_t dp_real = make_dp666_policy(false);
    i2s_pin_set_t any_pins = { 27, 32, 33, -1 };
    assert(i2s_pin_validate_custom(&dp_real, &any_pins).err == I2S_PIN_ERR_NOT_SUPPORTED);

    // Verify classic ESP32 peripheral + input-only policy logic.
    i2s_board_pin_policy_t dp_sim = make_dp666_policy(true);
    i2s_pin_set_t ok_esp32 = { 27, 32, 33, -1 };
    assert(i2s_pin_validate_custom(&dp_sim, &ok_esp32).err == I2S_PIN_ERR_NONE);

    // Input-only GPIO 35 is OK for DIN, rejected for MCLK or master BCLK.
    i2s_pin_set_t din_35 = { 27, 32, 35, -1 };
    assert(i2s_pin_validate_custom(&dp_sim, &din_35).err == I2S_PIN_ERR_NONE);
    i2s_pin_set_t mclk_35 = { 27, 32, 33, 35 };
    assert(i2s_pin_validate_custom(&dp_sim, &mclk_35).err == I2S_PIN_ERR_INPUT_ONLY);

    // SPI Flash 6..11, UART0 1/3, I2C 21/22, LCD MOSI=23, PCA9555 INT=14.
    i2s_pin_set_t flash_6 = { 6, 32, 33, -1 };
    assert(i2s_pin_validate_custom(&dp_sim, &flash_6).err == I2S_PIN_ERR_CONFLICT_FLASH_PSRAM);
    i2s_pin_set_t uart_1 = { 1, 32, 33, -1 };
    assert(i2s_pin_validate_custom(&dp_sim, &uart_1).err == I2S_PIN_ERR_CONFLICT_UART);
    i2s_pin_set_t i2c_21 = { 21, 32, 33, -1 };
    assert(i2s_pin_validate_custom(&dp_sim, &i2c_21).err == I2S_PIN_ERR_CONFLICT_I2C);
    i2s_pin_set_t lcd_23 = { 23, 32, 33, -1 };
    assert(i2s_pin_validate_custom(&dp_sim, &lcd_23).err == I2S_PIN_ERR_CONFLICT_BOARD);
    i2s_pin_set_t irq_14 = { 14, 32, 33, -1 };
    assert(i2s_pin_validate_custom(&dp_sim, &irq_14).err == I2S_PIN_ERR_CONFLICT_BOARD);
}

static void test_nvs_lossless_migration(void)
{
    i2s_board_pin_policy_t s3 = make_headless_s3_policy();
    audio_profile_nvs_state_t st;

    // 1. Legacy upgrade: audio/profile=1 (tef-analog-adc) with NO i2s_pins blob.
    i2s_profile_decode_nvs_state(&s3, true, (uint8_t)AUDIO_INPUT_PROFILE_EXTERNAL_I2S, NULL, 0, &st);
    assert(st.active_profile == AUDIO_INPUT_PROFILE_EXTERNAL_I2S);
    assert(st.saved_profile == AUDIO_INPUT_PROFILE_EXTERNAL_I2S);
    assert(st.has_saved_profile);
    assert(st.migrated_from_legacy);
    assert(!st.has_saved_custom_pins);
    assert(st.custom_pins.bclk == 5 && st.custom_pins.ws == 4 && st.custom_pins.din == 6 && st.custom_pins.mclk == -1);

    // 2. Legacy upgrade: audio/profile=0 (tef-digital-i2s) with NO i2s_pins blob.
    i2s_profile_decode_nvs_state(&s3, true, (uint8_t)AUDIO_INPUT_PROFILE_TEF6686_I2S, NULL, 0, &st);
    assert(st.active_profile == AUDIO_INPUT_PROFILE_TEF6686_I2S);
    assert(st.migrated_from_legacy);

    // 3. Fresh boot (no saved keys) -> default tef-digital-i2s.
    i2s_profile_decode_nvs_state(&s3, false, 0, NULL, 0, &st);
    assert(st.active_profile == AUDIO_INPUT_PROFILE_TEF6686_I2S);
    assert(!st.has_saved_profile);
    assert(!st.migrated_from_legacy);

    // 4. New schema v1: custom profile + valid pins blob round-trip.
    audio_i2s_pins_blob_t blob;
    i2s_pin_set_t custom = { .bclk = 10, .ws = 11, .din = 12, .mclk = 13 };
    i2s_pins_blob_encode(&blob, &custom);
    assert(blob.version == AUDIO_I2S_PINS_BLOB_VERSION);

    i2s_profile_decode_nvs_state(&s3, true, (uint8_t)AUDIO_INPUT_PROFILE_CUSTOM, &blob, sizeof(blob), &st);
    assert(st.active_profile == AUDIO_INPUT_PROFILE_CUSTOM);
    assert(st.has_saved_profile && st.has_saved_custom_pins);
    assert(!st.migrated_from_legacy);
    assert(st.custom_pins.bclk == 10 && st.custom_pins.ws == 11 && st.custom_pins.din == 12 && st.custom_pins.mclk == 13);

    // 5. Corrupt/wrong-version blob or conflicting saved pin falls back safely without crash.
    blob.version = 99U;
    i2s_profile_decode_nvs_state(&s3, true, (uint8_t)AUDIO_INPUT_PROFILE_CUSTOM, &blob, sizeof(blob), &st);
    assert(st.active_profile == AUDIO_INPUT_PROFILE_CUSTOM);
    assert(!st.has_saved_custom_pins);
    assert(st.custom_pins.bclk == 5 && st.custom_pins.ws == 4 && st.custom_pins.din == 6);

    i2s_pin_set_t bad_pins = { .bclk = 8, .ws = 11, .din = 12, .mclk = -1 }; // SDA conflict
    i2s_pins_blob_encode(&blob, &bad_pins);
    i2s_profile_decode_nvs_state(&s3, true, (uint8_t)AUDIO_INPUT_PROFILE_CUSTOM, &blob, sizeof(blob), &st);
    assert(!st.has_saved_custom_pins);
    assert(st.custom_pins.bclk == 5 && st.custom_pins.ws == 4 && st.custom_pins.din == 6);

    // 6. Disabled profile persisted cleanly.
    i2s_profile_decode_nvs_state(&s3, true, (uint8_t)AUDIO_INPUT_PROFILE_DISABLED, NULL, 0, &st);
    assert(st.active_profile == AUDIO_INPUT_PROFILE_DISABLED);
    assert(st.has_saved_profile);

    // 7. Out-of-range stored profile byte falls back safely to default.
    i2s_profile_decode_nvs_state(&s3, true, 0xFFU, NULL, 0, &st);
    assert(st.active_profile == AUDIO_INPUT_PROFILE_TEF6686_I2S);
    assert(!st.has_saved_profile);

    // 8. Non-I2S board forces disabled even if NVS had a profile value.
    i2s_board_pin_policy_t dp = make_dp666_policy(false);
    i2s_profile_decode_nvs_state(&dp, true, (uint8_t)AUDIO_INPUT_PROFILE_EXTERNAL_I2S, NULL, 0, &st);
    assert(st.active_profile == AUDIO_INPUT_PROFILE_DISABLED);
    assert(!st.has_saved_profile);
}

int main(void)
{
    test_profile_names_and_templates();
    test_s3_validation_and_conflicts();
    test_esp32_board_conflicts();
    test_nvs_lossless_migration();
    printf("PASS: test_i2s_pin_config (templates, GPIO conflict guards, NVS legacy migration)\n");
    return 0;
}
