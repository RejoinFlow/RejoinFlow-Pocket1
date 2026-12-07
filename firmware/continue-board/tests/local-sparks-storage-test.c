#include <assert.h>
#include <stdio.h>
#include "../main/local_sparks_storage.c"

atomic_bool cb_storage_ready = true;
SemaphoreHandle_t cb_fs_lock;
cb_bundle_t cb_bundle;
static cb_record_t audio[CB_STORAGE_SLOTS];
static cb_record_extra_t extras[CB_STORAGE_SLOTS];
static int blocked_retirement=-1;
static unsigned raw_slot_visits;
static bridge_t disk;
static bool have_file, fail_write;
static size_t disk_bytes;
static const char owner_a[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
static const char owner_b[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
static recent_spark_t disk_recent[2];
static bool have_recent[2];
typedef struct {
    char path[SPARK_RESULT_PATH];
    uint8_t contents[sizeof(disk_result_t)+SPARK_TITLE_BYTES+SPARK_EXCERPT_BYTES];
    size_t bytes;
    unsigned writes;
} result_file_t;
static result_file_t result_files[6];
static result_file_t *result_file(const char *path,bool create){
    result_file_t *unused=NULL;
    for(unsigned i=0;i<sizeof(result_files)/sizeof(*result_files);i++){
        if(!strcmp(result_files[i].path,path))return &result_files[i];
        if(!result_files[i].path[0]&&!unused)unused=&result_files[i];
    }
    if(create&&unused){strcpy(unused->path,path);return unused;}
    return NULL;
}
static bool is_result(const char *path){
    return !strncmp(path,"recordings/spark-result-",24)||!strncmp(path,"recordings/spark-text-",22);
}
static void restart_results(void){
    for(unsigned i=0;i<SPARK_RESULT_LIMIT;i++)free_result_ink(&results[i]);
    memset(results,0,sizeof(results));result_owner[0]=0;
}
static int recent_owner_index(const char *path){
    char expected[96];
    assert(recent_path(expected,owner_a));
    if(!strcmp(path,expected))return 0;
    assert(recent_path(expected,owner_b)&&!strcmp(path,expected));
    return 1;
}

bool cb_storage_peek_slot_locked(int slot,cb_record_t *record){
    raw_slot_visits++;
    if(!audio[slot].id[0])return false;
    *record=audio[slot];return true;
}
bool cb_storage_extra_locked(int slot,cb_record_extra_t *extra){*extra=extras[slot];return true;}
bool cb_storage_retire_locked(int slot,const cb_record_t *record){
    assert(!strcmp(audio[slot].id,record->id));
    if(slot==blocked_retirement)return false;
    audio[slot].id[0]=0;
    return true;
}
bool cb_media_ready(cb_media_t place){return place==CB_MEDIA_INTERNAL;}
int64_t cb_media_size_locked(cb_media_t place,const char *path){
    assert(place==CB_MEDIA_INTERNAL);
    if(is_result(path)){result_file_t *file=result_file(path,false);return file&&file->bytes?(int64_t)file->bytes:-1;}
    assert(!strcmp(path,spark_path));return have_file?(int64_t)disk_bytes:-1;
}
bool cb_media_read_locked(cb_media_t place,const char *path,size_t offset,void *out,size_t bytes){
    assert(place==CB_MEDIA_INTERNAL);
    if(is_result(path)){
        result_file_t *file=result_file(path,false);
        if(!file||offset+bytes>file->bytes)return false;
        memcpy(out,file->contents+offset,bytes);return true;
    }
    assert(!offset);
    if(strcmp(path,spark_path)){
        int i=recent_owner_index(path);
        assert(bytes==sizeof(disk_recent[i]));
        if(!have_recent[i])return false;
        memcpy(out,&disk_recent[i],bytes);return true;
    }
    assert(bytes==disk_bytes);
    if(!have_file)return false;
    memcpy(out,&disk,bytes);return true;
}
bool cb_media_atomic_locked(cb_media_t place,const char *path,const void *data,size_t bytes){
    assert(place==CB_MEDIA_INTERNAL);
    if(fail_write)return false;
    if(is_result(path)){
        result_file_t *file=result_file(path,true);
        assert(file&&bytes<=sizeof(file->contents));memcpy(file->contents,data,bytes);
        file->bytes=bytes;file->writes++;return true;
    }
    assert(bytes<=sizeof(disk));
    if(strcmp(path,spark_path)){
        int i=recent_owner_index(path);
        assert(bytes==sizeof(disk_recent[i]));
        memcpy(&disk_recent[i],data,bytes);have_recent[i]=true;return true;
    }
    memcpy(&disk,data,bytes);disk_bytes=bytes;have_file=true;return true;
}
static uint64_t free_bytes=2u*1024u*1024u;
uint64_t cb_media_free_locked(cb_media_t place){assert(place==CB_MEDIA_INTERNAL);return free_bytes;}
bool cb_media_remove_locked(cb_media_t place,const char *path){
    assert(place==CB_MEDIA_INTERNAL);
    if(!is_result(path)){have_recent[recent_owner_index(path)]=false;return true;}
    result_file_t *file=result_file(path,false);if(file)memset(file,0,sizeof(*file));
    return true;
}
/* Deterministic host stand-in. On device the snapshot uses mbedTLS SHA-256. */
int mbedtls_sha256(const unsigned char *input,size_t size,unsigned char *output,int sha224){
    assert(!sha224);memset(output,0,32);
    for(size_t i=0;i<size;i++)output[i%32]=(uint8_t)(output[i%32]*31+input[i]);
    return 0;
}

/* Control the decoder outcome while exercising the real title bounds and owner match. */
int mbedtls_base64_decode(unsigned char *out,size_t cap,size_t *used,const unsigned char *input,size_t size){
    if((cap!=1792&&cap!=3136)||size!=4*((cap+2)/3)||input[0]!='A'||input[size-1]!='=')return -1;
    memset(out,input[1]=='B'?0x5a:0,cap);
    *used=cap;
    return 0;
}

static void record(int slot,const char *id,const char *owner,const char *frame){
    cb_record_t *r=&audio[slot];
    strcpy(r->id,id);strcpy(r->owner,owner);strcpy(r->context.kind,"inspiration");strcpy(r->context.frame_id,frame);
    strcpy(r->created_at,"2026-11-20T06:40:00Z");r->context.time_known=true;r->duration_ms=3000;
}
static void restart_bridge(void){free(bridge);bridge=NULL;bridge_loaded=false;}
static void check_recent(void){
    uint32_t duration=0;
    assert(!cb_local_spark_recent_locked(owner_a,&duration));
    record(5,"newer-not-first-slot",owner_a,"");
    audio[5].duration_ms=3168;audio[5].context.time_known=false;
    assert(cb_local_spark_remember(&audio[0],&extras[0]));
    assert(cb_local_spark_remember(&audio[5],&extras[5]));
    assert(!cb_local_spark_remember(&audio[2],&extras[2]));
    assert(!cb_local_spark_remember(&audio[CB_FLASH_FILE_BASE+1],&extras[CB_FLASH_FILE_BASE+1]));
    assert(!cb_local_spark_remember(&audio[CB_FLASH_FILE_BASE+2],&extras[CB_FLASH_FILE_BASE+2]));
    assert(cb_local_spark_recent_locked(owner_a,&duration)&&duration==3168);
    assert(!cb_local_spark_recent_locked(owner_b,&duration));
    assert(cb_local_spark_remember(&audio[1],&extras[1]));
    memset(&audio[5],0,sizeof(audio[5])); /* Upload can retire the slot. */
    recent_duration=0; /* Restart with only separately committed state. */
    assert(!strcmp(disk_recent[0].id,"newer-not-first-slot"));
    assert(cb_local_spark_recent_locked(owner_a,&duration)&&duration==3168);
    assert(cb_local_spark_recent_locked(owner_b,&duration)&&duration==3000);
    audio[0].duration_ms=4200;fail_write=true;
    assert(!cb_local_spark_remember(&audio[0],&extras[0]));
    assert(cb_local_spark_recent_locked(owner_a,&duration)&&duration==4200);
    fail_write=false;recent_duration=0;
    assert(cb_local_spark_recent_locked(owner_a,&duration)&&duration==3168);
    disk_recent[0].digest[0]^=1;
    assert(!cb_local_spark_recent_locked(owner_a,&duration));
}
static cJSON *manifest(const char *recording,const char *message,const char *state,bool visible){
    cJSON *root=cJSON_CreateObject(),*pages=cJSON_AddArrayToObject(root,"pages"),*page=cJSON_CreateObject();
    cJSON_AddItemToArray(pages,page);
    cJSON *results=cJSON_AddArrayToObject(page,"recordingResults"),*result=cJSON_CreateObject();
    cJSON_AddItemToArray(results,result);
    cJSON_AddStringToObject(result,"recordingId",recording);cJSON_AddStringToObject(result,"messageId",message);
    cJSON_AddStringToObject(result,"state",state);cJSON_AddNumberToObject(result,"resultVersion",2);
    cJSON_AddBoolToObject(result,"visible",visible);
    return root;
}
static bool screen_result(const char *owner,const char *recording,const char *message,const char *state,
                          double version,bool silent){
    cJSON *reply=cJSON_CreateObject();
    cJSON_AddStringToObject(reply,"recordingId",recording);
    cJSON_AddStringToObject(reply,"messageId",message);
    cJSON_AddStringToObject(reply,"state",state);
    if(version>=0)cJSON_AddNumberToObject(reply,"resultVersion",version);
    if(silent)cJSON_AddBoolToObject(reply,"noSpeech",true);
    if(!strcmp(state,"excluded")){
        cJSON_AddStringToObject(reply,"syncStage","audio_received");
        cJSON_AddArrayToObject(reply,"frames");
    }
    bool changed=cb_local_spark_result_apply_locked(owner,"spark-one",reply,1000,true);
    cJSON_Delete(reply);
    return changed;
}

static void check_preview_before_audio_receipt(void){
    const char *id="pending-text";
    const int slot=CB_STORAGE_SLOTS-1;
    memset(&audio[slot],0,sizeof(audio[slot]));
    memset(&extras[slot],0,sizeof(extras[slot]));
    record(slot,id,owner_a,"");
    cJSON *reply=cJSON_Parse("{\"recordingId\":\"pending-text\",\"messageId\":\"remote-message\",\"state\":\"running\",\"resultVersion\":8}");
    cJSON *excerpt=cJSON_AddObjectToObject(reply,"sparkExcerpt");
    char encoded[4185];
    memset(encoded,'A',sizeof(encoded)-3);
    strcpy(encoded+sizeof(encoded)-3,"==");
    encoded[1]='B';
    cJSON_AddStringToObject(excerpt,"ink",encoded);
    assert(!cb_local_spark_probe_locked(owner_b,id,1000));
    assert(cb_local_spark_probe_locked(owner_a,id,1000));
    assert(!cb_local_spark_result_apply_locked(owner_b,id,reply,1000,true));
    assert(cb_local_spark_result_apply_locked(owner_a,id,reply,1000,true));
    assert(!cb_local_spark_result_apply_locked(owner_a,id,reply,1001,true));
    assert(!strcmp(audio[slot].id,id)); /* Only an audio receipt can retire this slot. */
    cb_local_spark_t row;
    assert(cb_local_spark_find_locked(owner_a,id,false,&row)&&!row.message_id[0]);
    restart_results();
    uint8_t *frame=malloc(CB_FRAME_BYTES);assert(frame);memset(frame,0xff,CB_FRAME_BYTES);
    assert(cb_local_spark_preview_frame_locked(frame,172,owner_a,id)&&frame[172*66+5]==0x5a);
    assert(!cb_local_spark_preview_frame_locked(frame,172,owner_b,id));
    char path[40];excerpt_path(path,id);
    result_file_t *file=result_file(path,false);assert(file&&file->writes==1);
    disk_excerpt_t corrupt;
    memcpy(&corrupt,file->contents,sizeof(corrupt));corrupt.ink[0]^=1;
    memcpy(file->contents,&corrupt,sizeof(corrupt));
    assert(!cb_local_spark_preview_frame_locked(frame,172,owner_a,id));
    free(frame);
    cJSON_Delete(reply);
}

static void check_pending_delete(void){
    cb_local_spark_t row;
    uint32_t duration;
    const int root=9, part=CB_FLASH_FILE_BASE+3, other=CB_FLASH_FILE_BASE+4;
    record(root,"delete-me",owner_a,"");
    record(part,"linked-segment",owner_a,"");
    record(other,"other-owner-segment",owner_b,"");
    strcpy(extras[root].session_id,"exact-turn");
    strcpy(extras[part].session_id,"exact-turn");
    strcpy(extras[other].session_id,"exact-turn");
    extras[part].segment_index=extras[other].segment_index=1;
    assert(cb_local_spark_remember(&audio[root],&extras[root]));
    assert(!cb_local_spark_delete_pending_locked(owner_b,"delete-me"));
    assert(!cb_local_spark_delete_pending_locked(owner_a,"spark-one")); /* Receipt exists. */
    blocked_retirement=part;
    assert(!cb_local_spark_delete_pending_locked(owner_a,"delete-me"));
    assert(cb_local_spark_find_locked(owner_a,"delete-me",true,&row));
    assert(cb_local_spark_recent_locked(owner_a,&duration));
    blocked_retirement=-1;
    assert(cb_local_spark_delete_pending_locked(owner_a,"delete-me"));
    assert(!cb_local_spark_find_locked(owner_a,"delete-me",true,&row));
    assert(!cb_local_spark_recent_locked(owner_a,&duration));
    assert(!audio[root].id[0]&&!audio[part].id[0]&&audio[other].id[0]);
    assert(!cb_local_spark_delete_pending_locked(owner_a,"delete-me"));
}

static void check_full_history(void){
    restart_results();
    restart_bridge();
    have_file=false;
    memset(audio,0,sizeof(audio));
    cb_bundle=(cb_bundle_t){.count=2,.revision="full-cache"};
    cb_bundle.pages[0]=(cb_page_t){.page=CB_INSPIRATION,.detail=0,.thread_id="thread-recent"};
    cb_bundle.pages[1]=(cb_page_t){.page=CB_INSPIRATION,.detail=-1,.thread_id="thread-recent"};

    cb_record_t record={.context={.kind="inspiration"}};
    cb_record_extra_t extra={0};
    cJSON *receipt=cJSON_Parse("{\"threadId\":\"thread-recent\",\"messageId\":\"message-recent\"}");
    assert(receipt);
    for(unsigned i=0;i<=SPARK_BRIDGE_LIMIT;i++){
        snprintf(record.id,sizeof(record.id),"bounded-%u",i);
        assert(cb_local_spark_before_ack_locked(&record,&extra,owner_a,receipt));
    }
    cJSON_Delete(receipt);
    cb_local_spark_t row;
    assert(cb_local_spark_count_locked(owner_a,true)==SPARK_BRIDGE_LIMIT);
    assert(!cb_local_spark_find_locked(owner_a,"bounded-0",true,&row));
    assert(cb_local_spark_nth_locked(owner_a,0,true,&row)&&!strcmp(row.recording_id,record.id));

    cJSON *root=manifest(record.id,"message-recent","done",true);
    assert(cb_local_spark_reconcile_locked(owner_a,root,&cb_bundle,record.id)==0);
    cJSON_Delete(root);
    assert(cb_local_spark_count_locked(owner_a,true)==SPARK_BRIDGE_LIMIT);
    assert(cb_local_spark_count_locked(owner_a,false)==SPARK_BRIDGE_LIMIT-1);
    assert(cb_local_spark_nth_locked(owner_a,0,true,&row)&&!strcmp(row.recording_id,record.id)&&!row.awaiting_text);
    assert(cb_local_spark_step_locked(owner_a,record.id,1,true,&row));
    assert(!cb_local_spark_find_locked(owner_b,record.id,true,&row));
}

static void check_list_window(void){
    cb_local_spark_t rows[CB_LOCAL_SPARK_LIST_ROWS];
    unsigned start,rank;
    assert(!cb_local_spark_list_window_locked(owner_a,"",rows,&start,&rank));
    for(unsigned i=0;i<6;i++){
        char id[16];
        snprintf(id,sizeof(id),"window-%u",i);
        record((int)i,id,owner_a,"");
    }
    record(7,"other-owner",owner_b,"");
    raw_slot_visits=0;
    assert(cb_local_spark_list_window_locked(owner_a,"window-5",rows,&start,&rank)==6);
    assert(start==2&&rank==5&&!strcmp(rows[0].recording_id,"window-2")&&
           !strcmp(rows[3].recording_id,"window-5"));
    assert(raw_slot_visits==CB_STORAGE_SLOTS+6);
    assert(cb_local_spark_list_window_locked(owner_a,"other-owner",rows,&start,&rank)==6);
    assert(start==0&&rank==0&&!strcmp(rows[0].recording_id,"window-0"));
    memset(audio,0,sizeof(audio));
    puts("PASS four-row Sparks window uses at most two index traversals and preserves tail selection");
}

int main(void){
    check_list_window();
    record(0,"spark-one",owner_a,"");record(1,"another-owner",owner_b,"");
    record(2,"voice-question",owner_a,"action-ai");record(CB_FLASH_FILE_BASE,"spark-two","","");
    record(CB_FLASH_FILE_BASE+1,"reading",owner_a,"");strcpy(extras[CB_FLASH_FILE_BASE+1].book_id,"book");
    record(CB_FLASH_FILE_BASE+2,"later-segment",owner_a,"");extras[CB_FLASH_FILE_BASE+2].segment_index=1;
    check_recent();
    cb_local_spark_t row;
    const uint8_t *reminder_title,*reminder_excerpt;
    assert(!cb_local_spark_reminder_ink_locked(owner_a,0,NULL,&reminder_title,&reminder_excerpt,NULL));
    assert(cb_local_spark_count_locked(owner_a,false)==2);
    assert(cb_local_spark_count_locked(owner_b,false)==2); /* includes the unbound local capture */
    assert(cb_local_spark_nth_locked(owner_a,0,false,&row)&&!strcmp(row.recording_id,"spark-one")&&!row.awaiting_text);
    assert(cb_local_spark_step_locked(owner_a,"spark-one",1,false,&row)&&!strcmp(row.recording_id,"spark-two"));
    assert(cb_local_spark_step_locked(owner_a,"spark-two",-1,false,&row)&&!strcmp(row.recording_id,"spark-one"));
    assert(!cb_local_spark_step_locked(owner_a,"spark-one",-1,false,&row));

    cJSON *receipt=cJSON_Parse("{\"threadId\":\"spark-thread\",\"messageId\":\"spark-message\"}");
    fail_write=true;
    assert(!cb_local_spark_before_ack_locked(&audio[0],&extras[0],owner_a,receipt));
    assert(cb_local_spark_find_locked(owner_a,"spark-one",false,&row)&&!row.awaiting_text);
    fail_write=false;
    assert(cb_local_spark_before_ack_locked(&audio[0],&extras[0],owner_a,receipt));
    assert(cb_local_spark_before_ack_locked(&audio[0],&extras[0],owner_a,receipt));
    assert(cb_local_spark_count_locked(owner_a,false)==2); /* crash between bridge and ACK: no duplicate */
    memset(&audio[0],0,sizeof(audio[0]));
    restart_bridge();
    assert(cb_local_spark_find_locked(owner_a,"spark-one",false,&row)&&row.awaiting_text);
    assert(!cb_local_spark_find_locked(owner_b,"spark-one",false,&row));
    assert(cb_local_spark_pending_thread_locked(owner_a,"spark-thread"));
    assert(!cb_local_spark_pending_thread_locked(owner_b,"spark-thread"));

    assert(cb_local_spark_result_locked(owner_a,&row)==CB_SPARK_UNVERIFIED);
    cb_local_spark_t speculative=row;speculative.awaiting_text=false;
    assert(cb_local_spark_result_locked(owner_a,&speculative)==CB_SPARK_UNVERIFIED);
    assert(!cb_local_spark_probe_locked(owner_b,"spark-one",1000));
    assert(cb_local_spark_probe_locked(owner_a,"spark-two",1000)); /* TF entry can recover text before its ACK. */
    assert(cb_local_spark_result_pending_locked(owner_a,"spark-one"));
    assert(!cb_local_spark_result_pending_locked(owner_b,"spark-one"));
    assert(cb_local_spark_probe_locked(owner_a,"spark-one",1000));
    assert(!cb_local_spark_probe_locked(owner_a,"spark-one",2000));
    cb_local_spark_probe_deferred_locked(owner_b,"spark-one",1000);
    assert(!cb_local_spark_probe_locked(owner_a,"spark-one",5000));
    cb_local_spark_probe_deferred_locked(owner_a,"spark-one",2100);
    assert(!cb_local_spark_probe_locked(owner_a,"spark-one",6099));
    assert(cb_local_spark_probe_locked(owner_a,"spark-one",6100));
    assert(!screen_result(owner_b,"spark-one","spark-message","ready",5,false));
    assert(!screen_result(owner_a,"spark-two","spark-message","ready",5,false));
    assert(!screen_result(owner_a,"spark-one","wrong-message","ready",5,false));
    assert(!screen_result(owner_a,"spark-one","spark-message","ready",5.5,false));
    assert(!screen_result(owner_a,"spark-one","spark-message","ready",-1,false));
    assert(screen_result(owner_a,"spark-one","spark-message","queued",0,false));
    assert(screen_result(owner_a,"spark-one","spark-message","running",3,false));
    assert(screen_result(owner_a,"spark-one","spark-message","failed",4,false));
    assert(screen_result(owner_a,"spark-one","spark-message","queued",4,false));
    assert(screen_result(owner_a,"spark-one","spark-message","ready",6,true));
    assert(!screen_result(owner_a,"spark-one","spark-message","running",5,false));
    assert(cb_local_spark_result_locked(owner_a,&row)==CB_SPARK_SILENT);
    assert(cb_local_spark_result_locked(owner_b,&row)==CB_SPARK_UNVERIFIED);
    assert(screen_result(owner_a,"spark-one","spark-message","ready",7,false));
    assert(cb_local_spark_result_locked(owner_a,&row)==CB_SPARK_READY);
    cJSON *no_ink=cJSON_Parse("{\"recordingId\":\"spark-one\",\"messageId\":\"spark-message\",\"resultVersion\":7,\"state\":\"ready\"}");
    assert(cb_local_spark_result_pending_locked(owner_a,"spark-one"));
    assert(!cb_local_spark_probe_locked(owner_a,"spark-one",15999));
    assert(cb_local_spark_probe_locked(owner_a,"spark-one",16000));
    assert(!cb_local_spark_result_apply_locked(owner_a,"spark-one",no_ink,16000,true));
    assert(cb_local_spark_probe_locked(owner_a,"spark-one",31000));
    assert(!cb_local_spark_result_apply_locked(owner_a,"spark-one",no_ink,31000,true));
    assert(!cb_local_spark_result_pending_locked(owner_a,"spark-one"));
    assert(!cb_local_spark_probe_locked(owner_a,"spark-one",46000));
    assert(!cb_local_spark_result_apply_locked(owner_a,"spark-one",no_ink,46000,false));
    assert(!cb_local_spark_probe_locked(owner_a,"spark-one",61000));
    cJSON_Delete(no_ink);
    cJSON *titled=cJSON_Parse("{\"recordingId\":\"spark-one\",\"messageId\":\"spark-message\",\"resultVersion\":7,\"state\":\"ready\",\"sparkTitle\":{\"text\":\"Verified title\"}}");
    cJSON *title=cJSON_GetObjectItemCaseSensitive(titled,"sparkTitle");
    char encoded_ink[2393];
    memset(encoded_ink,'A',sizeof(encoded_ink)-3);
    strcpy(encoded_ink+sizeof(encoded_ink)-3,"==");
    cJSON_AddStringToObject(title,"ink",encoded_ink);
    cJSON *excerpt=cJSON_AddObjectToObject(titled,"sparkExcerpt");
    char encoded_excerpt[4185];
    memset(encoded_excerpt,'A',sizeof(encoded_excerpt)-3);
    strcpy(encoded_excerpt+sizeof(encoded_excerpt)-3,"==");
    cJSON_AddStringToObject(excerpt,"ink",encoded_excerpt);
    char preview_path[SPARK_RESULT_PATH];assert(result_path(preview_path,owner_a,"spark-one"));
    result_file_t *preview=result_file(preview_path,false);
    assert(preview);memset(preview,0,sizeof(*preview));restart_results();
    free_bytes=SPARK_LOCAL_RESERVE;
    assert(cb_local_spark_result_apply_locked(owner_a,"spark-one",titled,1000,true));
    preview=result_file(preview_path,false);
    assert(preview&&preview->bytes==sizeof(disk_result_t)&&preview->writes==1);
    assert(!cb_local_spark_result_apply_locked(owner_a,"spark-one",titled,2000,true)&&preview->writes==1);
    restart_results();
    assert(cb_local_spark_result_locked(owner_a,&row)==CB_SPARK_READY);
    assert(!cb_local_spark_title_locked(owner_a,&row)&&cb_local_spark_result_pending_locked(owner_a,"spark-one"));
    free_bytes=2u*1024u*1024u;
    assert(cb_local_spark_result_apply_locked(owner_a,"spark-one",titled,1000,true));
    assert(preview&&preview->bytes==sizeof(disk_result_t)+SPARK_TITLE_BYTES+SPARK_EXCERPT_BYTES);
    unsigned writes=preview->writes;
    cJSON_AddBoolToObject(titled,"sparkTitlePending",true);
    assert(!cb_local_spark_result_apply_locked(owner_a,"spark-one",titled,2000,true));
    assert(preview->writes==writes); /* Identical poll does not write flash. */
    assert(!cb_local_spark_probe_locked(owner_a,"spark-one",3999));
    assert(cb_local_spark_probe_locked(owner_a,"spark-one",4000));
    cJSON_DeleteItemFromObjectCaseSensitive(titled,"sparkTitlePending");
    assert(!cb_local_spark_result_apply_locked(owner_a,"spark-one",titled,4100,true));
    assert(!cb_local_spark_probe_locked(owner_a,"spark-one",6100));
    restart_results();restart_bridge();
    assert(cb_local_spark_title_locked(owner_a,&row)&&cb_local_spark_excerpt_locked(owner_a,&row));
    assert(!screen_result(owner_a,"spark-one","spark-message","ready",7,false)); /* Omitted art is not deletion. */
    assert(!screen_result(owner_a,"spark-one","spark-message","queued",8,false)); /* Retry preserves last good. */
    assert(cb_local_spark_result_locked(owner_a,&row)==CB_SPARK_READY);
    assert(preview->writes==writes);
    assert(cb_local_spark_title_locked(owner_a,&row));
    assert(!cb_local_spark_title_locked(owner_b,&row));
    assert(cb_local_spark_excerpt_locked(owner_a,&row));
    assert(!cb_local_spark_excerpt_locked(owner_b,&row));
    assert(cb_local_spark_result_terminal_locked(owner_a,"spark-one"));
    assert(!cb_local_spark_result_pending_locked(owner_a,"spark-one"));
    fail_write=true;
    assert(screen_result(owner_a,"spark-one","spark-message","ready",8,true)); /* Atomic write fails. */
    fail_write=false;
    restart_results();restart_bridge();
    assert(cb_local_spark_title_locked(owner_a,&row)&&cb_local_spark_excerpt_locked(owner_a,&row));
    assert(screen_result(owner_a,"spark-one","spark-message","excluded",7,false));
    assert(!cb_local_spark_title_locked(owner_a,&row));
    restart_results();restart_bridge();
    assert(!cb_local_spark_find_locked(owner_a,"spark-one",true,&row));
    assert(cb_local_spark_pending_thread_locked(owner_a,"spark-thread"));
    assert(cb_local_spark_probe_locked(owner_a,"spark-one",2000));
    assert(!screen_result(owner_a,"spark-one","spark-message","ready",7,false)); /* No rendered proof. */
    assert(!screen_result(owner_a,"spark-one","spark-message","running",8,false));
    assert(!cb_local_spark_find_locked(owner_a,"spark-one",true,&row));
    assert(cb_local_spark_result_apply_locked(owner_a,"spark-one",titled,2000,true));
    assert(!cb_local_spark_probe_locked(owner_a,"spark-one",16000));
    assert(cb_local_spark_find_locked(owner_a,"spark-one",false,&row)&&row.awaiting_text);

    cb_bundle_t bundle={.count=2};bundle.pages[0].page=CB_INSPIRATION;bundle.pages[0].detail=0;
    strcpy(bundle.pages[0].thread_id,"spark-thread");
    strcpy(bundle.revision,"matching");
    bundle.pages[1]=bundle.pages[0];bundle.pages[1].detail=-1;
    cJSON *root=manifest("spark-one","wrong-message","done",true);
    assert(cb_local_spark_reconcile_locked(owner_a,root,&bundle,"spark-one")==-1);cJSON_Delete(root);
    root=manifest("spark-one","spark-message","done",false);
    assert(cb_local_spark_reconcile_locked(owner_a,root,&bundle,"spark-one")==-1);cJSON_Delete(root);
    root=manifest("spark-one","spark-message","done",true);
    assert(cb_local_spark_reconcile_locked(owner_b,root,&bundle,"spark-one")==-1);
    assert(cb_local_spark_reconcile_locked(owner_a,root,&bundle,"spark-one")==0);
    cJSON_Delete(root);cJSON_Delete(receipt);
    restart_bridge();
    assert(!cb_local_spark_find_locked(owner_a,"spark-one",false,&row));
    assert(cb_local_spark_count_locked(owner_a,false)==1);
    assert(cb_local_spark_count_locked(owner_a,true)==2);
    assert(cb_local_spark_nth_locked(owner_a,0,true,&row)&&!strcmp(row.recording_id,"spark-two"));
    assert(cb_local_spark_nth_locked(owner_a,1,true,&row)&&!strcmp(row.recording_id,"spark-one"));
    assert(!row.awaiting_text&&!strcmp(row.message_id,"spark-message")&&
           !strcmp(row.created_at,"2026-11-20T06:40:00Z")&&row.duration_ms==4200);
    /* A format-1 manifest-resolved row can predate its per-result file. */
    char saved_path[SPARK_RESULT_PATH];strcpy(saved_path,preview->path);preview->path[0]=0;
    restart_results();
    assert(cb_local_spark_result_locked(owner_a,&row)==CB_SPARK_READY);
    assert(cb_local_spark_result_pending_locked(owner_a,"spark-one"));
    assert(!screen_result(owner_a,"spark-one","spark-message","queued",8,false));
    assert(!cb_local_spark_title_locked(owner_a,&row)&&!cb_local_spark_excerpt_locked(owner_a,&row));
    strcpy(preview->path,saved_path);restart_results();
    assert(!cb_local_spark_find_locked(owner_b,"spark-one",true,&row));
    char unpaired[65]={0};
    assert(!cb_local_spark_find_locked(unpaired,"spark-one",true,&row));
    assert(cb_local_spark_step_locked(owner_a,"spark-two",1,true,&row)&&
           !strcmp(row.recording_id,"spark-one"));
    assert(!cb_local_spark_step_locked(owner_a,"spark-two",1,false,&row));
    const bridge_t *reopened=load_bridge();
    int index=bridge_index(reopened,owner_a,"spark-one");
    assert(index>=0&&reopened->entry[index].resolved);
    assert(!cb_local_spark_pending_thread_locked(owner_a,"spark-thread"));
    assert(!strcmp(reopened->entry[index].view.thread_id,"spark-thread")&&
           !strcmp(reopened->entry[index].view.message_id,"spark-message"));
    assert(bridge_index(reopened,owner_b,"spark-one")<0);
    restart_results();restart_bridge();
    assert(cb_local_spark_find_locked(owner_a,"spark-one",true,&row));
    assert(cb_local_spark_title_locked(owner_a,&row)&&cb_local_spark_excerpt_locked(owner_a,&row));
    cb_bundle.count=1;cb_bundle.pages[0].page=CB_INSPIRATION;cb_bundle.pages[0].detail=-1;
    strcpy(cb_bundle.pages[0].thread_id,"unrelated-cloud-spark");
    assert(cb_local_spark_rank_locked(owner_a,"spark-one",true,&(unsigned){0}));
    strcpy(cb_bundle.pages[0].thread_id,"spark-thread"); /* A list row without body is insufficient. */
    assert(cb_local_spark_rank_locked(owner_a,"spark-one",true,&(unsigned){0}));
    cb_bundle=bundle;
    root=manifest("spark-one","another-message","done",true);
    assert(cb_local_spark_reconcile_locked(owner_a,root,&cb_bundle,"spark-one")==-1);
    assert(cb_local_spark_cached_detail_locked(owner_a,"spark-one")==-1);
    cJSON_Delete(root);
    assert(cb_local_spark_rank_locked(owner_a,"spark-one",true,&(unsigned){0}));
    root=manifest("spark-one","spark-message","done",true);
    assert(cb_local_spark_reconcile_locked(owner_a,root,&cb_bundle,"spark-one")==0);
    assert(cb_local_spark_cached_detail_locked(owner_a,"spark-one")==0);
    assert(cb_local_spark_cached_detail_locked(owner_b,"spark-one")==-1);
    assert(cb_local_spark_cached_detail_locked(owner_a,"spark-two")==-1);
    strcpy(cb_bundle.revision,"replaced");
    assert(cb_local_spark_cached_detail_locked(owner_a,"spark-one")==-1);
    cb_bundle=bundle;
    unsigned reconciled_rank=0;
    assert(cb_local_spark_rank_locked(owner_a,"spark-one",true,&reconciled_rank)&&reconciled_rank==1);
    assert(cb_local_spark_reminder_ink_locked(owner_a,0,NULL,&reminder_title,&reminder_excerpt,NULL));
    assert(!reminder_title[0]&&!reminder_excerpt[0]); /* The installed cloud entry still qualifies. */
    assert(!cb_local_spark_reminder_ink_locked(owner_b,0,NULL,&reminder_title,&reminder_excerpt,NULL));
    assert(!cb_local_spark_reminder_ink_locked(unpaired,0,NULL,&reminder_title,&reminder_excerpt,NULL));

    receipt=cJSON_Parse("{\"threadId\":\"second-thread\",\"messageId\":\"second-message\"}");
    assert(cb_local_spark_before_ack_locked(&audio[CB_FLASH_FILE_BASE],&extras[CB_FLASH_FILE_BASE],owner_a,receipt));
    assert(cb_local_spark_cached_detail_locked(owner_a,"spark-one")==0);
    assert(cb_local_spark_cached_detail_locked(owner_a,"spark-two")==-1);
    cJSON_Delete(receipt);
    cJSON_ReplaceItemInObjectCaseSensitive(titled,"recordingId",cJSON_CreateString("spark-two"));
    cJSON_ReplaceItemInObjectCaseSensitive(titled,"messageId",cJSON_CreateString("second-message"));
    encoded_ink[1]='B';
    encoded_excerpt[1]='B';
    cJSON_ReplaceItemInObjectCaseSensitive(title,"ink",cJSON_CreateString(encoded_ink));
    cJSON_ReplaceItemInObjectCaseSensitive(excerpt,"ink",cJSON_CreateString(encoded_excerpt));
    assert(cb_local_spark_result_apply_locked(owner_a,"spark-two",titled,1000,true));
    cJSON_Delete(titled);
    assert(cb_local_spark_reminder_ink_locked(owner_a,0,NULL,&reminder_title,&reminder_excerpt,NULL));
    assert(reminder_title[0]==0x5a&&reminder_excerpt[0]==0x5a);
    assert(cb_local_spark_reminder_ink_locked(owner_a,1,NULL,&reminder_title,&reminder_excerpt,NULL));
    assert(!reminder_title[0]&&!reminder_excerpt[0]);
    assert(cb_local_spark_reminder_ink_locked(owner_a,2,NULL,&reminder_title,&reminder_excerpt,NULL));
    assert(reminder_title[0]==0x5a&&reminder_excerpt[0]==0x5a);
    char reminder_id[CB_ID];
    assert(cb_local_spark_reminder_ink_locked(owner_a,0,"spark-two",&reminder_title,&reminder_excerpt,reminder_id));
    assert(!strcmp(reminder_id,"spark-one"));
    assert(cb_local_spark_reminder_ink_locked(owner_a,0,"spark-one",&reminder_title,&reminder_excerpt,reminder_id));
    assert(!strcmp(reminder_id,"spark-two"));

    char audited[CB_ID];
    assert(cb_local_spark_probe_cached_locked(owner_a,"spark-thread",2000,audited)&&!strcmp(audited,"spark-one"));
    assert(!cb_local_spark_probe_cached_locked(owner_a,"spark-thread",3000,audited));
    cb_local_spark_recheck_link_locked(1);
    assert(cb_local_spark_probe_cached_locked(owner_a,"spark-thread",3000,audited));
    cb_local_spark_recheck_link_locked(1);
    assert(!cb_local_spark_probe_cached_locked(owner_a,"spark-thread",4000,audited));

    strcpy(cb_bundle.revision,"unrelated-reconnect");
    assert(cb_local_spark_rank_locked(owner_a,"spark-one",true,&(unsigned){0}));
    assert(cb_local_spark_find_locked(owner_a,"spark-one",true,&row));
    assert(screen_result(owner_a,"spark-one","spark-message","excluded",8,false));
    cb_local_spark_recheck_link_locked(2);
    assert(!cb_local_spark_probe_cached_locked(owner_a,NULL,4000,audited)); /* Hidden and no exact installed proof. */
    cb_bundle=bundle;
    assert(cb_local_spark_reconcile_locked(owner_a,root,&cb_bundle,"spark-one")==-1);
    assert(cb_local_spark_cached_detail_locked(owner_a,"spark-one")==-1);
    assert(cb_local_spark_probe_cached_locked(owner_a,NULL,4000,audited)&&!strcmp(audited,"spark-one"));
    assert(!cb_local_spark_find_locked(owner_a,"spark-one",true,&row)); /* Matching bundle only permits a recheck. */
    cJSON_Delete(root);
    restart_results();restart_bridge();
    assert(!cb_local_spark_find_locked(owner_a,"spark-one",true,&row));
    assert(cb_local_spark_reminder_ink_locked(owner_a,1,NULL,&reminder_title,&reminder_excerpt,NULL));
    assert(reminder_title[0]==0x5a&&reminder_excerpt[0]==0x5a); /* Excluded row stays out after reboot. */
    check_pending_delete();
    check_full_history();
    check_preview_before_audio_receipt();
    restart_bridge();restart_results();
    puts("Local Sparks: exact identity, durable previews, exclusion, retry, and bounded history passed");
    return 0;
}
