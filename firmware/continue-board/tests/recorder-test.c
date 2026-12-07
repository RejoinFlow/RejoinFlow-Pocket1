/* Real recorder persistence bridge. The capture driver is independently tested
 * in audio_test.c; here queue completion and storage outcomes are deterministic. */
#include "app.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../main/recorder.c"
bool cb_clock_format_utc(uint64_t epoch_ms,bool include_milliseconds,char out[25]){
 assert(!include_milliseconds);
 time_t seconds=(time_t)(epoch_ms/1000);struct tm utc;
 return gmtime_s(&utc,&seconds)==0&&strftime(out,25,"%Y-%m-%dT%H:%M:%SZ",&utc)==20;
}
atomic_bool cb_record_stop,cb_safe,cb_record_active,cb_always_on;
uint8_t *cb_pcm,*cb_pcm_second;
SemaphoreHandle_t cb_lock;
char cb_last_error[160];
uint64_t cb_unix_ms,cb_sync_ms;
static unsigned reserves,commits,captures,pm,case_kind,cancels;
static unsigned network_saves,notes_saved,live_cancelled,live_finished;
static int waiting_writer;
static bool live_open;
static cb_record_extra_t stored_extra[31];static cb_record_t stored_record[31];
static bool queue_fail,storage_fail;static char current_excerpt='A';
static cb_record_t live_records[3];static unsigned live_begins,live_ends;
void cb_live_begin_reading(const cb_record_t *r,const char *turn,unsigned segment,const cb_frozen_reading_t *reading){if(case_kind==9)assert(!reading);else assert(reading&&reading->excerpt[0]=='A');assert(segment==live_begins&&!strcmp(turn,"first_segment")&&!live_open);live_records[live_begins++]=*r;live_open=true;}
uint64_t cb_now(void){return 0;}
char cb_notice[40];
void cb_network_upload_wake(void){}
void cb_network_record_saved(int slot,const char *id){(void)slot;assert(id&&id[0]);network_saves++;}
void cb_live_persisted(int slot,const cb_record_t *r,const cb_record_extra_t *e,const cb_frozen_reading_t *reading){(void)slot;(void)e;(void)reading;assert(cb_hash_valid(r->hash)&&commits>0&&!strcmp(stored_record[commits-1].id,r->id));}
void cb_live_end(bool cancel){live_ends++;if(live_open){live_open=false;if(cancel)live_cancelled++;else live_finished++;}}
void cb_books_suspend(void){}
void cb_books_note_saved(const cb_record_t *record,const cb_record_extra_t *extra){(void)record;(void)extra;notes_saved++;}
void cb_books_frozen_context_locked(cb_record_extra_t *e,cb_frozen_reading_t *r){memset(r,0,sizeof(*r));strcpy(e->book_id,"shown_book");e->book_page=2;strcpy(r->book_id,"shown_book");r->excerpt[0]=current_excerpt;r->page=2;}
void cb_record_set_state(const char *state){(void)state;}
void cb_notify(const char *notice){(void)notice;}
void cb_error(const char *error){snprintf(cb_last_error,sizeof(cb_last_error),"%s",error);}
void cb_pm_work_begin(void){pm++;}
void cb_pm_work_end(void){assert(pm);pm--;}
bool cb_spi_card_ready(void){return false;}
int cb_storage_reserve(void){reserves++;if(case_kind==19&&reserves==2)assert(cb_recorder_cancel_active_locked());return (case_kind==6||case_kind==20||(case_kind==7&&reserves>1)||storage_fail)?-1:0;}
#ifdef CB_BOARD_V3_NON_TOUCH
int cb_storage_reserve_short_internal(size_t minimum,size_t *max){
 if(case_kind!=20)return -1;
 assert(minimum==CB_RATE*2u);*max=CB_PCM_BYTES/2u;return CB_FLASH_FILE_BASE;
}
bool cb_local_spark_remember(const cb_record_t *record,const cb_record_extra_t *extra){(void)record;(void)extra;return true;}
#endif
int cb_storage_reserve_internal(void){return -1;}
void cb_storage_cancel(int slot){assert(slot==0);cancels++;}
bool cb_storage_commit_reading(int slot,const cb_record_t *r,const cb_record_extra_t *e,const cb_frozen_reading_t *f,const uint8_t *pcm){if(storage_fail)return false;if(case_kind==9)assert(!f&&!e->book_id[0]);else assert(f&&f->excerpt[0]=='A'&&f->page==2);assert(slot==(case_kind==20?CB_FLASH_FILE_BASE:0)&&commits<31);assert(pcm[0]==0x5a);stored_record[commits]=*r;stored_extra[commits]=*e;commits++;return true;}
void cb_id(char out[33]){snprintf(out,33,"segment_%u",commits);}
int mbedtls_sha256(const unsigned char *data,size_t n,unsigned char *out,int is224){(void)data;(void)n;(void)is224;memset(out,0xaa,32);return 0;}
QueueHandle_t xQueueCreate(unsigned count,unsigned bytes){assert(count==2&&bytes==sizeof(unsigned));return (void *)1;}
int xQueueReceive(QueueHandle_t q,void *out,uint32_t ticks){(void)q;(void)out;(void)ticks;return 0;}
static void write_buffer(unsigned i){if(persist(i)){memset(buffers[i].pcm,0,buffers[i].record.bytes);buffers[i].state=0;buffers[i].slot=-1;}else{failed=true;cb_audio_unsaved=true;buffers[i].state=2;}}
int xQueueSend(QueueHandle_t q,const void *item,uint32_t ticks){(void)q;(void)ticks;unsigned i=*(const unsigned *)item;if(queue_fail)return 0;if(case_kind==15||case_kind==18){assert(waiting_writer<0);waiting_writer=(int)i;}else write_buffer(i);return 1;}
int xTaskCreate(void (*fn)(void *),const char *name,uint32_t stack,void *arg,unsigned priority,void **handle){(void)fn;(void)name;(void)stack;(void)arg;(void)priority;(void)handle;return 1;}
void vTaskDelay(uint32_t ticks){(void)ticks;assert(waiting_writer>=0&&cb_record_discard&&cb_record_stop);unsigned i=(unsigned)waiting_writer;waiting_writer=-1;write_buffer(i);}
bool cb_capture_stream(uint8_t *pcm,cb_segment_sink_t sink,void *ctx,const char **error,bool desktop_dictation){
 assert(desktop_dictation==(case_kind==9));
 assert(reserves==1&&!commits);captures++;memset(pcm,0x5a,19200);*error=NULL;
 if(case_kind==11){
  cb_record_provisional=false;
  for(unsigned i=0;i<31;i++){
   memset(pcm,0x5a,128);pcm=sink(pcm,19200,i==30,ctx);assert(pcm);
  }
  return true;
 }
 if(case_kind==10){cb_record_provisional=false;cb_recorder_capture_fault();assert(sink(pcm,128,true,ctx));return false;}
 if(case_kind==13){cb_record_provisional=false;assert(sink(pcm,19168,true,ctx));return true;}
 if(case_kind==14||case_kind==15||case_kind==18){
  cb_record_provisional=false;
  if(case_kind!=14){pcm=sink(pcm,19200,false,ctx);assert(pcm==cb_pcm_second&&waiting_writer==0&&!commits);memset(pcm,0x5a,19200);}
  assert(cb_recorder_cancel_active_locked()&&cb_record_discard&&cb_record_stop);
  assert(!cb_recorder_cancel_active_locked());
  if(case_kind==18)storage_fail=true;
  assert(sink(pcm,19200,true,ctx)==pcm);
  for(unsigned i=0;i<19200;i++)assert(!pcm[i]);
  return true;
 }
 if(case_kind==16){cb_record_provisional=false;cb_record_stop=true;assert(!cb_recorder_cancel_active_locked()&&!cb_record_discard);assert(sink(pcm,19200,true,ctx));return true;}
 if(case_kind==19){cb_record_provisional=false;assert(sink(pcm,19200,false,ctx)==pcm&&cb_record_discard&&cb_record_stop);return true;}
 if(case_kind==12){cb_record_stop=true;*error="REC released before capture was ready";return false;}
 if(case_kind==0){cb_record_discard=true;assert(sink(pcm,19200,true,ctx));return true;}
 if(case_kind==1){cb_record_provisional=false;assert(sink(pcm,19200,true,ctx));return true;}
 if(case_kind==2){cb_record_provisional=false;uint8_t *next=sink(pcm,19200,false,ctx);assert(next==cb_pcm_second);current_excerpt='B';memset(next,0x5a,128);assert(sink(next,128,true,ctx));return true;}
 if(case_kind==3){cb_record_provisional=false;assert(!sink(pcm,19200,true,ctx));return false;}
 if(case_kind==4){cb_record_discard=true;cb_safe=false;assert(sink(pcm,19200,true,ctx));return false;}
 if(case_kind==5){storage_fail=true;cb_record_provisional=false;(void)sink(pcm,19200,true,ctx);return true;}
 if(case_kind==7||case_kind==9){cb_record_provisional=false;assert(sink(pcm,19200,false,ctx));assert(cb_record_stop);return true;}
 if(case_kind==8){*error="I2S start failed";return false;}
 assert(!"unknown test case");return false;
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_capture_stream_limited(uint8_t *pcm,size_t limit,cb_segment_sink_t sink,void *ctx,const char **error,bool desktop_dictation){
 assert(case_kind==20&&!desktop_dictation&&limit==CB_PCM_BYTES/2u&&reserves==1&&!commits);
 captures++;cb_record_provisional=false;cb_record_stop=true;*error=NULL;
 memset(pcm,0x5a,limit);return sink(pcm,limit,true,ctx)!=NULL;
}
#endif
static void run(unsigned which){
 cb_always_on=which==11;case_kind=which;current_excerpt='A';live_begins=live_ends=0;reserves=commits=captures=cancels=0;queue_fail=which==3;storage_fail=false;cb_audio_unsaved=false;cb_record_discard=false;cb_record_provisional=true;cb_record_stop=false;cb_safe=true;
 network_saves=notes_saved=live_cancelled=live_finished=0;waiting_writer=-1;live_open=false;cb_record_active=true;
 for(unsigned i=0;i<2;i++){buffers[i].state=0;buffers[i].slot=-1;}
 cb_record_t r={.id="first_segment",.context={.kind="inspiration"}};
 if(which==2){strcpy(r.context.kind,"reply");strcpy(r.context.thread_id,"capsule_thread");strcpy(r.context.reply_id,"ca_answer");r.context.time_known=true;cb_unix_ms=1704067200000u;cb_sync_ms=0;}
 if(which==9)strcpy(r.context.frame_id,"action-dictation");
 if(which==10)strcpy(r.context.frame_id,"action-ai");
 cb_recorder_freeze_context_locked();current_excerpt='B'; /* UI/navigation may change before task runs. */
 if(which==17)assert(cb_recorder_cancel_active_locked());
 bool ok=cb_recorder_run(&r);cb_record_active=false;
 assert(captures==(which==6||which==17?0:1)&&!pm&&waiting_writer<0);
 if(which==0){assert(ok&&discarded&&!commits&&reserves==1&&cancels==1&&!cb_audio_unsaved);for(unsigned i=0;i<128;i++)assert(!cb_pcm[i]);}
 if(which==1){assert(ok&&!discarded&&commits==1&&stored_extra[0].session_ended&&!strcmp(stored_extra[0].session_id,r.id));}
 if(which==2){assert(ok&&commits==2&&!stored_extra[0].session_ended&&stored_extra[1].session_ended&&stored_extra[1].segment_index==1);assert(!strcmp(stored_extra[0].session_id,stored_extra[1].session_id)&&strcmp(stored_record[0].id,stored_record[1].id));}
 if(which==2){assert(!strcmp(stored_record[1].created_at,"2024-01-01T00:01:00Z"));assert(live_begins==2&&live_ends>=2);for(unsigned i=0;i<2;i++)assert(!strcmp(live_records[i].id,stored_record[i].id));}
 if(which==2)for(unsigned i=0;i<2;i++){assert(!strcmp(stored_record[i].context.kind,"reply"));assert(!strcmp(stored_record[i].context.thread_id,"capsule_thread"));assert(!strcmp(stored_record[i].context.reply_id,"ca_answer"));}
 if(which==3||which==5){assert(!ok&&cb_audio_unsaved&&buffers[0].state==2&&cb_pcm[0]==0x5a);}
 if(which==4)assert(!ok&&!cb_safe&&cancels==1);
 if(which==6)assert(!ok&&!captures&&!commits&&!cb_audio_unsaved&&!strcmp(cb_recorder_failure_notice(),"OUTBOX FULL"));
 if(which==9)assert(!live_begins);
 if(which==11){
  assert(ok&&captures==1&&commits==31&&!live_begins);
  for(unsigned i=0;i<30;i++)assert(stored_extra[i].segment_index==i&&!strcmp(stored_extra[i].session_id,r.id)&&stored_extra[i].session_ended==(i==29));
  assert(stored_extra[30].segment_index==0&&stored_extra[30].session_ended&&!strcmp(stored_extra[30].session_id,stored_record[30].id)&&strcmp(stored_record[30].id,r.id));
 }
 if(which==10)assert(!ok&&commits==1&&!stored_extra[0].session_ended&&!strcmp(stored_record[0].context.frame_id,"action-ai"));
 if(which==13)assert(ok&&cb_recorder_discarded()&&!commits&&!cb_audio_unsaved&&cancels==1);
 if(which==12)assert(ok&&cb_recorder_discarded()&&!commits&&!cb_audio_unsaved);
 if(which==7||which==9)assert(ok&&commits==1&&stored_extra[0].session_ended&&cb_record_stop&&!cb_audio_unsaved);
 if(which==8)assert(!ok&&!commits&&cancels==1&&buffers[0].slot==-1);
 if(which==14)assert(ok&&discarded&&!commits&&!network_saves&&!notes_saved&&live_cancelled==1&&!live_finished&&cancels==1);
 if(which==15)assert(ok&&discarded&&commits==1&&network_saves==1&&notes_saved==1&&live_cancelled==1&&live_finished==1&&cancels==1&&!cb_audio_unsaved);
 if(which==16)assert(ok&&!discarded&&commits==1&&network_saves==1&&notes_saved==1&&!live_cancelled&&live_finished==1);
 if(which==17)assert(ok&&discarded&&!reserves&&!commits&&!network_saves&&!notes_saved&&!live_begins);
 if(which==18)assert(!ok&&discarded&&cb_audio_unsaved&&buffers[0].state==2&&cb_pcm[0]==0x5a&&!commits&&!network_saves&&!notes_saved&&live_cancelled==1);
 if(which==19)assert(ok&&discarded&&!commits&&!network_saves&&!notes_saved&&reserves==2&&cancels==2&&live_cancelled==1&&!live_finished);
 if(which==20)assert(ok&&!discarded&&reserves==1&&commits==1&&stored_record[0].duration_ms==30000&&
    stored_extra[0].session_ended&&stored_extra[0].segment_index==0&&network_saves==1&&!cb_audio_unsaved);
}
static void recovery(void){
 const char *errors[]={"Storage full or unavailable: audio retained in RAM; keep device powered",
  "Previous audio is still in RAM; keep power and free recording space",
  "Recording stopped: storage unavailable","Unrelated power failure"};
 for(unsigned i=0;i<4;i++){
  run(5);cb_error(errors[i]);unsigned before=commits;
  recover_retained();assert(cb_audio_unsaved&&buffers[0].state==2&&cb_pcm[0]==0x5a&&commits==before&&!strcmp(cb_last_error,errors[i]));
  storage_fail=false;cb_record_active=true;recover_retained();assert(cb_audio_unsaved&&commits==before);cb_record_active=false;
  recover_retained();assert(!cb_audio_unsaved&&buffers[0].state==0&&!cb_pcm[0]&&commits==before+1&&!pm);
  assert(!strcmp(stored_record[commits-1].id,"first_segment"));
  assert(i==3?!strcmp(cb_last_error,errors[i]):!cb_last_error[0]);
  recover_retained();assert(commits==before+1);
 }
}
int main(void){
 cb_pcm=malloc(CB_PCM_BYTES);cb_pcm_second=malloc(CB_PCM_BYTES);assert(cb_pcm&&cb_pcm_second&&cb_recorder_start());
 for(unsigned i=0;i<20;i++)run(i);
#ifdef CB_BOARD_V3_NON_TOUCH
 run(20);puts("PASS V3 recorder: full outbox admits one short reserved segment and preserves its exact receipt identity");
#endif
 recovery();puts("PASS recorder: cancellation, exact commits and retained PCM recovery");
 free(cb_pcm);free(cb_pcm_second);return 0;
}

bool cb_settings_upload_allowed(void){return true;}
