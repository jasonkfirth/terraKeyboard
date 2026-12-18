# Haiku ChromeOS EC Port Plan

## Scope

The Haiku implementation is staged through `haiku_overlay/`. The
[Linux reference index](../third_party/linux_cros_ec/README.md) lists the
upstream sources used for local reference.

The immediate goal is a daily-usable built-in Chromebook keyboard on Haiku.
The first production-shaped target is:

1. Probe the ChromeOS EC on x86 LPC.
2. Exchange EC host command protocol v3 packets.
3. Fetch MKBP keyboard matrix events.
4. Track Linux-compatible MKBP button and switch bitmaps.
5. Publish a standard Haiku keyboard device.
6. Keep raw diagnostics available for real hardware bring-up.

## Linux Behavior We Mirror

The important Linux references are:

- `drivers/platform/chrome/cros_ec_proto.c`
- `drivers/input/keyboard/cros_ec_keyb.c`
- `include/linux/platform_data/cros_ec_commands.h`

The Haiku code now mirrors these contracts:

- `EC_CMD_GET_CMD_VERSIONS` is used to choose a supported
  `EC_CMD_GET_NEXT_EVENT` version.
- `GET_NEXT_EVENT` versions above 3 are capped to version 3 for the current
  protocol helper, matching Linux's defensive behavior.
- `EC_MKBP_HAS_MORE_EVENTS` is stripped from the event type and retained as a
  queue-drain hint.
- Key matrix payloads are delivered to the matrix decoder.
- Button bitmap payloads cover power, volume up/down, recovery, brightness
  up/down, and screen lock.
- Switch bitmap payloads cover lid open, tablet mode, base attached, and front
  proximity.
- The raw Haiku debug/probe path preserves the EC lid bit as "lid open".
  Linux reports `SW_LID` as "lid closed", so the inversion is documented in
  the shared descriptor table instead of hidden in transport code.

## Architecture

### Layer 1: EC transport

Responsibility:

- detect the EC transport
- serialize host commands
- return EC result codes accurately
- avoid policy decisions

The implemented transport is x86 LPC:

- memmap signature check at the ChromeOS EC LPC memmap area
- host command protocol v3 through the LPC host command/status windows
- polling for early bring-up reliability

Future transports should be separate files:

- I2C
- SPI
- UART

### Layer 2: protocol helpers

Responsibility:

- build host request packets
- validate host response packets
- parse MKBP event payloads
- decode little-endian EC bitmap payloads
- select safe command versions

This layer lives in `src/common/CrosEcProtocol.*`.

### Layer 3: matrix and MKBP state

Responsibility:

- decode key matrix transitions
- apply ghost filtering
- keep supported/current EC button and switch state
- expose stable raw events for probe tooling

This layer lives in:

- `src/common/CrosEcKeyboardMatrix.*`
- `src/common/CrosEcMkbpInput.*`

### Layer 4: Haiku keyboard driver

Responsibility:

- publish `/dev/input/keyboard/cros_ec/0`
- implement `KB_READ`
- queue raw bring-up events through private ioctls
- keep Haiku input policy separate from EC transport policy

## Hardware Coverage Position

Keyboard is first because it is the minimum usable-laptop milestone.

The same EC path may also expose:

- power button
- volume buttons
- brightness buttons
- screen lock button
- lid state
- tablet mode
- detachable base state
- front proximity state

Those are now queried and tracked. They are intentionally exposed through the
probe/raw ioctl path first because Haiku needs a clear consumer for each switch
before the kernel driver starts synthesizing broader system policy.

## Other Chromebook Devices

Not every broken Chromebook device is EC-backed.

Touchpad:

- often I2C HID, ELAN I2C, Cypress `cyapa`, or HID multitouch
- should be identified from real hardware IDs before porting a driver

eMMC:

- normally belongs to the SD/MMC host controller path, not the EC keyboard path

sound:

- may involve Chromebook-specific Intel SST/SOF, I2S codec, ACPI topology, or
  firmware configuration work
- should be treated as its own subsystem investigation, not an EC keyboard
  feature

Bluetooth:

- usually USB, UART, or SDIO depending on board design

The EC driver should stay focused and become a reliable foundation, not a junk
drawer. Once the keyboard works, hardware IDs should drive the next port.

See also:

- `docs/audio_probe_notes.md`

## Immediate Unknowns

- the exact Chromebook model
- whether the machine is C201-class ARM or C202-class Intel x86
- the final matrix-position to Haiku-keycode table
- the interrupt path for the EC on Haiku
- which non-keyboard devices are actually blocked by missing Haiku drivers

## Upstreaming Standard

Before this is a credible upstream candidate:

- the LPC driver must survive real hardware boot and shutdown cycles
- the keymap needs to match the target board
- raw debug ioctls should either be documented as private bring-up ABI or
  removed before upstreaming
- non-LPC transports should be added only with real hardware evidence
- comments should continue explaining protocol choices, not line-by-line code
