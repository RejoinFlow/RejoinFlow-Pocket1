#pragma once
#include "app.h"

#ifdef CB_BOARD_V3_NON_TOUCH
#include <home_refresh.generated.h>
#include "zhihu_explore.h"
typedef enum {
    CB_HOME_SLOT_NONE,
    CB_HOME_SLOT_SPARKS,
    CB_HOME_SLOT_READING,
    CB_HOME_SLOT_NEXT,
    CB_HOME_SLOT_EXPLORE,
    CB_HOME_SLOT_FOCUS,
    CB_HOME_SLOT_COUNT,
} cb_home_slot_t;

typedef struct {
    cb_home_slot_t slot;
    cb_page_kind_t next_page;
    char spark_id[CB_ID];
    char book_id[CB_ID], book_version[CB_REVISION];
    char zhihu_id[CB_ID], zhihu_revision[CB_REVISION];
    char next_id[CB_ID], next_revision[CB_REVISION];
    char explore_pin[CB_ZHIHU_ID];
} cb_home_choice_t;

/* A choice without a slot consumes a press while focus is still painting. */
bool cb_display_home_move_locked(int direction);
bool cb_display_home_choice_locked(cb_home_choice_t *choice);
void cb_display_home_reset_locked(void);
bool cb_display_home_shake_ready_locked(void);
bool cb_display_home_shuffle_locked(void);
void cb_display_home_zhihu_status_locked(cJSON *);
void cb_network_home_status_wake(void);

enum { CB_HOME_NEXT_TITLE_ROWS=27, CB_HOME_NEXT_PREVIEW_ROWS=2*CB_HOME_NEXT_TITLE_ROWS, CB_HOME_NEXT_PREVIEW_STRIDE=56 };

/* A list bitmap includes the title and opening of exactly one focused row. */
static inline bool cb_home_next_ink(const uint8_t *scratch,uint8_t *preview){
    /* A cached page contains up to four rows. Its solid side mark identifies
       which row belongs to this exact list frame. */
    enum { FIRST_ROW=168, ROW_STEP=146, TITLE_OFFSET=33, FRAME_STRIDE=66, TITLE_LEFT_BYTES=5 };
    unsigned title_top=0;
    for(unsigned row=0;row<4;row++){
        const unsigned top=FIRST_ROW+row*ROW_STEP;
        if(!(scratch[(top+8)*FRAME_STRIDE+4]&0xe0u)&&
           !(scratch[(top+90)*FRAME_STRIDE+4]&0xe0u)){
            if(title_top)return false;
            title_top=top+TITLE_OFFSET;
        }
    }
    if(!title_top)return false;
    bool has_ink=false;
    for(unsigned line=0;line<CB_HOME_NEXT_PREVIEW_ROWS;line++){
        const uint8_t *source=scratch+(title_top+line)*FRAME_STRIDE+TITLE_LEFT_BYTES;
        memcpy(preview+line*CB_HOME_NEXT_PREVIEW_STRIDE,source,CB_HOME_NEXT_PREVIEW_STRIDE);
        if(line<CB_HOME_NEXT_TITLE_ROWS&&!has_ink)
            for(unsigned byte=0;byte<CB_HOME_NEXT_PREVIEW_STRIDE;byte++)has_ink|=source[byte]!=0xff;
    }
    return has_ink;
}

/* Caller holds cb_fs_lock. Scratch has one full display frame. */
static inline bool cb_home_next_preview_locked(uint8_t *scratch,uint8_t *preview,cb_home_choice_t *choice,
                                              const cb_home_choice_t *previous,bool shuffle){
    struct {uint8_t row,detail;} candidates[CB_MAX_PAGES];
    unsigned count=0,start=0;
    const bool same_cache=previous&&!strcmp(previous->next_revision,cb_bundle.revision);
    choice->next_page=CB_THINKING;
    choice->next_id[0]=choice->next_revision[0]=0;
    /* Preserve the published Kanshan question's first position. */
    const cb_page_kind_t pages[]={CB_INSPIRATION,CB_THINKING,CB_AI};
    for(unsigned section=0;section<sizeof(pages)/sizeof(*pages);section++){
        for(unsigned i=0;i<cb_bundle.count;i++){
            const cb_page_t *page=&cb_bundle.pages[i];
            if(pages[section]==CB_INSPIRATION&&strncmp(page->id,"ks-",3))continue;
            if(page->page!=pages[section]||page->detail>=0||!page->thread_id[0]||
               (page->appearance&(CB_THEME_COVER|CB_TASK_COMPLETED)))continue;
            const int detail=cb_navigate(&cb_bundle,(int)i,"action",false);
            if(detail<0||detail==(int)i||(unsigned)detail>=cb_bundle.count||
               (cb_bundle.pages[detail].appearance&(CB_THEME_COVER|CB_TASK_COMPLETED)))continue;
            const cb_page_t *target=&cb_bundle.pages[detail];
            if(target->page!=page->page||target->detail<0||strcmp(target->thread_id,page->thread_id))continue;
            if(same_cache&&!strcmp(cb_bundle.pages[detail].id,previous->next_id))
                start=count+(shuffle?1:0);
            candidates[count].row=(uint8_t)i;
            candidates[count].detail=(uint8_t)detail;
            count++;
        }
    }
    for(unsigned n=0;n<count;n++){
        const unsigned i=(start+n)%count;
        if(!cb_frame_read(candidates[i].row,scratch)||!cb_home_next_ink(scratch,preview))continue;
        choice->next_page=cb_bundle.pages[candidates[i].row].page;
        strcpy(choice->next_id,cb_bundle.pages[candidates[i].detail].id);
        strcpy(choice->next_revision,cb_bundle.revision);
        return true;
    }
    return false;
}

static inline bool cb_home_zhihu_page(const cb_page_t *page){
    const size_t prefix=sizeof(CB_HOME_ZHIHU_FRAME_PREFIX)-1;
    return page->page==CB_HOME&&page->detail==-1&&!page->appearance&&
        !page->thread_id[0]&&!page->message_id[0]&&!page->context.thread_id[0]&&!page->context.reply_id[0]&&
        !strncmp(page->id,CB_HOME_ZHIHU_FRAME_PREFIX,prefix)&&page->id[prefix]>='0'&&
        page->id[prefix]<'0'+CB_HOME_ZHIHU_LIMIT&&!page->id[prefix+1];
}
#endif
