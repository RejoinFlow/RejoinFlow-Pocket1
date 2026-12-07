#pragma once
#include <stdbool.h>
typedef struct cJSON { int type; char *valuestring; const char *name; struct cJSON *child,*next; } cJSON;
cJSON *cJSON_CreateObject(void);
const cJSON *cJSON_GetObjectItemCaseSensitive(const cJSON*,const char*);
bool cJSON_IsString(const cJSON*); bool cJSON_IsTrue(const cJSON*);
void cJSON_AddStringToObject(cJSON*,const char*,const char*);
void cJSON_AddBoolToObject(cJSON*,const char*,bool);
void cJSON_AddNumberToObject(cJSON*,const char*,double);
