<#
.SYNOPSIS
Decides whether the current commit should be published as a release.

.DESCRIPTION
Reads updater::current_version from src/updater.hpp. If a release with that
tag already exists, there is nothing to publish. Otherwise the tag must use
the updater's format (YYYY-MM-DD or YYYY-MM-DD.N) and be newer than the
repository's latest release, or the script fails.

Prints the result and, under GitHub Actions, writes the step outputs
tag, publish (true or false) and previous (the latest release tag, or empty).

Needs the GitHub CLI (gh), signed in or given GH_TOKEN.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Repo,
    [string] $Header = (Join-Path $PSScriptRoot '../src/updater.hpp')
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function ConvertTo-VersionKey([string] $Tag) {
    if ($Tag -notmatch '^(\d{4})-(\d{2})-(\d{2})(?:\.([1-9]\d*))?$') { return $null }
    $month = [int]$Matches[2]
    $day = [int]$Matches[3]
    if ($month -lt 1 -or $month -gt 12 -or $day -lt 1 -or $day -gt 31) { return $null }
    $counter = if ($Matches[4]) { [int]$Matches[4] } else { 1 }
    return [int64]$Matches[1] * 100000000 + $month * 1000000 + $day * 10000 + $counter
}

# Returns the parsed JSON, or $null when GitHub answers 404.
function Get-GhJsonOrNull([string] $Path) {
    $output = gh api -H 'Accept: application/vnd.github+json' $Path 2>&1
    if ($LASTEXITCODE -eq 0) { return ($output | Out-String) | ConvertFrom-Json }
    if (($output | Out-String) -match 'HTTP 404|Not Found') { return $null }
    throw "gh api $Path failed: $output"
}

function Set-Output([string] $Name, [string] $Value) {
    Write-Host "$Name=$Value"
    if ($env:GITHUB_OUTPUT) { Add-Content -LiteralPath $env:GITHUB_OUTPUT -Value "$Name=$Value" }
}

$source = Get-Content -LiteralPath $Header -Raw
if ($source -notmatch 'current_version\[\]\s*=\s*L"([^"]*)"') {
    throw "Could not find updater::current_version in $Header"
}
$tag = $Matches[1]
$key = ConvertTo-VersionKey $tag
if ($null -eq $key) {
    throw "Version '$tag' is not in the updater's tag format (YYYY-MM-DD or YYYY-MM-DD.N)."
}

$latest = Get-GhJsonOrNull "repos/$Repo/releases/latest"
$previous = if ($latest) { [string]$latest.tag_name } else { '' }

Set-Output 'tag' $tag
Set-Output 'previous' $previous

if (Get-GhJsonOrNull "repos/$Repo/releases/tags/$tag") {
    Write-Host "Release $tag already exists; nothing to publish."
    Set-Output 'publish' 'false'
    exit 0
}
if (Get-GhJsonOrNull "repos/$Repo/git/ref/tags/$tag") {
    throw "Tag $tag exists without a release. Delete the tag or bump current_version."
}
if ($previous) {
    $previousKey = ConvertTo-VersionKey $previous
    if ($null -ne $previousKey -and $key -le $previousKey) {
        throw "Version $tag is not newer than the latest release $previous. Bump current_version."
    }
}
Write-Host "Release $tag will be published."
Set-Output 'publish' 'true'
# The 404 checks above leave $LASTEXITCODE at 1, and the Actions pwsh shell
# exits with $LASTEXITCODE, so end with an explicit success.
exit 0
