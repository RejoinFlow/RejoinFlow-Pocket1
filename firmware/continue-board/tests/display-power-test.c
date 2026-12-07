void cb_management_record_complete_locked(void){}
/* Real business adapter + real UC8279 driver; synthetic time and electrical
 * callbacks. These tests prove command ordering only, never actual rail voltage. */
void cb_recording_indicator_error(void);
void cb_management_shown_locked(const char *notice){(void)notice;}
#define CB_NO_TF
#include "../main/shared_spi.c"
#include "../main/display.c"
bool cb_cache_legacy_tabs_locked(void){return false;}
#include <assert.h>
atomic_bool cb_reconfiguring;
#include <setjmp.h>
#include <stdio.h>

enum scenario { PARK, SHUTDOWN_ACTIVE, SHUTDOWN_IDLE, POF_FAILURE, POF_TIMEOUT,
    PON_FAILURE, SLEEP_FAILURE, SLEEP_TIMEOUT, TURNOVER_SLOW, DEADLINE_POF, UPDATE_PREPARE, UPDATE_COMPLETE, UPDATE_FAILURE, HARDWARE_REFRESH,
    SHUTDOWN_FRAME, SHUTDOWN_FRAME_TIMEOUT, SHUTDOWN_FRAME_RESTORE, SHUTDOWN_FRAME_CUSTOM,
    SHUTDOWN_FRAME_CUSTOM_BAD, SHUTDOWN_FRAME_GENERIC, SHUTDOWN_FRAME_UNPAIRED, SHUTDOWN_FRAME_WRONG_ROLE,
    STARTUP_FRAME, STARTUP_FRAME_INPUT, STARTUP_FRAME_SPI_FAIL,
    IDLE_SLEEP_RECOVER, IDLE_SLEEP_BUSY, IDLE_SLEEP_UNSAFE_PARK, IDLE_SLEEP_RECOVERY_WAVE_FAIL,
    IDLE_SLEEP_NEWER_WAKE };
static enum scenario scenario;
static jmp_buf done;
static uint64_t clock_ms,busy_until;
static unsigned loops,refreshes,pons,pofs,sleeps,rail_ons,rail_offs,resets;
static unsigned events[1024],event_count;
static int levels[64];
static bool shutting_down,fail_sleep,force_busy,cleanup_called;
static bool fail_park,sleep_recovery_wave_fail;
static char error[160];
SemaphoreHandle_t cb_lock,cb_fs_lock,cb_hw_lock;
atomic_bool cb_record_active,cb_record_stop,cb_display_busy,cb_safe,cb_storage_ready,cb_memory_ok;
cb_mode_t cb_mode;
atomic_uint cb_pending;
cb_bundle_t cb_bundle;
cb_page_t cb_displayed;
char cb_display_revision[CB_REVISION],cb_notice[40];
bool cb_display_valid,cb_display_context_valid;
int cb_selected=CB_BUILTIN_HOME,cb_display_requested=CB_BUILTIN_HOME;
static void event(unsigned code){assert(event_count<1024);events[event_count++]=code;}
bool cb_power_shutting_down(void){return shutting_down;}
uint64_t cb_now(void){return clock_ms;}
cb_connection_state_t cb_network_connection_state(void){return CB_CONNECTION_UNCONFIGURED;}
void cb_recording_indicator_error(void){assert(!powered&&!spi&&!bus_ready);}
void cb_error(const char *message){snprintf(error,sizeof(error),"%s",message);}
bool cb_pin(int pin,int value){
    levels[pin]=value;
    if(!value)event(1000+pin);
    return !(fail_park&&pin==HT_GPIO_EPD_RES&&!value);
}
bool cb_rail(unsigned rail,bool on){assert(rail==2);if(on)rail_ons++;else{rail_offs++;event(800);}return true;}
#ifdef CB_BOARD_V3_NON_TOUCH
static unsigned shutdown_theme_reads;
bool cb_network_owner(char out[65]){
    bool paired=scenario>=SHUTDOWN_FRAME_CUSTOM&&scenario!=SHUTDOWN_FRAME_UNPAIRED;
    memset(out,'a',64);out[64]='\0';
    if(!paired)out[0]='\0';
    return paired;
}
#endif
bool cb_frame_read(int index,uint8_t *out){
#ifdef CB_BOARD_V3_NON_TOUCH
    if(scenario==SHUTDOWN_FRAME_CUSTOM||scenario==SHUTDOWN_FRAME_CUSTOM_BAD){
        assert(shutting_down&&index==1);
        shutdown_theme_reads++;
        memset(out,0x5a,CB_FRAME_BYTES);
        return scenario==SHUTDOWN_FRAME_CUSTOM;
    }
#endif
    (void)index;(void)out;assert(false);return false;
}
void *heap_caps_malloc(size_t n,unsigned caps){(void)caps;return malloc(n);}
void vTaskDelete(void *arg){(void)arg;assert(false);}
static void cleanup(bool success){
    unsigned before=event_count,old_sleep=sleeps;
    uint64_t original_deadline=deadline,started=clock_ms;
    cb_display_off();cleanup_called=true;
    assert(deadline==original_deadline); /* A budget rollover must not inherit 5 s. */
    assert(!powered&&!spi&&!bus_ready&&!driver.initialized&&!driver.baseline_valid);
    unsigned removed=0,free_bus=0,off=0;
    for(unsigned i=before;i<event_count;i++){
        if(events[i]==700)removed=i;
        if(events[i]==701)free_bus=i;
        if(events[i]==800)off=i;
    }
    assert(removed>=before&&free_bus>removed&&off>free_bus);
    const int pins[]={HT_GPIO_EPD_CS_N,HT_GPIO_EPD_DC,HT_GPIO_EPD_RES,HT_GPIO_SPI_MOSI,HT_GPIO_SPI_SCLK};
    for(unsigned p=0;p<sizeof(pins)/sizeof(*pins);p++){
        bool found=false;for(unsigned i=free_bus+1;i<off;i++)if(events[i]==1000u+(unsigned)pins[p])found=true;
        assert(found&&levels[pins[p]]==0);
    }
#ifndef CB_BOARD_V3_NON_TOUCH
    assert(levels[HT_GPIO_FLASH_CS_N]==1);
#endif
    assert(levels[HT_GPIO_TF_CS_N]==1);
    if(success)assert(sleeps==old_sleep+1&&events[before]==0x07&&!fault&&cb_safe);
    else assert(fault&&cb_safe&&!cb_display_valid&&!cb_display_context_valid);
    if(scenario==SLEEP_TIMEOUT)assert(clock_ms-started==5000&&sleeps==old_sleep);
}
#ifdef CB_BOARD_V3_NON_TOUCH
static bool shutdown_ink_at(const uint8_t *pixels,unsigned x,unsigned y){
    return !(pixels[y*66+x/8]&(0x80u>>(x%8)));
}
static unsigned shutdown_ink(const uint8_t *pixels,unsigned left,unsigned top,unsigned right,unsigned bottom){
    unsigned ink=0;
    for(unsigned y=top;y<bottom;y++)for(unsigned x=left;x<right;x++)ink+=shutdown_ink_at(pixels,x,y);
    return ink;
}
static void assert_power_cover_frame(bool booting){
    static uint8_t pixels[CB_FRAME_BYTES];
    memcpy(pixels,frame,sizeof(pixels));
    frame_for_panel(pixels);

    assert(!shutdown_ink(pixels,0,0,528,40));
    assert(shutdown_ink(pixels,48,85,472,135)>300); /* Power state. */
    assert((shutdown_ink(pixels,48,142,472,173)>100)==!booting);
    assert(shutdown_ink(pixels,167,225,361,519)>2400); /* V3 silhouette. */
    assert(shutdown_ink(pixels,384,188,512,279)>250); /* Power controls. */
    assert(shutdown_ink(pixels,40,429,140,482)>120); /* Action instruction. */
    assert(shutdown_ink(pixels,40,332,140,410)>140); /* REC. */
    assert(shutdown_ink(pixels,384,281,512,396)>200); /* Page controls. */
    assert(shutdown_ink_at(pixels,305,210)&&shutdown_ink_at(pixels,365,199)); /* Regional power bracket. */
    assert(shutdown_ink_at(pixels,167,342)&&!shutdown_ink_at(pixels,169,315)); /* Left REC and recess. */
    assert(shutdown_ink_at(pixels,368,289)&&shutdown_ink_at(pixels,368,320)); /* Two right keys. */
    assert(shutdown_ink_at(pixels,146,268)&&shutdown_ink_at(pixels,313,533)); /* TF and USB-C details. */
    assert(shutdown_ink_at(pixels,260,498)&&shutdown_ink_at(pixels,263,508)&&!shutdown_ink_at(pixels,263,517));
    for(unsigned x=187;x<=211;x+=8)assert(shutdown_ink_at(pixels,x,534)); /* Bottom dock contacts. */
    assert(shutdown_ink(pixels,368,525,526,546)>60); /* USB-C label. */
    assert(shutdown_ink(pixels,48,581,272,730)>500); /* Phone download and setup. */
    assert(!shutdown_ink(pixels,296,576,468,588)); /* QR quiet zone. */
    assert(shutdown_ink(pixels,316,596,449,728)>2000);
    assert(shutdown_ink(pixels,48,751,340,782)>150); /* Printed website. */

    const char *preview=getenv(booting?"CB_POWER_BOOT_PREVIEW":"CB_SHUTDOWN_PREVIEW");
    if(!preview)return;
    FILE *out=fopen(preview,"wb");assert(out);
    fprintf(out,"P5\n528 792\n255\n");
    for(unsigned y=0;y<792;y++)for(unsigned x=0;x<528;x++)fputc(shutdown_ink_at(pixels,x,y)?0:255,out);
    assert(!fclose(out));
}
static void assert_default_shutdown_frame(void){assert_power_cover_frame(false);}
static void shutdown_frame_steps(void){
    if(loops==1)return;
    if(loops==2){
        assert(!fault&&powered&&refreshes==3&&!shutdown_frame_shown);
        if(scenario>=SHUTDOWN_FRAME_CUSTOM){
            cb_bundle.count=2;
            cb_bundle.pages[0]=(cb_page_t){.id="home",.page=CB_HOME,.detail=-1,.appearance=CB_THEME_IMAGE};
            cb_bundle.pages[1]=(cb_page_t){.page=CB_HOME,.detail=-1,.appearance=CB_THEME_COVER|CB_THEME_IMAGE};
            strcpy(cb_bundle.pages[1].id,scenario==SHUTDOWN_FRAME_GENERIC?"desk-standby":CB_SHUTDOWN_ARTWORK_FRAME_ID);
            if(scenario==SHUTDOWN_FRAME_WRONG_ROLE)cb_bundle.pages[1].appearance=CB_THEME_IMAGE;
        }
        shutting_down=true;
        assert(cb_display_shutdown_request()&&cb_display_shutdown_pending());
        if(scenario==SHUTDOWN_FRAME_TIMEOUT)force_busy=true;
        return;
    }
    if(loops==3){
        assert(!cb_display_shutdown_pending()&&shutting_down);
        if(scenario==SHUTDOWN_FRAME_TIMEOUT){
            assert(!shutdown_frame_shown&&fault&&cb_safe&&refreshes==3);
            assert(clock_ms-shutdown_frame_until==20);
            cleanup(false);
        }else{
            assert(shutdown_frame_shown&&!fault&&refreshes==4);
            assert(shutdown_theme_reads==(unsigned)(scenario==SHUTDOWN_FRAME_CUSTOM||scenario==SHUTDOWN_FRAME_CUSTOM_BAD));
            if(scenario==SHUTDOWN_FRAME_CUSTOM){
                /* 0x5a is invariant under the V3 bit order. Every art pixel
                   above the reserved footer must survive the shutdown cue. */
                for(unsigned i=0;i<736*66;i++)assert(frame[i]==0x5a);
                unsigned cue_ink=0;
                for(unsigned y=736;y<792;y++){
                    assert(frame[y*66]==0xff&&frame[y*66+65]==0xff);
                    for(unsigned x=1;x<65;x++)cue_ink+=frame[y*66+x]!=0xff;
                }
                assert(cue_ink>40);
            }else assert_default_shutdown_frame();
            cleanup(true);
            if(scenario==SHUTDOWN_FRAME_RESTORE){
                shutting_down=false;cb_display_shutdown_restore();
                assert(!shutdown_frame_shown&&wake_requested&&!powered);
                return;
            }
        }
    }else{
        assert(loops==4&&scenario==SHUTDOWN_FRAME_RESTORE&&powered&&!fault);
        assert(refreshes==7&&!wake_requested&&!strcmp(last_mode,"gc")&&!strcmp(last_cold_reason,"shutdown"));
        cleanup(true);
    }
    longjmp(done,1);
}
static void idle_sleep_steps(void){
    if(loops==1)return;
    const bool unsafe=scenario==IDLE_SLEEP_UNSAFE_PARK;
    const bool wave_fail=scenario==IDLE_SLEEP_RECOVERY_WAVE_FAIL;
    if(loops==2){
        assert(home_ink&&have_canvas&&powered&&!fault&&driver.baseline_valid&&!driver.analog_on);
        assert(refreshes==3&&pofs==1&&rail_ons==1);
        if(scenario==IDLE_SLEEP_RECOVER){
            card_mounted=card_healthy=true;
            /* Invalid window forces the safe park/recovery path with TF mounted. */
            driver.window_dirty=true;
        }
        fail_sleep=scenario!=IDLE_SLEEP_BUSY;
        force_busy=scenario==IDLE_SLEEP_BUSY;
        fail_park=unsafe;
        clock_ms=input_at+120001;
        return;
    }
    if(loops==3){
        assert(!home_ink&&!oc_ink&&!have_canvas&&!cb_display_valid&&!cb_display_context_valid);
        assert(!powered&&!spi&&!driver.baseline_valid&&!idle_ink_verified);
        assert(refreshes==3&&!strcmp(last_mode,"gc")&&!strcmp(failure_stage,"sleep"));
        assert(cb_safe!=unsafe&&fault==unsafe&&idle_sleep_recovery!=unsafe);
        assert(standby_asleep!=unsafe);
        if(scenario==IDLE_SLEEP_RECOVER){
            assert(bus_ready&&card_mounted&&card_healthy&&rail_offs==1);
            assert(levels[HT_GPIO_EPD_CS_N]==1&&!levels[HT_GPIO_EPD_RES]&&!levels[HT_GPIO_EPD_DC]);
        }
        assert(sleeps==(unsigned)(scenario!=IDLE_SLEEP_BUSY));
        fail_sleep=force_busy=fail_park=false;
        /* A background request cannot turn a parked failure into a waveform. */
        cb_display_requested=CB_BUILTIN_INSPIRATION;
        return;
    }
    if(loops==4){
        assert(refreshes==3&&!powered&&!wake_requested&&!home_ink);
        sleep_recovery_wave_fail=wave_fail;
        assert(cb_display_activity()!=unsafe);
        cb_display_requested=-1; /* Only repaint current selection after this wake. */
        return;
    }
    if(scenario==IDLE_SLEEP_NEWER_WAKE){
        if(loops==5){
            assert(!powered&&!fault&&cb_safe&&!home_ink&&idle_sleep_recovery&&refreshes==5);
            assert(wake_requested&&cb_display_requested==CB_BUILTIN_INSPIRATION);
            assert(!strcmp(failure_stage,"sleep"));
            return;
        }
        assert(loops==6&&powered&&!fault&&!idle_sleep_recovery&&!wake_requested&&refreshes==8);
        assert(cb_displayed.page==CB_INSPIRATION&&driver.baseline_valid&&!strcmp(failure_stage,"none"));
        longjmp(done,1);
    }
    assert(loops==5);
    if(unsafe){
        assert(fault&&!cb_safe&&refreshes==3&&!powered&&!home_ink);
    }else if(wave_fail){
        assert(fault&&cb_safe&&refreshes==4&&!powered&&!home_ink);
        assert(!strcmp(last_mode,"failed")&&!strcmp(failure_stage,"driver"));
    }else{
        assert(!fault&&cb_safe&&refreshes==6&&powered&&home_ink);
        assert(!idle_sleep_recovery&&!wake_requested&&!standby_asleep&&driver.baseline_valid);
        assert(!strcmp(last_mode,"gc")&&!strcmp(last_cold_reason,"idle")&&!strcmp(failure_stage,"none"));
        if(scenario==IDLE_SLEEP_RECOVER)card_mounted=card_healthy=false;
    }
    longjmp(done,1);
}
static void startup_frame_steps(void){
    if(loops==1){assert(!cb_display_first_refresh_confirmed());return;}
    assert(cb_display_first_refresh_confirmed()&&powered&&!fault);
    if(scenario==STARTUP_FRAME_SPI_FAIL){
        assert(loops==2&&refreshes==3&&rail_ons==2);
        assert(cb_display_requested==-1&&cb_displayed.page==CB_HOME);
        longjmp(done,1);
    }
    if(loops==2){
        assert(refreshes==3&&!cb_display_valid&&!cb_display_context_valid);
        assert(!have_canvas&&cb_display_requested==CB_BUILTIN_HOME);
        assert_power_cover_frame(true);
        if(scenario==STARTUP_FRAME_INPUT){
            cb_selected=cb_display_requested=CB_BUILTIN_INSPIRATION;
            assert(!cb_display_activity()); /* The user's key is ordinary navigation. */
        }
        return;
    }
    if(loops==3&&scenario==STARTUP_FRAME){
        assert(refreshes==3&&!have_canvas&&cb_display_requested==CB_BUILTIN_HOME);
        clock_ms+=STARTUP_GUIDE_HOLD_MS;
        return;
    }
    assert(refreshes==4&&have_canvas&&cb_display_requested==-1);
    if(scenario==STARTUP_FRAME_INPUT)assert(loops==3&&cb_displayed.page==CB_INSPIRATION);
    else assert(loops==4&&cb_displayed.page==CB_HOME);
    longjmp(done,1);
}
#endif
void vTaskDelay(uint32_t ticks){
    clock_ms+=ticks;if(ticks!=20)return;
    if(maintenance_pending){assert(maintenance_poll());return;}
    loops++;
#ifdef CB_BOARD_V3_NON_TOUCH
    if(scenario>=IDLE_SLEEP_RECOVER){idle_sleep_steps();return;}
    if(scenario>=STARTUP_FRAME){startup_frame_steps();return;}
    if(scenario>=SHUTDOWN_FRAME){shutdown_frame_steps();return;}
#endif
    if(loops==1&&scenario>=UPDATE_PREPARE&&scenario<=UPDATE_FAILURE){
        const char *prepare="{\"operationId\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"stage\":\"prepare\"}";
        const char *complete="{\"operationId\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"stage\":\"complete\"}";
        cJSON *reply=cb_display_update_command(scenario==UPDATE_COMPLETE?complete:prepare);
        assert(cJSON_IsTrue(cJSON_GetObjectItem(reply,"shown"))==(scenario!=UPDATE_FAILURE));
        assert(!powered&&!spi&&!bus_ready&&!cb_display_busy);
        if(scenario==UPDATE_FAILURE){assert(fault&&!maintenance_stage&&!cb_reconfiguring);}
        else{
            assert(sleeps==1&&refreshes==3&&maintenance_shown&&maintenance_stage&&cb_reconfiguring);
            cJSON *wrong=cb_display_update_command("{\"operationId\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\",\"stage\":\"cancel\"}");
            assert(cJSON_GetObjectItem(wrong,"error")&&maintenance_stage);cJSON_Delete(wrong);
            unsigned n=refreshes;assert(maintenance_poll()&&refreshes==n);
            clock_ms=maintenance_until;assert(!maintenance_poll()&&!cb_reconfiguring&&cb_display_requested==CB_BUILTIN_HOME);
        }
        cJSON_Delete(reply);longjmp(done,1);
    }
    if(loops==1)return;
    if(loops==2){
        if(scenario==POF_FAILURE||scenario==POF_TIMEOUT||scenario==DEADLINE_POF){
            assert(fault&&!powered&&!driver.baseline_valid&&sleeps==0&&pofs==1&&refreshes==3);
            assert(!strcmp(last_mode,"failed")&&!cb_display_valid&&!cb_display_context_valid);longjmp(done,1);
        }
        assert(!fault&&powered&&driver.initialized&&driver.baseline_valid&&!driver.analog_on&&refreshes==3&&pofs==1);
        if(scenario==HARDWARE_REFRESH){
            uint8_t prior[CB_FRAME_BYTES];memcpy(prior,baseline,sizeof(prior));
            unsigned initial=refreshes;
            assert(diagnostics_refresh(false)==CB_DIAG_APPLIED&&refreshes==initial+2);
            assert(driver.du_since_gc==2&&driver.timings.frame_write_bytes==64);
            assert(!memcmp(prior,baseline,sizeof(prior)));
            driver.du_since_gc=UC8279_MAX_DU-1;
            assert(diagnostics_refresh(false)==CB_DIAG_FULL_REQUIRED&&refreshes==initial+2);
            assert(diagnostics_refresh(true)==CB_DIAG_APPLIED&&refreshes==initial+3);
            assert(driver.du_since_gc==0&&!memcmp(prior,baseline,sizeof(prior)));
            cb_record_active=true;
            assert(diagnostics_refresh(true)==CB_DIAG_BUSY&&refreshes==initial+3);
            cb_record_active=false;
            longjmp(done,1);
        }
        if(scenario==SHUTDOWN_ACTIVE)assert(shutting_down);
        if(scenario==SHUTDOWN_ACTIVE||scenario==SHUTDOWN_IDLE||scenario==SLEEP_FAILURE||scenario==SLEEP_TIMEOUT){
            shutting_down=true;fail_sleep=scenario==SLEEP_FAILURE;force_busy=scenario==SLEEP_TIMEOUT;
            cleanup(scenario==SHUTDOWN_ACTIVE||scenario==SHUTDOWN_IDLE);
            cb_display_requested=CB_BUILTIN_HOME;return;
        }
        if(scenario==TURNOVER_SLOW){driver.activations=24;}
        strcpy(cb_notice,"OUTBOX FULL");cb_display_requested=CB_BUILTIN_HOME;return;
    }
    assert(loops==3);
    if(scenario==SHUTDOWN_ACTIVE||scenario==SHUTDOWN_IDLE||scenario==SLEEP_FAILURE||scenario==SLEEP_TIMEOUT){
        assert(cleanup_called&&refreshes==3&&cb_display_requested==CB_BUILTIN_HOME);longjmp(done,1);
    }
    if(scenario==PON_FAILURE){assert(fault&&!powered&&!driver.baseline_valid&&refreshes==3&&sleeps==0&&pons==2);longjmp(done,1);}
    assert(!fault&&powered&&driver.initialized&&driver.baseline_valid&&!driver.analog_on);
    if(scenario==PARK){assert(refreshes==4&&pons==2&&pofs==2&&rail_ons==1&&resets==1);}
    else {assert(scenario==TURNOVER_SLOW&&refreshes==4&&rail_ons==1&&resets==1&&last_duration_ms>=2000);}
    longjmp(done,1);
}
esp_err_t gpio_config(const gpio_config_t *config){(void)config;return ESP_OK;}
esp_err_t gpio_set_level(int pin,uint32_t value){levels[pin]=value;if(pin==HT_GPIO_EPD_RES&&!value)resets++;return ESP_OK;}
int gpio_get_level(int pin){assert(pin==HT_GPIO_EPD_BUSY);return force_busy||clock_ms<busy_until?0:1;}
esp_err_t gpio_set_direction(int pin,gpio_mode_t mode){(void)pin;(void)mode;return ESP_OK;}
int spi_bus_initialize(int host,const spi_bus_config_t *bus,int dma){(void)bus;assert(host==SPI2_HOST&&dma==SPI_DMA_CH_AUTO);return ESP_OK;}
int spi_bus_add_device(int host,const spi_device_interface_config_t *device,spi_device_handle_t *out){(void)device;assert(host==SPI2_HOST);*out=(void*)1;return ESP_OK;}
int spi_bus_remove_device(spi_device_handle_t handle){assert(handle);event(700);return ESP_OK;}
int spi_bus_free(int host){assert(host==SPI2_HOST);event(701);return ESP_OK;}
int spi_device_polling_transmit(spi_device_handle_t handle,spi_transaction_t *transaction){
    assert(handle&&transaction->length&&transaction->length<=1024*8);
    if(levels[HT_GPIO_EPD_DC])return ESP_OK;
    assert(transaction->length==8);
    uint8_t command=*(const uint8_t*)transaction->tx_buffer;event(command);
    assert((scenario==SHUTDOWN_FRAME_TIMEOUT&&command==0x90)||(!force_busy&&clock_ms>=busy_until));
    if(scenario==STARTUP_FRAME_SPI_FAIL&&rail_ons==1&&command==0x00)return ESP_FAIL;
    if(command==0x04){pons++;if(scenario==PON_FAILURE&&pons==2)return ESP_FAIL;busy_until=clock_ms+10;}
    if(command==0x02){
        pofs++;if(scenario==POF_FAILURE||scenario==UPDATE_FAILURE)return ESP_FAIL;
        if(scenario==POF_TIMEOUT)force_busy=true;
        if(scenario==DEADLINE_POF)clock_ms=deadline;
        busy_until=clock_ms+10;
    }
    if(command==0x07){sleeps++;if(fail_sleep)return ESP_FAIL;}
    if(command==0x12){
        refreshes++;busy_until=clock_ms+(scenario==TURNOVER_SLOW&&loops==2?2000:10);
        if(sleep_recovery_wave_fail)force_busy=true;
        if(scenario==IDLE_SLEEP_NEWER_WAKE&&refreshes==5){
            assert(cb_display_activity());
            cb_display_requested=cb_selected=CB_BUILTIN_INSPIRATION;
        }
        if(scenario==SHUTDOWN_ACTIVE&&refreshes==3){shutting_down=true;busy_until=clock_ms+100;}
    }
    return ESP_OK;
}
int main(int argc,char **argv){
    if(argc!=2)return 3;
    const char *names[]={"park","shutdown-active","shutdown-idle","pof-failure","pof-timeout","pon-failure","sleep-failure","sleep-timeout","turnover-slow","deadline-pof","update-prepare","update-complete","update-failure","hardware-refresh"
#ifdef CB_BOARD_V3_NON_TOUCH
        ,"shutdown-frame","shutdown-frame-timeout","shutdown-frame-restore","shutdown-frame-custom","shutdown-frame-custom-bad",
        "shutdown-frame-generic","shutdown-frame-unpaired","shutdown-frame-wrong-role",
        "startup-frame","startup-frame-input","startup-frame-spi-fail",
        "idle-sleep-recover","idle-sleep-busy","idle-sleep-unsafe-park","idle-sleep-recovery-wave-fail",
        "idle-sleep-newer-wake"
#endif
    };
    bool found=false;for(unsigned i=0;i<sizeof(names)/sizeof(*names);i++)if(!strcmp(names[i],argv[1])){scenario=(enum scenario)i;found=true;}
    if(!found)return 3;
    cb_safe=true;cb_storage_ready=true;cb_memory_ok=true;
    if(!setjmp(done))cb_display_task(scenario>=STARTUP_FRAME&&scenario<=STARTUP_FRAME_SPI_FAIL?(void *)(uintptr_t)1:NULL);
    if(!cleanup_called&&powered)cleanup(true);
    free(baseline);free(frame);free(canvas);
    printf("PASS real display power sequence: %s\n",argv[1]);return 0;
}

int spi_device_acquire_bus(spi_device_handle_t handle,uint32_t timeout){(void)handle;(void)timeout;return ESP_OK;}
void spi_device_release_bus(spi_device_handle_t handle){(void)handle;}

atomic_bool cb_rec_pressed;
