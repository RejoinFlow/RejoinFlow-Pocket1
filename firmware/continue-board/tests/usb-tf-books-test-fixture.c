#include "app.h"
#include "raw_book_assets.h"
#include "media.h"
#include "usb_tf_books.h"
#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

extern uint64_t host_time;
extern bool host_fs_locked, host_fs_contended;
extern atomic_bool cb_shutdown_requested;

atomic_bool cb_audio_unsaved, cb_reconfiguring;
static bool mounted = true, internal_mounted = true, corrupt_read, fail_write, conflict_at_publish;
static uint64_t free_bytes = 32 * 1024 * 1024, internal_free_bytes = 4 * 1024 * 1024;
static unsigned scans, writes, reads, publishes, power_depth;
static const char staged[] = "tmp/usb-book-v1.part";
static const char internal_staged[] = "tmp/usb-reader-system-v1.part";
static const char system_path[] = "books/system-reader-28.bin";

static bool staging(cb_media_t volume, const char *name)
{
    return !strcmp(name, volume == CB_MEDIA_TF ? staged : internal_staged);
}

static void host_path(char path[256], cb_media_t volume, const char *name)
{
    assert(snprintf(path, 256, "%s/%s", volume == CB_MEDIA_TF ? "card" : "internal", name) < 256);
}

static void assert_owned_path(cb_media_t volume, const char *name)
{
    if (volume == CB_MEDIA_INTERNAL) {
        assert(staging(volume, name) || !strcmp(name, system_path));
        return;
    }
    assert(volume == CB_MEDIA_TF);
    assert(staging(volume, name) || !strcmp(name, "reader-font.bin") || !strcmp(name, CB_RAW_SHARP_FONT_NAME) || !strcmp(name, CB_RAW_LARGE_FONT_NAME) || !strncmp(name, "Inbox/", 6));
    assert(!strchr(name, '\\') && !strchr(name, ':'));
    const char *slash = strchr(name, '/');
    assert(!slash || !strchr(slash + 1, '/'));
}

bool cb_media_ready(cb_media_t volume)
{
    assert(volume == CB_MEDIA_TF || volume == CB_MEDIA_INTERNAL);
    return volume == CB_MEDIA_TF ? mounted : internal_mounted;
}

uint64_t cb_media_free_locked(cb_media_t volume)
{
    assert(host_fs_locked);
    return volume == CB_MEDIA_TF ? free_bytes : internal_free_bytes;
}

int cb_media_tf_entry_locked(const char *name)
{
    assert(host_fs_locked);
    const cb_media_t volume = CB_MEDIA_TF;
    assert_owned_path(volume, name);
    char path[256];
    struct stat info;
    host_path(path, volume, name);
    if (stat(path, &info)) return errno == ENOENT ? 0 : -1;
    return S_ISREG(info.st_mode) ? 1 : 2;
}

int64_t cb_media_size_locked(cb_media_t volume, const char *name)
{
    assert(host_fs_locked);
    assert_owned_path(volume, name);
    char path[256];
    struct stat info;
    host_path(path, volume, name);
    return !stat(path, &info) && S_ISREG(info.st_mode) ? info.st_size : -1;
}

bool cb_media_write_locked(cb_media_t volume, const char *name, size_t offset, const void *data,
                           size_t length, bool truncate)
{
    assert(host_fs_locked && staging(volume, name));
    writes++;
    if (fail_write) return false;
    char path[256];
    host_path(path, volume, name);
    FILE *file = fopen(path, truncate ? "wb" : "r+b");
    if (!file) return false;
    bool complete = !fseek(file, (long)offset, SEEK_SET) && fwrite(data, 1, length, file) == length;
    return !fclose(file) && complete;
}

bool cb_media_read_locked(cb_media_t volume, const char *name, size_t offset, void *data, size_t length)
{
    assert(host_fs_locked);
    assert_owned_path(volume, name);
    if (staging(volume, name)) reads++;
    char path[256];
    host_path(path, volume, name);
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    bool complete = !fseek(file, (long)offset, SEEK_SET) && fread(data, 1, length, file) == length;
    if (complete && corrupt_read && length && staging(volume, name)) ((unsigned char *)data)[0] ^= 1u;
    return !fclose(file) && complete;
}

bool cb_media_remove_locked(cb_media_t volume, const char *name)
{
    assert(host_fs_locked && staging(volume, name));
    char path[256];
    host_path(path, volume, name);
    return !remove(path) || errno == ENOENT;
}

int cb_media_tf_publish_new_locked(const char *from, const char *to)
{
    assert(host_fs_locked && !strcmp(from, staged) && strcmp(to, staged));
    assert_owned_path(CB_MEDIA_TF, to);
    char source[256], target[256];
    host_path(source, CB_MEDIA_TF, from);
    host_path(target, CB_MEDIA_TF, to);
    int entry = cb_media_tf_entry_locked(to);
    if (entry) return entry < 0 ? -1 : 0;
    if (conflict_at_publish) {
        FILE *file = fopen(target, "wb");
        assert(file && fputs("racing owner", file) >= 0 && !fclose(file));
        return 0;
    }
    if (rename(source, target)) return -1;
    publishes++;
    return 1;
}

bool cb_media_rename_locked(cb_media_t volume, const char *from, const char *to)
{
    assert(host_fs_locked && volume == CB_MEDIA_INTERNAL && staging(volume, from));
    assert(!strcmp(to, system_path));
    char source[256], target[256];
    host_path(source, volume, from);
    host_path(target, volume, to);
    if (rename(source, target)) return false;
    publishes++;
    return true;
}

void cb_pm_work_begin(void) { power_depth++; }
void cb_pm_work_end(void) { assert(power_depth); power_depth--; }
void cb_raw_scan_request(void) { scans++; }

static void flag(char *argument, bool setting)
{
    if (!strcmp(argument, "mounted")) mounted = setting;
    else if (!strcmp(argument, "internal_mounted")) internal_mounted = setting;
    else if (!strcmp(argument, "record")) cb_record_active = setting;
    else if (!strcmp(argument, "rec_pressed")) cb_rec_pressed = setting;
    else if (!strcmp(argument, "unsaved")) cb_audio_unsaved = setting;
    else if (!strcmp(argument, "shutdown")) cb_shutdown_requested = setting;
    else if (!strcmp(argument, "reconfiguring")) cb_reconfiguring = setting;
    else if (!strcmp(argument, "locked")) host_fs_contended = setting;
    else if (!strcmp(argument, "safe")) cb_safe = setting;
    else if (!strcmp(argument, "corrupt_read")) corrupt_read = setting;
    else if (!strcmp(argument, "fail_write")) fail_write = setting;
    else if (!strcmp(argument, "race")) conflict_at_publish = setting;
    else assert(!"unknown fixture flag");
}

int main(void)
{
    int lock;
    cb_fs_lock = &lock;
    cb_safe = true;
    char line[2500];
    while (fgets(line, sizeof(line), stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "tf-book ", 8)) cb_usb_tf_books_command(line + 8);
        else if (!strcmp(line, "#metrics")) {
            printf("{\"scans\":%u,\"writes\":%u,\"reads\":%u,\"publishes\":%u}\n",
                   scans, writes, reads, publishes);
        } else {
            char argument[32];
            uint64_t value;
            if (sscanf(line, "#set %31s %" SCNu64, argument, &value) == 2) {
                if (!strcmp(argument, "free")) free_bytes = value;
                else if (!strcmp(argument, "internal_free")) internal_free_bytes = value;
                else if (!strcmp(argument, "advance")) host_time += value;
                else flag(argument, value != 0);
            } else {
                assert(!strcmp(line, "#tick"));
                cb_usb_tf_books_tick();
            }
            puts("{}");
        }
        assert(!host_fs_locked && !power_depth);
        fflush(stdout);
    }
    return 0;
}

