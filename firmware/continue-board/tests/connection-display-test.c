void cb_management_record_complete_locked(void){}
void cb_management_shown_locked(const char *notice){(void)notice;}
/* Actual display.c with deterministic panel I/O; no hardware. The separate
   orientation suite also sends the real UC8279 byte stream. */
#define CB_NO_TF
#include "../main/shared_spi.c"
#include "../main/display.c"
bool cb_cache_legacy_tabs_locked(void){return false;}
#include <assert.h>
atomic_bool cb_reconfiguring,cb_rec_pressed;
#include <setjmp.h>
#include <stdio.h>
static jmp_buf finished;
static uint64_t clock_ms,attempt_times[8];
static unsigned attempts,reads,errors;
static bool navigation_queued;
static int scenario;
static cb_connection_state_t net=CB_CONNECTION_UNCONFIGURED;
static uint8_t first_frame[CB_FRAME_BYTES],last_frame[CB_FRAME_BYTES];
SemaphoreHandle_t cb_lock,cb_fs_lock,cb_hw_lock;
atomic_bool cb_record_active,cb_record_stop,cb_display_busy,cb_safe,cb_storage_ready,cb_memory_ok;
cb_mode_t cb_mode;
atomic_uint cb_pending;
cb_bundle_t cb_bundle;
cb_page_t cb_displayed;
char cb_display_revision[CB_REVISION],cb_notice[40];
bool cb_display_valid,cb_display_context_valid;
int cb_selected=-1,cb_display_requested=-1;
bool cb_power_shutting_down(void){return scenario==13;}
uint64_t cb_now(void){return clock_ms;}
cb_connection_state_t cb_network_connection_state(void){return net;}
void cb_recording_indicator_error(void){assert(cb_safe&&!cb_record_active);errors++;}
void cb_error(const char *s){assert(s);}
bool cb_pin(int pin,int level){(void)pin;(void)level;return true;}
bool cb_rail(unsigned rail,bool on){(void)on;assert(rail==2);return true;}
bool cb_frame_read(int index,uint8_t *out){assert(index==0||index==1);reads++;memset(out,index?0x33:0x55,CB_FRAME_BYTES);return true;}
void *heap_caps_malloc(size_t n,unsigned caps){(void)caps;return malloc(n);}
void vTaskDelete(void *task){(void)task;assert(false);}
void vTaskDelay(uint32_t ticks){
    clock_ms+=ticks;
    if(ticks!=20)return;
    if(clock_ms>=((scenario==2||scenario==7||scenario==12)?9000:scenario==3?6000:3000))longjmp(finished,1);
    if(scenario==2){
        if(clock_ms>=3400)net=CB_CONNECTION_ONLINE;
        else if(clock_ms>=2800)net=CB_CONNECTION_WAITING;
        else if(clock_ms>=2300)net=CB_CONNECTION_ONLINE;
        else if(clock_ms>=2000)net=CB_CONNECTION_WAITING;
    }
    if(scenario==3&&clock_ms>=4000)cb_record_active=false;
    if((scenario==7||scenario==12)&&clock_ms>=2000)cb_pending=2;
    if(scenario==11&&clock_ms>=140){net=CB_CONNECTION_ONLINE;cb_selected=CB_BUILTIN_THINKING;}
    if(scenario==8&&clock_ms>=2000&&!navigation_queued){cb_notice[0]=0;cb_display_requested=-2;cb_pending=2;navigation_queued=true;}
    if((scenario==4||scenario==5)&&clock_ms>=140){
        net=CB_CONNECTION_ONLINE;
        cb_selected=1;
        strcpy(cb_bundle.revision,"new-unshown-revision");
    }
    if(scenario==5&&clock_ms>=1140&&!navigation_queued){cb_display_requested=1;navigation_queued=true;}
}
esp_err_t gpio_config(const gpio_config_t *c){(void)c;return ESP_OK;}
esp_err_t gpio_set_level(int pin,uint32_t level){(void)pin;(void)level;return ESP_OK;}
int gpio_get_level(int pin){assert(pin==HT_GPIO_EPD_BUSY);return 1;}
esp_err_t gpio_set_direction(int pin,gpio_mode_t mode){(void)pin;(void)mode;return ESP_OK;}
int spi_bus_initialize(int host,const spi_bus_config_t *c,int dma){assert(host==SPI2_HOST&&c->max_transfer_sz==4096&&dma==SPI_DMA_CH_AUTO);return ESP_OK;}
int spi_bus_add_device(int host,const spi_device_interface_config_t *c,spi_device_handle_t *out){assert(host==SPI2_HOST&&c->clock_speed_hz==1000000);*out=(void *)1;return ESP_OK;}
int spi_bus_remove_device(spi_device_handle_t h){assert(h);return ESP_OK;}
int spi_bus_free(int host){assert(host==SPI2_HOST);return ESP_OK;}
int spi_device_polling_transmit(spi_device_handle_t h,spi_transaction_t *t){assert(h&&t->length<=512);return ESP_OK;}
void uc8279_construct(uc8279_driver_t *d,uc8279_io_t io,uint8_t *base){memset(d,0,sizeof(*d));d->io=io;d->baseline=base;}
void uc8279_invalidate(uc8279_driver_t *d){d->initialized=false;d->baseline_valid=false;}
/* These suites inject driver completion/cancellation; real planning and SPI
   are independently covered by display-orientation-test.c. */
uc8279_plan_t uc8279_plan(const uc8279_driver_t *d,const uint8_t *pixels,size_t n){
    assert(d&&pixels&&n==CB_FRAME_BYTES);
    return (uc8279_plan_t){.mode=UC8279_FULL,.needs_init=!d->initialized,.changed_bytes=-1};
}
bool uc8279_prepare_retained(uc8279_driver_t *d){(void)d;assert(false);return false;}
bool uc8279_sleep(uc8279_driver_t *d){(void)d;return true;}
uc8279_result_t uc8279_display(uc8279_driver_t *d,const uint8_t *pixels,size_t n){
    (void)d;assert(n==CB_FRAME_BYTES&&!cb_record_active);assert(attempts<8);
    attempt_times[attempts]=cb_now();memcpy(last_frame,pixels,n);frame_for_panel(last_frame);
    if(attempts==0)memcpy(first_frame,last_frame,n);
    attempts++;
    return scenario==6?UC8279_FAILED:UC8279_FULL;
}
static void pure_policy(void){
    cb_connection_tracker_t t={0};
    cb_connection_view_t a={.state=CB_CONNECTION_UNCONFIGURED,.pending=3},b={.state=CB_CONNECTION_ONLINE,.pending=2};
    cb_connection_observe(&t,a,10);assert(!cb_connection_due(&t,1009));assert(cb_connection_due(&t,1010));
    cb_connection_attempt(&t,1010);cb_connection_shown(&t,a);
    cb_connection_observe(&t,a,2000);assert(!cb_connection_due(&t,9000));
    cb_connection_observe(&t,b,2000);assert(!cb_connection_due(&t,6009));assert(cb_connection_due(&t,6010));
    cb_connection_observe(&t,a,3000);assert(!cb_connection_due(&t,9000));
    cb_connection_observe(&t,b,9100);assert(!cb_connection_due(&t,10099));assert(cb_connection_due(&t,10100));
    /* Failure never commits the attempted pixels as displayed. */
    cb_connection_attempt(&t,10100);assert(t.shown.pending==3&&!cb_connection_due(&t,15099));assert(cb_connection_due(&t,15100));
    uint8_t pixels[CB_FRAME_BYTES],previous[1848];unsigned distinct=0;
    for(unsigned s=0;s<6;s++)for(unsigned p=0;p<5;p++){
        memset(pixels,0x55,sizeof(pixels));cb_connection_frame(pixels,(cb_connection_view_t){.state=(cb_connection_state_t)s,.pending=p});
        for(unsigned i=98*66;i<sizeof(pixels);i++)assert(pixels[i]==0x55);
        if(s||p)assert((memcmp(previous,pixels+28*66,sizeof(previous))!=0)==(s==2&&p==0)); /* Wi-Fi association only; receipt/pending no longer occupy the status row. */
        memcpy(previous,pixels+28*66,sizeof(previous));distinct++;
    }
    assert(distinct==30);
    cb_connection_view_t home={.pending=0,.recording_ready=true};
    cb_home_frame(pixels,home);memcpy(first_frame,pixels,sizeof(pixels));
    home.toggle=true;cb_home_frame(pixels,home);assert(!memcmp(first_frame,pixels,sizeof(pixels))); /* Quiet home has no persistent recording instructions in either mode. */
    home.pending=3;cb_home_frame(pixels,home);memcpy(last_frame,pixels,sizeof(pixels));assert(memcmp(first_frame,pixels,sizeof(pixels)));
    home.recording_ready=false;cb_home_frame(pixels,home);assert(memcmp(last_frame,pixels,sizeof(pixels)));
    for(unsigned i=0;i<1848;i++)assert(pixels[i]==0xff); /* local strip is independent */
    bool has_navigation_hint=false;for(unsigned i=680*66;i<sizeof(pixels);i++)if(pixels[i]!=0xff)has_navigation_hint=true;assert(has_navigation_hint); /* The full-height home card has a visible outline. */
    uint8_t *guard=malloc(CB_FRAME_BYTES+2);assert(guard);
    for(unsigned kind=CB_INSPIRATION;kind<=CB_THINKING;kind++){
        for(unsigned variant=0;variant<4;variant++){
            memset(guard,0x5a,CB_FRAME_BYTES+2);
            cb_connection_view_t local={.pending=variant==2?3:0,.recording_ready=variant!=3,.toggle=variant==1};
            cb_builtin_frame(guard+1,(cb_page_kind_t)kind,local);
            assert(guard[0]==0x5a&&guard[CB_FRAME_BYTES+1]==0x5a);
            for(unsigned i=0;i<1848;i++)assert(guard[i+1]==0xff);
            if(variant>1)assert(memcmp(previous,guard+1+568*66,sizeof(previous)));
            else if(variant==1)assert(!memcmp(previous,guard+1+568*66,sizeof(previous)));
            memcpy(previous,guard+1+568*66,sizeof(previous));
        }
    }
    memset(guard,0x5a,CB_FRAME_BYTES+2);
    cb_builtin_frame(guard+1,CB_AI,home);
    assert(guard[0]==0x5a&&guard[CB_FRAME_BYTES+1]==0x5a);
    unsigned ink=0;for(unsigned i=98*66;i<680*66;i++)if(guard[i+1]!=0xff)ink++;
    assert(ink>100); /* The AI empty page must decode completely, not stop on a zero RLE count. */
    free(guard);
}
static void run_display(void){if(!setjmp(finished))cb_display_task(NULL);}
int main(int argc,char **argv){
    assert(argc==2);
    if(!strcmp(argv[1],"policy")){pure_policy();puts("PASS connection feedback: policy debounce/rate/unchanged/failure + 30 strips preserve body + local home variants");return 0;}
    const char *names[]={"startup","storage-unknown","debounce","recording-priority","preserve-canvas","navigation-priority","refresh-failure","full-recovery-home","return-home","offline-inspiration","offline-thinking","offline-preserve","offline-full-recovery","shutdown-before"};
    scenario=-1;for(unsigned i=0;i<14;i++)if(!strcmp(argv[1],names[i]))scenario=(int)i;assert(scenario>=0);
    cb_safe=true;cb_memory_ok=true;cb_storage_ready=scenario!=1;cb_pending=3;cb_record_active=scenario==3;
    if(scenario==8){strcpy(cb_notice,"OUTBOX FULL");cb_display_requested=-2;}
    if(scenario>=9){cb_selected=(scenario==10||scenario==12)?CB_BUILTIN_THINKING:CB_BUILTIN_INSPIRATION;cb_display_requested=cb_selected;}
    if(scenario==4||scenario==5){
        cb_bundle.count=2;strcpy(cb_bundle.revision,"shown-revision");
        for(unsigned i=0;i<2;i++){snprintf(cb_bundle.pages[i].id,CB_ID,"frame-%u",i);cb_bundle.pages[i].page=CB_THINKING;cb_bundle.pages[i].detail=(int)i;strcpy(cb_bundle.pages[i].context.kind,"reply");snprintf(cb_bundle.pages[i].context.thread_id,CB_ID,"thread-%u",i);}
        cb_selected=0;cb_display_requested=0;
    }
    run_display();
    assert(!cb_display_busy);
    if(scenario==13){assert(attempts==0&&!cb_display_valid&&!cb_display_context_valid&&!fault&&errors==0&&cb_display_requested==CB_BUILTIN_INSPIRATION);free(baseline);free(frame);free(canvas);puts("PASS shutdown prevents new display attempts");return 0;}
    if(scenario>=9){
        assert(attempts==(scenario==11?2u:1u)&&reads==0);
        cb_page_kind_t shown=(scenario==10||scenario==12)?CB_THINKING:CB_INSPIRATION;
        assert(cb_displayed.page==shown&&canvas_builtin==shown&&canvas_local);
        assert(!cb_display_valid&&!cb_display_context_valid&&!cb_displayed.id[0]&&!cb_displayed.thread_id[0]&&!cb_displayed.message_id[0]&&!cb_display_revision[0]);
        assert(!cb_displayed.context.kind[0]&&!cb_displayed.context.frame_id[0]&&!cb_displayed.context.thread_id[0]);
        uint8_t expected[CB_FRAME_BYTES];cb_builtin_frame(expected,shown,(cb_connection_view_t){.pending=0,.recording_ready=true});
        cb_status_bar_compact(expected,net,0,0);assert(!memcmp(expected+32*66,last_frame+32*66,694*66));
        if(scenario==11){assert(cb_selected==CB_BUILTIN_THINKING&&!memcmp(first_frame+32*66,last_frame+32*66,694*66));}
        if(scenario==12){assert(cb_pending==2&&attempts==1);}
    }
    else if(scenario==2){assert(attempts==2&&attempt_times[1]-attempt_times[0]>=5000&&attempt_times[1]>=6000);}
    else if(scenario==7){assert(attempts==1&&cb_pending==2);}
    else if(scenario==8){assert(attempts==2&&cb_pending==2&&!cb_display_valid&&!cb_display_context_valid&&!cb_displayed.id[0]);assert(memcmp(first_frame+1848,last_frame+1848,CB_FRAME_BYTES-1848));}
    else if(scenario==3){assert(attempts==1&&attempt_times[0]>=4000);}
    else if(scenario==4||scenario==5){
        assert(attempts==2&&cb_display_context_valid&&cb_display_valid&&cb_selected==1);
        if(scenario==4){
            assert(reads==1&&!strcmp(cb_displayed.id,"frame-0")&&!strcmp(cb_displayed.context.thread_id,"thread-0")&&!strcmp(cb_display_revision,"shown-revision"));
            assert(!memcmp(first_frame+32*66,last_frame+32*66,694*66));
        }else{
            assert(reads==2&&!strcmp(cb_displayed.id,"frame-1")&&!strcmp(cb_display_revision,"new-unshown-revision"));
            assert(!connection.attempted); /* navigation won over a simultaneously due status refresh */
        }
    }else assert(attempts==1&&attempt_times[0]>=1000);
    if(scenario<4){assert(!cb_display_valid&&!cb_display_context_valid&&!cb_displayed.id[0]&&cb_selected==-1);}
    if(scenario==6){assert(fault&&errors==1&&!cb_display_valid&&!connection.displayed);}
    else{assert(!fault&&errors==0);uint8_t strip[CB_FRAME_BYTES];memset(strip,0xff,sizeof(strip));cb_connection_frame(strip,(cb_connection_view_t){.state=net,.pending=scenario==1?4:0});cb_status_bar_compact(strip,net,scenario==1?4:0,0);assert(!memcmp(strip+726*66,last_frame+726*66,66*66));}
    cb_display_off();free(baseline);free(frame);free(canvas);
    printf("PASS connection display: %s\n",argv[1]);return 0;
}

int spi_device_acquire_bus(spi_device_handle_t handle,uint32_t timeout){(void)handle;(void)timeout;return ESP_OK;}
void spi_device_release_bus(spi_device_handle_t handle){(void)handle;}
