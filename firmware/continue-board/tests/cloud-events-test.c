#define CB_TEST_LOCKS 1
#include "app.h"
#include "nvs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../main/cloud_events.c"
atomic_bool cb_record_active,cb_rec_pressed,cb_reconfiguring,cb_shutdown_requested;
SemaphoreHandle_t cb_fs_lock=(void *)1,cb_lock=(void *)2;
static bool present,fail,locked,admission;static unsigned writes;static event_disk_t disk;
int xSemaphoreTake(SemaphoreHandle_t h,unsigned ticks){if(h==cb_lock){assert(!admission);admission=true;return 1;}assert(h==cb_fs_lock&&!ticks);if(locked)return 0;locked=true;return 1;}
void xSemaphoreGive(SemaphoreHandle_t h){if(h==cb_lock){assert(admission);admission=false;return;}assert(h==cb_fs_lock&&locked);locked=false;}
int nvs_open(const char *name,int mode,nvs_handle_t *h){assert(!strcmp(name,"cb_cloud"));(void)mode;*h=1;return ESP_OK;}
void nvs_close(nvs_handle_t h){assert(h==1);}
int nvs_get_blob(nvs_handle_t h,const char *key,void *out,size_t *n){assert(h==1&&!strcmp(key,"events")&&*n>=sizeof(disk));if(!present||fail)return ESP_ERR_NVS_NOT_FOUND;*n=sizeof(disk);memcpy(out,&disk,*n);return ESP_OK;}
int nvs_set_blob(nvs_handle_t h,const char *key,const void *in,size_t n){assert(h==1&&!strcmp(key,"events")&&n==sizeof(disk)&&locked&&cb_reconfiguring&&cb_cloud_events_checkpoint_busy());writes++;if(fail)return ESP_FAIL;memcpy(&disk,in,n);present=true;return ESP_OK;}
int nvs_commit(nvs_handle_t h){assert(h==1);return fail?ESP_FAIL:ESP_OK;}
static bool receive(const char *text,uint64_t now){cJSON *j=cJSON_Parse(text);assert(j);bool ok=cb_cloud_events_receive(j,now);cJSON_Delete(j);return ok;}
static void test_refresh(void){
 cb_cloud_events_init(NULL);unsigned a=cb_cloud_events_refresh_hint();assert(a&&cb_cloud_events_refresh_pending()==a&&!cb_cloud_events_cursor());
 assert(!cb_cloud_events_head());
 cb_cloud_events_refresh_complete(0);assert(cb_cloud_events_refresh_pending()==a);
 unsigned b=cb_cloud_events_refresh_hint();cb_cloud_events_refresh_complete(a);assert(b!=a&&cb_cloud_events_refresh_pending()==b);
 cb_cloud_events_refresh_complete(b);assert(!cb_cloud_events_refresh_pending()&&!cb_cloud_events_cursor()&&!writes);
 assert(receive("{\"events\":[{\"id\":1,\"type\":\"task\",\"entityId\":\"test\"}],\"cursor\":2}",10));
 a=cb_cloud_events_refresh_pending();assert(a&&!cb_cloud_events_cursor()&&cb_cloud_events_head()==2);
 xSemaphoreTake(cb_lock,portMAX_DELAY);cb_cloud_events_refresh_head(2);xSemaphoreGive(cb_lock);
 assert(cb_cloud_events_refresh_pending()==a&&cb_cloud_events_head()==2);
 assert(receive("{\"events\":[{\"id\":1,\"type\":\"task\",\"entityId\":\"test\"}],\"cursor\":2}",11));assert(cb_cloud_events_refresh_pending()==a);
 cb_cloud_events_complete(false,12);assert(cb_cloud_events_refresh_pending()==a&&!cb_cloud_events_cursor());
 /* Metadata completion and an empty scan cannot consume a WS cache hint. */
 assert(receive("{\"events\":[],\"cursor\":2}",13));assert(cb_cloud_events_refresh_pending()==a);
 cb_cloud_events_refresh_complete(a);assert(!cb_cloud_events_refresh_pending()&&cb_cloud_events_head()==2);
 xSemaphoreTake(cb_lock,portMAX_DELAY);cb_cloud_events_refresh_head(3);xSemaphoreGive(cb_lock);
 assert(cb_cloud_events_refresh_pending()&&cb_cloud_events_head()==3);
 cb_cloud_events_init(NULL);assert(!cb_cloud_events_head());writes=0;
 puts("PASS refresh generations: failure/replay/new hint retained, exact complete only, no hint cursor or NVS write");
}
int main(void){test_refresh();const char *owner="aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";cb_cloud_events_init(owner);assert(cb_cloud_events_due(1000,true)&&!cb_cloud_events_due(1000,false));assert(receive("{\"events\":[{\"id\":2,\"type\":\"thread\",\"entityId\":\"note\",\"revision\":2}],\"cursor\":5}",1000));assert(cb_cloud_events_pending(1000)&&!cb_cloud_events_cursor());cb_cloud_events_complete(false,1000);assert(!cb_cloud_events_cursor()&&!writes);cb_cloud_events_complete(true,1500);assert(cb_cloud_events_cursor()==5&&writes==1);cb_cloud_events_init(owner);assert(cb_cloud_events_cursor()==5);assert(!receive("{\"events\":[{\"id\":4,\"type\":\"thread\",\"entityId\":\"note\"}],\"cursor\":7}",2000));assert(!receive("{\"events\":[],\"cursor\":4}",2000));assert(!receive("{\"events\":[],\"cursor\":7.5}",2000));assert(receive("{\"events\":[],\"cursor\":6}",2000));assert(cb_cloud_events_cursor()==6);unsigned before=writes;assert(receive("{\"events\":[],\"cursor\":7}",2100));assert(writes==before&&cb_cloud_events_cursor()==7);assert(receive("{\"events\":[],\"cursor\":8}",33000));assert(writes==before+1);cb_cloud_events_init("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");assert(!cb_cloud_events_cursor());fail=true;assert(receive("{\"events\":[],\"cursor\":9}",34000));assert(cb_cloud_events_cursor()==9);cb_cloud_events_init(owner);assert(!cb_cloud_events_cursor());assert(!cb_reconfiguring&&!cb_cloud_events_checkpoint_busy());
 fail=false;cb_rec_pressed=true;before=writes;assert(receive("{\"events\":[],\"cursor\":12}",70000));
 assert(writes==before&&!cb_cloud_events_checkpoint_busy());cb_rec_pressed=false;
 assert(receive("{\"events\":[],\"cursor\":13}",70500)&&writes==before+1&&!cb_cloud_events_checkpoint_busy());
 puts("PASS cloud events: no cursor before complete bundle, ordered bounded metadata, owner-scoped restart, idle/recording admission, write-failure replay, 30-second checkpoint batching");}
