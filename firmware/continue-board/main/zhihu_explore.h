#pragma once
#include "policy.h"

#ifdef CB_BOARD_V3_NON_TOUCH
#include "zhihu_explore_contract.generated.h"
enum { CB_ZHIHU_ID=CB_ZHIHU_QUESTION_MAX_DIGITS+1 };
typedef enum { CB_EXPLORE_LIST, CB_EXPLORE_DETAIL, CB_EXPLORE_QR } cb_explore_mode_t;
typedef struct {
    cb_explore_mode_t mode;
    unsigned row;
    char question[CB_ZHIHU_ID];
    bool pinned,pin_failed;
} cb_explore_view_t;

static inline bool cb_zhihu_question_id(const char *value){
    if(!value||!*value)return false;
    unsigned len=0;
    for(;value[len];len++)
        if(len>=CB_ZHIHU_ID-1||value[len]<'0'||value[len]>'9')return false;
    return value[0]!='0';
}

static inline const char *cb_zhihu_explore_frame_id(cb_explore_mode_t mode){
    return mode==CB_EXPLORE_QR?"zhihu-explore-qr":
        mode==CB_EXPLORE_DETAIL?"zhihu-explore-detail":"zhihu-explore-list";
}

static inline const char *cb_zhihu_annotation_id(const char *frame){
    const size_t prefix=sizeof(CB_ZHIHU_QUESTION_PREFIX)-1;
    return !strncmp(frame,CB_ZHIHU_QUESTION_PREFIX,prefix)&&cb_zhihu_question_id(frame+prefix)?frame+prefix:NULL;
}

static inline const char *cb_zhihu_explore_detail_id(const cb_page_t *page){
    if(page->page!=CB_CUSTOM1||page->detail<0)return NULL;
    const char *id=!strcmp(page->id,"zhihu-explore-detail")?page->message_id:
        !strncmp(page->thread_id,"zhx_",4)?page->thread_id+4:NULL;
    return cb_zhihu_question_id(id)?id:NULL;
}

bool cb_zhihu_explore_capture_locked(cb_context_t *);
bool cb_zhihu_explore_annotation_locked(const cb_page_t *);
bool cb_display_explore_shown_locked(void);
void cb_zhihu_explore_init(const char *owner);
cb_explore_view_t cb_zhihu_explore_view_locked(void);
const char *cb_zhihu_explore_pin_locked(void);
const char *cb_zhihu_explore_snapshot_id(unsigned row);
unsigned cb_zhihu_explore_snapshot_count(void);
int cb_zhihu_explore_cached_page_locked(const char *id,bool detail);
void cb_zhihu_explore_frame(uint8_t *frame,cb_page_t *page,const cb_explore_view_t *view);
void cb_zhihu_explore_footer(uint8_t *frame,bool pinned,bool pin_failed);
void cb_zhihu_explore_home_frame(uint8_t *frame,bool pinned,bool selected);
void cb_zhihu_explore_viewpoint(uint8_t *frame,unsigned y);
bool cb_zhihu_explore_note_title(uint8_t *frame,unsigned y,const char *id);
#endif
