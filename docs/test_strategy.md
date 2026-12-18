# ChromeOS EC Test Strategy

## Purpose

The Haiku port needs as much confidence as possible before real Chromebook
hardware is available. The test suite therefore treats the portable EC helpers
as the contract between Linux reference behavior, the Haiku kernel driver, and
the Haiku probe tool.

## Current Test Runner

Run:

```sh
scripts/run_tests.sh
```

Useful variants:

```sh
scripts/run_tests.sh --list
scripts/run_tests.sh Protocol_SelectsHighestSupportedVersionAtOrBelowCap
scripts/run_tests.sh Pipeline_ButtonEventFeedsMkbpInputStateTracker
scripts/run_tests.sh MkbpInput_DescriptorTableMatchesKnownMasks
```

The host tests build with C++17 and warning flags.

## Stage 1: EC Request Preparation

Covered by `CrosEcProtocolTests.cpp`.

Checks:

- host request header fields
- payload copying
- checksum generation
- null payload rejection
- too-small output buffer rejection
- oversized payload rejection before header truncation

## Stage 2: EC Response Validation

Covered by `CrosEcProtocolTests.cpp`.

Checks:

- response version validation
- checksum validation
- payload length validation
- successful result detection
- unsuccessful result handling

## Stage 3: MKBP Event Parsing

Covered by `CrosEcProtocolTests.cpp` and `CrosEcPipelineTests.cpp`.

Checks:

- `EC_CMD_GET_NEXT_EVENT` payload parsing
- `EC_MKBP_HAS_MORE_EVENTS` masking
- payloadless event parsing
- little-endian 32-bit decoding
- short 32-bit payload rejection
- raw event capacity enforcement
- keyboard matrix event dispatch
- non-keyboard event rejection by keyboard-only dispatch

## Stage 4: Linux-Compatible Button And Switch Contract

Covered by `CrosEcMkbpInputTests.cpp` and `CrosEcPipelineTests.cpp`.

Checks:

- known button mask matches Linux keyboard driver definitions
- known switch mask matches command header definitions
- descriptor table covers every known bit
- lid-open polarity is documented instead of silently inverted
- unsupported bits are suppressed
- current state is masked against supported state
- repeated identical state does not report a false change
- reset clears support and current state
- button FIFO events feed the state tracker
- switch FIFO events preserve EC lid-open polarity

## Stage 5: Keyboard Matrix Decoding

Covered by `CrosEcKeyboardMatrixTests.cpp`.

Checks:

- layout validation
- key press transitions
- key release transitions
- unchanged state handling
- reset behavior
- ghost filter behavior
- unmapped-bit suppression

## Stage 6: Real Haiku Build

Covered by:

```sh
scripts/build_haiku_driver.sh
```

This proves the staged driver compiles and links as a Haiku kernel add-on.
The output is:

```text
out/haiku-driver/cros_ec_keyboard
```

## Stage 7: Hardware Probe

Covered on the target Haiku Chromebook by:

```sh
cros_ec_probe --watch
```

The probe verifies:

- device info ioctl
- selected MKBP FIFO version
- supported/current button masks
- supported/current switch masks
- raw MKBP event delivery

## What The Harness Cannot Prove Yet

- stock QEMU does not emulate a ChromeOS EC LPC endpoint
- Haiku interrupt delivery for the EC is not wired yet
- the target board's final matrix keymap is unknown
- touchpad, eMMC, sound, and Bluetooth are likely separate subsystem work

## Recommended Iteration Loop

1. Change portable code in `src/common/`.
2. Run `scripts/run_tests.sh`.
3. If the Haiku driver surface changed, run `scripts/build_haiku_driver.sh`.
4. Rebuild the install bundle.
5. Test on real hardware with the probe before trusting input_server behavior.
