/* Actual indicator owner/state machine with deterministic time and strict
   lock-ownership GPIO mocks. No task delays are permitted while holding lock. */
#include "app.h"
#include "driver/gpio.h"
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "freertos/task.h"
#include "power_idle.h"
static void test_indicator_notify(TaskHandle_t handle);
static unsigned test_indicator_wait(int clear,unsigned timeout);
static bool test_indicator_idle(void);
#define xTaskNotifyGive test_indicator_notify
#define ulTaskNotifyTake test_indicator_wait
#define cb_pm_idle test_indicator_idle
#include "../main/indicator.c"
#undef xTaskNotifyGive
#undef ulTaskNotifyTake
#undef cb_pm_idle

static bool held,mutex_failure,task_failure,emergency_unlocked;
static int pad=1,pad_mode,lows,highs,errors;
static uint64_t test_now;
static void (*task_entry)(void *);
static jmp_buf tick_return;
static bool exit_on_delay;
static bool notified,idle_mode,reject_during_idle_wait;
static unsigned notifications,idle_wakes;
enum inject { NONE,CONFIG_FAIL,ON_SIDE_EFFECT,OFF_SIDE_EFFECT,READ_MISMATCH,OFF_STUCK };
static enum inject injection;
atomic_bool cb_record_active,cb_record_stop,cb_safe;
uint64_t cb_now(void){return test_now;}
void cb_error(const char *text){assert(!held&&text&&text[0]);errors++;}
SemaphoreHandle_t xSemaphoreCreateMutex(void){assert(!held);return mutex_failure?NULL:(void *)1;}
int xSemaphoreTake(SemaphoreHandle_t handle,unsigned ticks){assert(handle&&!held&&ticks==portMAX_DELAY);held=true;return pdTRUE;}
void xSemaphoreGive(SemaphoreHandle_t handle){assert(handle&&held);held=false;}
int xTaskCreate(void (*entry)(void *),const char *name,uint32_t stack,void *arg,unsigned priority,void **handle){
    assert(!held&&entry&&name&&stack>=2048&&!arg&&priority==6&&handle);
    task_entry=entry;*handle=task_failure?NULL:(void *)42;return task_failure?0:pdPASS;
}
void vTaskDelay(uint32_t ticks){
    assert(!held&&(ticks==10||ticks==1000));test_now+=ticks;
    if(exit_on_delay)longjmp(tick_return,1);
}
static void test_indicator_notify(TaskHandle_t handle){
    assert(!held&&handle==indicator_worker);notified=true;notifications++;
}
static unsigned test_indicator_wait(int clear,unsigned timeout){
    assert(!held&&clear==pdTRUE);
    if(timeout==1000&&reject_during_idle_wait){reject_during_idle_wait=false;idle_wakes++;cb_recording_indicator_error();}
    if(notified){notified=false;return 1;}
    vTaskDelay(timeout);return 0;
}
static bool test_indicator_idle(void){return idle_mode;}
esp_err_t gpio_config(const gpio_config_t *config){
    assert(held&&config->pin_bit_mask==(UINT64_C(1)<<42)&&config->mode==GPIO_MODE_INPUT_OUTPUT);
    if(injection==CONFIG_FAIL){injection=NONE;return ESP_FAIL;}
    pad_mode=config->mode;return ESP_OK;
}
esp_err_t gpio_set_level(int pin,uint32_t level){
    assert((held||emergency_unlocked)&&pin==42&&level<=1);
    if(level==0){
        assert(cb_safe);lows++;pad=0;
        if(injection==ON_SIDE_EFFECT){injection=NONE;return ESP_FAIL;}
    }else{
        highs++;
        if(injection==OFF_STUCK)return ESP_FAIL;
        pad=1;
        if(injection==OFF_SIDE_EFFECT){injection=NONE;return ESP_FAIL;}
    }
    return ESP_OK;
}
int gpio_get_level(int pin){
    assert(held&&pin==42);
    if(injection==READ_MISMATCH){injection=NONE;return 1-pad;}
    return pad_mode&GPIO_MODE_INPUT?pad:0;
}
static void fresh(void){
    assert(!held);indicator_lock=NULL;indicator_mode=IND_OFF;indicator_generation=0;
    error_pending=false;worker_ready=false;indicator_worker=NULL;error_started=0;last_driven_level=1;
    mutex_failure=task_failure=emergency_unlocked=exit_on_delay=false;
    injection=NONE;pad=1;pad_mode=0;lows=highs=errors=0;test_now=0;
    cb_safe=true;cb_record_active=cb_record_stop=false;task_entry=NULL;
    notified=idle_mode=reject_during_idle_wait=false;notifications=idle_wakes=0;
}
static void ready(void){fresh();assert(cb_recording_indicator_init());assert(cb_recording_indicator_start());}
static void snapshot(const char *wanted,bool active,int level){
    bool got_active;int got_level;const char *got_mode;
    cb_recording_indicator_snapshot(&got_active,&got_level,&got_mode);
    assert(!strcmp(got_mode,wanted)&&got_active==active&&got_level==level&&!held);
}
static void tick(uint64_t at){test_now=at;indicator_tick();assert(!held);}
static uint32_t schedule_error(void){
    uint32_t token=cb_recording_indicator_begin();cb_recording_indicator_error_for(token);return token;
}
static void timing(void){
    ready();schedule_error();snapshot("off",false,1);
    const unsigned times[]={0,149,150,299,300,449,450,599,600,749,750,899};
    for(unsigned i=0;i<sizeof(times)/sizeof(*times);i++){
        tick(times[i]);snapshot("error",false,((times[i]/150)&1)?1:0);
    }
    tick(900);snapshot("off",false,1);tick(2000);assert(lows==3);
    puts("PASS indicator: three 150/150ms pulses and final dark interval");
    ready();schedule_error();tick(0);tick(1000);snapshot("off",false,1);assert(lows==1);
    puts("PASS indicator: late worker never replays expired ON phases");
}
static void priority(void){
    const unsigned phases[]={0,149,150,299,300,449,450,599,600,749,750,899};
    for(unsigned i=0;i<sizeof(phases)/sizeof(*phases);i++){
        ready();uint32_t old=schedule_error();tick(0);tick(phases[i]);
        cb_record_active=true;uint32_t current=cb_recording_indicator_begin();assert(current!=old);
        snapshot("off",false,1);assert(cb_recording_indicator(true));snapshot("recording",true,0);
        cb_recording_indicator_error_for(old);cb_recording_indicator_error();tick(1000);
        snapshot("recording",true,0);assert(cb_recording_indicator(false));cb_record_active=false;
        cb_recording_indicator_error_for(old);tick(2000);snapshot("off",false,1);
    }
    puts("PASS indicator: REC preempts every phase/boundary and rejects stale errors");
    ready();cb_record_active=true;uint32_t token=cb_recording_indicator_begin();
    cb_recording_indicator_error_for(token);tick(0);snapshot("off",false,1);assert(lows==0);
    cb_record_active=false;tick(30);snapshot("error",false,0);
    puts("PASS indicator: failed attempt waits for cleanup/release before blinking");
    ready();cb_record_active=true;cb_recording_indicator_begin();cb_record_stop=true;
    assert(!cb_recording_indicator(true));snapshot("off",false,1);assert(lows==0);
    puts("PASS indicator: stop before actual enable cannot light recording state");
    ready();cb_recording_indicator_error();tick(0);snapshot("error",false,0);
    puts("PASS indicator: safe display failure can request the same error pattern");
}
static void gpio_faults(void){
    const enum inject failures[]={CONFIG_FAIL,ON_SIDE_EFFECT,OFF_SIDE_EFFECT,READ_MISMATCH};
    for(unsigned f=0;f<sizeof(failures)/sizeof(*failures);f++){
        for(unsigned phase=0;phase<6;phase++){
            if((failures[f]==ON_SIDE_EFFECT&&(phase&1))||(failures[f]==OFF_SIDE_EFFECT&&!(phase&1)))continue;
            ready();uint32_t token=schedule_error();
            for(unsigned p=0;p<phase;p++)tick(p*150);
            injection=failures[f];tick(phase*150);
            assert(!cb_safe&&errors==1);snapshot("off",false,1);
            int previous_lows=lows;
            cb_recording_indicator_error_for(token);cb_recording_indicator_error();tick(2000);
            cb_recording_indicator_begin();assert(!cb_recording_indicator(true));tick(3000);
            assert(lows==previous_lows);snapshot("off",false,1);
        }
    }
    puts("PASS indicator: 18 GPIO fault/phase injections latch unsafe and prohibit LOW");
    ready();schedule_error();tick(0);injection=OFF_STUCK;tick(150);
    assert(!cb_safe&&errors==1);snapshot("off",false,0);int previous=lows;
    cb_recording_indicator_error();tick(1000);assert(lows==previous);
    puts("PASS indicator: stuck-low OFF is reported without further ON commands");
}
static void unsafe_and_lifecycle(void){
    ready();schedule_error();tick(0);cb_safe=false;tick(10);snapshot("off",false,1);
    int previous=lows;cb_recording_indicator_error();tick(1000);assert(lows==previous);
    puts("PASS indicator: external power-safety fault cancels error output");
    fresh();mutex_failure=true;emergency_unlocked=true;
    assert(!cb_recording_indicator_init()&&!cb_safe&&pad==1&&lows==0);
    puts("PASS indicator: mutex allocation failure leaves boot output off");
    fresh();assert(cb_recording_indicator_init());task_failure=true;
    assert(!cb_recording_indicator_start()&&!cb_safe);cb_recording_indicator_error();snapshot("off",false,1);assert(lows==0);
    puts("PASS indicator: task creation failure cannot leave a pending animation");
    ready();schedule_error();exit_on_delay=true;
    if(!setjmp(tick_return))task_entry(NULL);
    assert(!held&&test_now==10);snapshot("error",false,0);
    puts("PASS indicator: worker releases its GPIO lock before every delay");
    ready();idle_mode=true;reject_during_idle_wait=true;exit_on_delay=true;
    if(!setjmp(tick_return))task_entry(NULL);
    assert(idle_wakes==1&&notifications==1&&test_now==10&&!held);snapshot("error",false,0);
    puts("PASS rejected light: notification interrupts the idle 1s wait, GPIO stays worker-owned and error never reports recording");
    ready();cb_record_active=true;cb_recording_indicator_begin();assert(cb_recording_indicator(true));
    unsigned before=notifications;cb_recording_indicator_error();assert(notifications==before);tick(10);snapshot("recording",true,0);
    puts("PASS rejected light: a busy capture keeps its steady sampling LED without an error request");
}
int main(void){timing();priority();gpio_faults();unsafe_and_lifecycle();return 0;}

atomic_bool cb_rec_pressed;
