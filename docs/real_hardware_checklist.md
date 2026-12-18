# Real Hardware Checklist

Historical EC checklist. For the selected ASUS C202S / Google Terra, use the
[Beta 6 acceptance checklist](beta6_hardening.md) and PS/2 module instead.
Do not install the old EC package as a Terra keyboard fix.

This is the practical checklist for testing the ChromeOS EC keyboard driver on
the target Haiku Chromebook.

## Before Booting The Chromebook

On the Linux build machine:

```sh
scripts/run_tests.sh
scripts/build_haiku_driver.sh
scripts/make_haiku_install_bundle.sh
```

Copy this archive to the Haiku Chromebook:

```text
out/haiku-cros-ec-install.tar.gz
```

Keep a USB keyboard nearby. The whole point is to stop needing it, but first
boot is not the time to be brave for no reason.

## Install On Haiku

In Terminal on the Chromebook:

```sh
tar -xzf haiku-cros-ec-install.tar.gz
cd haiku-cros-ec-install
```

If a compiler is available:

```sh
./scripts/build_haiku_probe_tool.sh
./scripts/install_haiku_driver.sh \
  --driver ./cros_ec_keyboard \
  --probe ./build/haiku-tools/cros_ec_probe
```

If no compiler is available:

```sh
./scripts/install_haiku_driver.sh --driver ./cros_ec_keyboard
```

Then reboot.

## After Reboot

Check that the device node exists:

```sh
ls -l /dev/input/keyboard/cros_ec/0
```

If the probe tool was installed:

```sh
/boot/home/config/non-packaged/bin/cros_ec_probe --watch
```

Do not run `EC_CMD_HELLO` or force protocol 2 during C202S bring-up. The EC
reports protocol 3 support through its memory map, and the legacy hello path
reset the real machine during testing.

On the ASUS C202S / Terra machine tested here, the built-in keyboard did not
appear as a ChromeOS EC MKBP keyboard. ACPI exposed it as `\_SB_.PCI0.PS2K`
with HID `GOOG000A` and compatible IDs `PNP0303` / `PNP030B`. Haiku's PS/2
driver sent a keyboard reset, then timed out waiting for the interrupt-driven
command response even though a diagnostic read later saw the expected PS/2
bytes `0xfa` and `0xaa`.

Do not repeatedly drain PS/2 data port `0x60` during live testing. Single-byte
diagnostic reads helped identify the stuck response, but repeated manual reads
were followed by a hard lock on the test machine. Prefer status-only checks and
kernel-side command-response polling experiments.

Expected useful signs:

- matrix rows and columns are non-zero
- `mkbp_fifo=yes` on firmware that supports `GET_NEXT_EVENT`
- supported button or switch masks are non-zero on machines exposing them
- pressing built-in keys produces raw matrix events
- pressing power, volume, brightness, or screen lock produces button events

If the built-in keyboard starts producing desktop input, capture the raw matrix
events anyway. We still need the real board keymap before calling this done.

## Build A Package After A Successful Test

Once the driver works on the target hardware, create a distributable Haiku
package from the same tested binaries:

```sh
cd /boot/home/Haiku_cros
./scripts/make_haiku_driver_package.sh \
  --driver ./out/haiku-driver/cros_ec_keyboard \
  --probe ./build/haiku-tools/cros_ec_probe
```

The default output is:

```text
out/haiku_cros_ec_keyboard-0.1.0-1-x86_64.hpkg
```

Use `--version` for a real release version, for example:

```sh
./scripts/make_haiku_driver_package.sh --version 0.1.0-2
```

To test the package install path, remove the non-packaged test install first,
then install the package and reboot:

```sh
rm -f /boot/home/config/non-packaged/add-ons/kernel/drivers/bin/cros_ec_keyboard
rm -f /boot/home/config/non-packaged/add-ons/kernel/drivers/dev/input/keyboard/cros_ec/0
pkgman install ./out/haiku_cros_ec_keyboard-0.1.0-1-x86_64.hpkg
```

## Information To Capture

Save or write down:

- exact Chromebook model
- CPU family
- whether it is closer to C201 ARM or C202 Intel x86
- `cros_ec_probe` startup output
- raw events for several known keys
- whether power, volume, brightness, and screen lock produce events
- whether lid/tablet/base/proximity state appears sane
- any kernel log lines mentioning `cros_ec_keyboard`
- any audio controller, codec, DSP, SST, SOF, or I2S device names visible in
  `listdev` or syslog
- whether the machine reports `GOOGLE-Terra-1.0`, `chtrt5650`, `RT5650`, or
  nearby audio names

Useful files or tools:

- Haiku Log Viewer
- `/boot/system/var/log/syslog` if present
- `listdev`
- `ls -l /dev/input/keyboard`

## Backout

If the driver causes trouble, boot with the USB keyboard and remove:

```sh
rm -f /boot/home/config/non-packaged/add-ons/kernel/drivers/bin/cros_ec_keyboard
rm -f /boot/home/config/non-packaged/add-ons/kernel/drivers/dev/input/keyboard/cros_ec/0
```

Then reboot.

The installer backs up replaced files with `.backup-YYYYMMDD-HHMMSS` suffixes,
so restoring an earlier local driver is just a matter of moving that backup
back into place.

## Interpreting Failure

No `/dev/input/keyboard/cros_ec/0`:

- the driver did not publish
- the symlink install path is wrong
- Haiku did not load the add-on

Device exists but probe cannot get info:

- ioctl ABI mismatch
- driver opened but hardware startup failed
- EC LPC path may not be present on this model

Probe gets info but no key events:

- EC may require interrupts or a different polling command path
- matrix size may not match the current decoder assumptions
- the board may not use the LPC transport

Keyboard events exist but keys are wrong:

- this is progress
- capture matrix positions
- update the board-specific matrix-to-Haiku keymap

Machine is C201-class ARM:

- this x86 LPC driver is probably the wrong transport
- identify the EC bus from Linux before continuing
