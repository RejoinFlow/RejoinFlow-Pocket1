#ifdef CB_BOARD_V3_NON_TOUCH
#define CB_TEST_IMU_WAKE
#endif
#include "../main/imu.c"
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
SemaphoreHandle_t cb_lock=(void *)1;
atomic_bool cb_record_active=false;
extern bool workflow_standby;static int suspend_loop;
static uint8_t regs[256];static uint64_t now;static int loops,limit;static bool failed,shutting,burst_fail;static jmp_buf escape;
static uint32_t motion_epoch=1;static bool allow_motion,restore_slow,trace_motion,interrupt_motion;static unsigned gesture_requests,gesture_cancels;
extern bool workflow_shake;
static bool interrupt_burst,stuck_ready,locked_release_fails;
static unsigned sync_releases,interrupted_releases,resets,ready_delay;
static uint64_t ready_at;
static bool snapshot_locked;
#ifdef CB_BOARD_V3_NON_TOUCH
static cb_orientation_pose_t test_pose;
static unsigned suppressed_shakes;
static bool wake_gpio_available,wake_gpio_enabled,wake_interrupt_enabled,wake_gpio_high;
static unsigned wake_notifications,display_wakes,motion_io_count,standby_wait_count;
static unsigned inject_motion_wait,button_wake_wait,late_display_park_wait;
static bool motion_event_valid,fail_wake_gpio_enable;
static bool trace_waking_shake,park_on_usb;
static int first_post_wake_motion;
static void (*wake_gpio_handler)(void *);
static void *wake_gpio_context;
esp_err_t gpio_config(const gpio_config_t *config){
 assert(config->pin_bit_mask==(UINT64_C(1)<<HT_GPIO_IMU_INT2)&&config->mode==GPIO_MODE_INPUT);
 return wake_gpio_available?ESP_OK:ESP_FAIL;
}
esp_err_t gpio_sleep_sel_dis(int pin){assert(pin==HT_GPIO_IMU_INT2);return ESP_OK;}
esp_err_t gpio_install_isr_service(int flags){assert(flags==ESP_INTR_FLAG_IRAM);return ESP_ERR_INVALID_STATE;}
esp_err_t gpio_isr_handler_add(int pin,void (*handler)(void *),void *ctx){
 assert(pin==HT_GPIO_IMU_INT2);wake_gpio_handler=handler;wake_gpio_context=ctx;return ESP_OK;
}
int gpio_get_level(int pin){assert(pin==HT_GPIO_IMU_INT2);return wake_gpio_high;}
esp_err_t gpio_set_intr_type(int pin,int mode){assert(pin==HT_GPIO_IMU_INT2&&mode==GPIO_INTR_HIGH_LEVEL);return ESP_OK;}
esp_err_t gpio_intr_enable(int pin){assert(pin==HT_GPIO_IMU_INT2);wake_interrupt_enabled=true;return ESP_OK;}
esp_err_t gpio_intr_disable(int pin){assert(pin==HT_GPIO_IMU_INT2);wake_interrupt_enabled=false;return ESP_OK;}
esp_err_t gpio_wakeup_enable(int pin,int mode){
 assert(pin==HT_GPIO_IMU_INT2&&mode==GPIO_INTR_HIGH_LEVEL);
 if(fail_wake_gpio_enable)return ESP_FAIL;
 wake_gpio_enabled=true;return ESP_OK;
}
esp_err_t gpio_wakeup_disable(int pin){assert(pin==HT_GPIO_IMU_INT2);wake_gpio_enabled=false;return ESP_OK;}
void xTaskNotifyGive(TaskHandle_t task){assert(task==(void *)1);wake_notifications++;}
void vTaskNotifyGiveFromISR(TaskHandle_t task,BaseType_t *ready){xTaskNotifyGive(task);*ready=pdTRUE;}
unsigned ulTaskNotifyTake(int clear,unsigned timeout){
 assert(clear&&timeout==portMAX_DELAY);
 if(!wake_notifications){
  standby_wait_count++;
  const unsigned before=motion_io_count;
  vTaskDelay(2000);
  assert(before==motion_io_count);
  if(late_display_park_wait==standby_wait_count){
   assert(workflow_standby&&!wake_gpio_enabled&&regs[8]==0);
   cb_imu_set_display_parked(true);
  }
  if(inject_motion_wait==standby_wait_count){
   assert(wake_interrupt_enabled&&wake_gpio_enabled&&regs[8]==0x21&&regs[3]==WOM_RATE_21HZ);
   assert(regs[0xb]==WOM_THRESHOLD_MG&&regs[0xc]==(WOM_INT2_IDLE_LOW|WOM_BLANK_SAMPLES));
   wake_gpio_high=true;regs[WOM_STATUS]=motion_event_valid?WOM_DETECTED:0;
   wake_gpio_handler(wake_gpio_context);
   assert(!wake_interrupt_enabled);
  }else if(button_wake_wait==standby_wait_count){
   workflow_standby=false;cb_imu_set_display_parked(false);cb_imu_leave_standby();
  }
 }
 const unsigned given=wake_notifications;wake_notifications=0;return given;
}
bool cb_display_motion_wake(void){
 assert(!wake_gpio_enabled&&!wake_interrupt_enabled&&atomic_load(&display_parked));
 display_wakes++;workflow_standby=false;cb_imu_set_display_parked(false);return true;
}
bool cb_display_orientation_sample(const double a[3],const double g[3],uint32_t now){
 if(trace_waking_shake&&display_wakes&&!first_post_wake_motion)first_post_wake_motion=loops;
 return cb_orientation_pose_step(&test_pose,a,g,now);
}
void cb_tools_motion_reset(void){suppressed_shakes++;}
#endif
uint32_t cb_imu_record_window(void){return allow_motion&&!cb_record_active&&!workflow_standby?motion_epoch:0;}
void cb_imu_queue_record(uint32_t epoch){assert(epoch==motion_epoch);gesture_requests++;}
void cb_imu_cancel_gesture(void){motion_epoch++;gesture_cancels++;}
int cb_i2c_error(uint8_t address){(void)address;return failed?2:0;}
uint64_t cb_now(void){return now;}
bool cb_power_shutting_down(void){return shutting;}
bool cb_write(uint8_t addr,uint8_t reg,uint8_t value){
 assert(addr==0x6b||addr==0x6a);
#ifdef CB_BOARD_V3_NON_TOUCH
 motion_io_count++;
#endif
 if(failed)return false;
 if(reg==0x60){
  assert(value==0xb0);
  resets++;memset(regs,0,sizeof(regs));regs[0]=5;regs[0x4d]=0x80;
  regs[0x3a]=0x40;stuck_ready=snapshot_locked=false;
 }
 if(reg==8&&value==0x83)ready_at=now+ready_delay;
 regs[reg]=value;
 if(reg==0xa)regs[0x2d]=value?0x81:1;
 return true;
}
bool cb_read(uint8_t addr,uint8_t reg,uint8_t *out,size_t size){
 assert(addr==0x6b||addr==0x6a);
#ifdef CB_BOARD_V3_NON_TOUCH
 motion_io_count++;
#endif
 if(reg==0x35||reg==0x40)assert(!cb_record_active);
 if(failed||(burst_fail&&reg==0x35))return false;
 if(reg==0x40){
  if(snapshot_locked)interrupted_releases++;
  else sync_releases++;
  if(locked_release_fails&&snapshot_locked&&regs[8]==0x83)return false;
  snapshot_locked=false;
 }
 if(reg==0x35)snapshot_locked=false;
 memcpy(out,regs+reg,size);
#ifdef CB_BOARD_V3_NON_TOUCH
 if(reg==WOM_STATUS){regs[WOM_STATUS]=0;wake_gpio_high=false;}
#endif
 if(reg==0x2d){
  if(stuck_ready||now<ready_at)out[0]&=0xfe;
  if(regs[8]==0x83&&(out[0]&1))snapshot_locked=true;
 }
 return true;
}
void vTaskDelay(uint32_t ms){
 now+=ms;
 if(suspend_loop&&loops==suspend_loop){
#ifdef CB_BOARD_V3_NON_TOUCH
  if(park_on_usb){assert(!workflow_standby);cb_imu_set_display_parked(true);}
  else
#endif
  workflow_standby=true;
 }
 if(restore_slow&&loops==6)allow_motion=false;
 if((ms==8||ms==18||ms==100||ms==2000)&&++loops>limit)longjmp(escape,1);
#ifdef CB_BOARD_V3_NON_TOUCH
 if(trace_waking_shake&&display_wakes&&ms==18)regs[0x36]=loops<30?(loops%2?0x30:0xd0):0;
#endif
 if(interrupt_burst&&ms==2&&loops==6)cb_record_active=true;
 if(interrupt_burst&&ms==100&&loops==8)cb_record_active=false;
 if(trace_motion&&ms==8){
  regs[0x3a]=loops==55||loops==74||loops==93?0x60:0x40;
  if(interrupt_motion&&loops==84)cb_imu_cancel_gesture();
 }
}
static void run(int n){loops=0;limit=n;if(!setjmp(escape))cb_imu_task(NULL);}
static cJSON *report(void){cJSON *o=cJSON_CreateObject();cb_imu_status(o);return o;}
static unsigned knock_trace(const unsigned *taps,unsigned size,double dx,double dz,double rotation){
 cb_knock_t knock={0};unsigned emitted=0;
 for(unsigned ms=20;ms<=1800;ms+=20){
  bool peak=false;for(unsigned i=0;i<size;i++)if(ms==taps[i])peak=true;
  const double accel[]={peak?dx:0,0,1+(peak?dz:0)},gyro[]={0,0,peak?rotation:0};
  emitted+=cb_knock_sample(&knock,accel,gyro,ms);
 }
 return emitted;
}
static void test_knock_detector(void){
 const unsigned triple[]={520,700,880},four[]={520,700,880,1060};
 const unsigned slow[]={520,900,1300},fast[]={520,580,640};
 assert(knock_trace(triple,3,0,.46,0)==1);
 assert(knock_trace(triple,3,0,-.46,0)==1);
 assert(!knock_trace(triple,2,0,.46,0)&&!knock_trace(four,4,0,.46,0));
 assert(!knock_trace(slow,3,0,.46,0)&&!knock_trace(fast,3,0,.46,0));
 assert(!knock_trace(triple,3,.5,.46,0)&&!knock_trace(triple,3,0,.46,55));
 assert(!knock_trace(triple,3,0,.25,0));
 cb_knock_t knock={.count=2,.sampled_at=20};const double quiet[]={0,0,1},stopped[]={0,0,0};
 assert(!cb_knock_sample(&knock,quiet,stopped,200)&&!knock.count);
 const double invalid[]={0,0,NAN};
 assert(!cb_knock_sample(&knock,invalid,stopped,220)&&!knock.sampled_at);
 puts("PASS three distinct settled enclosure knocks; spacing, lateral shake, rotation, stale/nonfinite and four knocks rejected");
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void raw_hold(const double accel[3],cb_orientation_t expected){
 memset(regs+0x35,0,12);
 for(unsigned i=0;i<3;i++){
  const uint16_t raw=(uint16_t)(int16_t)lround(accel[i]*16384);
  regs[0x35+i*2]=(uint8_t)raw;
  regs[0x36+i*2]=(uint8_t)(raw>>8);
 }
 run(11);
 assert(test_pose.stable==expected);
 cb_imu_view_t view;
 cb_imu_view_locked(&view);
 assert(view.ready);
 for(unsigned i=0;i<3;i++)assert(fabs(view.accel[i]-accel[i])<.00004);
}

static void test_v3_mounted_axes(void){
 const double portrait[]={-.96,-.02,-.25},inverted[]={.96,.03,-.25};
 const double usb_right[]={.06,-.95,-.25},usb_left[]={-.04,.95,-.25};
 const double flat[]={.2244,-.0351,-1.0463};
 test_pose=(cb_orientation_pose_t){0};
 suppressed_shakes=0;
 raw_hold(portrait,CB_ORIENTATION_PORTRAIT);
 raw_hold(inverted,CB_ORIENTATION_PORTRAIT);
 raw_hold(portrait,CB_ORIENTATION_PORTRAIT);
 assert(!suppressed_shakes);
 raw_hold(usb_right,CB_ORIENTATION_LEFT);
 raw_hold(flat,CB_ORIENTATION_LEFT);
 raw_hold(usb_left,CB_ORIENTATION_RIGHT);
 raw_hold(inverted,CB_ORIENTATION_PORTRAIT);
 assert(suppressed_shakes==3);
 puts("PASS V3 mounted IMU axes: upright, USB right, USB left, 180 degrees and flat; diagnostics retain chip axes");
}

static void test_v3_motion_wake(void){
 memset(regs+0x35,0,12);regs[0x3a]=0x40;
 wake_gpio_available=workflow_shake=motion_event_valid=trace_waking_shake=park_on_usb=true;
 standby_wait_count=0;inject_motion_wait=2;suspend_loop=6;
 run(75);
 assert(display_wakes==1&&!workflow_standby&&!wake_gpio_enabled&&!wake_interrupt_enabled);
 assert(regs[8]==0x83&&regs[0xb]==1&&regs[WOM_STATUS]==0&&first_post_wake_motion>50);
 trace_waking_shake=motion_event_valid=false;

 /* An electrical interrupt without the sensor's WoM bit falls back to keys. */
 standby_wait_count=0;inject_motion_wait=1;button_wake_wait=3;
 run(15);
 assert(display_wakes==1&&!workflow_standby&&regs[8]==0x83&&!wake_gpio_enabled);

 /* A failed GPIO wake registration leaves button wake and IMU restoration intact. */
 fail_wake_gpio_enable=true;standby_wait_count=0;inject_motion_wait=0;button_wake_wait=2;
 run(15);
 assert(display_wakes==1&&!workflow_standby&&regs[8]==0x83&&!wake_gpio_enabled);

 /* Battery power can suspend the IMU before the display finishes parking. */
 fail_wake_gpio_enable=park_on_usb=false;motion_event_valid=true;
 standby_wait_count=0;late_display_park_wait=1;inject_motion_wait=2;button_wake_wait=0;
 run(15);
 assert(display_wakes==2&&!workflow_standby&&regs[8]==0x83&&!wake_gpio_enabled);
 suspend_loop=0;workflow_shake=false;
 puts("PASS V3 hardware wake: interrupt-only USB/battery panel park, battery waits for actual park, confirmed single wake, gesture settling and button fallback");
}
#endif
int main(void){
 test_knock_detector();
 regs[0]=4;assert(!configure(IMU_TELEMETRY_RATE,false));assert(!strcmp(sample.state,"missing"));
 regs[0]=5;failed=true;assert(!configure(IMU_TELEMETRY_RATE,false));failed=false;assert(configure(IMU_TELEMETRY_RATE,false));
 assert(regs[8]==0x83&&regs[2]==0x40&&regs[3]==8&&regs[4]==0x58&&regs[0xb]==1&&regs[0xa]==0);
 regs[0x3a]=0x40;run(8);assert(sample.sequence==5&&sample.tilt&&fabs(sample.pitch)<.001);
 cJSON *o=report(),*i=cJSON_GetObjectItem(o,"imu"),*a=cJSON_GetObjectItem(i,"accelG");
 assert(cJSON_GetArraySize(a)==3&&cJSON_GetNumberValue(cJSON_GetArrayItem(a,2))==1);
 assert(cJSON_IsTrue(cJSON_GetObjectItem(i,"tiltValid")));cJSON_Delete(o);
 now+=3001;o=report();i=cJSON_GetObjectItem(o,"imu");assert(cJSON_IsNull(cJSON_GetObjectItem(i,"accelG")));assert(cJSON_IsFalse(cJSON_GetObjectItem(i,"tiltValid")));cJSON_Delete(o);
 unsigned before=sample.sequence;cb_record_active=true;run(8);assert(sample.sequence==before&&!strcmp(sample.state,"paused"));cb_record_active=false;
 regs[0x35]=0;regs[0x36]=0x20;regs[0x39]=0x6d;regs[0x3a]=0x37;run(8);assert(sample.tilt&&sample.pitch < -29&&sample.pitch > -31);
 regs[0x3c]=0x10;regs[0x3d]=0xff;regs[0x3e]=0xff;run(8);assert(!sample.tilt);
 o=report();i=cJSON_GetObjectItem(o,"imu");cJSON *g=cJSON_GetObjectItem(i,"gyroDps");
 assert(cJSON_GetNumberValue(cJSON_GetArrayItem(g,0))==64&&cJSON_GetNumberValue(cJSON_GetArrayItem(g,1))==-1.0/64);cJSON_Delete(o);
 before=sample.sequence;suspend_loop=6;run(10);assert(workflow_standby&&regs[8]==0&&!strcmp(sample.state,"paused"));assert(sample.sequence>before);unsigned paused=sample.sequence;
 suspend_loop=0;workflow_standby=false;
 now+=39267207; /* On-board .242 reported stale after this sample age. */
 ready_delay=230;run(8);ready_delay=0;
 assert(regs[8]==0x83&&sample.sequence>paused&&!strcmp(sample.state,"ready")&&!resets);
 puts("PASS IMU wakes after hours of stale history and waits for the first fresh conversion");
 workflow_shake=true;run(8);assert(regs[3]==0x07&&regs[4]==0x57&&!gesture_requests);
 allow_motion=true;run(8);assert(regs[3]==0x06&&regs[4]==0x56&&!gesture_requests);
 workflow_shake=false;
 restore_slow=true;run(10);restore_slow=false;assert(!allow_motion&&regs[3]==0x08&&regs[4]==0x58);
 memset(regs+0x35,0,12);regs[0x3a]=0x40;trace_motion=allow_motion=true;
 run(150);assert(gesture_requests==1);
 interrupt_motion=true;run(150);assert(gesture_requests==1);
 trace_motion=false;interrupt_burst=true;run(14);interrupt_burst=allow_motion=false;
 assert(!cb_record_active&&interrupted_releases==1&&sync_releases>0);
 before=sample.sequence;interrupt_burst=locked_release_fails=true;allow_motion=true;
 run(850);interrupt_burst=allow_motion=locked_release_fails=false;
 assert(!cb_record_active&&!snapshot_locked&&sample.sequence>before&&!strcmp(sample.state,"ready")&&!resets);
 puts("PASS recording-interrupted snapshot release failure re-enters configuration and resumes");
 before=sample.sequence;stuck_ready=true;suspend_loop=34;run(38);
 assert(workflow_standby&&!regs[8]&&sample.sequence==before&&!resets&&!strcmp(sample.state,"paused"));
 suspend_loop=0;workflow_standby=false;
 puts("PASS standby verified the converters stopped during an acquisition retry");
 stuck_ready=true;run(205);
 assert(resets==1&&!stuck_ready&&sample.sequence>before&&!strcmp(sample.state,"ready"));
 puts("PASS genuine data-ready stall backs off, soft-resets only the IMU, and reacquires");
 unsigned cancellations=gesture_cancels;burst_fail=true;run(3);assert(gesture_cancels>cancellations&&!strcmp(sample.state,"error"));o=report();i=cJSON_GetObjectItem(o,"imu");assert(cJSON_IsNull(cJSON_GetObjectItem(i,"accelG")));cJSON_Delete(o);
 puts("PASS IMU identity/config/readback, fresh vectors/tilt, stale suppression, recording pause, motion-invalid tilt and failed burst");
#ifdef CB_BOARD_V3_NON_TOUCH
 burst_fail=false;
 test_v3_mounted_axes();
 test_v3_motion_wake();
#endif
 return 0;
}
