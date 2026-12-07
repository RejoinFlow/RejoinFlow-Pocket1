# ESP-IDF 5.5.4 can call receive-copyback before DMA setup has completed.
# Build a patched copy so a shared SDK installation is left untouched.
set(cb_spi_template "${CMAKE_CURRENT_LIST_DIR}/spi-master.c.in")

function(cb_patch_spi_dma_setup source output)
    file(READ "${source}" spi_src)
    string(REPLACE "\r\n" "\n" spi_src "${spi_src}")
    set(setup_anchor [=[
    esp_err_t ret = ESP_OK;
    if (send_ptr && bus_attr->dma_enabled) {
]=])
    set(setup_replacement [=[
    const uint32_t *original_send_ptr = send_ptr;
    const uint32_t *original_rcv_ptr = rcv_ptr;
    esp_err_t ret = ESP_OK;
    if (send_ptr && bus_attr->dma_enabled) {
]=])
    set(cleanup_anchor [=[
clean_up:
    uninstall_priv_desc(priv_desc);
    return ret;
}

esp_err_t SPI_MASTER_ATTR spi_device_queue_trans(]=])
    set(cleanup_replacement [=[
clean_up:
    // Nothing was transmitted. Only release buffers allocated during setup.
    if (send_ptr != original_send_ptr) {
        free(send_ptr);
    }
    if (rcv_ptr != original_rcv_ptr) {
        free(rcv_ptr);
    }
    return ret;
}

esp_err_t SPI_MASTER_ATTR spi_device_queue_trans(]=])
    string(FIND "${spi_src}" "${setup_anchor}" setup_at)
    string(FIND "${spi_src}" "${cleanup_anchor}" cleanup_at)
    if(setup_at LESS 0 OR cleanup_at LESS 0 OR setup_at GREATER_EQUAL cleanup_at)
        message(FATAL_ERROR "ESP-IDF 5.5.4 SPI DMA setup changed. Review the local cleanup fix.")
    endif()
    string(REPLACE "${setup_anchor}" "${setup_replacement}" spi_src "${spi_src}")
    string(REPLACE "${cleanup_anchor}" "${cleanup_replacement}" spi_src "${spi_src}")
    if(CB_BOARD_V3_NON_TOUCH AND NOT CB_BOARD_V3_SD_NAND)
        set(tf_decl [=[static SPI_MASTER_ISR_ATTR esp_err_t setup_priv_desc(spi_host_t *host, spi_trans_priv_t* priv_desc)]=])
        set(tf_body [=[    esp_err_t ret = ESP_OK;
    if (send_ptr && bus_attr->dma_enabled) {
        ret = setup_dma_priv_buffer(host, send_ptr, (trans_desc->length + 7) / 8, true, trans_desc->flags, &send_ptr);
        if (ret != ESP_OK) {
            goto clean_up;
        }
    }

    if (rcv_ptr && bus_attr->dma_enabled) {
        ret = setup_dma_priv_buffer(host, rcv_ptr, (trans_desc->rxlength + 7) / 8, false, trans_desc->flags, &rcv_ptr);]=])
        foreach(hook tf_decl tf_body)
            string(FIND "${spi_src}" "${${hook}}" first)
            string(FIND "${spi_src}" "${${hook}}" last REVERSE)
            if(first LESS 0 OR NOT first EQUAL last)
                message(FATAL_ERROR "ESP-IDF 5.5.4 V3 TF DMA backing hook must match exactly once")
            endif()
        endforeach()
        string(REPLACE "${tf_decl}" "extern uint8_t cb_v3_sdspi_block_buf[516];\n\n${tf_decl}" spi_src "${spi_src}")
        set(tf_setup [=[    uint32_t tx_bytes = (trans_desc->length + 7) / 8;
    uint32_t rx_bytes = (trans_desc->rxlength + 7) / 8;
#if CONFIG_IDF_TARGET_ESP32S3
    /* The V3 TF protocol buffer owns the entire aligned backing, including
     * the two padding bytes after a 514-byte sector plus CRC. On this GDMA
     * target the RX descriptor rounds capacity to 4 bytes and TX uses the
     * exact count. The hardware still uses trans_desc's original bit lengths. */
    if (bus_attr->dma_enabled && host->id == SPI2_HOST && trans_desc->flags == 0 &&
        (void *)send_ptr == cb_v3_sdspi_block_buf && (void *)rcv_ptr == cb_v3_sdspi_block_buf &&
        trans_desc->length == trans_desc->rxlength && (trans_desc->length & 7) == 0 &&
        tx_bytes > 0 && tx_bytes <= sizeof(cb_v3_sdspi_block_buf) &&
        bus_attr->cache_align_int <= 1 && host->dma_ctx->dma_align_tx_int <= 4 && host->dma_ctx->dma_align_rx_int <= 4) {
        tx_bytes = rx_bytes = (tx_bytes + 3) & ~3u;
    }
#endif
    esp_err_t ret = ESP_OK;
    if (send_ptr && bus_attr->dma_enabled) {
        ret = setup_dma_priv_buffer(host, send_ptr, tx_bytes, true, trans_desc->flags, &send_ptr);
        if (ret != ESP_OK) {
            goto clean_up;
        }
    }

    if (rcv_ptr && bus_attr->dma_enabled) {
        ret = setup_dma_priv_buffer(host, rcv_ptr, rx_bytes, false, trans_desc->flags, &rcv_ptr);]=])
        string(REPLACE "${tf_body}" "${tf_setup}" spi_src "${spi_src}")
    endif()
    configure_file("${cb_spi_template}" "${output}" @ONLY)
endfunction()
