#pragma once
#include "app.h"
#include <string.h>

#define CB_CLOUD_BINARY_UPLOAD_PROTOCOL "binary-offset-v1"

static inline bool cb_cloud_binary_upload_supported(const cJSON *reply){
    const char *protocol=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"rawUploadProtocol"));
    return protocol&&!strcmp(protocol,CB_CLOUD_BINARY_UPLOAD_PROTOCOL);
}

static inline bool cb_cloud_binary_offset_conflict(bool binary,int status,const cJSON *reply){
    if(!binary||status!=409)return false;
    const char *reason=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"detail"));
    return reason&&!strcmp(reason,"upload_offset_mismatch");
}

/* The cloud accepts sequence 0..300. A full 60-second take fits in 235
 * 8 KiB chunks, and firmware can resume older 32,000-byte chunks by offset. */
enum { CB_CLOUD_AUDIO_CHUNK_BYTES=8192, CB_CLOUD_AUDIO_SMALL_CHUNK_BYTES=4096,
       CB_CLOUD_AUDIO_COMPACT_CHUNK_BYTES=768, CB_CLOUD_AUDIO_MAX_CHUNKS=301 };
typedef struct {unsigned chunks,bytes;} cb_cloud_audio_cursor_t;

/* Last prefix acknowledged by the receiver for this storage slot. Presence of
 * the original ID distinguishes a checked 0% from a take not yet queried. */
typedef struct {char id[CB_ID];unsigned percent;} cb_audio_upload_indicator_t;

static inline bool cb_audio_upload_indicator_update(cb_audio_upload_indicator_t *entry,
        const char *id,unsigned confirmed,unsigned total){
    if(!id||!*id||!total||confirmed>total||total>CB_PCM_BYTES)return false;
    unsigned percent=confirmed*100u/total;
    if(entry->percent==percent&&!strcmp(entry->id,id))return false;
    strcpy(entry->id,id);
    entry->percent=percent;
    return true;
}

static inline size_t cb_cloud_audio_chunk_size(unsigned total,unsigned offset){
    const unsigned remaining=offset<total?total-offset:0;
    return remaining<CB_CLOUD_AUDIO_CHUNK_BYTES?remaining:CB_CLOUD_AUDIO_CHUNK_BYTES;
}

typedef enum {
    CB_AUDIO_SIZE_NORMAL, CB_AUDIO_SIZE_SMALL, CB_AUDIO_SIZE_COMPACT
} cb_cloud_audio_size_mode_t;
typedef struct {
    bool finish_replayed,check_stall,unchanged_once,binary_upload;
    cb_cloud_audio_size_mode_t size_mode;
    unsigned header_link,timed_out_bytes;
    bool slow_headers;
} cb_cloud_audio_retry_t;

/* A full PUT whose header deadline expired might have committed. Teach only
 * this recording, on the same associated link, after an exact begin cursor. */
static inline void cb_cloud_audio_header_begin(cb_cloud_audio_retry_t *retry,unsigned link,
        cb_cloud_audio_cursor_t before,cb_cloud_audio_cursor_t confirmed){
    if(retry->timed_out_bytes||retry->header_link!=link){
        retry->slow_headers=retry->header_link==link&&retry->timed_out_bytes&&
            confirmed.chunks==before.chunks+1&&confirmed.bytes==before.bytes+retry->timed_out_bytes;
        retry->timed_out_bytes=0;
    }
}
static inline void cb_cloud_audio_header_result(cb_cloud_audio_retry_t *retry,unsigned link,
        unsigned bytes,bool expired,bool late_ack){
    retry->header_link=link;
    retry->timed_out_bytes=expired?bytes:0;
    retry->slow_headers=late_ack;
}

/* An ambiguous PUT goes directly to begin. A finish is still safe to replay
   once before querying begin for a committed original receipt. */
static inline bool cb_cloud_audio_allow_replay(cb_cloud_audio_retry_t *retry,bool chunk,bool yielded){
    if(chunk){
        retry->check_stall=!yielded;
        return false;
    }
    retry->finish_replayed=!retry->finish_replayed;
    return retry->finish_replayed;
}

/* Return true to give the next recording a turn after two independently
   verified stalls at the same cursor. The first gets one same-size retry. */
static inline bool cb_cloud_audio_retry_confirm_begin(cb_cloud_audio_retry_t *retry,
        cb_cloud_audio_cursor_t before,cb_cloud_audio_cursor_t confirmed){
    bool unchanged=before.chunks==confirmed.chunks&&before.bytes==confirmed.bytes;
    bool repeated=unchanged&&retry->check_stall&&retry->unchanged_once;
    if(!unchanged)retry->unchanged_once=false;
    else if(retry->check_stall)retry->unchanged_once=!repeated;
    if(repeated&&retry->size_mode<CB_AUDIO_SIZE_COMPACT)retry->size_mode++;
    retry->check_stall=false;
    retry->finish_replayed=false;
    return repeated;
}

/* The selected length depends only on the confirmed cursor and this recording's
   mode. A replay cannot change it until begin has confirmed the earlier prefix. */
static inline size_t cb_cloud_audio_request_size(unsigned total,cb_cloud_audio_cursor_t cursor,
                                                 cb_cloud_audio_size_mode_t mode){
    if(mode==CB_AUDIO_SIZE_NORMAL)return cb_cloud_audio_chunk_size(total,cursor.bytes);
    if(cursor.bytes>=total||cursor.chunks>=CB_CLOUD_AUDIO_MAX_CHUNKS)return 0;
    const unsigned remaining=total-cursor.bytes,available=CB_CLOUD_AUDIO_MAX_CHUNKS-cursor.chunks;
    unsigned minimum=remaining/available+(remaining%available!=0);
    minimum=(minimum+1u)&~1u;
    if(minimum>CB_CLOUD_AUDIO_CHUNK_BYTES)return 0;
    /* The compact body is 1035 JSON bytes before HTTP and TLS overhead.
       On long takes the server sequence limit sets a larger minimum. */
    unsigned target=mode==CB_AUDIO_SIZE_COMPACT?CB_CLOUD_AUDIO_COMPACT_CHUNK_BYTES:CB_CLOUD_AUDIO_SMALL_CHUNK_BYTES;
    unsigned desired=minimum>target?minimum:target;
    return remaining<desired?remaining:desired;
}

static inline bool cb_cloud_audio_cursor(const cJSON *reply,const char *id,unsigned total,cb_cloud_audio_cursor_t *out){
    const char *returned_id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"id"));
    const cJSON *chunks=cJSON_GetObjectItemCaseSensitive(reply,"chunkCount");
    const cJSON *bytes=cJSON_GetObjectItemCaseSensitive(reply,"bytes");
    if(!returned_id||strcmp(returned_id,id)||!cJSON_IsNumber(chunks)||!cJSON_IsNumber(bytes)||
       chunks->valuedouble!=chunks->valueint||chunks->valueint<0||chunks->valueint>CB_CLOUD_AUDIO_MAX_CHUNKS||
       bytes->valuedouble!=bytes->valueint||bytes->valueint<0||(unsigned)bytes->valueint>total||
       (bytes->valueint&1))return false;
    const unsigned count=(unsigned)chunks->valueint,confirmed=(unsigned)bytes->valueint;
    if(confirmed<count*2u||confirmed>count*CB_CHUNK_BYTES)return false;
    const unsigned rest=total-confirmed;
    if(count+(rest+CB_CLOUD_AUDIO_CHUNK_BYTES-1u)/CB_CLOUD_AUDIO_CHUNK_BYTES>CB_CLOUD_AUDIO_MAX_CHUNKS)
        return false;
    *out=(cb_cloud_audio_cursor_t){.chunks=count,.bytes=confirmed};
    return true;
}

static inline bool cb_cloud_audio_chunk_acked(const cJSON *reply,const char *id,unsigned total,
                                              cb_cloud_audio_cursor_t previous,size_t sent){
    cb_cloud_audio_cursor_t next;
    return cb_cloud_audio_cursor(reply,id,total,&next)&&
        next.chunks==previous.chunks+1&&next.bytes==previous.bytes+sent;
}
