/* Compile the real audio.c against independently fault-injected GPIO/I2S/PMIC.
   No COM port or real device is involved. */
#include "app.h"
#include "driver/gpio.h"
#include "driver/i2s_pdm.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../main/audio.c"

typedef enum {
    NORMAL,STOP_BEFORE_READY,STOP_DURING_POWER_WAIT,STOP_DURING_ENABLE,STOP_WITH_RAIL_OFF_FAIL,
    ALLOC_FAIL,INIT_FAIL,CALLBACK_FAIL,INFO_FAIL,CLOCK_WRONG,RAIL_ON_FAIL,ENABLE_FAIL,
    READ_FAIL,SECOND_READ_OVERFLOW,READ_ODD,READ_TOO_LARGE,READ_OVERFLOW,READ_EMPTY,TIMEOUT_PARTIAL,
    DEADLINE,FULL_60_SECONDS,LED_ENTRY_FAIL,LED_CONFIG_FAIL,LED_ON_SIDE_EFFECT_FAIL,
    LED_OFF_ONCE_FAIL,LED_OFF_STUCK,LED_OFF_READBACK_FAIL,
    DISABLE_FAIL,DELETE_FAIL,PIN_ROUTE_FAIL,CLOCK_IDLE_FAIL,DATA_IDLE_FAIL,RAIL_OFF_FAIL
} fault_t;
static fault_t fault;
static bool enabled,powered,saw_on,off_once_failed,pins_connected;
static int led_level=1,led_mode,led_low_commands;
static int allocations,enables,reads,disables,deletes,clock_idles,data_idles,rail_offs;
static uint64_t now;
static i2s_event_callbacks_t callbacks;
static uint8_t pcm[CB_PCM_BYTES],second[CB_PCM_BYTES];
static size_t stream_limit,stream_read,stream_saved;
static unsigned stream_segments;
static void produce(void);
atomic_bool cb_record_stop,cb_safe,cb_record_active;
void cb_error(const char *s){(void)s;}
static unsigned haptic_starts,haptic_stops,haptic_finishes,haptic_faults,status_wakes;
void cb_network_dictation_status_wake(void){assert(enabled&&powered&&led_level==0);status_wakes++;}
void cb_haptic_recording(bool on){
    if(on){assert(enabled&&powered&&led_level==0&&cb_recording_indicator_active());haptic_starts++;}
    else haptic_stops++;
}
void cb_haptic_finished(bool faulted){
    assert(!enabled&&!powered&&led_level==1&&!cb_recording_indicator_active()&&haptic_stops>haptic_finishes);
    haptic_finishes++;if(faulted)haptic_faults++;
}
void cb_record_ui_capturing(void){assert(enabled&&powered&&led_level==0);}
int xTaskCreate(void (*fn)(void *),const char *name,uint32_t stack,void *arg,unsigned priority,void **handle){(void)fn;(void)name;(void)stack;(void)arg;(void)priority;(void)handle;return 1;}
uint64_t cb_now(void){return now;}
void vTaskDelay(uint32_t ticks){
 if(ticks&&enabled&&ingress_active){produce();return;}
 now+=ticks;if(fault==STOP_DURING_POWER_WAIT||fault==STOP_WITH_RAIL_OFF_FAIL)cb_record_stop=true;
}
bool cb_pin(int pin,int value){
    assert(pin==HT_GPIO_MIC_CLK&&value==0);clock_idles++;pins_connected=false;
    return fault!=CLOCK_IDLE_FAIL;
}
bool cb_rail(unsigned rail,bool on){
    assert(rail==1);
    if(on){if(fault==RAIL_ON_FAIL)return false;powered=true;return true;}
    rail_offs++;if(fault==RAIL_OFF_FAIL||fault==STOP_WITH_RAIL_OFF_FAIL)return false;powered=false;return true;
}
esp_err_t gpio_config(const gpio_config_t *c){
    assert(c->pin_bit_mask==(UINT64_C(1)<<HT_GPIO_REC_LED_N));
    assert(c->mode==GPIO_MODE_INPUT_OUTPUT);
    if(fault==LED_CONFIG_FAIL&&enabled&&!saw_on)return ESP_FAIL;
    led_mode=c->mode;return ESP_OK;
}
esp_err_t gpio_set_level(int pin,uint32_t level){
    assert(pin==HT_GPIO_REC_LED_N&&level<=1);
    if(level==0){
        /* Catch any false illumination before actual capture was enabled. */
        assert(enabled&&powered&&!cb_record_stop);
        led_low_commands++;saw_on=true;led_level=0;
        if(fault==LED_ON_SIDE_EFFECT_FAIL)return ESP_FAIL;
    }else{
        if(fault==LED_ENTRY_FAIL&&!allocations)return ESP_FAIL;
        if(saw_on&&fault==LED_OFF_STUCK)return ESP_FAIL;
        if(saw_on&&fault==LED_OFF_ONCE_FAIL&&!off_once_failed){off_once_failed=true;return ESP_FAIL;}
        led_level=1;
    }
    return ESP_OK;
}
int gpio_get_level(int pin){
    assert(pin==HT_GPIO_REC_LED_N);
    /* Mirrors IDF: without the input buffer, output-only pads read zero. */
    if(!(led_mode&GPIO_MODE_INPUT))return 0;
    if(fault==LED_OFF_READBACK_FAIL&&saw_on&&led_level==1)return 0;
    return led_level;
}
esp_err_t gpio_set_direction(int pin,gpio_mode_t mode){
    assert(pin==HT_GPIO_MIC_DATA&&mode==GPIO_MODE_INPUT);data_idles++;
    return fault==DATA_IDLE_FAIL?ESP_FAIL:ESP_OK;
}
esp_err_t i2s_new_channel(const i2s_chan_config_t *c,i2s_chan_handle_t *tx,i2s_chan_handle_t *rx){
    assert(c->id==I2S_NUM_0&&c->dma_desc_num==16&&c->dma_frame_num==512&&!tx);
    allocations++;if(fault==ALLOC_FAIL)return ESP_FAIL;*rx=(void *)1;return ESP_OK;
}
esp_err_t i2s_channel_init_pdm_rx_mode(i2s_chan_handle_t h,const i2s_pdm_rx_config_t *c){
    assert(h&&(c->clk_cfg.sample_rate_hz==16000)&&c->clk_cfg.dn_sample_mode==I2S_PDM_DSR_16S);
    assert(c->slot_cfg.slot_mask==I2S_PDM_SLOT_LEFT&&c->gpio_cfg.clk==18&&c->gpio_cfg.din==8);
    return fault==INIT_FAIL?ESP_FAIL:ESP_OK;
}
esp_err_t i2s_channel_register_event_callback(i2s_chan_handle_t h,const i2s_event_callbacks_t *c,void *u){
    assert(h&&!u&&c->on_recv&&!c->on_recv_q_ovf);callbacks=*c;return fault==CALLBACK_FAIL?ESP_FAIL:ESP_OK;
}
esp_err_t i2s_channel_get_info(i2s_chan_handle_t h,i2s_chan_info_t *info){
    assert(h);info->bclk_hz=fault==CLOCK_WRONG?1024000:2048000;return fault==INFO_FAIL?ESP_FAIL:ESP_OK;
}
esp_err_t i2s_channel_reconfig_pdm_rx_gpio(i2s_chan_handle_t h,const i2s_pdm_rx_gpio_config_t *p){
    assert(h&&!enabled&&p->clk==18&&p->din==8);
    if(fault==PIN_ROUTE_FAIL)return ESP_FAIL;
    pins_connected=true;return ESP_OK;
}
esp_err_t i2s_channel_enable(i2s_chan_handle_t h){
    assert(h&&powered&&pins_connected);enables++;
    if(fault==ENABLE_FAIL)return ESP_FAIL;
    enabled=true;
    if(fault==STOP_DURING_ENABLE)cb_record_stop=true;
    return ESP_OK;
}
static void produce(void){
    assert(enabled&&powered&&led_level==0&&cb_recording_indicator_active());
    uint8_t data[1024];size_t n=sizeof(data);reads++;now+=32;
    if(stream_limit){
        if(n>stream_limit-stream_read)n=stream_limit-stream_read;
        for(size_t i=0;i<n;i++)data[i]=(uint8_t)((stream_read+i)*37u+11u);
        stream_read+=n;
    }else memset(data,0x39,sizeof(data));
    if(fault==READ_ODD)n=1;
    if(fault==READ_TOO_LARGE)n=1026;
    if(fault==TIMEOUT_PARTIAL)n=512;
    if(fault==READ_FAIL||fault==READ_OVERFLOW||(fault==SECOND_READ_OVERFLOW&&reads==2))n=0;
    if(fault!=READ_EMPTY){i2s_event_data_t e={.dma_buf=data,.size=n};callbacks.on_recv((void*)1,&e,NULL);}
    if(stream_limit){if(stream_read==stream_limit)cb_record_stop=true;}
    else if(fault!=FULL_60_SECONDS&&fault!=SECOND_READ_OVERFLOW)cb_record_stop=true;
    if(fault==DEADLINE)now+=CB_MAX_MS;
}
/* No copy from the SDK's temporary pointer queue is allowed in production. */
esp_err_t i2s_channel_read(i2s_chan_handle_t h,void *p,size_t n,size_t *got,uint32_t ms){
 (void)h;(void)p;(void)n;(void)got;(void)ms;assert(!"blocking DMA read used");return ESP_FAIL;
}
esp_err_t i2s_channel_disable(i2s_chan_handle_t h){
    assert(h&&enabled);disables++;
    /* OFF must precede all slower resource cleanup. A broken pad is still tried. */
    if(fault!=LED_OFF_STUCK)assert(led_level==1);
    if(fault==DISABLE_FAIL)return ESP_FAIL;
    enabled=false;return ESP_OK;
}
esp_err_t i2s_del_channel(i2s_chan_handle_t h){
    assert(h);deletes++;return fault==DELETE_FAIL?ESP_FAIL:ESP_OK;
}
static void reset(fault_t f){
    if(reserved_rx){fault=NORMAL;assert(i2s_del_channel(reserved_rx)==ESP_OK);reserved_rx=NULL;}
    fault=NORMAL;enabled=powered=saw_on=off_once_failed=false;
    assert(cb_recording_indicator(false));
    fault=f;led_low_commands=allocations=enables=reads=disables=deletes=clock_idles=data_idles=rail_offs=0;
    haptic_starts=haptic_stops=haptic_finishes=haptic_faults=status_wakes=0;
    now=0;cb_record_stop=f==STOP_BEFORE_READY;cb_safe=true;memset(&callbacks,0,sizeof(callbacks));
}
static void run(const char *name,fault_t f,bool success,bool illuminated,bool safe){
    reset(f);size_t bytes=99;const char *error="unset";
    bool result=cb_capture(pcm,&bytes,&error);
    assert(result==success);assert(cb_safe==safe);
    assert((led_low_commands>0)==illuminated);
    assert(!cb_recording_indicator_active());
    assert(clock_idles==1&&data_idles==1&&rail_offs==1);
    assert(deletes==(f==INIT_FAIL||f==CALLBACK_FAIL||f==INFO_FAIL||f==CLOCK_WRONG?1:0));
    assert(disables==(enables>0&&f!=ENABLE_FAIL?1:0));
    if(f!=LED_OFF_STUCK)assert(led_level==1);
    if(success){assert(bytes>0&&error==NULL);}
    else assert(error&&error[0]);
    if(f==FULL_60_SECONDS){assert(bytes==CB_PCM_BYTES&&now==CB_MAX_MS+10&&reads==1875);}
    if(f==DEADLINE){assert(bytes==1024&&reads==1&&now>=CB_MAX_MS);}
    if(f==TIMEOUT_PARTIAL)assert(bytes==512);
    if(f==STOP_DURING_POWER_WAIT||f==STOP_BEFORE_READY)assert(enables==0);
    if(f==STOP_DURING_ENABLE)assert(enables==1&&reads==0);
    bool cancelled=f==STOP_BEFORE_READY||f==STOP_DURING_POWER_WAIT||f==STOP_DURING_ENABLE;
    assert(haptic_stops==1&&haptic_starts<=1);
    assert(haptic_finishes==(unsigned)(safe&&!cancelled));
    assert(haptic_faults==(unsigned)(safe&&!cancelled&&!success));
    if(success)assert(haptic_starts==1);
    if(cancelled)assert(haptic_starts==0&&bytes==0&&!strcmp(error,"REC released before capture was ready"));
    if(f==STOP_WITH_RAIL_OFF_FAIL)assert(!haptic_starts&&strstr(error,"shutdown unverified"));
    printf("PASS audio: %s\n",name);
}
static uint8_t *save_segment(uint8_t *data,size_t bytes,bool final,void *unused){
    (void)unused;assert(bytes>0&&bytes<=CB_PCM_BYTES);
    assert(final ? stream_saved+bytes==stream_limit : bytes==CB_PCM_BYTES);
    for(size_t i=0;i<bytes;i++)assert(data[i]==(uint8_t)((stream_saved+i)*37u+11u));
    stream_saved+=bytes;stream_segments++;return data==pcm?second:pcm;
}
static void stream_test(size_t bytes,unsigned segments){
    reset(NORMAL);stream_limit=bytes;stream_read=stream_saved=stream_segments=0;const char *error=NULL;
    assert(cb_capture_stream(pcm,save_segment,NULL,&error,false));assert(!error&&stream_saved==bytes&&stream_segments==segments);
    assert(enables==1&&disables==1&&allocations==1&&deletes==0&&!status_wakes);stream_limit=0;
    assert(haptic_starts==1&&haptic_stops==1&&haptic_finishes==1&&haptic_faults==0);
    puts("PASS continuous audio: exact byte sequence across boundaries, single I2S session, final segment marked");
}
static void dictation_status_test(void){
    reset(NORMAL);stream_limit=1024;stream_read=stream_saved=stream_segments=0;const char *error=NULL;
    assert(cb_capture_stream(pcm,save_segment,NULL,&error,true));
    assert(!error&&status_wakes==1&&stream_saved==1024);stream_limit=0;
    reset(STOP_BEFORE_READY);
    assert(!cb_capture_stream(pcm,save_segment,NULL,&error,true)&&!status_wakes);
    puts("PASS dictation status wakes once after confirmed microphone and indicator, never on cancelled startup");
}
static uint8_t *capacity_stop(uint8_t *data,size_t bytes,bool final,void *unused){
    (void)unused;assert(data==pcm&&bytes==CB_PCM_BYTES&&!final);
    stream_saved+=bytes;stream_segments++;cb_record_stop=true;
    memset(data,0xa6,bytes); /* writer owns buffer after handoff */
    return data;
}
static void capacity_test(void){
    reset(NORMAL);stream_limit=CB_PCM_BYTES+2048;stream_read=stream_saved=stream_segments=0;
    const char *error=NULL;assert(cb_capture_stream(pcm,capacity_stop,NULL,&error,false));
    assert(!error&&stream_segments==1&&stream_saved==CB_PCM_BYTES);
    for(size_t i=0;i<CB_PCM_BYTES;i++)assert(pcm[i]==0xa6);
    assert(disables==1&&deletes==0&&!enabled&&!powered);stream_limit=0;
    puts("PASS full storage: producer stops at committed boundary without overwriting writer-owned PCM");
}
static uint8_t *save_short_segment(uint8_t *data,size_t bytes,bool final,void *context){
    const size_t limit=*(const size_t *)context;
    assert(final&&bytes==limit&&stream_segments==0&&cb_record_stop);
    for(size_t i=0;i<bytes;i++)assert(data[i]==(uint8_t)(i*37u+11u));
    stream_saved=bytes;stream_segments++;
    return data;
}
static void short_capacity_test(void){
    reset(NORMAL);size_t limit=32032;
    stream_limit=64000;stream_read=stream_saved=stream_segments=0;
    const char *error=NULL;
    assert(cb_capture_stream_limited(pcm,limit,save_short_segment,&limit,&error,false));
    assert(!error&&stream_saved==limit&&stream_segments==1&&stream_read>limit);
    assert(!enabled&&!powered&&haptic_finishes==1&&haptic_faults==0);
    stream_limit=0;
    puts("PASS short capacity: exact PCM limit inside a DMA block, only final segment, ordinary capture cleanup");
}
extern unsigned workflow_live_cancels;
static uint8_t *fault_sink(uint8_t *data,size_t bytes,bool final,void *context){
    (void)context;assert(final&&bytes&&workflow_live_cancels==1);stream_saved=bytes;return data;
}
static void fault_stream_test(void){
    reset(SECOND_READ_OVERFLOW);workflow_live_cancels=0;stream_saved=0;const char *error=NULL;
    assert(!cb_capture_stream(pcm,fault_sink,NULL,&error,false));assert(error&&workflow_live_cancels==1&&stream_saved==1024);
    puts("PASS capture fault cancels realtime before final persistence sink; sampled bytes remain owned");
}
static void ingress_tests(void){
 reset(NORMAL);assert(cb_audio_check());
 in_head=in_tail=in_fault=in_blocks=in_high=in_irq_gap=0;max_queue_age=0;
 last_irq=irq_now();ingress_active=true;
 uint8_t block[1024],got[1024];
 /* The task is deliberately not run for 1.6s: the old 512ms DMA queue loses
  * data here. Overwrite the source after every IRQ to prove actual ownership. */
 for(unsigned frame=0;frame<50;frame++){
  memset(block,(int)frame,sizeof(block));now+=32;
  i2s_event_data_t e={.dma_buf=block,.size=sizeof(block)};
  callbacks.on_recv((void*)1,&e,NULL);memset(block,0xee,sizeof(block));
 }
 cb_record_stop=true;
 for(unsigned frame=0;frame<50;frame++){
  assert(ingress_read(got)==1024);for(unsigned i=0;i<1024;i++)assert(got[i]==frame);
 }
 assert(!ingress_read(got)&&!in_fault&&in_blocks==50&&in_high==50&&max_queue_age==1568);
 /* Monotonic counter wrap, capacity boundary, and no overwrite on full. */
 cb_record_stop=false;in_head=in_tail=UINT32_MAX-40;in_fault=0;ingress_active=true;last_irq=irq_now();
 for(unsigned frame=0;frame<129;frame++){
  memset(block,(int)frame,sizeof(block));now+=32;
  i2s_event_data_t e={.dma_buf=block,.size=sizeof(block)};callbacks.on_recv((void*)1,&e,NULL);
 }
 assert(in_fault==1&&in_head-in_tail==128);
 cb_record_stop=true;for(unsigned frame=0;frame<128;frame++){assert(ingress_read(got)==1024);assert(got[0]==frame);}
 assert(!ingress_read(got));
 /* Interrupt stalls, unlike task stalls, must never be hidden. */
 in_head=in_tail=in_fault=0;cb_record_stop=false;ingress_active=true;last_irq=irq_now();now+=100;
 i2s_event_data_t e={.dma_buf=block,.size=sizeof(block)};callbacks.on_recv((void*)1,&e,NULL);
 assert(in_fault==4&&in_head==in_tail);ingress_active=false;
 puts("PASS ISR ownership: 1.6s consumer stall byte-exact, release drains, 128-block full rejects overwrite, counter wrap, IRQ gap fails");
}
int main(void){
    setvbuf(stdout,NULL,_IONBF,0);
    assert(cb_recording_indicator_init());
    ingress_tests();
    reset(NORMAL);assert(cb_audio_check());assert(!enables&&!reads&&!powered&&!saw_on&&deletes==0);
    reset(INIT_FAIL);assert(!cb_audio_check());assert(!enables&&!reads&&!powered&&deletes==1&&cb_safe);
    cb_audio_diagnostics_t diagnosis;cb_audio_diagnostics(&diagnosis);
    assert(diagnosis.failures>=1&&!diagnosis.last_attempt_succeeded&&diagnosis.last_failure_code==ESP_FAIL&&diagnosis.last_failure_stage==2);
    unsigned failures=diagnosis.failures,attempts=diagnosis.attempts;reset(NORMAL);assert(cb_audio_check());cb_audio_diagnostics(&diagnosis);
    assert(diagnosis.last_attempt_succeeded&&diagnosis.failures==failures&&diagnosis.attempts==attempts+1&&diagnosis.last_failure_code==ESP_FAIL&&diagnosis.last_failure_stage==2);
    puts("PASS audio readiness and retained failure diagnostics: later success preserves failure evidence without capturing");
    reset(NORMAL);assert(cb_audio_check());assert(allocations==1&&!enables&&!reads&&!deletes&&!powered);
    /* A connected device may have no memory left for a new I2S allocation.
     * Ten actual capture/stop cycles must still use the pre-reserved driver. */
    fault=ALLOC_FAIL;
    for(unsigned round=0;round<10;round++){
        cb_record_stop=false;size_t bytes=0;const char *error=NULL;
        assert(cb_capture(pcm,&bytes,&error)&&bytes==1024&&!error);
        assert(!enabled&&!powered&&!pins_connected&&led_level==1&&allocations==1&&!deletes);
    }
    assert(enables==10&&disables==10&&reads==10);
    assert(haptic_starts==10&&haptic_stops==10&&haptic_finishes==10&&!haptic_faults);
    puts("PASS pre-reserved DMA: 10 captures with allocator unavailable, power and pins idle between sessions");
    run("PTT release after real samples",NORMAL,true,true,true);
    run("release before capture ready",STOP_BEFORE_READY,false,false,true);
    run("release during MIC power wait",STOP_DURING_POWER_WAIT,false,false,true);
    run("release while I2S enables",STOP_DURING_ENABLE,false,false,true);
    run("cancel with MIC rail OFF failure retains the cleanup fault",STOP_WITH_RAIL_OFF_FAIL,false,false,false);
    run("I2S allocation failure",ALLOC_FAIL,false,false,true);
    run("PDM init failure",INIT_FAIL,false,false,true);
    run("DMA callback registration failure",CALLBACK_FAIL,false,false,true);
    run("I2S info failure",INFO_FAIL,false,false,true);
    run("wrong PDM clock",CLOCK_WRONG,false,false,true);
    run("MIC enable failure",RAIL_ON_FAIL,false,false,true);
    run("I2S enable failure",ENABLE_FAIL,false,false,true);
    run("invalid DMA callback",READ_FAIL,false,true,true);
    run("odd PCM byte count",READ_ODD,false,true,true);
    run("oversized PCM byte count",READ_TOO_LARGE,false,true,true);
    run("invalid DMA ingress",READ_OVERFLOW,false,true,true);
    run("no PCM samples",READ_EMPTY,false,true,true);
    run("partial aligned callback retains samples",TIMEOUT_PARTIAL,true,true,true);
    run("60-second wall-clock cutoff",DEADLINE,true,true,true);
    run("complete 60-second sample budget",FULL_60_SECONDS,true,true,true);
    run("initial indicator OFF failure",LED_ENTRY_FAIL,false,false,false);
    run("indicator configuration failure",LED_CONFIG_FAIL,false,false,false);
    run("ON write fails after actual pad change",LED_ON_SIDE_EFFECT_FAIL,false,true,false);
    run("transient OFF write failure latches fault",LED_OFF_ONCE_FAIL,false,true,false);
    run("stuck low OFF still cleans I2S and power",LED_OFF_STUCK,false,true,false);
    run("OFF readback mismatch latches fault",LED_OFF_READBACK_FAIL,false,true,false);
    run("I2S disable failure still turns LED off",DISABLE_FAIL,false,true,false);
    run("PDM pin route failure keeps microphone off",PIN_ROUTE_FAIL,false,false,true);
    run("MIC clock restore failure still turns LED off",CLOCK_IDLE_FAIL,false,true,false);
    run("MIC data restore failure still turns LED off",DATA_IDLE_FAIL,false,true,false);
    run("MIC rail OFF failure still turns LED off",RAIL_OFF_FAIL,false,true,false);
    stream_test(CB_PCM_BYTES*2u+2048u,3);stream_test(CB_PCM_BYTES*2u,2);
    capacity_test();short_capacity_test();fault_stream_test();dictation_status_test();
    return 0;
}

void cb_management_cancel_locked(void){}

atomic_bool cb_rec_pressed;
