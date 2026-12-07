# Keep the V3 storage protocol buffer alive across mounts without touching the SDK.
function(cb_sdspi_reserve_hook anchor replacement)
    string(FIND "${sdspi_src}" "${anchor}" first)
    string(FIND "${sdspi_src}" "${anchor}" last REVERSE)
    if(first LESS 0 OR NOT first EQUAL last)
        message(FATAL_ERROR "ESP-IDF 5.5.4 SDSPI protocol buffer hook must match exactly once")
    endif()
    string(REPLACE "${anchor}" "${replacement}" sdspi_src "${sdspi_src}")
    set(sdspi_src "${sdspi_src}" PARENT_SCOPE)
endfunction()

function(cb_patch_sdspi_dma_reserve source output)
    file(READ "${source}" sdspi_src)
    string(REPLACE "\r\n" "\n" sdspi_src "${sdspi_src}")
    cb_sdspi_reserve_hook([=[#include "esp_heap_caps.h"
]=] [=[#include "esp_heap_caps.h"
#include "esp_attr.h"
#include "board_pins_v3_non_touch.h"
]=])
    cb_sdspi_reserve_hook([=[#define SDSPI_BLOCK_BUF_SIZE    (SDSPI_MAX_DATA_LEN + 4)
]=] [=[#define SDSPI_BLOCK_BUF_SIZE    (SDSPI_MAX_DATA_LEN + 4)
/* The single V3 SPI2 storage slot is serialized by the SDSPI driver. */
DMA_ATTR static uint8_t cb_v3_sdspi_block_buf[SDSPI_BLOCK_BUF_SIZE];
]=])
    cb_sdspi_reserve_hook([=[        slot->block_buf = heap_caps_malloc(SDSPI_BLOCK_BUF_SIZE, MALLOC_CAP_DMA);
]=] [=[        if (slot->host_id == SPI2_HOST && slot->gpio_cs == HT_GPIO_TF_CS_N) {
            slot->block_buf = cb_v3_sdspi_block_buf;
        } else {
            slot->block_buf = heap_caps_malloc(SDSPI_BLOCK_BUF_SIZE, MALLOC_CAP_DMA);
        }
]=])
    cb_sdspi_reserve_hook([=[        free(slot->block_buf);
]=] [=[        if (slot->block_buf != cb_v3_sdspi_block_buf) {
            free(slot->block_buf);
        }
]=])
    if(CB_BOARD_V3_NON_TOUCH AND NOT CB_BOARD_V3_SD_NAND)
        cb_sdspi_reserve_hook([=[DMA_ATTR static uint8_t cb_v3_sdspi_block_buf[SDSPI_BLOCK_BUF_SIZE];]=]
            [=[_Static_assert(SDSPI_BLOCK_BUF_SIZE == 516, "V3 TF DMA backing size changed");
DMA_ATTR uint8_t cb_v3_sdspi_block_buf[SDSPI_BLOCK_BUF_SIZE];]=])
        cb_sdspi_reserve_hook("static const bool use_polling = true;"
            "#include \"tf_wire_trace.h\"\n\nstatic const bool use_polling = true;")
        cb_sdspi_reserve_hook([=[    spi_device_polling_transmit(slot->spi_handle, &t);
    // don't care if this failed
}

/**
 * (Re)Configure SPI device.]=] [=[    esp_err_t result = spi_device_polling_transmit(slot->spi_handle, &t);
    if (cb_tf_wire_slot(slot)) {
        cb_tf_wire_idle(result, data, t.length / 8);
    }
}

/**
 * (Re)Configure SPI device.]=])
        cb_sdspi_reserve_hook([=[    if (cmd->cmd_index == MMC_STOP_TRANSMISSION) {]=]
            [=[    if (ret == ESP_OK && (flags & SDSPI_CMD_FLAG_RSP_R7) && cb_tf_wire_slot(slot)) {
        cb_tf_wire_raw((const uint8_t *)cmd + SDSPI_CMD_SIZE, cmd_size - SDSPI_CMD_SIZE);
    }
    if (cmd->cmd_index == MMC_STOP_TRANSMISSION) {]=])
        cb_sdspi_reserve_hook([=[    if (ret != ESP_OK) {
        ESP_LOGD(TAG, "%s: cmd=%d error=0x%x", __func__, cmd_index, ret);]=]
            [=[    if ((cmd_index == MMC_GO_IDLE_STATE || cmd_index == SD_SEND_IF_COND) &&
            !(flags & (SDSPI_CMD_FLAG_NORSP | SDSPI_CMD_FLAG_DATA)) && cb_tf_wire_slot(slot)) {
        cb_tf_wire_command(cmd_index, flags, ret, cmd);
    }
    if (ret != ESP_OK) {
        ESP_LOGD(TAG, "%s: cmd=%d error=0x%x", __func__, cmd_index, ret);]=])
    endif()
    get_filename_component(directory "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${directory}")
    file(WRITE "${output}.new" "${sdspi_src}")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${output}.new" "${output}"
        RESULT_VARIABLE copy_result)
    if(NOT copy_result EQUAL 0)
        message(FATAL_ERROR "Cannot write patched SDSPI host source")
    endif()
    file(REMOVE "${output}.new")
endfunction()
