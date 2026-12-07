#include "delivery_policy.h"
#include "retry_policy.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned cases;
static void check(const char *name,bool active,unsigned pending,const char *current,
        const char *state,const char *notice,bool mark,bool notify){
    cb_delivery_receipt_t receipt={0};
    assert(cb_delivery_accept(&receipt,"old-record"));
    cb_delivery_effect_t result=cb_delivery_reconcile(&receipt,active,pending,current,state,notice);
    assert(result.mark_received==mark);assert(result.received_notice==notify);
    assert(receipt.pending==active);
    printf("PASS %s\n",name);cases++;
}
int main(void){
    check("old ACK clears newer full-queue notice",false,2,"new-failed-attempt","failed","OUTBOX FULL",false,true);
    check("one remaining pending slot also recovers full notice",false,1,"new-failed-attempt","failed","OUTBOX FULL",false,true);
    check("empty queue recovers full notice",false,0,"new-failed-attempt","failed","OUTBOX FULL",false,true);
    check("refilled queue retains full notice",false,3,"new-failed-attempt","failed","OUTBOX FULL",false,false);
    check("invalid high pending count never implies capacity",false,4,"new-failed-attempt","failed","OUTBOX FULL",false,false);
    check("current saved recording receives exact ACK",false,2,"old-record","board_saved","SAVED ON DEVICE",true,true);
    check("current ACK without notice changes state only",false,0,"old-record","board_saved","",true,false);
    check("older ACK cannot claim latest recording received",false,2,"new-record","board_saved","SAVED ON DEVICE",false,false);
    check("recording failure notice and state remain",false,2,"old-record","failed","RECORDING FAILED",false,false);
    check("other explicit errors remain",false,2,"old-record","board_saved","SCREEN FAILED",true,false);
    check("unknown notices remain",false,2,"old-record","board_saved","OTHER NOTICE",true,false);
    check("saving state is not overwritten",false,2,"old-record","saving","SAVED ON DEVICE",false,false);
    check("recording state is not overwritten",false,2,"old-record","recording","SAVED ON DEVICE",false,false);
    check("active recording defers even full recovery",true,2,"old-record","recording","OUTBOX FULL",false,false);
    check("already received is idempotent",false,0,"old-record","desktop_received","RECEIVED BY COMPUTER",true,false);
    {
        cb_delivery_receipt_t receipt={0};
        cb_delivery_effect_t result=cb_delivery_reconcile(&receipt,false,2,"new-record","failed","OUTBOX FULL");
        assert(!result.mark_received&&!result.received_notice);
        assert(!cb_delivery_accept(&receipt,NULL));assert(!cb_delivery_accept(&receipt,""));
        char too_long[CB_ID+1];memset(too_long,'x',CB_ID);too_long[CB_ID]=0;
        assert(!cb_delivery_accept(&receipt,too_long));assert(!receipt.pending);
        puts("PASS no accepted durable ACK never clears notice");cases++;
    }
    {
        cb_delivery_receipt_t receipt={0};assert(cb_delivery_accept(&receipt,"old-record"));
        for(unsigned i=0;i<3;i++){
            cb_delivery_effect_t result=cb_delivery_reconcile(&receipt,true,2,"old-record","starting","OUTBOX FULL");
            assert(!result.mark_received&&!result.received_notice&&receipt.pending);
        }
        /* REC generated a new ID and only now finishes writing OUTBOX FULL.
           Reconcile the actual post-REC snapshot, never the earlier notice. */
        cb_delivery_effect_t result=cb_delivery_reconcile(&receipt,false,2,"new-record","failed","OUTBOX FULL");
        assert(!result.mark_received&&result.received_notice&&!receipt.pending);
        result=cb_delivery_reconcile(&receipt,false,2,"new-record","failed","OUTBOX FULL");
        assert(!result.mark_received&&!result.received_notice);
        puts("PASS deferred old ACK clears late full notice once without replacing new state");cases++;
    }
    {
        cb_delivery_receipt_t receipt={0};assert(cb_delivery_accept(&receipt,"old-record"));
        cb_delivery_effect_t result=cb_delivery_reconcile(&receipt,true,2,"new-record","recording","OUTBOX FULL");
        assert(!result.received_notice&&receipt.pending);
        result=cb_delivery_reconcile(&receipt,false,2,"new-record","failed","RECORDING FAILED");
        assert(!result.mark_received&&!result.received_notice&&!receipt.pending);
        puts("PASS newer failure before reconciliation retains priority");cases++;
    }
    {
        cb_delivery_receipt_t receipt={0};assert(cb_delivery_accept(&receipt,"old-record"));
        cb_delivery_effect_t result=cb_delivery_reconcile(&receipt,true,2,"new-record","recording","OUTBOX FULL");
        assert(!result.received_notice&&receipt.pending);
        result=cb_delivery_reconcile(&receipt,false,3,"new-record","board_saved","SAVED ON DEVICE");
        assert(!result.mark_received&&!result.received_notice&&!receipt.pending);
        puts("PASS new recording refilling freed slot retains its save notice");cases++;
    }
    {
        for(unsigned pending=1;pending<=3;pending++)for(unsigned mask=0;mask<8;mask++) {
            cb_delivery_work_t expected=(mask&1)?CB_DELIVERY_SETTINGS:((mask&2)&&!(mask&4))?CB_DELIVERY_BUNDLE:CB_DELIVERY_UPLOAD;
            assert(cb_delivery_next(pending,mask&1,mask&2,mask&4)==expected);
        }
        assert(cb_delivery_next(0,true,true,false)==CB_DELIVERY_SETTINGS);
        assert(cb_delivery_next(0,true,true,true)==CB_DELIVERY_SETTINGS);
        assert(cb_delivery_next(0,false,true,false)==CB_DELIVERY_BUNDLE);
        assert(cb_delivery_next(0,false,true,true)==CB_DELIVERY_NONE);
        assert(cb_delivery_next(0,false,false,false)==CB_DELIVERY_NONE);
        puts("PASS all pending permutations service due maintenance between chunks");cases++;
    }
    assert(cb_delivery_bundle_interval_ms(false,false)==500);
    assert(cb_delivery_bundle_interval_ms(true,false)==5000);
    assert(cb_delivery_bundle_interval_ms(true,true)==500);
    puts("PASS 500 ms awake/recent-capture polling survives battery light sleep; quiet idle stays 5 s");cases++;
    {
        for(unsigned idle=0;idle<2;idle++)for(unsigned recent=0;recent<2;recent++){
            assert(!cb_delivery_bundle_due(true,idle,recent,4999,false,false));
            assert(cb_delivery_bundle_due(true,idle,recent,5000,false,false));
            assert(cb_delivery_bundle_due(true,idle,recent,0,true,false));
            assert(cb_delivery_bundle_due(true,idle,recent,0,false,true));
            unsigned interval=cb_delivery_bundle_interval_ms(idle,recent);
            assert(!cb_delivery_bundle_due(false,idle,recent,interval-1,true,true));
            assert(cb_delivery_bundle_due(false,idle,recent,interval,false,false));
        }
        /* A 3.5 s cloud request formerly made a 500 ms poll continuously due.
           The fallback starts after that request completes; events/ACKs still
           trigger immediately, and a consumed ACK does not create a hot loop. */
        assert(!cb_delivery_bundle_due(true,false,true,500,false,false));
        assert(!cb_delivery_bundle_due(true,false,true,3500,false,false));
        assert(cb_delivery_bundle_due(true,false,true,1,false,true));
        assert(!cb_delivery_bundle_due(true,false,true,1,false,false));
        puts("PASS cloud events/ACKs bypass 5 s fallback without repeated slow bundles; LAN cadence unchanged");cases++;
    }
    {
        /* A complete 60 s PCM file needs create + 60 chunks + finish. Model
           scheduling only: HTTP/Flash/ASR latency is deliberately excluded. */
        unsigned elapsed=0;
        bool progressed=false;
        for(unsigned step=0;step<62;step++){
            elapsed+=cb_delivery_loop_delay_ms(false,false,progressed,false);
            progressed=true;
        }
        assert(elapsed==91);
        assert(cb_delivery_loop_delay_ms(false,false,false,false)==30);
        assert(cb_delivery_loop_delay_ms(false,true,false,false)==250);
        assert(cb_delivery_loop_delay_ms(false,true,true,false)==1);
        assert(cb_delivery_loop_delay_ms(true,false,true,false)==1000);
        assert(cb_delivery_loop_delay_ms(true,true,false,false)==1000);
        printf("PASS 62 acknowledged upload steps: %u ms scheduler delay versus 1860 ms; idle/failure/standby never spin\n",elapsed);cases++;
    }
    {
        /* Model the scheduler cost of begin, 235 confirmed 8 KiB chunks,
           and finish during one admitted standby audio window. */
        unsigned elapsed=cb_delivery_loop_delay_ms(true,true,false,true);
        for(unsigned step=1;step<237;step++)
            elapsed+=cb_delivery_loop_delay_ms(true,true,true,true);
        assert(elapsed==8080);
        assert(cb_delivery_loop_delay_ms(true,false,false,true)==1000);
        assert(cb_delivery_loop_delay_ms(true,false,true,false)==1000);
        assert(cb_delivery_loop_delay_ms(false,false,true,true)==1);
        puts("PASS confirmed standby upload progress uses the admitted window without accelerating retries");cases++;
    }
    {
        unsigned now=0,settings_at=0,bundle_at=0,uploads=0,settings=0,bundles=0;
        bool progress=false;
        while(now<1600){
            now+=cb_delivery_loop_delay_ms(false,false,progress,false);progress=false;
            cb_delivery_work_t work=cb_delivery_next(1,now-settings_at>=500,now-bundle_at>=100,false);
            if(work==CB_DELIVERY_SETTINGS){settings_at=now;settings++;}
            else if(work==CB_DELIVERY_BUNDLE){bundle_at=now;bundles++;}
            else if(work==CB_DELIVERY_UPLOAD){uploads++;progress=true;}
        }
        assert(settings>=3&&bundles>=12&&uploads>100);
        puts("PASS continuous successful upload yields and still services due settings/page work between chunks");cases++;
    }
    {
        bool upload_turn=false;unsigned uploads=0,maintenance=0;
        /* A 2-second cloud request makes every 500-ms page poll overdue.
           Repeated event failures must still admit each upload chunk. */
        for(unsigned i=0;i<124;i++){
            cb_delivery_work_t work=cb_delivery_schedule(1,true,true,false,&upload_turn);
            if(work==CB_DELIVERY_UPLOAD)uploads++;else maintenance++;
        }
        assert(uploads==62&&maintenance==62);
        upload_turn=true;assert(cb_delivery_schedule(0,false,false,false,&upload_turn)==CB_DELIVERY_NONE);
        assert(cb_wifi_reconnect_delay_ms(0)==1000&&cb_wifi_reconnect_delay_ms(1)==2000&&cb_wifi_reconnect_delay_ms(2)==3000&&cb_wifi_reconnect_delay_ms(3)==5000&&cb_wifi_reconnect_delay_ms(99)==5000);
        cb_retry_t radio={0};for(unsigned i=0;i<20;i++){cb_retry_after(&radio,10000*i,cb_wifi_reconnect_delay_ms(i));assert(cb_retry_remaining(&radio,10000*i)<=5000);}
        puts("PASS slow cloud maintenance and event replay cannot starve raw upload; bounded reconnection cadence");cases++;
    }
    {
        cb_standby_spark_budget_t budget={0};
        cb_delivery_standby_spark_observe(&budget,7);
        assert(cb_delivery_standby_spark_due(&budget,120000));
        cb_delivery_standby_spark_begin(&budget,120000,true);
        assert(budget.attempts==1&&budget.until==140000);
        assert(!cb_delivery_standby_spark_due(&budget,209999));
        cb_delivery_standby_spark_begin(&budget,135000,true);
        assert(budget.attempts==1&&budget.until==140000);
        assert(cb_delivery_standby_spark_due(&budget,210000));
        cb_delivery_standby_spark_begin(&budget,210000,true);
        assert(budget.attempts==2&&budget.until==230000);
        cb_delivery_standby_spark_observe(&budget,7);
        assert(!cb_delivery_standby_spark_due(&budget,12*60*60*1000));
        cb_delivery_standby_spark_observe(&budget,8);
        assert(cb_delivery_standby_spark_due(&budget,12*60*60*1000)&&budget.until==0);
        cb_delivery_standby_spark_begin(&budget,12*60*60*1000,false);
        assert(budget.attempts==1&&budget.until==0);
        puts("PASS battery Spark follow-up has two 20 s windows at 90 s spacing; low power skips RF and physical wake alone rearms");cases++;
    }
    printf("%u delivery policy cases passed\n",cases);
    return 0;
}
