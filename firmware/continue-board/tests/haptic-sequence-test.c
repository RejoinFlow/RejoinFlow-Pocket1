#include "../main/haptic_sequence.c"
#include <assert.h>
#include <stdio.h>

atomic_bool cb_safe,cb_rec_pressed,cb_record_active,cb_reconfiguring;
static bool standby_pending;
bool cb_pm_standby_pending(void){return standby_pending;}
static uint8_t regs[256];
static uint64_t now,chip_end,started[12],stopped[12];
static unsigned drives,writes,errors,bus_denials,work_depth;
static bool locked,fail_ack,fail_standby,corrupt_sequence,stall_during_drive,stall_after_stop;
static bool cancel_during_drive,instant_end;
enum { MODEL_CLICK_MS=40 }; /* Simulated ROM; not an actuator measurement. */
static void chip_tick(void){
    if(chip_end&&now>=chip_end){regs[GO]=0;stopped[drives-1]=chip_end;chip_end=0;}
}
static void advance(unsigned ms){now+=ms;chip_tick();}
uint64_t cb_now(void){return now;}
bool cb_power_shutting_down(void){return false;}
void cb_error(const char *s){assert(s);errors++;}
void cb_pm_work_begin(void){assert(!work_depth++);}
void cb_pm_work_end(void){assert(work_depth--==1);}
void vTaskDelay(uint32_t t){
    if(stall_during_drive&&chip_end){stall_during_drive=false;advance(5000);}
    else advance(t);
    if(cancel_during_drive&&chip_end){cancel_during_drive=false;cb_haptic_recording(false);}
}
int xTaskCreate(void (*f)(void *),const char *name,uint32_t stack,void *arg,unsigned priority,void **h){
    (void)f;(void)name;(void)stack;(void)arg;(void)priority;*h=(void *)1;return pdPASS;
}
bool cb_aux_take(void){
    assert(!locked);
    if(bus_denials){bus_denials--;return false;}
    return locked=true;
}
void cb_aux_give(void){
    assert(locked);locked=false;
    if(stall_after_stop&&drives&&!chip_end){stall_after_stop=false;advance(5000);}
}
bool cb_aux_read(uint8_t a,uint8_t reg,uint8_t *v,size_t n){
    assert(a==ADDRESS&&locked);advance(1);memcpy(v,regs+reg,n);
    if(corrupt_sequence&&reg==SEQUENCE&&n==8)v[1]=15;
    return true;
}
bool cb_aux_write(uint8_t a,uint8_t reg,const uint8_t *v,size_t n){
    assert(a==ADDRESS&&locked);advance(1);writes++;
    if(reg==MODE){
        assert(*v==0||*v==STANDBY); /* Internal trigger or standby only. */
        if(*v==STANDBY){
            if(fail_standby&&drives)return false;
            if(chip_end)stopped[drives-1]=now;
            chip_end=0;regs[GO]=0;
        }
    }
    if(reg==RTP)assert(*v==0&&regs[MODE]==STANDBY);
    if(reg==GO&&*v==1){
        assert(!chip_end&&drives<12&&regs[MODE]==0&&regs[RTP]==0&&regs[LIBRARY]==6);
        assert(regs[CLAMP]==0x5b&&(regs[FEEDBACK]&0x80)&&regs[CONTROL1]==0x58);
        assert(regs[CONTROL3]==9&&!(regs[CONTROL5]&0x10));
#ifdef CB_BOARD_V3_NON_TOUCH
        assert(regs[PERIOD]==0x2a); /* 0825 actuator, approximately 242 Hz. */
#else
        assert(regs[PERIOD]==0x3a); /* 1040 actuator, approximately 175 Hz. */
#endif
        assert(regs[SEQUENCE]==1);
        for(unsigned i=1;i<8;i++)assert(!regs[SEQUENCE+i]);
        for(unsigned i=0;i<4;i++)assert(!regs[TIME_OFFSETS+i]);
        started[drives++]=now;chip_end=now+(instant_end?0:MODEL_CLICK_MS);
        regs[GO]=1;return !fail_ack; /* Side effect may have happened despite timeout. */
    }
    memcpy(regs+reg,v,n);return true;
}
static void reset(void){
    memset(regs,0,sizeof(regs));regs[STATUS]=0xe0;regs[MODE]=STANDBY;
    regs[CONTROL1]=0xc0;regs[CONTROL5]=0x10;
    memset(regs+SEQUENCE,15,8);memset(regs+TIME_OFFSETS,0x7f,4);
    now=1000;chip_end=0;drives=writes=errors=bus_denials=work_depth=0;
    fail_ack=fail_standby=corrupt_sequence=stall_during_drive=stall_after_stop=cancel_during_drive=instant_end=locked=false;
    cb_safe=true;cb_reconfiguring=standby_pending=cb_record_active=cb_rec_pressed=false;
    sampling=finish_pending=false;
#ifndef CB_BOARD_V3_NON_TOUCH
    continuous=finish_continuous=false;
#endif
    state=UNPROBED;stop_verified=false;go_attempts=rom_completions=0;
    worker=NULL;request_lock=NULL;current=(request_t){0};generation=0;motion_quiet_until=0;
    diagnostic_id=0;diagnostic_running=false;diagnostic_result=CB_DIAG_NONE;
    assert(cb_haptic_start()&&state==READY&&stop_verified&&!drives&&!writes);
}
static void gap(unsigned n,unsigned expected){
    assert(started[n]>=stopped[n-1]+expected&&started[n]<=stopped[n-1]+expected+55);
}
int main(void){
    unsigned diagnostic;
    reset();
    assert(cb_haptic_test_start(&diagnostic,now+1000)==CB_DIAG_WAITING);
    assert(cb_haptic_test_poll(diagnostic)==CB_DIAG_WAITING&&!drives);
    handle_notification();
    assert(cb_haptic_test_poll(diagnostic)==CB_DIAG_APPLIED&&drives==1&&stop_verified);
    assert(regs[MODE]==STANDBY&&!regs[RTP]&&!regs[GO]);
    reset();assert(cb_haptic_test_start(&diagnostic,now+1000)==CB_DIAG_WAITING);cb_rec_pressed=true;
    handle_notification();assert(cb_haptic_test_poll(diagnostic)!=CB_DIAG_APPLIED&&!drives);
    reset();cb_reconfiguring=true;assert(cb_haptic_test_start(&diagnostic,now+1000)==CB_DIAG_BUSY&&!drives);
    reset();assert(cb_haptic_test_start(&diagnostic,now+1000)==CB_DIAG_WAITING);standby_pending=true;
    handle_notification();assert(cb_haptic_test_poll(diagnostic)!=CB_DIAG_APPLIED&&!drives);
    reset();assert(cb_haptic_test_start(&diagnostic,now+1000)==CB_DIAG_WAITING);instant_end=true;
    handle_notification();assert(cb_haptic_test_poll(diagnostic)==CB_DIAG_DRIVER_ERROR);
    reset();assert(cb_haptic_test_start(&diagnostic,now+1)==CB_DIAG_WAITING);advance(2);
    handle_notification();assert(cb_haptic_test_poll(diagnostic)!=CB_DIAG_APPLIED&&!drives);
    puts("PASS diagnostic haptics: finite verified stop; capture, standby, update and expiry yield without a pulse");
#ifdef CB_BOARD_V3_NON_TOUCH
    enum { START_CLICKS=1, FINISH_CLICKS=1, FAULT_CLICKS=1, CONTINUOUS_START_CLICKS=1 };
    reset();cb_haptic_continuous(true);cb_haptic_finished(true);handle_notification();
    assert(!drives&&!cb_haptic_sampling());
    cb_haptic_recording(true);handle_notification();
    assert(drives==1&&go_attempts==1&&rom_completions==1&&cb_haptic_sampling()&&stop_verified);
    unsigned current_start=generation;
    cb_haptic_continuous(false);cb_haptic_continuous(true);handle_notification();
    assert(drives==1&&generation==current_start);
    cb_haptic_recording(false);cb_haptic_finished(true);handle_notification();
    assert(drives==2&&go_attempts==2&&rom_completions==2&&!cb_haptic_sampling()&&stop_verified);
    puts("PASS V3 capture haptics: one 0825 ROM click at start and stop, no duplicate on continuous mode changes, safe stop on capture fault");
#else
    enum { START_CLICKS=2, FINISH_CLICKS=2, FAULT_CLICKS=3, CONTINUOUS_START_CLICKS=3 };
#endif
    reset();assert(!cb_haptic_motion_blocked());cb_haptic_rejected();unsigned rejected_id=generation;
    assert(cb_haptic_motion_blocked());
    assert(!cb_haptic_sampling()&&!finish_pending&&current.cue==FAILURE);
    cb_haptic_rejected();assert(generation==rejected_id);handle_notification();
    assert(drives==3&&go_attempts==3&&rom_completions==3&&!sampling&&stop_verified);gap(1,100);gap(2,100);
    assert(cb_haptic_motion_blocked());advance(1000);assert(!cb_haptic_motion_blocked());
    reset();cb_record_active=true;cb_haptic_rejected();assert(current.cue==NONE&&!drives);cb_record_active=false;
    cb_rec_pressed=true;cb_haptic_rejected();assert(current.cue==NONE&&!drives);cb_rec_pressed=false;
    cb_haptic_recording(true);unsigned start_id=generation;cb_haptic_rejected();assert(generation==start_id&&current.cue==START);
    handle_notification();assert(drives==START_CLICKS&&sampling);
    cb_haptic_recording(false);unsigned finishing_id=generation;cb_haptic_rejected();assert(generation==finishing_id&&finish_pending&&current.cue==NONE);
    cb_haptic_finished(false);finishing_id=generation;cb_haptic_rejected();assert(generation==finishing_id&&current.cue==FINISH);
    handle_notification();assert(drives==START_CLICKS+FINISH_CLICKS&&!sampling);
#ifndef CB_BOARD_V3_NON_TOUCH
    gap(3,200);
#endif
    reset();cb_review_haptic();unsigned review_id=generation;cb_haptic_rejected();assert(generation==review_id&&current.cue==REVIEW);
    handle_notification();assert(drives==1);
    reset();cb_haptic_rejected();cb_haptic_recording(true);handle_notification();assert(drives==START_CLICKS&&sampling);
    reset();cb_haptic_rejected();advance(EVENT_MAX_AGE_MS+1);handle_notification();assert(!drives&&state==READY);
    reset();state=FAULT;cb_haptic_rejected();assert(!drives&&current.cue==NONE);
    puts("PASS rejected haptics: finite three-click idle cue, no microphone state, no replacement of busy/start/finish/review, superseded/stale/fault requests never drive");
    reset();cb_haptic_recording(true);cb_haptic_recording(true);handle_notification();handle_notification();
    assert(drives==START_CLICKS&&go_attempts==START_CLICKS&&rom_completions==START_CLICKS&&cb_haptic_sampling());
    cb_haptic_recording(false);cb_haptic_finished(false);cb_haptic_finished(false);handle_notification();
    assert(drives==START_CLICKS+FINISH_CLICKS&&rom_completions==drives&&!cb_haptic_sampling());
    cb_haptic_recording(true);cb_haptic_recording(false);cb_haptic_finished(true);handle_notification();
    assert(drives==START_CLICKS+FINISH_CLICKS+FAULT_CLICKS);
#ifndef CB_BOARD_V3_NON_TOUCH
    gap(1,80);gap(3,200);gap(5,100);gap(6,100);
#endif
    reset();cb_haptic_continuous(true);cb_haptic_recording(true);handle_notification();assert(drives==CONTINUOUS_START_CLICKS);
#ifndef CB_BOARD_V3_NON_TOUCH
    gap(1,80);gap(2,260);
#endif
    cb_haptic_recording(false);cb_haptic_continuous(false);cb_haptic_finished(false);
    handle_notification();assert(drives==CONTINUOUS_START_CLICKS+1);
    cb_review_haptic();handle_notification();assert(drives==CONTINUOUS_START_CLICKS+2);

    reset();cb_haptic_recording(true);stall_during_drive=true;handle_notification();
    assert(drives==1&&go_attempts==1&&stopped[0]-started[0]==MODEL_CLICK_MS);
    assert(state==FAULT&&stop_verified&&last_stop_ms>5000&&!chip_end);
    cb_haptic_recording(false);cb_haptic_finished(false);handle_notification();assert(drives==1);
    reset();stall_after_stop=true;cb_haptic_recording(true);handle_notification();
    assert(drives==1&&!chip_end&&state==READY); /* No delayed second GO after a long gap. */
    reset();fail_ack=true;cb_haptic_recording(true);handle_notification();handle_notification();
    assert(drives==1&&go_attempts==1&&rom_completions==0&&state==FAULT&&stop_verified&&!chip_end);
    reset();fail_standby=true;cb_haptic_recording(true);handle_notification();
    assert(drives==1&&state==FAULT&&!stop_verified&&!chip_end);
    reset();instant_end=true;cb_review_haptic();handle_notification();
    assert(drives==1&&state==READY&&!rom_completions); /* A first low read is not proof of transition. */
    reset();corrupt_sequence=true;cb_haptic_recording(true);handle_notification();
    assert(!drives&&state==FAULT&&stop_verified);
    reset();cancel_during_drive=true;cb_haptic_recording(true);handle_notification();
    assert(drives==1&&!chip_end&&stop_verified&&!cb_haptic_sampling());
    reset();cb_haptic_recording(true);advance(1000);handle_notification();assert(!drives);
    reset();bus_denials=200;cb_haptic_recording(true);handle_notification();assert(!drives&&state==READY);
    reset();regs[MODE]=5;regs[RTP]=255;regs[GO]=1;
    assert(cb_haptic_start()&&state==READY&&regs[MODE]==STANDBY&&!regs[RTP]&&!regs[GO]&&!drives);
    reset();regs[STATUS]=0;unsigned before=writes;cb_review_haptic();handle_notification();
    assert(state==UNAVAILABLE&&!drives&&writes==before);
    puts("PASS finite haptics: verified LRA ROM sequence, exact cue counts, bounded rhythm, independent model stop, stale/cancel/ambiguous GO, verified standby and fault lockout");
    return 0;
}
