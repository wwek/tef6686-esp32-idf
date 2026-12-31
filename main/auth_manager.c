#include "auth_manager.h"

#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#ifndef CONFIG_WEB_ADMIN_DEFAULT_PASSWORD
#define CONFIG_WEB_ADMIN_DEFAULT_PASSWORD "tef6686"
#endif

#define AUTH_NVS_NAMESPACE "auth"
#define AUTH_NVS_KEY_VERSION "version"
#define AUTH_NVS_KEY_SALT "salt"
#define AUTH_NVS_KEY_HASH "hash"
#define AUTH_VERSION 1U
#define AUTH_SALT_LEN 16
#define AUTH_HASH_LEN 32
#define AUTH_MIN_PASSWORD_LEN 4
#define AUTH_MAX_PASSWORD_LEN 63
#define AUTH_SESSION_TTL_US (30LL * 60LL * 1000000LL)
#define AUTH_FAIL_LIMIT 5U
#define AUTH_FAIL_LOCK_US (30LL * 1000000LL)

static const char *TAG = "auth_manager";

static uint8_t s_salt[AUTH_SALT_LEN];
static uint8_t s_hash[AUTH_HASH_LEN];
static bool s_has_saved_password;
static char s_session_token[AUTH_MANAGER_TOKEN_HEX_LEN + 1];
static int64_t s_session_expires_us;
static uint32_t s_failed_attempts;
static int64_t s_locked_until_us;
static SemaphoreHandle_t s_auth_mutex;

static esp_err_t ensure_auth_mutex(void)
{
    if (s_auth_mutex != NULL) {
        return ESP_OK;
    }

    s_auth_mutex = xSemaphoreCreateMutex();
    return s_auth_mutex != NULL ? ESP_OK : ESP_ERR_NO_MEM;
}

static bool lock_auth(void)
{
    if (ensure_auth_mutex() != ESP_OK) {
        return false;
    }
    return xSemaphoreTake(s_auth_mutex, portMAX_DELAY) == pdTRUE;
}

static void unlock_auth(void)
{
    if (s_auth_mutex != NULL) {
        xSemaphoreGive(s_auth_mutex);
    }
}

static bool password_len_valid(const char *password)
{
    if (password == NULL) {
        return false;
    }

    size_t len = strnlen(password, AUTH_MAX_PASSWORD_LEN + 1);
    return len >= AUTH_MIN_PASSWORD_LEN && len <= AUTH_MAX_PASSWORD_LEN;
}

static void fill_random(uint8_t *buf, size_t len)
{
    size_t offset = 0;

    while (offset < len) {
        uint32_t value = esp_random();
        size_t copy_len = len - offset;
        if (copy_len > sizeof(value)) {
            copy_len = sizeof(value);
        }
        memcpy(buf + offset, &value, copy_len);
        offset += copy_len;
    }
}

static void bytes_to_hex(const uint8_t *bytes, size_t bytes_len, char *hex, size_t hex_len)
{
    static const char digits[] = "0123456789abcdef";

    if (hex_len == 0) {
        return;
    }

    size_t out = 0;
    for (size_t i = 0; i < bytes_len && out + 2 < hex_len; i++) {
        hex[out++] = digits[(bytes[i] >> 4) & 0x0F];
        hex[out++] = digits[bytes[i] & 0x0F];
    }
    hex[out] = '\0';
}

static void hash_password(const uint8_t *salt, const char *password, uint8_t out_hash[AUTH_HASH_LEN])
{
    mbedtls_sha256_context ctx;

    mbedtls_sha256_init(&ctx);
    (void)mbedtls_sha256_starts(&ctx, 0);
    (void)mbedtls_sha256_update(&ctx, salt, AUTH_SALT_LEN);
    (void)mbedtls_sha256_update(&ctx, (const unsigned char *)password, strlen(password));
    (void)mbedtls_sha256_finish(&ctx, out_hash);
    mbedtls_sha256_free(&ctx);
}

static bool hash_equals(const uint8_t *a, const uint8_t *b, size_t len)
{
    uint8_t diff = 0;

    for (size_t i = 0; i < len; i++) {
        diff |= a[i] ^ b[i];
    }
    return diff == 0;
}

static bool auth_locked(void)
{
    int64_t now = esp_timer_get_time();
    return s_locked_until_us > now;
}

static void record_auth_failure(void)
{
    s_failed_attempts++;
    if (s_failed_attempts >= AUTH_FAIL_LIMIT) {
        s_locked_until_us = esp_timer_get_time() + AUTH_FAIL_LOCK_US;
        ESP_LOGW(TAG, "Web admin password attempts locked for 30 seconds");
    }
}

static void record_auth_success(void)
{
    s_failed_attempts = 0;
    s_locked_until_us = 0;
}

static bool verify_password_locked(const char *password)
{
    if (auth_locked() || !password_len_valid(password)) {
        record_auth_failure();
        return false;
    }

    bool ok = false;
    if (s_has_saved_password) {
        uint8_t hash[AUTH_HASH_LEN];
        hash_password(s_salt, password, hash);
        ok = hash_equals(hash, s_hash, sizeof(hash));
    } else {
        ok = strcmp(password, CONFIG_WEB_ADMIN_DEFAULT_PASSWORD) == 0;
    }

    if (ok) {
        record_auth_success();
    } else {
        record_auth_failure();
    }
    return ok;
}

esp_err_t auth_manager_init(void)
{
    esp_err_t mutex_err = ensure_auth_mutex();
    if (mutex_err != ESP_OK) {
        return mutex_err;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(AUTH_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "no saved Web admin password, using default password");
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open auth NVS failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t version = 0;
    size_t salt_len = sizeof(s_salt);
    size_t hash_len = sizeof(s_hash);
    err = nvs_get_u8(handle, AUTH_NVS_KEY_VERSION, &version);
    if (err == ESP_OK) {
        err = nvs_get_blob(handle, AUTH_NVS_KEY_SALT, s_salt, &salt_len);
    }
    if (err == ESP_OK) {
        err = nvs_get_blob(handle, AUTH_NVS_KEY_HASH, s_hash, &hash_len);
    }
    nvs_close(handle);

    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "saved Web admin password is absent, using default password");
        return ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "read auth NVS failed: %s", esp_err_to_name(err));
        return err;
    }
    if (version != AUTH_VERSION || salt_len != AUTH_SALT_LEN || hash_len != AUTH_HASH_LEN) {
        ESP_LOGW(TAG, "invalid auth NVS data, using default password");
        return ESP_OK;
    }

    s_has_saved_password = true;
    ESP_LOGI(TAG, "saved Web admin password loaded");
    return ESP_OK;
}

bool auth_manager_verify_password(const char *password)
{
    if (!lock_auth()) {
        return false;
    }
    bool ok = verify_password_locked(password);
    unlock_auth();
    return ok;
}

esp_err_t auth_manager_create_session(const char *password, char *token, size_t token_len)
{
    if (token == NULL || token_len < AUTH_MANAGER_TOKEN_HEX_LEN + 1) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!lock_auth()) {
        return ESP_ERR_NO_MEM;
    }
    if (auth_locked()) {
        unlock_auth();
        return ESP_ERR_TIMEOUT;
    }
    if (!verify_password_locked(password)) {
        unlock_auth();
        return ESP_ERR_INVALID_STATE;
    }

    uint8_t random_bytes[AUTH_MANAGER_TOKEN_HEX_LEN / 2];
    fill_random(random_bytes, sizeof(random_bytes));
    bytes_to_hex(random_bytes, sizeof(random_bytes), s_session_token, sizeof(s_session_token));
    s_session_expires_us = esp_timer_get_time() + AUTH_SESSION_TTL_US;
    memcpy(token, s_session_token, AUTH_MANAGER_TOKEN_HEX_LEN + 1);
    unlock_auth();
    return ESP_OK;
}

bool auth_manager_verify_token(const char *token)
{
    if (!lock_auth()) {
        return false;
    }
    if (token == NULL || s_session_token[0] == '\0') {
        unlock_auth();
        return false;
    }
    if (esp_timer_get_time() > s_session_expires_us) {
        s_session_token[0] = '\0';
        s_session_expires_us = 0;
        unlock_auth();
        return false;
    }
    if (strlen(token) != AUTH_MANAGER_TOKEN_HEX_LEN) {
        unlock_auth();
        return false;
    }
    bool ok = strcmp(token, s_session_token) == 0;
    unlock_auth();
    return ok;
}

esp_err_t auth_manager_set_password(const char *new_password)
{
    if (!password_len_valid(new_password)) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t salt[AUTH_SALT_LEN];
    uint8_t hash[AUTH_HASH_LEN];
    fill_random(salt, sizeof(salt));
    hash_password(salt, new_password, hash);

    if (!lock_auth()) {
        return ESP_ERR_NO_MEM;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(AUTH_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open auth NVS for write failed: %s", esp_err_to_name(err));
        unlock_auth();
        return err;
    }

    err = nvs_set_u8(handle, AUTH_NVS_KEY_VERSION, AUTH_VERSION);
    if (err == ESP_OK) {
        err = nvs_set_blob(handle, AUTH_NVS_KEY_SALT, salt, sizeof(salt));
    }
    if (err == ESP_OK) {
        err = nvs_set_blob(handle, AUTH_NVS_KEY_HASH, hash, sizeof(hash));
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save Web admin password failed: %s", esp_err_to_name(err));
        unlock_auth();
        return err;
    }

    memcpy(s_salt, salt, sizeof(s_salt));
    memcpy(s_hash, hash, sizeof(s_hash));
    s_has_saved_password = true;
    s_session_token[0] = '\0';
    s_session_expires_us = 0;
    unlock_auth();
    ESP_LOGI(TAG, "Web admin password changed");
    return ESP_OK;
}

esp_err_t auth_manager_reset_password(void)
{
    if (!lock_auth()) {
        return ESP_ERR_NO_MEM;
    }

    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(AUTH_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_OK;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open auth NVS for reset failed: %s", esp_err_to_name(err));
        unlock_auth();
        return err;
    }

    if (handle != 0) {
        esp_err_t erase_err = nvs_erase_key(handle, AUTH_NVS_KEY_VERSION);
        if (erase_err != ESP_OK && erase_err != ESP_ERR_NVS_NOT_FOUND) {
            err = erase_err;
        }
        erase_err = nvs_erase_key(handle, AUTH_NVS_KEY_SALT);
        if (err == ESP_OK && erase_err != ESP_OK && erase_err != ESP_ERR_NVS_NOT_FOUND) {
            err = erase_err;
        }
        erase_err = nvs_erase_key(handle, AUTH_NVS_KEY_HASH);
        if (err == ESP_OK && erase_err != ESP_OK && erase_err != ESP_ERR_NVS_NOT_FOUND) {
            err = erase_err;
        }
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        nvs_close(handle);
    }

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "reset Web admin password failed: %s", esp_err_to_name(err));
        unlock_auth();
        return err;
    }

    memset(s_salt, 0, sizeof(s_salt));
    memset(s_hash, 0, sizeof(s_hash));
    s_has_saved_password = false;
    s_session_token[0] = '\0';
    s_session_expires_us = 0;
    record_auth_success();
    unlock_auth();
    ESP_LOGI(TAG, "Web admin password reset to default");
    return ESP_OK;
}

void auth_manager_get_status(auth_manager_status_t *status)
{
    if (status == NULL) {
        return;
    }

    if (!lock_auth()) {
        return;
    }
    status->password_changed = s_has_saved_password;
    status->default_password_active = !s_has_saved_password;
    status->failed_attempts = s_failed_attempts;
    int64_t now = esp_timer_get_time();
    if (s_locked_until_us > now) {
        status->lock_remaining_s = (uint32_t)((s_locked_until_us - now + 999999LL) / 1000000LL);
    } else {
        status->lock_remaining_s = 0U;
    }
    unlock_auth();
}
