# Build And Test Notes For Haiku

Historical EC bring-up notes. For ASUS C202S / Google Terra on Beta 6, use
the PS/2 build in [the current README](../README.md). The default EC keyboard
now rejects its unverified synthetic keymap. The instructions below describe
the experimental EC path, not the supported Terra keyboard path.

## Current Execution Model

The working target path is now a normal Haiku keyboard driver, not a custom
input_server add-on.

Kernel side:

- `cros_ec_keyboard` publishes `/dev/input/keyboard/cros_ec/0`.
- The driver probes the ChromeOS EC LPC memmap on x86 systems.
- EC host command protocol v3 is used for command exchange.
- `EC_CMD_GET_NEXT_EVENT` is used when firmware supports it.
- `EC_CMD_MKBP_INFO` current-state polling remains as a sync fallback.

Userland side:

- Haiku's existing keyboard input_server add-on can open the published device.
- A separate probe tool can inspect matrix, button, switch, and raw MKBP state.

## Host Build

From the repository root:

```sh
scripts/build_haiku_driver.sh
```

The script stages the overlay into `third_party/upstream/haiku/`, invokes the
Haiku build system, and copies the linked driver to:

```text
out/haiku-driver/cros_ec_keyboard
```

The build script also repairs one known local failure mode: a stale extracted
`gcc_syslibs_devel` package with kernel libraries replaced by host/user-space
symlinks. If that poisoned package extraction is found, the script removes the
extracted package directory so Haiku's build can restore the real kernel
archives.

## Hardware Install Bundle

After a successful host build:

```sh
scripts/make_haiku_install_bundle.sh
```

This creates:

```text
out/haiku-cros-ec-install/
out/haiku-cros-ec-install.tar.gz
```

Copy the archive to the Haiku Chromebook and follow:

```text
docs/real_hardware_checklist.md
```

The short version on Haiku is:

```sh
./scripts/build_haiku_probe_tool.sh
./scripts/install_haiku_driver.sh \
  --driver ./cros_ec_keyboard \
  --probe ./build/haiku-tools/cros_ec_probe
```

If the target Haiku install does not have a compiler yet, skip the probe build
and install only the driver.

## Distributable Haiku Package

After the driver has been built, a native Haiku package can be produced with:

```sh
scripts/make_haiku_driver_package.sh
```

The default output is:

```text
out/haiku_cros_ec_keyboard-0.1.0-1-x86_64.hpkg
```

The package places the driver in Haiku's packaged system driver layout:

```text
add-ons/kernel/drivers/bin/cros_ec_keyboard
add-ons/kernel/drivers/dev/input/keyboard/cros_ec/0
```

If `build/haiku-tools/cros_ec_probe` exists, the package also includes:

```text
bin/cros_ec_probe
```

The package script only packages existing binaries. It does not build the
driver or probe tool. Before public distribution, confirm the license metadata
and version number match the intended release.

Install the generated package on Haiku with:

```sh
pkgman install ./out/haiku_cros_ec_keyboard-0.1.0-1-x86_64.hpkg
```

Remove it with:

```sh
pkgman uninstall haiku_cros_ec_keyboard
```

## Probe Tool

The probe tool is Haiku-native because it uses Haiku's ioctl ABI:

```sh
scripts/build_haiku_probe_tool.sh
```

After installation and reboot:

```sh
cros_ec_probe --watch
```

The probe reports:

- keyboard matrix size
- driver feature flags
- selected `GET_NEXT_EVENT` version
- supported/current EC button bits
- supported/current EC switch bits
- raw MKBP event payloads

## VM Reality Check

The local Haiku VM can prove that the kernel add-on builds and links inside the
Haiku tree. Stock QEMU does not emulate a ChromeOS EC LPC device, so it cannot
prove real keyboard input for this driver without a custom EC device model.

The controlled pre-hardware coverage is therefore:

- host protocol and matrix unit tests
- host MKBP button/switch contract tests
- host raw-event pipeline tests
- real Haiku kernel add-on build
- real hardware probe path

## Bring-Up Order On Real Hardware

1. Install the driver while a USB keyboard is still available.
2. Reboot.
3. Verify `/dev/input/keyboard/cros_ec/0` exists.
4. Run `cros_ec_probe --watch`.
5. Press built-in keyboard keys and observe raw events.
6. Press power, volume, brightness, and screen lock keys if present.
7. Close/open the lid only if you have a safe way to recover the machine.
8. Replace the synthetic matrix keymap once raw matrix positions are known.

## Known Limits

- The built artifact is for x86_64 Haiku and the LPC EC path.
- If the machine is actually an ARM Chromebook such as some C201 models, this
  driver will not bind.
- If the machine is an Intel Celeron Chromebook such as many C202 models, LPC
  is a plausible first target.
- The final model-specific matrix-to-Haiku keycode table is still unknown.
- Interrupt delivery is not wired yet; polling keeps the first hardware path
  simple and observable.
