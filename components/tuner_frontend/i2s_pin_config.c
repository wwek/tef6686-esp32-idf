#include "i2s_pin_config.h"

#include <string.h>

_Static_assert(sizeof(audio_i2s_pins_blob_t) == 8U,
               "audio_i2s_pins_blob_t v1 layout must remain 8 bytes");

const char *i2s_profile_name(audio_input_profile_t profile)
{
    switch (profile) {
    case AUDIO_INPUT_PROFILE_TEF6686_I2S:
        return "tef-digital-i2s";
    case AUDIO_INPUT_PROFILE_EXTERNAL_I2S:
        return "tef-analog-adc";
    case AUDIO_INPUT_PROFILE_DISABLED:
        return "disabled";
    case AUDIO_INPUT_PROFILE_CUSTOM:
        return "custom";
    default:
        return "unknown";
    }
}

bool i2s_profile_parse_name(const char *name, audio_input_profile_t *out_profile)
{
    if (name == NULL || out_profile == NULL) {
        return false;
    }
    if (strcmp(name, "tef-digital-i2s") == 0 || strcmp(name, "default") == 0) {
        *out_profile = AUDIO_INPUT_PROFILE_TEF6686_I2S;
        return true;
    }
    if (strcmp(name, "tef-analog-adc") == 0) {
        *out_profile = AUDIO_INPUT_PROFILE_EXTERNAL_I2S;
        return true;
    }
    if (strcmp(name, "disabled") == 0) {
        *out_profile = AUDIO_INPUT_PROFILE_DISABLED;
        return true;
    }
    if (strcmp(name, "custom") == 0) {
        *out_profile = AUDIO_INPUT_PROFILE_CUSTOM;
        return true;
    }
    return false;
}

void i2s_pin_gpio_range(i2s_chip_family_t family, int *out_min, int *out_max)
{
    if (out_min != NULL) {
        *out_min = 0;
    }
    if (out_max != NULL) {
        *out_max = (family == I2S_CHIP_FAMILY_ESP32) ? 39 : 48;
    }
}

static i2s_pin_set_t default_digital_pins(const i2s_board_pin_policy_t *policy)
{
    i2s_pin_set_t pins = {
        .bclk = policy ? policy->default_bclk_pin : I2S_DEFAULT_BCLK_PIN,
        .ws = policy ? policy->default_ws_pin : I2S_DEFAULT_WS_PIN,
        .din = policy ? policy->default_din_pin : I2S_DEFAULT_DIN_PIN,
        .mclk = I2S_PIN_UNUSED,
    };
    return pins;
}

static i2s_pin_set_t disabled_pins(void)
{
    i2s_pin_set_t pins = {
        .bclk = I2S_PIN_UNUSED,
        .ws = I2S_PIN_UNUSED,
        .din = I2S_PIN_UNUSED,
        .mclk = I2S_PIN_UNUSED,
    };
    return pins;
}

i2s_pin_set_t i2s_pin_resolve_for_profile(const i2s_board_pin_policy_t *policy,
                                          audio_input_profile_t profile,
                                          const i2s_pin_set_t *custom_pins)
{
    if (policy != NULL && !policy->has_i2s_audio) {
        return disabled_pins();
    }

    switch (profile) {
    case AUDIO_INPUT_PROFILE_TEF6686_I2S:
        return default_digital_pins(policy);
    case AUDIO_INPUT_PROFILE_EXTERNAL_I2S: {
        i2s_pin_set_t pins = default_digital_pins(policy);
        pins.mclk = policy ? policy->default_ext_mclk_pin : I2S_DEFAULT_MCLK_PIN;
        return pins;
    }
    case AUDIO_INPUT_PROFILE_DISABLED:
        return disabled_pins();
    case AUDIO_INPUT_PROFILE_CUSTOM:
        if (custom_pins != NULL) {
            return *custom_pins;
        }
        return default_digital_pins(policy);
    default:
        return default_digital_pins(policy);
    }
}

bool i2s_profile_is_master(audio_input_profile_t profile, const i2s_pin_set_t *pins)
{
    if (profile == AUDIO_INPUT_PROFILE_EXTERNAL_I2S) {
        return true;
    }
    if (profile == AUDIO_INPUT_PROFILE_CUSTOM) {
        return pins != NULL && pins->mclk >= 0;
    }
    return false;
}

bool i2s_profile_is_enabled(const i2s_board_pin_policy_t *policy, audio_input_profile_t profile)
{
    if (policy != NULL && !policy->has_i2s_audio) {
        return false;
    }
    return profile != AUDIO_INPUT_PROFILE_DISABLED;
}

static bool pin_exists_on_chip(i2s_chip_family_t family, int pin)
{
    if (family == I2S_CHIP_FAMILY_ESP32S3) {
        if (pin < 0 || pin > 48) {
            return false;
        }
        // ESP32-S3 has no GPIO 22..25.
        if (pin >= 22 && pin <= 25) {
            return false;
        }
        return true;
    }
    // Classic ESP32: GPIO 0..39, excluding unbonded 20, 24, 28..31, 37, 38.
    if (pin < 0 || pin > 39) {
        return false;
    }
    if (pin == 20 || pin == 24 || (pin >= 28 && pin <= 31) || pin == 37 || pin == 38) {
        return false;
    }
    return true;
}

static bool pin_is_flash_or_psram(const i2s_board_pin_policy_t *policy, int pin)
{
    if (policy->chip_family == I2S_CHIP_FAMILY_ESP32S3) {
        // SPI0/1 Flash uses GPIO 26..32; Octal PSRAM uses GPIO 33..37.
        if (pin >= 26 && pin <= 32) {
            return true;
        }
        if (policy->has_octal_psram && pin >= 33 && pin <= 37) {
            return true;
        }
        return false;
    }
    // Classic ESP32 SPI Flash uses GPIO 6..11.
    return (pin >= 6 && pin <= 11);
}

static bool pin_is_usb(const i2s_board_pin_policy_t *policy, int pin)
{
    if (policy->chip_family == I2S_CHIP_FAMILY_ESP32S3 && policy->has_usb_otg) {
        return (pin == 19 || pin == 20);
    }
    return false;
}

static bool pin_is_uart0(const i2s_board_pin_policy_t *policy, int pin)
{
    if (policy->chip_family == I2S_CHIP_FAMILY_ESP32S3) {
        return (pin == 43 || pin == 44);
    }
    return (pin == 1 || pin == 3);
}

static bool pin_is_i2c(const i2s_board_pin_policy_t *policy, int pin)
{
    return (policy->i2c_sda_pin >= 0 && pin == policy->i2c_sda_pin) ||
           (policy->i2c_scl_pin >= 0 && pin == policy->i2c_scl_pin);
}

static bool pin_is_board_reserved(const i2s_board_pin_policy_t *policy, int pin)
{
    size_t count = policy->board_reserved_count;
    if (count > I2S_BOARD_MAX_RESERVED_PINS) {
        count = I2S_BOARD_MAX_RESERVED_PINS;
    }
    for (size_t i = 0; i < count; i++) {
        if (policy->board_reserved_pins[i] >= 0 && policy->board_reserved_pins[i] == pin) {
            return true;
        }
    }
    return false;
}

static bool pin_is_input_only(const i2s_board_pin_policy_t *policy, int pin)
{
    if (policy->chip_family == I2S_CHIP_FAMILY_ESP32) {
        return (pin == 34 || pin == 35 || pin == 36 || pin == 39);
    }
    return false;
}

static i2s_pin_validation_t check_single_pin(const i2s_board_pin_policy_t *policy,
                                             int pin,
                                             bool optional_unused,
                                             bool requires_output,
                                             const char *field)
{
    i2s_pin_validation_t res = { .err = I2S_PIN_ERR_NONE, .conflict_pin = (int8_t)pin, .field = field };

    if (pin == I2S_PIN_UNUSED) {
        if (optional_unused) {
            return res;
        }
        res.err = I2S_PIN_ERR_REQUIRED;
        return res;
    }
    if (pin < 0) {
        res.err = I2S_PIN_ERR_OUT_OF_RANGE;
        return res;
    }
    if (!pin_exists_on_chip(policy->chip_family, pin)) {
        res.err = I2S_PIN_ERR_OUT_OF_RANGE;
        return res;
    }
    if (pin_is_flash_or_psram(policy, pin)) {
        res.err = I2S_PIN_ERR_CONFLICT_FLASH_PSRAM;
        return res;
    }
    if (pin_is_usb(policy, pin)) {
        res.err = I2S_PIN_ERR_CONFLICT_USB;
        return res;
    }
    if (pin_is_uart0(policy, pin)) {
        res.err = I2S_PIN_ERR_CONFLICT_UART;
        return res;
    }
    if (pin_is_i2c(policy, pin)) {
        res.err = I2S_PIN_ERR_CONFLICT_I2C;
        return res;
    }
    if (pin_is_board_reserved(policy, pin)) {
        res.err = I2S_PIN_ERR_CONFLICT_BOARD;
        return res;
    }
    if (requires_output && pin_is_input_only(policy, pin)) {
        res.err = I2S_PIN_ERR_INPUT_ONLY;
        return res;
    }
    return res;
}

i2s_pin_validation_t i2s_pin_validate_custom(const i2s_board_pin_policy_t *policy,
                                             const i2s_pin_set_t *pins)
{
    i2s_pin_validation_t res = { .err = I2S_PIN_ERR_NONE, .conflict_pin = I2S_PIN_UNUSED, .field = NULL };
    if (policy == NULL || pins == NULL) {
        res.err = I2S_PIN_ERR_OUT_OF_RANGE;
        return res;
    }
    if (!policy->has_i2s_audio) {
        res.err = I2S_PIN_ERR_NOT_SUPPORTED;
        return res;
    }

    bool master_clocks = (pins->mclk >= 0);

    res = check_single_pin(policy, pins->bclk, false, master_clocks, "bclk");
    if (res.err != I2S_PIN_ERR_NONE) {
        return res;
    }
    res = check_single_pin(policy, pins->ws, false, master_clocks, "ws");
    if (res.err != I2S_PIN_ERR_NONE) {
        return res;
    }
    res = check_single_pin(policy, pins->din, false, false, "din");
    if (res.err != I2S_PIN_ERR_NONE) {
        return res;
    }
    res = check_single_pin(policy, pins->mclk, true, true, "mclk");
    if (res.err != I2S_PIN_ERR_NONE) {
        return res;
    }

    // Duplicate check across all active pins.
    if (pins->bclk == pins->ws) {
        res.err = I2S_PIN_ERR_DUPLICATE;
        res.conflict_pin = pins->ws;
        res.field = "ws";
        return res;
    }
    if (pins->bclk == pins->din || pins->ws == pins->din) {
        res.err = I2S_PIN_ERR_DUPLICATE;
        res.conflict_pin = pins->din;
        res.field = "din";
        return res;
    }
    if (pins->mclk >= 0 &&
        (pins->mclk == pins->bclk || pins->mclk == pins->ws || pins->mclk == pins->din)) {
        res.err = I2S_PIN_ERR_DUPLICATE;
        res.conflict_pin = pins->mclk;
        res.field = "mclk";
        return res;
    }

    return res;
}

const char *i2s_pin_err_code(i2s_pin_err_t err)
{
    switch (err) {
    case I2S_PIN_ERR_NONE:
        return "ok";
    case I2S_PIN_ERR_NOT_SUPPORTED:
        return "i2s_audio_not_supported";
    case I2S_PIN_ERR_INVALID_PROFILE:
        return "invalid_profile";
    case I2S_PIN_ERR_REQUIRED:
        return "i2s_pin_required";
    case I2S_PIN_ERR_OUT_OF_RANGE:
        return "i2s_pin_out_of_range";
    case I2S_PIN_ERR_DUPLICATE:
        return "i2s_pin_duplicate";
    case I2S_PIN_ERR_CONFLICT_FLASH_PSRAM:
        return "i2s_pin_conflict_flash_psram";
    case I2S_PIN_ERR_CONFLICT_USB:
        return "i2s_pin_conflict_usb";
    case I2S_PIN_ERR_CONFLICT_UART:
        return "i2s_pin_conflict_uart";
    case I2S_PIN_ERR_CONFLICT_I2C:
        return "i2s_pin_conflict_i2c";
    case I2S_PIN_ERR_CONFLICT_BOARD:
        return "i2s_pin_conflict_board";
    case I2S_PIN_ERR_INPUT_ONLY:
        return "i2s_pin_input_only";
    default:
        return "invalid_arg";
    }
}

void i2s_pins_blob_encode(audio_i2s_pins_blob_t *blob, const i2s_pin_set_t *pins)
{
    if (blob == NULL) {
        return;
    }
    memset(blob, 0, sizeof(*blob));
    blob->version = AUDIO_I2S_PINS_BLOB_VERSION;
    if (pins != NULL) {
        blob->bclk = pins->bclk;
        blob->ws = pins->ws;
        blob->din = pins->din;
        blob->mclk = pins->mclk;
    } else {
        blob->bclk = I2S_DEFAULT_BCLK_PIN;
        blob->ws = I2S_DEFAULT_WS_PIN;
        blob->din = I2S_DEFAULT_DIN_PIN;
        blob->mclk = I2S_PIN_UNUSED;
    }
}

bool i2s_pins_blob_decode(const void *data, size_t len, i2s_pin_set_t *out_pins)
{
    if (data == NULL || out_pins == NULL || len != sizeof(audio_i2s_pins_blob_t)) {
        return false;
    }
    audio_i2s_pins_blob_t blob;
    memcpy(&blob, data, sizeof(blob));
    if (blob.version != AUDIO_I2S_PINS_BLOB_VERSION) {
        return false;
    }
    out_pins->bclk = blob.bclk;
    out_pins->ws = blob.ws;
    out_pins->din = blob.din;
    out_pins->mclk = blob.mclk;
    return true;
}

void i2s_profile_decode_nvs_state(const i2s_board_pin_policy_t *policy,
                                  bool has_stored_profile,
                                  uint8_t stored_profile_u8,
                                  const void *pins_blob_data,
                                  size_t pins_blob_len,
                                  audio_profile_nvs_state_t *out_state)
{
    if (out_state == NULL) {
        return;
    }
    memset(out_state, 0, sizeof(*out_state));

    bool board_supports_i2s = (policy == NULL) ? true : policy->has_i2s_audio;
    audio_input_profile_t fallback = board_supports_i2s
        ? AUDIO_INPUT_PROFILE_TEF6686_I2S
        : AUDIO_INPUT_PROFILE_DISABLED;

    out_state->active_profile = fallback;
    out_state->saved_profile = fallback;
    out_state->has_saved_profile = false;
    out_state->custom_pins = default_digital_pins(policy);
    out_state->has_saved_custom_pins = false;
    out_state->migrated_from_legacy = false;

    if (!board_supports_i2s) {
        return;
    }

    // Decode optional v1 custom pins blob; ignore if absent or corrupt.
    i2s_pin_set_t decoded_pins;
    if (pins_blob_data != NULL && pins_blob_len > 0U &&
        i2s_pins_blob_decode(pins_blob_data, pins_blob_len, &decoded_pins)) {
        i2s_pin_validation_t check = i2s_pin_validate_custom(policy, &decoded_pins);
        if (check.err == I2S_PIN_ERR_NONE) {
            out_state->custom_pins = decoded_pins;
            out_state->has_saved_custom_pins = true;
        }
    }

    if (!has_stored_profile) {
        return;
    }

    if (stored_profile_u8 <= (uint8_t)AUDIO_INPUT_PROFILE_CUSTOM) {
        audio_input_profile_t p = (audio_input_profile_t)stored_profile_u8;
        if (p == AUDIO_INPUT_PROFILE_CUSTOM && !out_state->has_saved_custom_pins) {
            // Custom profile saved without valid pins blob: fall back safely to default pins.
            out_state->custom_pins = default_digital_pins(policy);
        }
        out_state->active_profile = p;
        out_state->saved_profile = p;
        out_state->has_saved_profile = true;
        if (!out_state->has_saved_custom_pins &&
            (p == AUDIO_INPUT_PROFILE_TEF6686_I2S || p == AUDIO_INPUT_PROFILE_EXTERNAL_I2S)) {
            out_state->migrated_from_legacy = true;
        }
    }
}
