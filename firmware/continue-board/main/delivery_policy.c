#include "delivery_policy.h"
#include <string.h>

bool cb_delivery_accept(cb_delivery_receipt_t *receipt,const char *recording_id){
    if(!receipt||!recording_id||!recording_id[0]||strlen(recording_id)>=sizeof(receipt->recording_id))return false;
    strcpy(receipt->recording_id,recording_id);receipt->pending=true;return true;
}
cb_delivery_effect_t cb_delivery_reconcile(cb_delivery_receipt_t *receipt,bool recording_active,
        unsigned pending,const char *current_id,const char *recording_state,const char *notice){
    cb_delivery_effect_t effect={0};
    if(!receipt||!receipt->pending||recording_active)return effect;
    receipt->pending=false;
    bool latest=current_id&&!strcmp(current_id,receipt->recording_id);
    bool saved=recording_state&&(!strcmp(recording_state,"board_saved")||!strcmp(recording_state,"desktop_received"));
    effect.mark_received=latest&&saved;
    /* An old slot ACK can recover a newer failed full-queue attempt. Other
       notices, including recording failures, are never erased by upload. */
    effect.received_notice=notice&&((pending<CB_SLOTS&&!strcmp(notice,"OUTBOX FULL"))||
        (effect.mark_received&&!strcmp(notice,"SAVED ON DEVICE")));
    return effect;
}
cb_delivery_work_t cb_delivery_next(unsigned pending,bool settings_due,bool bundle_due,bool display_busy){
    /* Maintenance is bounded by its caller timers, so chunks continue between
       polls without starving a finished transcript behind a failing recording. */
    if(settings_due)return CB_DELIVERY_SETTINGS;
    if(bundle_due&&!display_busy)return CB_DELIVERY_BUNDLE;
    if(pending)return CB_DELIVERY_UPLOAD;
    return CB_DELIVERY_NONE;
}

unsigned cb_delivery_bundle_interval_ms(bool idle,bool recent_capture){return idle&&!recent_capture?5000:500;}
bool cb_delivery_bundle_due(bool cloud,bool idle,bool recent_capture,uint64_t elapsed_ms,
        bool event_pending,bool receipt_pending){
    if(cloud)return event_pending||receipt_pending||elapsed_ms>=5000;
    return elapsed_ms>=cb_delivery_bundle_interval_ms(idle,recent_capture);
}

unsigned cb_delivery_loop_delay_ms(bool standby,bool idle,bool upload_progress,bool standby_audio_active){
    if(standby&&standby_audio_active&&upload_progress)return 30;
    return standby?1000:upload_progress?1:idle?250:30;
}

void cb_delivery_standby_spark_observe(cb_standby_spark_budget_t *budget,unsigned physical_input){
    if(budget->physical_input!=physical_input)
        *budget=(cb_standby_spark_budget_t){.physical_input=physical_input};
}

bool cb_delivery_standby_spark_due(const cb_standby_spark_budget_t *budget,uint64_t now){
    return budget->attempts<2&&now>=budget->retry_at;
}

void cb_delivery_standby_spark_begin(cb_standby_spark_budget_t *budget,uint64_t now,bool power_ok){
    if(!cb_delivery_standby_spark_due(budget,now))return;
    budget->attempts++;
    budget->retry_at=now+90000;
    budget->until=power_ok?now+20000:0;
}

cb_delivery_work_t cb_delivery_schedule(unsigned pending,bool settings_due,bool bundle_due,bool display_busy,bool *upload_turn){
    cb_delivery_work_t work=pending&&*upload_turn?CB_DELIVERY_UPLOAD:cb_delivery_next(pending,settings_due,bundle_due,display_busy);
    *upload_turn=work==CB_DELIVERY_SETTINGS||work==CB_DELIVERY_BUNDLE;
    return work;
}
unsigned cb_wifi_reconnect_delay_ms(unsigned attempt){return attempt<3?(attempt+1)*1000:5000;}
