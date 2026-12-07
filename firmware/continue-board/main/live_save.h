#pragma once
#include "upload_metadata.h"
#include "upload_audio_proof.h"
/* Four bounded PSRAM metadata entries; PCM remains in verified local storage.
 * cb_lock owns entries. No flash I/O or waiting while holding the UI lock. */
typedef struct {cb_record_t record;int slot;char *packet;cJSON *receipt;uint64_t age;bool sent;} cb_live_save_t;
static cb_live_save_t *live_saves;
void cb_live_persisted(int slot,const cb_record_t *record,const cb_record_extra_t *extra,const cb_frozen_reading_t *reading){
    if(!live_saves||!cb_cloud_enabled()||!cb_hash_valid(record->hash))return;
    cJSON *end=cJSON_CreateObject(),*body=cb_upload_metadata(record,extra,reading,true);
    cb_upload_add_raw_proof(body,record,true);cJSON_AddStringToObject(end,"type","finish");cJSON_AddItemToObject(end,"save",body);
    char *packet=cJSON_PrintUnformatted(end);cJSON_Delete(end);
    if(!packet||strlen(packet)>8192){free(packet);return;}
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    int selected=-1;
    for(int i=0;i<4;i++){
        if(!strcmp(live_saves[i].record.id,record->id)){selected=i;break;}
        if(!live_saves[i].receipt&&(selected<0||live_saves[i].age<live_saves[selected].age))selected=i;
    }
    if(selected>=0){
        cb_live_save_t *v=&live_saves[selected];free(v->packet);cJSON_Delete(v->receipt);
        *v=(cb_live_save_t){.record=*record,.slot=slot,.packet=packet,.age=cb_now()};packet=NULL;
    }
    xSemaphoreGive(cb_lock);free(packet);
}
static char *live_save_packet(const char *id){
    char *packet=NULL;if(!live_saves)return NULL;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    for(int i=0;i<4;i++)if(!strcmp(live_saves[i].record.id,id)&&live_saves[i].packet){packet=strdup(live_saves[i].packet);if(packet)live_saves[i].sent=true;break;}
    xSemaphoreGive(cb_lock);return packet;
}
static bool live_save_receipt(const char *id,const cJSON *event){
    const char *got=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(event,"recordingId"));
    if(!live_saves||!got||strcmp(id,got))return false;
    bool accepted=false;
    const cJSON *receipt=cJSON_GetObjectItemCaseSensitive(event,"receipt");
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    for(int i=0;i<4;i++){
        cb_live_save_t *v=&live_saves[i];if(!v->sent||strcmp(v->record.id,id)||v->receipt)continue;
        const cJSON *bytes=cJSON_GetObjectItemCaseSensitive(receipt,"bytes");
        if(cJSON_IsNumber(bytes)&&bytes->valuedouble==v->record.bytes&&cb_receipt_matches(id,v->record.bytes,v->record.hash,
            cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(receipt,"id")),cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(receipt,"status")),v->record.bytes,
            cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(receipt,"hash")),cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(receipt,"messageId")))){v->receipt=cJSON_Duplicate(receipt,true);accepted=v->receipt!=NULL;}
        break;
    }
    xSemaphoreGive(cb_lock);return accepted;
}
bool cb_live_saved_poll(const char *owner,cb_record_t *record){
    if(!live_saves||!cb_settings_upload_allowed())return false;
    cJSON *receipt=NULL;int slot=-1;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    for(int i=0;i<4;i++)if(live_saves[i].receipt){
        cb_live_save_t *v=&live_saves[i];
        if(v->record.owner[0]&&!strcmp(v->record.owner,owner)){*record=v->record;slot=v->slot;receipt=v->receipt;v->receipt=NULL;}
        free(v->packet);cJSON_Delete(v->receipt);memset(v,0,sizeof(*v));break;
    }
    xSemaphoreGive(cb_lock);
    bool ok=receipt&&cb_storage_ack(slot,record,receipt);
    if(ok){xSemaphoreTake(cb_lock,portMAX_DELAY);cb_record_ui_saved_locked(record->id,receipt);xSemaphoreGive(cb_lock);}
    cJSON_Delete(receipt);return ok;
}

#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_live_forget_saved(const char *recording_id){
    if(!live_saves)return true;
    xSemaphoreTake(cb_lock,portMAX_DELAY);
    bool removable=true;
    for(int i=0;i<4;i++){
        cb_live_save_t *entry=&live_saves[i];
        if(strcmp(entry->record.id,recording_id))continue;
        removable=!entry->receipt&&!(entry->sent&&cb_live_busy());
        if(removable){free(entry->packet);memset(entry,0,sizeof(*entry));}
        break;
    }
    xSemaphoreGive(cb_lock);
    return removable;
}
#endif
