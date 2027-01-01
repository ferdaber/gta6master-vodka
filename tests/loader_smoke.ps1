# The loader in the test host: no window, two loader copies, an early reload request, reloads with a good, a missing and a
# broken build, and the menu reopening after a reload.
param(
    [Parameter(Mandatory)][string]$Loader,
    [Parameter(Mandatory)][string]$Module,
    [Parameter(Mandatory)][string]$TestHost
)
$ErrorActionPreference = 'Stop'

Add-Type @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class LoaderSmoke {
    private delegate bool EnumWindowsCallback(IntPtr hwnd, IntPtr parameter);
    [DllImport("user32.dll")] private static extern bool EnumWindows(EnumWindowsCallback callback, IntPtr parameter);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetClassName(IntPtr hwnd, System.Text.StringBuilder name, int capacity);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hwnd, uint message, IntPtr wparam, IntPtr lparam);
    public static IntPtr[] Menus(uint wantedPid) {
        var menus = new List<IntPtr>();
        EnumWindowsCallback callback = delegate(IntPtr hwnd, IntPtr parameter) {
            uint owner;
            GetWindowThreadProcessId(hwnd, out owner);
            var name = new System.Text.StringBuilder(256);
            GetClassName(hwnd, name, name.Capacity);
            if (owner == wantedPid && name.ToString() == "gta6master.Menu") menus.Add(hwnd);
            return true;
        };
        EnumWindows(callback, IntPtr.Zero);
        GC.KeepAlive(callback);
        return menus.ToArray();
    }
}
"@

function Wait-Until {
    param([scriptblock]$Condition, [string]$Failure, [int]$Seconds = 10)
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while ($clock.Elapsed.TotalSeconds -lt $Seconds) {
        if (& $Condition) { return }
        Start-Sleep -Milliseconds 100
    }
    throw $Failure
}

function Read-Log {
    param([string]$Name)
    $file = Join-Path $env:LOCALAPPDATA "gta6master\logs\$Name-$($hostProcess.Id).log"
    if (Test-Path -LiteralPath $file) { return [string](Get-Content -LiteralPath $file -Raw) }
    return ''
}

function Get-Menu {
    $menus = @([LoaderSmoke]::Menus([uint32]$hostProcess.Id))
    if ($menus.Count -gt 1) { throw 'More than one menu was created.' }
    if ($menus.Count -eq 1) { return $menus[0] }
    return [IntPtr]::Zero
}

function Count-Loads { return [regex]::Matches((Read-Log 'loader'), '\] Loaded ').Count }

function Count-Finished { return [regex]::Matches((Read-Log 'loader'), '\] Reload finished: ').Count }

function Request-Reload {
    [void][System.Threading.EventWaitHandle]::OpenExisting("Local\gta6master.v1.$($hostProcess.Id).reload").Set()
}

# Reloads and waits for the replacement: another load in the loader's log and another menu window.
function Invoke-Reload {
    $old = Get-Menu
    $loads = Count-Loads
    $finished = Count-Finished
    Request-Reload
    Wait-Until { (Count-Finished) -eq $finished + 1 } 'The loader did not finish the reload.'
    if ((Count-Loads) -ne $loads + 1) { throw 'The loader did not load the new build.' }
    Wait-Until { $menu = Get-Menu; $menu -ne [IntPtr]::Zero -and $menu -ne $old } 'The reload did not create a new menu.'
}

# A reload that the loader refuses leaves the running menu alone.
function Assert-Refused {
    param([string]$Message)
    $old = Get-Menu
    $loads = Count-Loads
    $finished = Count-Finished
    Request-Reload
    Wait-Until { (Count-Finished) -eq $finished + 1 } 'The loader did not finish the reload.'
    if (-not (Read-Log 'loader').Contains($Message)) { throw "The loader did not log '$Message'." }
    if ((Get-Menu) -ne $old -or (Count-Loads) -ne $loads) { throw "The running build was replaced despite '$Message'." }
}

$originalLocalAppData = $env:LOCALAPPDATA
$originalBuild = $env:GTA6MASTER_BUILD
$testData = Join-Path ([IO.Path]::GetTempPath()) ('gta6master-loader-' + [guid]::NewGuid())
$buildFolder = Join-Path $testData 'build'
$first = Join-Path $testData 'mods\gta6master-loader.dll'
$second = Join-Path $testData 'extra\gta6master-loader.dll'
New-Item -ItemType Directory -Path $buildFolder, (Split-Path $first), (Split-Path $second) | Out-Null
Copy-Item -LiteralPath $Loader -Destination $first
Copy-Item -LiteralPath $Loader -Destination $second
$build = Join-Path $buildFolder 'gta6master.dll'
Copy-Item -LiteralPath $Module -Destination $build
$env:LOCALAPPDATA = $testData
$env:GTA6MASTER_BUILD = $build
$hostProcess = $null
try {
    # Shader preparation: the runner loads mods, never opens a window and must still exit cleanly.
    $hostProcess = Start-Process -FilePath $TestHost -ArgumentList "--mod `"$first`" --no-window" -PassThru
    $null = $hostProcess.Handle # Keeps ExitCode readable.
    if (-not $hostProcess.WaitForExit(10000)) { throw 'The runner without a window did not exit.' }
    if ($hostProcess.ExitCode -ne 0) { throw "The runner without a window exited with $($hostProcess.ExitCode)." }
    if (-not (Read-Log 'loader').Contains('Waiting for the game window.')) { throw 'The loader did not start.' }

    # Two copies, as with an extra mods folder: only one may load a trainer.
    $hostProcess = Start-Process -FilePath $TestHost -ArgumentList "--mod `"$first`" --mod `"$second`"" -PassThru
    $null = $hostProcess.Handle
    # A reload requested before the first load must not load the build a second time.
    Wait-Until { (Read-Log 'loader').Contains('Waiting for the game window.') } 'The loader did not start.'
    Request-Reload
    Wait-Until { (Get-Menu) -ne [IntPtr]::Zero } 'The loader did not start the menu.' 20
    Wait-Until { (Count-Finished) -eq 1 } 'The loader did not finish the first load.'
    if ((Count-Loads) -ne 1) { throw 'The loader did not report the loaded build.' }
    if (-not (Read-Log 'loader').Contains('stays idle')) { throw 'The second loader did not stand down.' }
    Start-Sleep -Seconds 1
    if ((Count-Loads) -ne 1) { throw 'A reload requested before the first load loaded the build again.' }

    # The build file is free to be rebuilt while its copy is loaded.
    Copy-Item -LiteralPath $Module -Destination $build -Force
    Invoke-Reload
    Wait-Until {
        @(Get-ChildItem -LiteralPath $buildFolder -Filter 'gta6master.loaded-*.dll').Count -eq 1
    } 'The previous copy of the build was not removed.'
    if ([LoaderSmoke]::IsWindowVisible((Get-Menu))) { throw 'A menu that was closed opened after a reload.' }

    Remove-Item -LiteralPath $build
    Assert-Refused 'does not exist'

    Set-Content -LiteralPath $build -Value 'not a library'
    Assert-Refused 'is not a 64-bit DLL'

    Copy-Item -LiteralPath $Module -Destination $build -Force
    if (-not [LoaderSmoke]::PostMessage((Get-Menu), 0x8001, [IntPtr]::Zero, [IntPtr]::Zero)) {
        throw 'Could not send the test menu toggle.'
    }
    Wait-Until { [LoaderSmoke]::IsWindowVisible((Get-Menu)) } 'The menu did not open.'
    Invoke-Reload
    Wait-Until { [LoaderSmoke]::IsWindowVisible((Get-Menu)) } 'The menu that was open did not reopen after the reload.'

    # The first load, then every request answered by one line saying what is running.
    $marks = [regex]::Matches((Read-Log 'loader'), '\] (Reload requested\.|Reload finished: [^\r\n]*)') |
        ForEach-Object { $_.Groups[1].Value }
    $running = "Reload finished: $build is running."
    $expected = @($running) + @('Reload requested.', $running) * 4
    if (($marks -join '|') -ne ($expected -join '|')) { throw "The reloads in the loader's log are $($marks -join '|')" }

    $hostProcess.Refresh()
    [void]$hostProcess.CloseMainWindow()
    if (-not $hostProcess.WaitForExit(10000)) { throw 'The runner did not exit after closing its window.' }
    if ($hostProcess.ExitCode -ne 0) { throw "The runner exited with $($hostProcess.ExitCode)." }
} finally {
    $env:LOCALAPPDATA = $originalLocalAppData
    $env:GTA6MASTER_BUILD = $originalBuild
    if ($hostProcess) {
        $hostProcess.Refresh()
        if (-not $hostProcess.HasExited) { Stop-Process -Id $hostProcess.Id; [void]$hostProcess.WaitForExit(3000) }
    }
    Remove-Item -LiteralPath $testData -Recurse -ErrorAction SilentlyContinue
}
