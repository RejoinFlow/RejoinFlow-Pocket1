#include "usb_tf_books.h"
#include "app.h"
#include "media.h"
#include "power_control.h"
#include "power_idle.h"
#include "raw_books.h"
#include "raw_book_assets.h"
#include "reader_system_font.generated.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "mbedtls/sha256.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The console owns the transfer; the shared FS lock owns individual media I/O. */
enum { NAME_MAX_BYTES = 96, CHUNK_BYTES = 1024, STAGE_BYTES = 8192, IDLE_MS = 60000 };
static const char system_path[] = "books/system-reader-28.bin";
static const char *staged_path(cb_media_t medium) {
    return medium == CB_MEDIA_INTERNAL ? "tmp/usb-reader-system-v1.part" : "tmp/usb-book-v1.part";
}
static struct {
    char path[7 + NAME_MAX_BYTES];
    char sha[65];
    uint8_t *buffer;
    cb_media_t medium;
    size_t size, written, buffered;
    uint64_t activity;
} transfer;
static unsigned cleanup_pending;
static atomic_bool transfer_active,begin_waiting;
static atomic_uint last_commit_ms;
bool cb_usb_tf_books_active(void){return transfer_active;}
bool cb_usb_tf_books_indexing_deferred(void){
    unsigned last=atomic_load(&last_commit_ms);
    return transfer_active||begin_waiting||(last&&(unsigned)cb_now()-last<3000);
}

static bool busy(void) {
    return !cb_safe || cb_record_active || cb_rec_pressed || cb_audio_unsaved ||
           cb_reconfiguring || cb_power_shutting_down();
}

/* A recording may become pending while we wait for another filesystem user. */
static const char *lock_media(cb_media_t medium, unsigned ticks) {
    if (busy() || xSemaphoreTake(cb_fs_lock, ticks) != pdTRUE) return "busy";
    const char *failure = busy() ? "busy" : cb_media_ready(medium) ? NULL :
                          medium == CB_MEDIA_TF ? "no_card" : "io_error";
    if (!failure) return NULL;
    xSemaphoreGive(cb_fs_lock);
    return failure;
}
static bool remove_staging_locked(cb_media_t medium) {
    const char *path = staged_path(medium);
    if (medium == CB_MEDIA_INTERNAL)
        return cb_media_size_locked(medium, path) < 0 || cb_media_remove_locked(medium, path);
    int entry = cb_media_tf_entry_locked(path);
    return entry == 0 || (entry == 1 && cb_media_remove_locked(medium, path));
}

static size_t offset(void) {
    return transfer.written + transfer.buffered;
}

static void reply(bool ok, const char *state, size_t received, size_t size) {
    printf("CB1 {\"type\":\"tfBook\",\"version\":1,\"ok\":%s,\"state\":\"%s\",\"offset\":%u,\"size\":%u}\n",
           ok ? "true" : "false", state, (unsigned)received, (unsigned)size);
}

static void report(bool ok, const char *state) {
    reply(ok, state, offset(), transfer.size);
}

static void reset(void) {
    if (transfer.written) cleanup_pending |= 1u << transfer.medium;
    free(transfer.buffer);
    memset(&transfer, 0, sizeof(transfer));
    transfer_active=false;
}

void cb_usb_tf_books_tick(void) {
    if (transfer.size && cb_now() - transfer.activity >= IDLE_MS) reset();
    if (!cleanup_pending || busy()) return;
    cb_pm_work_begin();
    for (unsigned medium = CB_MEDIA_INTERNAL; medium <= CB_MEDIA_TF; ++medium) {
        const unsigned flag = 1u << medium;
        if ((cleanup_pending & flag) && !lock_media(medium, 0)) {
            cleanup_pending &= ~flag;
            (void)remove_staging_locked(medium);
            xSemaphoreGive(cb_fs_lock);
        }
    }
    cb_pm_work_end();
}

static bool decimal(const char *text, size_t length, size_t *value) {
    if (!length) return false;
    *value = 0;
    for (size_t i = 0; i < length; ++i) {
        unsigned digit = (unsigned char)text[i] - '0';
        if (digit > 9 || *value > (CB_RAW_BOOK_BYTES_MAX - digit) / 10) return false;
        *value = *value * 10 + digit;
    }
    return true;
}

static bool alnum_ascii(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool allowed_path(const char *name, size_t size, const char *sha, char path[7 + NAME_MAX_BYTES]) {
    if (!size || !cb_hash_valid(sha) || !alnum_ascii(*name)) return false;
    for (const char *p = name + 1; *p; ++p) {
        if (!alnum_ascii(*p) && *p != '.' && *p != '-' && *p != '_') return false;
    }
    if (!strcmp(name, "reader-system-28.bin")) {
        if (size != CB_READER_SYSTEM_FONT_BYTES || strcmp(sha, CB_READER_SYSTEM_FONT_SHA)) return false;
        strcpy(path, system_path);
        return true;
    }
    if (!strcmp(name, "reader-font.bin")) {
        if (size != CB_RAW_READER_FONT_BYTES || strcmp(sha, CB_RAW_READER_FONT_SHA)) return false;
        strcpy(path, name);
        return true;
    }
    if (!strcmp(name, CB_RAW_SHARP_FONT_NAME) || !strcmp(name, CB_RAW_LARGE_FONT_NAME)) {
        const bool large = !strcmp(name, CB_RAW_LARGE_FONT_NAME);
        if (size != (large ? CB_RAW_LARGE_FONT_BYTES : CB_RAW_SHARP_FONT_BYTES) ||
            strcmp(sha, large ? CB_RAW_LARGE_FONT_SHA : CB_RAW_SHARP_FONT_SHA)) return false;
        strcpy(path, name);
        return true;
    }
    const char *ext = strrchr(name, '.');
    if (!ext || (strcasecmp(ext, ".txt") && strcasecmp(ext, ".epub"))) return false;
    strcpy(path, "Inbox/");
    strcpy(path + 6, name);
    return true;
}

/* Read back from a fresh file handle (inside media) with no sector-long lock. */
static const char *verify_file(cb_media_t medium, const char *path, size_t size, const char *expected,
                               uint8_t *buffer, const char *mismatch) {
    mbedtls_sha256_context hash;
    mbedtls_sha256_init(&hash);
    const char *failure = mbedtls_sha256_starts(&hash, 0) ? "io_error" : NULL;
    for (size_t at = 0; !failure && at < size;) {
        size_t length = size - at;
        if (length > STAGE_BYTES) length = STAGE_BYTES;
        failure = lock_media(medium, pdMS_TO_TICKS(250));
        if (failure) break;
        int64_t actual = cb_media_size_locked(medium, path);
        bool matches = actual == (int64_t)size;
        bool read = matches && cb_media_read_locked(medium, path, at, buffer, length);
        xSemaphoreGive(cb_fs_lock);
        if (!matches) failure = actual < 0 ? "io_error" : mismatch;
        else if (!read || mbedtls_sha256_update(&hash, buffer, length)) failure = "io_error";
        at += length;
        if (!failure && at % (8 * STAGE_BYTES) == 0) vTaskDelay(1);
    }
    unsigned char digest[32];
    if (!failure && mbedtls_sha256_finish(&hash, digest)) failure = "io_error";
    mbedtls_sha256_free(&hash);
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; !failure && i < sizeof(digest); ++i) {
        if (expected[2*i] != hex[digest[i] >> 4] || expected[2*i+1] != hex[digest[i] & 15]) failure = mismatch;
    }
    return failure;
}

static void begin(const char *args) {
    const char *name_end = strchr(args, ' ');
    const char *size_end = name_end ? strchr(name_end + 1, ' ') : NULL;
    size_t size, name_length = name_end ? (size_t)(name_end - args) : 0;
    if (!size_end || !name_length || name_length > NAME_MAX_BYTES ||
        !decimal(name_end + 1, (size_t)(size_end - name_end - 1), &size)) {
        report(false, "invalid");
        return;
    }
    const char *sha = size_end + 1;
    char name[NAME_MAX_BYTES + 1], path[sizeof(transfer.path)];
    memcpy(name, args, name_length);
    name[name_length] = 0;
    if (!allowed_path(name, size, sha, path)) { report(false, "invalid"); return; }
    const bool system = !strcmp(path, system_path);
    const cb_media_t medium = system ? CB_MEDIA_INTERNAL : CB_MEDIA_TF;
    if (transfer.size) {
        bool same = size == transfer.size && !strcmp(path, transfer.path) && !strcmp(sha, transfer.sha);
        const char *failure = !same || busy() ? "busy" : cb_media_ready(medium) ? NULL :
                              system ? "io_error" : "no_card";
        if (!failure) transfer.activity = cb_now();
        report(!failure, failure ? failure : "receiving");
        return;
    }
    /* Let a file already in progress finish, then admit the first USB command
       before the background importer starts another filesystem operation. */
    begin_waiting=true;
    const char *failure = lock_media(medium, pdMS_TO_TICKS(500));
    if (failure) { begin_waiting=false; report(false, failure); return; }
    int64_t actual = -1;
    int entry;
    if (system) {
        actual = cb_media_size_locked(medium, path);
        entry = actual >= 0;
    } else {
        entry = cb_media_tf_entry_locked(path);
        if (entry == 1) actual = cb_media_size_locked(medium, path);
    }
    if (entry < 0) failure = "io_error";
    else if (entry && actual != (int64_t)size) failure = "conflict";
    else if (!entry && !remove_staging_locked(medium)) failure = "io_error";
    else if (!entry && cb_media_free_locked(medium) < size + (system ? 8192 : 0)) failure = "no_space";
    if (!entry && !failure) {cleanup_pending &= ~(1u << medium);transfer_active=true;}
    xSemaphoreGive(cb_fs_lock);
    begin_waiting=false;
    if (failure) { report(false, failure); return; }
    uint8_t *buffer = malloc(STAGE_BYTES);
    if (!buffer) { transfer_active=false;report(false, "io_error"); return; }
    if (entry) {
        failure = verify_file(medium, path, size, sha, buffer, "conflict");
        free(buffer);
        if (failure) report(false, failure);
        else {
            if (system || !strncmp(path, "Inbox/", 6)) cb_raw_scan_request();
            reply(true, "already_present", size, size);
        }
        return;
    }
    transfer.buffer = buffer;
    transfer.medium = medium;
    transfer.size = size;
    transfer.activity = cb_now();
    strcpy(transfer.path, path);
    strcpy(transfer.sha, sha);
    report(true, "receiving");
}

static const char *flush_staging(void) {
    if (!transfer.buffered) return NULL;
    const cb_media_t medium = transfer.medium;
    const char *failure = lock_media(medium, pdMS_TO_TICKS(250));
    if (failure) return failure;
    bool written = cb_media_write_locked(medium, staged_path(medium), transfer.written, transfer.buffer,
                                         transfer.buffered, transfer.written == 0);
    xSemaphoreGive(cb_fs_lock);
    if (!written) {
        cleanup_pending |= 1u << medium;
        reset();
        return "io_error";
    }
    transfer.written += transfer.buffered;
    transfer.buffered = 0;
    return NULL;
}

static void chunk(const char *args) {
    if (!transfer.size) { report(false, "inactive"); return; }
    const char *separator = strchr(args, ' ');
    size_t requested;
    if (!separator || !decimal(args, (size_t)(separator - args), &requested)) { report(false, "invalid"); return; }
    if (requested != offset()) { report(false, "offset_mismatch"); return; }
    const unsigned char *encoded = (const unsigned char *)(separator + 1);
    size_t length = strlen((const char *)encoded), decoded = 0;
    if (!length || length % 4 || length > 4 * ((CHUNK_BYTES + 2) / 3)) { report(false, "invalid"); return; }
    size_t padding = (encoded[length - 1] == '=') + (encoded[length - 2] == '=');
    for (size_t i = 0; i < length - padding; ++i) {
        if (!alnum_ascii((char)encoded[i]) && encoded[i] != '+' && encoded[i] != '/') { report(false, "invalid"); return; }
    }
    if (padding && encoded[length - 1] != '=') { report(false, "invalid"); return; }
    uint8_t data[CHUNK_BYTES];
    if (mbedtls_base64_decode(data, sizeof(data), &decoded, encoded, length) ||
        !decoded || decoded > transfer.size - requested) { report(false, "invalid"); return; }
    if (busy()) { report(false, "busy"); return; }
    if (!cb_media_ready(transfer.medium)) { report(false, transfer.medium == CB_MEDIA_TF ? "no_card" : "io_error"); return; }
    if (decoded > STAGE_BYTES - transfer.buffered) {
        const char *failure = flush_staging();
        if (failure) { report(false, failure); return; }
    }
    memcpy(transfer.buffer + transfer.buffered, data, decoded);
    transfer.buffered += decoded;
    transfer.activity = cb_now();
    report(true, "receiving");
}

static void commit(void) {
    if (!transfer.size) { report(false, "inactive"); return; }
    if (offset() != transfer.size) { report(false, "offset_mismatch"); return; }
    transfer.activity = cb_now();
    const char *failure = flush_staging();
    if (failure) { report(false, failure); return; }
    const cb_media_t medium = transfer.medium;
    const char *staged = staged_path(medium);
    failure = verify_file(medium, staged, transfer.size, transfer.sha, transfer.buffer, "hash_mismatch");
    if (failure) {
        if (strcmp(failure, "busy")) reset();
        report(false, failure);
        return;
    }
    failure = lock_media(medium, pdMS_TO_TICKS(250));
    if (failure) { report(false, failure); return; }
    int published;
    if (medium == CB_MEDIA_INTERNAL) {
        published = cb_media_size_locked(medium, transfer.path) >= 0 ? 0 :
                    cb_media_rename_locked(medium, staged, transfer.path) ? 1 : -1;
    } else published = cb_media_tf_publish_new_locked(staged, transfer.path);
    xSemaphoreGive(cb_fs_lock);
    size_t size = transfer.size;
    if (published == 1) transfer.written = 0;
    reset();
    if (published != 1) { report(false, published == 0 ? "conflict" : "io_error"); return; }
    atomic_store(&last_commit_ms,(unsigned)cb_now());
    cb_raw_scan_request();
    reply(true, "committed", size, size);
}

void cb_usb_tf_books_command(const char *arguments) {
    cb_pm_work_begin();
    cb_usb_tf_books_tick();
    if (!strcmp(arguments, "status")) report(true, transfer.size ? "receiving" : "idle");
    else if (!strncmp(arguments, "begin ", 6)) begin(arguments + 6);
    else if (!strncmp(arguments, "chunk ", 6)) chunk(arguments + 6);
    else if (!strcmp(arguments, "commit")) commit();
    else if (!strcmp(arguments, "abort")) { reset(); report(true, "aborted"); }
    else report(false, "invalid");
    cb_usb_tf_books_tick();
    cb_pm_work_end();
}
