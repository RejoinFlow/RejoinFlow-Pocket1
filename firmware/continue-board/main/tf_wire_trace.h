/* Included only inside the ESP-IDF 5.5.4 SDSPI host for removable V3 cards.
 * The driver's transaction lock serializes these observations. Report after
 * the bus is released. All samples come from the existing protocol transfers. */
#pragma once

static struct {
    esp_err_t idle_err;
    unsigned idle_ff, idle_zero;
    int cmd0_r1, raw_at, raw_r1;
    uint32_t raw_r7;
} cb_tf_wire;

static bool cb_tf_wire_slot(const slot_info_t *slot)
{
    return slot->host_id == SPI2_HOST && slot->gpio_cs == HT_GPIO_TF_CS_N;
}

static void cb_tf_wire_idle(esp_err_t result, const uint8_t *bytes, size_t size)
{
    cb_tf_wire.idle_err = result;
    cb_tf_wire.idle_ff = cb_tf_wire.idle_zero = 0;
    cb_tf_wire.cmd0_r1 = cb_tf_wire.raw_at = cb_tf_wire.raw_r1 = -1;
    cb_tf_wire.raw_r7 = 0;
    if (result == ESP_OK) {
        for (size_t i = 0; i < size; ++i) {
            cb_tf_wire.idle_ff += bytes[i] == 0xff;
            cb_tf_wire.idle_zero += bytes[i] == 0;
        }
    }
}

/* Look for a complete R1+R7 starting immediately after the six-byte CMD8,
 * including the first byte that the SDK treats as dead time. */
static void cb_tf_wire_raw(const uint8_t *bytes, size_t size)
{
    cb_tf_wire.raw_at = cb_tf_wire.raw_r1 = -1;
    cb_tf_wire.raw_r7 = 0;
    for (size_t i = 0; i <= SDSPI_NCR_MAX_SIZE && i + 5 <= size; ++i) {
        if ((bytes[i] & 0x80) == 0) {
            cb_tf_wire.raw_at = (int)i;
            cb_tf_wire.raw_r1 = bytes[i];
            cb_tf_wire.raw_r7 = (uint32_t)bytes[i + 1] << 24 | (uint32_t)bytes[i + 2] << 16 |
                                (uint32_t)bytes[i + 3] << 8 | bytes[i + 4];
            break;
        }
    }
}

static void cb_tf_wire_command(int opcode, int flags, esp_err_t result, const sdspi_hw_cmd_t *cmd)
{
    static bool reported, last_good;
    static int64_t last_report_us;
    int r1 = result == ESP_OK ? cmd->r1 : -1;
    uint32_t r7 = 0;
    if (opcode == MMC_GO_IDLE_STATE) {
        cb_tf_wire.cmd0_r1 = r1;
        if (r1 == 0 || r1 == 1) {
            return; /* Report both commands together after CMD8. */
        }
    } else if (opcode == SD_SEND_IF_COND && (flags & SDSPI_CMD_FLAG_RSP_R7)) {
        if (result == ESP_OK) {
            r7 = __builtin_bswap32(cmd->response[0]);
        }
    } else {
        return;
    }
    bool good = opcode == SD_SEND_IF_COND && r1 == 1 && r7 == 0x1aa &&
                cb_tf_wire.cmd0_r1 == 1 && cb_tf_wire.idle_err == ESP_OK && cb_tf_wire.idle_ff == 10;
    int64_t now = esp_timer_get_time();
    if (reported && good == last_good && (good || now - last_report_us < 15000000)) {
        return;
    }
    reported = true;
    last_good = good;
    last_report_us = now;
    printf("CB_TF_WIRE idle_err=%x ff=%u zero=%u cmd0_r1=%d cmd=%d err=%x "
           "raw_at=%d raw_r1=%d raw_r7=%08lx r1=%d r7=%08lx\n",
           (unsigned)cb_tf_wire.idle_err, cb_tf_wire.idle_ff, cb_tf_wire.idle_zero,
           cb_tf_wire.cmd0_r1, opcode, (unsigned)result, cb_tf_wire.raw_at, cb_tf_wire.raw_r1,
           (unsigned long)cb_tf_wire.raw_r7, r1, (unsigned long)r7);
}
