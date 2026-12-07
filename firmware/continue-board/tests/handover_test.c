#include "receiver_handover.h"
#include "nvs.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
SemaphoreHandle_t cb_fs_lock=(void *)1;
int xSemaphoreTake(SemaphoreHandle_t h,unsigned t){(void)h;(void)t;return pdTRUE;}
void xSemaphoreGive(SemaphoreHandle_t h){(void)h;}
static cb_transfer_grant_t stored,staged;
static bool present,fail_set,fail_commit,fail_read,unhealthy;
static cb_record_t record;
bool cb_storage_transfer_snapshot_locked(cb_transfer_grant_t *g){
 if(unhealthy)return false;
 g->count=1;strcpy(g->entries[0].id,record.id);strcpy(g->entries[0].hash,record.hash);
 strcpy(g->entries[0].owner,record.owner);g->entries[0].bytes=record.bytes;return true;
}
int nvs_open(const char *name,int mode,nvs_handle_t *h){assert(!strcmp(name,"lan"));*h=mode+1;return ESP_OK;}
int nvs_get_blob(nvs_handle_t h,const char *key,void *out,size_t *size){(void)h;assert(!strcmp(key,"handover"));if(!present||fail_read)return ESP_FAIL;assert(*size==sizeof(stored));memcpy(out,&stored,sizeof(stored));return ESP_OK;}
int nvs_set_blob(nvs_handle_t h,const char *key,const void *data,size_t size){assert(h==2&&!strcmp(key,"handover")&&size==sizeof(staged));if(fail_set)return ESP_FAIL;memcpy(&staged,data,size);return ESP_OK;}
int nvs_commit(nvs_handle_t h){assert(h==2);if(fail_commit)return ESP_FAIL;stored=staged;present=true;return ESP_OK;}
void nvs_close(nvs_handle_t h){(void)h;}
int main(void){
 char old[65],next[65];memset(old,'a',64);old[64]=0;memset(next,'b',64);next[64]=0;
 strcpy(record.id,"record-test");strcpy(record.hash,old);strcpy(record.owner,old);record.bytes=16000;
 assert(!cb_handover_authorized(&record,next));
 assert(!cb_handover_prepare_locked(next));
 assert(cb_handover_authorized(&record,next)&&!cb_handover_authorized(&record,old));
 cb_record_t changed=record;changed.id[0]='z';assert(!cb_handover_authorized(&changed,next));
 changed=record;changed.hash[0]='f';assert(!cb_handover_authorized(&changed,next));
 changed=record;changed.owner[0]='f';assert(!cb_handover_authorized(&changed,next));
 changed=record;changed.bytes++;assert(!cb_handover_authorized(&changed,next));
 puts("PASS handover: exact destination/id/hash/owner/length required; old receiver cannot use grant");
 stored.count=4;assert(!cb_handover_authorized(&record,next));stored.count=1;
 stored.entries[0].hash[64]='x';assert(!cb_handover_authorized(&record,next));stored.entries[0].hash[64]=0;
 puts("PASS handover: malformed persisted grant fails closed");
 fail_set=true;assert(cb_handover_prepare_locked(old));fail_set=false;assert(cb_handover_authorized(&record,next));
 fail_commit=true;assert(cb_handover_prepare_locked(old));fail_commit=false;assert(cb_handover_authorized(&record,next));
 fail_read=true;assert(cb_handover_prepare_locked(old));assert(!cb_handover_authorized(&record,old));fail_read=false;
 unhealthy=true;assert(!strcmp(cb_handover_prepare_locked(next),"storage_unhealthy"));
 puts("PASS handover: write/commit/readback/storage failure never acknowledged as success");
 return 0;
}
