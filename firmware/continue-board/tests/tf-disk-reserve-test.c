#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#define DMA_ATTR _Alignas(4)
#include "../cmake/tf-disk-reserve.h"
#define CB_TF_DMA_RESERVE 1
#include "../cmake/tf-disk-status.h"

static uint8_t medium[4][512];
static _Alignas(4) uint8_t direct[2*512];
static unsigned calls, fail_at;
static cb_tf_disk_epoch_t errors;
cb_tf_disk_epoch_t cb_tf_disk_epoch(void){return errors;}

bool esp_ptr_dma_capable(const void *buffer)
{
    return buffer == cb_tf_dma_sector || buffer == direct;
}

static esp_err_t transfer(sdmmc_card_t *card, const void *data, size_t sector, size_t count, bool write)
{
    assert(card->csd.capacity==4 && count<=card->csd.capacity-sector);
    if (!esp_ptr_dma_capable(data))return ESP_ERR_NO_MEM;
    if(++calls==fail_at)return ESP_ERR_NO_MEM;
    if(write)memcpy(medium[sector],data,count*512);
    else memcpy((void *)data,medium[sector],count*512);
    return ESP_OK;
}

esp_err_t sdmmc_read_sectors(sdmmc_card_t *card,void *out,size_t sector,size_t count)
{
    return transfer(card,out,sector,count,false);
}

esp_err_t sdmmc_write_sectors(sdmmc_card_t *card,const void *in,size_t sector,size_t count)
{
    return transfer(card,in,sector,count,true);
}

int main(void)
{
    sdmmc_card_t card={.host={.flags=SDMMC_HOST_FLAG_SPI},.csd={.sector_size=512,.capacity=4}};
    uint8_t external[2*512+1];
    for(size_t i=0;i<sizeof(external);i++)external[i]=(uint8_t)(i+1);
    assert(cb_tf_disk_write(&card,external+1,1,2)==ESP_OK && calls==2);
    assert(!memcmp(medium[1],external+1,1024));
    assert(cb_tf_disk_read(&card,direct,1,2)==ESP_OK && calls==3);
    assert(!memcmp(direct,external+1,1024));
    memset(external,0,sizeof(external));fail_at=5;
    assert(cb_tf_disk_read(&card,external+1,1,2)==ESP_ERR_NO_MEM && calls==5);
    assert(!memcmp(external+1,medium[1],512) && external[513]==0);
    fail_at=6;memset(external,0xaa,sizeof(external));
    assert(cb_tf_disk_write(&card,external+1,1,2)==ESP_ERR_NO_MEM && calls==6);
    assert(medium[1][0]!=0xaa && medium[2][0]!=0xaa);
    assert(cb_tf_disk_read(&card,external+1,3,2)==ESP_ERR_INVALID_SIZE && calls==6);
    assert(cb_tf_disk_write(&card,external+1,0,0)==ESP_OK && calls==6);
    assert(cb_tf_disk_read(&card,NULL,1,1)==ESP_ERR_INVALID_ARG && calls==6);
    const cb_tf_disk_epoch_t before=cb_tf_disk_epoch();
    assert(!cb_tf_disk_low_memory_since(before));
    errors.failures++;
    assert(cb_tf_disk_low_memory_since(before));
    errors.failures++;errors.non_memory_failures++;
    assert(!cb_tf_disk_low_memory_since(before));
    puts("PASS reserved SD DMA: external buffers, aligned multi-sector route, failure boundaries and fresh memory-only scope");
    return 0;
}
