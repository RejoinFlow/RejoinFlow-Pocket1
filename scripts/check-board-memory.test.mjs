import test from 'node:test';
import assert from 'node:assert/strict';
import { checkBoardMemory } from './check-board-memory.mjs';
test('rejects the hardware startup regression and accepts relocated TF metadata', () => {
  assert.throws(() => checkBoardMemory({diram_remain:2705}), /below 96 KiB/);
  assert.equal(checkBoardMemory({diram_remain:125585}), 125585);
});
test('missing or nonnumeric size evidence cannot pass the release gate', () => {
  for (const v of [undefined, {}, {diram_remain:'125585'}, {diram_remain:NaN}])
    assert.throws(() => checkBoardMemory(v));
});
test('BLE rejects the real 1.0.126 runtime regression before flashing', () => {
  assert.throws(() => checkBoardMemory({diram_remain:99593}, {ble:true}), /below 124 KiB/);
  assert.equal(checkBoardMemory({diram_remain:129517}, {ble:true}),129517);
});
