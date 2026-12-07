#pragma once
#include "app.h"
#include <string.h>

/* Owned by the network/status workers under cb_lock. Only an authenticated
 * cursor for this original can defer discovery between raw requests. */
typedef enum {CB_BOOT_RAW_NONE, CB_BOOT_RAW_ONCE, CB_BOOT_RAW_VERIFIED} cb_boot_raw_t;
typedef struct {
    char owner[65],record[CB_ID];
    unsigned link,epoch;
    uint64_t probe_due,turn_until;
    bool once,probing,urgent;
    uint64_t screen_until;
    bool screen_started,screen_denied;
    cb_boot_raw_t raw;
} cb_upload_boot_t;
enum {CB_BOOT_AUDIO_WINDOW_MS=20000,CB_BOOT_PROBE_WINDOW_MS=8000,CB_BOOT_FIRST_RAW_MS=2000};

/* A failed ordinary handshake grants the visible screen one turn. A successful
 * read grants no capability. A new handshake is always allowed after the
 * bounded turn, and interactive control need not wait for it. */
static inline void cb_boot_screen_offer(cb_upload_boot_t *b,unsigned epoch,int status,uint64_t now,bool visible){
    if(epoch!=b->epoch)return;
    b->screen_until=0;
    b->screen_started=false;
    if(status==401||status==403)b->screen_denied=true;
    if(visible&&!b->screen_denied&&(status==-1||status==408||(status>=500&&status<=599)))
        b->screen_until=now+2000;
}
static inline bool cb_boot_screen_take(cb_upload_boot_t *b,uint64_t now){
    if(!b->owner[0]||b->screen_denied||b->screen_started||now>=b->screen_until)return false;
    b->screen_started=true;
    b->screen_until=now+8500;
    return true;
}
static inline void cb_boot_screen_end(cb_upload_boot_t *b,unsigned epoch,int status){
    if(b->epoch!=epoch)return;
    if(status==401||status==403)b->screen_denied=true;
    b->screen_until=0;
}

static inline void cb_upload_boot_scope(cb_upload_boot_t *b,unsigned link,const char *owner){
    if(b->link==link&&!strcmp(b->owner,owner))return;
    unsigned epoch=b->epoch+1;
    *b=(cb_upload_boot_t){.link=link,.epoch=epoch};
    strcpy(b->owner,owner);
}
static inline bool cb_upload_boot_probe(cb_upload_boot_t *b,uint64_t now,bool urgent){
    b->urgent=urgent;
    if(!urgent&&(b->raw||(b->record[0]&&now<b->probe_due)||
                 (b->once&&!b->record[0]&&now<b->turn_until)))return false;
    b->probing=true;
    b->turn_until=now+CB_BOOT_PROBE_WINDOW_MS;
    return true;
}
static inline void cb_upload_boot_probed(cb_upload_boot_t *b,unsigned epoch,int status,uint64_t now){
    if(epoch!=b->epoch)return;
    b->probing=false;
    if(status==401||status==403||status==200){
        b->record[0]=0;
        b->once=false;
        /* A previous request still in flight must not renew a rejected scope. */
        b->raw=CB_BOOT_RAW_NONE;
        return;
    }
    b->once=status!=0;
    if(b->record[0])b->probe_due=now+CB_BOOT_AUDIO_WINDOW_MS;
    else if(b->once)b->turn_until=now+CB_BOOT_FIRST_RAW_MS;
}
static inline cb_boot_raw_t cb_upload_boot_raw(cb_upload_boot_t *b,uint64_t now,bool allow_extra){
    if(b->raw)return CB_BOOT_RAW_NONE;
    if(b->probing){
        /* Give periodic discovery an uncontended turn, then let the normal
         * raw waiter activate the transport's bounded status handoff. */
        if(!allow_extra||!b->record[0]||b->urgent||now<b->turn_until)return CB_BOOT_RAW_NONE;
    }else if(b->record[0]&&!b->urgent&&now>=b->probe_due)return CB_BOOT_RAW_NONE;
    if(b->once){b->once=false;b->raw=CB_BOOT_RAW_ONCE;}
    else if(allow_extra&&b->owner[0]&&!b->urgent&&b->record[0])b->raw=CB_BOOT_RAW_VERIFIED;
    return b->raw;
}
static inline bool cb_upload_boot_selected(cb_upload_boot_t *b,unsigned epoch,
        const char *owner,const char *id){
    if(epoch!=b->epoch||!b->raw)return false;
    if(b->record[0]&&(strcmp(b->owner,owner)||strcmp(b->record,id))){
        b->record[0]=0;
        return b->raw==CB_BOOT_RAW_ONCE;
    }
    return true;
}
static inline void cb_upload_boot_confirmed(cb_upload_boot_t *b,unsigned epoch,
        const char *owner,const char *id,uint64_t now){
    if(epoch!=b->epoch||!b->raw||!b->owner[0]||strcmp(b->owner,owner))return;
    if(!b->record[0]){strcpy(b->record,id);b->probe_due=now+CB_BOOT_AUDIO_WINDOW_MS;}
}
