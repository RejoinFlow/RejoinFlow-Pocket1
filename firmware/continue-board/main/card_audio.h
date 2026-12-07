#pragma once
#include "app.h"
#include "reading_context.h"
void cb_card_audio_mount_locked(void);
#ifdef CB_BOARD_V3_NON_TOUCH
bool cb_card_audio_tf_needs_rebuild_locked(void);
void cb_card_audio_tf_rebuild_locked(void);
int cb_card_audio_status_locked(cJSON *pools);
int cb_card_reserve_short_internal_locked(size_t minimum_bytes,size_t *max_bytes);
#endif
int cb_card_reserve_locked(void);
int cb_card_free_slots_locked(void);
unsigned cb_card_reserved_locked(void);
void cb_card_cancel_locked(int);
bool cb_card_commit_locked(int,const cb_record_t *,const cb_record_extra_t *,const uint8_t *);
bool cb_card_peek_locked(int *,cb_record_t *);
bool cb_card_peek_slot_locked(int,cb_record_t *);
bool cb_card_extra_locked(int,cb_record_extra_t *);
bool cb_card_read_locked(int,size_t,uint8_t *,size_t);
bool cb_card_ack_locked(int,const cb_record_t *);
bool cb_card_owners_locked(const char *);
bool cb_card_discard_locked(void);
bool cb_card_handover_locked(const char *);
bool cb_card_authorized_locked(const cb_record_t *,const char *);
unsigned cb_card_pending_locked(void);

bool cb_card_commit_reading_locked(int,const cb_record_t *,const cb_record_extra_t *,const cb_frozen_reading_t *,const uint8_t *);
bool cb_card_reading_locked(int,cb_frozen_reading_t *);
