#include "app.h"
#include "power_idle.h"
#include "ambient_led.h"
#include "power_control.h"
#include "esp_pm.h"
#include "esp_wifi.h"
#include "esp_sleep.h"
#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "freertos/task.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "imu.h"
#endif
static esp_pm_lock_handle_t activity_lock,work_lock,frequency_lock;
static atomic_uint activity_ms,activity_generation,mode_generation,work_count;
static atomic_bool idle,standby;
static bool supported;
#ifdef CB_BOARD_V3_NON_TOUCH
static atomic_uint physical_input_generation;
enum { HOME_STANDBY_MS=20000 };
void cb_pm_note_physical_input(void){atomic_fetch_add(&physical_input_generation,1);}
unsigned cb_pm_physical_input_generation(void){return atomic_load(&physical_input_generation);}
#endif
void cb_pm_activity(void){
 activity_ms=(unsigned)cb_now();atomic_fetch_add(&activity_generation,1);idle=false;
 if(atomic_exchange(&standby,false)){
#ifdef CB_BOARD_V3_NON_TOUCH
  cb_imu_leave_standby();
#endif
  cb_network_wake();
 }
}
void cb_pm_cover(void){activity_ms=(unsigned)cb_now()-120000;atomic_fetch_add(&activity_generation,1);}
bool cb_pm_idle(void){return idle&&mode_generation==activity_generation&&!atomic_load(&work_count);}
bool cb_pm_standby_pending(void){return standby&&mode_generation==activity_generation;}
bool cb_pm_standby(void){return cb_pm_standby_pending()&&!atomic_load(&work_count)&&!cb_display_busy;}
void cb_pm_work_begin(void){atomic_fetch_add(&work_count,1);if(work_lock)esp_pm_lock_acquire(work_lock);if(frequency_lock)esp_pm_lock_acquire(frequency_lock);}
void cb_pm_work_end(void){if(frequency_lock)esp_pm_lock_release(frequency_lock);if(work_lock)esp_pm_lock_release(work_lock);atomic_fetch_sub(&work_count,1);}
void cb_pm_status(cJSON *out){cJSON *p=cJSON_AddObjectToObject(out,"powerManagement");cJSON_AddStringToObject(p,"mode",cb_pm_standby()?"battery_standby":cb_pm_idle()?"automatic_light_sleep":"awake");cJSON_AddBoolToObject(p,"supported",supported);cJSON_AddNumberToObject(p,"idleAfterMs",10000);cJSON_AddBoolToObject(p,"deepSleep",false);if(supported){cJSON_AddNumberToObject(p,"workCpuMaxMHz",240);cJSON_AddNumberToObject(p,"idleCpuMinMHz",80);}}
static void task(void *unused){
 (void)unused;bool held=true;int applied_ps=-1;
 for(;;){
  unsigned generation=atomic_load(&activity_generation);
  uint8_t status=0;bool known=cb_read(0x34,0,&status,1),usb=known&&(status&0x20),battery=known&&(status&8);
  // Host SOF detection complements VBUS. The IDF USB PM lock also protects
  // attachment between these polls, even before the desktop opens the COM port.
  bool host=usb_serial_jtag_is_connected();
  bool busy=atomic_load(&work_count)||cb_record_active||cb_audio_unsaved||cb_display_busy||cb_reconfiguring||cb_power_shutting_down();
  bool permit=!busy&&supported&&known&&!usb&&!host&&battery&&(uint32_t)((uint32_t)cb_now()-activity_ms)>=10000;
  int wanted_ps=permit?WIFI_PS_MIN_MODEM:WIFI_PS_NONE;
  // The SDK defaults to MIN_MODEM. USB cold boot must apply NONE too.
  // Failed writes stay pending, including a radio not initialized yet.
  bool radio_sleep_ready=applied_ps==wanted_ps;
  if(applied_ps!=wanted_ps){
   esp_err_t result=esp_wifi_set_ps(wanted_ps);
   if(result==ESP_OK)applied_ps=wanted_ps;
   // Unprovisioned devices have no radio. Do not keep their CPU awake, and do
   // not cache this result: apply the setting when Wi-Fi is initialized later.
   radio_sleep_ready=result==ESP_OK||result==ESP_ERR_WIFI_NOT_INIT;
  }
  permit=permit&&radio_sleep_ready&&generation==atomic_load(&activity_generation);
  if(permit&&held){esp_pm_lock_release(activity_lock);held=false;}
  if(!permit&&!held){esp_pm_lock_acquire(activity_lock);held=true;}
  mode_generation=generation;
  const uint32_t elapsed=(uint32_t)cb_now()-activity_ms;
  const bool battery_ready=supported&&known&&!usb&&!host&&battery&&!cb_record_active&&
      !cb_audio_unsaved&&!cb_reconfiguring&&!cb_power_shutting_down();
  bool standby_due=elapsed>=120000;
#ifdef CB_BOARD_V3_NON_TOUCH
  /* Live audio and provisioning also observe the pending flag. Give their
     existing work lock priority over the shorter Home timeout. Once parked,
     a bounded delivery window or a repaint must not restart the station. */
  if(battery_ready&&!standby_due&&elapsed>=HOME_STANDBY_MS)
      standby_due=cb_pm_standby_pending()||(cb_display_home_can_standby()&&!atomic_load(&work_count));
  if(cb_ambient_reading_level())standby_due=false;
#endif
  const bool next_standby=battery_ready&&standby_due&&generation==atomic_load(&activity_generation);
  const bool was_standby=atomic_exchange(&standby,next_standby);
  idle=permit;
#ifdef CB_BOARD_V3_NON_TOUCH
  if(was_standby&&!next_standby){cb_imu_leave_standby();cb_network_wake();}
#else
  (void)was_standby;
#endif
  vTaskDelay(pdMS_TO_TICKS(cb_pm_standby()?2000:500));
 }
}
bool cb_pm_start(void){
 if(esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP,0,"continue_awake",&activity_lock)!=ESP_OK||
    esp_pm_lock_create(ESP_PM_NO_LIGHT_SLEEP,0,"continue_work",&work_lock)!=ESP_OK||
    esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX,0,"continue_capture",&frequency_lock)!=ESP_OK)return false;
 if(esp_pm_lock_acquire(activity_lock)!=ESP_OK)return false;
#ifdef CB_BOARD_V3_NON_TOUCH
 /* The panel and mounted TF share their rail and SPI. IDF's default light
    sleep GPIO isolation would float the switch and bus controls, undoing
    the active levels selected by the board's rail/parking sequence. */
 const int retained[]={HT_GPIO_EPD_PWR_CTL,HT_GPIO_EPD_CS_N,HT_GPIO_EPD_DC,HT_GPIO_EPD_RES,
                       HT_GPIO_SPI_SCLK,HT_GPIO_SPI_MOSI,HT_GPIO_TF_CS_N};
 for(unsigned i=0;i<sizeof(retained)/sizeof(*retained);i++)
  if(gpio_sleep_sel_dis(retained[i])!=ESP_OK)return false;
#endif
 const int pins[]={HT_GPIO_KEY_LEFT_N,HT_GPIO_KEY_RIGHT_N,HT_GPIO_KEY_ACTION_N,HT_GPIO_KEY_BACK_N,HT_GPIO_KEY_RECORD_N,HT_GPIO_PWR_IRQ_N};
 for(unsigned i=0;i<sizeof(pins)/sizeof(*pins);i++)if(pins[i]>=0&&gpio_wakeup_enable(pins[i],GPIO_INTR_LOW_LEVEL)!=ESP_OK)return false;
 if(esp_sleep_enable_gpio_wakeup()!=ESP_OK)return false;
 /* Raise compute only under the existing nested work lock. TLS and bitmap
    composition benefit without keeping an idle device at the work frequency. */
 esp_pm_config_t config={.max_freq_mhz=240,.min_freq_mhz=80,.light_sleep_enable=true};
 supported=esp_pm_configure(&config)==ESP_OK;cb_pm_activity();
 return supported&&xTaskCreate(task,"cb_idle",3072,NULL,2,NULL)==pdPASS;
}
