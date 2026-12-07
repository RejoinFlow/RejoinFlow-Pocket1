/* Actual board adapter: no guessed register value and no unrelated writes. */
#include "app.h"
#include "power_control.h"
#include <assert.h>
#include <stdio.h>
#define GPIO_PULLUP_ENABLE 1
#include "../main/board.c"
atomic_bool cb_safe,cb_memory_ok;
uint8_t *cb_pcm;
static bool held,lock_failure,read_failure,write_failure,rail_mode,readback_failure;
static unsigned bus_busy_ms;
static uint8_t rail_registers[256];
static uint8_t common,written;
static unsigned reads,writes;
#ifdef CB_BOARD_V3_NON_TOUCH
static bool irq_released,irq_assert_on_read,epd_enabled,fail_epd_enable;
static bool check_boot_gpio,boot_switch_seen;
static int failed_boot_pin=-1;
static uint64_t boot_output_configured,boot_low,boot_attempted;
static const uint64_t epd_output_mask=(UINT64_C(1)<<HT_GPIO_EPD_CS_N)|(UINT64_C(1)<<HT_GPIO_EPD_DC)|
    (UINT64_C(1)<<HT_GPIO_EPD_RES)|(UINT64_C(1)<<HT_GPIO_SPI_MOSI)|(UINT64_C(1)<<HT_GPIO_SPI_SCLK);
static uint8_t key_irq;
enum { POWER_READS=2 };
#else
enum { POWER_READS=1 };
#endif
static bool rail_register(uint8_t reg){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(reg==0x80||reg==0x86)return true;
#endif
    return reg==0x90||reg==0x93;
}
int xSemaphoreTake(SemaphoreHandle_t h,unsigned ticks){assert(h==(void *)1&&!held&&ticks==(rail_mode?250:80));if(lock_failure||ticks<bus_busy_ms)return 0;held=true;return pdTRUE;}
void xSemaphoreGive(SemaphoreHandle_t h){assert(h==(void *)1&&held);held=false;}
SemaphoreHandle_t xSemaphoreCreateMutex(void){return (void *)1;}
esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t dev,const void *tx,size_t n,void *rx,size_t m,int timeout){
    assert(held&&dev==(void *)2&&n==1&&m==1&&timeout==30);
    if(rail_mode){uint8_t reg=*(const uint8_t *)tx;assert(rail_register(reg));reads++;if(read_failure)return ESP_FAIL;*(uint8_t *)rx=rail_registers[reg]^(readback_failure&&writes?1:0);return ESP_OK;}
#ifdef CB_BOARD_V3_NON_TOUCH
    if(*(const uint8_t *)tx==0x49){reads++;if(read_failure)return ESP_FAIL;*(uint8_t *)rx=key_irq;return ESP_OK;}
    if(irq_assert_on_read)irq_released=false;
#endif
    assert(*(const uint8_t *)tx==0x10);reads++;
    if(read_failure)return ESP_FAIL;
    *(uint8_t *)rx=common;return ESP_OK;
}
esp_err_t i2c_master_transmit(i2c_master_dev_handle_t dev,const void *tx,size_t n,int timeout){
    const uint8_t *bytes=tx;assert(held&&dev==(void *)2&&n==2&&timeout==30);
    if(rail_mode){
        assert(rail_register(bytes[0]));writes++;if(write_failure)return ESP_FAIL;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(bytes[0]==0x86)assert(!(rail_registers[0x80]&EPD_DCDC_ON));
        if(bytes[0]==0x80)assert(!epd_enabled);
        if(bytes[0]==0x80&&(bytes[1]&EPD_DCDC_ON))assert((rail_registers[0x86]&EPD_VOLTAGE_MASK)==EPD_3300_MV);
#endif
        rail_registers[bytes[0]]=bytes[1];return ESP_OK;
    }
    assert(bytes[0]==0x10);writes++;written=bytes[1];return write_failure?ESP_FAIL:ESP_OK;
}
esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *a,i2c_master_bus_handle_t *b){(void)a;(void)b;return ESP_FAIL;}
esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t a,const i2c_device_config_t *b,i2c_master_dev_handle_t *c){(void)a;(void)b;(void)c;return ESP_FAIL;}
esp_err_t gpio_config(const gpio_config_t *c){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(check_boot_gpio&&(epd_output_mask&c->pin_bit_mask)){
        assert(c->mode==GPIO_MODE_OUTPUT);
        boot_attempted|=c->pin_bit_mask;
        if(failed_boot_pin>=0&&c->pin_bit_mask==(UINT64_C(1)<<failed_boot_pin))return ESP_FAIL;
        boot_output_configured|=c->pin_bit_mask;
    }
#endif
    (void)c;return ESP_OK;
}
esp_err_t gpio_set_level(int p,uint32_t n){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(check_boot_gpio&&p==HT_GPIO_EPD_PWR_CTL){
        assert(boot_low==epd_output_mask&&!n);
        boot_switch_seen=true;
    }
    if(check_boot_gpio&&!n)boot_low|=boot_output_configured&(UINT64_C(1)<<p);
    if(p==HT_GPIO_EPD_PWR_CTL){
        if(n){assert(held&&(rail_registers[0x80]&EPD_DCDC_ON));if(fail_epd_enable)return ESP_FAIL;}
        epd_enabled=n!=0;
    }
#endif
    (void)p;(void)n;return ESP_OK;
}
#ifdef CB_BOARD_V3_NON_TOUCH
int gpio_get_level(int pin){assert(pin==HT_GPIO_EPD_PWR_CTL||pin==HT_GPIO_PWR_IRQ_N);return pin==HT_GPIO_EPD_PWR_CTL?epd_enabled:irq_released;}
void vTaskDelay(uint32_t ticks){assert(ticks==5&&held&&!epd_enabled&&(rail_registers[0x80]&EPD_DCDC_ON));}
#endif
void *heap_caps_malloc(size_t n,unsigned caps){(void)n;(void)caps;return NULL;}
bool esp_psram_is_initialized(void){return false;}
size_t esp_psram_get_size(void){return 0;}
bool cb_recording_indicator_init(void){return true;}
bool cb_power_key_init(void){return true;}
void cb_error(const char *s){(void)s;}
static void fresh(void){
    bus_lock=(void *)1;pmic=(void *)2;held=lock_failure=read_failure=write_failure=false;reads=writes=0;
    common=0x34;written=0;rail_mode=readback_failure=false;bus_busy_ms=0;cb_safe=true;memset(rail_registers,0,sizeof(rail_registers));
#ifdef CB_BOARD_V3_NON_TOUCH
    irq_released=true;irq_assert_on_read=epd_enabled=fail_epd_enable=false;key_irq=0;epd_saved_voltage=-1;
#endif
}
int main(void){
    for(unsigned value=0;value<256;value++){
        fresh();common=(uint8_t)value;assert(cb_board_power_off());assert(!held&&reads==POWER_READS&&writes==1&&written==(uint8_t)(value|1));
    }
    puts("PASS power board: actual 0x10 RMW preserves all seven unrelated bits under one I2C lock; no readback");
    fresh();lock_failure=true;assert(!cb_board_power_off()&&reads==0&&writes==0&&!held);
    fresh();read_failure=true;assert(!cb_board_power_off()&&reads==1&&writes==0&&!held);
    fresh();write_failure=true;assert(!cb_board_power_off()&&reads==POWER_READS&&writes==1&&!held);
    fresh();pmic=NULL;assert(!cb_board_power_off()&&reads==0&&writes==0&&!held);
    puts("PASS power board: missing PMIC, busy bus and I2C errors fail without extra write or retry");
#ifdef CB_BOARD_V3_NON_TOUCH
    fresh();irq_released=false;assert(!cb_board_power_off()&&!reads&&!writes&&!held);
    fresh();key_irq=2;assert(!cb_board_power_off()&&reads==1&&!writes&&!held);
    fresh();irq_assert_on_read=true;assert(!cb_board_power_off()&&reads==2&&!writes&&!held);
    puts("PASS V3 soft shutdown: a low IRQ or an observed fresh key latch prevents the power-off write");
    const int faults[]={-1,HT_GPIO_EPD_CS_N,HT_GPIO_EPD_DC,HT_GPIO_EPD_RES,HT_GPIO_SPI_MOSI,HT_GPIO_SPI_SCLK};
    for(unsigned i=0;i<sizeof(faults)/sizeof(*faults);i++){
        fresh();
        boot_output_configured=boot_low=boot_attempted=0;
        boot_switch_seen=false;failed_boot_pin=faults[i];check_boot_gpio=true;
        assert(!cb_board_init()); /* Mock I2C initialization stops after GPIO setup. */
        assert(boot_attempted==epd_output_mask&&boot_switch_seen==(i==0));
        assert(boot_low==(i==0?epd_output_mask:epd_output_mask&~(UINT64_C(1)<<faults[i])));
    }
    check_boot_gpio=false;
    puts("PASS V3 startup: all five active-low outputs precede GPIO3 cut; any failed output blocks the cut");
    fresh();rail_mode=true;bus_busy_ms=110;rail_registers[0x80]=0x81;rail_registers[0x86]=0xe1;
    assert(cb_rail(2,true)&&!held&&cb_safe&&epd_enabled);
    assert(rail_registers[0x80]==0x91&&rail_registers[0x86]==0xf3);
    assert(cb_rail(2,false)&&!held&&cb_safe&&!epd_enabled);
    assert(rail_registers[0x80]==0x81&&rail_registers[0x86]==0xe1);
    fresh();rail_mode=true;fail_epd_enable=true;rail_registers[0x80]=0x81;rail_registers[0x86]=0xe1;
    assert(!cb_rail(2,true)&&!held&&cb_safe&&!epd_enabled);
    assert(rail_registers[0x80]==0x81&&rail_registers[0x86]==0xe1);
    fresh();rail_mode=true;epd_enabled=true;bus_busy_ms=300;
    assert(!cb_rail(2,false)&&!reads&&!writes&&!cb_safe&&!epd_enabled);
    puts("PASS V3 display rail: DCDC5 sequences before GPIO, verified reverse shutdown, saved voltage restoration, failed setup cleanup");
#else
    fresh();rail_mode=true;bus_busy_ms=110;rail_registers[0x90]=0xa1;rail_registers[0x93]=0xe0;
    assert(cb_rail(2,true)&&!held&&cb_safe);assert(rail_registers[0x90]==0xa3&&rail_registers[0x93]==0xfc);
    assert(cb_rail(2,false)&&!held&&cb_safe);assert(rail_registers[0x90]==0xa1);
    fresh();rail_mode=true;bus_busy_ms=300;assert(!cb_rail(2,true)&&!reads&&!writes&&cb_safe);
    fresh();rail_mode=true;readback_failure=true;assert(!cb_rail(2,false)&&!cb_safe&&!held);
    puts("PASS display rail: waits through 110ms haptic bus ownership, remains bounded at 250ms, preserves MIC and voltage bits, failed OFF readback latches unsafe");
#endif
    return 0;
}
