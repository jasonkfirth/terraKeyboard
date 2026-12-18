# ASUS C202S / Google Terra PS/2 hardening

This patch set replaces the experimental command polling and keyboard polling
thread. It targets Haiku r1beta6 at
`c7bb70de354d1d816785909391e86b349ae5a3b6`. The earlier keyboard-success notes
describe hardware evidence for the experimental implementation, not validation
of this revision. The sibling `Haiku_terra_ps2_keyboard` project was inspected
read-only; it contains the same implementation with older patch packaging.

## Patch routes

For a clean checkout of that commit, apply these in order:

1. `patches/haiku/ps2_polling_command_wait.patch`
2. `patches/haiku/ps2_keyboard_polling_fallback.patch`

For the current CROS vendor snapshot with both experimental pollers already
present, apply only `patches/haiku/PS2_legacy_polling_upgrade.patch`. Both routes
produce identical contents for the four changed files: `ps2_common.cpp`,
`ps2_common.h`, `ps2_dev.cpp` and `ps2_keyboard.cpp`.

All patches use eight lines of unified-diff context. The keyboard patch depends
on the command patch. Check and apply them sequentially; passing both filenames
to one `git apply --check` does not check the series against successive trees.
The builder checks the entire selected route in a temporary copy first. It
rejects unrecognized or partially patched source instead of using zero-context
matching. The current vendor and sibling trees were not edited during this work.

## Receive ownership

`gControllerLock` serializes thread-level controller transactions. `gPS2Lock`
serializes IRQ1, IRQ12, polling callbacks, device history, packet production,
command-state publication and command-buffer retirement. Thread callers disable
local interrupts before acquiring this spinlock. Receive handlers never acquire
the controller mutex, and no sleeping operation runs while holding the spinlock.

Controller operations change `sIgnoreInterrupts` under `gPS2Lock`. Acquiring that
lock waits for an IRQ which already passed the old flag to finish. The operation
then releases the spinlock before waiting on controller readiness. IRQ and timer
receivers can examine status but cannot consume data until suppression ends.

Each device command creates a periodic timer and cancels it before returning.
The timer consumes at most one byte per millisecond, through the same receiver
as hardware IRQs. Unrelated keyboard and AUX input follows existing device and
hotplug handlers, including make/break ordering; there is no discard-only command
polling path. Normal inactive/disabled-device and full-buffer behavior remains
the upstream behavior.

The runtime keyboard timer starts during successful initialization. It consumes
only keyboard bytes after setup, while the keyboard is active and enabled.
Idle AUX traffic remains IRQ-driven. During a device command, the command timer
also consumes AUX traffic, so an unrelated byte ahead of the reply is dispatched.

The timer callbacks run in real interrupt context. Merely disabling interrupts
inside a kernel thread would not establish that context. Haiku's
[pinned timer implementation](https://github.com/haiku/haiku/blob/c7bb70de354d1d816785909391e86b349ae5a3b6/src/system/kernel/timer.cpp)
calls timer hooks from `timer_interrupt()` and waits in `cancel_timer()` for a
callback executing on another CPU. Callbacks return the receiver's scheduler
request. Cancellation must run outside `gPS2Lock` to avoid deadlocking a callback.

Keyboard close takes the initialization mutex, then drains the receive spinlock
and clears the enabled flag before freeing its packet buffer and semaphore.
This covers the timer/IRQ versus last-close race without allocating or freeing
memory under a spinlock.

## Command bounds and lifetime

One absolute deadline covers controller writes, command/argument ACKs and reply
bytes after acquiring `gControllerLock`. A controller readiness wait is also
capped by the existing 500 ms limit. Continuous input cannot restart or bypass
the semaphore deadline. Scheduler delays can postpone thread execution; this is
not a hard real-time latency guarantee, and mutex acquisition is not timed.
`B_INFINITE_TIMEOUT` remains explicitly infinite, with saturated deadline
arithmetic instead of signed overflow.

Failures to send a mouse prefix or data byte are preserved. Reply storage is
armed for the last outgoing byte, and every command exit clears its flags and
reply-buffer pointer under the receive lock. Late IRQs cannot continue writing
into a returned caller buffer. The existing GET-ID-without-ACK and RESEND
behaviors are retained through the common command handler.

## Build receipt and installation contract

`scripts/build_haiku_ps2_bus_manager.sh` requires native Haiku x86_64, jam, git
and sha256sum. It writes `<artifact>.build-info` as plain `key=value` data.
Installers must parse it as data, never source it as a shell script.

The receipt fields are:

| Key | Meaning |
| --- | --- |
| `format` | `haiku-ps2-build-info-v1` |
| `artifact_sha256` | Hash of the emitted binary |
| `target_arch`, `build_machine` | Requested architecture and `uname -m` |
| `build_kernel_release`, `build_kernel_version` | Build host `uname -r` and `uname -v` |
| `built_utc` | UTC build-receipt timestamp |
| `patch_base_commit` | The pinned Beta6 revision above |
| `source_commit` | Actual checkout HEAD, or `unknown` without Git metadata |
| `source_ps2_common_cpp_sha256` | Hash of patched `ps2_common.cpp` |
| `source_ps2_common_h_sha256` | Hash of patched `ps2_common.h` |
| `source_ps2_dev_cpp_sha256` | Hash of patched `ps2_dev.cpp` |
| `source_ps2_keyboard_cpp_sha256` | Hash of patched `ps2_keyboard.cpp` |
| `command_patch_sha256`, `keyboard_patch_sha256`, `legacy_upgrade_patch_sha256` | Hashes of the supplied patch files |

The coordinated installer requires both commit fields to equal the pinned
revision, both architecture fields to be x86_64, matching build/target kernel
release and version, and matching artifact and staged-copy hashes. An artifact
must also have a linked x86_64 ELF header and match this checkout's command and
keyboard patch hashes. These checks prevent installing the verification `.o`
files or a build from older patches. An artifact
built from the unversioned current vendor directory therefore cannot satisfy
the installation contract: use an actual pinned Beta6 checkout. The receipt
identifies a build; it is not a cryptographic signature or proof of an otherwise
unmodified full source checkout.

## Verification and remaining work

The following checks passed on Windows using isolated snapshots:

- `git apply --check --whitespace=error-all` on the clean pinned command patch,
  then on the keyboard patch against that intermediate source.
- The same check for the legacy upgrade directly against the current, untouched
  working vendor tree.
- Builder tests for clean, legacy and already-patched sources. Every route
  produced the exact final four files and correct artifact/source receipt hashes.
- A deliberately conflicting keyboard patch target was rejected before any
  source file changed.
- Bash syntax validation of the builder.
- Host command/input/concurrency regressions under GCC and Clang with warnings
  treated as errors. The fixture extracts the actual patched functions and
  supplies mocked kernel/ISA interfaces. It is not a full native translation-unit
  or ABI build.

The regression suite covers mixed keyboard/AUX input around replies, make/break
preservation, ACK/NACK, argument ACKs, mux routing, GET-ID without ACK, RESEND,
continuous keyboard/AUX input with absent ACK or reply, stuck controller writes,
failed timer creation, invalid arguments, infinite-timeout arithmetic, late
IRQs, keyboard gating, simultaneous IRQ/timer reception, suppression of an
in-flight handler, and close while a handler owns the packet buffer.

Run against an already patched isolated source root:

```sh
node tests/PS2PollingTests.js /path/to/patched/haiku g++
node tests/PS2PollingTests.js /path/to/patched/haiku clang++
node tests/PS2BuildChecks.js /path/to/clean /path/to/legacy /path/to/patched bash
```

No Haiku native build, installation, reboot or live hardware access was performed
here. The target was reported unavailable over SSH. A native Beta6 build and
Terra test must still cover boot/init, make/break and modifiers, repeat and LED
commands while typing, keyboard open/close, and AUX coexistence. Controller
response-versus-scan-code ambiguity, legacy debugger I/O and general pointing
device lifecycle behavior are inherited upstream concerns, not newly validated
by the host fixture. This patch does not add a general AUX polling fallback or
a scan-code decoder rewrite.

<!-- end of PS2_Terra_hardening.md -->
