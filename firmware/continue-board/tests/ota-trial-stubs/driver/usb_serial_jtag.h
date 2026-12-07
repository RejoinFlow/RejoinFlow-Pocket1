#pragma once
#include <stdbool.h>
#include <stdint.h>
bool usb_serial_jtag_is_driver_installed(void);
int usb_serial_jtag_wait_tx_done(uint32_t ticks);
