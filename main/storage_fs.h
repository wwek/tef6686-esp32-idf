// Layer 1 Storage Filesystem Wrapper (LittleFS on optional "storage" partition).
// Mounts 448 KB LittleFS with wear-leveling and automatic format-on-corruption
// on 4MB boards (pe5pvb_esp32_ili9341, dp666) while gracefully returning
// ESP_ERR_NOT_FOUND on partitions without a "storage" slot (headless_esp32s3).
#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>

#define STORAGE_FS_MOUNT_POINT     "/storage"
#define STORAGE_FS_PARTITION_LABEL "storage"

esp_err_t storage_fs_init(void);
bool storage_fs_is_mounted(void);
esp_err_t storage_fs_get_info(size_t *total_bytes, size_t *used_bytes);
size_t storage_fs_free_bytes(void);
const char *storage_fs_mount_point(void);
