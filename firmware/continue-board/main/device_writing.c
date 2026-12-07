#include "device_writing.h"

#include "app.h"
#include "keyboard_ble.h"
#include "nearby.h"
#include "nearby_radio.h"
#include "nvs.h"
#include "phone_setup.h"
#include "power_control.h"
#include "power_idle.h"
#include "record_ui.h"
#include "writing_edit.h"

#include <stdio.h>
#include <stdatomic.h>
#include <string.h>

enum { SAVE_DELAY_MS = 900 };
enum writer_command { NO_COMMAND, SCAN, CONNECT, FORGET, EXIT };

static cb_writing_edit_t draft;
static cb_keyboard_ble_snapshot_t keyboard;
static enum writer_command command;
static unsigned selected;
static bool dirty, save_failed, read_failed, save_now, exiting;
static uint64_t save_at;
/* Worker-owned resource flags. */
static bool running, leased, radio, attempted_reconnect;
static nvs_handle_t storage;
static bool storage_open;
static atomic_bool writer_busy;

void cb_writer_open_locked(void)
{
    atomic_store(&writer_busy, true);
    command = NO_COMMAND;
    exiting = false;
    selected = 0;
}

bool cb_writer_busy(void) { return atomic_load(&writer_busy); }

void cb_writer_key_locked(const char *key, bool held)
{
    if (!strcmp(key, "back") && !held) {
        command = EXIT;
        return;
    }
    if (exiting || command != NO_COMMAND) return;
    if (!strcmp(key, "action")) {
        if (held && keyboard.has_known_peer && keyboard.state != CB_KEYBOARD_BLE_PAIRING)
            command = FORGET;
        else if (!held && keyboard.state == CB_KEYBOARD_BLE_CHOOSE && keyboard.count)
            command = CONNECT;
        else if (!held && (keyboard.state == CB_KEYBOARD_BLE_IDLE || keyboard.state == CB_KEYBOARD_BLE_ERROR))
            command = SCAN;
        return;
    }
    if (!held && keyboard.state == CB_KEYBOARD_BLE_CHOOSE && keyboard.count) {
        if (!strcmp(key, "left")) selected = (selected + keyboard.count - 1) % keyboard.count;
        else if (!strcmp(key, "right")) selected = (selected + 1) % keyboard.count;
    }
}

static void rule(uint8_t *frame, unsigned x, unsigned y, unsigned width, unsigned height)
{
    for (unsigned dy = 0; dy < height; ++dy)
        for (unsigned dx = 0; dx < width; ++dx)
            frame[(y + dy) * 66 + (x + dx) / 8] &= (uint8_t)~(0x80u >> ((x + dx) % 8));
}

void cb_writer_frame_locked(uint8_t *frame)
{
    cb_ui_ascii_text(frame, "Writing", 32, 97);
    const char *state = "Keyboard unavailable";
    const char *hint = "Back: save and exit";
    switch (keyboard.state) {
    case CB_KEYBOARD_BLE_STARTING: state = "Starting Bluetooth"; break;
    case CB_KEYBOARD_BLE_IDLE:
    case CB_KEYBOARD_BLE_ERROR:
        state = keyboard.has_known_peer ? "Keyboard disconnected" : "No keyboard connected";
        hint = keyboard.has_known_peer ? "Action: scan / hold: forget" : "Action: scan / Back: exit";
        break;
    case CB_KEYBOARD_BLE_SCANNING: state = "Searching for keyboard"; break;
    case CB_KEYBOARD_BLE_CHOOSE:
        state = "Choose a keyboard";
        hint = "Side keys / Action: connect";
        break;
    case CB_KEYBOARD_BLE_CONNECTING: state = "Connecting to keyboard"; break;
    case CB_KEYBOARD_BLE_PAIRING: state = "Pairing with keyboard"; break;
    case CB_KEYBOARD_BLE_CONNECTED: state = "Keyboard connected"; break;
    case CB_KEYBOARD_BLE_STOPPED: break;
    }
    cb_ui_ascii_text(frame, state, 32, 133);
    rule(frame, 32, 168, 464, 1);
    if (keyboard.state == CB_KEYBOARD_BLE_CHOOSE) {
        for (unsigned i = 0; i < keyboard.count; ++i) {
            unsigned y = 205 + 42 * i;
            if (selected == i) rule(frame, 32, y + 4, 3, 19);
            cb_ui_ascii_text(frame, keyboard.names[i], 46, y);
        }
    } else if (keyboard.has_passkey) {
        char passkey[8];
        snprintf(passkey, sizeof(passkey), "%06u", (unsigned)(keyboard.passkey % 1000000u));
        cb_ui_ascii_text(frame, "Type this code, then Enter:", 32, 210);
        cb_ui_ascii_text(frame, passkey, 32, 254);
    } else {
        cb_writing_page_t page;
        cb_writing_page(&draft, &page);
        for (unsigned row = 0; row < CB_WRITING_ROWS; ++row)
            cb_ui_ascii_text(frame, page.lines[row], 32, 185 + row * 30);
        if (keyboard.state == CB_KEYBOARD_BLE_CONNECTED)
            rule(frame, 32 + page.cursor_column * 16, 188 + page.cursor_row * 30, 2, 22);
    }
    rule(frame, 32, 675, 464, 1);
    const char *status = read_failed ? "Draft storage unavailable" :
        save_failed ? "Save failed: retry with Back" : dirty ? "Saving draft..." : "Draft saved";
    if (draft.length == CB_WRITING_MAX && !dirty && !save_failed) status = "Draft full / saved";
    cb_ui_ascii_text(frame, status, 32, 693);
    cb_ui_ascii_text(frame, hint, 32, 732);
}

static void load_draft(void)
{
    char text[CB_WRITING_MAX + 1] = {0};
    size_t size = sizeof(text);
    storage_open = nvs_open("cb_writer", NVS_READWRITE, &storage) == ESP_OK;
    esp_err_t result = storage_open ? nvs_get_str(storage, "draft", text, &size) : ESP_FAIL;
    xSemaphoreTake(cb_lock, portMAX_DELAY);
    read_failed = !storage_open || (result != ESP_OK && result != ESP_ERR_NVS_NOT_FOUND);
    if (!read_failed && !dirty && !cb_writing_load(&draft, text)) read_failed = true;
    xSemaphoreGive(cb_lock);
}

static bool save_draft(bool force, bool *changed)
{
    char snapshot[CB_WRITING_MAX + 1];
    xSemaphoreTake(cb_lock, portMAX_DELAY);
    if (!dirty || (!force && !save_now && cb_now() < save_at)) {
        bool saved = !dirty;
        xSemaphoreGive(cb_lock);
        return saved;
    }
    memcpy(snapshot, draft.text, draft.length + 1);
    save_now = false;
    xSemaphoreGive(cb_lock);
    bool saved = storage_open && !read_failed &&
        nvs_set_str(storage, "draft", snapshot) == ESP_OK && nvs_commit(storage) == ESP_OK;
    xSemaphoreTake(cb_lock, portMAX_DELAY);
    *changed |= save_failed != !saved || (saved && dirty);
    save_failed = !saved;
    if (saved) dirty = false;
    else save_at = cb_now() + 5000;
    xSemaphoreGive(cb_lock);
    return saved;
}

static void start(void)
{
    running = true;
    load_draft();
    cb_pm_work_begin();
    if (cb_nearby_active() || cb_phone_setup_active() || cb_record_active || cb_rec_pressed ||
        cb_audio_unsaved || cb_reconfiguring || cb_power_shutting_down()) return;
    if (!cb_nearby_radio_begin_ble_only(&leased)) return;
    radio = cb_keyboard_ble_start();
}

static bool stop(void)
{
    if (radio && !cb_keyboard_ble_stop()) return false;
    radio = false;
    if (leased) {
        if (!cb_nearby_radio_end(!cb_power_shutting_down())) cb_error("Writing Wi-Fi restore failed");
        leased = false;
    }
    if (storage_open) nvs_close(storage);
    storage_open = false;
    attempted_reconnect = false;
    running = false;
    cb_pm_work_end();
    xSemaphoreTake(cb_lock, portMAX_DELAY);
    memset(&keyboard, 0, sizeof(keyboard));
    cb_writing_release(&draft);
    xSemaphoreGive(cb_lock);
    atomic_store(&writer_busy, false);
    return true;
}

bool cb_writer_tick(bool active, bool *close)
{
    *close = false;
    bool changed = false;
    if (!active) {
        if (running) {
            (void)save_draft(true, &changed);
            (void)stop();
        }
        if (!running) atomic_store(&writer_busy, false);
        return false;
    }
    if (!running) {
        start();
        changed = true;
    }
    xSemaphoreTake(cb_lock, portMAX_DELAY);
    enum writer_command action = command;
    command = NO_COMMAND;
    unsigned choice = selected;
    if (action == EXIT) exiting = true;
    bool shutting_down = cb_power_shutting_down();
    bool wants_exit = exiting || shutting_down;
    xSemaphoreGive(cb_lock);
    if (radio) {
        cb_keyboard_ble_snapshot_t latest = {0};
        cb_keyboard_ble_snapshot(&latest);
        if (!wants_exit && latest.state == CB_KEYBOARD_BLE_IDLE && !attempted_reconnect) {
            attempted_reconnect = true;
            if (latest.has_known_peer) (void)cb_keyboard_ble_reconnect();
        }
        if (!wants_exit) {
            if (action == SCAN) (void)cb_keyboard_ble_scan();
            if (action == CONNECT) (void)cb_keyboard_ble_connect(choice);
            if (action == FORGET) (void)cb_keyboard_ble_forget();
        }
        bool input = false;
        xSemaphoreTake(cb_lock, portMAX_DELAY);
        if (memcmp(&keyboard, &latest, sizeof(keyboard))) {
            if (keyboard.state == CB_KEYBOARD_BLE_CONNECTED && latest.state != CB_KEYBOARD_BLE_CONNECTED)
                cb_writing_release(&draft);
            if (latest.state == CB_KEYBOARD_BLE_CHOOSE && keyboard.state != latest.state) selected = 0;
            keyboard = latest;
            changed = true;
        }
        cb_keyboard_ble_report_t report;
        while (cb_keyboard_ble_take_report(&report)) {
            if (report.reset) cb_writing_release(&draft);
            if (report.reset) continue;
            bool manual_save;
            size_t cursor = draft.cursor;
            if (cb_writing_report(&draft, report.data, &manual_save)) {
                dirty = true;
                save_at = cb_now() + SAVE_DELAY_MS;
                changed = input = true;
            }
            if (draft.cursor != cursor) changed = input = true;
            save_now |= manual_save;
        }
        xSemaphoreGive(cb_lock);
        /* Text input is not navigation. Let the current waveform finish
         * while the panel worker publishes the newer revision. */
        if (input && !wants_exit) cb_pm_activity();
    }
    if (wants_exit) {
        if (save_draft(action == EXIT || shutting_down, &changed)) *close = stop();
        return changed;
    }
    (void)save_draft(false, &changed);
    return changed;
}
