import test from 'node:test';
import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { validateBoard } from './board-profile.mjs';
const source = JSON.parse(await readFile(new URL('../hardware/boards/continue-epd-v1_2.json', import.meta.url), 'utf8'));
const alter = (mutate) => { const copy = structuredClone(source); mutate(copy); return copy; };
test('reviewed schematic profile is usable by passive bring-up', () => assert.equal(validateBoard(source).id, source.id));
test('rejects memory/strapping pins and accidentally duplicated nets', () => {
  assert.throws(() => validateBoard(alter(p => p.gpio.KEY_LEFT_N = 35)), /Reserved/);
  assert.throws(() => validateBoard(alter(p => p.gpio.KEY_LEFT_N = 2)), /Duplicate/);
});
test('keeps the USB-observed right/left mapping and current assembly state', () => {
  const board = validateBoard(source);
  assert.equal(board.gpio.KEY_RIGHT_N, 2);
  assert.equal(board.gpio.KEY_LEFT_N, 1);
  assert.equal(board.buttons.right.reference, 'SW18');
  assert.equal(board.buttons.left.reference, 'SW13');
  assert.equal(board.buttons.right.installed, true);
  assert.equal(board.buttons.left.installed, false);
  assert.throws(() => validateBoard(alter(p => {
    p.gpio.KEY_RIGHT_N = 1;
    p.gpio.KEY_LEFT_N = 2;
  })), /side-key mapping/);
  assert.throws(() => validateBoard(alter(p => { p.buttons.left.installed = true; })), /side-key mapping/);
});
test('keeps physical power and latching REC distinct from click buttons', () => {
  assert.throws(() => validateBoard(alter(p => p.buttons.power.gpio = 0)), /Power/);
  assert.throws(() => validateBoard(alter(p => p.buttons.record.kind = 'momentary')), /Button/);
});
test('rejects losing the second SD chip select safety constraint', () => {
  assert.throws(() => validateBoard(alter(p => p.sharedSpi.policy = 'drive-both')), /dual-CS/);
});
test('cannot enable unverified high voltage or actuator in diagnostics', () => {
  for (const mutate of [p => p.epd.refreshEnabled = true, p => p.haptic.driveEnabled = true, p => p.power.writesEnabled = true, p => p.diagnostics.publishesDisplayConfirmation = true]) assert.throws(() => validateBoard(alter(mutate)), /unverified outputs/);
});
test('logic-only EPD probe requires its explicit board gate and half-duplex wiring', () => {
  assert.equal(validateBoard(source).epd.logicProbeEnabled, true);
  assert.equal(validateBoard(source).epd.refreshEnabled, false);
  assert.equal(validateBoard(source).epd.oneShotRefreshEnabled, true);
  assert.equal(validateBoard(source).epd.oneShotRefreshCommand, 'epd refresh-once rework-confirmed');
  for (const mutate of [
    p => { delete p.epd.logicProbeEnabled; },
    p => { p.epd.logicProbeEnabled = false; },
    p => { p.epd.oneShotRefreshEnabled = false; },
    p => { p.epd.oneShotRefreshBasis = []; },
    p => { p.epd.controller = 'unknown'; },
    p => { p.epd.fpcSignals[13] = 'MISO'; },
    p => { p.power.epdEnableChannel = 'ALDO1'; },
    p => { p.gpio.SPI_MOSI = 21; p.gpio.PWR_IRQ_N = 11; },
  ]) assert.throws(() => validateBoard(alter(mutate)), /EPD logic probe/);
});
test('contract-defined LAN page session keeps adaptive refresh bounded and explicitly unvalidated', () => {
  const session = validateBoard(source).epd.lanV2PageSession;
  assert.equal(session.implementationValidated, false);
  assert.equal(session.version, 5);
  assert.equal(session.refreshMode, 'baseline-diff-planned-skip-window-partial-full-frame-partial-full');
  assert.equal(session.partialLimit, 3);
  assert.equal(session.idleSleepSeconds, 120);
  assert.equal(session.maxFullRefreshesPerBoot, 6);
  assert.equal(session.maxRefreshAttemptsPerBoot, 24);
  assert.equal(session.minRefreshIntervalMs, 0);
  assert.equal(session.maxInFlightFrames, 1);
  assert.equal(session.pendingFrameSlots, 1);
  assert.equal(session.pendingNavigationSlots, 1);
  assert.equal(session.partialRevisionAssociationExpiryMs, 0);
  assert.equal(session.pendingNavigationTimeoutMs, 2000);
  assert.equal(session.pendingNavigationTimeoutBasis, 'newer-frame-arrival-not-refresh-duration');
  assert.equal(session.exclusiveI2cWhileArmed, true);
  assert.equal(session.exclusiveI2cAfterFatalUntilReboot, true);
  assert.equal(session.staleRevision, 'reject-lower-within-cache-epoch');
  for (const mutate of [
    p => { p.epd.lanV2PageSession.implementationValidated = true; },
    p => { p.epd.lanV2PageSession.refreshMode = 'full-only'; },
    p => { p.epd.lanV2PageSession.partialLimit = 4; },
    p => { p.epd.lanV2PageSession.idleSleepSeconds = 0; },
    p => { p.epd.lanV2PageSession.maxFullRefreshesPerBoot = 7; },
    p => { p.epd.lanV2PageSession.maxRefreshAttemptsPerBoot = 25; },
    p => { p.epd.lanV2PageSession.minRefreshIntervalMs = 1; },
    p => { p.epd.lanV2PageSession.maxInFlightFrames = 2; },
    p => { p.epd.lanV2PageSession.newFrameWhileBusy = 'queue-all'; },
    p => { p.epd.lanV2PageSession.pendingNavigationSlots = 2; },
    p => { p.epd.lanV2PageSession.pendingNavigationTimeoutMs = 5000; },
    p => { p.epd.lanV2PageSession.pendingNavigationTimeoutBasis = 'display-ack'; },
    p => { p.epd.lanV2PageSession.exclusiveI2cWhileArmed = false; },
    p => { p.epd.lanV2PageSession.exclusiveI2cAfterFatalUntilReboot = false; },
    p => { p.epd.lanV2PageSession.staleRevision = 'accept'; },
    p => { p.epd.lanV2PageSession.actionBackWhileBusy = 'replay'; },
    p => { p.epd.lanV2PageSession.automaticRetry = true; },
  ]) assert.throws(() => validateBoard(alter(mutate)), /LAN v2 page session/);
});
test('WS2812 diagnostic is dim, gated, self-clearing, and remains non-business', () => {
  const led = validateBoard(source).led;
  assert.equal(led.driveEnabled, false);
  assert.equal(led.diagnosticEnabled, true);
  assert.equal(led.diagnosticValidated, false);
  for (const mutate of [
    p => { p.led.count = 6; },
    p => { p.led.diagnosticCommand = 'led chase'; },
    p => { p.led.testBrightness = 255; },
    p => { p.led.testStepMs = 1000; },
    p => { p.led.colorOrderCandidate = 'RGB'; },
    p => { p.led.finalState = 'leave-last-color'; },
  ]) assert.throws(() => validateBoard(alter(mutate)), /LED diagnostic/);
});
test('rejects wrong BUSY polarity and confusing pin17 ground with pin18 internal VDD', () => {
  for (const mutate of [p => p.epd.busyActiveLevel = 0, p => p.epd.fpcSignals[16] = 'VDD', p => p.epd.fpcSignals[3] = 'VGL']) assert.throws(() => validateBoard(alter(mutate)), /Panel pinout/);
});
test('I2C probe table rejects duplicate/out-of-range addresses and invalid identifiers', () => {
  for (const mutate of [p => p.i2c.expected[1].address = p.i2c.expected[0].address, p => p.i2c.expected[0].address = 0, p => p.i2c.expected[0].name = 'bad"C-code']) assert.throws(() => validateBoard(alter(mutate)), /I2C probe/);
});
