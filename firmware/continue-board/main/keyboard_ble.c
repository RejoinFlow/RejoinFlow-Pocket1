#include "keyboard_ble.h"

#include <string.h>

#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/ble_sm.h"
#include "host/ble_store.h"
#include "nimble/hci_common.h"
#include "nimble/nimble_port.h"
#include "nvs.h"
#include "sdkconfig.h"

enum {
    HID_SERVICE = 0x1812,
    HID_REPORT_MAP = 0x2a4b,
    HID_REPORT = 0x2a4d,
    HID_PROTOCOL_MODE = 0x2a4e,
    HID_BOOT_KEYBOARD_INPUT = 0x2a22,
    HID_REPORT_REFERENCE = 0x2908,
    CLIENT_CONFIGURATION = 0x2902,
    KEYBOARD_APPEARANCE = 0x03c1,
    MAX_INPUT_REPORTS = 8,
    REPORT_QUEUE_SIZE = 32,
    SCAN_MS = 6500,
    CONNECT_MS = 8000,
};

typedef enum { CMD_NONE, CMD_SCAN, CMD_CONNECT, CMD_RECONNECT, CMD_FORGET } command_t;

typedef struct {
    uint16_t value;
    uint16_t end;
    bool boot;
} input_char_t;

// The host task owns radio and discovery state. The lock only protects data
// exchanged with the board worker and is never held across a NimBLE call.
static portMUX_TYPE shared_lock = portMUX_INITIALIZER_UNLOCKED;
static cb_keyboard_ble_snapshot_t snapshot;
static cb_keyboard_ble_report_t reports[REPORT_QUEUE_SIZE];
static unsigned report_head, report_count;
static bool stopping, running, host_stopped, executing_command;
static command_t pending_command;
static unsigned pending_index;
static struct ble_npl_event command_event;
static StaticSemaphore_t host_exit_storage;
static SemaphoreHandle_t host_exit;

static ble_addr_t candidates[CB_KEYBOARD_BLE_MAX_PEERS], known_peer;
static bool synced, known, reconnecting, failed, discovery_started, forgetting;
static uint8_t own_addr_type;
static uint16_t connection = BLE_HS_CONN_HANDLE_NONE;
static uint16_t service_start, service_end, protocol_mode, report_map;
static input_char_t input_chars[MAX_INPUT_REPORTS];
static unsigned input_count, input_index;
static uint16_t input_handle, reference_handle, notify_handle;
static uint8_t keyboard_report_id;
static uint8_t map_bytes[512];
static uint16_t map_size;

void ble_store_config_init(void);
static int gap_event(struct ble_gap_event *event, void *arg);
static int descriptor_found(uint16_t conn, const struct ble_gatt_error *error, uint16_t value,
                            const struct ble_gatt_dsc *descriptor, void *arg);
static void next_input(void);

static bool is_stopping(void)
{
    portENTER_CRITICAL(&shared_lock);
    bool result = stopping;
    portEXIT_CRITICAL(&shared_lock);
    return result;
}

static void set_state(cb_keyboard_ble_state_t state)
{
    portENTER_CRITICAL(&shared_lock);
    snapshot.state = state;
    snapshot.has_passkey = false;
    snapshot.passkey = 0;
    portEXIT_CRITICAL(&shared_lock);
}

static void set_known(bool value)
{
    known = value;
    portENTER_CRITICAL(&shared_lock);
    snapshot.has_known_peer = value;
    portEXIT_CRITICAL(&shared_lock);
}

static bool queue_report(const cb_keyboard_ble_report_t *report)
{
    portENTER_CRITICAL(&shared_lock);
    // Leave room for the synthetic release following a disconnect or overflow.
    bool room = report_count < REPORT_QUEUE_SIZE - 1;
    if (room) {
        reports[(report_head + report_count) % REPORT_QUEUE_SIZE] = *report;
        ++report_count;
    }
    portEXIT_CRITICAL(&shared_lock);
    return room;
}

static void release_keys(void)
{
    const cb_keyboard_ble_report_t reset = { .reset = true };
    portENTER_CRITICAL(&shared_lock);
    unsigned tail = (report_head + report_count) % REPORT_QUEUE_SIZE;
    unsigned previous = (tail + REPORT_QUEUE_SIZE - 1) % REPORT_QUEUE_SIZE;
    if ((!report_count || !reports[previous].reset) && report_count < REPORT_QUEUE_SIZE) {
        reports[tail] = reset;
        ++report_count;
    }
    portEXIT_CRITICAL(&shared_lock);
}

static bool stable_address(const ble_addr_t *addr)
{
    return addr->type == BLE_ADDR_PUBLIC || BLE_ADDR_IS_STATIC(addr);
}

static ble_addr_t identity_address(ble_addr_t addr)
{
    if (addr.type == BLE_ADDR_PUBLIC_ID || addr.type == BLE_ADDR_RANDOM_ID) {
        addr.type -= BLE_ADDR_PUBLIC_ID;
    }
    return addr;
}

static bool has_bond(const ble_addr_t *peer)
{
    const struct ble_store_key_sec key = { .peer_addr = *peer };
    struct ble_store_value_sec value;
    return ble_store_read_peer_sec(&key, &value) == 0 && value.ltk_present;
}

static void load_known(void)
{
    set_known(false);
    nvs_handle_t nvs;
    if (nvs_open("cbkeyboard", NVS_READONLY, &nvs) != ESP_OK) return;
    size_t size = sizeof(known_peer);
    esp_err_t error = nvs_get_blob(nvs, "peer", &known_peer, &size);
    nvs_close(nvs);
    if (error == ESP_OK && size == sizeof(known_peer) && stable_address(&known_peer) && has_bond(&known_peer)) {
        set_known(true);
    }
}

static bool write_known(const ble_addr_t *peer)
{
    nvs_handle_t nvs;
    if (nvs_open("cbkeyboard", NVS_READWRITE, &nvs) != ESP_OK) return false;
    esp_err_t error = peer ? nvs_set_blob(nvs, "peer", peer, sizeof(*peer)) : nvs_erase_key(nvs, "peer");
    if (error == ESP_ERR_NVS_NOT_FOUND && !peer) error = ESP_OK;
    if (error == ESP_OK) error = nvs_commit(nvs);
    nvs_close(nvs);
    return error == ESP_OK;
}

static void forget_known(void)
{
    if (ble_gap_unpair(&known_peer) && has_bond(&known_peer)) {
        set_state(CB_KEYBOARD_BLE_ERROR);
        return;
    }
    // A stale marker cannot authorize a connection once the LTK is removed.
    set_known(false);
    set_state(write_known(NULL) ? CB_KEYBOARD_BLE_IDLE : CB_KEYBOARD_BLE_ERROR);
}

static bool current_connection(uint16_t conn)
{
    return conn == connection && connection != BLE_HS_CONN_HANDLE_NONE && !failed && !forgetting && !is_stopping();
}

static void connection_error(void)
{
    failed = true;
    input_handle = 0;
    set_state(CB_KEYBOARD_BLE_ERROR);
    if (connection != BLE_HS_CONN_HANDLE_NONE) {
        (void)ble_gap_terminate(connection, BLE_ERR_REM_USER_CONN_TERM);
    }
}

static int subscribed(uint16_t conn, const struct ble_gatt_error *error,
                      struct ble_gatt_attr *attribute, void *arg)
{
    (void)attribute;
    (void)arg;
    if (!current_connection(conn)) return 0;
    struct ble_gap_conn_desc desc;
    if (error->status || ble_gap_conn_find(conn, &desc) || !desc.sec_state.encrypted) {
        connection_error();
        return 0;
    }
    ble_addr_t identity = identity_address(desc.peer_id_addr);
    if (reconnecting && (!desc.sec_state.bonded || ble_addr_cmp(&identity, &known_peer))) {
        connection_error();
        return 0;
    }
    if (desc.sec_state.bonded && stable_address(&identity) && has_bond(&identity) &&
        (!known || ble_addr_cmp(&identity, &known_peer)) && write_known(&identity)) {
        if (known) (void)ble_gap_unpair(&known_peer);
        known_peer = identity;
        set_known(true);
    }
    input_handle = input_chars[input_index - 1].value;
    set_state(CB_KEYBOARD_BLE_CONNECTED);
    return 0;
}

static void subscribe_input(void)
{
    const uint8_t enable_notification[2] = { 1, 0 };
    if (ble_gattc_write_flat(connection, notify_handle, enable_notification,
                            sizeof(enable_notification), subscribed, NULL)) {
        connection_error();
    }
}

// Match the ordinary modifier byte, reserved byte and six-key array in a HID
// Keyboard Application report. An arbitrary eight-byte mouse or vendor report
// does not satisfy this layout.
static bool standard_keyboard_report(const uint8_t *map, size_t length, uint8_t *report_id)
{
    unsigned usage_page = 0, usage = 0, size = 0, count = 0, id = 0;
    unsigned keyboard_depth = 0, depth = 0, width = 0;
    bool keyboard = false;
    for (size_t offset = 0; offset < length;) {
        uint8_t item = map[offset++];
        if (item == 0xfe) return false;
        unsigned bytes = item & 3;
        if (bytes == 3) bytes = 4;
        if (bytes > length - offset) return false;
        uint32_t value = 0;
        for (unsigned i = 0; i < bytes; ++i) value |= (uint32_t)map[offset++] << (8 * i);
        switch (item & 0xfc) {
        case 0x04: usage_page = value; break;
        case 0x08: usage = value; break;
        case 0x74: size = value; break;
        case 0x84:
            if (value == 0 || value > UINT8_MAX || (keyboard && width && id != value)) return false;
            id = value;
            break;
        case 0x94: count = value; break;
        case 0xa4:
        case 0xb4: return false; // Global Push and Pop are outside this report subset.
        case 0xa0:
            ++depth;
            if (!keyboard && value == 1 && usage_page == 1 && usage == 6) {
                keyboard_depth = depth;
                keyboard = true;
            }
            usage = 0;
            break;
        case 0xc0:
            if (!depth) return false;
            if (keyboard && depth == keyboard_depth) {
                if (width != 64) return false;
                *report_id = (uint8_t)id;
                return true;
            }
            --depth;
            break;
        case 0x80:
            if (keyboard) {
                if (width == 0 && size == 1 && count == 8 && (value & 3) == 2 && usage_page == 7) {
                    width = 8;
                } else if (width == 8 && (value & 1) &&
                           ((size == 8 && count == 1) || (size == 1 && count == 8))) {
                    width = 16;
                } else if (width == 16 && size == 8 && count == 6 && (value & 3) == 0 && usage_page == 7) {
                    width = 64;
                } else {
                    return false;
                }
            }
            usage = 0;
            break;
        default:
            if ((item & 0x0c) == 0) usage = 0;
            break;
        }
    }
    return false;
}

static int report_map_read(uint16_t conn, const struct ble_gatt_error *error,
                           struct ble_gatt_attr *attribute, void *arg)
{
    (void)arg;
    if (!current_connection(conn)) return BLE_HS_EDONE;
    if (error->status == BLE_HS_EDONE) {
        if (standard_keyboard_report(map_bytes, map_size, &keyboard_report_id)) {
            input_index = 0;
            next_input();
        } else {
            connection_error();
        }
        return 0;
    }
    uint16_t received;
    if (error->status || !attribute || !attribute->om || attribute->offset != map_size ||
        ble_hs_mbuf_to_flat(attribute->om, map_bytes + map_size, sizeof(map_bytes) - map_size, &received)) {
        connection_error();
        return BLE_HS_EDONE;
    }
    map_size += received;
    return 0;
}

static void discover_report_map(void)
{
    protocol_mode = 0;
    map_size = 0;
    if (!report_map || ble_gattc_read_long(connection, report_map, 0, report_map_read, NULL)) {
        connection_error();
    }
}

static int reference_read(uint16_t conn, const struct ble_gatt_error *error,
                          struct ble_gatt_attr *attribute, void *arg)
{
    (void)arg;
    if (!current_connection(conn)) return 0;
    uint8_t reference[2];
    uint16_t length;
    if (!error->status && attribute && attribute->om &&
        !ble_hs_mbuf_to_flat(attribute->om, reference, sizeof(reference), &length) &&
        length == sizeof(reference) && reference[0] == keyboard_report_id && reference[1] == 1) {
        subscribe_input();
    } else {
        next_input();
    }
    return 0;
}

static int descriptor_found(uint16_t conn, const struct ble_gatt_error *error, uint16_t value,
                            const struct ble_gatt_dsc *descriptor, void *arg)
{
    (void)value;
    (void)arg;
    if (!current_connection(conn)) return BLE_HS_EDONE;
    if (!error->status && descriptor) {
        if (!ble_uuid_cmp(&descriptor->uuid.u, BLE_UUID16_DECLARE(CLIENT_CONFIGURATION))) {
            notify_handle = descriptor->handle;
        } else if (!ble_uuid_cmp(&descriptor->uuid.u, BLE_UUID16_DECLARE(HID_REPORT_REFERENCE))) {
            reference_handle = descriptor->handle;
        }
        return 0;
    }
    if (error->status == BLE_HS_EDONE && notify_handle) {
        if (input_chars[input_index - 1].boot) {
            uint8_t boot = 0;
            if (!ble_gattc_write_no_rsp_flat(conn, protocol_mode, &boot, sizeof(boot))) {
                subscribe_input();
                return 0;
            }
        } else if (reference_handle && !ble_gattc_read(conn, reference_handle, reference_read, NULL)) {
            return 0;
        }
    }
    next_input();
    return 0;
}

static void next_input(void)
{
    while (input_index < input_count) {
        const input_char_t *input = &input_chars[input_index++];
        if (input->boot != (protocol_mode != 0) || input->value >= input->end) continue;
        reference_handle = 0;
        notify_handle = 0;
        if (!ble_gattc_disc_all_dscs(connection, input->value, input->end, descriptor_found, NULL)) return;
    }
    if (protocol_mode) discover_report_map();
    else connection_error();
}

static int characteristic_found(uint16_t conn, const struct ble_gatt_error *error,
                                const struct ble_gatt_chr *characteristic, void *arg)
{
    (void)arg;
    if (!current_connection(conn)) return BLE_HS_EDONE;
    if (error->status == BLE_HS_EDONE) {
        if (protocol_mode) next_input();
        else discover_report_map();
        return 0;
    }
    if (error->status || !characteristic) {
        connection_error();
        return BLE_HS_EDONE;
    }
    if (input_count && input_chars[input_count - 1].end == service_end) {
        input_chars[input_count - 1].end = characteristic->def_handle - 1;
    }
    const ble_uuid_t *uuid = &characteristic->uuid.u;
    if (!ble_uuid_cmp(uuid, BLE_UUID16_DECLARE(HID_PROTOCOL_MODE)) &&
        (characteristic->properties & BLE_GATT_CHR_F_WRITE_NO_RSP)) {
        protocol_mode = characteristic->val_handle;
    } else if (!ble_uuid_cmp(uuid, BLE_UUID16_DECLARE(HID_REPORT_MAP))) {
        report_map = characteristic->val_handle;
    } else if ((characteristic->properties & BLE_GATT_CHR_F_NOTIFY) && input_count < MAX_INPUT_REPORTS) {
        bool boot = !ble_uuid_cmp(uuid, BLE_UUID16_DECLARE(HID_BOOT_KEYBOARD_INPUT));
        if (boot || !ble_uuid_cmp(uuid, BLE_UUID16_DECLARE(HID_REPORT))) {
            input_chars[input_count++] = (input_char_t){ characteristic->val_handle, service_end, boot };
        }
    }
    return 0;
}

static int service_found(uint16_t conn, const struct ble_gatt_error *error,
                         const struct ble_gatt_svc *service, void *arg)
{
    (void)arg;
    if (!current_connection(conn)) return BLE_HS_EDONE;
    if (!error->status && service && !service_start) {
        service_start = service->start_handle;
        service_end = service->end_handle;
    } else if (error->status && (error->status != BLE_HS_EDONE || !service_start ||
               ble_gattc_disc_all_chrs(conn, service_start, service_end, characteristic_found, NULL))) {
        connection_error();
    }
    return 0;
}

static void open_connection(const ble_addr_t *addr, bool resume)
{
    reconnecting = resume;
    failed = discovery_started = forgetting = false;
    service_start = service_end = protocol_mode = report_map = input_handle = 0;
    input_count = input_index = 0;
    set_state(CB_KEYBOARD_BLE_CONNECTING);
    if (ble_gap_connect(own_addr_type, addr, CONNECT_MS, NULL, gap_event, NULL)) connection_error();
}

static bool hid_advertisement(const struct ble_hs_adv_fields *fields)
{
    if (fields->appearance_is_present && fields->appearance == KEYBOARD_APPEARANCE) return true;
    for (unsigned i = 0; i < fields->num_uuids16; ++i) {
        if (fields->uuids16[i].value == HID_SERVICE) return true;
    }
    return false;
}

static void discovered(const struct ble_gap_disc_desc *disc)
{
    if (disc->event_type != BLE_HCI_ADV_RPT_EVTYPE_ADV_IND &&
        disc->event_type != BLE_HCI_ADV_RPT_EVTYPE_SCAN_RSP) return;
    struct ble_hs_adv_fields fields;
    if (ble_hs_adv_parse_fields(&fields, disc->data, disc->length_data)) return;
    const bool hid = hid_advertisement(&fields);
    portENTER_CRITICAL(&shared_lock);
    unsigned index = 0;
    for (; index < snapshot.count; ++index) {
        if (!ble_addr_cmp(&candidates[index], &disc->addr)) break;
    }
    if (index == snapshot.count && hid && index < CB_KEYBOARD_BLE_MAX_PEERS) {
        candidates[index] = disc->addr;
        // Fallback remains recognizable if the keyboard publishes no name.
        const char hex[] = "0123456789ABCDEF";
        char *name = snapshot.names[index];
        memcpy(name, "BLE HID ", sizeof("BLE HID ") - 1);
        name[8] = hex[disc->addr.val[1] >> 4];
        name[9] = hex[disc->addr.val[1] & 15];
        name[10] = hex[disc->addr.val[0] >> 4];
        name[11] = hex[disc->addr.val[0] & 15];
        ++snapshot.count;
    }
    if (index < snapshot.count && fields.name_len) {
        unsigned length = fields.name_len;
        if (length >= CB_KEYBOARD_BLE_NAME_BYTES) length = CB_KEYBOARD_BLE_NAME_BYTES - 1;
        for (unsigned i = 0; i < length; ++i) {
            unsigned char ch = fields.name[i];
            snapshot.names[index][i] = ch >= 32 && ch < 127 ? (char)ch : '?';
        }
        snapshot.names[index][length] = '\0';
    }
    portEXIT_CRITICAL(&shared_lock);
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    if (is_stopping()) return 0;
    switch (event->type) {
    case BLE_GAP_EVENT_DISC:
        discovered(&event->disc);
        break;
    case BLE_GAP_EVENT_DISC_COMPLETE:
        set_state(snapshot.count ? CB_KEYBOARD_BLE_CHOOSE : CB_KEYBOARD_BLE_IDLE);
        break;
    case BLE_GAP_EVENT_CONNECT: {
        if (event->connect.status) {
            connection_error();
            break;
        }
        connection = event->connect.conn_handle;
        if (reconnecting) {
            struct ble_gap_conn_desc desc;
            if (ble_gap_conn_find(connection, &desc)) {
                connection_error();
                break;
            }
            ble_addr_t identity = identity_address(desc.peer_id_addr);
            if (ble_addr_cmp(&identity, &known_peer) || !has_bond(&known_peer)) {
                connection_error();
                break;
            }
        }
        set_state(CB_KEYBOARD_BLE_PAIRING);
        int error = ble_gap_security_initiate(connection);
        if (error && error != BLE_HS_EALREADY) connection_error();
        break;
    }
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (current_connection(event->passkey.conn_handle) && !reconnecting &&
            event->passkey.params.action == BLE_SM_IOACT_DISP) {
            struct ble_sm_io io = { .action = BLE_SM_IOACT_DISP, .passkey = esp_random() % 1000000 };
            portENTER_CRITICAL(&shared_lock);
            snapshot.has_passkey = true;
            snapshot.passkey = io.passkey;
            portEXIT_CRITICAL(&shared_lock);
            if (ble_sm_inject_io(connection, &io)) connection_error();
        } else {
            connection_error();
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        connection_error();
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    case BLE_GAP_EVENT_ENC_CHANGE: {
        if (!current_connection(event->enc_change.conn_handle)) break;
        struct ble_gap_conn_desc desc;
        if (event->enc_change.status || ble_gap_conn_find(connection, &desc) || !desc.sec_state.encrypted) {
            connection_error();
        } else if (!discovery_started) {
            discovery_started = true;
            set_state(CB_KEYBOARD_BLE_CONNECTING);
            if (ble_gattc_disc_svc_by_uuid(connection, BLE_UUID16_DECLARE(HID_SERVICE), service_found, NULL)) {
                connection_error();
            }
        }
        break;
    }
    case BLE_GAP_EVENT_NOTIFY_RX: {
        if (!current_connection(event->notify_rx.conn_handle) || !input_handle ||
            event->notify_rx.attr_handle != input_handle) break;
        cb_keyboard_ble_report_t report = { 0 };
        uint16_t length;
        if (!event->notify_rx.om ||
            ble_hs_mbuf_to_flat(event->notify_rx.om, report.data, sizeof(report.data), &length) ||
            length != sizeof(report.data) || !queue_report(&report)) {
            release_keys();
            connection_error();
        }
        break;
    }
    case BLE_GAP_EVENT_DISCONNECT:
        if (event->disconnect.conn.conn_handle != connection) break;
        connection = BLE_HS_CONN_HANDLE_NONE;
        input_handle = 0;
        release_keys();
        if (forgetting) {
            forgetting = false;
            forget_known();
        } else {
            set_state(failed ? CB_KEYBOARD_BLE_ERROR : CB_KEYBOARD_BLE_IDLE);
        }
        failed = false;
        break;
    default:
        break;
    }
    return 0;
}

static void host_command(struct ble_npl_event *event)
{
    (void)event;
    portENTER_CRITICAL(&shared_lock);
    command_t command = pending_command;
    unsigned index = pending_index;
    pending_command = CMD_NONE;
    bool dispatch = !stopping && synced && !forgetting &&
                    (connection == BLE_HS_CONN_HANDLE_NONE || command == CMD_FORGET);
    executing_command = dispatch;
    portEXIT_CRITICAL(&shared_lock);
    if (!dispatch) return;
    if (command == CMD_SCAN) {
        portENTER_CRITICAL(&shared_lock);
        snapshot.count = 0;
        memset(snapshot.names, 0, sizeof(snapshot.names));
        portEXIT_CRITICAL(&shared_lock);
        // Active scanning retrieves the name when it only appears in a scan
        // response. Both the advertisement and response can update a row.
        const struct ble_gap_disc_params parameters = { 0 };
        set_state(CB_KEYBOARD_BLE_SCANNING);
        if (ble_gap_disc(own_addr_type, SCAN_MS, &parameters, gap_event, NULL)) set_state(CB_KEYBOARD_BLE_ERROR);
    } else if (command == CMD_CONNECT) {
        open_connection(&candidates[index], false);
    } else if (command == CMD_RECONNECT && known) {
        // LE Create Connection takes the public/static random identity type.
        // The controller can match the peer's RPA through its restored IRK.
        open_connection(&known_peer, true);
    } else if (command == CMD_FORGET && known) {
        if (connection != BLE_HS_CONN_HANDLE_NONE) {
            forgetting = true;
            if (ble_gap_terminate(connection, BLE_ERR_REM_USER_CONN_TERM)) {
                forgetting = false;
                connection_error();
            }
        } else {
            forget_known();
        }
    }
    portENTER_CRITICAL(&shared_lock);
    executing_command = false;
    portEXIT_CRITICAL(&shared_lock);
}

static void on_reset(int reason)
{
    (void)reason;
    synced = forgetting = reconnecting = failed = discovery_started = false;
    connection = BLE_HS_CONN_HANDLE_NONE;
    input_handle = 0;
    release_keys();
    set_state(CB_KEYBOARD_BLE_ERROR);
}

static void on_sync(void)
{
    if (is_stopping()) return;
    if (ble_hs_id_infer_auto(0, &own_addr_type)) {
        set_state(CB_KEYBOARD_BLE_ERROR);
        return;
    }
    synced = true;
    load_known();
    set_state(CB_KEYBOARD_BLE_IDLE);
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    xSemaphoreGive(host_exit);
    vTaskDelete(NULL);
}

bool cb_keyboard_ble_start(void)
{
    if (running) return !is_stopping();
    host_exit = xSemaphoreCreateBinaryStatic(&host_exit_storage);
    portENTER_CRITICAL(&shared_lock);
    snapshot = (cb_keyboard_ble_snapshot_t){ .state = CB_KEYBOARD_BLE_STARTING };
    stopping = false;
    executing_command = false;
    pending_command = CMD_NONE;
    report_head = report_count = 0;
    portEXIT_CRITICAL(&shared_lock);
    host_stopped = synced = known = failed = false;
    connection = BLE_HS_CONN_HANDLE_NONE;
    if (nimble_port_init() != ESP_OK) {
        set_state(CB_KEYBOARD_BLE_ERROR);
        return false;
    }
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_store_config_init();
    ble_npl_event_init(&command_event, host_command, NULL);
    if (xTaskCreatePinnedToCore(host_task, "keyboard_ble", NIMBLE_HS_STACK_SIZE,
                                NULL, configMAX_PRIORITIES - 4, NULL, NIMBLE_CORE) != pdPASS) {
        ble_npl_event_deinit(&command_event);
        (void)nimble_port_deinit();
        set_state(CB_KEYBOARD_BLE_ERROR);
        return false;
    }
    running = true;
    return true;
}

bool cb_keyboard_ble_stop(void)
{
    if (!running) {
        set_state(CB_KEYBOARD_BLE_STOPPED);
        return true;
    }
    portENTER_CRITICAL(&shared_lock);
    stopping = true;
    pending_command = CMD_NONE;
    portEXIT_CRITICAL(&shared_lock);
    if (!host_stopped) {
        if (nimble_port_stop()) return false;
        xSemaphoreTake(host_exit, portMAX_DELAY);
        host_stopped = true;
        ble_npl_event_deinit(&command_event);
    }
    if (nimble_port_deinit() != ESP_OK) return false;
    running = false;
    release_keys();
    set_state(CB_KEYBOARD_BLE_STOPPED);
    return true;
}

static bool enqueue_command(command_t command, unsigned index)
{
    portENTER_CRITICAL(&shared_lock);
    cb_keyboard_ble_state_t state = snapshot.state;
    bool idle = state == CB_KEYBOARD_BLE_IDLE || state == CB_KEYBOARD_BLE_ERROR || state == CB_KEYBOARD_BLE_CHOOSE;
    bool can_forget = command == CMD_FORGET && state == CB_KEYBOARD_BLE_CONNECTED;
    bool allowed = running && !stopping && !pending_command && !executing_command && (idle || can_forget) &&
                   (command != CMD_CONNECT || (state == CB_KEYBOARD_BLE_CHOOSE && index < snapshot.count)) &&
                   ((command != CMD_RECONNECT && command != CMD_FORGET) || snapshot.has_known_peer);
    if (allowed) {
        pending_command = command;
        pending_index = index;
    }
    portEXIT_CRITICAL(&shared_lock);
    if (allowed) ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &command_event);
    return allowed;
}

bool cb_keyboard_ble_scan(void) { return enqueue_command(CMD_SCAN, 0); }
bool cb_keyboard_ble_connect(unsigned index) { return enqueue_command(CMD_CONNECT, index); }
bool cb_keyboard_ble_reconnect(void) { return enqueue_command(CMD_RECONNECT, 0); }
bool cb_keyboard_ble_forget(void) { return enqueue_command(CMD_FORGET, 0); }

void cb_keyboard_ble_snapshot(cb_keyboard_ble_snapshot_t *out)
{
    portENTER_CRITICAL(&shared_lock);
    *out = snapshot;
    portEXIT_CRITICAL(&shared_lock);
}

bool cb_keyboard_ble_take_report(cb_keyboard_ble_report_t *out)
{
    portENTER_CRITICAL(&shared_lock);
    bool available = report_count > 0;
    if (available) {
        *out = reports[report_head];
        report_head = (report_head + 1) % REPORT_QUEUE_SIZE;
        --report_count;
    }
    portEXIT_CRITICAL(&shared_lock);
    return available;
}
