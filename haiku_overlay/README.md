# Haiku Overlay Staging Tree

This directory contains Haiku-specific source files that are staged into an
upstream Haiku checkout.

Why this exists:

- the real keyboard driver must build inside the Haiku tree
- the driver uses Haiku's `Jamfile` structure and private kernel headers
- portable ChromeOS EC helpers and host tests stay outside the Haiku tree

## Staging Flow

1. Keep Linux-independent EC helpers in `src/common/`.
2. Keep Haiku driver sources in `haiku_overlay/`.
3. Run `scripts/prepare_haiku_tree.sh`.
4. Let the script copy files into `third_party/upstream/haiku/`.
5. Build with `scripts/build_haiku_driver.sh`.

The linked driver is copied to:

```text
out/haiku-driver/cros_ec_keyboard
```

## Current Driver

The staged driver targets x86 LPC first because that is the shortest route to
a working internal keyboard on likely Intel Chromebook hardware.

What it does:

- probes the ChromeOS EC LPC memmap
- sends EC host command protocol v3 packets
- detects `EC_CMD_GET_NEXT_EVENT` support
- drains MKBP FIFO events when available
- polls current matrix/button/switch state as a fallback
- publishes `/dev/input/keyboard/cros_ec/0`
- exposes private bring-up ioctls for device info, raw events, and EC commands
- tracks Linux-compatible EC button and switch bitmaps

## Current Limits

- x86_64 LPC only
- no I2C, SPI, or UART EC transport yet
- no interrupt wiring yet
- final board-specific matrix keymap still needs real hardware observation
- lid/tablet/base/proximity state is visible through probe tooling, but not yet
  handed to a wider Haiku power or mode subsystem

## Hardware Day

Build the driver and bundle from the repository root:

```sh
scripts/build_haiku_driver.sh
scripts/make_haiku_install_bundle.sh
```

Then copy `out/haiku-cros-ec-install.tar.gz` to the Chromebook and follow:

```text
docs/real_hardware_checklist.md
```
