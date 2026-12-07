# Reserve one DMA sector and preserve ESP errors before FatFs reduces them to RES_ERROR.
function(cb_fat_disk_error_hook anchor replacement)
    string(FIND "${diskio_code}" "${anchor}" first)
    string(FIND "${diskio_code}" "${anchor}" last REVERSE)
    if(first LESS 0 OR NOT first EQUAL last)
        message(FATAL_ERROR "ESP-IDF 5.5.4 SD/MMC diskio diagnostic hook must match exactly once")
    endif()
    string(REPLACE "${anchor}" "${replacement}" diskio_code "${diskio_code}")
    set(diskio_code "${diskio_code}" PARENT_SCOPE)
endfunction()

function(cb_patch_fat_disk_error_trace source output)
    file(READ "${source}" diskio_code)
    string(REPLACE "\r\n" "\n" diskio_code "${diskio_code}")
    set(includes [=[
#include "esp_compiler.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "tf-disk-reserve.h"
#include "tf-disk-status.h"
#include <stdio.h>

/* The single TF volume is serialized by the application filesystem lock. */
static cb_tf_disk_epoch_t disk_errors;

cb_tf_disk_epoch_t cb_tf_disk_epoch(void)
{
    return disk_errors;
}

static void cb_fat_trace_disk_error(const char* operation, esp_err_t error, bool reserved)
{
    disk_errors.failures++;
    if (error != ESP_ERR_NO_MEM) disk_errors.non_memory_failures++;
    const char* kind = "other";
    switch (error) {
        case ESP_ERR_NO_MEM:
            kind = "memory";
            break;
        case ESP_ERR_TIMEOUT:
            kind = "timeout";
            break;
        case ESP_ERR_INVALID_CRC:
        case ESP_ERR_INVALID_RESPONSE:
            kind = "transport";
            break;
    }
    const unsigned dma = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA;
    printf("CB_TF_IO op=%s esp=0x%x class=%s reserve=%u dmaFree=%u dmaLargest=%u\n",
           operation, (unsigned int)error, kind, (unsigned)reserved,
           (unsigned)heap_caps_get_free_size(dma), (unsigned)heap_caps_get_largest_free_block(dma));
}
]=])
    cb_fat_disk_error_hook([=[#include "esp_compiler.h"
]=] "${includes}")
    foreach(operation IN ITEMS read write)
        set(call "    esp_err_t err = sdmmc_${operation}_sectors(card, buff, sector, count);")
        cb_fat_disk_error_hook("${call}" "    esp_err_t err = cb_tf_disk_${operation}(card, buff, sector, count);")
        set(anchor "        ESP_LOGE(TAG, \"sdmmc_${operation}_blocks failed (0x%x)\", err);")
        cb_fat_disk_error_hook("${anchor}" "${anchor}\n        cb_fat_trace_disk_error(\"${operation}\", err, cb_tf_use_reserved_sector(card, buff));")
    endforeach()
    get_filename_component(directory "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${directory}")
    file(WRITE "${output}.new" "${diskio_code}")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${output}.new" "${output}"
        RESULT_VARIABLE copy_result)
    if(NOT copy_result EQUAL 0)
        message(FATAL_ERROR "Cannot write patched SD/MMC diskio source")
    endif()
    file(REMOVE "${output}.new")
endfunction()
