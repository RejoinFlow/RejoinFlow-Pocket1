#include "../main/haptic_standby.c"
#include <assert.h>
#include <string.h>
#include <stdio.h>
static uint8_t regs[16];
static unsigned writes,errors;
static bool hold_mode,locked;
bool cb_aux_take(void){assert(!locked);return locked=true;}
void cb_aux_give(void){assert(locked);locked=false;}
void cb_error(const char *message){assert(message);errors++;}
void vTaskDelay(uint32_t ticks){(void)ticks;}
bool cb_aux_read(uint8_t addr,uint8_t reg,uint8_t *value,size_t count){
    assert(locked&&addr==ADDRESS&&count==1);*value=regs[reg];return true;
}
bool cb_aux_write(uint8_t addr,uint8_t reg,const uint8_t *value,size_t count){
    assert(locked&&addr==ADDRESS&&count==1);
    assert((reg==MODE&&*value==STANDBY)||(reg==GO&&*value==0)||
           (reg==RTP&&*value==0&&standby_mode(regs[MODE])));
    writes++;
    if(reg==MODE&&hold_mode)return false;
    regs[reg]=*value;return true;
}
int main(void){
    regs[STATUS]=0xe0;regs[MODE]=5;regs[RTP]=255;regs[GO]=1;
    assert(cb_haptic_start()&&state==READY&&writes==3&&!locked);
    writes=0;assert(cb_haptic_start()&&writes==0);
    for(int i=0;i<25;i++){
        cb_haptic_recording(true);assert(cb_haptic_sampling());
        cb_haptic_continuous(true);cb_haptic_recording(false);
        cb_haptic_finished(i%2);cb_haptic_rejected();cb_review_haptic();assert(!cb_haptic_sampling()&&!writes);
    }
    regs[MODE]=5;regs[RTP]=255;hold_mode=true;
    assert(cb_haptic_start()&&state==FAULT&&errors==1&&regs[RTP]==255);
    cJSON *j=cJSON_CreateObject();cb_haptic_status(j);
    assert(cJSON_IsFalse(cJSON_GetObjectItem(j,"hapticStopVerified")));
    assert(cJSON_IsFalse(cJSON_GetObjectItem(j,"hapticFeedbackEnabled")));cJSON_Delete(j);
    regs[STATUS]=0;writes=0;assert(cb_haptic_start()&&state==UNAVAILABLE&&!writes);
    puts("PASS haptic containment: active RTP startup, verified standby, retries, failure, absent chip and 25 capture cycles with zero drive commands");
    return 0;
}
