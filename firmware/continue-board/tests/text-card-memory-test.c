#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include <stdio.h>
static unsigned live_blocks;
static int budget=-1;
static void *allocate(size_t n){if(!budget)return NULL;if(budget>0)budget--;void *p=malloc(n);if(p)live_blocks++;return p;}
static void release(void *p){if(p){assert(live_blocks);live_blocks--;free(p);}}
#define CB_TEXT_ALLOC(n) allocate(n)
#define free release
#include "../main/text_card.c"
#undef free
static void glyph(uint8_t *b,unsigned code){memset(b,0,77);b[0]=code;b[1]=code>>8;b[2]=code>>16;b[3]=code>>24;b[4]=24;}
int main(void){
 cb_text_card_t *a=calloc(1,sizeof(*a)),*b=calloc(1,sizeof(*b));assert(a&&b&&sizeof(*a)<60000);
 cb_text_card_reset(a);assert(!live_blocks);
 uint8_t raw[128*77];for(unsigned i=0;i<128;i++)glyph(raw+i*77,0x4e00+i);
 budget=0;assert(!cb_text_card_glyphs(a,raw,sizeof(raw))&&!a->glyph_count&&!live_blocks);
 budget=-1;assert(cb_text_card_glyphs(a,raw,sizeof(raw))&&live_blocks==1&&a->glyph_count==128);
 // Duplicate batches neither allocate nor corrupt a block at the boundary.
 assert(cb_text_card_glyphs(a,raw,sizeof(raw))&&live_blocks==1);
 for(unsigned i=0;i<128;i++)glyph(raw+i*77,0x5000);
 assert(cb_text_card_glyphs(a,raw,sizeof(raw))&&a->glyph_count==129&&live_blocks==2);
 budget=1;assert(!cb_text_card_clone(b,a)&&live_blocks==2&&a->glyph_count==129&&!b->glyph_count);
 budget=-1;assert(cb_text_card_clone(b,a)&&live_blocks==4&&b->glyph_count==129);
 assert(a->glyphs[0]!=b->glyphs[0]);b->glyphs[0][0].pixels[0]=1;assert(!a->glyphs[0][0].pixels[0]);
 cb_text_card_reset(b);assert(live_blocks==2);
 // A conflicting repeated glyph rejects the entire batch without changing the cache.
 glyph(raw,0x5001);glyph(raw+77,0x5001);raw[77+5]=1;
 assert(!cb_text_card_glyphs(a,raw,154)&&a->glyph_count==129&&live_blocks==2);
 cb_text_card_reset(a);assert(!live_blocks);
 // Preserve the full existing 8192-glyph protocol capacity.
 for(unsigned block=0;block<64;block++){for(unsigned i=0;i<128;i++)glyph(raw+i*77,0x4e00+block*128+i);assert(cb_text_card_glyphs(a,raw,sizeof(raw)));}
 assert(a->glyph_count==8192&&live_blocks==64);
 glyph(raw,0x8000);assert(!cb_text_card_glyphs(a,raw,77)&&a->glyph_count==8192);
 cb_text_card_reset(a);assert(!live_blocks);free(a);free(b);
 puts("PASS glyph memory: lazy blocks, 8192 limit, deep snapshots, allocation rollback, duplicates, reset frees all");
 return 0;
}
