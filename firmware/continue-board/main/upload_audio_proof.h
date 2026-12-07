#pragma once
#include "app.h"
/* The proof comes from the verified committed original, never live PCM ACKs. */
static inline bool cb_upload_add_raw_proof(cJSON *body,const cb_record_t *record,bool negotiated){
    if(!negotiated||!body||!record||record->bytes<2||record->bytes>1920000||record->bytes%2||!cb_hash_valid(record->hash))return false;
    cJSON *proof=cJSON_CreateObject();if(!proof)return false;
    if(!cJSON_AddNumberToObject(proof,"bytes",record->bytes)||!cJSON_AddStringToObject(proof,"sha256",record->hash)||!cJSON_AddItemToObject(body,"rawAudio",proof)){cJSON_Delete(proof);return false;}
    return true;
}
static inline bool cb_upload_retry_without_raw_proof(cJSON *body,int status){
    if(status!=422||!cJSON_GetObjectItemCaseSensitive(body,"rawAudio"))return false;
    cJSON_DeleteItemFromObjectCaseSensitive(body,"rawAudio");return true;
}
