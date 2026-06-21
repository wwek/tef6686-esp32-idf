#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

#define TEF6686_XTAL_TYPE_4M      0U
#define TEF6686_XTAL_TYPE_9216K   1U
#define TEF6686_XTAL_TYPE_12M     2U
#define TEF6686_XTAL_TYPE_55M     3U

esp_err_t tef6686_xtal_config_init(void);
bool tef6686_xtal_type_is_valid(uint8_t type);
uint8_t tef6686_xtal_config_get_active(void);
uint8_t tef6686_xtal_config_get_default(void);
bool tef6686_xtal_config_get_saved(uint8_t *type);
esp_err_t tef6686_xtal_config_save(uint8_t type);
esp_err_t tef6686_xtal_config_clear_saved(void);
const char *tef6686_xtal_type_name(uint8_t type);
uint32_t tef6686_xtal_type_hz(uint8_t type);
