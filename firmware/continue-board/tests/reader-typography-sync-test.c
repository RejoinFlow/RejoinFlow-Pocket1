#include "../main/cloud_ui.c"
#include <assert.h>
#include <stdio.h>

SemaphoreHandle_t cb_lock,cb_fs_lock,cb_hw_lock;
cb_bundle_t cb_bundle;
char cb_notice[40];
int xSemaphoreTake(SemaphoreHandle_t lock,unsigned ticks){(void)lock;(void)ticks;return 1;}
void xSemaphoreGive(SemaphoreHandle_t lock){(void)lock;}
uint64_t cb_now(void){return 1;}
void cb_zhihu_explore_init(const char *owner){(void)owner;}
void cb_review_light(void){}
void cb_review_haptic(void){}
void cb_management_cancel_locked(void){}
bool cb_record_ui_browse_locked(void){return false;}
void cb_tools_exit(void){}
int nvs_get_str(nvs_handle_t h,const char *key,char *value,size_t *size){
    (void)h;(void)key;(void)value;(void)size;return ESP_ERR_NVS_NOT_FOUND;
}
int nvs_set_str(nvs_handle_t h,const char *key,const char *value){
    (void)h;(void)key;(void)value;return ESP_FAIL;
}
atomic_bool cb_record_active,cb_rec_pressed,cb_display_busy,cb_reconfiguring,cb_audio_unsaved;
int cb_selected=CB_READING,cb_display_requested=-1;
static bool standby,modal,cloud=true,fail_readback;
static char account='a';
static unsigned draws,wakes,writes,visible_profile;
static uint8_t blobs[5][sizeof(ui_config_t)];
static size_t sizes[5];

bool cb_cloud_enabled(void){return cloud;}
const cb_cloud_config_t *cb_cloud_config(void){return NULL;}
void cb_cloud_owner(const cb_cloud_config_t *config,char owner[65]){
    (void)config;memset(owner,account,64);owner[64]=0;
}
void cb_tools_cloud_shake(bool enabled){(void)enabled;}
void cb_tools_cloud_knock(bool enabled){(void)enabled;}
bool cb_display_is_standby(void){return standby;}
bool cb_panel_active(void){return modal;}
unsigned cb_tools_view(void){return 0;}
bool cb_display_activity(void){wakes++;return standby;}
void cb_pm_activity(void){}
bool cb_power_shutting_down(void){return false;}
unsigned cb_cloud_events_refresh_hint(void){return 0;}
void cb_books_typography_changed_locked(bool redraw){
    visible_profile=0;
    if(redraw){draws++;cb_display_requested=CB_READING;}
}
void cb_books_typography_status(cJSON *out,unsigned code){cJSON_AddNumberToObject(out,"typographyTest",code);}
static unsigned slot(const char *key){
    for(unsigned format=1;format<5;format++)
        if(!strcmp(key,ui_key(format)))return format;
    assert(false);
    return 0;
}
int nvs_open(const char *space,int mode,nvs_handle_t *h){
    assert(!strcmp(space,"cb_cloud"));(void)mode;*h=1;return ESP_OK;
}
int nvs_set_blob(nvs_handle_t h,const char *key,const void *value,size_t bytes){
    assert(h==1&&cb_reconfiguring&&bytes==ui_size(slot(key)));
    writes++;
    sizes[slot(key)]=bytes;memcpy(blobs[slot(key)],value,bytes);
    return ESP_OK;
}
int nvs_get_blob(nvs_handle_t h,const char *key,void *out,size_t *bytes){
    assert(h==1);
    unsigned i=slot(key);
    if(!sizes[i]||(i==3&&fail_readback))return ESP_ERR_NVS_NOT_FOUND;
    assert(*bytes>=sizes[i]);*bytes=sizes[i];memcpy(out,blobs[i],*bytes);return ESP_OK;
}
int nvs_commit(nvs_handle_t h){assert(h==1);return ESP_OK;}
void nvs_close(nvs_handle_t h){assert(h==1);}

static void configure(const char *json){
    cJSON *parsed=cJSON_Parse(json);
    assert(parsed);config_receive(parsed);cJSON_Delete(parsed);
}
static void general(unsigned version){
    ui_config_t older={.format=2,.version=version,.percent=1,.shake=1};
    cb_cloud_owner(NULL,older.owner);
    sizes[2]=ui_size(2);memcpy(blobs[2],&older,sizes[2]);
}
static void reboot(void){
    applied=(ui_config_t){.format=1,.percent=1};
    applied_typography=0;
    cb_cloud_ui_init();
}
int main(void){
    general(5);reboot();
    assert(applied.version==5&&applied.shake==1&&!cb_cloud_ui_typography()&&sizes[2]==88);
    const char *save="{\"version\":6,\"settings\":{\"readerTypography\":{\"fontPx\":28,\"weight\":\"native\",\"letterGapPx\":0,\"lineGapPx\":5,\"marginPx\":16}}}";
    const char *bad="{\"version\":7,\"settings\":{\"readerTypography\":{\"fontPx\":28,\"weight\":\"native\",\"letterGapPx\":0.5,\"lineGapPx\":5,\"marginPx\":16}}}";
    const char *strong="{\"version\":9,\"settings\":{\"readerTypography\":{\"fontPx\":24,\"weight\":\"strong\",\"letterGapPx\":2,\"lineGapPx\":10,\"marginPx\":32}}}";
    standby=true;cb_record_active=true;configure(save);assert(!writes&&!draws&&!wakes);
    cb_record_active=false;configure(save);
    assert(applied.version==6&&applied.shake==1&&cb_cloud_ui_typography()==34&&writes==1);
    assert(!draws&&!wakes&&cb_display_requested==-1&&sizes[3]>sizes[2]);
    configure(save);configure(bad);assert(writes==1&&applied.version==6);
    fail_readback=true;configure(strong);assert(writes==2&&cb_cloud_ui_typography()==34&&!draws&&!wakes);
    fail_readback=false;
    standby=false;modal=true;configure(strong);assert(cb_cloud_ui_typography()==379&&!draws&&!wakes);
    assert(applied.version==9&&writes==3);
    general(10);reboot(); /* A rollback build wrote newer general preferences. */
    assert(applied.version==10&&applied.format==2&&cb_cloud_ui_typography()==379);
    assert(applied.shake==1&&applied.percent==1);
    standby=true;
    configure("{\"version\":10,\"settings\":{\"readerTypography\":{\"fontPx\":24,\"weight\":\"strong\",\"letterGapPx\":2,\"lineGapPx\":10,\"marginPx\":32}}}");
    assert(applied.format==3&&cb_cloud_ui_typography()==379&&!wakes&&!draws);
    visible_profile=379;
    configure("{\"version\":11,\"settings\":{\"batteryPercent\":true}}");
    assert(cb_cloud_ui_typography()==379&&visible_profile==379); /* Legacy omission preserves. */
    const unsigned old_wakes=wakes,old_writes=writes;
    cb_display_requested=-1;
    const char *undo="{\"version\":12,\"settings\":{\"readerTypography\":null}}";
    cb_rec_pressed=true;configure(undo);
    assert(cb_cloud_ui_typography()==379&&visible_profile==379&&writes==old_writes);
    cb_rec_pressed=false;configure(undo);
    assert(applied.version==12&&!cb_cloud_ui_typography()&&!visible_profile&&writes==old_writes+1);
    assert(wakes==old_wakes&&!draws&&cb_display_requested==-1);
    configure(undo);
    assert(writes==old_writes+1&&wakes==old_wakes);
    reboot();assert(applied.version==12&&!cb_cloud_ui_typography());
    account='b';reboot();assert(!applied.version&&!cb_cloud_ui_typography());
    cloud=false;assert(!cb_cloud_ui_typography());
    puts("PASS V3 typography settings: strict profile, recording and retained/menu protection, readback gate, NVS migration, rollback recovery, absence/undo and receipt invalidation, owner isolation");
}
