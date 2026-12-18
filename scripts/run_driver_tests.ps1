<#
    Project: Haiku ChromeOS EC Port
    --------------------------------

    File: run_driver_tests.ps1

    Purpose:

        Build and execute the real keyboard driver against a host kernel shim.

    Responsibilities:

        - resolve a GCC-compatible C++17 compiler and its runtime directory
        - compile the actual driver through the test translation unit
        - run mocked concurrency tests and the production default keymap gate
        - propagate compiler and test failures immediately

    This file intentionally does NOT contain:

        - CrosEcLpcTransport.cpp, port I/O, or a production module build
        - deployment, package installation, or changes to production flags
#>

[CmdletBinding()]
param(
    [string]$Compiler = $env:CXX,
    [string]$BuildDirectory = '',
    [ValidateRange(1, 1000)]
    [int]$Repeat = 1
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot

if ([string]::IsNullOrWhiteSpace($Compiler)) {
    foreach ($candidate in @('g++', 'clang++', 'c++')) {
        $command = Get-Command $candidate -CommandType Application -ErrorAction SilentlyContinue |
            Select-Object -First 1
        if ($null -ne $command) {
            $Compiler = $command.Source
            break
        }
    }
}
if ([string]::IsNullOrWhiteSpace($Compiler)) {
    throw 'No C++ compiler found. Use -Compiler with a GCC-compatible C++17 compiler.'
}
$compilerPath = (Get-Command $Compiler -CommandType Application -ErrorAction Stop |
    Select-Object -First 1).Source
if (!(Test-Path -LiteralPath $compilerPath -PathType Leaf)) {
    throw "Compiler is not an executable file: $compilerPath"
}
if ([string]::IsNullOrWhiteSpace($BuildDirectory)) {
    $BuildDirectory = Join-Path $repoRoot 'build/tests/driver'
} elseif (![System.IO.Path]::IsPathRooted($BuildDirectory)) {
    $BuildDirectory = Join-Path $repoRoot $BuildDirectory
}
$BuildDirectory = [System.IO.Path]::GetFullPath($BuildDirectory)
New-Item -ItemType Directory -Path $BuildDirectory -Force | Out-Null

$includeDirectories = @(
    'tests/driver',
    'src/common',
    'src/haiku/shared',
    'haiku_overlay/src/add-ons/kernel/drivers/input/cros_ec_keyboard'
)
$arguments = @('-std=c++17', '-Wall', '-Wextra', '-Wpedantic', '-Werror',
    '-pthread', '-DCROS_EC_DRIVER_TEST=1')
foreach ($directory in $includeDirectories) {
    $arguments += '-I' + (Join-Path $repoRoot $directory)
}
# The test TU includes the driver itself. The real transport must never be linked.
$sources = @(
    'tests/driver/HaikuTestKernel.cpp',
    'tests/driver/MockCrosEcLpcTransport.cpp',
    'tests/driver/CrosEcKeyboardDriverTests.cpp',
    'src/common/CrosEcProtocol.cpp',
    'src/common/CrosEcKeyboardMatrix.cpp',
    'src/common/CrosEcMkbpInput.cpp'
)
foreach ($source in $sources) {
    $arguments += Join-Path $repoRoot $source
}

$savedPath = $env:PATH
try {
    # MinGW executables need their own runtime DLLs, including the thread library.
    $env:PATH = (Split-Path -Parent $compilerPath) + [System.IO.Path]::PathSeparator + $savedPath
    foreach ($mode in @('concurrency', 'default')) {
        $binary = Join-Path $BuildDirectory "cros_ec_driver_$mode.exe"
        $buildArguments = @($arguments)
        if ($mode -eq 'concurrency') {
            $buildArguments += '-DHAIKU_CROS_EC_ALLOW_SYNTHETIC_KEYMAP=1'
        }
        # The default binary deliberately leaves the production keymap flag unset.
        $buildArguments += @('-o', $binary)
        Write-Host "[driver-tests] Building $mode with $compilerPath"
        & $compilerPath @buildArguments
        $nativeExit = $LASTEXITCODE
        if ($nativeExit -ne 0) {
            throw "Driver test compilation failed for $mode (exit $nativeExit)."
        }
        for ($iteration = 1; $iteration -le $Repeat; $iteration++) {
            Write-Host "[driver-tests] Running $mode ($iteration/$Repeat)"
            & $binary
            $nativeExit = $LASTEXITCODE
            if ($nativeExit -ne 0) {
                throw "Driver tests failed for $mode (exit $nativeExit)."
            }
        }
    }
} finally {
    $env:PATH = $savedPath
}

# end of run_driver_tests.ps1
