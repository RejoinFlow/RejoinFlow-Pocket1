#include "app.h"
#include "power_control.h"
#include "power_key_gesture.h"
#include "ambient_led.h"
#include "power_idle.h"
#ifdef CB_KEYBOARD_WRITING
#include "device_writing.h"
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
#include "books.h"
#include "media.h"
#endif
#include "freertos/task.h"
#include <string.h>

/* X-Powers AXP2101 SWcharge v1.0, register tables 0x41 and 0x49:
 * bit 0 = positive edge (release), bit 1 = negative edge (press),
 * bit 2 = long press, bit 3 = short press. IRQ latches have no ordering.
 * https://files.waveshare.com/wiki/common/X-power-AXP2101_SWcharge_V1.0.pdf
 * Do not change the independent emergency cutoff at 0x22/0x27. */
typedef enum { POWER_IDLE, POWER_WAIT_RELEASE, POWER_SAVING, POWER_OFF, POWER_FAILED } power_state_t;
atomic_bool cb_shutdown_requested;
static bool key_ready,worker_ready,key_known,key_pressed,long_consumed,wait_record;
static power_state_t power_state;
enum { POWER_RELEASE_TIMEOUT_MS = 8000 };
static uint64_t release_wait_started_at,off_requested_at;
static bool hardware_owned,storage_owned;
#ifdef CB_BOARD_V3_NON_TOUCH
static bool shutdown_frame_attempted;
#endif

bool cb_power_shutting_down(void){return cb_shutdown_requested;}

bool cb_power_key_init(void){
    /* Startup only, before workers. Never interpret stale boot latches as input. */
    key_ready=false;key_known=false;key_pressed=false;long_consumed=false;
    uint8_t enabled=0,verified=0,latched=0;
    if(!cb_read(0x34,0x41,&enabled,1)||
       !cb_write(0x34,0x41,enabled|KEY_MASK)||
       !cb_read(0x34,0x41,&verified,1)||verified!=(uint8_t)(enabled|KEY_MASK)||
       !cb_read(0x34,0x49,&latched,1))return false;
    if((latched&KEY_MASK)&&!cb_write(0x34,0x49,latched&KEY_MASK))return false;
    key_ready=true;return true;
}
void cb_power_snapshot(const char **state,bool *released){
    static const char *names[]={"idle","waiting_release","saving","powering_off","failed"};
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    *state=names[power_state];*released=key_known&&!key_pressed;
    xSemaphoreGive(cb_lock);
}
bool cb_power_irq(uint8_t bits){
    bits&=KEY_MASK;if(!key_ready||!bits)return false;
    bool report=false,short_press=false;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool was_pressed=key_known&&key_pressed;
    bool both=(bits&(KEY_PRESS|KEY_RELEASE))==(KEY_PRESS|KEY_RELEASE);
    /* Both edges do not prove the current level. A PMIC-confirmed short
       with a new press latch can still follow a previously consumed long. */
#ifdef CB_BOARD_V3_NON_TOUCH
    if((bits&KEY_PRESS)&&!(bits&KEY_LONG)&&!cb_shutdown_requested)long_consumed=false;
#endif
    if(both){
        /* Could be release->press or press->release. Wait for a later edge. */
        key_known=false;
    }else if(bits&KEY_PRESS){
        key_known=true;key_pressed=true;
        if(!cb_shutdown_requested)long_consumed=false;
    }else if(bits&KEY_RELEASE){
        key_known=true;key_pressed=false;
    }
    if(bits&KEY_LONG){
        long_consumed=true;
        /* A boot-held PWRON without a fresh press is not a shutdown request.
         * Long+release can be accepted only if the previous sample proved press.
         * Both edge latches can never establish release ordering. */
        bool press_proven=was_pressed||(!both&&(bits&KEY_PRESS));
        if(!cb_shutdown_requested&&press_proven){
            if(!worker_ready||cb_reconfiguring){power_state=POWER_FAILED;report=true;}
            else{
#ifdef CB_BOARD_V3_NON_TOUCH
                shutdown_frame_attempted=false;
#endif
                release_wait_started_at=cb_now();
                cb_shutdown_requested=true;wait_record=cb_record_active;
                cb_record_stop=true;
                power_state=key_known&&!key_pressed?POWER_SAVING:POWER_WAIT_RELEASE;
            }
        }
    }
    if(cb_shutdown_requested){
        if(power_state!=POWER_OFF)power_state=key_known&&!key_pressed?POWER_SAVING:POWER_WAIT_RELEASE;
    }else if((bits&KEY_SHORT)&&!(bits&KEY_LONG)&&!long_consumed)short_press=true;
    xSemaphoreGive(cb_lock);
    if(report)cb_error("Shutdown unavailable during configuration or without power worker; release Power and retry");
    return short_press;
}
#ifdef CB_BOARD_V3_NON_TOUCH
cb_power_key_sample_t cb_power_key_sample(uint8_t *uncertain){
    cb_power_key_sample_t result={0};
    uint8_t irq=0;
    if(!cb_read(0x34,0x49,&irq,1))return result;
    result.sampled=true;
    result.observed=irq&KEY_MASK;
    /* A timeout can occur after the PMIC applied W1C. Complete the owned
       sample once when readback proves it cleared. Keep disjoint new bits
       separate when the read proves their order. */
    if(*uncertain&&!(*uncertain&result.observed)){
        result.prior=*uncertain;
        *uncertain=0;
    }
    result.cleared=!result.observed||cb_write(0x34,0x49,result.observed);
    if(!result.cleared)*uncertain|=result.observed;
    else {
        result.current=*uncertain|result.observed;
        *uncertain=0;
    }
    return result;
}
#endif
void cb_power_drain_aux_irq(void){
    // AXP2101 status 0x48..0x4a are W1C. Never clear unobserved bits or
    // the key bits here; key evidence is handled separately before this call.
    const uint8_t regs[]={0x48,0x49,0x4a};
    for(unsigned i=0;i<3;i++){uint8_t flags=0;if(cb_read(0x34,regs[i],&flags,1)){if(i==1)flags&=0xf0;if(flags)(void)cb_write(0x34,regs[i],flags);}}
}
static void release_resources(void){
    if(storage_owned){xSemaphoreGive(cb_fs_lock);storage_owned=false;}
    if(hardware_owned){xSemaphoreGive(cb_hw_lock);hardware_owned=false;}
}
static void report_failure(const char *message){
#ifdef CB_BOARD_V3_NON_TOUCH
    cb_display_shutdown_restore();
#endif
    cb_error(message);
    if(cb_safe&&!cb_record_active)cb_recording_indicator_error();
}

static void fail(const char *message){
    release_resources();
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    power_state=POWER_FAILED;cb_shutdown_requested=false;wait_record=false;
    xSemaphoreGive(cb_lock);
    report_failure(message);
}
static bool saved_record(void){
    return !strcmp(cb_record_state,"board_saved")||!strcmp(cb_record_state,"desktop_received");
}
static void power_step(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool requested=cb_shutdown_requested;
    bool off=power_state==POWER_OFF;
    bool released=key_known&&!key_pressed;
    bool recording=cb_record_active;
    bool save_failed=wait_record&&!recording&&!saved_record();
    const bool expired=requested&&!off&&!released&&cb_now()-release_wait_started_at>=POWER_RELEASE_TIMEOUT_MS;
    if(expired){
        power_state=POWER_FAILED;cb_shutdown_requested=false;wait_record=false;
    }
    xSemaphoreGive(cb_lock);
    if(expired){
        release_resources();
        report_failure("Shutdown cancelled: Power release was not confirmed; release and retry");
        return;
    }
    if(!requested)return;
    if(off){
        /* The SoC should stop executing when DCDC1 switches off. An ACK alone
         * cannot prove that happened. Do not retry an uncertain power write. */
        if(cb_now()-off_requested_at>=1500)fail("Power-off did not stop the processor; device remains awake");
        return;
    }
    if(recording)return;
    if(cb_audio_unsaved){fail("Shutdown cancelled: unsaved audio retained in RAM; keep powered");return;}
    if(save_failed){fail("Shutdown cancelled: the current recording was not saved");return;}
    if(!released)return;
#ifdef CB_KEYBOARD_WRITING
    if(cb_writer_busy()){
        if(cb_now()-release_wait_started_at>=POWER_RELEASE_TIMEOUT_MS)
            fail("Shutdown cancelled: writing draft or Bluetooth still busy");
        return;
    }
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
    if(cb_display_shutdown_pending())return;
#endif
    /* New capture/provision/cache/upload admission is already gated. Existing
     * flash and EPD operations are allowed to relinquish their real locks. */
    if(!hardware_owned){
        hardware_owned=xSemaphoreTake(cb_hw_lock,0)==pdTRUE;
        if(!hardware_owned)return;
    }
    if(!storage_owned){
        storage_owned=xSemaphoreTake(cb_fs_lock,0)==pdTRUE;
        if(!storage_owned){release_resources();return;}
    }
#ifdef CB_BOARD_V3_NON_TOUCH
    if(cb_media_tf_stream_active_locked()){release_resources();return;}
#endif
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool valid=cb_shutdown_requested&&!cb_reconfiguring&&!cb_record_active&&!cb_audio_unsaved&&key_known&&!key_pressed&&(!wait_record||saved_record());
    xSemaphoreGive(cb_lock);
    if(!valid){release_resources();return;}
#ifdef CB_BOARD_V3_NON_TOUCH
    if(!shutdown_frame_attempted){
        cb_books_flush_position_locked();
        shutdown_frame_attempted=true;
        if(cb_display_shutdown_request()){release_resources();return;}
    }
#endif
    /* Cleanup all outputs independently, even when an earlier cleanup fails. */
#ifdef CB_BOARD_V3_NON_TOUCH
    cb_display_shutdown_off();
#else
    cb_display_off();
#endif
    bool indicator=cb_recording_indicator(false);
    bool microphone=cb_rail(1,false);
    bool clock=cb_pin(HT_GPIO_MIC_CLK,0);
    if(!indicator||!microphone||!clock||!cb_safe){
        cb_safe=false;fail("Shutdown cleanup unverified; device remains awake, remove power if needed");return;
    }
    cb_ambient_shutdown();
    /* Recheck release after cleanup; key scanning stays live throughout. */
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    valid=key_known&&!key_pressed&&cb_shutdown_requested&&!cb_record_active&&!cb_audio_unsaved&&
        !cb_reconfiguring&&(!wait_record||saved_record());
    if(valid){power_state=POWER_OFF;off_requested_at=cb_now();}
    xSemaphoreGive(cb_lock);
    if(!valid){release_resources();return;}
    if(!cb_board_power_off())fail("PMIC power-off write failed; device remains awake");
}
static void power_task(void *unused){
    (void)unused;
    for(;;){power_step();vTaskDelay(pdMS_TO_TICKS(cb_shutdown_requested?10:cb_pm_standby()?2000:100));}
}
bool cb_power_start(void){
    if(!key_ready||xTaskCreate(power_task,"cb_power",3072,NULL,5,NULL)!=pdPASS)return false;
    xSemaphoreTake(cb_lock,portMAX_DELAY);worker_ready=true;xSemaphoreGive(cb_lock);
    return true;
}
