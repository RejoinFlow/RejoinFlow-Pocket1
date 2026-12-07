#include "app.h"
#include "power_control.h"
#include "shared_spi.h"
#include <string.h>
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_heap_caps.h"
#include "esp_psram.h"
#include "esp_timer.h"
#include "freertos/task.h"
static SemaphoreHandle_t bus_lock;
static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t pmic,imu,imu_alt,rtc,haptic;
static int imu_error[2];
int cb_i2c_error(uint8_t address){return imu_error[address==0x6a?1:0];}
bool cb_pin(int pin,int value){
    gpio_config_t c={.pin_bit_mask=UINT64_C(1)<<pin,.mode=GPIO_MODE_OUTPUT};
    return gpio_set_level(pin,value)==ESP_OK&&gpio_config(&c)==ESP_OK&&gpio_set_level(pin,value)==ESP_OK;
}
static bool read_locked(uint8_t reg,uint8_t *v,size_t n){return pmic&&i2c_master_transmit_receive(pmic,&reg,1,v,n,30)==ESP_OK;}
static bool write_locked(uint8_t reg,uint8_t v){uint8_t b[]={reg,v};return pmic&&i2c_master_transmit(pmic,b,2,30)==ESP_OK;}
static bool sensor_transfer(uint8_t address,uint8_t reg,uint8_t *value,size_t count,bool write){
    if(address!=0x6b&&address!=0x6a)return false;
    unsigned index=address==0x6a?1:0;
    if(!bus_lock||xSemaphoreTake(bus_lock,pdMS_TO_TICKS(10))!=pdTRUE){imu_error[index]=1;return false;}
    i2c_master_dev_handle_t handle=index?imu_alt:imu;
    uint8_t bytes[]={reg,write?value[0]:0};
    esp_err_t result=handle?(write?i2c_master_transmit(handle,bytes,2,10):i2c_master_transmit_receive(handle,&reg,1,value,count,10)):ESP_ERR_NOT_FOUND;
    imu_error[index]=result==ESP_OK?0:result==ESP_ERR_INVALID_RESPONSE||result==ESP_ERR_NOT_FOUND?2:3;
    xSemaphoreGive(bus_lock);return result==ESP_OK;
}
bool cb_aux_take(void){return bus_lock&&xSemaphoreTake(bus_lock,pdMS_TO_TICKS(5))==pdTRUE;}
void cb_aux_give(void){xSemaphoreGive(bus_lock);}
static i2c_master_dev_handle_t auxiliary(uint8_t a){return a==0x51?rtc:a==0x5a?haptic:NULL;}
bool cb_aux_read(uint8_t a,uint8_t reg,uint8_t *v,size_t n){
 i2c_master_dev_handle_t h=auxiliary(a);return h&&v&&n&&i2c_master_transmit_receive(h,&reg,1,v,n,3)==ESP_OK;
}
bool cb_aux_write(uint8_t a,uint8_t reg,const uint8_t *v,size_t n){
 i2c_master_dev_handle_t h=auxiliary(a);uint8_t bytes[9];if(!h||!v||!n||n>8)return false;
 bytes[0]=reg;memcpy(bytes+1,v,n);return i2c_master_transmit(h,bytes,n+1,3)==ESP_OK;
}
bool cb_write_bytes(uint8_t a,uint8_t reg,const uint8_t *v,size_t n){
 if(!cb_aux_take())return false;
 bool ok=cb_aux_write(a,reg,v,n);cb_aux_give();return ok;
}
bool cb_read(uint8_t address,uint8_t reg,uint8_t *v,size_t n){
    if(!v||!n)return false;
    if(address==0x51||address==0x5a){if(!cb_aux_take())return false;bool ok=cb_aux_read(address,reg,v,n);cb_aux_give();return ok;}
    if(address!=0x34)return sensor_transfer(address,reg,v,n,false);
    if(!bus_lock||xSemaphoreTake(bus_lock,pdMS_TO_TICKS(80))!=pdTRUE)return false;
    bool ok=read_locked(reg,v,n);xSemaphoreGive(bus_lock);return ok;
}
bool cb_write(uint8_t address,uint8_t reg,uint8_t v){
    if(address==0x51||address==0x5a)return cb_write_bytes(address,reg,&v,1);
    if(address!=0x34)return sensor_transfer(address,reg,&v,1,true);
    if(!bus_lock||xSemaphoreTake(bus_lock,pdMS_TO_TICKS(80))!=pdTRUE)return false;
    bool ok=write_locked(reg,v);xSemaphoreGive(bus_lock);return ok;
}
static bool update_locked(uint8_t reg,uint8_t mask,uint8_t bits){
    uint8_t old=0,got=0;if(!read_locked(reg,&old,1))return false;
    uint8_t wanted=(old&~mask)|(bits&mask);
    return write_locked(reg,wanted)&&read_locked(reg,&got,1)&&got==wanted;
}
bool cb_board_power_off(void){
    if(!bus_lock||xSemaphoreTake(bus_lock,pdMS_TO_TICKS(80))!=pdTRUE)return false;
#ifdef CB_BOARD_V3_NON_TOUCH
    /* An asserted AXP2101 IRQ can cold-start V3. The key worker owns W1C;
       do not clear a late power-key sample during the shutdown transaction. */
    uint8_t key_irq=0;
    if(!gpio_get_level(HT_GPIO_PWR_IRQ_N)||!read_locked(0x49,&key_irq,1)||(key_irq&0x0f)){
        xSemaphoreGive(bus_lock);return false;
    }
#endif
    uint8_t value=0;
    /* Soft PWROFF is RWAC: do not read back bit 0 or retry a write which may
       already have removed the ESP32's DCDC1 supply. Preserve all other bits. */
    bool ok=read_locked(0x10,&value,1);
#ifdef CB_BOARD_V3_NON_TOUCH
    ok=ok&&gpio_get_level(HT_GPIO_PWR_IRQ_N);
#endif
    if(ok)ok=write_locked(0x10,value|0x01);
    xSemaphoreGive(bus_lock);return ok;
}
#ifdef CB_BOARD_V3_NON_TOUCH
enum { EPD_DCDC_ENABLE=0x80, EPD_DCDC_ON=0x10, EPD_DCDC_VOLTAGE=0x86, EPD_VOLTAGE_MASK=0x1f, EPD_3300_MV=0x13 };
static int epd_saved_voltage=-1;

static bool epd_switch(bool on){
    return gpio_set_level(HT_GPIO_EPD_PWR_CTL,on)==ESP_OK&&gpio_get_level(HT_GPIO_EPD_PWR_CTL)==on;
}

static bool epd_power_off_locked(void){
    bool opened=epd_switch(false);
    bool disabled=update_locked(EPD_DCDC_ENABLE,EPD_DCDC_ON,0);
    bool restored=epd_saved_voltage<0;
    if(disabled&&!restored)
        restored=update_locked(EPD_DCDC_VOLTAGE,EPD_VOLTAGE_MASK,(uint8_t)epd_saved_voltage);
    return opened&&disabled&&restored;
}

static bool epd_power_locked(bool on){
    if(on){
        uint8_t voltage=0;
        if(epd_saved_voltage<0){
            if(!read_locked(EPD_DCDC_VOLTAGE,&voltage,1))return false;
            epd_saved_voltage=voltage&EPD_VOLTAGE_MASK;
        }
        bool ready=update_locked(EPD_DCDC_VOLTAGE,EPD_VOLTAGE_MASK,EPD_3300_MV)&&
            update_locked(EPD_DCDC_ENABLE,EPD_DCDC_ON,EPD_DCDC_ON);
        if(ready){
            vTaskDelay(pdMS_TO_TICKS(5));
            if(epd_switch(true))return true;
        }
    }
    bool off=epd_power_off_locked();
    if(!off)cb_safe=false;
    return !on&&off;
}
#endif
bool cb_rail(unsigned rail,bool on){
    /* REC haptic holds this bus through its 60 ms pulse and verified neutral
       cleanup. Do not treat that bounded ownership as an EPD rail fault. */
    if((rail!=1&&rail!=2)||(on&&!cb_safe))return false;
    if(!bus_lock||xSemaphoreTake(bus_lock,pdMS_TO_TICKS(250))!=pdTRUE){
#ifdef CB_BOARD_V3_NON_TOUCH
        if(rail==2&&!on){
            (void)epd_switch(false);cb_safe=false;
        }
#endif
        return false;
    }
#ifdef CB_BOARD_V3_NON_TOUCH
    if(rail==2){
        bool ok=epd_power_locked(on);
        xSemaphoreGive(bus_lock);return ok;
    }
#endif
    bool ok=!on||update_locked(0x91+rail,0x1f,0x1c);
    if(ok)ok=update_locked(0x90,1u<<(rail-1),on?(1u<<(rail-1)):0);
    xSemaphoreGive(bus_lock);
    if(!ok&&!on)cb_safe=false;
    return ok;
}
bool cb_board_init(void){
    bool ok=cb_pin(HT_GPIO_RGB_DATA,0);
#ifdef CB_BOARD_V3_NON_TOUCH
    const int epd_pins[]={HT_GPIO_EPD_CS_N,HT_GPIO_EPD_DC,HT_GPIO_EPD_RES,HT_GPIO_SPI_MOSI,HT_GPIO_SPI_SCLK};
    bool display_parked=true;
#ifdef CB_BOARD_V3_SD_NAND
    display_parked=cb_spi_storage_park();
#endif
    for(unsigned i=0;i<sizeof(epd_pins)/sizeof(*epd_pins);i++)
        display_parked=cb_pin(epd_pins[i],0)&&display_parked;
    if(display_parked){
        gpio_config_t epd_power={.pin_bit_mask=UINT64_C(1)<<HT_GPIO_EPD_PWR_CTL,.mode=GPIO_MODE_INPUT_OUTPUT};
        ok=(gpio_set_level(HT_GPIO_EPD_PWR_CTL,0)==ESP_OK)&&ok;
        ok=(gpio_config(&epd_power)==ESP_OK)&&ok;
        ok=epd_switch(false)&&ok;
    }else ok=false;
    gpio_config_t touch_irq={.pin_bit_mask=UINT64_C(1)<<HT_GPIO_TP_INT_N,.mode=GPIO_MODE_INPUT};
    ok=cb_pin(HT_GPIO_TP_RST_N,0)&&ok;
    ok=(gpio_config(&touch_irq)==ESP_OK)&&ok;
#else
    ok=cb_pin(HT_GPIO_RGB_BOOST_EN,0)&&ok;
#endif
    ok=cb_recording_indicator_init()&&ok;
#ifndef CB_BOARD_V3_NON_TOUCH
    const int lows[]={HT_GPIO_EPD_CS_N,HT_GPIO_EPD_DC,HT_GPIO_EPD_RES,HT_GPIO_SPI_MOSI,HT_GPIO_SPI_SCLK};
    for(unsigned i=0;i<sizeof(lows)/sizeof(*lows);i++)ok=cb_pin(lows[i],0)&&ok;
#endif
    ok=cb_pin(HT_GPIO_MIC_CLK,0)&&ok;
#if defined(CB_BOARD_V3_SD_NAND)
    /* Storage CS stays a high-impedance input until the rail is up. */
#elif defined(CB_BOARD_V3_NON_TOUCH)
    ok=cb_pin(HT_GPIO_TF_CS_N,1)&&ok;
#else
    ok=cb_pin(HT_GPIO_FLASH_CS_N,1)&&cb_pin(HT_GPIO_TF_CS_N,1)&&ok;
#endif
    const int keys[]={HT_GPIO_KEY_LEFT_N,HT_GPIO_KEY_RIGHT_N,HT_GPIO_KEY_ACTION_N,HT_GPIO_KEY_BACK_N,HT_GPIO_KEY_RECORD_N,HT_GPIO_PWR_IRQ_N};
    for(unsigned i=0;i<sizeof(keys)/sizeof(*keys);i++){
        if(keys[i]<0)continue;
        gpio_config_t c={.pin_bit_mask=UINT64_C(1)<<keys[i],.mode=GPIO_MODE_INPUT,.pull_up_en=GPIO_PULLUP_ENABLE};
        ok=gpio_config(&c)==ESP_OK&&ok;
    }
    bus_lock=xSemaphoreCreateMutex();
    i2c_master_bus_config_t c={.i2c_port=I2C_NUM_0,.sda_io_num=HT_GPIO_I2C_SDA,.scl_io_num=HT_GPIO_I2C_SCL,.clk_source=I2C_CLK_SRC_DEFAULT,.glitch_ignore_cnt=7,.flags.enable_internal_pullup=true};
    if(!bus_lock||i2c_new_master_bus(&c,&bus)!=ESP_OK)return false;
    i2c_device_config_t d={.dev_addr_length=I2C_ADDR_BIT_LEN_7,.device_address=0x34,.scl_speed_hz=100000};
    if(i2c_master_bus_add_device(bus,&d,&pmic)!=ESP_OK)return false;
    d.device_address=0x6b;(void)i2c_master_bus_add_device(bus,&d,&imu);
    d.device_address=0x6a;(void)i2c_master_bus_add_device(bus,&d,&imu_alt);
    d.device_address=0x51;(void)i2c_master_bus_add_device(bus,&d,&rtc);
    d.device_address=0x5a;(void)i2c_master_bus_add_device(bus,&d,&haptic);
    uint8_t id=0;ok=cb_read(0x34,3,&id,1)&&(id==0x4a||id==0x47)&&ok;
    cb_safe=ok;
    bool off1=cb_rail(1,false);
#ifdef CB_BOARD_V3_NON_TOUCH
    bool off2=display_parked&&cb_rail(2,false);
#else
    bool off2=cb_rail(2,false);
#endif
    ok=ok&&off1&&off2;
    /* Read-back verified key IRQ setup; no power timing, charger or RTC writes. */
    if(!cb_power_key_init())cb_error("Power key IRQ initialization failed; controlled shutdown unavailable");
    cb_memory_ok=esp_psram_is_initialized()&&esp_psram_get_size()>=8u*1024*1024;
    if(cb_memory_ok)cb_pcm=heap_caps_malloc(CB_PCM_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(cb_pcm)cb_pcm_second=heap_caps_malloc(CB_PCM_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(!cb_pcm||!cb_pcm_second)cb_memory_ok=false;
    if(cb_memory_ok){
        for(size_t i=0;i<CB_PCM_BYTES;i++)cb_pcm[i]=(uint8_t)(i*73u+(i>>8)+0x5a);
        for(size_t i=0;i<CB_PCM_BYTES;i++)if(cb_pcm[i]!=(uint8_t)(i*73u+(i>>8)+0x5a)){cb_memory_ok=false;break;}
        memset(cb_pcm,0,CB_PCM_BYTES);
    }
    cb_safe=ok;return ok;
}
