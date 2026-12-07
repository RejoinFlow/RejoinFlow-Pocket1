#pragma once
#include <stdbool.h>
#include <stdint.h>
/* Display lifecycle owns cb_hw_lock. Card lifecycle also owns cb_fs_lock.
 * Mounted TF holds EPD logical VDD. Acquire SPI bus before manual CS assertion. */
bool cb_spi_start(void);
#ifdef CB_BOARD_V3_SD_NAND
/* The fixed NAND's external CS pull-up is powered from the storage rail. */
bool cb_spi_storage_park(void);
#endif
bool cb_spi_display_release(void);
void cb_spi_card_mount(void);
#ifdef CB_TF_DMA_RESERVE
typedef struct {
    const char *stage;
    unsigned attempts;
    int esp_error, fat_result;
} cb_tf_mount_result_t;
cb_tf_mount_result_t cb_spi_card_mount_result(void);
#endif
#if defined(CB_BOARD_V3_NON_TOUCH) && !defined(CB_NO_TF)
/* Recovery runs with cb_hw_lock and cb_fs_lock held, and no active card user. */
bool cb_spi_card_recover(void);
#endif
bool cb_spi_card_ready(void);
unsigned cb_spi_card_generation(void);
const char *cb_spi_card_state(void);
void cb_spi_card_failed(void);
bool cb_spi_shutdown(void);

unsigned cb_spi_card_allocation_unit(void);
