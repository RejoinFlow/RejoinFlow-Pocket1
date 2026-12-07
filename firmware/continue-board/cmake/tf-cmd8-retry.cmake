# Retry one early V3 removable-card SPI response without weakening CMD8 validation.
function(cb_patch_tf_cmd8_retry source output)
    file(READ "${source}" sd_cmd)
    string(REPLACE "\r\n" "\n" sd_cmd "${sd_cmd}")
    set(anchor [=[#include <inttypes.h>
]=])
    string(FIND "${sd_cmd}" "${anchor}" include_at)
    string(FIND "${sd_cmd}" "${anchor}" include_last REVERSE)
    if(include_at LESS 0 OR NOT include_at EQUAL include_last)
        message(FATAL_ERROR "ESP-IDF 5.5.4 SD command include changed")
    endif()
    string(REPLACE "${anchor}" "${anchor}#include <stdio.h>\n" sd_cmd "${sd_cmd}")
    set(before [=[esp_err_t sdmmc_send_cmd_send_if_cond(sdmmc_card_t* card, uint32_t ocr)
{
    const uint8_t pattern = 0xaa; /* any pattern will do here */
    sdmmc_command_t cmd = {
        .opcode = SD_SEND_IF_COND,
        .arg = (((ocr & SD_OCR_VOL_MASK) != 0) << 8) | pattern,
        .flags = SCF_CMD_BCR | SCF_RSP_R7,
    };
    esp_err_t err = sdmmc_send_cmd(card, &cmd);
    if (err != ESP_OK) {
        return err;
    }
    uint8_t response = cmd.response[0] & 0xff;
    if (response != pattern) {
        ESP_LOGD(TAG, "%s: received=0x%x expected=0x%x", __func__, response, pattern);
        return ESP_ERR_INVALID_RESPONSE;
    }
    return ESP_OK;
}
]=])
    set(after [=[static esp_err_t cb_tf_cmd8_once(sdmmc_card_t* card, uint32_t ocr)
{
    const uint8_t pattern = 0xaa;
    sdmmc_command_t cmd = {
        .opcode = SD_SEND_IF_COND,
        .arg = (((ocr & SD_OCR_VOL_MASK) != 0) << 8) | pattern,
        .flags = SCF_CMD_BCR | SCF_RSP_R7,
    };
    esp_err_t err = sdmmc_send_cmd(card, &cmd);
    if (err != ESP_OK) {
        if (host_is_spi(card) && err == ESP_ERR_INVALID_RESPONSE) {
            printf("CB_TF_CMD8 source=transport esp=0x%x\n", (unsigned int)err);
        }
        return err;
    }
    uint8_t response = cmd.response[0] & 0xff;
    if (response != pattern) {
        ESP_LOGD(TAG, "%s: received=0x%x expected=0x%x", __func__, response, pattern);
        if (host_is_spi(card)) {
            printf("CB_TF_CMD8 source=r7 echo=0x%02x expected=0x%02x\n",
                   (unsigned int)response, (unsigned int)pattern);
        }
        return ESP_ERR_INVALID_RESPONSE;
    }
    return ESP_OK;
}

esp_err_t sdmmc_send_cmd_send_if_cond(sdmmc_card_t* card, uint32_t ocr)
{
    const esp_err_t first = cb_tf_cmd8_once(card, ocr);
    if (first != ESP_ERR_INVALID_RESPONSE || !host_is_spi(card)) {
        return first;
    }
    /* A malformed echo must never be interpreted as a legacy-card timeout.
     * Reuse the SDK's two-CMD0 SPI entry sequence once, without cycling rails. */
    vTaskDelay(pdMS_TO_TICKS(30));
    const esp_err_t reset = sdmmc_send_cmd_go_idle_state(card);
    if (reset != ESP_OK) {
        printf("CB_TF_CMD8 retry=reset_failed esp=0x%x\n", (unsigned int)reset);
        return first;
    }
    const esp_err_t retry = cb_tf_cmd8_once(card, ocr);
    printf("CB_TF_CMD8 retry=checked esp=0x%x\n", (unsigned int)retry);
    return retry == ESP_OK ? ESP_OK : first;
}
]=])
    string(FIND "${sd_cmd}" "${before}" first)
    string(FIND "${sd_cmd}" "${before}" last REVERSE)
    if(first LESS 0 OR NOT first EQUAL last)
        message(FATAL_ERROR "ESP-IDF 5.5.4 CMD8 implementation changed")
    endif()
    string(REPLACE "${before}" "${after}" sd_cmd "${sd_cmd}")
    get_filename_component(directory "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${directory}")
    file(WRITE "${output}.new" "${sd_cmd}")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${output}.new" "${output}"
        RESULT_VARIABLE copy_result)
    if(NOT copy_result EQUAL 0)
        message(FATAL_ERROR "Cannot write patched V3 CMD8 source")
    endif()
    file(REMOVE "${output}.new")
endfunction()
