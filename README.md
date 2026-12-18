# Haiku Terra keyboard and ChromeOS EC work

The hardware target for this folder is the ASUS C202S / C202SA,
Google Terra, running Haiku R1 Beta 6 on x86_64.
This revision was natively built and installed on the Chromebook's Beta 6 eMMC
on September 12, 2026. Reboot activation and physical input testing are still
pending; installation alone does not establish production readiness. See the
[native build and installation record](docs/native_input_install_20260912.md).

Terra's built-in keyboard uses Haiku's **PS/2 bus manager**. Its ChromeOS EC
responds to discovery but rejected the MKBP keyboard commands during the
recorded hardware tests. Use the PS/2 patches and build script for this machine.

The touchpad is an **ELAN I2C clickpad**, ACPI `ELAN0000`, address `0x15`, on
`\_SB.PCI0.I2C6`. Its implementation is maintained separately in the adjacent
`Haiku_terraTouchpad` project. This folder does not contain that touchpad driver.
Do not install an old touchpad package over Beta 6 without checking its source
and ABI against that release.

## Keyboard build

Use a configured Haiku Beta 6 source tree and its matching development tools.
Do not use a random nightly kernel tree for a release kernel override.

```sh
export HAIKU_TOP=/path/to/haiku-beta6
scripts/build_haiku_ps2_bus_manager.sh
```

The source checkout must be at Beta 6 commit
`c7bb70de354d1d816785909391e86b349ae5a3b6`. The artifact is
`out/haiku-ps2/ps2_terra_keyboard_polling`, accompanied by a `.build-info`
receipt. Review the build
output, then install explicitly on the target:

```sh
scripts/install_haiku_ps2_bus_manager.sh --dry-run
scripts/install_haiku_ps2_bus_manager.sh
```

The installer requires the receipt, matching running/build kernel versions,
current patch hashes, and a matching linked x86_64 ELF artifact. It uses a
non-packaged override, stages the complete replacement, and preserves an
existing override in a uniquely named backup directory before renaming.
Keep a USB keyboard available during the first reboot and hardware test. See
`docs/terra_ps2_keyboard_success.md` for the earlier hardware evidence and
`docs/beta6_hardening.md` for the new changes and validation limits.
Existing EC packages under `out/` are historical artifacts, not rebuilt Beta 6
releases. They have been left untouched.

## EC diagnostic code

`haiku_overlay/` contains the experimental x86 LPC/MEC transport and EC keyboard
driver. Its synthetic matrix-position keycodes are not a verified physical
keymap. The default build therefore refuses to expose them as a usable
keyboard. `HAIKU_CROS_EC_ALLOW_SYNTHETIC_KEYMAP=1` is reserved for controlled
diagnostic builds and the simulated tests.

The `cros_ec_keyboard_probe` target exposes `/dev/misc/cros_ec/0` for explicit
diagnostics. Opening it does not start keyboard polling. Raw host-command
ioctls are disabled on the keyboard target; the probe target keeps the
restricted command allowlist. `EC_CMD_HELLO` remains prohibited because it
previously reset Terra. Do not load both EC targets at once: each module has
its own transport mutex and they would contend for the same physical EC.

The historical custom input_server add-on now refuses registration. Haiku's
standard keyboard add-on owns event delivery from the normal `KB_READ` ABI.

## Host verification

```sh
scripts/run_strict_host_compile.sh
scripts/run_cppcheck_strict.sh
```

The first command builds and runs the portable tests with strict GCC and Clang
warnings. Cppcheck also inspects the Haiku-facing source, but cannot replace a
target compiler, kernel ABI check, or hardware testing. Windows users can use
the installed MSYS2 compiler paths through `CXX`, `CLANGXX`, and `CPPCHECK`.
For the final PS/2 patch, set `PS2_SOURCE_DIR` to the patched module directory
printed by `verify_beta6_ps2.ps1`. The default is the historical vendor module,
which has deliberately not been edited in place.

The actual-driver concurrency tests run with `scripts/run_driver_tests.ps1`.
The pinned real-header checks are documented in
[Beta 6 kernel verification](docs/beta6_kernel_verification.md):

```powershell
./scripts/fetch_beta6_source.ps1
./scripts/fetch_beta6_sdk.ps1
./scripts/verify_beta6_kernel.ps1 -WarningsAsErrors
./scripts/verify_beta6_ps2.ps1
```

The last two commands produce compiler logs and relocatable ELF objects, not
installable modules. Full-module PS/2 checks retain warnings from upstream
sources. Read the logs rather than treating an ordinary compile as lint-clean.

<!-- end of README.md -->
