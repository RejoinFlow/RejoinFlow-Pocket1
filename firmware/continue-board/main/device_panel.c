#include "device_panel.h"
#include "board_ota.h"
#include "ambient_led.h"
#include "freertos/task.h"
#include "panel_transport.h"
#include "device_settings.h"
#ifdef CB_KEYBOARD_WRITING
#include "device_writing.h"
#endif
#include "hardware_diagnostics.h"
#include "imu.h"
#include "phone_setup.h"
#include "connection_feedback.h"
#include "books.h"
#include "cloud_config.h"
#include "power_control.h"
#include "power_idle.h"
#include "record_ui.h"
#include "bitmap_rle.h"
#include "frame_payload.h"
#include <panel.generated.h>
#include "esp_heap_caps.h"
#include "miniz.h"
#include "mbedtls/sha256.h"
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include <string.h>
#include "esp_system.h"
/* Only the worker performs HTTP/NVS. Keys and display exchange bounded snapshots. */
enum {NONE,LIST,FRAME,CONFIRM,RESULT,POLICY,CLOUD,LAN,WIFI,WIFI_COMMIT,LAN_OPEN,VERIFY,UPLOAD_POLICY};
enum {LOCATED=37,POSITION_CHANGED,UNCONFIRMED,NETWORK_WAIT,SOURCE_CHANGED,AUTH_REQUIRED,LIST_EXPIRED,SETUP_BUSY,PHONE_START_FAILED};
static int last_http_status;
static char handoff_error[48];
enum { HARDWARE_PANEL=5, HARDWARE_ENTRY=7 };
#ifdef CB_BOARD_V3_NON_TOUCH
enum { KEY_GUIDE_PANEL=6, KEY_GUIDE_ENTRY=8, SETTINGS_ROWS=10, SETTINGS_RESTART_Y=592 };
enum { FOCUS_PANEL=8 };
static unsigned key_guide_parent;
static cb_focus_session_t focus;
static unsigned focus_minute_shown,focus_lamp_shown;
#else
enum { SETTINGS_ROWS=9 };
#endif
static atomic_uint mode; /* 1 settings, 2 handoff, 3 phone, 4 Home menu, 5 diagnostics, 6 key guide */
#ifdef CB_KEYBOARD_WRITING
enum { WRITING_PANEL=7, WRITING_ENTRY=SETTINGS_ROWS-1 };
#endif
static unsigned diagnostics_parent;
static uint64_t next_imu_view;
static cb_imu_view_t drawn_imu;
#ifdef CB_BOARD_V3_NON_TOUCH
enum { DIAGNOSTICS_IMU_PERIOD_MS=1000, DIAGNOSTICS_OTHER_PERIOD_MS=2000, DIAGNOSTICS_INPUT_QUIET_MS=750 };
static uint64_t imu_after_navigation;
#endif
static bool home_has_original;
#ifdef CB_BOARD_V3_NON_TOUCH
typedef enum {UPLOAD_ENABLED,UPLOAD_PAUSED,UPLOAD_LOCAL,UPLOAD_FAULT} upload_policy_t;
static upload_policy_t drawn_upload_policy,requested_upload_policy;
static unsigned drawn_settings_pending;
static upload_policy_t settings_upload_policy(void){
 if(cb_settings_policy_fault())return UPLOAD_FAULT;
 if(cb_settings_local_only())return UPLOAD_LOCAL;
 return cb_settings_upload_paused()?UPLOAD_PAUSED:UPLOAD_ENABLED;
}
static unsigned settings_pending(void){return cb_storage_ready?atomic_load(&cb_pending):UINT32_MAX;}
#endif
static unsigned revision,shown,choice,count,page,job,label,generation,phone_revision,phone_drawn,phone_shown,retry_job;
static uint64_t deadline,next_poll,opened_at;
static unsigned preview_ms,visible_ms,uncertain_request;
static bool frame_ready,cloud_route,source_ready;
static char selection[33],thread[CB_ID],source_frame[CB_ID],source_revision[CB_REVISION],targets[32][CB_ID],chosen[CB_ID];
static cb_page_t source_page;
static uint8_t *pixels,*source_pixels;
static TaskHandle_t worker;
typedef struct {
 char id[33],thread[CB_ID],frame[CB_ID],revision[CB_REVISION],credential[65];
 char ids[32][CB_ID];
 uint8_t *pixels;
 unsigned count;
 bool picker;
 uint64_t valid_until;
} prepared_selection_t;
static prepared_selection_t *prepared;
static uint64_t next_prepare;
static bool prepared_matches_locked(const cb_page_t *source,const char *rev){
 return prepared&&prepared->valid_until>cb_now()&&cb_cloud_enabled()&&
   !strcmp(prepared->credential,cb_cloud_config()->token)&&!strcmp(prepared->frame,source->id)&&
   !strcmp(prepared->revision,rev)&&!strcmp(prepared->thread,source->thread_id);
}
/* Only prepared multi-target/manual choices can show immediately. The sole
   online shortcut is always rechecked by the server after the physical input. */
static bool use_prepared_locked(void){
 if(!prepared_matches_locked(&source_page,source_revision))return false;
 strcpy(selection,prepared->id);
 bool picker=prepared->picker;
 if(picker){memcpy(pixels,prepared->pixels,CB_FRAME_BYTES);memcpy(targets,prepared->ids,sizeof(targets));count=prepared->count;frame_ready=true;}
 prepared->valid_until=0;
 return picker;
}
static void changed_locked(void){revision++;cb_display_requested=cb_selected>=0||cb_builtin_request(cb_selected)||cb_selected==CB_READING?cb_selected:CB_BUILTIN_HOME;}
void cb_panel_diagnostics_changed_locked(void){if(mode==HARDWARE_PANEL)changed_locked();}
static bool imu_changed_locked(void){
 cb_imu_view_t latest;
 cb_imu_view_locked(&latest);
 bool changed=strcmp(latest.state,drawn_imu.state)||latest.ready!=drawn_imu.ready||latest.tilt!=drawn_imu.tilt;
 if(latest.tilt&&(fabs(latest.pitch-drawn_imu.pitch)>=3.0||fabs(latest.roll-drawn_imu.roll)>=3.0))changed=true;
 if(latest.ready)for(unsigned i=0;i<3&&!changed;i++)
  changed=fabs(latest.accel[i]-drawn_imu.accel[i])>=0.12||fabs(latest.gyro[i]-drawn_imu.gyro[i])>=6.0;
#ifdef CB_BOARD_V3_NON_TOUCH
 if(changed)drawn_imu=latest;
#endif
 return changed;
}
static void schedule_locked(unsigned next,unsigned text){job=next;label=text;changed_locked();if(worker)xTaskNotifyGive(worker);}
static void close_locked(void);
static bool home_readable_locked(void){
 if(!cb_display_valid||!cb_display_context_valid||!cb_display_revision[0]||cb_displayed.page!=CB_HOME||
    !cb_id_valid(cb_displayed.thread_id)||strcmp(cb_display_revision,cb_bundle.revision))return false;
 bool home=false,detail=false;
 for(unsigned i=0;i<cb_bundle.count;i++)if(!strcmp(cb_bundle.pages[i].thread_id,cb_displayed.thread_id)){
  if(!strcmp(cb_bundle.pages[i].id,cb_displayed.id)&&cb_bundle.pages[i].page==CB_HOME)home=true;
  if(cb_bundle.pages[i].detail==0)detail=true;
 }
 return home&&detail;
}
static bool home_open_locked(void){
 /* Browsing uses the frozen thread identity, never a title, first content row,
    cloud dispatch or Task action. A changed cache can only resolve that source. */
 for(unsigned i=0;cb_id_valid(source_page.thread_id)&&i<cb_bundle.count;i++)if(cb_bundle.pages[i].detail==0&&
    !strcmp(cb_bundle.pages[i].thread_id,source_page.thread_id)){
  cb_record_ui_browse_locked();cb_selected=(int)i;cb_notice[0]=0;close_locked();return true;
 }
 label=35;changed_locked();return false;
}
bool cb_panel_active(void){return atomic_load(&mode)!=0;}
bool cb_panel_handoff_active(void){return atomic_load(&mode)==2;}
unsigned cb_panel_revision(void){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(mode==HARDWARE_PANEL&&shown==revision&&!cb_record_active&&!cb_display_busy){
  const uint64_t now=cb_now();
#ifdef CB_BOARD_V3_NON_TOUCH
  if(now>=next_imu_view&&now>=imu_after_navigation){
   next_imu_view=now+(choice==CB_DIAG_IMU?DIAGNOSTICS_IMU_PERIOD_MS:DIAGNOSTICS_OTHER_PERIOD_MS);
   if(imu_changed_locked())revision++;
  }
#else
  if(choice==CB_DIAG_IMU&&now>=next_imu_view){
   next_imu_view=now+2500;
   if(imu_changed_locked())changed_locked();
  }
#endif
 }
#ifdef CB_BOARD_V3_NON_TOUCH
 if(mode==FOCUS_PANEL&&shown==revision&&!cb_display_busy){
  cb_focus_update(&focus,cb_now());
  const unsigned minute=(unsigned)((cb_focus_remaining(&focus,cb_now())+59999u)/60000u);
  if(minute!=focus_minute_shown||cb_ambient_reading_level()!=focus_lamp_shown)revision++;
 }
 if((mode==1||mode==4)&&job!=UPLOAD_POLICY&&shown==revision&&
    (drawn_settings_pending!=settings_pending()||drawn_upload_policy!=settings_upload_policy()))revision++;
#endif
 unsigned v=mode?revision:0;xSemaphoreGive(cb_lock);return v;
}
bool cb_panel_capture_context(cb_context_t *out){xSemaphoreTake(cb_lock,portMAX_DELAY);bool ok=mode==2&&cb_id_valid(source_page.thread_id);if(ok){*out=source_page.context;strcpy(out->thread_id,source_page.thread_id);if(!out->kind[0])strcpy(out->kind,"inspiration");strcpy(out->frame_id,source_frame);strcpy(out->revision,source_revision);}xSemaphoreGive(cb_lock);return ok;}
void cb_panel_status_locked(cJSON *out){
 if(opened_at){cJSON *timing=cJSON_AddObjectToObject(out,"handoffTiming");cJSON_AddNumberToObject(timing,"requestMs",preview_ms);cJSON_AddNumberToObject(timing,"visibleMs",visible_ms);}
 if(mode!=2)return;
 cJSON *state=cJSON_AddObjectToObject(out,"handoffState");cJSON_AddNumberToObject(state,"phase",job);cJSON_AddNumberToObject(state,"httpStatus",last_http_status);cJSON_AddStringToObject(state,"errorCode",handoff_error);
 cJSON *target=cJSON_AddObjectToObject(out,"handoffTarget");cJSON_AddStringToObject(target,"selectionId",selection);cJSON_AddStringToObject(target,"threadId",thread);cJSON_AddStringToObject(target,"frameId",source_frame);cJSON_AddStringToObject(target,"bundleRevision",source_revision);}
void cb_panel_input_status_locked(cJSON *out){
 cJSON_AddNumberToObject(out,"panelMode",mode);cJSON_AddNumberToObject(out,"choice",choice);
 cJSON_AddNumberToObject(out,"revision",revision);cJSON_AddNumberToObject(out,"shownRevision",shown);
}
static void close_locked(void){
 if(mode==2&&cb_action_notice(cb_notice))cb_notice[0]=0;
 mode=0;generation++;job=retry_job=uncertain_request=NONE;frame_ready=source_ready=false;changed_locked();
 if(worker)xTaskNotifyGive(worker);
}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_panel_focus_open(void){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(!mode&&!cb_record_active&&!cb_rec_pressed&&!cb_audio_unsaved&&!cb_reconfiguring&&!cb_power_shutting_down()){
  mode=FOCUS_PANEL;generation++;job=NONE;choice=0;
  changed_locked();
 }
 xSemaphoreGive(cb_lock);
 cb_display_notify();
}
#endif
static unsigned settings_rows_locked(void){
 unsigned rows=SETTINGS_ROWS+(mode==4&&(unsigned)home_has_original);
#ifdef CB_KEYBOARD_WRITING
 if(mode==4)++rows;
#endif
 return rows;
}
void cb_panel_cancel(void){xSemaphoreTake(cb_lock,portMAX_DELAY);if(mode)close_locked();xSemaphoreGive(cb_lock);}
void cb_panel_handoff(const cb_page_t *source,const char *rev){
 if(!worker||!source||!cb_id_valid(source->thread_id)||!rev||strlen(rev)>=CB_REVISION)return;
 char receiver_owner[65];bool has_receiver=cb_network_owner(receiver_owner);memset(receiver_owner,0,sizeof(receiver_owner));
 xSemaphoreTake(cb_lock,portMAX_DELAY);generation++;mode=2;opened_at=cb_now();preview_ms=visible_ms=0;choice=page=0;count=0;frame_ready=false;retry_job=NONE;cloud_route=cb_cloud_enabled();source_page=*source;strcpy(thread,source->thread_id);strcpy(source_frame,source->id);strcpy(source_revision,rev);cb_id(selection);chosen[0]=0;deadline=cb_now()+20000;
 uncertain_request=NONE;
 last_http_status=0;handoff_error[0]=0;
 source_ready=source_pixels&&cb_display_copy_handoff_locked(source_pixels,source,rev);
 cb_record_ui_browse_locked();if(cb_action_notice(cb_notice))cb_notice[0]=0;
 if(cloud_route){if(use_prepared_locked())schedule_locked(NONE,0);else schedule_locked(LIST,8);}else{count=has_receiver?1:0;schedule_locked(has_receiver?LAN_OPEN:NONE,has_receiver?10:22);}
 xSemaphoreGive(cb_lock);cb_pm_activity();cb_display_activity();
}
bool cb_panel_key(const char *key,bool held,bool remote){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 bool active=mode!=0;
 if(remote){xSemaphoreGive(cb_lock);return active;}
 if(!active){
  bool home=cb_display_home_shown_locked()||cb_selected==CB_BUILTIN_HOME||(cb_display_valid&&cb_displayed.page==CB_HOME&&cb_selected>=0&&
       (unsigned)cb_selected<cb_bundle.count&&cb_bundle.pages[cb_selected].page==CB_HOME);
  bool opens_home=!strcmp(key,"action");
#ifndef CB_BOARD_V3_NON_TOUCH
  opens_home=opens_home||!strcmp(key,"back");
#endif
  if(opens_home&&!held&&home&&!cb_record_active){
   /* A pending Home paint is not an invitation to open its older original. */
   if(cb_display_busy||cb_display_requested!=-1){xSemaphoreGive(cb_lock);return true;}
#ifdef CB_BOARD_V3_NON_TOUCH
   if(!cb_display_home_shown_locked()||cb_audio_unsaved){xSemaphoreGive(cb_lock);return true;}
#endif
   home_has_original=home_readable_locked();
#ifndef CB_BOARD_V3_NON_TOUCH
   if(!strcmp(key,"action")&&home_has_original&&cb_panel_note_source(&cb_displayed)){
    cb_page_t frozen=cb_displayed;char rev[CB_REVISION];strcpy(rev,cb_display_revision);
    bool is_note=false;
    for(unsigned i=0;i<cb_bundle.count;i++)if(cb_bundle.pages[i].detail==0&&!strcmp(cb_bundle.pages[i].thread_id,frozen.thread_id)){is_note=cb_panel_note_source(&cb_bundle.pages[i]);break;}
    if(is_note){xSemaphoreGive(cb_lock);cb_panel_handoff(&frozen,rev);return true;}
   }
#endif
   mode=4;generation++;choice=0;frame_ready=false;
   if(home_has_original)source_page=cb_displayed;
   cb_record_ui_browse_locked();
   schedule_locked(NONE,0);active=true;
  }
  xSemaphoreGive(cb_lock);return active;
 }
#ifdef CB_BOARD_V3_NON_TOUCH
 if(mode==FOCUS_PANEL){
  const bool back=!strcmp(key,"back"),action=!strcmp(key,"action");
  const int direction=!strcmp(key,"left")?-1:!strcmp(key,"right")?1:0;
  if(!held&&back)close_locked();
  else if(!held&&direction){choice=(choice+4+direction)%4;changed_locked();}
  else if(!held&&action&&!cb_display_busy&&shown==revision){
   cb_focus_update(&focus,cb_now());
   if(choice==0)cb_ambient_set_reading((cb_ambient_reading_level()+1)%3);
   else if(choice==1&&!focus.ends&&!focus.paused)focus.length=(focus.length+1)%3;
   else if(choice==2)cb_focus_toggle(&focus,cb_now());
   else if(choice==3)cb_focus_stop(&focus);
   changed_locked();
  }
  xSemaphoreGive(cb_lock);cb_display_notify();return true;
 }
#ifdef CB_KEYBOARD_WRITING
 if(mode==WRITING_PANEL){
  if((!strcmp(key,"back")&&!held)||(!cb_display_busy&&shown==revision)){
   cb_writer_key_locked(key,held);
   revision++;
   if(worker)xTaskNotifyGive(worker);
  }
  xSemaphoreGive(cb_lock);cb_display_notify();return true;
 }
#endif
 if(mode==KEY_GUIDE_PANEL){
  if(!held&&(!strcmp(key,"back")||!strcmp(key,"power"))){
   mode=key_guide_parent;
   changed_locked();
  }
  xSemaphoreGive(cb_lock);return true;
 }
#endif
 if(mode==HARDWARE_PANEL){
  if(!strcmp(key,"back")){
   mode=diagnostics_parent;
   choice=HARDWARE_ENTRY+(mode==4&&home_has_original);
   changed_locked();
#ifdef CB_BOARD_V3_NON_TOUCH
  }else if(!held&&(!strcmp(key,"left")||!strcmp(key,"right"))){
   const unsigned step=!strcmp(key,"left")?CB_DIAG_ROWS-1:1;
   choice=(choice+step)%CB_DIAG_ROWS;
   /* Movement is safe before the new row is shown. The next frame will
      sample the latest choice; Action still needs its exact shown revision. */
   imu_after_navigation=cb_now()+DIAGNOSTICS_INPUT_QUIET_MS;
   revision++;
   xSemaphoreGive(cb_lock);cb_display_notify();return true;
  }else if(!held&&!cb_display_busy&&shown==revision&&!strcmp(key,"action")){
   cb_diagnostics_action_locked((cb_diag_row_t)choice);changed_locked();
#else
  }else if(!held&&!cb_display_busy&&shown==revision){
   if(!strcmp(key,"left")){choice=(choice+CB_DIAG_ROWS-1)%CB_DIAG_ROWS;changed_locked();}
   else if(!strcmp(key,"right")){choice=(choice+1)%CB_DIAG_ROWS;changed_locked();}
   else if(!strcmp(key,"action")){cb_diagnostics_action_locked((cb_diag_row_t)choice);changed_locked();}
#endif
  }
  xSemaphoreGive(cb_lock);return true;
 }
 if(!strcmp(key,"back")||!strcmp(key,"power")){close_locked();xSemaphoreGive(cb_lock);return true;}
 /* A handoff is a temporary surface. Keep the established column gesture
    available even while HTTP or a frame is pending. Settings/phone stay modal. */
 if((mode==2||mode==4)&&held&&(!strcmp(key,"left")||!strcmp(key,"right"))){close_locked();xSemaphoreGive(cb_lock);return false;}
 int direction=!strcmp(key,"left")?-1:!strcmp(key,"right")?1:0;
#ifdef CB_BOARD_V3_NON_TOUCH
 if(mode==4&&direction&&!held&&job==NONE&&!retry_job){
  unsigned size=settings_rows_locked();
  choice=(choice+size+direction)%size;
  /* The display paints only the newest panel revision. No Home read or
     action follows from a selection that has yet to finish on the glass. */
  label=0;revision++;
  xSemaphoreGive(cb_lock);cb_display_notify();return true;
 }
#endif
 if(held||cb_display_busy||shown!=revision||job==LIST||job==FRAME||job==CONFIRM||job==POLICY||job==UPLOAD_POLICY||job==CLOUD||job==LAN||job==WIFI||job==WIFI_COMMIT){xSemaphoreGive(cb_lock);return true;}
 if(mode==3){if(!strcmp(key,"action")&&phone_shown&&cb_phone_setup_confirmable_locked())schedule_locked(WIFI_COMMIT,29);xSemaphoreGive(cb_lock);return true;}
 if(direction&&retry_job){xSemaphoreGive(cb_lock);return true;}
 if(direction&&job!=RESULT){unsigned size=mode==1||mode==4?settings_rows_locked():count;if(size){choice=(choice+size+direction)%size;if(mode==2&&cloud_route&&page!=choice/8){page=choice/8;frame_ready=false;deadline=cb_now()+20000;schedule_locked(FRAME,9);}else{label=0;changed_locked();}}}
 else if(!strcmp(key,"action")){
  if(mode==4&&home_has_original&&choice==0)(void)home_open_locked();
  else if(mode==1||mode==4){
   unsigned selected=choice-(mode==4&&(unsigned)home_has_original);
#ifdef CB_KEYBOARD_WRITING
   if(mode==4&&selected==WRITING_ENTRY){
    if(!worker||cb_rec_pressed||cb_audio_unsaved||cb_reconfiguring||
       cb_phone_setup_active()||cb_writer_busy()){
     label=SETUP_BUSY;changed_locked();
    }else{
     cb_writer_open_locked();
     mode=WRITING_PANEL;
     schedule_locked(NONE,0);
    }
    xSemaphoreGive(cb_lock);return true;
   }
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
   if(selected==KEY_GUIDE_ENTRY){
    key_guide_parent=mode;
    mode=KEY_GUIDE_PANEL;
    changed_locked();
   }else
#endif
   if(selected==HARDWARE_ENTRY){
    diagnostics_parent=mode;mode=HARDWARE_PANEL;choice=CB_DIAG_IMU;
#ifdef CB_BOARD_V3_NON_TOUCH
    cb_imu_view_locked(&drawn_imu);
    imu_after_navigation=0;
    next_imu_view=cb_now()+DIAGNOSTICS_IMU_PERIOD_MS;
#else
    next_imu_view=0;
#endif
    changed_locked();
   }else if(selected>=5){
    close_locked();xSemaphoreGive(cb_lock);
    if(selected==5)(void)cb_books_key("books",false);
    else if(selected==6)cb_ota_start(NULL);
    return true;
   }
#ifdef CB_BOARD_V3_NON_TOUCH
   else if(selected==3){
    upload_policy_t policy=settings_upload_policy();
    if(policy!=drawn_upload_policy)changed_locked();
    else if(policy==UPLOAD_ENABLED||policy==UPLOAD_PAUSED){
     requested_upload_policy=policy;
     job=UPLOAD_POLICY;
     if(worker)xTaskNotifyGive(worker);
    }
   }
#endif
   else schedule_locked(selected==0?WIFI:selected==1?CLOUD:selected==2?LAN:POLICY,18);
  }
  else if(mode==2&&retry_job){unsigned retry=retry_job;retry_job=NONE;deadline=cb_now()+20000;schedule_locked(retry,retry==LIST?8:retry==FRAME?9:10);}
  else if(job==NONE&&count&&(!cloud_route||frame_ready)&&!label){if(cloud_route){strcpy(chosen,targets[choice]);deadline=cb_now()+16000;schedule_locked(CONFIRM,10);}else schedule_locked(LAN_OPEN,10);}
 }
 xSemaphoreGive(cb_lock);return true;
}
/* Only the display task calls panel rendering. Retain its ROM inflater and
   largest row in PSRAM rather than adding to the small internal stack. */
typedef struct {
 tinfl_decompressor decoder;
 uint8_t row[46*66];
} panel_bitmap_workspace_t;
static panel_bitmap_workspace_t *panel_bitmap;

static void overlay(uint8_t *out,unsigned y,unsigned height,const unsigned char *data,unsigned size){
 if(y>792||!height||height>46||height>792-y||!size)return;
 if(!panel_bitmap)panel_bitmap=heap_caps_malloc(sizeof(*panel_bitmap),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 if(!panel_bitmap)return;
 size_t expected=height*66,input=size,output=expected;
 tinfl_init(&panel_bitmap->decoder);
 tinfl_status status=tinfl_decompress(&panel_bitmap->decoder,data,&input,panel_bitmap->row,panel_bitmap->row,&output,
    TINFL_FLAG_PARSE_ZLIB_HEADER|TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
 if(status!=TINFL_STATUS_DONE||input!=size||output!=expected)return;
 out+=y*66;
 for(size_t i=0;i<expected;i++)out[i]&=panel_bitmap->row[i];
}
static void row(uint8_t *out,unsigned text,unsigned y){if(text>=sizeof(cb_panel_rows)/sizeof(cb_panel_rows[0]))return;overlay(out,y,46,cb_panel_rows[text].data,cb_panel_rows[text].size);}
/* Local panels enter the existing 98->32 status compactor once. These helpers
   accept physical coordinates so no label drifts into the bottom live bar. */
static void ui_row(uint8_t *out,unsigned text,unsigned y){
 if(text>=sizeof(cb_panel_ui_rows)/sizeof(cb_panel_ui_rows[0])||y<32||y+cb_panel_ui_rows[text].height>726)return;
 overlay(out,y+66,cb_panel_ui_rows[text].height,cb_panel_ui_rows[text].data,cb_panel_ui_rows[text].size);
}
static void highlight(uint8_t *out,unsigned y,unsigned height){
 if(y<32||y+height>726)return;
 for(unsigned r=y+66;r<y+66+height;r++)for(unsigned x=5;x<61;x++)out[r*66+x]^=255;
}
static void diagnostics_rect(uint8_t *out,unsigned x,unsigned y,unsigned width,unsigned height);
static void settings_frame(uint8_t *out){
 bool original=mode==4&&home_has_original;unsigned size=settings_rows_locked(),spacing=44;
#ifdef CB_BOARD_V3_NON_TOUCH
 const bool compact_cursor=mode==4;
#else
 const bool compact_cursor=false;
#endif
 ui_row(out,CB_PANEL_UI_QUICK_TITLE,40);
 char position[12];
 if(!compact_cursor){snprintf(position,sizeof(position),"%u/%u",choice+1,size);cb_ui_ascii_text(out,position,416,118);}
#ifdef CB_BOARD_V3_NON_TOUCH
 drawn_upload_policy=settings_upload_policy();
 drawn_settings_pending=settings_pending();
 if(drawn_settings_pending!=UINT32_MAX){
  ui_row(out,CB_PANEL_UI_UPLOAD_PENDING,40);
  snprintf(position,sizeof(position),"%u",drawn_settings_pending);cb_ui_ascii_text(out,position,360,118);
 }
#endif
 for(unsigned i=0;i<size;i++){
  unsigned y=100+i*spacing;
  if(original&&i==0)ui_row(out,CB_PANEL_UI_QUICK_OPEN,y+4);
  else if(i-(unsigned)original==6)ui_row(out,CB_PANEL_UI_OTA,y+4);
  else if(i-(unsigned)original==HARDWARE_ENTRY)ui_row(out,CB_PANEL_UI_DIAGNOSTICS,y+4);
#ifdef CB_BOARD_V3_NON_TOUCH
  else if(i-(unsigned)original==3)ui_row(out,CB_PANEL_UI_UPLOAD_ENABLED+drawn_upload_policy,y+4);
  else if(i-(unsigned)original==KEY_GUIDE_ENTRY)ui_row(out,CB_PANEL_UI_KEY_GUIDE,y+4);
#endif
#ifdef CB_KEYBOARD_WRITING
  else if(mode==4&&i-(unsigned)original==WRITING_ENTRY)cb_ui_ascii_text(out,"Writing",46,y+68);
  else if(mode==4&&i-(unsigned)original==WRITING_ENTRY+1)row(out,6,y+70);
#endif
  else{unsigned selected=i-(unsigned)original;unsigned text=selected==5?36:selected==SETTINGS_ROWS-1?6:selected==4?(cb_settings_local_only()?32:cb_cloud_enabled()?31:33):selected+1;row(out,text,y+66+4);}
  if(i==choice){
   if(compact_cursor)diagnostics_rect(out,28,y+5,4,24);
   else highlight(out,y,spacing-4);
  }
 }
 if(compact_cursor){
  /* Receiver selection can restart the board. Keep this notice visible
     before Action, without repainting distant text on cursor movement. */
#ifdef CB_BOARD_V3_NON_TOUCH
  ui_row(out,CB_PANEL_UI_RESTART_DESC,SETTINGS_RESTART_Y);
#endif
  ui_row(out,CB_PANEL_UI_DIAG_FOOTER,692);
 }else{
  static const unsigned first[]={CB_PANEL_UI_PHONE_DESC,CB_PANEL_UI_CLOUD_DESC,CB_PANEL_UI_LAN_DESC,CB_PANEL_UI_PAUSE_DESC,CB_PANEL_UI_STORAGE_DESC,CB_PANEL_UI_BOOKS_DESC,CB_PANEL_UI_OTA_DESC,CB_PANEL_UI_DIAGNOSTICS_DESC,
#ifdef CB_BOARD_V3_NON_TOUCH
    CB_PANEL_UI_KEY_GUIDE,
#endif
    CB_PANEL_UI_RETURN_DESC};
  static const unsigned second[]={CB_PANEL_UI_PHONE_CONFIRM,CB_PANEL_UI_RESTART_DESC,CB_PANEL_UI_RESTART_DESC,CB_PANEL_UI_RESUME_DESC};
  if(original&&choice==0)ui_row(out,CB_PANEL_UI_OPEN_DESC,548);
  else{
   unsigned selected=choice-(unsigned)original;
#ifdef CB_BOARD_V3_NON_TOUCH
   if(selected==3){
    if(drawn_upload_policy==UPLOAD_LOCAL)ui_row(out,CB_PANEL_UI_UPLOAD_STORAGE,548);
    else if(drawn_upload_policy!=UPLOAD_FAULT)ui_row(out,CB_PANEL_UI_PAUSE_DESC,548);
   }else
#endif
   {
    ui_row(out,first[selected],548);
    if(selected<4)ui_row(out,second[selected],582);
    else if(selected==4&&!job&&!label)row(out,cb_settings_local_only()?25:26,648);
   }
  }
 }
 if(job==WIFI)ui_row(out,CB_PANEL_UI_PHONE_LOADING,620);
 else if(job!=NONE&&job!=UPLOAD_POLICY)ui_row(out,CB_PANEL_UI_APPLYING,620);
 else if(label)row(out,label,692);
 if(!compact_cursor){row(out,23,732);ui_row(out,mode==4?CB_PANEL_UI_HOME_BACK:CB_PANEL_UI_BACK,690);}
}
static void diagnostics_rect(uint8_t *out,unsigned x,unsigned y,unsigned width,unsigned height){
 for(unsigned dy=0;dy<height;dy++)for(unsigned dx=0;dx<width;dx++){
  unsigned pt=x+dx;
  out[(y+dy+66)*66+pt/8]&=(uint8_t)~(0x80u>>(pt%8));
 }
}
static void diagnostics_storage(uint8_t *out,unsigned y,unsigned label,const char *state,int64_t bytes){
 ui_row(out,label,y);
 if(bytes>=0){
  char value[25];
  if(bytes>=1073741824)snprintf(value,sizeof(value),"%.1f GiB",bytes/1073741824.0);
  else snprintf(value,sizeof(value),"%.1f MiB",bytes/1048576.0);
  cb_ui_ascii_text(out,value,256,y+69);
 }else{
  unsigned status=!strcmp(state,"ready")?CB_PANEL_UI_DIAG_STORAGE_UNKNOWN:
   (!strcmp(state,"not_initialized")||!strcmp(state,"not_checked"))?CB_PANEL_UI_DIAG_UNCHECKED:
   !strcmp(state,"absent")?CB_PANEL_UI_DIAG_EMPTY:
   !strcmp(state,"unsupported_format_use_fat32")?CB_PANEL_UI_DIAG_FAT:CB_PANEL_UI_DIAG_STORAGE_FAILURE;
  ui_row(out,status,y);
 }
}
static void diagnostics_frame(uint8_t *out){
 cb_diag_storage_t storage;
 cb_diag_light_t light;
 cb_diag_result_t result;
 cb_diagnostics_view_locked(&storage,&light,&result);
#ifndef CB_BOARD_V3_NON_TOUCH
 cb_imu_view_locked(&drawn_imu);
#endif
 const cb_imu_view_t *imu=&drawn_imu;
 ui_row(out,CB_PANEL_UI_DIAG_TITLE,40);
 cb_ui_ascii_text(out,"IMU",40,165);
 unsigned sensor_state=imu->ready?CB_PANEL_UI_DIAG_READY:
  !strcmp(imu->state,"starting")?CB_PANEL_UI_DIAG_STARTING:
  !strcmp(imu->state,"paused")?CB_PANEL_UI_DIAG_PAUSED:
  !strcmp(imu->state,"missing")?CB_PANEL_UI_DIAG_MISSING:CB_PANEL_UI_DIAG_IMU_ERROR;
 ui_row(out,sensor_state,96);
 char value[30];
 for(unsigned i=0;i<3;i++){
  unsigned y=135+i*32;
  if(imu->ready)snprintf(value,sizeof(value),"%c %+4.1fg",'X'+(int)i,imu->accel[i]);
  else snprintf(value,sizeof(value),"%c  -- g",'X'+(int)i);
  cb_ui_ascii_text(out,value,40,y+68);
  diagnostics_rect(out,196,y+13,128,1);
  diagnostics_rect(out,260,y+7,1,13);
  if(imu->ready){
   int magnitude=(int)(imu->accel[i]*60.0);
   if(magnitude>62)magnitude=62;else if(magnitude<-62)magnitude=-62;
   if(magnitude)diagnostics_rect(out,magnitude<0?(unsigned)(260+magnitude):260,y+10,abs(magnitude),7);
   snprintf(value,sizeof(value),"%+4.0f/s",imu->gyro[i]);
  }else strcpy(value,"-- /s");
  cb_ui_ascii_text(out,value,346,y+68);
 }
 ui_row(out,CB_PANEL_UI_DIAG_TILT,234);
 if(imu->tilt)snprintf(value,sizeof(value),"P %+4.0f  R %+4.0f",imu->pitch,imu->roll);
 else strcpy(value,"P  --   R  --");
 cb_ui_ascii_text(out,value,128,303);
 diagnostics_rect(out,40,271,448,1);
 diagnostics_storage(out,279,CB_PANEL_UI_DIAG_TF,storage.tf_state,storage.tf_free);
 diagnostics_storage(out,313,CB_PANEL_UI_DIAG_FLASH,storage.internal_state,storage.internal_free);
 diagnostics_rect(out,40,350,448,1);
 static const unsigned rows[CB_DIAG_ROWS]={
  CB_PANEL_UI_DIAG_IMU,CB_PANEL_UI_DIAG_LIGHT,CB_PANEL_UI_DIAG_COLOR,CB_PANEL_UI_DIAG_BRIGHTNESS,
  CB_PANEL_UI_DIAG_HAPTIC,CB_PANEL_UI_DIAG_PARTIAL,CB_PANEL_UI_DIAG_FULL
 };
 for(unsigned i=0;i<CB_DIAG_ROWS;i++){
  unsigned y=359+i*38;
  ui_row(out,rows[i],y);
  if(i==CB_DIAG_LIGHT)ui_row(out,light.enabled?CB_PANEL_UI_DIAG_LIT:CB_PANEL_UI_DIAG_DARK,y);
  if(i==CB_DIAG_COLOR){snprintf(value,sizeof(value),"#%06lx",(unsigned long)light.color);cb_ui_ascii_text(out,value,356,y+70);}
  if(i==CB_DIAG_BRIGHTNESS){snprintf(value,sizeof(value),"%u%%",light.brightness);cb_ui_ascii_text(out,value,356,y+70);}
  if(i==choice){
#ifdef CB_BOARD_V3_NON_TOUCH
   diagnostics_rect(out,28,y+5,4,24);
#else
   highlight(out,y,35);
#endif
  }
 }
 static const unsigned outcomes[]={
  [CB_DIAG_WAITING]=CB_PANEL_UI_DIAG_WAITING,[CB_DIAG_APPLIED]=CB_PANEL_UI_DIAG_APPLIED,
  [CB_DIAG_BUSY]=CB_PANEL_UI_DIAG_BUSY,[CB_DIAG_UNAVAILABLE]=CB_PANEL_UI_DIAG_UNAVAILABLE,
  [CB_DIAG_DRIVER_ERROR]=CB_PANEL_UI_DIAG_FAILED,[CB_DIAG_FULL_REQUIRED]=CB_PANEL_UI_DIAG_FULL_FIRST
 };
 if(result!=CB_DIAG_NONE)ui_row(out,outcomes[result],642);
 ui_row(out,CB_PANEL_UI_DIAG_FOOTER,692);
}
void cb_panel_recording_hint(uint8_t *out){row(out,cb_settings_local_only()?25:27,736);}
unsigned cb_panel_frame(uint8_t *out){
 xSemaphoreTake(cb_lock,portMAX_DELAY);if(!mode){xSemaphoreGive(cb_lock);return 0;}
 unsigned rev=revision;memset(out,0xff,CB_FRAME_BYTES);
 if(mode==3){row(out,1,94);row(out,24,736);xSemaphoreGive(cb_lock);unsigned actual=cb_phone_setup_frame(out);xSemaphoreTake(cb_lock,portMAX_DELAY);phone_drawn=actual;}
 else if(mode==1||mode==4)settings_frame(out);
#ifdef CB_KEYBOARD_WRITING
 else if(mode==WRITING_PANEL)cb_writer_frame_locked(out);
#endif
#ifdef CB_BOARD_V3_NON_TOUCH
 else if(mode==FOCUS_PANEL){
  const uint64_t now=cb_now();
  cb_focus_update(&focus,now);
  focus_minute_shown=(unsigned)((cb_focus_remaining(&focus,now)+59999u)/60000u);
  focus_lamp_shown=cb_ambient_reading_level();
  cb_record_ui_focus_frame(out,&focus,choice,focus_lamp_shown,now);
 }
 else if(mode==KEY_GUIDE_PANEL){
  ui_row(out,CB_PANEL_UI_KEY_GUIDE_TITLE,40);
  cb_record_ui_key_guide(out);
  ui_row(out,CB_PANEL_UI_BACK,692);
 }
#endif
 else if(mode==HARDWARE_PANEL)diagnostics_frame(out);
 else if(source_ready&&label){
  memcpy(out,source_pixels,CB_FRAME_BYTES);
  /* The modal footer replaces page controls, never any of the 16 body rows. */
  memset(out+740*66,0xff,52*66);row(out,label,744);
 }
 else if(cloud_route&&frame_ready&&!label){memcpy(out,pixels,CB_FRAME_BYTES);if(count){unsigned y=174+(choice%8)*62;for(unsigned r=y;r<y+60;r++)for(unsigned x=4;x<62;x++)out[r*66+x]^=255;}}
 else{row(out,7,104);if(!cloud_route&&!label){row(out,3,234);for(unsigned r=230;r<284;r++)for(unsigned x=4;x<62;x++)out[r*66+x]^=255;}else row(out,label?label:15,254);row(out,23,696);row(out,24,742);}
 xSemaphoreGive(cb_lock);return rev;
}
bool cb_panel_picker(unsigned rev){xSemaphoreTake(cb_lock,portMAX_DELAY);bool picker=rev&&rev==revision&&mode==2&&cloud_route&&frame_ready&&!label;xSemaphoreGive(cb_lock);return picker;}
void cb_panel_shown_locked(unsigned rev){if(mode&&rev==revision){shown=rev;if(mode==2&&cloud_route&&frame_ready&&!label&&!visible_ms)visible_ms=(unsigned)(cb_now()-opened_at);if(mode==3)phone_shown=phone_drawn;}}
void cb_panel_lan_receipt(const char *id,const char *state){
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(mode==2&&!cloud_route&&job==RESULT&&!strcmp(selection,id)){
  if(!strcmp(state,"unknown")){label=UNCONFIRMED;retry_job=LAN_OPEN;}
  else label=!strcmp(state,"opened")?12:!strcmp(state,"delivered")?11:!strcmp(state,"offline")?13:!strcmp(state,"failed")?14:10;
  if(label>=12)job=NONE;
  changed_locked();
 }
 xSemaphoreGive(cb_lock);
}
static unsigned error_label(const char *error){return !strcmp(error,"busy")||!strcmp(error,"phone_network_busy")?SETUP_BUSY:!strcmp(error,"phone_setup_failed")?PHONE_START_FAILED:!strcmp(error,"unsaved_audio_in_ram")?19:!strcmp(error,"pending_other_receiver")?20:!strcmp(error,"cloud_setup_required")?21:!strcmp(error,"lan_setup_required")?22:18;}
static unsigned handoff_label(const cJSON *receipt,const char *state){
 if(!strcmp(state,"opened")){
  const char *location=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(receipt,"locationState"));
  if(location&&!strcmp(location,"located"))return LOCATED;
  if(location&&!strcmp(location,"changed"))return POSITION_CHANGED;
  return 12;
 }
 if(!strcmp(state,"waiting"))return 13;
 if(!strcmp(state,"delivered"))return 11;
 return !strcmp(state,"queued")?10:14;
}
static bool selection_parse(const cJSON *r,char ids[32][CB_ID],unsigned *n){
 const cJSON *list=cJSON_GetObjectItemCaseSensitive(r,"choices");int size=cJSON_GetArraySize(list);if(!cJSON_IsArray(list)||size>32)return false;
 for(int i=0;i<size;i++){const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(list,i),"id"));if(!cb_id_valid(id))return false;for(int j=0;j<i;j++)if(!strcmp(ids[j],id))return false;strcpy(ids[i],id);}*n=(unsigned)size;return true;
}
static bool decode_frame(const cJSON *response,unsigned expected_page,uint8_t *destination){
 const cJSON *number=cJSON_GetObjectItemCaseSensitive(response,"page");
 if(!cJSON_IsNumber(number)||number->valuedouble!=expected_page)return false;
 const char *hash=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(response,"sha256"));
 uint8_t *wire=heap_caps_malloc(CB_FRAME_WIRE_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 uint8_t digest[32];char actual[65];
 bool ok=wire&&cb_frame_payload(response,hash,wire)&&mbedtls_sha256(wire+8,CB_FRAME_BYTES,digest,0)==0;
 if(ok){for(unsigned i=0;i<32;i++)snprintf(actual+2*i,3,"%02x",digest[i]);ok=!strcmp(actual,hash);}
 if(ok)memcpy(destination,wire+8,CB_FRAME_BYTES);
 free(wire);return ok;
}
static bool install_frame(const cJSON *response,unsigned expected_page,unsigned gen){
 uint8_t *decoded=heap_caps_malloc(CB_FRAME_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 bool ok=decoded&&decode_frame(response,expected_page,decoded);
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(ok&&mode==2&&gen==generation&&page==expected_page){memcpy(pixels,decoded,CB_FRAME_BYTES);frame_ready=true;}else ok=false;
 xSemaphoreGive(cb_lock);free(decoded);return ok;
}
static bool handoff_current(unsigned gen,unsigned action){
 xSemaphoreTake(cb_lock,portMAX_DELAY);bool current=mode==2&&generation==gen&&job==action;xSemaphoreGive(cb_lock);return current;
}
static void prepare_visible_note(void){
 if(!prepared||!prepared->pixels||!cb_wifi_ready||!cb_cloud_enabled()||cb_display_busy||
    cb_record_active||cb_rec_pressed||cb_reconfiguring||cb_pm_idle()||cb_now()<next_prepare)return;
 char rev[CB_REVISION],id[33],credential[65];cb_page_t source;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 bool eligible=!mode&&cb_display_valid&&cb_display_context_valid&&!cb_notice[0]&&cb_id_valid(cb_displayed.thread_id)&&cb_panel_note_source(&cb_displayed)&&
     !prepared_matches_locked(&cb_displayed,cb_display_revision);
 if(eligible){source=cb_displayed;strcpy(rev,cb_display_revision);strcpy(credential,cb_cloud_config()->token);next_prepare=cb_now()+30000;}
 xSemaphoreGive(cb_lock);if(!eligible)return;
 cb_id(id);
 cJSON *body=cJSON_CreateObject(),*snapshot=cb_status(),*choice=cJSON_AddObjectToObject(body,"selection");
 if(!choice||!snapshot||!cJSON_AddItemToObject(body,"snapshot",snapshot)){cJSON_Delete(snapshot);cJSON_Delete(body);return;}
 const char *visible=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(snapshot,"frameId"));
 if(!visible||strcmp(visible,source.id)){cJSON_Delete(body);return;}
 cJSON_AddStringToObject(choice,"id",id);cJSON_AddStringToObject(choice,"hardwareId",cb_hardware_id);
 cJSON_AddStringToObject(choice,"threadId",source.thread_id);cJSON_AddStringToObject(choice,"frameId",source.id);cJSON_AddStringToObject(choice,"bundleRevision",rev);
 int status; cJSON *reply=cb_network_ui_prepare(HTTP_METHOD_POST,"/handoff/preview",body,90000,&status);cJSON_Delete(body);
 const char *returned=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"id"));
 const char *note=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"threadId"));
 const cJSON *choices=cJSON_GetObjectItemCaseSensitive(reply,"choices"),*item;
 char (*ids)[CB_ID]=calloc(32,CB_ID);unsigned n=0,online=0;
 uint8_t *image=heap_caps_malloc(CB_FRAME_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
 if(status==200&&ids&&image&&returned&&!strcmp(returned,id)&&note&&!strcmp(note,source.thread_id)&&
    selection_parse(reply,ids,&n)&&decode_frame(cJSON_GetObjectItemCaseSensitive(reply,"firstFrame"),0,image)){
  cJSON_ArrayForEach(item,choices){if(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item,"online")))online++;}
  xSemaphoreTake(cb_lock,portMAX_DELAY);
  if(cb_cloud_enabled()&&!strcmp(credential,cb_cloud_config()->token)){
   strcpy(prepared->id,id);strcpy(prepared->thread,source.thread_id);strcpy(prepared->frame,source.id);
   strcpy(prepared->revision,rev);strcpy(prepared->credential,credential);
   memcpy(prepared->pixels,image,CB_FRAME_BYTES);memcpy(prepared->ids,ids,sizeof(prepared->ids));
   const char *preferred=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"preferredHandoffTargetId"));
   prepared->count=n;prepared->valid_until=cb_now()+20000;prepared->picker=cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(reply,"alwaysChoose"))||(!cb_id_valid(preferred)&&online!=1);
   if(mode==2&&job==LIST&&use_prepared_locked())schedule_locked(NONE,0);
  }
  xSemaphoreGive(cb_lock);
 }
 free(image);free(ids);cJSON_Delete(reply);
}
/* A physical Back/Power request already closed the panel. Honour it before
   advancing a received IP into a credential write. */
static void phone_step(void){
 bool phone=cb_phone_setup_active();
 xSemaphoreTake(cb_lock,portMAX_DELAY);bool close_phone=phone&&mode!=3;xSemaphoreGive(cb_lock);
 if(close_phone)cb_phone_setup_end();
 cb_phone_setup_tick();
}
static void task(void *unused){
 (void)unused;for(;;){
#ifdef CB_KEYBOARD_WRITING
  ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(cb_writer_busy()?25:200));
#else
  ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(200));
#endif
  phone_step();
#ifdef CB_KEYBOARD_WRITING
  if(cb_writer_busy()){
   bool close=false;
   const bool updated=cb_writer_tick(mode==WRITING_PANEL,&close);
   xSemaphoreTake(cb_lock,portMAX_DELAY);
   if(mode==WRITING_PANEL){
    if(close)close_locked();
    else if(updated)revision++;
   }
   xSemaphoreGive(cb_lock);
   if(close||updated)cb_display_notify();
  }
#endif
  if(cb_phone_setup_restart_ready()){cb_phone_setup_end();vTaskDelay(pdMS_TO_TICKS(100));esp_restart();continue;}
  bool phone=cb_phone_setup_active();unsigned phone_rev=cb_phone_setup_revision();
  xSemaphoreTake(cb_lock,portMAX_DELAY);if(mode==3&&!phone){mode=4;job=NONE;label=18;changed_locked();}else if(mode==3&&phone_rev!=phone_revision){phone_revision=phone_rev;changed_locked();}xSemaphoreGive(cb_lock);
#ifdef CB_BOARD_V3_NON_TOUCH
  upload_policy_t upload_policy;
#endif
  unsigned action,gen,selected,p;bool route;char id[33],target[CB_ID],note[CB_ID],frame_id[CB_ID],rev[CB_REVISION];
  xSemaphoreTake(cb_lock,portMAX_DELAY);action=job;gen=generation;selected=choice-(mode==4&&home_has_original&&choice>0);p=page;route=cloud_route;strcpy(id,selection);strcpy(target,chosen);strcpy(note,thread);strcpy(frame_id,source_frame);strcpy(rev,source_revision);bool active=mode!=0,visible=shown==revision;uint64_t until=deadline;
#ifdef CB_BOARD_V3_NON_TOUCH
  upload_policy=requested_upload_policy;
#endif
  xSemaphoreGive(cb_lock);
  if(!active){prepare_visible_note();continue;}
  if(!action||cb_record_active||cb_reconfiguring||cb_power_shutting_down())continue;
  /* The physical key already froze the exact source. Start its request in
     parallel with ink refresh. Selection of a target still requires that
     target's current picker revision to have reached the panel. */
  if(route&&action==FRAME&&!visible)continue;
  if(action==RESULT&&!route){if(cb_now()>until)cb_panel_lan_receipt(id,"unknown");continue;}
  if(action==POLICY||action==UPLOAD_POLICY||action==CLOUD||action==LAN||action==WIFI||action==WIFI_COMMIT){
   if(cb_display_busy)continue;
   const char *error=NULL;bool reboot=false;
#ifdef CB_BOARD_V3_NON_TOUCH
   if(action==UPLOAD_POLICY){
    if(settings_upload_policy()!=upload_policy)error="busy";
    else error=cb_settings_set(upload_policy==UPLOAD_ENABLED,false);
   }else
#endif
   if(action==POLICY)error=cb_settings_set(selected==3?!cb_settings_upload_paused():cb_settings_upload_paused(),selected==4?!cb_settings_local_only():cb_settings_local_only());
   else if(action==WIFI){error=cb_phone_setup_begin();if(!error){xSemaphoreTake(cb_lock,portMAX_DELAY);if(gen==generation&&mode){mode=3;phone_revision=phone_shown=0;}xSemaphoreGive(cb_lock);}}
   else if(action==WIFI_COMMIT){xSemaphoreTake(cb_lock,portMAX_DELAY);unsigned visible=phone_shown;xSemaphoreGive(cb_lock);error=cb_phone_setup_commit(visible);}
   else{reboot=(action==CLOUD)!=cb_cloud_enabled();error=cb_settings_receiver(action==CLOUD);}
   if(!error&&reboot){vTaskDelay(pdMS_TO_TICKS(100));esp_restart();}
   xSemaphoreTake(cb_lock,portMAX_DELAY);if(gen==generation&&mode){job=NONE;label=error?error_label(error):17;changed_locked();}xSemaphoreGive(cb_lock);continue;
  }
  if(action==LAN_OPEN){xSemaphoreTake(cb_lock,portMAX_DELAY);bool valid=gen==generation&&mode;if(valid){job=RESULT;deadline=cb_now()+30000;strcpy(cb_notice,"ACTION WAIT");}cb_page_t page_copy=source_page;xSemaphoreGive(cb_lock);if(valid)cb_action_request(&page_copy,id);continue;}
  if(cb_now()>=until){xSemaphoreTake(cb_lock,portMAX_DELAY);if(gen==generation){job=NONE;retry_job=action==FRAME?FRAME:VERIFY;label=retry_job==FRAME?34:UNCONFIRMED;if(action==LIST||action==CONFIRM)uncertain_request=action;changed_locked();}xSemaphoreGive(cb_lock);continue;}
  if(action==RESULT&&cb_now()<next_poll)continue;
  cJSON *body=NULL,*response=NULL;char path[170];int status=-1;unsigned next=NONE,text=0,retry=NONE;
  if(action==LIST){
   body=cJSON_CreateObject();
   cJSON *request=cJSON_AddObjectToObject(body,"selection"),*snapshot=cb_status();
   if(!request||!snapshot||!cJSON_AddItemToObject(body,"snapshot",snapshot)){cJSON_Delete(snapshot);cJSON_Delete(body);continue;}
   cJSON_AddStringToObject(request,"id",id);cJSON_AddStringToObject(request,"hardwareId",cb_hardware_id);
   cJSON_AddStringToObject(request,"threadId",note);cJSON_AddStringToObject(request,"frameId",frame_id);cJSON_AddStringToObject(request,"bundleRevision",rev);
   cJSON_AddBoolToObject(body,"openIfSingle",true);
   uint64_t sent_at=cb_now();
   response=cb_network_ui_request(HTTP_METHOD_POST,"/handoff/preview",body,90000,&status);
   xSemaphoreTake(cb_lock,portMAX_DELAY);if(gen==generation)preview_ms=(unsigned)(cb_now()-sent_at);xSemaphoreGive(cb_lock);
   if((status==404||status==405)&&handoff_current(gen,action)){
    cJSON_Delete(response);response=NULL;
    cJSON *ack=cb_network_ui_request(HTTP_METHOD_POST,"/v1/device/status",snapshot,4096,&status);cJSON_Delete(ack);
    if(status==200&&handoff_current(gen,action))response=cb_network_ui_request(HTTP_METHOD_POST,"/handoff/selections",request,16384,&status);
   }
  }else if(action==FRAME){snprintf(path,sizeof(path),"/handoff/selections/%s/frame?page=%u",id,p);response=cb_network_ui_request(HTTP_METHOD_GET,path,NULL,76000,&status);}
  else if(action==CONFIRM){snprintf(path,sizeof(path),"/handoff/selections/%s/confirm",id);body=cJSON_CreateObject();cJSON_AddStringToObject(body,"targetId",target);response=cb_network_ui_request(HTTP_METHOD_POST,path,body,4096,&status);}
  else{snprintf(path,sizeof(path),"/handoff/results/%s",id);response=cb_network_ui_request(HTTP_METHOD_GET,path,NULL,4096,&status);}
  cJSON_Delete(body);
  if(!handoff_current(gen,action)){cJSON_Delete(response);continue;}
  xSemaphoreTake(cb_lock,portMAX_DELAY);if(gen==generation){last_http_status=status;if(status==200)handoff_error[0]=0;}xSemaphoreGive(cb_lock);
  if(status!=200){
   const char *code=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(response,"detail"));
   bool safe_code=code&&strlen(code)<sizeof(handoff_error);
   for(const char *v=code;safe_code&&*v;v++)if(!((*v>='a'&&*v<='z')||(*v>='0'&&*v<='9')||*v=='_'))safe_code=false;
   xSemaphoreTake(cb_lock,portMAX_DELAY);if(gen==generation){last_http_status=status;snprintf(handoff_error,sizeof(handoff_error),"%s",safe_code?code:"request_unconfirmed");}xSemaphoreGive(cb_lock);
   unsigned rejection=(status==401||status==403)?AUTH_REQUIRED:safe_code&&!strcmp(code,"display_target_changed")?SOURCE_CHANGED:safe_code&&!strcmp(code,"selection_expired")?LIST_EXPIRED:14;
   cJSON_Delete(response);
   if(action==FRAME){retry=FRAME;text=34;}
   else if(action==VERIFY&&status==404){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(gen==generation&&(uncertain_request==LIST||uncertain_request==CONFIRM)){next=uncertain_request;uncertain_request=NONE;deadline=cb_now()+20000;}
    xSemaphoreGive(cb_lock);text=next==LIST?8:next==CONFIRM?10:14;
   }else if(status<=0||status==408||status==429||status>=500){
    if(action==LIST||action==CONFIRM){xSemaphoreTake(cb_lock,portMAX_DELAY);if(gen==generation)uncertain_request=action;xSemaphoreGive(cb_lock);}
    retry=VERIFY;text=NETWORK_WAIT;
   }else text=rejection;
  }
  else if(action==LIST&&cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(response,"dispatched"))){
   const cJSON *opened=cJSON_GetObjectItemCaseSensitive(response,"dispatched");
   const char *rid=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(opened,"id")),*tid=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(opened,"targetId")),*thread_id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(opened,"threadId")),*state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(opened,"state"));
   if(rid&&!strcmp(rid,id)&&thread_id&&!strcmp(thread_id,note)&&cb_id_valid(tid)&&state){
    xSemaphoreTake(cb_lock,portMAX_DELAY);if(gen==generation)strcpy(chosen,tid);xSemaphoreGive(cb_lock);
    text=handoff_label(opened,state);
    next=text<=11?RESULT:NONE;next_poll=cb_now()+250;
    xSemaphoreTake(cb_lock,portMAX_DELAY);if(gen==generation)deadline=cb_now()+16000;xSemaphoreGive(cb_lock);
   }else{text=UNCONFIRMED;retry=VERIFY;}
   cJSON_Delete(response);
  }
  else if(action==LIST){
   char (*ids)[CB_ID]=calloc(32,CB_ID);unsigned n=0;const char *got=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(response,"id")),*got_thread=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(response,"threadId"));
   bool ok=ids&&got&&!strcmp(got,id)&&got_thread&&!strcmp(got_thread,note)&&selection_parse(response,ids,&n);
   xSemaphoreTake(cb_lock,portMAX_DELAY);if(ok&&gen==generation){memcpy(targets,ids,32*CB_ID);count=n;}xSemaphoreGive(cb_lock);free(ids);
   const cJSON *first=cJSON_GetObjectItemCaseSensitive(response,"firstFrame");
   if(ok&&first){ok=install_frame(first,0,gen);next=NONE;text=ok?0:34;retry=ok?NONE:FRAME;}
   else if(ok&&!n){text=15;}
   else{next=ok?FRAME:NONE;text=ok?9:UNCONFIRMED;retry=ok?NONE:VERIFY;}
   cJSON_Delete(response);
  }else if(action==FRAME){
   bool ok=install_frame(response,p,gen);cJSON_Delete(response);text=ok?0:34;retry=ok?NONE:FRAME;
  }else{
   const char *got=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(response,"id")),*got_target=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(response,"targetId")),*state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(response,"state")),*got_thread=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(response,"threadId"));
   bool ok=got&&!strcmp(got,id)&&got_thread&&!strcmp(got_thread,note)&&cb_id_valid(got_target)&&
      ((!target[0]&&action==VERIFY)||!strcmp(got_target,target))&&state;
   if(ok){
    xSemaphoreTake(cb_lock,portMAX_DELAY);if(gen==generation){strcpy(chosen,got_target);uncertain_request=NONE;}xSemaphoreGive(cb_lock);
    text=handoff_label(response,state);next=text<=11?RESULT:NONE;next_poll=cb_now()+1500;
   }else{text=UNCONFIRMED;retry=VERIFY;}cJSON_Delete(response);
  }
  xSemaphoreTake(cb_lock,portMAX_DELAY);if(gen==generation&&mode&&job==action){bool changed=job!=next||label!=text;if(retry==VERIFY&&(action==LIST||action==CONFIRM))uncertain_request=action;job=next;label=text;retry_job=retry;if(changed)changed_locked();}xSemaphoreGive(cb_lock);
 }
}
bool cb_panel_start(void){prepared=heap_caps_calloc(1,sizeof(*prepared),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);if(prepared)prepared->pixels=heap_caps_malloc(CB_FRAME_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);pixels=heap_caps_malloc(CB_FRAME_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);source_pixels=heap_caps_malloc(CB_FRAME_BYTES,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);return pixels&&xTaskCreate(task,"cb_panel",8192,NULL,3,&worker)==pdPASS;}
