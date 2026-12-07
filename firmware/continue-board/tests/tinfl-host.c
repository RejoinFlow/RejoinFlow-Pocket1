/* Actual legacy tinfl coroutine; production links ESP32-S3 ROM instead.
   Compiler diagnostics are isolated to the unmodified public-domain vendor file. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wmisleading-indentation"
#include "vendor/tinfl.c"
#pragma GCC diagnostic pop
