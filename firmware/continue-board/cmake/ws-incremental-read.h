/* Included inside the generated ESP-IDF 5.5.4 WebSocket transport. */
#include <limits.h>

static int ws_read_header_to(transport_ws_t *ws, unsigned length, int timeout_ms)
{
    ws_transport_frame_state_t *frame = &ws->frame_state;
    while (frame->header_used < length) {
        int n = esp_transport_read_internal(ws, (char *)frame->header + frame->header_used,
                                            (int)(length - frame->header_used), timeout_ms);
        if (n <= 0) {
            if (n < 0) {
                frame->header_used = 0;
            }
            return n;
        }
        frame->header_used += (unsigned)n;
    }
    return 1;
}

static int ws_read_header(transport_ws_t *ws, int timeout_ms)
{
    ws_transport_frame_state_t *frame = &ws->frame_state;
    frame->header_received = false;
    int result = ws_read_header_to(ws, 2, timeout_ms);
    if (result <= 0) {
        return result;
    }

    const uint8_t *header = frame->header;
    unsigned length_code = header[1] & 0x7f;
    unsigned extension = length_code == WS_SIZE16 ? 2 : length_code == WS_SIZE64 ? 8 : 0;
    bool masked = (header[1] & WS_MASK) != 0;
    result = ws_read_header_to(ws, 2 + extension + (masked ? 4 : 0), timeout_ms);
    if (result <= 0) {
        return result;
    }
    frame->header_used = 0;

    uint64_t payload = extension ? 0 : length_code;
    for (unsigned i = 0; i < extension; ++i) {
        payload = (payload << 8) | header[2 + i];
    }
    bool fin = (header[0] & WS_FIN) != 0;
    unsigned opcode = header[0] & 0x0f;
    if (payload > INT_MAX ||
        ((opcode & WS_OPCODE_CONTROL_FRAME) &&
         (!fin || payload > WS_TRANSPORT_MAX_CONTROL_FRAME_BUFFER_LEN || (opcode == WS_OPCODE_CLOSE && payload == 1)))) {
        return -1;
    }
    frame->opcode = opcode;
    frame->fin = fin;
    frame->payload_len = frame->bytes_remaining = (int)payload;
    memset(frame->mask_key, 0, sizeof(frame->mask_key));
    if (masked) {
        memcpy(frame->mask_key, header + 2 + extension, sizeof(frame->mask_key));
    }
    frame->header_received = true;
    return 1;  /* Includes zero-length frames, separately from a read timeout. */
}

static int ws_read_payload(transport_ws_t *ws, char *buffer, int len, int timeout_ms)
{
    ws_transport_frame_state_t *frame = &ws->frame_state;
    int requested = len < frame->bytes_remaining ? len : frame->bytes_remaining;
    if (requested <= 0) {
        return 0;
    }
    int n = esp_transport_read_internal(ws, buffer, requested, timeout_ms);
    if (n < 0) {
        frame->bytes_remaining = 0;
    }
    if (n <= 0) {
        return n;  /* A timeout retains the exact payload offset. */
    }
    int offset = frame->payload_len - frame->bytes_remaining;
    for (int i = 0; i < n; ++i) {
        buffer[i] ^= frame->mask_key[(offset + i) % 4];
    }
    frame->bytes_remaining -= n;
    return n;
}

static int ws_read(esp_transport_handle_t t, char *buffer, int len, int timeout_ms)
{
    transport_ws_t *ws = esp_transport_get_context_data(t);
    ws_transport_frame_state_t *frame = &ws->frame_state;
    if (!frame->bytes_remaining) {
        int result = ws_read_header(ws, timeout_ms);
        if (result <= 0) {
            return result;
        }
    }

    if (!(frame->opcode & WS_OPCODE_CONTROL_FRAME) || ws->propagate_control_frames) {
        return ws_read_payload(ws, buffer, len, timeout_ms);
    }

    /* A control frame can be fragmented at the TLS level. Respond once all
     * of its payload is present. Storage is aligned for the SDK close code. */
    char *control = (char *)frame->control;
    int n = ws_read_payload(ws, control + frame->payload_len - frame->bytes_remaining,
                            frame->bytes_remaining, timeout_ms);
    if (n < 0) {
        return n;
    }
    if (frame->bytes_remaining) {
        return 0;
    }
    int result = esp_transport_ws_handle_control_frames(t, control, frame->payload_len, timeout_ms, false);
    return result > 0 ? 0 : result;
}

static int ws_poll_read(esp_transport_handle_t t, int timeout_ms)
{
    transport_ws_t *ws = esp_transport_get_context_data(t);
    return ws->buffer_len ? 1 : esp_transport_poll_read(ws->parent, timeout_ms);
}
