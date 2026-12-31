#include "presets_store.h"

#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "presets_store";
static preset_bank_t s_bank;
static bool s_initialized;
static SemaphoreHandle_t s_lock;
#endif

void presets_store_default_bank(preset_bank_t *bank)
{
    if (bank == NULL) {
        return;
    }
    memset(bank, 0, sizeof(*bank));
    bank->version = PRESETS_STORE_VERSION;
}

bool presets_store_entry_is_valid(const preset_entry_t *slot)
{
    if (slot == NULL || slot->freq_khz == 0U) {
        return false;
    }
    if (slot->band > PRESETS_STORE_BAND_MAX) {
        return false;
    }
    if (slot->freq_khz < 5U || slot->freq_khz > 327100U) {
        return false;
    }
    return true;
}

void presets_store_sanitize_label(const char *src, char out[PRESETS_STORE_LABEL_MAX])
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, PRESETS_STORE_LABEL_MAX);
    if (src == NULL) {
        return;
    }

    size_t n = 0U;
    bool started = false;
    for (size_t i = 0U; src[i] != '\0' && n < PRESETS_STORE_LABEL_MAX - 1U; i++) {
        unsigned char c = (unsigned char)src[i];
        // Drop ASCII control chars and normalize leading whitespace.
        if (c < 0x20U || c == 0x7FU) {
            continue;
        }
        if (!started && c == ' ') {
            continue;
        }
        started = true;
        out[n++] = (char)c;
    }
    while (n > 0U && out[n - 1U] == ' ') {
        out[--n] = '\0';
    }
    // Keep UTF-8 multi-byte sequences intact when truncating at byte limit.
    while (n > 0U) {
        unsigned char last = (unsigned char)out[n - 1U];
        if ((last & 0x80U) == 0U) {
            break;
        }
        size_t lead = n - 1U;
        while (lead > 0U && (((unsigned char)out[lead] & 0xC0U) == 0x80U)) {
            lead--;
        }
        unsigned char lbyte = (unsigned char)out[lead];
        size_t expect = 1U;
        if ((lbyte & 0xE0U) == 0xC0U) expect = 2U;
        else if ((lbyte & 0xF0U) == 0xE0U) expect = 3U;
        else if ((lbyte & 0xF8U) == 0xF0U) expect = 4U;
        else expect = 99U; // stray continuation byte
        if (lead + expect == n) {
            break;
        }
        while (n > lead) {
            out[--n] = '\0';
        }
    }
}

void presets_store_sanitize_pi(const char *src, char out[PRESETS_STORE_PI_MAX])
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, PRESETS_STORE_PI_MAX);
    if (src == NULL || src[0] == '\0') {
        return;
    }

    char tmp[PRESETS_STORE_PI_MAX] = {0};
    size_t n = 0U;
    for (size_t i = 0U; src[i] != '\0' && n < 4U; i++) {
        char c = src[i];
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F')) {
            tmp[n++] = c;
        } else if (c >= 'a' && c <= 'f') {
            tmp[n++] = (char)(c - 'a' + 'A');
        }
    }
    if (n == 4U) {
        memcpy(out, tmp, PRESETS_STORE_PI_MAX);
    }
}

static uint8_t sanitize_demod(uint8_t demod)
{
    if (demod <= PRESETS_STORE_DEMOD_MAX) {
        return demod;
    }
    return PRESETS_STORE_DEMOD_AUTO;
}

bool presets_store_decode_blob(const void *blob, size_t len, preset_bank_t *out)
{
    if (blob == NULL || out == NULL) {
        return false;
    }

    if (len == sizeof(preset_bank_t)) {
        preset_bank_t v3;
        memcpy(&v3, blob, sizeof(v3));
        if (v3.version != PRESETS_STORE_VERSION) {
            return false;
        }
        v3.reserved = 0U;
        for (uint8_t i = 0U; i < PRESETS_STORE_SLOTS; i++) {
            preset_entry_t *s = &v3.slots[i];
            if (!presets_store_entry_is_valid(s)) {
                memset(s, 0, sizeof(*s));
                continue;
            }
            char clean_label[PRESETS_STORE_LABEL_MAX];
            char clean_pi[PRESETS_STORE_PI_MAX];
            s->label[PRESETS_STORE_LABEL_MAX - 1U] = '\0';
            s->pi[PRESETS_STORE_PI_MAX - 1U] = '\0';
            presets_store_sanitize_label(s->label, clean_label);
            presets_store_sanitize_pi(s->pi, clean_pi);
            memcpy(s->label, clean_label, sizeof(s->label));
            memcpy(s->pi, clean_pi, sizeof(s->pi));
            s->demod = sanitize_demod(s->demod);
            memset(s->reserved, 0, sizeof(s->reserved));
            memset(s->pi_pad, 0, sizeof(s->pi_pad));
        }
        *out = v3;
        return true;
    }

    if (len == sizeof(preset_legacy_v2_bank_t)) {
        preset_legacy_v2_bank_t v2;
        memcpy(&v2, blob, sizeof(v2));
        if (v2.version != PRESETS_STORE_VERSION_V2) {
            return false;
        }
        presets_store_default_bank(out);
        for (uint8_t i = 0U; i < PRESETS_STORE_LEGACY_SLOTS; i++) {
            preset_entry_t *dst = &out->slots[i];
            dst->freq_khz = v2.slots[i].freq_khz;
            dst->band = v2.slots[i].band;
            dst->demod = PRESETS_STORE_DEMOD_AUTO;
            if (!presets_store_entry_is_valid(dst)) {
                memset(dst, 0, sizeof(*dst));
                continue;
            }
            char raw_label[PRESETS_STORE_LEGACY_LABEL_MAX];
            memcpy(raw_label, v2.slots[i].label, sizeof(raw_label));
            raw_label[sizeof(raw_label) - 1U] = '\0';
            presets_store_sanitize_label(raw_label, dst->label);
            char raw_pi[PRESETS_STORE_PI_MAX];
            memcpy(raw_pi, v2.slots[i].pi, sizeof(raw_pi));
            raw_pi[sizeof(raw_pi) - 1U] = '\0';
            presets_store_sanitize_pi(raw_pi, dst->pi);
        }
        return true;
    }

    if (len == sizeof(preset_legacy_v1_bank_t)) {
        preset_legacy_v1_bank_t v1;
        memcpy(&v1, blob, sizeof(v1));
        if (v1.version != PRESETS_STORE_VERSION_V1) {
            return false;
        }
        presets_store_default_bank(out);
        for (uint8_t i = 0U; i < PRESETS_STORE_LEGACY_SLOTS; i++) {
            preset_entry_t *dst = &out->slots[i];
            dst->freq_khz = v1.slots[i].freq_khz;
            dst->band = v1.slots[i].band;
            dst->demod = PRESETS_STORE_DEMOD_AUTO;
            if (!presets_store_entry_is_valid(dst)) {
                memset(dst, 0, sizeof(*dst));
                continue;
            }
            char raw_label[PRESETS_STORE_LEGACY_LABEL_MAX];
            memcpy(raw_label, v1.slots[i].label, sizeof(raw_label));
            raw_label[sizeof(raw_label) - 1U] = '\0';
            presets_store_sanitize_label(raw_label, dst->label);
        }
        return true;
    }

    return false;
}

int presets_store_find(const preset_bank_t *bank, uint8_t band, uint32_t freq_khz)
{
    if (bank == NULL || freq_khz == 0U) {
        return -1;
    }
    for (uint8_t i = 0U; i < PRESETS_STORE_SLOTS; i++) {
        const preset_entry_t *slot = &bank->slots[i];
        if (presets_store_entry_is_valid(slot) &&
            slot->band == band &&
            slot->freq_khz == freq_khz) {
            return (int)i;
        }
    }
    return -1;
}

int presets_store_find_empty(const preset_bank_t *bank)
{
    if (bank == NULL) {
        return -1;
    }
    for (uint8_t i = 0U; i < PRESETS_STORE_SLOTS; i++) {
        if (!presets_store_entry_is_valid(&bank->slots[i])) {
            return (int)i;
        }
    }
    return -1;
}

uint8_t presets_store_count(const preset_bank_t *bank)
{
    if (bank == NULL) {
        return 0U;
    }
    uint8_t count = 0U;
    for (uint8_t i = 0U; i < PRESETS_STORE_SLOTS; i++) {
        if (presets_store_entry_is_valid(&bank->slots[i])) {
            count++;
        }
    }
    return count;
}

#ifdef ESP_PLATFORM

static void lock_store(void)
{
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }
}

static void unlock_store(void)
{
    if (s_lock != NULL) {
        xSemaphoreGive(s_lock);
    }
}

static bool load_blob_from_ns(const char *ns, const char *key, preset_bank_t *out, size_t *out_len)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(ns, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        return false;
    }

    size_t blob_len = 0U;
    err = nvs_get_blob(handle, key, NULL, &blob_len);
    if (err != ESP_OK ||
        (blob_len != sizeof(preset_bank_t) &&
         blob_len != sizeof(preset_legacy_v2_bank_t) &&
         blob_len != sizeof(preset_legacy_v1_bank_t))) {
        nvs_close(handle);
        return false;
    }

    void *buf = calloc(1U, blob_len);
    if (buf == NULL) {
        nvs_close(handle);
        return false;
    }
    size_t read_len = blob_len;
    err = nvs_get_blob(handle, key, buf, &read_len);
    nvs_close(handle);

    bool ok = (err == ESP_OK) && presets_store_decode_blob(buf, read_len, out);
    free(buf);
    if (ok && out_len != NULL) {
        *out_len = read_len;
    }
    return ok;
}

static esp_err_t save_bank_if_changed_locked(const preset_bank_t *next)
{
    if (memcmp(next, &s_bank, sizeof(*next)) == 0) {
        return ESP_OK;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(PRESETS_STORE_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open(%s/%s) failed: %s",
                 PRESETS_STORE_NAMESPACE, PRESETS_STORE_KEY, esp_err_to_name(err));
        return err;
    }

    err = nvs_set_blob(handle, PRESETS_STORE_KEY, next, sizeof(*next));
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_set_blob(%s/%s) failed: %s",
                 PRESETS_STORE_NAMESPACE, PRESETS_STORE_KEY, esp_err_to_name(err));
        return err;
    }
    s_bank = *next;
    return ESP_OK;
}

esp_err_t presets_store_init(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    lock_store();
    presets_store_default_bank(&s_bank);
    size_t loaded_len = 0U;
    if (load_blob_from_ns(PRESETS_STORE_NAMESPACE, PRESETS_STORE_KEY, &s_bank, &loaded_len)) {
        ESP_LOGI(TAG, "loaded %u/%u presets (blob %u B)",
                 (unsigned)presets_store_count(&s_bank),
                 (unsigned)PRESETS_STORE_SLOTS,
                 (unsigned)loaded_len);
    } else if (load_blob_from_ns(PRESETS_STORE_LEGACY_NAMESPACE, PRESETS_STORE_LEGACY_KEY,
                                 &s_bank, &loaded_len)) {
        // Read-only lazy migration: written to tuner_presets/bank on first user mutation.
        ESP_LOGI(TAG, "migrated %u legacy presets from %s/%s (blob %u B)",
                 (unsigned)presets_store_count(&s_bank),
                 PRESETS_STORE_LEGACY_NAMESPACE,
                 PRESETS_STORE_LEGACY_KEY,
                 (unsigned)loaded_len);
    } else {
        ESP_LOGI(TAG, "no saved presets, starting empty (%u slots)",
                 (unsigned)PRESETS_STORE_SLOTS);
    }
    s_initialized = true;
    unlock_store();
    return ESP_OK;
}

void presets_store_get_all(preset_bank_t *out)
{
    if (out == NULL) {
        return;
    }
    if (!s_initialized) {
        presets_store_default_bank(out);
        return;
    }
    lock_store();
    *out = s_bank;
    unlock_store();
}

bool presets_store_get_slot(uint8_t index, preset_entry_t *out)
{
    if (index >= PRESETS_STORE_SLOTS || out == NULL || !s_initialized) {
        return false;
    }
    lock_store();
    *out = s_bank.slots[index];
    unlock_store();
    return presets_store_entry_is_valid(out);
}

esp_err_t presets_store_save(uint8_t index, uint8_t band, uint8_t demod,
                             uint32_t freq_khz, const char *label, const char *pi)
{
    if (index >= PRESETS_STORE_SLOTS) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    preset_entry_t entry;
    memset(&entry, 0, sizeof(entry));
    entry.freq_khz = freq_khz;
    entry.band = band;
    entry.demod = sanitize_demod(demod);
    presets_store_sanitize_label(label, entry.label);
    presets_store_sanitize_pi(pi, entry.pi);
    if (!presets_store_entry_is_valid(&entry)) {
        return ESP_ERR_INVALID_ARG;
    }

    lock_store();
    preset_bank_t next = s_bank;
    next.version = PRESETS_STORE_VERSION;
    next.reserved = 0U;
    next.slots[index] = entry;
    esp_err_t err = save_bank_if_changed_locked(&next);
    unlock_store();
    return err;
}

esp_err_t presets_store_clear(uint8_t index)
{
    if (index >= PRESETS_STORE_SLOTS) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    lock_store();
    preset_bank_t next = s_bank;
    next.version = PRESETS_STORE_VERSION;
    next.reserved = 0U;
    memset(&next.slots[index], 0, sizeof(next.slots[index]));
    esp_err_t err = save_bank_if_changed_locked(&next);
    unlock_store();
    return err;
}

esp_err_t presets_store_clear_all(void)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    preset_bank_t next;
    presets_store_default_bank(&next);

    lock_store();
    esp_err_t err = save_bank_if_changed_locked(&next);
    unlock_store();
    return err;
}

#endif
