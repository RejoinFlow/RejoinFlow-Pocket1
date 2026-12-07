#include "app.h"
#include "shared_spi.h"
#include <stdio.h>
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "freertos/task.h"
#ifndef CB_NO_TF
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdspi_host.h"
#include "ff.h"
#endif
static bool bus_ready,rail_ready;
static atomic_bool card_mounted,card_healthy;
static atomic_uint card_generation;
static unsigned card_allocation_unit=32768;
unsigned cb_spi_card_allocation_unit(void){return card_allocation_unit;}
static const char *card_state="not_checked";
#ifdef CB_TF_DMA_RESERVE
/* Initial mount runs before the workers. Subsequent reads and writes of the
 * diagnostics use cb_fs_lock just like the volume's lifecycle. */
static cb_tf_mount_result_t mount_result={.stage="not_checked",.fat_result=-1};
cb_tf_mount_result_t cb_spi_card_mount_result(void){return mount_result;}
#endif
#if defined(CB_BOARD_V3_NON_TOUCH) || !defined(CB_NO_TF)
static bool card_unmount_failed;
#endif
#ifndef CB_NO_TF
static sdmmc_card_t *card;
static bool unmount_card(void){
    esp_err_t result=esp_vfs_fat_sdcard_unmount("/tf",card);
    card=NULL;card_mounted=card_healthy=false;
    if(result!=ESP_OK){
        card_unmount_failed=true;card_state="unmount_failed";
#ifdef CB_TF_DMA_RESERVE
        mount_result.stage="unmount";mount_result.esp_error=result;mount_result.fat_result=-1;
#endif
    }
    return result==ESP_OK;
}
#endif
#ifdef CB_BOARD_V3_SD_NAND
bool cb_spi_storage_park(void){
    return gpio_set_direction(HT_GPIO_TF_CS_N,GPIO_MODE_INPUT)==ESP_OK;
}
#endif
static bool low(void){
    bool ok=true;
    const int pins[]={HT_GPIO_EPD_CS_N,HT_GPIO_EPD_DC,HT_GPIO_EPD_RES,HT_GPIO_SPI_MOSI,HT_GPIO_SPI_SCLK};
    for(unsigned i=0;i<sizeof(pins)/sizeof(*pins);i++)ok=cb_pin(pins[i],0)&&ok;
#if defined(CB_BOARD_V3_SD_NAND)
    return cb_spi_storage_park()&&ok;
#elif defined(CB_BOARD_V3_NON_TOUCH)
    return cb_pin(HT_GPIO_TF_CS_N,1)&&ok;
#else
    return cb_pin(HT_GPIO_FLASH_CS_N,1)&&cb_pin(HT_GPIO_TF_CS_N,1)&&ok;
#endif
}
bool cb_spi_start(void){
    if(bus_ready)return rail_ready&&cb_safe;
    if(!cb_safe||!low()||!cb_rail(2,false)){puts("CB_SPI start rejected during pins/rail setup");return false;}
#ifdef CB_BOARD_V3_SD_NAND
    vTaskDelay(pdMS_TO_TICKS(20)); /* Allow the board's active discharge to settle. */
#endif
    if(!cb_rail(2,true)){puts("CB_SPI rail enable failed");return false;}
    rail_ready=true;
#ifdef CB_BOARD_V3_SD_NAND
    vTaskDelay(pdMS_TO_TICKS(50)); /* Receive a stable rail before enabling SDSPI. */
#else
    vTaskDelay(pdMS_TO_TICKS(10));
#endif
    bool deselected=cb_pin(HT_GPIO_EPD_CS_N,1);
#ifdef CB_BOARD_V3_SD_NAND
    deselected=cb_pin(HT_GPIO_TF_CS_N,1)&&deselected;
#endif
    if(!deselected){
#ifdef CB_BOARD_V3_NON_TOUCH
        (void)cb_spi_display_release();
#endif
        return false;
    }
    spi_bus_config_t config={.mosi_io_num=HT_GPIO_SPI_MOSI,.miso_io_num=HT_GPIO_SPI_MISO,
        .sclk_io_num=HT_GPIO_SPI_SCLK,.quadwp_io_num=-1,.quadhd_io_num=-1,.max_transfer_sz=4096};
    esp_err_t result=spi_bus_initialize(SPI2_HOST,&config,SPI_DMA_CH_AUTO);bus_ready=result==ESP_OK;
    if(!bus_ready){
        printf("CB_SPI bus initialization failed: %d\n",(int)result);
#ifdef CB_BOARD_V3_NON_TOUCH
        (void)cb_spi_display_release();
#endif
    }
    return bus_ready;
}
bool cb_spi_card_ready(void){return card_mounted&&card_healthy;}
unsigned cb_spi_card_generation(void){return atomic_load(&card_generation);}
const char *cb_spi_card_state(void){return card_state;}
void cb_spi_card_failed(void){
    card_healthy=false;
#ifdef CB_BOARD_V3_SD_NAND
    card_state="fixed_sd_io_error";
#else
    card_state="io_error_or_removed";
#endif
}
void cb_spi_card_mount(void){
    /* Never cycle the rail or park EPD controls if display already owns the bus. */
    bool bus_was_ready=bus_ready;
#ifndef CB_NO_TF
    if(card_unmount_failed)return;
#endif
    if(card_mounted)return;
#ifdef CB_TF_DMA_RESERVE
    mount_result=(cb_tf_mount_result_t){.stage="spi_bus",.attempts=mount_result.attempts+1,.fat_result=-1};
#endif
    if(!cb_spi_start())return;
#ifndef CB_NO_TF
    sdmmc_host_t host=SDSPI_HOST_DEFAULT();host.slot=SPI2_HOST;host.max_freq_khz=4000;
    sdspi_device_config_t slot=SDSPI_DEVICE_CONFIG_DEFAULT();slot.host_id=SPI2_HOST;slot.gpio_cs=HT_GPIO_TF_CS_N;
    esp_vfs_fat_sdmmc_mount_config_t mount={.format_if_mount_failed=false,.max_files=8,.allocation_unit_size=4096};
    esp_err_t result=esp_vfs_fat_sdspi_mount("/tf",&host,&slot,&mount,&card);
#ifdef CB_TF_DMA_RESERVE
    mount_result.stage="sdspi_mount";mount_result.esp_error=result;
#endif
    if(result==ESP_OK){
        FATFS *fs=NULL;DWORD free_clusters=0;
        /* This application mounts exactly one FAT volume. */
        FRESULT checked=f_getfree("0:",&free_clusters,&fs);
#ifdef CB_TF_DMA_RESERVE
        mount_result.stage=checked==FR_OK?"fat_type":"fat_free";
        mount_result.fat_result=checked;
#endif
        if(checked==FR_OK&&fs&&fs->fs_type==FS_FAT32){
#ifdef CB_TF_DMA_RESERVE
            mount_result.stage="ready";
#endif
            card_allocation_unit=(unsigned)fs->csize*512;
            atomic_fetch_add(&card_generation,1);
            card_mounted=card_healthy=true;card_state="ready";return;
        }
#ifdef CB_BOARD_V3_NON_TOUCH
        /* The volume is freed by unmount_card; capture its type while it is valid. */
        bool type_known=checked==FR_OK&&fs&&fs->fs_type!=0;
#endif
        if(unmount_card()){
#ifdef CB_BOARD_V3_SD_NAND
            card_state=type_known?"unsupported_format_use_fat32":"fixed_sd_io_error";
#elif defined(CB_BOARD_V3_NON_TOUCH)
            card_state=type_known?"unsupported_format_use_fat32":"io_error_or_removed";
#else
            card_state="unsupported_format_use_fat32";
#endif
        }
    }else{
#ifdef CB_BOARD_V3_SD_NAND
        card_state="fixed_sd_mount_failed";
        printf("CB_SPI fixed SD mount failed: %d\n",(int)result);
#elif defined(CB_BOARD_V3_NON_TOUCH)
        /* V3 has no card-detect input. A mount error does not identify the filesystem. */
        card_state="initialization_failed";
#else
        card_state=result==ESP_ERR_TIMEOUT?"absent":"mount_failed_use_fat32";
#endif
    }
#else
    card_state="absent";
#endif
    if(!bus_was_ready)(void)cb_spi_display_release();
}
#if defined(CB_BOARD_V3_NON_TOUCH) && !defined(CB_NO_TF)
bool cb_spi_card_recover(void){
    if(cb_spi_card_ready()||card_unmount_failed)return false;
    if(card_mounted&&!unmount_card())return false;
    cb_spi_card_mount();
    return cb_spi_card_ready();
}
#endif
bool cb_spi_display_release(void){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(card_mounted||card_unmount_failed){
        /* An uncertain detach continues to own the shared rail. Park only
           private EPD controls, and report the failed release to the caller. */
        bool parked=cb_pin(HT_GPIO_EPD_CS_N,1);
        parked=cb_pin(HT_GPIO_EPD_DC,0)&&parked;
        parked=cb_pin(HT_GPIO_EPD_RES,0)&&parked;
        return parked&&!card_unmount_failed;
    }
#else
    if(card_mounted){
        /* SD traffic can still drive shared pins: park only private EPD controls. */
        return cb_pin(HT_GPIO_EPD_CS_N,1)&&cb_pin(HT_GPIO_EPD_DC,0)&&cb_pin(HT_GPIO_EPD_RES,0);
    }
#endif
    bool ok=true;
    if(bus_ready){ok=spi_bus_free(SPI2_HOST)==ESP_OK;if(!ok)return false;bus_ready=false;}
    if(!low()){
#ifdef CB_BOARD_V3_NON_TOUCH
        /* An unparked pin can feed an unpowered controller through its I/O. */
        cb_safe=false;
#endif
        return false;
    }
    bool rail=cb_rail(2,false);if(rail)rail_ready=false;
    return rail;
}
bool cb_spi_shutdown(void){
#ifndef CB_NO_TF
#ifdef CB_BOARD_V3_NON_TOUCH
    if(card_mounted)(void)unmount_card(); /* The failure latch blocks a later cut. */
#else
    if(card_mounted&&!unmount_card())return false;
#endif
#endif
    return cb_spi_display_release();
}
