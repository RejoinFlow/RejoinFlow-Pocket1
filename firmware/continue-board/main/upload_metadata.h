#pragma once
#include "app.h"
#include "reading_context.h"
/* Shared by HTTP and WSS: identical metadata keeps lost receipts resumable. */
static inline cJSON *cb_upload_metadata(const cb_record_t *record,const cb_record_extra_t *extra,const cb_frozen_reading_t *reading,bool workflow){
        cJSON *body=cJSON_CreateObject();cJSON_AddStringToObject(body,"id",record->id);cJSON_AddStringToObject(body,"deviceId",cb_hardware_id);
        cJSON_AddStringToObject(body,"createdAt",record->created_at);cJSON_AddStringToObject(body,"mimeType","audio/pcm");
        cJSON_AddStringToObject(body,"sectionId","inbox");cJSON_AddStringToObject(body,"sectionName","");
        cJSON_AddStringToObject(body,"purpose","note");cJSON_AddObjectToObject(body,"source");
        cJSON_AddNumberToObject(body,"durationMs",record->duration_ms);cJSON_AddItemToObject(body,"context",cb_context_json(&record->context));
        if(workflow&&extra->session_id[0]){
            cJSON_AddStringToObject(body,"sessionId",extra->session_id);cJSON_AddNumberToObject(body,"segmentIndex",extra->segment_index);cJSON_AddBoolToObject(body,"sessionEnded",extra->session_ended);
            if(extra->book_id[0]){cJSON *book=cJSON_AddObjectToObject(body,"readingContext");cJSON_AddStringToObject(book,"bookId",extra->book_id);cJSON_AddStringToObject(book,"version",extra->book_version);cJSON_AddNumberToObject(book,"page",extra->book_page);cJSON_AddNumberToObject(book,"chapter",extra->book_chapter);cJSON *frozen=cb_reading_json(reading,true);if(frozen)cJSON_AddItemToObject(body,"frozenReading",frozen);cJSON_AddBoolToObject(body,"readingContextUnavailable",!frozen);}
        }
    return body;
}
