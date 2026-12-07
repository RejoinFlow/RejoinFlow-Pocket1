#include "app.h"
#include "live_pcm.h"
#include "peripherals.h"
#include "record_ui.h"
#include "driver/gpio.h"
#include "driver/i2s_pdm.h"
#include "freertos/task.h"
#include <string.h>
#include "esp_attr.h"
#include <stdio.h>
#include <stdlib.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_private/cache_utils.h"
#endif

/* Field-wise atomic diagnostics never block the microphone or USB worker.
 * No audio samples or text enter this retained failure record. */
static atomic_uint init_attempts,init_failures,init_ok,failed_stage,failed_at,failed_free,failed_dma;
static atomic_int failed_code;
void cb_audio_diagnostics(cb_audio_diagnostics_t *out){
    *out=(cb_audio_diagnostics_t){.attempts=atomic_load(&init_attempts),.failures=atomic_load(&init_failures),.last_attempt_succeeded=atomic_load(&init_ok),.last_failure_code=atomic_load(&failed_code),.last_failure_stage=atomic_load(&failed_stage),.last_failure_at_ms=atomic_load(&failed_at),.internal_free_at_failure=atomic_load(&failed_free),.largest_dma_at_failure=atomic_load(&failed_dma)};
}
static void initialization_result(bool success,int code,unsigned stage){
    if(!success){
        atomic_store(&failed_code,code);atomic_store(&failed_stage,stage);atomic_store(&failed_at,(unsigned)cb_now());
#ifdef ESP_PLATFORM
        atomic_store(&failed_free,heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
        atomic_store(&failed_dma,heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
#endif
        atomic_fetch_add(&init_failures,1);
    }
    atomic_store(&init_ok,success);atomic_fetch_add(&init_attempts,1);
}
/* Copy the DMA bytes while they still belong to this interrupt. The SDK queue
 * stores addresses, not samples: a delayed reader otherwise sees overwritten
 * blocks after 512ms. This owned ring covers 4.096s without delaying a block.
 * Only this core's I2S ISR produces; only the capture task consumes. */
#define INGRESS_SLOTS 128u
#define INGRESS_BLOCK 1024u
static uint8_t *ingress;
static TaskHandle_t capture_task;
static atomic_bool ingress_active,overflow;
static atomic_uint in_head,in_tail,in_fault,in_blocks,in_high,in_irq_gap;
static uint32_t in_at[INGRESS_SLOTS],last_irq;
static uint16_t in_size[INGRESS_SLOTS];
static atomic_uint max_queue_age;
static uint32_t IRAM_ATTR irq_now(void){
#ifdef ESP_PLATFORM
 return (uint32_t)esp_timer_get_time();
#else
 return (uint32_t)(cb_now()*1000u);
#endif
}
static bool IRAM_ATTR audio_received(i2s_chan_handle_t h,i2s_event_data_t *event,void *user){
 (void)h;(void)user;
 if(!atomic_load_explicit(&ingress_active,memory_order_acquire)||atomic_load(&in_fault))return false;
 unsigned fault=0;uint32_t now=irq_now(),gap=now-last_irq;
 if(last_irq&&gap>atomic_load(&in_irq_gap))atomic_store(&in_irq_gap,gap);
 last_irq=now;
 if(gap>64000)fault=4;
 if(!event||!event->dma_buf||!event->size||event->size>INGRESS_BLOCK||(event->size&1))fault=2;
#ifdef ESP_PLATFORM
 if(!spi_flash_cache_enabled())fault=3;
#endif
 unsigned head=atomic_load_explicit(&in_head,memory_order_relaxed);
 unsigned used=head-atomic_load_explicit(&in_tail,memory_order_acquire);
 if(used==INGRESS_SLOTS)fault=1;
 if(fault){atomic_store(&in_fault,fault);overflow=true;}
 else{
  unsigned slot=head%INGRESS_SLOTS;
  memcpy(ingress+slot*INGRESS_BLOCK,event->dma_buf,event->size);
  in_size[slot]=(uint16_t)event->size;in_at[slot]=now;
  atomic_store_explicit(&in_head,head+1,memory_order_release);
  atomic_fetch_add(&in_blocks,1);
  if(used+1>atomic_load(&in_high))atomic_store(&in_high,used+1);
 }
#ifdef ESP_PLATFORM
 BaseType_t woke=pdFALSE;vTaskNotifyGiveFromISR(capture_task,&woke);return woke==pdTRUE;
#else
 return false;
#endif
}
static size_t ingress_read(uint8_t *block){
 for(;;){
  /* Task and ISR share core 1. Closing admission before draining guarantees
   * a queued final block survives release, but no later audio is appended. */
  if(cb_record_stop)atomic_store_explicit(&ingress_active,false,memory_order_release);
  unsigned tail=atomic_load_explicit(&in_tail,memory_order_relaxed);
  if(tail!=atomic_load_explicit(&in_head,memory_order_acquire)){
   unsigned slot=tail%INGRESS_SLOTS,n=in_size[slot],age=(irq_now()-in_at[slot])/1000u;
   if(age>max_queue_age)max_queue_age=age;
   memcpy(block,ingress+slot*INGRESS_BLOCK,n);
   atomic_store_explicit(&in_tail,tail+1,memory_order_release);return n;
  }
  if(cb_record_stop||atomic_load(&in_fault))return 0;
  ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(32));
 }
}
static atomic_uint capture_bytes,capture_elapsed,capture_gap,capture_wait,capture_failures,capture_overflow;
void cb_audio_capture_status(cJSON *out){
 cJSON *j=cJSON_AddObjectToObject(out,"audioCapture");
 cJSON_AddNumberToObject(j,"version",1);cJSON_AddNumberToObject(j,"bytes",capture_bytes);
 cJSON_AddNumberToObject(j,"elapsedMs",capture_elapsed);cJSON_AddNumberToObject(j,"maxReadGapMs",capture_gap);
 cJSON_AddNumberToObject(j,"maxReadWaitMs",capture_wait);cJSON_AddBoolToObject(j,"overflow",capture_overflow);
 cJSON_AddNumberToObject(j,"failures",capture_failures);
 cJSON_AddStringToObject(j,"ingress","irq_copy");
 cJSON_AddNumberToObject(j,"irqBlocks",in_blocks);
 cJSON_AddNumberToObject(j,"maxIrqGapMs",in_irq_gap/1000.0);
 cJSON_AddNumberToObject(j,"maxQueueAgeMs",max_queue_age);
 cJSON_AddNumberToObject(j,"queueHighWaterBytes",in_high*INGRESS_BLOCK);
 cJSON_AddNumberToObject(j,"ingressFault",in_fault);
}
/* Owned only by the core-1 capture task. Reserve DMA before networking starts;
 * keep it while idle, with I2S disabled, clock low and microphone power off. */
static i2s_chan_handle_t reserved_rx;
/* The SDK's unused DMA-address queue may roll over; owned ISR copies do not.
 * Only our ingress faults describe lost audio, never the unused address queue. */
static bool prepare(i2s_chan_handle_t *rx,const char **error){
    esp_err_t code=ESP_OK;unsigned stage=1;
    i2s_chan_config_t channel=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0,I2S_ROLE_MASTER);
    channel.dma_desc_num=16;channel.dma_frame_num=512;
    if((code=i2s_new_channel(&channel,NULL,rx))!=ESP_OK){*error="I2S allocation failed";goto failed;}
    i2s_pdm_rx_config_t c={
        .clk_cfg=I2S_PDM_RX_CLK_DEFAULT_CONFIG(CB_RATE),
        .slot_cfg=I2S_PDM_RX_SLOT_PCM_FMT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,I2S_SLOT_MODE_MONO),
        .gpio_cfg={.clk=HT_GPIO_MIC_CLK,.din=HT_GPIO_MIC_DATA}};
    c.clk_cfg.dn_sample_mode=I2S_PDM_DSR_16S;c.slot_cfg.slot_mask=I2S_PDM_SLOT_LEFT;
    stage=2;if((code=i2s_channel_init_pdm_rx_mode(*rx,&c))!=ESP_OK){*error="PDM initialization failed";goto failed;}
    i2s_event_callbacks_t callbacks={.on_recv=audio_received};
    i2s_chan_info_t info={0};
    stage=3;if((code=i2s_channel_register_event_callback(*rx,&callbacks,NULL))!=ESP_OK){*error="PDM clock verification failed";goto failed;}
    stage=4;if((code=i2s_channel_get_info(*rx,&info))!=ESP_OK||info.bclk_hz!=2048000){*error="PDM clock verification failed";goto failed;}
    initialization_result(true,0,0);
    printf("CB_AUDIO ready dma_bytes=16384 buffer_ms=512\n");
    return true;
failed:
    initialization_result(false,code,stage);
    printf("CB_AUDIO init_failed code=%d stage=%s",(int)code,*error);
#ifdef ESP_PLATFORM
    printf(" internal_free=%u dma_largest=%u",(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),(unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA));
#endif
    printf("\n");
    return false;
}
static bool reserve_driver(const char **error){
    if(reserved_rx)return true;
    if(!ingress){
#ifdef ESP_PLATFORM
        ingress=heap_caps_malloc(INGRESS_SLOTS*INGRESS_BLOCK,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
        ingress=malloc(INGRESS_SLOTS*INGRESS_BLOCK);
#endif
        if(!ingress){*error="Audio ingress allocation failed";initialization_result(false,ESP_ERR_NO_MEM,5);return false;}
    }
    i2s_chan_handle_t rx=NULL;
    if(!prepare(&rx,error)){
        if(rx&&i2s_del_channel(rx)!=ESP_OK)cb_safe=false;
        return false;
    }
    reserved_rx=rx;return true;
}
/* Executed on the capture core before Wi-Fi/TLS/tasks consume internal RAM.
 * This reserves resources only: no microphone power, I2S enable or samples. */
bool cb_audio_check(void){
    const char *error=NULL;bool ok=reserve_driver(&error);
    bool clock_idle=cb_pin(HT_GPIO_MIC_CLK,0);
    bool data_idle=gpio_set_direction(HT_GPIO_MIC_DATA,GPIO_MODE_INPUT)==ESP_OK;
    bool rail_off=cb_rail(1,false);
    if(!clock_idle||!data_idle||!rail_off)cb_safe=false;
    printf("CB_AUDIO reserved=%s capture_started=false\n",ok&&clock_idle&&data_idle&&rail_off?"ready":"failed");
    return ok&&clock_idle&&data_idle&&rail_off;
}
static bool capture(uint8_t *pcm,size_t *bytes,size_t pcm_limit,cb_segment_sink_t sink,void *context,const char **error,bool desktop_dictation){
    i2s_chan_handle_t rx=NULL;bool enabled=false,ok=false;uint64_t started=0,last_read=0,max_gap=0,max_wait=0,first_read=0;*bytes=0;*error=NULL;overflow=false;
    bool cancelled_before_capture=false,live_admitted=false;
    if(!cb_recording_indicator(false)){
        cb_safe=false;*error="Recording indicator OFF unverified";goto done;
    }
    if(!reserve_driver(error))goto done;
    rx=reserved_rx;
    /* Idle cleanup disconnects the clock from the peripheral. Reconnect only
     * the pins here; the SDK does not reallocate DMA for GPIO reconfiguration. */
    const i2s_pdm_rx_gpio_config_t pins={.clk=HT_GPIO_MIC_CLK,.din=HT_GPIO_MIC_DATA};
    if(i2s_channel_reconfig_pdm_rx_gpio(rx,&pins)!=ESP_OK){*error="PDM pin routing failed";goto done;}
    if(cb_record_stop)goto cancelled;
    if(!cb_rail(1,true)){*error="MIC power/readback failed";goto done;}
    vTaskDelay(pdMS_TO_TICKS(10));overflow=false;
    if(cb_record_stop)goto cancelled;
    capture_task=xTaskGetCurrentTaskHandle();
    in_head=0;in_tail=0;in_fault=0;in_blocks=0;in_high=0;in_irq_gap=0;max_queue_age=0;
    last_irq=irq_now();ingress_active=true;
    if(i2s_channel_enable(rx)!=ESP_OK){*error="PDM enable failed";goto done;}
    enabled=true;started=last_read=cb_now();
    uint64_t deadline=cb_now()+CB_MAX_MS;
    if(cb_record_stop)goto cancelled;
    if(!cb_recording_indicator(true)){
        /* Release can race the stop check above while the indicator lock is held. */
        if(cb_safe&&cb_record_stop)goto cancelled;
        *error="Recording indicator ON unverified";goto done;
    }
    cb_record_ui_capturing();
    cb_haptic_recording(true);
    if(desktop_dictation)cb_network_dictation_status_wake();
#ifdef CB_BOARD_V3_NON_TOUCH
    cb_display_notify();
#endif
    while(sink||(*bytes<CB_PCM_BYTES&&cb_now()<deadline)){
        /* Read a bounded DMA block before handing off a full segment. This
         * lookahead marks an exactly-full final segment correctly, while I2S
         * stays enabled throughout every ordinary boundary. */
        uint8_t block[1024];size_t count=0,want=sizeof(block);
        if(!sink&&want>CB_PCM_BYTES-*bytes)want=CB_PCM_BYTES-*bytes;
        uint64_t read_at=cb_now(),gap=read_at-last_read;if(!first_read)first_read=read_at;if(gap>max_gap)max_gap=gap;
        count=ingress_read(block);
        last_read=cb_now();if(last_read-read_at>max_wait)max_wait=last_read-read_at;
        if(!count){
            if(in_fault){*error="Incomplete audio: ingress discontinuity";goto done;}
            break;
        }
        if(count>want){*error="Incomplete audio: invalid PDM byte count";goto done;}
        size_t offset=0;
        while(offset<count){
            if(*bytes==CB_PCM_BYTES){
                uint8_t *next=sink?sink(pcm,*bytes,false,context):NULL;
                if(!next){*error="Audio storage cannot keep up; buffered audio retained";*bytes=0;goto done;}
                bool sink_stopped=next==pcm&&cb_record_stop;
                pcm=next;*bytes=0;
                /* The sink may have committed the last available slot. Do not
                 * copy lookahead DMA bytes into a buffer owned by the writer. */
                if(sink_stopped){ok=true;goto done;}
            }
            size_t n=count-offset;if(n>pcm_limit-*bytes)n=pcm_limit-*bytes;
            memcpy(pcm+*bytes,block+offset,n);*bytes+=n;offset+=n;
            if(sink){
                if(live_admitted)cb_live_feed(block+offset-n,n);
                else if(*bytes>=cb_recorder_min_pcm_bytes()){live_admitted=true;cb_live_feed(pcm,*bytes);}
            }
            if(pcm_limit<CB_PCM_BYTES&&*bytes==pcm_limit){cb_record_stop=true;ok=true;goto done;}
        }
    }
    ok=*bytes>0;
    if(!ok)*error="No PCM samples captured";
    goto done;

cancelled:
    cancelled_before_capture=true;
    *error="REC released before capture was ready";
done:;
    ingress_active=false;
    /* OFF is attempted first, even if enabling capture or the indicator failed.
       Every resource cleanup remains independent of every other result. */
    cb_haptic_recording(false);
    bool led_off=cb_recording_indicator(false);
    bool disabled=!enabled||i2s_channel_disable(rx)==ESP_OK;
    /* Retire only ISR wakeups; recording admission stays owned until return. */
    (void)ulTaskNotifyTake(pdTRUE,0);
    bool clock_idle=cb_pin(HT_GPIO_MIC_CLK,0);
    bool data_idle=gpio_set_direction(HT_GPIO_MIC_DATA,GPIO_MODE_INPUT)==ESP_OK;
    bool rail_off=cb_rail(1,false);
    if(!led_off)(void)cb_recording_indicator(false);
    if(!led_off||!disabled||!clock_idle||!data_idle||!rail_off){
        ok=false;cb_safe=false;*error="Recording shutdown unverified; remove power";
    }
    capture_bytes=(unsigned)*bytes;capture_elapsed=enabled?(unsigned)(cb_now()-started):0;
    capture_gap=(unsigned)max_gap;capture_wait=(unsigned)max_wait;capture_overflow=overflow;
    if(!ok)capture_failures++;
    if(cb_safe&&!cancelled_before_capture)cb_haptic_finished(!ok);
    if(enabled)printf("CB_METRIC {\"v\":1,\"kind\":\"audio\",\"uptimeMs\":%llu,\"captureDelayMs\":%llu,\"maxReadGapMs\":%llu,\"maxReadWaitMs\":%llu,\"bytes\":%u,\"overflow\":%s}\n",(unsigned long long)cb_now(),(unsigned long long)(first_read?first_read-started:0),(unsigned long long)max_gap,(unsigned long long)max_wait,(unsigned)*bytes,overflow?"true":"false");
    if(enabled)printf("CB_METRIC {\"v\":1,\"kind\":\"audio_ingress\",\"uptimeMs\":%llu,\"blocks\":%u,\"maxIrqGapUs\":%u,\"maxQueueAgeMs\":%u,\"highWaterBytes\":%u,\"fault\":%u}\n",(unsigned long long)cb_now(),(unsigned)in_blocks,(unsigned)in_irq_gap,max_queue_age,(unsigned)in_high*INGRESS_BLOCK,(unsigned)in_fault);
    if(sink&&!ok){cb_recorder_capture_fault();cb_live_end(true);} /* Cancel before the final sink can end normally. */
    if(sink&&*bytes){
        /* Even a capture fault must not erase the samples already in RAM. */
        if(!sink(pcm,*bytes,true,context)){ok=false;if(!*error)*error="Audio not persisted; buffer retained";}
    }
    return ok;
}
bool cb_capture(uint8_t *pcm,size_t *bytes,const char **error){return capture(pcm,bytes,CB_PCM_BYTES,NULL,NULL,error,false);}
bool cb_capture_stream(uint8_t *pcm,cb_segment_sink_t sink,void *context,const char **error,bool desktop_dictation){size_t bytes=0;return capture(pcm,&bytes,CB_PCM_BYTES,sink,context,error,desktop_dictation);}
bool cb_capture_stream_limited(uint8_t *pcm,size_t limit,cb_segment_sink_t sink,void *context,const char **error,bool desktop_dictation){
    if(!limit||limit>CB_PCM_BYTES||limit%32u){*error="Invalid recording capacity";return false;}
    size_t bytes=0;
    return capture(pcm,&bytes,limit,sink,context,error,desktop_dictation);
}
