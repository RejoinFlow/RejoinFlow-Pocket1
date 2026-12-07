#pragma once
#include "key_state.h"
#include "key_wakeup.h"
#include "driver/gpio.h"
#include "esp_intr_alloc.h"
#include "cJSON.h"
#include <stdatomic.h>
#include <stddef.h>

/* The same bounded GPIO/debounce adapter is used by keys_task and host tests.
   Gesture/chord policy remains in its existing caller. No electrical history. */
typedef struct {
 key_state_t keys[5];
 atomic_uint raw,stable,raw_changes[2],events[2],suppressed[2],irqs[2],enqueued[2],queue_failures[2];
 atomic_int isr_result;
 atomic_uint rec_presses,rec_releases;
 atomic_uint handlers,arm_failures,max_awake_gap;
 unsigned expected_handlers,current_arm_failures;
 uint32_t sampled_at;
 bool sampled,previous_awake;
} cb_key_scanner_t;
static inline __attribute__((always_inline)) void cb_key_scan_increment(atomic_uint *counter){
 unsigned n=atomic_load_explicit(counter,memory_order_relaxed);
 if(n<UINT32_MAX)atomic_store_explicit(counter,n+1,memory_order_relaxed);
}
static inline __attribute__((always_inline)) void cb_key_scanner_irq(cb_key_scanner_t *s,unsigned side){
 if(side<2)cb_key_scan_increment(&s->irqs[side]);
}
static inline unsigned cb_key_scanner_raw(const int pins[6]){
 unsigned mask=0;for(unsigned i=0;i<5;i++)if(pins[i]>=0&&gpio_get_level(pins[i])==0)mask|=1u<<i;return mask;
}
static inline void cb_key_scanner_init(cb_key_scanner_t *s,unsigned raw,uint32_t now,unsigned side_hold,unsigned hold){
 *s=(cb_key_scanner_t){0};atomic_store(&s->raw,raw&31);atomic_store(&s->stable,raw&31);
 for(unsigned i=0;i<5;i++){
  unsigned debounce_ms=30;
#ifdef CB_BOARD_V3_NON_TOUCH
  /* Two active scan intervals qualify a quick navigation tap. REC keeps
     its own 30 ms admission and release filter. */
  if(i<3)debounce_ms=20;
#endif
  key_state_init(&s->keys[i],!!(raw&(1u<<i)),i==2||i==4,i<2,now,debounce_ms,i<2?side_hold:hold);
  if(i==3)s->keys[i].short_on_press=true;
 }
}
static inline void cb_key_scanner_install(cb_key_scanner_t *s,const int pins[6],gpio_isr_t handler){
 int result=gpio_install_isr_service(ESP_INTR_FLAG_IRAM);atomic_store(&s->isr_result,result);unsigned mask=0;
 /* Another IDF component may already own the shared ISR service. That does
    not mean our per-pin handlers exist. Register and check each one. */
 for(unsigned i=0;i<6;i++){
  if(pins[i]<0)continue;
  s->expected_handlers|=1u<<i;
  if((result==ESP_OK||result==ESP_ERR_INVALID_STATE)&&gpio_set_intr_type(pins[i],GPIO_INTR_DISABLE)==ESP_OK&&gpio_isr_handler_add(pins[i],handler,(void *)(uintptr_t)pins[i])==ESP_OK)mask|=1u<<i;
 }
 atomic_store(&s->handlers,mask);
}
static inline void cb_key_scanner_observe(cb_key_scanner_t *s,unsigned raw,uint32_t now,bool awake){
 raw&=31;unsigned previous=atomic_load(&s->raw);
 for(unsigned i=0;i<2;i++)if((previous^raw)&(1u<<i))cb_key_scan_increment(&s->raw_changes[i]);
 if(s->sampled&&s->previous_awake&&awake){unsigned gap=(uint32_t)(now-s->sampled_at);if(gap>atomic_load(&s->max_awake_gap))atomic_store(&s->max_awake_gap,gap);}
 s->sampled=true;s->previous_awake=awake;s->sampled_at=now;atomic_store(&s->raw,raw);
}
static inline key_event_t cb_key_scanner_update(cb_key_scanner_t *s,unsigned i,uint32_t now){
 key_event_t e=key_state_update(&s->keys[i],!!(atomic_load(&s->raw)&(1u<<i)),now);
 if(i==4&&e==KEY_EVENT_SWITCH_ON)cb_key_scan_increment(&s->rec_presses);
 if(i==4&&e==KEY_EVENT_SWITCH_OFF)cb_key_scan_increment(&s->rec_releases);
 unsigned stable=atomic_load(&s->stable);stable=s->keys[i].stable_pressed?stable|(1u<<i):stable&~(1u<<i);atomic_store(&s->stable,stable);return e;
}
static inline void cb_key_scanner_side(cb_key_scanner_t *s,unsigned side,key_event_t event,bool chord,bool (*send)(const char *,bool)){
 if(side>=2||(event!=KEY_EVENT_SHORT&&event!=KEY_EVENT_LONG))return;
 cb_key_scan_increment(&s->events[side]);
 if(chord){cb_key_scan_increment(&s->suppressed[side]);return;}
 if(send(side?"right":"left",event==KEY_EVENT_LONG))cb_key_scan_increment(&s->enqueued[side]);
 else cb_key_scan_increment(&s->queue_failures[side]);
}
static inline void cb_key_scanner_arm(cb_key_scanner_t *s,const int pins[6]){
 unsigned failed=0,handlers=atomic_load(&s->handlers);
#ifdef CB_BOARD_V3_NON_TOUCH
 const unsigned sampled=atomic_load_explicit(&s->raw,memory_order_relaxed);
#endif
 for(unsigned i=0;i<6;i++){
  if(pins[i]<0)continue;
  if(!(handlers&(1u<<i))){gpio_intr_disable(pins[i]);continue;}
#ifdef CB_BOARD_V3_NON_TOUCH
  /* Rearm against the sample consumed by the debouncer. A change while
     masked must still assert the interrupt. PMIC IRQ has its own worker. */
  const bool low=i<5?(sampled&(1u<<i))!=0:gpio_get_level(pins[i])==0;
#else
  const bool low=gpio_get_level(pins[i])==0;
#endif
  if(!cb_key_wakeup_arm(pins[i],low))failed|=1u<<i;
 }
 s->current_arm_failures=failed;atomic_store(&s->arm_failures,atomic_load(&s->arm_failures)|failed);
}
static inline unsigned cb_key_scanner_wait(const cb_key_scanner_t *s,bool standby,bool settling,bool recording,bool policy_pressed){
 bool pending=atomic_load(&s->raw)||atomic_load(&s->stable);
 for(unsigned i=0;i<5;i++)pending=pending||s->keys[i].candidate_pressed!=s->keys[i].stable_pressed||s->keys[i].pending_press;
 /* An unhealthy IRQ path cannot justify a 2s blind interval. Sticky failure
    telemetry remains set after recovery; readiness uses the current arm. */
 return standby&&!settling&&!recording&&!policy_pressed&&!pending&&s->expected_handlers&&atomic_load(&s->handlers)==s->expected_handlers&&!s->current_arm_failures?2000:10;
}
static inline void cb_key_scanner_status(const cb_key_scanner_t *s,cJSON *out){
 cJSON *n=cJSON_AddObjectToObject(out,"keyScanner");if(!n)return;
 cJSON_AddNumberToObject(n,"recPresses",atomic_load(&s->rec_presses));
 cJSON_AddNumberToObject(n,"recReleases",atomic_load(&s->rec_releases));
 cJSON_AddNumberToObject(n,"version",1);cJSON_AddNumberToObject(n,"rawMask",atomic_load(&s->raw));cJSON_AddNumberToObject(n,"stableMask",atomic_load(&s->stable));
 const char *names[]={"sideRawChanges","sideEvents","sideSuppressed","sideIrqs","sideEnqueued","sideQueueFailures"};
 const atomic_uint *counts[]={s->raw_changes,s->events,s->suppressed,s->irqs,s->enqueued,s->queue_failures};
 for(unsigned i=0;i<6;i++){cJSON *a=cJSON_AddArrayToObject(n,names[i]);for(unsigned side=0;side<2;side++)cJSON_AddItemToArray(a,cJSON_CreateNumber(atomic_load(&counts[i][side])));}
 cJSON_AddNumberToObject(n,"isrInitResult",atomic_load(&s->isr_result));cJSON_AddNumberToObject(n,"isrHandlerMask",atomic_load(&s->handlers));cJSON_AddNumberToObject(n,"armFailureMask",atomic_load(&s->arm_failures));cJSON_AddNumberToObject(n,"maxAwakeScanGapMs",atomic_load(&s->max_awake_gap));
}
