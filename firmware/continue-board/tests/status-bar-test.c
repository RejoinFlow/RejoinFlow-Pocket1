#ifdef CB_BOARD_V3_NON_TOUCH
#define cb_cloud_ui_battery_percent status_bar_test_battery_percent
#endif
#include "../main/status_bar.c"
#ifdef CB_BOARD_V3_NON_TOUCH
#undef cb_cloud_ui_battery_percent
static bool show_battery_percent=true;
bool status_bar_test_battery_percent(void){return show_battery_percent;}
atomic_bool cb_record_stop,cb_display_busy;
int cb_selected;
cb_page_t cb_displayed;
bool cb_display_home_capture_locked(void){return false;}
bool cb_display_sparks_capture_locked(void){return false;}
#endif
#include "connection_feedback.h"
#include <assert.h>
#include <stdlib.h>
SemaphoreHandle_t cb_lock;
bool cb_time_known,cb_utc_offset_known;
int cb_utc_offset_minutes;
uint64_t cb_unix_ms,cb_sync_ms;
atomic_bool cb_record_active;
static uint64_t clock_ms=1000;
static uint8_t status=0x20,direction=0,percent=50;
static unsigned reads;
static bool io_ok=true;
uint64_t cb_now(void){return clock_ms;}
bool cb_power_shutting_down(void){return false;}
bool cb_read(uint8_t a,uint8_t r,uint8_t *v,size_t n){
 assert(a==0x34&&n==1&&(r==0||r==1||r==0xa4||r==0x20||r==0x21));reads++;
 if(!io_ok)return false;
 *v=r==0?status:r==1?direction:r==0x20?4:r==0x21?8:percent;return true;
}
static void write_preview(const char *name,const uint8_t *frame){
 const char *folder=getenv("CB_STATUS_PREVIEW");if(!folder)return;char path[512];snprintf(path,sizeof(path),"%s/%s.pgm",folder,name);
 FILE *f=fopen(path,"wb");assert(f);fprintf(f,"P5\n528 792\n255\n");
 for(unsigned i=0;i<528*792;i++){unsigned char v=(frame[i/8]&(0x80u>>(i%8)))?255:0;assert(fwrite(&v,1,1,f)==1);}fclose(f);
}
static void preview(const char *name,const uint8_t *source){
 uint8_t *copy=malloc(CB_FRAME_BYTES);assert(copy);memcpy(copy,source,CB_FRAME_BYTES);
 cb_status_bar_compact(copy,CB_CONNECTION_ONLINE,0,0);write_preview(name,copy);free(copy);
}
static void compact_test(void){
 uint8_t guarded[CB_FRAME_BYTES+2],original[CB_FRAME_BYTES];
 for(unsigned i=0;i<CB_FRAME_BYTES;i++)original[i]=(uint8_t)(i*37+i/66);
 memset(guarded,0xa5,sizeof(guarded));memcpy(guarded+1,original,CB_FRAME_BYTES);
 cb_status_bar_compact(guarded+1,CB_CONNECTION_ONLINE,2,0);
 assert(guarded[0]==0xa5&&guarded[CB_FRAME_BYTES+1]==0xa5);
 assert(!memcmp(guarded+1+32*66,original+98*66,694*66));
 unsigned ink=0;for(unsigned i=752*66;i<CB_FRAME_BYTES;i++)ink+=guarded[i+1]!=255;assert(ink>0);
 cb_status_bar_restore_canvas(guarded+1);assert(!memcmp(guarded+1+98*66,original+98*66,694*66));
 cb_status_bar_compact(guarded+1,CB_CONNECTION_UNPAIRED,3,0);
 assert(!memcmp(guarded+1+32*66,original+98*66,694*66));
 memcpy(guarded+1,original,CB_FRAME_BYTES);cb_status_bar_compact(guarded+1,CB_CONNECTION_WAITING,0,0);
 assert(!memcmp(guarded+1+32*66,original+98*66,694*66));
 puts("PASS compact bottom status: all 694 canonical content rows preserved by reversible translation, guarded bounds and repeated refresh");
}
static int ink_center_y(const uint8_t *frame,unsigned left,unsigned right){
 int top=792,bottom=-1;for(unsigned y=752;y<781;y++)for(unsigned x=left;x<right;x++)if(!(frame[y*66+x/8]&(0x80u>>(x%8)))){if((int)y<top)top=(int)y;if((int)y>bottom)bottom=(int)y;}
 assert(bottom>=top);return top+bottom; /* twice center, no rounding */
}
#ifdef CB_BOARD_V3_NON_TOUCH
static void v3_compact_test(uint8_t *frame){
 write_preview("v3-status-charging",frame);
 cb_status_bar_t original=candidate;
 candidate.charging=false;candidate.usb=false;
 cb_status_bar_compact(frame,CB_CONNECTION_ONLINE,0,0);
 write_preview("v3-status-normal",frame);
 uint8_t battery[20*5];
 for(unsigned y=756;y<776;y++)memcpy(battery+(y-756)*5,frame+y*66+56,5);
 show_battery_percent=false;
 cb_status_bar_compact(frame,CB_CONNECTION_ONLINE,0,CB_THEME_CLOCK);
 assert(abs(ink_center_y(frame,416,440)-ink_center_y(frame,448,488))<=2);
 for(unsigned y=752;y<780;y++){
  for(unsigned byte=5;byte<17;byte++)assert(frame[y*66+byte]==255);
  for(unsigned byte=42;byte<52;byte++)assert(frame[y*66+byte]==255);
 }
 for(unsigned y=756;y<776;y++)assert(!memcmp(battery+(y-756)*5,frame+y*66+56,5));
 show_battery_percent=true;
 cb_status_bar_compact(frame,CB_CONNECTION_WIFI_CONNECTING,2,0);
 write_preview("v3-status-pending",frame);
 candidate.clock[0]=0;
 cb_status_bar_compact(frame,CB_CONNECTION_WIFI_CONNECTING,0,0);
 write_preview("v3-status-wait",frame);
 candidate=original;
 puts("PASS V3 footer: one clock, Wi-Fi then percent then fixed battery, percent preference and duplicate clock suppression");
}
#endif
int main(void){
 compact_test();
 cb_status_bar_poll();assert(candidate.power_known&&candidate.usb&&!candidate.battery&&candidate.percent==-1&&reads==3&&!candidate.clock[0]);
 assert(power_on_source==4&&power_off_source==8);
 cJSON *diagnostic=cJSON_CreateObject();cb_status_bar_usb_locked(diagnostic);
 assert(cJSON_GetObjectItemCaseSensitive(diagnostic,"pmicPowerOnSource")->valueint==4);
 assert(cJSON_GetObjectItemCaseSensitive(diagnostic,"pmicPowerOffSource")->valueint==8);cJSON_Delete(diagnostic);
 cb_status_bar_shown_locked();assert(!cb_status_bar_due());
 cb_time_known=true;cb_unix_ms=1792368000000ULL;cb_sync_ms=clock_ms;cb_utc_offset_known=true;cb_utc_offset_minutes=480;
 cb_status_bar_poll();assert(!strcmp(candidate.clock,"08:00")&&reads==3&&cb_status_bar_due());
 cb_status_bar_shown_locked();clock_ms+=1000;cb_status_bar_poll();assert(!cb_status_bar_due());
 clock_ms+=59000;cb_status_bar_poll();assert(!strcmp(candidate.clock,"08:01")&&cb_status_bar_due());
 puts("PASS status bar: USB without battery remains distinct from zero percent; calibrated minute changes once, no seconds refresh");
 cb_utc_offset_minutes=-60;cb_status_bar_poll();assert(!strcmp(candidate.clock,"23:01"));
 cb_utc_offset_known=false;cb_status_bar_poll();
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(!candidate.clock[0]&&!candidate.date[0]&&candidate.weekday==-1&&!cb_status_bar_clock_only_locked());
 cb_utc_offset_known=true;cb_utc_offset_minutes=0;
 cb_status_bar_poll();assert(!strcmp(candidate.clock,"00:01"));
#else
 assert(!strcmp(candidate.clock,"00:01Z"));
#endif
 cb_utc_offset_known=true;cb_utc_offset_minutes=480;
 status=0x28;direction=0x20;percent=76;clock_ms+=10000;cb_status_bar_poll();assert(candidate.battery&&candidate.charging&&candidate.percent==76);
 const char *content_path=getenv("CB_CONTENT_PREVIEW");
 if(content_path){
  uint8_t content[CB_FRAME_BYTES],copy[CB_FRAME_BYTES];FILE *input=fopen(content_path,"rb");assert(input);
  assert(fread(content,1,sizeof(content),input)==sizeof(content));assert(fgetc(input)==EOF);fclose(input);
  cb_status_bar_frame(content);cb_status_bar_connection(content,CB_CONNECTION_ONLINE,0);
  write_preview("status-note-before",content);preview("status-note",content);
  cb_status_bar_t original=candidate;candidate.clock[0]=0;
  memcpy(copy,content,sizeof(copy));cb_status_bar_compact(copy,CB_CONNECTION_UNPAIRED,1,0);write_preview("status-note-wait",copy);
#ifndef CB_BOARD_V3_NON_TOUCH
  strcpy(candidate.clock,"00:01Z");memcpy(copy,content,sizeof(copy));cb_status_bar_compact(copy,CB_CONNECTION_ONLINE,0,0);write_preview("status-note-utc",copy);
#endif
  candidate=original;
 }
 uint8_t guard[CB_FRAME_BYTES+2];memset(guard,0x55,sizeof(guard));cb_status_bar_frame(guard+1);
 assert(guard[0]==0x55&&guard[CB_FRAME_BYTES+1]==0x55);

 for(unsigned i=98*66;i<CB_FRAME_BYTES;i++)assert(guard[i+1]==0x55);
 uint8_t frame[CB_FRAME_BYTES];cb_builtin_frame(frame,CB_HOME,(cb_connection_view_t){.pending=0,.recording_ready=true});
 cb_connection_frame(frame,(cb_connection_view_t){.state=CB_CONNECTION_ONLINE,.pending=0});preview("status-home",frame);
 cb_connection_frame(frame,(cb_connection_view_t){.state=CB_CONNECTION_ONLINE,.pending=0});cb_standby_frame(frame);cb_status_bar_theme(frame,CB_THEME_CLOCK|CB_THEME_PERCENT|CB_THEME_COVER);cb_status_bar_connection(frame,CB_CONNECTION_ONLINE,0);preview("status-standby",frame);
 uint8_t menu_preview[CB_FRAME_BYTES];
 const char *menu_names[]={"MENU MAIN 0","MENU AI 0","MENU MORE 0"};
 const char *image_names[]={"status-menu-main","status-menu-ai","status-menu-more"};
 for(unsigned i=0;i<3;i++){
  cb_builtin_frame(menu_preview,CB_INSPIRATION,(cb_connection_view_t){.recording_ready=true});
  cb_connection_frame(menu_preview,(cb_connection_view_t){.state=CB_CONNECTION_ONLINE});
  cb_feedback_frame(menu_preview,menu_names[i]);preview(image_names[i],menu_preview);
 }
 uint8_t aligned[CB_FRAME_BYTES];memset(aligned,255,sizeof(aligned));cb_status_bar_compact(aligned,CB_CONNECTION_ONLINE,0,0);
#ifdef CB_BOARD_V3_NON_TOUCH
 assert(abs(ink_center_y(aligned,336,360)-ink_center_y(aligned,448,488))<=2);
#else
 assert(abs(ink_center_y(aligned,348,372)-ink_center_y(aligned,448,488))<=2);
#endif
 assert(abs(ink_center_y(aligned,384,432)-ink_center_y(aligned,448,488))<=2);
 assert(abs(ink_center_y(aligned,40,136)-ink_center_y(aligned,448,488))<=2);
#ifdef CB_BOARD_V3_NON_TOUCH
 v3_compact_test(aligned);
#endif
 memset(guard,0x55,sizeof(guard));cb_status_bar_theme(guard+1,CB_THEME_CLOCK|CB_THEME_PERCENT);
 assert(guard[0]==0x55&&guard[CB_FRAME_BYTES+1]==0x55);
 for(unsigned i=300*66;i<CB_FRAME_BYTES;i++)assert(guard[i+1]==0x55); /* task/art pixels untouched */
 uint8_t connected[CB_FRAME_BYTES];memcpy(connected,frame,sizeof(frame));
 cb_status_bar_theme(frame,CB_THEME_IMAGE|CB_THEME_PERCENT);cb_status_bar_connection(frame,CB_CONNECTION_ONLINE,3);
 memcpy(connected,frame,sizeof(frame));cb_status_bar_connection(frame,CB_CONNECTION_ONLINE,0);assert(memcmp(connected,frame,28*66));assert(!memcmp(connected+28*66,frame+28*66,sizeof(frame)-28*66));
 preview("status-image",frame);
 assert(cJSON_GetObjectItemCaseSensitive((diagnostic=cJSON_CreateObject()),"deskThemeVersion")==NULL);cb_status_bar_usb_locked(diagnostic);assert(cJSON_GetObjectItemCaseSensitive(diagnostic,"deskThemeVersion")->valueint==1);cJSON_Delete(diagnostic);
 cb_record_t r={0};strcpy(r.id,"abc12345-recording");strcpy(r.created_at,"2026-10-19T00:00:00Z");cb_record_ui_begin_locked(&r,"message");cb_record_ui_capturing();
 cb_record_ui_t u=cb_record_ui_snapshot();cb_record_ui_frame(frame,&u,false);if(u.phase==CB_UI_RECORDING)cb_record_ui_live_hint(frame,0);cb_connection_frame(frame,(cb_connection_view_t){.state=CB_CONNECTION_ONLINE,.pending=0});preview("status-recording",frame);
 cb_record_ui_state_locked("board_saved");u=cb_record_ui_snapshot();cb_record_ui_frame(frame,&u,false);if(u.phase==CB_UI_RECORDING)cb_record_ui_live_hint(frame,0);cb_connection_frame(frame,(cb_connection_view_t){.state=CB_CONNECTION_ONLINE,.pending=1});preview("status-saved",frame);
 puts("PASS status bar: timezone midnight and unknown offset handling; read-only battery/charge state; 98px header preserves connection/body boundaries");
 cb_status_bar_shown_locked();assert(!cb_status_bar_cover_due());
 percent=77;clock_ms+=10000;cb_status_bar_poll();assert(!cb_status_bar_cover_due());
 clock_ms+=20000;cb_status_bar_poll();assert(cb_status_bar_cover_due());cb_status_bar_shown_locked();
 status=8;direction=0;clock_ms+=10000;cb_status_bar_poll();assert(cb_status_bar_cover_due());cb_status_bar_shown_locked();
 percent=76;clock_ms+=60000;cb_status_bar_poll();assert(!cb_status_bar_cover_due());
 status=0x28;direction=0x20;clock_ms+=10000;cb_status_bar_poll();assert(cb_status_bar_cover_due());cb_status_bar_shown_locked();
 puts("PASS charge cover: insertion/removal refresh without a key, USB percentages coalesce, battery clock cannot wake screen");
 unsigned before=reads;cb_record_active=true;clock_ms+=10000;percent=10;cb_status_bar_poll();assert(reads==before&&candidate.percent==76);
 cb_record_active=false;percent=255;cb_status_bar_poll();assert(candidate.percent==-1);
 io_ok=false;clock_ms+=10000;cb_status_bar_poll();assert(!candidate.power_known&&candidate.percent==-1);
 clock_ms=cb_sync_ms+86400000;cb_status_bar_poll();assert(!candidate.clock[0]);
 assert(power_on_source==4&&power_off_source==8);
 puts("PASS status bar: recording suppresses PMIC polling, invalid/read-failed percentage unknown, stale clock explicitly uncalibrated");return 0;
}
