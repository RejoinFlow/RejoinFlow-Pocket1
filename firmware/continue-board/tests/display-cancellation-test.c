void cb_management_record_complete_locked(void){}
void cb_recording_indicator_error(void);
void cb_management_shown_locked(const char *notice){(void)notice;}
#define CB_NO_TF
#include "../main/shared_spi.c"
#include "../main/display.c"
bool cb_cache_legacy_tabs_locked(void){return false;}
#include <stdio.h>
#include <setjmp.h>
#include <assert.h>
atomic_bool cb_reconfiguring;

enum scenario { CANCEL_FAST, CANCEL_ACTIVE, IO_FAILURE, DEADLINE_FAILURE, BUSY_FAILURE, CANCEL_CLEANUP_FAILURE, IO_CLEANUP_FAILURE, SHUTDOWN_FAST, SHUTDOWN_ACTIVE };
static enum scenario scenario;
static jmp_buf finished;
static uint64_t clock_ms;
static unsigned loops,attempts,tx_calls,off_calls,error_indications;
static bool shutting_down;
static bool resumed_after_cancel,first_fault,first_safe,first_display_valid,first_context_valid;
static int first_request;
static char reported_error[160];
SemaphoreHandle_t cb_lock,cb_fs_lock,cb_hw_lock;
atomic_bool cb_record_active,cb_record_stop,cb_display_busy,cb_safe,cb_storage_ready,cb_memory_ok;
cb_mode_t cb_mode;
atomic_uint cb_pending;
cb_connection_state_t cb_network_connection_state(void){return CB_CONNECTION_UNCONFIGURED;}
cb_bundle_t cb_bundle;
cb_page_t cb_displayed;
char cb_display_revision[CB_REVISION],cb_notice[40];
bool cb_display_valid,cb_display_context_valid;
int cb_selected=-1,cb_display_requested=-2;

bool cb_power_shutting_down(void){return shutting_down;}
uint64_t cb_now(void){return clock_ms;}
void cb_recording_indicator_error(void){
    assert(cb_safe&&!cb_record_active&&!powered&&!spi&&!bus_ready);error_indications++;
}
void cb_error(const char *s){snprintf(reported_error,sizeof(reported_error),"%s",s);}
bool cb_pin(int pin,int level){(void)pin;(void)level;return true;}
bool cb_rail(unsigned rail,bool on){
    assert(rail==2);
    if(!on){off_calls++;if(attempts&&(scenario==CANCEL_CLEANUP_FAILURE||scenario==IO_CLEANUP_FAILURE))return false;}
    return true;
}
bool cb_frame_read(int index,uint8_t *out){(void)index;(void)out;assert(false);return false;}
void *heap_caps_malloc(size_t n,unsigned caps){(void)caps;return malloc(n);}
void vTaskDelete(void *task){(void)task;assert(false);}
void vTaskDelay(uint32_t ticks){
    clock_ms+=ticks;
    if(ticks!=20)return;
    loops++;
    if(loops==2){
        first_fault=fault;first_safe=cb_safe;first_request=cb_display_requested;
        first_display_valid=cb_display_valid;first_context_valid=cb_display_context_valid;
        if(scenario==CANCEL_ACTIVE)cb_record_active=false;
        if(scenario==SHUTDOWN_ACTIVE)shutting_down=false;
    }
    if(loops==3)longjmp(finished,1);
}
esp_err_t gpio_config(const gpio_config_t *c){(void)c;return ESP_OK;}
esp_err_t gpio_set_level(int pin,uint32_t level){(void)pin;(void)level;return ESP_OK;}
int gpio_get_level(int pin){assert(pin==HT_GPIO_EPD_BUSY);return scenario==BUSY_FAILURE?0:1;}
esp_err_t gpio_set_direction(int pin,gpio_mode_t mode){(void)pin;(void)mode;return ESP_OK;}
int spi_bus_initialize(int h,const spi_bus_config_t *c,int dma){assert(h==SPI2_HOST&&c->max_transfer_sz==4096&&dma==SPI_DMA_CH_AUTO);return ESP_OK;}
int spi_bus_add_device(int h,const spi_device_interface_config_t *c,spi_device_handle_t *out){assert(h==SPI2_HOST&&c->clock_speed_hz==1000000&&c->mode==0);*out=(void *)1;return ESP_OK;}
int spi_bus_remove_device(spi_device_handle_t h){assert(h);return ESP_OK;}
int spi_bus_free(int h){assert(h==SPI2_HOST);return ESP_OK;}
int spi_device_polling_transmit(spi_device_handle_t h,spi_transaction_t *t){assert(h&&t->length<=512);tx_calls++;return (scenario==IO_FAILURE||scenario==IO_CLEANUP_FAILURE)?ESP_FAIL:ESP_OK;}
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
uc8279_result_t uc8279_display(uc8279_driver_t *d,const uint8_t *p,size_t n){
    assert(p&&n==CB_FRAME_BYTES);attempts++;uint8_t command=0x12;
    if(attempts==2){
        assert(!strcmp(cb_notice,"OUTBOX FULL"));
        assert(d->io.write(d->io.context,false,&command,1));
        return UC8279_FULL;
    }
    /* A full queue publishes the newer notice while the display still owns
       its hardware lock. The real recorder's fast failure does not take it. */
    strcpy(cb_notice,"OUTBOX FULL");cb_display_requested=-2;
    if(scenario==CANCEL_FAST||scenario==CANCEL_ACTIVE){
        cb_record_active=true;
        assert(d->io.write(d->io.context,false,&command,1));
        if(scenario!=CANCEL_ACTIVE)cb_record_active=false;
        /* Simulate a later callback after the recorder already finished. */
        resumed_after_cancel=d->io.write(d->io.context,false,&command,1);
        d->initialized=true;return UC8279_FULL;
    }else if(scenario==SHUTDOWN_FAST||scenario==SHUTDOWN_ACTIVE||scenario==CANCEL_CLEANUP_FAILURE){
        shutting_down=true;
        if(scenario==CANCEL_CLEANUP_FAILURE){
            cb_safe=false;assert(!d->io.write(d->io.context,false,&command,1));
        }else{
            /* A controlled shutdown must finish the operation already holding
               the hardware lock; no next frame is admitted until released. */
            assert(d->io.write(d->io.context,false,&command,1));
            if(scenario!=SHUTDOWN_ACTIVE)shutting_down=false;
            resumed_after_cancel=d->io.write(d->io.context,false,&command,1);
            d->initialized=true;return UC8279_FULL;
        }
    }else if(scenario==DEADLINE_FAILURE){
        clock_ms=deadline;assert(d->io.busy(d->io.context)<0);
    }else if(scenario==BUSY_FAILURE){
        assert(d->io.busy(d->io.context)==0);clock_ms+=30000;
    }else{
        assert(!d->io.write(d->io.context,false,&command,1));
    }
    return UC8279_FAILED;
}
#define CHECK(x) do { if(!(x)){fprintf(stderr,"FAIL %s: %s\n",argv[1],#x);return 2;} } while(0)
int main(int argc,char **argv){
    if(argc!=2)return 3;
    if(!strcmp(argv[1],"cancel-fast"))scenario=CANCEL_FAST;
    else if(!strcmp(argv[1],"cancel-active"))scenario=CANCEL_ACTIVE;
    else if(!strcmp(argv[1],"io-failure"))scenario=IO_FAILURE;
    else if(!strcmp(argv[1],"deadline-failure"))scenario=DEADLINE_FAILURE;
    else if(!strcmp(argv[1],"busy-failure"))scenario=BUSY_FAILURE;
    else if(!strcmp(argv[1],"cancel-cleanup-failure"))scenario=CANCEL_CLEANUP_FAILURE;
    else if(!strcmp(argv[1],"io-cleanup-failure"))scenario=IO_CLEANUP_FAILURE;
    else if(!strcmp(argv[1],"shutdown-fast"))scenario=SHUTDOWN_FAST;
    else if(!strcmp(argv[1],"shutdown-active"))scenario=SHUTDOWN_ACTIVE;
    else return 3;
    cb_safe=true;strcpy(cb_notice,"SAVED ON DEVICE");
    if(!setjmp(finished))cb_display_task(NULL);
    printf("TRACE %s: firstFault=%d resumedAfterCancel=%d attempts=%u pendingRequest=%d\n",argv[1],first_fault,resumed_after_cancel,attempts,cb_display_requested);
    CHECK(!first_display_valid&&!first_context_valid);
    CHECK(first_request==-2); /* The newer no-bundle notice survives cleanup. */
    CHECK(!cb_display_busy);
    if(scenario==CANCEL_FAST||scenario==CANCEL_ACTIVE||scenario==SHUTDOWN_FAST||scenario==SHUTDOWN_ACTIVE)CHECK(off_calls==1);else CHECK(off_calls>=2);
    if(scenario==CANCEL_FAST||scenario==CANCEL_ACTIVE||scenario==SHUTDOWN_FAST||scenario==SHUTDOWN_ACTIVE){
        CHECK(resumed_after_cancel);
        CHECK(!first_fault&&first_safe&&!fault&&cb_safe);
        CHECK(attempts==2&&cb_display_requested==-1);
        CHECK(!cb_display_valid&&!cb_display_context_valid); /* local frame remains unconfirmed */
        CHECK(!reported_error[0]&&error_indications==0);
    }else{
        CHECK(first_fault&&fault&&attempts==1&&cb_display_requested==-2);
        if(scenario==CANCEL_CLEANUP_FAILURE||scenario==IO_CLEANUP_FAILURE){
            CHECK(!first_safe&&!cb_safe&&error_indications==0);
            CHECK(!strcmp(reported_error,"EPD cleanup unverified; remove all board power"));
        }else{
            CHECK(first_safe&&cb_safe&&error_indications==1);
            CHECK(!strcmp(reported_error,"EPD update failed; screen unconfirmed until reboot"));
        }
    }
    free(baseline);free(frame);free(canvas);
    printf("PASS isolated display: %s\n",argv[1]);return 0;
}

int spi_device_acquire_bus(spi_device_handle_t handle,uint32_t timeout){(void)handle;(void)timeout;return ESP_OK;}
void spi_device_release_bus(spi_device_handle_t handle){(void)handle;}

atomic_bool cb_rec_pressed;
