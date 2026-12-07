#include "peripherals.h"
#include "clock.h"
#include "power_idle.h"
#include "power_control.h"
#include "freertos/task.h"
#include "nvs.h"
#include <time.h>
#include <stdio.h>
#include <string.h>
#ifdef CB_BOARD_V3_NON_TOUCH
#include <stdlib.h>
#include "phone_setup.h"
#endif
/* PCF85063A 7-bit address, UTC calendar, 24h mode. RAM provenance is
 * invalidated before writes; an interrupted update must never appear valid. */
static _Atomic(const char *) rtc_state="unprobed";
static const char *clock_source="unknown";
static uint64_t last_success,previous_epoch,previous_at,last_probe,last_write,retry_after;
static bool probe_seen,previous_valid,write_pending,offset_dirty;
static atomic_bool writing;
static int stored_offset;static bool stored_known;
/* Keep capture timestamps independent of the display timezone and C locale. */
bool cb_clock_format_utc(uint64_t epoch_ms,bool include_milliseconds,char out[25]){
 time_t seconds=(time_t)(epoch_ms/1000);struct tm utc;
#ifdef _WIN32
 if(gmtime_s(&utc,&seconds)!=0)return false;
#else
 if(!gmtime_r(&seconds,&utc))return false;
#endif
 if(utc.tm_year<0||utc.tm_year>8099)return false;
 snprintf(out,20,"%04u-%02u-%02uT%02u:%02u:%02u",(unsigned)(utc.tm_year+1900),
          ((unsigned)utc.tm_mon+1)%100,(unsigned)utc.tm_mday%100,(unsigned)utc.tm_hour%100,
          (unsigned)utc.tm_min%100,(unsigned)utc.tm_sec%100);
 if(include_milliseconds)snprintf(out+19,6,".%03uZ",(unsigned)(epoch_ms%1000));
 else{out[19]='Z';out[20]=0;}
 return true;
}
static unsigned bcd(uint8_t n){return (n&15)<=9&&(n>>4)<=9?(n>>4)*10+(n&15):100;}
static uint8_t encoded(unsigned n){return (uint8_t)((n/10)*16+n%10);}
static unsigned month_days(unsigned y,unsigned m){static const unsigned days[]={31,28,31,30,31,30,31,31,30,31,30,31};return days[m-1]+(m==2&&y%4==0);}
static bool decode(const uint8_t r[7],uint64_t *epoch){
 unsigned sec=bcd(r[0]&0x7f),min=bcd(r[1]&0x7f),hour=bcd(r[2]&0x3f),day=bcd(r[3]&0x3f),month=bcd(r[5]&0x1f),year=2000+bcd(r[6]);
 if((r[0]&0x80)||sec>59||min>59||hour>23||month<1||month>12||year<2020||year>2099||day<1||day>month_days(year,month)||(r[4]&7)>6)return false;
 uint64_t days=0;for(unsigned y=1970;y<year;y++)days+=365+(y%4==0&&(y%100!=0||y%400==0));
 for(unsigned m=1;m<month;m++)days+=month_days(year,m);
 *epoch=(((days+day-1)*24+hour)*60+min)*60000+sec*1000;return true;
}
static bool read_calendar(uint64_t *epoch){
 uint8_t control=0,marker=0,r[7];
 if(!cb_read(0x51,0,&control,1)||!cb_read(0x51,3,&marker,1)||!cb_read(0x51,4,r,7)){rtc_state="no_response";return false;}
 if(control&0xa0){rtc_state="stopped";return false;}
 if(control&2){rtc_state="invalid_calendar";return false;}
 if(r[0]&0x80){rtc_state="oscillator_stopped";return false;}
 if(marker!=0xc7){rtc_state="uninitialized";return false;}
 if(!decode(r,epoch)){rtc_state="invalid_calendar";return false;}
 return true;
}
static bool set_calendar(uint64_t epoch){
 uint8_t control=0;if(!cb_read(0x51,0,&control,1)){rtc_state="no_response";return false;}
 if(control&0x80){rtc_state="stopped";return false;}
 time_t t=(time_t)(epoch/1000);struct tm utc;
#ifdef _WIN32
 if(gmtime_s(&utc,&t)!=0)return false;
#else
 if(!gmtime_r(&t,&utc))return false;
#endif
 uint8_t r[]={encoded(utc.tm_sec),encoded(utc.tm_min),encoded(utc.tm_hour),encoded(utc.tm_mday),(uint8_t)utc.tm_wday,encoded(utc.tm_mon+1),encoded(utc.tm_year-100)};
 uint8_t run=(uint8_t)(control&~0x22); // Preserve capacitor/interrupt choices, select UTC 24h and release STOP.
 bool ok=cb_write(0x51,3,0)&&cb_write(0x51,0,run|0x20)&&cb_write_bytes(0x51,4,r,7);
 // STOP must always be released even after a partial or uncertain transaction.
 bool running=cb_write(0x51,0,run);
 if(!ok||!running){rtc_state="write_failed";return false;}
 uint8_t got[7],check=0;uint64_t actual=0;
 if(!cb_read(0x51,0,&check,1)||(check&0xa2)||!cb_read(0x51,4,got,7)||!decode(got,&actual)||actual<epoch/1000*1000||actual>epoch+2000){rtc_state="readback_failed";return false;}
 if(!cb_write(0x51,3,0xc7)||!cb_read(0x51,3,&check,1)||check!=0xc7){rtc_state="readback_failed";return false;}
 previous_epoch=actual;previous_at=cb_now();previous_valid=true;
 xSemaphoreTake(cb_lock,portMAX_DELAY);last_write=cb_now();xSemaphoreGive(cb_lock);rtc_state="checking";return true;
}
static void sync_locked(uint64_t epoch,int offset,bool offset_known,const char *source){
 uint64_t now=cb_now(),estimated=cb_unix_ms+now-cb_sync_ms;
 bool correction=!cb_time_known||(epoch>estimated?epoch-estimated:estimated-epoch)>2000;
 cb_unix_ms=epoch;cb_sync_ms=now;cb_time_known=true;clock_source=source;
#ifndef CB_BOARD_V3_NON_TOUCH
 cb_utc_offset_known=offset_known;
#endif
 if(offset_known){cb_utc_offset_known=true;cb_utc_offset_minutes=offset;}
 if(offset_known&&(!stored_known||stored_offset!=offset)){offset_dirty=true;stored_known=true;stored_offset=offset;}
 if(now>=retry_after&&(correction||!last_write||now-last_write>=21600000))write_pending=true;
}
void cb_clock_sync_source(uint64_t epoch,int offset,bool offset_known,const char *source){
 if(epoch<1577836800000ULL||epoch>=4102444800000ULL)return;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 sync_locked(epoch,offset,offset_known,source);
 xSemaphoreGive(cb_lock);
}
#ifdef CB_BOARD_V3_NON_TOUCH
const char *cb_clock_usb(const char *args){
 char *end;
 if(*args<'0'||*args>'9')return "Clock invalid";
 unsigned long seconds=strtoul(args,&end,10);
 if(*end!=' '||seconds<1577836800UL||seconds>=4102444800UL)return "Clock invalid";
 const char *minutes=end+1;
 const char *digit=minutes+(*minutes=='+'||*minutes=='-');
 if(*digit<'0'||*digit>'9')return "Clock invalid";
 long offset=strtol(minutes,&end,10);
 if(*end||offset< -840||offset>840)return "Clock invalid";

 xSemaphoreTake(cb_lock,portMAX_DELAY);
 bool allowed=cb_safe&&!cb_record_active&&!cb_rec_pressed&&!cb_audio_unsaved&&!cb_reconfiguring&&
              !cb_power_shutting_down()&&!cb_phone_setup_active();
 if(allowed)sync_locked((uint64_t)seconds*1000,(int)offset,true,"desktop");
 xSemaphoreGive(cb_lock);
 return allowed?"Clock accepted":"Clock busy";
}
#endif
void cb_clock_sync(uint64_t epoch,int offset,bool offset_known){cb_clock_sync_source(epoch,offset,offset_known,"desktop");}
static void clock_step(void){
 if(cb_record_active||cb_power_shutting_down()||cb_pm_standby())return;
 uint64_t now=cb_now();if(probe_seen&&now-last_probe<5000)return;probe_seen=true;last_probe=now;
 cb_pm_work_begin();
 xSemaphoreTake(cb_lock,portMAX_DELAY);bool persist=offset_dirty;int offset=stored_offset;offset_dirty=false;
 bool set=write_pending;write_pending=false;writing=set;uint64_t desired=cb_unix_ms+now-cb_sync_ms;xSemaphoreGive(cb_lock);
 if(persist){bool saved=false;nvs_handle_t n;if(nvs_open("cb_settings",NVS_READWRITE,&n)==ESP_OK){saved=nvs_set_i32(n,"clock_offset",offset)==ESP_OK&&nvs_commit(n)==ESP_OK;nvs_close(n);}if(!saved){xSemaphoreTake(cb_lock,portMAX_DELAY);offset_dirty=true;xSemaphoreGive(cb_lock);}}
 if(set){
  if(!set_calendar(desired)){previous_valid=false;xSemaphoreTake(cb_lock,portMAX_DELAY);retry_after=now+60000;xSemaphoreGive(cb_lock);}
  writing=false;
 }else{
  uint64_t epoch=0;
  if(read_calendar(&epoch)){
   uint64_t elapsed=now-previous_at;
   bool moving=previous_valid&&epoch>previous_epoch&&epoch-previous_epoch<=elapsed+2000&&epoch-previous_epoch+2000>=elapsed;
   if(moving){
    rtc_state="ready";
    xSemaphoreTake(cb_lock,portMAX_DELAY);last_success=now;
    if(!cb_time_known||!strcmp(clock_source,"rtc")||now-cb_sync_ms>60000){cb_time_known=true;cb_unix_ms=epoch;cb_sync_ms=now;clock_source="rtc";}
    xSemaphoreGive(cb_lock);
   }else rtc_state=previous_valid&&elapsed>=2000?"not_ticking":"checking";
   previous_epoch=epoch;previous_at=now;previous_valid=true;
  }else previous_valid=false;
 }
 cb_pm_work_end();
}
static void clock_task(void *arg){(void)arg;for(;;){clock_step();vTaskDelay(pdMS_TO_TICKS(1000));}}
bool cb_clock_start(void){
 nvs_handle_t n;int32_t value;
 if(nvs_open("cb_settings",NVS_READONLY,&n)==ESP_OK){if(nvs_get_i32(n,"clock_offset",&value)==ESP_OK&&value>=-840&&value<=840){stored_known=cb_utc_offset_known=true;stored_offset=cb_utc_offset_minutes=(int)value;}nvs_close(n);}
 return xTaskCreate(clock_task,"cb_clock",3072,NULL,2,NULL)==pdPASS;
}
void cb_clock_status(cJSON *out){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 cJSON_AddStringToObject(out,"rtcState",writing?"checking":rtc_state);
 cJSON_AddStringToObject(out,"clockSource",cb_time_known&&cb_now()-cb_sync_ms<86400000?clock_source:"unknown");
 if(last_success)cJSON_AddNumberToObject(out,"rtcLastSuccessAgeMs",(double)(cb_now()-last_success));else cJSON_AddNullToObject(out,"rtcLastSuccessAgeMs");
 xSemaphoreGive(cb_lock);
}
