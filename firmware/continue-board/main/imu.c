/* QST QMI8658A Rev A, sections 5, 12 and 13. Sensor axes, not calibrated case axes.
 * Bounded low-priority I2C acquisition and a V3 standby motion interrupt. */
#include "app.h"
#include "device_tools.h"
#include "power_idle.h"
#include "imu.h"
#include "knock_gesture.h"
#include "power_control.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "display_orientation.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#endif
#include "freertos/task.h"
#include <math.h>
#include <string.h>
/* Retain the exact signed hardware samples and scale them on reporting. */
static struct {uint64_t at;double pitch,roll;const char *state;unsigned sequence;int16_t axes[6];bool tilt;} sample={.state="starting"};
static uint8_t address=0x6b,identity,sampling_address;
static const char *failure_stage="probe",*error_code="starting";
static atomic_uint retry_request;
static unsigned retry_sequence;
void cb_imu_retry(unsigned sequence){if(sequence>atomic_load(&retry_request))atomic_store(&retry_request,sequence);}
static void failure(const char *stage,const char *code){xSemaphoreTake(cb_lock,portMAX_DELAY);failure_stage=stage;error_code=code;xSemaphoreGive(cb_lock);}
static const char *bus_error(void){int code=cb_i2c_error(address);return code==1?"bus_busy":code==2?"no_ack":"bus_io_error";}
static bool write_reg(uint8_t reg,uint8_t value){return cb_write(address,reg,value);}
static bool read_reg(uint8_t reg,uint8_t *value){return cb_read(address,reg,value,1);}
static double accel_g(int16_t value){return value/16384.0;}
static double gyro_dps(int16_t value){return value/64.0;}
static void state(const char *value){xSemaphoreTake(cb_lock,portMAX_DELAY);sample.state=value;xSemaphoreGive(cb_lock);}
static bool command(uint8_t code){
 uint8_t status=0;bool done=false;
 if(!write_reg(0x0a,code))return false;
 for(unsigned i=0;i<20;i++){if(!read_reg(0x2d,&status))break;if(status&0x80){done=true;break;}vTaskDelay(pdMS_TO_TICKS(10));}
 bool ack=write_reg(0x0a,0);if(!done||!ack)return false;
 for(unsigned i=0;i<20;i++){if(!read_reg(0x2d,&status))return false;if(!(status&0x80))return true;vTaskDelay(pdMS_TO_TICKS(10));}return false;
}
enum { IMU_KNOCK_RATE=0x06, IMU_SHAKE_RATE=0x07, IMU_TELEMETRY_RATE=0x08,
       IMU_SAMPLE_TIMEOUT_MS=3000, IMU_RETRY_MS=5000, IMU_RESET_AFTER_FAILURES=2,
       IMU_SETTLE_SAMPLES=3 };

static bool stop_sampling(uint8_t addr){
 uint8_t control=0,snapshot=0;
 if(!cb_read(addr,8,&control,1))return false;
 /* Leave SyncSample with the sensors still active long enough to unlock
    the old data before changing the rate or suspending the IMU (Rev A 13.5). */
 if(control&0x03){
  if((control&0x80)&&!cb_write(addr,8,control&0x7f))return false;
  vTaskDelay(pdMS_TO_TICKS(10));
  if(cb_record_active||cb_power_shutting_down()||!cb_read(addr,0x40,&snapshot,1))return false;
 }
 return cb_write(addr,8,0);
}

static bool reset_sensor(void){
 uint8_t status=0;
 if(!write_reg(0x60,0xb0))return false;
 vTaskDelay(pdMS_TO_TICKS(20));
 return read_reg(0x4d,&status)&&status==0x80;
}

#ifdef CB_BOARD_V3_NON_TOUCH
enum { WOM_COMMAND=0x08, WOM_STATUS=0x2f, WOM_DETECTED=1u<<2,
       WOM_THRESHOLD_MG=230, WOM_INT2_IDLE_LOW=1u<<6,
       WOM_RATE_21HZ=0x0d, WOM_BLANK_SAMPLES=6, WOM_QUIET_MS=400 };
static _Atomic(TaskHandle_t) motion_worker;
static atomic_bool motion_irq,display_parked;

void cb_imu_leave_standby(void){
 TaskHandle_t task=atomic_load(&motion_worker);
 if(task)xTaskNotifyGive(task);
}

void cb_imu_set_display_parked(bool parked){
 if(atomic_exchange(&display_parked,parked)!=parked)cb_imu_leave_standby();
}

static void IRAM_ATTR motion_interrupt(void *task){
 gpio_intr_disable(HT_GPIO_IMU_INT2);
 atomic_store(&motion_irq,true);
 BaseType_t ready=pdFALSE;
 vTaskNotifyGiveFromISR(task,&ready);
 if(ready)portYIELD_FROM_ISR();
}

static bool motion_gpio_install(TaskHandle_t task){
 const gpio_config_t input={.pin_bit_mask=UINT64_C(1)<<HT_GPIO_IMU_INT2,.mode=GPIO_MODE_INPUT,
                            .pull_down_en=GPIO_PULLDOWN_ENABLE};
 if(gpio_config(&input)!=ESP_OK||gpio_sleep_sel_dis(HT_GPIO_IMU_INT2)!=ESP_OK)return false;
 const esp_err_t result=gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
 return (result==ESP_OK||result==ESP_ERR_INVALID_STATE)&&
        gpio_isr_handler_add(HT_GPIO_IMU_INT2,motion_interrupt,task)==ESP_OK;
}

static void motion_gpio_disarm(void){
 gpio_intr_disable(HT_GPIO_IMU_INT2);
 gpio_wakeup_disable(HT_GPIO_IMU_INT2);
 atomic_store(&motion_irq,false);
}

static bool motion_sensor_start(void){
 /* Only the accelerometer stays on. STATUS1 clears the WoM latch on read. */
 return stop_sampling(address)&&write_reg(0x02,0x50)&&write_reg(0x03,WOM_RATE_21HZ)&&
        write_reg(0x0b,WOM_THRESHOLD_MG)&&write_reg(0x0c,WOM_INT2_IDLE_LOW|WOM_BLANK_SAMPLES)&&
        command(WOM_COMMAND)&&write_reg(0x08,0x21);
}

static bool motion_sensor_stop(void){
 return write_reg(0x08,0)&&write_reg(0x0b,0)&&command(WOM_COMMAND);
}

static bool motion_gpio_arm(void){
 atomic_store(&motion_irq,false);
 return !gpio_get_level(HT_GPIO_IMU_INT2)&&
        gpio_set_intr_type(HT_GPIO_IMU_INT2,GPIO_INTR_HIGH_LEVEL)==ESP_OK&&
        gpio_wakeup_enable(HT_GPIO_IMU_INT2,GPIO_INTR_HIGH_LEVEL)==ESP_OK&&
        gpio_intr_enable(HT_GPIO_IMU_INT2)==ESP_OK;
}
#endif

static bool configure(uint8_t rate,bool recover){
 uint8_t id=0,mismatch_address=0,mismatch_identity=0;bool found=false;const uint8_t candidates[]={0x6b,0x6a};
 for(unsigned i=0;i<2;i++){
  address=candidates[i];identity=0;
  if(!read_reg(0,&id)){failure("probe",bus_error());if(cb_i2c_error(address)==1)break;continue;}
  identity=id;
  if(id==5){found=true;break;}
  mismatch_address=address;mismatch_identity=id;failure("identity","identity_mismatch");
 }
 if(!found){if(mismatch_address){address=mismatch_address;identity=mismatch_identity;failure("identity","identity_mismatch");}state("missing");return false;}
 /* Keep this address even if acquisition fails or the next probe
    cannot reach it. The physical converters may still be running. */
 sampling_address=address;
 failure("configure","configuration_failed");
 state("starting");
 const uint8_t gyro_rate=0x50|rate;
 if(!(recover?reset_sensor():stop_sampling(address))||!write_reg(2,0x40)||!write_reg(9,0x80)||!write_reg(3,rate)||!write_reg(4,gyro_rate)||!write_reg(0x14,0)||!write_reg(0x0b,1)||!command(0x12)||!write_reg(8,0x83)){state("error");return false;}
 const uint8_t registers[]={2,3,4,8},values[]={0x40,rate,gyro_rate,0x83};
 for(unsigned i=0;i<4;i++)if(!read_reg(registers[i],&id)||id!=values[i]){state("error");return false;}
 return true;
}
/* A hardware fault invalidates the current acquisition, then retries at
   a bounded rate. Reset only the identified IMU if ordinary setup did not recover it. */
static void acquisition_error(const char *stage,const char *code,unsigned *failures){
 cb_imu_cancel_gesture();failure(stage,code);state("error");
 if(*failures<IMU_RESET_AFTER_FAILURES)(*failures)++;
}

void cb_imu_task(void *unused){
 (void)unused;
 bool configured=false,shake=false,release_snapshot=false,paused=false;
 unsigned discard=IMU_SETTLE_SAMPLES,failures=0;
 uint64_t retry=0,last_frame=0;
 uint8_t rate=IMU_TELEMETRY_RATE;
 cb_knock_t knock={0};uint32_t motion_epoch=0;
#ifdef CB_BOARD_V3_NON_TOUCH
 TaskHandle_t worker=xTaskGetCurrentTaskHandle();
 atomic_store(&motion_worker,worker);
 const bool motion_gpio_ready=motion_gpio_install(worker);
 bool suspended=false,motion_armed=false,motion_configured=false,settling_motion=false;
 bool motion_eligible=false,motion_attempted=false;
 uint64_t quiet_since=0,motion_sample_at=0;
 double previous_accel[3]={0};
#endif
 for(;;){
#ifdef CB_BOARD_V3_NON_TOUCH
  /* A visible workspace can accept a deliberate tilt while the CPU is idle. */
  const unsigned telemetry_interval=cb_pm_idle()?180:100;
#else
  const unsigned telemetry_interval=cb_pm_idle()?1000:100;
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
  if(suspended)(void)ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
  else vTaskDelay(pdMS_TO_TICKS(motion_epoch?8:shake?18:telemetry_interval));
  const bool parked=atomic_load(&display_parked);
  if(parked||cb_pm_standby_pending()){
   const bool entering=!suspended;
   if(entering){
    suspended=true;
    motion_eligible=configured&&motion_gpio_ready;
    cb_imu_cancel_gesture();cb_tools_motion_reset();
    configured=false;retry=0;release_snapshot=false;
    state("paused");
   }
   if(parked&&motion_eligible&&!motion_attempted){
    motion_attempted=motion_configured=true;
    motion_armed=motion_sensor_start()&&motion_gpio_arm();
    if(!motion_armed){motion_gpio_disarm();(void)write_reg(0x08,0);}
   }
   if(!parked&&motion_attempted){
    motion_attempted=false;
    if(motion_armed){motion_gpio_disarm();motion_armed=false;(void)write_reg(0x08,0);}
   }
   if(entering&&!motion_armed&&sampling_address){
    uint8_t enabled=255;
    const bool stopped=motion_configured?write_reg(0x08,0):stop_sampling(sampling_address);
    if(stopped&&cb_read(sampling_address,8,&enabled,1)&&enabled==0)sampling_address=0;
    else {failure("standby","suspend_failed");state("error");}
   }
   if(!motion_armed||!atomic_load(&motion_irq))continue;
   uint8_t status=0;
   motion_gpio_disarm();motion_armed=false;
   if(!read_reg(WOM_STATUS,&status)||!(status&WOM_DETECTED)||!cb_display_motion_wake()){
    (void)write_reg(0x08,0);
    continue;
   }
   settling_motion=true;quiet_since=motion_sample_at=0;
   cb_pm_activity();
  }
  if(suspended){
   if(motion_armed)motion_gpio_disarm();
   motion_armed=motion_attempted=suspended=false;
  }
#else
  vTaskDelay(pdMS_TO_TICKS(cb_pm_standby()?2000:motion_epoch?8:shake?18:telemetry_interval));
#endif
  uint32_t epoch=cb_imu_record_window();
  if(epoch!=motion_epoch){knock=(cb_knock_t){0};motion_epoch=epoch;}
  shake=cb_tools_motion_polling();
#ifndef CB_BOARD_V3_NON_TOUCH
  if(cb_pm_standby()){
   if(sampling_address){
    cb_imu_cancel_gesture();
    configured=false;retry=0;
    uint8_t enabled=255;
    if(stop_sampling(sampling_address)&&cb_read(sampling_address,8,&enabled,1)&&enabled==0){
     sampling_address=0;release_snapshot=false;state("paused");
    }else{
     failure("standby","suspend_failed");state("error");
    }
   }
   continue;
  }
#endif
  if(cb_record_active||cb_power_shutting_down()){
   if(!paused)state("paused");
   paused=true;continue;
  }
#ifdef CB_BOARD_V3_NON_TOUCH
  if(motion_configured){
   motion_configured=false;
   if(!motion_sensor_stop())failures=IMU_RESET_AFTER_FAILURES;
  }
#endif
  if(paused){
   paused=false;discard=IMU_SETTLE_SAMPLES;last_frame=cb_now();
   if(configured)state("starting");
  }
  unsigned requested=atomic_load(&retry_request);
  if(requested!=retry_sequence){cb_imu_cancel_gesture();configured=false;retry=0;retry_sequence=requested;}
  if(release_snapshot){
   uint8_t stale;
   release_snapshot=false;
   if(!read_reg(0x40,&stale)){
    acquisition_error("read",bus_error(),&failures);configured=false;
   }
  }
  const uint8_t wanted=epoch?IMU_KNOCK_RATE:shake?IMU_SHAKE_RATE:IMU_TELEMETRY_RATE;
  if(rate!=wanted){configured=false;retry=0;rate=wanted;}
  if(!configured){
   if(cb_now()<retry)continue;
   configured=configure(rate,failures>=IMU_RESET_AFTER_FAILURES);
   retry=cb_now()+IMU_RETRY_MS;
   last_frame=cb_now();discard=IMU_SETTLE_SAMPLES;
   if(!configured){
    cb_imu_cancel_gesture();
    if(failures<IMU_RESET_AFTER_FAILURES)failures++;
    continue;
   }
  }
  uint8_t status=0,bytes[12];
  if(!read_reg(0x2d,&status)){
   acquisition_error("read",bus_error(),&failures);
   configured=false;retry=cb_now()+IMU_RETRY_MS;continue;
  }
  if(!(status&1)){
   if(cb_now()-last_frame>=IMU_SAMPLE_TIMEOUT_MS){
    acquisition_error("read","stale",&failures);
    configured=false;retry=cb_now()+IMU_RETRY_MS;
   }
   continue;
  }
  /* STATUSINT locks a complete sample; GZ_H releases it. Both waits exceed 12 us. */
  vTaskDelay(pdMS_TO_TICKS(rate==IMU_TELEMETRY_RATE?10:2));
  if(cb_record_active||cb_power_shutting_down()){release_snapshot=true;continue;}
  if(!cb_read(address,0x35,bytes,sizeof(bytes))){
   acquisition_error("read",bus_error(),&failures);
   release_snapshot=true;configured=false;retry=cb_now()+IMU_RETRY_MS;continue;
  }
  last_frame=cb_now();
  if(cb_record_active||cb_power_shutting_down())continue;
  if(discard){discard--;continue;}
  failures=0;
  int16_t axes[6];for(unsigned i=0;i<6;i++)axes[i]=(int16_t)((uint16_t)bytes[i*2]|((uint16_t)bytes[i*2+1]<<8));
  double a[3],g[3];for(unsigned i=0;i<3;i++){a[i]=accel_g(axes[i]);g[i]=gyro_dps(axes[i+3]);}
  double norm=sqrt(a[0]*a[0]+a[1]*a[1]+a[2]*a[2]);
  xSemaphoreTake(cb_lock,portMAX_DELAY);memcpy(sample.axes,axes,sizeof(axes));sample.at=cb_now();sample.sequence++;sample.state="ready";failure_stage="none";error_code="none";
  sample.tilt=norm>.8&&norm<1.2&&fabs(g[0])<30&&fabs(g[1])<30&&fabs(g[2])<30;
  sample.pitch=atan2(-a[0],sqrt(a[1]*a[1]+a[2]*a[2]))*57.2957795;sample.roll=atan2(a[1],a[2])*57.2957795;xSemaphoreGive(cb_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
  if(settling_motion){
   bool quiet=norm>.85&&norm<1.15;
   for(unsigned i=0;i<3;i++)if(fabs(g[i])>=30||fabs(a[i]-previous_accel[i])>=.08)quiet=false;
   memcpy(previous_accel,a,sizeof(previous_accel));
   if(!quiet||last_frame-motion_sample_at>250)quiet_since=0;
   else if(!quiet_since)quiet_since=last_frame;
   else if(last_frame-quiet_since>=WOM_QUIET_MS)settling_motion=false;
   motion_sample_at=last_frame;
   continue;
  }
#endif
  if(epoch&&cb_knock_sample(&knock,a,g,cb_now()))cb_imu_queue_record(epoch);
#ifdef CB_BOARD_V3_NON_TOUCH
  double case_accel[3],case_gyro[3];
  cb_orientation_case_vector(a,case_accel);
  cb_orientation_case_vector(g,case_gyro);
  if(cb_display_orientation_sample(case_accel,case_gyro,(uint32_t)cb_now()))cb_tools_motion_reset();
  else cb_tools_motion(case_accel,case_gyro);
#else
  cb_tools_motion(a,g);
#endif
 }
}
void cb_imu_view_locked(cb_imu_view_t *out){
 uint64_t now=cb_now();
 *out=(cb_imu_view_t){.state=sample.state,.sequence=sample.sequence,
     .age_ms=sample.at?(int64_t)(now-sample.at):-1};
 if(!sample.at||strcmp(sample.state,"ready")||out->age_ms>=IMU_SAMPLE_TIMEOUT_MS)return;
 out->ready=true;out->tilt=sample.tilt;out->pitch=sample.pitch;out->roll=sample.roll;
 for(unsigned i=0;i<3;i++){out->accel[i]=accel_g(sample.axes[i]);out->gyro[i]=gyro_dps(sample.axes[i+3]);}
}
static void view_json(cJSON *out,const cb_imu_view_t *view){
 cJSON_AddStringToObject(out,"state",view->state);
 cJSON_AddNumberToObject(out,"sequence",view->sequence);
 if(view->age_ms>=0)cJSON_AddNumberToObject(out,"sampleAgeMs",(double)view->age_ms);
 else cJSON_AddNullToObject(out,"sampleAgeMs");
 if(view->ready){
  cJSON *a=cJSON_AddArrayToObject(out,"accelG"),*g=cJSON_AddArrayToObject(out,"gyroDps");
  for(unsigned i=0;i<3;i++){
   cJSON_AddItemToArray(a,cJSON_CreateNumber(view->accel[i]));
   cJSON_AddItemToArray(g,cJSON_CreateNumber(view->gyro[i]));
  }
 }else{cJSON_AddNullToObject(out,"accelG");cJSON_AddNullToObject(out,"gyroDps");}
 cJSON_AddBoolToObject(out,"tiltValid",view->tilt);
 if(view->tilt){cJSON_AddNumberToObject(out,"pitchDeg",view->pitch);cJSON_AddNumberToObject(out,"rollDeg",view->roll);}
 else{cJSON_AddNullToObject(out,"pitchDeg");cJSON_AddNullToObject(out,"rollDeg");}
}
void cb_imu_status(cJSON *parent){
 cJSON *out=cJSON_AddObjectToObject(parent,"imu");
 cb_imu_view_t view;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 cb_imu_view_locked(&view);
 cJSON_AddNumberToObject(out,"address",address);cJSON_AddNumberToObject(out,"identity",identity);
 cJSON_AddStringToObject(out,"failureStage",failure_stage);cJSON_AddStringToObject(out,"errorCode",error_code);cJSON_AddNumberToObject(out,"retrySequence",retry_sequence);
 if(view.age_ms>=0)cJSON_AddNumberToObject(out,"lastSuccessAgeMs",(double)view.age_ms);else cJSON_AddNullToObject(out,"lastSuccessAgeMs");
 xSemaphoreGive(cb_lock);
 view_json(out,&view);
}
void cb_imu_diagnostics_status(cJSON *parent){
 cb_imu_view_t view;
 xSemaphoreTake(cb_lock,portMAX_DELAY);cb_imu_view_locked(&view);xSemaphoreGive(cb_lock);
 if(view.age_ms>UINT32_MAX)view.age_ms=UINT32_MAX;
 view_json(cJSON_AddObjectToObject(parent,"imu"),&view);
}
