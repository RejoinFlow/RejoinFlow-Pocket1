/* Production power worker and IRQ policy; deterministic strict lock mocks. */
#include "app.h"
#include "power_control.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../main/power_control.c"

SemaphoreHandle_t cb_lock=(void *)1,cb_hw_lock=(void *)2,cb_fs_lock=(void *)3;
atomic_bool cb_record_active,cb_record_stop,cb_safe,cb_reconfiguring;
char cb_record_state[32];
static bool held[4],hw_busy,fs_busy,task_fail,write_fail,read_fail,readback_bad;
static bool cleanup_bad,led_bad,rail_bad,pin_bad,off_write_bad;
static bool allow_aux;
static uint8_t registers[256],clear_mask;
static int writes,errors,led_offs,rail_offs,pin_offs,display_offs,soft_offs,flashes;
#ifdef CB_BOARD_V3_NON_TOUCH
static bool frame_available,frame_pending,key_write_ack_lost,tf_stream_active;
static unsigned frame_requests,frame_restores,bookmark_flushes;
#endif
static uint64_t test_now;
static void (*created_task)(void *);

int xSemaphoreTake(SemaphoreHandle_t h,unsigned wait){
    unsigned i=(unsigned)(uintptr_t)h;assert(i>=1&&i<=3&&!held[i]);
    if(i==1)assert(wait==portMAX_DELAY);
    else{
        assert(wait==0&&!held[1]);
        if((i==2&&hw_busy)||(i==3&&fs_busy))return 0;
        if(i==3)assert(held[2]);
    }
    held[i]=true;return pdTRUE;
}
void xSemaphoreGive(SemaphoreHandle_t h){unsigned i=(unsigned)(uintptr_t)h;assert(i>=1&&i<=3&&held[i]);held[i]=false;}
SemaphoreHandle_t xSemaphoreCreateMutex(void){return (void *)1;}
int xTaskCreate(void (*entry)(void *),const char *name,uint32_t stack,void *arg,unsigned priority,void **handle){
    assert(entry&&name&&stack>=2048&&!arg&&priority==5&&!handle);created_task=entry;return task_fail?0:pdPASS;
}
void vTaskDelay(uint32_t ticks){assert(!held[1]&&ticks==10);test_now+=ticks;}
uint64_t cb_now(void){return test_now;}
void cb_error(const char *s){assert(!held[1]&&s&&*s);errors++;}
void cb_recording_indicator_error(void){assert(!held[1]&&!held[2]&&!held[3]&&cb_safe);flashes++;}
bool cb_read(uint8_t addr,uint8_t reg,uint8_t *data,size_t n){
    assert(addr==0x34&&n==1&&(reg==0x41||reg==0x48||reg==0x49||reg==0x4a));
    if(read_fail)return false;
    *data=registers[reg];if(readback_bad&&reg==0x41&&writes)*data^=0x80;return true;
}
bool cb_write(uint8_t addr,uint8_t reg,uint8_t value){
    assert(addr==0x34&&(reg==0x41||reg==0x48||reg==0x49||reg==0x4a));writes++;
    if(write_fail)return false;
    if(reg==0x48||reg==0x4a){assert(allow_aux);registers[reg]&=(uint8_t)~value;}
    else if(reg==0x49){assert(allow_aux?!(value&0x0f):!(value&0xf0));clear_mask=value;registers[reg]&=(uint8_t)~value;}
    else registers[reg]=value;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(reg==0x49&&key_write_ack_lost)return false;
#endif
    return true;
}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_display_shutdown_off(void){assert(held[2]&&held[3]&&!held[1]&&!tf_stream_active);display_offs++;if(cleanup_bad)cb_safe=false;}
bool cb_media_tf_stream_active_locked(void){assert(held[3]);return tf_stream_active;}
void cb_books_flush_position_locked(void){
    assert(held[2]&&held[3]&&!held[1]&&cb_shutdown_requested&&!tf_stream_active);
    assert(!frame_requests&&!display_offs&&!soft_offs);
    bookmark_flushes++;
}
bool cb_display_shutdown_request(void){
    assert(held[2]&&held[3]&&!held[1]&&cb_shutdown_requested&&!cb_record_active&&!cb_audio_unsaved);
    assert(bookmark_flushes==1&&!display_offs&&!soft_offs);frame_requests++;frame_pending=frame_available;
    return frame_pending;
}
bool cb_display_shutdown_pending(void){return frame_pending;}
void cb_display_shutdown_restore(void){
    assert(!held[1]&&!held[2]&&!held[3]&&!cb_shutdown_requested);frame_restores++;frame_pending=false;
}
void cb_ambient_shutdown(void){
    assert(held[2]&&held[3]&&!held[1]&&display_offs&&led_offs&&rail_offs&&pin_offs);
}
#else
void cb_display_off(void){assert(held[2]&&held[3]&&!held[1]);display_offs++;if(cleanup_bad)cb_safe=false;}
#endif
bool cb_recording_indicator(bool on){assert(!on&&held[2]&&held[3]&&!held[1]);led_offs++;return !led_bad;}
bool cb_rail(unsigned channel,bool on){assert(channel==1&&!on&&held[2]&&held[3]);rail_offs++;return !rail_bad;}
bool cb_pin(int pin,int level){assert(pin==HT_GPIO_MIC_CLK&&level==0&&held[2]&&held[3]);pin_offs++;return !pin_bad;}
bool cb_board_power_off(void){assert(held[2]&&held[3]&&!held[1]&&cb_shutdown_requested&&cb_safe&&!cb_record_active);soft_offs++;return !off_write_bad;}
static void fresh(void){
    /* Model a new boot; successful soft-off normally never returns to firmware. */
    memset(held,0,sizeof(held));hardware_owned=storage_owned=false;
    key_ready=worker_ready=key_known=key_pressed=long_consumed=wait_record=false;
    cb_shutdown_requested=false;power_state=POWER_IDLE;release_wait_started_at=off_requested_at=0;
    hw_busy=fs_busy=task_fail=write_fail=read_fail=readback_bad=false;
    cleanup_bad=led_bad=rail_bad=pin_bad=off_write_bad=false;
    cb_safe=true;cb_record_active=cb_record_stop=cb_reconfiguring=false;
    strcpy(cb_record_state,"idle");memset(registers,0,sizeof(registers));registers[0x41]=0xa0;
    clear_mask=0;writes=errors=led_offs=rail_offs=pin_offs=display_offs=soft_offs=flashes=0;test_now=0;created_task=NULL;
#ifdef CB_BOARD_V3_NON_TOUCH
    frame_available=frame_pending=key_write_ack_lost=tf_stream_active=false;frame_requests=frame_restores=bookmark_flushes=0;shutdown_frame_attempted=false;
#endif
}
static void ready(void){fresh();assert(cb_power_key_init());assert(cb_power_start());assert(created_task);}
static void snapshot(const char *wanted,bool released){
    const char *actual;bool got;cb_power_snapshot(&actual,&got);assert(!strcmp(actual,wanted)&&got==released&&!held[1]);
}
static void press_long(void){assert(!cb_power_irq(KEY_PRESS));assert(!cb_power_irq(KEY_LONG));assert(cb_shutdown_requested);}
static void released_long(void){press_long();assert(!cb_power_irq(KEY_RELEASE|KEY_SHORT));snapshot("saving",true);}
static cb_power_click_t gesture_irq(cb_power_gesture_t *gesture,uint8_t bits,uint32_t now){
    test_now=now;
    return cb_power_gesture_update(gesture,bits,bits&&cb_power_irq(bits),now);
}
static void test_v3_gesture(void){
    cb_power_gesture_t gesture={0};
    ready();
    assert(gesture_irq(&gesture,KEY_SHORT,1)==CB_POWER_NO_CLICK&&!gesture.pending);
    assert(gesture_irq(&gesture,KEY_PRESS,10)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,KEY_RELEASE|KEY_SHORT,50)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,KEY_SHORT,60)==CB_POWER_NO_CLICK&&gesture.pending);
    assert(gesture_irq(&gesture,0,400)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,0,401)==CB_POWER_BACK);
    assert(gesture_irq(&gesture,0,500)==CB_POWER_NO_CLICK);

    assert(gesture_irq(&gesture,KEY_PRESS,520)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,KEY_RELEASE|KEY_SHORT,560)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,KEY_PRESS,910)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,0,930)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,KEY_RELEASE,950)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,KEY_SHORT,960)==CB_POWER_HOME);
    assert(gesture_irq(&gesture,KEY_RELEASE|KEY_SHORT,970)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,0,1400)==CB_POWER_NO_CLICK);

    assert(gesture_irq(&gesture,KEY_PRESS,1500)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,KEY_RELEASE|KEY_SHORT,1540)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,KEY_PRESS,1700)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,0,2100)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,KEY_LONG|KEY_SHORT,2700)==CB_POWER_NO_CLICK);
    assert(cb_shutdown_requested&&!gesture.pending);
    assert(gesture_irq(&gesture,KEY_RELEASE|KEY_SHORT,2800)==CB_POWER_NO_CLICK);

    ready();
    assert(gesture_irq(&gesture,KEY_PRESS|KEY_RELEASE|KEY_SHORT,UINT32_MAX-15)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,0,334)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,0,335)==CB_POWER_BACK);

    assert(gesture_irq(&gesture,KEY_PRESS|KEY_RELEASE|KEY_SHORT,1000)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,KEY_PRESS|KEY_RELEASE|KEY_SHORT,1400)==CB_POWER_BACK);
    assert(gesture_irq(&gesture,0,1751)==CB_POWER_BACK);
    puts("PASS V3 power navigation: single Back, double Home, duplicate latches, independent short presses, delayed release, long priority and uptime wrap");
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void test_v3_quiet_short(void){
    const uint8_t tap=KEY_PRESS|KEY_RELEASE|KEY_SHORT;
    cb_power_gesture_t gesture={0};
    ready();

    /* The first readable latch after standby may omit the press edge. */
    assert(gesture_irq(&gesture,KEY_RELEASE,119000)==CB_POWER_NO_CLICK&&!gesture.pending);
    assert(gesture_irq(&gesture,KEY_SHORT,120000)==CB_POWER_NO_CLICK&&gesture.pending);
    assert(gesture_irq(&gesture,KEY_RELEASE|KEY_SHORT,120020)==CB_POWER_NO_CLICK&&gesture.pending);
    assert(gesture_irq(&gesture,0,120351)==CB_POWER_BACK);
    assert(gesture_irq(&gesture,KEY_RELEASE|KEY_SHORT,120400)==CB_POWER_NO_CLICK&&!gesture.pending);

    assert(gesture_irq(&gesture,KEY_RELEASE|KEY_SHORT,240000)==CB_POWER_NO_CLICK&&gesture.pending);
    assert(gesture_irq(&gesture,tap,240200)==CB_POWER_HOME&&!gesture.pending);
    assert(gesture_irq(&gesture,0,240900)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,KEY_LONG|KEY_SHORT,240950)==CB_POWER_NO_CLICK&&!gesture.pending);

    ready();
    gesture=(cb_power_gesture_t){0};
    const uint32_t down=UINT32_MAX-25;
    assert(gesture_irq(&gesture,KEY_PRESS,down)==CB_POWER_NO_CLICK);
    assert(cb_power_gesture_pending(&gesture,down+599));
    assert(!cb_power_gesture_pending(&gesture,down+600));
    assert(gesture_irq(&gesture,KEY_RELEASE|KEY_SHORT,down+105)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,0,down+456)==CB_POWER_BACK);
    puts("PASS V3 quiet wake: missing press edge, release alone, duplicate suppression, double Home and bounded active polling");
}

static void test_v3_key_readback(void){
    const uint8_t tap=KEY_PRESS|KEY_RELEASE|KEY_SHORT;
    uint8_t uncertain=0;
    cb_power_gesture_t gesture={0};
    ready();
    registers[0x49]=0x80|tap;
    key_write_ack_lost=true;
    cb_power_key_sample_t sample=cb_power_key_sample(&uncertain);
    assert(sample.sampled&&!sample.cleared&&sample.observed==tap&&!sample.prior&&!sample.current);
    assert(uncertain==tap&&registers[0x49]==0x80);
    read_fail=true;sample=cb_power_key_sample(&uncertain);
    assert(!sample.sampled&&!sample.prior&&!sample.current&&uncertain==tap);
    read_fail=key_write_ack_lost=false;
    sample=cb_power_key_sample(&uncertain);
    assert(sample.sampled&&sample.cleared&&sample.prior==tap&&!sample.current&&!uncertain);
    assert(gesture_irq(&gesture,sample.prior,50)==CB_POWER_NO_CLICK&&gesture.pending);
    sample=cb_power_key_sample(&uncertain);
    assert(!sample.prior&&!sample.current&&registers[0x49]==0x80);
    assert(gesture_irq(&gesture,sample.current,401)==CB_POWER_BACK);
    assert(gesture_irq(&gesture,0,450)==CB_POWER_NO_CLICK);

    /* An unapplied write retries the same latch and preserves a second tap. */
    registers[0x49]=tap;write_fail=true;
    sample=cb_power_key_sample(&uncertain);
    assert(!sample.cleared&&!sample.prior&&!sample.current&&uncertain==tap&&registers[0x49]==tap);
    write_fail=false;sample=cb_power_key_sample(&uncertain);
    assert(!sample.prior&&sample.current==tap&&!uncertain&&!registers[0x49]);
    assert(gesture_irq(&gesture,sample.current,520)==CB_POWER_NO_CLICK&&gesture.pending);
    registers[0x49]=KEY_PRESS;key_write_ack_lost=true;
    sample=cb_power_key_sample(&uncertain);
    assert(!sample.cleared&&uncertain==KEY_PRESS);
    registers[0x49]=KEY_RELEASE|KEY_SHORT;key_write_ack_lost=false;
    sample=cb_power_key_sample(&uncertain);
    assert(sample.prior==KEY_PRESS&&sample.current==(KEY_RELEASE|KEY_SHORT)&&!uncertain);
    assert(gesture_irq(&gesture,sample.prior,700)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,sample.current,700)==CB_POWER_HOME);
    assert(gesture_irq(&gesture,0,1100)==CB_POWER_NO_CLICK);

    assert(gesture_irq(&gesture,KEY_PRESS,1200)==CB_POWER_NO_CLICK);
    registers[0x49]=KEY_RELEASE|KEY_LONG|KEY_SHORT;key_write_ack_lost=true;
    sample=cb_power_key_sample(&uncertain);
    assert(!sample.cleared&&!cb_shutdown_requested);
    key_write_ack_lost=false;sample=cb_power_key_sample(&uncertain);
    assert(sample.prior==(KEY_RELEASE|KEY_LONG|KEY_SHORT)&&!sample.current);
    assert(gesture_irq(&gesture,sample.prior,3000)==CB_POWER_NO_CLICK&&cb_shutdown_requested);
    cb_shutdown_requested=false; /* A cancelled shutdown leaves its long-press guard. */
    assert(gesture_irq(&gesture,KEY_RELEASE|KEY_SHORT,3100)==CB_POWER_NO_CLICK&&!gesture.pending);
    assert(gesture_irq(&gesture,tap,3300)==CB_POWER_NO_CLICK&&gesture.pending);
    assert(gesture_irq(&gesture,0,3651)==CB_POWER_BACK);

    assert(gesture_irq(&gesture,tap,4000)==CB_POWER_NO_CLICK&&gesture.pending);
    read_fail=true;sample=cb_power_key_sample(&uncertain);
    assert(!sample.sampled&&!uncertain);
    assert(!cb_power_key_can_settle(&gesture,uncertain,true));
    assert(!cb_power_key_can_settle(&gesture,KEY_PRESS,false));
    assert(cb_power_key_can_settle(&gesture,uncertain,false));
    assert(gesture_irq(&gesture,0,4350)==CB_POWER_NO_CLICK);
    assert(gesture_irq(&gesture,0,4351)==CB_POWER_BACK);
    assert(!cb_power_key_can_settle(&gesture,uncertain,false));
    read_fail=false;
    puts("PASS V3 power-key PMIC readback: applied/unapplied W1C timeout, one dispatch, separate second tap, long priority");
}
static void test_v3_key_poll(void){
    cb_power_key_retry_t retry={0};
    assert(cb_power_key_poll_ms(&retry,true,false,true,false,1)==2000);
    assert(cb_power_key_poll_ms(&retry,true,true,false,false,UINT32_MAX-100)==25);
    assert(cb_power_key_poll_ms(&retry,true,true,false,true,498)==10);
    assert(cb_power_key_poll_ms(&retry,true,true,false,true,499)==2000);
    // With a stuck auxiliary IRQ, only an acknowledged key starts a tap window.
    assert(cb_power_key_poll_ms(&retry,true,true,true,true,499)==10);
    assert(cb_power_key_poll_ms(&retry,true,true,true,false,500)==2000);
    assert(cb_power_key_poll_ms(&retry,false,true,false,false,500)==100);
    assert(cb_power_key_poll_ms(&retry,true,false,true,true,501)==10&&!retry.active);
    assert(cb_power_key_poll_ms(&retry,true,true,false,false,502)==25);
    puts("PASS V3 power-key fast recovery stops after bounded failures and re-arms after clear");
}
static void test_v3_shutdown_frame(void){
    ready();frame_available=true;cb_record_active=true;released_long();
    power_step();assert(!frame_requests&&!display_offs&&!soft_offs);
    cb_record_active=false;strcpy(cb_record_state,"board_saved");hw_busy=true;
    power_step();assert(!frame_requests&&!display_offs&&!soft_offs);
    hw_busy=false;fs_busy=true;
    power_step();assert(!frame_requests&&!display_offs&&!soft_offs);
    fs_busy=false;tf_stream_active=true;
    power_step();assert(!frame_requests&&!display_offs&&!soft_offs&&!held[2]&&!held[3]);
    tf_stream_active=false;power_step();assert(frame_requests==1&&frame_pending&&!held[2]&&!held[3]);
    power_step();assert(frame_requests==1&&!display_offs&&!soft_offs);
    frame_pending=false;off_write_bad=true;
    power_step();assert(frame_requests==1&&display_offs==1&&soft_offs==1&&frame_restores==1);
    assert(errors==1&&!cb_shutdown_requested);
    ready();frame_available=true;cb_audio_unsaved=true;released_long();
    power_step();assert(!frame_requests&&!display_offs&&!soft_offs&&errors==1);
    cb_audio_unsaved=false;
    puts("PASS V3 shutdown card: waits for committed audio, both locks and release; one attempt before cleanup and PMIC, cancellation restores normal screen");
}
#endif
int main(void){
    test_v3_gesture();
#ifdef CB_BOARD_V3_NON_TOUCH
    test_v3_quiet_short();
    test_v3_key_readback();
    test_v3_key_poll();
    test_v3_shutdown_frame();
#endif
    fresh();registers[0x48]=0xa5;registers[0x49]=0xb6;registers[0x4a]=0x18;allow_aux=true;
    cb_power_drain_aux_irq();assert(registers[0x48]==0&&registers[0x49]==6&&registers[0x4a]==0);allow_aux=false;
    puts("PASS PMIC auxiliary IRQ drain: only observed W1C flags, preserves all four key bits and charger configuration");

    fresh();registers[0x49]=0xb6;assert(cb_power_key_init());
    assert(registers[0x41]==0xaf&&clear_mask==6&&registers[0x49]==0xb0);snapshot("idle",false);
    puts("PASS power: IRQ enable preserves other bits, readback checked, only observed key latches cleared");
    fresh();read_fail=true;assert(!cb_power_key_init()&&!cb_power_start());
    fresh();write_fail=true;assert(!cb_power_key_init());
    fresh();readback_bad=true;assert(!cb_power_key_init());
    ready();assert(!cb_power_irq(KEY_LONG));assert(!cb_shutdown_requested);snapshot("idle",false);
    assert(!cb_power_irq(KEY_RELEASE));assert(!cb_power_irq(KEY_SHORT));
    assert(!cb_power_irq(KEY_PRESS));assert(cb_power_irq(KEY_RELEASE|KEY_SHORT));
    puts("PASS power: boot-held long is ignored; release is not fabricated; fresh short is separately classified");
    ready();press_long();power_step();assert(soft_offs==0&&cb_record_stop);snapshot("waiting_release",false);
    assert(!cb_power_irq(KEY_PRESS|KEY_RELEASE));power_step();assert(soft_offs==0);snapshot("waiting_release",false);
    assert(!cb_power_irq(KEY_RELEASE|KEY_SHORT));power_step();assert(soft_offs==1);snapshot("powering_off",true);
    assert(!cb_power_irq(KEY_PRESS));power_step();assert(soft_offs==1);snapshot("powering_off",false);
    test_now=1499;power_step();assert(soft_offs==1&&cb_shutdown_requested);
    test_now=1500;power_step();assert(!cb_shutdown_requested&&!held[2]&&!held[3]&&errors==1);snapshot("failed",false);
    puts("PASS power: ambiguous edges wait, long suppresses short, no repeat OFF, running processor causes failure");
    ready();assert(!cb_power_irq(KEY_PRESS));assert(!cb_power_irq(KEY_LONG|KEY_RELEASE));power_step();assert(soft_offs==1);
    ready();assert(!cb_power_irq(KEY_LONG|KEY_RELEASE));power_step();assert(soft_offs==0&&!cb_shutdown_requested);
    puts("PASS power: coalesced long+release requires a preceding proved press");
    ready();test_now=500;
    press_long();assert(!cb_power_irq(KEY_PRESS|KEY_RELEASE));
    test_now+=POWER_RELEASE_TIMEOUT_MS-1;power_step();snapshot("waiting_release",false);
    assert(cb_shutdown_requested&&!display_offs&&!soft_offs&&!errors);
    test_now++;power_step();snapshot("failed",false);
    assert(!cb_shutdown_requested&&!held[2]&&!held[3]&&!display_offs&&!soft_offs&&errors==1);
    assert(!cb_power_irq(KEY_RELEASE|KEY_SHORT));
    assert(!cb_power_irq(KEY_PRESS));assert(cb_power_irq(KEY_RELEASE|KEY_SHORT));
    released_long();power_step();assert(soft_offs==1);
    ready();press_long();test_now=POWER_RELEASE_TIMEOUT_MS-1;
    assert(!cb_power_irq(KEY_RELEASE));test_now++;power_step();
    assert(soft_offs==1&&!errors);
    puts("PASS power: missing release cancels at the deadline; late stale release is ignored and fresh input recovers");
    ready();cb_record_active=true;strcpy(cb_record_state,"recording");released_long();power_step();assert(soft_offs==0&&cb_record_stop);
    strcpy(cb_record_state,"saving");power_step();assert(soft_offs==0);
    strcpy(cb_record_state,"board_saved");cb_record_active=false;power_step();assert(soft_offs==1);
    puts("PASS power: capture stop then full commit completion before cleanup and power-off");
    ready();cb_record_active=true;strcpy(cb_record_state,"recording");released_long();strcpy(cb_record_state,"failed");cb_record_active=false;power_step();
    assert(!cb_shutdown_requested&&soft_offs==0&&display_offs==0&&errors==1);snapshot("failed",true);
    ready();strcpy(cb_record_state,"failed");released_long();power_step();assert(soft_offs==1);
    puts("PASS power: current save failure cancels shutdown; historical failure does not block an idle shutdown");
    ready();released_long();hw_busy=true;power_step();assert(!held[2]&&!held[3]&&soft_offs==0);
    hw_busy=false;fs_busy=true;power_step();assert(!held[2]&&!held[3]&&soft_offs==0);
    fs_busy=false;power_step();assert(soft_offs==1);
    puts("PASS power: active EPD and flash locks finish before shutdown; key scan never waits");
    ready();cb_reconfiguring=true;assert(!cb_power_irq(KEY_PRESS));assert(!cb_power_irq(KEY_LONG));assert(!cb_shutdown_requested&&errors==1);snapshot("failed",false);
    fresh();assert(cb_power_key_init());task_fail=true;assert(!cb_power_start());assert(!cb_power_irq(KEY_PRESS));assert(!cb_power_irq(KEY_LONG));assert(!cb_shutdown_requested&&errors==1);
    puts("PASS power: configuration and worker failure reject a new long request without a stuck gate");
    for(unsigned fault=0;fault<4;fault++){
        ready();released_long();cleanup_bad=fault==0;led_bad=fault==1;rail_bad=fault==2;pin_bad=fault==3;power_step();
        assert(display_offs==1&&led_offs==1&&rail_offs==1&&pin_offs==1&&soft_offs==0&&!cb_safe&&!cb_shutdown_requested&&!held[2]&&!held[3]);
    }
    puts("PASS power: each safety failure attempts independent cleanup, rejects power-off and releases gate");
    ready();released_long();off_write_bad=true;power_step();assert(soft_offs==1&&!cb_shutdown_requested&&!held[2]&&!held[3]);snapshot("failed",true);
    puts("PASS power: uncertain PMIC write fails once without claiming shutdown or retrying");
    return 0;
}
