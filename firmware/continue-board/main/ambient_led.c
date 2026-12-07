#include "app.h"
#include "action_dictation.h"
#include "ambient_led.h"
#include "hardware_diagnostics.h"
#include "hardware_diagnostics.generated.h"
#include "ambient_led_pattern.h"
#include "network_status.h"
#include "power_control.h"
#include "power_idle.h"
#include "driver/rmt_tx.h"
#include "freertos/task.h"

enum {
    BOOT_MS = 240,
    SHUTDOWN_MS = 200,
    SHUTDOWN_START_MS = 70,
    SHUTDOWN_WAIT_MS = 340
};

_Static_assert(HT_LED_COUNT == CB_AMBIENT_PIXELS, "V3 RGB chain length mismatch");

typedef struct {
    rmt_channel_handle_t channel;
    rmt_encoder_handle_t encoder;
    uint8_t frame[CB_AMBIENT_BYTES];
} ambient_driver_t;

static TaskHandle_t worker;
static atomic_bool boot_requested, wake_requested;
static atomic_uint wake_started;
static atomic_uint shutdown_request, shutdown_started, shutdown_completed;
static atomic_int displayed = CB_AMBIENT_OFF;
static atomic_uint diagnostic_request, diagnostic_sequence, diagnostic_color, diagnostic_deadline;
static atomic_bool diagnostic_interrupt;
static atomic_uint reading_level,reading_until;

void cb_ambient_set_reading(unsigned level){
    atomic_store(&reading_until,(uint32_t)cb_now()+45u*60u*1000u);
    atomic_store(&reading_level,level>2?2:level);
    if(worker)xTaskNotifyGive(worker);
}
unsigned cb_ambient_reading_level(void){
    return (int32_t)(atomic_load(&reading_until)-(uint32_t)cb_now())>0?atomic_load(&reading_level):0;
}

const char *cb_ambient_mode(void)
{
    int pattern = atomic_load(&displayed);
    switch (pattern) {
    case CB_AMBIENT_BOOT: return "boot";
    case CB_AMBIENT_SHUTDOWN: return "shutdown";
    case CB_AMBIENT_WAKE: return "wake";
    case CB_AMBIENT_DIAGNOSTIC: return "diagnostic";
    case CB_AMBIENT_READING:
    case CB_AMBIENT_READING_BRIGHT: return "reading";
    case CB_AMBIENT_FAULT: return "fault";
    case CB_AMBIENT_OFF: return "off";
    default: return "thinking";
    }
}

static bool send_pattern(ambient_driver_t *driver, int pattern)
{
    if (pattern == CB_AMBIENT_DIAGNOSTIC || pattern == CB_AMBIENT_READING || pattern == CB_AMBIENT_READING_BRIGHT) {
        uint32_t rgb = pattern==CB_AMBIENT_DIAGNOSTIC?atomic_load(&diagnostic_color):
            cb_ambient_diagnostic_rgb(0xffb06a,pattern==CB_AMBIENT_READING?52:100);
        const uint8_t grb[] = {rgb >> 8, rgb >> 16, rgb};
        for (unsigned i = 0; i < CB_AMBIENT_PIXELS; i++) memcpy(driver->frame + i * 3, grb, sizeof(grb));
    } else cb_ambient_render(driver->frame, pattern);
    if (rmt_enable(driver->channel) != ESP_OK) return false;
    const rmt_transmit_config_t transmit = {.flags.queue_nonblocking = 1};
    bool ok = rmt_transmit(driver->channel, driver->encoder, driver->frame,
                           sizeof(driver->frame), &transmit) == ESP_OK;
    if (ok) ok = rmt_tx_wait_all_done(driver->channel, 20) == ESP_OK;
    /* EOT is low. Give the always-powered pixels at least 1 ms to latch. */
    if (ok) vTaskDelay(pdMS_TO_TICKS(2));
    return rmt_disable(driver->channel) == ESP_OK && ok;
}

static bool show(ambient_driver_t *driver, int pattern)
{
    int previous = atomic_load(&displayed);
    if (previous == CB_AMBIENT_FAULT) return false;
    if (previous == pattern && pattern != CB_AMBIENT_DIAGNOSTIC) return true;
    if (send_pattern(driver, pattern)) {
        atomic_store(&displayed, pattern);
    } else {
        (void)send_pattern(driver, CB_AMBIENT_OFF);
        atomic_store(&displayed, CB_AMBIENT_FAULT);
        return false;
    }
    return true;
}

static bool init_driver(ambient_driver_t *driver)
{
    const rmt_tx_channel_config_t channel = {
        .gpio_num = HT_GPIO_RGB_DATA,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10000000,
        /* Five pixels use 120 symbols. Avoid a refill ISR mid-frame. */
        .mem_block_symbols = 128,
        .trans_queue_depth = 1
    };
    const rmt_bytes_encoder_config_t encoding = {
        .bit0 = {.level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9},
        .bit1 = {.level0 = 1, .duration0 = 8, .level1 = 0, .duration1 = 4},
        .flags.msb_first = 1
    };
    return rmt_new_tx_channel(&channel, &driver->channel) == ESP_OK &&
           rmt_new_bytes_encoder(&encoding, &driver->encoder) == ESP_OK &&
           send_pattern(driver, CB_AMBIENT_OFF);
}

static bool quiet(void)
{
    return !cb_safe || cb_record_active || cb_rec_pressed || cb_audio_unsaved ||
           cb_reconfiguring || cb_pm_standby_pending() || cb_power_shutting_down();
}

static int thinking_pattern(cb_ambient_thinking_t *thinking, uint32_t now)
{
    if (quiet() || !cb_wifi_ready)
        return cb_ambient_thinking(thinking, NULL, false, now);

    /* Use the current card and its real service state. Queueing, upload and
     * transcription can all leave ai_pending set without the model running. */
    if (xSemaphoreTake(cb_lock, 0) != pdTRUE) return CB_AMBIENT_OFF;
    cb_record_ui_t ui = cb_record_ui_snapshot_locked();
    bool online = cb_network_connection_state_locked() == CB_CONNECTION_ONLINE;
    bool dictation = ui.follow && ui.focused && !ui.failure && cb_action_dictation_waiting_locked(ui.id);
    xSemaphoreGive(cb_lock);
    return cb_ambient_thinking(thinking, ui.id, online && (dictation || cb_ambient_ai_running(&ui)), now);
}

bool cb_ambient_diagnostics_active(void)
{
    return atomic_load(&displayed) == CB_AMBIENT_DIAGNOSTIC;
}

void cb_ambient_interrupt_diagnostics(void)
{
    atomic_store(&diagnostic_interrupt, true);
    if (worker) xTaskNotifyGive(worker);
}

bool cb_ambient_apply_diagnostics(uint32_t rgb, uint32_t deadline)
{
    if (!worker || quiet() || cb_pm_standby() || atomic_load(&displayed) == CB_AMBIENT_FAULT) return false;
    atomic_store(&diagnostic_color, rgb);
    atomic_store(&diagnostic_deadline, deadline);
    unsigned sequence = atomic_fetch_add(&diagnostic_request, 1) + 1;
    xTaskNotifyGive(worker);
    uint32_t started = (uint32_t)cb_now();
    do {
        if (atomic_load(&diagnostic_sequence) == sequence) return true;
        if (atomic_load(&displayed) == CB_AMBIENT_FAULT) return false;
        vTaskDelay(pdMS_TO_TICKS(10));
    } while ((int32_t)(deadline - (uint32_t)cb_now()) > 0 && (uint32_t)cb_now() - started < 250);
    cb_ambient_interrupt_diagnostics();
    return false;
}

static void ambient_task(void *unused)
{
    (void)unused;
    ambient_driver_t driver = {0};
    if (!init_driver(&driver)) {
        if (driver.encoder) rmt_del_encoder(driver.encoder);
        if (driver.channel) rmt_del_channel(driver.channel);
        (void)cb_pin(HT_GPIO_RGB_DATA, 0);
        atomic_store(&displayed, CB_AMBIENT_FAULT);
    }

    cb_ambient_thinking_t thinking = {0};
    bool boot_seen = false, boot_lighting = false, wake_lighting = false;
    uint32_t boot_started = 0, wake_at = 0;
    unsigned seen_shutdown = 0, seen_diagnostic = 0;
    uint32_t test_until = 0;
    for (;;) {
        /* Keep the task handle valid for cue producers, including on a driver
         * fault, without polling or retrying a possibly stuck output. */
        if (atomic_load(&displayed) == CB_AMBIENT_FAULT) {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        const bool blocked = atomic_exchange(&diagnostic_interrupt, false) || quiet() || cb_pm_standby();
        if (atomic_exchange(&wake_requested, false)) {
            wake_at = atomic_load(&wake_started);
            wake_lighting = true;
        }
        const uint32_t now = (uint32_t)cb_now();
        if (blocked || now - wake_at >= CB_AMBIENT_WAKE_MS) wake_lighting = false;
        unsigned test = atomic_load(&diagnostic_request);
        if (test_until && (blocked || (int32_t)(test_until - now) <= 0)) {
            show(&driver, CB_AMBIENT_OFF);
            test_until = 0;
            xSemaphoreTake(cb_lock, portMAX_DELAY);
            cb_panel_diagnostics_changed_locked();
            xSemaphoreGive(cb_lock);
        }
        if (test != seen_diagnostic) {
            seen_diagnostic = test;
            if (!blocked && (int32_t)(atomic_load(&diagnostic_deadline) - now) > 0) {
                bool lit = atomic_load(&diagnostic_color) != 0;
                if (!lit || !test_until) test_until = lit ? now + CB_HARDWARE_DIAGNOSTICS_LIGHT_TIMEOUT_MS - 75 : 0;
                if (show(&driver, lit ? CB_AMBIENT_DIAGNOSTIC : CB_AMBIENT_OFF))
                    atomic_store(&diagnostic_sequence, test);
            }
        }
        if (cb_ambient_diagnostics_active()) {
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(25));
            continue;
        }
        unsigned request = atomic_load(&shutdown_request);
        if (request != seen_shutdown) {
            seen_shutdown = request;
            boot_lighting = false;
            uint32_t requested_at = atomic_load(&shutdown_started);
            if (cb_power_shutting_down() && cb_safe && (uint32_t)(now - requested_at) < SHUTDOWN_START_MS) {
                show(&driver, CB_AMBIENT_SHUTDOWN);
                vTaskDelay(pdMS_TO_TICKS(SHUTDOWN_MS));
            }
            show(&driver, CB_AMBIENT_OFF);
            atomic_store(&shutdown_completed, request);
        } else {
            if (!boot_seen && atomic_load(&boot_requested)) {
                boot_seen = true;
                boot_lighting = true;
                boot_started = now;
            }
            if (boot_lighting && (quiet() || now - boot_started >= BOOT_MS)) boot_lighting = false;
            int pattern = CB_AMBIENT_OFF;
            if (boot_lighting) pattern = CB_AMBIENT_BOOT;
            else if (wake_lighting) pattern = CB_AMBIENT_WAKE;
            else {
                unsigned lamp=blocked?0:cb_ambient_reading_level();
                pattern=lamp==2?CB_AMBIENT_READING_BRIGHT:lamp?CB_AMBIENT_READING:thinking_pattern(&thinking,now);
            }
            show(&driver, pattern);
        }
        int current=atomic_load(&displayed);
        bool animated=current!=CB_AMBIENT_OFF&&current!=CB_AMBIENT_READING&&current!=CB_AMBIENT_READING_BRIGHT;
        bool connected = cb_wifi_ready && !cb_pm_standby_pending();
        unsigned delay = animated ? 25 : (connected ? 100 : 1000);
        if (wake_lighting && now - wake_at + delay > CB_AMBIENT_WAKE_MS)
            delay = CB_AMBIENT_WAKE_MS - (now - wake_at);
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(delay));
    }
}

void cb_ambient_start(void)
{
    if (!worker && xTaskCreatePinnedToCore(ambient_task, "cb_ambient", 3072, NULL, 2, &worker, 0) != pdPASS)
        atomic_store(&displayed, CB_AMBIENT_FAULT);
}

void cb_ambient_boot(void)
{
    if (worker && atomic_load(&displayed) != CB_AMBIENT_FAULT && !atomic_exchange(&boot_requested, true))
        xTaskNotifyGive(worker);
}

void cb_ambient_wake(void)
{
    if (!worker || quiet() || atomic_load(&displayed) == CB_AMBIENT_FAULT) return;
    atomic_store(&wake_started, (uint32_t)cb_now());
    atomic_store(&wake_requested, true);
    xTaskNotifyGive(worker);
}

void cb_ambient_shutdown(void)
{
    if (!worker || atomic_load(&displayed) == CB_AMBIENT_FAULT) return;
    uint32_t started = (uint32_t)cb_now();
    atomic_store(&shutdown_started, started);
    unsigned request = atomic_fetch_add(&shutdown_request, 1) + 1;
    xTaskNotifyGive(worker);
    while (atomic_load(&shutdown_completed) != request && (uint32_t)cb_now() - started < SHUTDOWN_WAIT_MS)
        vTaskDelay(pdMS_TO_TICKS(5));
}
