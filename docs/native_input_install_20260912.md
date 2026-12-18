# Terra input drivers: native Beta 6 build, 2026-09-12

## Scope and initial state

Requested: compile and install the maintained keyboard and touchpad sources
from `E:/Haiku/terraKeyboard` and `E:/Haiku/terraTouchpad` on the Chromebook.
The keyboard path is the patched PS/2 bus manager. The EC keyboard experiment
is not part of this installation.

The existing authenticated telnet session reaches the Chromebook.
The machine reports Haiku R1~beta6 hrev59866+79, x86_64, and
boots from BFS `/dev/disk/mmc/0/2`. No USB installation is in scope this pass.
There is no audio testing or audio-driver change. Reboot, explicit module reload,
input_server restart and physical input acceptance remain separate steps.

Observed loaded overrides, all predating the September 11 hardening:

| Component | Existing override | File date |
| --- | --- | --- |
| PS/2 keyboard bus manager | `/boot/home/config/non-packaged/add-ons/kernel/bus_managers/ps2` | May 18 |
| PCH I2C bus | `/boot/home/config/non-packaged/add-ons/kernel/busses/i2c/pch_i2c` | May 16 |
| ELAN input driver | `/boot/home/config/non-packaged/add-ons/kernel/drivers/input/i2c_elan` | May 16 |
| Mouse input-server add-on | `/boot/system/non-packaged/add-ons/input_server/devices/mouse` | May 16 |

`listimage 1` and `listimage 143` confirmed these loaded locations. The syslog
reported that PS/2 keyboard polling started and `/dev/input/keyboard/at/0` was
published. It also contained ELAN scheduling/transfer errors. Those observations
do not prove the keyboard failure's cause or establish new-driver behavior.

Original SHA-256 values in the same component order:

```text
ef06b48ee034c70e6b1c448bd9ab1a35d9760bc192911aac220879e721976700
ce4865aa8f322152b1a5d43614ca625426fb63894bef458728835041b70076ca
56c9790da505fbbfd6bddd856d253f50e1c237a6ac9627f3c6510b5aac3afd0d
62e4f6f000ce42551225a9dc389a3a1ac38963076b23600de1a90404982a2d05
```

## Source and pre-install checks

Native working directory: `/boot/home/terra_input_beta6_20260912`.
Its `haiku` subdirectory is a fresh shallow Git checkout of the exact pinned
commit `c7bb70de354d1d816785909391e86b349ae5a3b6`. No historical vendor tree was
reset or replaced. Touchpad source/patch parity passed before applying the
maintained overlay. Both PS/2 patches applied with full context.

Transferred source archives and later build-script fixes are retained under
`E:/Haiku/terraKeyboard/out/input-beta6-20260912`.

```text
b56b386c2a87313cdb45a9e34b3fd7be357a745ed0f49f98c4ff133eee4bd8a3  keyboard-sources.tar.gz
279b3474adf0dc1505e95320897cae686f1f21cc878513c913b19d03ee363eeb  touchpad-sources.tar.gz
82db498d5e1a55efa557386645bbbe036faec67ab37654bb828716e272bafef7  PS/2 command patch
8508bbb6f587183e9ffb5a91ad2f6498d7480752d9b0fd35f4b85a1a70e908fc  PS/2 keyboard patch
70d1c1c4297d58333908564a2e2d229d6798813737f1ca91805471a37ce003a9  touchpad patch
```

Fresh checks completed before installation:

- PS/2: 22 target-header syntax/object checks passed, with the same 55 upstream
  warnings per phase as the previous baseline; 131 dependencies audited.
  Result: `build/beta6-verification/20260912T203654Z-79acfe2c/summary.json`.
- PS/2: command, mixed-input, deadline, IRQ/timer and close regressions passed.
- Existing PS/2 installer: all 12 host tests passed.
- Touchpad: 100,438 host assertions passed.
- Touchpad: native-target Clang compilation and static analysis passed for all
  six maintained production translation units.
- New coordinated installer: ShellCheck passed. Host tests passed dry-run,
  complete-set backup/replacement, stale-artifact refusal, and rollback after
  failure on the fourth rename. The tests use fake files and OS identity; they
  do not load drivers or replace runtime acceptance testing.

The installed SDK and pinned source also match byte-for-byte for these six
interfaces: `keyboard_mouse_driver.h`, `touchpad_settings.h`, `Drivers.h`,
`module.h`, `KernelExport.h`, and `device_manager.h`.

## Native build setup

The target has GCC 13.3.0 and Haiku Jam 2.5-haiku-20211029. Configure initially
stopped because Python was absent. Installing `python3.14-3.14.7-1` satisfied
that build dependency, without an OS or driver package upgrade. The package
manager retained `state_2026-09-12_16:30:32`.

Configure then succeeded in `haiku/generated`. The first PS/2 build exposed
an absolute `HAIKU_TOP` environment leak into Jam, which requires a relative
build variable. Both projects' wrappers now unset that variable inside their
Jam subshell, after selecting the working directory. The shell wrapper still
retains its absolute source path for verification and artifact collection.

```text
3dd435f64d81d68283747d46fe54211d157e67fd534d6f10bf008824953c1596  corrected keyboard build wrapper
6012a317b1d54d70eb498dcdd10b1ee9ce8f6a26bfc31affaefba5f1b66a9484  corrected touchpad build wrapper
```

Native build logs, artifacts and actual installation results are recorded below
as they complete. Until that section records success, do not treat the source
checks as an installed release.

## Build and installation result

The corrected PS/2 native build completed successfully (878 updated targets;
`keyboard-build-2.log`, exit file value 0). Its linked module hash is
`7b939d031d64f3d38bd2b2892c6b851018eedeeede8013ec3e5125f64003294f`.
The existing installer accepted its kernel version, source revision, patch
hashes and ELF type in a dry run. The receipt is alongside the module in
`keyboard/out/native-beta6`.

The PS/2 module needs 51 strong dynamic symbols, PCH I2C needs 20, and ELAN
needs 13. All were found, with their ELF versions, in the installed SDK's
`/boot/system/develop/lib/_KERNEL_`. This was a read-only comparison with
`verify_haiku_input_symbols.py`, not module loading. The native Jam kernel
dependency records a build-relative kernel.so name, as do the installed local
and packaged PS/2 modules. Haiku's kernel loader resolves these imports and
versions against its resident kernel image; this is not a missing on-device
file that should be fixed by deploying the built kernel.

The complete touchpad build succeeded with two compiler jobs (1,412 updated
targets, `touchpad-build.exit` value 0). The linked mouse add-on's 110 strong
imports resolve against the installed libbe, libroot, libstdc++, libgcc_s and
input_server images. The symbol check also rejected an intentionally unsuitable
export image. InputServerDevice.h, Message.h, Looper.h and InterfaceDefs.h also
matched the installed SDK. These checks do not prove runtime correctness.

The native package `haiku_terra_touchpad-0.2.0-1-x86_64.hpkg` was created
successfully, with SHA-256
`b1b71b5729d44869b1a4bc2c4dd70d21eff68e94aa51b4e752886aca325effd8`.
It is retained in the touchpad project's `dist/` alongside the untouched older
package. Its component binaries and provenance files are retained locally in
`E:/Haiku/terraTouchpad/out/native-beta6-20260912`.

Installation completed with exit 0 and `INPUT_SET_INSTALLED`. All four original
files were preserved in `/boot/home/terra_input_beta6_20260912/input-backup`.
The installed files were read back and match these native build hashes:

```text
7b939d031d64f3d38bd2b2892c6b851018eedeeede8013ec3e5125f64003294f  ps2
83a8d13a67752c2fdaac0b3a6cde64d642f38ba23a551a08fb18747345f4899f  pch_i2c
325de621bc5f6a0f8aa15fb4a34146e16bdc2a46c9b51d599c13f49201026557  i2c_elan
4dcea77d1917bf843476f9fac5c378d422a8d74ed98039a4decd40c18d2c43e3  mouse
```

The set installer was corrected after reviewing Haiku's AddOnMonitorHandler
and input-server AddOnManager. The monitor can reload changed add-ons and does
not ignore dotfiles. Temporary files therefore live outside watched add-on
directories, with a same-volume check before atomic rename. Do not replace a
loaded executable by truncating it in place. An automatic mouse reload can
briefly expose the stock fallback; the script does not explicitly restart the
server or reload kernel modules.

After installation, input_server was still team 143, with mouse image 7722.
Kernel images remained PS/2 7801, PCH I2C 3560 and ELAN 4070. Thus the observed
loaded images were unchanged despite the on-disk updates. The remote shell
remained responsive and the reviewed syslog tail showed no new input errors.
No reboot or physical typing, gesture, suspend/resume or close/reopen acceptance
test was performed. These remain required before declaring the issue resolved.

The local transfer directory also retains `input-install-records.tar.gz`, which
contains the original four binaries, native build logs, installation log and
the final installation and symbol-check scripts. Its SHA-256 is
`858f3d1d5c68c3ecdfa32315036d4ff9b084577b6c11ab1681da18e59cfc276d`.
The final installed script hash is
`e4ecd436d528d60a9aa13618d448de0f31f44ad03ecfc3ddffefdae379c4732b`.

## Post-reboot inspection, September 13

The first requested remote reboot could not be sent because both known
addresses were unreachable. The user subsequently rebooted manually.
Telnet to the Chromebook then succeeded. The initial uptime was four minutes,
and `/boot` was again BFS `/dev/disk/mmc/0/2`, R1~beta6 hrev59866+79.

All four installed file hashes still match the native builds above. Loaded
paths match the intended overrides. Image IDs after this boot were PS/2 7814,
PCH I2C 3560, ELAN 4070 and mouse 7737. Image IDs may repeat across boots;
they are not build identifiers. The standard keyboard add-on is image 7866.

Current-boot logs report `keyboard polling fallback started`, successful
publication of `input/keyboard/at/0`, and `keyboard found`. `fdinfo` confirms
input_server team 143 holds the keyboard node at fd 4 and the new ELAN node
`/dev/input/touchpad/i2c_elan/0` at fd 13. No raw input was consumed by the audit.

The touchpad also reports repeated `report read failed: -2147483632`, which
is `B_BAD_DATA` in the Beta 6 Errors.h. The maintained mouse reader retries
this status, but that does not establish that usable movement reports arrive.
The driver is loaded, not yet accepted as working. The combined syslog also
contains old-boot scheduling errors; do not mistake those for current messages.
Physical keyboard and touchpad confirmation was requested and remains pending.

No reboot, module replacement, input_server restart or audio operation was
performed during this inspection. The machine remained reachable at seven
minutes uptime.

<!-- end of native_input_install_20260912.md -->
