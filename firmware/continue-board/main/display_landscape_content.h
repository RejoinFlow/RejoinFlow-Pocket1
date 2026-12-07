#pragma once
#include "display_landscape.h"
#include "record_ui.h"

typedef struct { unsigned left,top,right,bottom; } cb_landscape_bounds_t;
enum { LANDSCAPE_READER_TOP=20,LANDSCAPE_READER_FOOTER=444 };

/* The canonical bitmap reserves the first two bytes for margin and note marks.
 * Identify the content range in aligned strips, keeping ink pixels intact. */
static cb_landscape_bounds_t cb_landscape_body_bounds(const uint8_t *source,
                                                        unsigned top,unsigned bottom,
                                                        unsigned left,unsigned right){
    cb_landscape_bounds_t b={right, bottom, left, top};
    for(unsigned y=top;y<bottom;y++){
        const uint8_t *row=source+y*66;
        for(unsigned x=left;x<right;x+=8){
            if(row[x/8]==0xff)continue;
            if(x<b.left)b.left=x;
            if(x+8>b.right)b.right=x+8;
            if(y<b.top)b.top=y;
            b.bottom=y+1;
        }
    }
    return b;
}

static unsigned cb_landscape_whitespace_split(const uint8_t *source,cb_landscape_bounds_t b){
    const unsigned middle=(b.top+b.bottom)/2;
    unsigned best=0, distance=b.bottom-b.top;
    unsigned previous_blank=0;
    for(unsigned y=b.top+24;y+24<b.bottom;y++){
        const uint8_t *row=source+y*66;
        unsigned x=b.left/8;
        while(x<b.right/8&&row[x]==0xff)x++;
        if(x!=b.right/8){previous_blank=0;continue;}
        if(previous_blank==y-1){
            const unsigned delta=y>middle?y-middle:middle-y;
            if(delta<distance){best=y;distance=delta;}
        }
        previous_blank=y;
    }
    return best;
}

static void cb_landscape_text_columns(uint8_t *out,const uint8_t *source,
                                     cb_orientation_t orientation,cb_landscape_bounds_t b,
                                     unsigned height,bool flow){
    if(b.left>=b.right||b.top>=b.bottom)return;
    const unsigned width=b.right-b.left, rows=b.bottom-b.top;
    const unsigned split=flow&&rows>height*2/3?cb_landscape_whitespace_split(source,b):0;
    if(!split){
        if(flow&&rows<=height){
            cb_landscape_copy(out,source,orientation,b.left,b.top,width,rows,(792-width)/2,24);
        }else cb_landscape_fit(out,source,orientation,b.left,b.top,width,rows,24,20,744,height);
        return;
    }
    const cb_landscape_bounds_t first=cb_landscape_body_bounds(source,b.top,split,b.left,b.right);
    const cb_landscape_bounds_t next=cb_landscape_body_bounds(source,split,b.bottom,b.left,b.right);
    const unsigned first_rows=first.bottom-first.top,next_rows=next.bottom-next.top;
    const unsigned tallest=first_rows>next_rows?first_rows:next_rows;
    unsigned target_width=width>358?358:width;
    if(tallest*target_width>height*width)target_width=height*width/tallest;
    cb_landscape_fit(out,source,orientation,b.left,first.top,width,first_rows,
                     24,20,target_width,first_rows*target_width/width+1);
    cb_landscape_fit(out,source,orientation,b.left,next.top,width,next_rows,
                     410,20,target_width,next_rows*target_width/width+1);
    cb_landscape_rect(out,orientation,394,20,1,tallest*target_width/width);
}

static void cb_landscape_reading_footer(uint8_t *out,const uint8_t *source,
                                        cb_orientation_t orientation){
    cb_landscape_rect(out,orientation,24,LANDSCAPE_READER_FOOTER,744,1);
    cb_landscape_copy(out,source,orientation,40,658,260,3,24,LANDSCAPE_READER_FOOTER-1);
    cb_landscape_copy(out,source,orientation,40,683,152,32,24,447);
    cb_landscape_copy(out,source,orientation,192,683,144,32,216,447);
    cb_landscape_copy(out,source,orientation,336,683,152,32,400,447);
    cb_landscape_copy(out,source,orientation,312,650,176,28,592,449);
}

static void cb_landscape_reading_chrome(uint8_t *out,const uint8_t *source,
                                       cb_orientation_t orientation,bool text,bool fullscreen){
    if(text)cb_landscape_copy(out,source,orientation,8,fullscreen?108:42,8,24,10,26);
    if(fullscreen)return;
    cb_landscape_reading_footer(out,source,orientation);
    cb_landscape_footer(out,source,orientation);
}

/* A fixed page has no line-break metadata. Fit it as one region and map
 * every source ink pixel, including fine strokes in the last line. */
static void cb_landscape_reading_bitmap(uint8_t *out,const uint8_t *source,
                                       cb_orientation_t orientation,bool text,bool fullscreen){
    const unsigned top=fullscreen?(text?96:0):32;
    const unsigned bottom=fullscreen?792:634;
    const cb_landscape_bounds_t b=cb_landscape_body_bounds(source,top,bottom,text?16:0,528);
    if(b.left>=b.right||b.top>=b.bottom)return;
    const unsigned width=b.right-b.left,rows=b.bottom-b.top;
    const unsigned limit=(fullscreen?508:LANDSCAPE_READER_FOOTER)-LANDSCAPE_READER_TOP;
    const unsigned height=rows<limit?rows:limit;
    const unsigned scaled_width=(width*height+rows-1)/rows;
    const unsigned x=text?24:(CB_LANDSCAPE_WIDTH-scaled_width)/2;
    const unsigned y=LANDSCAPE_READER_TOP+(text?0:(limit-height)/2);
    if(height==rows){
        cb_landscape_copy(out,source,orientation,b.left,b.top,width,rows,x,y);
        return;
    }
    for(unsigned row=0;row<rows;row++){
        const unsigned dest_y=y+row*height/rows;
        for(unsigned col=0;col<width;col++)
            if(cb_landscape_portrait_ink(source,b.left+col,b.top+row))
                cb_landscape_dot(out,orientation,x+col*scaled_width/width,dest_y);
    }
}

static void cb_landscape_home(uint8_t *out,const uint8_t *source,cb_orientation_t orientation){
    memset(out,0xff,66*792);
    cb_landscape_fit(out,source,orientation,32,38,344,44,24,54,264,44);
    cb_landscape_fit(out,source,orientation,96,80,336,188,24,104,264,188);
    cb_landscape_rect(out,orientation,285,32,1,430);
    /* Home cards keep their original size after the compact footer shifts the source. */
    cb_landscape_copy(out,source,orientation,24,CB_HOME_CARDS_TOP-66,464,
                      CB_HOME_CARDS_BOTTOM-CB_HOME_CARDS_TOP,304,20);
    cb_landscape_footer(out,source,orientation);
}
static void cb_landscape_spark_detail(uint8_t *out,const uint8_t *source,cb_orientation_t orientation){
    enum { MAIN=24, META=536, LABEL_WIDTH=160, VALUE_WIDTH=192 };
    static const struct {uint16_t x,y,w,h,left,top;} regions[]={
        {40,CB_SPARK_DETAIL_HEADER,112,26,MAIN,20},
        {40,CB_SPARK_DETAIL_TITLE,448,56,MAIN,84},
        {40,CB_SPARK_DETAIL_BODY,448,56,MAIN,140},
        {40,CB_SPARK_DETAIL_TIME,LABEL_WIDTH,30,META,84},
        {200,CB_SPARK_DETAIL_TIME,VALUE_WIDTH,30,META,116},
        {40,CB_SPARK_DETAIL_AUDIO,LABEL_WIDTH,30,META,175},
        {200,CB_SPARK_DETAIL_AUDIO,VALUE_WIDTH,30,META,207},
        {40,CB_SPARK_DETAIL_STATUS,448,50,MAIN,235},
        {40,CB_SPARK_DETAIL_ACTION,448,50,MAIN,304},
        {0,680,528,112,132,370},
    };
    memset(out,0xff,CB_FRAME_BYTES);
    cb_landscape_rect(out,orientation,MAIN,59,744,1);
    cb_landscape_rect(out,orientation,504,80,1,270);
    for(unsigned i=0;i<sizeof(regions)/sizeof(regions[0]);i++){
        cb_landscape_copy(out,source,orientation,regions[i].x,regions[i].y-CB_LANDSCAPE_COMPACT_SHIFT,
                          regions[i].w,regions[i].h,regions[i].left,regions[i].top);
    }
    cb_landscape_footer(out,source,orientation);
}
static void cb_landscape_content(uint8_t *out,const uint8_t *source,
                                 cb_orientation_t orientation,bool reader,bool reader_text,
                                 bool fullscreen,bool flow){
    memset(out,0xff,66*792);
    if(reader){
        cb_landscape_reading_bitmap(out,source,orientation,reader_text,fullscreen);
        cb_landscape_reading_chrome(out,source,orientation,reader_text,fullscreen);
    }else{
        const cb_landscape_bounds_t b=cb_landscape_body_bounds(source,32,726,0,528);
        cb_landscape_text_columns(out,source,orientation,b,451,flow);
        cb_landscape_footer(out,source,orientation);
    }
}
