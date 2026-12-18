# Beta 6 hardening

## Target and evidence

The selected machine is ASUS C202S / Google Terra, x86_64. The earlier hardware
record in `terra_ps2_keyboard_success.md` demonstrated input through
`/dev/input/keyboard/at/0`, not EC MKBP. Those observations predate these
changes and are not a hardware validation of this revision.

The official Beta 6 source branch is `r1beta6` in `haiku/haiku`. The source
revision inspected for this work is
`c7bb70de354d1d816785909391e86b349ae5a3b6`. Its private
`keyboard_mouse_driver.h` retains the `KB_READ` and `raw_key_info` interfaces.
Private interfaces still require building and testing against the release.

## Terra PS/2 changes

IRQ1, IRQ12, the command timer and the keyboard fallback timer share one
spinlocked status/data receive and dispatch path. Device commands no longer
discard unrelated keyboard or AUX bytes. The timer callbacks use Haiku's real
interrupt context, not a kernel polling thread pretending to be an interrupt.

A single absolute deadline bounds each command's writes, ACKs and reply data.
Command buffers are retired under the receive lock before returning, including
failure paths. Last keyboard close drains in-flight receive handlers and clears
the enabled flag before freeing its packet buffer. The patches and installer
are covered separately by host regression tests. See
[PS/2 implementation notes](PS2_Terra_hardening.md) for the lock order and patch
routes from pristine Beta 6 and the old local vendor snapshot.

## EC protocol and transport changes

Request and response headers use explicit little-endian byte access, avoiding
unaligned struct access and host-byte-order assumptions. Parsing rejects
reserved bits, bad checksums and truncated packets and clears stale payload
views on failure. Sparse command-version masks select only versions actually
advertised below the requested cap.

Matrix dimensions are checked as 32-bit values before narrowing. LPC response
lengths and result fields are exposed only after validating the complete packet;
a corrupt response is not misreported as a caller-buffer overflow. MKBP event
capacities match the selected command version. Normal empty-FIFO responses do
not fill syslog with per-poll messages. HELLO remains blocked in the probe ioctl.

## EC lifecycle and input delivery

The lifecycle mutex serializes the whole first-open and final-free operations.
A second opener cannot succeed while the first opener is still starting the
hardware. `close` marks its cookie closed and wakes waits; `free_cookie`
releases the hardware reference after outstanding operations have completed.
This also prevents a final close from stopping a concurrent new opener.

The polling flag uses Haiku atomic operations. Reader registration, queue
state, and current button/switch snapshots use the state mutex. Haiku condition
variables replace counting semaphores for queue readiness, so discarding raw
diagnostic events cannot leave semaphore credits for nonexistent data.
Timed waits use one absolute deadline even if another reader or a closing
handle wakes them repeatedly.

Desktop and debugger readers have independent keyboard streams. Overflow
switches a stream to state reconciliation, emitting outstanding releases
before new presses. A newly registered reader gets currently held keys without
replaying old taps. Kernel packets have their padding cleared, and queued
events are consumed only after a successful user-memory copy.

A sustained matrix-read failure releases held keys once a poll observes at least
half a second without a good snapshot and resets the decoder. Transport timeouts
and scheduling can delay that observation. Pending FIFO events are drained in bounded batches before
a newer matrix snapshot is processed, preventing old queued snapshots from
being interpreted after a newer poll.

The legacy input_server experiment was retired. It had no physical keymap,
could consume diagnostic events, and passed stack storage to the owning
message queue. The old kernel scaffold now refuses hardware binding and uses
`user_memcpy` for its remaining reference ioctl.

## Verification results, 2026-09-11

| Check | Result |
| --- | --- |
| Portable tests, GCC 16.1 with analyzer and strict warnings | 74 passed, empty compiler log |
| Portable tests, Clang 22.1.7 with `-Weverything` and documented exclusions | 74 passed, empty compiler log |
| Actual EC driver with simulated kernel, GCC and Clang | 15 lifecycle tests and default-keymap refusal passed on each |
| Actual LPC transport with simulated I/O, GCC and Clang | 12 passed on each |
| Actual patched PS/2 receive/command routines, GCC and Clang | Command, deadline, mixed-input and concurrency regressions passed |
| Installer in isolated destinations | 12 passed, including receipt/ELF rejection, dry-run and backups |
| EC against real pinned Beta 6 headers | 14 syntax/object checks passed with `-Werror`, zero warnings |
| Full patched PS/2 module against real Beta 6 headers | 22 syntax/object checks passed; 55 warnings per phase, all matching pristine upstream |

The host compiler logs are in `build/final-host/`. The actual driver source is
compiled by `scripts/run_driver_tests.ps1`, not reimplemented in the test. The
final GCC stress run repeated all 16 cases ten times without a failure; its log
is `build/tests/driver-final.log`. This is repeatability evidence, not exhaustive
race detection. The
LPC harness is documented in `tests/transport/README.md`. Run installer tests
with `node tests/InstallPs2Tests.js /path/to/bash`.

[Kernel verification details](beta6_kernel_verification.md) contain the pinned
source/package hashes, exact compiler arguments, output paths and dependency
audit. These checks produce ELF relocatable objects, not linked, loadable
modules. Host status constants and simulated I/O cannot establish kernel ABI or
hardware behavior. Cppcheck's full-tree report is a separate diagnostic pass;
upstream declarations and code are not made warning-free by these changes.

The final Cppcheck 2.21 exhaustive/inconclusive pass inspected 20 translation
units, including all three changed PS/2 sources from the complete Beta 6 stage.
It reported no errors and no diagnostics in the EC, portable, host-test or tool
sources. It still returned failure because 108 warnings remain: 100 in upstream
headers and eight PS/2 cast, constness and callback-signature recommendations.
Those findings remain visible in
`build/strict-workflow-20260911/lint-beta6-complete/cppcheck-strict.log`.
This is not a clean full-tree lint result. Do not change a callback's signature
just to satisfy a constness suggestion when the Haiku ABI requires that type.

To analyze the final PS/2 patch instead of the unchanged historical vendor
snapshot, point `PS2_SOURCE_DIR` at the module directory printed by the Beta 6
PS/2 verifier before running `scripts/run_cppcheck_strict.sh`.

## Remaining hardware acceptance

Before declaring this revision ready for everyday use on Beta 6, test the
fresh PS/2 module on Terra. The machine was unreachable over SSH during the
initial checks, so no installed module or boot configuration was changed.

- Verify a fresh native build and the release/version of the running kernel.
- Test every physical key, modifiers, rollover, held-key repeat, and releases.
- Test repeated open/close, debugger reads, and input_server restart.
- Test suspend/resume and repeated cold boots with and without a USB keyboard.
- Exercise the ELAN touchpad at the same time and check for lost PS/2 bytes.
- Confirm the original keyboard works after removing the local override.

The EC diagnostic path still lacks a verified board keymap, interrupt wiring,
and keyboard repeat support. Unsupported control ioctls report that fact.
It is not the production keyboard path for Terra.

<!-- end of beta6_hardening.md -->
