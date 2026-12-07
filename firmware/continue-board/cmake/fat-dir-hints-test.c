#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "ff.patched.c"

enum { SECTOR_SIZE = 512, SECTORS = 80000, FILES = 1200 };
static unsigned char *disk;
static unsigned reads, writes;
static size_t psram_available = 256 * 1024;

void *heap_caps_calloc(size_t n, size_t bytes, unsigned caps)
{
    assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    return calloc(n, bytes);
}
void heap_caps_free(void *ptr) { free(ptr); }
size_t heap_caps_get_free_size(unsigned caps) { assert(caps == MALLOC_CAP_SPIRAM); return psram_available; }
void *ff_memalloc(UINT size) { return malloc(size); }
void ff_memfree(void *ptr) { free(ptr); }
int ff_mutex_create(int vol) { (void)vol; return 1; }
void ff_mutex_delete(int vol) { (void)vol; }
int ff_mutex_take(int vol) { (void)vol; return 1; }
void ff_mutex_give(int vol) { (void)vol; }
DWORD get_fattime(void) { return 0; }
DSTATUS disk_initialize(BYTE pdrv) { assert(!pdrv); return 0; }
DSTATUS disk_status(BYTE pdrv) { return disk_initialize(pdrv); }
DRESULT disk_read(BYTE pdrv, BYTE *buffer, LBA_t sector, UINT count)
{
    assert(!pdrv && sector + count <= SECTORS);
    memcpy(buffer, disk + SECTOR_SIZE * sector, SECTOR_SIZE * count);
    reads += count;
    return RES_OK;
}
DRESULT disk_write(BYTE pdrv, const BYTE *buffer, LBA_t sector, UINT count)
{
    assert(!pdrv && sector + count <= SECTORS);
    memcpy(disk + SECTOR_SIZE * sector, buffer, SECTOR_SIZE * count);
    writes += count;
    return RES_OK;
}
DRESULT disk_ioctl(BYTE pdrv, BYTE command, void *argument)
{
    assert(!pdrv);
    switch (command) {
    case GET_SECTOR_COUNT: *(LBA_t *)argument = SECTORS; break;
    case GET_SECTOR_SIZE: *(WORD *)argument = SECTOR_SIZE; break;
    case GET_BLOCK_SIZE: *(DWORD *)argument = 1; break;
    case CTRL_SYNC:
    case CTRL_TRIM: break;
    default: return RES_PARERR;
    }
    return RES_OK;
}
PARTITION VolToPart[FF_VOLUMES];

static void filename(char path[96], unsigned number)
{
    snprintf(path, 96, "0:/books/%064x.ctz", number);
}

static unsigned read_value(const char *path, unsigned value)
{
    FIL file;
    BYTE data;
    UINT bytes;
    unsigned start = reads;
    assert(f_open(&file, path, FA_READ) == FR_OK);
    assert(f_read(&file, &data, sizeof(data), &bytes) == FR_OK && bytes == 1);
    assert(data == (BYTE)value && f_close(&file) == FR_OK);
    return reads - start;
}

static DWORD enumerate(const char *path)
{
    FF_DIR directory;
    FILINFO info;
    DWORD offset = 0xFFFFFFFF;
    assert(f_opendir(&directory, "0:/books") == FR_OK);
    do {
        assert(f_readdir(&directory, &info) == FR_OK);
        if (!strcmp(path + strlen("0:/books/"), info.fname)) offset = directory.blk_ofs;
    } while (info.fname[0]);
    assert(f_closedir(&directory) == FR_OK && offset != 0xFFFFFFFF);
    return offset;
}

int main(void)
{
    FATFS fs;
    BYTE scratch[4096];
    MKFS_PARM format = { .fmt = FM_FAT32 | FM_SFD, .au_size = 512 };
    disk = calloc(SECTORS, SECTOR_SIZE);
    assert(disk && f_mkfs("0:", &format, scratch, sizeof(scratch)) == FR_OK);
    assert(f_mount(&fs, "0:", 1) == FR_OK && fs.fs_type == FS_FAT32);
    assert(f_mkdir("0:/books") == FR_OK);
    char path[96];
    for (unsigned n = 1; n <= FILES; n++) {
        FIL file;
        UINT bytes;
        BYTE data = (BYTE)n;
        filename(path, n);
        assert(f_open(&file, path, FA_WRITE | FA_CREATE_NEW) == FR_OK);
        assert(f_write(&file, &data, sizeof(data), &bytes) == FR_OK && bytes == 1);
        assert(f_close(&file) == FR_OK);
    }
    assert(!cb_fat_hints); /* File creation always uses the original search. */
    unsigned prior_writes = writes;
    psram_available = CB_FAT_HEADROOM;
    unsigned cold = read_value(path, FILES);
    assert(cold > 400 && !cb_fat_hints);
    cb_fat_reset();
    psram_available = 256 * 1024;
    DWORD offset = enumerate(path);
    assert(cb_fat_hints && cb_fat_mask == 4095);
    unsigned hit = read_value(path, FILES);
    assert(hit < cold / 4 && writes == prior_writes);
    /* Force a stale hit at another valid long filename. Exact name validation
     * must reject it before the original scan locates the intended file. */
    cb_fat_hint_t *hint = NULL;
    for (DWORD i = 0; i <= cb_fat_mask; i++)
        if (cb_fat_hints[i].parent && cb_fat_hints[i].offset == offset) hint = &cb_fat_hints[i];
    assert(hint);
    hint->offset -= 7 * SZDIRE;
    assert(read_value(path, FILES) >= cold / 2 && writes == prior_writes);
    assert(f_mount(NULL, "0:", 0) == FR_OK && !cb_fat_hints);
    psram_available = CB_FAT_HEADROOM + 24 * 1024;
    assert(f_mount(&fs, "0:", 1) == FR_OK);
    enumerate(path);
    assert(cb_fat_hints && cb_fat_mask == 2047);
    assert(read_value(path, FILES) < cold / 4);
    assert(f_mount(NULL, "0:", 0) == FR_OK && !cb_fat_hints);
    free(disk);
    printf("PASS FAT32 long-name lookup %u -> %u sectors, exact stale fallback and PSRAM limits\n", cold, hit);
    return 0;
}
