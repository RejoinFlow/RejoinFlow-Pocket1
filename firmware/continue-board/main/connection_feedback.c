#include "connection_feedback.h"
#include "status_bar.h"
#include "record_ui.h"
#include <home.generated.h>
#include "bitmap_rle.h"
#include <offline.generated.h>
#include <string.h>
static bool same(cb_connection_view_t a,cb_connection_view_t b){
    return a.state==b.state&&a.pending==b.pending&&a.recording_ready==b.recording_ready&&a.toggle==b.toggle;
}
void cb_connection_observe(cb_connection_tracker_t *t,cb_connection_view_t view,uint64_t now){
    if(!t->observed||!same(t->candidate,view)){
        t->candidate=view;t->changed_at=now;t->observed=true;
    }
}
bool cb_connection_due(const cb_connection_tracker_t *t,uint64_t now){
    return t->observed&&(!t->displayed||!same(t->candidate,t->shown))&&
        now-t->changed_at>=1000&&(!t->attempted||now-t->last_attempt>=5000);
}
void cb_connection_attempt(cb_connection_tracker_t *t,uint64_t now){
    t->last_attempt=now;t->attempted=true;
}
void cb_connection_shown(cb_connection_tracker_t *t,cb_connection_view_t view){
    t->shown=view;t->displayed=true;
}
void cb_connection_frame(uint8_t *frame,cb_connection_view_t view){
    if(!frame||view.state<CB_CONNECTION_UNCONFIGURED||view.state>CB_CONNECTION_ONLINE||view.pending>4)return;
    cb_status_bar_frame(frame);cb_status_bar_connection(frame,view.state,view.pending);
}

void cb_home_frame(uint8_t *frame,cb_connection_view_t view){
    if(!frame)return;
    unsigned variant=!view.recording_ready?3:view.pending>=3?2:view.toggle?1:0;
    if(!cb_bitmap_rle(frame,CB_HOME_BYTES,cb_home_base,sizeof(cb_home_base))||!cb_bitmap_rle(frame+CB_HOME_HINT_Y*66,CB_HOME_HINT_BYTES,cb_home_pixels[variant].data,cb_home_pixels[variant].size))memset(frame,0xff,CB_FRAME_BYTES);
}

void cb_builtin_frame(uint8_t *frame,cb_page_kind_t page,cb_connection_view_t view){
    if(!frame)return;
    if(page==CB_OC)cb_bitmap_rle(frame,CB_FRAME_BYTES,cb_offline_oc,sizeof(cb_offline_oc));
    else if(page==CB_AI)cb_bitmap_rle(frame,CB_FRAME_BYTES,cb_offline_ai,sizeof(cb_offline_ai));
    else if(page==CB_INSPIRATION||page==CB_THINKING){
        unsigned variant=!view.recording_ready?3:view.pending>=3?2:view.toggle?1:0;
        cb_bitmap_rle(frame,CB_OFFLINE_BYTES,cb_offline_pixels[page-CB_INSPIRATION].data,cb_offline_pixels[page-CB_INSPIRATION].size);
        cb_bitmap_rle(frame+CB_OFFLINE_HINT_Y*66,CB_OFFLINE_HINT_BYTES,cb_offline_hints[variant].data,cb_offline_hints[variant].size);
    }else{cb_home_frame(frame,view);return;}
#ifdef CB_BOARD_V3_NON_TOUCH
    cb_record_ui_tabs(frame,page);
#endif
}
