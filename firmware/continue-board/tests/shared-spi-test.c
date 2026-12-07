/* Production shared-bus control with synthetic electrical callbacks.
 * This checks ordering and safe failure paths, not measured rail voltages. */
#if !defined(CB_TEST_REMOVABLE_SD) && !defined(CB_BOARD_V3_SD_NAND)
#define CB_NO_TF
#endif
#include "../main/shared_spi.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>
atomic_bool cb_safe=true;
static int levels[64],fail_pin=-1;
static bool powered,fail_free;
static unsigned off_count,free_count;
static const int panel_pins[]={HT_GPIO_EPD_CS_N,HT_GPIO_EPD_DC,HT_GPIO_EPD_RES,HT_GPIO_SPI_MOSI,HT_GPIO_SPI_SCLK};
bool cb_pin(int pin,int value){
 if(pin==fail_pin)return false;
#ifdef CB_BOARD_V3_SD_NAND
 if(pin==HT_GPIO_TF_CS_N)assert(powered&&value==1);
#endif
 levels[pin]=value;return true;
}
#ifdef CB_BOARD_V3_SD_NAND
esp_err_t gpio_set_direction(int pin,gpio_mode_t mode){
 assert(pin==HT_GPIO_TF_CS_N&&mode==GPIO_MODE_INPUT);
 if(pin==fail_pin)return ESP_FAIL;
 levels[pin]=-1;return ESP_OK;
}
#endif
bool cb_rail(unsigned rail,bool on){
 assert(rail==2);
 if(!on){
    assert(!bus_ready);
    for(unsigned i=0;i<sizeof(panel_pins)/sizeof(*panel_pins);i++)assert(levels[panel_pins[i]]==0);
#ifdef CB_BOARD_V3_SD_NAND
    assert(levels[HT_GPIO_TF_CS_N]==-1);
#endif
    off_count++;
 }
 powered=on;return true;
}
void vTaskDelay(uint32_t ticks){
#ifdef CB_BOARD_V3_SD_NAND
 assert(ticks>=pdMS_TO_TICKS(powered?50:20));
#else
 assert(ticks==pdMS_TO_TICKS(10));
#endif
}
int spi_bus_initialize(int host,const spi_bus_config_t *c,int dma){assert(host==SPI2_HOST&&dma==SPI_DMA_CH_AUTO&&powered);assert(c->miso_io_num==HT_GPIO_SPI_MISO);return ESP_OK;}
int spi_bus_free(int host){assert(host==SPI2_HOST&&powered);free_count++;return fail_free?ESP_FAIL:ESP_OK;}
#ifndef CB_NO_TF
static int simulated_mount,probe_result;
static bool missing_fs;
static FATFS fake_fs={.fs_type=FS_FAT32,.csize=64};
static sdmmc_card_t fake_card;
esp_err_t esp_vfs_fat_sdspi_mount(const char *path,const sdmmc_host_t *host,const sdspi_device_config_t *slot,
                                 const esp_vfs_fat_sdmmc_mount_config_t *options,sdmmc_card_t **out){
 assert(!strcmp(path,"/tf")&&bus_ready&&powered);
 assert(host->slot==SPI2_HOST&&host->max_freq_khz==4000);
 assert(slot->host_id==SPI2_HOST&&slot->gpio_cs==HT_GPIO_TF_CS_N);
 assert(levels[HT_GPIO_TF_CS_N]==1&&levels[HT_GPIO_EPD_CS_N]==1);
 assert(!options->format_if_mount_failed&&options->max_files==8);
 if(simulated_mount==ESP_OK)*out=&fake_card;
 return simulated_mount;
}
esp_err_t esp_vfs_fat_sdcard_unmount(const char *path,sdmmc_card_t *current){
 assert(!strcmp(path,"/tf")&&current==&fake_card&&powered);
 return ESP_OK;
}
FRESULT f_getfree(const char *volume,DWORD *clusters,FATFS **fs){
 assert(!strcmp(volume,"0:")&&card==&fake_card);
 *clusters=4000;*fs=missing_fs?NULL:&fake_fs;return probe_result;
}
static void check_mount_profiles(void){
 simulated_mount=ESP_ERR_TIMEOUT;
 cb_spi_card_mount();
 assert(!cb_spi_card_ready()&&!powered&&cb_spi_card_generation()==0);
#ifdef CB_BOARD_V3_SD_NAND
 assert(!strcmp(HT_BOARD_ID,"continue-v3-non-touch-sd-nand"));
 assert(!strcmp(cb_spi_card_state(),"fixed_sd_mount_failed"));
#else
 assert(!strcmp(HT_BOARD_ID,"continue-v3-non-touch"));
 assert(!strcmp(cb_spi_card_state(),"initialization_failed"));
#endif
 simulated_mount=ESP_ERR_INVALID_RESPONSE;
 cb_spi_card_mount();
 assert(!cb_spi_card_ready()&&!powered&&cb_spi_card_generation()==0);
#ifdef CB_BOARD_V3_SD_NAND
 assert(!strcmp(cb_spi_card_state(),"fixed_sd_mount_failed"));
#else
 assert(!strcmp(cb_spi_card_state(),"initialization_failed"));
#endif
#ifdef CB_TF_DMA_RESERVE
 cb_tf_mount_result_t details=cb_spi_card_mount_result();
 assert(!strcmp(details.stage,"sdspi_mount")&&details.esp_error==ESP_ERR_INVALID_RESPONSE&&details.fat_result==-1);
#endif
 simulated_mount=ESP_OK;
 probe_result=FR_DISK_ERR;
 cb_spi_card_mount();
 assert(!cb_spi_card_ready()&&!powered&&cb_spi_card_generation()==0);
#ifdef CB_BOARD_V3_SD_NAND
 assert(!strcmp(cb_spi_card_state(),"fixed_sd_io_error"));
#else
 assert(!strcmp(cb_spi_card_state(),"io_error_or_removed"));
#endif
#ifdef CB_TF_DMA_RESERVE
 details=cb_spi_card_mount_result();
 assert(!strcmp(details.stage,"fat_free")&&details.fat_result==FR_DISK_ERR);
#endif
 probe_result=FR_OK;
 missing_fs=true;
 cb_spi_card_mount();
 assert(!cb_spi_card_ready()&&!powered&&strcmp(cb_spi_card_state(),"unsupported_format_use_fat32"));
 missing_fs=false;
 fake_fs.fs_type=2;
 cb_spi_card_mount();
 assert(!strcmp(cb_spi_card_state(),"unsupported_format_use_fat32")&&!cb_spi_card_ready()&&!powered);
 fake_fs.fs_type=FS_FAT32;
 cb_spi_card_mount();
 assert(cb_spi_card_ready()&&cb_spi_card_generation()==1&&cb_spi_card_allocation_unit()==32768);
 cb_spi_card_failed();
#ifdef CB_BOARD_V3_SD_NAND
 assert(!strcmp(cb_spi_card_state(),"fixed_sd_io_error"));
#else
 assert(!strcmp(cb_spi_card_state(),"io_error_or_removed"));
#endif
 const unsigned offs=off_count;
 assert(cb_spi_card_recover()&&cb_spi_card_generation()==2&&off_count==offs);
 assert(cb_spi_shutdown()&&!powered&&!cb_spi_card_ready());
 off_count=free_count=0;
}
#endif
int main(void){
#ifndef CB_NO_TF
 check_mount_profiles();
#endif
 assert(cb_spi_start()&&powered&&bus_ready);
 card_mounted=card_healthy=true;unsigned offs=off_count;
 levels[HT_GPIO_SPI_MOSI]=levels[HT_GPIO_SPI_SCLK]=1;
 assert(cb_spi_display_release());assert(powered&&bus_ready&&off_count==offs&&free_count==0);
 assert(levels[HT_GPIO_EPD_CS_N]==1&&levels[HT_GPIO_EPD_DC]==0&&levels[HT_GPIO_EPD_RES]==0);
 assert(levels[HT_GPIO_SPI_MOSI]==1&&levels[HT_GPIO_SPI_SCLK]==1);
 cb_spi_card_failed();assert(!cb_spi_card_ready());assert(cb_spi_display_release()&&powered);
 card_mounted=false;
#ifdef CB_BOARD_V3_NON_TOUCH
 /* A partial unmount can retire the software handle without confirming detach. */
 card_unmount_failed=true;
 assert(!cb_spi_shutdown()&&powered&&bus_ready&&off_count==offs&&free_count==0);
 assert(levels[HT_GPIO_EPD_CS_N]==1&&levels[HT_GPIO_EPD_DC]==0&&levels[HT_GPIO_EPD_RES]==0);
 assert(levels[HT_GPIO_SPI_MOSI]==1&&levels[HT_GPIO_SPI_SCLK]==1);
 card_unmount_failed=false;
#endif
 /* After a failed or removed card, keep power until its mounted bus is detached. */
 fail_free=true;assert(!cb_spi_display_release()&&powered&&bus_ready&&off_count==offs);
 fail_free=false;
 for(unsigned faulted=0;faulted<sizeof(panel_pins)/sizeof(*panel_pins);faulted++){
    for(unsigned i=0;i<sizeof(panel_pins)/sizeof(*panel_pins);i++)levels[panel_pins[i]]=1;
    fail_pin=panel_pins[faulted];
    assert(!cb_spi_display_release()&&powered&&!bus_ready&&off_count==offs);
    for(unsigned i=0;i<sizeof(panel_pins)/sizeof(*panel_pins);i++)assert(levels[panel_pins[i]]==(i==faulted));
 }
 fail_pin=-1;assert(cb_spi_display_release()&&!powered&&!rail_ready&&off_count==offs+1);
#ifdef CB_BOARD_V3_SD_NAND
 assert(levels[HT_GPIO_TF_CS_N]==-1);
#else
 assert(levels[HT_GPIO_TF_CS_N]==1);
#endif
#ifndef CB_BOARD_V3_NON_TOUCH
 assert(levels[HT_GPIO_FLASH_CS_N]==1);
#endif
 puts("PASS shared SPI: mounted/failed TF retains EPD logic rail, private pins park, bus or pin failure refuses power cut, safe pins precede rail off");
 return 0;
}
