[CmdletBinding()]
param(
    [Parameter(Mandatory)][int]$ProcessId,
    [ValidateRange(0,60)][int]$Seconds = 5
)
$ErrorActionPreference = 'Stop'
if (-not ('ClipboardSaverMeasure' -as [type])) {
    Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class ClipboardSaverMeasure {
    [DllImport("user32")] public static extern uint GetGuiResources(IntPtr process,uint flags);
    [DllImport("user32")] public static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls,string title);
    public static IntPtr MainWindow() { return FindWindow("ClipboardSaver.MainWindow",null); }
    [DllImport("user32")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd,out int pid);
}
'@
}
$p = Get-Process -Id $ProcessId
if ($p.ProcessName -ne 'ClipboardSaver') { throw 'Select a production ClipboardSaver process.' }
$window = [ClipboardSaverMeasure]::MainWindow()
$owner = 0
[void][ClipboardSaverMeasure]::GetWindowThreadProcessId($window,[ref]$owner)
if ($owner -ne $ProcessId) { throw 'This process has no matching application window.' }
$file = Get-Item -LiteralPath $p.Path
if ($p.StartTime -lt $file.LastWriteTime) { throw 'Restart the process before sampling the version on disk.' }
$before = $p.TotalProcessorTime
$c = [Diagnostics.Stopwatch]::StartNew()
Start-Sleep -Seconds $Seconds
$p.Refresh()
[pscustomobject]@{
    Version = $p.MainModule.FileVersionInfo.ProductVersion
    WindowVisible = [ClipboardSaverMeasure]::IsWindowVisible($window)
    WorkingSetMiB = [Math]::Round($p.WorkingSet64 / 1MB,2)
    PrivateBytesMiB = [Math]::Round($p.PrivateMemorySize64 / 1MB,2)
    Threads = $p.Threads.Count
    Handles = $p.HandleCount
    GdiObjects = [ClipboardSaverMeasure]::GetGuiResources($p.Handle,0)
    CpuMs = [Math]::Round(($p.TotalProcessorTime-$before).TotalMilliseconds,2)
    ElapsedMs = [Math]::Round($c.Elapsed.TotalMilliseconds,2)
}
