param(
    [string]$Command,
    [string]$Argument,
    [string]$ModsFolder
)

$ErrorActionPreference = 'Stop'

$SettingsKey = 'HKCU:\Software\gta6master'
$LoaderName = 'gta6master-loader.dll'
$BuildFolder = 'build\ci\bin\Release'
$ReloadTimeoutMs = 130000
$Checkout = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))

function Show-Usage {
    Write-Host 'Usage: loader.ps1 <command>'
    Write-Host '  install [-ModsFolder <path>]  Put this checkout''s loader into vodka''s mods folder.'
    Write-Host '  use [<path> | main]           Choose the build to load (default: this checkout) and reload.'
    Write-Host '  reload                        Load the chosen build again in the running game.'
    Write-Host '  status                        Show the settings, the build and the loader.'
    exit 1
}

function Stop-WithMessage([string]$Message) {
    Write-Host $Message
    exit 1
}

function Get-FullPath([string]$Path) {
    $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Path)
}

function Get-MainCheckout {
    # Windows PowerShell turns redirected stderr into errors, which 'Stop' would throw.
    $ErrorActionPreference = 'Continue'
    $common = git -C $Checkout rev-parse --path-format=absolute --git-common-dir 2>$null
    if ($LASTEXITCODE -ne 0 -or -not $common) {
        Stop-WithMessage "Git cannot find the main checkout from $Checkout."
    }
    [IO.Path]::GetFullPath((Split-Path -Parent $common))
}

function Get-Setting([string]$Name) {
    $key = Get-Item -LiteralPath $SettingsKey -ErrorAction SilentlyContinue
    if ($key) { $key.GetValue($Name) }
}

function Set-Setting([string]$Name, [string]$Value) {
    # New-Item -Force would empty an existing key.
    if (-not (Test-Path -LiteralPath $SettingsKey)) { New-Item -Path $SettingsKey | Out-Null }
    New-ItemProperty -LiteralPath $SettingsKey -Name $Name -Value $Value -PropertyType String -Force | Out-Null
}

function Get-BuildIn([string]$Root) {
    Join-Path $Root.TrimEnd('\', '/') "$BuildFolder\gta6master.dll"
}

function Get-ChosenBuild {
    $build = Get-Setting 'Build'
    if ($build) { return $build }
    $root = Get-Setting 'BuildRoot'
    if ($root) { Get-BuildIn $root }
}

function Get-Runners {
    Get-Process -Name vodka, larp, victory -ErrorAction SilentlyContinue
}

function Test-Loader([int]$ProcessId) {
    $handle = $null
    $found = [System.Threading.EventWaitHandle]::TryOpenExisting("Local\gta6master.v1.$ProcessId.loader", [ref]$handle)
    if ($found) { $handle.Dispose() }
    $found
}

function Get-LoaderLog([int]$ProcessId) {
    Join-Path $env:LOCALAPPDATA "gta6master\logs\loader-$ProcessId.log"
}

function Find-ModsFolder {
    $candidates = @(Get-Setting 'ModsFolder')
    foreach ($process in @(Get-Runners | Where-Object { $_.ProcessName -eq 'vodka' -and $_.Path })) {
        $candidates += Join-Path (Split-Path -Parent $process.Path) 'mods'
    }
    foreach ($candidate in $candidates) {
        if ($candidate -and (Test-Path -LiteralPath $candidate -PathType Container)) { return $candidate }
    }
}

function Copy-Loader([string]$Source, [string]$Target) {
    $folder = Split-Path -Parent $Target
    Get-ChildItem -LiteralPath $folder -Filter "$LoaderName.*.old" |
        Remove-Item -Force -ErrorAction SilentlyContinue
    try {
        Copy-Item -LiteralPath $Source -Destination $Target -Force
        return
    } catch {
        if (-not (Test-Path -LiteralPath $Target)) { throw }
    }
    # A loaded DLL cannot be overwritten, but it can be renamed.
    $old = "$Target.$(Get-Date -Format 'yyyyMMddHHmmss').old"
    [IO.File]::Move($Target, $old)
    try {
        Copy-Item -LiteralPath $Source -Destination $Target -Force
    } catch {
        [IO.File]::Move($old, $Target)
        throw
    }
}

function Invoke-Install([bool]$HasModsFolder) {
    $source = Join-Path $Checkout "$BuildFolder\$LoaderName"
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
        Stop-WithMessage "The loader is not built yet; run 'cmake --build build/ci --config Release' in $Checkout first."
    }
    if ($HasModsFolder) {
        if (-not $ModsFolder) { Stop-WithMessage 'The -ModsFolder path is empty.' }
        $mods = Get-FullPath $ModsFolder
        if (-not (Test-Path -LiteralPath $mods -PathType Container)) {
            Stop-WithMessage "The mods folder $mods does not exist."
        }
    } else {
        $mods = Find-ModsFolder
        if (-not $mods) { Stop-WithMessage 'No mods folder was found; pass -ModsFolder <path to vodka''s mods folder>.' }
    }
    $root = Get-MainCheckout
    $target = Join-Path $mods $LoaderName
    Copy-Loader $source $target
    Set-Setting 'BuildRoot' $root
    Set-Setting 'ModsFolder' $mods

    Write-Host "Installed the loader to $target."
    if (Test-Path -LiteralPath (Join-Path $mods 'gta6master.dll')) {
        Write-Host "Warning: remove gta6master.dll from $mods, or it will start together with the loader."
    }
    Write-Host "It will load $(Get-ChosenBuild)."
    Write-Host 'It takes effect the next time the game starts.'
    if (Get-Runners) { Write-Host 'The running game keeps what it has until it is restarted.' }
    exit 0
}

function Invoke-Use {
    $root = Get-MainCheckout
    if (-not $Argument) {
        $build = Get-BuildIn $Checkout
    } elseif ($Argument -eq 'main') {
        $build = Get-BuildIn $root
    } else {
        $path = [IO.Path]::GetFullPath((Get-FullPath $Argument))
        if (Test-Path -LiteralPath $path -PathType Container) {
            $build = Get-BuildIn $path
        } elseif ($path -like '*.dll') {
            $build = $path
        } else {
            Stop-WithMessage "$path is not a checkout folder or a .dll file."
        }
    }
    if ($build -eq (Get-BuildIn $root)) {
        if ($null -ne (Get-Setting 'Build')) { Remove-ItemProperty -LiteralPath $SettingsKey -Name 'Build' }
        Write-Host "Using the main checkout's build: $build."
    } else {
        Set-Setting 'Build' $build
        Write-Host "Using $build."
    }
    if (-not (Get-Setting 'BuildRoot')) { Set-Setting 'BuildRoot' $root }
    if (-not (Test-Path -LiteralPath $build -PathType Leaf)) {
        Write-Host 'Warning: that file does not exist yet; build it before it can load.'
    }
    Invoke-Reload
}

# The complete lines the log gained after $Offset, and the offset after them.
function Read-NewLines([string]$Path, [long]$Offset) {
    $lines = @()
    if (Test-Path -LiteralPath $Path) {
        $stream = New-Object IO.FileStream($Path, 'Open', 'Read', 'ReadWrite')
        try {
            if ($stream.Length -gt $Offset) {
                $bytes = New-Object byte[] ($stream.Length - $Offset)
                [void]$stream.Seek($Offset, 'Begin')
                $read = $stream.Read($bytes, 0, $bytes.Length)
                $end = [Array]::LastIndexOf($bytes, [byte]10, $read - 1)
                if ($end -ge 0) {
                    $lines = @([Text.Encoding]::UTF8.GetString($bytes, 0, $end) -split "`n" |
                        ForEach-Object { $_.TrimEnd("`r") })
                    $Offset += $end + 1
                }
            }
        } finally {
            $stream.Dispose()
        }
    }
    @{ Lines = $lines; Offset = $Offset }
}

# Signals one game and prints what its loader logs. True when it loaded a build, or will load it
# when the game's window appears.
function Send-Reload([int]$ProcessId) {
    $log = Get-LoaderLog $ProcessId
    $new = Read-NewLines $log 0
    $offset = $new.Offset
    # The file may start with the lines of an earlier process that had the same PID.
    $written = $new.Lines -join "`n"
    $start = $written.LastIndexOf('Loader started in runner PID ')
    if ($start -ge 0) { $written = $written.Substring($start) }

    $signal = [System.Threading.EventWaitHandle]::OpenExisting("Local\gta6master.v1.$ProcessId.reload")
    try { [void]$signal.Set() } finally { $signal.Dispose() }
    if (-not $written.Contains('Game window found.')) {
        Write-Host 'The game is still starting. The build loads when its window appears.'
        return $true
    }

    $clock = [Diagnostics.Stopwatch]::StartNew()
    $answered = $false
    $loaded = $false
    while ($clock.ElapsedMilliseconds -lt $ReloadTimeoutMs) {
        $new = Read-NewLines $log $offset
        $offset = $new.Offset
        foreach ($line in $new.Lines) {
            $text = $line -replace '^\[[^\]]*\] ', ''
            if ($text -eq 'Reload requested.') { $answered = $true }
            if (-not $answered) { continue }
            Write-Host $text
            if ($text.StartsWith('Loaded ')) { $loaded = $true }
            if ($text.StartsWith('Reload finished')) { return $loaded }
        }
        if (-not (Get-Process -Id $ProcessId -ErrorAction SilentlyContinue)) {
            Write-Host 'The game closed before the reload finished.'
            return $false
        }
        Start-Sleep -Milliseconds 100
    }
    Write-Host "The loader did not finish the reload in time. See $log."
    $false
}

function Invoke-Reload {
    $runners = @(Get-Runners)
    $games = @($runners | Where-Object { Test-Loader $_.Id })
    if (-not $games) {
        $mods = Find-ModsFolder
        if (-not $mods -or -not (Test-Path -LiteralPath (Join-Path $mods $LoaderName) -PathType Leaf)) {
            $saved = if ($Command -eq 'use') { 'The choice is saved. ' } else { '' }
            Stop-WithMessage ("${saved}The loader is not installed. Run:`n" +
                "powershell -NoProfile -ExecutionPolicy Bypass -File `"$(Join-Path $Checkout 'tools\loader.ps1')`" install")
        }
        Write-Host 'No running game has the loader; the build loads when the game starts.'
        if ($runners) {
            Write-Host 'The running game was started before the loader was installed, so restart it.'
        }
        exit 0
    }
    $failed = $false
    foreach ($game in $games) {
        if ($games.Count -gt 1) { Write-Host "Game $($game.Id):" }
        if (-not (Send-Reload $game.Id)) { $failed = $true }
    }
    if ($failed) { exit 1 }
    exit 0
}

function Format-File([string]$Path) {
    if (Test-Path -LiteralPath $Path -PathType Leaf) {
        "written $((Get-Item -LiteralPath $Path).LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss'))"
    } else {
        'does not exist'
    }
}

function Invoke-Status {
    foreach ($name in 'BuildRoot', 'Build', 'ModsFolder') {
        $value = Get-Setting $name
        if (-not $value) { $value = 'not set' }
        Write-Host "${name}: $value"
    }

    $build = Get-ChosenBuild
    if ($build) {
        Write-Host "Build to load: $build ($(Format-File $build))"
    } else {
        Write-Host 'Build to load: none is set up; run install.'
    }

    $mods = Find-ModsFolder
    if ($mods) {
        $loader = Join-Path $mods $LoaderName
        Write-Host "Loader: $loader ($(Format-File $loader))"
    } else {
        Write-Host 'Loader: no mods folder was found.'
    }

    $runners = @(Get-Runners)
    if (-not $runners) { Write-Host 'No game is running.' }
    foreach ($runner in $runners) {
        $has = if (Test-Loader $runner.Id) { 'has the loader' } else { 'does not have the loader' }
        Write-Host "$($runner.ProcessName) (PID $($runner.Id)) $has."
        # A log left by an earlier process with the same PID is not this game's.
        $log = Get-LoaderLog $runner.Id
        if ($has -eq 'has the loader' -and (Test-Path -LiteralPath $log)) {
            Get-Content -LiteralPath $log -Encoding UTF8 -Tail 5 | ForEach-Object { Write-Host "  $_" }
        }
    }
    exit 0
}

$hasModsFolder = $PSBoundParameters.ContainsKey('ModsFolder')
if ($args.Count -or ($hasModsFolder -and $Command -ne 'install') -or ($Argument -and $Command -ne 'use')) {
    Show-Usage
}
try {
    switch ($Command) {
        'install' { Invoke-Install $hasModsFolder }
        'use' { Invoke-Use }
        'reload' { Invoke-Reload }
        'status' { Invoke-Status }
        default { Show-Usage }
    }
} catch {
    Stop-WithMessage "Failed: $($_.Exception.Message)"
}
