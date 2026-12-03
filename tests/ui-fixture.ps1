[CmdletBinding()]
param(
    [string]$BuildDirectory = 'build/release',
    [string]$ScreenshotDirectory = 'build/ui-screenshots',
    [string]$Report = 'build/ui-fixture.json',
    [switch]$MeasureOnly,
    [switch]$CompactProfile,
    [switch]$DwmProfile,
    [switch]$WizardProfile,
    [switch]$UpdateProfile,
    [switch]$HistoryProfile,
    [switch]$RenderProfile,
    [switch]$RenderBaseline,
    [switch]$MaintenanceProfile,
    [string]$RestartFrom,
    [string]$Iscc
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
    public static void MoveOffscreen(IntPtr window,int step) {
        Rect r;
        if (!GetWindowRect(window,out r) || r.Left>-10000 || r.Top>-10000 ||
            !SetWindowPos(window,IntPtr.Zero,-30000+(step%7)*9,-30000+(step%5)*6,0,0,0x15))
            throw new InvalidOperationException("Off-screen move failed");
    }
    public static bool FirstThumbnail(IntPtr window,IntPtr list) {
        Rect r,viewport;
        if (!GetWindowRect(window,out r) || r.Left>-10000 || r.Top>-10000 ||
            !GetWindowRect(list,out viewport))
            throw new InvalidOperationException("Thumbnail profile must run off-screen");
        using (var bitmap=new Bitmap(r.Right-r.Left,r.Bottom-r.Top))
        using (var canvas=Graphics.FromImage(bitmap)) {
            var dc=canvas.GetHdc();
            try { if (!PrintWindow(window,dc,0)) return false; }
            finally { canvas.ReleaseHdc(dc); }
            var dpi=GetDpiForWindow(list);
            int x=viewport.Left-r.Left+(int)(48*dpi/96), y=viewport.Top-r.Top+(int)(42*dpi/96);
            var c=bitmap.GetPixel(x,y);
            return c.R<110 && c.B>155 && c.B>c.G+22;
        }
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
    [StructLayout(LayoutKind.Sequential)] struct Point { public int X,Y; }
    [DllImport("user32")] static extern bool SystemParametersInfoW(uint action,uint size,out Rect bounds,uint flags);
    [DllImport("user32")] static extern bool ClientToScreen(IntPtr window,ref Point point);
    [DllImport("user32")] static extern IntPtr WindowFromPoint(Point point);
    [DllImport("user32")] static extern bool IsChild(IntPtr parent,IntPtr window);
    [DllImport("user32")] static extern IntPtr GetDC(IntPtr window);
    [DllImport("user32")] static extern int ReleaseDC(IntPtr window,IntPtr dc);
    [DllImport("gdi32")] static extern uint GetPixel(IntPtr dc,int x,int y);
    [DllImport("dwmapi")] public static extern int DwmFlush();
    public static int[] DwmPosition(int w,int h,int step) {
        Rect r;
        if (!SystemParametersInfoW(48,0,out r,0)) throw new InvalidOperationException("Work area unavailable");
        return new[] {Math.Max(r.Left,r.Right-w-56+(step%5)*9),Math.Max(r.Top,r.Bottom-h-57+(step%7)*7)};
    }
    public static void DwmMove(IntPtr window,int width,int height,int step) {
        var p=DwmPosition(width,height,step);
        if (!SetWindowPos(window,new IntPtr(-1),p[0],p[1],width,height,0x210))
            throw new InvalidOperationException("Could not move the DWM test window");
    }
    public static int[] DwmButtons(IntPtr window,params int[] ids) {
        var dc=GetDC(IntPtr.Zero);
        int seen=0,white=0;
        try {
            foreach (var id in ids) {
                var child=GetDlgItem(window,id);
                if (child==IntPtr.Zero || !IsWindowVisible(child)) continue;
                int height=Height(child);
                int bright=0,inside=0;
                foreach (var x in new[]{7,10,13}) foreach (var y in new[]{height-6,height-8}) {
                    var point=new Point {X=x,Y=y};
                    if (!ClientToScreen(child,ref point)) continue;
                    var hit=WindowFromPoint(point);
                    if (hit!=window && !IsChild(window,hit)) continue;
                    var color=GetPixel(dc,point.X,point.Y);
                    if (color==0xffffffff) continue;
                    ++inside;
                    int red=(int)(color&255),green=(int)((color>>8)&255),blue=(int)((color>>16)&255);
                    if (red>=224 && green>=224 && blue>=224 &&
                        Math.Abs(red-green)<=8 && Math.Abs(red-blue)<=8) ++bright;
                }
                if (inside==6) { ++seen; if (bright>=4) ++white; }
            }
        } finally { ReleaseDC(IntPtr.Zero,dc); }
        return new[]{seen,white};
    }
    [DllImport("user32")] static extern IntPtr GetWindow(IntPtr window,uint command);
    [DllImport("user32")] static extern int GetDlgCtrlID(IntPtr window);
    [DllImport("user32")] static extern bool RedrawWindow(IntPtr window,IntPtr rect,IntPtr region,uint flags);
    public static void Flush(IntPtr window) { RedrawWindow(window,IntPtr.Zero,IntPtr.Zero,0x180); }
    public static string Position(IntPtr window) {
        if (!GetWindowRect(window,out Rect r)) return "";
        return r.Left + "," + r.Top + "," + r.Right + "," + r.Bottom;
    }
    public static string[] Overlaps(IntPtr window) {
        var children=new System.Collections.Generic.List<IntPtr>();
        var collisions=new System.Collections.Generic.List<string>();
        for (var child=GetWindow(window,5); child!=IntPtr.Zero; child=GetWindow(child,2)) {
            if (!IsWindowVisible(child) || !GetWindowRect(child,out Rect r) || r.Right<=r.Left || r.Bottom<=r.Top)
                continue;
            foreach (var peer in children) {
                if (GetWindowRect(peer,out Rect p) &&
                    p.Left<r.Right && p.Right>r.Left && p.Top<r.Bottom && p.Bottom>r.Top)
                    collisions.Add(GetDlgCtrlID(peer)+"/"+GetDlgCtrlID(child)+" "+Position(peer)+" "+Position(child));
            }
            children.Add(child);
        }
        return collisions.ToArray();
    }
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
function Read-FixtureConfig {
    $stream = [IO.File]::Open($ini,[IO.FileMode]::Open,[IO.FileAccess]::Read,
        ([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
    $reader = [IO.StreamReader]::new($stream)
    try { $reader.ReadToEnd() }
    finally { $reader.Dispose() }
}
function Sample($Process) {
    $Process.Refresh()
    @{
        WorkingMiB = [Math]::Round($Process.WorkingSet64 / 1MB, 2)
        PrivateMiB = [Math]::Round($Process.PrivateMemorySize64 / 1MB, 2)
        Gdi = [FixtureWindow]::Gdi($Process.Handle)
        Handles = $Process.HandleCount
        Threads = $Process.Threads.Count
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
function Start-Fixture([int]$Language,[int]$Theme,[switch]$KeepConfig,[switch]$DefaultClick,[switch]$Startup) {
    if (!$KeepConfig) { @('[ClipboardSaver]', 'startTray=1', "clickCopy=$([int]$DefaultClick.IsPresent)", 'text=0', 'images=0', 'previewFade=0',
        'previewDelay=200', 'previewClose=130', 'previewSize=550', 'dismissOnBlur=1', 'logLevel=3',
        "logFolder=$logDir", "folder=$exportDir", "uiLanguage=$Language", "theme=$Theme") | Set-Content -Encoding Unicode -LiteralPath $ini }
    if ($DwmProfile) {
        $anchor=[FixtureWindow]::DwmPosition(520,462,0)
        @('compactPlacement=3','compactPosition=1',"compactX=$($anchor[0])","compactY=$($anchor[1])") |
            Add-Content -Encoding Unicode -LiteralPath $ini
        Start-Process -FilePath $exe -WorkingDirectory $trial -WindowStyle Hidden -PassThru -Environment @{CS_FIXTURE_DWM='1'}
    } elseif ($Startup) { Start-Process -FilePath $exe -WorkingDirectory $trial -ArgumentList '--startup' -WindowStyle Hidden -PassThru }
    else { Start-Process -FilePath $exe -WorkingDirectory $trial -WindowStyle Hidden -PassThru }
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
    $Process.Refresh()
    $moveCpu=$Process.TotalProcessorTime.TotalMilliseconds
    $move= [Diagnostics.Stopwatch]::StartNew()
    foreach ($i in 1..48) { [FixtureWindow]::MoveOffscreen($Options,$i) }
    $Process.Refresh()
    $moveCpu=$Process.TotalProcessorTime.TotalMilliseconds-$moveCpu
    $moveMs=$move.Elapsed.TotalMilliseconds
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
        MoveOnlyCpuMs = $moveCpu
        MoveOnlyWallMs = [Math]::Round($moveMs,2)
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
function Select-Option([IntPtr]$Window,[int]$Control,[int]$Index) {
    [FixtureWindow]::Message([FixtureWindow]::GetDlgItem($Window,$Control),0x014E,$Index) | Out-Null
    [FixtureWindow]::Message($Window,0x0111,(65536+$Control)) | Out-Null
}
function Click-Choice([IntPtr]$Window,[int]$Id) {
    [FixtureWindow]::Message([FixtureWindow]::GetDlgItem($Window,$Id),0xF5) | Out-Null
}
$result = [ordered]@{}
$p = $null
$main = [IntPtr]::Zero
try {
    if ($RenderProfile) {
        . (Join-Path $PSScriptRoot 'render-fixture.ps1')
        $result | ConvertTo-Json -Depth 8 | Tee-Object -FilePath $Report
        return
    }
    if ($HistoryProfile) {
        foreach ($lang in 0,1) {
            $tag = if ($lang) { 'en-light' } else { 'ru-dark' }
            $theme = if ($lang) { 1 } else { 2 }
            $on = if ($lang) { 'Clipboard history enabled' } else { 'История буфера включена' }
            $off = if ($lang) { 'Clipboard history disabled' } else { 'История буфера отключена' }
            $unknown = if ($lang) { 'Clipboard history status unknown' } else { 'Состояние истории неизвестно' }
            $enable = if ($lang) { 'Enable' } else { 'Включить' }
            @('[ClipboardSaver]','schema=4','setupComplete=0',"uiLanguage=$lang","theme=$theme","logFolder=$logDir","folder=$exportDir") |
                Set-Content -Encoding Unicode -LiteralPath $ini
            $p = Start-Process -FilePath $exe -WorkingDirectory $trial -WindowStyle Hidden -PassThru -Environment @{CS_FIXTURE_HISTORY='0'}
            $main = Main-Window $p
            $wizard = Wait-For {
                $child = [FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id)
                if ([FixtureWindow]::GetDlgItem($child,109) -ne [IntPtr]::Zero) { $child }
            } 'history in wizard'
            $wizardStatus = [FixtureWindow]::GetDlgItem($wizard,109)
            $wizardEnable = [FixtureWindow]::GetDlgItem($wizard,108)
            Assert-Fixture ([FixtureWindow]::Text($wizardStatus) -eq $off -and
                [FixtureWindow]::Text($wizardEnable) -eq $enable -and
                [FixtureWindow]::Visible($wizardEnable)) 'The wizard did not reflect disabled history at startup.'
            $folderField = [FixtureWindow]::GetDlgItem($wizard,419)
            $testFolder = [FixtureWindow]::Text($folderField)
            [FixtureWindow]::SetText($folderField,'C:\ClipboardSaver\Exports')
            Snapshot $wizard "history-wizard-$tag"
            [FixtureWindow]::SetText($folderField,$testFolder)
            Click-Choice $wizard 108
            [FixtureWindow]::Message($main,0x807D,1) | Out-Null
            Wait-For { [FixtureWindow]::Text($wizardStatus) -eq $on -and
                ![FixtureWindow]::Visible($wizardEnable) } 'wizard history restored' | Out-Null
            Click-Choice $wizard 744
            Wait-For { [FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id) -eq [IntPtr]::Zero } 'wizard closed' | Out-Null
            [FixtureWindow]::Message($main,0x8014) | Out-Null
            $label = [FixtureWindow]::GetDlgItem($main,109)
            $action = [FixtureWindow]::GetDlgItem($main,108)
            $list = [FixtureWindow]::GetDlgItem($main,106)
            Wait-For { [FixtureWindow]::Text($label) -eq $on -and [FixtureWindow]::Message($list,0x18B) -gt 1 } 'history loaded' | Out-Null
            Snapshot $main "history-main-enabled-$tag"
            [FixtureWindow]::Message($main,0x807D,2) | Out-Null
            Assert-Fixture ([FixtureWindow]::Text($label) -eq $off -and [FixtureWindow]::Visible($action) -and
                [FixtureWindow]::Message($list,0x18B) -eq 1) 'Disabled history did not switch to one current item.'
            Snapshot $main "history-main-disabled-$tag"
            $view = View-Row $main 0
            Ready $main
            Close-View $main $view
            Click-Choice $main 108
            [FixtureWindow]::Message($main,0x8005) | Out-Null
            Assert-Fixture ([FixtureWindow]::Text($label) -eq $off -and [FixtureWindow]::Visible($action)) 'Compact indicator did not show disabled history.'
            Snapshot $main "history-compact-disabled-$tag"
            [FixtureWindow]::Message($main,0x807D,0) | Out-Null
            Assert-Fixture ([FixtureWindow]::Text($label) -eq $unknown -and ![FixtureWindow]::Visible($action)) 'API failure looked like disabled history.'
            Snapshot $main "history-compact-unknown-$tag"
            [FixtureWindow]::Message($main,0x807D,1) | Out-Null
            Wait-For { [FixtureWindow]::Text($label) -eq $on -and ![FixtureWindow]::Visible($action) -and
                [FixtureWindow]::Message($list,0x18B) -gt 1 } 'compact history restored' | Out-Null
            Snapshot $main "history-compact-enabled-$tag"
            $search = [FixtureWindow]::GetDlgItem($main,103)
            [FixtureWindow]::SetText($search,'Review notes / next steps')
            Wait-For { [FixtureWindow]::Message($list,0x18B) -eq 1 } 'search in restored history' | Out-Null
            [FixtureWindow]::SetText($search,'')
            Wait-For { [FixtureWindow]::Message($list,0x18B) -gt 1 } 'restored history after clearing search' | Out-Null
            Stop-Fixture $p $main
        }
        $journal = Get-Content -LiteralPath (Join-Path $logDir 'ClipboardSaver.log') -Raw
        Assert-Fixture ([regex]::Matches($journal,'Fixture requested ms-settings:clipboard').Count -eq 4 -and
            [regex]::Matches($journal,'Could not determine Windows clipboard history state').Count -eq 2 -and
            [regex]::Matches($journal,'Windows clipboard history disabled').Count -eq 4) 'Unexpected URI dispatch or duplicate history-state journal entries.'
        $result.DisabledStartupAndWizard = 'PASS'
        $result.MainAndCompactTransitionsAndSearch = 'PASS'
        $result.CurrentItemFallbackAndPreview = 'PASS'
        $result.LocalizedLightAndDark = 'PASS'
        $result.SettingsUriAndDeduplicatedLogs = 'PASS'
        $result.Status = 'PASS'
        $result | ConvertTo-Json | Tee-Object -FilePath $Report
        return
    }
    if ($MaintenanceProfile) {
        if (!$Iscc) { throw 'Provide -Iscc to test maintenance and uninstallation.' }
        . (Join-Path $PSScriptRoot 'maintenance-fixture.ps1')
        $result | ConvertTo-Json -Depth 5 | Tee-Object -FilePath $Report
        return
    }
    if ($RestartFrom) {
        if (!$Iscc) { throw 'Provide -Iscc to test an installer-driven restart.' }
        . (Join-Path $PSScriptRoot 'update-restart-fixture.ps1')
        $result | ConvertTo-Json -Depth 5 | Tee-Object -FilePath $Report
        return
    }
    if ($UpdateProfile) {
        $p = Start-Fixture 1 2
        $main = Main-Window $p
        [FixtureWindow]::Message($main,0x0111,105) | Out-Null
        $options = Wait-For { $child = [FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id); if ([FixtureWindow]::GetDlgItem($child,611) -ne [IntPtr]::Zero) { $child } } 'update controls'
        [FixtureWindow]::Message($options,0x0111,508) | Out-Null
        $check = [FixtureWindow]::GetDlgItem($options,611)
        $status = [FixtureWindow]::GetDlgItem($options,610)
        Assert-Fixture ([FixtureWindow]::IsWindowEnabled($check)) 'The release update channel is disabled.'
        $result.BeforeCheck = Sample $p
        $cpu = $p.TotalProcessorTime.TotalMilliseconds
        $clock = [Diagnostics.Stopwatch]::StartNew()
        [FixtureWindow]::Message($options,0x0111,611) | Out-Null
        $result.DuringCheck = Sample $p
        Wait-For { [FixtureWindow]::IsWindowEnabled($check) } 'update check completion' 20000 | Out-Null
        $result.CheckWallMs = [Math]::Round($clock.Elapsed.TotalMilliseconds,1)
        $p.Refresh()
        $result.CheckCpuMs = $p.TotalProcessorTime.TotalMilliseconds-$cpu
        $result.AfterCheck = Sample $p
        Assert-Fixture ([FixtureWindow]::Text($status) -match '(?m)^Latest version  v?\d+\.\d+\.\d+') 'Official release metadata was not displayed.'
        $result.Status = 'PASS'
        $result | ConvertTo-Json -Depth 5 | Tee-Object -FilePath $Report
        return
    }
    if ($WizardProfile) {
        @('[ClipboardSaver]','uiLanguage=1',"logFolder=$logDir") | Set-Content -Encoding Unicode -LiteralPath $ini
        $p = Start-Fixture 1 0 -KeepConfig -Startup
        $main = Main-Window $p
        Assert-Fixture ([FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id) -eq [IntPtr]::Zero) 'Sign-in startup opened the wizard.'
        [FixtureWindow]::Message($main,0x8014) | Out-Null
        Wait-For { [FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id) } 'deferred wizard' | Out-Null
        Stop-Fixture $p $main
        $result.DeferredAtSignIn = 'PASS'
        foreach ($language in 0,1) {
            @('[ClipboardSaver]',"uiLanguage=$language","logFolder=$logDir") | Set-Content -Encoding Unicode -LiteralPath $ini
            $p = Start-Fixture $language 0 -KeepConfig
            $main = Main-Window $p
            $wizard = Wait-For { $child = [FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id); if ([FixtureWindow]::GetDlgItem($child,744) -ne [IntPtr]::Zero) { $child } } 'first-run wizard controls'
            $tag = if ($language) { 'en' } else { 'ru' }
            $field = [FixtureWindow]::GetDlgItem($wizard,419)
            $notice = [FixtureWindow]::GetDlgItem($wizard,404)
            $images = [FixtureWindow]::GetDlgItem($wizard,410)
            $text = [FixtureWindow]::GetDlgItem($wizard,411)
            $manual = [FixtureWindow]::GetDlgItem($wizard,757)
            $automatic = [FixtureWindow]::GetDlgItem($wizard,758)
            $capture = [FixtureWindow]::GetDlgItem($wizard,415)
            Assert-Fixture ([FixtureWindow]::Message($notice,0xF0) -eq 0) 'Fresh notifications are enabled.'
            [FixtureWindow]::SetText($field,'C:\Examples\Clipboard Saver')
            Click-Choice $wizard 750
            Assert-Fixture (([FixtureWindow]::Message($manual,0xF0) -eq 1) -and
                ![FixtureWindow]::IsWindowEnabled($images)) 'Regular preset did not switch to manual.'
            Assert-Fixture ([FixtureWindow]::Disjoint($wizard,[int[]]@(750,751,752))) 'Preset cards overlap.'
            Select-Option $wizard 408 2
            Snapshot $wizard "setup-dark-$tag"
            Click-Choice $wizard 751
            Assert-Fixture (([FixtureWindow]::Message($automatic,0xF0) -eq 1) -and
                ([FixtureWindow]::Message($images,0xF0) -eq 1) -and ([FixtureWindow]::Message($text,0xF0) -eq 0)) 'Screenshot preset is not image-only.'
            Assert-Fixture ([FixtureWindow]::Text($field) -eq 'C:\Examples\Clipboard Saver') 'Preset replaced the folder.'
            Click-Choice $wizard 754
            Assert-Fixture ([FixtureWindow]::Text([FixtureWindow]::GetDlgItem($wizard,743)) -eq 'Win+V') 'The guide did not follow the hotkey.'
            Click-Choice $wizard 755
            Assert-Fixture ([FixtureWindow]::Text([FixtureWindow]::GetDlgItem($wizard,743)) -eq 'Win+Shift+V') 'The additional Win shortcut did not update the guide.'
            Click-Choice $wizard 756
            Assert-Fixture ([FixtureWindow]::IsWindowEnabled($capture)) 'Custom shortcut editor did not enable.'
            Click-Choice $wizard 759
            In-Option $wizard 415 0x7C 7 | Out-Null
            Assert-Fixture ([FixtureWindow]::Text([FixtureWindow]::GetDlgItem($wizard,743)) -eq 'Ctrl+Alt+Shift+F13') 'Recording did not update the guide.'
            Click-Choice $wizard 753
            Assert-Fixture (![FixtureWindow]::IsWindowEnabled($capture)) 'Standard shortcut did not disable recording.'
            Select-Option $wizard 408 1
            Snapshot $wizard "setup-light-$tag"
            Click-Choice $wizard 411
            Assert-Fixture ([FixtureWindow]::Message([FixtureWindow]::GetDlgItem($wizard,752),0xF0) -eq 1) 'Manual format change did not activate the custom preset.'
            $setupWidth=[FixtureWindow]::Width($wizard)
            $setupHeight=[FixtureWindow]::Height($wizard)
            [FixtureWindow]::Resize($wizard,904,600)
            Assert-Fixture ([FixtureWindow]::Visible([FixtureWindow]::GetDlgItem($wizard,670))) 'Short setup window has no scrollbar.'
            [FixtureWindow]::Message($wizard,0x0115,7) | Out-Null
            Assert-Fixture ([FixtureWindow]::Visible($field)) 'Scroll did not expose the save folder.'
            Assert-Fixture ([FixtureWindow]::Visible([FixtureWindow]::GetDlgItem($wizard,435))) 'Finish button scrolled out of view.'
            [FixtureWindow]::Resize($wizard,$setupWidth,$setupHeight)
            [FixtureWindow]::Message($wizard,0x0115,6) | Out-Null
            $result.CompactSetupLayout='PASS'
            if ($language) {
                [FixtureWindow]::SetText($field,$exportDir)
                [FixtureWindow]::Message($wizard,0x0111,435) | Out-Null
            } else { [FixtureWindow]::Message($wizard,0x0111,744) | Out-Null }
            Wait-For { [FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id) -eq [IntPtr]::Zero } 'wizard close' | Out-Null
            $saved = Get-Content -LiteralPath $ini -Raw
            Assert-Fixture ($saved -match '(?m)^setupComplete=1\r?$' -and $saved -match '(?m)^notice=0\r?$') 'Wizard marker or notification preference was not stored.'
            $expected = if ($language) { 1 } else { 0 }
            Assert-Fixture ($saved -match "(?m)^automatic=$expected\r?$") 'Finish or Skip saved the wrong mode.'
            Start-Sleep -Milliseconds 250
            $result["AfterWizard-$tag"] = Sample $p
            Stop-Fixture $p $main
            $p = Start-Fixture $language 0 -KeepConfig
            $main = Main-Window $p
            Assert-Fixture ([FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id) -eq [IntPtr]::Zero) 'Wizard reopened on restart.'
            [FixtureWindow]::Message($main,0x0111,105) | Out-Null
            $options = Wait-For { [FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id) } 'About page'
            [FixtureWindow]::Message($options,0x0111,506) | Out-Null
            $before = (Get-FileHash -LiteralPath $ini).Hash
            [FixtureWindow]::Message($options,0x0111,740) | Out-Null
            $wizard = Wait-For { $child = [FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id); if ([FixtureWindow]::GetDlgItem($child,750) -ne [IntPtr]::Zero) { $child } } 'reopened wizard'
            [FixtureWindow]::Message($wizard,0x0111,744) | Out-Null
            Assert-Fixture ((Get-FileHash -LiteralPath $ini).Hash -eq $before) 'Repeating and skipping the wizard changed preferences.'
            Stop-Fixture $p $main
        }
        $result.Status = 'PASS'
        $result | ConvertTo-Json -Depth 5 | Tee-Object -FilePath $Report
        return
    }
    if ($DwmProfile) {
        $p=Start-Fixture 1 2
        $main=Main-Window $p
        Assert-Fixture (-not [FixtureWindow]::Visible($main)) 'DWM fixture started visibly.'
        $result.Dwm=[ordered]@{}
        $seen=0
        $white=0
        foreach ($name in 'Main','Settings','Compact') {
            $target=$main
            $ids=[int[]]@(101,102,104,105)
            if ($name -eq 'Main') {
                [FixtureWindow]::DwmMove($main,710,580,0)
                [FixtureWindow]::Message($main,0x8014) | Out-Null
            } elseif ($name -eq 'Settings') {
                [FixtureWindow]::Message($main,0x0111,105) | Out-Null
                $target=Wait-For { [FixtureWindow]::Find('ClipboardSaver.Settings',$p.Id) } 'DWM settings window'
                $ids=[int[]]@(500,501,503,435)
            } else {
                [FixtureWindow]::Message($main,0x0010) | Out-Null
            }
            $seen=0
            $white=0
            $iterations=if ($name -eq 'Compact') { 40 } else { 24 }
            $clock=[Diagnostics.Stopwatch]::StartNew()
            $p.Refresh()
            $cpu=$p.TotalProcessorTime.TotalMilliseconds
            foreach ($i in 1..$iterations) {
                if ($name -eq 'Compact') {
                    [FixtureWindow]::Message($main,0x8005) | Out-Null
                } elseif ($i -le 12) {
                    $width=if ($name -eq 'Main') {710} else {746}
                    [FixtureWindow]::DwmMove($target,$width,580,$i)
                } else {
                    [FixtureWindow]::DwmMove($target,(710+($i%6)*13),(535+($i%4)*24),$i)
                }
                foreach ($sample in 1..2) {
                    $pixels=[FixtureWindow]::DwmButtons($target,$ids)
                    $seen+=$pixels[0]
                    $white+=$pixels[1]
                    if ($sample -eq 1) { Assert-Fixture ([FixtureWindow]::DwmFlush() -ge 0) 'DWM did not present.' }
                }
                Assert-Fixture ([FixtureWindow]::GetForegroundWindow() -ne $target) "DWM fixture took focus in $name."
                if ($name -eq 'Compact') { [FixtureWindow]::Message($main,0x0010) | Out-Null }
            }
            $p.Refresh()
            Assert-Fixture ($seen -ge $iterations*3) "Only $seen unobscured DWM button samples in $name."
            Assert-Fixture ($white -eq 0) "Detected $white white button samples in $name."
            $result.Dwm[$name]=@{Iterations=$iterations; ButtonsSampled=$seen; White=$white;
                CpuMs=$p.TotalProcessorTime.TotalMilliseconds-$cpu; ElapsedMs=[Math]::Round($clock.Elapsed.TotalMilliseconds,2)}
            if ($name -eq 'Settings') { [FixtureWindow]::Message($target,0x0010) | Out-Null }
        }
        $result.Status='PASS'
        $result | ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 -LiteralPath $Report
        $result | ConvertTo-Json -Depth 5
        return
    }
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
    if ($CompactProfile) {
        $list=[FixtureWindow]::GetDlgItem($main,106)
        $result.CompactCycles=@(1..40 | ForEach-Object {
            $timer=[Diagnostics.Stopwatch]::StartNew()
            [FixtureWindow]::Message($main,0x8005) | Out-Null
            $returned=$timer.Elapsed.TotalMilliseconds
            Assert-Fixture ([FixtureWindow]::Visible($main)) 'Compact window did not become visible.'
            $ready=if ([FixtureWindow]::Message($list,0x018B) -ge 1) { $timer.Elapsed.TotalMilliseconds }
            [FixtureWindow]::Snapshot($main,$null)
            $frame=$timer.Elapsed.TotalMilliseconds
            while ([FixtureWindow]::Message($list,0x018B) -lt 1 -and $timer.ElapsedMilliseconds -lt 5000) {
                Start-Sleep -Milliseconds 1
            }
            Assert-Fixture ([FixtureWindow]::Message($list,0x018B) -ge 1) 'Compact history did not populate.'
            if ($null -eq $ready) { $ready=$timer.Elapsed.TotalMilliseconds }
            $thumb=$null
            while ($timer.ElapsedMilliseconds -lt 1200) {
                if ([FixtureWindow]::FirstThumbnail($main,$list)) { $thumb=$timer.Elapsed.TotalMilliseconds; break }
                Start-Sleep -Milliseconds 5
            }
            Assert-Fixture ($null -ne $thumb) 'First synthetic thumbnail did not render.'
            [FixtureWindow]::Message($main,0x0010) | Out-Null
            $phases=@(0..4 | ForEach-Object { [FixtureWindow]::Message($main,0x8076,$_) })
            [ordered]@{OpenMs=$returned; PrintableFrameMs=$frame; FirstSelectionObservedMs=$ready;
                FirstThumbnailMs=$thumb; PrepareStylePlacementLayoutPaintUs=$phases}
        })
        $result.After40Cycles=Sample $p
        $result.Threads=$p.Threads.Count
        $result.Status='PASS'
        $result | ConvertTo-Json -Depth 5 | Set-Content -Encoding utf8 -LiteralPath $Report
        return
    }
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
    $zoomReset=[FixtureWindow]::GetDlgItem($view,1)
    if (!$MeasureOnly) {
        Assert-Fixture ([FixtureWindow]::Text($zoomReset) -eq 'Сбросить масштаб') 'Russian zoom reset label is wrong.'
        [FixtureWindow]::Resize($view,288,400)
        Assert-Fixture ([FixtureWindow]::Disjoint($view,[int[]]@(1,2,3,4,5))) 'Narrow image viewer buttons overlap.'
    }
    [FixtureWindow]::Message($main,0x806E,0x02A3) | Out-Null
    [FixtureWindow]::Message($main,0x806F,0x0200,(30 + 80*65536)) | Out-Null
    Start-Sleep -Milliseconds 180
    Assert-Fixture ([FixtureWindow]::Message($main,0x806B) -eq $view.ToInt64()) 'Moving into the viewer closed it.'
    [FixtureWindow]::Message($main,0x806F,0x02A3) | Out-Null
    Wait-For { -not [FixtureWindow]::Message($main,0x806B) } 'hover close delay' | Out-Null

    if (!$MeasureOnly) {
    foreach ($coord in @((145+32*65536),(150+145*65536),(151+188*65536),(412+28*65536),(440+28*65536))) {
        [FixtureWindow]::Message($main,0x806E,0x0200,$coord) | Out-Null
        Assert-Fixture ([FixtureWindow]::Message($main,0x806D) -lt 1000) 'A title, metadata or action armed hover.'
    }
    [FixtureWindow]::Message($main,0x806E,0x0200,(35+145*65536)) | Out-Null
    Assert-Fixture ([FixtureWindow]::Message($main,0x806D) -ge 1000) 'Text icon did not arm hover.'
    [FixtureWindow]::Message($main,0x806E,0x0200,(155+145*65536)) | Out-Null
    Start-Sleep -Milliseconds 220
    Assert-Fixture ([FixtureWindow]::Message($main,0x806B) -eq 0) 'Moving from the icon to text did not cancel hover.'
    $result.HoverThumbnailOnly='PASS'
    }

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
    if ($MeasureOnly) {
        $p.Refresh()
        $cpu=$p.TotalProcessorTime.TotalMilliseconds
        $wall.Restart()
        1..40 | ForEach-Object { Wheel $list $(if ($_ % 8 -lt 4) {-45} else {45}); Start-Sleep -Milliseconds 15 }
        Wait-For { -not [FixtureWindow]::Message($main,0x806A) } 'unforced scrolling to stop' | Out-Null
        $p.Refresh()
        $result.ScrollAnimatedCpuMs=$p.TotalProcessorTime.TotalMilliseconds-$cpu
        $result.ScrollAnimatedWallMs=[Math]::Round($wall.Elapsed.TotalMilliseconds,1)
    }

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
    Wait-For { (Read-FixtureConfig) -match '(?m)^automatic=1\r?$' } 'mode toggle from tray' | Out-Null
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
    $settled=[FixtureWindow]::GetClipboardSequenceNumber()
    $first=[FixtureWindow]::Message($main,0x8072,0)
    foreach ($row in (@(1)*10+@(0)*6+@(1,2,1,0,1,0))) {
        [FixtureWindow]::Message($list,0x0186,$row) | Out-Null
        [FixtureWindow]::Message($main,0x0111,159) | Out-Null
        ++$first
        Assert-Fixture ([FixtureWindow]::Message($main,0x8072,0) -eq $first) 'Intended repeat selection did not reach the paste path once.'
    }
    $result.RepeatSameSequence='PASS'
    $result.PasteFixtureClipboardSequenceStable=($settled -eq [FixtureWindow]::GetClipboardSequenceNumber())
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
