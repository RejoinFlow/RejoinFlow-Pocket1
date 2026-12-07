# Host-only tinfl reference

`tinfl.c` is Rich Geldreich's public-domain legacy tinfl v1.11 reference,
retrieved from https://raw.githubusercontent.com/tessel/miniz/master/tinfl.c.
SHA-256: 4d06688bb89728ec366bc93eae8a1f7bbc1e1dd79cddf97e46dc63cc8c7bcdd7.
The complete upstream unlicense notice remains in the unmodified file.

This is only linked by host tests. Firmware uses ESP-IDF 5.5.4's ESP32-S3 ROM
`tinfl_decompress`; it never links the host vendor file. Tests exercise the
actual low-level coroutine/flags and bounded heap workspace instead of a zlib
replacement. Host execution does not validate ROM timing or physical hardware.

The installed official ROM ELF at esp-rom-elfs/20241011/esp32s3_rev0_rom.elf
shows mem_to_mem's entry stack frame is 0x2b30 (11056 bytes); the low-level
coroutine's is 0x120 (288 bytes). The production display task remains 8192 bytes.
