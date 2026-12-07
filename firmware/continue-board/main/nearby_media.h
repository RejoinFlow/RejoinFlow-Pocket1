#pragma once
#include "media.h"
#include "nearby_protocol.h"
typedef struct {cb_media_t media;char *json;size_t bytes;cJSON *root;uint8_t digest[32];unsigned pages;uint32_t total;char file[160];} cb_nearby_book_t;
bool cb_nearby_export(cb_nearby_book_t *,cb_media_t,const char *,unsigned,bool,const char **);
bool cb_nearby_import(cb_nearby_book_t *,cb_media_t,const char *,size_t,const uint8_t[32],const char **);
bool cb_nearby_book_title_bitmap(const cb_nearby_book_t *,uint8_t out[CB_NEARBY_TITLE_BYTES],uint8_t digest[32]);
void cb_nearby_book_title(const cb_nearby_book_t *,char[97]);
void cb_nearby_book_free(cb_nearby_book_t *);
bool cb_nearby_page_spec(const cb_nearby_book_t *,unsigned,char[65],uint32_t *);
bool cb_nearby_page_read(const cb_nearby_book_t *,unsigned,uint32_t,void *,size_t);
bool cb_nearby_page_resume(const cb_nearby_book_t *,unsigned,uint32_t *,const char **);
bool cb_nearby_page_append(const cb_nearby_book_t *,unsigned,uint32_t,const void *,size_t,const uint8_t[32],const char **);
bool cb_nearby_book_commit(const cb_nearby_book_t *,const char **);
