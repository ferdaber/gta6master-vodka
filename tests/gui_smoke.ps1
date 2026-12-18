param(
    [Parameter(Mandatory)][string]$GuiLoader,
    [Parameter(Mandatory)][string]$CliLoader,
    [Parameter(Mandatory)][string]$TestHost
)
$ErrorActionPreference = 'Stop'

Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class LoaderGuiSmoke {
    [StructLayout(LayoutKind.Sequential)]
    private struct ListViewItem {
        public uint Mask;
        public int Item;
        public int SubItem;
        public uint State;
        public uint StateMask;
        public IntPtr Text;
        public int TextCapacity;
        public int Image;
        public IntPtr Param;
        public int Indent;
        public int Group;
        public uint ColumnCount;
        public IntPtr Columns;
        public IntPtr ColumnFormats;
        public int GroupIndex;
    }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr GetDlgItem(IntPtr parent,int id);
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr hwnd,uint message,IntPtr wparam,IntPtr lparam);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hwnd,uint message,IntPtr wparam,IntPtr lparam);
    [DllImport("user32.dll")] public static extern bool IsWindowEnabled(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hwnd,int command);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd,out uint pid);
    [DllImport("kernel32.dll")] private static extern IntPtr OpenProcess(uint access,bool inherit,uint pid);
    [DllImport("kernel32.dll")] private static extern IntPtr VirtualAllocEx(IntPtr process,IntPtr address,IntPtr size,uint type,uint protect);
    [DllImport("kernel32.dll")] private static extern bool VirtualFreeEx(IntPtr process,IntPtr address,IntPtr size,uint type);
    [DllImport("kernel32.dll")] private static extern bool CloseHandle(IntPtr handle);
    [DllImport("kernel32.dll")] private static extern bool WriteProcessMemory(IntPtr process,IntPtr address,byte[] data,IntPtr size,out IntPtr written);
    [DllImport("kernel32.dll")] private static extern bool ReadProcessMemory(IntPtr process,IntPtr address,[Out] byte[] data,IntPtr size,out IntPtr read);
    private static IntPtr OpenListProcess(IntPtr list) {
        uint pid;
        uint thread = GetWindowThreadProcessId(list,out pid);
        if(thread == 0) throw new InvalidOperationException("The GUI list has no process.");
        IntPtr process = OpenProcess(0x0008 | 0x0010 | 0x0020 | 0x0400,false,pid);
        if(process == IntPtr.Zero) throw new InvalidOperationException("Could not inspect the GUI list.");
        return process;
    }
    public static string GetItemText(IntPtr list,int row,int subItem) {
        IntPtr process = OpenListProcess(list);
        IntPtr text = IntPtr.Zero;
        IntPtr remoteItem = IntPtr.Zero;
        try {
            const int capacity = 256;
            text = VirtualAllocEx(process,IntPtr.Zero,new IntPtr(capacity * 2),0x3000,0x04);
            remoteItem = VirtualAllocEx(process,IntPtr.Zero,new IntPtr(Marshal.SizeOf(typeof(ListViewItem))),0x3000,0x04);
            if(text == IntPtr.Zero || remoteItem == IntPtr.Zero) throw new InvalidOperationException("Could not allocate GUI list query data.");
            var item = new ListViewItem { Mask=0x0001, Item=row, SubItem=subItem, Text=text, TextCapacity=capacity };
            IntPtr local = Marshal.AllocHGlobal(Marshal.SizeOf(typeof(ListViewItem)));
            try {
                Marshal.StructureToPtr(item,local,false);
                byte[] bytes = new byte[Marshal.SizeOf(typeof(ListViewItem))];
                Marshal.Copy(local,bytes,0,bytes.Length);
                IntPtr written;
                if(!WriteProcessMemory(process,remoteItem,bytes,new IntPtr(bytes.Length),out written)) throw new InvalidOperationException("Could not query the GUI list item.");
                SendMessage(list,0x1073,new IntPtr(row),remoteItem);
                byte[] textBytes = new byte[capacity * 2];
                IntPtr read;
                if(!ReadProcessMemory(process,text,textBytes,new IntPtr(textBytes.Length),out read)) throw new InvalidOperationException("Could not read the GUI list item.");
                return System.Text.Encoding.Unicode.GetString(textBytes).TrimEnd('\0');
            } finally {
                Marshal.FreeHGlobal(local);
            }
        } finally {
            if(remoteItem != IntPtr.Zero) VirtualFreeEx(process,remoteItem,IntPtr.Zero,0x8000);
            if(text != IntPtr.Zero) VirtualFreeEx(process,text,IntPtr.Zero,0x8000);
            CloseHandle(process);
        }
    }
    public static bool SelectItem(IntPtr list,int row) {
        IntPtr process = OpenListProcess(list);
        IntPtr remoteItem = IntPtr.Zero;
        IntPtr local = IntPtr.Zero;
        try {
            remoteItem = VirtualAllocEx(process,IntPtr.Zero,new IntPtr(Marshal.SizeOf(typeof(ListViewItem))),0x3000,0x04);
            if(remoteItem == IntPtr.Zero) throw new InvalidOperationException("Could not allocate GUI list selection data.");
            var item = new ListViewItem { Mask=0x0008, Item=row, State=0x0003, StateMask=0x0003 };
            local = Marshal.AllocHGlobal(Marshal.SizeOf(typeof(ListViewItem)));
            Marshal.StructureToPtr(item,local,false);
            byte[] bytes = new byte[Marshal.SizeOf(typeof(ListViewItem))];
            Marshal.Copy(local,bytes,0,bytes.Length);
            IntPtr written;
            if(!WriteProcessMemory(process,remoteItem,bytes,new IntPtr(bytes.Length),out written)) return false;
            SendMessage(list,0x102b,new IntPtr(row),remoteItem);
            return true;
        } finally {
            if(local != IntPtr.Zero) Marshal.FreeHGlobal(local);
            if(remoteItem != IntPtr.Zero) VirtualFreeEx(process,remoteItem,IntPtr.Zero,0x8000);
            CloseHandle(process);
        }
    }
    public static int SelectedRow(IntPtr list) {
        return SendMessage(list,0x100c,new IntPtr(-1),new IntPtr(0x0002)).ToInt32();
    }
}
'@

function Wait-Until {
    param([scriptblock]$Condition,[string]$Failure)
    $clock = [Diagnostics.Stopwatch]::StartNew()
    while($clock.Elapsed.TotalSeconds -lt 12) {
        if(& $Condition) { return }
        Start-Sleep -Milliseconds 60
    }
    throw $Failure
}

function Send-ButtonClick {
    param([IntPtr]$Window,[int]$Id)
    $button = [LoaderGuiSmoke]::GetDlgItem($Window,$Id)
    if($button -eq [IntPtr]::Zero) { throw "Button $Id was not created." }
    if(-not [LoaderGuiSmoke]::PostMessage($Window,0x0111,[IntPtr]$Id,$button)) {
        throw "Could not click button $Id."
    }
}

# Menu commands have no control, only an id.
function Send-MenuCommand {
    param([IntPtr]$Window,[int]$Id)
    if(-not [LoaderGuiSmoke]::PostMessage($Window,0x0111,[IntPtr]$Id,[IntPtr]::Zero)) { throw "Could not send command $Id." }
}

# The loader checks GitHub for updates at startup; an update prompt would block the test.
$env:GTA6MASTER_NO_UPDATE_CHECK = '1'
# Auto-inject would load this test build into a game the user is playing (any running vodka.exe).
$env:GTA6MASTER_NO_AUTO_ATTACH = '1'
# A mods folder copy that is out of date and disabled in vodka, kept by this loader.
$settings = 'HKCU:\Software\gta6master'
$modsValues = 'ModsCopy','ModsCopyFolder','ModsCopyOwner'
$savedMods = @{}
if(-not (Test-Path $settings)) { [void](New-Item $settings) }
foreach($name in $modsValues) { $savedMods[$name] = (Get-ItemProperty $settings).$name }
$modsFolder = Join-Path ([IO.Path]::GetTempPath()) "gta6master-gui-smoke-$PID"
[void](New-Item -ItemType Directory -Force $modsFolder)
$disabledCopy = Join-Path $modsFolder 'gta6master.dll.disabled'
[IO.File]::WriteAllText($disabledCopy,'old')
$loaderFolder = [IO.Path]::GetDirectoryName([IO.Path]::GetFullPath($GuiLoader))
$hostProcess = Start-Process -FilePath $TestHost -PassThru
$guiProcess = $null
try {
    Set-ItemProperty $settings ModsCopy 1 -Type DWord
    Set-ItemProperty $settings ModsCopyFolder $modsFolder -Type String
    Set-ItemProperty $settings ModsCopyOwner $loaderFolder -Type String
    Wait-Until {
        $hostProcess.Refresh()
        $hostProcess.MainWindowHandle -ne [IntPtr]::Zero
    } 'The VIctory test host did not start.'

    $guiProcess = Start-Process -FilePath $GuiLoader -PassThru
    Wait-Until {
        $guiProcess.Refresh()
        $guiProcess.MainWindowHandle -ne [IntPtr]::Zero
    } 'The GUI loader window did not start.'
    $guiWindow = $guiProcess.MainWindowHandle

    $newHash = (Get-FileHash (Join-Path $loaderFolder 'gta6master.dll')).Hash
    Wait-Until { (Get-FileHash $disabledCopy -ErrorAction SilentlyContinue).Hash -eq $newHash } 'The disabled mods folder copy was not updated.'
    if(Test-Path (Join-Path $modsFolder 'gta6master.dll')) { throw 'Updating the mods folder copy enabled a disabled mod.' }
    Send-MenuCommand $guiWindow 115
    Wait-Until { -not (Test-Path $disabledCopy) } 'Switching the mods folder option off did not remove the copy.'
    Wait-Until { (Get-ItemProperty $settings).ModsCopy -eq 0 } 'The mods folder option was not saved.'

    $list = [LoaderGuiSmoke]::GetDlgItem($guiWindow,100)
    Wait-Until {
        $selected = [LoaderGuiSmoke]::SelectedRow($list)
        $selected -ge 0 -and [LoaderGuiSmoke]::GetItemText($list,$selected,2).Contains('Americas')
    } 'The GUI loader did not automatically select a window with Americas in its title.'
    $hostRow = -1
    $selectionClock = [Diagnostics.Stopwatch]::StartNew()
    while($hostRow -lt 0 -and $selectionClock.Elapsed.TotalSeconds -lt 8) {
        $rows = [LoaderGuiSmoke]::SendMessage($list,0x1004,[IntPtr]::Zero,[IntPtr]::Zero).ToInt32()
        for($row=0;$row -lt $rows;$row++) {
            if([LoaderGuiSmoke]::GetItemText($list,$row,0) -eq [string]$hostProcess.Id) {
                $hostRow=$row
                break
            }
        }
        if($hostRow -lt 0) { Start-Sleep -Milliseconds 100 }
    }
    if($hostRow -lt 0) { throw 'The GUI loader did not list the test window PID.' }
    if(-not [LoaderGuiSmoke]::SelectItem($list,$hostRow)) { throw 'Could not select the VIctory test window.' }
    Wait-Until {
        [LoaderGuiSmoke]::IsWindowEnabled([LoaderGuiSmoke]::GetDlgItem($guiWindow,102))
    } 'Selecting the game did not enable the injection button.'

    Send-ButtonClick $guiWindow 102
    Wait-Until {
        $modules = Get-Process -Id $hostProcess.Id -Module -ErrorAction SilentlyContinue
        $modules.ModuleName -contains 'gta6master.dll'
    } 'gta6master was not loaded.'
    Wait-Until {
        [LoaderGuiSmoke]::IsWindowEnabled([LoaderGuiSmoke]::GetDlgItem($guiWindow,103))
    } 'The GUI loader did not enable the unload button after injection.'
    # On by default; the tester may have switched it off in the Options menu.
    $minimize = (Get-ItemProperty 'HKCU:\Software\gta6master' -ErrorAction SilentlyContinue).AutoMinimizeLoader -ne 0
    if($minimize) {
        # Hidden in the notification area, or minimized to the taskbar when there is none (no Explorer).
        Wait-Until {
            -not [LoaderGuiSmoke]::IsWindowVisible($guiWindow) -or [LoaderGuiSmoke]::IsIconic($guiWindow)
        } 'The GUI loader did not minimize after injection.'
        if([LoaderGuiSmoke]::IsIconic($guiWindow)) {
            [void][LoaderGuiSmoke]::ShowWindow($guiWindow,9)
        } else {
            # A left click on the tray icon: WM_TRAY_ICON (WM_APP + 6) with WM_LBUTTONUP.
            [void][LoaderGuiSmoke]::PostMessage($guiWindow,0x8006,[IntPtr]1,[IntPtr]0x202)
        }
        Wait-Until {
            [LoaderGuiSmoke]::IsWindowVisible($guiWindow) -and -not [LoaderGuiSmoke]::IsIconic($guiWindow)
        } 'The GUI loader could not be restored.'
    }
    Send-ButtonClick $guiWindow 103
    Wait-Until {
        $modules = Get-Process -Id $hostProcess.Id -Module -ErrorAction SilentlyContinue
        -not ($modules.ModuleName -contains 'gta6master.dll')
    } 'The GUI loader did not unload gta6master.'
    Wait-Until {
        [LoaderGuiSmoke]::IsWindowEnabled([LoaderGuiSmoke]::GetDlgItem($guiWindow,102))
    } 'The GUI loader did not re-enable injection after unload.'
    if([LoaderGuiSmoke]::IsIconic($guiWindow) -or -not [LoaderGuiSmoke]::IsWindowVisible($guiWindow)) {
        throw 'Unloading minimized the GUI loader.'
    }

    # Closing the loader unloads the trainer from every process it injected.
    Send-ButtonClick $guiWindow 102
    Wait-Until {
        [LoaderGuiSmoke]::IsWindowEnabled([LoaderGuiSmoke]::GetDlgItem($guiWindow,103))
    } 'The GUI loader did not finish the second injection.'
    [void]$guiProcess.CloseMainWindow()
    if(-not $guiProcess.WaitForExit(15000)) { throw 'The GUI loader did not exit after closing.' }
    Wait-Until {
        $modules = Get-Process -Id $hostProcess.Id -Module -ErrorAction SilentlyContinue
        -not ($modules.ModuleName -contains 'gta6master.dll')
    } 'Closing the GUI loader did not unload gta6master.'
} finally {
    # Each step has its own try, so that a failure never skips the next ones. The loader goes first: while
    # it runs, it can still write ModsCopy over the restored value.
    try {
        if($guiProcess) {
            $guiProcess.Refresh()
            if(-not $guiProcess.HasExited) {
                [void]$guiProcess.CloseMainWindow()
                if(-not $guiProcess.WaitForExit(3000)) {
                    Stop-Process -Id $guiProcess.Id -Force
                    if(-not $guiProcess.WaitForExit(5000)) { throw 'The GUI loader is still running.' }
                }
            }
        }
    } catch { Write-Warning "Could not stop the GUI loader: $_" }
    foreach($name in $modsValues) {
        try {
            if($null -eq $savedMods[$name]) { Remove-ItemProperty $settings $name -ErrorAction SilentlyContinue }
            else { Set-ItemProperty $settings $name $savedMods[$name] }
        } catch { Write-Warning "Could not restore ${name}: $_" }
    }
    try {
        if(Test-Path $modsFolder) { Remove-Item -Recurse -Force $modsFolder }
    } catch { Write-Warning "Could not delete ${modsFolder}: $_" }
    try {
        $hostProcess.Refresh()
        if(-not $hostProcess.HasExited) {
            [void]$hostProcess.CloseMainWindow()
            if(-not $hostProcess.WaitForExit(3000)) { Stop-Process -Id $hostProcess.Id }
        }
    } catch { Write-Warning "Could not stop the test host: $_" }
}
