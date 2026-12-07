#include "cloud_ui.h"
#include "device_panel.h"
#include "connection_feedback.h"
#include "books.h"
#include "cloud_config.h"
#include "cloud_events.h"
#include "device_tools.h"
#include "record_ui.h"
#include "reader_typography.h"
#include "power_control.h"
#include "power_idle.h"
#include "nvs.h"
#include "peripherals.h"
#include "zhihu_explore.h"
#include <recording_writing_workflow.generated.h>
#include <string.h>
/* Settings are a separate atomic snapshot, scoped to the cloud identity. The
 * display receipt starts at zero on each boot, even after settings survived. */
typedef struct {uint32_t format,version,percent,shake;char owner[65];} legacy_ui_config_t;
typedef struct {
 uint32_t format,version,percent,shake;char owner[65];uint32_t knock;
#ifdef CB_BOARD_V3_NON_TOUCH
 uint32_t typography,sections;
#endif
} ui_config_t;
_Static_assert(offsetof(ui_config_t,knock)==sizeof(legacy_ui_config_t),"UI preference layout changed");
static ui_config_t applied={.format=1,.percent=1};
static unsigned displayed;
static atomic_bool show_percent=true;
#ifdef CB_BOARD_V3_NON_TOUCH
static atomic_uint applied_typography;
unsigned cb_cloud_ui_typography(void){return cb_cloud_enabled()?applied_typography:0;}
void cb_cloud_ui_typography_status(cJSON *out){
 if(cb_cloud_enabled())cb_books_typography_status(out,applied_typography);
}
#endif
static struct {char id[CB_ID],revision[CB_REVISION],frame[CB_ID];uint64_t expires;unsigned phase;const char *state;} nav;
static char seen[8][CB_ID];static unsigned seen_next;
static atomic_bool nav_waiting;
static atomic_uint nav_until;
static uint64_t reminder_epoch,reminder_wake_at;
static char writing_token[CB_REVISION];

static void writing_receive(const cJSON *reply){
 const cJSON *config=cJSON_GetObjectItemCaseSensitive(reply,"recordingWorkflow");
 const cJSON *version=cJSON_GetObjectItemCaseSensitive(config,"version");
 const char *token=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(config,"token"));
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(cJSON_IsNumber(version)&&version->valuedouble==CB_RECORDING_WRITING_WORKFLOW_VERSION&&
    cb_writing_workflow_token_valid(token))strcpy(writing_token,token);
 else writing_token[0]=0;
 xSemaphoreGive(cb_lock);
}
void cb_cloud_ui_freeze_writing_locked(cb_context_t *context){
 if(cb_cloud_enabled())(void)cb_writing_workflow_freeze(context,writing_token);
}
static const char *ui_key(unsigned format){return format==1?"ui":format==2?"ui_v2":format==3?"ui_v3":"ui_v4";}
static size_t ui_size(unsigned format){
 if(format==1)return sizeof(legacy_ui_config_t);
#ifdef CB_BOARD_V3_NON_TOUCH
 if(format==2)return offsetof(ui_config_t,typography);
 if(format==3)return offsetof(ui_config_t,sections);
#endif
 return sizeof(ui_config_t);
}
static bool load_ui(unsigned format,ui_config_t *out){
 nvs_handle_t h;if(nvs_open("cb_cloud",NVS_READONLY,&h)!=ESP_OK)return false;
 size_t expected=ui_size(format),bytes=expected;
 *out=(ui_config_t){0};
 bool ok=nvs_get_blob(h,ui_key(format),out,&bytes)==ESP_OK&&bytes==expected&&out->format==format&&
         out->percent<=1&&out->shake<=1&&out->knock<=1&&memchr(out->owner,0,sizeof(out->owner));
#ifdef CB_BOARD_V3_NON_TOUCH
 ok=ok&&cb_reader_typography_valid(out->typography)&&
    (!out->sections||cb_workspace_layout_valid(out->sections));
#endif
 nvs_close(h);return ok;
}
void cb_cloud_ui_init(void){
 if(!cb_cloud_enabled()){cb_tools_cloud_knock(false);return;}
 char owner[65];cb_cloud_owner(cb_cloud_config(),owner);
 ui_config_t saved;
#ifdef CB_BOARD_V3_NON_TOUCH
 const unsigned latest=4;
 unsigned saved_typography=0,saved_sections=0;
#else
 const unsigned latest=2;
#endif
 for(unsigned f=1;f<=latest;f++){
  if(!load_ui(f,&saved)||strcmp(saved.owner,owner))continue;
#ifdef CB_BOARD_V3_NON_TOUCH
  if(f>=3)saved_typography=saved.typography;
  if(f==4)saved_sections=saved.sections;
#endif
  if(saved.version>=applied.version)applied=saved;
 }
#ifdef CB_BOARD_V3_NON_TOUCH
 cb_zhihu_explore_init(owner);
 /* An older firmware may save newer general settings during rollback. */
 applied.typography=saved_typography;
 applied_typography=saved_typography;
 applied.sections=saved_sections;cb_workspace_layout_set(saved_sections);
#if defined(CB_WORKSPACE_SEED_HARDWARE) && defined(CB_WORKSPACE_SEED_LAYOUT)
 if(!saved_sections&&!strcmp(cb_hardware_id,CB_WORKSPACE_SEED_HARDWARE))
  cb_workspace_layout_set(CB_WORKSPACE_SEED_LAYOUT);
#endif
#endif
 show_percent=applied.percent;cb_tools_cloud_shake(applied.shake);cb_tools_cloud_knock(applied.knock);
}
unsigned cb_cloud_ui_version(void){xSemaphoreTake(cb_lock,portMAX_DELAY);unsigned v=applied.version;xSemaphoreGive(cb_lock);return v;}
bool cb_cloud_ui_battery_percent(void){return atomic_load(&show_percent);}
unsigned cb_cloud_ui_remaining_ms(void){int32_t left=(int32_t)(atomic_load(&nav_until)-(uint32_t)cb_now());return atomic_load(&nav_waiting)&&left>0?(unsigned)left:0;}
bool cb_cloud_ui_pending(void){return cb_cloud_ui_remaining_ms()!=0;}
static bool number(const cJSON *j,unsigned *v){double n=cJSON_GetNumberValue(j);if(!cJSON_IsNumber(j)||n<1||n>UINT32_MAX||n!=(unsigned)n)return false;*v=(unsigned)n;return true;}
#ifdef CB_BOARD_V3_NON_TOUCH
static bool reader_integer(const cJSON *settings,const char *key,unsigned low,unsigned high,unsigned *value){
 const cJSON *item=cJSON_GetObjectItemCaseSensitive(settings,key);
 double n=cJSON_GetNumberValue(item);
 if(!cJSON_IsNumber(item)||!(n>=low&&n<=high)||n!=(unsigned)n)return false;
 *value=(unsigned)n;return true;
}
static bool reader_profile(const cJSON *j,unsigned *code){
 unsigned size,letter,line,margin;
 const char *weight=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"weight"));
 if(!cJSON_IsObject(j)||!weight||(strcmp(weight,"native")&&strcmp(weight,"strong"))||
    !reader_integer(j,"fontPx",24,28,&size)||(size!=24&&size!=28)||
    !reader_integer(j,"letterGapPx",0,2,&letter)||!reader_integer(j,"lineGapPx",3,10,&line)||
    !reader_integer(j,"marginPx",16,32,&margin)||((margin-16)%8))return false;
 *code=1+((size==28)|(!strcmp(weight,"strong")<<1)|(letter<<2)|((line-3)<<4)|(((margin-16)/8)<<7));
 return true;
}
static unsigned parse_section_layout(const cJSON *items){
 if(!cJSON_IsArray(items)||cJSON_GetArraySize(items)!=4)return 0;
 unsigned seen=0,layout=CB_SECTIONS_CACHE,count=0;
 for(unsigned i=0;i<4;i++){
  const cJSON *item=cJSON_GetArrayItem(items,(int)i);
  const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item,"id"));
  const char *name=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item,"name"));
  const cJSON *enabled=cJSON_GetObjectItemCaseSensitive(item,"enabled");
  if(!id||!name||!*name||strlen(name)>48||!cJSON_IsBool(enabled))return 0;
  unsigned kind=!strcmp(id,"inspiration")?CB_INSPIRATION:!strcmp(id,"thinking")?CB_THINKING:
      !strcmp(id,"ai")?CB_AI:!strcmp(id,"oc")?CB_OC:!strcmp(id,"custom1")?CB_CUSTOM1:CB_HOME;
  if(!kind||(seen&(1u<<kind)))return 0;
  seen|=1u<<kind;
  if(cJSON_IsTrue(enabled))layout|=kind<<(4*count++);
 }
 const unsigned base=(1u<<CB_INSPIRATION)|(1u<<CB_THINKING)|(1u<<CB_AI);
 return count&&(seen==(base|(1u<<CB_OC))||seen==(base|(1u<<CB_CUSTOM1)))?layout:0;
}
#endif
static void config_receive(const cJSON *j){
 unsigned version;if(!cJSON_IsObject(j)||!number(cJSON_GetObjectItemCaseSensitive(j,"version"),&version))return;
 const cJSON *settings=cJSON_GetObjectItemCaseSensitive(j,"settings"),*p=cJSON_GetObjectItemCaseSensitive(settings,"batteryPercent"),*s=cJSON_GetObjectItemCaseSensitive(settings,"shakeToFlip");
 const cJSON *k=cJSON_GetObjectItemCaseSensitive(settings,"tripleTapToRecord");
 const cJSON *sections=cJSON_GetObjectItemCaseSensitive(settings,"sections");
 bool has_reader=false;
#ifdef CB_BOARD_V3_NON_TOUCH
 unsigned layout=parse_section_layout(sections);
 if(sections&&!layout)return;
 const cJSON *reader=cJSON_GetObjectItemCaseSensitive(settings,"readerTypography");
 const bool clear=cJSON_IsNull(reader);
 unsigned code=0;
 has_reader=reader&&(!clear||applied_typography!=0);
 if(has_reader&&!clear&&!reader_profile(reader,&code))return;
#endif
 if(!cJSON_IsObject(settings)||(!p&&!s&&!k&&!has_reader&&!cJSON_IsArray(sections))||(p&&!cJSON_IsBool(p))||(s&&!cJSON_IsBool(s))||(k&&!cJSON_IsBool(k)))return;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 bool new_settings=version>applied.version||(version==applied.version&&
     ((k&&applied.format==1)||(has_reader&&applied.format<3)));
#ifdef CB_BOARD_V3_NON_TOUCH
 new_settings=new_settings||(version>=applied.version&&layout&&layout!=applied.sections);
#endif
 bool allowed=new_settings&&!cb_record_active&&!cb_rec_pressed&&!cb_display_busy&&!cb_reconfiguring&&
     !cb_power_shutting_down()&&(!has_reader||!cb_audio_unsaved);
 ui_config_t next=applied;if(allowed)cb_reconfiguring=true;
 xSemaphoreGive(cb_lock);if(!allowed)return;
 bool hw=xSemaphoreTake(cb_hw_lock,0)==pdTRUE,fs=hw&&xSemaphoreTake(cb_fs_lock,0)==pdTRUE;
 bool saved=false;next.version=version;
 if(p)next.percent=cJSON_IsTrue(p);
 if(s)next.shake=cJSON_IsTrue(s);
 if(k)next.knock=cJSON_IsTrue(k);
 cb_cloud_owner(cb_cloud_config(),next.owner);
 if(k&&next.format<2)next.format=2;
 bool reader_only=false,redraw_reader=false;
#ifdef CB_BOARD_V3_NON_TOUCH
 if(has_reader){
  reader_only=(next.typography!=code||next.format<3)&&next.percent==applied.percent&&
              next.shake==applied.shake&&next.knock==applied.knock;
  next.typography=code;if(next.format<3)next.format=3;
 }
 if(layout){
  if(layout!=next.sections)reader_only=false;
  next.sections=layout;next.format=4;
 }
#endif
 const char *key=ui_key(next.format);
 const size_t bytes=ui_size(next.format);
 if(fs&&(!has_reader||(!cb_rec_pressed&&!cb_record_active))){
  nvs_handle_t h;
  if(nvs_open("cb_cloud",NVS_READWRITE,&h)==ESP_OK){
   saved=nvs_set_blob(h,key,&next,bytes)==ESP_OK&&nvs_commit(h)==ESP_OK;nvs_close(h);
  }
  ui_config_t verified;if(saved)saved=load_ui(next.format,&verified)&&!memcmp(&next,&verified,bytes);
 }
 if(fs)xSemaphoreGive(cb_fs_lock);
 if(hw)xSemaphoreGive(cb_hw_lock);
 if(saved&&!reader_only){cb_tools_cloud_shake(next.shake);cb_tools_cloud_knock(next.knock);}
#ifdef CB_BOARD_V3_NON_TOUCH
 if(saved&&reader_only)redraw_reader=!cb_display_is_standby()&&!cb_panel_active()&&!cb_tools_view();
#endif
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(saved){
  applied=next;show_percent=next.percent;
#ifdef CB_BOARD_V3_NON_TOUCH
  cb_workspace_layout_set(next.sections);
  if(cb_selected==CB_BUILTIN_EXPLORE&&!cb_workspace_explore(cb_workspace_layout(&cb_bundle)))
      cb_selected=CB_BUILTIN_HOME;
  if(applied_typography!=next.typography){
   applied_typography=next.typography;
   cb_books_typography_changed_locked(redraw_reader);
  }
#else
  (void)redraw_reader;
#endif
  if(!reader_only)cb_display_requested=cb_selected>=0||cb_builtin_request(cb_selected)||cb_selected==CB_READING||
      cb_selected==CB_LOCAL_SPARK_LIST||cb_selected==CB_LOCAL_SPARK?cb_selected:CB_BUILTIN_HOME;
 }
 cb_reconfiguring=false;xSemaphoreGive(cb_lock);
 if(saved&&!reader_only){cb_cloud_events_refresh_hint();cb_pm_activity();cb_display_activity();}
}
static void review_receive(const cJSON *j){
 const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"id"));
 if(!cb_id_valid(id)||!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j,"signal")))return;
 static char seen_review[CB_ID];if(!strcmp(seen_review,id))return;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 bool allowed=!cb_record_active&&!cb_rec_pressed&&!cb_display_busy&&!cb_reconfiguring&&!cb_power_shutting_down();
 if(allowed)cb_reconfiguring=true;
 xSemaphoreGive(cb_lock);if(!allowed)return;
 bool saved=false,duplicate=false;
 if(xSemaphoreTake(cb_fs_lock,0)==pdTRUE){
  nvs_handle_t h;if(nvs_open("cb_cloud",NVS_READWRITE,&h)==ESP_OK){char old[CB_ID]={0};size_t n=sizeof(old);
   duplicate=nvs_get_str(h,"review_seen",old,&n)==ESP_OK&&!strcmp(old,id);
   saved=duplicate||(nvs_set_str(h,"review_seen",id)==ESP_OK&&nvs_commit(h)==ESP_OK);nvs_close(h);
  }xSemaphoreGive(cb_fs_lock);
 }
 xSemaphoreTake(cb_lock,portMAX_DELAY);cb_reconfiguring=false;xSemaphoreGive(cb_lock);
 if(saved){strcpy(seen_review,id);if(!duplicate){cb_review_light();cb_review_haptic();}}
}
/* Server time in the same authenticated status response avoids reliance on
 * a previously synchronized RTC. This only wakes networking, never the panel. */
static void reminder_receive(const cJSON *reply){
 const cJSON *j=cJSON_GetObjectItemCaseSensitive(reply,"nextReminderUnixMs");
 const cJSON *clock=cJSON_GetObjectItemCaseSensitive(reply,"unixMs");
 if(!cJSON_IsNumber(j)||!cJSON_IsNumber(clock))return;
 double target=cJSON_GetNumberValue(j),server=cJSON_GetNumberValue(clock);
 if(!(server>=1514764800000.&&server<=4102444800000.)||!(target>=0&&target<=4102444800000.)||target!=(uint64_t)target)return;
 uint64_t epoch=(uint64_t)target;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(epoch!=reminder_epoch){
  reminder_epoch=epoch;reminder_wake_at=0;
  if(epoch){uint64_t lead=(uint64_t)server+20000;reminder_wake_at=cb_now()+(epoch>lead?epoch-lead:1);}
 }
 xSemaphoreGive(cb_lock);
}
void cb_cloud_ui_receive(const cJSON *reply){
 if(cb_cloud_enabled()){
  writing_receive(reply);
  reminder_receive(reply);
  config_receive(cJSON_GetObjectItemCaseSensitive(reply,"cloudConfig"));
  review_receive(cJSON_GetObjectItemCaseSensitive(reply,"reviewNotice"));
 }
 /* Paired LAN hosts reuse only the bounded one-shot navigation envelope. */
 const cJSON *j=cJSON_GetObjectItemCaseSensitive(reply,"cloudNavigation");
 const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"operationId")),*revision=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"bundleRevision")),*frame=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j,"frameId"));unsigned ttl;
 if(!cb_id_valid(id)||!cb_id_valid(frame)||!revision||!revision[0]||strlen(revision)>=CB_REVISION||!number(cJSON_GetObjectItemCaseSensitive(j,"expiresInMs"),&ttl)||ttl>15000)return;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 for(unsigned i=0;i<8;i++)if(!strcmp(seen[i],id)){xSemaphoreGive(cb_lock);return;}
 /* Preserve the active command's terminal receipt; the service retries new
  * commands rather than allowing one command to overwrite another in flight. */
 if(nav.id[0]&&nav.phase<2){xSemaphoreGive(cb_lock);return;}
 strcpy(seen[seen_next++%8],id);strcpy(nav.id,id);strcpy(nav.revision,revision);strcpy(nav.frame,frame);nav.expires=cb_now()+ttl;nav.phase=0;nav.state=NULL;
 atomic_store(&nav_until,(uint32_t)nav.expires);atomic_store(&nav_waiting,true);cb_cloud_events_refresh_hint();
 xSemaphoreGive(cb_lock);
}
void cb_cloud_ui_poll(void){
 bool wake=false,prewake=false;
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(cb_cloud_enabled()&&reminder_wake_at&&cb_now()>=reminder_wake_at&&!cb_record_active&&!cb_rec_pressed&&!cb_reconfiguring&&!cb_power_shutting_down()){
  reminder_wake_at=0;prewake=true;
 }
 if(nav.id[0]&&nav.phase<2){
  if(cb_now()>=nav.expires){nav.phase=2;nav.state="expired";atomic_store(&nav_waiting,false);}
  else if(nav.phase==0&&!cb_panel_active()&&!cb_record_active&&!cb_rec_pressed&&!cb_display_busy&&!cb_audio_unsaved&&!cb_reconfiguring&&!cb_power_shutting_down()&&!strcmp(cb_bundle.revision,nav.revision)){
   for(unsigned i=0;i<cb_bundle.count;i++)if(!strcmp(cb_bundle.pages[i].id,nav.frame)){cb_management_cancel_locked();cb_record_ui_browse_locked();cb_selected=(int)i;cb_display_requested=(int)i;cb_notice[0]=0;nav.phase=1;wake=true;break;}
  }
 }
 xSemaphoreGive(cb_lock);
 if(prewake)cb_pm_activity();
 if(wake){cb_tools_exit();cb_pm_activity();cb_display_activity();}
}
void cb_cloud_ui_shown_locked(unsigned version,const cb_page_t *page,const char *revision){
 if(cb_cloud_enabled()&&version==applied.version)displayed=version;
 if(nav.id[0]&&nav.phase==1&&page){
  if(cb_now()>=nav.expires){nav.phase=2;nav.state="expired";}
  else if(!strcmp(page->id,nav.frame)&&!strcmp(revision,nav.revision)){nav.phase=2;nav.state="displayed";}
  else {nav.phase=2;nav.state="failed";}
  atomic_store(&nav_waiting,false);
 }
}
void cb_cloud_ui_status(cJSON *out){
#ifdef CB_BOARD_V3_NON_TOUCH
 cb_cloud_ui_typography_status(out);
#endif
 xSemaphoreTake(cb_lock,portMAX_DELAY);
 if(cb_cloud_enabled()){cJSON_AddNumberToObject(out,"cloudConfigAppliedVersion",applied.version);cJSON_AddNumberToObject(out,"cloudConfigDisplayedVersion",displayed);}
 if(nav.id[0]&&nav.phase==2){cJSON *j=cJSON_AddObjectToObject(out,"cloudNavigation");cJSON_AddStringToObject(j,"operationId",nav.id);cJSON_AddStringToObject(j,"state",nav.state);}
 xSemaphoreGive(cb_lock);
}
