#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>

#define AUTH_MANAGER_TOKEN_HEX_LEN 32

typedef struct {
    bool password_changed;
    bool default_password_active;
    uint32_t failed_attempts;
    uint32_t lock_remaining_s;
} auth_manager_status_t;

esp_err_t auth_manager_init(void);
bool auth_manager_verify_password(const char *password);
esp_err_t auth_manager_create_session(const char *password, char *token, size_t token_len);
bool auth_manager_verify_token(const char *token);
esp_err_t auth_manager_set_password(const char *new_password);
esp_err_t auth_manager_reset_password(void);
void auth_manager_get_status(auth_manager_status_t *status);
