# New-board display adapter checks

Run `./firmware/continue-board/tests/run-display-host.ps1` from the repository root.
The script only compiles and runs host executables under `build/host/display`.
It does not open serial ports, flash a board or modify cached device data.

The 2026-10-18 board is held with USB and display FPC at the bottom. The user photo
showed a vertical reflection: left-to-right word order survived, but the footer
appeared at the top with upside-down glyphs. The board adapter therefore reverses
the rows of its transient 528 x 792 frame after composing local feedback. The
unchanged shared UC8279 driver then rotates clockwise, producing controller
coordinates `(ramX, ramY) = (logicalY, logicalX)`. CTF2 transport, cache SHA-256,
frame IDs, revisions, canonical web pixels and the shared driver stay unchanged.

`display-orientation-test.c` compiles the actual production display task and
links the actual UC8279 driver. A fake SPI panel captures the real 0x13 RAM writes.
The test decodes the observed mounting independently as physical X = RAM row and
physical Y = RAM column, then compares every physical pixel to a canonical frame.
Asymmetric home-image and text fixtures include four unequal corner markers and
screen-edge bits. Other cases cover local feedback with and without a cached page,
unchanged repeated updates, cache-read failure and refresh failure. The expected
feedback uses the real `cb_feedback_frame`, so translated text and bitmap glyphs
receive the same whole-frame transform without font-specific assumptions.

The cases also check that the source cache bytes never mutate, a repeated request
does not flip again or trigger an unnecessary refresh, and the displayed frame ID,
revision and reply context become confirmed only after the successful driver call.
Local feedback remains unconfirmed for phone authorization. A failed read/refresh
clears display/context validity and cleans up before requesting an error indication.

`display-cancellation-test.c` permanently incorporates the seven previously isolated
adapter regressions: a fast full-queue REC pulse, continuing REC, SPI failure,
deadline failure, BUSY timeout, cancellation plus cleanup failure, and SPI failure
plus cleanup failure. A per-attempt latch prevents callbacks from resuming after
REC becomes idle and preserves the queued replacement notice. Real errors still
latch display fault; cleanup errors preserve their specific message and safePower
lock. Only a real failure after safe cleanup requests the error indication; normal
REC cancellation and unsafe cleanup do not blink.

These are pixel-stream, scheduling and resource-cleanup tests. Physical panel
orientation, readable Chinese text and orange light timing still require inspection
of the new 1.0.2 image on the board. The earlier 30-second BUSY timeout happened
while the user confirmed the panel was disconnected; it is not evidence that this
orientation or cancellation patch fixes a waveform fault.
