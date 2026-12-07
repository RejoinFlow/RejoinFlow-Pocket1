#include "record_ui.h"
#include "home_dashboard.h"
#include "bitmap_rle.h"
#ifdef CB_BOARD_V3_NON_TOUCH
#include "book_decoder.h"
#include "phone_qr.h"
#include "zhihu_explore.h"
#include "zhihu_explore.generated.h"
#endif
#include "peripherals.h"
#include <interaction.generated.h>
#include <recording_writing_workflow.generated.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
static cb_record_ui_t current;
static cb_context_t frozen_context;
static unsigned oc_menu_shown;
static void strip_copy(uint8_t *,const uint8_t *,unsigned,unsigned);
static bool note_saved,note_on_glass;
static uint64_t note_visible_at;
#ifdef CB_BOARD_V3_NON_TOUCH
static bool reading_review_on_glass,reading_review_confirmable,reading_has_preview;
static bool reading_review_split,reading_review_expandable;
#endif
static uint64_t writing_received_at,writing_shown_at;
#ifdef CB_BOARD_V3_NON_TOUCH
unsigned cb_zhihu_explore_snapshot_count(void){
    return sizeof(cb_explore_topics)/sizeof(*cb_explore_topics);
}

const char *cb_zhihu_explore_snapshot_id(unsigned row){
    return row<cb_zhihu_explore_snapshot_count()?cb_explore_topics[row].id:"";
}

/* One display-task buffer is enough for the largest 448-by-70 title. */
static void explore_strip(uint8_t *frame,const cb_explore_strip_t *strip,unsigned x,unsigned y){
    static uint8_t pixels[56*70];
    const unsigned length=strip->stride*strip->rows;
    if(length>sizeof(pixels)||!cb_static_ink_decode(pixels,length,strip->bits,strip->bytes))return;
    for(unsigned r=0;r<strip->rows;r++)
        memcpy(frame+(y+r)*66+x/8,pixels+r*strip->stride,strip->stride);
}

static void explore_rule(uint8_t *frame,unsigned top){
    memset(frame+top*66+5,0,56);
}

void cb_zhihu_explore_footer(uint8_t *frame,bool pinned,bool pin_failed){
    explore_strip(frame,pin_failed?&cb_explore_pin_failed_strip:
                  pinned?&cb_explore_pinned_strip:&cb_explore_pin_strip,40,670);
    explore_strip(frame,&cb_explore_open_strip,40,706);
}

void cb_zhihu_explore_frame(uint8_t *frame,cb_page_t *page,const cb_explore_view_t *view){
    memset(frame,255,CB_FRAME_BYTES);
    page->page=CB_CUSTOM1;
    page->detail=view->mode==CB_EXPLORE_LIST?-1:0;
    strcpy(page->id,cb_zhihu_explore_frame_id(view->mode));
    strcpy(page->message_id,view->question);
    if(view->mode==CB_EXPLORE_QR){
        explore_strip(frame,&cb_explore_scan_strip,40,183);
        cb_phone_zhihu_question_qr_draw(frame,104,242,320,view->question);
        explore_strip(frame,&cb_explore_back_strip,40,675);
        return;
    }
    const unsigned row=view->row<cb_zhihu_explore_snapshot_count()?view->row:0;
    explore_strip(frame,&cb_explore_snapshot_strip,40,175);
    explore_rule(frame,220);
    if(view->mode==CB_EXPLORE_DETAIL){
        explore_strip(frame,&cb_explore_topics[row].title,40,249);
        explore_rule(frame,340);
        explore_strip(frame,&cb_explore_reflect_strip,40,374);
        explore_strip(frame,&cb_explore_topics[row].prompt,40,416);
        cb_zhihu_explore_footer(frame,view->pinned,view->pin_failed);
        return;
    }
    for(unsigned i=0;i<cb_zhihu_explore_snapshot_count();i++){
        const unsigned top=240+i*132;
        explore_strip(frame,&cb_explore_topics[i].title,40,top+17);
        if(i==row)for(unsigned y=top;y<top+96;y++)frame[y*66+3]&=0x0f;
        explore_rule(frame,top+112);
    }
    explore_strip(frame,&cb_explore_choose_strip,40,675);
}

void cb_zhihu_explore_home_frame(uint8_t *frame,bool pinned,bool selected){
    if(!pinned)return;
    explore_strip(frame,&cb_explore_home_strip,344,244);
    if(selected)memset(frame+274*66+43,0,17);
}
void cb_zhihu_explore_viewpoint(uint8_t *frame,unsigned y){
    explore_strip(frame,&cb_explore_viewpoint_strip,40,y);
}
bool cb_zhihu_explore_note_title(uint8_t *frame,unsigned y,const char *id){
    for(unsigned row=0;row<cb_zhihu_explore_snapshot_count();row++){
        if(strcmp(cb_explore_topics[row].id,id))continue;
        explore_strip(frame,&cb_explore_topics[row].title,40,y);
        return true;
    }
    explore_strip(frame,&cb_explore_question_strip,40,y);
    cb_ui_ascii_text(frame,id,40,y+32);
    return false;
}
void cb_record_ui_local_spark_menu(uint8_t *frame,unsigned selected,bool send,bool remove){
    const cb_explore_strip_t *const rows[]={
        send?&cb_explore_spark_send_strip:&cb_explore_spark_send_wait_strip,
        &cb_explore_spark_retry_strip,
        remove?&cb_explore_spark_delete_strip:&cb_explore_spark_delete_disabled_strip,
        &cb_explore_spark_back_strip,
    };
    memset(frame+395*66,0xff,(738-395)*66);
    explore_strip(frame,&cb_explore_spark_menu_strip,40,400);
    explore_rule(frame,441);
    for(unsigned i=0;i<sizeof(rows)/sizeof(*rows);i++){
        const unsigned y=460+i*55;
        explore_strip(frame,rows[i],40,y);
        if(i==selected)for(unsigned line=y-3;line<y+28;line++)frame[line*66+3]&=0x0f;
    }
}
void cb_record_ui_spark_wait(uint8_t *frame,unsigned top,bool online){
    explore_strip(frame,online?&cb_explore_spark_wait_strip:&cb_explore_spark_offline_strip,40,top);
}
void cb_record_ui_focus_home(uint8_t *frame,bool selected){
    explore_strip(frame,&cb_explore_focus_strip,40,244);
    if(selected)memset(frame+274*66+5,0,17);
}
void cb_record_ui_focus_frame(uint8_t *frame,const cb_focus_session_t *session,unsigned selected,unsigned lamp,uint64_t now){
    const cb_explore_strip_t *const brightness[]={&cb_explore_focus_off_strip,
        &cb_explore_focus_warm_strip,&cb_explore_focus_bright_strip};
    const cb_explore_strip_t *const rows[]={&cb_explore_focus_lamp_strip,
        &cb_explore_focus_duration_strip,session->ends?&cb_explore_focus_pause_strip:
        session->paused?&cb_explore_focus_continue_strip:&cb_explore_focus_start_strip,
        &cb_explore_focus_end_strip};
    explore_strip(frame,&cb_explore_focus_strip,40,168);
    explore_rule(frame,222);
    char value[24];
    if(session->ends||session->paused||session->completed){
        const unsigned minutes=(unsigned)((cb_focus_remaining(session,now)+59999u)/60000u);
        snprintf(value,sizeof(value),"%u min",minutes);
        cb_ui_ascii_text(frame,value,40,252);
        if(session->completed)explore_strip(frame,&cb_explore_focus_done_strip,40,292);
    }
    for(unsigned i=0;i<sizeof(rows)/sizeof(*rows);i++){
        const unsigned y=350+i*68;
        explore_strip(frame,rows[i],40,y);
        if(i==selected)for(unsigned line=y-3;line<y+29;line++)frame[line*66+3]&=0x0f;
        explore_rule(frame,y+42);
    }
    explore_strip(frame,brightness[lamp<3?lamp:0],336,350);
    snprintf(value,sizeof(value),"%u min",cb_focus_duration(session));
    cb_ui_ascii_text(frame,value,336,418);
    if(session->ends)explore_strip(frame,&cb_explore_focus_leave_strip,40,668);
}
#endif
bool cb_record_ui_writing_needs_result(const cb_record_ui_t *ui){
    return ui->writing_requested&&ui->writing_state<=CB_WRITE_QUEUED&&ui->released_at&&
           cb_now()-ui->released_at<30000;
}
static bool hold_for_writing(void){
    if(cb_record_ui_writing_needs_result(&current))return true;
    return current.writing_state>=CB_WRITE_WRITTEN&&cb_now()-writing_received_at<8000&&
           (!writing_shown_at||cb_now()-writing_shown_at<2200);
}
void cb_record_ui_text_layout_locked(unsigned version){current.compact_text=version==2;}
void cb_record_ui_note_glass_locked(const char *recording){
    note_on_glass=recording&&current.card&&!current.ask&&!current.actions&&!strcmp(recording,current.id);
    if(note_on_glass&&current.native_card&&current.phase==CB_UI_TEXT_READY&&!note_visible_at)note_visible_at=cb_now();
}
static bool confirmed_note(void){
    return note_saved&&note_on_glass&&current.card&&!current.reading&&!current.ask&&!current.actions&&!current.failure&&
       cb_id_valid(current.thread)&&cb_id_valid(current.message);
}
void cb_record_ui_note_status_locked(cJSON *report){
    if(!confirmed_note())return;
    cJSON *note=cJSON_AddObjectToObject(report,"nativeNoteDisplay");
    if(!note)return;
    cJSON_AddStringToObject(note,"recordingId",current.id);cJSON_AddStringToObject(note,"threadId",current.thread);
    cJSON_AddStringToObject(note,"messageId",current.message);
}
bool cb_record_ui_handoff_locked(cb_page_t *source,char revision[CB_REVISION]){
    if(!confirmed_note())return false;
    memset(source,0,sizeof(*source));source->page=CB_INSPIRATION;source->detail=0;source->context=frozen_context;
    strcpy(source->id,"native-note");strcpy(source->thread_id,current.thread);strcpy(source->message_id,current.message);
    strcpy(revision,current.id);return true;
}
static uint64_t offline_until;
static bool awaiting_late_text,late_result_wake;
bool cb_record_ui_take_late_wake_locked(void){
    bool wake=late_result_wake;late_result_wake=false;return wake;
}
void cb_record_ui_idle_locked(void){
    if(current.ask&&current.card&&current.focused&&current.follow&&current.ai_pending&&!current.actions&&!current.history)
        awaiting_late_text=true;
}
static bool capture_trace_pending;
static cb_record_ui_t capture_trace;
static uint64_t capture_trace_at;
static char completed_frame[CB_ID],completed_revision[CB_REVISION];
static void completion_bind(const cb_bundle_t *b,unsigned i){if(awaiting_late_text||current.new_spark)late_result_wake=true;awaiting_late_text=false;strcpy(completed_frame,b->pages[i].id);strcpy(completed_revision,b->revision);}
bool cb_record_ui_completion_locked(const cb_page_t *p,const char *revision){
 if(!completed_frame[0]||!p||strcmp(completed_frame,p->id)||strcmp(completed_revision,revision))return false;
 completed_frame[0]=completed_revision[0]=0;return true;
}
static void trace_state(void){printf("CB_METRIC {\"v\":1,\"kind\":\"record_state\",\"uptimeMs\":%llu,\"recordingId\":\"%s\",\"phase\":%u,\"card\":%s,\"follow\":%s,\"append\":%s}\n",(unsigned long long)cb_now(),current.id,(unsigned)current.phase,current.card?"true":"false",current.follow?"true":"false",current.thread[0]?"true":"false");}
bool cb_record_ui_context_locked(cb_context_t *out){if(current.ask||current.reading||!current.focused||current.phase<CB_UI_SAVING||current.phase==CB_UI_FAILED||(!frozen_context.thread_id[0]&&!frozen_context.revision[0]))return false;*out=frozen_context;return true;}
bool cb_record_ui_ai_context_locked(cb_context_t *out){
 if(current.focused&&current.new_oc){*out=frozen_context;return true;}
 if(current.reading||!current.focused||current.phase==CB_UI_FAILED||(!frozen_context.thread_id[0]&&!frozen_context.revision[0]))return false;
 *out=frozen_context;return true;
}
bool cb_record_ui_thread_locked(const char *id,const char *thread){
 if(!current.follow||current.phase==CB_UI_FAILED||!id||strcmp(id,current.id)||!cb_id_valid(thread))return false;
 if(current.thread[0]&&strcmp(current.thread,thread))return false;
 strcpy(current.thread,thread);strcpy(frozen_context.kind,"reply");strcpy(frozen_context.thread_id,thread);return true;
}
bool cb_record_ui_saved_locked(const char *id,const cJSON *receipt){
 const char *thread=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(receipt,"threadId"));
 const char *message=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(receipt,"messageId"));
 if(!current.follow||current.phase==CB_UI_FAILED||!id||strcmp(id,current.id)||!cb_id_valid(thread)||!cb_id_valid(message))return false;
 if((current.thread[0]&&strcmp(current.thread,thread))||(current.message[0]&&strcmp(current.message,message)))return false;
 strcpy(current.message,message);(void)cb_record_ui_thread_locked(id,thread);strcpy(frozen_context.reply_id,message);note_saved=true;return true;
}
const char *cb_record_ui_completion_hint_locked(const cb_page_t *page,const char *revision){
 if(current.ask)return NULL;
 if(!completed_frame[0]||!page||strcmp(completed_frame,page->id)||strcmp(completed_revision,revision))return NULL;
 return current.append_note?"SPARK APPENDED":"SPARK SAVED";
}
bool cb_record_ui_following_locked(void){return current.follow&&current.focused&&!current.reading;}
bool cb_record_ui_oc_locked(void){return current.focused&&current.oc;}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_record_ui_kanshan_locked(void){return current.focused&&current.kanshan;}
#endif
bool cb_record_ui_ai_thread_locked(const char *thread){return current.focused&&current.ask&&thread&&thread[0]&&!strcmp(current.thread,thread);}
void cb_record_ui_begin_locked(const cb_record_t *record,const char *message_id){
    bool continuation=current.ask&&current.focused&&current.follow&&!current.failure&&cb_capture_ask(record->context.frame_id)&&record->context.thread_id[0]&&!strcmp(record->context.thread_id,current.thread);
    note_saved=note_on_glass=false;note_visible_at=0;
    completed_frame[0]=completed_revision[0]=0;
    unsigned revision=current.revision+1;memset(&current,0,sizeof(current));current.revision=revision;
    awaiting_late_text=late_result_wake=false;offline_until=0;
    writing_received_at=writing_shown_at=0;
    current.phase=CB_UI_STARTING;current.follow=true;current.focused=true;current.ask=cb_capture_ask(record->context.frame_id);current.oc=cb_capture_oc(record->context.frame_id);
    current.continuation=continuation;
    current.append_note=!current.ask&&(record->context.thread_id[0]||!strcmp(record->context.frame_id,"spark-append"));
    current.writing_requested=!strcmp(record->context.frame_id,CB_RECORDING_WRITING_WORKFLOW_FRAME_ID)&&
                              cb_writing_workflow_token_valid(record->context.revision);
    current.new_spark=!current.ask&&!current.append_note&&(!record->context.frame_id[0]||current.writing_requested)&&
                      !strcmp(record->context.kind,"inspiration");
#ifdef CB_BOARD_V3_NON_TOUCH
    current.zhihu=cb_zhihu_annotation_id(record->context.frame_id)!=NULL;
    current.kanshan=!strcmp(record->context.frame_id,CB_KANSHAN_CAPTURE_FRAME);
    current.card=current.ask;
    current.home_spark=current.new_spark&&!current.writing_requested&&
        (cb_display_home_capture_locked()||cb_display_sparks_capture_locked());
#endif
    strcpy(current.id,record->id);strcpy(current.stamp,record->created_at);
    strcpy(current.thread,record->context.thread_id);frozen_context=record->context;
    if(!current.zhihu&&!current.thread[0]&&strcmp(frozen_context.frame_id,"spark-append")&&!(current.ask&&cb_id_valid(frozen_context.revision))){strcpy(frozen_context.frame_id,"spark-append");strcpy(frozen_context.revision,record->id);}
    if(message_id&&cb_id_valid(message_id))strcpy(current.message,message_id);
    trace_state();
}
void cb_record_ui_keep_reading_locked(void){
    /* The book owns the screen. Delivery and indexing still use the original Spark. */
    current.reading=true;current.new_spark=false;
#ifdef CB_BOARD_V3_NON_TOUCH
    current.home_spark=false;
    reading_has_preview=false;
    cb_record_ui_reading_review_shown_locked(NULL,false,false);
#else
    current.follow=false;current.focused=false;
#endif
}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_record_ui_zhihu_current_locked(const char *question){
    const char *original=current.zhihu?cb_zhihu_annotation_id(frozen_context.frame_id):NULL;
    return original&&(current.follow||current.card)&&!strcmp(question,original);
}
static bool annotation_selected_locked(void){
    return current.zhihu?cb_zhihu_explore_annotation_locked(&cb_displayed):cb_selected==CB_READING;
}
bool cb_record_ui_reading_wait_locked(void){
    if(!current.reading||!current.follow||current.phase<CB_UI_SAVED||current.phase>=CB_UI_FAILED)return false;
    return true;
}
void cb_record_ui_reading_text_locked(const char *id){
    if(!current.reading||!current.follow||!current.focused||current.failure||!annotation_selected_locked()||
       current.phase<CB_UI_RECORDING||current.phase>=CB_UI_FAILED||strcmp(id,current.id))return;
    reading_has_preview=true;
    current.card=true;
}
bool cb_record_ui_reading_continue_locked(void){
    return reading_review_on_glass&&current.reading&&current.card&&current.follow&&current.focused&&
        current.phase>=CB_UI_SAVED&&current.phase<CB_UI_FAILED;
}
const char *cb_record_ui_reading_available_locked(void){
    return current.reading&&current.follow&&!current.failure&&!current.card&&current.phase>=CB_UI_SAVED&&
        current.phase<CB_UI_FAILED&&(reading_has_preview||current.native_card)?current.id:NULL;
}
bool cb_record_ui_reading_preview_locked(const char *id){
    if(!current.reading||!current.follow||current.card||current.failure||cb_record_active||
       current.phase<CB_UI_SAVED||current.phase>=CB_UI_FAILED||cb_selected!=CB_READING||
       strcmp(id,current.id))return false;
    current.card=true;current.reading_full_review=true;current.revision++;
    return true;
}
void cb_record_ui_reading_review_shown_locked(const cb_record_ui_t *drawn,bool split,bool text_shown){
    reading_review_on_glass=drawn&&current.card&&current.reading&&drawn->reading&&
        !strcmp(drawn->id,current.id);
    reading_review_confirmable=reading_review_on_glass&&!drawn->failure&&
        drawn->phase>=CB_UI_SAVED&&drawn->phase<CB_UI_FAILED;
    reading_review_split=reading_review_on_glass&&split;
    reading_review_expandable=reading_review_split&&reading_review_confirmable&&drawn->native_card&&text_shown;
}
#endif
void cb_record_ui_discard_locked(void){completed_frame[0]=completed_revision[0]=0;awaiting_late_text=late_result_wake=false;unsigned revision=current.revision+1;memset(&current,0,sizeof(current));current.revision=revision;}
void cb_record_ui_state_locked(const char *state){
    cb_ui_phase_t phase=!strcmp(state,"saving")?CB_UI_SAVING:!strcmp(state,"board_saved")?CB_UI_SAVED:
        !strcmp(state,"desktop_received")?CB_UI_RECEIVED:!strcmp(state,"failed")?CB_UI_FAILED:current.phase;
    if(phase==current.phase||(phase>=CB_UI_SAVING&&phase<=CB_UI_RECEIVED&&current.phase>phase&&current.phase<CB_UI_FAILED))return;
    bool released=current.phase<CB_UI_SAVING&&phase>=CB_UI_SAVING&&phase<=CB_UI_RECEIVED;
    if(released){current.released_at=cb_now();current.ai_pending=current.ask;}
    if(current.phase==CB_UI_FAILED&&phase==CB_UI_SAVED&&current.card&&current.focused){
        /* The retained buffer finally committed while the user was still here. */
        current.follow=true;current.released_at=cb_now();current.revision++;
    }
    current.phase=phase;
    if(phase!=CB_UI_RECORDING)current.lock_available=current.user_locked=current.action_lock=false;
    /* AI delivery labels change only on real durable-stage transitions. */
    if(released||phase==CB_UI_FAILED||(current.ask&&(phase==CB_UI_SAVED||phase==CB_UI_RECEIVED))
#ifdef CB_BOARD_V3_NON_TOUCH
       ||(current.new_spark&&phase==CB_UI_SAVED)
#endif
      )current.revision++;
    if(released||phase==CB_UI_FAILED){
        bool card=current.follow&&!current.reading;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(current.reading&&current.focused&&annotation_selected_locked())
            card=current.follow;
#endif
        current.card=card;
    }
#ifdef CB_BOARD_V3_NON_TOUCH
    if(current.card&&current.reading&&!released&&(phase==CB_UI_SAVED||phase==CB_UI_RECEIVED))current.revision++;
#endif
    if(phase==CB_UI_FAILED){current.released_at=cb_now();current.follow=false;current.waiting_hint=false;}
    trace_state();
}
bool cb_record_ui_repeat_locked(cb_rec_repeat_t repeat){
    if(current.repeat!=repeat){current.repeat=repeat;current.revision++;}
    return current.card;
}
void cb_record_ui_history_locked(bool history){current.history=history;}
void cb_record_ui_preview_changed_locked(void){if(current.follow&&(!current.reading||current.card)&&current.phase>=CB_UI_RECORDING&&current.phase<CB_UI_FAILED)current.revision++;}
#ifdef CB_BOARD_V3_NON_TOUCH
static void lock_feedback_locked(bool available,bool locked,bool action){
    if(current.phase!=CB_UI_RECORDING||
       (current.lock_available==available&&current.user_locked==locked&&current.action_lock==action))return;
    current.lock_available=available;
    current.user_locked=locked;
    current.action_lock=action;
    current.revision++;
}
void cb_record_ui_lock_feedback_locked(bool available,bool locked){
    lock_feedback_locked(available,locked,false);
}
void cb_record_ui_action_lock_feedback_locked(bool available,bool locked){
    lock_feedback_locked(available,locked,true);
}
#endif
void cb_record_ui_capturing(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    /* Release may precede I2S startup. Never resurrect a stopped recording. */
    if(current.phase==CB_UI_STARTING){current.phase=CB_UI_RECORDING;current.revision++;capture_trace=current;capture_trace_at=cb_now();capture_trace_pending=true;}
    xSemaphoreGive(cb_lock);
}
bool cb_record_ui_browse_locked(void){
#ifdef CB_BOARD_V3_NON_TOUCH
    current.back_after_save=false;
    if(current.oc&&current.follow&&current.message[0])cb_network_oc_list_changed();
#endif
    completed_frame[0]=completed_revision[0]=0;bool visible=current.card;awaiting_late_text=late_result_wake=false;offline_until=0;current.offline_notice=CB_OFFLINE_NONE;current.repeat=CB_REC_REPEAT_NONE;current.card=false;current.actions=false;current.home_local=false;current.follow=false;current.focused=false;current.new_oc=current.restored_oc=false;current.spark_history=0;current.revision++;return visible;}
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_record_ui_defer_back_locked(void){
    if(!cb_record_active||cb_audio_unsaved||!current.card||!current.follow||
       (!current.new_spark&&!current.append_note)||current.ask||current.reading||current.writing_requested||
       current.phase<CB_UI_SAVING||current.phase>=CB_UI_FAILED)return false;
    current.back_after_save=true;
    return true;
}
bool cb_record_ui_finish_back_locked(bool durable){
    const bool requested=current.back_after_save;
    current.back_after_save=false;
    return requested&&durable&&!cb_audio_unsaved&&cb_record_ui_key_locked("back",false);
}
bool cb_record_ui_open_saved_local_locked(void){
    if(!current.home_spark||!current.follow||current.actions||current.history||current.native_card||
       (current.phase!=CB_UI_SAVED&&current.phase!=CB_UI_RECEIVED))return false;
    if(current.card){
        if(!current.focused)return false;
        cb_record_ui_browse_locked();
        current.follow=true;
    }else if(!awaiting_late_text)return false;
    current.home_local=true;
    current.failure=0;
    awaiting_late_text=true;
    return true;
}
bool cb_record_ui_foreground_spark_locked(const char *recording){
    return current.home_spark&&current.follow&&!current.actions&&!current.history&&!current.failure&&
        !strcmp(current.id,recording)&&((current.card&&current.focused)||
        (current.home_local&&cb_selected==CB_LOCAL_SPARK));
}
void cb_record_ui_home_live_locked(const char *recording){
    if(!current.home_local||!current.follow||current.failure||cb_selected!=CB_LOCAL_SPARK||
       strcmp(current.id,recording))return;
    current.home_local=false;
    current.card=current.focused=true;
    late_result_wake=awaiting_late_text;
    awaiting_late_text=false;
}
#endif
int cb_record_ui_bind_locked(const cb_bundle_t *bundle){
    /* A list/message identity is not evidence that final text is visible. */
    (void)bundle;return -1;
}
/* Exact membership works for an offline reply older than the latest message.
 * Called only after the new frame generation is verified and committed. */
int cb_record_ui_bind_results_locked(const cJSON *root,const cb_bundle_t *bundle){
    if(current.spark_history||current.reading||current.actions||current.ask||!current.follow||current.history||current.phase<CB_UI_SAVED||!current.message[0])return -1;
    const cJSON *pages=cJSON_GetObjectItemCaseSensitive(root,"pages");
    for(unsigned i=0;i<bundle->count;i++){
        if(bundle->pages[i].detail<0)continue;
        const cJSON *results=cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(pages,(int)i),"recordingResults"),*result;
        cJSON_ArrayForEach(result,results){
            const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"recordingId"));
            const char *message=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"messageId"));
            const cJSON *version=cJSON_GetObjectItemCaseSensitive(result,"resultVersion");
            const char *state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"state"));
            bool visible=cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(result,"visible"));
            if(state&&!strcmp(state,"done")&&visible&&id&&message&&cJSON_IsNumber(version)&&version->valuedouble>=current.result_version&&!strcmp(id,current.id)&&!strcmp(message,current.message)){
                if(current.native_card){strcpy(completed_frame,bundle->pages[i].id);strcpy(completed_revision,bundle->revision);return cb_record_ui_note_return_locked(bundle);}
                if(hold_for_writing())return -1;
                completion_bind(bundle,i);current.card=false;current.follow=false;current.revision++;return (int)i;
            }
        }
    }
    return -1;
}
bool cb_record_ui_identity_locked(const char *id,const char *message){
    if(!current.follow||!id||strcmp(id,current.id)||!cb_id_valid(message))return false;
    if(current.message[0])return !strcmp(current.message,message);
    strcpy(current.message,message);return true;
}
int cb_record_ui_note_return_locked(const cb_bundle_t *bundle){
    if(current.reading||current.ask||!current.card||!current.native_card||!current.follow||!note_saved||current.actions||current.history||current.failure||current.phase!=CB_UI_TEXT_READY||!note_visible_at||cb_now()-note_visible_at<1800||strcmp(completed_revision,bundle->revision)||hold_for_writing())return -1;
    for(unsigned i=0;i<bundle->count;i++)if(bundle->pages[i].detail>=0&&!strcmp(bundle->pages[i].id,completed_frame)&&!strcmp(bundle->pages[i].thread_id,current.thread)){
        current.card=current.follow=current.focused=false;current.revision++;
        if(current.new_spark)late_result_wake=true;
        return (int)i;
    }
    return -1;
}
static unsigned ask_result_failure(const char *state,const char *error,const char **reason){
    if(!state||(strcmp(state,"failed")&&strcmp(state,"cancelled")&&strcmp(state,"interrupted")&&strcmp(state,"incomplete")))return 0;
    static const struct {const char *code;unsigned failure;} errors[]={
        {"provider_not_configured",3},{"provider_disabled",3},{"mindshell_connection_changed",3},
        {"quota_exceeded",6},{"provider_timeout",7},{"provider_auth_failed",8},
        {"mindshell_question_identity_required",9},{"mindshell_author_action_required",9},{"mindshell_conflict",9},
        {"mindshell_question_changed",10},{"mindshell_thread_busy",11},{"provider_unavailable",12},
        {"invalid_tool_arguments",CB_UI_AI_INVALID_TOOL},
    };
    if(error)for(unsigned i=0;i<sizeof(errors)/sizeof(*errors);i++){
        if(!strcmp(error,errors[i].code)){*reason=errors[i].code;return errors[i].failure;}
    }
    *reason=!strcmp(state,"incomplete")?"incomplete":"provider_failed";
    return 4;
}
bool cb_record_ui_retry_current_locked(const cJSON *result){
    if(!cb_record_ui_retry_eligible(&current))return false;
    const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"recordingId"));
    const char *message=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"messageId"));
    const char *state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"state"));
    double version=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(result,"resultVersion"));
    if(!id||strcmp(id,current.id)||!message||strcmp(message,current.message)||!state||strcmp(state,"ready")||
       !current.result_version||version<current.result_version||version>UINT32_MAX||version!=(unsigned)version)return false;
    const cJSON *ai=cJSON_GetObjectItemCaseSensitive(result,"ai");
    const char *job=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ai,"jobId"));
    const char *prior=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ai,"retryOf"));
    const char *status=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ai,"state"));
    return cb_id_valid(job)&&cb_id_valid(prior)&&strcmp(job,prior)&&status&&
        (!strcmp(status,"queued")||!strcmp(status,"running")||!strcmp(status,"needs_input")||
         !strcmp(status,"done")||!strcmp(status,"failed")||!strcmp(status,"interrupted")||!strcmp(status,"cancelled"));
}
bool cb_record_ui_result_locked(const cJSON *result){
    const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"recordingId"));
    const char *message=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"messageId"));
    const char *state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"state"));
    const cJSON *version=cJSON_GetObjectItemCaseSensitive(result,"resultVersion");
    if(!current.follow||!id||!message||!state||strcmp(id,current.id)||strcmp(message,current.message)||!cJSON_IsNumber(version)||version->valuedouble<current.result_version||version->valuedouble>UINT32_MAX||version->valuedouble!=(unsigned)version->valuedouble)return false;
    current.result_version=(unsigned)version->valuedouble;
    if(!strcmp(state,"ready")&&cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(result,"noSpeech"))){
        if(current.reading){
#ifdef CB_BOARD_V3_NON_TOUCH
            if(current.failure==5)return false;
            if(current.phase<CB_UI_RECEIVED)current.phase=CB_UI_RECEIVED;
            current.failure=5;current.revision++;
#else
            cb_record_ui_browse_locked();current.failure=5;
#endif
        }else if(current.ask&&current.card&&current.focused){
            if(awaiting_late_text){late_result_wake=true;awaiting_late_text=false;}
            current.failure=5;current.ai_pending=current.follow=false;current.revision++;
        }else if(!current.home_spark||!current.focused)cb_record_ui_browse_locked();
        return true;
    }
    if(!strcmp(state,"excluded")){if(!current.home_spark||!current.focused)cb_record_ui_browse_locked();return true;}
    cb_ui_phase_t phase=!strcmp(state,"ready")?CB_UI_TEXT_READY:
        (!strcmp(state,"queued")||!strcmp(state,"running")||!strcmp(state,"waiting_model")||!strcmp(state,"failed"))?CB_UI_RECEIVED:current.phase;
    const char *error=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"error"));
    unsigned failure=!strcmp(state,"failed")||!strcmp(state,"cancelled")||!strcmp(state,"interrupted")?(error&&!strcmp(error,"provider_not_configured")?1:2):0;
    if(current.reading&&failure){
#ifdef CB_BOARD_V3_NON_TOUCH
        if(current.failure==failure)return false;
        if(current.phase<CB_UI_RECEIVED)current.phase=CB_UI_RECEIVED;
        current.failure=failure;current.revision++;
#else
        cb_record_ui_browse_locked();current.failure=failure;
#endif
        return true;
    }
    const char *ai_state=NULL,*ai_failure_reason=NULL;
    if(current.ask){
        const cJSON *ai=cJSON_GetObjectItemCaseSensitive(result,"ai"),*card=cJSON_GetObjectItemCaseSensitive(result,"cardPreview");
        ai_state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ai,"state"));
        const char *ai_error=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ai,"error"));
        /* The saved-audio AI failure requires this recording's ready transcript. */
        if(ai_error&&!strcmp(ai_error,"invalid_tool_arguments")&&strcmp(state,"ready"))ai_state=NULL;
        if(!failure)failure=ask_result_failure(ai_state,ai_error,&ai_failure_reason);
        bool pending=!failure&&(!ai_state||!strcmp(ai_state,"waiting")||!strcmp(ai_state,"queued")||!strcmp(ai_state,"running"));
        const cJSON *task=cJSON_GetObjectItemCaseSensitive(result,"taskAction");
        const char *task_state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(task,"state"));
        if(task_state)pending=!failure&&(!strcmp(task_state,"resolving")||!strcmp(task_state,"committing"));
        else if(!ai_state&&cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(card,"final")))pending=false;
        bool streaming=pending&&cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(card,"streaming"));
        unsigned stage=ai_state&&!strcmp(ai_state,"running")?5:!strcmp(state,"running")?4:0;
        if(pending!=current.ai_pending||streaming!=current.ai_streaming||stage!=current.service_stage)current.revision++;
        current.service_stage=stage;
        current.ai_pending=pending;current.ai_streaming=streaming;
    }
    if(failure&&phase<CB_UI_RECEIVED)phase=CB_UI_RECEIVED;
    bool failure_changed=failure!=current.failure;
    bool changed=failure_changed;
    if(current.writing_requested&&current.writing_state<=CB_WRITE_QUEUED){
        const char *writing=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"writingState"));
        cb_writing_state_t next=!writing?CB_WRITE_NONE:!strcmp(writing,"written")?CB_WRITE_WRITTEN:
            !strcmp(writing,"blocked")?CB_WRITE_BLOCKED:!strcmp(writing,"queued")?CB_WRITE_QUEUED:CB_WRITE_NONE;
        if(next>current.writing_state){
            current.writing_state=next;writing_received_at=cb_now();current.revision++;changed=true;
        }
    }
    current.failure=failure;
    if(phase>current.phase&&phase<CB_UI_FAILED){
        current.phase=phase;changed=true;
#ifdef CB_BOARD_V3_NON_TOUCH
        if(current.reading&&current.card)current.revision++;
#endif
    }
    /* A ready result still has to bind an exact final frame, but does not
       need a separate "done/loading" refresh in front of that text. */
    if(failure_changed){
        if(ai_failure_reason&&cb_id_valid(id))printf(
            "CB_METRIC {\"v\":1,\"kind\":\"ai_result\",\"uptimeMs\":%llu,\"recordingId\":\"%s\",\"state\":\"%s\",\"reason\":\"%s\"}\n",
            (unsigned long long)cb_now(),id,ai_state,ai_failure_reason);
        if(current.ask&&failure&&awaiting_late_text){late_result_wake=true;awaiting_late_text=false;}
        current.revision++;
    }
    return changed;
}
int cb_record_ui_cached_result_locked(const cJSON *result,const cb_bundle_t *bundle){
    const char *state=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"state"));
    const char *id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"recordingId"));
    const char *msg=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(result,"messageId"));
    double version=cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(result,"resultVersion"));
    if(current.reading||current.actions||current.native_card||!current.follow||current.history||current.phase!=CB_UI_TEXT_READY||!state||strcmp(state,"ready")||!id||strcmp(id,current.id)||!msg||strcmp(msg,current.message)||version!=current.result_version||hold_for_writing())return -1;
    if(current.ask){
        const cJSON *ai=cJSON_GetObjectItemCaseSensitive(result,"ai");
        const char *as=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ai,"state"));
        const char *am=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ai,"messageId"));
        if(!as||strcmp(as,"done")||!cb_id_valid(am)||current.failure)return -1;
    }
    const cJSON *frames=cJSON_GetObjectItemCaseSensitive(result,"frames"),*f;
    cJSON_ArrayForEach(f,frames){
        const char *rev=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(f,"bundleRevision"));
        const char *frame=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(f,"frameId"));
        if(!rev||strcmp(rev,bundle->revision)||!frame)continue;
        for(unsigned i=0;i<bundle->count;i++)if(bundle->pages[i].detail>=0&&!strcmp(bundle->pages[i].id,frame)){current.card=false;current.follow=false;current.revision++;completion_bind(bundle,i);return (int)i;}
    }
    return -1;
}
/* Start the reading interval only after this exact notice reaches the glass. */
void cb_record_ui_offline_shown_locked(const cb_record_ui_t *drawn){
    if(!current.ask && current.offline_notice && !offline_until && current.card && !current.actions &&
       drawn->offline_notice==current.offline_notice && !strcmp(drawn->id,current.id))
        offline_until=cb_now()+2000;
}
bool cb_record_ui_offline_locked(const char *id, cb_offline_notice_t notice, bool has_text, bool unsaved){
    if(strcmp(id,current.id))return false;
    bool waiting=current.card && !current.reading && current.follow && current.focused && !current.actions && !current.history &&
                 !current.native_card && !current.failure && (current.phase==CB_UI_SAVED || current.phase==CB_UI_RECEIVED) && !has_text && !unsaved;
    if(!waiting)notice=CB_OFFLINE_NONE;
    /* A reconnect may happen while the acknowledged notice is being read.
       Keep its original deadline until matching text or a delivery event arrives. */
    else if(offline_until)notice=current.offline_notice;
    if(notice!=current.offline_notice){
        current.offline_notice=notice;offline_until=0;current.revision++;
    }
    if(!notice || !offline_until || cb_now()<offline_until)return false;
    /* Keep a queued recording's exact identity after restoring the previous
       page. The matching transcript can reopen it unless the user navigates. */
    bool late_result=notice==CB_OFFLINE_QUEUED||notice==CB_OFFLINE_RECEIVER||notice==CB_TRANSCRIPT_PENDING;
    cb_record_ui_browse_locked();
    if(late_result){
        current.follow=true;
        awaiting_late_text=true;
    }
    return true;
}
bool cb_record_ui_expire_locked(const char *id,bool unsaved){
    if(!id||strcmp(current.id,id)||unsaved||!current.card||current.ask||current.phase!=CB_UI_FAILED||
#ifdef CB_BOARD_V3_NON_TOUCH
       current.reading||
#endif
       cb_now()-current.released_at<2000)return false;
    cb_record_ui_browse_locked();return true;
}
void cb_record_ui_navigation_intent_locked(void){
    if(awaiting_late_text && !current.card)cb_record_ui_browse_locked();
}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_record_ui_resume_spark_locked(const char *recording,const char *message,const char *thread){
    static unsigned sequence;
    cb_record_ui_browse_locked();
    unsigned revision=current.revision;
    memset(&current,0,sizeof(current));
    memset(&frozen_context,0,sizeof(frozen_context));
    current.revision=revision;
    current.phase=CB_UI_TEXT_READY;
    current.follow=current.focused=true;
    if(++sequence==0)sequence++;
    current.spark_history=sequence;
    note_saved=note_on_glass=false;note_visible_at=0;
    strcpy(current.id,recording);strcpy(current.message,message);
    strcpy(current.thread,thread);
    strcpy(frozen_context.kind,"reply");strcpy(frozen_context.reply_id,message);
    strcpy(frozen_context.thread_id,thread);
}
static void resume_conversation(const cb_context_t *context,const char *recording,const char *message,bool oc){
    cb_record_ui_browse_locked();
    const unsigned revision=current.revision;
    memset(&current,0,sizeof(current));
    current.revision=revision;
    current.phase=CB_UI_TEXT_READY;
    current.follow=current.focused=current.ask=true;
    current.oc=current.restored_oc=oc;
    current.kanshan=!oc;
    frozen_context=*context;
    strcpy(current.id,recording);strcpy(current.message,message);
    strcpy(current.thread,context->thread_id);
    strcpy(frozen_context.kind,"reply");strcpy(frozen_context.reply_id,message);
    frozen_context.revision[0]=0;
}
void cb_record_ui_resume_oc_locked(const cb_context_t *context,const char *recording,const char *message){
    resume_conversation(context,recording,message,true);
}
void cb_record_ui_resume_kanshan_locked(const cb_context_t *context,const char *recording,const char *message){
    resume_conversation(context,recording,message,false);
}
#endif
void cb_record_ui_oc_menu_locked(const cb_context_t *context){
    if(!current.card){
        unsigned revision=current.revision+1;memset(&current,0,sizeof(current));current.revision=revision;
        memset(&frozen_context,0,sizeof(frozen_context));
        if(context)frozen_context=*context;
    }
    current.card=current.focused=current.ask=current.oc=current.actions=true;
    oc_menu_shown=0;current.revision++;
}
void cb_record_ui_actions_shown_locked(const cb_record_ui_t *drawn){
    if(drawn&&drawn->oc&&drawn->actions&&current.actions&&drawn->revision==current.revision)oc_menu_shown=current.revision;
}
bool cb_record_ui_key_locked(const char *key,bool held){
    cb_record_ui_navigation_intent_locked();
    if(current.new_oc&&(!strcmp(key,"left")||!strcmp(key,"right"))){cb_record_ui_browse_locked();return false;}
    if(!current.card)return false;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(current.reading){
        const bool action=!strcmp(key,"action");
        const bool back=!strcmp(key,"back");
        if(action||back){
            if(held)return false;
            const bool draining=back&&cb_record_ui_reading_draining(&current,cb_record_stop,cb_haptic_sampling());
            if((!cb_record_active||draining)&&(back||reading_review_confirmable))cb_record_ui_browse_locked();
            return true;
        }
        if(strcmp(key,"left")&&strcmp(key,"right"))return false;
        if(reading_review_on_glass&&!reading_review_split)return held||!current.native_card;
        if(held&&!current.reading_full_review&&reading_review_expandable&&annotation_selected_locked()&&
           !cb_record_active&&!cb_display_busy&&
           current.native_card&&!current.failure&&current.phase>=CB_UI_SAVED&&current.phase<CB_UI_FAILED){
            current.reading_full_review=true;current.revision++;
        }
        return true;
    }
#endif
    if(held)return false;
    if(current.oc&&current.actions){
        if(!strcmp(key,"back")){current.actions=false;current.revision++;if(!current.id[0]&&!current.new_oc)cb_record_ui_browse_locked();return true;}
        if(!strcmp(key,"action")){
            if(cb_audio_unsaved)return true;
            if(oc_menu_shown!=current.revision)return true;
            unsigned revision=current.revision+1;cb_record_ui_browse_locked();memset(&current,0,sizeof(current));
            current.revision=revision;current.card=current.focused=current.ask=current.oc=current.new_oc=true;
            memset(&frozen_context,0,sizeof(frozen_context));strcpy(frozen_context.kind,"inspiration");
            return true;
        }
        return !strcmp(key,"left")||!strcmp(key,"right");
    }
    if(!strcmp(key,"manage")||!strcmp(key,"action")){
        offline_until=0;current.offline_notice=CB_OFFLINE_NONE;
    }
    if(!strcmp(key,"manage")){current.actions=true;current.revision++;return true;}
    if(!strcmp(key,"back")){cb_record_ui_browse_locked();return true;}
    if(!strcmp(key,"action")){
        if(current.restored_oc)return true;
        if(current.phase==CB_UI_FAILED||current.failure==5){cb_record_ui_browse_locked();return true;}
        current.actions=!current.actions;current.revision++;return true;
    }
    return current.actions&&(!strcmp(key,"left")||!strcmp(key,"right"));
}
cb_record_ui_t cb_record_ui_snapshot(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    if(current.ask&&current.follow&&current.card&&current.ai_pending&&!current.offline_notice&&current.released_at&&!current.failure){
        unsigned seconds=(unsigned)((cb_now()-current.released_at)/1000);
        /* The wait clock is diagnostic only; a one-second tick must not
           schedule a panel refresh ahead of the next actual answer text. */
        current.ai_seconds=seconds;
    }
    cb_record_ui_t result=current,trace=capture_trace;bool pending=capture_trace_pending;uint64_t at=capture_trace_at;capture_trace_pending=false;xSemaphoreGive(cb_lock);
    /* Display/live workers drain this trace. The I2S reader never waits for USB. */
    if(pending)printf("CB_METRIC {\"v\":1,\"kind\":\"record_state\",\"uptimeMs\":%llu,\"recordingId\":\"%s\",\"phase\":2,\"card\":false,\"follow\":true,\"append\":%s}\n",(unsigned long long)at,trace.id,trace.thread[0]?"true":"false");
    return result;
}
void cb_ui_ascii_text(uint8_t *frame,const char *text,unsigned x,unsigned y){
    for(;*text&&x+CB_UI_GLYPH_W<=496;text++,x+=CB_UI_GLYPH_W){
        unsigned c=(unsigned char)*text;if(c<32||c>126)c='?';
        for(unsigned dy=0;dy<CB_UI_GLYPH_H&&y+dy<792;dy++)for(unsigned dx=0;dx<CB_UI_GLYPH_W;dx++)
            if(!(cb_ui_ascii[c-32][dy*CB_UI_GLYPH_STRIDE+dx/8]&(0x80u>>(dx%8))))frame[(y+dy)*66+(x+dx)/8]&=(uint8_t)~(0x80u>>((x+dx)%8));
    }
}
int cb_record_ui_list_base(const cb_bundle_t *bundle,const cb_record_ui_t *ui){
    cb_page_kind_t kind=CB_INSPIRATION;
    if(ui->thread[0])for(unsigned i=0;i<bundle->count;i++)
        if(!strcmp(bundle->pages[i].thread_id,ui->thread)){kind=bundle->pages[i].page;break;}
    for(unsigned i=0;i<bundle->count;i++)if(bundle->pages[i].page==kind&&bundle->pages[i].detail<0&&bundle->pages[i].thread_id[0])return (int)i;
    return -1;
}
bool cb_record_ui_action_locked(void){
    return current.card; /* Direct REC / held Action / Back choices are already visible. */
}
static void card_copy(uint8_t *frame,unsigned variant,unsigned offset,unsigned length){
    unsigned at=0,end=offset+length;const uint8_t *data=cb_ui_cards_rle[variant];
    unsigned size=cb_ui_cards_size[variant];
    if(offset>CB_FRAME_BYTES||length>CB_FRAME_BYTES-offset)return;
    for(unsigned i=0;i<size&&at<end;){
        unsigned tag=data[i++],n=(tag&127)+1,bytes=(tag&128)?1:n;
        if(n>CB_FRAME_BYTES-at||bytes>size-i)return;
        unsigned a=at>offset?at:offset,b=at+n<end?at+n:end;
        if(a<b){if(tag&128)memset(frame+a,data[i],b-a);else memcpy(frame+a,data+i+a-at,b-a);}
        at+=n;i+=bytes;
    }
}
void cb_record_ui_actions_frame(uint8_t *frame,bool ask,bool oc){
    card_copy(frame,oc?12:ask?10:9,0,CB_FRAME_BYTES);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(oc)strip_copy(frame+381*66,cb_ui_v3_oc_continue[0],cb_ui_v3_oc_continue_size[0],46*66);
#endif
}
static void ask_error(uint8_t *frame,const cb_record_ui_t *ui){
    unsigned variant=ui->failure-5;
    if(ui->failure==4)variant=9;
    else if(ui->failure==12)variant=10;
    else if(ui->failure==CB_UI_AI_INVALID_TOOL)variant=11;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(ui->oc&&ui->failure==9)variant=7;
    if(ui->oc&&ui->failure==11)variant=8;
#endif
    strip_copy(frame+304*66,cb_ui_ask_error[variant],cb_ui_ask_error_size[variant],46*66);
}
static unsigned ai_wait_stage(const cb_record_ui_t *ui){return ui->phase<CB_UI_SAVED?2:ui->phase<CB_UI_RECEIVED?3:ui->ai_streaming?1:ui->service_stage;}
void cb_record_ui_capture_base(uint8_t *frame){card_copy(frame,7,0,CB_FRAME_BYTES);}
void cb_record_ui_card_header(uint8_t *frame,bool ask,bool oc){card_copy(frame,oc?11:ask?8:7,0,154*66);}
bool cb_record_ui_frame_superseded(const cb_record_ui_t *drawn,const cb_record_ui_t *latest){
    return strcmp(drawn->id,latest->id)||drawn->follow!=latest->follow||
        drawn->offline_notice!=latest->offline_notice||drawn->repeat!=latest->repeat||drawn->writing_state!=latest->writing_state||
        drawn->lock_available!=latest->lock_available||drawn->user_locked!=latest->user_locked||drawn->action_lock!=latest->action_lock||
        (drawn->phase==CB_UI_STARTING&&latest->phase==CB_UI_RECORDING)||
        drawn->actions!=latest->actions||drawn->history!=latest->history||drawn->failure!=latest->failure||
        drawn->reading_full_review!=latest->reading_full_review||
        (drawn->phase<CB_UI_SAVING&&latest->phase>=CB_UI_SAVING)||
        (drawn->ask&&drawn->ai_pending&&ai_wait_stage(drawn)!=ai_wait_stage(latest))||
        (drawn->phase!=latest->phase&&(latest->phase==CB_UI_FAILED||latest->phase==CB_UI_STARTING));
}
static unsigned state_variant(const cb_record_ui_t *ui){return ui->phase==CB_UI_FAILED?6:ui->failure==1?4:ui->failure==2?5:ui->phase==CB_UI_SAVING?0:ui->phase==CB_UI_TEXT_READY?3:ui->phase==CB_UI_RECEIVED?2:1;}
void cb_record_ui_list_frame(uint8_t *frame,const cb_record_ui_t *ui,unsigned cached_rows){
    unsigned variant=state_variant(ui);
    /* Cached pages may be full-page roaming cards or reading layouts. Their
       pixels are not row data. Always compose a complete status page. */
    (void)cached_rows;
    if(ui->new_oc){card_copy(frame,13,0,CB_FRAME_BYTES);return;}
    if(ui->ask&&(ui->failure==4||ui->failure==12||ui->failure==CB_UI_AI_INVALID_TOOL))variant=ui->oc?11:8;
    else if(ui->phase!=CB_UI_FAILED&&!ui->failure)variant=ui->oc?11:ui->ask?8:7;
    card_copy(frame,variant,0,CB_FRAME_BYTES);
#ifdef CB_BOARD_V3_NON_TOUCH
    if(ui->kanshan)cb_record_ui_kanshan_frame(frame,false);
#endif
    if(ui->new_spark&&!ui->failure&&ui->phase>=CB_UI_SAVING&&ui->phase<CB_UI_FAILED){
#ifdef CB_BOARD_V3_NON_TOUCH
        if(ui->phase==CB_UI_SAVING){
            uint8_t label[22*30];
            strip_copy(label,cb_ui_ai_wait[2],cb_ui_ai_wait_size[2],sizeof(label));
            for(unsigned y=0;y<30;y++)memcpy(frame+(248+y)*66+5,label+y*22,22);
        }else
#endif
        cb_record_ui_after_hint(frame,3,false);
    }
    if(ui->failure>=4&&ui->failure<=CB_UI_AI_INVALID_TOOL)ask_error(frame,ui);
    else if(ui->failure>=3)cb_feedback_frame(frame,ui->failure==3?"AI SETUP":"CREATE FAILED");

}
static void strip_copy(uint8_t *out,const uint8_t *data,unsigned bytes,unsigned capacity){
    (void)cb_bitmap_packbits(out,capacity,data,bytes);
}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_record_ui_kanshan_frame(uint8_t *frame,bool idle){
    if(idle)memset(frame+154*66,0xff,(762-154)*66);
    uint8_t pixels[20*52];
    strip_copy(pixels,cb_ui_kanshan_title[0],cb_ui_kanshan_title_size[0],sizeof(pixels));
    for(unsigned y=0;y<52;y++)memcpy(frame+(178+y)*66+6,pixels+y*20,20);
    if(idle)strip_copy(frame+280*66,cb_ui_kanshan_hint[0],cb_ui_kanshan_hint_size[0],88*66);
}
#endif
void cb_record_ui_tabs(uint8_t *frame,cb_page_kind_t page){
    unsigned variant;
    switch(page){
        case CB_INSPIRATION:variant=0;break;
        case CB_THINKING:variant=1;break;
        case CB_AI:variant=2;break;
        case CB_OC:variant=3;break;
        default:return;
    }
#ifdef CB_BOARD_V3_NON_TOUCH
    (void)variant;
    cb_record_ui_workspace_tabs(frame,0,NULL,page);
#else
    strip_copy(frame+98*66,cb_ui_content_tabs[variant],cb_ui_content_tabs_size[variant],56*66);
#endif
}
static int tab_center(unsigned index,unsigned total){
    return 40+(int)((448*(2*index+1)+total)/(2*total));
}
static bool tab_underline(const uint8_t *strip,int center){
    if(!strip)return false;
    for(int x=center-14;x<center+14;x++)
        if(strip[40*66+x/8]&(0x80u>>(x%8)))return false;
    return true;
}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_record_ui_workspace_tabs(uint8_t *frame,uint32_t layout,const uint8_t *cached,int active){
#else
static void cb_record_ui_workspace_tabs(uint8_t *frame,uint32_t layout,const uint8_t *cached,int active){
#endif
    uint8_t *strip=frame+98*66;
#ifndef CB_BOARD_V3_NON_TOUCH
    if((layout&0xffff0000u)!=CB_SECTIONS_CACHE){
        strip_copy(strip,cb_ui_content_tabs[4],cb_ui_content_tabs_size[4],56*66);
        return;
    }
#endif
    const int kinds[]={CB_INSPIRATION,CB_THINKING,CB_AI,CB_OC,CB_READING,CB_CUSTOM1};
    unsigned order[5],count=0;
    bool configured=(layout&0xffff0000u)==CB_SECTIONS_CACHE;
    for(;count<4;count++){
        int kind=configured?(int)((layout>>(4*count))&15u):kinds[count];
        unsigned i=0;
        while(i<6&&kinds[i]!=kind)i++;
        if(i==6||i==4)break;
        order[count]=i;
    }
    unsigned total=count+1;
    order[count]=4;
    unsigned native_strip=5;
#ifdef CB_BOARD_V3_NON_TOUCH
    for(unsigned i=0;i<count;i++)if(order[i]==5)native_strip=7;
#endif
    unsigned selected=count;
    if(active!=CB_READING){
        for(selected=0;selected<count;selected++)if((int)kinds[order[selected]]==active)break;
        if(selected==count)selected=total;
    }
    bool current=count&&tab_underline(cached,tab_center(0,total));
#ifdef CB_BOARD_V3_NON_TOUCH
    if(native_strip!=7&&(current||(!cached&&total==5&&order[0]==0&&order[1]==1&&order[2]==2&&order[3]==3))){
        if(current)memcpy(strip,cached,56*66);
        else strip_copy(strip,cb_ui_content_tabs[5],cb_ui_content_tabs_size[5],56*66);
        memset(strip+40*66,0xff,2*66);
        if(selected<total){
            int center=tab_center(selected,total);
            for(unsigned y=40;y<42;y++)for(int x=center-16;x<center+16;x++)
                strip[y*66+x/8]&=(uint8_t)~(0x80u>>(x%8));
        }
        return;
    }
#endif
    bool legacy=!current&&count&&tab_underline(cached,tab_center(0,count));
    /* The verified first list carries the user's names; its two-row underline
       is decoration. Older lists have no reading slot, so recenter the names. */
    strip_copy(strip,cb_ui_content_tabs[native_strip],cb_ui_content_tabs_size[native_strip],56*66);
    for(unsigned y=0;y<56;y++){
        uint8_t native[66];
        memcpy(native,strip+y*66,66);
        uint8_t *row=strip+y*66;memset(row,0xff,66);
        for(unsigned i=0;i<total;i++){
            int dest=tab_center(i,total);
            if(y==40||y==41){
                if(i==selected)for(int x=dest-16;x<dest+16;x++)row[x/8]&=(uint8_t)~(0x80u>>(x%8));
                continue;
            }
            bool use_cache=(current||(legacy&&i<count))&&!(native_strip==7&&order[i]==2);
            unsigned slots=use_cache?(current?total:count):5;
            int src=tab_center(use_cache?i:order[i]==5?3:order[i],slots);
            int radius=(int)(448/(2*(slots>total?slots:total)))-1;
            const uint8_t *from=use_cache?cached+y*66:native;
            for(int dx=-radius;dx<=radius;dx++)
                if(!(from[(src+dx)/8]&(0x80u>>((src+dx)%8))))
                    row[(dest+dx)/8]&=(uint8_t)~(0x80u>>((dest+dx)%8));
        }
    }
}
void cb_record_ui_reading_tab(uint8_t *frame,uint32_t layout,const uint8_t *cached){
    cb_record_ui_workspace_tabs(frame,layout,cached,CB_READING);
}
void cb_record_ui_home_tabs(uint8_t *frame){
    strip_copy(frame+98*66,cb_ui_content_tabs[5],cb_ui_content_tabs_size[5],56*66);
}
static void home_counts(const cb_bundle_t *bundle,unsigned counts[2]){
    for(unsigned i=0;i<bundle->count;i++){
        const cb_page_t *page=&bundle->pages[i];
        if(page->detail>=0||!page->thread_id[0]||(page->appearance&CB_THEME_COVER))continue;
        if(page->page==CB_INSPIRATION)counts[0]++;
        if(page->page==CB_THINKING)counts[1]++;
    }
}
void cb_record_ui_native_home(uint8_t *frame,unsigned focus,const cb_bundle_t *bundle){
    const unsigned rows_y=220;
    memset(frame,255,CB_FRAME_BYTES);
    cb_record_ui_home_tabs(frame);
    strip_copy(frame+rows_y*66,cb_ui_native_home[0],cb_ui_native_home_size[0],260*66);
    unsigned counts[2]={0};home_counts(bundle,counts);
    for(unsigned i=0;i<2;i++){
        char number[12];snprintf(number,sizeof(number),"%u",counts[i]);
        cb_ui_ascii_text(frame,number,360,rows_y+26+i*80);
    }
    unsigned top=rows_y+17+focus*80;
    for(unsigned y=top;y<top+42;y++)frame[y*66+4]&=0x0f;
}
#ifdef CB_BOARD_V3_NON_TOUCH
/* The packed rows use a byte-aligned x position. */
static void cover_label(uint8_t *frame,unsigned key,unsigned x,unsigned y){
    const unsigned width=cb_ui_v3_labels[key].row;
    const unsigned limit=width*cb_ui_v3_labels[key].rows;
    const unsigned bytes=cb_ui_v3_labels[key].bytes;
    const uint8_t *data=cb_ui_v3_labels[key].data;
    unsigned at=0;
    for(unsigned i=0;i<bytes;){
        unsigned tag=data[i++],count=(tag&127u)+1;
        bool repeat=(tag&128u)!=0;
        unsigned encoded=repeat?1:count;
        if(count>limit-at||encoded>bytes-i)return;
        const uint8_t *run=data+i;
        i+=encoded;
        while(count){
            unsigned column=at%width,take=width-column;
            if(take>count)take=count;
            uint8_t *out=frame+(y+at/width)*66+x/8+column;
            if(repeat)memset(out,*run,take);
            else {memcpy(out,run,take);run+=take;}
            at+=take;count-=take;
        }
    }
}
static void shutdown_rule(uint8_t *frame,unsigned y){
    memset(frame+y*66+6,0,54);
}
static void guide_dot(uint8_t *frame,unsigned x,unsigned y){
    frame[y*66+x/8]&=(uint8_t)~(0x80u>>(x%8));
}
static void guide_hline(uint8_t *frame,unsigned left,unsigned right,unsigned y){
    for(unsigned x=left;x<=right;x++)guide_dot(frame,x,y);
}
static void guide_vline(uint8_t *frame,unsigned x,unsigned top,unsigned bottom){
    for(unsigned y=top;y<=bottom;y++)guide_dot(frame,x,y);
}
static void guide_outline(uint8_t *frame,unsigned left,unsigned top,unsigned right,unsigned bottom,unsigned cut){
    guide_hline(frame,left+cut,right-cut,top);
    guide_hline(frame,left+cut,right-cut,bottom);
    guide_vline(frame,left,top+cut,bottom-cut);
    guide_vline(frame,right,top+cut,bottom-cut);
    for(unsigned i=1;i<cut;i++){
        guide_dot(frame,left+i,top+cut-i);
        guide_dot(frame,right-i,top+cut-i);
        guide_dot(frame,left+i,bottom-cut+i);
        guide_dot(frame,right-i,bottom-cut+i);
    }
}
typedef struct { int x,y; } guide_point_t;
static void guide_path(uint8_t *frame,const guide_point_t *points,unsigned count){
    for(unsigned i=1;i<count;i++){
        int x=points[i-1].x,y=points[i-1].y;
        int end_x=points[i].x,end_y=points[i].y;
        int dx=end_x>=x?end_x-x:x-end_x;
        int dy=end_y>=y?y-end_y:end_y-y;
        int step_x=x<end_x?1:-1,step_y=y<end_y?1:-1;
        int error=dx+dy;
        for(;;){
            guide_dot(frame,(unsigned)x,(unsigned)y);
            if(x==end_x&&y==end_y)break;
            int twice=2*error;
            if(twice>=dy){error+=dy;x+=step_x;}
            if(twice<=dx){error+=dx;y+=step_y;}
        }
    }
}
static void guide_hardware(uint8_t *frame){
    /* Trace the front CAD view. The short views beside and beneath the shell
       show the left-edge slot and bottom connectors on their actual faces. */
    static const guide_point_t shell[]={
        {184,225},{347,225},{353,227},{358,231},{361,237},{362,242},
        {362,500},{361,506},{358,511},{353,515},{347,517},
        {321,517},{314,515},{306,510},{299,508},{228,508},{221,510},
        {213,515},{207,517},{184,517},{178,515},{173,511},{170,506},
        {169,500},{169,375},{170,371},{174,367},{176,363},{176,322},
        {174,317},{170,313},{169,309},{169,242},{170,237},{173,231},
        {178,227},{184,225},
    };
    static const guide_point_t corner_cap[]={
        {343,225},{343,222},{350,222},{357,225},{363,231},{366,237},
        {366,243},{362,243},
    };
    static const guide_point_t bottom_inset[]={
        {211,521},{218,525},{228,527},{299,527},{310,525},{317,521},
    };
    guide_path(frame,shell,sizeof(shell)/sizeof(shell[0]));
    guide_path(frame,corner_cap,sizeof(corner_cap)/sizeof(corner_cap[0]));
    guide_outline(frame,307,222,329,225,1); /* Unlabeled top pill. */
    guide_outline(frame,189,252,342,480,4);
    guide_outline(frame,192,255,339,477,3);
    guide_outline(frame,248,496,283,501,2); /* Lower face accent. */
    for(unsigned y=498;y<=499;y++)guide_hline(frame,249,282,y);
    cb_ui_ascii_text(frame,"V3",248,354);

    guide_outline(frame,167,322,174,362,2); /* REC inside the left recess. */
    guide_vline(frame,169,325,359);
    guide_outline(frame,362,278,368,300,1);
    guide_outline(frame,362,309,368,332,1);

    guide_outline(frame,143,244,157,297,2);
    guide_outline(frame,146,250,150,281,1); /* TF on the left edge. */
    cb_ui_ascii_text(frame,"TF",104,254);
    guide_hline(frame,133,143,266);

    guide_outline(frame,169,521,359,543,3);
    guide_path(frame,bottom_inset,sizeof(bottom_inset)/sizeof(bottom_inset[0]));
    for(unsigned x=187;x<=211;x+=8)guide_outline(frame,x-2,534,x+2,538,1);
    guide_outline(frame,313,528,339,538,3); /* USB-C at the right. */
    guide_outline(frame,317,531,335,535,1);

    /* The CAD shows two top features; point at their region as a whole. */
    guide_vline(frame,305,210,216);
    guide_hline(frame,305,365,210);
    guide_vline(frame,365,199,216);
    guide_hline(frame,365,377,199);
    guide_hline(frame,104,167,342);
    guide_hline(frame,368,380,289);
    guide_hline(frame,368,380,320);
    guide_hline(frame,339,359,533);
}
static void guide_brand(uint8_t *frame,unsigned y){
    cover_label(frame,CB_COVER_LOGO,48,y);
    cover_label(frame,CB_COVER_BRAND,104,y+5);
#ifndef CB_UI_LOCALE_EN
    cb_ui_ascii_text(frame,"rejoinflow",184,y+10);
#endif
}
static void guide_controls(uint8_t *frame){
    guide_hardware(frame);
    cover_label(frame,CB_COVER_POWER_KEY,384,193);
    cover_label(frame,CB_COVER_POWER_BACK,384,221);
    cover_label(frame,CB_COVER_POWER_HOME,384,242);
    cover_label(frame,CB_COVER_POWER_OFF,384,262);
    cb_ui_ascii_text(frame,"REC",40,332);
    cover_label(frame,CB_COVER_REC_HOLD,40,365);
    cover_label(frame,CB_COVER_REC_RELEASE,40,388);
    cb_ui_ascii_text(frame,"Action",40,430);
    cover_label(frame,CB_COVER_ACTION_NAV,40,462);
    cover_label(frame,CB_COVER_PAGE_UPPER,384,284);
    cover_label(frame,CB_COVER_PAGE_LOWER,384,312);
    cover_label(frame,CB_COVER_PAGE_TAP,384,355);
    cover_label(frame,CB_COVER_PAGE_HOLD,384,378);
    cover_label(frame,CB_COVER_USB,360,525);
}
static void home_shortcut(uint8_t *frame,unsigned title,unsigned key,unsigned y){
    cover_label(frame,title,48,y);
    cover_label(frame,key,480-cb_ui_v3_labels[key].row*8,y+4);
}
void cb_record_ui_key_guide(uint8_t *frame){
    shutdown_rule(frame,169);
    guide_controls(frame);
    shutdown_rule(frame,566);
    home_shortcut(frame,CB_COVER_HOME_BROWSE,CB_COVER_HOME_PAGE_KEYS,581);
    home_shortcut(frame,CB_COVER_HOME_SETTINGS,CB_COVER_HOME_SETTINGS_KEYS,631);
}

#include "v3-kanshan-home-large.generated.h"
void cb_record_ui_home_cover(uint8_t *frame,bool kanshan){
    memset(frame,255,CB_FRAME_BYTES);
    guide_brand(frame,104);
    if(kanshan)cb_v3_kanshan_home_large_blit(frame+154*66+25,66);
    shutdown_rule(frame,344);
    cb_ui_ascii_text(frame,"Sparks",40,358);
    cover_label(frame,CB_COVER_HOME_READING,40,516);
    cb_ui_ascii_text(frame,"Action",40,CB_HOME_NEXT_LABEL_TOP);
    memset(frame+CB_HOME_SPARK_RULE*66+5,0,56);
    memset(frame+CB_HOME_BOOK_RULE*66+5,0,56);
    cb_record_ui_home_rails(frame,CB_HOME_SLOT_NONE);
    for(unsigned slot=CB_HOME_SLOT_SPARKS;slot<=CB_HOME_SLOT_NEXT;slot++)
        cb_record_ui_home_fallback(frame,slot);
}
void cb_record_ui_home_rails(uint8_t *frame,unsigned selected){
    static const unsigned top[]={CB_HOME_CARDS_TOP,CB_HOME_SPARK_RULE+9,CB_HOME_BOOK_RULE+9};
    static const unsigned bottom[]={CB_HOME_SPARK_RULE-9,CB_HOME_BOOK_RULE-9,CB_HOME_NEXT_TOP+CB_HOME_NEXT_PREVIEW_ROWS+8};
    for(unsigned slot=CB_HOME_SLOT_SPARKS;slot<=CB_HOME_SLOT_NEXT;slot++)
        for(unsigned y=top[slot-1];y<bottom[slot-1];y++)
            frame[y*66+3]=slot==selected?0x0f:(y&1?0x5f:0xaf);
}
void cb_record_ui_home_fallback(uint8_t *frame,unsigned slot){
    if(slot==CB_HOME_SLOT_READING)cover_label(frame,CB_COVER_HOME_LIBRARY,40,CB_HOME_BOOK_TOP);
    else cover_label(frame,CB_COVER_HOME_CONTENT,40,slot==CB_HOME_SLOT_SPARKS?CB_HOME_REMINDER_TOP:CB_HOME_NEXT_TOP);
}
void cb_record_ui_power_cover(uint8_t *frame,bool booting){
    memset(frame,255,CB_FRAME_BYTES);
    guide_brand(frame,42);
    cover_label(frame,booting?CB_COVER_BOOT_STATUS:CB_COVER_SHUTDOWN_STATUS,48,85);
    if(!booting)cover_label(frame,CB_COVER_SHUTDOWN_ON,48,142);
    shutdown_rule(frame,178);

    guide_controls(frame);
    cover_label(frame,CB_COVER_ACTION_CHORD,48,548);
    shutdown_rule(frame,570);
    cover_label(frame,CB_COVER_GET_APP,48,581);
    cover_label(frame,CB_COVER_SCAN_APP,48,628);
    cover_label(frame,CB_COVER_AFTER_POWER_WIFI,48,687);
    cb_ui_ascii_text(frame,"app.rejoinflow.com",48,750);
}
void cb_record_ui_shutdown_hint(uint8_t *frame){
    memset(frame+736*66,255,(792-736)*66);
    shutdown_rule(frame,736);
    cover_label(frame,CB_COVER_SHUTDOWN_CUE,48,756);
}
#endif
void cb_record_ui_reading_notes(uint8_t *frame,unsigned count){
    uint8_t badge[12*28];
    strip_copy(badge,cb_ui_note_badge[0],cb_ui_note_badge_size[0],sizeof(badge));
    char number[6];
    if(count>999)strcpy(number,"999+");
    else snprintf(number,sizeof(number),"%u",count);
#ifdef CB_BOARD_V3_NON_TOUCH
    unsigned left=((528-80-(unsigned)strlen(number)*16)/2)&~7u;
    for(unsigned y=0;y<28;y++)memcpy(frame+(749+y)*66+left/8,badge+y*12,9);
    cb_ui_ascii_text(frame,number,left+80,750);
#else
    for(unsigned y=0;y<28;y++)memcpy(frame+(736+y)*66+4,badge+y*12,12);
    cb_ui_ascii_text(frame,number,128,737);
#endif
}
void cb_record_ui_reading_saved(uint8_t *frame,bool queued){
    unsigned i=queued?1u:0u;
    strip_copy(frame+764*66,cb_ui_note_saved[i],cb_ui_note_saved_size[i],28*66);
}
void cb_record_ui_reading_capture(uint8_t *frame,cb_ui_phase_t phase,bool latched){
    unsigned i=phase==CB_UI_STARTING?2:phase==CB_UI_RECORDING?(latched?4:3):5;
    strip_copy(frame+764*66,cb_ui_note_saved[i],cb_ui_note_saved_size[i],28*66);
}
#ifdef CB_BOARD_V3_NON_TOUCH
void cb_record_ui_user_lock_frame(uint8_t *frame,const cb_record_ui_t *ui){
    if(ui->action_lock){
        unsigned key=ui->user_locked?CB_COVER_PAGE_LOWER:CB_COVER_PAGE_UPPER;
        unsigned width=8*cb_ui_v3_labels[key].row,x=((448-width)/2)&~7u;
        memset(frame+764*66,255,28*66);
        cover_label(frame,key,x,769);
        cb_ui_ascii_text(frame,ui->user_locked?"STOP":"LOCK",x+width+16,765);
    }else{
        unsigned i=ui->user_locked?1:0;
        strip_copy(frame+764*66,cb_ui_record_lock[i],cb_ui_record_lock_size[i],28*66);
    }
}
void cb_record_ui_reading_review(uint8_t *frame,const cb_record_ui_t *ui,bool upload,bool wifi,bool split,bool text_shown){
    unsigned stage=12,controls=0;
    if(ui->phase==CB_UI_FAILED){stage=18;controls=13;}
    else if(ui->phase==CB_UI_SAVING){stage=5;controls=13;}
    else if(ui->phase>=CB_UI_SAVED){
        if(ui->failure){stage=ui->failure==5?8:9;controls=16;}
        else {
            stage=ui->phase==CB_UI_TEXT_READY&&ui->native_card?17:
                ui->phase>=CB_UI_RECEIVED?7:!upload?0:!wifi?11:14;
            controls=split&&ui->native_card&&text_shown?19:15;
        }
    }
    const unsigned status_y=split?482:98,controls_y=split?728:126;
    strip_copy(frame+status_y*66,cb_ui_note_saved[stage],cb_ui_note_saved_size[stage],28*66);
    if(controls)strip_copy(frame+controls_y*66,cb_ui_note_saved[controls],cb_ui_note_saved_size[controls],28*66);
    else memset(frame+controls_y*66,0xff,28*66);
}
void cb_record_ui_reading_delivery(uint8_t *frame,const cb_record_ui_t *ui,bool upload,bool wifi){
    unsigned i=0; /* Original retained locally. */
    if(ui->failure)i=ui->failure==5?8:9;
    else if(ui->phase>=CB_UI_RECEIVED)i=7;
    else if(upload)i=wifi?1:11;
    strip_copy(frame+764*66,cb_ui_note_saved[i],cb_ui_note_saved_size[i],28*66);
}
#endif
void cb_record_ui_offline_frame(uint8_t *frame,cb_offline_notice_t notice){
    if(notice>=CB_OFFLINE_QUEUED && notice<=CB_TRANSCRIPT_PENDING){
        unsigned variant=(unsigned)notice-1;
        strip_copy(frame+680*66,cb_ui_offline_saved[variant],cb_ui_offline_saved_size[variant],112*66);
    }
}
void cb_record_ui_frame(uint8_t *frame,const cb_record_ui_t *ui,bool toggle){
    if(ui->phase!=CB_UI_RECORDING&&ui->phase!=CB_UI_STARTING){cb_record_ui_list_frame(frame,ui,false);return;}
#ifdef CB_BOARD_V3_NON_TOUCH
    if(ui->action_lock&&ui->user_locked){
        memset(frame+680*66,255,112*66);
        guide_outline(frame,192,684,335,732,2);
        cb_ui_ascii_text(frame,"LOCK",232,697);
        return;
    }
#endif
    unsigned variant=ui->phase==CB_UI_STARTING?2:ui->user_locked?4:ui->ask?3:toggle?1:0;
    strip_copy(frame+680*66,cb_ui_recording[variant],cb_ui_recording_size[variant],112*66);

}
void cb_record_ui_live_hint(uint8_t *frame,unsigned state){if(state<7)strip_copy(frame+736*66,cb_ui_live_hint[state],cb_ui_live_hint_size[state],44*66);}
void cb_navigation_hint_frame(uint8_t *frame){
    strip_copy(frame+680*66,cb_ui_navigation[0],cb_ui_navigation_size[0],112*66);
}
void cb_standby_frame(uint8_t *frame){
    const unsigned body=98*66;
    strip_copy(frame+body,cb_ui_standby_packed,sizeof(cb_ui_standby_packed),CB_FRAME_BYTES-body);
}

void cb_record_ui_append_wait(uint8_t *frame,const cb_record_ui_t *ui,bool preview){
    /* Always erase the old recording footer without placing success states
       over text. Errors remain visible even if a partial transcript exists. */
    unsigned footer=preview&&ui->compact_text?780:680;
    memset(frame+footer*66,255,(792-footer)*66);
    if(ui->failure>=4&&ui->failure<=CB_UI_AI_INVALID_TOOL){ask_error(frame,ui);return;}
    if(ui->failure>=3){cb_feedback_frame(frame,ui->failure==3?"AI SETUP":"CREATE FAILED");return;}
    (void)preview;
    if(ui->phase!=CB_UI_FAILED&&!ui->failure)return;
    unsigned variant=state_variant(ui);
    strip_copy(frame+680*66,cb_ui_state_hint[variant],cb_ui_state_hint_size[variant],112*66);
}

void cb_record_ui_live_placeholder(uint8_t *frame,unsigned state){if(state<7){strip_copy(frame+242*66,cb_ui_live_hint[state],cb_ui_live_hint_size[state],44*66);for(unsigned y=242;y<286;y++){frame[y*66+4]&=0x7f;frame[y*66+62]&=0x7f;}}}

void cb_record_ui_after_hint(uint8_t *frame,unsigned state,bool footer){
    if(state>=sizeof(cb_ui_after_hint)/sizeof(cb_ui_after_hint[0]))return;
    unsigned y=footer?694:242;
    strip_copy(frame+y*66,cb_ui_after_hint[state],cb_ui_after_hint_size[state],44*66);
    if(!footer)for(unsigned row=y;row<y+44;row++){frame[row*66+4]&=0x7f;frame[row*66+62]&=0x7f;}
}

void cb_record_ui_writing_frame(uint8_t *frame,const cb_record_ui_t *ui){
    if(ui->writing_state<=CB_WRITE_NONE||ui->writing_state>CB_WRITE_BLOCKED)return;
    unsigned index=(unsigned)ui->writing_state-1;
    /* The native title starts at y=184, and the recording tab ends at y=154. */
    strip_copy(frame+154*66,cb_ui_writing_hint[index],cb_ui_writing_hint_size[index],28*66);
}
void cb_record_ui_writing_shown_locked(const cb_record_ui_t *drawn){
    if(!writing_shown_at&&drawn->writing_state>=CB_WRITE_WRITTEN&&
       current.follow&&drawn->writing_state==current.writing_state&&!strcmp(drawn->id,current.id))
        writing_shown_at=cb_now();
}

bool cb_record_ui_answer_current_locked(const char *id,const char *question){
 return current.ask&&current.follow&&!current.history&&!current.failure&&current.phase>=CB_UI_RECEIVED&&current.phase<CB_UI_FAILED&&id&&question&&!strcmp(current.id,id)&&!strcmp(current.message,question);
}

bool cb_record_ui_card_current_locked(const char *id,const char *message){
 return current.follow&&(current.focused||
#ifdef CB_BOARD_V3_NON_TOUCH
    (current.home_local&&cb_selected==CB_LOCAL_SPARK)||
#endif
    (awaiting_late_text&&current.phase==CB_UI_TEXT_READY))&&!current.failure&&current.phase>=CB_UI_SAVED&&current.phase<CB_UI_FAILED&&id&&message&&!strcmp(id,current.id)&&!strcmp(message,current.message);
}
void cb_record_ui_native_locked(void){
    if(current.reading){current.native_card=true;return;}
    if(awaiting_late_text||(current.new_spark&&!current.native_card))late_result_wake=true;
    awaiting_late_text=false;current.home_local=false;current.focused=true;current.native_card=true;current.card=true;
}
cb_record_ui_t cb_record_ui_snapshot_locked(void){return current;}
void cb_record_ui_mindshell_shown_locked(const char *token){
 if(!current.ask||!current.native_card||!current.follow||!current.focused||!token)return;
 if(!token[0]){if(!strncmp(frozen_context.revision,"msq_",4)||!strncmp(frozen_context.revision,"vtq_",4))frozen_context.revision[0]=0;return;}
 if(strlen(token)!=52||(strncmp(token,"msq_",4)&&strncmp(token,"vtq_",4)))return;
 for(const char *p=token+4;*p;p++)if(!((*p>='0'&&*p<='9')||(*p>='a'&&*p<='f')))return;
 strcpy(frozen_context.revision,token);
}
void cb_record_ui_ai_wait(uint8_t *frame,const cb_record_ui_t *ui){
 if(!ui->ask||!ui->ai_pending||!ui->follow||ui->failure||(ui->phase<CB_UI_SAVING||ui->phase>=CB_UI_FAILED))return;
 unsigned stage=ai_wait_stage(ui);
 uint8_t label[22*30];strip_copy(label,cb_ui_ai_wait[stage],cb_ui_ai_wait_size[stage],sizeof(label));
 for(unsigned y=0;y<30;y++)memcpy(frame+(184+y)*66+36,label+y*22,22);
}
