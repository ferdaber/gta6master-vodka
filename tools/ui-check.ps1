<#
Draws the trainer menu without the game and checks its layout. See docs/ui-validation.md.

  tools/ui-check.ps1 -Before               Before a UI change: save how every page looks now.
  tools/ui-check.ps1                       After it: render again and compare with -Before.
  tools/ui-check.ps1 -Pages player,teleport     Only some pages.
  tools/ui-check.ps1 -Check                Layout checks in every language at 100% and 150%.
  tools/ui-check.ps1 -Check -Accept        Record the current issues as known.

Images and index.html go to build/ui/before and build/ui/after.
#>
param(
    [switch]$Before,
    [switch]$Check,
    [switch]$Accept,
    [string[]]$Pages,
    [string[]]$Langs = @('en'),
    [string[]]$Scales = @('1'),
    [string[]]$States = @('live'),
    [string[]]$Click,
    [string]$Search,
    [string]$BuildDir = 'build/test'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (![IO.Path]::IsPathRooted($BuildDir)) { $BuildDir = Join-Path $root $BuildDir }

function Find-CMake {
    $command = Get-Command cmake -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    $candidates = @("$env:ProgramFiles\CMake\bin\cmake.exe")
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path -LiteralPath $vswhere) {
        foreach ($install in & $vswhere -all -prerelease -products * -property installationPath) {
            $candidates += "$install\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
        }
    }
    foreach ($candidate in $candidates) { if (Test-Path -LiteralPath $candidate) { return $candidate } }
    throw 'cmake was not found on PATH, in Program Files or in Visual Studio.'
}

$cmake = Find-CMake
if (!(Test-Path -LiteralPath (Join-Path $BuildDir 'CMakeCache.txt'))) {
    & $cmake -S $root -B $BuildDir -A x64 -DBUILD_TESTING=ON
    if ($LASTEXITCODE -ne 0) { throw 'cmake configure failed' }
}
$log = & $cmake --build $BuildDir --config Release --target gta6master_ui_preview
if ($LASTEXITCODE -ne 0) {
    $log | Where-Object { $_ -match 'error' } | Select-Object -Unique | Write-Output
    throw 'The UI preview did not build.'
}
$preview = Join-Path $BuildDir 'bin/Release/gta6master_ui_preview.exe'

if ($Check) {
    $arguments = @('--check', '--known', (Join-Path $root 'tests/ui/known_issues.txt'))
    if ($Accept) { $arguments += '--accept' }
    & $preview @arguments
    exit $LASTEXITCODE
}

$beforeDir = Join-Path $root 'build/ui/before'
$outDir = if ($Before) { $beforeDir } else { Join-Path $root 'build/ui/after' }
# Images from an earlier run would be mistaken for this one's.
if (Test-Path -LiteralPath $outDir) { Get-ChildItem -LiteralPath $outDir -Filter *.png -Recurse | Remove-Item }

$arguments = @('--out', $outDir, '--langs', ($Langs -join ','), '--scales', ($Scales -join ','),
    '--states', ($States -join ','))
if ($Pages) { $arguments += @('--pages', ($Pages -join ',')) }
if ($Search) { $arguments += @('--search', $Search) }
foreach ($label in $Click) { $arguments += @('--click', $label) }
if (!$Before -and (Test-Path -LiteralPath (Join-Path $beforeDir 'full'))) { $arguments += @('--compare', $beforeDir) }
& $preview @arguments
$code = $LASTEXITCODE
Write-Output "`nImages and index.html: $outDir"
exit $code
