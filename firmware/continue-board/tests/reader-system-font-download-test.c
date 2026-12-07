#include "app.h"
#include "freertos/task.h"
#include "media.h"
#include "reader_system_font.h"
#include "reader_system_font.generated.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

bool esp_http_client_is_chunked_response(esp_http_client_handle_t client);
void vTaskDelete(TaskHandle_t task);
#include "../main/reader_system_font_download.c"

static size_t bytes,received;
static bool ready,verifying,has_room,truncated,wrong_length,hash_valid,rec_on_read;
static bool tf_present,tf_existing,tf_swap;
static unsigned generation=1;
static cb_media_t used_media;
static unsigned creates,opens,checks,publishes,scans,work;
static const char path[]="tmp/net-reader-system-v1.part";
extern uint64_t host_time;
extern bool host_fs_locked;
atomic_bool cb_audio_unsaved,cb_reconfiguring;

bool cb_books_foreground_pending(void){assert(!host_fs_locked);return false;}
bool cb_live_busy(void){return false;}
bool cb_pm_standby_pending(void){return false;}
unsigned cb_spi_card_generation(void){return generation;}
bool cb_system_reader_font_target_current(cb_reader_font_target_t target){
    return target.media==CB_MEDIA_INTERNAL||(tf_present&&target.generation==generation);
}
bool cb_system_reader_font_ready(void){return ready;}
bool cb_system_reader_font_verifying(void){return verifying;}
void cb_pm_work_begin(void){assert(!host_fs_locked);work++;}
void cb_pm_work_end(void){assert(work==1&&!host_fs_locked);work--;}
void cb_raw_scan_request(void){assert(!host_fs_locked);scans++;}
void vTaskDelete(TaskHandle_t task){assert(!task&&!running);}
int xTaskCreate(void (*entry)(void *),const char *name,uint32_t stack,void *arg,unsigned priority,void **out){
    assert(stack>=4096&&!strcmp(name,"cb_reader_font")&&arg&&!out&&priority==2&&!host_fs_locked);
    used_media=((cb_reader_font_target_t *)arg)->media;
    creates++;
    entry(arg);
    return pdPASS;
}
uint64_t cb_media_free_locked(cb_media_t medium){
    assert(host_fs_locked);
    return (medium==CB_MEDIA_INTERNAL?has_room:tf_present)?CB_READER_SYSTEM_FONT_BYTES+0x10000:0;
}
int cb_media_tf_entry_locked(const char *p){
    assert(host_fs_locked&&tf_present&&!strcmp(p,CB_SYSTEM_READER_FONT_PATH));
    return tf_existing?1:0;
}
bool cb_media_write_locked(cb_media_t medium,const char *p,size_t offset,const void *data,size_t size,bool truncate){
    assert(medium==used_media&&host_fs_locked&&!strcmp(p,path)&&data&&size<=4096);
    assert(!cb_rec_pressed&&!cb_record_active&&bytes==offset&&truncate==(offset==0));
    bytes+=size;
    return true;
}
bool cb_media_remove_locked(cb_media_t medium,const char *p){
    assert((medium==CB_MEDIA_INTERNAL||tf_present)&&host_fs_locked&&!strcmp(p,path));
    bytes=0;
    return true;
}
bool cb_media_rename_locked(cb_media_t medium,const char *a,const char *b){
    assert(medium==CB_MEDIA_INTERNAL&&host_fs_locked&&!strcmp(a,path)&&!strcmp(b,CB_SYSTEM_READER_FONT_PATH));
    assert(!cb_rec_pressed&&!cb_record_active&&bytes==CB_READER_SYSTEM_FONT_BYTES&&checks==1);
    publishes++;
    ready=true;
    return true;
}
int cb_media_tf_publish_new_locked(const char *a,const char *b){
    assert(used_media==CB_MEDIA_TF&&host_fs_locked&&!tf_existing&&tf_present&&generation==1);
    assert(!strcmp(a,path)&&!strcmp(b,CB_SYSTEM_READER_FONT_PATH)&&bytes==CB_READER_SYSTEM_FONT_BYTES&&checks==1);
    publishes++;
    ready=true;
    return 1;
}
bool cb_system_reader_font_check_file(cb_reader_font_target_t target,const char *p){
    assert(target.media==used_media&&cb_system_reader_font_target_current(target));
    assert(!host_fs_locked&&!strcmp(p,path)&&bytes==CB_READER_SYSTEM_FONT_BYTES);
    checks++;
    return hash_valid;
}

int esp_crt_bundle_attach(void *conf){(void)conf;return 0;}
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *conf){
    assert(!host_fs_locked&&conf->crt_bundle_attach==esp_crt_bundle_attach);
    assert(!strcmp(conf->url,"https://app.rejoinflow.com/reader-system-28.bin"));
    assert(conf->disable_auto_redirect&&conf->timeout_ms<=3000);
    return (void *)1;
}
int esp_http_client_open(esp_http_client_handle_t client,int upload_len){
    assert(client&&!upload_len&&!host_fs_locked);
    opens++;
    return ESP_OK;
}
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t client){
    assert(client&&!host_fs_locked);
    return CB_READER_SYSTEM_FONT_BYTES-(unsigned)wrong_length;
}
int esp_http_client_get_status_code(esp_http_client_handle_t client){assert(client);return 200;}
bool esp_http_client_is_chunked_response(esp_http_client_handle_t client){assert(client);return false;}
int esp_http_client_read(esp_http_client_handle_t client,char *out,int size){
    assert(client&&!host_fs_locked&&size>0&&size<=4096);
    if(truncated&&received)return 0;
    if(rec_on_read&&received)cb_rec_pressed=true;
    if(tf_swap&&received)generation++;
    memset(out,0,(size_t)size);
    received+=(size_t)size;
    return size;
}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t client){
    assert(client&&!host_fs_locked);
    return received==CB_READER_SYSTEM_FONT_BYTES;
}
int esp_http_client_cleanup(esp_http_client_handle_t client){assert(client&&!host_fs_locked);return ESP_OK;}

static void run(void){host_time+=300001;cb_system_reader_font_download_tick();assert(!work&&!running&&!host_fs_locked);}

int main(int argc,char **argv){
    assert(argc==2);
    cb_fs_lock=xSemaphoreCreateMutex();
    cb_wifi_ready=true;
    has_room=hash_valid=true;
    const char *test=argv[1];
    if(!strcmp(test,"installed"))ready=true;
    else if(!strcmp(test,"verifying"))verifying=true;
    else if(!strcmp(test,"low-space"))has_room=false;
    else if(!strcmp(test,"length"))wrong_length=true;
    else if(!strcmp(test,"truncated"))truncated=true;
    else if(!strcmp(test,"bad-readback"))hash_valid=false;
    else if(!strcmp(test,"rec"))rec_on_read=true;
    else if(!strcmp(test,"tf-fallback")){has_room=false;tf_present=true;}
    else if(!strcmp(test,"tf-existing")){has_room=false;tf_present=true;tf_existing=true;}
    else if(!strcmp(test,"tf-swap")){has_room=false;tf_present=true;tf_swap=true;}
    else assert(!strcmp(test,"success"));
    run();

    if((ready&&!publishes)||verifying||(!has_room&&(!tf_present||tf_existing)))assert(!creates&&!opens&&!bytes);
    else{
        assert(creates==1&&opens==1);
        assert(used_media==(has_room?CB_MEDIA_INTERNAL:CB_MEDIA_TF));
        if(rec_on_read)assert(cb_rec_pressed&&bytes==4096);
        else if(tf_swap)assert(generation==2&&bytes==4096);
        else assert(!bytes);
        assert(checks==(!wrong_length&&!truncated&&!rec_on_read&&!tf_swap));
        assert(publishes==(checks&&hash_valid));
        if(publishes){assert(ready&&scans==1);run();assert(opens==1);}
        else assert(!scans);
    }
    puts(test);
    return 0;
}
