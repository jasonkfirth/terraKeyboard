# Chromebook Touchpad Probe Notes

## Important Correction

The built-in Chromebook keyboard is commonly EC-backed.

The built-in touchpad often is not.

In Linux, many Chromebook touchpads are handled by one of these driver
families instead:

- `i2c-hid`
- `hid-multitouch`
- `elan_i2c`
- `cyapa`

There are EC touchpad-related commands in `cros_ec_commands.h`, but that does
not mean the generic Linux laptop touchpad path is the ChromeOS EC keyboard
driver plus a matching EC touchpad driver.

## What To Identify On Real Hardware

Before pulling a Linux touchpad driver into this tree, identify:

1. the ACPI HID or compatible string for the touchpad
2. the bus used by the touchpad
3. whether Linux binds `i2c-hid`, `elan_i2c`, `cyapa`, or something else

## Linux Commands To Run On The Target Chromebook

When we have access to Linux on the same machine, collect:

```text
dmesg | grep -i -E "touchpad|trackpad|i2c|hid|elan|cyapa|goodix"
grep . /sys/bus/i2c/devices/*/name
grep . /sys/bus/acpi/devices/*/hid
grep . /sys/bus/acpi/devices/*/status
```

If `libinput` is available, also capture:

```text
libinput list-devices
```

## What To Look For

Common signs:

- `PNP0C50` usually points at an I2C HID path
- `ELAN*` identifiers usually point at an ELAN path
- `CYAP*` or Cypress naming usually points at `cyapa`

## Haiku Port Consequence

Keyboard-first is still the best first milestone.

Once the keyboard works, the touchpad branch should be chosen using the real
hardware ID, not by guessing from the EC code alone.

## Other Devices Mentioned During Bring-Up

The ChromeOS EC can expose useful laptop controls, but it is not the owner of
every Chromebook device.

Likely EC-adjacent:

- power button
- volume buttons
- brightness buttons
- screen lock button
- lid state
- tablet mode
- detachable base state
- front proximity state

Likely separate subsystem work:

- touchpad through I2C HID, ELAN I2C, Cypress `cyapa`, or HID multitouch
- eMMC through the SD/MMC host controller stack
- sound through the board's audio controller and codec path
- Bluetooth through USB, UART, or SDIO depending on board design

The practical rule is simple: use the EC driver for controls Linux wires
through `cros_ec_keyb.c`, and use hardware IDs for everything else.
