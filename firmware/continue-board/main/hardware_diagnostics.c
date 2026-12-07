#include "hardware_diagnostics.h"

#ifdef CB_BOARD_V3_NON_TOUCH
#include "hardware_diagnostics.generated.h"
#include "imu.h"
#include "media.h"
#include "peripherals.h"
#include "power_control.h"
#include "power_idle.h"
#include "ambient_led.h"
#include "ambient_led_pattern.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

typedef enum { ACTION_IDLE, ACTION_LIGHT, ACTION_HAPTIC, ACTION_PARTIAL, ACTION_FULL } action_t;
typedef struct {
    action_t action;
    uint64_t deadline;
    char id[CB_ID];
    cb_diag_light_t light;
} command_t;
typedef struct { char id[CB_ID]; uint64_t until; } seen_t;

static TaskHandle_t worker;
static command_t current;
static seen_t seen[16];
static char receipt_id[CB_ID];
static cb_diag_result_t receipt, panel_result;
enum { CB_DIAG_DEFAULT_COLOR = 0x00ff00 };
static cb_diag_light_t light={.color=CB_DIAG_DEFAULT_COLOR,.brightness=100};
static cb_diag_storage_t storage={"not_checked","not_initialized",-1,-1};
static atomic_uint refresh_state, refresh_deadline;

static bool hardware_available(void){
    return cb_safe&&!cb_record_active&&!cb_rec_pressed&&!cb_audio_unsaved&&
        !cb_reconfiguring&&!cb_pm_standby_pending()&&!cb_pm_standby()&&!cb_power_shutting_down();
}
static bool operation_ready_locked(bool requires_idle_display){
    return worker&&hardware_available()&&(!requires_idle_display||!cb_display_busy)&&current.action==ACTION_IDLE;
}
static bool ready_locked(void){return operation_ready_locked(true);}
static const char *error_code(cb_diag_result_t result){
    switch(result){
    case CB_DIAG_BUSY: return CB_HARDWARE_DIAGNOSTICS_ERROR_BUSY;
    case CB_DIAG_UNAVAILABLE: return CB_HARDWARE_DIAGNOSTICS_ERROR_UNAVAILABLE;
    case CB_DIAG_FULL_REQUIRED: return CB_HARDWARE_DIAGNOSTICS_ERROR_FULL_REFRESH_REQUIRED;
    default: return CB_HARDWARE_DIAGNOSTICS_ERROR_DRIVER_ERROR;
    }
}
static void finish_locked(const char *id,cb_diag_result_t result){
    panel_result=result;
    if(id&&*id){strcpy(receipt_id,id);receipt=result;}
    cb_panel_diagnostics_changed_locked();
}
static bool hex(const char *s,unsigned n,uint32_t *rgb){
    if(!s||strlen(s)!=n)return false;
    uint32_t out=0;
    for(unsigned i=0;i<n;i++){
        char c=s[i];
        if(c>='0'&&c<='9')out=(out<<4)|(unsigned)(c-'0');
        else if(c>='a'&&c<='f')out=(out<<4)|(unsigned)(c-'a'+10);
        else return false;
    }
    if(rgb)*rgb=out;
    return true;
}
static bool number(const cJSON *j,unsigned min,unsigned max,unsigned *out){
    if(!cJSON_IsNumber(j)||!(j->valuedouble>=min&&j->valuedouble<=max)||j->valuedouble!=j->valueint)return false;
    *out=(unsigned)j->valueint;return true;
}
static bool parse_light(const cJSON *j,cb_diag_light_t *out){
    const cJSON *enabled=cJSON_GetObjectItemCaseSensitive(j,"enabled");
    const char *color=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"color"));
    if(!cJSON_IsBool(enabled)||!color||*color!='#'||!hex(color+1,6,&out->color)||
       !number(cJSON_GetObjectItemCaseSensitive(j,"brightness"),0,100,&out->brightness))return false;
    out->enabled=cJSON_IsTrue(enabled);
    return true;
}
void cb_diagnostics_receive(const cJSON *j,uint64_t sent_at){
    const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"operationId"));
    const char *boot=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"bootId"));
    const char *action=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"action"));
    const cJSON *desired=cJSON_GetObjectItemCaseSensitive(j,"light");
    unsigned version,ttl;
    if(!cb_id_valid(id)||!boot||strcmp(boot,cb_boot_id)||!action||
       !number(cJSON_GetObjectItemCaseSensitive(j,"version"),CB_HARDWARE_DIAGNOSTICS_VERSION,CB_HARDWARE_DIAGNOSTICS_VERSION,&version)||
       !number(cJSON_GetObjectItemCaseSensitive(j,"expiresInMs"),1,CB_HARDWARE_DIAGNOSTICS_COMMAND_TTL_MS,&ttl))return;
    uint64_t now=cb_now();
    if(sent_at>now||now-sent_at>=ttl)return;
    command_t next={.deadline=sent_at+ttl};
    if(!strcmp(action,CB_HARDWARE_DIAGNOSTICS_ACTION_SET_LIGHT)){
        next.action=ACTION_LIGHT;
        if(!cJSON_IsObject(desired)||!parse_light(desired,&next.light))return;
    }else if(desired)return;
    else if(!strcmp(action,CB_HARDWARE_DIAGNOSTICS_ACTION_HAPTIC_TEST))next.action=ACTION_HAPTIC;
    else if(!strcmp(action,CB_HARDWARE_DIAGNOSTICS_ACTION_REFRESH_PARTIAL))next.action=ACTION_PARTIAL;
    else if(!strcmp(action,CB_HARDWARE_DIAGNOSTICS_ACTION_REFRESH_FULL))next.action=ACTION_FULL;
    else return;

    xSemaphoreTake(cb_lock,portMAX_DELAY);
    /* A newer command may arrive after the previous delivery deadline while
       its waveform is still draining. Leave it eligible for the server retry. */
    if(current.id[0]){xSemaphoreGive(cb_lock);return;}
    seen_t *place=NULL;
    for(unsigned i=0;i<sizeof(seen)/sizeof(*seen);i++){
        if(!strcmp(seen[i].id,id)){xSemaphoreGive(cb_lock);return;}
        if(!place&&seen[i].until<=now)place=&seen[i];
    }
    if(place){
        strcpy(place->id,id);place->until=now+CB_HARDWARE_DIAGNOSTICS_COMMAND_TTL_MS;
        if(ready_locked()){strcpy(next.id,id);current=next;panel_result=CB_DIAG_WAITING;xTaskNotifyGive(worker);}
        else finish_locked(id,CB_DIAG_BUSY);
    }
    xSemaphoreGive(cb_lock);
}
void cb_diagnostics_action_locked(cb_diag_row_t row){
    if(row==CB_DIAG_IMU||row>=CB_DIAG_ROWS)return;
    /* Local RGB tests use the separate RMT worker and can complete while
       the display is acknowledging the selected diagnostics row. */
    if(!operation_ready_locked(row>CB_DIAG_BRIGHTNESS)){panel_result=CB_DIAG_BUSY;return;}
    command_t next={.deadline=cb_now()+CB_HARDWARE_DIAGNOSTICS_COMMAND_TTL_MS,.light=light};
    next.light.enabled=cb_ambient_diagnostics_active();
    switch(row){
    case CB_DIAG_LIGHT:
        next.action=ACTION_LIGHT;next.light.enabled=!next.light.enabled;
        if(next.light.enabled){
            if(!next.light.color)next.light.color=CB_DIAG_DEFAULT_COLOR;
            if(!next.light.brightness)next.light.brightness=100;
        }
        break;
    case CB_DIAG_COLOR:{
        static const uint32_t colors[]={0xff0000,0x00ff00,0x0000ff,0xffffff};
        unsigned i=0;
        while(i<sizeof(colors)/sizeof(*colors)&&colors[i]!=light.color)i++;
        next.action=ACTION_LIGHT;next.light.color=colors[(i+1)%(sizeof(colors)/sizeof(*colors))];break;
    }
    case CB_DIAG_BRIGHTNESS:
        next.action=ACTION_LIGHT;next.light.brightness=light.brightness>=100?25:(light.brightness/25+1)*25;break;
    case CB_DIAG_HAPTIC: next.action=ACTION_HAPTIC;break;
    case CB_DIAG_PARTIAL: next.action=ACTION_PARTIAL;break;
    case CB_DIAG_FULL: next.action=ACTION_FULL;break;
    default: return;
    }
    current=next;panel_result=CB_DIAG_WAITING;xTaskNotifyGive(worker);
}
void cb_diagnostics_view_locked(cb_diag_storage_t *out,cb_diag_light_t *led,cb_diag_result_t *result){
    *out=storage;*led=light;*result=panel_result;
    led->enabled=cb_ambient_diagnostics_active();
}
void cb_diagnostics_report(cJSON *parent){
    cb_diag_storage_t volumes;cb_diag_light_t led;cb_diag_result_t state;
    char id[CB_ID];bool ready;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    cb_diagnostics_view_locked(&volumes,&led,&state);
    ready=ready_locked();state=receipt;strcpy(id,receipt_id);
    xSemaphoreGive(cb_lock);

    cJSON *j=cJSON_AddObjectToObject(parent,"hardwareDiagnostics");
    cJSON_AddNumberToObject(j,"version",CB_HARDWARE_DIAGNOSTICS_VERSION);
    cJSON_AddBoolToObject(j,"ready",ready);
    cb_imu_diagnostics_status(j);
    cJSON *card=cJSON_AddObjectToObject(j,"storage");
    cJSON_AddStringToObject(card,"tfState",volumes.tf_state);
    cJSON_AddStringToObject(card,"internalState",volumes.internal_state);
    if(volumes.tf_free>=0)cJSON_AddNumberToObject(card,"tfFreeBytes",(double)volumes.tf_free);else cJSON_AddNullToObject(card,"tfFreeBytes");
    if(volumes.internal_free>=0)cJSON_AddNumberToObject(card,"internalFreeBytes",(double)volumes.internal_free);else cJSON_AddNullToObject(card,"internalFreeBytes");
    char color[8];snprintf(color,sizeof(color),"#%06lx",(unsigned long)led.color);
    cJSON *output=cJSON_AddObjectToObject(j,"light");
    cJSON_AddBoolToObject(output,"enabled",led.enabled);
    cJSON_AddStringToObject(output,"color",color);
    cJSON_AddNumberToObject(output,"brightness",led.brightness);
    if(id[0]){
        cJSON *r=cJSON_AddObjectToObject(j,"receipt");
        cJSON_AddStringToObject(r,"operationId",id);
        cJSON_AddStringToObject(r,"state",state==CB_DIAG_APPLIED?"applied":"failed");
        if(state!=CB_DIAG_APPLIED)cJSON_AddStringToObject(r,"error",error_code(state));
    }
}
void cb_diagnostics_interrupt_light(void){
    cb_ambient_interrupt_diagnostics();
}
static cb_diag_result_t change_light(cb_diag_light_t next,uint32_t deadline){
    uint32_t actual=next.enabled?cb_ambient_diagnostic_rgb(next.color,next.brightness):0;
    if(!cb_ambient_apply_diagnostics(actual,deadline))return CB_DIAG_DRIVER_ERROR;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    light=next;light.enabled=actual!=0;
    xSemaphoreGive(cb_lock);
    return CB_DIAG_APPLIED;
}
static void sample_storage(void){
    if(!hardware_available()||xSemaphoreTake(cb_fs_lock,0)!=pdTRUE)return;
    cb_diag_storage_t next;
    cb_media_diagnostics_locked(&next);
    xSemaphoreGive(cb_fs_lock);
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(next.tf_state!=storage.tf_state||next.internal_state!=storage.internal_state||
       next.tf_free!=storage.tf_free||next.internal_free!=storage.internal_free){
        storage=next;cb_panel_diagnostics_changed_locked();
    }
    xSemaphoreGive(cb_lock);
}
enum { REFRESH_PARTIAL_PENDING=CB_DIAG_FULL_REQUIRED+1, REFRESH_FULL_PENDING, REFRESH_RUNNING };
bool cb_diagnostics_display_pending(void){
    unsigned state=atomic_load(&refresh_state);
    return state==REFRESH_PARTIAL_PENDING||state==REFRESH_FULL_PENDING;
}
bool cb_diagnostics_display_take(bool *full){
    unsigned state=atomic_load(&refresh_state);
    if((int32_t)(atomic_load(&refresh_deadline)-(uint32_t)cb_now())<=0||
       (state!=REFRESH_PARTIAL_PENDING&&state!=REFRESH_FULL_PENDING)||
       !atomic_compare_exchange_strong(&refresh_state,&state,REFRESH_RUNNING))return false;
    *full=state==REFRESH_FULL_PENDING;
    return true;
}
void cb_diagnostics_display_complete(cb_diag_result_t result){
    atomic_store(&refresh_state,result);
    xTaskNotifyGive(worker);
}
static cb_diag_result_t refresh_screen(command_t command){
    atomic_store(&refresh_deadline,(uint32_t)command.deadline);
    atomic_store(&refresh_state,command.action==ACTION_FULL?REFRESH_FULL_PENDING:REFRESH_PARTIAL_PENDING);
    if(command.action==ACTION_FULL){cb_pm_activity();cb_display_activity();}
    for(;;){
        unsigned state=atomic_load(&refresh_state);
        if(state<REFRESH_PARTIAL_PENDING){atomic_store(&refresh_state,CB_DIAG_NONE);return (cb_diag_result_t)state;}
        if(state!=REFRESH_RUNNING&&(cb_now()>=command.deadline||!hardware_available())&&
           atomic_compare_exchange_strong(&refresh_state,&state,CB_DIAG_NONE))
            return CB_DIAG_BUSY;
        (void)ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(40));
    }
}
static cb_diag_result_t haptic_test(uint64_t deadline){
    unsigned id;
    cb_diag_result_t result=cb_haptic_test_start(&id,deadline);
    if(result!=CB_DIAG_WAITING)return result;
    do{
        vTaskDelay(pdMS_TO_TICKS(20));
        result=cb_haptic_test_poll(id);
    }while(result==CB_DIAG_WAITING);
    return result;
}
static void task(void *unused){
    (void)unused;uint64_t sample_at=0;
    for(;;){
        (void)ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(1000));
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        command_t work=current;
        xSemaphoreGive(cb_lock);
        if(work.action!=ACTION_IDLE){
            cb_diag_result_t result=CB_DIAG_BUSY;
            if(cb_now()<work.deadline&&hardware_available()){
                switch(work.action){
                case ACTION_LIGHT: result=change_light(work.light,(uint32_t)work.deadline);break;
                case ACTION_HAPTIC: result=haptic_test(work.deadline);break;
                default: result=refresh_screen(work);break;
                }
            }
            xSemaphoreTake(cb_lock,portMAX_DELAY);
            current=(command_t){0};
            finish_locked(work.id,result);
            xSemaphoreGive(cb_lock);
        }
        if(cb_now()>=sample_at){sample_storage();sample_at=cb_now()+15000;}
    }
}
bool cb_diagnostics_start(void){
    return xTaskCreate(task,"cb_diagnostics",3072,NULL,4,&worker)==pdPASS;
}
#else
/* The shared panel can display unavailability without starting hardware
   diagnostics or advertising that capability to the receiver. */
bool cb_diagnostics_start(void){return false;}
void cb_diagnostics_interrupt_light(void){}
void cb_diagnostics_report(cJSON *out){(void)out;}
void cb_diagnostics_receive(const cJSON *command,uint64_t sent_at){(void)command;(void)sent_at;}
void cb_diagnostics_action_locked(cb_diag_row_t row){(void)row;}
void cb_diagnostics_view_locked(cb_diag_storage_t *storage,cb_diag_light_t *light,cb_diag_result_t *result){
    *storage=(cb_diag_storage_t){"not_checked","not_checked",-1,-1};
    *light=(cb_diag_light_t){0};
    *result=CB_DIAG_UNAVAILABLE;
}
bool cb_diagnostics_display_pending(void){return false;}
bool cb_diagnostics_display_take(bool *full){(void)full;return false;}
void cb_diagnostics_display_complete(cb_diag_result_t result){(void)result;}
#endif
