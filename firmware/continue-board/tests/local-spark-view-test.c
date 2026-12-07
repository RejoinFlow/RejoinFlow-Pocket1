#include "app.h"
#include "connection_feedback.h"
#include "local_spark_view.h"
#include "local_sparks_storage.h"
#include "record_ui.h"
#include "spark_list_layout.h"
#include <spark_list.generated.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>

SemaphoreHandle_t cb_lock = (void *)1, cb_fs_lock = (void *)2;
atomic_bool cb_record_active,cb_audio_unsaved,cb_reconfiguring,cb_display_busy,cb_rec_pressed;
atomic_bool cb_wifi_ready=true;
bool cb_utc_offset_known;
int cb_utc_offset_minutes;
cb_bundle_t cb_bundle;
cb_page_t cb_displayed;
int cb_selected, cb_display_requested;
char cb_notice[40];
static cb_record_ui_t ui;
static const cb_local_spark_t sparks[] = {
    {.recording_id="rec-new", .duration_ms=2400},
    {.recording_id="rec-old", .message_id="message-old", .created_at="2026-11-28T23:57:59Z", .duration_ms=67000, .awaiting_text=true},
    {.recording_id="rec-history", .thread_id="thread-cloud", .message_id="message-history", .duration_ms=4576},
    {.recording_id="rec-tail-one", .message_id="message-tail-one", .duration_ms=1340},
    {.recording_id="rec-tail-two", .message_id="message-tail-two", .duration_ms=2110},
};
static bool tail_fixture,empty_sparks,second_pending;
static bool fs_locked, ui_locked, fs_busy, upload = true;
static bool media_locked, media_busy, deleted_spark, spark_on_glass;
static bool release_fs_on_wait, switch_view_while_waiting, begin_rec_while_waiting;
static unsigned fs_take_calls, fs_waits, display_wakes;
static unsigned input_generation,physical_generation;
static unsigned handoff_calls;
unsigned cb_pm_physical_input_generation(void){return physical_generation;}
static bool unhealthy_list;
unsigned cb_display_input_generation_locked(void){assert(ui_locked);return input_generation;}
bool cb_display_is_standby_locked(void){assert(ui_locked);return false;}
bool cb_display_spark_list_shown_locked(void){
    assert(ui_locked);
    return !unhealthy_list && !cb_display_busy && (cb_display_requested==-1||cb_display_requested==CB_LOCAL_SPARK_LIST) &&
           cb_selected==CB_LOCAL_SPARK_LIST && !strcmp(cb_displayed.id,"local-spark-list");
}
static int upload_percent=-1;
static bool upload_active=true;
static char detail_label[40],detail_duration[40],detail_time[40],detail_progress[40];
static char list_progress[40];
static unsigned list_progress_y,list_progress_calls;
enum {
    LABEL_QUEUED=1, LABEL_UNVERIFIED=2, LABEL_LOCAL=3, LABEL_SYNCED_NO_TEXT=4,
    LABEL_TRANSCRIPTION_READY=7, LABEL_DELETE=12, LABEL_TIME=14, LABEL_TIME_UNKNOWN=15,
    LABEL_DURATION=16, LABEL_UPLOADING=18, LABEL_NEEDS_WIFI=19, LABEL_TEXT_SEEN=20,
};
static cb_local_spark_result_t spark_result;
static uint8_t fixture_ink[CB_SPARK_TITLE_HEIGHT*CB_SPARK_TITLE_ROW_BYTES];
static uint8_t fixture_excerpt[CB_SPARK_EXCERPT_HEIGHT*CB_SPARK_TITLE_ROW_BYTES];
static bool use_fixture_ink, text_seen;
static int verified_detail_page=-1;
int cb_local_spark_cached_detail_locked(const char owner[65],const char *id){
    assert(fs_locked&&ui_locked&&!strcmp(owner,"owner"));
    return !strcmp(id,"rec-history")?verified_detail_page:-1;
}
const uint8_t *cb_local_spark_title_locked(const char owner[65],const cb_local_spark_t *row){
    (void)owner;
    return use_fixture_ink&&!strcmp(row->recording_id,"rec-new")?fixture_ink:NULL;
}
const uint8_t *cb_local_spark_excerpt_locked(const char owner[65],const cb_local_spark_t *row){
    (void)owner;
    return use_fixture_ink&&!strcmp(row->recording_id,"rec-new")?fixture_excerpt:NULL;
}
bool cb_local_spark_preview_frame_locked(uint8_t *frame,unsigned y,const char owner[65],const char *id){
    assert(fs_locked&&!strcmp(owner,"owner"));
    if(!text_seen||strcmp(id,"rec-new"))return false;
    frame[(y+4)*66+5]=0xa5;
    return true;
}
bool cb_local_spark_reminder_ink_locked(const char owner[65],unsigned rotation,const char *after,
                                       const uint8_t **title,const uint8_t **excerpt,char id[CB_ID]){
    (void)after;
    if(id)id[0]=0;
    assert(fs_locked&&!strcmp(owner,"owner")&&rotation==3);
    if(!use_fixture_ink)return false;
    *title=fixture_ink;
    *excerpt=fixture_excerpt;
    return true;
}
bool cb_live_spark_text_seen(const char owner[65],const char *id){
    assert(fs_locked&&!strcmp(owner,"owner"));
    return text_seen&&!strcmp(id,"rec-new");
}
cb_local_spark_result_t cb_local_spark_result_locked(const char owner[65],const cb_local_spark_t *row){
    assert(fs_locked&&!strcmp(owner,"owner")&&row->message_id[0]);
    return spark_result;
}

int xSemaphoreTake(SemaphoreHandle_t lock, unsigned wait)
{
    if(lock==cb_fs_lock){
        fs_take_calls++;
        if(fs_busy){
            if(wait!=portMAX_DELAY||!release_fs_on_wait)return 0;
            fs_waits++;
            fs_busy=false;
            if(switch_view_while_waiting)cb_selected=CB_BUILTIN_THINKING;
            if(begin_rec_while_waiting)cb_record_active=true;
        }
    }
    bool *held = lock == cb_fs_lock ? &fs_locked : &ui_locked;
    assert(!*held && (lock != cb_fs_lock || !ui_locked));
    *held = true;
    return pdTRUE;
}
void xSemaphoreGive(SemaphoreHandle_t lock)
{
    bool *held = lock == cb_fs_lock ? &fs_locked : &ui_locked;
    assert(*held);
    *held = false;
}
void cb_settings_record_owner(char out[65]){strcpy(out,"owner");}
bool cb_settings_upload_allowed(void){return upload;}
int cb_network_upload_percent(const char *recording_id,bool *active){
    assert(fs_locked&&!ui_locked);
    *active=upload_active&&!strcmp(recording_id,"rec-new");
    return !strcmp(recording_id,"rec-new")?upload_percent:-1;
}
bool cb_power_shutting_down(void){return false;}
void cb_display_notify(void){assert(!ui_locked&&!fs_locked);display_wakes++;}
bool cb_panel_active(void){return false;}
bool cb_cloud_enabled(void){return true;}
void cb_panel_handoff(const cb_page_t *source,const char *revision){
    assert(!ui_locked&&!fs_locked);
    assert(!strcmp(source->id,"native-note")&&!strcmp(source->thread_id,"thread-cloud"));
    assert(!strcmp(source->message_id,"message-history")&&!strcmp(revision,"rec-history"));
    handoff_calls++;
}
bool cb_display_spark_detail_shown_locked(void){assert(ui_locked);return spark_on_glass;}
bool cb_display_default_home_navigation_locked(void){assert(ui_locked);return cb_selected==CB_BUILTIN_HOME;}
bool cb_id_valid(const char *id){return id&&id[0];}
bool cb_network_media_try_lock(void){
    assert(!fs_locked&&!ui_locked&&!media_locked);
    return !media_busy&&(media_locked=true);
}
void cb_network_media_unlock(bool changed){
    assert(media_locked&&!fs_locked&&!ui_locked&&changed);
    media_locked=false;
}
bool cb_books_key(const char *key,bool held){(void)key;(void)held;assert(false);return false;}
int cb_reading_column(const cb_bundle_t *bundle,int index,const char *key,bool held)
{
    if (!strcmp(key,"back")) return CB_BUILTIN_HOME;
    if (held && !strcmp(key,"right")) return index == CB_BUILTIN_HOME ? (bundle->count ? 0 : CB_BUILTIN_INSPIRATION) : CB_BUILTIN_THINKING;
    if(!held && !strcmp(key,"right") && index>=0)return (index+1)%(int)bundle->count;
    return index;
}
bool cb_record_ui_browse_locked(void){assert(ui_locked);ui.revision++;return false;}
bool cb_record_ui_open_saved_local_locked(void){assert(ui_locked);return false;}
cb_record_ui_t cb_record_ui_snapshot_locked(void){assert(ui_locked);return ui;}
void cb_record_ui_tabs(uint8_t *frame,cb_page_kind_t page){(void)frame;assert(page==CB_INSPIRATION);}
void cb_record_ui_spark_wait(uint8_t *frame,unsigned y,bool online){
    frame[y*66+5]=online?0x9a:0x8a;
}
void cb_network_wake(void){}
void cb_record_ui_local_spark_menu(uint8_t *frame,unsigned row,bool can_send,bool can_delete){
    (void)frame;(void)row;(void)can_send;(void)can_delete;
}
bool cb_zhihu_explore_note_title(uint8_t *frame,unsigned y,const char *id){
    (void)frame;(void)y;(void)id;return false;
}
bool cb_local_spark_zhihu_locked(const char owner[65],const char *id,char *question){
    (void)owner;(void)id;(void)question;return false;
}
void cb_ui_ascii_text(uint8_t *frame,const char *text,unsigned x,unsigned y){
    (void)frame;
    if(y==CB_SPARK_DETAIL_HEADER&&x==40){
        strcpy(detail_label,text);
        detail_duration[0]=detail_time[0]=detail_progress[0]=0;
    }else if(y==CB_SPARK_DETAIL_AUDIO&&x==200)strcpy(detail_duration,text);
    else if(y==CB_SPARK_DETAIL_TIME&&x==200)strcpy(detail_time,text);
    else if(y==CB_SPARK_DETAIL_STATUS&&x==392)strcpy(detail_progress,text);
    else if(x==392&&strchr(text,'%')){
        strcpy(list_progress,text);list_progress_y=y;list_progress_calls++;
    }
}
static bool label_matches(const uint8_t *frame,unsigned y,unsigned label){
    uint8_t expected[50*66];
    memset(expected,0xff,sizeof(expected));
    const uint8_t *data=cb_ui_spark_list[label];
    unsigned at=0;
    for(unsigned i=0;i<cb_ui_spark_list_size[label];){
        const unsigned tag=data[i++];
        unsigned count=(tag&127u)+1,value=0xff;
        if(tag==128u){count=(data[i++]&127u)+1;value=data[i++];}
        assert(count<=sizeof(expected)-at);
        if(tag&128u)memset(expected+at,value,count);
        else{memcpy(expected+at,data+i,count);i+=count;}
        at+=count;
    }
    return !memcmp(expected,frame+y*66,sizeof(expected));
}
static bool detail_metadata(const uint8_t *frame,const char *duration,const char *time){
    return !strcmp(detail_label,"Sparks")&&!strcmp(detail_duration,duration)&&!strcmp(detail_time,time)&&
           label_matches(frame,CB_SPARK_DETAIL_TIME,*time?LABEL_TIME:LABEL_TIME_UNKNOWN)&&
           label_matches(frame,CB_SPARK_DETAIL_AUDIO,LABEL_DURATION);
}

bool cb_local_spark_nth_locked(const char owner[65],unsigned n,bool include_history,cb_local_spark_t *out)
{
    assert(fs_locked && !strcmp(owner,"owner"));
    if(n>=cb_local_spark_count_locked(owner,include_history))return false;
    *out=sparks[n+deleted_spark];
    if(second_pending&&n==1){out->awaiting_text=false;out->message_id[0]=0;}
    return true;
}
bool cb_local_spark_find_locked(const char owner[65],const char *id,bool include_history,cb_local_spark_t *out)
{
    for(unsigned i=0;cb_local_spark_nth_locked(owner,i,include_history,out);i++)
        if(!strcmp(out->recording_id,id))return true;
    return false;
}
unsigned cb_local_spark_count_locked(const char owner[65],bool include_history)
{
    assert(fs_locked && !strcmp(owner,"owner"));
    return empty_sparks?0:(tail_fixture?sizeof(sparks)/sizeof(*sparks):3u)-(include_history?0u:1u)-deleted_spark;
}
bool cb_local_spark_delete_pending_locked(const char owner[65],const char *id){
    assert(fs_locked&&!ui_locked&&media_locked&&!strcmp(owner,"owner")&&!strcmp(id,"rec-new"));
    assert(!deleted_spark);
    deleted_spark=true;
    return true;
}
bool cb_local_spark_rank_locked(const char owner[65],const char *id,bool history,unsigned *rank)
{
    cb_local_spark_t row;
    for(unsigned i=0;cb_local_spark_nth_locked(owner,i,history,&row);i++)
        if(!strcmp(id,row.recording_id)){*rank=i;return true;}
    return false;
}
bool cb_local_spark_pending_thread_locked(const char owner[65],const char *thread)
{
    assert(fs_locked && !strcmp(owner,"owner"));
    return !strcmp(thread,"queued");
}
unsigned cb_local_spark_list_window_locked(const char owner[65],const char *id,
        cb_local_spark_t rows[CB_LOCAL_SPARK_LIST_ROWS],unsigned *start,unsigned *rank){
    unsigned total=cb_local_spark_count_locked(owner,true);
    *rank=0;
    cb_local_spark_rank_locked(owner,id,true,rank);
    *start=*rank/CB_LOCAL_SPARK_LIST_ROWS*CB_LOCAL_SPARK_LIST_ROWS;
    unsigned last=total>CB_LOCAL_SPARK_LIST_ROWS?total-CB_LOCAL_SPARK_LIST_ROWS:0;
    if(*start>last)*start=last;
    for(unsigned n=0;n<CB_LOCAL_SPARK_LIST_ROWS&&*start+n<total;n++)
        assert(cb_local_spark_nth_locked(owner,*start+n,true,&rows[n]));
    return total;
}
bool cb_local_spark_recent_locked(const char owner[65],uint32_t *duration_ms)
{
    assert(fs_locked&&!strcmp(owner,"owner"));
    *duration_ms=3170;return true;
}
bool cb_local_spark_step_locked(const char owner[65],const char *current_id,int direction,bool include_history,cb_local_spark_t *out)
{
    for(unsigned i=0;cb_local_spark_nth_locked(owner,i,include_history,out);i++)
        if(!strcmp(out->recording_id,current_id))return cb_local_spark_nth_locked(owner,i+direction,include_history,out);
    return false;
}

static uint8_t frame[CB_FRAME_BYTES];
static void check_list_upload_progress(void){
    cb_page_t page={0};
    const unsigned first=CB_SPARK_LIST_FIRST_ROW+4;
    const unsigned second=first+CB_SPARK_LIST_ROW_HEIGHT;
    assert(xSemaphoreTake(cb_fs_lock,0));
    second_pending=true;
    upload_percent=42;list_progress_calls=0;
    assert(cb_local_spark_list_frame_locked(frame,"rec-history",&page));
    assert(frame[first*66+5]==0x9a&&frame[second*66+5]==0x9a&&!list_progress_calls);
    assert(cb_local_spark_frame_locked(frame,"rec-new",NULL,NULL)&&
           label_matches(frame,CB_SPARK_DETAIL_STATUS,LABEL_UPLOADING)&&!strcmp(detail_progress,"42%"));
    upload_active=false;upload_percent=76;list_progress_calls=0;
    assert(cb_local_spark_list_frame_locked(frame,"rec-history",&page));
    assert(!list_progress_calls);
    assert(cb_local_spark_frame_locked(frame,"rec-new",NULL,NULL)&&label_matches(frame,CB_SPARK_DETAIL_STATUS,LABEL_QUEUED));
    assert(!strcmp(detail_progress,"76%"));
    cb_wifi_ready=false;upload_percent=75;list_progress_calls=0;
    assert(cb_local_spark_list_frame_locked(frame,"rec-history",&page));
    assert(frame[first*66+5]==0x8a&&frame[second*66+5]==0x8a&&!list_progress_calls);
    assert(cb_local_spark_frame_locked(frame,"rec-new",NULL,NULL)&&label_matches(frame,CB_SPARK_DETAIL_STATUS,LABEL_NEEDS_WIFI));
    text_seen=true;list_progress_calls=0;
    assert(cb_local_spark_list_frame_locked(frame,"rec-history",&page));
    assert(frame[first*66+5]==0xff&&frame[(first+4)*66+5]==0xa5&&frame[second*66+5]==0x8a);
    assert(cb_local_spark_frame_locked(frame,"rec-new",NULL,NULL)&&
           frame[(CB_SPARK_DETAIL_TITLE+4)*66+5]==0xa5&&!detail_progress[0]);
    assert(cb_local_spark_frame_locked(frame,"rec-history",NULL,NULL)&&label_matches(frame,CB_SPARK_DETAIL_STATUS,LABEL_UNVERIFIED));
    cb_wifi_ready=true;upload=false;list_progress_calls=0;
    assert(cb_local_spark_list_frame_locked(frame,"rec-history",&page));
    assert(frame[(first+4)*66+5]==0xa5&&!list_progress_calls);
    second_pending=text_seen=false;upload=true;upload_active=true;upload_percent=-1;
    xSemaphoreGive(cb_fs_lock);
}
static void selected(int index,const char *id)
{
    assert(cb_selected==index && cb_display_requested==index && !strcmp(cb_local_spark_selection,id));
    assert(!ui_locked && !fs_locked);
}

static void show_spark_detail(void){
    cb_displayed=(cb_page_t){.id="local-spark"};
    assert(xSemaphoreTake(cb_fs_lock,0));
    assert(cb_local_spark_frame_locked(frame,cb_local_spark_selection,&cb_displayed,cb_notice));
    xSemaphoreGive(cb_fs_lock);
    cb_display_requested=-1;
}

static void check_confirm_during_refresh(void){
    cb_selected=CB_LOCAL_SPARK_LIST;
    strcpy(cb_local_spark_selection,"rec-old");
    cb_displayed=(cb_page_t){.id="local-spark-list"};
    strcpy(cb_displayed.context.frame_id,"rec-new");
    for(unsigned scenario=0;scenario<8;scenario++){
        cb_selected=CB_LOCAL_SPARK_LIST;
        cb_display_requested=CB_LOCAL_SPARK_LIST;
        cb_display_busy=true;
        unsigned reads=fs_take_calls;
        assert(cb_local_spark_navigate("action",false));
        assert(fs_take_calls==reads && cb_selected==CB_LOCAL_SPARK_LIST);
        cb_local_spark_resume_open(20);
        assert(cb_selected==CB_LOCAL_SPARK_LIST);
        cb_display_busy=false;
        cb_display_requested=scenario==6?CB_LOCAL_SPARK_LIST:-1; /* same-list status repaint is already queued */
        strcpy(cb_displayed.context.frame_id,scenario==1?"rec-new":"rec-old");
        if(scenario==2)input_generation++; /* Back or a fresh physical action. */
        if(scenario==7)physical_generation++; /* Next press is still being classified. */
        if(scenario==3)cb_rec_pressed=true;
        if(scenario==4)unhealthy_list=true; /* The panel failed to confirm. */
        if(scenario==5){
            fs_busy=true;cb_local_spark_resume_open(20);
            assert(cb_selected==CB_LOCAL_SPARK_LIST);
            fs_busy=false;
        }
        cb_local_spark_resume_open(20);
        cb_rec_pressed=false;unhealthy_list=false;
        if(scenario==0||scenario==5||scenario==6)selected(CB_LOCAL_SPARK,"rec-old");
        else assert(cb_selected==CB_LOCAL_SPARK_LIST&&cb_display_requested==-1);
        assert(xSemaphoreTake(cb_lock,0));
        assert(!cb_local_spark_open_pending_locked());
        xSemaphoreGive(cb_lock);
    }
    puts("PASS Sparks Action survives in-flight ink/storage contention and opens only the exact confirmed row");
}

static void check_spark_delete(void){
    cb_selected=CB_LOCAL_SPARK;
    strcpy(cb_local_spark_selection,"rec-history");
    show_spark_detail();
    spark_on_glass=true;
    assert(cb_local_spark_navigate("action",false)&&!strcmp(cb_notice,"SPARK OPTIONS 0")&&!handoff_calls);
    assert(cb_local_spark_navigate("action",false)&&!handoff_calls); /* The menu has not reached the screen. */
    show_spark_detail();
    assert(cb_local_spark_navigate("action",false)&&!cb_notice[0]&&handoff_calls==1);

    strcpy(cb_local_spark_selection,"rec-new");
    assert(cb_local_spark_navigate("action",false)&&handoff_calls==1); /* History is still on glass. */
    show_spark_detail();
    assert(cb_local_spark_navigate("action",false)&&handoff_calls==1); /* Glass proof was revoked. */
    spark_on_glass=true;
    assert(cb_local_spark_navigate("action",false)&&!strcmp(cb_notice,"SPARK OPTIONS 0")&&handoff_calls==1);
    show_spark_detail();
    assert(cb_local_spark_navigate("back",false)&&!cb_notice[0]);
    show_spark_detail();
    assert(cb_local_spark_navigate("back",true)&&!strcmp(cb_notice,"DELETE CANCEL"));
    show_spark_detail();
    assert(cb_local_spark_navigate("action",false)&&!cb_notice[0]&&!deleted_spark);
    show_spark_detail();
    assert(cb_local_spark_navigate("back",true));
    assert(cb_local_spark_navigate("right",false)&&!strcmp(cb_notice,"DELETE CONFIRM"));
    assert(cb_local_spark_navigate("action",false)&&!deleted_spark); /* Selection is still unpainted. */
    show_spark_detail();
    assert(cb_local_spark_navigate("back",false)&&!cb_notice[0]&&!deleted_spark);
    show_spark_detail();
    assert(cb_local_spark_navigate("back",true));
    assert(cb_local_spark_navigate("left",false));
    show_spark_detail();
    media_busy=true;
    assert(cb_local_spark_navigate("action",false)&&!deleted_spark&&!strcmp(cb_notice,"LOCAL DELETE FAILED"));
    media_busy=false;
    show_spark_detail();
    assert(cb_local_spark_navigate("back",true));
    assert(cb_local_spark_navigate("right",false));
    show_spark_detail();
    assert(cb_local_spark_navigate("action",false)&&deleted_spark&&!cb_notice[0]);
    selected(CB_LOCAL_SPARK_LIST,"rec-old");
}
int main(void)
{
    check_list_upload_progress();
    cb_bundle.count=2;
    cb_bundle.pages[0].page=cb_bundle.pages[1].page=CB_INSPIRATION;
    cb_bundle.pages[0].detail=cb_bundle.pages[1].detail=-1;
    unsigned takes=fs_take_calls;
    cb_selected=CB_BUILTIN_THINKING;
    fs_busy=true;
    assert(!cb_local_spark_navigate("right",false));
    assert(fs_take_calls==takes&&cb_selected==CB_BUILTIN_THINKING);
    fs_busy=false;

    cb_selected=CB_BUILTIN_HOME;
    assert(cb_local_spark_navigate("right",true));
    selected(CB_LOCAL_SPARK_LIST,"rec-new");
    fs_busy=release_fs_on_wait=true;
    switch_view_while_waiting=true;
    assert(!cb_local_spark_navigate("right",false));
    assert(fs_waits==1&&cb_selected==CB_BUILTIN_THINKING&&!ui_locked&&!fs_locked);
    switch_view_while_waiting=false;
    cb_selected=CB_LOCAL_SPARK_LIST;
    unsigned wakes=display_wakes;
    unsigned revision=ui.revision;
    begin_rec_while_waiting=fs_busy=true;
    assert(cb_local_spark_navigate("right",false));
    selected(CB_LOCAL_SPARK_LIST,"rec-new");
    assert(cb_record_active&&ui.revision==revision&&display_wakes==wakes);
    cb_record_active=begin_rec_while_waiting=false;

    fs_busy=true;
    assert(cb_local_spark_navigate("right",false));
    selected(CB_LOCAL_SPARK_LIST,"rec-old");
    assert(fs_waits==3&&display_wakes==wakes+1);
    release_fs_on_wait=false;
    assert(cb_local_spark_navigate("action",false));
    selected(CB_LOCAL_SPARK_LIST,"rec-old"); /* no confirmed list frame yet */
    assert(xSemaphoreTake(cb_fs_lock,0));
    assert(cb_local_spark_list_frame_locked(frame,cb_local_spark_selection,&cb_displayed));
    assert(!strcmp(cb_displayed.context.frame_id,"rec-old")&&!strcmp(cb_displayed.id,"local-spark-list"));
    xSemaphoreGive(cb_fs_lock);
    cb_display_requested=-1;
    assert(cb_local_spark_navigate("action",false));
    selected(CB_LOCAL_SPARK,"rec-old");
    assert(xSemaphoreTake(cb_fs_lock,0));
    assert(cb_local_spark_frame_locked(frame,cb_local_spark_selection,NULL,NULL)&&detail_metadata(frame,"01:07",""));
    cb_utc_offset_known=true;cb_utc_offset_minutes=480;
    assert(cb_local_spark_frame_locked(frame,cb_local_spark_selection,NULL,NULL)&&detail_metadata(frame,"01:07","11/29 07:57"));
    cb_utc_offset_known=false;
    xSemaphoreGive(cb_fs_lock);
    assert(cb_local_spark_navigate("back",false));
    selected(CB_LOCAL_SPARK_LIST,"rec-old");
    assert(cb_local_spark_navigate("right",false));
    selected(CB_LOCAL_SPARK_LIST,"rec-history");
    assert(xSemaphoreTake(cb_fs_lock,0));
    assert(cb_local_spark_list_frame_locked(frame,cb_local_spark_selection,&cb_displayed));
    xSemaphoreGive(cb_fs_lock);
    cb_display_requested=-1;
    wakes=display_wakes;
    assert(cb_local_spark_navigate("right",false));
    assert(cb_selected==CB_LOCAL_SPARK_LIST&&cb_display_requested==-1&&display_wakes==wakes);
    assert(!strcmp(cb_local_spark_selection,"rec-history")); /* Cached rows cannot replace the native tail. */

    verified_detail_page=0;cb_bundle.pages[0].detail=0;
    strcpy(cb_bundle.pages[0].thread_id,"thread-cloud");
    strcpy(cb_bundle.revision,"verified-bundle");
    assert(cb_local_spark_navigate("action",false));
    selected(0,"rec-history");
    takes=fs_take_calls;
    fs_busy=true;
    assert(cb_local_spark_navigate("back",false));
    selected(CB_LOCAL_SPARK_LIST,"rec-history");
    assert(fs_take_calls==takes);
    fs_busy=false;verified_detail_page=-1;
    cb_selected=0;
    assert(cb_local_spark_navigate("back",false)); /* A separately reconciled detail uses storage lookup. */
    selected(CB_LOCAL_SPARK_LIST,"rec-history");
    cb_bundle.pages[0].detail=-1;
    cb_selected=0;cb_local_spark_selection[0]=0;
    assert(cb_local_spark_navigate("right",false)); /* Recovery from a cached list. */
    selected(CB_LOCAL_SPARK_LIST,"rec-new");
    wakes=display_wakes;
    fs_busy=true;
    assert(cb_local_spark_navigate("right",true));
    selected(CB_BUILTIN_THINKING,"");
    assert(display_wakes==wakes+1);
    cb_selected=CB_LOCAL_SPARK_LIST;
    assert(cb_local_spark_navigate("back",false));
    selected(CB_BUILTIN_HOME,"");
    fs_busy=false;
    strcpy(ui.id,"rec-new");ui.revision=10;
    assert(cb_local_spark_after_save("rec-new",9)==CB_LOCAL_SPARK_STALE);
    selected(CB_BUILTIN_HOME,"");
    fs_busy=true;
    assert(cb_local_spark_after_save("rec-new",10)==CB_LOCAL_SPARK_RETRY);
    fs_busy=false;
    cb_audio_unsaved=true;
    assert(cb_local_spark_after_save("rec-new",10)==CB_LOCAL_SPARK_STALE);
    selected(CB_BUILTIN_HOME,"");
    cb_audio_unsaved=false;
    assert(cb_local_spark_after_save("rec-new",10)==CB_LOCAL_SPARK_OPENED);
    selected(CB_LOCAL_SPARK_LIST,"rec-new");

    assert(xSemaphoreTake(cb_fs_lock,0));
    uint32_t duration=0;
    assert(cb_local_spark_cover_locked(&duration)&&duration==3170);
    assert(cb_local_spark_frame_locked(frame,"rec-new",NULL,NULL)&&detail_metadata(frame,"00:02","")&&
           label_matches(frame,CB_SPARK_DETAIL_STATUS,LABEL_QUEUED));
    upload_percent=50;
    assert(cb_local_spark_frame_locked(frame,"rec-new",NULL,NULL)&&detail_metadata(frame,"00:02","")&&
           label_matches(frame,CB_SPARK_DETAIL_STATUS,LABEL_UPLOADING)&&!strcmp(detail_progress,"50%"));
    assert(cb_local_spark_frame_locked(frame,"rec-old",NULL,NULL)&&detail_metadata(frame,"01:07","")&&
           label_matches(frame,CB_SPARK_DETAIL_STATUS,LABEL_UNVERIFIED));
    spark_result=CB_SPARK_READY;
    assert(cb_local_spark_frame_locked(frame,"rec-old",NULL,NULL)&&detail_metadata(frame,"01:07","")&&
           label_matches(frame,CB_SPARK_DETAIL_STATUS,LABEL_TRANSCRIPTION_READY));
    upload_percent=100;
    assert(cb_local_spark_frame_locked(frame,"rec-new",NULL,NULL)&&detail_metadata(frame,"00:02","")&&
           label_matches(frame,CB_SPARK_DETAIL_STATUS,LABEL_QUEUED)&&!strcmp(detail_progress,"100%"));
    upload_percent=75;upload=false;
    cb_page_t pending_detail={0};
    assert(cb_local_spark_frame_locked(frame,"rec-new",&pending_detail,"DELETE CONFIRM")&&detail_metadata(frame,"00:02","")&&
           label_matches(frame,CB_SPARK_DETAIL_STATUS,LABEL_LOCAL)&&label_matches(frame,CB_SPARK_DETAIL_ACTION,LABEL_DELETE)&&
           !strcmp(pending_detail.context.frame_id,"rec-new")&&pending_detail.context.monotonic_ms==2);
    assert(cb_local_spark_frame_locked(frame,"rec-old",NULL,NULL)&&detail_metadata(frame,"01:07","")&&
           label_matches(frame,CB_SPARK_DETAIL_STATUS,LABEL_TRANSCRIPTION_READY));
    assert(!cb_local_spark_frame_locked(frame,"absent",NULL,NULL));
    xSemaphoreGive(cb_fs_lock);
    cb_selected=0;cb_bundle.count=3;
    empty_sparks=true;
    strcpy(cb_bundle.pages[1].thread_id,"queued");
    cb_bundle.pages[2].page=CB_INSPIRATION;cb_bundle.pages[2].detail=-1;
    assert(cb_local_spark_navigate("right",false));
    selected(2,""); /* A fresh owner can still navigate verified cached-only rows. */
    assert(!cb_local_spark_navigate("back",false)); /* Normal cached Back owns this case. */
    empty_sparks=false;
    cb_bundle.count=0;
    cb_selected=CB_BUILTIN_HOME;
    assert(cb_local_spark_navigate("right",true));
    selected(CB_LOCAL_SPARK_LIST,"rec-new");
    assert(cb_local_spark_navigate("right",false));
    selected(CB_LOCAL_SPARK_LIST,"rec-old");
    assert(cb_local_spark_navigate("right",false));
    selected(CB_LOCAL_SPARK_LIST,"rec-history");
    assert(xSemaphoreTake(cb_fs_lock,0));
    cb_page_t synced_detail={0};
    spark_result=CB_SPARK_UNVERIFIED;
    assert(cb_local_spark_frame_locked(frame,"rec-history",&synced_detail,NULL)&&detail_metadata(frame,"00:05","")&&
           label_matches(frame,CB_SPARK_DETAIL_STATUS,LABEL_UNVERIFIED)&&!strcmp(synced_detail.context.frame_id,"rec-history"));
    cb_bundle.count=1;
    cb_bundle.pages[0].page=CB_HOME;
    assert(cb_local_spark_list_frame_locked(frame,"rec-history",&cb_displayed)&&
           !strcmp(cb_displayed.context.frame_id,"rec-history"));
    cb_bundle.pages[0].page=CB_INSPIRATION;
    spark_result=CB_SPARK_READY;
    assert(cb_local_spark_frame_locked(frame,"rec-history",NULL,NULL)&&
           label_matches(frame,CB_SPARK_DETAIL_STATUS,LABEL_TRANSCRIPTION_READY));
    xSemaphoreGive(cb_fs_lock);
    assert(cb_local_spark_navigate("right",false));
    selected(CB_LOCAL_SPARK_LIST,"rec-history");
    memset(fixture_ink,0xff,sizeof(fixture_ink));
    fixture_ink[0]=0xfe; /* The last black dot grows into the next byte. */
    fixture_ink[2]=0xf5; /* The white dot between adjacent strokes must remain. */
    fixture_ink[CB_SPARK_TITLE_ROW_BYTES-1]=0xfd;
    memset(fixture_excerpt,0xff,sizeof(fixture_excerpt));
    memcpy(fixture_excerpt,fixture_ink,CB_SPARK_TITLE_ROW_BYTES);
    use_fixture_ink=true;
    assert(xSemaphoreTake(cb_fs_lock,0));
    assert(cb_local_spark_list_frame_locked(frame,"rec-new",&cb_displayed));
    const uint8_t *title=frame+172*66+5;
    assert(title[0]==0xfe&&title[1]==0x7f&&title[2]==0xf4&&title[3]==0xff);
    assert(title[CB_SPARK_TITLE_ROW_BYTES-1]==0xfc);
    assert(title[66]==0xfe&&title[66+CB_SPARK_TITLE_ROW_BYTES-1]==0xfd);
    const uint8_t *excerpt=frame+208*66+5;
    assert(!memcmp(excerpt,title,CB_SPARK_TITLE_ROW_BYTES)&&excerpt[66]==0xff);
    assert(cb_local_spark_frame_locked(frame,"rec-new",NULL,NULL)&&detail_metadata(frame,"00:02",""));
    assert(!memcmp(frame+CB_SPARK_DETAIL_TITLE*66+5,(uint8_t[]){0xfe,0x7f,0xf4,0xff},4));
    assert(!memcmp(frame+CB_SPARK_DETAIL_BODY*66+5,(uint8_t[]){0xfe,0x7f,0xf4,0xff},4));
    memset(frame,0xff,CB_FRAME_BYTES);
    use_fixture_ink=false;
    assert(!cb_local_spark_reminder_frame_locked(frame,3,NULL,407,96,NULL));
    assert(frame[407*66+5]==0xff);
    use_fixture_ink=true;
    assert(!cb_local_spark_reminder_frame_locked(frame,3,NULL,407,95,NULL));
    assert(!cb_local_spark_reminder_frame_locked(frame,3,NULL,697,96,NULL));
    fixture_excerpt[(CB_SPARK_EXCERPT_HEIGHT-1)*CB_SPARK_TITLE_ROW_BYTES]=0x7f;
    assert(cb_local_spark_reminder_frame_locked(frame,3,NULL,407,96,NULL));
    assert(frame[406*66+5]==0xff&&frame[407*66+4]==0xff&&frame[407*66+5]==0xfe);
    assert(frame[446*66+5]==0xff&&frame[447*66+5]==0xfe);
    assert(frame[502*66+5]!=0xff&&frame[503*66+5]==0xff);
    tail_fixture=true;
    cb_displayed=(cb_page_t){0};
    assert(cb_local_spark_list_frame_locked(frame,"rec-tail-two",&cb_displayed));
    const unsigned final_row=CB_SPARK_LIST_FIRST_ROW+3*CB_SPARK_LIST_ROW_HEIGHT;
    assert(!strcmp(cb_displayed.context.frame_id,"rec-tail-two"));
    assert(frame[CB_SPARK_LIST_FIRST_ROW*66+4]==0xff&&frame[final_row*66+4]==0x0f);
    for(unsigned n=0;n<4;n++)
        assert(frame[(CB_SPARK_LIST_FIRST_ROW+n*CB_SPARK_LIST_ROW_HEIGHT+130)*66+5]==0);
    tail_fixture=false;
    xSemaphoreGive(cb_fs_lock);
    check_confirm_during_refresh();
    check_spark_delete();
    puts("PASS Local Spark native contrast, stable cursor, four-row tail, cached detail return, offline cache and upload progress");
    return 0;
}
