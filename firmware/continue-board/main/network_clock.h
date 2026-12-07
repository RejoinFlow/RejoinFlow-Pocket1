#pragma once
#include <stdbool.h>
/* Called by the network worker whenever configured Wi-Fi is available. */
void cb_network_clock_tick(void);
bool cb_network_clock_ready(void);
