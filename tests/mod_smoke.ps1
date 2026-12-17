# The runner's own mod loader (vodka's mods folder) loads the DLL: no gta6master.exe or CLI involved.
param(
    [Parameter(Mandatory)][string]$Module,
    [Parameter(Mandatory)][string]$Loader,
    [Parameter(Mandatory)][string]$TestHost
)
$ErrorActionPreference = 'Stop'

Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class ModSmoke {
    private delegate bool EnumWindowsCallback(IntPtr hwnd, IntPtr parameter);
    [DllImport("user32.dll")] private static extern bool EnumWindows(EnumWindowsCallback callback, IntPtr parameter);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetClassName(IntPtr hwnd, System.Text.StringBuilder name, int capacity);
    public static int CountMenus(uint wantedPid) {
        int count = 0;
        EnumWindowsCallback callback = delegate(IntPtr hwnd, IntPtr parameter) {
            uint owner;
            GetWindowThreadProcessId(hwnd, out owner);
            var name = new System.Text.StringBuilder(256);
            GetClassName(hwnd, name, name.Capacity);
            if (owner == wantedPid && name.ToString() == "gta6master.Menu") ++count;
            return true;
        };
        EnumWindows(callback, IntPtr.Zero);
        GC.KeepAlive(callback);
        return count;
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
    param([int]$ProcessId)
    $file = Join-Path $env:LOCALAPPDATA "gta6master\logs\gta6master-$ProcessId.log"
    if (Test-Path -LiteralPath $file) { return [string](Get-Content -LiteralPath $file -Raw) }
    return ''
}

$originalLocalAppData = $env:LOCALAPPDATA
$testData = Join-Path ([IO.Path]::GetTempPath()) ('gta6master-mod-' + [guid]::NewGuid())
$mods = Join-Path $testData 'mods'
$extra = Join-Path $testData 'extra'
New-Item -ItemType Directory -Path $mods, $extra | Out-Null
Copy-Item -LiteralPath $Module -Destination (Join-Path $mods 'gta6master.dll')
Copy-Item -LiteralPath $Module -Destination (Join-Path $extra 'gta6master.dll')
$first = Join-Path $mods 'gta6master.dll'
$second = Join-Path $extra 'gta6master.dll'
$env:LOCALAPPDATA = $testData
$hostProcess = $null
try {
    # Shader preparation: the runner loads mods, never opens a window and must still exit cleanly.
    $hostProcess = Start-Process -FilePath $TestHost -ArgumentList "--mod `"$first`" --no-window" -PassThru
    $null = $hostProcess.Handle # Keeps ExitCode readable.
    if (-not $hostProcess.WaitForExit(10000)) { throw 'The runner without a window did not exit.' }
    if ($hostProcess.ExitCode -ne 0) { throw "The runner without a window exited with $($hostProcess.ExitCode)." }
    if (-not (Read-Log $hostProcess.Id).Contains('Waiting for the game window.')) {
        throw 'The DLL did not start its mod session.'
    }

    # Two copies, as with the extra mods folder: only one may start a menu.
    $hostProcess = Start-Process -FilePath $TestHost -ArgumentList "--mod `"$first`" --mod `"$second`"" -PassThru
    $null = $hostProcess.Handle
    Wait-Until { [ModSmoke]::CountMenus([uint32]$hostProcess.Id) -gt 0 } 'The DLL did not create its menu without the loader.' 30
    Wait-Until { (Read-Log $hostProcess.Id).Contains('gta6master menu initialized.') } 'The menu did not finish starting.'
    if (-not (Read-Log $hostProcess.Id).Contains('this one stays idle')) { throw 'The second copy did not stand down.' }
    if ([ModSmoke]::CountMenus([uint32]$hostProcess.Id) -ne 1) { throw 'More than one menu was created.' }

    # The loader must neither inject a second trainer nor claim to unload this one.
    $ErrorActionPreference = 'Continue'
    & $Loader attach $hostProcess.Id 2>$null | Out-Null
    $attach = $LASTEXITCODE
    & $Loader detach $hostProcess.Id 2>$null | Out-Null
    $detach = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
    if ($attach -eq 0) { throw 'The CLI injected a second trainer.' }
    if ($detach -eq 0) { throw 'The CLI claimed to unload a trainer from the mods folder.' }
    if ([ModSmoke]::CountMenus([uint32]$hostProcess.Id) -ne 1) { throw 'The trainer did not survive the loader.' }

    $hostProcess.Refresh()
    [void]$hostProcess.CloseMainWindow()
    if (-not $hostProcess.WaitForExit(10000)) { throw 'The runner did not exit after closing its window.' }
    if ($hostProcess.ExitCode -ne 0) { throw "The runner exited with $($hostProcess.ExitCode)." }
} finally {
    $env:LOCALAPPDATA = $originalLocalAppData
    if ($hostProcess) {
        $hostProcess.Refresh()
        if (-not $hostProcess.HasExited) { Stop-Process -Id $hostProcess.Id; [void]$hostProcess.WaitForExit(3000) }
    }
    Remove-Item -LiteralPath $testData -Recurse -ErrorAction SilentlyContinue
}
