import { readFile } from "node:fs/promises";
import { resolve } from "node:path";

function installedMacros(prefix, buttons) {
  return `${Object.entries(buttons)
    .map(
      ([name, key]) =>
        `#define ${prefix}_KEY_${name.toUpperCase()}_INSTALLED ${key.installed ? 1 : 0}`,
    )
    .join("\n")}\n`;
}

export function validateBoard(profile) {
  if (profile.id !== "continue-epd-v1_2" || profile.profileVersion !== 3)
    throw new Error("Unsupported board profile");
  if (!/^[A-F0-9]{64}$/.test(profile.source.sha256))
    throw new Error("Schematic provenance is missing");
  if (profile.mcu.target !== "esp32s3" || profile.mcu.psramEnabled !== false)
    throw new Error(
      "Board must use ESP32-S3 with PSRAM disabled until separately validated",
    );
  if (
    profile.mcu.verifiedFlashBytes !== 16 * 1024 * 1024 ||
    profile.storage.physicalFlashBytes !== profile.mcu.verifiedFlashBytes ||
    profile.storage.configuredFlashBytes !== profile.mcu.verifiedFlashBytes
  )
    throw new Error("Recording storage requires the measured 16 MiB flash");
  if (
    profile.storage.appPartitionBytes !== 2 * 1024 * 1024 ||
    profile.storage.internalPartition.offset !== 0x210000 ||
    profile.storage.internalPartition.sizeBytes !== 0xdf0000 ||
    profile.storage.internalPartition.offset +
      profile.storage.internalPartition.sizeBytes !==
      profile.storage.configuredFlashBytes
  )
    throw new Error("Internal recording partition layout mismatch");
  if (
    profile.storage.internalPartition.label !== "recording" ||
    profile.storage.internalPartition.filesystem !== "fatfs-wear-levelling" ||
    profile.storage.tfAutomaticProbeEnabled !== false ||
    profile.storage.pcmBytesPerSecond !== 32000 ||
    profile.storage.slowMinimumBytesPerSecond !== 48000 ||
    profile.storage.reserveBytes !== 256 * 1024
  )
    throw new Error("Unexpected recording storage policy");
  const used = new Set();
  for (const [net, pin] of Object.entries(profile.gpio)) {
    if (
      !/^[A-Z][A-Z0-9_]*$/.test(net) ||
      !Number.isInteger(pin) ||
      pin < 0 ||
      pin > 48 ||
      (pin >= 22 && pin <= 25)
    )
      throw new Error(`Invalid GPIO: ${net}`);
    if (profile.reservedGpio.includes(pin))
      throw new Error(`Reserved GPIO: ${net}/${pin}`);
    if (used.has(pin)) throw new Error(`Duplicate GPIO: ${net}/${pin}`);
    used.add(pin);
  }
  if (profile.gpio.USB_DM !== 19 || profile.gpio.USB_DP !== 20)
    throw new Error("USB console pin mismatch");
  if (
    profile.gpio.KEY_RIGHT_N !== 2 ||
    profile.gpio.KEY_LEFT_N !== 1 ||
    profile.buttons.right.reference !== "SW18" ||
    profile.buttons.left.reference !== "SW13" ||
    profile.buttons.right.installed !== true ||
    profile.buttons.left.installed !== false
  )
    throw new Error("Custom-board side-key mapping/assembly mismatch");
  for (const [name, key] of Object.entries(profile.buttons)) {
    if (name === "power") {
      if (key.kind !== "pmic" || key.gpio !== null || key.net !== "PWRON")
        throw new Error("Power is a PMIC input, not an ESP GPIO");
    } else if (
      !(key.net in profile.gpio) ||
      key.activeLevel !== 0 ||
      key.kind !== (name === "record" ? "maintained" : "momentary")
    )
      throw new Error(`Button wiring mismatch: ${name}`);
  }
  const spi = profile.sharedSpi;
  if (
    spi.sdChipSelectNet !== "SD_CS_HOST_N" ||
    spi.inactiveAliasNet !== "SD_CS_ALIAS_N" ||
    profile.gpio.SD_CS_HOST_N !== 7 ||
    profile.gpio.SD_CS_ALIAS_N !== 10 ||
    spi.policy !== "never-drive-both-cs-aliases"
  )
    throw new Error("SD dual-CS protection is missing");
  if (
    profile.diagnostics.outputsEnabled !== false ||
    profile.diagnostics.publishesDisplayConfirmation !== false ||
    profile.power.writesEnabled !== false ||
    profile.epd.refreshEnabled !== false ||
    profile.haptic.driveEnabled !== false ||
    profile.led.driveEnabled !== false ||
    profile.microphone.captureEnabled !== false
  )
    throw new Error("Bring-up profile must not enable unverified outputs");
  if (
    profile.power.aldoSetpointMv !== 3300 ||
    JSON.stringify(profile.power.aldoChannels) !==
      JSON.stringify(["ALDO1", "ALDO2", "ALDO3"]) ||
    profile.power.applyAldoOnBoot !== true
  )
    throw new Error("Unexpected PMIC ALDO write policy");
  const timing = profile.inputTiming;
  if (!(
    timing.pollMs > 0 &&
    timing.debounceMs >= timing.pollMs * 2 &&
    timing.pageHoldMs > timing.debounceMs
  ))
    throw new Error("Invalid debounce timing");
  if (
    profile.i2c.frequencyHz !== 100000 ||
    new Set(profile.i2c.expected.map((d) => d.address)).size !==
      profile.i2c.expected.length ||
    profile.i2c.expected.some(
      (d) =>
        !/^[A-Za-z0-9_-]+$/.test(d.name) ||
        !Number.isInteger(d.address) ||
        d.address < 8 ||
        d.address > 119,
    )
  )
    throw new Error("Invalid I2C probe configuration");
  if (
    profile.epd.panel !== "GDEY027T91" ||
    profile.epd.touchInstalled !== false ||
    profile.touch.installed !== false ||
    profile.touch.driverEnabled !== false ||
    profile.epd.busyActiveLevel !== 1 ||
    profile.epd.fpcSignals.length !== 24 ||
    profile.epd.fpcSignals[3] !== "NC" ||
    profile.epd.fpcSignals[16] !== "VSS" ||
    profile.epd.fpcSignals[17] !== "VDD"
  )
    throw new Error(
      "Panel pinout/polarity must match the reviewed non-touch display",
    );
  if (
    profile.epd.displayProfileId !== "gdey027t91-portrait-mono-v1" ||
    profile.epd.orientation !== "portrait-logical-device-reverses-y" ||
    profile.epd.ramWidth % 8 !== 0 ||
    profile.epd.monochromeFrameBytes !==
      (profile.epd.ramWidth / 8) * profile.epd.ramHeight
  )
    throw new Error(
      "EPD display profile geometry or orientation is inconsistent",
    );
  if (
    profile.epd.logicProbeEnabled !== true ||
    profile.epd.refreshEnabled !== false ||
    profile.epd.oneShotRefreshEnabled !== true ||
    profile.epd.oneShotRefreshCommand !== "epd refresh-once rework-confirmed" ||
    !profile.epd.oneShotRefreshBasis?.includes("observed-0x12-busy-cycle") ||
    !profile.epd.oneShotRefreshBasis?.includes("repeated-0x2f-read-0x01") ||
    profile.epd.controller !== "SSD1680Z8" ||
    profile.epd.spiWires !== 4 ||
    profile.epd.bs1Level !== 0 ||
    profile.epd.fpcSignals[13] !== "SDI" ||
    profile.epd.fpcSignals[14] !== "VDDIO" ||
    profile.epd.fpcSignals[15] !== "VCI" ||
    profile.power.epdEnableChannel !== "ALDO2" ||
    profile.power.epdSwitch !== "U38 TPS22918" ||
    profile.gpio.SPI_MOSI !== 11 ||
    profile.gpio.SPI_SCLK !== 12 ||
    profile.gpio.EPD_CS_N !== 14 ||
    profile.gpio.EPD_DC !== 6 ||
    profile.gpio.EPD_RES !== 5
  )
    throw new Error(
      "EPD logic probe and one-shot refresh require the reviewed half-duplex wiring, evidence, and power gate",
    );
  const session = profile.epd.lanV2PageSession;
  const plannedModes = [
    "skip",
    "window-partial",
    "full-frame-partial",
    "full",
  ];
  const actualOutcomes = [
    "skipped-unchanged",
    "activated-window-partial",
    "activated-full-frame-partial",
    "activated-full",
    "failed",
  ];
  const fullRefreshTriggers = [
    "initial",
    "idle-resume",
    "baseline-invalid",
    "fault-recovery-next-attempt",
    "partial-limit",
    "window-partial-ineligible-or-preactivation-fallback",
    "driver-policy",
  ];
  const conflictingLocalCommands = [
    "i2c",
    "pmic",
    "pmic-keytest",
    "haptic-inspect",
    "led-chase",
    "mic-capture",
    "mic-slot-compare",
    "mic-i2s-std",
    "mic-record-test",
  ];
  const autoActivation = session?.productAutoActivation;
  if (
    !session ||
    session.version !== 5 ||
    session.contractDefined !== true ||
    session.implementationValidated !== false ||
    session.enabledAfterGate !== true ||
    session.transport !== "lan-v2" ||
    session.usbRole !== "initial-provisioning-and-developer-diagnostics" ||
    !autoActivation ||
    autoActivation.enabled !== true ||
    autoActivation.certifiedBoardProfile !== profile.id ||
    autoActivation.certifiedDisplayProfile !== profile.epd.displayProfileId ||
    JSON.stringify(autoActivation.bootPrerequisites) !==
      JSON.stringify(["pmic-identity", "aldo2-safeoff-write-and-readback"]) ||
    autoActivation.powersPanelAtBoot !== false ||
    JSON.stringify(autoActivation.firstFrameChecks) !==
      JSON.stringify([
        "controller-reset",
        "stable-status-0x2f-0x01",
        "busy-high-low",
      ]) ||
    autoActivation.failure !==
      "disarm-until-reboot-and-offer-developer-diagnostics" ||
    session.desktopUsbArm?.ipc !== "provision_epd_session" ||
    session.desktopUsbArm?.operatorActionRequired !== true ||
    session.desktopUsbArm?.automaticAfterProvision !== false ||
    session.desktopUsbArm?.purpose !== "developer-only-revalidation" ||
    session.desktopUsbArm?.requiredForNormalBoot !== false ||
    JSON.stringify(session.desktopUsbArm?.commands) !==
      JSON.stringify([
        "epd ui-session developer-disarm",
        "epd rail",
        "epd reset confirmed",
        "epd status confirmed",
        "epd ui-session rework-confirmed",
      ]) ||
    session.desktopUsbArm?.reports !==
      "developer-revalidation-and-rearm-only" ||
    session.frameFormat !== "CTF1" ||
    session.refreshMode !==
      "baseline-diff-planned-skip-window-partial-full-frame-partial-full" ||
    session.transfer !==
      "ctf1-complete-5808-byte-frame-for-every-published-revision" ||
    session.plannerInput !==
      "new-complete-frame-plus-last-confirmed-physical-baseline" ||
    JSON.stringify(session.plannedModes) !== JSON.stringify(plannedModes) ||
    JSON.stringify(session.actualOutcomes) !== JSON.stringify(actualOutcomes) ||
    session.partialLimit !== 3 ||
    session.partialLimitScope !==
      "shared-successful-window-and-full-frame-partial-streak" ||
    session.idleSleepSeconds !== 120 ||
    session.unchanged !== "skip" ||
    session.unchangedAck !==
      "reuse-valid-physical-baseline-no-new-busy-cycle" ||
    session.staleRevision !== "reject-lower-within-cache-epoch" ||
    session.activeRailPolicy !== "keep-aldo2-enabled-until-idle-or-fault" ||
    session.partialEligibility !==
      "automatic-per-revision-from-valid-baseline-dirty-region-and-shared-partial-budget" ||
    session.partialAssociationLimitation !==
      "key-cause-not-used-action-back-side-navigation-and-computer-updates-follow-the-same-planner" ||
    session.partialRevisionAssociationExpiryMs !== 0 ||
    session.partialRevisionAssociationConsumption !==
      "not-applicable-baseline-comparison-runs-for-every-new-revision" ||
    session.dirtyRegion !==
      "minimal-changed-pixel-bounds-rounded-outward-to-certified-controller-window-boundaries" ||
    session.windowPartial?.status !== "experimental" ||
    session.windowPartial?.eligibility !==
      "valid-baseline-nonempty-dirty-region-certified-window-boundaries-and-shared-partial-budget" ||
    session.windowPartial?.preActivationFallback !== "full" ||
    session.windowPartial?.postActivationFailure !==
      "invalidate-baseline-no-further-panel-command-no-ack-next-accepted-current-frame-full" ||
    session.actionBackRefreshPolicy !==
      "same-baseline-dirty-region-and-budget-planner-not-forced-full" ||
    JSON.stringify(session.fullRefreshTriggers) !==
      JSON.stringify(fullRefreshTriggers) ||
    session.maxFullRefreshesPerBoot !== 6 ||
    session.maxRefreshAttemptsPerBoot !== 24 ||
    session.attemptCountPoint !== "master-activation-0x20-request-accepted" ||
    session.minRefreshIntervalMs !== 0 ||
    session.minRefreshIntervalBasis !==
      "none-busy-high-low-serializes-activations" ||
    session.maxInFlightFrames !== 1 ||
    session.pendingFrameSlots !== 1 ||
    session.newFrameWhileBusy !== "replace-pending-with-latest" ||
    session.pendingNavigationSlots !== 1 ||
    JSON.stringify(session.pendingNavigationKeys) !==
      JSON.stringify(["left", "right"]) ||
    session.navigationWhileBusy !==
      "replace-pending-side-navigation-during-display-key-http-or-awaiting-display-with-latest" ||
    session.keyResultFrameGate !==
      "successful-key-waits-for-newer-display-ack" ||
    session.pendingNavigationTimeoutMs !== 2000 ||
    session.pendingNavigationTimeoutBasis !==
      "newer-frame-arrival-not-refresh-duration" ||
    session.pendingNavigationTimeout !==
      "discard-with-explicit-log-no-stale-replay" ||
    session.dispatchPendingNavigation !==
      "after-current-revision-display-ack" ||
    session.actionBackWhileBusy !== "reject-no-stale-replay" ||
    JSON.stringify(session.fullRefreshSequence) !==
      JSON.stringify([
        "write-0x24-full-frame",
        "write-0x26-full-frame",
        "update-0x22-0xF7",
        "activate-0x20",
      ]) ||
    JSON.stringify(session.windowPartialRefreshSequence) !==
      JSON.stringify([
        "derive-and-certify-byte-aligned-window-from-dirty-region",
        "program-window-and-cursor",
        "write-window-bytes-selected-from-complete-ctf1-frame",
        "activate-certified-window-waveform",
      ]) ||
    JSON.stringify(session.fullFramePartialRefreshSequence) !==
      JSON.stringify([
        "reset",
        "border-0x3C-0x80",
        "write-0x24-full-frame",
        "update-0x22-0xFF",
        "activate-0x20",
      ]) ||
    JSON.stringify(session.successSequence) !==
      JSON.stringify([
        "busy-high",
        "busy-low",
        "commit-frame-baseline",
        "keep-aldo2-enabled-during-active-window",
      ]) ||
    JSON.stringify(session.idleCleanupSequence) !==
      JSON.stringify([
        "deep-sleep-0x10-0x01",
        "delay-100ms",
        "gpio-low",
        "aldo2-disable-and-readback",
        "invalidate-frame-baseline",
      ]) ||
    session.failureCleanup !==
      "no-more-panel-commands-gpio-low-aldo2-disable-and-readback" ||
    session.fatalPowerOffFailure !==
      "disarm-session-requires-reboot-and-gates" ||
    session.exclusiveI2cWhileArmed !== true ||
    session.exclusiveI2cAfterFatalUntilReboot !== true ||
    session.exclusiveI2cWhen !==
      "ui-session-armed-or-aldo2-power-off-unverified" ||
    JSON.stringify(session.conflictingLocalCommands) !==
      JSON.stringify(conflictingLocalCommands) ||
    session.automaticRetry !== false ||
    session.displayAck !==
      "busy-high-low-for-activated-revision-or-valid-identical-baseline" ||
    session.displayAckActualOutcome?.field !== "actual_outcome" ||
    session.displayAckActualOutcome?.required !== false ||
    session.displayAckActualOutcome?.compatibility !==
      "old-desktop-may-ignore-and-ctf1-frame-format-is-unchanged" ||
    session.displayAckActualOutcome?.diagnosticOnly !== true ||
    session.displayAckActualOutcome?.successRequirements !==
      "activated-outcomes-require-matching-complete-busy-cycle-skip-requires-identical-valid-physical-baseline" ||
    session.displayAckActualOutcome?.failureRequirement !==
      "failed-must-use-ok-false-or-omit-success-ack" ||
    session.displayAckFailure !== "retry-same-revision-if-still-current" ||
    session.displayAckSuperseded !==
      "discard-buffered-navigation-and-replan-latest-revision-from-committed-physical-baseline"
  )
    throw new Error("EPD LAN v2 page session safety policy mismatch");
  const led = profile.led;
  if (
    led.part !== "WS2812C-V6" ||
    led.count !== 5 ||
    led.rail !== "WS2812_3V3" ||
    led.driveEnabled !== false ||
    led.diagnosticEnabled !== true ||
    led.diagnosticValidated !== false ||
    led.diagnosticCommand !== "led chase rail-3v3-confirmed" ||
    led.solidDiagnosticCommand !==
      "led solid-green-3s rail-3v3-confirmed" ||
    led.dataHighDiagnosticCommand !==
      "led data-high-5s rail-3v3-confirmed" ||
    JSON.stringify(led.requiresMeasuredRails) !==
      JSON.stringify(["WS_PWR_CTL", "WS2812_3V3"]) ||
    led.requiresNoAbnormalHeat !== true ||
    led.gpioMustStartLow !== true ||
    led.colorOrderCandidate !== "GRB" ||
    led.testBrightness !== 8 ||
    led.brightnessScale !== 255 ||
    led.solidColorCandidate !== "green" ||
    led.solidBrightness !== 64 ||
    led.solidHoldMs !== 3000 ||
    led.dataHighHoldMs !== 5000 ||
    led.testStepMs !== 250 ||
    JSON.stringify(led.sequenceOrder) !==
      JSON.stringify(["led-index", "red", "green", "blue"]) ||
    led.finalState !== "all-zero-latched-and-gpio40-low" ||
    led.reports !== "sequence-sent-only" ||
    led.requiresVisualAcceptance !== true ||
    profile.gpio.WS2812_DATA !== 40 ||
    profile.power.ledEnableChannel !== "ALDO3" ||
    profile.power.ledSwitch !== "U39 TPS22918"
  )
    throw new Error("LED diagnostic safety policy mismatch");
  return profile;
}

export async function boardOutputs(root, path, contract) {
  if (path !== "hardware/boards/continue-epd-v1_2.json")
    throw new Error("Unexpected board profile path");
  const board = validateBoard(
    JSON.parse(await readFile(resolve(root, path), "utf8")),
  );
  const sharedSession = contract?.lanBench?.customBoardPageSession;
  const sharedDisplay = contract?.lanBench?.displayProfile;
  const sharedLed = contract?.boardDiagnostics?.ledChase;
  const boardSession = board.epd.lanV2PageSession;
  if (
    !sharedDisplay ||
    sharedDisplay.id !== board.epd.displayProfileId ||
    sharedDisplay.panel !== board.epd.panel ||
    sharedDisplay.controller !== board.epd.controller ||
    sharedDisplay.orientation !== board.epd.orientation ||
    sharedDisplay.layout?.id !== "task-portrait-176x264-v3" ||
    sharedDisplay.logicalWidth !== board.epd.ramWidth ||
    sharedDisplay.logicalHeight !== board.epd.ramHeight ||
    sharedDisplay.ramWidth !== board.epd.ramWidth ||
    sharedDisplay.ramHeight !== board.epd.ramHeight ||
    sharedDisplay.strideBytes !== board.epd.ramWidth / 8 ||
    sharedDisplay.wireFormat !== boardSession.frameFormat ||
    sharedDisplay.pixelFormat !== "mono1-row-major-msb-left-1-white"
  )
    throw new Error(
      "Shared display profile and board panel geometry, layout, or orientation differ",
    );
  const adaptiveHeader = `#define BOARD_EPD_LAN_MAX_REFRESH_ATTEMPTS_PER_BOOT ${boardSession.maxRefreshAttemptsPerBoot}\n#define BOARD_EPD_LAN_PARTIAL_LIMIT ${boardSession.partialLimit}\n#define BOARD_EPD_LAN_IDLE_SLEEP_SECONDS ${boardSession.idleSleepSeconds}\n#define BOARD_EPD_LAN_PENDING_NAVIGATION_SLOTS ${boardSession.pendingNavigationSlots}\n#define BOARD_EPD_LAN_PARTIAL_ASSOCIATION_EXPIRY_MS ${boardSession.partialRevisionAssociationExpiryMs}\n#define BOARD_EPD_LAN_PENDING_NAVIGATION_TIMEOUT_MS ${boardSession.pendingNavigationTimeoutMs}\n`;
  const sharedSideKeys = contract?.lanBench?.input?.customBoardSideKeyPins;
  const sharedSideKeyInstalled =
    contract?.lanBench?.input?.customBoardSideKeyInstalled;
  if (
    !sharedSideKeys ||
    sharedSideKeys.right !== board.gpio.KEY_RIGHT_N ||
    sharedSideKeys.left !== board.gpio.KEY_LEFT_N
  )
    throw new Error("Shared contract and custom-board side-key mapping differ");
  if (
    !sharedSideKeyInstalled ||
    sharedSideKeyInstalled.right !== board.buttons.right.installed ||
    sharedSideKeyInstalled.left !== board.buttons.left.installed
  )
    throw new Error(
      "Shared contract and custom-board side-key assembly differ",
    );
  const mirroredSessionFields = [
    "version",
    "contractDefined",
    "implementationValidated",
    "transport",
    "usbRole",
    "productAutoActivation",
    "frameFormat",
    "refreshMode",
    "transfer",
    "plannerInput",
    "plannedModes",
    "actualOutcomes",
    "partialLimit",
    "partialLimitScope",
    "idleSleepSeconds",
    "unchanged",
    "unchangedAck",
    "staleRevision",
    "activeRailPolicy",
    "partialEligibility",
    "partialAssociationLimitation",
    "partialRevisionAssociationExpiryMs",
    "partialRevisionAssociationConsumption",
    "dirtyRegion",
    "windowPartial",
    "actionBackRefreshPolicy",
    "fullRefreshTriggers",
    "maxFullRefreshesPerBoot",
    "maxRefreshAttemptsPerBoot",
    "attemptCountPoint",
    "minRefreshIntervalMs",
    "minRefreshIntervalBasis",
    "maxInFlightFrames",
    "pendingFrameSlots",
    "newFrameWhileBusy",
    "pendingNavigationSlots",
    "pendingNavigationKeys",
    "navigationWhileBusy",
    "keyResultFrameGate",
    "pendingNavigationTimeoutMs",
    "pendingNavigationTimeoutBasis",
    "pendingNavigationTimeout",
    "dispatchPendingNavigation",
    "actionBackWhileBusy",
    "fullRefreshSequence",
    "windowPartialRefreshSequence",
    "fullFramePartialRefreshSequence",
    "successSequence",
    "idleCleanupSequence",
    "failureCleanup",
    "fatalPowerOffFailure",
    "exclusiveI2cWhileArmed",
    "exclusiveI2cAfterFatalUntilReboot",
    "exclusiveI2cWhen",
    "conflictingLocalCommands",
    "automaticRetry",
    "displayAck",
    "displayAckActualOutcome",
    "displayAckFailure",
    "displayAckSuperseded",
  ];
  if (
    !sharedSession ||
    mirroredSessionFields.some(
      (field) =>
        JSON.stringify(sharedSession[field]) !==
        JSON.stringify(boardSession[field]),
    )
  )
    throw new Error("Shared contract and board EPD LAN session differ");
  if (
    !sharedLed ||
    sharedLed.usbCommand !== board.led.diagnosticCommand ||
    sharedLed.solidUsbCommand !== board.led.solidDiagnosticCommand ||
    sharedLed.dataHighUsbCommand !== board.led.dataHighDiagnosticCommand ||
    sharedLed.count !== board.led.count ||
    sharedLed.colorOrderCandidate !== board.led.colorOrderCandidate ||
    sharedLed.brightness !== board.led.testBrightness ||
    sharedLed.brightnessScale !== board.led.brightnessScale ||
    sharedLed.solidColorCandidate !== board.led.solidColorCandidate ||
    sharedLed.solidBrightness !== board.led.solidBrightness ||
    sharedLed.solidHoldMs !== board.led.solidHoldMs ||
    sharedLed.dataHighHoldMs !== board.led.dataHighHoldMs ||
    sharedLed.stepMs !== board.led.testStepMs ||
    JSON.stringify(sharedLed.sequenceOrder) !==
      JSON.stringify(board.led.sequenceOrder) ||
    sharedLed.finalState !== board.led.finalState
  )
    throw new Error("Shared contract and board LED diagnostic differ");
  const header = `// GENERATED by scripts/generate-contract.mjs; edit ${path} first.\n#pragma once\n#define BOARD_ID "${board.id}"\n#define BOARD_PROFILE_VERSION ${board.profileVersion}\n#define BOARD_POLL_MS ${board.inputTiming.pollMs}\n#define BOARD_DEBOUNCE_MS ${board.inputTiming.debounceMs}\n#define BOARD_PAGE_HOLD_MS ${board.inputTiming.pageHoldMs}\n#define BOARD_I2C_HZ ${board.i2c.frequencyHz}\n#define BOARD_PMIC_ALDO_SETPOINT_MV ${board.power.aldoSetpointMv}\n#define BOARD_PMIC_APPLY_ALDO_ON_BOOT ${board.power.applyAldoOnBoot ? 1 : 0}\n#define BOARD_FLASH_SIZE_BYTES ${board.storage.configuredFlashBytes}\n#define BOARD_APP_PARTITION_SIZE_BYTES ${board.storage.appPartitionBytes}\n#define BOARD_RECORDING_PARTITION_LABEL "${board.storage.internalPartition.label}"\n#define BOARD_RECORDING_PARTITION_OFFSET ${board.storage.internalPartition.offset}\n#define BOARD_RECORDING_PARTITION_SIZE_BYTES ${board.storage.internalPartition.sizeBytes}\n#define BOARD_RECORDING_PCM_BYTES_PER_SECOND ${board.storage.pcmBytesPerSecond}\n#define BOARD_RECORDING_SLOW_MIN_BYTES_PER_SECOND ${board.storage.slowMinimumBytesPerSecond}\n#define BOARD_RECORDING_RESERVE_BYTES ${board.storage.reserveBytes}\n#define BOARD_RECORDING_LOW_SECONDS ${board.storage.lowRemainingSeconds}\n#define BOARD_RECORDING_CRITICAL_SECONDS ${board.storage.criticalRemainingSeconds}\n#define BOARD_RECORDING_LOW_FREE_PERCENT ${board.storage.lowFreePercent}\n#define BOARD_TF_AUTOMATIC_PROBE_ENABLED ${board.storage.tfAutomaticProbeEnabled ? 1 : 0}\n#define BOARD_EPD_LOGIC_PROBE_ENABLED ${board.epd.logicProbeEnabled ? 1 : 0}\n#define BOARD_EPD_REFRESH_ENABLED ${board.epd.refreshEnabled ? 1 : 0}\n#define BOARD_EPD_ONE_SHOT_REFRESH_ENABLED ${board.epd.oneShotRefreshEnabled ? 1 : 0}\n#define BOARD_EPD_DISPLAY_PROFILE_ID "${board.epd.displayProfileId}"\n#define BOARD_EPD_WIDTH ${board.epd.ramWidth}\n#define BOARD_EPD_HEIGHT ${board.epd.ramHeight}\n#define BOARD_EPD_STRIDE_BYTES ${board.epd.ramWidth / 8}\n#define BOARD_EPD_FRAME_BYTES ${board.epd.monochromeFrameBytes}\n#define BOARD_EPD_REVERSE_Y ${board.epd.orientation === "portrait-logical-device-reverses-y" ? 1 : 0}\n#define BOARD_EPD_LAN_SESSION_DEFINED ${boardSession.contractDefined ? 1 : 0}\n#define BOARD_EPD_LAN_SESSION_VALIDATED ${boardSession.implementationValidated ? 1 : 0}\n#define BOARD_EPD_LAN_SESSION_ENABLED_AFTER_GATE ${boardSession.enabledAfterGate ? 1 : 0}\n#define BOARD_EPD_AUTO_ARM_CERTIFIED ${boardSession.productAutoActivation.enabled ? 1 : 0}\n#define BOARD_EPD_LAN_MAX_FULL_REFRESHES_PER_BOOT ${boardSession.maxFullRefreshesPerBoot}\n#define BOARD_EPD_LAN_MIN_REFRESH_INTERVAL_MS ${boardSession.minRefreshIntervalMs}\n#define BOARD_EPD_LAN_MAX_IN_FLIGHT_FRAMES ${boardSession.maxInFlightFrames}\n#define BOARD_EPD_LAN_PENDING_FRAME_SLOTS ${boardSession.pendingFrameSlots}\n#define BOARD_LED_COUNT ${board.led.count}\n#define BOARD_LED_TEST_BRIGHTNESS ${board.led.testBrightness}\n#define BOARD_LED_TEST_STEP_MS ${board.led.testStepMs}\n#define BOARD_LED_DIAGNOSTIC_ENABLED ${board.led.diagnosticEnabled ? 1 : 0}\n${Object.entries(
    board.gpio,
  )
    .map(([net, pin]) => `#define BOARD_GPIO_${net} ${pin}`)
    .join("\n")}\n`;
  const table = `<!-- GENERATED by scripts/generate-contract.mjs; edit ${path} first. -->\n# ${board.source.drawingTitle} 接线表\n\n来源：${board.source.file}，第 ${board.source.page} 页；2026-09-22 本板 USB 实测现存右键产生 GPIO2 事件，故实体右键映射 GPIO2 / R102 / SW18，左键映射 GPIO1 / R101 / SW13。当前装配未焊左键及其元器件，GPIO1 不得作为有效按键采样或故障判据。\n\n| 信号 | ESP32-S3 GPIO | 当前装配 |\n|---|---:|---|\n${Object.entries(
    board.gpio,
  )
    .map(
      ([net, pin]) =>
        `| ${net} | ${pin} | ${net === "KEY_LEFT_N" ? "未实装" : net === "KEY_RIGHT_N" ? "已实装，USB 已观察到按键边沿" : ""} |`,
    )
    .join(
      "\n",
    )}\n\nPower/SW17 接 AXP2101 PWRON，未直接连接 ESP GPIO。REC/SW20 按保持开关处理。GPIO7 与 GPIO10 经 R86/R77 同接 SD_CS_N，自检保持输入，禁止双输出。EPD/LED 电源由 PMIC LDO 控制负载开关，不是 ESP GPIO。\n\n| I2C 器件 | 7-bit 地址 |\n|---|---|\n${board.i2c.expected.map((d) => `| ${d.reference} ${d.name} | 0x${d.address.toString(16).toUpperCase()} |`).join("\n")}\n\nACK 仅代表该地址有响应，不代表器件型号、模拟电路或供电已通过验收。\n`;
  const addresses = `#define BOARD_I2C_KNOWN_DEVICES { ${board.i2c.expected.map((d) => `{0x${d.address.toString(16).toUpperCase()}, "${d.name}"}`).join(", ")} }\n`;
  const panel = `\n## ${board.epd.panel} 面板参考\n\n资料：${board.epd.datasheet.file}，pinout 第 ${board.epd.datasheet.pinoutPage} 页、电平第 ${board.epd.datasheet.polarityPage} 页、参考回路第 ${board.epd.datasheet.referenceCircuitPage} 页。BUSY 高有效；BS1 接地为 4线 SPI。通用自动刷新仍禁用；操作者报告已按参考返修后，现有 USB 命令 \`${board.epd.oneShotRefreshCommand}\` 仍是每次开机一次的独立测试。另已定义门禁后的 LAN v2 全刷页面会话：每 boot 最多 ${boardSession.maxFullRefreshesPerBoot} 次，ALDO2 关断读回至下次使能至少 ${boardSession.minRefreshIntervalMs} ms，最多 ${boardSession.maxInFlightFrames} 帧在途并只保留最新候选；该会话尚未在自制板完成实现或联合实测，不能报告已验收。\n\n| FPC2 脚号 | 面板定义 |\n|---|---|\n${board.epd.fpcSignals.map((signal, index) => `| ${index + 1} | ${signal} |`).join("\n")}\n\n| 本板位号 | 原图 | 面板参考 / 处理 |\n|---|---|---|\n${board.epd.referenceChanges.map((change) => `| ${change.reference} | ${change.asDrawn} | ${change.panelReference} |`).join("\n")}\n\n## PMIC 电源分配\n\n| 用途 | AXP2101 通道 |\n|---|---|\n| 主 3V3 | ${board.power.mainChannel} |\n| 麦克风 | ${board.power.microphoneChannel} |\n| EPD 负载开关 ON | ${board.power.epdEnableChannel} |\n| LED 负载开关 ON | ${board.power.ledEnableChannel} |\n\n此表不代表通道默认电压或已测量结果；固件每次启动及显式 pmic aldo3v3 命令可设置 ALDO1–3 的 3.3V 设定值，保留原有使能状态，仍须实测。\n\n## WS2812 诊断门禁\n\n业务灯效保持禁用。只有操作者已实测 WS_PWR_CTL 与 WS2812_3V3 约 3.3V 且无异常发热后，才允许完整 USB 命令 \`${board.led.diagnosticCommand}\`：GPIO40 先拉低，以暂定 ${board.led.colorOrderCandidate} 顺序、${board.led.testBrightness}/${board.led.brightnessScale} 亮度逐颗发送红绿蓝，每步 ${board.led.testStepMs} ms；结束或失败均锁存全零并保持 GPIO40 低。日志只可报告序列已发送，五颗灯是否正确仍须操作者目视确认；当前尚未验收。\n`;
  const adaptivePanel = panel.replace(
    `另已定义门禁后的 LAN v2 全刷页面会话：每 boot 最多 ${boardSession.maxFullRefreshesPerBoot} 次，ALDO2 关断读回至下次使能至少 ${boardSession.minRefreshIntervalMs} ms，最多 ${boardSession.maxInFlightFrames} 帧在途并只保留最新候选；该会话尚未在自制板完成实现或联合实测，不能报告已验收。`,
    `已认证板型在启动完成 PMIC 身份与 ALDO2 安全关断读回后自动开放 LAN 页面会话，但开机不使能面板；首帧仍核对复位、状态与 BUSY。页面会话采用基线差分规划：桌面端每个 revision 仍传完整 CTF1 帧，设备与最后确认的物理基线比较，在不刷新、实验性窗口局刷、整帧 PartAll 与全刷之间自动选择；Action/Back、侧键导航和电脑更新均使用同一脏区与预算规则，不天然强制全刷。窗口局刷在激活前无法认证或失败时封闭降级为全刷，激活后失败则使基线失效且不回 ACK，下一次接受的当前帧必须全刷；窗口局刷与整帧 PartAll 共享连续最多 ${boardSession.partialLimit} 次的局刷预算。活动期保持 ALDO2，闲置 ${boardSession.idleSleepSeconds} 秒后深睡、关断并使基线失效；无固定刷新冷却。测试期每 boot 最多 ${boardSession.maxFullRefreshesPerBoot} 次全刷、${boardSession.maxRefreshAttemptsPerBoot} 次总激活，最多 ${boardSession.maxInFlightFrames} 帧在途并只保留最新候选；该 v5 策略的窗口局刷与自动规划仍须在自制板联合实测，不能报告已验收。`,
  );
  return [
    [
      "firmware/bringup/include/board_config.h",
      header +
        adaptiveHeader +
        installedMacros("BOARD", board.buttons) +
        addresses,
    ],
    ["hardware/boards/continue-epd-v1_2-pins.md", table + adaptivePanel],
  ];
}
