<!--
    Project: Haiku ChromeOS EC Port
    File: beta6_kernel_verification.md

    Purpose:
        Describe reproducible local compiler checks against the pinned Beta6 source.

    Responsibilities:
        - identify source and compiler header provenance
        - explain the EC and Terra PS/2 checks and their limitations
        - record commands, artifacts, and outstanding native verification

    This file intentionally does NOT provide installation instructions, claim
    hardware support from compilation, or prescribe a synthetic board keymap.
-->

# Beta6 kernel source verification

The target is the official Haiku `r1beta6` branch at commit
`c7bb70de354d1d816785909391e86b349ae5a3b6`. The branch resolved to that commit
when checked on 2026-09-11. These checks use actual Haiku declarations and
configuration with Clang's `x86_64-unknown-haiku` target. They perform syntax
checking and compile relocatable ELF objects. They do not link loadable modules.

Terra's keyboard path is the patched PS/2 bus manager. Its ELAN I2C work belongs
to the sibling project. The EC driver's generic synthetic matrix is not a
production board keymap. EC production keyboard support remains unavailable
until an actual board map is provided and validated. Passing these compiler
checks does not change that boundary or establish Terra EC keyboard support.

## Reproduce from Windows PowerShell

Run in `E:\Haiku\terraKeyboard`:

```powershell
./scripts/fetch_beta6_source.ps1
./scripts/fetch_beta6_sdk.ps1
./scripts/verify_beta6_kernel.ps1
./scripts/verify_beta6_ps2.ps1
```

Use `./scripts/verify_beta6_kernel.ps1 -WarningsAsErrors` for the final strict
EC pass. `./scripts/verify_beta6_ps2.ps1 -Baseline` compiles unpatched Beta6
PS/2 sources with the same flags to distinguish upstream warnings from patch
warnings.

Both verification scripts default to `-Mode Both`. Use `-Mode Syntax` or
`-Mode Object` for a single phase. `-WarningsAsErrors` is available when a clean
warning pass is required. Upstream PS/2 code emits warnings with `-Wextra`, so a
successful ordinary run must not be described as warning-free.

Prerequisites already available on this workstation are Windows PowerShell,
`curl.exe`, `tar.exe`, Git, Clang 22.1.7, and Python 3.14.6. Clang and Python
default to `C:/freebasic-js/toolchain/ucrt64/bin`. Python's standard-library
`compression.zstd` decodes the pinned HPKG; no Python packages are installed.
The host GCC compiler is not used as a Haiku compiler because it targets Windows.
Neither WSL nor access to the offline `.182` machine is required.

## Pinned inputs

| Input | Location and identity |
| --- | --- |
| Official source | `build/beta6-source` |
| Complete source archive | `build/haiku-c7bb70de354d1d816785909391e86b349ae5a3b6.tar.gz` |
| Source archive SHA256 | `d31d5fd6d0e2ddc388aae3da7fd6336895062872a3adbaf945a4f02c00d5776e` |
| GCC package | `build/gcc_syslibs_devel-13.3.0_2023_08_10-6-x86_64.hpkg` |
| GCC package SHA256 | `3db3465b7e390eb7f559690a83fa9244683582ba91322bc186d9b6f4d518ed2d` |
| Extracted compiler headers | `build/beta6-sdk/develop/headers` |
| Exact kernel configuration | `build/beta6-source/build/config_headers/kernel_debug_config.h` |

The source download comes from the
[official commit archive](https://codeload.github.com/haiku/haiku/tar.gz/c7bb70de354d1d816785909391e86b349ae5a3b6).
`beta6-source` contains its headers, build rules, kernel configuration sources,
and top-level build/license files, not a complete configured build tree. The
original archive retains the remaining source. Extraction never targets
`third_party/upstream/haiku`, and `scripts/clone_haiku_sources.sh` is unchanged.

The GCC package version is selected by the pinned release's
[HaikuPorts x86_64 repository definition](https://github.com/haiku/haiku/blob/c7bb70de354d1d816785909391e86b349ae5a3b6/build/jam/repositories/HaikuPorts/x86_64).
The package was downloaded from the
[official build-package CDN](https://haiku-buildpackages.cdn.haiku-os.org/packages/gcc_syslibs_devel-13.3.0_2023_08_10-6-x86_64.hpkg).
Its hash also matches the sibling Terra verification's cached package.
All 944 extracted headers match that independently extracted local header
manifest byte for byte. The extractor accepts only this package hash and writes
regular headers into a new directory. It does not extract runtime libraries or
create filesystem links. Subsequent runs check the extracted header hashes.

## What gets compiled

The EC pass covers six distinct source files, with a seventh compilation for
the explicitly enabled diagnostic configuration:

| Variant | Source or setting |
| --- | --- |
| Default EC keyboard | `CrosEcKeyboardDriver.cpp`; synthetic map disabled by default |
| Diagnostic EC keyboard | Same source with `-DHAIKU_CROS_EC_ALLOW_SYNTHETIC_KEYMAP=1` |
| Manual EC probe | `CrosEcProbeDriver.cpp`, including its own device/IOCTL settings |
| LPC transport | `CrosEcLpcTransport.cpp` |
| Protocol | `src/common/CrosEcProtocol.cpp` |
| Matrix decoding | `src/common/CrosEcKeyboardMatrix.cpp` |
| MKBP state handling | `src/common/CrosEcMkbpInput.cpp` |

The default driver refuses its hardware start path while the synthetic-map
setting is zero. The diagnostic variant exists to compile the guarded path;
it is not a production build recommendation. `CrosEcKeyStream.h` is compiled
through the real driver sources. The probe is compiled separately, so its
different preprocessor settings are checked too.

The PS/2 wrapper extracts pristine module sources from the same pinned archive
into a new `build/beta6-ps2/<run>/` tree. It copies and fingerprints both current
local PS/2 patches, then runs `git apply --check` before applying each patch.
There is no zero-context fallback. It compiles all 11 module translation units,
including the pointing-device sources that share the module. The full source
list was checked against the release's PS/2 Jamfile.

## Compiler and header boundaries

The compiler arguments are recorded as JSON arrays for every invocation. The
shared flags are:

```text
--target=x86_64-unknown-haiku -x c++ -std=gnu++17
-ffreestanding -fno-exceptions -fno-rtti -nostdinc
-fno-strict-aliasing -fno-delete-null-pointer-checks
-fno-semantic-interposition -fno-vectorize -fno-slp-vectorize
-mno-red-zone -fno-omit-frame-pointer -fPIC -O2
-D_KERNEL_MODE -DARCH_x86_64 -Wall -Wextra
```

Syntax uses `-fsyntax-only`; objects use `-c`. The chosen kernel flags follow
the release's `build/jam/ArchitectureRules`. The complete jam command, link
steps, generated build metadata and release toolchain are not reproduced.
The current harness checks C++17 parsing; it does not assert compatibility with
an older language mode that a different build setup might select.

The exact source `build/config_headers` is supplied through `-iquote`.
`BuildSetup` names that directory as the default configuration source.
`kernel_debug_config.h` defines `KDEBUG_LEVEL=1` and therefore `KDEBUG=0`; the
harness does not replace either definition. The distinction affects the real
mutex declarations and inline implementations.

Private kernel headers precede POSIX headers. Private kernel `arch/x86` supplies
the shared x86 atomics; x86_64 system headers supply the system architecture
configuration. There is no `headers/private/kernel/arch/x86_64` directory in
this revision, and the script does not invent one.

POSIX headers precede public support headers because Windows' case-insensitive
lookup otherwise selects `String.h` for `<string.h>`. The exact GCC package
provides `<new>` and `x86_64-unknown-haiku/bits/c++config.h`; Clang supplies its
compiler resource headers such as `stddef.h` and `stdarg.h`. `_KERNEL_MODE` and
`-ffreestanding` keep this on the actual kernel header path. There are no
handwritten Haiku structs, mock ABI declarations, host Windows SDK headers,
or forced host types. Include-related environment variables are cleared for
the compiler process and restored afterward.

The harness uses `-isystem` for release/compiler headers, so its warning result
applies to the target source with ordinary system-header diagnostic behavior.
`-MD` records the headers actually consumed in each pass for inspection.
After a successful compile, `audit_beta6_dependencies.py` compares consumed
release headers directly with the pinned tar archive, validates package
headers against their manifest, validates project inputs against the recorded
hashes, and rejects paths outside those roots and the selected Clang resource
headers. The resulting `dependency-audit.json` records every file's origin and
hash. The summary marks overall success only after this audit passes.

## Results and remaining checks

The final strict EC run on 2026-09-11 is
`build/beta6-verification/20260911T140452Z-a985cec0/summary.json`:
14 of 14 checks passed with `-Werror`, zero warnings, stable source hashes and
99 successfully audited dependencies. This includes the current default
keyboard, synthetic-map diagnostic keyboard and manual probe, the updated
`device_hooks` fields, the latest transport conditional include, and
`CrosEcDebug.h` through their real include paths.

The latest completed patched PS/2 run is
`build/beta6-verification/20260911T140505Z-5d57a5fa/summary.json`:
22 of 22 checks passed with stable source hashes, 131 audited dependencies,
and 55 warnings per phase.
Its stage is `build/beta6-ps2/20260911T140459Z-fd085d24`. Patch SHA256 values:

```text
ps2_polling_command_wait.patch:
82db498d5e1a55efa557386645bbbe036faec67ab37654bb828716e272bafef7
ps2_keyboard_polling_fallback.patch:
8508bbb6f587183e9ffb5a91ad2f6498d7480752d9b0fd35f4b85a1a70e908fc
```

The pristine PS/2 baseline is
`build/beta6-verification/20260911T140008Z-85954475/summary.json`:
22 of 22 checks passed, with 55 warnings per phase and 131 audited dependencies.
Comparing warning messages separately for each source with that baseline gives
zero differences. The patch owner removed the two unused timer parameter names
before the final run. The complete PS/2 module was not compiled with `-Werror`,
because the 55 baseline warnings remain; this report does not claim a strict
PS/2 module pass. The PS/2 regression harness separately compiles extracted
receive and command routines with warnings treated as errors.

All four new PowerShell scripts pass PSScriptAnalyzer without diagnostics;
both new Python scripts pass Ruff. The SDK extraction also reproduced all
944 hashes from the sibling verification's existing manifest. These tooling
checks use already available local programs and install nothing.

The initial EC missing-`readv` warning has been fixed by the main driver owner.
Its earlier failing strict run is retained at
`build/beta6-verification/20260911T135753Z-f3628b4e/summary.json` for diagnostic
history. Subsequent source or patch changes require a new compiler run.

Each run has a unique directory under `build/beta6-verification` containing
`summary.json`, argument arrays, compiler logs, dependency files and objects.
The summary records source hashes before and after compilation and fails if
the local source changes during that interval. PS/2 patch identity is recorded
in its staging tree's `patches.json`, and the wrapper also rejects patches
changed during the check. Previous runs are retained; nothing is deployed.

Object validation checks ELF64, little-endian encoding, `ET_REL`, and
`EM_X86_64`. `readelf` additionally confirmed these fields. The diagnostic EC
object contains expected unresolved references to `ConditionVariable::Init`,
notification/wait operations, and nothrow allocation. Unresolved symbols are
normal in an object file and have not been resolved against a Beta6 kernel.

Outstanding native verification is a build through Haiku's supported build
system with the matching kernel export library, glue objects and runtime
libraries; a successful module link; and loading and exercising the correct
PS/2 driver on Terra. Runtime interrupt/timer safety, controller behavior,
ELAN I2C behavior, and keyboard mapping are not established by these local
compiler checks. No installation, deployment, reboot, or hardware test was
performed by these scripts.

<!-- end of beta6_kernel_verification.md -->
