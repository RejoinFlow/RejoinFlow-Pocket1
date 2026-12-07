#include "receiver_handover.h"
#include "card_audio.h"
#include "nvs.h"
#include <string.h>
#define GRANT_MAGIC 0x31485443u
static bool hex64(const char *s){
    if(s[64]!=0)return false;
    for(unsigned i=0;i<64;i++)if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;
    return true;
}
static bool valid(const cb_transfer_grant_t *g){
    if(g->magic!=GRANT_MAGIC||g->count>CB_SLOTS||!hex64(g->destination))return false;
    for(unsigned i=0;i<g->count;i++){
        const cb_transfer_entry_t *e=&g->entries[i];
        if(!memchr(e->id,0,sizeof(e->id))||!cb_id_valid(e->id)||!hex64(e->hash)||
           (e->owner[0]&&!hex64(e->owner))||!e->bytes||e->bytes>1920000)return false;
    }
    return true;
}
static bool load(cb_transfer_grant_t *g){
    memset(g,0,sizeof(*g));nvs_handle_t h;
    if(nvs_open("lan",NVS_READONLY,&h)!=ESP_OK)return false;
    size_t size=sizeof(*g);bool ok=nvs_get_blob(h,"handover",g,&size)==ESP_OK&&size==sizeof(*g)&&valid(g);
    nvs_close(h);return ok;
}
const char *cb_handover_prepare_locked(const char *destination){
    cb_transfer_grant_t grant={0},verified={0};
    if(!cb_storage_transfer_snapshot_locked(&grant))return "storage_unhealthy";
    grant.magic=GRANT_MAGIC;memcpy(grant.destination,destination,65);
    if(!valid(&grant)||!cb_card_handover_locked(destination))return "storage_unhealthy";
    nvs_handle_t h;if(nvs_open("lan",NVS_READWRITE,&h)!=ESP_OK)return "persistence_failed";
    bool saved=nvs_set_blob(h,"handover",&grant,sizeof(grant))==ESP_OK&&nvs_commit(h)==ESP_OK;
    nvs_close(h);
    return saved&&load(&verified)&&!memcmp(&grant,&verified,sizeof(grant))?NULL:"persistence_failed";
}
bool cb_handover_authorized(const cb_record_t *record,const char *destination){
    xSemaphoreTake(cb_fs_lock,portMAX_DELAY);bool card_ok=cb_card_authorized_locked(record,destination);xSemaphoreGive(cb_fs_lock);if(card_ok)return true;
    cb_transfer_grant_t grant;
    if(!load(&grant)||strcmp(grant.destination,destination))return false;
    for(unsigned i=0;i<grant.count;i++){
        const cb_transfer_entry_t *e=&grant.entries[i];
        if(!strcmp(e->id,record->id)&&!strcmp(e->hash,record->hash)&&
           !strcmp(e->owner,record->owner)&&e->bytes==record->bytes)return true;
    }
    return false;
}
