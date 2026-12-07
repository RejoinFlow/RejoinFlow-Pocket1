#include "status_bar.h"
#include "bitmap_rle.h"
#include "connection_feedback.h"
#include "cloud_ui.h"
#include "record_ui.h"
#include "power_control.h"
#include <status_bar.generated.h>
#include <connection.generated.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
static cb_status_bar_t candidate={.percent=-1},shown;
static bool displayed,sampled;
static uint64_t last_sample,last_shown;
static int power_on_source=-1,power_off_source=-1;
void cb_status_bar_poll(void){
 uint64_t now=cb_now();cb_status_bar_t next;
 xSemaphoreTake(cb_lock,portMAX_DELAY);next=candidate;
 bool known=cb_time_known&&now>=cb_sync_ms&&now-cb_sync_ms<86400000;
 uint64_t epoch=known?cb_unix_ms+now-cb_sync_ms:0;
 int offset=cb_utc_offset_minutes;bool offset_known=cb_utc_offset_known;
 xSemaphoreGive(cb_lock);
 next.clock[0]=0;next.date[0]=0;next.weekday=-1;
#ifdef CB_BOARD_V3_NON_TOUCH
 if(known&&offset_known){
#else
 if(known){
  if(!offset_known)offset=0;
#endif
  time_t seconds=(time_t)(epoch/1000)+offset*60;struct tm local;
#ifdef _WIN32
  bool valid=gmtime_s(&local,&seconds)==0;
#else
  bool valid=gmtime_r(&seconds,&local)!=NULL;
#endif
  if(valid){
   snprintf(next.clock,sizeof(next.clock),"%02u:%02u",(unsigned)local.tm_hour%100,(unsigned)local.tm_min%100);
#ifndef CB_BOARD_V3_NON_TOUCH
   if(!offset_known)strcat(next.clock,"Z");
#endif
   snprintf(next.date,sizeof(next.date),"%04u.%02u.%02u",((unsigned)local.tm_year+1900)%10000,
            ((unsigned)local.tm_mon+1)%100,(unsigned)local.tm_mday%100);
   next.weekday=local.tm_wday;
  }
 }
 if(!cb_record_active&&!cb_power_shutting_down()&&(!sampled||now-last_sample>=10000)){
  sampled=true;last_sample=now;uint8_t status=0,direction=0,percent=255;
  next.power_known=cb_read(0x34,0x00,&status,1);next.usb=false;next.battery=false;next.charging=false;next.percent=-1;
  /* X-Powers AXP2101 register table: 0x20/0x21 are read-only sources.
     Preserve the first successful sample; POR may have cleared older evidence. */
  uint8_t source=0;
  if(power_on_source<0&&cb_read(0x34,0x20,&source,1)){xSemaphoreTake(cb_lock,portMAX_DELAY);power_on_source=source;xSemaphoreGive(cb_lock);}
  if(power_off_source<0&&cb_read(0x34,0x21,&source,1)){xSemaphoreTake(cb_lock,portMAX_DELAY);power_off_source=source;xSemaphoreGive(cb_lock);}
  if(next.power_known){
   next.usb=(status&0x20)!=0;next.battery=(status&0x08)!=0;
   if(next.battery){
    if(cb_read(0x34,0x01,&direction,1))next.charging=((direction>>5)&3)==1;
    if(cb_read(0x34,0xa4,&percent,1)&&percent<=100)next.percent=percent;
   }
  }
 }
 xSemaphoreTake(cb_lock,portMAX_DELAY);candidate=next;xSemaphoreGive(cb_lock);
}
static bool power_due(void){
 return candidate.power_known!=shown.power_known||candidate.usb!=shown.usb||
        candidate.battery!=shown.battery||candidate.charging!=shown.charging||
        candidate.percent!=shown.percent;
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_status_bar_clock_only_locked(void){
 return displayed&&!power_due()&&candidate.clock[0]&&shown.clock[0]&&
        !strcmp(candidate.date,shown.date)&&
        strcmp(candidate.clock,shown.clock)!=0;
}
#endif
bool cb_status_bar_due(void){
 return !displayed||power_due()||strcmp(candidate.clock,shown.clock)!=0
#ifdef CB_BOARD_V3_NON_TOUCH
  ||strcmp(candidate.date,shown.date)!=0
#endif
 ;
}
bool cb_status_bar_cover_due(void){
 // Source transitions are immediate; percentage and clock coalesce on USB.
 if(displayed&&(candidate.usb!=shown.usb||candidate.charging!=shown.charging||candidate.battery!=shown.battery||candidate.power_known!=shown.power_known))return true;
 return displayed&&candidate.usb&&cb_now()-last_shown>=30000&&cb_status_bar_due();
}
bool cb_status_bar_update_power_locked(void){return candidate.power_known&&(candidate.usb||(candidate.battery&&candidate.percent>=50));}
void cb_status_bar_shown_locked(void){shown=candidate;displayed=true;last_shown=cb_now();}
static void icon(uint8_t *frame,unsigned which,unsigned x){
 for(unsigned y=0;y<28;y++)for(unsigned dx=0;dx<32;dx++)
  if(!(cb_status_icons[which][y*4+dx/8]&(0x80u>>(dx%8))))frame[(28+y)*66+(x+dx)/8]&=(uint8_t)~(0x80u>>((x+dx)%8));
}
static void dot(uint8_t *f,unsigned x,unsigned y,bool black){if(x>=528||y>=792)return;uint8_t mask=0x80u>>(x%8);if(black)f[y*66+x/8]&=(uint8_t)~mask;else f[y*66+x/8]|=mask;}
void cb_status_bar_connection(uint8_t *frame,int state,unsigned pending){
 if(state>=0&&state<6&&pending<5)for(unsigned y=0;y<28;y++){
  memcpy(frame+y*66,cb_connection_left[state]+y*22,22);
  memcpy(frame+y*66+22,cb_connection_right[pending]+y*44,44);
 }
 icon(frame,state<=1?0:1,328);
}
static void header(uint8_t *frame,unsigned flags){
 cb_status_bar_t v=candidate;memset(frame,0xff,98*66);
 if(!flags)for(unsigned y=0;y<32;y++)for(unsigned x=0;x<120;x++)if(!(cb_status_brand[y*15+x/8]&(0x80u>>(x%8))))dot(frame,40+x,28+y,true);
 if(!(flags&CB_THEME_CLOCK)){const char *clock=v.clock[0]?v.clock:"--:--";cb_ui_ascii_text(frame,clock,(528-(unsigned)strlen(clock)*16)/2,34);}
 if(cb_cloud_ui_battery_percent()&&(!flags||(flags&CB_THEME_PERCENT))&&v.power_known&&v.battery&&v.percent>=0){char n[16];snprintf(n,sizeof(n),"%d%%",v.percent);cb_ui_ascii_text(frame,n,432-(unsigned)strlen(n)*16,34);}
 for(unsigned y=29;y<55;y++)for(unsigned x=448;x<490;x++)if(y<32||y>=52||x<451||x>=487)dot(frame,x,y,true);
 for(unsigned y=36;y<48;y++)for(unsigned x=490;x<494;x++)dot(frame,x,y,true);
 if(v.power_known&&v.battery&&v.percent>=0)for(unsigned y=35;y<49;y++)for(unsigned x=454;x<454+(unsigned)v.percent*30/100;x++)dot(frame,x,y,true);
 if(!v.power_known||(v.battery&&v.percent<0)){for(unsigned x=461;x<478;x++)dot(frame,x,42,true);}
 if(v.usb&&(!v.battery||v.charging)){
  /* Charge mark lives inside the battery, with a white knockout on filled ink. */
  for(unsigned y=33;y<51;y++)for(unsigned x=461;x<479;x++)dot(frame,x,y,false);
  for(unsigned y=34;y<50;y++)for(unsigned x=463;x<477;x++)if((y<43&&x>=471-(y-34)&&x<474)||(y>=41&&x>=466&&x<477-(y-41)))dot(frame,x,y,true);
 }
 if(!flags)for(unsigned x=40;x<488;x++)for(unsigned y=79;y<80;y++)dot(frame,x,y,true);
}
void cb_status_bar_frame(uint8_t *frame){if(frame)header(frame,0);}
static void clock_body(uint8_t *frame,unsigned top){
 memset(frame+top*66,0xff,188*66);
 const char *clock=candidate.clock[0]?candidate.clock:"--:--";
 uint8_t digit[104*8];
 for(unsigned i=0;i<5;i++){
  unsigned glyph=clock[i]>='0'&&clock[i]<='9'?(unsigned)(clock[i]-'0'):clock[i]==':'?10:11;
  unsigned offset=cb_clock_digits_offset[glyph],end=cb_clock_digits_offset[glyph+1];
  if(cb_bitmap_rle(digit,sizeof(digit),cb_clock_digits+offset,end-offset))
   for(unsigned y=0;y<104;y++)memcpy(frame+(top+16+y)*66+13+i*8,digit+y*8,8);
 }
#ifndef CB_BOARD_V3_NON_TOUCH
 if(candidate.clock[5]=='Z')cb_ui_ascii_text(frame,"UTC",440,top+92);
#endif
 if(candidate.date[0]){
  cb_ui_ascii_text(frame,candidate.date,136,top+154);
  if(candidate.weekday>=0)for(unsigned y=0;y<28;y++)for(unsigned x=0;x<64;x++)
   if(!(cb_clock_weekdays[candidate.weekday][y*8+x/8]&(0x80u>>(x%8))))dot(frame,328+x,top+148+y,true);
 }
}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_status_bar_wake_hint(uint8_t *frame){
 /* Center slot of the compact physical footer, between pending audio and Wi-Fi. */
 for(unsigned row=0;row<24;row++)for(unsigned byte=0;byte<12;byte++)
  frame[(752+row)*66+27+byte]&=cb_status_wake_hint[0][row*12+byte];
}
#endif
void cb_status_bar_theme(uint8_t *frame,unsigned flags){
 if(!frame||!(flags&3))return;
 header(frame,flags);
 if(flags&CB_THEME_CLOCK)clock_body(frame,112);
 if(flags&CB_THEME_COVER){
  memset(frame+744*66,0xff,48*66);
  unsigned label=candidate.usb?1:0;
  for(unsigned y=0;y<24;y++)for(unsigned x=0;x<112;x++)if(!(cb_cover_labels[label][y*14+x/8]&(0x80u>>(x%8))))dot(frame,208+x,752+y,true);
 }
}
void cb_status_bar_usb_locked(cJSON *out){
 cJSON_AddNumberToObject(out,"deskThemeVersion",1);
 if(sampled)cJSON_AddNumberToObject(out,"powerSampleAgeMs",(double)(cb_now()-last_sample));else cJSON_AddNullToObject(out,"powerSampleAgeMs");
 if(power_on_source>=0)cJSON_AddNumberToObject(out,"pmicPowerOnSource",power_on_source);else cJSON_AddNullToObject(out,"pmicPowerOnSource");
 if(power_off_source>=0)cJSON_AddNumberToObject(out,"pmicPowerOffSource",power_off_source);else cJSON_AddNullToObject(out,"pmicPowerOffSource");
 cJSON_AddBoolToObject(out,"powerKnown",candidate.power_known);cJSON_AddBoolToObject(out,"usbPowerPresent",candidate.usb);
 cJSON_AddBoolToObject(out,"batteryPresent",candidate.battery);cJSON_AddBoolToObject(out,"batteryCharging",candidate.charging);
 if(candidate.percent>=0)cJSON_AddNumberToObject(out,"batteryPercent",candidate.percent);else cJSON_AddNullToObject(out,"batteryPercent");
 if(cb_utc_offset_known)cJSON_AddNumberToObject(out,"utcOffsetMinutes",cb_utc_offset_minutes);else cJSON_AddNullToObject(out,"utcOffsetMinutes");
}

/* Keep producers/cache in canonical coordinates. Only the final panel copy
 * moves; reverse this once before retaining the canvas for the next refresh. */
void cb_status_bar_restore_canvas(uint8_t *frame){
 if(!frame)return;
 memmove(frame+98*66,frame+32*66,694*66);
 memset(frame,0xff,98*66);
}
static void bottom_text(uint8_t *frame,const char *text,unsigned left){
 for(;*text;text++,left+=16){
  unsigned c=(unsigned char)*text;if(c<32||c>126)continue;
  for(unsigned y=0;y<28;y++)for(unsigned x=0;x<16;x++)if(!(cb_bottom_ascii[c-32][y*2+x/8]&(0x80u>>(x%8))))dot(frame,left+x,752+y,true);
 }
}
void cb_status_bar_compact_content(uint8_t *frame){
 memmove(frame+32*66,frame+98*66,694*66);
 memset(frame,0xff,32*66);memset(frame+726*66,0xff,66*66);
}
void cb_status_bar_compact(uint8_t *frame,int state,unsigned pending,unsigned flags){
 if(!frame)return;
 cb_status_bar_compact_content(frame);
 for(unsigned x=40;x<488;x++)dot(frame,x,744,true);
 cb_status_bar_t v=candidate;
 if(!(flags&CB_THEME_CLOCK))bottom_text(frame,v.clock[0]?v.clock:"--:--",40);
 /* Pending audio is conditional; idle content needs no connection sentence. */
 if(pending){
  for(unsigned y=758;y<775;y++)for(unsigned x=156;x<158;x++)dot(frame,x,y,true);
  for(unsigned d=0;d<6;d++){dot(frame,156-d,758+d,true);dot(frame,157+d,758+d,true);}
  char number[2]={(char)(pending<4?'0'+pending:'!'),0};bottom_text(frame,number,172);
 }
 const bool percent=cb_cloud_ui_battery_percent()&&v.power_known&&v.battery&&v.percent>=0&&v.percent<=100;
#ifdef CB_BOARD_V3_NON_TOUCH
 const unsigned wifi_x=percent?336:416,battery_x=448,percent_right=432;
#else
 const unsigned wifi_x=348,battery_x=448,percent_right=432;
#endif
 unsigned wifi=state>CB_CONNECTION_WIFI_CONNECTING?1:0;
 for(unsigned y=0;y<20;y++)for(unsigned x=0;x<24;x++)if(!(cb_bottom_wifi[wifi][y*3+x/8]&(0x80u>>(x%8))))dot(frame,wifi_x+x,755+y,true);
 if(percent){char n[16];snprintf(n,sizeof(n),"%d%%",v.percent);bottom_text(frame,n,percent_right-(unsigned)strlen(n)*16);}
 for(unsigned y=756;y<776;y++)for(unsigned x=0;x<36;x++)if(y<758||y>=774||x<2||x>=34)dot(frame,battery_x+x,y,true);
 for(unsigned y=762;y<770;y++)for(unsigned x=36;x<40;x++)dot(frame,battery_x+x,y,true);
 if(v.power_known&&v.battery&&v.percent>=0)for(unsigned y=760;y<772;y++)for(unsigned x=4;x<4+(unsigned)v.percent*28/100;x++)dot(frame,battery_x+x,y,true);
 if(!v.power_known||(v.battery&&v.percent<0))for(unsigned x=12;x<25;x++)dot(frame,battery_x+x,766,true);
 if(v.usb&&(!v.battery||v.charging)){
  for(unsigned y=758;y<774;y++)for(unsigned x=11;x<27;x++)dot(frame,battery_x+x,y,false);
  for(unsigned y=759;y<773;y++)for(unsigned x=12;x<26;x++)if((y<767&&x>=20-(y-759)&&x<23)||(y>=765&&x>=15&&x<26-(y-765)))dot(frame,battery_x+x,y,true);
 }
}
