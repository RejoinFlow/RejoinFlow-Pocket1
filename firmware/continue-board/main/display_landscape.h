#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "display_orientation.h"
#include "policy.h"
#include "spark_list_layout.h"

enum {
    CB_LANDSCAPE_WIDTH = 792,
    CB_LANDSCAPE_HEIGHT = 528,
    CB_LANDSCAPE_PORTRAIT_STRIDE = 66,
    CB_LANDSCAPE_COMPACT_SHIFT = 66,
    CB_LANDSCAPE_RAIL_RIGHT = 145,
    CB_LANDSCAPE_CONTENT_LEFT = 176,
    CB_LANDSCAPE_FOOTER_TOP = 484,
    CB_CLOUD_LIST_FIRST_ROW = 168,
    CB_CLOUD_LIST_META_ROWS = 31,
    CB_CLOUD_LIST_CONTENT_ROWS = 99,
};

typedef enum {
    CB_LANDSCAPE_LIST, CB_LANDSCAPE_SPARKS, CB_LANDSCAPE_SHELF
} cb_landscape_workspace_t;

static inline bool cb_landscape_portrait_ink(const uint8_t *source,unsigned x,unsigned y){
    return !(source[y*CB_LANDSCAPE_PORTRAIT_STRIDE+x/8]&(0x80u>>(x%8)));
}

/* Logical coordinates stay upright with the device turned either way.
 * The panel and its canonical buffers still have portrait dimensions. */
static inline void cb_landscape_dot(uint8_t *out,cb_orientation_t orientation,unsigned x,unsigned y){
    const unsigned px=orientation==CB_ORIENTATION_LEFT?CB_LANDSCAPE_HEIGHT-1-y:y;
    const unsigned py=orientation==CB_ORIENTATION_LEFT?x:CB_LANDSCAPE_WIDTH-1-x;
    out[py*CB_LANDSCAPE_PORTRAIT_STRIDE+px/8]&=(uint8_t)~(0x80u>>(px%8));
}

static inline void cb_landscape_rect(uint8_t *out,cb_orientation_t orientation,
                                     unsigned x,unsigned y,unsigned w,unsigned h){
    for(unsigned row=y;row<y+h;row++)for(unsigned col=x;col<x+w;col++)
        cb_landscape_dot(out,orientation,col,row);
}

static inline void cb_landscape_copy(uint8_t *out,const uint8_t *source,cb_orientation_t orientation,
                                     unsigned sx,unsigned sy,unsigned w,unsigned h,unsigned dx,unsigned dy){
    for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++)
        if(cb_landscape_portrait_ink(source,sx+x,sy+y))
            cb_landscape_dot(out,orientation,dx+x,dy+y);
}

static inline void cb_landscape_fit(uint8_t *out,const uint8_t *source,cb_orientation_t orientation,
                                    unsigned sx,unsigned sy,unsigned w,unsigned h,
                                    unsigned dx,unsigned dy,unsigned dw,unsigned dh){
    if(!w||!h||!dw||!dh)return;
    unsigned fitted_w=w,fitted_h=h;
    if(w*dh>h*dw){
        if(w>dw){fitted_w=dw;fitted_h=h*dw/w;}
    }else if(h>dh){
        fitted_h=dh;fitted_w=w*dh/h;
    }
    if(!fitted_w||!fitted_h)return;
    dx+=(dw-fitted_w)/2;dy+=(dh-fitted_h)/2;
    if(fitted_w==w&&fitted_h==h){
        cb_landscape_copy(out,source,orientation,sx,sy,w,h,dx,dy);
        return;
    }
    for(unsigned y=0;y<fitted_h;y++){
        const unsigned top=sy+y*h/fitted_h,bottom=sy+((y+1)*h-1)/fitted_h;
        for(unsigned x=0;x<fitted_w;x++){
            const unsigned left=sx+x*w/fitted_w,right=sx+((x+1)*w-1)/fitted_w;
            if(cb_landscape_portrait_ink(source,left,top)||cb_landscape_portrait_ink(source,right,top)||
               cb_landscape_portrait_ink(source,left,bottom)||cb_landscape_portrait_ink(source,right,bottom))
                cb_landscape_dot(out,orientation,dx+x,dy+y);
        }
    }
}

static inline void cb_landscape_footer(uint8_t *out,const uint8_t *compact,cb_orientation_t orientation){
    cb_landscape_rect(out,orientation,24,CB_LANDSCAPE_FOOTER_TOP,744,1);
    cb_landscape_copy(out,compact,orientation,40,752,176,28,24,493);
    cb_landscape_copy(out,compact,orientation,216,752,96,28,348,493);
    cb_landscape_copy(out,compact,orientation,328,752,160,28,608,493);
}

static inline bool cb_landscape_column_ink(const uint8_t *source,unsigned x,unsigned y,unsigned h){
    for(unsigned row=y;row<y+h;row++)if(cb_landscape_portrait_ink(source,x,row))return true;
    return false;
}

/* Move raster labels and metadata at their native glyph size. When a
 * line exceeds the column, wrap at a blank glyph column where available. */
static inline void cb_landscape_wrap(uint8_t *out,const uint8_t *source,cb_orientation_t orientation,
                                     unsigned left,unsigned right,unsigned top,unsigned h,
                                     unsigned x,unsigned y,unsigned width,unsigned max_lines){
    for(unsigned line=0;line<max_lines&&left<right;line++){
        while(left<right&&!cb_landscape_column_ink(source,left,top,h))left++;
        if(left==right)break;
        unsigned end=left+width;
        if(end<right){
            unsigned closest=0,gap=0;
            for(unsigned cut=end;cut>left+width/2;cut--){
                if(cb_landscape_column_ink(source,cut,top,h)){gap=0;continue;}
                if(!closest)closest=cut;
                if(++gap==4){closest=cut;break;}
            }
            if(closest)end=closest;
        }else end=right;
        cb_landscape_copy(out,source,orientation,left,top,end-left,h,x,y+line*(h+3));
        left=end;
    }
}

static inline void cb_landscape_rail(uint8_t *out,const uint8_t *source,cb_orientation_t orientation,
                                     uint32_t layout){
    const unsigned glyph_top=104-CB_LANDSCAPE_COMPACT_SHIFT,marker_y=138-CB_LANDSCAPE_COMPACT_SHIFT;
    unsigned tabs=5;
    if((layout&0xffff0000u)==CB_SECTIONS_CACHE){
        tabs=1;
        while(tabs<5&&((layout>>(4*(tabs-1)))&15u))tabs++;
    }
    cb_landscape_rect(out,orientation,CB_LANDSCAPE_RAIL_RIGHT,16,1,452);
    for(unsigned i=0;i<tabs;i++){
        const unsigned x0=40+448*i/tabs,x1=40+448*(i+1)/tabs;
        const unsigned center=40+(448*(2*i+1)+tabs)/(2*tabs);
        const unsigned y=33+i*88;
        if(cb_landscape_portrait_ink(source,center,marker_y))
            cb_landscape_rect(out,orientation,19,y-7,3,42);
        cb_landscape_wrap(out,source,orientation,x0,x1,glyph_top,28,33,y,103,2);
    }
}

static inline bool cb_landscape_rule(const uint8_t *source,unsigned x,unsigned y){
    /* Cloud, local Sparks, and bookshelf producers put a full-width one-pixel
     * separator after each populated slot. Empty or old frames lack these. */
    for(unsigned i=0;i<5;i++)if(!cb_landscape_portrait_ink(source,x+80*i,y))return false;
    return true;
}

static inline void cb_cloud_list_reverse(uint8_t *frame,unsigned first,unsigned end){
    enum { FIRST_BYTE=5,TEXT_BYTES=56 };
    uint8_t row[TEXT_BYTES];
    while(first+1<end){
        end--;
        uint8_t *a=frame+first*CB_LANDSCAPE_PORTRAIT_STRIDE+FIRST_BYTE;
        uint8_t *b=frame+end*CB_LANDSCAPE_PORTRAIT_STRIDE+FIRST_BYTE;
        memcpy(row,a,TEXT_BYTES);
        memcpy(a,b,TEXT_BYTES);
        memcpy(b,row,TEXT_BYTES);
        first++;
    }
}

/* Older and new CTF2 lists send the metadata band first for compatibility.
 * Rotate only the text columns, keeping selection marks and all separators. */
static inline void cb_cloud_list_title_first(uint8_t *frame,unsigned first){
    for(unsigned i=0;i<4;i++){
        const unsigned start=first+i*146, split=start+CB_CLOUD_LIST_META_ROWS;
        const unsigned rule=split+CB_CLOUD_LIST_CONTENT_ROWS;
        if(!cb_landscape_rule(frame,48,rule))break;
        cb_cloud_list_reverse(frame,start,split);
        cb_cloud_list_reverse(frame,split,rule);
        cb_cloud_list_reverse(frame,start,rule);
    }
}
static inline void cb_landscape_sequence_badge(uint8_t *out,const uint8_t *source,cb_orientation_t orientation,
                                               unsigned sx,unsigned sy,unsigned ink_width,unsigned dy){
    const unsigned right=768,width=ink_width+14,x=right-width;
    cb_landscape_rect(out,orientation,x,dy+3,width,1);
    cb_landscape_rect(out,orientation,x,dy+34,width,1);
    cb_landscape_rect(out,orientation,x,dy+3,1,32);
    cb_landscape_rect(out,orientation,right-1,dy+3,1,32);
    cb_landscape_copy(out,source,orientation,sx,sy,ink_width,29,x+7,dy+5);
}

static inline void cb_landscape_cloud_metadata(uint8_t *out,const uint8_t *source,cb_orientation_t orientation,
                                                unsigned sy,unsigned dy){
    enum { LEFT=40, RIGHT=488, FIRST_WORD_LIMIT=112, WORD_SPACE=10 };
    unsigned first=LEFT;
    while(first<FIRST_WORD_LIMIT&&!cb_landscape_column_ink(source,first,sy,29))first++;
    unsigned blank=0,rest=LEFT;
    /* The renderer puts two spaces after the ordinal. A single blank glyph
     * column is also present between the digits and must remain in the badge. */
    for(unsigned x=first;x<FIRST_WORD_LIMIT;x++){
        if(cb_landscape_column_ink(source,x,sy,29)){blank=0;continue;}
        if(++blank==WORD_SPACE){
            rest=x+1;
            cb_landscape_sequence_badge(out,source,orientation,first,sy,rest-WORD_SPACE-first,dy);
            break;
        }
    }
    cb_landscape_wrap(out,source,orientation,rest,RIGHT,sy,29,632,dy+47,144,2);
}

static inline void cb_landscape_sparks_metadata(uint8_t *out,const uint8_t *source,cb_orientation_t orientation,
                                                 unsigned sy,unsigned dy){
    /* Native portrait Sparks puts each field in a reserved monospace slot.
     * Missing local time stays blank and never consumes the duration slot. */
    unsigned first=376,last=488;
    while(first<last&&!cb_landscape_column_ink(source,first,sy,29))first++;
    while(last>first&&!cb_landscape_column_ink(source,last-1,sy,29))last--;
    if(first<last)cb_landscape_sequence_badge(out,source,orientation,first,sy,last-first,dy);
    cb_landscape_fit(out,source,orientation,40,sy,176,26,632,dy+54,144,24);
    for(unsigned x=0;x<8;x++)
        cb_landscape_rect(out,orientation,632+x,dy+88+x/2,1,12-x);
    cb_landscape_copy(out,source,orientation,232,sy,128,26,648,dy+82);
}

static inline void cb_landscape_list_cards(uint8_t *out,const uint8_t *source,cb_orientation_t orientation,
                                           bool sparks){
    enum { FIRST=CB_SPARK_LIST_FIRST_ROW-CB_LANDSCAPE_COMPACT_SHIFT, STEP=CB_SPARK_LIST_ROW_HEIGHT };
    if(!cb_landscape_rule(source,48,FIRST+130)){
        /* Empty destinations contain a heading and help copy instead of rows. */
        cb_landscape_copy(out,source,orientation,32,156-CB_LANDSCAPE_COMPACT_SHIFT,464,461,
                          CB_LANDSCAPE_CONTENT_LEFT,14);
        return;
    }
    for(unsigned i=0;i<4;i++){
        const unsigned sy=FIRST+i*STEP,dy=10+i*114;
        if(!cb_landscape_rule(source,48,sy+130))break;
        if(cb_landscape_portrait_ink(source,32,sy+16))
            cb_landscape_rect(out,orientation,160,dy+4,3,101);
        if(sparks){
            cb_landscape_copy(out,source,orientation,40,sy,448,CB_SPARK_LIST_METADATA_Y,
                              CB_LANDSCAPE_CONTENT_LEFT,dy+5);
            cb_landscape_sparks_metadata(out,source,orientation,sy+CB_SPARK_LIST_METADATA_Y,dy);
        }else{
            cb_landscape_copy(out,source,orientation,40,sy,448,CB_CLOUD_LIST_CONTENT_ROWS,
                              CB_LANDSCAPE_CONTENT_LEFT,dy+5);
            cb_landscape_cloud_metadata(out,source,orientation,sy+CB_CLOUD_LIST_CONTENT_ROWS,dy);
        }
        cb_landscape_rect(out,orientation,CB_LANDSCAPE_CONTENT_LEFT,dy+109,592,1);
    }
    const unsigned count_y=741-CB_LANDSCAPE_COMPACT_SHIFT;
    if(sparks){
        cb_landscape_copy(out,source,orientation,40,count_y,124,28,214,493);
        cb_landscape_copy(out,source,orientation,400,count_y,88,28,508,493);
    }else{
        cb_landscape_wrap(out,source,orientation,296,496,count_y,28,470,493,126,1);
    }
}

static inline void cb_landscape_shelf_cards(uint8_t *out,const uint8_t *source,cb_orientation_t orientation){
    enum { FIRST=220-CB_LANDSCAPE_COMPACT_SHIFT, STEP=96 };
    cb_landscape_copy(out,source,orientation,32,156-CB_LANDSCAPE_COMPACT_SHIFT,464,63,
                      CB_LANDSCAPE_CONTENT_LEFT,6);
    for(unsigned i=0;i<4;i++){
        const unsigned sy=FIRST+i*STEP,dy=66+i*88;
        if(cb_landscape_portrait_ink(source,16,sy+16))
            cb_landscape_rect(out,orientation,160,dy+2,3,81);
        cb_landscape_copy(out,source,orientation,32,sy,464,87,CB_LANDSCAPE_CONTENT_LEFT,dy);
        if(cb_landscape_rule(source,40,sy+87))
            cb_landscape_rect(out,orientation,CB_LANDSCAPE_CONTENT_LEFT,dy+86,592,1);
    }
    cb_landscape_copy(out,source,orientation,32,604-CB_LANDSCAPE_COMPACT_SHIFT,464,58,
                      CB_LANDSCAPE_CONTENT_LEFT,424);
    cb_landscape_wrap(out,source,orientation,288,496,668-CB_LANDSCAPE_COMPACT_SHIFT,28,463,493,135,1);
}

static inline void cb_landscape_workspace(uint8_t *out,const uint8_t *compact,cb_orientation_t orientation,
                                          cb_landscape_workspace_t kind,uint32_t layout){
    memset(out,0xff,CB_LANDSCAPE_PORTRAIT_STRIDE*CB_LANDSCAPE_WIDTH);
    cb_landscape_rail(out,compact,orientation,layout);
    if(kind==CB_LANDSCAPE_SHELF)cb_landscape_shelf_cards(out,compact,orientation);
    else cb_landscape_list_cards(out,compact,orientation,kind==CB_LANDSCAPE_SPARKS);
    cb_landscape_footer(out,compact,orientation);
}
