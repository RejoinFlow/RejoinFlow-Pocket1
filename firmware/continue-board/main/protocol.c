#include "app.h"
#include <string.h>
cJSON *cb_context_json(const cb_context_t *c){
    cJSON *o=cJSON_CreateObject();cJSON_AddStringToObject(o,"kind",c->kind);
    if(c->thread_id[0])cJSON_AddStringToObject(o,"threadId",c->thread_id);
    if(c->reply_id[0])cJSON_AddStringToObject(o,"replyToMessageId",c->reply_id);
    cJSON_AddStringToObject(o,"frameId",c->frame_id);cJSON_AddStringToObject(o,"bundleRevision",c->revision);
    cJSON_AddBoolToObject(o,"timeKnown",c->time_known);cJSON_AddNumberToObject(o,"monotonicMs",(double)c->monotonic_ms);return o;
}
bool cb_context_parse(const cJSON *o,cb_context_t *c){
    memset(c,0,sizeof(*c));if(!cJSON_IsObject(o))return false;
    const char *kind=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o,"kind"));
    if(!kind||(strcmp(kind,"inspiration")&&strcmp(kind,"reply")))return false;
    strcpy(c->kind,kind);
    const char *names[]={"threadId","replyToMessageId","frameId","bundleRevision"};
    char *dest[]={c->thread_id,c->reply_id,c->frame_id,c->revision};
    for(unsigned i=0;i<4;i++){
        const cJSON *v=cJSON_GetObjectItemCaseSensitive(o,names[i]);
        if(i<2&&(!v||cJSON_IsNull(v)))continue;
        const char *s=cJSON_GetStringValue(v);if(!s||strlen(s)>=(i==3?CB_REVISION:CB_ID))return false;
        if(i<2&&!cb_id_valid(s))return false;
        strcpy(dest[i],s);
    }
    if(!strcmp(kind,"reply")&&!c->thread_id[0])return false;
    const cJSON *known=cJSON_GetObjectItemCaseSensitive(o,"timeKnown"),*mono=cJSON_GetObjectItemCaseSensitive(o,"monotonicMs");
    if(!cJSON_IsBool(known)||!cJSON_IsNumber(mono)||mono->valuedouble<0||mono->valuedouble>9007199254740991.0)return false;
    c->time_known=cJSON_IsTrue(known);c->monotonic_ms=(uint64_t)mono->valuedouble;return true;
}

bool cb_context_valid(const cb_context_t *c){
    if(!memchr(c->kind,0,sizeof(c->kind))||!memchr(c->thread_id,0,CB_ID)||!memchr(c->reply_id,0,CB_ID)||
       !memchr(c->frame_id,0,CB_ID)||!memchr(c->revision,0,CB_REVISION))return false;
    if(strcmp(c->kind,"inspiration")&&strcmp(c->kind,"reply"))return false;
    if(c->thread_id[0]&&!cb_id_valid(c->thread_id))return false;
    if(c->reply_id[0]&&!cb_id_valid(c->reply_id))return false;
    if(!strcmp(c->kind,"reply")&&!c->thread_id[0])return false;
    return c->monotonic_ms<=UINT64_C(9007199254740991);
}