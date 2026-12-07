#include "upload_audio_proof.h"
#include "upload_audio_cursor.h"
#include "upload_bootstrap.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static cJSON *cursor_reply(const char *id,double chunks,double bytes){
 cJSON *reply=cJSON_CreateObject();
 assert(reply&&cJSON_AddStringToObject(reply,"id",id)&&cJSON_AddNumberToObject(reply,"chunkCount",chunks)&&
        cJSON_AddNumberToObject(reply,"bytes",bytes));
 return reply;
}
static void check_binary_negotiation(void){
 cJSON *reply=cursor_reply("original",20,57160);
 cb_cloud_audio_cursor_t confirmed;
 assert(!cb_cloud_binary_upload_supported(reply));
 assert(cJSON_AddStringToObject(reply,"rawUploadProtocol","unknown-version"));
 assert(!cb_cloud_binary_upload_supported(reply));
 cJSON_DeleteItemFromObjectCaseSensitive(reply,"rawUploadProtocol");
 assert(cJSON_AddStringToObject(reply,"rawUploadProtocol",CB_CLOUD_BINARY_UPLOAD_PROTOCOL));
 assert(cb_cloud_binary_upload_supported(reply));
 assert(cb_cloud_audio_cursor(reply,"original",329728,&confirmed));
 assert(cb_cloud_audio_request_size(329728,confirmed,CB_AUDIO_SIZE_COMPACT)==970);
 assert(!cb_cloud_audio_cursor(reply,"other",329728,&confirmed));
 assert(cJSON_AddStringToObject(reply,"detail","upload_offset_mismatch"));
 assert(cb_cloud_binary_offset_conflict(true,409,reply));
 assert(!cb_cloud_binary_offset_conflict(true,422,reply));
 assert(!cb_cloud_binary_offset_conflict(false,409,reply));
 cJSON_DeleteItemFromObjectCaseSensitive(reply,"detail");
 assert(cJSON_AddStringToObject(reply,"detail","chunk_conflict"));
 assert(!cb_cloud_binary_offset_conflict(true,409,reply));
 cJSON_Delete(reply);
 puts("PASS binary offset negotiation, 301-sequence floor, exact conflict, and legacy fallback");
}
static void check_cursor(void){
 const unsigned total=101500;
 const char *id="original";
 cb_cloud_audio_cursor_t before,after;
 cJSON *reply=cursor_reply(id,2,64000);
 assert(cb_cloud_audio_cursor(reply,id,total,&before)&&before.chunks==2&&before.bytes==64000);
 cJSON_Delete(reply);
 size_t size=cb_cloud_audio_chunk_size(total,before.bytes);
 assert(size==8192&&(size+2u)/3u*4u+11u==10935);
 reply=cursor_reply(id,3,72192);
 assert(cb_cloud_audio_chunk_acked(reply,id,total,before,size));
 /* If that ACK was lost, re-begin observes the exact same mixed-size prefix. */
 assert(cb_cloud_audio_cursor(reply,id,total,&after)&&after.bytes==72192&&after.chunks==3);
 cJSON_Delete(reply);
 assert(cb_cloud_audio_chunk_size(total,after.bytes)==8192);
 reply=cursor_reply(id,4,80384);
 assert(!cb_cloud_audio_chunk_acked(reply,id,total,before,size)); /* server advanced farther */
 assert(cb_cloud_audio_chunk_acked(reply,id,total,after,size));
 cJSON_Delete(reply);
 reply=cursor_reply(id,3,72194);
 assert(!cb_cloud_audio_chunk_acked(reply,id,total,before,size)); /* wrong accepted length */
 cJSON_Delete(reply);
 reply=cursor_reply(id,2,64000);
 assert(!cb_cloud_audio_chunk_acked(reply,id,total,before,size)); /* no accepted chunk */
 cJSON_Delete(reply);
 before=(cb_cloud_audio_cursor_t){.chunks=6,.bytes=96768};
 size=cb_cloud_audio_chunk_size(total,before.bytes);
 assert(size==4732);
 reply=cursor_reply(id,7,total);
 assert(cb_cloud_audio_chunk_acked(reply,id,total,before,size));
 assert(cb_cloud_audio_cursor(reply,id,total,&after)&&after.bytes==total&&!cb_cloud_audio_chunk_size(total,after.bytes));
 cJSON_Delete(reply);

 const struct {double chunks,bytes;} bad[]={
   {0,2},{1,0},{1.5,8192},{1,8192.5},{1,8193},{1,32002},{4,total+2},{302,total},{301,64000}
 };
 for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++){
  reply=cursor_reply(id,bad[i].chunks,bad[i].bytes);
  assert(!cb_cloud_audio_cursor(reply,id,total,&after)&&after.bytes==total);
  cJSON_Delete(reply);
 }
 reply=cursor_reply("other",0,0);
 assert(!cb_cloud_audio_cursor(reply,id,total,&after));
 cJSON_Delete(reply);
 reply=cursor_reply(id,0,0);
 cJSON_DeleteItemFromObjectCaseSensitive(reply,"bytes");
 assert(!cb_cloud_audio_cursor(reply,id,total,&after));
 cJSON_Delete(reply);
 reply=cursor_reply(id,0,0);
 assert(cb_cloud_audio_cursor(reply,id,CB_PCM_BYTES,&after)&&!after.bytes&&!after.chunks);
 assert((CB_PCM_BYTES+CB_CLOUD_AUDIO_CHUNK_BYTES-1u)/CB_CLOUD_AUDIO_CHUNK_BYTES==235);
 cJSON_Delete(reply);
 puts("PASS cloud outbox cursor: 8 KiB payload, mixed-size resume, exact acknowledgement, final tail and invalid cursor rejection");
}

static void check_bounded_replay(void){
 const unsigned total=101500;
 const cb_cloud_audio_cursor_t before={.chunks=2,.bytes=64000},advanced={.chunks=3,.bytes=72192};
 cb_cloud_audio_retry_t retry={0};
 /* A fully written PUT with a missing ACK queries begin before any second
    PUT. A server-advanced cursor continues from the stored prefix. */
 assert(!cb_cloud_audio_allow_replay(&retry,true,false)&&retry.check_stall);
 cb_cloud_audio_cursor_t confirmed={0};
 cJSON *reply=cursor_reply("different",advanced.chunks,advanced.bytes);
 assert(!cb_cloud_audio_cursor(reply,"original",total,&confirmed)&&retry.check_stall);
 cJSON_Delete(reply);
 reply=cursor_reply("original",advanced.chunks,advanced.bytes);
 assert(cb_cloud_audio_cursor(reply,"original",total,&confirmed));cJSON_Delete(reply);
 assert(!cb_cloud_audio_retry_confirm_begin(&retry,before,confirmed));
 assert(confirmed.bytes==before.bytes+8192&&retry.size_mode==CB_AUDIO_SIZE_NORMAL&&!retry.unchanged_once);
 assert(!cb_cloud_audio_allow_replay(&retry,true,false));
 assert(!cb_cloud_audio_retry_confirm_begin(&retry,before,before));
 assert(retry.unchanged_once&&cb_cloud_audio_request_size(total,before,retry.size_mode)==8192);
 /* Foreground preemption must reconcile but is not a link failure. */
 assert(!cb_cloud_audio_allow_replay(&retry,true,true));
 assert(!cb_cloud_audio_retry_confirm_begin(&retry,before,before));
 assert(retry.unchanged_once&&retry.size_mode==CB_AUDIO_SIZE_NORMAL);
 assert(!cb_cloud_audio_allow_replay(&retry,true,false));
 assert(cb_cloud_audio_retry_confirm_begin(&retry,before,before));
 assert(!retry.unchanged_once&&cb_cloud_audio_request_size(total,before,retry.size_mode)==4096);
 for(unsigned i=0;i<2;i++){
  assert(!cb_cloud_audio_allow_replay(&retry,true,false));
  assert(cb_cloud_audio_retry_confirm_begin(&retry,before,before)==(i==1));
 }
 assert(retry.size_mode==CB_AUDIO_SIZE_COMPACT);
 /* The longest original queued take needs slightly larger compact packets
    to stay under 301 chunks when resuming its existing 4096-byte prefix. */
 cb_cloud_audio_cursor_t compact={.chunks=1,.bytes=4096};
 const unsigned compact_total=269312;
 assert(cb_cloud_audio_request_size(compact_total,compact,retry.size_mode)==886);
 while(compact.bytes<compact_total){
  size_t n=cb_cloud_audio_request_size(compact_total,compact,retry.size_mode);
  assert(n>0&&n<=886&&n%2==0&&compact.chunks<CB_CLOUD_AUDIO_MAX_CHUNKS);
  compact.bytes+=(unsigned)n;compact.chunks++;
 }
 assert(compact.bytes==compact_total);
 assert(cb_cloud_audio_request_size(CB_PCM_BYTES,(cb_cloud_audio_cursor_t){0},CB_AUDIO_SIZE_COMPACT)==6380);

 retry=(cb_cloud_audio_retry_t){0};
 /* A stale or preempted begin never authorizes a PUT until it is valid.
    Repeated locally cancelled waits alone never shrink the packet. */
 for(unsigned i=0;i<3;i++){
  assert(!cb_cloud_audio_allow_replay(&retry,true,true));
  assert(!cb_cloud_audio_retry_confirm_begin(&retry,before,before));
 }
 assert(!retry.unchanged_once&&retry.size_mode==CB_AUDIO_SIZE_NORMAL);
 assert(!cb_cloud_audio_allow_replay(&retry,true,false));
 assert(!cb_cloud_audio_retry_confirm_begin(&retry,before,(cb_cloud_audio_cursor_t){.chunks=3,.bytes=64000}));
 assert(!retry.unchanged_once);
 const cb_cloud_audio_cursor_t finished={.chunks=7,.bytes=total};
 assert(cb_cloud_audio_allow_replay(&retry,false,false)&&!cb_cloud_audio_allow_replay(&retry,false,false));
 assert(!cb_cloud_audio_retry_confirm_begin(&retry,finished,finished));
 assert(retry.size_mode==CB_AUDIO_SIZE_NORMAL&&!retry.finish_replayed);

 cb_cloud_audio_cursor_t long_take={0};
 assert(cb_cloud_audio_request_size(CB_PCM_BYTES,long_take,CB_AUDIO_SIZE_SMALL)==6380);
 while(long_take.bytes<CB_PCM_BYTES){
  size_t length=cb_cloud_audio_request_size(CB_PCM_BYTES,long_take,CB_AUDIO_SIZE_SMALL);
  assert(length>0&&length<=8192&&length%2==0&&long_take.chunks<CB_CLOUD_AUDIO_MAX_CHUNKS);
  long_take.chunks++;long_take.bytes+=(unsigned)length;
 }
 assert(long_take.bytes==CB_PCM_BYTES&&long_take.chunks<=CB_CLOUD_AUDIO_MAX_CHUNKS);
 assert(cb_cloud_audio_request_size(8192,(cb_cloud_audio_cursor_t){.chunks=300},CB_AUDIO_SIZE_SMALL)==8192);
 assert(cb_cloud_audio_request_size(8200,(cb_cloud_audio_cursor_t){.chunks=300},CB_AUDIO_SIZE_SMALL)==0);
 assert(cb_cloud_audio_request_size(4098,(cb_cloud_audio_cursor_t){.chunks=1,.bytes=4096},CB_AUDIO_SIZE_SMALL)==2);
 puts("PASS first lost chunk ACK queries begin, committed prefix skips replay, two proven stalls downsize, local preemption never counts, sequence budget and finish retry");
}

static void check_late_chunk_evidence(void){
 cb_cloud_audio_retry_t first={0},other={0};
 cb_cloud_audio_cursor_t before={.chunks=26,.bytes=145408},after={.chunks=27,.bytes=153600};
 cb_cloud_audio_header_result(&first,4,8192,true,false);
 cb_cloud_audio_header_begin(&first,4,before,before);
 assert(!first.slow_headers&&!first.timed_out_bytes);
 cb_cloud_audio_header_result(&first,4,8192,true,false);
 cb_cloud_audio_header_begin(&first,4,before,(cb_cloud_audio_cursor_t){.chunks=27,.bytes=149504});
 assert(!first.slow_headers);
 cb_cloud_audio_header_result(&first,4,8192,true,false);
 cb_cloud_audio_header_begin(&first,5,before,after);
 assert(!first.slow_headers);
 cb_cloud_audio_header_result(&first,4,8192,true,false);
 cb_cloud_audio_header_begin(&first,4,before,after);
 assert(first.slow_headers&&!first.timed_out_bytes&&!other.slow_headers);
 cb_cloud_audio_header_result(&first,4,4096,false,true);
 assert(first.slow_headers);
 cb_cloud_audio_header_result(&first,4,4096,false,false);
 assert(!first.slow_headers);
 cb_cloud_audio_header_result(&first,4,8192,false,false);
 cb_cloud_audio_header_begin(&first,4,before,after);
 assert(!first.slow_headers);
 puts("PASS late-header budget requires the same recording, link and exactly one durably advanced PUT");
}

static void check_upload_indicator(void){
 cb_audio_upload_indicator_t slots[2]={0};
 assert(cb_audio_upload_indicator_update(&slots[0],"first",0,1000));
 assert(!strcmp(slots[0].id,"first")&&slots[0].percent==0);
 assert(cb_audio_upload_indicator_update(&slots[0],"first",254,1000)&&slots[0].percent==25);
 assert(!cb_audio_upload_indicator_update(&slots[0],"first",259,1000));
 assert(cb_audio_upload_indicator_update(&slots[1],"second",762,1000)&&slots[1].percent==76);
 assert(!cb_audio_upload_indicator_update(&slots[0],"first",1001,1000)&&slots[0].percent==25);
 assert(cb_audio_upload_indicator_update(&slots[0],"first",1000,1000)&&slots[0].percent==100);
 assert(cb_audio_upload_indicator_update(&slots[0],"new",0,1000)&&slots[0].percent==0&&!strcmp(slots[0].id,"new"));
 assert(!strcmp(slots[1].id,"second")&&slots[1].percent==76);
 puts("PASS confirmed byte percentages, independent original identities, slot reuse and whole-audio receipt boundary");
}

static void check_bootstrap_lane(void){
 cb_upload_boot_t lane={0};
 cb_upload_boot_scope(&lane,3,"owner");
 const unsigned epoch=lane.epoch;
 assert(cb_upload_boot_raw(&lane,0,true)==CB_BOOT_RAW_NONE);
 assert(cb_upload_boot_probe(&lane,10,false));
 assert(cb_upload_boot_raw(&lane,9000,true)==CB_BOOT_RAW_NONE); /* first discovery */
 cb_upload_boot_probed(&lane,epoch,-1,9010);
 assert(!cb_upload_boot_probe(&lane,9011,false));
 assert(cb_upload_boot_raw(&lane,9011,true)==CB_BOOT_RAW_ONCE);
 assert(cb_upload_boot_selected(&lane,epoch,"owner","one"));
 cb_cloud_audio_cursor_t cursor;
 cJSON *bad=cursor_reply("other",1,768);
 if(cb_cloud_audio_cursor(bad,"one",8192,&cursor))
     cb_upload_boot_confirmed(&lane,epoch,"owner","one",9012);
 cJSON_Delete(bad);
 lane.raw=CB_BOOT_RAW_NONE;
 assert(cb_upload_boot_raw(&lane,9013,true)==CB_BOOT_RAW_NONE);
 assert(cb_upload_boot_probe(&lane,9014,false));
 cb_upload_boot_probed(&lane,epoch,503,9015);
 assert(cb_upload_boot_raw(&lane,9016,true)==CB_BOOT_RAW_ONCE);
 cJSON *valid=cursor_reply("one",1,768);
 assert(cb_cloud_audio_cursor(valid,"one",8192,&cursor));
 cJSON_Delete(valid);
 cb_upload_boot_confirmed(&lane,epoch,"owner","one",10000);
 lane.raw=CB_BOOT_RAW_NONE;
 assert(!cb_upload_boot_probe(&lane,11000,false));
 assert(cb_upload_boot_raw(&lane,11001,false)==CB_BOOT_RAW_NONE);
 assert(cb_upload_boot_raw(&lane,11002,true)==CB_BOOT_RAW_VERIFIED);
 assert(cb_upload_boot_selected(&lane,epoch,"owner","one"));
 cb_upload_boot_confirmed(&lane,epoch,"owner","one",25000);
 assert(!cb_upload_boot_probe(&lane,30000,false)); /* finish the raw boundary */
 lane.raw=CB_BOOT_RAW_NONE;
 assert(cb_upload_boot_raw(&lane,30001,true)==CB_BOOT_RAW_NONE);
 assert(cb_upload_boot_probe(&lane,30002,false)); /* acknowledgements never extend this deadline */
 assert(cb_upload_boot_raw(&lane,38001,true)==CB_BOOT_RAW_NONE);
 assert(cb_upload_boot_raw(&lane,38002,true)==CB_BOOT_RAW_VERIFIED);
 lane.raw=CB_BOOT_RAW_NONE;
 cb_upload_boot_probed(&lane,epoch,-1,39000);
 assert(cb_upload_boot_raw(&lane,39001,true)==CB_BOOT_RAW_ONCE);
 assert(cb_upload_boot_probe(&lane,39002,true)); /* actual control can interrupt */
 cb_upload_boot_probed(&lane,epoch,403,39003);
 cb_upload_boot_confirmed(&lane,epoch,"owner","one",39004);
 assert(!lane.record[0]&&cb_upload_boot_raw(&lane,39005,true)==CB_BOOT_RAW_NONE);

 assert(cb_upload_boot_probe(&lane,40000,false));
 cb_upload_boot_probed(&lane,epoch,-1,40010);
 assert(cb_upload_boot_raw(&lane,40011,true)==CB_BOOT_RAW_ONCE);
 cb_upload_boot_confirmed(&lane,epoch,"old-owner","one",40012);
 assert(!lane.record[0]);
 cb_upload_boot_confirmed(&lane,epoch,"owner","one",40012);
 lane.raw=CB_BOOT_RAW_NONE;
 assert(cb_upload_boot_raw(&lane,40013,true)==CB_BOOT_RAW_VERIFIED);
 assert(!cb_upload_boot_selected(&lane,epoch,"owner","other")&&!lane.record[0]);
 lane.raw=CB_BOOT_RAW_NONE;
 assert(cb_upload_boot_raw(&lane,40014,true)==CB_BOOT_RAW_NONE);
 assert(cb_upload_boot_probe(&lane,40015,false));
 cb_upload_boot_scope(&lane,4,"owner"); /* late status from the old link */
 cb_upload_boot_probed(&lane,epoch,-1,40016);
 assert(cb_upload_boot_raw(&lane,40017,true)==CB_BOOT_RAW_NONE);
 assert(cb_upload_boot_probe(&lane,40018,false));
 cb_upload_boot_probed(&lane,lane.epoch,-1,40019);
 assert(cb_upload_boot_raw(&lane,40020,true)==CB_BOOT_RAW_ONCE);
 unsigned prior=lane.epoch;
 cb_upload_boot_scope(&lane,4,"new-owner");
 cb_upload_boot_confirmed(&lane,prior,"owner","one",40021);
 assert(!cb_upload_boot_selected(&lane,prior,"owner","one")&&!lane.record[0]);
 assert(cb_upload_boot_raw(&lane,40022,true)==CB_BOOT_RAW_NONE);
 puts("PASS cold cloud cursor permits scoped raw continuations, bounded discovery and urgent control");
}

int main(void){
 cb_upload_boot_t screen={0};
 cb_upload_boot_scope(&screen,1,"owner");unsigned e=screen.epoch;
 assert(!cb_boot_screen_take(&screen,1));
 for(unsigned i=0;i<4;i++){
    const int ignored[]={0,200,-2,404};
    cb_boot_screen_offer(&screen,e,ignored[i],100,true);
    assert(!cb_boot_screen_take(&screen,101));
 }
 cb_boot_screen_offer(&screen,e,-1,100,false);
 assert(!cb_boot_screen_take(&screen,101));
 cb_boot_screen_offer(&screen,e,-1,100,true);
 assert(!cb_boot_screen_take(&screen,2100));
 cb_boot_screen_offer(&screen,e,503,2200,true);
 assert(cb_boot_screen_take(&screen,2201)&&!cb_boot_screen_take(&screen,2202));
 assert(!screen.raw&&!screen.once&&screen.screen_until==10701);
 cb_boot_screen_end(&screen,e,403);
 cb_boot_screen_offer(&screen,e,-1,2300,true);
 assert(!cb_boot_screen_take(&screen,2301));
 cb_upload_boot_scope(&screen,2,"owner");
 cb_boot_screen_offer(&screen,e,-1,2400,true);
 assert(!cb_boot_screen_take(&screen,2401));
 cb_boot_screen_offer(&screen,screen.epoch,-1,2500,true);
 assert(cb_boot_screen_take(&screen,2501));
 cb_boot_screen_end(&screen,e,401);
 assert(!screen.screen_denied);
 cb_boot_screen_end(&screen,screen.epoch,200);
 assert(!screen.screen_until&&!cb_boot_screen_take(&screen,2510));
 puts("PASS cold screen: one transient-failure turn, no grant on authentication loss, scope change, or stale callback");
 cb_record_t record={.bytes=6400};memset(record.hash,'a',64);record.hash[64]=0;
 cJSON *body=cJSON_CreateObject();cJSON_AddStringToObject(body,"id","original");
 assert(!cb_upload_add_raw_proof(body,&record,false));assert(!cJSON_GetObjectItem(body,"rawAudio"));
 assert(cb_upload_add_raw_proof(body,&record,true));
 cJSON *proof=cJSON_GetObjectItem(body,"rawAudio");assert(cJSON_GetNumberValue(cJSON_GetObjectItem(proof,"bytes"))==6400);assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(proof,"sha256")),record.hash));
 assert(!cb_upload_retry_without_raw_proof(body,401));assert(!cb_upload_retry_without_raw_proof(body,409));assert(!cb_upload_retry_without_raw_proof(body,500));
 assert(cb_upload_retry_without_raw_proof(body,422));assert(!cb_upload_retry_without_raw_proof(body,422));assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(body,"id")),"original"));
 record.bytes=6401;assert(!cb_upload_add_raw_proof(body,&record,true));record.bytes=1920002;assert(!cb_upload_add_raw_proof(body,&record,true));record.bytes=6400;record.hash[0]='x';assert(!cb_upload_add_raw_proof(body,&record,true));
 cJSON_Delete(body);puts("PASS negotiated raw proof, committed hash and single legacy fallback");
 check_binary_negotiation();check_cursor();check_bounded_replay();check_upload_indicator();check_late_chunk_evidence();check_bootstrap_lane();return 0;
}
