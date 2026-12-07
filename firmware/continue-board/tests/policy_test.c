#include "policy.h"
#include "receiver_route.h"
#include "connection_feedback.h"
#include "key_state.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
static void check_record_action_lock(void){
    cb_rec_policy_t p;cb_rec_init(&p,false);
    cb_rec_action_t action={0};
    assert(cb_rec_edge(&p,true,100)==CB_REC_START);
    assert(cb_rec_tick(&p,280)==CB_REC_COMMIT);
    assert(!cb_rec_action_can_lock(&p,899));
    assert(cb_rec_action_step(&p,&action,true,true,true,true,899).consumed);
    assert(cb_rec_action_step(&p,&action,false,true,true,true,940).event==CB_REC_NONE);
    assert(cb_rec_action_step(&p,&action,true,true,false,true,950).consumed);
    assert(cb_rec_action_step(&p,&action,false,true,true,true,990).event==CB_REC_NONE);
    assert(cb_rec_action_step(&p,&action,true,true,true,true,1000).consumed);
    cb_rec_action_result_t long_press=cb_rec_action_step(&p,&action,false,true,true,true,1550);
    assert(long_press.consumed&&long_press.event==CB_REC_NONE&&!p.user_locked);
    assert(cb_rec_action_can_lock(&p,1600));
    assert(cb_rec_action_step(&p,&action,true,true,true,true,1600).consumed);
    assert(cb_rec_action_step(&p,&action,false,true,true,true,1630).event==CB_REC_USER_LOCK);
    assert(p.latched&&p.user_locked&&p.active&&p.started_ms==100);
    assert(cb_rec_edge(&p,false,1700)==CB_REC_NONE);
    assert(cb_rec_edge(&p,true,1800)==CB_REC_NONE);
    assert(cb_rec_edge(&p,false,1850)==CB_REC_NONE);
    assert(cb_rec_tick(&p,130000)==CB_REC_NONE&&p.active);
    assert(cb_rec_action_step(&p,&action,true,true,false,false,130001).consumed);
    assert(cb_rec_action_step(&p,&action,false,true,false,false,130020).event==CB_REC_STOP);
    assert(!p.user_locked&&!p.active);
    assert(!cb_rec_action_step(&p,&action,false,false,false,false,130030).consumed);
    assert(cb_rec_edge(&p,true,130100)==CB_REC_START);
    assert(cb_rec_tick(&p,130300)==CB_REC_COMMIT);
    assert(cb_rec_action_step(&p,&action,true,true,true,true,130950).consumed);
    assert(cb_rec_edge(&p,false,130970)==CB_REC_STOP);
    cb_rec_action_result_t late_release=cb_rec_action_step(&p,&action,false,false,false,false,130990);
    assert(late_release.consumed&&late_release.event==CB_REC_NONE&&!p.user_locked);

    /* Preexisting Action or an external stop never transfers ownership. */
    assert(!cb_rec_action_step(&p,&action,true,false,false,false,131000).consumed);
    assert(cb_rec_edge(&p,true,131010)==CB_REC_START);
    assert(cb_rec_tick(&p,131200)==CB_REC_COMMIT);
    assert(cb_rec_action_step(&p,&action,true,true,true,true,131820).consumed);
    assert(cb_rec_action_step(&p,&action,false,true,true,true,131850).event==CB_REC_NONE);
    assert(cb_rec_action_step(&p,&action,true,true,true,true,131900).consumed);
    assert(cb_rec_action_step(&p,&action,false,true,true,true,131930).event==CB_REC_USER_LOCK);
    assert(cb_rec_action_step(&p,&action,true,true,true,true,131980).consumed);
    cb_rec_finished(&p);
    late_release=cb_rec_action_step(&p,&action,false,false,false,true,132010);
    assert(late_release.consumed&&late_release.event==CB_REC_NONE&&!p.user_locked&&p.require_release);
    assert(cb_rec_edge(&p,false,132020)==CB_REC_NONE);
    assert(cb_rec_edge(&p,true,132030)==CB_REC_START);
    puts("PASS manual Action lock: exact threshold, physical capture, keep PCM across REC release, explicit send, stale action fenced");
}
int main(void){
    check_record_action_lock();
    cb_rec_policy_t p;cb_rec_init(&p,true);
    assert(cb_rec_edge(&p,true,0)==CB_REC_NONE);assert(cb_rec_tick(&p,1000)==CB_REC_NONE);
    assert(cb_rec_edge(&p,false,1010)==CB_REC_NONE);
    assert(cb_rec_edge(&p,true,1020)==CB_REC_START&&p.provisional);
    assert(cb_rec_tick(&p,1199)==CB_REC_NONE);assert(cb_rec_tick(&p,1200)==CB_REC_COMMIT&&!p.provisional);
    assert(cb_rec_edge(&p,false,1250)==CB_REC_STOP);
    puts("PASS first debounced PTT edge starts PCM; 180ms confirms existing capture; boot-held remains disarmed");
    cb_rec_init(&p,false);assert(cb_rec_edge(&p,true,10)==CB_REC_START);
    assert(cb_rec_edge(&p,false,60)==CB_REC_NONE);assert(cb_rec_edge(&p,true,410)==CB_REC_COMMIT);
    assert(!p.provisional&&p.latched);assert(cb_rec_edge(&p,false,450)==CB_REC_NONE);
    assert(cb_rec_tick(&p,120410)==CB_REC_NONE);assert(cb_rec_edge(&p,true,120500)==CB_REC_STOP);
    assert(cb_rec_edge(&p,false,120550)==CB_REC_NONE);
    puts("PASS 350ms inclusive double tap commits first PCM without restarting capture, single later click stops");
    cb_rec_init(&p,false);assert(cb_rec_edge(&p,true,10)==CB_REC_START);
    assert(cb_rec_edge(&p,false,60)==CB_REC_NONE);assert(cb_rec_tick(&p,410)==CB_REC_NONE);
    assert(cb_rec_tick(&p,411)==CB_REC_DISCARD&&!p.active);
    assert(cb_rec_edge(&p,true,500)==CB_REC_START);assert(cb_rec_tick(&p,680)==CB_REC_COMMIT);
    assert(!p.latched);cb_rec_finished(&p);assert(cb_rec_tick(&p,800)==CB_REC_NONE);
    puts("PASS isolated short tap discards provisional PCM; next sustained press remains available");
    for(cb_mode_t mode=CB_PTT;mode<=CB_SWITCH;mode+=CB_SWITCH-CB_PTT){
        cb_rec_init(&p,false);p.require_hold=true;assert(cb_rec_mode(&p,mode));
        for(uint64_t start=1000;start<=2000;start+=250){
            assert(cb_rec_edge(&p,true,start)==CB_REC_NONE&&!p.active);
            assert(cb_rec_tick(&p,start+CB_REC_HOLD_MS-1)==CB_REC_NONE);
            assert(cb_rec_edge(&p,false,start+CB_REC_HOLD_MS-1)==CB_REC_NONE);
            assert(cb_rec_tick(&p,start+CB_REC_HOLD_MS)==CB_REC_NONE);
        }
        assert(cb_rec_edge(&p,true,2500)==CB_REC_NONE);
        assert(cb_rec_tick(&p,2500+CB_REC_HOLD_MS)==CB_REC_START&&p.active&&!p.provisional);
        assert(cb_rec_tick(&p,2501+CB_REC_HOLD_MS)==CB_REC_NONE);
        assert(cb_rec_edge(&p,false,3500)==CB_REC_STOP);
    }
    puts("PASS V3 REC rejects repeated short taps, then starts one qualified hold in Sparks or OC");
    cb_rec_init(&p,true);assert(cb_rec_mode(&p,CB_SWITCH));assert(cb_rec_tick(&p,500)==CB_REC_NONE);
    assert(cb_rec_edge(&p,false,600)==CB_REC_NONE);assert(cb_rec_edge(&p,true,700)==CB_REC_START);
    assert(cb_rec_tick(&p,180700)==CB_REC_NONE);assert(cb_rec_edge(&p,false,181000)==CB_REC_STOP);
    puts("PASS independent maintained-switch mode, cold ON interlock and falling-edge save");
    cb_rec_init(&p,false);assert(cb_rec_mode(&p,CB_TOGGLE));
    assert(cb_rec_edge(&p,true,0)==CB_REC_START);assert(!cb_rec_mode(&p,CB_PTT));
    assert(cb_rec_edge(&p,false,50)==CB_REC_NONE);assert(cb_rec_edge(&p,true,100)==CB_REC_STOP);
    assert(cb_rec_edge(&p,false,150)==CB_REC_NONE);assert(cb_rec_mode(&p,CB_PTT));
    puts("PASS legacy toggle");
    cb_rec_init(&p,false);
    assert(cb_rec_edge(&p,true,100)==CB_REC_START);
    assert(cb_rec_tick(&p,280)==CB_REC_COMMIT);
    assert(cb_rec_edge(&p,false,900)==CB_REC_STOP);
    assert(cb_rec_edge(&p,true,950)==CB_REC_START&&cb_rec_defer(&p));
    assert(cb_rec_tick(&p,1700)==CB_REC_NONE&&p.deferred&&!p.active);
    assert(cb_rec_resume(&p,false,false,1890)==CB_REC_NONE);
    assert(cb_rec_resume(&p,true,false,1900)==CB_REC_START&&p.started_ms==1900&&p.provisional&&!p.deferred);
    assert(cb_rec_resume(&p,true,false,1901)==CB_REC_NONE);
    assert(cb_rec_tick(&p,2080)==CB_REC_COMMIT);
    assert(cb_rec_edge(&p,false,2600)==CB_REC_STOP);
    assert(cb_rec_edge(&p,true,2640)==CB_REC_START&&cb_rec_defer(&p));
    assert(cb_rec_edge(&p,false,2720)==CB_REC_MISSED&&!p.deferred);
    assert(cb_rec_resume(&p,true,false,2800)==CB_REC_NONE);
    assert(cb_rec_edge(&p,true,3000)==CB_REC_START&&cb_rec_defer(&p));
    assert(cb_rec_resume(&p,true,true,3100)==CB_REC_NONE&&!p.deferred&&p.require_release);
    assert(cb_rec_edge(&p,false,3150)==CB_REC_NONE);
    assert(cb_rec_edge(&p,true,3200)==CB_REC_START);
    cb_rec_init(&p,false);assert(cb_rec_mode(&p,CB_TOGGLE));
    assert(cb_rec_edge(&p,true,3300)==CB_REC_START&&!cb_rec_defer(&p));
    cb_rec_init(&p,false);assert(cb_rec_mode(&p,CB_SWITCH));
    assert(cb_rec_edge(&p,true,4000)==CB_REC_START&&cb_rec_defer(&p));
    assert(cb_rec_resume(&p,false,false,4010)==CB_REC_NONE);
    assert(cb_rec_resume(&p,true,false,4050)==CB_REC_START&&!p.provisional&&!p.latched);
    assert(cb_rec_edge(&p,false,5050)==CB_REC_STOP);
    assert(cb_rec_edge(&p,true,5060)==CB_REC_START&&cb_rec_defer(&p));
    assert(cb_rec_edge(&p,false,5070)==CB_REC_MISSED&&cb_rec_resume(&p,true,false,5080)==CB_REC_NONE);
    puts("PASS held REC and OC switch start once after save/checkpoint; release and navigation cancel; toggle does not defer");
    key_state_t key;key_state_init(&key,false,false,true,0,30,550);
    assert(key_state_update(&key,true,10)==KEY_EVENT_NONE);assert(key_state_update(&key,true,40)==KEY_EVENT_NONE);
    assert(key_state_update(&key,true,589)==KEY_EVENT_NONE);assert(key_state_update(&key,true,590)==KEY_EVENT_LONG);
    assert(key_state_update(&key,true,900)==KEY_EVENT_NONE);assert(key_state_update(&key,false,910)==KEY_EVENT_NONE);assert(key_state_update(&key,false,940)==KEY_EVENT_NONE);
    puts("PASS 550ms long fires once without release short");
    key_state_init(&key,false,false,true,0,30,CB_SIDE_LONG_MS);
    assert(key_state_update(&key,true,10)==KEY_EVENT_NONE);assert(key_state_update(&key,true,40)==KEY_EVENT_NONE);
    assert(key_state_update(&key,true,389)==KEY_EVENT_NONE);assert(key_state_update(&key,true,390)==KEY_EVENT_LONG);
    assert(key_state_update(&key,true,900)==KEY_EVENT_NONE);assert(key_state_update(&key,false,910)==KEY_EVENT_NONE);assert(key_state_update(&key,false,940)==KEY_EVENT_NONE);
    puts("PASS side long at 350ms, Action retains 550ms; release never emits extra short");
    cb_bundle_t b={.count=6};strcpy(b.home_id,"home");
    const char *ids[]={"home","list-a","list-b","detail-a0","detail-a1","thinking"};
    for(int i=0;i<6;i++){strcpy(b.pages[i].id,ids[i]);b.pages[i].detail=-1;b.pages[i].page=i?CB_INSPIRATION:CB_HOME;}
    strcpy(b.pages[1].thread_id,"a");strcpy(b.pages[2].thread_id,"b");strcpy(b.pages[3].thread_id,"a");strcpy(b.pages[4].thread_id,"a");
    b.pages[3].detail=0;b.pages[4].detail=1;b.pages[5].page=CB_THINKING;
    assert(cb_navigate(&b,1,"right",false)==2);assert(cb_navigate(&b,1,"left",false)==2);
    assert(cb_navigate(&b,1,"action",false)==3);assert(cb_navigate(&b,3,"right",false)==4);
    assert(cb_navigate(&b,4,"right",false)==4&&cb_navigate(&b,3,"left",false)==3);
    assert(cb_navigate(&b,4,"back",false)==1);assert(cb_navigate(&b,1,"back",false)==0);
    assert(cb_navigate(&b,4,"right",true)==5);assert(cb_navigate(&b,1,"left",true)==CB_BUILTIN_OC);assert(cb_navigate(&b,4,"power",false)==0);
    b.pages[6]=(cb_page_t){.id="standby",.page=CB_HOME,.detail=-1,.appearance=CB_THEME_CLOCK|CB_THEME_COVER};b.count=7;
    assert(cb_navigate(&b,0,"right",false)==0&&cb_navigate(&b,0,"left",false)==0);
    assert(cb_navigate(&b,5,"right",true)==CB_BUILTIN_AI&&cb_navigate(&b,0,"right",true)==1);
    assert(cb_navigate(&b,0,"left",true)==CB_BUILTIN_OC);
    assert(cb_navigate(&b,CB_BUILTIN_AI,"right",true)==CB_BUILTIN_OC);
    assert(cb_navigate(&b,CB_BUILTIN_OC,"right",true)==1);
    cb_bundle_t configured=b;configured.version=CB_SECTIONS_CACHE|CB_THINKING|(CB_INSPIRATION<<4);
    assert(cb_navigate(&configured,0,"action",false)==5);
    assert(cb_navigate(&configured,0,"right",true)==5&&cb_navigate(&configured,5,"right",true)==1);
    assert(cb_navigate(&configured,1,"right",true)==5&&cb_navigate(&configured,0,"left",true)==1);
    assert(cb_reading_column(&configured,1,"right",true)==CB_READING);
    assert(cb_reading_column(&configured,5,"left",true)==CB_READING);
    assert(cb_reading_column(&configured,0,"right",true)==5);
    assert(cb_reading_column(&configured,0,"left",true)==CB_READING);
    assert(cb_reading_column(&configured,CB_READING,"right",true)==5);
    assert(cb_reading_column(&configured,CB_READING,"left",true)==1);
    puts("PASS configured tab order and disabled AI/OC without frame reorder");
    assert(cb_navigate(&b,CB_BUILTIN_OC,"left",true)==CB_BUILTIN_AI);
    assert(cb_reading_column(&b,CB_BUILTIN_OC,"right",true)==CB_READING);
    assert(cb_reading_column(&b,1,"left",true)==CB_READING);
    assert(cb_reading_column(&b,CB_BUILTIN_INSPIRATION,"right",true)==5);
    assert(cb_reading_column(&b,CB_BUILTIN_INSPIRATION,"left",true)==CB_READING);
    configured.version=CB_SECTIONS_CACHE|CB_INSPIRATION|(CB_THINKING<<4);
    assert(cb_reading_column(&configured,CB_BUILTIN_INSPIRATION,"right",true)==5);
    assert(cb_reading_column(&configured,CB_BUILTIN_INSPIRATION,"left",true)==CB_READING);
    assert(cb_reading_column(&b,CB_READING,"left",true)==CB_BUILTIN_OC);
    assert(cb_reading_column(&b,CB_READING,"right",true)==1);
    assert(cb_reading_column(NULL,CB_BUILTIN_HOME,"left",true)==CB_READING);
    assert(cb_reading_column(NULL,CB_BUILTIN_HOME,"right",true)==CB_BUILTIN_INSPIRATION);
    assert(cb_reading_column(NULL,CB_BUILTIN_HOME,"left",false)==CB_BUILTIN_HOME);
    assert(cb_navigate(&b,CB_BUILTIN_OC,"action",false)==CB_BUILTIN_OC);
    assert(cb_navigate(&b,CB_BUILTIN_OC,"back",false)==0);
    puts("PASS cached navigation excludes hidden standby cover in both directions");
    cb_bundle_t reader={.count=5,.home_id="home"};
    reader.pages[0]=(cb_page_t){.id="home",.page=CB_HOME,.detail=-1,.thread_id="task-exact"};
    reader.pages[1]=(cb_page_t){.id="home-roam-1",.page=CB_HOME,.detail=-1,.thread_id="spark-exact"};
    reader.pages[2]=(cb_page_t){.id="task-detail",.page=CB_THINKING,.detail=0,.thread_id="task-exact",.appearance=CB_TASK};
    reader.pages[3]=(cb_page_t){.id="spark-detail",.page=CB_INSPIRATION,.detail=0,.thread_id="spark-exact"};
    reader.pages[4]=(cb_page_t){.id="cover",.page=CB_HOME,.detail=-1,.appearance=CB_THEME_COVER};
    assert(cb_navigate(&reader,0,"left",false)==0);
    assert(cb_navigate(&reader,0,"right",false)==1&&cb_navigate(&reader,1,"left",false)==0);
    assert(cb_navigate(&reader,1,"right",false)==1);
    assert(cb_navigate(&reader,0,"action",false)==2&&cb_navigate(&reader,1,"action",false)==3);
    assert(cb_navigate(&reader,1,"power",false)==0);
    puts("PASS reader Home stops at edges and opens exact Task/Spark originals without starting work");
    cb_bundle_t custom={.count=5,.home_id="home"};
    custom.pages[0]=(cb_page_t){.id="home",.page=CB_HOME,.detail=-1};
    custom.pages[1]=(cb_page_t){.id="write-list",.page=CB_CUSTOM1,.detail=-1,.thread_id="write"};
    custom.pages[2]=(cb_page_t){.id="write-detail",.page=CB_CUSTOM1,.detail=0,.thread_id="write"};
    custom.pages[3]=(cb_page_t){.id="think",.page=CB_THINKING,.detail=-1};
    custom.pages[4]=(cb_page_t){.id="idea",.page=CB_INSPIRATION,.detail=-1};
    assert(cb_navigate(&custom,0,"right",true)==1);
    assert(cb_navigate(&custom,1,"right",false)==1);
    assert(cb_navigate(&custom,1,"action",false)==2);
    assert(cb_navigate(&custom,2,"back",false)==1);
    assert(cb_navigate(&custom,2,"right",true)==3);
    assert(cb_navigate(&custom,3,"right",true)==4);
    assert(cb_navigate(&custom,4,"right",true)==CB_BUILTIN_AI);
    assert(cb_navigate(&custom,0,"left",true)==CB_BUILTIN_OC);
    assert(cb_navigate(&custom,2,"power",false)==0);
    puts("PASS custom page order, within-page short press, details and home");
    cb_bundle_t conversations={.count=5,.home_id="home"};
    conversations.pages[0]=(cb_page_t){.id="home",.page=CB_HOME,.detail=-1};
    conversations.pages[1]=(cb_page_t){.id="spark-list",.page=CB_INSPIRATION,.detail=-1,.thread_id="same"};
    conversations.pages[2]=(cb_page_t){.id="spark-text",.page=CB_INSPIRATION,.detail=0,.thread_id="same"};
    conversations.pages[3]=(cb_page_t){.id="ai-list",.page=CB_AI,.detail=-1,.thread_id="same"};
    conversations.pages[4]=(cb_page_t){.id="ai-text",.page=CB_AI,.detail=0,.thread_id="same"};
    assert(cb_navigate(&conversations,3,"action",false)==4);
    assert(cb_navigate(&conversations,4,"back",false)==3);
    assert(cb_navigate(&conversations,1,"action",false)==2);
    assert(cb_navigate(&conversations,2,"right",false)==2);
    assert(cb_navigate(&conversations,2,"right",true)==CB_BUILTIN_THINKING);
    assert(cb_navigate(&conversations,CB_BUILTIN_THINKING,"right",true)==3);
    cb_bundle_t empty={0};
    assert(cb_navigate(&empty,-1,"right",true)==CB_BUILTIN_INSPIRATION);
    assert(cb_navigate(NULL,CB_BUILTIN_HOME,"left",true)==CB_BUILTIN_OC);
    for(int page=CB_BUILTIN_OC;page<=CB_BUILTIN_HOME;page++){
        assert(cb_builtin_request(page));
        assert(cb_navigate(&empty,page,"left",false)==page);
        assert(cb_navigate(&empty,page,"right",false)==page);
        assert(cb_navigate(&empty,page,"action",false)==(page==CB_BUILTIN_HOME?CB_BUILTIN_INSPIRATION:page));
        assert(cb_navigate(&empty,page,"back",false)==CB_BUILTIN_HOME);
        assert(cb_navigate(&empty,page,"power",false)==CB_BUILTIN_HOME);
        if(page!=CB_BUILTIN_HOME){
            int next=page;
            for(unsigned i=0;i<4;i++)next=cb_navigate(&empty,next,"right",true);
            assert(next==page);
            for(unsigned i=0;i<4;i++)next=cb_navigate(&empty,next,"left",true);
            assert(next==page);
        }
    }
    assert(!cb_builtin_request(-1)&&!cb_builtin_request(0));
#ifndef CB_BOARD_V3_NON_TOUCH
    assert(!cb_builtin_request(CB_BUILTIN_EXPLORE));
#endif
    assert(cb_navigate(&empty,123,"action",false)==CB_BUILTIN_INSPIRATION);
    assert(cb_navigate(&b,CB_BUILTIN_THINKING,"right",true)==1);
    key_state_init(&key,false,false,true,0,30,550);
    int offline=CB_BUILTIN_HOME;unsigned changed=0;
    const bool levels[]={true,true,true,true,false,false};
    const uint64_t times[]={10,40,590,2000,2010,2040};
    for(unsigned i=0;i<6;i++){
        key_event_t event=key_state_update(&key,levels[i],times[i]);
        if(event==KEY_EVENT_SHORT||event==KEY_EVENT_LONG){offline=cb_navigate(&empty,offline,"right",event==KEY_EVENT_LONG);changed++;}
    }
    assert(offline==CB_BUILTIN_INSPIRATION&&changed==1);
    puts("PASS offline empty pages cycle once per long hold; no short/action items; Power/Back home");
    char hash[65];memset(hash,'a',64);hash[64]=0;
    assert(cb_receipt_matches("r",4,hash,"r","saved",4,hash,"m"));
    assert(!cb_receipt_matches("r",4,hash,"x","saved",4,hash,"m"));
    assert(!cb_receipt_matches("r",4,hash,"r","draft",4,hash,"m"));
    assert(!cb_receipt_matches("r",4,hash,"r","saved",5,hash,"m"));
    assert(!cb_receipt_matches("r",4,hash,"r","saved",4,hash,""));
    puts("PASS exact durable receipt policy");
    assert(!cb_id_valid("../x"));assert(!cb_id_valid("a:b"));assert(cb_id_valid("A_1-z"));
    puts("PASS path-safe stable identifiers");
    uint8_t *guard=malloc(CB_FRAME_BYTES+2);assert(guard);memset(guard,0x5a,CB_FRAME_BYTES+2);
    cb_feedback_frame(guard+1,"RECEIVED BY COMPUTER");
    assert(guard[0]==0x5a&&guard[CB_FRAME_BYTES+1]==0x5a);
    for(unsigned i=0;i<680*66;i++)assert(guard[i+1]==0x5a);
    free(guard);puts("PASS feedback footer stays within frame and preserves item pixels above it");
    cb_receiver_route_t route={0};
    assert(cb_receiver_use_fixed(&route,false,false,100));route.failed=true;
    assert(!cb_receiver_use_fixed(&route,false,false,200));
    assert(!cb_receiver_use_fixed(&route,false,true,40100));
    assert(cb_receiver_use_fixed(&route,false,false,40100));
    assert(!cb_receiver_use_fixed(&route,true,false,80100));
    puts("PASS stale saved receiver falls back to discovery; discovered endpoint wins; fixed retries bounded");
    return 0;
}
