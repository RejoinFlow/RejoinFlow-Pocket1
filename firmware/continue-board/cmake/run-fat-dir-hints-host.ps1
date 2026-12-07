param([string]$Gcc='C:/msys64/ucrt64/bin/gcc.exe',[string]$Idf='D:/esp-idf/.espressif/v5.5.4/esp-idf',[string]$CMake='cmake')
$ErrorActionPreference='Stop'
$firmware=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$build=(Join-Path $firmware 'build/host/fat-dir-hints').Replace('\','/')
$fat=(Join-Path $Idf 'components/fatfs/src').Replace('\','/')
[IO.Directory]::CreateDirectory("$build/freertos")|Out-Null

@'
#define portTICK_PERIOD_MS 1
#ifndef MIN
#define MIN(a,b) ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a,b) ((a) > (b) ? (a) : (b))
#endif
'@ | Set-Content "$build/freertos/FreeRTOS.h"
'' | Set-Content "$build/freertos/semphr.h"
@'
#include <stddef.h>
#define MALLOC_CAP_SPIRAM 1u
#define MALLOC_CAP_8BIT 2u
void *heap_caps_calloc(size_t n, size_t bytes, unsigned caps);
void heap_caps_free(void *ptr);
size_t heap_caps_get_free_size(unsigned caps);
'@ | Set-Content "$build/esp_heap_caps.h"
@'
#define CONFIG_FATFS_CODEPAGE 437
#define CONFIG_FATFS_LFN_HEAP 1
#define CONFIG_FATFS_MAX_LFN 255
#define CONFIG_FATFS_API_ENCODING_UTF_8 1
#define CONFIG_FATFS_VOLUME_COUNT 2
#define CONFIG_WL_SECTOR_SIZE 4096
#define CONFIG_FATFS_PER_FILE_CACHE 1
#define CONFIG_FATFS_FS_LOCK 8
#define CONFIG_FATFS_DONT_TRUST_FREE_CLUSTER_CNT 0
#define CONFIG_FATFS_DONT_TRUST_LAST_ALLOC 0
'@ | Set-Content "$build/sdkconfig.h"

$generator=(Join-Path $PSScriptRoot 'fat-dir-hints.cmake').Replace('\','/')
@("include(`"$generator`")", "cb_patch_fat_dir_hints(`"$fat/ff.c`" `"$build/ff.patched.c`")") |
    Set-Content "$build/generate.cmake"
& $CMake -P "$build/generate.cmake"
if($LASTEXITCODE -ne 0){throw 'FatFs directory hint generation failed'}
& $Gcc -std=c17 -O2 -Wall -Wextra -Werror "-I$fat" "-I$build" "$PSScriptRoot/fat-dir-hints-test.c" "$fat/ffunicode.c" -o "$build/fixture.exe"
if($LASTEXITCODE -ne 0){throw 'FatFs directory hint fixture compilation failed'}
& "$build/fixture.exe"
if($LASTEXITCODE -ne 0){throw 'FatFs directory hint fixture failed'}
