import fs from 'node:fs';
import { pathToFileURL } from 'node:url';
// ESP-IDF size reports static placement, not runtime free heap. Keep a floor
// for internal-only task stacks, Wi-Fi and DMA; real startup is still required.
export function checkBoardMemory(size, {ble = false} = {}) {
  const remaining = size?.diram_remain;
  const minimumKiB = ble ? 124 : 96;
  if (!Number.isFinite(remaining) || remaining < minimumKiB * 1024)
    throw new Error(`ESP32-S3 internal RAM reserve below ${minimumKiB} KiB (${remaining ?? 'unknown'} bytes); move bulk data to PSRAM before flashing`);
  return remaining;
}
if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  const free = checkBoardMemory(JSON.parse(fs.readFileSync(process.argv[2], 'utf8').replace(/^\uFEFF/, '')), {ble: process.argv.includes('--ble')});
  console.log(`Board static internal RAM reserve: ${free} bytes (runtime verification still required)`);
}
