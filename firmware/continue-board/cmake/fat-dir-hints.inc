/* A bounded RAM index for FAT32 long names on the single TF drive. A hint
 * never supplies file metadata. Check its exact LFN and short-entry checksum
 * on disk before handing the entry back to the original FatFs open path.
 * FatFs keeps the volume lock across all hooks below. */
#if FF_USE_LFN
#include "esp_heap_caps.h"

enum { CB_FAT_PROBES = 4, CB_FAT_LFN_MAX = 72, CB_FAT_HEADROOM = 128 * 1024 };
typedef struct { DWORD name, parent, offset; } cb_fat_hint_t;
static cb_fat_hint_t *cb_fat_hints;
static DWORD cb_fat_mask;
static int cb_fat_attempted;

static void cb_fat_reset(void)
{
    if (cb_fat_hints) heap_caps_free(cb_fat_hints);
    cb_fat_hints = NULL;
    cb_fat_attempted = 0;
}

static cb_fat_hint_t *cb_fat_entry(FF_DIR *dp, int add)
{
    FATFS *fs = dp->obj.fs;
    DWORD parent = dp->obj.sclust, name = 2166136261u, suffix = 0;
    if (fs->pdrv != 0 || fs->fs_type != FS_FAT32 || !parent) return NULL;
    UINT n = 0;
    for (; fs->lfnbuf[n]; n++) {
        WCHAR c = fs->lfnbuf[n];
        if (c > 127 || n == CB_FAT_LFN_MAX) return NULL;
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        name = (name ^ c) * 16777619u;
        suffix = (suffix << 8) | c;
    }
    /* Content-addressed pages, sidecars, and book markers are long ASCII. */
    if (n < 48 || (suffix != 0x2E43545A && suffix != 0x2E545854 &&
                   (suffix != 0x424F4F4B || fs->lfnbuf[n-5] != '.'))) return NULL;
    if (add && !cb_fat_hints && !cb_fat_attempted) {
        cb_fat_attempted = 1;
        size_t available = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        for (DWORD entries = 4096; entries >= 2048; entries >>= 1) {
            if (available < CB_FAT_HEADROOM + entries * sizeof(*cb_fat_hints)) continue;
            cb_fat_hints = heap_caps_calloc(entries, sizeof(*cb_fat_hints), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (cb_fat_hints) {
                cb_fat_mask = entries - 1;
                break;
            }
        }
    }
    if (!cb_fat_hints) return NULL;
    DWORD index = (name ^ parent) & cb_fat_mask;
    cb_fat_hint_t *empty = NULL;
    for (UINT i = 0; i < CB_FAT_PROBES; i++) {
        cb_fat_hint_t *hint = &cb_fat_hints[(index + i) & cb_fat_mask];
        if (hint->parent == parent && hint->name == name) {
            /* Two locations for one key are ambiguous. Use the full search. */
            if (add && hint->offset != dp->blk_ofs) hint->offset = 0xFFFFFFFF;
            return hint;
        }
        if (!hint->parent && !empty) empty = hint;
    }
    if (add) {
        cb_fat_hint_t *hint = empty ? empty : &cb_fat_hints[index];
        *hint = (cb_fat_hint_t){ name, parent, dp->blk_ofs };
    }
    return NULL;
}

static void cb_fat_remember(FF_DIR *dp)
{
    if (!(dp->obj.attr & (AM_DIR | AM_VOL)) && dp->blk_ofs != 0xFFFFFFFF)
        (void)cb_fat_entry(dp, 1);
}

static int cb_fat_validate(FF_DIR *dp, DWORD offset)
{
    FATFS *fs = dp->obj.fs;
    if (dir_sdi(dp, offset) != FR_OK) return 0;
    BYTE ord = 0, sum = 0;
    for (UINT i = 0; i <= (CB_FAT_LFN_MAX + 12) / 13; i++) {
        if (move_window(fs, dp->sect) != FR_OK) return 0;
        BYTE c = dp->dir[DIR_Name], attr = dp->dir[DIR_Attr] & AM_MASK;
        if (!c || c == DDEM) return 0;
        if (!i) {
            if (attr != AM_LFN || !(c & LLEF)) return 0;
            c &= (BYTE)~LLEF;
            if (!c || c > (CB_FAT_LFN_MAX + 12) / 13) return 0;
            ord = c;
            sum = dp->dir[LDIR_Chksum];
        }
        if (!ord) {
            if ((attr & (AM_DIR | AM_VOL)) || c == '.' || sum != sum_sfn(dp->dir)) return 0;
            dp->obj.attr = attr;
            dp->blk_ofs = offset;
            return 1;
        }
        if (attr != AM_LFN || c != ord || sum != dp->dir[LDIR_Chksum] ||
            !cmp_lfn(fs->lfnbuf, dp->dir) || dir_next(dp, 0) != FR_OK) return 0;
        ord--;
    }
    return 0;
}

static int cb_fat_lookup(FF_DIR *dp)
{
    if (dp->fn[NSFLAG] & NS_NOLFN) return 0;
    cb_fat_hint_t *hint = cb_fat_entry(dp, 0);
    if (!hint || hint->offset == 0xFFFFFFFF) return 0;
    if (cb_fat_validate(dp, hint->offset)) return 1;
    hint->parent = 0;
    return 0;
}
#endif
