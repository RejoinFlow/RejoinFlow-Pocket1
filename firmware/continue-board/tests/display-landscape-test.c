#include <assert.h>
#include <stdio.h>

#include "display_landscape.h"

static uint8_t portrait[CB_FRAME_BYTES],frozen[CB_FRAME_BYTES];
static uint8_t left[CB_FRAME_BYTES],right[CB_FRAME_BYTES];

static void block(unsigned x,unsigned y,unsigned w,unsigned h){
    for(unsigned row=y;row<y+h;row++)for(unsigned col=x;col<x+w;col++)
        portrait[row*66+col/8]&=(uint8_t)~(0x80u>>(col%8));
}

static bool logical_ink(const uint8_t *frame,bool turned_left,unsigned x,unsigned y){
    return turned_left?cb_landscape_portrait_ink(frame,527-y,x):
                       cb_landscape_portrait_ink(frame,y,791-x);
}

static void list_pixels(void){
    memset(portrait,0xff,sizeof(portrait));
    for(unsigned i=0;i<5;i++)block(56+89*i,43+i,55,20);
    block(250,72,32,2);
    for(unsigned i=0;i<4;i++){
        const unsigned top=102+146*i;
        block(43,top+4,8,18);
        block(54,top+4,8,18);
        block(80,top+4,42,18);
        block(132,top+4,45,18);
        block(235,top+4,64,18);
        block(44+i,top+37,200,27);
        block(46+i,top+103,139,18);
        block(40,top+130,448,1);
    }
    block(32,102+146*3,3,118);
    block(438,680,30,19);
    block(40,754,54,20);
    block(216,754,57,18);
    block(416,754,24,20);
    block(448,754,40,20);
    cb_cloud_list_title_first(portrait,102);
    for(unsigned i=0;i<4;i++){
        const unsigned y=102+146*i;
        assert(cb_landscape_portrait_ink(portrait,44+i,y+6));
        assert(!cb_landscape_portrait_ink(portrait,43,y+4));
        assert(cb_landscape_portrait_ink(portrait,43,y+103));
        assert(cb_landscape_portrait_ink(portrait,32,y+16)==(i==3));
        assert(cb_landscape_rule(portrait,48,y+130));
    }
    memcpy(frozen,portrait,sizeof(frozen));
    cb_landscape_workspace(left,portrait,CB_ORIENTATION_LEFT,CB_LANDSCAPE_LIST,0);
    cb_landscape_workspace(right,portrait,CB_ORIENTATION_RIGHT,CB_LANDSCAPE_LIST,0);
    assert(!memcmp(frozen,portrait,sizeof(frozen)));
    for(unsigned y=0;y<528;y++)for(unsigned x=0;x<792;x++)
        assert(logical_ink(left,true,x,y)==logical_ink(right,false,x,y));
    for(unsigned i=0;i<5;i++){
        assert(logical_ink(left,true,34,41+89*i));
        assert(logical_ink(left,true,19,33+88*i)==(i==2));
    }
    assert(logical_ink(left,true,145,460)&&!logical_ink(left,true,145,473));
    for(unsigned i=0;i<4;i++){
        const unsigned top=10+114*i;
        assert(logical_ink(left,true,176+4+i,top+11));
        assert(!logical_ink(left,true,176+3+i,top+11));
        assert(logical_ink(left,true,176+6+i,top+77));
        assert(!logical_ink(left,true,176+6+i,top+76));
        assert(logical_ink(left,true,735,top+3)&&logical_ink(left,true,767,top+34));
        assert(logical_ink(left,true,742,top+9)&&!logical_ink(left,true,750,top+9));
        assert(logical_ink(left,true,753,top+9)&&!logical_ink(left,true,632,top+9));
        assert(logical_ink(left,true,632,top+51)&&logical_ink(left,true,684,top+51));
        assert(logical_ink(left,true,632,top+83));
        assert(logical_ink(left,true,160,top+5)==(i==3));
        assert(logical_ink(left,true,768-1,top+109));
    }
    assert(logical_ink(left,true,470,498));
    assert(logical_ink(left,true,24,495)&&logical_ink(left,true,348,495)&&logical_ink(left,true,767,495));
}

static void sparks_metadata(void){
    memset(portrait,0xff,sizeof(portrait));
    for(unsigned i=0;i<4;i++){
        const unsigned top=102+146*i;
        const unsigned metadata=top+100;
        block(43,top+4,80,25);
        block(43,top+41,120,18);
        if(i!=1){
            block(43,metadata+5,72,18);
            block(139,metadata+5,72,18);
        }
        for(unsigned digit=0;digit<5;digit++)block(235+digit*16,metadata+5,9,18);
        const unsigned digits=i==3?3:2;
        for(unsigned digit=0;digit<digits;digit++)block(488-16*digits+3+digit*16,metadata+5,9,18);
        block(40,top+130,448,1);
    }
    cb_landscape_workspace(left,portrait,CB_ORIENTATION_LEFT,CB_LANDSCAPE_SPARKS,0);
    for(unsigned i=0;i<4;i++){
        const unsigned y=10+114*i;
        assert(logical_ink(left,true,767,y+3));
        assert(logical_ink(left,true,756,y+10));
        assert(logical_ink(left,true,179,y+9)&&logical_ink(left,true,179,y+46));
        assert(!logical_ink(left,true,636,y+49));
        assert(logical_ink(left,true,636,y+63)==(i!=1));
        assert(logical_ink(left,true,715,y+63)==(i!=1));
        assert(!logical_ink(left,true,636,y+81)&&!logical_ink(left,true,715,y+81));
        assert(logical_ink(left,true,632,y+94)&&logical_ink(left,true,639,y+94));
        for(unsigned digit=0;digit<5;digit++)assert(logical_ink(left,true,652+digit*16,y+89));
        assert(!logical_ink(left,true,636,y+105));
    }
    assert(logical_ink(left,true,713,355)&&!logical_ink(left,true,713,13));
}

static void custom_and_empty(void){
    memset(portrait,0xff,sizeof(portrait));
    const uint32_t layout=CB_SECTIONS_CACHE|(CB_INSPIRATION<<4)|CB_OC;
    block(80,45,68,22);
    block(190,45,143,22);
    block(399,45,34,22);
    block(248,72,32,2);
    block(40,166-66,122,24);
    block(40,332-66,231,26);
    cb_landscape_workspace(left,portrait,CB_ORIENTATION_LEFT,CB_LANDSCAPE_LIST,layout);
    assert(logical_ink(left,true,19,121));
    assert(!logical_ink(left,true,19,33)&&!logical_ink(left,true,19,209));
    assert(logical_ink(left,true,34,159));
    assert(!logical_ink(left,true,34,313));
    assert(logical_ink(left,true,184,24)&&logical_ink(left,true,184,190));
    assert(!logical_ink(left,true,160,15));
}

static void shelf_pixels(void){
    memset(portrait,0xff,sizeof(portrait));
    block(399,45,42,22);
    block(428,72,32,2);
    block(44,168-66,120,32);
    for(unsigned i=0;i<4;i++){
        const unsigned top=154+96*i;
        block(44+i,top+10,200,27);
        block(33+i,top+55,85,20);
        block(32,top+87,464,1);
    }
    block(16,154+2*96,8,88);
    block(44,604-66,153,24);
    block(44,633-66,162,24);
    block(444,668-66,44,20);
    cb_landscape_workspace(left,portrait,CB_ORIENTATION_LEFT,CB_LANDSCAPE_SHELF,0);
    assert(logical_ink(left,true,19,385)&&logical_ink(left,true,188,18));
    for(unsigned i=0;i<4;i++){
        assert(logical_ink(left,true,188+i,76+i*88));
        assert(logical_ink(left,true,177+i,121+i*88));
        assert(logical_ink(left,true,160,68+i*88)==(i==2));
    }
    assert(logical_ink(left,true,188,424)&&logical_ink(left,true,188,453));
    assert(logical_ink(left,true,463,493));
}

/* The optional preview consumes a synthetic portrait fixture from the
 * design guide and exports the actual compositor's logical ink. */
static void preview(const char *input,const char *output,cb_landscape_workspace_t kind){
    FILE *in=fopen(input,"rb");assert(in);
    assert(fread(portrait,1,sizeof(portrait),in)==sizeof(portrait)&&fgetc(in)==EOF);
    assert(!fclose(in));
    if(kind==CB_LANDSCAPE_LIST)cb_cloud_list_title_first(portrait,CB_CLOUD_LIST_FIRST_ROW-CB_LANDSCAPE_COMPACT_SHIFT);
    cb_landscape_workspace(left,portrait,CB_ORIENTATION_LEFT,kind,0);
    FILE *out=fopen(output,"wb");assert(out);
    fprintf(out,"P4\n792 528\n");
    for(unsigned y=0;y<528;y++)for(unsigned byte=0;byte<99;byte++){
        unsigned packed=0;
        for(unsigned bit=0;bit<8;bit++)if(logical_ink(left,true,byte*8+bit,y))packed|=0x80u>>bit;
        fputc((int)packed,out);
    }
    assert(!fclose(out));
}

int main(int argc,char **argv){
    list_pixels();
    sparks_metadata();
    custom_and_empty();
    shelf_pixels();
    if(argc>=3)preview(argv[1],argv[2],argc==4&&!strcmp(argv[3],"sparks")?CB_LANDSCAPE_SPARKS:CB_LANDSCAPE_LIST);
    puts("PASS V3 landscape workspace: four rows, isolated badges, date and intact duration, left rail, shelf, status and both orientations");
    return 0;
}
