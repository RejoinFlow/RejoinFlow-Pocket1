#pragma once
#include "app.h"
typedef struct {char id[CB_ID],hash[65],owner[65];uint32_t bytes;} cb_transfer_entry_t;
typedef struct {uint32_t magic,count;char destination[65];cb_transfer_entry_t entries[CB_SLOTS];} cb_transfer_grant_t;
bool cb_storage_transfer_snapshot_locked(cb_transfer_grant_t *);
bool cb_storage_discard_pending_locked(void);
const char *cb_handover_prepare_locked(const char *destination);
bool cb_handover_authorized(const cb_record_t *,const char *destination);
