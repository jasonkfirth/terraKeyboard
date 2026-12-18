<#
    Project: Haiku ChromeOS EC Port
    File: fetch_beta6_source.ps1

    Purpose:
        Fetch the pinned Beta6 source needed by the local kernel compiler check.

    Responsibilities:
        - cache the official source archive and record its SHA256
        - extract release headers, build rules, and kernel configuration sources
        - refuse an existing unrecognized destination

    This file intentionally does NOT contain driver staging, vendor updates,
    package installation, configuration substitutes, or deployment commands.
#>

[CmdletBinding()]
param()

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$revision = 'c7bb70de354d1d816785909391e86b349ae5a3b6'
$buildRoot = Join-Path $repoRoot 'build'
$sourceRoot = Join-Path $buildRoot 'beta6-source'
$archive = Join-Path $buildRoot "haiku-$revision.tar.gz"
$marker = Join-Path $sourceRoot 'beta6-source.json'
$url = "https://codeload.github.com/haiku/haiku/tar.gz/$revision"

$curl = (Get-Command curl.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
$tar = (Get-Command tar.exe -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source

if (Test-Path -LiteralPath $sourceRoot) {
    if (!(Test-Path -LiteralPath $marker -PathType Leaf)) {
        throw "Source destination already exists without provenance: $sourceRoot"
    }
    $previous = Get-Content -LiteralPath $marker -Raw | ConvertFrom-Json
    if ($previous.revision -ne $revision -or $previous.url -ne $url) {
        throw "Source destination belongs to a different snapshot: $sourceRoot"
    }
    Write-Information "[beta6-source] Existing snapshot: $sourceRoot" -InformationAction Continue
    return
}

New-Item -ItemType Directory -Path $buildRoot -Force | Out-Null
if (!(Test-Path -LiteralPath $archive -PathType Leaf)) {
    $partial = "$archive.$([Guid]::NewGuid().ToString('N')).part"
    Write-Information "[beta6-source] Downloading $url" -InformationAction Continue
    & $curl --fail --location --silent --show-error --retry 2 --connect-timeout 30 --max-time 600 --output $partial $url
    $nativeExit = $LASTEXITCODE
    if ($nativeExit -ne 0) {
        throw "Source download failed ($nativeExit); partial retained at $partial"
    }
    Move-Item -LiteralPath $partial -Destination $archive
}

# Extract the source paths used for this check, not a configured Haiku build
# tree. Keeping the original archive permits inspection of the remaining files.
$prefix = "haiku-$revision"
$members = @('headers', 'build', 'src/system/kernel', 'configure', 'Jamfile',
    'Jamrules', 'AGENTS.md', 'License.md', 'ReadMe.Compiling.md')
$selected = @($members | ForEach-Object { "$prefix/$_" })
New-Item -ItemType Directory -Path $sourceRoot | Out-Null
& $tar -xzf $archive -C $sourceRoot --strip-components 1 @selected
$nativeExit = $LASTEXITCODE
if ($nativeExit -ne 0) {
    throw "Source extraction failed ($nativeExit); incomplete destination retained at $sourceRoot"
}

[ordered]@{
    revision = $revision
    url = $url
    archive_sha256 = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash
    extracted_paths = $members
    fetched_utc = [DateTime]::UtcNow.ToString('o')
} | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $marker -Encoding UTF8
Write-Information "[beta6-source] Snapshot ready: $sourceRoot" -InformationAction Continue

# end of fetch_beta6_source.ps1
