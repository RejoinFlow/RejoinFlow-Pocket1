# Reserve the SSR destination for the single removable V3 SPI card.
function(cb_tf_ssr_hook anchor replacement)
    string(FIND "${sd_source}" "${anchor}" first)
    string(FIND "${sd_source}" "${anchor}" last REVERSE)
    if(first LESS 0 OR NOT first EQUAL last)
        message(FATAL_ERROR "ESP-IDF 5.5.4 SD status hook must match exactly once")
    endif()
    string(REPLACE "${anchor}" "${replacement}" sd_source "${sd_source}")
    set(sd_source "${sd_source}" PARENT_SCOPE)
endfunction()

function(cb_patch_tf_ssr_reserve source output)
    file(READ "${source}" sd_source)
    string(REPLACE "\r\n" "\n" sd_source "${sd_source}")
    cb_tf_ssr_hook([=[#include <inttypes.h>
]=] [=[#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
]=])
    cb_tf_ssr_hook([=[esp_err_t sdmmc_init_sd_ssr(sdmmc_card_t* card)
]=] [=[/* Boot mounts before card users start, and recovery holds the filesystem
 * and hardware locks. The status buffer is only used during that mount. */
DMA_ATTR static uint32_t cb_tf_ssr[SD_SSR_SIZE / sizeof(uint32_t)];

esp_err_t sdmmc_init_sd_ssr(sdmmc_card_t* card)
]=])
    cb_tf_ssr_hook([=[    /* Get the contents of SSR register: SD additional information
     * ACMD13 to read 512byte SD status information
     */
    uint32_t* sd_ssr = NULL;
    size_t actual_size = 0;

    sd_ssr = heap_caps_calloc(1, SD_SSR_SIZE, MALLOC_CAP_DMA);
    if (!sd_ssr) {
        ESP_LOGE(TAG, "%s: not enough mem, err=0x%x", __func__, ESP_ERR_NO_MEM);
        return ESP_ERR_NO_MEM;
    }
    actual_size = heap_caps_get_allocated_size(sd_ssr);
]=] [=[    /* ACMD13 reads 512 bits of SD status. The only SPI card in this
     * profile is the removable TF; preserve the SDK path for native SD. */
    const bool reserved = host_is_spi(card);
    uint32_t *sd_ssr = cb_tf_ssr;
    size_t actual_size = sizeof(cb_tf_ssr);
    if (reserved) {
        memset(sd_ssr, 0, actual_size);
    } else {
        sd_ssr = heap_caps_calloc(1, SD_SSR_SIZE, MALLOC_CAP_DMA);
        if (!sd_ssr) {
            ESP_LOGE(TAG, "%s: not enough mem, err=0x%x", __func__, ESP_ERR_NO_MEM);
            return ESP_ERR_NO_MEM;
        }
        actual_size = heap_caps_get_allocated_size(sd_ssr);
    }
]=])
    cb_tf_ssr_hook([=[    err = sdmmc_send_app_cmd(card, &cmd);
    if (err != ESP_OK) {
        free(sd_ssr);
        ESP_LOGE(TAG, "%s: sdmmc_send_cmd returned 0x%x", __func__, err);
        return err;
    }

    err = sdmmc_decode_ssr(sd_ssr, &card->ssr);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "%s: error sdmmc_decode_ssr returned 0x%x", __func__, err);
    }
    free(sd_ssr);
    return err;
]=] [=[    err = sdmmc_send_app_cmd(card, &cmd);
    if (err == ESP_OK) {
        err = sdmmc_decode_ssr(sd_ssr, &card->ssr);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "%s: error sdmmc_decode_ssr returned 0x%x", __func__, err);
        }
    } else {
        if (reserved && err == ESP_ERR_NO_MEM) {
            const unsigned dma = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA;
            printf("CB_TF_SSR source=transport esp=0x%x reserve=1 dmaFree=%u dmaLargest=%u\n",
                   (unsigned)err, (unsigned)heap_caps_get_free_size(dma),
                   (unsigned)heap_caps_get_largest_free_block(dma));
        }
        ESP_LOGE(TAG, "%s: sdmmc_send_cmd returned 0x%x", __func__, err);
    }
    if (!reserved) {
        free(sd_ssr);
    }
    return err;
]=])
    get_filename_component(directory "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${directory}")
    file(WRITE "${output}.new" "${sd_source}")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${output}.new" "${output}"
        RESULT_VARIABLE copy_result)
    if(NOT copy_result EQUAL 0)
        message(FATAL_ERROR "Cannot write patched V3 SD status source")
    endif()
    file(REMOVE "${output}.new")
endfunction()
