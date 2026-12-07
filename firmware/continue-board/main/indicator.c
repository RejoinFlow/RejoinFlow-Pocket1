#include "app.h"
#include "power_idle.h"
#include "driver/gpio.h"
#include "freertos/task.h"

/* Every GPIO42 write and state transition has the same short mutex owner.
   No delay, I2C, error reporting, or allocation occurs while it is held. */
typedef enum { IND_OFF, IND_RECORDING, IND_ERROR, IND_NOTICE } indicator_mode_t;
static SemaphoreHandle_t indicator_lock;
static TaskHandle_t indicator_worker;
static atomic_int indicator_mode;
static uint32_t indicator_generation;
static bool error_pending,worker_ready;
static uint64_t error_started;
static int last_driven_level=1;

static bool drive_locked(bool on){
    bool preset=gpio_set_level(HT_GPIO_REC_LED_N,1)==ESP_OK;
    gpio_config_t config={.pin_bit_mask=UINT64_C(1)<<HT_GPIO_REC_LED_N,.mode=GPIO_MODE_INPUT_OUTPUT};
    bool configured=gpio_config(&config)==ESP_OK;
    int wanted=on?0:1;
    int applied_level=on&&preset&&configured&&cb_safe?0:1;
    bool applied=gpio_set_level(HT_GPIO_REC_LED_N,applied_level)==ESP_OK;
    bool ok=preset&&configured&&applied&&gpio_get_level(HT_GPIO_REC_LED_N)==wanted;
    if(ok)last_driven_level=wanted;
    return ok;
}
static bool off_locked(void){
    indicator_mode=IND_OFF;error_pending=false;
    bool ok=drive_locked(false);
    if(!ok){cb_safe=false;(void)drive_locked(false);}
    return ok;
}
static bool light_locked(void){
    if(!cb_safe){(void)off_locked();return false;}
    if(drive_locked(true))return true;
    cb_safe=false;(void)off_locked();return false;
}
bool cb_recording_indicator_init(void){
    /* Called at boot before any producer/worker task exists. */
    if(!indicator_lock)indicator_lock=xSemaphoreCreateMutex();
    if(!indicator_lock){
        gpio_set_level(HT_GPIO_REC_LED_N,1);cb_safe=false;return false;
    }
    xSemaphoreTake(indicator_lock,portMAX_DELAY);
    bool ok=off_locked();
    xSemaphoreGive(indicator_lock);return ok;
}
bool cb_recording_indicator(bool on){
    if(!indicator_lock){cb_safe=false;return false;}
    xSemaphoreTake(indicator_lock,portMAX_DELAY);
    bool ok;
    if(on){
        error_pending=false;
        if(cb_record_stop||!cb_safe){(void)off_locked();ok=false;}
        else{ok=light_locked();if(ok)indicator_mode=IND_RECORDING;}
    }else ok=off_locked();
    xSemaphoreGive(indicator_lock);return ok;
}
uint32_t cb_recording_indicator_begin(void){
    if(!indicator_lock){cb_safe=false;return 0;}
    xSemaphoreTake(indicator_lock,portMAX_DELAY);
    indicator_generation++;
    if(!indicator_generation)indicator_generation++;
    uint32_t token=indicator_generation;
    (void)off_locked();
    xSemaphoreGive(indicator_lock);return token;
}
static bool error_locked(uint32_t token){
    if(!cb_safe){(void)off_locked();return false;}
    if(worker_ready&&token==indicator_generation&&indicator_mode!=IND_RECORDING){
        /* Start only after the recording task has completed its cleanup and
           released record_active. A newer REC invalidates this token. */
        error_pending=true;return true;
    }
    return false;
}
void cb_recording_indicator_error_for(uint32_t token){
    if(!indicator_lock)return;
    xSemaphoreTake(indicator_lock,portMAX_DELAY);
    bool wake=error_locked(token);
    xSemaphoreGive(indicator_lock);
    if(wake&&indicator_worker)xTaskNotifyGive(indicator_worker);
}
void cb_recording_indicator_error(void){
    if(!indicator_lock)return;
    xSemaphoreTake(indicator_lock,portMAX_DELAY);
    bool wake=false;
    if(!cb_safe)(void)off_locked();
    else if(!cb_record_active)wake=error_locked(indicator_generation);
    xSemaphoreGive(indicator_lock);
    if(wake&&indicator_worker)xTaskNotifyGive(indicator_worker);
}
static void indicator_tick(void){
    xSemaphoreTake(indicator_lock,portMAX_DELAY);
    bool was_safe=cb_safe;
    if(!cb_safe){
        if(indicator_mode!=IND_OFF||error_pending)(void)off_locked();
    }else{
        uint64_t now=cb_now();
        if(error_pending&&!cb_record_active){
            error_pending=false;indicator_mode=IND_ERROR;error_started=now;
        }
        if(indicator_mode==IND_ERROR||indicator_mode==IND_NOTICE){
            if(cb_record_active)(void)off_locked();
            else{
                uint64_t phase=(now-error_started)/150;
                if(phase>=(indicator_mode==IND_NOTICE?2:6))(void)off_locked();
                else{
                    int level=(phase&1)?1:0;
                    if(level!=last_driven_level){
                        if(level==0)(void)light_locked();
                        else if(!drive_locked(false)){cb_safe=false;(void)off_locked();}
                    }
                }
            }
        }
    }
    bool report=was_safe&&!cb_safe;
    xSemaphoreGive(indicator_lock);
    if(report)cb_error("Recording indicator GPIO shutdown unverified; remove power");
}
static void indicator_task(void *unused){
    (void)unused;
    for(;;){indicator_tick();ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(indicator_mode==IND_OFF&&cb_pm_idle()?1000:10));}
}
bool cb_recording_indicator_start(void){
    if(!indicator_lock)return false;
    if(xTaskCreate(indicator_task,"cb_indicator",2048,NULL,6,&indicator_worker)!=pdPASS){
        (void)cb_recording_indicator(false);cb_safe=false;return false;
    }
    xSemaphoreTake(indicator_lock,portMAX_DELAY);worker_ready=true;xSemaphoreGive(indicator_lock);
    return true;
}
void cb_recording_indicator_snapshot(bool *active,int *level,const char **mode){
    static const char *names[]={"off","recording","error","review"};
    if(!indicator_lock){*active=false;*level=gpio_get_level(HT_GPIO_REC_LED_N);*mode="off";return;}
    xSemaphoreTake(indicator_lock,portMAX_DELAY);
    indicator_mode_t current=indicator_mode;
    *active=current==IND_RECORDING;*level=gpio_get_level(HT_GPIO_REC_LED_N);*mode=names[current];
    xSemaphoreGive(indicator_lock);
}
bool cb_recording_indicator_active(void){return indicator_mode==IND_RECORDING;}
int cb_recording_indicator_level(void){
    bool active;int level;const char *mode;
    cb_recording_indicator_snapshot(&active,&level,&mode);return level;
}

void cb_review_light(void){
 if(!indicator_lock)return;
 xSemaphoreTake(indicator_lock,portMAX_DELAY);
 bool wake=worker_ready&&cb_safe&&!cb_record_active&&!cb_rec_pressed&&indicator_mode==IND_OFF;
 if(wake){error_pending=false;indicator_mode=IND_NOTICE;error_started=cb_now();}
 xSemaphoreGive(indicator_lock);
 if(wake&&indicator_worker)xTaskNotifyGive(indicator_worker);
}
