#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "cJSON.h"
#define CB_TEXT_GLYPHS 8192
#define CB_TEXT_GLYPH_BLOCK 128
#define CB_TEXT_CAP 16384
#define CB_TEXT_PREVIOUS 4800
#define CB_TEXT_TITLE 880
typedef struct {uint32_t code;uint8_t advance,pixels[72];} cb_text_glyph_t;
typedef struct {uint16_t start,end;} cb_text_range_t;
typedef struct {uint16_t start,end,first_bold;uint8_t bold_count,kind,indent;} cb_text_row_t;
typedef struct {
 cb_text_glyph_t *glyphs[CB_TEXT_GLYPHS/CB_TEXT_GLYPH_BLOCK];uint16_t lookup[16384];unsigned glyph_count;
 char title[CB_TEXT_TITLE+1],previous[CB_TEXT_PREVIOUS+1],text[CB_TEXT_CAP+1];
 unsigned revision,page,pages,omitted;bool context,final,follow,ask,document;unsigned first_page,window_pages,layout_version;
 bool rich;unsigned rich_rows,rich_bold;
 cb_text_row_t rows[128];cb_text_range_t bold[256];
} cb_text_card_t;
/* Card storage must initially be zeroed; reset releases owned glyph blocks. */
void cb_text_card_reset(cb_text_card_t *);
void cb_text_card_free(cb_text_card_t *);
bool cb_text_card_clone(cb_text_card_t *,const cb_text_card_t *);
bool cb_text_card_continue(cb_text_card_t *);
bool cb_text_card_glyphs(cb_text_card_t *,const uint8_t *,size_t);
bool cb_text_card_context(cb_text_card_t *,const char *,const char *);
bool cb_text_card_update(cb_text_card_t *,const char *,unsigned,unsigned,bool);
bool cb_text_card_key(cb_text_card_t *,bool);
bool cb_text_card_draw(cb_text_card_t *,uint8_t *);
bool cb_text_card_draw_annotation(cb_text_card_t *,uint8_t *);
/* Validate optional structure against the already validated text snapshot. */
bool cb_text_card_rich(cb_text_card_t *,const cJSON *);

bool cb_text_card_document(cb_text_card_t *,const char *,const char *,unsigned,unsigned,unsigned,bool);
/* Shared glyph cache, bounded text inside the native card; ellipsis on overflow. */
bool cb_text_card_label(cb_text_card_t *,uint8_t *,const char *,unsigned,unsigned,unsigned,unsigned,bool);
enum { CB_SPARK_TEXT_ROWS = 58 };
bool cb_text_card_spark_excerpt(cb_text_card_t *,uint8_t *);
void cb_text_card_outline(uint8_t *);
