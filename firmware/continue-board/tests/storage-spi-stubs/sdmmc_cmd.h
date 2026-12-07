#pragma once
#include "esp_err.h"
#include <stddef.h>
enum {SDMMC_HOST_FLAG_SPI=1};
typedef struct {int slot,max_freq_khz;unsigned flags;} sdmmc_host_t;
typedef struct {sdmmc_host_t host;struct {size_t sector_size,capacity;} csd;} sdmmc_card_t;
esp_err_t sdmmc_read_sectors(sdmmc_card_t *,void *,size_t,size_t);
esp_err_t sdmmc_write_sectors(sdmmc_card_t *,const void *,size_t,size_t);
