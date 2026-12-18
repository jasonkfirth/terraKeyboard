# Haiku Tree Integration

This page describes the experimental EC overlay. Terra's keyboard uses the
PS/2 module documented in [the current README](../README.md). The EC keyboard
is disabled by default until a real board keymap is available.

## Why This Exists

The ChromeOS EC keyboard driver needs to build inside a real Haiku source tree.
That gives it:

- Haiku's kernel driver build rules
- Haiku's private driver and input headers
- the same add-on layout used by upstream drivers
- compatibility with the existing keyboard input_server path

This repository therefore keeps two layers:

- portable EC code in `src/common/`
- a staged Haiku overlay in `haiku_overlay/`

The overlay is copied into `third_party/upstream/haiku/` before building.

## Layout

- `third_party/upstream/haiku/`
  - local upstream Haiku checkout
- `haiku_overlay/src/add-ons/kernel/drivers/input/cros_ec_keyboard/`
  - Haiku driver sources
- `src/common/`
  - shared ChromeOS EC protocol, matrix, and MKBP input helpers
- `src/haiku/shared/`
  - shared private ioctl definitions
- `tools/haiku/`
  - Haiku userland bring-up tools

## Scripts

- `scripts/clone_haiku_sources.sh`
  - clones or updates `haiku` and `buildtools`
- `scripts/prepare_haiku_tree.sh`
  - copies the overlay and shared sources into the Haiku tree
  - patches Haiku's input driver `Jamfile`
- `scripts/build_haiku_driver.sh`
  - stages the tree
  - configures Haiku when needed
  - invokes `jam cros_ec_keyboard`
  - copies the result to `out/haiku-driver/cros_ec_keyboard`
- `scripts/make_haiku_install_bundle.sh`
  - creates the archive used for real hardware testing

## Driver Shape

The staged driver is a legacy Haiku keyboard driver that publishes:

```text
/dev/input/keyboard/cros_ec/0
```

That keeps it on Haiku's normal keyboard path:

1. `cros_ec_keyboard` publishes a standard keyboard device.
2. Haiku's existing keyboard input add-on opens it.
3. Desktop keyboard messages flow through the normal input_server route.

## Transport Path

The implemented transport is x86 LPC.

Why LPC first:

- many older Intel Chromebooks expose the EC this way
- it is the shortest path for a likely C202-class machine
- it avoids guessing at I2C/SPI glue before hardware IDs are known

What it does:

- probes the EC LPC memmap signature
- sends host command protocol v3 packets
- queries keyboard matrix info
- detects `EC_CMD_GET_NEXT_EVENT` support
- drains MKBP event FIFO when available
- falls back to current matrix/button/switch polling

## What Is Real Already

The staged driver has real code for:

- LPC probing
- EC host command exchange
- command version discovery
- `GET_NEXT_EVENT` FIFO draining
- matrix polling fallback
- MKBP button and switch state tracking
- translation into `raw_key_info`
- `/dev/input/keyboard/cros_ec/0` publication
- private debug ioctls for matrix, raw events, and EC commands
- host-side protocol/matrix/MKBP tests
- a real Haiku kernel add-on build

## What Still Requires Hardware

- confirming the target model uses the LPC EC path
- confirming the EC responds on Haiku outside Linux
- replacing the synthetic keymap with the board's real matrix map
- deciding which Haiku subsystem should consume lid/tablet/base/proximity state
- wiring interrupts after polling proves correctness

## Runtime Next Step

Use `docs/real_hardware_checklist.md` on the target Chromebook.

The driver is built and bundled before hardware day. The first physical test
should verify:

- the device node appears
- `cros_ec_probe` can read device info
- built-in key presses produce raw matrix events
- supported button and switch masks match expectations
