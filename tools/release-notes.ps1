<#
.SYNOPSIS
Writes the release notes for a release built from a commit on main.

.DESCRIPTION
The notes take the "## What's new" section of the pull request that produced
the commit. When there is no such pull request or section (for example a
"Sync fork" merge of upstream), they list the commit subjects since the
previous release instead. Either way the notes start with "## What's new" and
top-level bullets, which the loader's update prompt reads.

Needs the GitHub CLI (gh), signed in or given GH_TOKEN.

.EXAMPLE
pwsh tools/release-notes.ps1 -Repo ferdaber/gta6master-vodka -Sha 28c77c0... -Tag 2026-12-15 -PreviousTag 2026-12-14.2
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Repo,
    [Parameter(Mandatory)] [string] $Sha,
    [Parameter(Mandatory)] [string] $Tag,
    [string] $PreviousTag = '',
    [string] $OutFile = ''
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function Invoke-GhJson([string] $Path) {
    $json = gh api -H 'Accept: application/vnd.github+json' $Path
    if ($LASTEXITCODE -ne 0) { throw "gh api $Path failed" }
    return $json | ConvertFrom-Json
}

# Returns the bullets of the "## What's new" section in a PR body, or $null.
function Get-WhatsNew([string] $Body) {
    if ([string]::IsNullOrWhiteSpace($Body)) { return $null }
    $text = [regex]::Replace($Body, '(?s)<!--.*?-->', '')
    $lines = $text -split "`r?`n"
    $section = [System.Collections.Generic.List[string]]::new()
    $inside = $false
    foreach ($line in $lines) {
        if ($line -match '^\s*#') {
            if ($inside) { break }
            $inside = $line -match "^\s*##\s+What[’']s new\s*$"
            continue
        }
        if ($inside) { $section.Add($line.TrimEnd()) }
    }
    if (-not ($section | Where-Object { $_ -match '^[-*] \S' })) { return $null }
    return ($section -join "`n").Trim()
}

function Get-CommitBullets {
    if ($PreviousTag) {
        $compare = Invoke-GhJson "repos/$Repo/compare/$PreviousTag...$Sha"
        $commits = @($compare.commits)
        [array]::Reverse($commits) # Newest first.
    } else {
        $commits = @(Invoke-GhJson "repos/$Repo/commits?sha=$Sha&per_page=20")
    }
    $subjects = foreach ($commit in $commits) {
        if (@($commit.parents).Count -gt 1) { continue } # Merge commits repeat what they merge.
        ($commit.commit.message -split "`n", 2)[0].Trim()
    }
    $subjects = @($subjects | Where-Object { $_ } | Select-Object -First 20)
    if ($subjects.Count -eq 0) { return '- **Maintenance build**' }
    return ($subjects | ForEach-Object { "- **$($_.Replace('**', ''))**" }) -join "`n"
}

$whatsNew = $null
$pulls = @(Invoke-GhJson "repos/$Repo/commits/$Sha/pulls")
$pull = $pulls | Where-Object { $_.merged_at } | Select-Object -First 1
if ($pull) {
    Write-Host "Commit $Sha comes from PR #$($pull.number)."
    $whatsNew = Get-WhatsNew $pull.body
    if (-not $whatsNew) { Write-Host "PR #$($pull.number) has no ""## What's new"" bullets; listing commits instead." }
} else {
    Write-Host "No merged PR found for $Sha; listing commits instead."
}
if (-not $whatsNew) { $whatsNew = Get-CommitBullets }

$notes = "## What's new`n`n$whatsNew`n"
if ($PreviousTag) {
    $notes += "`n**Full changelog**: https://github.com/$Repo/compare/$PreviousTag...$Tag`n"
}

if ($OutFile) {
    [IO.File]::WriteAllText($OutFile, $notes, [Text.UTF8Encoding]::new($false))
    Write-Host "Wrote $OutFile"
} else {
    $notes
}
exit 0
