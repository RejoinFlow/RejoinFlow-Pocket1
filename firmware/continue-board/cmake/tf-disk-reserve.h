/* Included by the generated IDF 5.5.4 single-volume SD/FatFs adapter. */
#pragma once
#include "esp_attr.h"
#include "esp_memory_utils.h"
#include "sdmmc_cmd.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* All application TF disk I/O is serialized by cb_fs_lock, including worker
 * remounts. The initial mount precedes those workers. One sector thus suffices
 * for the card at GPIO17, whether removable or soldered. */
DMA_ATTR static uint8_t cb_tf_dma_sector[512];

static bool cb_tf_use_reserved_sector(const sdmmc_card_t *card, const void *buffer)
{
    return (card->host.flags & SDMMC_HOST_FLAG_SPI) &&
           card->csd.sector_size == sizeof(cb_tf_dma_sector) &&
           (!esp_ptr_dma_capable(buffer) || ((uintptr_t)buffer & 3u) != 0);
}

static bool cb_tf_sector_range(const sdmmc_card_t *card, size_t start, size_t count)
{
    const size_t capacity = card->csd.capacity;
    return start <= capacity && count <= capacity - start &&
           count <= SIZE_MAX / sizeof(cb_tf_dma_sector);
}

static esp_err_t cb_tf_disk_read(sdmmc_card_t *card, void *buffer, size_t start, size_t count)
{
    if (!count) return ESP_OK;
    if (!buffer) return ESP_ERR_INVALID_ARG;
    if (!cb_tf_use_reserved_sector(card, buffer)) return sdmmc_read_sectors(card, buffer, start, count);
    if (!cb_tf_sector_range(card, start, count)) return ESP_ERR_INVALID_SIZE;
    uint8_t *target = buffer;
    for (size_t i = 0; i < count; ++i) {
        const esp_err_t result = sdmmc_read_sectors(card, cb_tf_dma_sector, start + i, 1);
        if (result != ESP_OK) return result;
        memcpy(target + i * sizeof(cb_tf_dma_sector), cb_tf_dma_sector, sizeof(cb_tf_dma_sector));
    }
    return ESP_OK;
}

static esp_err_t cb_tf_disk_write(sdmmc_card_t *card, const void *buffer, size_t start, size_t count)
{
    if (!count) return ESP_OK;
    if (!buffer) return ESP_ERR_INVALID_ARG;
    if (!cb_tf_use_reserved_sector(card, buffer)) return sdmmc_write_sectors(card, buffer, start, count);
    if (!cb_tf_sector_range(card, start, count)) return ESP_ERR_INVALID_SIZE;
    const uint8_t *source = buffer;
    for (size_t i = 0; i < count; ++i) {
        memcpy(cb_tf_dma_sector, source + i * sizeof(cb_tf_dma_sector), sizeof(cb_tf_dma_sector));
        const esp_err_t result = sdmmc_write_sectors(card, cb_tf_dma_sector, start + i, 1);
        if (result != ESP_OK) return result;
    }
    return ESP_OK;
}
