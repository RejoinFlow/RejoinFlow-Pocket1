#pragma once
#include <stdbool.h>
#include <stdint.h>

bool cb_clock_format_utc(uint64_t epoch_ms, bool include_milliseconds, char out[25]);

/* V3 USB command arguments. Acceptance updates the wall clock; the worker owns RTC I/O. */
const char *cb_clock_usb(const char *args);
