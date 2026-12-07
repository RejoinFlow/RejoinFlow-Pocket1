#pragma once
#include "cJSON.h"
#include <string.h>

typedef enum {
    CB_ITEM_RECEIPT_UNKNOWN,
    CB_ITEM_RECEIPT_PENDING,
    CB_ITEM_RECEIPT_APPLIED,
    CB_ITEM_RECEIPT_FAILED,
} cb_item_receipt_t;

static inline cb_item_receipt_t cb_item_receipt(const cJSON *reply, const char *operation,
        const char *thread, const char *action)
{
    const char *got_operation=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"operationId"));
    const char *got_thread=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"threadId"));
    const char *got_action=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(reply,"action"));
    if(!got_operation||strcmp(got_operation,operation)||!got_thread||strcmp(got_thread,thread)||
       !got_action||strcmp(got_action,action))return CB_ITEM_RECEIPT_UNKNOWN;

    const cJSON *cloud=cJSON_GetObjectItemCaseSensitive(reply,"status");
    const cJSON *lan=cJSON_GetObjectItemCaseSensitive(reply,"state");
    if(!!cloud==!!lan)return CB_ITEM_RECEIPT_UNKNOWN;
    const char *state=cJSON_GetStringValue(cloud?cloud:lan);
    if(!state)return CB_ITEM_RECEIPT_UNKNOWN;
    if(!strcmp(state,"applied"))return CB_ITEM_RECEIPT_APPLIED;
    if(!strcmp(state,"failed"))return CB_ITEM_RECEIPT_FAILED;
    if(cloud)return !strcmp(state,"pending")?CB_ITEM_RECEIPT_PENDING:CB_ITEM_RECEIPT_UNKNOWN;
    if(!strcmp(state,"deleting"))return CB_ITEM_RECEIPT_PENDING;
    if(strcmp(state,"queued"))return CB_ITEM_RECEIPT_UNKNOWN;
    return !strcmp(action,"ai_handoff")||!strcmp(action,"ai_summary")||!strcmp(action,"ai_research")
        ?CB_ITEM_RECEIPT_APPLIED:CB_ITEM_RECEIPT_PENDING;
}
