#include "storage_fs.h"

#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_partition.h"

static const char *TAG = "storage_fs";
static bool s_mounted;

esp_err_t storage_fs_init(void)
{
    if (s_mounted) {
        return ESP_OK;
    }

    const esp_partition_t *part = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, STORAGE_FS_PARTITION_LABEL);
    if (part == NULL) {
        ESP_LOGI(TAG, "no '%s' partition in table; LittleFS disabled", STORAGE_FS_PARTITION_LABEL);
        return ESP_ERR_NOT_FOUND;
    }

    esp_vfs_littlefs_conf_t conf = {
        .base_path = STORAGE_FS_MOUNT_POINT,
        .partition_label = STORAGE_FS_PARTITION_LABEL,
        .format_if_mount_failed = true,
        .dont_mount = false,
    };

    esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LittleFS mount failed on '%s': %s",
                 STORAGE_FS_PARTITION_LABEL, esp_err_to_name(err));
        return err;
    }

    s_mounted = true;
    size_t total = 0U;
    size_t used = 0U;
    if (esp_littlefs_info(STORAGE_FS_PARTITION_LABEL, &total, &used) == ESP_OK) {
        ESP_LOGI(TAG, "LittleFS mounted at %s (used=%u / total=%u bytes)",
                 STORAGE_FS_MOUNT_POINT, (unsigned)used, (unsigned)total);
    }
    return ESP_OK;
}

bool storage_fs_is_mounted(void)
{
    return s_mounted;
}

esp_err_t storage_fs_get_info(size_t *total_bytes, size_t *used_bytes)
{
    if (!s_mounted) {
        if (total_bytes != NULL) *total_bytes = 0U;
        if (used_bytes != NULL) *used_bytes = 0U;
        return ESP_ERR_INVALID_STATE;
    }
    size_t total = 0U;
    size_t used = 0U;
    esp_err_t err = esp_littlefs_info(STORAGE_FS_PARTITION_LABEL, &total, &used);
    if (err == ESP_OK) {
        if (total_bytes != NULL) *total_bytes = total;
        if (used_bytes != NULL) *used_bytes = used;
    }
    return err;
}

size_t storage_fs_free_bytes(void)
{
    size_t total = 0U;
    size_t used = 0U;
    if (storage_fs_get_info(&total, &used) != ESP_OK || used >= total) {
        return 0U;
    }
    return total - used;
}

const char *storage_fs_mount_point(void)
{
    return STORAGE_FS_MOUNT_POINT;
}
