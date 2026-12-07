#include "../main/haptic.c"
#include <assert.h>
#include <string.h>
#include <stdio.h>
atomic_bool cb_safe;
static uint64_t now=1000;static uint8_t registers[256];static bool held,missing,fail_stop,cancel;static unsigned driven,stall,restore_stall,busy_bus;static bool fail_restore;static char error[160];
uint64_t cb_now(void){return now;}
bool cb_power_shutting_down(void){return false;}
void cb_pm_work_begin(void){}void cb_pm_work_end(void){}
void cb_error(const char *s){snprintf(error,sizeof(error),"%s",s);}
void vTaskDelay(uint32_t t){now+=t+stall;stall=0;if(cancel)cb_haptic_recording(false);}
int xTaskCreate(void (*f)(void *),const char *n,uint32_t z,void *a,unsigned p,void **h){(void)f;(void)n;(void)z;(void)a;(void)p;if(h)*h=(void*)1;return 1;}
bool cb_aux_take(void){assert(!held);if(busy_bus){busy_bus--;now+=5;return false;}held=true;return true;}void cb_aux_give(void){assert(held);held=false;}
bool cb_aux_read(uint8_t a,uint8_t r,uint8_t *v,size_t n){assert(held&&a==0x5a&&n==1);now++;if(missing)return false;*v=registers[r];return true;}
bool cb_aux_write(uint8_t a,uint8_t r,const uint8_t *v,size_t n){assert(held&&a==0x5a&&n==1);now++;if(r==0x17&&*v==0&&driven){now+=restore_stall;restore_stall=0;if(fail_restore)return false;}if(r==2&&*v==0){assert((registers[1]&0x47)==0x40);}if(r==2&&*v==0xff){assert(registers[1]==5&&registers[2]==0x7f);assert(registers[0x17]==0x5b&&registers[0x1a]==0x80&&registers[0x1b]==0x58&&registers[0x1d]==0x09&&registers[0x20]==0x3a);driven++;}if(fail_stop&&r==1&&*v==0x40)return false;registers[r]=*v;return true;}
static void reset(void){memset(registers,0,sizeof(registers));registers[0]=0xe0;registers[1]=0x40;registers[0x1b]=0x40;state=0;last_pulse_ms=0;driven=0;stall=restore_stall=busy_bus=0;fail_restore=false;error[0]=0;last_stop_verified=false;missing=fail_stop=cancel=false;cb_safe=true;cb_haptic_recording(true);}
int main(void){
 reset();pulse(generation);assert(driven==1&&!held&&state==1&&last_stop_ms<=100&&registers[1]==0x40&&registers[2]==0&&registers[0x0c]==0&&registers[0x1b]==0x40);
 reset();restore_stall=100;pulse(generation);assert(state==1&&last_stop_verified&&last_stop_ms<=100&&last_pulse_ms>100);
 reset();fail_restore=true;pulse(generation);assert(state==3&&last_stop_verified&&last_stop_ms<=100);
 reset();busy_bus=3;pulse(generation);assert(driven==1&&state==1);
 reset();busy_bus=100;pulse(generation);assert(!driven&&!held);
 reset();stall=887;pulse(generation);assert(state==3&&last_stop_verified&&last_stop_ms>887&&last_pulse_at>0&&registers[1]==0x40&&registers[2]==0);unsigned prior=driven;pulse(generation);assert(driven==prior);
 reset();missing=true;pulse(generation);assert(state==2&&driven==0&&!held);
 reset();cb_haptic_recording(false);pulse(generation);assert(driven==0);
 reset();cancel=true;pulse(generation);assert(driven==1&&state==1&&last_pulse_ms<100&&!held);
 reset();fail_stop=true;pulse(generation);assert(state==3&&!last_stop_verified&&driven==1&&registers[2]==0x7f&&error[0]&&!held);pulse(generation);assert(driven==1);
 reset();play(generation,1);assert(driven==2&&state==1&&last_stop_ms<=100);
 reset();cb_haptic_recording(false);cb_haptic_finished(false);play(generation,pattern);assert(driven==2&&!notice&&state==1);
 reset();cb_haptic_recording(false);cb_haptic_finished(true);play(generation,pattern);assert(driven==3&&!notice&&state==1);
 reset();cb_haptic_finished(true);unsigned old=generation;cb_haptic_recording(true);play(old,3);assert(driven==0&&sampling);play(generation,pattern);assert(driven==2);
 reset();cb_haptic_continuous(true);play(generation,pattern);assert(driven==3&&last_stop_verified);
 cb_haptic_recording(false);cb_haptic_finished(false);play(generation,pattern);assert(driven==4&&last_stop_verified);
 cb_haptic_continuous(false);
 puts("PASS motor: exact existing profile, neutral before RTP, 60ms pulse/100ms verified stop, missing/cancel/fault lock, no retry after unsafe stop");return 0;
}

atomic_bool cb_rec_pressed,cb_record_active;
