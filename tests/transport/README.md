<!--
    Project: Haiku ChromeOS EC Port
    File: README.md
    Purpose: Document the reproducible LPC simulator suite.
    Responsibilities: Explain execution, coverage, and simulation limits.
    This file intentionally does NOT contain: hardware deployment instructions.
-->

# LPC transport simulator

Run all 12 tests from the repository root with Bash and an x86 or x86_64
GCC/Clang compiler that supports C++17:

```sh
bash tests/transport/run_tests.sh
```

Choose a compiler, list the tests, or run an individual regression:

```sh
CXX=clang++ bash tests/transport/run_tests.sh
bash tests/transport/run_tests.sh --list
bash tests/transport/run_tests.sh Lpc_BadChecksumTakesPrecedenceOverCallerOverflow
```

From Windows PowerShell with the local UCRT64 compiler and Git Bash:

```powershell
$env:CXX = 'C:/freebasic-js/toolchain/ucrt64/bin/g++.exe'
& 'C:/Program Files/Git/bin/bash.exe' tests/transport/run_tests.sh
```

The runner finds the repository from its own location, so it also works when
called by an absolute path from another directory. Builds normally go to
`build/tests/transport`. Set `TRANSPORT_TEST_BUILD_DIR` to a different directory
for concurrent GCC and Clang runs. A relative override is resolved from the
calling directory. Compiler errors and failed assertions return a nonzero exit
code. The runner accepts a compiler executable in `CXX`, not a shell command.

The suite compiles the actual `CrosEcLpcTransport.cpp` and `CrosEcProtocol.cpp`
with strict warnings. Its private include path selects the kernel and port-I/O
stubs in `stubs/`; the normal driver build must never include this directory.
The stubs require `HAIKU_CROS_EC_TRANSPORT_TEST=1`. The simulator advances a
synthetic clock and counts log calls, so it never sleeps or accesses hardware.
Protocol tracing is explicitly disabled to test the normal polling behavior.

The preserved cases check:

- validated result and required-length reporting on output-buffer overflow;
- checksum rejection before overflow classification;
- malformed headers and lengths beyond the LPC packet window;
- matrix dimensions checked before narrowing to bytes;
- little endian command-version queries and sparse version masks;
- MKBP v0, v1/v2, and v3 capacities, short events, and stale outputs;
- invalid caller buffers and versions rejected before port I/O;
- empty-FIFO polling without repeated log messages;
- maximum-size request and response packets.

The model forces the MEC signature probe to fall back to direct LPC. It does
not emulate MEC data-window transfers, real EC timing, or concurrent callers.
Lock-depth assertions verify ownership at I/O calls, not thread scheduling.
The stand-in status numbers and types do not establish Haiku ABI compatibility;
the actual Beta6 header build and hardware checks remain separate validation.

<!-- end of README.md -->
