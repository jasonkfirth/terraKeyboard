<#
    Project: Haiku ChromeOS EC Port
    File: fetch_beta6_sdk.ps1

    Purpose:
        Fetch the C++ headers selected by the pinned Beta6 source repository.

    Responsibilities:
        - download and verify the exact gcc_syslibs_devel package
        - extract headers using Python 3.14's built-in zstd support

    This file intentionally does NOT install a package, copy runtime libraries,
    modify the vendor tree, or create replacement ABI headers.
#>

[CmdletBinding()]
param([string]$Python = 'C:/freebasic-js/toolchain/ucrt64/bin/python.exe')

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
$buildRoot = Join-Path $repoRoot 'build'
$sdkRoot = Join-Path $buildRoot 'beta6-sdk'
$packageName = 'gcc_syslibs_devel-13.3.0_2023_08_10-6-x86_64.hpkg'
$package = Join-Path $buildRoot $packageName
$expectedHash = '3DB3465B7E390EB7F559690A83FA9244683582BA91322BC186D9B6F4D518ED2D'
$url = "https://haiku-buildpackages.cdn.haiku-os.org/packages/$packageName"

if (!(Test-Path -LiteralPath $package -PathType Leaf)) {
    $curl = (Get-Command curl.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
    New-Item -ItemType Directory -Path $buildRoot -Force | Out-Null
    $partial = "$package.$([Guid]::NewGuid().ToString('N')).part"
    & $curl --fail --location --silent --show-error --retry 2 --connect-timeout 30 --max-time 120 --output $partial $url
    $nativeExit = $LASTEXITCODE
    if ($nativeExit -ne 0) { throw "GCC package download failed: $nativeExit" }
    if ((Get-FileHash -LiteralPath $partial -Algorithm SHA256).Hash -ne $expectedHash) {
        throw "GCC package hash mismatch; download retained at $partial"
    }
    Move-Item -LiteralPath $partial -Destination $package
}
if ((Get-FileHash -LiteralPath $package -Algorithm SHA256).Hash -ne $expectedHash) {
    throw "GCC package hash mismatch: $package"
}
if (Test-Path -LiteralPath $sdkRoot) {
    $marker = Join-Path $sdkRoot 'beta6-sdk.json'
    if (!(Test-Path -LiteralPath $marker -PathType Leaf)) {
        throw "Existing SDK destination has no provenance: $sdkRoot"
    }
    $manifest = Get-Content -LiteralPath $marker -Raw | ConvertFrom-Json
    if ($manifest.package_sha256 -ne $expectedHash) { throw 'SDK package mismatch' }
    foreach ($header in $manifest.headers.PSObject.Properties) {
        $path = Join-Path $sdkRoot $header.Name
        if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $header.Value) {
            throw "SDK header has changed: $path"
        }
    }
    Write-Information "[beta6-sdk] Existing SDK headers verified: $sdkRoot" -InformationAction Continue
    return
}
if (!(Test-Path -LiteralPath $Python -PathType Leaf)) { throw "Python not found: $Python" }
& $Python (Join-Path $PSScriptRoot 'extract_beta6_sdk.py') $package $sdkRoot
$nativeExit = $LASTEXITCODE
if ($nativeExit -ne 0) { throw "SDK extraction failed: $nativeExit" }

# end of fetch_beta6_sdk.ps1
