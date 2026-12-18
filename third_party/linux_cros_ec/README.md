# Linux ChromeOS EC Source Snapshot

This directory contains upstream Linux ChromeOS Embedded Controller source
files downloaded on 2026-04-21 for Haiku porting work.

Upstream source:

- Repository: `https://github.com/torvalds/linux`
- Branch used: `master`
- Downloaded paths:
  - `drivers/platform/chrome/`
  - `drivers/input/keyboard/cros_ec_keyb.c`
  - `include/linux/platform_data/`

Current contents focus on:

- EC protocol and transport code
- The Linux ChromeOS EC keyboard driver
- Supporting EC command and protocol headers

Important note for touchpad work:

ChromeOS keyboards commonly talk through the EC, but touchpads are often
separate devices using other Linux driver stacks such as `i2c-hid`,
`hid-multitouch`, `elan_i2c`, or `cyapa`.

Before pulling a Linux touchpad driver for Haiku, identify the actual
touchpad hardware on the target Chromebook so we vendor the right code.
