<#
    Project: Haiku ChromeOS EC Port
    File: verify_beta6_ps2.ps1

    Purpose:
        Check the Terra PS/2 patches on the exact Beta6 source revision.

    Responsibilities:
        - extract pristine PS/2 source into a new, isolated verification tree
        - copy and fingerprint the current local patches
        - require each patch to pass git apply --check before applying it
        - run syntax and object checks using the shared Beta6 compiler harness

    This file intentionally does NOT update vendor sources, install a driver,
    change the EC driver, link a module, or probe Terra hardware.
#>

[CmdletBinding()]
param(
    [ValidateSet('Syntax', 'Object', 'Both')]
    [string]$Mode = 'Both',
    [switch]$WarningsAsErrors,
    [switch]$Baseline
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent $PSScriptRoot
$revision = 'c7bb70de354d1d816785909391e86b349ae5a3b6'
$archive = Join-Path $repoRoot "build/haiku-$revision.tar.gz"
$manifest = Get-Content -LiteralPath (Join-Path $repoRoot 'build/beta6-source/beta6-source.json') -Raw | ConvertFrom-Json
if ($manifest.revision -ne $revision -or
    (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash -ne $manifest.archive_sha256) {
    throw 'The pinned Beta6 source archive is missing or changed'
}
$tar = (Get-Command tar.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
$git = (Get-Command git.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
$runName = '{0}-{1}' -f [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssZ'), [Guid]::NewGuid().ToString('N').Substring(0, 8)
$stageRoot = Join-Path $repoRoot "build/beta6-ps2/$runName"
$modulePath = 'src/add-ons/kernel/bus_managers/ps2'
$moduleRoot = Join-Path $stageRoot $modulePath
New-Item -ItemType Directory -Path $stageRoot | Out-Null
& $tar -xzf $archive -C $stageRoot --strip-components 1 "haiku-$revision/$modulePath"
$nativeExit = $LASTEXITCODE
if ($nativeExit -ne 0) { throw "PS/2 source extraction failed: $nativeExit" }

$patchNames = @('ps2_polling_command_wait.patch', 'ps2_keyboard_polling_fallback.patch')
if ($Baseline) { $patchNames = @() }
$patchResults = @()
foreach ($name in $patchNames) {
    $patchPath = Join-Path $repoRoot "patches/haiku/$name"
    $patchHash = (Get-FileHash -LiteralPath $patchPath -Algorithm SHA256).Hash
    $stagedPatch = Join-Path $stageRoot $name
    Copy-Item -LiteralPath $patchPath -Destination $stagedPatch
    if ((Get-FileHash -LiteralPath $stagedPatch -Algorithm SHA256).Hash -ne $patchHash) {
        throw "Patch changed while being copied: $patchPath"
    }

    # git apply accepts paths from the patch itself. Require every changed file
    # to be inside this one module before invoking it, even in the fresh tree.
    $patchText = Get-Content -LiteralPath $stagedPatch -Raw
    $paths = [regex]::Matches($patchText, '(?m)^(?:---|\+\+\+) [ab]/([^\r\n]+)\r?$')
    if ($paths.Count -eq 0) { throw "No unified patch paths: $name" }
    foreach ($match in $paths) {
        $path = $match.Groups[1].Value
        if (!$path.StartsWith("$modulePath/", [StringComparison]::Ordinal) -or
            $path.Contains('..') -or $path.Contains('\') -or $path.Contains(':')) {
            throw "Patch contains a path outside PS/2: $path"
        }
    }

    Write-Information "[beta6-ps2] Checking $name against pristine Beta6 plus preceding patches" -InformationAction Continue
    & $git -C $stageRoot apply --check $stagedPatch
    $nativeExit = $LASTEXITCODE
    if ($nativeExit -ne 0) {
        throw "Patch does not apply with context ($nativeExit): $name. Stage retained at $stageRoot"
    }
    & $git -C $stageRoot apply $stagedPatch
    $nativeExit = $LASTEXITCODE
    if ($nativeExit -ne 0) { throw "Patch application failed: $name ($nativeExit)" }
    $patchResults += [pscustomobject]@{ name = $name; sha256 = $patchHash }
}

[ordered]@{
    revision = $revision
    source_archive_sha256 = $manifest.archive_sha256
    patches = $patchResults
    baseline = [bool]$Baseline
    module_root = $moduleRoot
} | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $stageRoot 'patches.json') -Encoding UTF8
Write-Information "[beta6-ps2] Source: $moduleRoot (baseline: $([bool]$Baseline))" -InformationAction Continue
& (Join-Path $PSScriptRoot 'verify_beta6_kernel.ps1') -Mode $Mode -Ps2SourceRoot $moduleRoot -WarningsAsErrors:$WarningsAsErrors
foreach ($patch in $patchResults) {
    $originalPatch = Join-Path $repoRoot "patches/haiku/$($patch.name)"
    if ((Get-FileHash -LiteralPath $originalPatch -Algorithm SHA256).Hash -ne $patch.sha256) {
        throw "Patch changed during verification; rerun the PS/2 check: $originalPatch"
    }
}

# end of verify_beta6_ps2.ps1
