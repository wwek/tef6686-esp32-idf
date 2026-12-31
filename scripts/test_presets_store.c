// Host unit test for Layer 1 shared 64-slot presets_store.
// Compile & run:
//   cc -std=c99 -Wall -Wextra -Werror -fsanitize=address,undefined -Imain \
//      scripts/test_presets_store.c main/presets_store.c -o /tmp/test_presets_store && /tmp/test_presets_store
#include "presets_store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(expr) do { \
    if (expr) { \
        g_pass++; \
    } else { \
        g_fail++; \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
    } \
} while (0)

int main(void)
{
    // 1) Compile-time size sanity for legacy v1/v2 and new v3 64-slot blob.
    CHECK(PRESETS_STORE_SLOTS == 64U);
    CHECK(sizeof(preset_legacy_v1_slot_t) == 20U);
    CHECK(sizeof(preset_legacy_v1_bank_t) == 324U);
    CHECK(sizeof(preset_legacy_v2_slot_t) == 28U);
    CHECK(sizeof(preset_legacy_v2_bank_t) == 452U);
    CHECK(sizeof(preset_entry_t) == 32U);
    CHECK(sizeof(preset_bank_t) == 2052U);

    // 2) Default bank is empty and version 3.
    preset_bank_t bank;
    presets_store_default_bank(&bank);
    CHECK(bank.version == PRESETS_STORE_VERSION);
    CHECK(presets_store_count(&bank) == 0U);
    CHECK(presets_store_find_empty(&bank) == 0);
    CHECK(presets_store_find(&bank, 0U, 97500U) == -1);

    // 3) Label sanitization (trim, strip control chars, UTF-8 safe truncation).
    char lbl[PRESETS_STORE_LABEL_MAX];
    presets_store_sanitize_label("  \x01" "CNR-1\t FM  ", lbl);
    CHECK(strcmp(lbl, "CNR-1 FM") == 0);

    // 5 Chinese chars = 15 bytes (fits exactly); 6 Chinese chars = 18 bytes -> truncate cleanly to 5 chars.
    const char *zh6 = "\xE4\xB8\xAD\xE5\xA4\xAE\xE4\xBA\xBA\xE6\xB0\x91\xE5\xB9\xBF\xE6\x92\xAD";
    presets_store_sanitize_label(zh6, lbl);
    CHECK(strlen(lbl) == 15U);
    CHECK(memcmp(lbl, zh6, 15U) == 0);

    // 4) PI sanitization.
    char pi[PRESETS_STORE_PI_MAX];
    presets_store_sanitize_pi("c0a1", pi);
    CHECK(strcmp(pi, "C0A1") == 0);
    presets_store_sanitize_pi("12g", pi);
    CHECK(pi[0] == '\0');
    presets_store_sanitize_pi(NULL, pi);
    CHECK(pi[0] == '\0');

    // 5) Legacy v1 (16 slots) -> v3 (64 slots) lossless migration.
    preset_legacy_v1_bank_t v1;
    memset(&v1, 0, sizeof(v1));
    v1.version = PRESETS_STORE_VERSION_V1;
    v1.slots[0].band = 0U;
    v1.slots[0].freq_khz = 103900U;
    strcpy(v1.slots[0].label, "CNR-1 FM");
    v1.slots[15].band = 3U;
    v1.slots[15].freq_khz = 9550U;
    strcpy(v1.slots[15].label, "31m SW");
    v1.slots[4].band = 9U; // invalid band must be dropped
    v1.slots[4].freq_khz = 90000U;

    preset_bank_t decoded;
    CHECK(presets_store_decode_blob(&v1, sizeof(v1), &decoded));
    CHECK(decoded.version == PRESETS_STORE_VERSION);
    CHECK(presets_store_count(&decoded) == 2U);
    CHECK(decoded.slots[0].freq_khz == 103900U && strcmp(decoded.slots[0].label, "CNR-1 FM") == 0);
    CHECK(decoded.slots[0].demod == PRESETS_STORE_DEMOD_AUTO);
    CHECK(decoded.slots[0].pi[0] == '\0');
    CHECK(decoded.slots[15].freq_khz == 9550U && strcmp(decoded.slots[15].label, "31m SW") == 0);
    CHECK(decoded.slots[4].freq_khz == 0U);
    CHECK(presets_store_find(&decoded, 3U, 9550U) == 15);
    CHECK(presets_store_find_empty(&decoded) == 1);

    // 6) Legacy v2 (16 slots + PI) -> v3 (64 slots) lossless migration.
    preset_legacy_v2_bank_t v2;
    memset(&v2, 0, sizeof(v2));
    v2.version = PRESETS_STORE_VERSION_V2;
    v2.slots[3].band = 0U;
    v2.slots[3].freq_khz = 97500U;
    strcpy(v2.slots[3].label, "MUSIC");
    strcpy(v2.slots[3].pi, "d3a1");
    CHECK(presets_store_decode_blob(&v2, sizeof(v2), &decoded));
    CHECK(presets_store_count(&decoded) == 1U);
    CHECK(strcmp(decoded.slots[3].pi, "D3A1") == 0);
    CHECK(decoded.slots[3].demod == PRESETS_STORE_DEMOD_AUTO);

    // 7) Full 64-slot v3 roundtrip & find/full boundary.
    presets_store_default_bank(&bank);
    for (uint8_t i = 0U; i < PRESETS_STORE_SLOTS; i++) {
        bank.slots[i].band = (uint8_t)(i % 6U);
        bank.slots[i].demod = (uint8_t)(i % 9U);
        bank.slots[i].freq_khz = 87500U + (uint32_t)i * 100U;
        snprintf(bank.slots[i].label, PRESETS_STORE_LABEL_MAX, "CH%02u", (unsigned)(i + 1U));
        if (i == 63U) {
            strcpy(bank.slots[i].pi, "beef");
        }
    }
    CHECK(presets_store_count(&bank) == 64U);
    CHECK(presets_store_find_empty(&bank) == -1);
    CHECK(presets_store_find(&bank, (uint8_t)(63U % 6U), 87500U + 6300U) == 63);

    CHECK(presets_store_decode_blob(&bank, sizeof(bank), &decoded));
    CHECK(presets_store_count(&decoded) == 64U);
    CHECK(decoded.slots[63].freq_khz == 93800U);
    CHECK(decoded.slots[63].demod == (uint8_t)(63U % 9U));
    CHECK(strcmp(decoded.slots[63].label, "CH64") == 0);
    CHECK(strcmp(decoded.slots[63].pi, "BEEF") == 0);

    // Reject wrong version or size.
    uint8_t bogus[32] = {0};
    CHECK(!presets_store_decode_blob(bogus, sizeof(bogus), &decoded));
    bank.version = 99U;
    CHECK(!presets_store_decode_blob(&bank, sizeof(bank), &decoded));

    printf("test_presets_store: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
