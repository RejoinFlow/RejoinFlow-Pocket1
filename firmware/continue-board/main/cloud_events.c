#include "cloud_events.h"
#include "nvs.h"
#include "power_control.h"
#include <string.h>
/* Cursor is advanced only after a complete authorized bundle or an empty scan.
 * Failure replays metadata; it never replays operations or discards old pixels. */
typedef struct {uint32_t format;char owner[65];uint64_t cursor;} event_disk_t;
static event_disk_t saved;
static uint64_t pending_cursor,retry_at,persisted_cursor,persisted_at;
static bool pending;
static atomic_bool checkpoint_busy;
bool cb_cloud_events_checkpoint_busy(void){return checkpoint_busy;}
static atomic_uint refresh_generation,refresh_completed;
static uint64_t observed_head;
void cb_cloud_events_refresh_head(uint64_t head){
    if(head>observed_head){observed_head=head;cb_cloud_events_refresh_hint();}
    else if(!head&&!cb_cloud_events_refresh_pending())cb_cloud_events_refresh_hint();
}
unsigned cb_cloud_events_refresh_hint(void){
    unsigned next=atomic_fetch_add(&refresh_generation,1)+1;
    if(!next)next=atomic_fetch_add(&refresh_generation,1)+1;
    return next;
}
unsigned cb_cloud_events_refresh_pending(void){
    unsigned current=atomic_load(&refresh_generation);
    return current!=atomic_load(&refresh_completed)?current:0;
}
void cb_cloud_events_refresh_complete(unsigned generation){
    if(generation&&generation==atomic_load(&refresh_generation))atomic_store(&refresh_completed,generation);
}
void cb_cloud_events_init(const char *owner){
    atomic_store(&refresh_generation,0);atomic_store(&refresh_completed,0);
    observed_head=0;
    memset(&saved,0,sizeof(saved));saved.format=1;pending=false;pending_cursor=retry_at=persisted_cursor=persisted_at=0;
    if(!cb_hash_valid(owner))return;
    strcpy(saved.owner,owner);nvs_handle_t h;if(nvs_open("cb_cloud",NVS_READONLY,&h)!=ESP_OK)return;
    event_disk_t disk={0};size_t bytes=sizeof(disk);bool ok=nvs_get_blob(h,"events",&disk,&bytes)==ESP_OK&&bytes==sizeof(disk)&&disk.format==1&&memchr(disk.owner,0,sizeof(disk.owner))&&!strcmp(disk.owner,owner)&&disk.cursor<=9007199254740991ULL;nvs_close(h);
    if(ok)saved.cursor=persisted_cursor=disk.cursor;
}
bool cb_cloud_events_due(uint64_t now,bool allowed){return allowed&&saved.owner[0]&&!pending&&now>=retry_at;}
bool cb_cloud_events_pending(uint64_t now){return pending&&now>=retry_at;}
uint64_t cb_cloud_events_cursor(void){return saved.cursor;}
// Socket status and the HTTP feed share an authenticated account event head.
uint64_t cb_cloud_events_head(void){
    xSemaphoreTake(cb_lock,portMAX_DELAY);uint64_t head=observed_head;xSemaphoreGive(cb_lock);
    return head;
}
void cb_cloud_events_defer(uint64_t now){retry_at=now+2000;}
void cb_cloud_events_complete(bool bundle_ok,uint64_t now){
    if(!pending)return;
    retry_at=now+250;
    if(!bundle_ok)return;
    saved.cursor=pending_cursor;pending=false;
    /* Empty scans can cross status-only event IDs. Batch safe checkpoints to
       avoid an NVS write per heartbeat; reboot only replays metadata. */
    if(saved.cursor==persisted_cursor||(persisted_at&&now-persisted_at<30000))return;
    xSemaphoreTake(cb_lock,portMAX_DELAY);bool admitted=!cb_rec_pressed&&!cb_record_active&&!cb_reconfiguring&&!cb_shutdown_requested;
    if(admitted){cb_reconfiguring=true;checkpoint_busy=true;}xSemaphoreGive(cb_lock);if(!admitted)return;
    if(xSemaphoreTake(cb_fs_lock,0)!=pdTRUE){xSemaphoreTake(cb_lock,portMAX_DELAY);checkpoint_busy=false;cb_reconfiguring=false;xSemaphoreGive(cb_lock);return;}
    event_disk_t next=saved,verified={0};size_t bytes=sizeof(verified);nvs_handle_t h;
    if(nvs_open("cb_cloud",NVS_READWRITE,&h)==ESP_OK){bool ok=nvs_set_blob(h,"events",&next,sizeof(next))==ESP_OK&&nvs_commit(h)==ESP_OK&&nvs_get_blob(h,"events",&verified,&bytes)==ESP_OK&&bytes==sizeof(verified)&&!memcmp(&verified,&next,sizeof(next));nvs_close(h);if(ok){persisted_cursor=saved.cursor;persisted_at=now;}}
    xSemaphoreGive(cb_fs_lock);xSemaphoreTake(cb_lock,portMAX_DELAY);checkpoint_busy=false;cb_reconfiguring=false;xSemaphoreGive(cb_lock);
}

bool cb_cloud_events_receive(const cJSON *j,uint64_t now){
    const cJSON *events=cJSON_GetObjectItemCaseSensitive(j,"events"),*cursor=cJSON_GetObjectItemCaseSensitive(j,"cursor");
    if(!cJSON_IsArray(events)||cJSON_GetArraySize(events)>100||!cJSON_IsNumber(cursor)||cursor->valuedouble<saved.cursor||cursor->valuedouble>9007199254740991.0||cursor->valuedouble!=(uint64_t)cursor->valuedouble)return false;
    uint64_t last=saved.cursor;const cJSON *event=NULL;cJSON_ArrayForEach(event,events){
        const cJSON *id=cJSON_GetObjectItemCaseSensitive(event,"id");const char *type=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(event,"type")),*entity=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(event,"entityId"));
        if(!cJSON_IsNumber(id)||id->valuedouble<=last||id->valuedouble>cursor->valuedouble||id->valuedouble!=(uint64_t)id->valuedouble||!type||strlen(type)>40||!entity||strlen(entity)>160)return false;
        last=(uint64_t)id->valuedouble;
    }
    uint64_t received=(uint64_t)cursor->valuedouble;
    if(cJSON_GetArraySize(events)&&(!pending||received!=pending_cursor)){
        xSemaphoreTake(cb_lock,portMAX_DELAY);
        if(received>observed_head)observed_head=received;
        xSemaphoreGive(cb_lock);
        cb_cloud_events_refresh_hint();
    }
    pending_cursor=received;pending=true;retry_at=now;
    if(!cJSON_GetArraySize(events))cb_cloud_events_complete(true,now);
    return true;
}
