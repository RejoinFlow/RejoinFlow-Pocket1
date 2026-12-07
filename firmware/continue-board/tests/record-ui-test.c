#include "record_ui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
SemaphoreHandle_t cb_lock;
static uint64_t now=1000;
uint64_t cb_now(void){return now;}
static void preview(const char *name,const uint8_t *frame){
 const char *dir=getenv("CB_RECORD_PREVIEW");if(!dir)return;char path[512];snprintf(path,sizeof(path),"%s/%s.pgm",dir,name);
 FILE *f=fopen(path,"wb");assert(f);fprintf(f,"P5\n528 792\n255\n");
 for(unsigned i=0;i<528*792;i++){fputc((frame[i/8]&(0x80u>>(i%8)))?255:0,f);}
 fclose(f);
}
static void saved_ai_recovery(void){
 const char *captures[]={"action-ai","action-oc","record-oc"};
 cb_offline_notice_t notices[]={CB_OFFLINE_QUEUED,CB_OFFLINE_RECEIVER,CB_OFFLINE_LOCAL};
 for(unsigned capture=0;capture<3;capture++)for(unsigned hint=0;hint<3;hint++)for(unsigned cancel=0;cancel<8;cancel++){
  cb_record_t question={0};strcpy(question.id,"late-ai-question");strcpy(question.context.frame_id,captures[capture]);
  strcpy(question.context.thread_id,"same-ai-thread");cb_record_ui_begin_locked(&question,NULL);cb_record_ui_state_locked("board_saved");
  cJSON *receipt=cJSON_Parse("{\"threadId\":\"same-ai-thread\",\"messageId\":\"same-ai-question\"}");assert(receipt);
  /* Exercise receipts arriving both before and after the temporary hint. */
  if(cancel==7)assert(cb_record_ui_saved_locked(question.id,receipt));
  assert(!cb_record_ui_offline_locked(question.id,notices[hint],false,false));
  cb_record_ui_t drawn=cb_record_ui_snapshot();now+=3000;
  assert(!cb_record_ui_offline_locked(question.id,notices[hint],false,false)); /* Still not painted. */
  cb_record_ui_offline_shown_locked(&drawn);now+=1999;
  assert(!cb_record_ui_offline_locked(question.id,notices[hint],false,false));now++;
  assert(!cb_record_ui_offline_locked(question.id,notices[hint],false,false));
  cb_record_ui_t waiting=cb_record_ui_snapshot();assert(waiting.follow&&waiting.card&&waiting.focused&&cb_record_ui_following_locked());
  assert(drawn.revision==waiting.revision&&waiting.offline_notice==notices[hint]);
  if(cancel==1)cb_record_ui_key_locked("back",false);
  else if(cancel==2)cb_record_ui_browse_locked();
  else if(cancel==3){cb_record_t next={0};strcpy(next.id,"next-recording");cb_record_ui_begin_locked(&next,NULL);}
  else if(cancel==4)cb_record_ui_discard_locked();
  else if(cancel==5)cb_record_ui_state_locked("failed");
  bool accepts=cancel==0||cancel==6||cancel==7;
  cb_record_ui_idle_locked();now+=540000;(void)cb_record_ui_snapshot();
  assert(!cb_record_ui_saved_locked("wrong-recording",receipt));
  assert(cb_record_ui_saved_locked(question.id,receipt)==accepts);cJSON_Delete(receipt);
  if(accepts){
   cb_record_ui_state_locked("desktop_received");
   assert(!cb_record_ui_offline_locked(question.id,CB_OFFLINE_NONE,false,false));
   cb_record_ui_t delivered=cb_record_ui_snapshot();
   assert(delivered.card&&delivered.focused&&delivered.follow&&!delivered.offline_notice);
  }
  cJSON *ready=cJSON_Parse("{\"recordingId\":\"late-ai-question\",\"messageId\":\"same-ai-question\",\"resultVersion\":1,\"state\":\"ready\",\"ai\":{\"state\":\"done\",\"messageId\":\"same-ai-answer\"}}");assert(ready);
  if(cancel==6)cJSON_AddBoolToObject(ready,"noSpeech",true);
  assert(cb_record_ui_result_locked(ready)==accepts);cJSON_Delete(ready);
  assert(!cb_record_ui_card_current_locked(question.id,"wrong-question"));
  assert(cb_record_ui_card_current_locked(question.id,"same-ai-question")==((cancel==0)||(cancel==7)));
  if(cancel==0||cancel==7){
   assert(!cb_record_ui_take_late_wake_locked());cb_record_ui_native_locked();
   cb_record_ui_t answer=cb_record_ui_snapshot();assert(answer.card&&answer.focused&&answer.follow);
   assert(cb_record_ui_take_late_wake_locked());assert(!cb_record_ui_take_late_wake_locked());
  }
  if(cancel==6){cb_record_ui_t silent=cb_record_ui_snapshot();assert(silent.card&&silent.failure==5&&!silent.follow&&cb_record_ui_take_late_wake_locked());}
 }
 puts("PASS saved AI/OC questions: two seconds and nine minutes leave in-place waits intact, verified delivery updates the same card; browsing, new capture and discard revoke follow");
}
static void followup_context(void){
 cb_record_t record={0};strcpy(record.id,"first-ai");strcpy(record.context.frame_id,"action-ai");strcpy(record.context.thread_id,"same-ai-thread");
 cb_record_ui_discard_locked();cb_record_ui_begin_locked(&record,"first-question");assert(!cb_record_ui_snapshot().continuation);
 cb_record_ui_native_locked();strcpy(record.id,"second-ai");cb_record_ui_begin_locked(&record,"second-question");assert(cb_record_ui_snapshot().continuation);
 cb_record_ui_browse_locked();strcpy(record.id,"after-browse");cb_record_ui_begin_locked(&record,"third-question");assert(!cb_record_ui_snapshot().continuation);
 strcpy(record.context.thread_id,"different-ai-thread");cb_record_ui_begin_locked(&record,"fourth-question");assert(!cb_record_ui_snapshot().continuation);
 cb_record_ui_state_locked("failed");cb_record_ui_begin_locked(&record,"fifth-question");assert(!cb_record_ui_snapshot().continuation);
 strcpy(record.context.frame_id,"spark-append");cb_record_ui_begin_locked(&record,"note-message");assert(!cb_record_ui_snapshot().continuation);
 puts("PASS follow-up canvas: same focused AI thread only; browse, changed thread, failure and note capture reset it");
}
static void native_note_return(void){
 cb_record_t record={0};strcpy(record.id,"native-return");strcpy(record.context.thread_id,"same-spark");
 cb_record_ui_begin_locked(&record,"native-message");cb_record_ui_state_locked("board_saved");
 cJSON *receipt=cJSON_Parse("{\"threadId\":\"same-spark\",\"messageId\":\"native-message\"}");
 assert(cb_record_ui_saved_locked(record.id,receipt));cJSON_Delete(receipt);
 cJSON *ready=cJSON_Parse("{\"recordingId\":\"native-return\",\"messageId\":\"native-message\",\"state\":\"ready\",\"resultVersion\":1}");
 assert(cb_record_ui_result_locked(ready));cJSON_Delete(ready);cb_record_ui_native_locked();
 cb_bundle_t bundle={0};bundle.count=1;strcpy(bundle.revision,"return-revision");
 bundle.pages[0].detail=0;strcpy(bundle.pages[0].id,"return-frame");strcpy(bundle.pages[0].thread_id,"same-spark");
 cJSON *proof=cJSON_Parse("{\"pages\":[{\"recordingResults\":[{\"recordingId\":\"native-return\",\"messageId\":\"native-message\",\"state\":\"done\",\"resultVersion\":1,\"visible\":true}]}]}");
 assert(cb_record_ui_bind_results_locked(proof,&bundle)==-1);
 now+=3000;assert(cb_record_ui_note_return_locked(&bundle)==-1); /* Text not on glass. */
 cb_record_ui_note_glass_locked(record.id);now+=1799;assert(cb_record_ui_note_return_locked(&bundle)==-1);
 now++;strcpy(bundle.revision,"stale");assert(cb_record_ui_note_return_locked(&bundle)==-1);
 strcpy(bundle.revision,"return-revision");assert(cb_record_ui_note_return_locked(&bundle)==0);
 assert(!cb_record_ui_snapshot().card&&!cb_record_ui_snapshot().follow);
 assert(!strcmp(cb_record_ui_completion_hint_locked(&bundle.pages[0],bundle.revision),"SPARK APPENDED"));
 assert(cb_record_ui_completion_locked(&bundle.pages[0],bundle.revision));
 assert(cb_record_ui_note_return_locked(&bundle)==-1);cJSON_Delete(proof);
 puts("PASS native note: exact membership, physical text reading interval and current revision precede return to Spark");
}
static void writing_workflow_receipt(void){
 const char *token="rw_0123456789abcdef0123456789abcdef0123456789abcdef";
 cb_record_t record={0};strcpy(record.id,"workflow-rec");strcpy(record.context.kind,"inspiration");
 assert(!cb_writing_workflow_freeze(&record.context,"rw_0123"));
 assert(!cb_writing_workflow_token_valid("rw_0123456789abcdef0123456789abcdef0123456789abcdeF"));
 strcpy(record.context.thread_id,"older-note");
 assert(!cb_writing_workflow_freeze(&record.context,token));record.context.thread_id[0]=0;
 assert(cb_writing_workflow_freeze(&record.context,token));
 assert(!cb_writing_workflow_freeze(&record.context,token));
 cb_record_ui_begin_locked(&record,"write-message");cb_record_ui_state_locked("board_saved");
 cb_record_ui_t ui=cb_record_ui_snapshot();assert(ui.new_spark&&ui.writing_requested&&cb_record_ui_writing_needs_result(&ui));
 cJSON *result=cJSON_Parse("{\"recordingId\":\"wrong-recording\",\"messageId\":\"write-message\",\"state\":\"ready\",\"resultVersion\":1,\"writingState\":\"written\"}");
 assert(result&&!cb_record_ui_result_locked(result)&&cb_record_ui_snapshot().writing_state==CB_WRITE_NONE);
 cJSON_ReplaceItemInObjectCaseSensitive(result,"recordingId",cJSON_CreateString(record.id));
 cJSON_ReplaceItemInObjectCaseSensitive(result,"writingState",cJSON_CreateString("queued"));
 assert(cb_record_ui_result_locked(result)&&cb_record_ui_snapshot().writing_state==CB_WRITE_QUEUED);
 now+=2000;
 cJSON_ReplaceItemInObjectCaseSensitive(result,"writingState",cJSON_CreateString("written"));
 assert(cb_record_ui_result_locked(result));
 ui=cb_record_ui_snapshot();assert(ui.writing_state==CB_WRITE_WRITTEN&&!cb_record_ui_writing_needs_result(&ui));
 uint8_t frame[CB_FRAME_BYTES],before[CB_FRAME_BYTES];cb_record_ui_capture_base(frame);memcpy(before,frame,sizeof(frame));
 cb_record_ui_writing_frame(frame,&ui);preview("record-obsidian-written",frame);
 bool any_ink=false;
 for(unsigned i=0;i<sizeof(frame);i++)
     if(frame[i]!=before[i]){assert(i>=154*66&&i<182*66);any_ink=true;}
 assert(any_ink);
 cJSON_ReplaceItemInObjectCaseSensitive(result,"writingState",cJSON_CreateString("queued"));
 assert(!cb_record_ui_result_locked(result)&&cb_record_ui_snapshot().writing_state==CB_WRITE_WRITTEN);
 cb_record_ui_browse_locked();cJSON_Delete(result);
 puts("PASS writing workflow: immutable Home capture token and exact non-regressing external write receipt");
}
int main(void){
 followup_context();
 native_note_return();
 writing_workflow_receipt();
 saved_ai_recovery();
 cb_record_t r={0};strcpy(r.id,"abc12345-id");strcpy(r.created_at,"2026-10-19T02:30:00Z");
 cb_bundle_t b={0};b.count=2;b.pages[0].detail=0;strcpy(b.pages[0].message_id,"recording-message");
 b.pages[1].detail=-1;strcpy(b.pages[1].context.reply_id,"recording-message");
 cb_record_ui_begin_locked(&r,"recording-message");assert(cb_record_ui_bind_locked(&b)==-1);
 cb_record_ui_capturing();cb_record_ui_t u=cb_record_ui_snapshot();assert(u.phase==CB_UI_RECORDING&&!u.card&&u.follow);
 cb_record_ui_state_locked("saving");assert(cb_record_ui_snapshot().card&&cb_record_ui_bind_locked(&b)==-1);
 cb_record_ui_t saving=cb_record_ui_snapshot();
 assert(cb_record_ui_repeat_locked(CB_REC_REPEAT_WAIT));
 cb_record_ui_t holding=cb_record_ui_snapshot();
 assert(holding.phase==CB_UI_SAVING&&holding.repeat==CB_REC_REPEAT_WAIT&&cb_record_ui_frame_superseded(&saving,&holding));
 assert(cb_record_ui_repeat_locked(CB_REC_REPEAT_MISSED));
 cb_record_ui_t missed=cb_record_ui_snapshot();
 assert(missed.repeat==CB_REC_REPEAT_MISSED&&cb_record_ui_frame_superseded(&holding,&missed));
 cb_record_ui_state_locked("board_saved");assert(cb_record_ui_bind_locked(&b)==-1);cb_record_ui_browse_locked();
 assert(cb_record_ui_snapshot().repeat==CB_REC_REPEAT_NONE);
 cb_record_ui_state_locked("desktop_received");assert(!cb_record_ui_snapshot().card);
 puts("PASS recording UI: real capture signal, saving cannot bind, saved placeholder waits for visible detail, late ACK cannot resurface card");
 cb_record_ui_begin_locked(&r,"recording-message");cb_record_ui_state_locked("board_saved");
 assert(cb_record_ui_browse_locked());assert(cb_record_ui_bind_locked(&b)==-1);
 cb_record_ui_state_locked("desktop_received");assert(!cb_record_ui_snapshot().card);
 puts("PASS recording UI: user browsing cancels follow and late receive cannot steal position");
 r.created_at[0]=0;cb_record_ui_begin_locked(&r,"recording-message");cb_record_ui_capturing();u=cb_record_ui_snapshot();assert(!u.stamp[0]);
 cb_record_ui_state_locked("failed");u=cb_record_ui_snapshot();assert(u.card&&!u.follow&&u.phase==CB_UI_FAILED);
 assert(cb_record_ui_bind_locked(&b)==-1);assert(cb_record_ui_action_locked());
 assert(!cb_record_ui_snapshot().waiting_hint);assert(cb_record_ui_browse_locked());
 cb_record_ui_state_locked("desktop_received");assert(!cb_record_ui_snapshot().card);
 puts("PASS recording UI: uncalibrated time remains unknown and failures never become saved placeholders");
 cb_bundle_t cached={.count=3};cached.pages[0]=(cb_page_t){.page=CB_HOME,.detail=-1};
 cached.pages[1]=(cb_page_t){.page=CB_INSPIRATION,.detail=-1};strcpy(cached.pages[1].thread_id,"old");
 cached.pages[2]=(cb_page_t){.page=CB_THINKING,.detail=-1};strcpy(cached.pages[2].thread_id,"reply-parent");
 strcpy(r.created_at,"2026-10-21T08:18:52.000Z");cb_record_ui_begin_locked(&r,"new-message");
 cb_record_ui_state_locked("saving");u=cb_record_ui_snapshot();assert(u.card&&u.phase==CB_UI_SAVING);
 assert(cb_record_ui_list_base(&cached,&u)==1);
 uint8_t pixels[CB_FRAME_BYTES],before[CB_FRAME_BYTES];memset(pixels,255,sizeof(pixels));
 cb_record_ui_frame(pixels,&u,false);preview("record-saving-list",pixels);
 assert(pixels[230*66+4]!=255); /* first-row border exists before upload or ASR */
 cb_record_ui_state_locked("board_saved");u=cb_record_ui_snapshot();cb_record_ui_frame(pixels,&u,false);preview("record-saved-list",pixels);
 cb_record_ui_list_frame(before,&u,0);
 memset(pixels,0x55,sizeof(pixels));cb_record_ui_list_frame(pixels,&u,1);
 assert(!memcmp(pixels,before,sizeof(pixels)));
 memset(pixels,0,sizeof(pixels));cb_record_ui_list_frame(pixels,&u,2);
 assert(!memcmp(pixels,before,sizeof(pixels)));preview("record-clean-over-roaming",pixels);
 assert(cb_record_ui_action_locked());assert(cb_record_ui_snapshot().follow&&!cb_record_ui_snapshot().waiting_hint);
 cb_record_ui_state_locked("desktop_received");u=cb_record_ui_snapshot();u.waiting_hint=false;
 cb_record_ui_frame(pixels,&u,false);preview("record-received-list",pixels);
 assert(cb_record_ui_bind_locked(&cached)==-1&&cb_record_ui_snapshot().card);
 strcpy(cached.pages[1].message_id,"new-message");assert(cb_record_ui_bind_locked(&cached)==-1);cb_record_ui_browse_locked();
 assert(!cb_record_ui_action_locked());
 strcpy(r.context.thread_id,"reply-parent");cb_record_ui_begin_locked(&r,"reply-message");u=cb_record_ui_snapshot();
 assert(cb_record_ui_list_base(&cached,&u)==2);
 puts("PASS immediate list: saving placeholder without network, cached rows preserved, no phantom rows, Action cannot open old target, exact visible detail replaces once");

 cb_record_ui_begin_locked(&r,"older-reply");cb_record_ui_state_locked("desktop_received");
 cJSON *result=cJSON_CreateObject();cJSON_AddStringToObject(result,"recordingId",r.id);cJSON_AddStringToObject(result,"messageId","older-reply");cJSON_AddStringToObject(result,"state","ready");cJSON_AddNumberToObject(result,"resultVersion",7);
 assert(cb_record_ui_result_locked(result));assert(cb_record_ui_snapshot().phase==CB_UI_TEXT_READY);
 cJSON *root=cJSON_CreateObject(),*pages=cJSON_AddArrayToObject(root,"pages");cJSON_AddItemToArray(pages,cJSON_CreateObject());cJSON *row=cJSON_CreateObject(),*members=cJSON_AddArrayToObject(row,"recordingResults");cJSON_AddItemToArray(pages,row);cJSON *member=cJSON_Duplicate(result,true);cJSON_AddItemToArray(members,member);
 cJSON_ReplaceItemInObjectCaseSensitive(member,"resultVersion",cJSON_CreateNumber(6));assert(cb_record_ui_bind_results_locked(root,&cached)==-1);
 cJSON_ReplaceItemInObjectCaseSensitive(member,"resultVersion",cJSON_CreateNumber(7));
 assert(cb_record_ui_bind_results_locked(root,&cached)==-1);
 cached.pages[1].detail=0;strcpy(cached.pages[1].id,"done-frame");strcpy(cached.revision,"bundle-a");cJSON_ReplaceItemInObjectCaseSensitive(member,"state",cJSON_CreateString("done"));
 assert(cb_record_ui_bind_results_locked(root,&cached)==-1);
 cJSON_AddBoolToObject(member,"visible",true);cb_record_ui_history_locked(true);assert(cb_record_ui_bind_results_locked(root,&cached)==-1);cb_record_ui_history_locked(false);assert(cb_record_ui_bind_results_locked(root,&cached)==1);
 assert(!cb_record_ui_snapshot().card&&!cb_record_ui_snapshot().follow);
 assert(!cb_record_ui_completion_locked(&cached.pages[0],cached.revision));
 assert(!cb_record_ui_completion_locked(&cached.pages[1],"stale"));
 assert(cb_record_ui_completion_locked(&cached.pages[1],cached.revision));
 assert(!cb_record_ui_completion_locked(&cached.pages[1],cached.revision));
 assert(!cb_record_ui_result_locked(result)); /* Late ready response cannot restore placeholder. */
 cb_record_ui_begin_locked(&r,"older-reply");cb_record_ui_state_locked("desktop_received");cJSON_ReplaceItemInObjectCaseSensitive(result,"state",cJSON_CreateString("excluded"));assert(cb_record_ui_result_locked(result)&&!cb_record_ui_snapshot().card);
 cb_record_ui_begin_locked(&r,"older-reply");cb_record_ui_state_locked("board_saved");
 cJSON_ReplaceItemInObjectCaseSensitive(result,"state",cJSON_CreateString("ready"));assert(cb_record_ui_result_locked(result));
 cb_record_ui_state_locked("board_saved");assert(cb_record_ui_snapshot().phase==CB_UI_TEXT_READY);
 strcpy(cached.revision,"committed");strcpy(cached.pages[1].id,"cached-list");
 cJSON *refs=cJSON_AddArrayToObject(result,"frames"),*ref=cJSON_CreateObject();cJSON_AddItemToArray(refs,ref);cJSON_AddStringToObject(ref,"bundleRevision","wrong");cJSON_AddStringToObject(ref,"frameId","cached-list");
 assert(cb_record_ui_cached_result_locked(result,&cached)==-1);
 cJSON_ReplaceItemInObjectCaseSensitive(ref,"bundleRevision",cJSON_CreateString("committed"));assert(cb_record_ui_cached_result_locked(result,&cached)==1);assert(!cb_record_ui_snapshot().card);
 assert(!cb_record_ui_result_locked(result)&&cb_record_ui_cached_result_locked(result,&cached)==-1);
 cb_record_ui_begin_locked(&r,"older-reply");cb_record_ui_state_locked("desktop_received");
 /* Manifest-first order: already committed exact membership removes the card
    without first displaying TEXT_READY or waiting for another revision. */
 assert(cb_record_ui_bind_results_locked(root,&cached)==1);
 assert(!cb_record_ui_snapshot().card&&!cb_record_ui_result_locked(result));
 puts("PASS cached/manifest-first results dismiss placeholder once; late result polls never restore it");
 puts("PASS saved-state result recovery, monotonic status and already committed cache reconciliation");
 cJSON_Delete(root);cJSON_Delete(result);puts("PASS exact old-reply membership, newer-result fence and excluded placeholder dismissal");
 cb_record_ui_begin_locked(&r,NULL);cb_record_ui_state_locked("board_saved");
 assert(!cb_record_ui_identity_locked("other-record","cloud-message"));
 assert(cb_record_ui_identity_locked(r.id,"cloud-message"));
 assert(!cb_record_ui_identity_locked(r.id,"different-message"));
 cJSON *failure=cJSON_CreateObject();cJSON_AddStringToObject(failure,"recordingId",r.id);cJSON_AddStringToObject(failure,"messageId","cloud-message");cJSON_AddStringToObject(failure,"state","failed");cJSON_AddStringToObject(failure,"error","provider_not_configured");cJSON_AddNumberToObject(failure,"resultVersion",3);
 assert(cb_record_ui_result_locked(failure));u=cb_record_ui_snapshot();assert(u.phase==CB_UI_RECEIVED&&u.failure==1&&u.card);
 cb_record_ui_frame(pixels,&u,false);preview("record-asr-unconfigured",pixels);
 assert(!cb_record_ui_result_locked(failure));
 cJSON_ReplaceItemInObjectCaseSensitive(failure,"error",cJSON_CreateString("provider_failed"));assert(cb_record_ui_result_locked(failure));assert(cb_record_ui_snapshot().failure==2);
 cJSON_ReplaceItemInObjectCaseSensitive(failure,"resultVersion",cJSON_CreateNumber(2));cJSON_ReplaceItemInObjectCaseSensitive(failure,"state",cJSON_CreateString("ready"));assert(!cb_record_ui_result_locked(failure));
 cJSON_ReplaceItemInObjectCaseSensitive(failure,"resultVersion",cJSON_CreateNumber(4));assert(cb_record_ui_result_locked(failure));u=cb_record_ui_snapshot();assert(u.phase==CB_UI_TEXT_READY&&!u.failure);
 cb_record_ui_browse_locked();assert(!cb_record_ui_identity_locked(r.id,"cloud-message"));assert(!cb_record_ui_result_locked(failure));cJSON_Delete(failure);
 puts("PASS authenticated cloud message binding, explicit ASR failure, monotonic recovery and no late follow after browsing");
 cb_context_t next={0};strcpy(r.context.thread_id,"frozen-parent");cb_record_ui_begin_locked(&r,"parent-message");cb_record_ui_state_locked("board_saved");
 assert(cb_record_ui_context_locked(&next)&&!strcmp(next.thread_id,"frozen-parent"));cb_record_ui_browse_locked();assert(!cb_record_ui_context_locked(&next));
 puts("PASS repeat recording inherits only the still-visible frozen note; browsing history blocks automatic final-page jumps");
 /* A real ready/receipt binds a new note before its cloud bitmap exists. */
 memset(&r.context,0,sizeof(r.context));strcpy(r.context.kind,"inspiration");cb_record_ui_begin_locked(&r,NULL);cb_record_ui_capturing();
 assert(!cb_record_ui_thread_locked("old-record","new-cloud-thread"));assert(cb_record_ui_thread_locked(r.id,"new-cloud-thread"));
 assert(!cb_record_ui_snapshot().append_note);assert(!cb_record_ui_thread_locked(r.id,"wrong-thread"));cb_record_ui_state_locked("board_saved");
 assert(cb_record_ui_context_locked(&next)&&!strcmp(next.thread_id,"new-cloud-thread")&&!next.reply_id[0]);
 cJSON *receipt=cJSON_Parse("{\"threadId\":\"new-cloud-thread\",\"messageId\":\"new-cloud-message\"}");assert(cb_record_ui_saved_locked(r.id,receipt));assert(cb_record_ui_context_locked(&next)&&!strcmp(next.reply_id,"new-cloud-message"));
 cb_record_ui_native_locked();cb_record_ui_note_glass_locked(r.id);
 assert(cb_record_ui_context_locked(&next)&&!strcmp(next.kind,"reply")&&
        !strcmp(next.thread_id,"new-cloud-thread")&&!strcmp(next.reply_id,"new-cloud-message"));
 cb_record_ui_browse_locked();assert(!cb_record_ui_saved_locked(r.id,receipt));cJSON_Delete(receipt);
 strcpy(r.context.frame_id,"action-ai");strcpy(r.context.thread_id,"conversation");cb_record_ui_begin_locked(&r,NULL);cb_record_ui_state_locked("board_saved");
 u=cb_record_ui_snapshot();cb_record_ui_list_frame(pixels,&u,0);preview("ai-release",pixels);assert(!u.append_note);assert(cb_record_ui_snapshot().ask&&!cb_record_ui_context_locked(&next)&&cb_record_ui_ai_context_locked(&next)&&!strcmp(next.thread_id,"conversation"));
 const char *question_token="msq_0123456789abcdef0123456789abcdef0123456789abcdef";
 cb_record_ui_mindshell_shown_locked(question_token);assert(cb_record_ui_ai_context_locked(&next)&&strncmp(next.revision,"msq_",4));
 cb_record_ui_native_locked();cb_record_ui_mindshell_shown_locked(question_token);assert(cb_record_ui_ai_context_locked(&next)&&!strcmp(next.revision,question_token));
 cb_record_ui_mindshell_shown_locked("msq_invalid");assert(cb_record_ui_ai_context_locked(&next)&&!strcmp(next.revision,question_token));
 cb_record_ui_mindshell_shown_locked("");assert(cb_record_ui_ai_context_locked(&next)&&!next.revision[0]);
 /* Leaving an answer and reopening a normal cached note in the same thread
    must let REC capture that displayed note's reply context. */
 assert(cb_record_ui_ai_thread_locked("conversation"));
 cb_record_ui_browse_locked();
 assert(!cb_record_ui_ai_thread_locked("conversation")&&!cb_record_ui_context_locked(&next));
 r.context.frame_id[0]=0;strcpy(r.context.thread_id,"frozen-parent");
 puts("PASS exact ready thread and durable reply binding before bitmap; stale/foreign routing rejected; notes and AI context separated");
 /* Offline delivery is UI-only. Time is measured from the visible notice,
    not from release or the writer's completion. */
 cb_record_ui_begin_locked(&r,"offline-message");cb_record_ui_capturing();cb_record_ui_state_locked("saving");
 assert(!cb_record_ui_offline_locked(r.id,CB_OFFLINE_QUEUED,false,false));
 assert(!cb_record_ui_snapshot().offline_notice);
 cb_record_ui_state_locked("board_saved");
 assert(!cb_record_ui_offline_locked(r.id,CB_OFFLINE_QUEUED,false,true));
 assert(!cb_record_ui_snapshot().offline_notice);
 assert(!cb_record_ui_offline_locked(r.id,CB_OFFLINE_QUEUED,false,false));
 now+=6000;assert(!cb_record_ui_offline_locked(r.id,CB_OFFLINE_QUEUED,false,false));
 u=cb_record_ui_snapshot();assert(u.offline_notice==CB_OFFLINE_QUEUED);cb_record_ui_offline_shown_locked(&u);
 now+=1999;assert(!cb_record_ui_offline_locked(r.id,CB_OFFLINE_NONE,false,false));
 assert(cb_record_ui_snapshot().card);now++;
 assert(cb_record_ui_offline_locked(r.id,CB_OFFLINE_NONE,false,false));
 assert(!cb_record_ui_snapshot().card&&cb_record_ui_snapshot().follow);
 cb_record_ui_state_locked("desktop_received");assert(cb_record_ui_snapshot().follow);
 cb_record_ui_begin_locked(&r,"another-message");cb_record_ui_state_locked("board_saved");
 assert(!cb_record_ui_offline_locked(r.id,CB_OFFLINE_LOCAL,false,false));
 u=cb_record_ui_snapshot();assert(u.offline_notice==CB_OFFLINE_LOCAL);cb_record_ui_offline_shown_locked(&u);
 now+=2001;assert(!cb_record_ui_offline_locked(r.id,CB_OFFLINE_QUEUED,true,false));
 assert(!cb_record_ui_snapshot().offline_notice && cb_record_ui_snapshot().follow);
 assert(!cb_record_ui_offline_locked(r.id,CB_OFFLINE_QUEUED,false,false));
 u=cb_record_ui_snapshot();cb_record_ui_offline_shown_locked(&u);assert(cb_record_ui_key_locked("action",false));
 now+=2001;assert(!cb_record_ui_offline_locked(r.id,CB_OFFLINE_QUEUED,false,false)&&cb_record_ui_snapshot().actions);
 cb_record_ui_begin_locked(&r,"another-message");cb_record_ui_offline_shown_locked(&u);
 assert(!cb_record_ui_offline_locked("old-turn",CB_OFFLINE_QUEUED,false,false)&&cb_record_ui_snapshot().follow);
 puts("PASS offline notice: verified local save, paint-based expiry, late receipts, paused uploads, text and manual navigation");
 /* A disconnected cloud recording has no message identity until its durable
    upload receipt. Only that exact reply may reopen it on reconnection. */
 cb_record_ui_begin_locked(&r,NULL);cb_record_ui_state_locked("board_saved");
 assert(!cb_record_ui_offline_locked(r.id,CB_OFFLINE_QUEUED,false,false));
 u=cb_record_ui_snapshot();cb_record_ui_offline_shown_locked(&u);now+=2100;
 assert(cb_record_ui_offline_locked(r.id,CB_OFFLINE_NONE,false,false));
 assert(cb_record_ui_snapshot().follow&&!cb_record_ui_snapshot().card&&!cb_record_ui_snapshot().message[0]);
 cJSON *queued_receipt=cJSON_CreateObject();cJSON_AddStringToObject(queued_receipt,"threadId",r.context.thread_id);
 cJSON_AddStringToObject(queued_receipt,"messageId","queued-message");
 assert(!cb_record_ui_saved_locked("other-recording",queued_receipt));
 assert(cb_record_ui_saved_locked(r.id,queued_receipt));cJSON_Delete(queued_receipt);
 cb_record_ui_state_locked("desktop_received");
 cJSON *queued_ready=cJSON_CreateObject();cJSON_AddStringToObject(queued_ready,"recordingId",r.id);
 cJSON_AddStringToObject(queued_ready,"messageId","foreign-message");cJSON_AddStringToObject(queued_ready,"state","ready");
 cJSON_AddNumberToObject(queued_ready,"resultVersion",1);
 assert(!cb_record_ui_result_locked(queued_ready));
 assert(!cb_record_ui_card_current_locked(r.id,"queued-message"));
 cJSON_ReplaceItemInObject(queued_ready,"messageId",cJSON_CreateString("queued-message"));
 assert(cb_record_ui_result_locked(queued_ready));cJSON_Delete(queued_ready);
 assert(cb_record_ui_card_current_locked(r.id,"queued-message"));
 cb_record_ui_native_locked();assert(cb_record_ui_snapshot().card&&cb_record_ui_take_late_wake_locked());
 puts("PASS offline queued Spark: durable matching upload receipt and transcript reopen the same recording");
 /* Keeping a recording on-device is an explicit upload policy. */
 cb_record_ui_begin_locked(&r,NULL);cb_record_ui_state_locked("board_saved");
 cb_record_ui_offline_locked(r.id,CB_OFFLINE_LOCAL,false,false);
 u=cb_record_ui_snapshot();cb_record_ui_offline_shown_locked(&u);now+=2100;
 assert(cb_record_ui_offline_locked(r.id,CB_OFFLINE_LOCAL,false,false));
 assert(!cb_record_ui_snapshot().follow&&!cb_record_ui_snapshot().card);
 /* A warm but slow receiver may finish after automatic return. Only this
    recording may reopen, and any real navigation cancels that interest. */
 for(unsigned cancel=0;cancel<3;cancel++){
  cb_record_ui_begin_locked(&r,"late-message");cb_record_ui_state_locked("board_saved");
  cb_record_ui_offline_locked(r.id,CB_TRANSCRIPT_PENDING,false,false);
  u=cb_record_ui_snapshot();cb_record_ui_offline_shown_locked(&u);now+=2100;
  assert(cb_record_ui_offline_locked(r.id,CB_TRANSCRIPT_PENDING,false,false));
  assert(!cb_record_ui_snapshot().focused && !cb_record_ui_snapshot().card && !cb_record_ui_following_locked());
  cJSON *ready=cJSON_CreateObject();cJSON_AddStringToObject(ready,"recordingId",r.id);
  cJSON_AddStringToObject(ready,"messageId","late-message");cJSON_AddStringToObject(ready,"state","ready");cJSON_AddNumberToObject(ready,"resultVersion",1);
  if(cancel==1)cb_record_ui_key_locked("left",false);
  if(cancel==2){now+=120001;(void)cb_record_ui_snapshot();}
  (void)cb_record_ui_result_locked(ready);cJSON_Delete(ready);
  assert(!cb_record_ui_card_current_locked("another-turn","late-message"));
  assert(cb_record_ui_card_current_locked(r.id,"late-message")==(cancel!=1));
  if(!cancel){cb_record_ui_native_locked();assert(cb_record_ui_snapshot().focused && cb_record_ui_snapshot().card);}
 }
 puts("PASS delayed text survives slow uploads and reopens the matching Spark; intentional navigation cancels");
 memset(pixels,0x55,sizeof(pixels));memcpy(before,pixels,sizeof(before));cb_record_ui_tabs(pixels,CB_AI);
 assert(!memcmp(pixels,before,98*66) && !memcmp(pixels+154*66,before+154*66,CB_FRAME_BYTES-154*66));
 assert(memcmp(pixels+98*66,before+98*66,56*66));
 memcpy(before,pixels,sizeof(before));cb_record_ui_tabs(pixels,CB_HOME);assert(!memcmp(pixels,before,sizeof(before)));
 cb_record_ui_tabs(pixels,CB_OC);assert(memcmp(pixels+98*66,before+98*66,56*66));
 puts("PASS legacy cache tab strip keeps every note body pixel and home intact, OC has its own selection");
 /* A backend state transition never consumes another one-second ink refresh. */
 cb_record_ui_begin_locked(&r,"quiet-message");cb_record_ui_capturing();
 u=cb_record_ui_snapshot();unsigned visual=u.revision;
 cb_record_ui_state_locked("saving");assert(cb_record_ui_snapshot().revision==visual+1);visual++;
 cb_record_ui_capturing();assert(cb_record_ui_snapshot().phase==CB_UI_SAVING&&cb_record_ui_snapshot().revision==visual);
 now+=100;cb_record_ui_state_locked("board_saved");assert(cb_record_ui_snapshot().revision==visual);
 now+=100;cb_record_ui_state_locked("desktop_received");assert(cb_record_ui_snapshot().revision==visual);
 now+=1299;u=cb_record_ui_snapshot();assert(!u.wait_elapsed&&u.revision==visual);
 now++;u=cb_record_ui_snapshot();assert(!u.wait_elapsed&&u.revision==visual);
 now+=10000;assert(cb_record_ui_snapshot().revision==visual);
 cb_record_ui_frame(pixels,&u,false);preview("record-quiet-wait",pixels);
 memset(pixels,0x5a,sizeof(pixels));memcpy(before,pixels,sizeof(before));
 cb_record_ui_append_wait(pixels,&u,true);
 assert(!memcmp(pixels,before,680*66));
 memset(before+680*66,255,112*66);assert(!memcmp(pixels+680*66,before+680*66,112*66));
 cb_record_ui_t later=u;later.revision+=10;later.phase=CB_UI_TEXT_READY;
 assert(!cb_record_ui_frame_superseded(&u,&later));
 later.history=true;assert(cb_record_ui_frame_superseded(&u,&later));later.history=false;
 later.follow=false;assert(cb_record_ui_frame_superseded(&u,&later));later.follow=true;
 strcpy(later.id,"next-recording");assert(cb_record_ui_frame_superseded(&u,&later));
 later=u;later.failure=2;assert(cb_record_ui_frame_superseded(&u,&later));
 later=u;later.phase=CB_UI_RECORDING;assert(cb_record_ui_frame_superseded(&later,&u));
 cb_record_ui_begin_locked(&r,"quiet-message");cb_record_ui_state_locked("saving");u=cb_record_ui_snapshot();
 assert(!u.wait_elapsed);cb_record_ui_frame(pixels,&u,false);preview("record-quiet-grace",pixels);
 visual=u.revision;cb_record_ui_state_locked("failed");u=cb_record_ui_snapshot();assert(u.revision>visual&&u.phase==CB_UI_FAILED);
 cb_record_ui_frame(pixels,&u,false);preview("record-quiet-error",pixels);
 const char *text_frame=getenv("CB_RECORD_TEXT_FRAME");
 if(text_frame){
  bool compact=getenv("CB_RECORD_COMPACT")!=NULL;u.compact_text=compact;
  FILE *f=fopen(text_frame,"rb");assert(f&&fread(before,1,CB_FRAME_BYTES,f)==CB_FRAME_BYTES);fclose(f);
  cb_record_ui_capture_base(pixels);memcpy(pixels+154*66,before+154*66,((compact?780:680)-154)*66);
  u.phase=CB_UI_TEXT_READY;u.failure=0;u.wait_elapsed=true;
  cb_record_ui_append_wait(pixels,&u,true);preview("record-direct-text",pixels);
  assert(!memcmp(pixels+154*66,before+154*66,(680-154)*66));
  cb_record_ui_after_hint(pixels,2,true);preview("record-text-offline",pixels);
  cb_record_ui_t answer_ui=u;answer_ui.ask=true;cb_record_ui_list_frame(pixels,&answer_ui,0);memcpy(pixels+154*66,before+154*66,((compact?780:680)-154)*66);cb_record_ui_append_wait(pixels,&answer_ui,true);preview("ai-direct-answer",pixels);
  answer_ui.ai_pending=true;answer_ui.follow=true;answer_ui.ai_seconds=3;cb_record_ui_ai_wait(pixels,&answer_ui);preview("ai-thinking",pixels);
  answer_ui.ai_streaming=true;answer_ui.ai_seconds=5;cb_record_ui_ai_wait(pixels,&answer_ui);preview("ai-streaming",pixels);
  cb_record_ui_list_frame(pixels,&u,0);memcpy(pixels+154*66,before+154*66,(680-154)*66);
  cb_record_ui_after_hint(pixels,7,true);preview("spark-append-return",pixels);

 }
 /* An AI question's final transcript is not its answer. */
 strcpy(r.id,"ask-question");strcpy(r.context.frame_id,"action-ai");
 cb_record_ui_begin_locked(&r,"ask-message");cb_record_ui_state_locked("board_saved");
 cJSON *ar=cJSON_Parse("{\"recordingId\":\"ask-question\",\"messageId\":\"ask-message\",\"resultVersion\":1,\"state\":\"ready\",\"ai\":{\"state\":\"queued\"},\"frames\":[{\"bundleRevision\":\"answer-rev\",\"frameId\":\"answer-frame\"}]}");
 strcpy(b.revision,"answer-rev");strcpy(b.pages[0].id,"answer-frame");b.pages[0].detail=0;
 assert(cb_record_ui_result_locked(ar));assert(cb_record_ui_cached_result_locked(ar,&b)==-1);
 cb_record_ui_t waiting=cb_record_ui_snapshot();assert(waiting.ai_pending);now+=1000;cb_record_ui_t tick=cb_record_ui_snapshot();assert(tick.ai_seconds==waiting.ai_seconds+1&&tick.revision==waiting.revision);
 memset(pixels,255,CB_FRAME_BYTES);cb_record_ui_ai_wait(pixels,&waiting);memcpy(before,pixels,CB_FRAME_BYTES);
 memset(pixels,255,CB_FRAME_BYTES);cb_record_ui_ai_wait(pixels,&tick);assert(!memcmp(pixels,before,CB_FRAME_BYTES));
 cb_record_ui_t delivery_wait=waiting;delivery_wait.phase=CB_UI_SAVING;
 memset(pixels,255,CB_FRAME_BYTES);cb_record_ui_ai_wait(pixels,&delivery_wait);assert(memcmp(pixels,before,CB_FRAME_BYTES));
 memcpy(before,pixels,CB_FRAME_BYTES);delivery_wait.phase=CB_UI_SAVED;
 memset(pixels,255,CB_FRAME_BYTES);cb_record_ui_ai_wait(pixels,&delivery_wait);assert(memcmp(pixels,before,CB_FRAME_BYTES));
 memcpy(before,pixels,CB_FRAME_BYTES);delivery_wait.phase=CB_UI_RECEIVED;
 memset(pixels,255,CB_FRAME_BYTES);cb_record_ui_ai_wait(pixels,&delivery_wait);assert(memcmp(pixels,before,CB_FRAME_BYTES));
 memcpy(before,pixels,CB_FRAME_BYTES);delivery_wait.ai_streaming=true;
 memset(pixels,255,CB_FRAME_BYTES);cb_record_ui_ai_wait(pixels,&delivery_wait);assert(memcmp(pixels,before,CB_FRAME_BYTES));
 now+=59000;cb_record_ui_t minute_wait=cb_record_ui_snapshot();assert(minute_wait.ai_seconds==waiting.ai_seconds+60&&minute_wait.revision==waiting.revision);
 assert(cb_record_ui_answer_current_locked("ask-question","ask-message"));assert(!cb_record_ui_answer_current_locked("other","ask-message"));
 assert(cb_record_ui_bind_results_locked(ar,&b)==-1);
 cJSON *ai=cJSON_GetObjectItemCaseSensitive(ar,"ai");cJSON_ReplaceItemInObjectCaseSensitive(ai,"state",cJSON_CreateString("failed"));cJSON_AddStringToObject(ai,"error","provider_not_configured");
 assert(cb_record_ui_result_locked(ar));assert(cb_record_ui_snapshot().failure==3);

 cJSON_ReplaceItemInObjectCaseSensitive(ai,"error",cJSON_CreateString("invalid_tool_arguments"));
 cJSON_ReplaceItemInObjectCaseSensitive(ar,"state",cJSON_CreateString("running"));
 assert(cb_record_ui_result_locked(ar));
 assert(!cb_record_ui_snapshot().failure&&cb_record_ui_snapshot().ai_pending);
 cJSON_ReplaceItemInObjectCaseSensitive(ar,"state",cJSON_CreateString("ready"));
 cJSON_ReplaceItemInObjectCaseSensitive(ar,"messageId",cJSON_CreateString("stale-message"));
 assert(!cb_record_ui_result_locked(ar)&&!cb_record_ui_snapshot().failure);
 cJSON_ReplaceItemInObjectCaseSensitive(ar,"messageId",cJSON_CreateString("ask-message"));

 const struct {const char *code;unsigned failure;} provider_errors[]={
  {"quota_exceeded",6},{"provider_timeout",7},{"provider_auth_failed",8},
  {"provider_unavailable",12},{"invalid_tool_arguments",CB_UI_AI_INVALID_TOOL},{"unsafe \"upstream detail\"",4},
 };
 for(unsigned i=0;i<sizeof(provider_errors)/sizeof(*provider_errors);i++){
  cJSON_ReplaceItemInObjectCaseSensitive(ai,"error",cJSON_CreateString(provider_errors[i].code));
  assert(cb_record_ui_result_locked(ar));
  cb_record_ui_t failure_ui=cb_record_ui_snapshot();
  assert(failure_ui.failure==provider_errors[i].failure&&!failure_ui.ai_pending);
  assert(!cb_record_ui_result_locked(ar));
  cb_record_ui_list_frame(pixels,&failure_ui,0);
  if(i)assert(memcmp(before,pixels,CB_FRAME_BYTES));
  memcpy(before,pixels,CB_FRAME_BYTES);
  if(failure_ui.failure==4||failure_ui.failure==12||failure_ui.failure==CB_UI_AI_INVALID_TOOL){
   const char *image=failure_ui.failure==12?"ai-service-unavailable":
       failure_ui.failure==CB_UI_AI_INVALID_TOOL?"ai-reply-could-not-finish":"ai-no-reply-audio-saved";
   preview(image,pixels);
   memset(pixels,0x55,CB_FRAME_BYTES);
   cb_record_ui_append_wait(pixels,&failure_ui,true);
   assert(pixels[303*66]==0x55&&pixels[350*66]==0x55&&pixels[679*66]==0x55);
   assert(!memcmp(pixels+304*66,before+304*66,46*66));
  }
 }
 cb_record_ui_t failed_ask=cb_record_ui_snapshot();
 assert(cb_record_ui_retry_eligible(&failed_ask)&&!cb_record_ui_retry_current_locked(ar));
 cJSON_ReplaceItemInObjectCaseSensitive(ai,"state",cJSON_CreateString("queued"));
 cJSON_AddStringToObject(ai,"jobId","browser-retry");
 cJSON_AddStringToObject(ai,"retryOf","browser-retry");
 assert(!cb_record_ui_retry_current_locked(ar));
 cJSON_ReplaceItemInObjectCaseSensitive(ai,"retryOf",cJSON_CreateString("prior-ask"));
 cJSON_ReplaceItemInObjectCaseSensitive(ar,"messageId",cJSON_CreateString("other-question"));
 assert(!cb_record_ui_retry_current_locked(ar));
 cJSON_ReplaceItemInObjectCaseSensitive(ar,"messageId",cJSON_CreateString("ask-message"));
 cJSON_ReplaceItemInObjectCaseSensitive(ar,"resultVersion",cJSON_CreateNumber(failed_ask.result_version-1));
 assert(!cb_record_ui_retry_current_locked(ar));
 cJSON_ReplaceItemInObjectCaseSensitive(ar,"resultVersion",cJSON_CreateNumber(failed_ask.result_version));
 assert(cb_record_ui_retry_current_locked(ar));
 cb_record_ui_t departed=failed_ask;departed.focused=false;
 assert(!cb_record_ui_retry_eligible(&departed));
 departed=failed_ask;departed.oc=true;
 assert(!cb_record_ui_retry_eligible(&departed));
 assert(cb_record_ui_result_locked(ar));
 assert(!cb_record_ui_snapshot().failure&&cb_record_ui_snapshot().ai_pending);
 cJSON_DeleteItemFromObjectCaseSensitive(ai,"retryOf");
 cJSON_ReplaceItemInObjectCaseSensitive(ai,"state",cJSON_CreateString("done"));cJSON_AddStringToObject(ai,"messageId","exact-answer");
 cb_record_ui_result_locked(ar);assert(cb_record_ui_cached_result_locked(ar,&b)==0);
 cb_record_ui_t done_wait=cb_record_ui_snapshot();assert(!done_wait.ai_pending);now+=2000;assert(cb_record_ui_snapshot().revision==done_wait.revision);
 /* A fresh followed Action context is required; cached_result above has
    already stopped following the old completed answer. */
 cb_record_ui_begin_locked(&r,"ask-message");cb_record_ui_state_locked("board_saved");
 cJSON_ReplaceItemInObjectCaseSensitive(ai,"state",cJSON_CreateString("queued"));cb_record_ui_result_locked(ar);assert(cb_record_ui_snapshot().ai_pending);
 cJSON_DeleteItemFromObjectCaseSensitive(ar,"ai");cJSON *final_card=cJSON_AddObjectToObject(ar,"cardPreview");cJSON_AddBoolToObject(final_card,"final",true);
 cb_record_ui_result_locked(ar);assert(!cb_record_ui_snapshot().ai_pending);
 cJSON *task_action=cJSON_AddObjectToObject(ar,"taskAction");cJSON_AddStringToObject(task_action,"state","pending_host");
 cb_record_ui_result_locked(ar);assert(!cb_record_ui_snapshot().ai_pending);
 cJSON_ReplaceItemInObjectCaseSensitive(task_action,"state",cJSON_CreateString("resolving"));cb_record_ui_result_locked(ar);assert(cb_record_ui_snapshot().ai_pending);
 assert(cb_record_ui_completion_hint_locked(&b.pages[0],b.revision)==NULL);cJSON_Delete(ar);
 /* The focused Spark survives final-frame binding and repeated REC. */
 memset(&r.context,0,sizeof(r.context));strcpy(r.id,"first-local");
 cb_record_ui_begin_locked(&r,"first-message");cb_record_ui_state_locked("board_saved");
 assert(cb_record_ui_context_locked(&next)&&!strcmp(next.frame_id,"spark-append")&&!strcmp(next.revision,"first-local"));
 assert(cb_record_ui_thread_locked(r.id,"same-spark"));
 for(unsigned round=0;round<20;round++){
   cb_context_t context;assert(cb_record_ui_context_locked(&context)&&!strcmp(context.thread_id,"same-spark"));
   snprintf(r.id,sizeof(r.id),"append-%u",round);r.context=context;cb_record_ui_begin_locked(&r,"append-message");cb_record_ui_state_locked("desktop_received");
   cJSON *done=cJSON_Parse("{\"recordingId\":\"placeholder\",\"messageId\":\"append-message\",\"resultVersion\":1,\"state\":\"ready\",\"frames\":[{\"bundleRevision\":\"answer-rev\",\"frameId\":\"answer-frame\"}]}");
   cJSON_ReplaceItemInObjectCaseSensitive(done,"recordingId",cJSON_CreateString(r.id));assert(cb_record_ui_result_locked(done));assert(cb_record_ui_cached_result_locked(done,&b)==0);cJSON_Delete(done);
   assert(cb_record_ui_snapshot().focused&&!cb_record_ui_snapshot().follow);
 }
 cb_record_ui_browse_locked();assert(!cb_record_ui_context_locked(&next));
 puts("PASS focused Spark: 20 consecutive appends across final frames; pending local anchor; Back exits");
 r.context.frame_id[0]=0;r.context.thread_id[0]=0;
 cb_record_ui_begin_locked(&r,"offline-message");cb_record_ui_capturing();
 cb_record_ui_state_locked("saving");now+=1800;cb_record_ui_state_locked("board_saved");now+=15000;
 assert(!cb_record_ui_expire_locked(r.id,false)&&cb_record_ui_snapshot().card);
 assert(cb_record_ui_key_locked("action",false)&&cb_record_ui_snapshot().actions);
 assert(cb_record_ui_key_locked("right",false)&&cb_record_ui_snapshot().actions);
 assert(cb_record_ui_key_locked("action",false)&&!cb_record_ui_snapshot().actions);
 cb_record_ui_state_locked("desktop_received");assert(cb_record_ui_snapshot().card);
 cJSON *silent=cJSON_CreateObject();cJSON_AddStringToObject(silent,"recordingId",r.id);
 cJSON_AddStringToObject(silent,"messageId","offline-message");cJSON_AddStringToObject(silent,"state","ready");
 cJSON_AddNumberToObject(silent,"resultVersion",3);cJSON_AddBoolToObject(silent,"noSpeech",true);
 assert(cb_record_ui_result_locked(silent));assert(!cb_record_ui_snapshot().card&&!cb_record_ui_snapshot().follow);cJSON_Delete(silent);
 cb_record_ui_begin_locked(&r,"failed");cb_record_ui_state_locked("failed");now+=3000;
 assert(!cb_record_ui_expire_locked(r.id,true));assert(cb_record_ui_expire_locked(r.id,false));
 cb_record_ui_begin_locked(&r,"second");cb_record_ui_state_locked("saving");assert(cb_record_ui_key_locked("back",false));
 assert(!cb_record_ui_snapshot().follow&&!cb_record_ui_snapshot().card);
 puts("PASS capture owns keys, delayed text keeps this card, no speech auto-dismisses, Back cancels follow, unsafe RAM retained");
 puts("PASS quiet release: no success-stage refresh, note waiting remains quiet; AI seconds stay diagnostic without pixel/revision ticks, text keeps actionable choices, errors immediate, navigation cancels stale canvas");
 /* New OC requires its actual menu ink, keeps the old turn untouched, and
  * removes every inherited append/question identity before the next capture. */
 strcpy(r.context.frame_id,"action-oc");strcpy(r.context.thread_id,"old-oc-thread");strcpy(r.context.reply_id,"old-message");
 strcpy(r.context.revision,"msq_000000000000000000000000000000000000000000000000");
 cb_record_ui_begin_locked(&r,"old-message");cb_record_ui_state_locked("saving");
 cb_record_ui_oc_menu_locked(NULL);assert(cb_record_ui_key_locked("action",false));assert(cb_record_ui_snapshot().actions);
 cb_record_ui_t menu_ink=cb_record_ui_snapshot();cb_record_ui_actions_shown_locked(&menu_ink);
 cb_audio_unsaved=true;assert(cb_record_ui_key_locked("action",false)&&cb_record_ui_snapshot().actions);cb_audio_unsaved=false;
 assert(cb_record_ui_key_locked("action",false));cb_record_ui_t fresh=cb_record_ui_snapshot();
 assert(fresh.new_oc&&fresh.oc&&fresh.card&&!fresh.follow&&!fresh.thread[0]&&!fresh.id[0]);
 cb_context_t empty={0};assert(cb_record_ui_ai_context_locked(&empty));
 assert(!strcmp(empty.kind,"inspiration")&&!empty.thread_id[0]&&!empty.reply_id[0]&&!empty.revision[0]);
 assert(!cb_record_ui_thread_locked(r.id,"old-oc-thread"));
 cb_record_ui_mindshell_shown_locked(r.context.revision);assert(cb_record_ui_ai_context_locked(&empty)&&!empty.revision[0]);
 cb_record_ui_list_frame(pixels,&fresh,0);preview("oc-new",pixels);
 assert(cb_record_ui_key_locked("back",false)&&!cb_record_ui_ai_context_locked(&empty));
 cb_record_ui_oc_menu_locked(&r.context);menu_ink=cb_record_ui_snapshot();cb_record_ui_actions_frame(pixels,true,true);preview("oc-menu",pixels);
 assert(cb_record_ui_ai_context_locked(&empty)&&!strcmp(empty.thread_id,"old-oc-thread"));
 cb_record_ui_actions_shown_locked(&menu_ink);assert(cb_record_ui_key_locked("action",false));
 assert(!cb_record_ui_key_locked("left",true)&&!cb_record_ui_snapshot().new_oc);
 puts("PASS new OC: physically shown menu, explicit confirm, cleared old context, late identity ignored, Back/navigation cancel without sending");
 return 0;
}
