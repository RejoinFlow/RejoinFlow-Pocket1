#include "app.h"
#include "reading_context.h"
#include "receiver_handover.h"
#include "power_control.h"
#include "connection_feedback.h"
#include "mbedtls/sha256.h"
#include "mbedtls/base64.h"
#include "esp_partition.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern int host_fail_after,host_operations;
extern size_t host_erase_offset,host_erase_bytes;
extern unsigned host_erase_calls,host_delay_calls,host_decode_calls,host_cancel_decode_after;
extern size_t host_decode_max_bytes;
extern bool host_cancel_shutdown;
static void digest(const uint8_t *data,size_t n,char out[65]){uint8_t hash[32];assert(!mbedtls_sha256(data,n,hash,0));for(int i=0;i<32;i++)snprintf(out+2*i,3,"%02x",hash[i]);}
static cb_record_t make_record(int n,uint8_t *pcm){
    cb_record_t r={.bytes=CB_PCM_BYTES,.duration_ms=60000};
    snprintf(r.id,sizeof(r.id),"record-%d",n);memset(pcm,n,CB_PCM_BYTES);digest(pcm,CB_PCM_BYTES,r.hash);
    strcpy(r.context.kind,n==1?"reply":"inspiration");
    if(n==1){strcpy(r.context.thread_id,"thread-a");strcpy(r.context.reply_id,"message-a");}
    strcpy(r.context.frame_id,"frame-a");strcpy(r.context.revision,"bundle-1");r.context.monotonic_ms=12345;
    return r;
}
static cJSON *receipt(const cb_record_t *r){cJSON *j=cJSON_CreateObject();cJSON_AddStringToObject(j,"id",r->id);cJSON_AddStringToObject(j,"status","saved");cJSON_AddStringToObject(j,"hash",r->hash);cJSON_AddNumberToObject(j,"bytes",r->bytes);cJSON_AddStringToObject(j,"messageId","message-saved");return j;}
static cJSON *bundle(const char *revision){
    uint8_t *frame=malloc(CB_FRAME_WIRE_BYTES);unsigned char *encoded=malloc(69709);size_t length=0;
    memset(frame,0xff,CB_FRAME_WIRE_BYTES);memcpy(frame,"CTF2\0\0\0\0",8);
    assert(!mbedtls_base64_encode(encoded,69709,&length,frame,CB_FRAME_WIRE_BYTES));assert(length==69708);
    cJSON *b=cJSON_CreateObject();cJSON_AddStringToObject(b,"revision",revision);cJSON_AddStringToObject(b,"displayProfile",CB_PROFILE);
    cJSON *m=cJSON_AddObjectToObject(b,"manifest");cJSON_AddStringToObject(m,"schema","continue-board-v1");cJSON_AddStringToObject(m,"homeFrameId","home");
    cJSON *pages=cJSON_AddArrayToObject(b,"pages");
    const char *ids[]={"home","list-a","detail-a"},*kinds[]={"home","inspiration","inspiration"};
    for(int i=0;i<3;i++){
        cJSON *p=cJSON_CreateObject();cJSON_AddItemToArray(pages,p);cJSON_AddStringToObject(p,"id",ids[i]);cJSON_AddStringToObject(p,"page",kinds[i]);
        if(i){cJSON_AddStringToObject(p,"threadId","thread-a");cJSON_AddStringToObject(p,"messageId","message-a");}
        else{cJSON_AddNullToObject(p,"threadId");cJSON_AddNullToObject(p,"messageId");}
        cJSON_AddNumberToObject(p,"detailPage",i==2?0:-1);cJSON_AddStringToObject(p,"frame",(char *)encoded);
        cb_context_t context={0};strcpy(context.kind,i?"reply":"inspiration");strcpy(context.frame_id,ids[i]);strcpy(context.revision,revision);
        if(i){strcpy(context.thread_id,"thread-a");strcpy(context.reply_id,"message-a");}
        cJSON_AddItemToObject(p,"context",cb_context_json(&context));
    }
    free(frame);free(encoded);return b;
}
enum { TEST_SLOT_BASE=0x10000,TEST_SLOT_BYTES=0x200000,TEST_SECTOR=4096,TEST_SHORT_BYTES=64000 };
static void unchanged_other_data(char hash[65]){
    /* Includes both other audio slots, both page-cache generations and the
       unallocated tail. This reads only the synthetic host test partition. */
    const esp_partition_t *p=esp_partition_find_first(0,0,"outbox");assert(p);
    size_t start=TEST_SLOT_BASE+TEST_SLOT_BYTES,n=p->size-start;
    uint8_t *bytes=malloc(n);assert(bytes&&esp_partition_read(p,start,bytes,n)==ESP_OK);
    digest(bytes,n,hash);free(bytes);
}
static void preserved_pending_and_cache(uint8_t *pcm){
    assert(cb_storage_read(1,0,pcm,CB_PCM_BYTES));for(int i=0;i<CB_PCM_BYTES;i++)assert(pcm[i]==1);
    assert(cb_storage_read(2,0,pcm,CB_PCM_BYTES));for(int i=0;i<CB_PCM_BYTES;i++)assert(pcm[i]==2);
    assert(cb_bundle_load());uint8_t *frame=malloc(CB_FRAME_BYTES);assert(frame);
    assert(cb_frame_read(0,frame));for(int i=0;i<CB_FRAME_BYTES;i++)assert(frame[i]==0xff);free(frame);
}
static cb_record_t short_record(uint8_t *pcm){
    cb_record_t r=make_record(7,pcm);r.bytes=TEST_SHORT_BYTES;r.duration_ms=r.bytes/32;
    digest(pcm,r.bytes,r.hash);return r;
}
static void assert_short_contents(const cb_record_t *r,uint8_t *pcm){
    assert(!strcmp(r->id,"record-7")&&r->bytes==TEST_SHORT_BYTES&&r->duration_ms==2000);
    assert(cb_storage_read(0,0,pcm,r->bytes));for(unsigned i=0;i<r->bytes;i++)assert(pcm[i]==7);
    char hash[65];digest(pcm,r->bytes,hash);assert(!strcmp(hash,r->hash));
    assert(!cb_storage_read(0,r->bytes,pcm,1)&&!cb_storage_read(0,0,pcm,CB_PCM_BYTES));
    /* Old acknowledged bytes really still exist after the shorter erase, but
       can never be returned through the recording reader or its hash/receipt. */
    const esp_partition_t *p=esp_partition_find_first(0,0,"outbox");uint8_t tail[32];
    assert(esp_partition_read(p,TEST_SLOT_BASE+0x20000,tail,sizeof(tail))==ESP_OK);
    for(unsigned i=0;i<sizeof(tail);i++)assert(tail[i]==0);
}
bool cb_spi_card_ready(void){return false;}
int main(int argc,char **argv){
    cb_lock=(void *)1;cb_fs_lock=(void *)2;
    assert(argc>=2);uint8_t *pcm=malloc(CB_PCM_BYTES);assert(pcm);
    if(!strcmp(argv[1],"ota-cache")){
        assert(cb_storage_mount(true));
        cJSON *old=bundle("ota-cache-one");
        /* The first page is deliberately non-blank. Its only source on retry
           is the verified prefix written before page two failed. */
        cJSON *partial=cJSON_Duplicate(old,1);
        cJSON *partial_pages=cJSON_GetObjectItem(partial,"pages");
        cJSON *first=cJSON_GetArrayItem(partial_pages,0);
        uint8_t *wire=calloc(1,CB_FRAME_WIRE_BYTES);
        unsigned char *packed=malloc(69709);size_t packed_size=0;
        assert(wire&&packed);memcpy(wire,"CTF2",4);
        assert(!mbedtls_base64_encode(packed,69709,&packed_size,wire,CB_FRAME_WIRE_BYTES));
        char prefix_hash[65];digest(wire+8,CB_FRAME_BYTES,prefix_hash);
        assert(cJSON_ReplaceItemInObject(first,"frame",cJSON_CreateString((char *)packed)));
        cJSON_AddStringToObject(first,"sha256",prefix_hash);
        assert(cJSON_ReplaceItemInObject(cJSON_GetArrayItem(partial_pages,1),"frame",cJSON_CreateString("bad")));
        assert(!cb_bundle_install(partial)&&!cb_bundle_load());
        cJSON_Delete(partial);free(packed);free(wire);
        first=cJSON_GetArrayItem(cJSON_GetObjectItem(old,"pages"),0);
        cJSON_DeleteItemFromObject(first,"frame");
        cJSON_AddStringToObject(first,"sha256",prefix_hash);
        assert(cb_bundle_install(old)&&cb_bundle_load());
        cJSON_Delete(old);
        cJSON *next=bundle("ota-cache-two");
        cJSON *frames=cJSON_GetObjectItem(next,"pages");
        cJSON *incomplete=cJSON_GetArrayItem(frames,1);
        assert(cJSON_ReplaceItemInObject(incomplete,"frame",cJSON_CreateString("bad")));
        assert(!cb_bundle_install(next)&&cb_bundle_load()&&!strcmp(cb_bundle.revision,"ota-cache-one"));
        cJSON_Delete(next);
        next=bundle("ota-cache-two");
        frames=cJSON_GetObjectItem(next,"pages");
        uint8_t *raw=malloc(CB_FRAME_WIRE_BYTES),*output=malloc(CB_FRAME_BYTES);
        unsigned char *encoded=malloc(69709);
        assert(raw&&output&&encoded);
        memcpy(raw,"CTF2\0\0\0\0",8);
        /* Exercise the raw fallback for a frame that expands under RLE. */
        for(unsigned i=0;i<CB_FRAME_BYTES;i++)raw[8+i]=i%2?0xaa:0x55;
        size_t size=0;
        assert(!mbedtls_base64_encode(encoded,69709,&size,raw,CB_FRAME_WIRE_BYTES));
        assert(cJSON_ReplaceItemInObject(cJSON_GetArrayItem(frames,1),"frame",cJSON_CreateString((char *)encoded)));
        cJSON *unchanged=cJSON_GetArrayItem(frames,2);
        memset(output,0xff,CB_FRAME_BYTES);
        char unchanged_hash[65];digest(output,CB_FRAME_BYTES,unchanged_hash);
        cJSON_DeleteItemFromObject(unchanged,"frame");
        cJSON_AddStringToObject(unchanged,"sha256",unchanged_hash);
        assert(cb_bundle_install(next)&&cb_bundle_load()&&!strcmp(cb_bundle.revision,"ota-cache-two"));
        assert(cb_frame_read(1,output)&&!memcmp(output,raw+8,CB_FRAME_BYTES));
        assert(cb_frame_read(0,output));
        for(unsigned i=0;i<CB_FRAME_BYTES;i++)assert(output[i]==0xff);
        free(encoded);free(output);free(raw);cJSON_Delete(next);
        puts("PASS single OTA bank: resume cold install, preserve warm cache on failure, round-trip changed and unchanged frames");
    }else if(!strcmp(argv[1],"reading-write")){
        assert(cb_storage_mount(false));cb_record_t r=short_record(pcm);memset(r.owner,'a',64);
        cb_record_extra_t extra={.session_id="reading_turn",.book_id="book",.book_page=2};memset(extra.book_version,'b',64);
        cb_frozen_reading_t *reading=calloc(1,sizeof(*reading));assert(reading);strcpy(reading->book_id,"book");strcpy(reading->book_version,extra.book_version);memset(reading->frame_hash,'c',64);memset(reading->source_revision,'d',64);strcpy(reading->chapter_id,"chapter");reading->page=2;reading->start_offset=10;reading->end_offset=13;strcpy(reading->excerpt,"A\xf0\x9f\x8c\x8a\xe4\xb8\xad");assert(cb_reading_valid(reading));
        int slot=cb_storage_reserve();assert(slot==0);host_operations=0;if(argc==3)host_fail_after=atoi(argv[2]);bool ok=cb_storage_commit_reading(slot,&r,&extra,reading,pcm);if(argc==3)assert(!ok);else assert(ok);free(reading);printf("PASS reading raw write: commit=%d operations=%d\n",ok,host_operations);
    }else if(!strcmp(argv[1],"reading-recover")||!strcmp(argv[1],"reading-cut-recover")||!strcmp(argv[1],"reading-corrupt")){
        assert(cb_storage_mount(false));int slot;cb_record_t r;bool available=cb_storage_peek(&slot,&r);
        if(strcmp(argv[1],"reading-cut-recover"))assert(available&&slot==0);
        if(available){cb_frozen_reading_t *reading=calloc(1,sizeof(*reading));assert(reading);bool ok=cb_storage_reading(slot,reading);
            if(!strcmp(argv[1],"reading-corrupt")){assert(!ok&&cb_pending==1&&cb_storage_read(slot,0,pcm,r.bytes));puts("PASS corrupt frozen context blocks upload, retains exact original raw");}
            else{assert(ok&&cb_reading_valid(reading)&&!strcmp(reading->excerpt,"A\xf0\x9f\x8c\x8a\xe4\xb8\xad"));cb_record_extra_t extra;assert(cb_storage_extra(slot,&extra)&&extra.book_page==2&&!strcmp(extra.session_id,"reading_turn"));assert(cb_storage_read(slot,0,pcm,r.bytes));for(unsigned i=0;i<r.bytes;i++)assert(pcm[i]==7);puts("PASS reboot preserves raw + Unicode excerpt + exact immutable page anchors");}free(reading);
        }else puts("PASS interrupted V2 commit exposes no partial context or uploadable raw");
    }else if(!strcmp(argv[1],"initialize")){
        assert(!cb_storage_mount(false));assert(cb_storage_mount(true));assert(cb_pending==0);
        puts("PASS explicit blank-only initialization");
    }else if(!strcmp(argv[1],"write-two")){
        assert(cb_storage_mount(false));
        for(int i=0;i<2;i++){cb_record_t r=make_record(i,pcm);int slot=cb_storage_reserve();assert(slot==i);assert(cb_storage_commit(slot,&r,pcm));}
        assert(cb_pending==2);puts("PASS two complete 60s recordings persist independently");
    }else if(!strcmp(argv[1],"write-third")){
        assert(cb_storage_mount(false));cb_record_t r=make_record(2,pcm);int slot=cb_storage_reserve();assert(slot==2);assert(cb_storage_commit(slot,&r,pcm));
        assert(cb_pending==3);assert(cb_storage_reserve()==-1);puts("PASS three full 60s recordings and full-queue rejection");
    }else if(!strcmp(argv[1],"cut-third")){
        assert(argc==3&&cb_storage_mount(false));cb_record_t r=make_record(2,pcm);int slot=cb_storage_reserve();assert(slot==2);
        host_fail_after=atoi(argv[2]);host_operations=0;bool ok=cb_storage_commit(slot,&r,pcm);assert(!ok);
        puts("PASS simulated interrupted third-slot write");
    }else if(!strcmp(argv[1],"recover-two")){
        assert(cb_storage_mount(false));assert(cb_pending>=2);
        int slot=-1;cb_record_t r;assert(cb_storage_peek(&slot,&r)&&slot==0&&!strcmp(r.id,"record-0"));
        assert(cb_storage_read(0,0,pcm,CB_PCM_BYTES));for(int i=0;i<CB_PCM_BYTES;i++)assert(pcm[i]==0);
        assert(cb_storage_read(1,0,pcm,CB_PCM_BYTES));for(int i=0;i<CB_PCM_BYTES;i++)assert(pcm[i]==1);
        puts("PASS interrupted later write preserves both earlier committed recordings");
    }else if(!strcmp(argv[1],"owners-empty")){
        assert(cb_storage_mount(false)&&cb_pending==3);
        assert(cb_storage_owners_match_locked("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
        assert(cb_pending==3);puts("PASS pending unpaired owners allow first binding without mutation");
    }else if(!strcmp(argv[1],"owners-bound")){
        assert(cb_storage_mount(false)&&cb_pending==2);cb_record_t r=make_record(2,pcm);
        memset(r.owner,'a',64);r.owner[64]=0;int slot=cb_storage_reserve();assert(slot==2&&cb_storage_commit(slot,&r,pcm));
        assert(cb_storage_owners_match_locked(r.owner));
        assert(!cb_storage_owners_match_locked("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"));
        assert(cb_pending==3);puts("PASS actual persisted owner rejects different receiver");
    }else if(!strcmp(argv[1],"owners-recover")){
        assert(cb_storage_mount(false)&&cb_pending==3);
        assert(cb_storage_owners_match_locked("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
        assert(!cb_storage_owners_match_locked("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"));
        puts("PASS recording ownership guard survives reboot");
    }else if(!strcmp(argv[1],"recover-three")){
        assert(cb_storage_mount(false)&&cb_pending==3);int slot=-1;cb_record_t r;assert(cb_storage_peek(&slot,&r)&&slot==0);
        cJSON *j=receipt(&r);
        cb_shutdown_requested=true;host_operations=0;assert(!cb_storage_ack(slot,&r,j)&&cb_pending==3&&host_operations==0);cb_shutdown_requested=false;puts("PASS shutdown retains pending audio without late ACK writes");
        cJSON_ReplaceItemInObject(j,"bytes",cJSON_CreateNumber(r.bytes+0.9));assert(!cb_storage_ack(slot,&r,j)&&cb_pending==3);
        cJSON_ReplaceItemInObject(j,"bytes",cJSON_CreateNumber(r.bytes));cJSON_ReplaceItemInObject(j,"messageId",cJSON_CreateString(""));assert(!cb_storage_ack(slot,&r,j));
        cJSON_ReplaceItemInObject(j,"messageId",cJSON_CreateString("message-saved"));assert(cb_storage_ack(slot,&r,j)&&cb_pending==2);assert(!cb_storage_ack(slot,&r,j)&&cb_pending==2);
        cJSON_Delete(j);puts("PASS reboot recovery and strict durable receipt marker");
    }else if(!strcmp(argv[1],"recover-acked")){
        assert(cb_storage_mount(false)&&cb_pending==2);int slot=-1;cb_record_t r;assert(cb_storage_peek(&slot,&r)&&slot==1);
        assert(!strcmp(r.context.kind,"reply")&&!strcmp(r.context.thread_id,"thread-a")&&!strcmp(r.context.reply_id,"message-a"));
        assert(cb_storage_reserve()==0);puts("PASS ACK marker survives reboot and frozen reply context survives upload delay");
    }else if(!strcmp(argv[1],"cut-ack")){
        assert(cb_storage_mount(false)&&cb_pending==3);int slot=-1;cb_record_t r;
        assert(cb_storage_peek_slot(2,&r)&&!strcmp(r.id,"record-2")&&cb_pending==3);
        assert(!cb_storage_peek_slot(-1,&r)&&!cb_storage_peek_slot(CB_STORAGE_SLOTS,&r));
        assert(cb_storage_peek(&slot,&r));
        cJSON *j=receipt(&r);host_fail_after=1;host_operations=0;assert(!cb_storage_ack(slot,&r,j));assert(cb_pending==3);cJSON_Delete(j);
        puts("PASS partial ACK marker is not accepted");
    }else if(!strcmp(argv[1],"check-unacked")){
        assert(cb_storage_mount(false)&&cb_pending==3);int slot=-1;cb_record_t r;assert(cb_storage_peek(&slot,&r)&&slot==0);puts("PASS interrupted ACK remains pending after restart");
    }else if(!strcmp(argv[1],"corrupt-context")){
        assert(cb_storage_mount(false)&&cb_pending==3);int slot=-1;cb_record_t r;assert(cb_storage_peek(&slot,&r)&&slot==1);
        assert(cb_storage_reserve()==-1);assert(!cb_storage_owners_match_locked("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));puts("PASS corrupted metadata retained without uploading or overwrite");
    }else if(!strcmp(argv[1],"cache")){
        assert(cb_storage_mount(false));cJSON *b=bundle("revision-1");
        cb_shutdown_requested=true;host_operations=0;assert(!cb_bundle_install(b)&&host_operations==0);cb_shutdown_requested=false;puts("PASS shutdown excludes new page cache writes");
        cb_selected=CB_BUILTIN_INSPIRATION;assert(cb_bundle_install(b)&&cb_cache_legacy_tabs_locked());cJSON_Delete(b);
        assert(cb_bundle.count==3&&cb_selected==1);puts("PASS first synchronized bundle preserves displayed offline page category");cb_selected=2;strcpy(cb_notice,"SAVED ON DEVICE");
        b=bundle("revision-2");assert(cb_bundle_install(b)&&cb_selected==2&&!cb_notice[0]);cJSON_Delete(b);
        uint8_t *frame=malloc(CB_FRAME_BYTES);assert(cb_frame_read(2,frame));for(int i=0;i<CB_FRAME_BYTES;i++)assert(frame[i]==0xff);free(frame);
        b=bundle("bad");cJSON *pages=cJSON_GetObjectItemCaseSensitive(b,"pages");cJSON_ReplaceItemInObject(cJSON_GetArrayItem(pages,1),"id",cJSON_CreateString("home"));
        assert(!cb_bundle_install(b));assert(!strcmp(cb_bundle.revision,"revision-2"));cJSON_Delete(b);
        b=bundle("section-layout");cJSON *manifest=cJSON_GetObjectItem(b,"manifest");
        cJSON_AddItemToObject(manifest,"sections",cJSON_Parse("[{\"id\":\"oc\",\"name\":\"OC\",\"enabled\":false},{\"id\":\"ai\",\"name\":\"AI\",\"enabled\":false},{\"id\":\"inspiration\",\"name\":\"Ideas\",\"enabled\":true},{\"id\":\"thinking\",\"name\":\"Action\",\"enabled\":false}]"));
        assert(cb_bundle_install(b)&&cb_bundle_load()&&cb_has_sections(&cb_bundle)&&!cb_cache_legacy_tabs_locked());
        assert(cb_navigate(&cb_bundle,0,"right",true)==1&&cb_navigate(&cb_bundle,1,"right",true)==1);
        cJSON_ReplaceItemInObject(cJSON_GetArrayItem(cJSON_GetObjectItem(manifest,"sections"),0),"enabled",cJSON_CreateTrue());
        assert(!cb_bundle_install(b));cJSON_Delete(b);
        puts("PASS v6 effective sections survive cache reload and reject missing enabled list");
        strcpy(cb_notice,"OUTBOX FULL");
        char revision[129];memset(revision,'r',128);revision[128]=0;b=bundle(revision);assert(cb_bundle_install(b)&&!strcmp(cb_notice,"OUTBOX FULL"));cJSON_Delete(b);
        puts("PASS cached frames, revision-zero CTF2, stable selection, duplicate rejection and 128-byte revision");
    }else if(!strcmp(argv[1],"cache-cooperative")){
        assert(cb_storage_mount(false)&&cb_bundle_load());
        uint8_t *wire=malloc(CB_FRAME_WIRE_BYTES),*actual=malloc(CB_FRAME_BYTES);unsigned char *encoded=malloc(69709);assert(wire&&actual&&encoded);
        for(size_t i=0;i<CB_FRAME_WIRE_BYTES;i++)wire[i]=(uint8_t)(i*73u+(i>>8));
        memcpy(wire,"CTF2\0\0\0\0",8);size_t length=0;
        assert(!mbedtls_base64_encode(encoded,69709,&length,wire,CB_FRAME_WIRE_BYTES)&&length==69708);
        cJSON *b=bundle("cooperative-good"),*pages=cJSON_GetObjectItemCaseSensitive(b,"pages"),*page=cJSON_GetArrayItem(pages,0);
        cJSON_ReplaceItemInObject(page,"frame",cJSON_CreateString((char *)encoded));
        host_delay_calls=host_decode_calls=0;host_decode_max_bytes=0;
        assert(cb_bundle_install(b)&&host_decode_max_bytes<=4096&&host_decode_calls>3&&host_delay_calls>=host_decode_calls);
        assert(cb_frame_read(0,actual)&&!memcmp(actual,wire+8,CB_FRAME_BYTES));cJSON_Delete(b);
        puts("PASS sliced decode preserves every image byte and yields to idle between bounded slices");
        for(unsigned bad=0;bad<3;bad++){
            b=bundle("cooperative-bad");pages=cJSON_GetObjectItemCaseSensitive(b,"pages");page=cJSON_GetArrayItem(pages,0);
            char *data=cJSON_GetObjectItemCaseSensitive(page,"frame")->valuestring;
            if(bad==0)data[4095]='=';else if(bad==1)data[4096]='?';else data[69707]='A';
            assert(!cb_bundle_install(b)&&!strcmp(cb_bundle.revision,"cooperative-good"));cJSON_Delete(b);
            assert(cb_frame_read(0,actual)&&!memcmp(actual,wire+8,CB_FRAME_BYTES));
        }
        puts("PASS malformed padding, slice-boundary characters and oversized final decode preserve prior cache");
        for(unsigned shutdown=0;shutdown<2;shutdown++){
            b=bundle("cooperative-cancelled");host_decode_calls=0;host_cancel_decode_after=1;host_cancel_shutdown=shutdown!=0;
            assert(!cb_bundle_install(b)&&host_decode_calls==1&&!strcmp(cb_bundle.revision,"cooperative-good"));cJSON_Delete(b);
            host_cancel_decode_after=0;cb_record_active=false;cb_shutdown_requested=false;
            assert(cb_bundle_load()&&!strcmp(cb_bundle.revision,"cooperative-good"));
            assert(cb_frame_read(0,actual)&&!memcmp(actual,wire+8,CB_FRAME_BYTES));
        }
        puts("PASS REC and shutdown cancel decoding promptly without committing partial replacement");
        b=bundle("network-cancelled");page=cJSON_GetArrayItem(cJSON_GetObjectItem(b,"pages"),0);
        cJSON_DeleteItemFromObjectCaseSensitive(page,"frame");char missing[65];memset(missing,'b',64);missing[64]=0;cJSON_AddStringToObject(page,"sha256",missing);
        assert(!cb_bundle_install(b)&&cb_record_active&&!strcmp(cb_bundle.revision,"cooperative-good"));
        cb_record_active=false;cJSON_Delete(b);assert(cb_bundle_load());
        puts("PASS network frame fetch releases filesystem; REC can preempt download; old cache remains readable");
        free(wire);free(actual);free(encoded);
    }else if(!strcmp(argv[1],"cache-delta")){
        assert(cb_storage_mount(false)&&cb_bundle_load());
        uint8_t *wire=malloc(CB_FRAME_WIRE_BYTES),*actual=malloc(CB_FRAME_BYTES);
        unsigned char *encoded=malloc(69709);assert(wire&&actual&&encoded);
        unsigned worst_erases=0;
        for(unsigned generation=0;generation<10;generation++){
            memset(wire,255,CB_FRAME_WIRE_BYTES);memcpy(wire,"CTF2\0\0\0\0",8);
            /* Different edits in alternate banks must compare destination bytes,
               not trust the currently active bank's hash or an older manifest. */
            memset(wire+8+generation*3000,(int)generation,120);
            size_t length=0;assert(!mbedtls_base64_encode(encoded,69709,&length,wire,CB_FRAME_WIRE_BYTES));
            char revision[40];snprintf(revision,sizeof(revision),"delta-generation-%u",generation);
            cJSON *b=bundle(revision),*pages=cJSON_GetObjectItem(b,"pages");
            cJSON_ReplaceItemInObject(cJSON_GetArrayItem(pages,1),"frame",cJSON_CreateString((char *)encoded));
            host_erase_calls=0;assert(cb_bundle_install(b)&&cb_bundle_load());
            if(host_erase_calls>worst_erases)worst_erases=host_erase_calls;
            assert(!strcmp(cb_bundle.revision,revision));
            assert(cb_frame_read(1,actual)&&!memcmp(actual,wire+8,CB_FRAME_BYTES));
            for(unsigned page=0;page<3;page+=2){assert(cb_frame_read((int)page,actual));for(unsigned i=0;i<CB_FRAME_BYTES;i++)assert(actual[i]==255);}
            cJSON_Delete(b);
        }
        assert(worst_erases<12&&cb_pending==2);
        printf("PASS 10 alternating cache generations preserve exact frame hashes and pending audio; worst %u changed-sector erases\n",worst_erases);
        free(wire);free(actual);free(encoded);
    }else if(!strcmp(argv[1],"cache-theme")){
        assert(cb_storage_mount(false)&&cb_bundle_load());
        cJSON *b=bundle("theme-valid"),*pages=cJSON_GetObjectItem(b,"pages"),*cover=cJSON_Duplicate(cJSON_GetArrayItem(pages,0),true);
        cJSON_ReplaceItemInObject(cover,"id",cJSON_CreateString("cover"));cJSON_ReplaceItemInObject(cJSON_GetObjectItem(cover,"context"),"frameId",cJSON_CreateString("cover"));
        cJSON *a=cJSON_AddObjectToObject(cover,"appearance");cJSON_AddNumberToObject(a,"version",1);cJSON_AddStringToObject(a,"role","standby");cJSON_AddStringToObject(a,"layout","clock");cJSON_AddBoolToObject(a,"showBatteryPercent",true);cJSON_AddItemToArray(pages,cover);
        assert(cb_bundle_install(b)&&cb_bundle_load()&&cb_bundle.count==4&&cb_bundle.pages[3].appearance==13);
        assert(cb_navigate(&cb_bundle,0,"right",false)==0);
        cJSON_ReplaceItemInObject(cJSON_GetObjectItem(b,"manifest"),"homeFrameId",cJSON_CreateString("cover"));
        assert(!cb_bundle_install(b)&&cb_bundle_load()&&!strcmp(cb_bundle.home_id,"home"));
        cJSON_ReplaceItemInObject(cJSON_GetObjectItem(b,"manifest"),"homeFrameId",cJSON_CreateString("home"));
        cJSON_ReplaceItemInObject(a,"version",cJSON_CreateNumber(2));assert(!cb_bundle_install(b)&&cb_bundle_load());cJSON_Delete(b);
        b=bundle("legacy-after-theme");assert(cb_bundle_install(b)&&cb_bundle_load()&&!cb_bundle.pages[0].appearance&&cb_bundle.count==3);cJSON_Delete(b);
        assert(cb_pending==2);puts("PASS old cache and recordings survive theme install/reload/rejection/legacy replacement without changing disk layout");
    }else if(!strcmp(argv[1],"task-cache")){
        assert(cb_storage_mount(false));
        cJSON *b=bundle("task-cache");cJSON *pages=cJSON_GetObjectItem(b,"pages");
        for(int i=1;i<3;i++){
            cJSON *page=cJSON_GetArrayItem(pages,i),*focus=cJSON_AddObjectToObject(page,"taskFocus");
            cJSON_AddStringToObject(focus,"taskId","task-one");cJSON_AddNumberToObject(focus,"version",3);cJSON_AddStringToObject(focus,"status",i==1?"running":"break_paused");
            cb_context_t context={0};strcpy(context.kind,"inspiration");strcpy(context.frame_id,i==1?"list-a":"detail-a");strcpy(context.revision,"task-cache");
            cJSON_ReplaceItemInObject(page,"context",cb_context_json(&context));
        }
        assert(cb_bundle_install(b));assert(cb_bundle.pages[1].appearance==(CB_TASK|CB_TASK_RUNNING));assert(cb_bundle.pages[2].appearance==(CB_TASK|CB_TASK_BREAK));
        assert(cb_bundle_load()&&cb_bundle.pages[2].appearance==(CB_TASK|CB_TASK_BREAK));
        cJSON *focus=cJSON_GetObjectItem(cJSON_GetArrayItem(pages,2),"taskFocus");cJSON_ReplaceItemInObject(focus,"status",cJSON_CreateString("unknown"));
        assert(!cb_bundle_install(b));cJSON_ReplaceItemInObject(focus,"status",cJSON_CreateString("paused"));
        cJSON *context=cJSON_GetObjectItem(cJSON_GetArrayItem(pages,2),"context");cJSON_ReplaceItemInObject(context,"kind",cJSON_CreateString("reply"));cJSON_AddStringToObject(context,"threadId","thread-a");
        assert(!cb_bundle_install(b));cJSON_Delete(b);
        puts("PASS task cache: ABI unchanged, task flags survive reboot, unknown status/reply context rejected");
    }else if(!strcmp(argv[1],"cache-cut")){
        assert(argc==3&&cb_storage_mount(false)&&cb_bundle_load());
        cJSON *baseline=bundle("cut-baseline");host_operations=0;assert(cb_bundle_install(baseline));unsigned total=host_operations;cJSON_Delete(baseline);
        cJSON *b=bundle("uncommitted");unsigned percent=(unsigned)atoi(argv[2]);assert(percent>=1&&percent<=100);
        host_operations=0;host_fail_after=(int)((total*percent+99)/100);assert(!cb_bundle_install(b));cJSON_Delete(b);
        puts("PASS interrupted replacement cache cannot commit");
    }else if(!strcmp(argv[1],"cache-recover")){
        assert(cb_storage_mount(false)&&cb_bundle_load());assert(strcmp(cb_bundle.revision,"uncommitted"));
        uint8_t *frame=malloc(CB_FRAME_BYTES);assert(cb_frame_read(0,frame));free(frame);
        puts("PASS previous cache generation survives interrupted replacement");
    }else if(!strcmp(argv[1],"reuse-short")||!strcmp(argv[1],"reuse-short-cut")){
        bool cut=!strcmp(argv[1],"reuse-short-cut");assert(cb_storage_mount(false)&&cb_pending==2);
        char before[65],after[65];unchanged_other_data(before);
        cb_record_t r=short_record(pcm);int slot=cb_storage_reserve();assert(slot==0);
        host_operations=0;host_erase_calls=0;if(cut){assert(argc==3);host_fail_after=atoi(argv[2]);}
        bool ok=cb_storage_commit(slot,&r,pcm);assert(ok==!cut);
        assert(host_erase_calls==1&&host_erase_offset==TEST_SLOT_BASE&&host_erase_bytes==0x11000);
        unchanged_other_data(after);assert(!strcmp(before,after));preserved_pending_and_cache(pcm);
        if(!cut){
            int found=-1;cb_record_t actual;assert(cb_pending==3&&cb_storage_peek(&found,&actual)&&found==0);
            assert_short_contents(&actual,pcm);
            /* A second commit to an occupied/unreserved slot must not erase or
               corrupt bookkeeping for the already durable short recording. */
            unsigned calls=host_erase_calls;assert(!cb_storage_commit(0,&r,pcm));
            assert(host_erase_calls==calls&&cb_pending==3);
            unsigned seen=0;for(unsigned n=0;n<3;n++){assert(cb_storage_peek(&found,&actual));seen|=1u<<found;}assert(seen==7);
            assert(cb_storage_peek(&found,&actual));while(found!=0)assert(cb_storage_peek(&found,&actual));
            assert_short_contents(&actual,pcm);
            puts("PASS short recording reuses ACKed long slot with bounded erase and no old-tail exposure");
            puts("PASS occupied slot commit refuses without erase or pending-state corruption");
        }else puts("PASS interrupted short reuse never erases another pending recording or either cache");
    }else if(!strcmp(argv[1],"recover-short")){
        assert(cb_storage_mount(false)&&cb_pending==3);int slot=-1;cb_record_t r;
        assert(cb_storage_peek(&slot,&r)&&slot==0);assert_short_contents(&r,pcm);preserved_pending_and_cache(pcm);
        puts("PASS reboot preserves exact short length hash and read bounds after long-slot reuse");
    }else if(!strcmp(argv[1],"recover-short-cut")){
        assert(argc==3&&cb_storage_mount(false));int cut=atoi(argv[2]);
        assert(cb_pending==(cut>=65?3:2));int slot=-1;cb_record_t r;
        assert(cb_storage_peek(&slot,&r)&&slot==1&&!strcmp(r.id,"record-1"));
        assert(!cb_storage_read(0,0,pcm,1));preserved_pending_and_cache(pcm);
        puts("PASS interrupted short reuse reboot never revives ACKed old audio or exposes incomplete new audio");
    }else if(!strcmp(argv[1],"reuse-long")){
        assert(cb_storage_mount(false)&&cb_pending==3);int slot=-1;cb_record_t previous;
        assert(cb_storage_peek(&slot,&previous)&&slot==0);cJSON *j=receipt(&previous);
        assert(cb_storage_ack(slot,&previous,j));cJSON_Delete(j);assert(cb_storage_reserve()==0);
        char before[65],after[65];unchanged_other_data(before);cb_record_t r=make_record(4,pcm);
        host_erase_calls=0;assert(cb_storage_commit(0,&r,pcm));
        assert(host_erase_calls==1&&host_erase_offset==TEST_SLOT_BASE&&host_erase_bytes==0x1d6000);
        unchanged_other_data(after);assert(!strcmp(before,after));preserved_pending_and_cache(pcm);
        puts("PASS later full-length reuse erases its entire aligned payload without touching other slots or cache");
    }else if(!strcmp(argv[1],"recover-long")){
        assert(cb_storage_mount(false)&&cb_pending==3);int slot=-1;cb_record_t r;
        assert(cb_storage_peek(&slot,&r)&&slot==0&&!strcmp(r.id,"record-4")&&r.bytes==CB_PCM_BYTES);
        assert(cb_storage_read(0,0,pcm,CB_PCM_BYTES));for(int i=0;i<CB_PCM_BYTES;i++)assert(pcm[i]==4);
        preserved_pending_and_cache(pcm);puts("PASS short-to-full-length reuse recovers with valid full PCM after reboot");
    }else if(!strcmp(argv[1],"handover-snapshot")){
        assert(cb_storage_mount(false)&&cb_pending==3);cb_transfer_grant_t g={0};
        unsigned writes=host_operations;assert(cb_storage_transfer_snapshot_locked(&g)&&g.count==3);
        assert(host_operations==(int)writes&&cb_pending==3);int slot=-1;cb_record_t r;
        assert(cb_storage_peek(&slot,&r)&&!strcmp(g.entries[0].id,r.id)&&!strcmp(g.entries[0].hash,r.hash)&&g.entries[0].bytes==r.bytes);
        puts("PASS handover: snapshot retains all audio and does not write flash");
    }else if(!strcmp(argv[1],"handover-discard")){
        assert(cb_storage_mount(false)&&cb_pending==3);unsigned erases=host_erase_calls;
        assert(cb_storage_discard_pending_locked()&&cb_pending==0&&host_erase_calls==erases);
        assert(cb_storage_mount(false)&&cb_pending==0&&cb_storage_reserve()==0);
        puts("PASS handover: explicit discard persists across reboot and frees slots without erase");
    }else if(!strcmp(argv[1],"handover-discard-cut")){
        assert(cb_storage_mount(false)&&cb_pending==3);host_fail_after=host_operations+2;
        assert(!cb_storage_discard_pending_locked());host_fail_after=-1;
        assert(cb_storage_mount(false)&&cb_pending>=1);int slot=-1;cb_record_t r;
        assert(cb_storage_peek(&slot,&r)&&cb_storage_read(slot,0,pcm,r.bytes));
        puts("PASS handover: interrupted discard leaves remaining audio readable after reboot");
    }else if(!strcmp(argv[1],"nonblank")){
        assert(!cb_storage_mount(true));assert(strstr(cb_last_error,"not entirely blank"));puts("PASS initialization never erases nonblank data");
    }else assert(0);
    free(pcm);return 0;
}
bool cb_card_peek_slot_locked(int slot,cb_record_t *r){(void)slot;(void)r;return false;}
bool cb_network_frame(const char *hash,uint8_t *out){(void)hash;(void)out;extern bool host_fs_locked;assert(!host_fs_locked);cb_record_active=true;return false;}
