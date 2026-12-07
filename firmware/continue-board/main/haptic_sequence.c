/* DRV2605L: the only actuation command is one finite internal-trigger ROM
 * effect. Even loss of the host immediately after GO does not sustain drive. */
#include "peripherals.h"
#include "hardware_diagnostics.h"
#include "power_control.h"
#include "power_idle.h"
#include "freertos/task.h"
#include <string.h>

enum { ADDRESS=0x5a, STATUS=0x00, MODE=0x01, RTP=0x02, LIBRARY=0x03,
       SEQUENCE=0x04, GO=0x0c, TIME_OFFSETS=0x0d, CLAMP=0x17,
       FEEDBACK=0x1a, CONTROL1=0x1b, CONTROL3=0x1d, CONTROL5=0x1f, PERIOD=0x20, STANDBY=0x40 };
enum { UNPROBED, READY, UNAVAILABLE, FAULT };
enum { EVENT_MAX_AGE_MS=150, GAP_MAX_LATE_MS=50, HOST_CUTOFF_MS=60, STOP_BUDGET_MS=100 };
/* TI SLOS854D §8.6.26: digital open-loop period is the register value × 98.46 µs. */
#ifdef CB_BOARD_V3_NON_TOUCH
enum { LRA_OPEN_LOOP_PERIOD=0x2a }; /* V3 non-touch: 0825, nominal 240 Hz. */
#else
enum { LRA_OPEN_LOOP_PERIOD=0x3a }; /* Earlier boards: 1040, nominal 175 Hz. */
#endif
typedef enum { NONE, REVIEW, START, FINISH, FAILURE, DIAGNOSTIC,
#ifndef CB_BOARD_V3_NON_TOUCH
               CONTINUOUS_START, CONTINUOUS_FINISH,
#endif
} cue_t;
typedef struct { unsigned id; cue_t cue; uint64_t issued, deadline; } request_t;
static request_t current;
static uint64_t motion_quiet_until;
static SemaphoreHandle_t request_lock;
static TaskHandle_t worker;
static atomic_uint generation, last_pulse_at, last_pulse_ms, last_stop_ms;
static atomic_uint go_attempts, rom_completions;
static atomic_int state;
static atomic_bool sampling, stop_verified;
static bool finish_pending;
#ifndef CB_BOARD_V3_NON_TOUCH
static bool continuous, finish_continuous;
#endif

static unsigned diagnostic_id;
static cb_diag_result_t diagnostic_result;
static bool diagnostic_running;

static bool read8(uint8_t reg,uint8_t *value){return cb_aux_read(ADDRESS,reg,value,1);}
static bool write8(uint8_t reg,uint8_t value){return cb_aux_write(ADDRESS,reg,&value,1);}
static bool checked(uint8_t reg,uint8_t value){
    uint8_t got;
    return write8(reg,value)&&read8(reg,&got)&&got==value;
}
static bool checked_block(uint8_t reg,const uint8_t *values,size_t count){
    uint8_t got[8];
    return count<=sizeof(got)&&cb_aux_write(ADDRESS,reg,values,count)&&
           cb_aux_read(ADDRESS,reg,got,count)&&!memcmp(got,values,count);
}
static bool standby(void){
    /* Standby first: an inherited RTP=0 could be full reverse drive. Do
     * not touch RTP until standby is demonstrated. Never retry GO=1. */
    uint8_t mode,go,rtp;
    for(unsigned attempt=0;attempt<2;attempt++){
        if(!read8(MODE,&mode)||(mode&0xc7)!=STANDBY){
            (void)write8(MODE,STANDBY);
            if(!read8(MODE,&mode)||(mode&0xc7)!=STANDBY)continue;
        }
        if(!read8(GO,&go)||(go&1))(void)write8(GO,0);
        if(!read8(RTP,&rtp)||rtp)(void)write8(RTP,0);
        if(read8(MODE,&mode)&&(mode&0xc7)==STANDBY&&read8(GO,&go)&&
           !(go&1)&&read8(RTP,&rtp)&&rtp==0)return true;
    }
    return false;
}
static bool arm_click(void){
    /* TI SLOS854D 8.3.3, 8.5.8.2.5, tables 7/8/38. Digital open loop
     * also applies to pre-stored waveforms. Slot 2 is the terminator; clear
     * all trailing slots and timing offsets so old effects cannot leak in. */
    static const uint8_t sequence[8]={1,0,0,0,0,0,0,0};
    static const uint8_t offsets[4]={0,0,0,0};
    uint8_t mode,go,rtp,feedback,control1,control5;
    return read8(MODE,&mode)&&(mode&0xc7)==STANDBY&&read8(GO,&go)&&!(go&1)&&
           read8(RTP,&rtp)&&rtp==0&&read8(FEEDBACK,&feedback)&&read8(CONTROL1,&control1)&&read8(CONTROL5,&control5)&&
           checked(CLAMP,0x5b)&&checked(FEEDBACK,feedback|0x80)&&
           checked(CONTROL1,(control1&0x40)|0x18)&&checked(CONTROL3,0x09)&&checked(PERIOD,LRA_OPEN_LOOP_PERIOD)&&
           checked(CONTROL5,control5&~0x10)&& /* TI default 5 ms memory playback interval */
           checked(LIBRARY,6)&&checked_block(TIME_OFFSETS,offsets,sizeof(offsets))&&
           checked_block(SEQUENCE,sequence,sizeof(sequence))&&checked(MODE,0)&&
           read8(GO,&go)&&!(go&1);
}
static bool active(unsigned id){
    return generation==id&&state==READY&&cb_safe&&!cb_power_shutting_down();
}
static bool pulse(unsigned id,uint64_t latest_start,uint64_t *stopped_at,bool *played){
    while(active(id)&&cb_now()<=latest_start){
        if(cb_aux_take()){
            uint8_t status;
            if(!read8(STATUS,&status)||(status>>5)!=7){
                state=UNAVAILABLE;stop_verified=false;cb_aux_give();return false;
            }
            bool safe=!(status&0x0b)&&arm_click(),attempted=false;uint64_t started=0;
            /* Linearize the one triggering write with capture/release transitions.
             * Neither the configuration nor polling holds the request lock. */
            xSemaphoreTake(request_lock,portMAX_DELAY);
            bool test_blocked=current.cue==DIAGNOSTIC&&(cb_record_active||cb_rec_pressed||
                cb_reconfiguring||cb_pm_standby_pending());
            if(safe&&!test_blocked&&active(id)&&cb_now()<=latest_start){
                started=cb_now();last_pulse_at=(unsigned)started;stop_verified=false;
                attempted=true;
                atomic_fetch_add(&go_attempts,1);
                safe=write8(GO,1); /* An ambiguous ACK may mean playback began. */
            }
            xSemaphoreGive(request_lock);
            bool observed_playing=false;
            while(attempted&&safe&&active(id)&&cb_now()-started<HOST_CUTOFF_MS){
                uint8_t go;
                if(!read8(GO,&go)){safe=false;break;}
                if(!(go&1)){if(observed_playing)atomic_fetch_add(&rom_completions,1);break;}
                observed_playing=true;
                vTaskDelay(pdMS_TO_TICKS(2));
            }
            bool stopped=standby();stop_verified=stopped;
            if(played)*played=observed_playing&&stopped;
            *stopped_at=cb_now();
            if(attempted){
                unsigned elapsed=(unsigned)(*stopped_at-started);
                last_stop_ms=elapsed;last_pulse_ms=elapsed;
                if(elapsed>STOP_BUDGET_MS)safe=false;
            }
            if(!stopped||!safe){
                state=FAULT;
                cb_error("Haptic click or verified stop failed; further cues disabled");
            }
            cb_aux_give();
            return attempted&&active(id);
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    return false;
}
static bool play(request_t request){
    static const struct {unsigned count,gap1,gap2;} patterns[]={
        [REVIEW]={1,0,0},[DIAGNOSTIC]={1,0,0},[FAILURE]={3,100,100},
#ifdef CB_BOARD_V3_NON_TOUCH
        [START]={1,0,0},[FINISH]={1,0,0},
#else
        [START]={2,80,0},[FINISH]={2,200,0},[CONTINUOUS_START]={3,80,260},[CONTINUOUS_FINISH]={1,0,0},
#endif
    };
    uint64_t limit=request.issued+EVENT_MAX_AGE_MS;
    if(request.cue==DIAGNOSTIC&&request.deadline<=limit)limit=request.deadline-1;
    for(unsigned i=0;i<patterns[request.cue].count;i++){
        uint64_t stopped_at;
        bool played=false;
        bool finished=pulse(request.id,limit,&stopped_at,request.cue==DIAGNOSTIC?&played:NULL);
        if(request.cue==DIAGNOSTIC)return finished&&played;
        if(!finished)break;
        if(i+1<patterns[request.cue].count){
            uint64_t due=stopped_at+(i==0?patterns[request.cue].gap1:patterns[request.cue].gap2);
            limit=due+GAP_MAX_LATE_MS;
            while(active(request.id)&&cb_now()<due)vTaskDelay(pdMS_TO_TICKS(2));
        }
    }
    return false;
}
static void publish_locked(cue_t cue){
    if(current.cue==DIAGNOSTIC&&!diagnostic_running)diagnostic_result=CB_DIAG_BUSY;
    current=(request_t){.id=atomic_fetch_add(&generation,1)+1,.cue=cue,.issued=cb_now()};
    if(cue!=NONE)motion_quiet_until=current.issued+750;
    if(cue!=NONE&&worker)xTaskNotifyGive(worker);
}
static void handle_notification(void){
    xSemaphoreTake(request_lock,portMAX_DELAY);
    request_t request=current;
    if(request.cue==DIAGNOSTIC)diagnostic_running=true;
    xSemaphoreGive(request_lock);
    if(request.cue==NONE)return;
    cb_pm_work_begin();bool tested=play(request);cb_pm_work_end();
    xSemaphoreTake(request_lock,portMAX_DELAY);
    if(request.cue==DIAGNOSTIC){
        diagnostic_running=false;
        diagnostic_result=tested?CB_DIAG_APPLIED:generation!=request.id?CB_DIAG_BUSY:
            state==UNAVAILABLE?CB_DIAG_UNAVAILABLE:CB_DIAG_DRIVER_ERROR;
    }
    const uint64_t settled=cb_now()+250;
    if(motion_quiet_until<settled)motion_quiet_until=settled;
    if(current.id==request.id)current.cue=NONE;
    xSemaphoreGive(request_lock);
}
static void task(void *unused){
    (void)unused;
    for(;;){ulTaskNotifyTake(pdTRUE,portMAX_DELAY);handle_notification();}
}
bool cb_haptic_start(void){
    int result=UNAVAILABLE;
    for(unsigned i=0;i<3;i++){
        if(cb_aux_take()){
            uint8_t status;
            if(read8(STATUS,&status)&&(status>>5)==7){
                bool stopped=standby();
                stop_verified=stopped;
                result=stopped&&!(status&0x0b)?READY:FAULT;
            }
            cb_aux_give();
        }
        if(result!=UNAVAILABLE)break;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    state=result;
    if(result!=READY)return true; /* Recording does not require an actuator. */
    request_lock=xSemaphoreCreateMutex();
    if(request_lock&&xTaskCreate(task,"cb_haptic",3072,NULL,6,&worker)==pdPASS)return true;
    state=FAULT;return false;
}
bool cb_haptic_sampling(void){return sampling;}
bool cb_haptic_motion_blocked(void){
    if(!request_lock)return false;
    if(xSemaphoreTake(request_lock,0)!=pdTRUE)return true;
    bool blocked=current.cue!=NONE||cb_now()<motion_quiet_until;
    xSemaphoreGive(request_lock);
    return blocked;
}
void cb_haptic_recording(bool on){
    if(!request_lock){sampling=on;return;}
    xSemaphoreTake(request_lock,portMAX_DELAY);
    if(sampling!=on){
        sampling=on;finish_pending=!on;
        cue_t start=START;
#ifndef CB_BOARD_V3_NON_TOUCH
        finish_continuous=continuous;
        if(continuous)start=CONTINUOUS_START;
#endif
        publish_locked(on?start:NONE);
    }
    xSemaphoreGive(request_lock);
}
void cb_haptic_continuous(bool enabled){
#ifdef CB_BOARD_V3_NON_TOUCH
    (void)enabled;
#else
    if(!request_lock)return;
    xSemaphoreTake(request_lock,portMAX_DELAY);
    if(enabled&&!continuous&&sampling)publish_locked(CONTINUOUS_START);
    continuous=enabled;
    xSemaphoreGive(request_lock);
#endif
}
void cb_haptic_finished(bool fault){
#ifdef CB_BOARD_V3_NON_TOUCH
    (void)fault;
    const cue_t finish=FINISH;
#endif
    if(!request_lock)return;
    xSemaphoreTake(request_lock,portMAX_DELAY);
    if(finish_pending&&!sampling){
        finish_pending=false;
#ifndef CB_BOARD_V3_NON_TOUCH
        const cue_t finish=fault?FAILURE:finish_continuous?CONTINUOUS_FINISH:FINISH;
#endif
        publish_locked(finish);
    }
    xSemaphoreGive(request_lock);
}
void cb_haptic_rejected(void){
    if(!request_lock)return;
    xSemaphoreTake(request_lock,portMAX_DELAY);
    /* A rejected request did not open the microphone. Never replace a real
     * capture, pending start/finish, or another still-current feedback cue. */
    if(state==READY&&!sampling&&!finish_pending&&current.cue==NONE&&!cb_record_active&&!cb_rec_pressed)
        publish_locked(FAILURE);
    xSemaphoreGive(request_lock);
}
void cb_review_haptic(void){
    if(!request_lock)return;
    xSemaphoreTake(request_lock,portMAX_DELAY);
    if(!sampling&&!finish_pending&&current.cue==NONE&&!cb_record_active&&!cb_rec_pressed)
        publish_locked(REVIEW);
    xSemaphoreGive(request_lock);
}
cb_diag_result_t cb_haptic_test_start(unsigned *id,uint64_t deadline){
    if(!worker||state!=READY)return CB_DIAG_UNAVAILABLE;
    xSemaphoreTake(request_lock,portMAX_DELAY);
    bool ready=cb_now()<deadline&&!sampling&&!finish_pending&&!diagnostic_running&&current.cue==NONE&&
        cb_safe&&!cb_record_active&&!cb_rec_pressed&&!cb_reconfiguring&&!cb_power_shutting_down();
    if(ready){
        publish_locked(DIAGNOSTIC);
        current.deadline=deadline;
        diagnostic_result=CB_DIAG_WAITING;
        *id=diagnostic_id=current.id;
    }
    xSemaphoreGive(request_lock);
    return ready?CB_DIAG_WAITING:CB_DIAG_BUSY;
}
cb_diag_result_t cb_haptic_test_poll(unsigned id){
    xSemaphoreTake(request_lock,portMAX_DELAY);
    cb_diag_result_t result=id==diagnostic_id?diagnostic_result:CB_DIAG_BUSY;
    xSemaphoreGive(request_lock);
    return result;
}
void cb_haptic_status(cJSON *out){
    static const char *const names[]={"unprobed","ready","unavailable","fault"};
    int actual=state;
    cJSON_AddStringToObject(out,"hapticState",names[actual]);
    cJSON_AddBoolToObject(out,"hapticFeedbackEnabled",actual==READY);
    cJSON_AddBoolToObject(out,"hapticStopVerified",stop_verified);
    cJSON_AddNumberToObject(out,"hapticGoAttempts",go_attempts);
    cJSON_AddNumberToObject(out,"hapticRomCompletions",rom_completions);
    cJSON_AddNumberToObject(out,"hapticLastPulseMs",last_pulse_ms);
    cJSON_AddNumberToObject(out,"hapticLastPulseAtMs",last_pulse_at);
    cJSON_AddNumberToObject(out,"hapticStopMs",last_stop_ms);
}
