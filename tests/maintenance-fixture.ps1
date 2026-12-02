# Sourced by ui-fixture.ps1. Registry changes and window messages stay in the QA installation.
function Open-Maintenance($Process) {
    $mainWindow = Main-Window $Process
    [FixtureWindow]::Message($mainWindow,0x0111,105) | Out-Null
    $options = Wait-For {
        $child = [FixtureWindow]::Find('ClipboardSaver.Settings',$Process.Id)
        if ([FixtureWindow]::GetDlgItem($child,770) -ne [IntPtr]::Zero) { $child }
    } 'maintenance tab'
    [FixtureWindow]::Message($options,0x0111,509) | Out-Null
    $options
}
function Maintain($Options,[int]$Id,[bool]$Consent) {
    [FixtureWindow]::Message($Options,0x8078,[int]$Consent) | Out-Null
    [FixtureWindow]::Message($Options,0x0111,$Id) | Out-Null
}
function MaintainText($Options,[int]$Id) {
    [FixtureWindow]::Text([FixtureWindow]::GetDlgItem($Options,$Id))
}

$clipboardSequence = [FixtureWindow]::GetClipboardSequenceNumber()
@('[ClipboardSaver]','schema=4','setupComplete=1','theme=2','uiLanguage=0','startTray=1','clearCache=0',
    "folder=$exportDir","logFolder=$logDir") | Set-Content -Encoding Unicode -LiteralPath $ini
$p = Start-Fixture 0 2 -KeepConfig
$main = Main-Window $p
[FixtureWindow]::Message($main,0x8014) | Out-Null
Wait-For { [FixtureWindow]::FirstThumbnail($main,[FixtureWindow]::GetDlgItem($main,106)) } 'a cached thumbnail' | Out-Null
$options = Open-Maintenance $p
$cache = MaintainText $options 774
Assert-Fixture ($cache -match '\s[1-9]\d* байт$') 'No current cache size was displayed.'
foreach ($id in 772,773) { Assert-Fixture (![FixtureWindow]::IsWindowEnabled([FixtureWindow]::GetDlgItem($options,$id))) 'Portable uninstall was enabled.' }
Snapshot $options 'maintenance-dark-ru'
$stale = Join-Path $trial 'Favorites.txt.tmp.12345678'
$fresh = Join-Path $trial 'SavedIndex.tsv.tmp.12345678'
$foreignTemp = Join-Path $trial 'OtherTool.tmp.12345678'
Set-Content -LiteralPath $stale,$fresh,$foreignTemp -Value 'Synthetic data'
(Get-Item -LiteralPath $stale).LastWriteTimeUtc = [DateTime]::UtcNow.AddDays(-2)
Maintain $options 770 $false
Assert-Fixture ((MaintainText $options 774) -eq $cache -and (Test-Path -LiteralPath $stale)) 'Cancelled cache cleanup changed state.'
Maintain $options 770 $true
Assert-Fixture ((MaintainText $options 775) -match '\s[1-9]\d* байт$') 'No thumbnail bytes were released from the visible history.'
Wait-For { !(Test-Path -LiteralPath $stale) } 'stale temporary file cleanup' | Out-Null
Assert-Fixture ((Test-Path -LiteralPath $fresh) -and (Test-Path -LiteralPath $foreignTemp)) 'Cache cleanup removed fresh or foreign files.'
$list = [FixtureWindow]::GetDlgItem($main,106)
Assert-Fixture ([FixtureWindow]::Message($list,0x018B) -gt 4) 'Cache cleanup removed synthetic history entries.'
[FixtureWindow]::Message($main,0x0010) | Out-Null
$options = Open-Maintenance $p
Assert-Fixture (![FixtureWindow]::Visible($main)) 'Fixture did not hide history.'
Maintain $options 770 $true
Maintain $options 770 $true
Assert-Fixture ((MaintainText $options 775) -match '\s0 байт$') 'Repeated empty cleanup did not report zero bytes.'
$before = (Get-FileHash -LiteralPath $ini).Hash
Maintain $options 771 $false
Assert-Fixture ((Get-FileHash -LiteralPath $ini).Hash -eq $before) 'Cancelled reset changed the profile.'
Maintain $options 771 $true
$reset = Get-Content -LiteralPath $ini -Raw
Assert-Fixture ($reset -match '(?m)^theme=0\r?$' -and $reset -match '(?m)^uiLanguage=0\r?$' -and
    $reset -match '(?m)^setupComplete=1\r?$' -and $reset -match '(?m)^key0Vk=86\r?$' -and
    $reset -match '(?m)^key0Mods=6\r?$') 'Portable reset did not restore defaults while keeping language and setup state.'
Stop-Fixture $p $main
$result.PortableClearResetAndCancellation = 'PASS'

$target = Join-Path $trial 'Maintenance install'
$targetExe = Join-Path $target ClipboardSaver.exe
$profile = Join-Path $target QaConfig/ClipboardSaver.ini
$profileDir = Split-Path -Parent $profile
$setup = Join-Path $trial ClipboardSaver-Setup-x64.exe
$customLogs = (New-Item -ItemType Directory -Path (Join-Path $trial 'Custom logs')).FullName
$protected = (New-Item -ItemType Directory -Path (Join-Path $trial 'Unrelated directory')).FullName
$defaultLogs = Join-Path $profileDir logs
$run = 'HKEY_CURRENT_USER\Software\ClipboardSaver\InstallerQA\Run'
$runValue = '"{0}" --startup' -f $targetExe
$version=(Get-Item -LiteralPath $binary).VersionInfo.ProductVersion
& $Iscc /DTestBuild /DMaintenanceFixture "/DAppVersion=$version" "/DAppExe=$binary" "/DOutputFolder=$trial" installer/ClipboardSaver.iss *> (Join-Path $trial iscc.log)
Assert-Fixture ($LASTEXITCODE -eq 0) 'Isolated maintenance installer could not be compiled.'

function Invoke-MaintenanceTool($Exe,[string]$Extra,[string]$Label) {
    $log = Join-Path $trial "$Label.log"
    $args = '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LOG="{0}" {1}' -f $log,$Extra
    $process = Start-Process -FilePath $Exe -ArgumentList $args -WindowStyle Hidden -PassThru
    Assert-Fixture ($process.WaitForExit(20000)) "Timed out while running $Label."
    # The original uninstaller can exit before its temporary copy has completed post-uninstall cleanup.
    Wait-For { (Get-Content -LiteralPath $log -Tail 3 -ErrorAction SilentlyContinue) -match 'Log closed\.' } "completion of $Label" | Out-Null
    return $process.ExitCode
}
function Install-Maintenance {
    $args = '/DIR="{0}" /LANG=en /TASKS="startmenu,desktopicon" /AUTOSTART=1' -f $target
    Assert-Fixture ((Invoke-MaintenanceTool $setup $args 'install-maintenance') -eq 0) 'Isolated installation failed.'
}
function Active-Uninstaller { (Get-ChildItem -LiteralPath $target -Filter 'unins*.exe' | Select-Object -First 1).FullName }
function RunEntry { [Microsoft.Win32.Registry]::GetValue($run,'ClipboardSaver',$null) }

try {
    Assert-Fixture (!(RunEntry)) 'The isolated test registry entry is already in use.'
    Install-Maintenance
    @('[ClipboardSaver]','schema=4','setupComplete=1','uiLanguage=1','theme=1','automatic=1','memory=96',
      'notify=1','mainWidth=870','key0Mods=7','key0Vk=124',"folder=$exportDir","logFolder=$customLogs") |
      Set-Content -LiteralPath $profile -Encoding Unicode
    $p = Start-Process -FilePath $targetExe -WindowStyle Hidden -PassThru
    $main = Main-Window $p
    $options = Open-Maintenance $p
    foreach ($id in 772,773) { Assert-Fixture ([FixtureWindow]::IsWindowEnabled([FixtureWindow]::GetDlgItem($options,$id))) 'The installed uninstaller was not discovered.' }
    Snapshot $options 'maintenance-light-en'
    $dims = [FixtureWindow]::GetDpiForWindow($options)
    [FixtureWindow]::Message($main,0x8067,(144+65536),(1100+875*65536)) | Out-Null
    Assert-Fixture ([FixtureWindow]::Disjoint($options,[int[]]@(770,771,772,773))) 'Maintenance buttons overlap at 150% scaling.'
    Snapshot $options 'maintenance-150-light-en'
    [FixtureWindow]::Message($main,0x8067,($dims+65536),(768+630*65536)) | Out-Null
    [FixtureWindow]::Resize($options,[int](650*$dims/96),[int](420*$dims/96))
    [FixtureWindow]::Message($options,0x0115,7) | Out-Null
    Assert-Fixture ([FixtureWindow]::Disjoint($options,[int[]]@(772,773))) 'The uninstall buttons overlap after resize.'
    [FixtureWindow]::Resize($options,768,630)
    [FixtureWindow]::Message($options,0x0115,6) | Out-Null
    Assert-Fixture ((RunEntry) -eq $runValue) 'Installer did not set the isolated startup entry.'
    Maintain $options 771 $true
    $reset = Get-Content -LiteralPath $profile -Raw
    foreach ($setting in 'automatic=0','memory=32','theme=0','mainWidth=706','notice=0','key0Mods=6','key0Vk=86','setupComplete=1','uiLanguage=1') {
        Assert-Fixture ($reset -match "(?m)^$setting\r?$") "Reset failed for $setting."
    }
    Assert-Fixture (!(RunEntry)) 'Reset did not remove the isolated startup entry.'
    [FixtureWindow]::Message($options,0x0111,500) | Out-Null
    [FixtureWindow]::Message([FixtureWindow]::GetDlgItem($options,401),0xF1,1) | Out-Null
    [FixtureWindow]::SetText([FixtureWindow]::GetDlgItem($options,419),$exportDir)
    [FixtureWindow]::SetText([FixtureWindow]::GetDlgItem($options,448),$customLogs)
    [FixtureWindow]::Message($options,0x0111,434) | Out-Null
    Assert-Fixture ((RunEntry) -eq $runValue) 'Re-enabling startup did not restore the isolated entry.'
    [FixtureWindow]::Message($options,0x0111,509) | Out-Null
    $supplied = Join-Path $profileDir uninstall-launch.txt
    Maintain $options 772 $true
    Assert-Fixture ((Get-Content -LiteralPath $supplied -Raw) -match '(?m)^/MODE=keep-settings /NORESTART$') 'Settings sent the wrong keep mode.'
    Maintain $options 773 $true
    Assert-Fixture ((Get-Content -LiteralPath $supplied -Raw) -match '(?m)^/MODE=purge /NORESTART$') 'Settings sent the wrong purge mode.'
    foreach ($mode in 'keep-settings','purge') {
        Assert-Fixture ((Invoke-MaintenanceTool (Active-Uninstaller) "/MODE=$mode /QACONFIRM=no" "cancel-$mode") -ne 0) "Cancellation did not abort $mode."
        Assert-Fixture ((Test-Path -LiteralPath $targetExe) -and !$p.HasExited) 'Cancelled uninstall affected the active test copy.'
    }
    Assert-Fixture ((Invoke-MaintenanceTool (Active-Uninstaller) '/MODE=purge' 'unconfirmed-purge') -ne 0) 'Silent purge ran without confirmation.'
    $result.InstalledResetStartupAndLaunchModes = 'PASS'
    $result.CancelledUninstallAndSilentPurge = 'PASS'

    New-Item -ItemType Directory -Path $exportDir,$defaultLogs -Force | Out-Null
    $png = Join-Path $exportDir 'my export.png'
    [IO.File]::WriteAllBytes($png,[Convert]::FromBase64String('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVQIHWP4z8DwHwAFgAI/ScLbtAAAAABJRU5ErkJggg=='))
    $txt = Join-Path $exportDir 'my export.txt'
    Set-Content -LiteralPath $txt -Value 'Synthetic saved text'
    $favorites = Join-Path $profileDir Favorites.txt
    $index = Join-Path $profileDir SavedIndex.tsv
    'fixture' | Set-Content -LiteralPath $favorites -Encoding Unicode
    'fixture' | Set-Content -LiteralPath $index -Encoding Unicode
    $ownedLogs = @((Join-Path $defaultLogs 'ClipboardSaver.1.log'),(Join-Path $customLogs 'ClipboardSaver.1.log'))
    "Clipboard Saver diagnostic journal`r`nSynthetic log." | Set-Content -LiteralPath $ownedLogs -Encoding ascii -NoNewline
    $foreign = @((Join-Path $defaultLogs 'ClipboardSaver.2.log'),(Join-Path $customLogs 'ClipboardSaver.2.log'),
                 (Join-Path $profileDir 'foreign.txt'),(Join-Path $target 'foreign.txt'))
    'Unrelated synthetic file' | Set-Content -LiteralPath $foreign -Encoding ascii
    $temp = Join-Path $profileDir 'Favorites.txt.tmp.12345678'
    'temporary' | Set-Content -LiteralPath $temp
    $configHash = (Get-FileHash -LiteralPath $profile).Hash
    $exportHashes = @((Get-FileHash -LiteralPath $png,$txt).Hash)
    Assert-Fixture ((Invoke-MaintenanceTool (Active-Uninstaller) '/MODE=keep-settings /QACONFIRM=yes' 'keep-profile') -eq 0) 'Keeping profile uninstall failed.'
    Assert-Fixture ($p.WaitForExit(7000) -and !(Test-Path -LiteralPath $temp) -and !(RunEntry)) 'Keep mode did not close the old app or clear deployment state.'
    Assert-Fixture (!(Test-Path -LiteralPath (Join-Path $target 'QaShortcuts/Start/Clipboard Saver.lnk'))) 'The uninstaller left a shortcut.'
    Assert-Fixture (((Get-FileHash -LiteralPath $profile).Hash -eq $configHash) -and (Test-Path -LiteralPath $favorites) -and
        (Test-Path -LiteralPath $index) -and !(Compare-Object $ownedLogs @(Get-Item -LiteralPath $ownedLogs | ForEach-Object FullName))) 'Keep mode changed the profile.'
    Install-Maintenance
    Assert-Fixture ((Get-FileHash -LiteralPath $profile).Hash -eq $configHash) 'Reinstallation did not restore the previous profile.'
    Assert-Fixture ((Invoke-MaintenanceTool (Active-Uninstaller) '' 'standalone-default') -eq 0) 'Standalone default uninstall failed.'
    Assert-Fixture ((Get-FileHash -LiteralPath $profile).Hash -eq $configHash) 'Standalone default did not keep settings.'
    Install-Maintenance
    Assert-Fixture ((Invoke-MaintenanceTool (Active-Uninstaller) '/MODE=unknown' 'unknown-mode') -eq 0) 'Unknown uninstall mode failed.'
    Assert-Fixture ((Get-FileHash -LiteralPath $profile).Hash -eq $configHash) 'Unknown uninstall mode did not keep settings.'
    $result.KeepReinstallStandaloneAndUnknownMode = 'PASS'

    Install-Maintenance
    Assert-Fixture ((Invoke-MaintenanceTool (Active-Uninstaller) '/MODE=purge /QACONFIRM=yes' 'complete-uninstall') -eq 0) 'Complete uninstall failed.'
    foreach ($item in @($targetExe,$profile,$favorites,$index)+$ownedLogs) { Assert-Fixture (!(Test-Path -LiteralPath $item)) "Owned file survived purge: $item" }
    foreach ($item in $foreign) { Assert-Fixture (Test-Path -LiteralPath $item) 'Uninstall removed a foreign file.' }
    Assert-Fixture (!(Compare-Object $exportHashes @((Get-FileHash -LiteralPath $png,$txt).Hash))) 'Uninstall changed exported PNG or TXT.'
    $entry = 'HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Uninstall\{3C678226-C40E-475C-AD29-7DBC516440E5}_is1'
    Assert-Fixture (![Microsoft.Win32.Registry]::GetValue($entry,'UninstallString',$null)) 'Uninstall left its Installed apps registration.'
    $result.PurgePreservesExportsAndForeignFiles = 'PASS'

    Install-Maintenance
    $redirect = (New-Item -ItemType Junction -Path (Join-Path $trial 'Redirected logs') -Target $protected).FullName
    $redirectedLog = Join-Path $protected 'ClipboardSaver.log'
    "Clipboard Saver diagnostic journal`r`nProtected directory." | Set-Content -LiteralPath $redirectedLog -Encoding ascii
    @('[ClipboardSaver]',"logFolder=$redirect") | Set-Content -LiteralPath $profile -Encoding Unicode
    Assert-Fixture ((Invoke-MaintenanceTool (Active-Uninstaller) '/QASELECTION=purge /QACONFIRM=yes' 'redirected-purge') -eq 0) 'Standalone purge simulation failed.'
    Assert-Fixture ((Test-Path -LiteralPath $redirectedLog) -and !(Test-Path -LiteralPath $profile)) 'Purge followed a junction or preserved the confirmed profile.'
    $result.ProtectsRedirectedFolders = 'PASS'
    $result.ClipboardSequenceStable = $clipboardSequence -eq [FixtureWindow]::GetClipboardSequenceNumber()
    $result.Status = 'PASS'
} finally {
    if ($p -and !$p.HasExited) { Stop-Fixture $p (Main-Window $p) }
    if (Test-Path -LiteralPath $targetExe) {
        $uninstaller = Active-Uninstaller
        if ($uninstaller) { Invoke-MaintenanceTool $uninstaller '/MODE=keep-settings' 'cleanup' | Out-Null }
    }
    if ((RunEntry) -eq $runValue) { Remove-ItemProperty -LiteralPath HKCU:\Software\ClipboardSaver\InstallerQA\Run -Name ClipboardSaver }
}
