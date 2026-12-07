
/* Run the production PM task against deterministic PMIC/time/lock events. */
#include "../main/power_idle.c"
#include <assert.h>
#include <setjmp.h>
#include <stdlib.h>
#include <stdio.h>
static jmp_buf done;static unsigned step,wake_pins,radio_wakes;static uint64_t now_ms;static uint8_t power=8;static bool known=true,host;static int wifi_ps=WIFI_PS_MIN_MODEM;static bool fail_ps,activity_during_ps,no_radio;static unsigned ps_calls;
#ifdef CB_BOARD_V3_NON_TOUCH
static uint64_t retained_pins;
static int retention_failure=-1;
static unsigned configuration_calls,start_calls;
static unsigned imu_notices;
static bool visible_home;
bool cb_display_home_can_standby(void){return visible_home;}
unsigned cb_ambient_reading_level(void){return 0;}
void cb_imu_leave_standby(void){assert(!cb_pm_standby_pending());imu_notices++;}
#endif
atomic_bool cb_record_active,cb_audio_unsaved,cb_display_busy,cb_reconfiguring;
uint64_t cb_now(void){return now_ms;}
bool cb_read(uint8_t a,uint8_t reg,uint8_t *v,size_t n){assert(a==0x34&&reg==0&&n==1);*v=power;return known;}
bool cb_power_shutting_down(void){return false;}
void cb_network_wake(void){assert(!cb_pm_standby_pending());radio_wakes++;}
bool usb_serial_jtag_is_connected(void){return host;}
int esp_pm_lock_create(int type,int arg,const char *name,esp_pm_lock_handle_t *out){(void)arg;(void)name;*out=calloc(1,sizeof(**out));(*out)->type=type;return 0;}
int esp_pm_lock_acquire(esp_pm_lock_handle_t h){h->count++;return 0;}
int esp_pm_lock_release(esp_pm_lock_handle_t h){assert(h->count>0);h->count--;return 0;}
int esp_pm_configure(const esp_pm_config_t *c){
    assert(c->light_sleep_enable&&c->max_freq_mhz==240&&c->min_freq_mhz==80);
#ifdef CB_BOARD_V3_NON_TOUCH
    configuration_calls++;
#endif
    return 0;
}
#ifdef CB_BOARD_V3_NON_TOUCH
int gpio_sleep_sel_dis(int pin){
    assert(activity_lock->count==1&&!configuration_calls&&pin>=0&&pin<64);
    const uint64_t bit=UINT64_C(1)<<pin;
    assert(!(retained_pins&bit));
    retained_pins|=bit;
    return pin==retention_failure?-1:ESP_OK;
}
#endif
int gpio_wakeup_enable(int pin,int mode){assert(mode==GPIO_INTR_LOW_LEVEL&&pin>=0);wake_pins++;return 0;}
int esp_sleep_enable_gpio_wakeup(void){return 0;}
int esp_wifi_set_ps(int ps){ps_calls++;if(activity_during_ps){activity_during_ps=false;cb_pm_activity();}if(no_radio)return ESP_ERR_WIFI_NOT_INIT;if(fail_ps)return -1;wifi_ps=ps;return 0;}
int xTaskCreate(void (*fn)(void *),const char *name,uint32_t stack,void *arg,unsigned priority,void **out){
    (void)name;(void)stack;(void)arg;(void)priority;(void)out;assert(fn==task);
#ifdef CB_BOARD_V3_NON_TOUCH
    start_calls++;
#endif
    return pdPASS;
}
void vTaskDelay(uint32_t ticks){assert(ticks==(cb_pm_standby()?2000u:500u));switch(step++){
 case 0:assert(!idle&&activity_lock->count==1&&wifi_ps==WIFI_PS_NONE&&ps_calls==1);now_ms=10001;break;
 case 1:assert(idle&&!activity_lock->count&&wifi_ps==WIFI_PS_MIN_MODEM);cb_record_active=true;break;
 case 2:assert(!idle&&activity_lock->count==1);cb_record_active=false;cb_audio_unsaved=true;break;
 case 3:assert(!idle);cb_audio_unsaved=false;cb_display_busy=true;break;
 case 4:assert(!idle);cb_display_busy=false;power=0x28;break;
 case 5:assert(!idle);power=8;known=false;break;
 case 6:assert(!idle);known=true;cb_pm_activity();break;
 case 7:assert(!idle);now_ms+=10001;break;
 case 8:assert(idle);cb_pm_work_begin();cb_pm_work_begin();assert(work_lock->count==2&&frequency_lock->count==2);cb_pm_work_end();assert(work_lock->count==1);cb_pm_work_end();now_ms+=120000;break;
 case 9:assert(standby&&idle);power=0x28;break;
 case 10:assert(!standby&&!idle);
#ifdef CB_BOARD_V3_NON_TOUCH
     assert(radio_wakes==1&&imu_notices==1&&cb_pm_physical_input_generation()==0);
#endif
     power=8;break;
 case 11:{
     assert(standby);const unsigned before=radio_wakes;
     cb_pm_activity();assert(!cb_pm_standby()&&radio_wakes==before+1);
     cb_pm_activity();assert(radio_wakes==before+1);
#ifdef CB_BOARD_V3_NON_TOUCH
     assert(imu_notices==2&&cb_pm_physical_input_generation()==0);
     cb_pm_note_physical_input();assert(cb_pm_physical_input_generation()==1);
#endif
     break;
 }
 case 12:assert(!standby&&!idle);now_ms+=120000;cb_audio_unsaved=true;break;
 case 13:assert(!standby&&!idle);cb_audio_unsaved=false;host=true;break;
 // A real host must keep USB provisioning responsive even if PMIC reports battery only.
 case 14:assert(!standby&&!idle&&activity_lock->count==1&&wifi_ps==WIFI_PS_NONE);host=false;break;
 case 15:assert(standby&&idle&&activity_lock->count==0);host=true;known=false;break;
 case 16:assert(!standby&&!idle&&activity_lock->count==1);known=true;break;
 case 17:assert(!standby&&!idle&&activity_lock->count==1);host=false;power=0x28;break;
 // A charger without a host remains powered/awake via VBUS; disconnect both restores battery idle.
 case 18:assert(!standby&&!idle&&activity_lock->count==1);power=8;break;
 case 19:assert(standby&&idle&&activity_lock->count==0);cb_pm_work_begin();cb_pm_work_begin();assert(!cb_pm_standby()&&!cb_pm_idle());break;
 case 20:assert(cb_pm_standby_pending()&&!cb_pm_standby()&&!idle&&activity_lock->count==1);cb_pm_work_end();break;
 case 21:assert(cb_pm_standby_pending()&&!cb_pm_standby()&&!idle);cb_pm_work_end();cb_display_busy=true;break;
 case 22:assert(cb_pm_standby_pending()&&!cb_pm_standby()&&!idle);cb_display_busy=false;fail_ps=true;break;
 case 23:assert(!idle&&activity_lock->count==1);fail_ps=false;activity_during_ps=true;break;
 case 24:assert(!cb_pm_standby()&&!cb_pm_idle());now_ms+=120001;break;
 case 25:assert(cb_pm_standby()&&cb_pm_idle());cb_pm_activity();assert(!cb_pm_standby()&&!cb_pm_idle());longjmp(done,1);
 case 100:assert(cb_pm_standby()&&cb_pm_idle()&&!activity_lock->count);no_radio=false;power=0x28;break;
 case 101:assert(!cb_pm_standby()&&!cb_pm_idle()&&activity_lock->count==1&&wifi_ps==WIFI_PS_NONE);longjmp(done,1);
#ifdef CB_BOARD_V3_NON_TOUCH
 case 200:assert(cb_pm_idle()&&!cb_pm_standby_pending());now_ms++;break;
 case 201:assert(cb_pm_idle()&&!cb_pm_standby_pending());visible_home=true;cb_pm_work_begin();break;
 case 202:assert(!cb_pm_idle()&&!cb_pm_standby_pending());cb_pm_work_end();break;
 case 203:assert(cb_pm_standby());visible_home=false;cb_pm_work_begin();break;
 case 204:assert(cb_pm_standby_pending()&&!cb_pm_standby());cb_pm_work_end();break;
 case 205:{assert(cb_pm_standby());const unsigned before=radio_wakes;cb_pm_activity();assert(!cb_pm_standby_pending()&&radio_wakes==before+1);break;}
 case 206:assert(!cb_pm_idle()&&!cb_pm_standby_pending());longjmp(done,1);
#endif
 default:assert(false);
}}
int main(void){
#ifdef CB_BOARD_V3_NON_TOUCH
    const uint64_t expected=(UINT64_C(1)<<3)|(UINT64_C(1)<<11)|(UINT64_C(1)<<12)|
        (UINT64_C(1)<<17)|(UINT64_C(1)<<38)|(UINT64_C(1)<<39)|(UINT64_C(1)<<40);
    retention_failure=HT_GPIO_EPD_RES;
    assert(!cb_pm_start()&&!supported&&!configuration_calls&&!start_calls&&!wake_pins&&activity_lock->count==1);
    free(activity_lock);free(work_lock);free(frequency_lock);
    retention_failure=-1;retained_pins=0;
    assert(cb_pm_start()&&wake_pins==5&&retained_pins==expected&&configuration_calls==1&&start_calls==1);
    puts("PASS V3 rail/SPI outputs preserve their active levels during light sleep, and an unapplied pin keeps light sleep disabled");
#else
    assert(cb_pm_start()&&wake_pins==6);
#endif
    if(!setjmp(done))task(NULL);
/* Start another production task instance with no Wi-Fi initialized. */
step=100;no_radio=true;power=8;now_ms+=120001;esp_pm_lock_acquire(activity_lock);if(!setjmp(done))task(NULL);
#ifdef CB_BOARD_V3_NON_TOUCH
step=200;power=8;cb_pm_activity();now_ms+=19999;if(!setjmp(done))task(NULL);
puts("PASS V3 only confirmed battery Home enters standby at 20s, drains admitted work and wakes network once on input");
#endif
free(activity_lock);free(work_lock);free(frequency_lock);puts("PASS automatic light sleep: 10s battery idle, USB host/VBUS disagreement, attach/detach, unknown power/capture/unsaved/refresh gates, configured GPIO wakes, cold-boot PS, failed PS retry, work/refresh standby exclusion, activity race, nested work locks");return 0;}
