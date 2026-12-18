<#
    Project: Haiku ChromeOS EC Port
    File: verify_beta6_kernel.ps1

    Purpose:
        Compile the actual EC kernel sources against the pinned Beta6 headers.

    Responsibilities:
        - use Clang's Haiku target, release headers and exact source configuration
        - record separate syntax and ELF relocatable-object results
        - preserve commands, diagnostics, dependencies and source fingerprints
        - reject a result if local source files changed during the check

    This file intentionally does NOT link a kernel module, run jam, create a
    package, deploy anything, or test keyboard hardware.
#>

[CmdletBinding()]
param(
    [ValidateSet('Syntax', 'Object', 'Both')]
    [string]$Mode = 'Both',
    [string]$Clang = 'C:/freebasic-js/toolchain/ucrt64/bin/clang.exe',
    [switch]$WarningsAsErrors,
    [string]$Ps2SourceRoot
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
$sourceRoot = Join-Path $repoRoot 'build/beta6-source'
$sdkRoot = Join-Path $repoRoot 'build/beta6-sdk'
$revision = 'c7bb70de354d1d816785909391e86b349ae5a3b6'
$overlay = Join-Path $repoRoot 'haiku_overlay/src/add-ons/kernel/drivers/input/cros_ec_keyboard'
$common = Join-Path $repoRoot 'src/common'
$shared = Join-Path $repoRoot 'src/haiku/shared'


# --------------------------------------------------------------------------- #
# Provenance and native command handling                                       #
# --------------------------------------------------------------------------- #

function Get-InputHash {
    $hashes = [ordered]@{}
    $directories = @($overlay, $common, $shared)
    if ($Ps2SourceRoot) { $directories = @($Ps2SourceRoot) }
    foreach ($directory in $directories) {
        foreach ($file in Get-ChildItem -LiteralPath $directory -File | Sort-Object Name) {
            $hashes[$file.FullName] = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
        }
    }
    return $hashes
}

function Invoke-Compiler {
    param([string[]]$Arguments, [string]$LogPath)

    # Windows PowerShell wraps native stderr in ErrorRecords. Capture it with
    # Continue, then check the native exit code before doing other work.
    $savedPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $messages = @(& $Clang @Arguments 2>&1 | ForEach-Object { $_.ToString() })
        $nativeExit = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $savedPreference
    }
    Set-Content -LiteralPath $LogPath -Value ($messages -join [Environment]::NewLine) -Encoding UTF8
    return [pscustomobject]@{
        exit_code = $nativeExit
        warnings = @($messages | Where-Object { $_ -match '\bwarning:' }).Count
        errors = @($messages | Where-Object { $_ -match '\berror:' }).Count
    }
}

if (!(Test-Path -LiteralPath $Clang -PathType Leaf)) { throw "Clang not found: $Clang" }
$sourceManifest = Get-Content -LiteralPath (Join-Path $sourceRoot 'beta6-source.json') -Raw | ConvertFrom-Json
if ($sourceManifest.revision -ne $revision) { throw 'Wrong Haiku source revision' }
$archive = Join-Path $repoRoot "build/haiku-$revision.tar.gz"
if ((Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $sourceManifest.archive_sha256) {
    throw 'Haiku source archive has changed'
}
& (Join-Path $PSScriptRoot 'fetch_beta6_sdk.ps1')

$compilerVersion = @(& $Clang --version)
$nativeExit = $LASTEXITCODE
if ($nativeExit -ne 0) { throw "Clang version probe failed: $nativeExit" }
$resourceDirectory = & $Clang -print-resource-dir
$nativeExit = $LASTEXITCODE
if ($nativeExit -ne 0) { throw "Clang resource lookup failed: $nativeExit" }


# --------------------------------------------------------------------------- #
# Kernel compilation configuration                                            #
# --------------------------------------------------------------------------- #

# ArchitectureRules supplies freestanding mode, no red zone, preserved frame
# pointers, disabled vectorization and the two optimizer safety flags below.
# PIC is used for relocatable add-on code. This is an explicit compiler check,
# not a claim that jam's complete release build command has been reproduced.
$baseArguments = @(
    '--target=x86_64-unknown-haiku', '-x', 'c++', '-std=gnu++17',
    '-ffreestanding', '-fno-exceptions', '-fno-rtti', '-nostdinc',
    '-fno-strict-aliasing', '-fno-delete-null-pointer-checks',
    '-fno-semantic-interposition', '-fno-vectorize', '-fno-slp-vectorize',
    '-mno-red-zone', '-fno-omit-frame-pointer', '-fPIC', '-O2',
    '-D_KERNEL_MODE', '-DARCH_x86_64', '-Wall', '-Wextra',
    '-fno-color-diagnostics', '-fdiagnostics-absolute-paths'
)
if ($WarningsAsErrors) { $baseArguments += '-Werror' }
foreach ($directory in @($overlay, $common, $shared)) {
    $baseArguments += @('-I', $directory)
}
if ($Ps2SourceRoot) {
    $Ps2SourceRoot = (Resolve-Path -LiteralPath $Ps2SourceRoot).Path
    $baseArguments += @('-I', $Ps2SourceRoot)
}

# Use the source configuration directly. BuildSetup lists config_headers as
# the default configuration source; no generated or invented config is needed.
$baseArguments += @('-iquote', (Join-Path $sourceRoot 'build/config_headers'))
$includeDirectories = @(
    'headers/private/kernel', 'headers/private/kernel/arch/x86',
    'headers/private',
    'headers/private/libroot', 'headers/private/shared',
    'headers/private/system', 'headers/private/system/arch/x86_64',
    'headers/private/drivers', 'headers/private/input',
    'headers/posix', 'headers', 'headers/os', 'headers/os/drivers',
    'headers/os/kernel', 'headers/os/support', 'headers/os/storage'
)
# POSIX must precede public support headers: Windows otherwise resolves
# <string.h> as <String.h>. The kernel string.h wrapper remains first.
foreach ($directory in $includeDirectories) {
    $path = Join-Path $sourceRoot $directory
    if (!(Test-Path -LiteralPath $path -PathType Container)) { throw "Missing include directory: $path" }
    $baseArguments += @('-isystem', $path)
}
foreach ($directory in @(
    (Join-Path $sdkRoot 'develop/headers/c++'),
    (Join-Path $sdkRoot 'develop/headers/c++/x86_64-unknown-haiku'),
    (Join-Path $resourceDirectory 'include')
)) {
    if (!(Test-Path -LiteralPath $directory -PathType Container)) { throw "Missing compiler headers: $directory" }
    $baseArguments += @('-isystem', $directory)
}

# The diagnostic variant keeps the guarded EC polling code in object output.
# It is only a compiler coverage check. The synthetic keymap does not describe
# the Terra keyboard, which uses the separately patched PS/2 bus manager.
$targets = @(
    @{ name = 'CrosEcKeyboardDriver'; source = (Join-Path $overlay 'CrosEcKeyboardDriver.cpp'); flags = @() },
    @{ name = 'CrosEcKeyboardDiagnostic'; source = (Join-Path $overlay 'CrosEcKeyboardDriver.cpp'); flags = @('-DHAIKU_CROS_EC_ALLOW_SYNTHETIC_KEYMAP=1') },
    @{ name = 'CrosEcProbeDriver'; source = (Join-Path $overlay 'CrosEcProbeDriver.cpp'); flags = @() },
    @{ name = 'CrosEcLpcTransport'; source = (Join-Path $overlay 'CrosEcLpcTransport.cpp'); flags = @() },
    @{ name = 'CrosEcProtocol'; source = (Join-Path $common 'CrosEcProtocol.cpp'); flags = @() },
    @{ name = 'CrosEcKeyboardMatrix'; source = (Join-Path $common 'CrosEcKeyboardMatrix.cpp'); flags = @() },
    @{ name = 'CrosEcMkbpInput'; source = (Join-Path $common 'CrosEcMkbpInput.cpp'); flags = @() }
)
if ($Ps2SourceRoot) {
    # The PS/2 Jamfile owns the full module source list. Include every direct
    # C++ translation unit, including unchanged pointing-device components.
    $targets = @(Get-ChildItem -LiteralPath $Ps2SourceRoot -Filter '*.cpp' -File |
        Sort-Object Name | ForEach-Object {
            @{ name = $_.BaseName; source = $_.FullName; flags = @() }
        })
    if ($targets.Count -eq 0) { throw 'PS/2 source directory contains no C++ sources' }
}
$phases = @()
if ($Mode -in @('Syntax', 'Both')) { $phases += 'syntax' }
if ($Mode -in @('Object', 'Both')) { $phases += 'object' }
$runName = '{0}-{1}' -f [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssZ'), [Guid]::NewGuid().ToString('N').Substring(0, 8)
$runRoot = Join-Path $repoRoot "build/beta6-verification/$runName"
New-Item -ItemType Directory -Path $runRoot | Out-Null
$before = Get-InputHash
$results = @()
$savedEnvironment = @{}


# --------------------------------------------------------------------------- #
# Compile and report                                                          #
# --------------------------------------------------------------------------- #

try {
    # -nostdinc does not suppress CPATH. Isolate include lookup from the host
    # environment, restoring all values even after a failed compiler pass.
    foreach ($name in @('CPATH', 'CPLUS_INCLUDE_PATH', 'C_INCLUDE_PATH', 'OBJC_INCLUDE_PATH')) {
        $savedEnvironment[$name] = [Environment]::GetEnvironmentVariable($name, 'Process')
        [Environment]::SetEnvironmentVariable($name, $null, 'Process')
    }
    foreach ($phase in $phases) {
        foreach ($target in $targets) {
            $source = $target.source
            $name = $target.name
            $logPath = Join-Path $runRoot "$name.$phase.log"
            $arguments = @($baseArguments) + @($target.flags)
            $arguments += @('-MD', '-MF', (Join-Path $runRoot "$name.$phase.d"))
            $objectPath = $null
            if ($phase -eq 'syntax') {
                $arguments += '-fsyntax-only'
            } else {
                $objectPath = Join-Path $runRoot "$name.o"
                $arguments += @('-c', '-o', $objectPath)
            }
            $arguments += $source
            $arguments | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $runRoot "$name.$phase.arguments.json") -Encoding UTF8
            $result = Invoke-Compiler -Arguments $arguments -LogPath $logPath
            $elfValid = $null
            if ($phase -eq 'object' -and $result.exit_code -eq 0) {
                $bytes = [IO.File]::ReadAllBytes($objectPath)
                # ELF identification: 64-bit, little endian; e_type ET_REL=1;
                # e_machine EM_X86_64=62. An ET_REL file is not a linked add-on.
                $elfValid = $bytes.Length -ge 64 -and
                    [BitConverter]::ToString($bytes, 0, 6) -eq '7F-45-4C-46-02-01' -and
                    [BitConverter]::ToUInt16($bytes, 16) -eq 1 -and
                    [BitConverter]::ToUInt16($bytes, 18) -eq 62
            }
            $results += [pscustomobject]@{
                variant = $name
                source = $source
                phase = $phase
                exit_code = $result.exit_code
                warnings = $result.warnings
                errors = $result.errors
                elf64_x86_64_relocatable = $elfValid
                object_sha256 = $(if ($elfValid) { (Get-FileHash -LiteralPath $objectPath -Algorithm SHA256).Hash } else { $null })
                log = $logPath
            }
            Write-Information "[beta6-check] $phase $name : exit $($result.exit_code), warnings $($result.warnings)" -InformationAction Continue
            if ($result.exit_code -ne 0) {
                Get-Content -LiteralPath $logPath | Select-Object -First 45 | ForEach-Object { Write-Information $_ -InformationAction Continue }
            }
        }
    }
} finally {
    foreach ($name in $savedEnvironment.Keys) {
        [Environment]::SetEnvironmentVariable($name, $savedEnvironment[$name], 'Process')
    }
}

$after = Get-InputHash
$inputsStable = (ConvertTo-Json $before -Compress) -ceq (ConvertTo-Json $after -Compress)
$failed = @($results | Where-Object { $_.exit_code -ne 0 -or $_.elf64_x86_64_relocatable -eq $false }).Count
$success = $inputsStable -and $failed -eq 0 -and $results.Count -eq ($targets.Count * $phases.Count)
$summary = [ordered]@{
    revision = $revision
    source_archive_sha256 = $sourceManifest.archive_sha256
    gcc_package_sha256 = '3DB3465B7E390EB7F559690A83FA9244683582BA91322BC186D9B6F4D518ED2D'
    compiler = $Clang
    compiler_sha256 = (Get-FileHash -LiteralPath $Clang -Algorithm SHA256).Hash
    compiler_version = $compilerVersion
    compiler_resource_headers = (Join-Path $resourceDirectory 'include')
    target = 'x86_64-unknown-haiku'
    component = $(if ($Ps2SourceRoot) { 'PS2' } else { 'EC' })
    mode = $Mode
    warnings_as_errors = [bool]$WarningsAsErrors
    inputs_stable = $inputsStable
    compiler_checks_passed = $success
    success = $false
    dependency_audit_passed = $false
    linked = $false
    runtime_tested = $false
    kernel_config_sha256 = (Get-FileHash -LiteralPath (Join-Path $sourceRoot 'build/config_headers/kernel_debug_config.h') -Algorithm SHA256).Hash
    verifier_sha256 = (Get-FileHash -LiteralPath $PSCommandPath -Algorithm SHA256).Hash
    input_sha256_before = $before
    input_sha256_after = $after
    results = $results
}
$summary | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $runRoot 'summary.json') -Encoding UTF8
if ($success) {
    $python = 'C:/freebasic-js/toolchain/ucrt64/bin/python.exe'
    if (!(Test-Path -LiteralPath $python -PathType Leaf)) { throw "Dependency auditor needs Python: $python" }
    & $python (Join-Path $PSScriptRoot 'audit_beta6_dependencies.py') $runRoot
    $nativeExit = $LASTEXITCODE
    $summary.dependency_audit_passed = $nativeExit -eq 0
    $summary.success = $success -and $summary.dependency_audit_passed
    $summary | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $runRoot 'summary.json') -Encoding UTF8
    if ($nativeExit -ne 0) { throw "Dependency provenance audit failed: $nativeExit" }
}
Write-Information "[beta6-check] Summary: $runRoot/summary.json" -InformationAction Continue
Write-Information '[beta6-check] No link, package, deployment or hardware test was performed.' -InformationAction Continue
if (!$inputsStable) { throw 'Source changed during compilation; rerun after edits finish.' }
if (!$success) { throw 'Beta6 compiler verification failed; inspect the per-file logs.' }

# end of verify_beta6_kernel.ps1
