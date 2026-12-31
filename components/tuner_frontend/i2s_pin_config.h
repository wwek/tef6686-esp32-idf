#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Default I2S GPIO pin assignments for Headless ESP32-S3 when Kconfig macros
// are not overridden.
#define I2S_PIN_UNUSED (-1)
#define I2S_DEFAULT_BCLK_PIN 5
#define I2S_DEFAULT_WS_PIN   4
#define I2S_DEFAULT_DIN_PIN  6
#define I2S_DEFAULT_MCLK_PIN 7

#define I2S_BOARD_MAX_RESERVED_PINS 32U

typedef enum {
    AUDIO_INPUT_PROFILE_TEF6686_I2S = 0,
    AUDIO_INPUT_PROFILE_EXTERNAL_I2S = 1,
    AUDIO_INPUT_PROFILE_DISABLED = 2,
    AUDIO_INPUT_PROFILE_CUSTOM = 3,
} audio_input_profile_t;

typedef enum {
    I2S_CHIP_FAMILY_ESP32S3 = 0,
    I2S_CHIP_FAMILY_ESP32 = 1,
} i2s_chip_family_t;

typedef struct {
    int8_t bclk;
    int8_t ws;
    int8_t din;
    int8_t mclk; // -1 means MCLK disabled
} i2s_pin_set_t;

typedef struct {
    i2s_chip_family_t chip_family;
    bool has_i2s_audio;
    bool has_usb_otg;
    bool has_octal_psram;
    int8_t i2c_sda_pin;
    int8_t i2c_scl_pin;
    int8_t default_bclk_pin;
    int8_t default_ws_pin;
    int8_t default_din_pin;
    int8_t default_ext_mclk_pin;
    size_t board_reserved_count;
    int8_t board_reserved_pins[I2S_BOARD_MAX_RESERVED_PINS];
} i2s_board_pin_policy_t;

typedef enum {
    I2S_PIN_ERR_NONE = 0,
    I2S_PIN_ERR_NOT_SUPPORTED,
    I2S_PIN_ERR_INVALID_PROFILE,
    I2S_PIN_ERR_REQUIRED,
    I2S_PIN_ERR_OUT_OF_RANGE,
    I2S_PIN_ERR_DUPLICATE,
    I2S_PIN_ERR_CONFLICT_FLASH_PSRAM,
    I2S_PIN_ERR_CONFLICT_USB,
    I2S_PIN_ERR_CONFLICT_UART,
    I2S_PIN_ERR_CONFLICT_I2C,
    I2S_PIN_ERR_CONFLICT_BOARD,
    I2S_PIN_ERR_INPUT_ONLY,
} i2s_pin_err_t;

typedef struct {
    i2s_pin_err_t err;
    int8_t conflict_pin;
    const char *field;
} i2s_pin_validation_t;

// Versioned NVS blob for custom I2S GPIO pins stored under audio/i2s_pins.
// Stored alongside legacy audio/profile (u8) so upgrading from older firmware
// preserves the existing profile without touching device_cfg or tuner_cfg.
#define AUDIO_I2S_PINS_BLOB_VERSION 1U

typedef struct {
    uint16_t version;
    int8_t bclk;
    int8_t ws;
    int8_t din;
    int8_t mclk;
    uint16_t reserved;
} audio_i2s_pins_blob_t;

typedef struct {
    audio_input_profile_t active_profile;
    audio_input_profile_t saved_profile;
    bool has_saved_profile;
    i2s_pin_set_t custom_pins;
    bool has_saved_custom_pins;
    bool migrated_from_legacy;
} audio_profile_nvs_state_t;

// Return the canonical string name of an audio input profile.
const char *i2s_profile_name(audio_input_profile_t profile);

// Parse profile string. Accepts canonical names plus "default" (mapped to
// TEF6686_I2S for backward compatibility with older clients).
bool i2s_profile_parse_name(const char *name, audio_input_profile_t *out_profile);

// Return min/max GPIO index supported by the chip family.
void i2s_pin_gpio_range(i2s_chip_family_t family, int *out_min, int *out_max);

// Return default pins for a given profile under the board policy.
// For CUSTOM, pass custom_pins (NULL falls back to board default BCLK/WS/DIN + MCLK=-1).
i2s_pin_set_t i2s_pin_resolve_for_profile(const i2s_board_pin_policy_t *policy,
                                          audio_input_profile_t profile,
                                          const i2s_pin_set_t *custom_pins);

// True if the resolved profile acts as I2S clock master.
bool i2s_profile_is_master(audio_input_profile_t profile, const i2s_pin_set_t *pins);

// True if the profile enables I2S capture on this board.
bool i2s_profile_is_enabled(const i2s_board_pin_policy_t *policy, audio_input_profile_t profile);

// Validate a custom I2S GPIO pin set against chip and board constraints.
i2s_pin_validation_t i2s_pin_validate_custom(const i2s_board_pin_policy_t *policy,
                                             const i2s_pin_set_t *pins);

// Map validation error enum to stable, i18n-friendly API error code.
const char *i2s_pin_err_code(i2s_pin_err_t err);

// Encode/decode the versioned custom pins blob.
void i2s_pins_blob_encode(audio_i2s_pins_blob_t *blob, const i2s_pin_set_t *pins);
bool i2s_pins_blob_decode(const void *data, size_t len, i2s_pin_set_t *out_pins);

// Losslessly decode legacy (profile-only u8) or v1 (profile + i2s_pins blob)
// NVS state into a validated runtime state.
void i2s_profile_decode_nvs_state(const i2s_board_pin_policy_t *policy,
                                  bool has_stored_profile,
                                  uint8_t stored_profile_u8,
                                  const void *pins_blob_data,
                                  size_t pins_blob_len,
                                  audio_profile_nvs_state_t *out_state);

#ifdef __cplusplus
}
#endif
