#include "peripherals.h"
#include "power_control.h"
#include "power_idle.h"
#include "freertos/task.h"
#include <stdio.h>
static TaskHandle_t worker;
static atomic_bool sampling,notice,continuous;
static atomic_uint generation,pattern;
static atomic_int state; /* 0 unprobed, 1 ready, 2 unavailable, 3 fault */
static atomic_uint last_pulse_ms,last_pulse_at,last_stop_ms;
static atomic_bool last_stop_verified;
static const uint8_t regs[]={0x17,0x1a,0x1b,0x1d,0x20};
static bool read8(uint8_t r,uint8_t *v){return cb_aux_read(0x5a,r,v,1);}
static bool write8(uint8_t r,uint8_t v){return cb_aux_write(0x5a,r,&v,1);}
static bool set8(uint8_t r,uint8_t v){uint8_t got=0;return write8(r,v)&&read8(r,&got)&&got==v;}
static bool cleanup(uint8_t r,uint8_t v){return set8(r,v)||set8(r,v);}
static bool active(unsigned token){return (sampling||notice)&&generation==token&&!cb_power_shutting_down();}
static void pulse(unsigned token){
 if(state==2||state==3||!active(token)||!cb_safe)return;
 uint64_t bus_until=cb_now()+80;bool bus_held=false;
 while(active(token)&&cb_safe&&cb_now()<bus_until){if(cb_aux_take()){bus_held=true;break;}vTaskDelay(pdMS_TO_TICKS(2));}
 if(!bus_held)return;
 cb_pm_work_begin();uint8_t status=0,mode=0,go=0,rtp=0,snapshot[5];bool snap=false,safe=true;uint64_t started=0;
 if(!read8(0,&status)||((status>>5)&7)!=7||(status&0x0b)||!read8(1,&mode)||!read8(2,&rtp)||!read8(0x0c,&go)||(mode&0x47)!=0x40||rtp||(go&1)){state=2;goto done;}
 for(unsigned i=0;i<5;i++)if(!read8(regs[i],&snapshot[i])){state=2;goto done;}
 snap=true;
 uint8_t values[]={0x5b,(uint8_t)(snapshot[1]|0x80),(uint8_t)((snapshot[2]&0x40)|0x18),(uint8_t)(snapshot[3]|0x09),0x3a};
 if(!active(token)||!set8(2,0)||!set8(0x0c,0))goto clean;
 for(unsigned i=0;i<5;i++)if(!active(token)||!set8(regs[i],values[i]))goto clean;
 if(!active(token)||!set8(2,0x7f)||!set8(1,5)||!active(token))goto clean;
 started=cb_now();if(!write8(2,0xff))goto clean;
 while(cb_now()-started<60&&active(token))vTaskDelay(pdMS_TO_TICKS(2));
clean:
 // Neutral first. RTP=0 is negative full-scale until standby is verified.
 if(!cleanup(2,0x7f))safe=false;
 if(!cleanup(1,0x40))safe=false;
 if(!cleanup(0x0c,0))safe=false;
 bool standby=read8(1,&mode)&&(mode&0x47)==0x40;
 if(standby){if(!cleanup(2,0))safe=false;}else safe=false;
 if(!read8(1,&mode)||!read8(2,&rtp)||!read8(0x0c,&go)||(mode&0x47)!=0x40||rtp||(go&1))safe=false;
 last_stop_verified=safe;
 if(started){last_pulse_at=(unsigned)started;last_stop_ms=(unsigned)(cb_now()-started);if(last_stop_ms>100)safe=false;}
 /* The actuator is already neutral and in standby. Restoring passive profile
  * registers must succeed, but this time is not motor drive time. */
 if(standby&&snap)for(unsigned i=0;i<5;i++)if(!cleanup(regs[i],snapshot[i]))safe=false;
 if(!read8(1,&mode)||!read8(2,&rtp)||!read8(0x0c,&go)||(mode&0x47)!=0x40||rtp||(go&1)){safe=false;last_stop_verified=false;}
 if(started)last_pulse_ms=(unsigned)(cb_now()-started);
 state=safe?1:3;
 if(!safe)cb_error("Haptic stop unverified/over budget; disconnect power and inspect motor");
done:cb_aux_give();cb_pm_work_end();
 if(started)printf("CB_METRIC {\"v\":1,\"kind\":\"haptic\",\"uptimeMs\":%llu,\"startedMs\":%u,\"pulseMs\":%u,\"stopMs\":%u,\"stopVerified\":%s,\"state\":%d}\n",(unsigned long long)cb_now(),(unsigned)last_pulse_at,(unsigned)last_pulse_ms,(unsigned)last_stop_ms,last_stop_verified?"true":"false",(int)state);
}
static void play(unsigned token,unsigned kind){
 static const unsigned pulses[]={1,2,2,3,3,1};
 unsigned count=pulses[kind],gap=kind==2?200:kind==3?100:80;
 for(unsigned i=0;i<count&&active(token);i++){
  pulse(token);if(state!=1)break;
  if(i+1<count){uint64_t until=cb_now()+(kind==4&&i==1?260:gap);while(active(token)&&cb_now()<until)vTaskDelay(pdMS_TO_TICKS(2));}
 }
 if(generation==token)notice=false;
}
static void task(void *arg){(void)arg;for(;;){ulTaskNotifyTake(pdTRUE,portMAX_DELAY);unsigned token=generation;play(token,pattern);}}
bool cb_haptic_start(void){return xTaskCreate(task,"cb_haptic",3072,NULL,6,&worker)==pdPASS;}
bool cb_haptic_sampling(void){return sampling;}
void cb_haptic_continuous(bool enabled){
 bool previous=atomic_exchange(&continuous,enabled);
 if(enabled&&!previous&&sampling){pattern=4;generation++;if(worker)xTaskNotifyGive(worker);}
}
void cb_haptic_recording(bool on){notice=false;sampling=on;pattern=continuous?4:1;generation++;if(on&&worker)xTaskNotifyGive(worker);}
void cb_haptic_finished(bool fault){sampling=false;notice=true;pattern=fault?3:continuous?5:2;generation++;if(worker)xTaskNotifyGive(worker);}
/* Legacy software-timed RTP is never used to provide new rejection cues. */
void cb_haptic_rejected(void){}
void cb_haptic_status(cJSON *out){static const char *names[]={"unprobed","ready","unavailable","fault"};cJSON_AddStringToObject(out,"hapticState",names[state]);cJSON_AddNumberToObject(out,"hapticLastPulseMs",last_pulse_ms);cJSON_AddNumberToObject(out,"hapticLastPulseAtMs",last_pulse_at);cJSON_AddNumberToObject(out,"hapticStopMs",last_stop_ms);cJSON_AddBoolToObject(out,"hapticStopVerified",last_stop_verified);}

void cb_review_haptic(void){if(!sampling&&!cb_record_active&&!cb_rec_pressed&&worker){notice=true;pattern=0;generation++;xTaskNotifyGive(worker);}}
