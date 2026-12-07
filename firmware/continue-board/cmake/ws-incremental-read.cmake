# Keep ESP-IDF 5.5.4's handshake, authentication, write and control semantics.
function(cb_ws_hook anchor replacement)
    string(FIND "${ws_text}" "${anchor}" first)
    string(FIND "${ws_text}" "${anchor}" last REVERSE)
    if(first LESS 0 OR NOT first EQUAL last)
        message(FATAL_ERROR "ESP-IDF 5.5.4 WebSocket hook must match exactly once")
    endif()
    string(REPLACE "${anchor}" "${replacement}" ws_text "${ws_text}")
    set(ws_text "${ws_text}" PARENT_SCOPE)
endfunction()

function(cb_patch_ws_incremental_read source output)
    file(READ "${source}" ws_text)
    string(REPLACE "\r\n" "\n" ws_text "${ws_text}")
    cb_ws_hook([=[} ws_transport_frame_state_t;]=] [=[
    uint8_t header[MAX_WEBSOCKET_HEADER_SIZE];
    unsigned header_used;
    uint16_t control[(WS_TRANSPORT_MAX_CONTROL_FRAME_BUFFER_LEN + 1) / 2];
} ws_transport_frame_state_t;]=])
    cb_ws_hook([=[    ws->frame_state.bytes_remaining = 0;

    return ws->parent;]=] [=[
    memset(&ws->frame_state, 0, sizeof(ws->frame_state));

    return ws->parent;]=])
    cb_ws_hook([=[    const char delimiter[] = "\r\n\r\n";]=] [=[
    memset(&ws->frame_state, 0, sizeof(ws->frame_state));
    ws->buffer_len = 0;
    const char delimiter[] = "\r\n\r\n";]=])

    set(first_anchor "static int ws_read_payload(")
    set(last_anchor "static int ws_poll_write(")
    foreach(anchor IN ITEMS first_anchor last_anchor)
        string(FIND "${ws_text}" "${${anchor}}" ${anchor}_at)
        string(FIND "${ws_text}" "${${anchor}}" ${anchor}_last REVERSE)
        if(${anchor}_at LESS 0 OR NOT ${anchor}_at EQUAL ${anchor}_last)
            message(FATAL_ERROR "Unexpected ESP-IDF 5.5.4 WebSocket receive source")
        endif()
    endforeach()
    if(last_anchor_at LESS_EQUAL first_anchor_at)
        message(FATAL_ERROR "Unexpected ESP-IDF 5.5.4 WebSocket receive source order")
    endif()
    string(SUBSTRING "${ws_text}" 0 ${first_anchor_at} before)
    string(SUBSTRING "${ws_text}" ${last_anchor_at} -1 after)
    file(WRITE "${output}" "${before}#include \"ws-incremental-read.h\"\n\n${after}")
endfunction()
