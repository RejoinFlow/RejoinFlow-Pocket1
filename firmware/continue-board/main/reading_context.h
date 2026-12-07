#pragma once
#include "app.h"
enum { CB_READING_TEXT_BYTES=16000, CB_READING_SIDECAR_BYTES=18000, CB_READING_TAIL_BYTES=65536 };
typedef struct {
 char book_id[CB_ID],book_version[65],frame_hash[65],source_revision[65],chapter_id[CB_ID];
 uint32_t page,start_offset,end_offset;
 char excerpt[CB_READING_TEXT_BYTES+1];
} cb_frozen_reading_t;
typedef struct {
 uint32_t magic;
 char record_id[CB_ID],pcm_hash[65],owner[65];
 cb_frozen_reading_t reading;
 uint8_t checksum[32];
} cb_reading_blob_t;
bool cb_reading_valid(const cb_frozen_reading_t *);
bool cb_reading_parse(const void *,size_t,const char *book_id,const char *version,unsigned page,const cJSON *spec,cb_frozen_reading_t *);
cJSON *cb_reading_json(const cb_frozen_reading_t *,bool frozen);
bool cb_reading_blob_make(cb_reading_blob_t *,const cb_record_t *,const cb_frozen_reading_t *);
bool cb_reading_blob_valid(const cb_reading_blob_t *,const cb_record_t *,const uint8_t expected[32]);
bool cb_storage_commit_reading(int,const cb_record_t *,const cb_record_extra_t *,const cb_frozen_reading_t *,const uint8_t *);
bool cb_storage_reading(int,cb_frozen_reading_t *);
