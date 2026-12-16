<#
.SYNOPSIS
Decides whether the current commit should be published as a release and computes its tag.

.DESCRIPTION
Queries the repository's latest GitHub release and computes the next date tag
(YYYY-MM-DD, or YYYY-MM-DD.N if today already has a release). Skips publishing
when the current commit is already the latest release or when the commit message
or associated merged PR title/body contains [skip release] (unless -IgnoreSkip
is passed).

Prints the result and, under GitHub Actions, writes the step outputs
tag, publish (true or false) and previous (the latest release tag, or empty).

Needs the GitHub CLI (gh), signed in or given GH_TOKEN.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Repo,
    [Parameter(Mandatory)] [string] $Sha,
    [string] $Today = '',
    [switch] $IgnoreSkip
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function Parse-DateTag([string] $Tag) {
    if ($Tag -notmatch '^(\d{4})-(\d{2})-(\d{2})(?:\.([1-9]\d*))?$') { return $null }
    $year = [int]$Matches[1]
    $month = [int]$Matches[2]
    $day = [int]$Matches[3]
    if ($month -lt 1 -or $month -gt 12 -or $day -lt 1 -or $day -gt 31) { return $null }
    $counter = if ($Matches[4]) { [int]$Matches[4] } else { 1 }
    return [pscustomobject]@{
        Date    = '{0:D4}-{1:D2}-{2:D2}' -f $year, $month, $day
        DateKey = $year * 10000 + $month * 100 + $day
        Counter = $counter
        Key     = [int64]$year * 100000000 + $month * 1000000 + $day * 10000 + $counter
    }
}

function ConvertTo-VersionKey([string] $Tag) {
    $parsed = Parse-DateTag $Tag
    if ($null -eq $parsed) { return $null }
    return $parsed.Key
}

# Returns the parsed JSON, or $null when GitHub answers 404.
function Get-GhJsonOrNull([string] $Path) {
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $output = gh api -H 'Accept: application/vnd.github+json' $Path 2>&1
        $code = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $prevEap
    }
    $text = ($output | Out-String)
    if ($code -eq 0) { return $text | ConvertFrom-Json }
    if ($text -match 'HTTP 404|Not Found') { return $null }
    throw "gh api $Path failed: $text"
}

function Set-Output([string] $Name, [string] $Value) {
    Write-Host "$Name=$Value"
    if ($env:GITHUB_OUTPUT) { Add-Content -LiteralPath $env:GITHUB_OUTPUT -Value "$Name=$Value" }
}

$latest = Get-GhJsonOrNull "repos/$Repo/releases/latest"
$previous = if ($latest) { [string]$latest.tag_name } else { '' }

if ($previous) {
    $latestCommit = Get-GhJsonOrNull "repos/$Repo/commits/$previous"
    if ($latestCommit -and [string]$latestCommit.sha -eq $Sha) {
        Write-Host "Commit $Sha is already released as $previous; nothing to publish."
        Set-Output 'tag' $previous
        Set-Output 'previous' $previous
        Set-Output 'publish' 'false'
        exit 0
    }
}

if (-not $IgnoreSkip) {
    $skipReason = $null
    $commit = Get-GhJsonOrNull "repos/$Repo/commits/$Sha"
    if ($commit -and $commit.commit -and [string]$commit.commit.message -imatch '\[skip release\]') {
        $skipReason = "commit $Sha message contains [skip release]"
    } else {
        $pullsResponse = Get-GhJsonOrNull "repos/$Repo/commits/$Sha/pulls"
        $pulls = if ($pullsResponse) { @($pullsResponse) } else { @() }
        $pull = $pulls | Where-Object { $_.merged_at } | Select-Object -First 1
        if ($pull) {
            if ([string]$pull.title -imatch '\[skip release\]') {
                $skipReason = "PR #$($pull.number) title contains [skip release]"
            } elseif ([string]$pull.body -imatch '\[skip release\]') {
                $skipReason = "PR #$($pull.number) body contains [skip release]"
            }
        }
    }
    if ($skipReason) {
        Write-Host "Skipping release: $skipReason."
        Set-Output 'tag' ''
        Set-Output 'previous' $previous
        Set-Output 'publish' 'false'
        exit 0
    }
}

$todayStr = if ($Today) { $Today } else { (Get-Date).ToUniversalTime().ToString('yyyy-MM-dd') }
$todayParsed = Parse-DateTag $todayStr
if ($null -eq $todayParsed -or $todayStr.Length -ne 10) {
    throw "Invalid Today date '$todayStr' (expected YYYY-MM-DD)."
}

$baseDate = $todayParsed.Date
$counter = 1
$prevParsed = if ($previous) { Parse-DateTag $previous } else { $null }
if ($prevParsed) {
    if ($todayParsed.DateKey -lt $prevParsed.DateKey) {
        $baseDate = $prevParsed.Date
        $counter = $prevParsed.Counter + 1
    } elseif ($todayParsed.DateKey -eq $prevParsed.DateKey) {
        $counter = $prevParsed.Counter + 1
    } else {
        $counter = 1
    }
}

$tag = $null
for ($attempt = 0; $attempt -lt 100; $attempt++) {
    $candidate = if ($counter -eq 1) { $baseDate } else { "$baseDate.$counter" }
    $hasRelease = $null -ne (Get-GhJsonOrNull "repos/$Repo/releases/tags/$candidate")
    $hasTagRef = $null -ne (Get-GhJsonOrNull "repos/$Repo/git/ref/tags/$candidate")
    if (-not $hasRelease -and -not $hasTagRef) {
        $tag = $candidate
        break
    }
    $counter++
}

if (-not $tag) {
    throw "Could not find an unused release tag starting at $baseDate.$counter."
}

if ($prevParsed) {
    $newKey = ConvertTo-VersionKey $tag
    if ($null -eq $newKey -or $newKey -le $prevParsed.Key) {
        throw "Computed version $tag is not newer than the latest release $previous."
    }
}

Write-Host "Release $tag will be published."
Set-Output 'tag' $tag
Set-Output 'previous' $previous
Set-Output 'publish' 'true'
# The 404 checks above leave $LASTEXITCODE at 1, and the Actions pwsh shell
# exits with $LASTEXITCODE, so end with an explicit success.
exit 0
