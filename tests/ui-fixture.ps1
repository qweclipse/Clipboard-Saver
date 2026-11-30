[CmdletBinding()]
param(
    [string]$BuildDirectory = 'build/release',
    [string]$ScreenshotDirectory = 'build/ui-screenshots',
    [string]$Report = 'build/ui-fixture.json',
    [switch]$MeasureOnly
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$references = @([Drawing.Bitmap].Assembly.Location, [Drawing.Graphics].Assembly.Location, [Drawing.Size].Assembly.Location,
    [Runtime.InteropServices.DllImportAttribute].Assembly.Location, 'System.Runtime.dll','System.Collections.dll')
$references += @(Get-ChildItem -LiteralPath ([AppContext]::BaseDirectory) -Filter System.Private.Windows.*.dll | Select-Object -ExpandProperty FullName)
Add-Type -ReferencedAssemblies ($references | Select-Object -Unique) -TypeDefinition @'
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Text;

public static class FixtureWindow {
    [StructLayout(LayoutKind.Sequential)] struct Rect { public int Left, Top, Right, Bottom; }
    [DllImport("user32",CharSet=CharSet.Unicode)] static extern IntPtr FindWindowEx(IntPtr parent,IntPtr after,string cls,string title);
    [DllImport("user32")] static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32",EntryPoint="GetWindowLongW")] static extern int GetWindowLong(IntPtr window,int index);
    public static bool CanResize(IntPtr window) { return (GetWindowLong(window,-16)&0x00040000)!=0; }
    [DllImport("user32")] public static extern uint GetDpiForWindow(IntPtr window);
    [DllImport("user32")] static extern bool GetWindowRect(IntPtr window,out Rect bounds);
    [DllImport("user32")] static extern bool PrintWindow(IntPtr window,IntPtr dc,uint flags);
    [DllImport("user32")] static extern uint GetWindowThreadProcessId(IntPtr window,out int pid);
    [DllImport("user32")] public static extern bool IsWindowEnabled(IntPtr window);
    [DllImport("user32")] public static extern IntPtr GetDlgItem(IntPtr window,int id);
    [DllImport("user32")] static extern uint GetGuiResources(IntPtr process,uint flags);
    [DllImport("user32")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32")] public static extern uint GetClipboardSequenceNumber();
    [DllImport("user32",EntryPoint="SendMessageTimeoutW",SetLastError=true)] static extern IntPtr Send(
        IntPtr window,uint message,IntPtr w,IntPtr l,uint flags,uint timeout,out IntPtr result);
    [DllImport("user32",EntryPoint="PostMessageW",SetLastError=true)] public static extern bool Post(IntPtr window,uint message,IntPtr w,IntPtr l);
    public static long Message(IntPtr window,uint message,long w=0,long l=0) {
        IntPtr result;
        if (Send(window,message,(IntPtr)w,(IntPtr)l,2,5000,out result)==IntPtr.Zero)
            throw new InvalidOperationException("Fixture window did not respond to message "+message+" ("+Marshal.GetLastWin32Error()+")");
        return result.ToInt64();
    }
    public static IntPtr Find(string cls,int pid) {
        for (IntPtr window=IntPtr.Zero;;) {
            window=FindWindowEx(IntPtr.Zero,window,cls,null);
            if (window==IntPtr.Zero) return window;
            int owner;
            GetWindowThreadProcessId(window,out owner);
            if (owner==pid) return window;
        }
    }
    [DllImport("user32")] static extern bool SetWindowPos(IntPtr window,IntPtr z,int x,int y,int w,int h,uint flags);
    [DllImport("user32",EntryPoint="SendMessageW",CharSet=CharSet.Unicode)]
    static extern IntPtr SetTextMessage(IntPtr window,uint message,IntPtr w,string value);
    [DllImport("user32",EntryPoint="SendMessageW",CharSet=CharSet.Unicode)]
    static extern IntPtr GetTextMessage(IntPtr window,uint message,IntPtr w,StringBuilder value);
    public static void Resize(IntPtr window,int w,int h) {
        Rect r;
        if (!GetWindowRect(window,out r) || r.Left>-10000 || r.Top>-10000 ||
            !SetWindowPos(window,IntPtr.Zero,0,0,w,h,0x0016))
            throw new InvalidOperationException("Could not resize the off-screen window");
    }
    public static void SetText(IntPtr window,string value) {
        SetTextMessage(window,0x000C,IntPtr.Zero,value);
    }
    public static string Text(IntPtr window) {
        var length=(int)Message(window,0x000E);
        var text=new StringBuilder(length+1);
        GetTextMessage(window,0x000D,(IntPtr)(length+1),text);
        return text.ToString();
    }
    public static bool Disjoint(IntPtr parent,params int[] ids) {
        var seen=new System.Collections.Generic.List<Rect>();
        foreach (int id in ids) {
            var child=GetDlgItem(parent,id);
            Rect r;
            if (!IsWindowVisible(child) || !GetWindowRect(child,out r)) return false;
            foreach (var other in seen)
                if (r.Left<other.Right && r.Right>other.Left && r.Top<other.Bottom && r.Bottom>other.Top)
                    return false;
            seen.Add(r);
        }
        return true;
    }
    public static bool Visible(IntPtr window) { return IsWindowVisible(window); }
    public static uint Gdi(IntPtr process) { return GetGuiResources(process,0); }
    public static int Width(IntPtr window) {
        Rect r;
        return GetWindowRect(window,out r)?r.Right-r.Left:0;
    }
    public static int Height(IntPtr window) {
        Rect r;
        return GetWindowRect(window,out r)?r.Bottom-r.Top:0;
    }
    public static void Snapshot(IntPtr window,string path) {
        Rect i;
        if (!GetWindowRect(window,out i) || i.Right<=i.Left || i.Bottom<=i.Top)
            throw new InvalidOperationException("Invalid fixture bounds");
        if (i.Left>-10000 || i.Top>-10000)
            throw new InvalidOperationException("Fixture moved onto the active desktop");
        using (var bitmap=new Bitmap(i.Right-i.Left,i.Bottom-i.Top))
        using (var canvas=Graphics.FromImage(bitmap)) {
            var dc=canvas.GetHdc();
            try {
                if (!PrintWindow(window,dc,0)) throw new InvalidOperationException("PrintWindow failed");
            } finally { canvas.ReleaseHdc(dc); }
            if (!String.IsNullOrEmpty(path)) bitmap.Save(path,ImageFormat.Png);
        }
    }
}
'@
function Wait-For([scriptblock]$Probe, [string]$What, [int]$Timeout = 10000) {
    $timer = [Diagnostics.Stopwatch]::StartNew()
    do {
        $value = & $Probe
        if ($value -is [IntPtr]) {
            if ($value -ne [IntPtr]::Zero) { return $value }
        } elseif ($value) { return $value }
        Start-Sleep -Milliseconds 20
    } while ($timer.ElapsedMilliseconds -lt $Timeout)
    throw "Timed out waiting for $What."
}
function Assert-Fixture($Condition, [string]$Failure) {
    if (-not $Condition) { throw $Failure }
}
function Sample($Process) {
    $Process.Refresh()
    @{
        WorkingMiB = [Math]::Round($Process.WorkingSet64 / 1MB, 2)
        PrivateMiB = [Math]::Round($Process.PrivateMemorySize64 / 1MB, 2)
        Gdi = [FixtureWindow]::Gdi($Process.Handle)
        Handles = $Process.HandleCount
    }
}
function Snapshot([IntPtr]$Window, [string]$Name) {
    [FixtureWindow]::Snapshot($Window,(Join-Path $shots "$Name.png"))
}
function Stop-Fixture($Process, [IntPtr]$Window) {
    if (!$Process.HasExited) {
        if ($Window -ne [IntPtr]::Zero) { [FixtureWindow]::Message($Window,0x8019) | Out-Null }
        if (!$Process.WaitForExit(7000)) { throw 'Fixture did not stop.' }
    }
}
$binary = (Get-Item -LiteralPath "$BuildDirectory/Release/UiFixture.exe").FullName
$shots = (New-Item -ItemType Directory -Force -Path $ScreenshotDirectory).FullName
$reportDir = Split-Path -Parent $Report
if ($reportDir) { New-Item -ItemType Directory -Force -Path $reportDir | Out-Null }
$trial = (New-Item -ItemType Directory -Path "$BuildDirectory/ui-$([guid]::NewGuid())").FullName
Copy-Item -LiteralPath $binary -Destination $trial
$exe = Join-Path $trial UiFixture.exe
$ini = Join-Path $trial ClipboardSaver.ini
$logDir = Join-Path $trial Logs
$exportDir = Join-Path $trial Export
function Start-Fixture([int]$Language,[int]$Theme,[switch]$KeepConfig,[switch]$DefaultClick) {
    if (!$KeepConfig) { @('[ClipboardSaver]', 'startTray=1', "clickCopy=$([int]$DefaultClick.IsPresent)", 'text=0', 'images=0', 'previewFade=0',
        'previewDelay=200', 'previewClose=130', 'previewSize=550', 'dismissOnBlur=1', 'logLevel=3',
        "logFolder=$logDir", "folder=$exportDir", "uiLanguage=$Language", "theme=$Theme") | Set-Content -Encoding Unicode -LiteralPath $ini }
    Start-Process -FilePath $exe -WorkingDirectory $trial -WindowStyle Hidden -PassThru
}
function View-Row([IntPtr]$Main,[int]$Index,[bool]$Hover=$false) {
    [FixtureWindow]::Message($Main,0x8068,$Index,[int]$Hover) | Out-Null
    return [IntPtr](Wait-For { [FixtureWindow]::Message($Main,0x806B) } 'viewer window')
}
function Ready([IntPtr]$Main) {
    Wait-For { [FixtureWindow]::Message($Main,0x806C) } 'viewer content' | Out-Null
}
function Close-View([IntPtr]$Main,[IntPtr]$View) {
    [FixtureWindow]::Message($View,0x0010) | Out-Null
    Wait-For { -not [FixtureWindow]::Message($Main,0x806B) } 'viewer to close' | Out-Null
}
function Wheel([IntPtr]$Target,[int]$Delta) {
    $viewer = [int]($Target -ne $list)
    [FixtureWindow]::Message($main,0x8070,[uint32]($Delta -band 65535)*65536,$viewer) | Out-Null
}
function Measure-Settings($Process,[IntPtr]$Options) {
    [FixtureWindow]::Resize($Options,694,601)
    [FixtureWindow]::Snapshot($Options,$null)
    Assert-Fixture ([FixtureWindow]::Message($Options,0x8074) -eq 1) 'Settings redraw measurement could not start.'
    $Process.Refresh()
    $cpu = $Process.TotalProcessorTime.TotalMilliseconds
    $resizeMs = 0
    $paintMs = 0
    foreach ($i in 1..48) {
        $clock = [Diagnostics.Stopwatch]::StartNew()
        [FixtureWindow]::Resize($Options,(694 + (($i*17) % 239)),(450 + (($i*11) % 193)))
        $resizeMs += $clock.Elapsed.TotalMilliseconds
        $clock.Restart()
        [FixtureWindow]::Snapshot($Options,$null)
        $paintMs += $clock.Elapsed.TotalMilliseconds
    }
    $Process.Refresh()
    $measured = [ordered]@{
        Iterations = 48
        CpuMs = $Process.TotalProcessorTime.TotalMilliseconds - $cpu
        ResizeMs = [Math]::Round($resizeMs,2)
        SnapshotMs = [Math]::Round($paintMs,2)
        LayoutCalls = [FixtureWindow]::Message($Options,0x8074,1)
        LayoutUs = [FixtureWindow]::Message($Options,0x8074,2)
        ParentDraws = [FixtureWindow]::Message($Options,0x8074,3)
        ParentDrawUs = [FixtureWindow]::Message($Options,0x8074,4)
        ChildPaintMessages = [FixtureWindow]::Message($Options,0x8074,5)
        ChildEraseMessages = [FixtureWindow]::Message($Options,0x8074,6)
        Memory = Sample $Process
    }
    return $measured
}
function In-Option([IntPtr]$Options,[int]$Control,[int]$Key,[int]$Modifiers=0,[int]$Command=0) {
    [FixtureWindow]::Message($Options,0x8075,($Control+65536*$Command),($Key+65536*$Modifiers))
}
function Main-Window($Process) { Wait-For { [FixtureWindow]::Find('ClipboardSaver.UiFixture',$Process.Id) } 'fixture main window' }
$result = [ordered]@{}
$p = $null
$main = [IntPtr]::Zero
try {
    $p = Start-Fixture 0 1
    $main = Main-Window $p
    Assert-Fixture (-not [FixtureWindow]::Visible($main)) 'Fixture started on screen.'
    Start-Sleep -Milliseconds 220
    $result.TrayIdle = Sample $p
    $p.Refresh()
    $cpu = $p.TotalProcessorTime.TotalMilliseconds
    Start-Sleep -Milliseconds 3000
    $p.Refresh()
    $result.IdleCpuMsPer3s = $p.TotalProcessorTime.TotalMilliseconds - $cpu
    Assert-Fixture ([FixtureWindow]::Post($main,0x8014,0,0)) "Fixture could not open."
    $list = [FixtureWindow]::GetDlgItem($main,106)
    Wait-For { [FixtureWindow]::Message($list,0x018B) -ge 30 } 'synthetic history' | Out-Null
    Start-Sleep -Milliseconds 550
    [FixtureWindow]::Message($main,0x0231) | Out-Null
    $paint = 1..6 | ForEach-Object {
        $extent = if ($_ % 2) { 828 + 742*65536 } else { 706 + 687*65536 }
        [FixtureWindow]::Message($main,0x8071,0,$extent)
    }
    [FixtureWindow]::Message($main,0x0232) | Out-Null
    if (!$MeasureOnly) { Assert-Fixture ($paint -notcontains 0) 'Main resize did not invalidate the entire card surface.' }
    if (!$MeasureOnly) { $result.MainResize = 'PASS' }
    Snapshot $main 'history-light-ru'
    $result.History = Sample $p

    $seq = [FixtureWindow]::GetClipboardSequenceNumber()
    [FixtureWindow]::Message($main,0x806E,0x0200,(40 + 32*65536)) | Out-Null
    [FixtureWindow]::Message($main,0x806E,0x0200,(40 + 145*65536)) | Out-Null
    [FixtureWindow]::Message($main,0x806E,0x0200,(40 + 32*65536)) | Out-Null
    $armed = [FixtureWindow]::Message($main,0x806D)
    $point = [FixtureWindow]::Message($list,0x01A9,0,(40 + 32*65536))
    $view = [IntPtr](Wait-For { [FixtureWindow]::Message($main,0x806B) } "debounced hover (arm=$armed, hit=$point)")
    Ready $main
    Assert-Fixture ([FixtureWindow]::Message($main,0x806C) -eq 960) 'A stale hover request won.'
    Snapshot $view 'image-light-ru'
    [FixtureWindow]::Message($main,0x806E,0x02A3) | Out-Null
    [FixtureWindow]::Message($main,0x806F,0x0200,(30 + 80*65536)) | Out-Null
    Start-Sleep -Milliseconds 180
    Assert-Fixture ([FixtureWindow]::Message($main,0x806B) -eq $view.ToInt64()) 'Moving into the viewer closed it.'
    [FixtureWindow]::Message($main,0x806F,0x02A3) | Out-Null
    Wait-For { -not [FixtureWindow]::Message($main,0x806B) } 'hover close delay' | Out-Null

    $view = View-Row $main 2
    Ready $main
    Assert-Fixture ([FixtureWindow]::Message($main,0x806C) -eq 540) 'Portrait did not load.'
    Snapshot $view 'portrait-alpha-light-ru'
    [FixtureWindow]::Message($view,0x0111,2) | Out-Null
    Wheel $view 120
    Close-View $main $view
    $view = View-Row $main 3
    Ready $main
    $edit = [FixtureWindow]::GetDlgItem($view,6)
    $length = [FixtureWindow]::Message($edit,0x000E)
    Assert-Fixture ($length -ge 240000 -and $length -lt 241000) 'Long text presentation cap is wrong.'
    $previous = [FixtureWindow]::Message($edit,0x00CE)
    Wheel $view -120
    $wheelLine=[FixtureWindow]::Message($edit,0x00CE)
    Assert-Fixture ($wheelLine -gt $previous) 'Text viewer did not scroll.'
    if (!$MeasureOnly) {
        $textBar=[FixtureWindow]::GetDlgItem($view,7)
        [FixtureWindow]::Message($textBar,0x0100,0x22) | Out-Null
        Assert-Fixture ([FixtureWindow]::Message($edit,0x00CE) -gt $wheelLine) 'Text scrollbar Page Down did not scroll.'
        [FixtureWindow]::Message($textBar,0x0100,0x24) | Out-Null
    }
    [FixtureWindow]::Message($edit,0x00B1,0,18) | Out-Null
    Snapshot $view 'long-text-light-ru'
    Close-View $main $view
    $result.PreviewClipboardSequenceStable = ($seq -eq [FixtureWindow]::GetClipboardSequenceNumber())
    $result.CappedTextUnits = $length

    $peak = @{}
    foreach ($index in (28,29)) {
        $p.Refresh()
        $view = View-Row $main $index
        Ready $main
        $picWidth = [FixtureWindow]::Message($main,0x806C)
        Assert-Fixture ($picWidth -eq (3840 * ($index - 27))) 'Incorrect original image width.'
        $peak["$picWidth"] = Sample $p
        $peak["$picWidth"].PeakSinceStartMiB = [Math]::Round($p.PeakWorkingSet64 / 1MB,2)
        Close-View $main $view
    }
    $result.Preview = $peak
    Start-Sleep -Milliseconds 150
    $result.AfterPreview = Sample $p
    $baselineGdi = $result.AfterPreview.Gdi
    1..16 | ForEach-Object {
        $view = View-Row $main 0
        Ready $main
        Close-View $main $view
    }
    $result.After16Cycles = Sample $p
    Assert-Fixture ($result.After16Cycles.Gdi -le ($baselineGdi+1)) 'GDI resource count grew after preview cycles.'
    $scrollBefore = [FixtureWindow]::Message($main,0x8069)
    Wheel $list -30
    Start-Sleep -Milliseconds 35
    $scrollBetween = [FixtureWindow]::Message($main,0x8069)
    Wait-For { -not [FixtureWindow]::Message($main,0x806A) } 'wheel transition end' | Out-Null
    $scrollAfter = [FixtureWindow]::Message($main,0x8069)
    Assert-Fixture ($scrollAfter -gt $scrollBefore -and $scrollAfter -lt 112) 'Scroll is not pixel-based.'
    $result.ScrollPixels = @($scrollBefore,$scrollBetween,$scrollAfter)
    $p.Refresh()
    $cpu = $p.TotalProcessorTime.TotalMilliseconds
    $wall = [Diagnostics.Stopwatch]::StartNew()
    1..40 | ForEach-Object { Wheel $list $(if ($_ % 8 -lt 4) {-45} else {45}); [FixtureWindow]::Snapshot($main,$null); Start-Sleep -Milliseconds 15 }
    Wait-For { -not [FixtureWindow]::Message($main,0x806A) } 'scroll timer stop' | Out-Null
    $p.Refresh()
    $result.ScrollCpuMs = $p.TotalProcessorTime.TotalMilliseconds - $cpu
    $result.ScrollWallMs = [Math]::Round($wall.Elapsed.TotalMilliseconds,1)

    [FixtureWindow]::Message($main,0x0111,105) | Out-Null
    $options = Wait-For { [FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id) } 'settings window'
    [FixtureWindow]::Message($options,0x0111,503) | Out-Null
    $result.SettingsResize = Measure-Settings $p $options
    if ($MeasureOnly) {
        $result.Status = 'PASS'
        $result | ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 -LiteralPath $Report
        return
    }
    $folderField=[FixtureWindow]::GetDlgItem($options,419)
    [FixtureWindow]::SetText($folderField,'C:\Examples\Clipboard Saver')
    [FixtureWindow]::Resize($options,746,720)
    Assert-Fixture ([FixtureWindow]::Disjoint($options,(710..716))) 'Naming controls are clipped or overlap.'
    Snapshot $options 'saving-light-ru-before'
    1..8 | ForEach-Object {
        [FixtureWindow]::Resize($options,(673+$_*11),(407+$_*19))
        Assert-Fixture ([FixtureWindow]::Disjoint($options,[int[]]@(435,434,436))) 'Settings footer buttons overlap.'
    }
    [FixtureWindow]::Resize($options,746,720)
    Snapshot $options 'saving-light-ru'
    Assert-Fixture ((Get-FileHash (Join-Path $shots 'saving-light-ru-before.png')).Hash -eq
        (Get-FileHash (Join-Path $shots 'saving-light-ru.png')).Hash) 'Settings pixels changed after shrinking and restoring.'
    $result.ResizePixels = 'PASS'
    $optBar=[FixtureWindow]::GetDlgItem($options,670)
    Assert-Fixture ([FixtureWindow]::Visible($optBar)) 'Settings scrollbar is hidden while content overflows.'
    [FixtureWindow]::Message($optBar,0x0100,0x23) | Out-Null
    Assert-Fixture ([FixtureWindow]::Message($optBar,0x00E1) -gt 0) 'Settings scrollbar End did not move.'
    [FixtureWindow]::Message($optBar,0x0100,0x24) | Out-Null
    $pattern = [FixtureWindow]::GetDlgItem($options,422)
    [FixtureWindow]::SetText($pattern,'Мои скриншоты')
    [FixtureWindow]::Message($pattern,0x00B1,99,99) | Out-Null
    Assert-Fixture ([FixtureWindow]::Text([FixtureWindow]::GetDlgItem($options,716)).Contains('Мои скриншоты_001.png')) 'Plain Unicode example missing.'
    [FixtureWindow]::Message($options,0x0111,710) | Out-Null
    [FixtureWindow]::Message($options,0x0111,711) | Out-Null
    Assert-Fixture ([FixtureWindow]::Text($pattern) -eq 'Мои скриншоты_{date}_{time}') 'Parameter buttons misplaced or replaced text.'
    [FixtureWindow]::SetText($pattern,'Screenshot_da')
    [FixtureWindow]::Message($pattern,0x00B1,99,99) | Out-Null
    Assert-Fixture ((In-Option $options 422 0 0 1) -eq 1) 'Date suggestion not shown.'
    Snapshot $options 'autocomplete-light-ru'
    Assert-Fixture ((In-Option $options 422 0x0D) -eq 1 -and [FixtureWindow]::Text($pattern) -eq 'Screenshot_{date}') 'Enter did not complete the fragment.'
    [FixtureWindow]::SetText($pattern,'Photo_{')
    [FixtureWindow]::Message($pattern,0x00B1,99,99) | Out-Null
    Assert-Fixture ((In-Option $options 422 0 0 1) -eq 6) 'Brace suggestion did not offer all registered tokens.'
    In-Option $options 422 0x28 | Out-Null
    In-Option $options 422 0x09 | Out-Null
    Assert-Fixture ([FixtureWindow]::Text($pattern) -eq 'Photo_{time}') 'Arrow and Tab selected the wrong token.'
    [FixtureWindow]::SetText($pattern,'Photo_ms')
    [FixtureWindow]::Message($pattern,0x00B1,99,99) | Out-Null
    In-Option $options 422 0 0 1 | Out-Null
    In-Option $options 422 0x1B | Out-Null
    Assert-Fixture ([FixtureWindow]::Text($pattern) -eq 'Photo_ms') 'Escape committed a suggestion.'
    In-Option $options 422 0 0 1 | Out-Null
    $listHints=[FixtureWindow]::GetDlgItem($options,717)
    [FixtureWindow]::Message($listHints,0x0202,0,(8+8*65536)) | Out-Null
    Assert-Fixture ([FixtureWindow]::Text($pattern) -eq 'Photo_{ms}') 'Mouse could not confirm the first suggestion.'
    [FixtureWindow]::Message($options,0x0111,715) | Out-Null
    Assert-Fixture ([FixtureWindow]::Text($pattern) -eq '{default}') 'Default pattern reset failed.'
    [FixtureWindow]::SetText($folderField,$exportDir)
    [FixtureWindow]::SetText($pattern,'Синтетический экспорт')
    [FixtureWindow]::Message($options,0x0111,434) | Out-Null
    Assert-Fixture ((Get-Content -LiteralPath $ini -Raw) -match '(?m)^pattern=Синтетический экспорт\r?$') 'Plain pattern was not persisted.'
    $result.Naming = 'PASS'
    [FixtureWindow]::Message($options,0x0111,502) | Out-Null
    $shortcut = [FixtureWindow]::GetDlgItem($options,415)
    $before = [FixtureWindow]::Text($shortcut)
    [FixtureWindow]::Message($shortcut,0x0201) | Out-Null
    Assert-Fixture ((In-Option $options 415 0 0 2) -eq 1) 'Click did not begin shortcut capture.'
    Snapshot $options 'hotkeys-record-light-ru'
    In-Option $options 415 0x1B | Out-Null
    Assert-Fixture ([FixtureWindow]::Text($shortcut) -eq $before) 'Escape did not preserve the old shortcut.'
    In-Option $options 415 0x0D | Out-Null
    [FixtureWindow]::Message($shortcut,0x0008) | Out-Null
    Assert-Fixture ([FixtureWindow]::Text($shortcut) -eq $before) 'Focus loss changed the old shortcut.'
    In-Option $options 415 0x0D | Out-Null
    $processed=In-Option $options 415 0x7C 7
    $caption=[FixtureWindow]::Text($shortcut)
    Assert-Fixture ($processed -eq 1 -and $caption -eq 'Ctrl+Alt+Shift+F13') "Ctrl+Alt+Shift+F13 was not captured: $processed '$caption'."
    [FixtureWindow]::Message($options,0x0111,434) | Out-Null
    Assert-Fixture ((Get-Content -LiteralPath $ini -Raw) -match '(?m)^key0Vk=124\r?$') 'Edited shortcut not persisted.'
    [FixtureWindow]::Message($options,0x0111,680) | Out-Null
    [FixtureWindow]::Message($options,0x0111,692) | Out-Null
    [FixtureWindow]::Message($options,0x0111,434) | Out-Null
    $keyConfig=Get-Content -LiteralPath $ini -Raw
    Assert-Fixture ($keyConfig -match '(?m)^key0Vk=86\r?$' -and $keyConfig -match '(?m)^key2Vk=0\r?$') 'Reset and optional disable did not persist.'
    Assert-Fixture ([FixtureWindow]::Message($main,0x8073) -eq 15) 'Global shortcut registration, duplicate, Windows conflict, or rollback failed.'
    $result.Shortcuts = 'PASS'
    [FixtureWindow]::Message($options,0x0010) | Out-Null
    [FixtureWindow]::Message($list,0x0186,1) | Out-Null
    [FixtureWindow]::Message($main,0x0111,150) | Out-Null
    [FixtureWindow]::Message($main,0x8072,5) | Out-Null
    Wait-For { @(Get-ChildItem -LiteralPath $exportDir -Filter '*.txt' -Recurse -ErrorAction Ignore).Count -ge 2 } 'manual and automatic exports' | Out-Null
    $result.SavePaths = 'PASS'

    [FixtureWindow]::Message($main,0x8015,0,0x0205) | Out-Null
    $tray = Wait-For { [FixtureWindow]::Find('ClipboardSaver.TrayMenu',$p.Id) } 'tray menu'
    Snapshot $tray 'tray-light-ru'
    [FixtureWindow]::Message($tray,0x0100,0x24) | Out-Null
    1..2 | ForEach-Object { [FixtureWindow]::Message($tray,0x0100,0x28) | Out-Null }
    [FixtureWindow]::Message($tray,0x0100,0x0D) | Out-Null
    Wait-For { (Get-Content -LiteralPath $ini -Raw) -match '(?m)^automatic=1\r?$' } 'mode toggle from tray' | Out-Null
    [FixtureWindow]::Message($main,0x8015,0,0x0205) | Out-Null
    $tray = Wait-For { [FixtureWindow]::Find('ClipboardSaver.TrayMenu',$p.Id) } 'automatic tray menu'
    [FixtureWindow]::Message($tray,0x0100,0x1B) | Out-Null
    Wait-For { [FixtureWindow]::Find('ClipboardSaver.TrayMenu',$p.Id) -eq [IntPtr]::Zero } 'tray Escape' | Out-Null

    $compactTimes = foreach ($cycle in 1..7) {
        [FixtureWindow]::Message($main,0x0010) | Out-Null
        $watch = [Diagnostics.Stopwatch]::StartNew()
        [FixtureWindow]::Message($main,0x8005) | Out-Null
        Wait-For { [FixtureWindow]::Visible($main) } 'compact window' | Out-Null
        [Math]::Round($watch.Elapsed.TotalMilliseconds,2)
    }
    $result.CompactOpenMs = ($compactTimes | Sort-Object)[3]
    $iniBefore = (Get-FileHash -LiteralPath $ini).Hash
    $p.Refresh()
    $cpu = $p.TotalProcessorTime.TotalMilliseconds
    $wall = [Diagnostics.Stopwatch]::StartNew()
    [FixtureWindow]::Message($main,0x0231) | Out-Null
    $paint = 1..12 | ForEach-Object {
        $extent = if ($_ % 2) { 720 + 590*65536 } else { 610 + 494*65536 }
        $full = [FixtureWindow]::Message($main,0x8071,0,$extent)
        [FixtureWindow]::Snapshot($main,$null)
        $full
    }
    Assert-Fixture ($paint -notcontains 0) 'Compact resize did not invalidate the entire card surface.'
    Assert-Fixture ((Get-FileHash -LiteralPath $ini).Hash -eq $iniBefore) 'INI was written during a live resize.'
    [FixtureWindow]::Message($main,0x0232) | Out-Null
    $p.Refresh()
    $result.ResizeCpuMs = $p.TotalProcessorTime.TotalMilliseconds - $cpu
    $result.ResizeWallMs = [Math]::Round($wall.Elapsed.TotalMilliseconds,1)
    $stored = Get-Content -LiteralPath $ini -Raw
    Assert-Fixture ($stored -match '(?m)^compactWidth=(\d+)\r?$') 'Compact width was not saved.'
    $savedWidth = [int]$Matches[1]
    Assert-Fixture ($stored -match '(?m)^compactHeight=(\d+)\r?$') 'Compact height was not saved.'
    $savedHeight = [int]$Matches[1]
    [FixtureWindow]::Message($main,0x0010) | Out-Null
    [FixtureWindow]::Message($main,0x8005) | Out-Null
    $dpi = [FixtureWindow]::GetDpiForWindow($main)
    Assert-Fixture (([FixtureWindow]::Width($main) -eq [Math]::Round($savedWidth*$dpi/96)) -and
        ([FixtureWindow]::Height($main) -eq [Math]::Round($savedHeight*$dpi/96))) 'Compact size was not restored.'
    Assert-Fixture ([FixtureWindow]::CanResize($main)) 'Unlocked compact window lost its size border.'
    $result.CompactResize = 'PASS'
    Start-Sleep -Milliseconds 500
    Snapshot $main 'compact-light-ru'
    $bar=[FixtureWindow]::GetDlgItem($main,180)
    [FixtureWindow]::Message($bar,0x0100,0x24) | Out-Null
    [FixtureWindow]::Message($bar,0x0201,1,(7+10*65536)) | Out-Null
    [FixtureWindow]::Message($bar,0x0200,1,(7+([FixtureWindow]::Height($bar)/2)*65536)) | Out-Null
    [FixtureWindow]::Message($bar,0x0202) | Out-Null
    Assert-Fixture ([FixtureWindow]::Message($main,0x8069) -gt 500) 'The scrollbar thumb did not drag.'
    [FixtureWindow]::Message($bar,0x0100,0x24) | Out-Null
    Assert-Fixture ([FixtureWindow]::Message($main,0x8069) -eq 0) 'Scrollbar Home did not move to the first row.'
    $result.ScrollThumb = 'PASS'
    [FixtureWindow]::Message($main,0x0115,6,[FixtureWindow]::GetDlgItem($main,180).ToInt64()) | Out-Null
    Wheel $list -60
    Wait-For { -not [FixtureWindow]::Message($main,0x806A) } 'compact scroll timer' | Out-Null
    Assert-Fixture ([FixtureWindow]::Message($main,0x8069) -gt 0) 'Compact scroll stayed at zero.'
    $view = View-Row $main 0 $true
    Ready $main
    [FixtureWindow]::Message($main,0x0006,0,$view.ToInt64()) | Out-Null
    Assert-Fixture ([FixtureWindow]::Visible($main)) 'Preview hid the compact window.'
    Close-View $main $view
    Stop-Fixture $p $main

    $settingsText = Get-Content -LiteralPath $ini -Raw
    Assert-Fixture ($settingsText -match '(?m)^mainChoice=0\r?$' -and
        $settingsText -match '(?m)^compactChoice=0\r?$') 'Legacy select-only options were not preserved.'
    $settingsText -replace '(?m)^lockCompactSize=0', 'lockCompactSize=1' |
        Set-Content -Encoding Unicode -LiteralPath $ini
    $p = Start-Fixture 0 1 -KeepConfig
    $main = Main-Window $p
    [FixtureWindow]::Message($main,0x8005) | Out-Null
    $dpi = [FixtureWindow]::GetDpiForWindow($main)
    Assert-Fixture (([FixtureWindow]::Width($main) -eq [Math]::Round($savedWidth*$dpi/96)) -and
        ([FixtureWindow]::Height($main) -eq [Math]::Round($savedHeight*$dpi/96))) 'Compact size was lost after restart.'
    Assert-Fixture (-not [FixtureWindow]::CanResize($main)) 'Locked compact window can still be resized.'
    $result.CompactRestart = 'PASS'
    $result.CompactLock = 'PASS'
    Stop-Fixture $p $main

    $p = Start-Fixture 1 2 -DefaultClick
    $main = Main-Window $p
    Assert-Fixture ([FixtureWindow]::Post($main,0x8014,0,0)) "Fixture could not open."
    Start-Sleep -Milliseconds 500
    Snapshot $main 'history-dark-en'
    [FixtureWindow]::Message($main,0x0111,105) | Out-Null
    $options = Wait-For { [FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id) } 'settings window'
    [FixtureWindow]::Message($options,0x0111,507) | Out-Null
    Snapshot $options 'preview-settings-dark-en'
    [FixtureWindow]::Message($options,0x0115,3) | Out-Null
    [FixtureWindow]::Message($options,0x0115,3) | Out-Null
    Assert-Fixture ([FixtureWindow]::Message([FixtureWindow]::GetDlgItem($options,615),0x0147) -eq 1) 'Main default action changed.'
    Assert-Fixture ([FixtureWindow]::Message([FixtureWindow]::GetDlgItem($options,616),0x0147) -eq 2) 'Compact default action is not paste.'
    Snapshot $options 'selection-geometry-dark-en'
    [FixtureWindow]::Message($options,0x0111,508) | Out-Null
    $updateText = [FixtureWindow]::GetDlgItem($options,610)
    Assert-Fixture ([FixtureWindow]::Message($updateText,0x000E) -gt 10) 'Update status was not populated on first opening.'
    $cache = Get-Content -LiteralPath "$BuildDirectory/CMakeCache.txt" -Raw
    $configured = $cache -match '(?m)^CS_UPDATE_REPOSITORY:STRING=[^\r\n]+'
    Assert-Fixture ([FixtureWindow]::IsWindowEnabled([FixtureWindow]::GetDlgItem($options,611)) -eq $configured) 'Update control disagrees with the configured channel.'
    $result.UpdateControl = 'PASS'
    Snapshot $options 'updates-dark-en'
    [FixtureWindow]::Message($main,0x8067,(144+65536),(1024+850*65536)) | Out-Null
    [FixtureWindow]::Message($options,0x0111,502) | Out-Null
    Snapshot $options 'hotkeys-150-dark-en'
    [FixtureWindow]::Message($options,0x0010) | Out-Null
    [FixtureWindow]::Message($main,0x8005) | Out-Null
    Assert-Fixture ([FixtureWindow]::Disjoint($main,[int[]]@(101,102,103,104,105))) 'Compact toolbar controls overlap.'
    Snapshot $main 'compact-dark-en'
    $list=[FixtureWindow]::GetDlgItem($main,106)
    $dpi=[FixtureWindow]::GetDpiForWindow($main)
    $scale=$dpi/96
    $actionX=[FixtureWindow]::Width($list)-[int](20*$scale)
    $starY=[int](23*$scale)
    $menuY=[int](57*$scale)
    $favorites=[FixtureWindow]::Message($main,0x8072,4)
    $initialMenu=[FixtureWindow]::Message($main,0x8072,2)
    $initialCopies=[FixtureWindow]::Message($main,0x8072,1)
    foreach ($position in ($starY,$menuY)) {
        [FixtureWindow]::Message($main,0x806E,0x0201,($actionX+65536*$position)) | Out-Null
        [FixtureWindow]::Message($main,0x806E,0x0202,($actionX+65536*$position)) | Out-Null
    }
    Assert-Fixture ([FixtureWindow]::Message($main,0x8072,4) -eq ($favorites+1) -and
        [FixtureWindow]::Message($main,0x8072,2) -eq ($initialMenu+1) -and
        [FixtureWindow]::Message($main,0x8072,1) -eq $initialCopies -and
        [FixtureWindow]::Message($main,0x8072,3) -eq 0 -and
        [FixtureWindow]::Message($main,0x8072,0) -eq 0) 'Compact star or menu opened the paste path.'
    $regularHit=([int](60*$scale)+[int](34*$scale)*65536)
    [FixtureWindow]::Message($main,0x806E,0x0202,$regularHit) | Out-Null
    Assert-Fixture ([FixtureWindow]::Message($main,0x8072,3) -eq 1) 'Regular compact click did not enter the delayed selection path.'
    Wait-For { [FixtureWindow]::Message($main,0x8072,3) -eq 0 } 'safe delayed selection cancellation' | Out-Null
    Assert-Fixture ([FixtureWindow]::Message($main,0x8072,0) -eq 0) 'Background fixture attempted to paste after focus loss.'
    [FixtureWindow]::Message($main,0x0111,105) | Out-Null
    $options=Wait-For { [FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id) } 'compact settings window'
    $previews=[FixtureWindow]::GetDlgItem($options,600)
    [FixtureWindow]::Message($previews,0x00F1,0) | Out-Null
    [FixtureWindow]::Message($options,0x0111,435) | Out-Null
    [FixtureWindow]::Message($main,0x8005) | Out-Null
    [FixtureWindow]::Message($main,0x806E,0x0202,$regularHit) | Out-Null
    Wait-For { [FixtureWindow]::Message($main,0x8072,0) -eq 1 } 'compact selection routed to paste with previews off' | Out-Null
    $result.CompactActions = 'PASS'
    [FixtureWindow]::Message($main,0x8014) | Out-Null
    [FixtureWindow]::Message($main,0x8067,144,(960 + 760*65536)) | Out-Null
    Snapshot $main 'history-150-dark-en'
    [FixtureWindow]::Message($main,0x8015,0,0x0205) | Out-Null
    $tray = Wait-For { [FixtureWindow]::Find('ClipboardSaver.TrayMenu',$p.Id) } 'dark tray menu'
    Snapshot $tray 'tray-dark-en'
    Stop-Fixture $p $main
    $p = Start-Fixture 0 0
    $main = Main-Window $p
    [FixtureWindow]::Message($main,0x8014) | Out-Null
    $list=[FixtureWindow]::GetDlgItem($main,106)
    Wait-For { [FixtureWindow]::Message($list,0x018B) -ge 30 } 'system-theme history' | Out-Null
    Snapshot $main 'history-system-ru'
    $result.SystemTheme = 'PASS'
    $result.Status = 'PASS'
    $result | ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 -LiteralPath $Report
    $result | ConvertTo-Json -Depth 5
} finally {
    if ($p -and !$p.HasExited) {
        $target = [FixtureWindow]::Find('ClipboardSaver.UiFixture',$p.Id)
        Stop-Fixture $p $target
    }
}
