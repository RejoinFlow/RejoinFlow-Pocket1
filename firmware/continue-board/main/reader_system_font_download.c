#include "app.h"
#include "books.h"
#include "live_pcm.h"
#include "media.h"
#include "power_control.h"
#include "power_idle.h"
#include "raw_books.h"
#include "reader_system_font.h"
#include "reader_system_font.generated.h"
#include "shared_spi.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "freertos/task.h"
#include <stdlib.h>

enum { READ_BLOCK = 4096, FONT_RESERVE = 0x10000 };
static const char staging[] = "tmp/net-reader-system-v1.part";
static atomic_bool running;
static cb_reader_font_target_t download_target;

static bool interrupted(void)
{
    return !cb_wifi_ready || cb_rec_pressed || cb_record_active || cb_live_busy() ||
           cb_audio_unsaved || cb_reconfiguring || cb_power_shutting_down() ||
           cb_pm_standby_pending() || cb_books_foreground_pending();
}

static bool stage_font(esp_http_client_handle_t client, uint8_t *buffer, cb_reader_font_target_t target)
{
    if (esp_http_client_open(client, 0) != ESP_OK || interrupted() ||
        esp_http_client_fetch_headers(client) != CB_READER_SYSTEM_FONT_BYTES ||
        esp_http_client_get_status_code(client) != 200 ||
        esp_http_client_is_chunked_response(client)) return false;

    uint64_t deadline = cb_now() + 120000;
    unsigned offset = 0;
    while (offset < CB_READER_SYSTEM_FONT_BYTES && !interrupted() && cb_now() < deadline) {
        unsigned remaining = CB_READER_SYSTEM_FONT_BYTES - offset;
        unsigned requested = remaining < READ_BLOCK ? remaining : READ_BLOCK;
        int count = esp_http_client_read(client, (char *)buffer, requested);
        if (count <= 0 || interrupted()) return false;
        xSemaphoreTake(cb_fs_lock, portMAX_DELAY);
        bool saved = !cb_rec_pressed && !cb_record_active && !cb_power_shutting_down() &&
            cb_system_reader_font_target_current(target) &&
            cb_media_write_locked(target.media, staging, offset, buffer, (size_t)count, offset == 0);
        xSemaphoreGive(cb_fs_lock);
        if (!saved) return false;
        offset += (unsigned)count;
        vTaskDelay(1);
    }
    return offset == CB_READER_SYSTEM_FONT_BYTES && !interrupted() && esp_http_client_is_complete_data_received(client);
}

static void provision(void *context)
{
    const cb_reader_font_target_t target = *(const cb_reader_font_target_t *)context;
    cb_pm_work_begin();
    uint8_t *buffer = malloc(READ_BLOCK);
    const esp_http_client_config_t config = {
        .url = "https://app.rejoinflow.com/reader-system-28.bin",
        .crt_bundle_attach = esp_crt_bundle_attach,
        .disable_auto_redirect = true,
        .timeout_ms = 3000,
        .buffer_size = READ_BLOCK,
    };
    esp_http_client_handle_t client = buffer && !interrupted() ? esp_http_client_init(&config) : NULL;
    bool downloaded = client && stage_font(client, buffer, target);
    if (client) esp_http_client_cleanup(client);
    free(buffer);
    bool verified = downloaded && cb_system_reader_font_check_file(target, staging) && !interrupted();
    bool installed = false;
    xSemaphoreTake(cb_fs_lock, portMAX_DELAY);
    if (!cb_rec_pressed && !cb_record_active && !cb_power_shutting_down() &&
        cb_system_reader_font_target_current(target)) {
        if (verified && !cb_system_reader_font_ready() && !cb_system_reader_font_verifying()) {
            installed = target.media == CB_MEDIA_INTERNAL ?
                cb_media_rename_locked(target.media, staging, CB_SYSTEM_READER_FONT_PATH) :
                cb_media_tf_publish_new_locked(staging, CB_SYSTEM_READER_FONT_PATH) == 1;
        }
        (void)cb_media_remove_locked(target.media, staging);
    }
    xSemaphoreGive(cb_fs_lock);
    if (installed) cb_raw_scan_request();
    cb_pm_work_end();
    running = false;
    vTaskDelete(NULL);
}

void cb_system_reader_font_download_tick(void)
{
    static uint64_t after = 30000;
    uint64_t now = cb_now();
    if (now < after || running || cb_system_reader_font_ready() ||
        cb_system_reader_font_verifying() || interrupted() ||
        xSemaphoreTake(cb_fs_lock, 0) != pdTRUE) return;
    if (cb_rec_pressed || cb_record_active || cb_power_shutting_down()) {
        xSemaphoreGive(cb_fs_lock);
        return;
    }
    cb_reader_font_target_t selected = {CB_MEDIA_INTERNAL, 0};
    bool room = false;
    for (unsigned attempt = 0; attempt < 2 && !room; ++attempt) {
        selected = attempt ? (cb_reader_font_target_t){CB_MEDIA_TF, cb_spi_card_generation()} :
                             (cb_reader_font_target_t){CB_MEDIA_INTERNAL, 0};
        if (!cb_system_reader_font_target_current(selected)) continue;
        /* The auto-download staging path is private on both volumes. */
        (void)cb_media_remove_locked(selected.media, staging);
        if (selected.media == CB_MEDIA_TF && cb_media_tf_entry_locked(CB_SYSTEM_READER_FONT_PATH) != 0) continue;
        room = cb_media_free_locked(selected.media) >= CB_READER_SYSTEM_FONT_BYTES + FONT_RESERVE;
    }
    xSemaphoreGive(cb_fs_lock);
    after = now + 300000;
    if (!room) return;
    download_target = selected;
    running = true;
    if (xTaskCreate(provision, "cb_reader_font", 6144, &download_target, 2, NULL) != pdPASS) running = false;
}
