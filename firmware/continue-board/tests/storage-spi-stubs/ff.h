#pragma once
typedef unsigned DWORD;
typedef enum {FR_OK,FR_DISK_ERR} FRESULT;
typedef struct {unsigned fs_type,csize;} FATFS;
#define FS_FAT32 3
FRESULT f_getfree(const char *,DWORD *,FATFS **);
