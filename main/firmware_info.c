#include "firmware_info.h"

#include "board_config.h"
#include "board_rtc.h"
#include "tef6686.h"
#include "tef6686_xtal_config.h"
#include "version.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "sdkconfig.h"
#if CONFIG_SPIRAM
#include "esp_psram.h"
#endif
#include <inttypes.h>
#include <stdio.h>

static const char *chip_model_name(esp_chip_model_t model)
{
    switch (model) {
    case CHIP_ESP32:
        return "ESP32";
    case CHIP_ESP32S2:
        return "ESP32-S2";
    case CHIP_ESP32S3:
        return "ESP32-S3";
    case CHIP_ESP32C3:
        return "ESP32-C3";
    case CHIP_ESP32C2:
        return "ESP32-C2";
    case CHIP_ESP32C6:
        return "ESP32-C6";
    case CHIP_ESP32H2:
        return "ESP32-H2";
    case CHIP_ESP32P4:
        return "ESP32-P4";
    case CHIP_ESP32C61:
        return "ESP32-C61";
#if defined(CHIP_ESP32C5)
    case CHIP_ESP32C5:
        return "ESP32-C5";
#endif
    case CHIP_POSIX_LINUX:
        return "POSIX";
    default:
        return "UNKNOWN";
    }
}

static uint32_t configured_flash_size_bytes(void)
{
#if CONFIG_ESPTOOLPY_FLASHSIZE_1MB
    return 1U * 1024U * 1024U;
#elif CONFIG_ESPTOOLPY_FLASHSIZE_2MB
    return 2U * 1024U * 1024U;
#elif CONFIG_ESPTOOLPY_FLASHSIZE_4MB
    return 4U * 1024U * 1024U;
#elif CONFIG_ESPTOOLPY_FLASHSIZE_8MB
    return 8U * 1024U * 1024U;
#elif CONFIG_ESPTOOLPY_FLASHSIZE_16MB
    return 16U * 1024U * 1024U;
#elif CONFIG_ESPTOOLPY_FLASHSIZE_32MB
    return 32U * 1024U * 1024U;
#elif CONFIG_ESPTOOLPY_FLASHSIZE_64MB
    return 64U * 1024U * 1024U;
#elif CONFIG_ESPTOOLPY_FLASHSIZE_128MB
    return 128U * 1024U * 1024U;
#else
    return 0;
#endif
}

static uint32_t get_flash_size_bytes(void)
{
    uint32_t flash_size = 0;

    if (esp_flash_get_physical_size(NULL, &flash_size) == ESP_OK && flash_size > 0) {
        return flash_size;
    }
    if (esp_flash_get_size(NULL, &flash_size) == ESP_OK && flash_size > 0) {
        return flash_size;
    }

    return configured_flash_size_bytes();
}

static const char *board_profile_name(uint32_t flash_size, uint32_t psram_size)
{
#if defined(CONFIG_TEF_BOARD_PE5PVB_ESP32_ILI9341) || defined(CONFIG_TEF_BOARD_DP666) \
    || defined(CONFIG_TEF_BOARD_ATTAKY) || defined(CONFIG_TEF_BOARD_DISPLAY_ESP32S3)
    (void)flash_size;
    (void)psram_size;
    return BOARD_ID_STR;
#else
    if (flash_size == 16U * 1024U * 1024U && psram_size == 8U * 1024U * 1024U) {
        return "N16R8";
    }
    if (flash_size == 8U * 1024U * 1024U && psram_size == 8U * 1024U * 1024U) {
        return "N8R8";
    }
    return BOARD_ID_STR;
#endif
}

void firmware_info_format_line(char *buf, size_t len, const char *prefix)
{
    if (buf == NULL || len == 0) {
        return;
    }

    esp_chip_info_t chip_info = {0};
    esp_chip_info(&chip_info);

    uint32_t flash_size = get_flash_size_bytes();
#if CONFIG_SPIRAM
    bool psram_enabled = esp_psram_is_initialized();
    uint32_t psram_size = psram_enabled ? (uint32_t)esp_psram_get_size() : 0;
#else
    uint32_t psram_size = 0;
#endif
    uint8_t xtal = tef6686_xtal_config_get_active();

    const char *pfx = prefix ? prefix : "INFO";
    const char sep = (pfx[0] == '@') ? ',' : ' ';

    (void)snprintf(buf,
                   len,
                   "%s%cversion=%s,commit=%s,branch=%s,date=%s,board=%s,chip=%s,rev=%d,cores=%d,flash=%" PRIu32 ",psram=%" PRIu32 ",xtal=%u,xtal_name=%s,xtal_hz=%" PRIu32 ",tef_patch=%d,rtc=%s,i2s=%d,repo=%s",
                   pfx,
                   sep,
                   FIRMWARE_VERSION,
                   FIRMWARE_COMMIT,
                   FIRMWARE_BRANCH,
                   FIRMWARE_BUILD_DATE,
                   board_profile_name(flash_size, psram_size),
                   chip_model_name(chip_info.model),
                   chip_info.revision,
                   chip_info.cores,
                   flash_size,
                   psram_size,
                   (unsigned)xtal,
                   tef6686_xtal_type_name(xtal),
                   tef6686_xtal_type_hz(xtal),
                   tef6686_get_patch_version(),
                   board_rtc_get_chip_name(),
                   BOARD_HAS_I2S_AUDIO ? 1 : 0,
                   FIRMWARE_REPO_URL);
}
