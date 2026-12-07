#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cJSON.h"
#include "hardware_diagnostics.h"
typedef enum {CB_MEDIA_INTERNAL=0,CB_MEDIA_TF=1} cb_media_t;
/* All calls are serialized by cb_fs_lock, including mount and directory scans. */
bool cb_media_init_locked(void);
bool cb_media_prepare_tf_locked(void);
bool cb_media_ready(cb_media_t);
uint64_t cb_media_free_locked(cb_media_t);
int64_t cb_media_size_locked(cb_media_t,const char *);
bool cb_media_read_locked(cb_media_t,const char *,size_t,void *,size_t);
bool cb_media_write_locked(cb_media_t,const char *,size_t,const void *,size_t,bool truncate);
bool cb_media_tf_shrink_locked(const char *path,size_t bytes);
bool cb_media_atomic_locked(cb_media_t,const char *,const void *,size_t);
bool cb_media_rename_locked(cb_media_t,const char *,const char *);
#ifdef CB_BOARD_V3_NON_TOUCH
#include <stdio.h>
/* Scoped read-only access. The file and its filesystem lock do not escape. */
bool cb_media_tf_reader_locked(const char *path,bool (*read)(FILE *,void *),void *context);
/* The local books worker owns the stream. Its callback may yield the FS
   mutex between reads, but must reacquire it before touching the file or returning.
   Shutdown must defer TF detach while the stream is active. */
bool cb_media_tf_stream_locked(const char *path,bool (*read)(FILE *,void *),void *context);
bool cb_media_tf_stream_active_locked(void);
/* TF entry: -1 I/O error, 0 missing, 1 regular file, 2 another entry type. */
int cb_media_tf_entry_locked(const char *path);
/* Publish: -1 I/O error, 0 target exists, 1 renamed. No clobber. */
int cb_media_tf_publish_new_locked(const char *from,const char *to);
#endif
bool cb_media_remove_locked(cb_media_t,const char *);
typedef bool (*cb_media_visit_t)(const char *,void *);
bool cb_media_list_locked(cb_media_t,const char *,cb_media_visit_t,void *);
void cb_media_status_locked(cJSON *);
void cb_media_diagnostics_locked(cb_diag_storage_t *);
