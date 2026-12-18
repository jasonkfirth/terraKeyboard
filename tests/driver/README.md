<!--
    Project: Haiku ChromeOS EC Port
    File: README.md

    Purpose:
        Explain how to run and interpret the actual-driver host tests.

    Responsibilities:
        - document the compiled boundary and deterministic scheduling
        - identify test coverage and simulator limits

    This file intentionally does NOT contain hardware validation results or
    instructions for deploying a diagnostic keyboard driver.
-->

# Driver host tests

Run from PowerShell with a GCC-compatible C++17 compiler on PATH:

```powershell
./scripts/run_driver_tests.ps1
./scripts/run_driver_tests.ps1 -Compiler clang++ -BuildDirectory build/tests/driver-clang
./scripts/run_driver_tests.ps1 -Repeat 20
```

The script builds two executables with `-Wall -Wextra -Wpedantic -Werror` and
thread support. The concurrency executable explicitly sets
`HAIKU_CROS_EC_ALLOW_SYNTHETIC_KEYMAP=1`. The default executable leaves that
macro unset and verifies that both `init_hardware` and first open reject the
unverified keymap without probing the mock transport. No production build flags
are changed. Compiler failures and test failures stop the script with an error.

## What runs

`CrosEcKeyboardDriverTests.cpp` includes the actual
`haiku_overlay/src/add-ons/kernel/drivers/input/cros_ec_keyboard/CrosEcKeyboardDriver.cpp`.
It calls the exported driver hooks and runs the actual poll loop, matrix
decoder, key streams, ioctl handling, close, and free implementation. Source
changes are compiled on every invocation; no generated or copied driver exists.

The only source injection is the `CROS_EC_DRIVER_TEST` conditional around native
kernel includes in the driver and `CrosEcLpcTransport.h`. The test supplies
`HaikuTestKernel.h`, which rejects inclusion without that macro. There are no
fake files named `Drivers.h`, `KernelExport.h`, or other native headers that
could shadow production headers. The test TU also substitutes cookie allocation
and release to count them and inject allocation failure.

`MockCrosEcLpcTransport.cpp` implements the public methods declared by the real
transport header. It supplies a locked 2-by-2 matrix; the driver performs all
decoding and enqueueing. The build never compiles or links the actual
`CrosEcLpcTransport.cpp`, so it cannot perform LPC or MEC port access. MKBP FIFO,
buttons, switches, and manual host commands are not exercised by this mock.

## Deterministic scheduling

The shim uses actual `std::thread`, mutexes, and condition variables. A CV waiter
registers before releasing the driver's state lock, keeps its own notification
result, and reacquires that lock before returning. Notifications only affect
existing waiters. This follows the used `ConditionVariable::Wait(mutex*)` flow
in the checked-in Haiku `src/system/kernel/condition_variable.cpp`.

Named checkpoints expose completed operations and contention. Tests hold a
first open inside `Probe`, observe the next open failing to acquire the lifecycle
mutex, and then release the first open. Blocked-reader tests wait for actual CV
registration; after close they require the surviving reader to register again
before supplying a key. Polling advances by explicit permits at `snooze`, with
assertions after the next poll reaches that checkpoint. Final-free tests leave
the poll thread parked and observe the join attempt before permitting its exit.

Five-second checkpoint timeouts and a thirty-second executable watchdog turn
deadlocks into failures. Elapsed time is never used to conclude that a reader,
open, or free operation is blocked. The runner stops at the first failure to
avoid unwinding through stranded native threads.

## Coverage

- Concurrent first opens start one poll thread and probe once.
- Closing a blocked keyboard or raw-event reader cancels that cookie while a
  reader on another live handle wakes, rechecks, and continues waiting.
- Non-final free keeps polling alive. Final free stops and joins polling, retries
  an interrupted join, and serializes a simultaneous reopen after teardown.
- Desktop and debugger each receive presses and releases in both consume orders.
- Keys already held at first open reach both readers and release normally;
  the raw baseline event describes the initial matrix.
- A failed keyboard output copy preserves the release and its timestamp.
  A failed raw-event output copy preserves the entire event for retry.
- Reader ownership rejects a second desktop reader and an invalid reader role
  change; repeated close cannot revoke the replacement reader.
- First and second CV allocation failures leave no CV resources and allow a
  later init. Cookie allocation, probe, baseline-read, thread-spawn, and
  thread-resume failures leave no cookie/thread resources and allow retry.
- Resume failure cancels a suspended thread and joins it without entering the
  driver's poll function.
- The default keyboard build refuses the synthetic keymap without transport I/O.

Each fixture checks CV and cookie allocation/release balances, no live kernel
thread records, cleared CV pointers, zero open count, and stopped polling.

## Limits

These are selected, reproducible host interleavings, not an exhaustive race
detector or proof of all schedules. Atomics use a host mutex with sequential
ordering. Status values are distinct host sentinels; packet fields and used hook
signatures match source interfaces, but host tests do not validate Haiku ABI,
kernel linking, memory barriers on every architecture, scheduler priorities,
signals, or actual copy faults. `user_memcpy` failure returns before copying;
partial copies are not simulated. Killing an already running thread is rejected
by the shim because the tested driver only kills after failed resume.

The tests honor Haiku's cookie lifetime contract: close may run during blocked
I/O, while free runs after that cookie's outstanding operations return. They do
not manufacture use-after-free by violating that contract. Real Haiku build
checks and hardware testing remain separate tasks.

<!-- end of README.md -->
