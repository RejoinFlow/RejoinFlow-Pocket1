#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "media.h"
/* UI must opt in only after physical selection/confirmation and rendering exist. */
typedef enum { CB_NEARBY_IDLE, CB_NEARBY_PREPARING, CB_NEARBY_DISCOVERING,
 CB_NEARBY_CONFIRMING, CB_NEARBY_CONNECTING, CB_NEARBY_TRANSFERRING,
 CB_NEARBY_COMPLETE, CB_NEARBY_CANCELLED, CB_NEARBY_FAILED } cb_nearby_phase_t;
typedef struct {
 cb_nearby_phase_t phase; bool available,active,sending,local_confirmed,peer_confirmed;
 unsigned candidates,selected; uint32_t view_generation,received_bytes,total_bytes;
 char names[4][33],code[7],error[64],title[97],manifest_id[65]; bool whole,title_ready;
} cb_nearby_snapshot_t;
typedef void (*cb_nearby_changed_t)(void);
bool cb_nearby_init(cb_nearby_changed_t changed, bool physical_ui_ready);
bool cb_nearby_available(void);
bool cb_nearby_active(void);
bool cb_nearby_begin_send(cb_media_t media,const char *checked_book_path,unsigned chapter,bool whole);
bool cb_nearby_begin_receive(cb_media_t media);
/* Candidate selection must match the exact list actually displayed. */
bool cb_nearby_select(unsigned candidate,uint32_t shown_generation);
/* Pass the generation actually rendered, not an unseen latest snapshot. */
bool cb_nearby_confirm(uint32_t shown_generation);
void cb_nearby_cancel_request(void);
void cb_nearby_snapshot(cb_nearby_snapshot_t *);
/* Bounded checked copy avoids 1856-byte bitmap in every stack snapshot. */
bool cb_nearby_copy_title(uint32_t view_generation,uint8_t out[1856]);
void cb_nearby_status(cJSON *);
/* Network owner supplies the exclusive non-NVS lease. REC never waits here. */
bool cb_network_nearby_acquire(uint32_t timeout_ms);
void cb_network_nearby_release(void);
bool cb_network_nearby_radio_running(void);
