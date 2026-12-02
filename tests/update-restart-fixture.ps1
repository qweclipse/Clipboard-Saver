# Runs inside ui-fixture.ps1 so all messages are scoped to test-owned windows.
$previousBinary = (Get-Item -LiteralPath $RestartFrom).FullName
Assert-Fixture ((Split-Path -Leaf $previousBinary) -eq 'UiFixture.exe') 'Pass a UiFixture build to -RestartFrom.'
$previousVersion = (Get-Item -LiteralPath $previousBinary).VersionInfo.ProductVersion
$nextVersion = (Get-Item -LiteralPath $binary).VersionInfo.ProductVersion
Assert-Fixture ([version]$nextVersion -gt [version]$previousVersion) 'The restart fixture needs two different versions.'
$target = Join-Path $trial 'Installed copy'
$targetExe = Join-Path $target ClipboardSaver.exe
$profile = Join-Path $target QaConfig/ClipboardSaver.ini
$downloads = Join-Path $target QaUpdates
$runKey = 'HKEY_CURRENT_USER\Software\ClipboardSaver\InstallerQA\Run'
$runEntry = '"{0}" --startup' -f $targetExe
$setupProcess = $null
$gate = $null

function Build-RestartSetup($Exe,$Version) {
    $output = (New-Item -ItemType Directory -Path (Join-Path $trial "Setup $Version")).FullName
    & $Iscc /DTestBuild /DRestartFixture "/DAppVersion=$Version" "/DAppExe=$Exe" "/DOutputFolder=$output" installer/ClipboardSaver.iss *> (Join-Path $output build.log)
    if ($LASTEXITCODE) { throw "Could not compile the isolated installer for $Version." }
    Join-Path $output ClipboardSaver-Setup-x64.exe
}
function Start-RestartSetup($Exe,$Arguments,$Label) {
    $standard = '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LANG=en /LOG="{0}"' -f (Join-Path $trial "$Label.log")
    Start-Process -FilePath $Exe -ArgumentList "$standard $Arguments" -WindowStyle Hidden -PassThru
}
function Find-RestartProcess([int]$Except = 0) {
    $copies = @(Get-Process -Name ClipboardSaver -ErrorAction SilentlyContinue | Where-Object Path -eq $targetExe)
    Assert-Fixture ($copies.Count -le 1) 'The isolated updater started duplicate processes.'
    $copies | Where-Object { $_.Id -ne $Except -and [FixtureWindow]::Find('ClipboardSaver.UiFixture',$_.Id) -ne [IntPtr]::Zero }
}
function Open-FixtureUpdates($Process) {
    $window = Main-Window $Process
    Assert-Fixture ([FixtureWindow]::Find('ClipboardSaver.Settings',$Process.Id) -eq [IntPtr]::Zero) 'The updated profile reopened onboarding.'
    [FixtureWindow]::Message($window,0x0111,105) | Out-Null
    $settingsWindow = Wait-For {
        $child = [FixtureWindow]::Find('ClipboardSaver.Settings',$Process.Id)
        if ([FixtureWindow]::GetDlgItem($child,745) -ne [IntPtr]::Zero) { $child }
    } 'updates UI'
    [FixtureWindow]::Message($settingsWindow,0x0111,508) | Out-Null
    return $settingsWindow
}
function Offer-FixtureUpdate($Main,$Options,[bool]$Confirm) {
    Assert-Fixture ([FixtureWindow]::Message($Main,0x8077,[int]$Confirm) -eq 1) 'Failed to load synthetic release metadata.'
    [FixtureWindow]::Message($Options,0x0111,745) | Out-Null
}

try {
    Assert-Fixture (![Microsoft.Win32.Registry]::GetValue($runKey,'ClipboardSaver',$null)) 'The isolated startup entry is already in use.'
    $previousSetup = Build-RestartSetup $previousBinary $previousVersion
    $nextSetup = Build-RestartSetup $binary $nextVersion
    $setupProcess = Start-RestartSetup $previousSetup ('/DIR="{0}" /AUTOSTART=1' -f $target) 'seed'
    Assert-Fixture ($setupProcess.WaitForExit(20000) -and $setupProcess.ExitCode -eq 0) 'Initial isolated installation failed.'
    Assert-Fixture ([Microsoft.Win32.Registry]::GetValue($runKey,'ClipboardSaver',$null) -eq $runEntry) 'Initial startup entry is incorrect.'
    @('[ClipboardSaver]','schema=4','setupComplete=1','uiLanguage=1','theme=2','startTray=1',
      'memory=96','pattern=RestartFixture',"folder=$exportDir","logFolder=$logDir",'logLevel=3') |
        Set-Content -Encoding Unicode -LiteralPath $profile
    New-Item -ItemType Directory -Path $downloads | Out-Null
    $asset = Join-Path $downloads "ClipboardSaver-v$nextVersion-Setup-x64.exe"
    Copy-Item -LiteralPath $nextSetup -Destination $asset
    "[ZoneTransfer]`r`nZoneId=3`r`n" | Set-Content -Encoding ascii -NoNewline -LiteralPath $asset -Stream Zone.Identifier
    $sha = (Get-FileHash -LiteralPath $asset).Hash.ToLowerInvariant()
    $release = @{
        tag_name="v$nextVersion"; draft=$false; prerelease=$false; body='Synthetic test release'
        assets=@(@{
            name='ClipboardSaver-Setup-x64.exe'; size=(Get-Item -LiteralPath $asset).Length; digest="sha256:$sha"
            browser_download_url="https://github.com/qweclipse/Clipboard-Saver/releases/download/v$nextVersion/ClipboardSaver-Setup-x64.exe"
        })
    }
    $release | ConvertTo-Json -Depth 4 -Compress | Set-Content -LiteralPath (Join-Path $downloads release.json) -Encoding Unicode -NoNewline
    $launch = Join-Path $downloads launch.txt
    $p = Start-Process -FilePath $targetExe -WindowStyle Hidden -PassThru
    $main = Main-Window $p
    $options = Open-FixtureUpdates $p
    $button = [FixtureWindow]::GetDlgItem($options,745)
    Assert-Fixture ([FixtureWindow]::Text($button) -eq 'Update and restart') 'Unexpected update button label.'
    Offer-FixtureUpdate $main $options $false
    Wait-For { [FixtureWindow]::IsWindowEnabled($button) } 'declined update' | Out-Null
    Assert-Fixture (!(Test-Path -LiteralPath $launch) -and !$p.HasExited) 'Declining the update stopped or launched a process.'
    $result.CancelBeforeInstaller = 'PASS'

    [IO.File]::AppendAllText($asset,'corrupted fixture')
    Offer-FixtureUpdate $main $options $true
    Wait-For { [FixtureWindow]::Text([FixtureWindow]::GetDlgItem($options,610)) -match 'checksum or file size' } 'checksum rejection' | Out-Null
    Assert-Fixture (!(Test-Path -LiteralPath $launch) -and !$p.HasExited) 'An invalid package started an installation.'
    Copy-Item -LiteralPath $nextSetup -Destination $asset -Force
    "[ZoneTransfer]`r`nZoneId=3`r`n" | Set-Content -Encoding ascii -NoNewline -LiteralPath $asset -Stream Zone.Identifier
    Offer-FixtureUpdate $main $options $true
    Wait-For { Test-Path -LiteralPath $launch } 'verified installer handoff' | Out-Null
    $args = Get-Content -LiteralPath $launch -Raw
    $confirm = Get-Content -LiteralPath (Join-Path $downloads confirm.txt) -Raw
    Assert-Fixture ($confirm.Contains("Current version  $previousVersion") -and $confirm.Contains("Latest version  v$nextVersion")) 'Confirmation omitted a version.'
    $result.PackageVerificationAndConfirmation = 'PASS'

    # Launch the locally compiled QA copy with the exact verified handoff arguments.
    $oldId = $p.Id
    $setupProcess = Start-RestartSetup $nextSetup "$args /QAABORT=1" 'abort-after-close'
    Assert-Fixture ($setupProcess.WaitForExit(25000) -and $setupProcess.ExitCode -ne 0) 'Injected installer failure did not abort.'
    Assert-Fixture ($p.HasExited) 'The previous process did not shut down before the failed install.'
    $p = Wait-For { Find-RestartProcess $oldId } 'restart of previous version after installer failure'
    $main = Main-Window $p
    $options = Open-FixtureUpdates $p
    Assert-Fixture ((Get-Item -LiteralPath $targetExe).VersionInfo.ProductVersion -eq $previousVersion) 'Recovery did not keep the previous binary.'
    Assert-Fixture ([FixtureWindow]::Text([FixtureWindow]::GetDlgItem($options,610)) -match 'previous version has been restarted') 'Recovery state was missing from the updates page.'
    $result.RestartAfterFailedInstall = 'PASS'

    $gateName = 'Local\ClipboardSaver.UiFixture.Save.'+$p.Id
    $null = $p.Handle
    $gate = [Threading.EventWaitHandle]::new($false,[Threading.EventResetMode]::ManualReset,$gateName)
    Assert-Fixture ([FixtureWindow]::Message($main,0x8072,6) -eq 1) 'Could not hold the synthetic save worker.'
    [FixtureWindow]::Message($main,0x8072,5) | Out-Null
    $before = [IO.File]::GetLastWriteTimeUtc($profile)
    $oldId = $p.Id
    $setupProcess = Start-RestartSetup $nextSetup $args 'update'
    Wait-For { [IO.File]::GetLastWriteTimeUtc($profile) -gt $before } 'settings flushed before application shutdown' | Out-Null
    $settingsHash = (Get-FileHash -LiteralPath $profile).Hash
    Assert-Fixture (!$p.HasExited -and !(Test-Path -LiteralPath $exportDir)) 'Shutdown did not wait for an accepted save.'
    $gate.Set() | Out-Null
    Assert-Fixture ($p.WaitForExit(20000) -and $p.ExitCode -eq 0) "Previous application did not exit cleanly. Exit code: $($p.ExitCode)"
    Assert-Fixture ($setupProcess.WaitForExit(20000) -and $setupProcess.ExitCode -eq 0) 'Isolated update installer failed.'
    $p = Wait-For { Find-RestartProcess $oldId } 'new version running'
    $main = Main-Window $p
    Assert-Fixture ([FixtureWindow]::Message($main,0x8022) -eq 1) 'The running process did not acknowledge the updated version.'
    foreach ($requested in $previousVersion,$nextVersion) {
        $extra = Start-Process -FilePath $targetExe -ArgumentList "--updated $requested" -WindowStyle Hidden -PassThru
        Assert-Fixture ($extra.WaitForExit(5000) -and $extra.ExitCode -eq 2) 'An unexpected version or a duplicate restart was accepted.'
    }
    Assert-Fixture ((Get-Item -LiteralPath $targetExe).VersionInfo.ProductVersion -eq $nextVersion) 'The installed binary has the wrong version.'
    Assert-Fixture ((Get-FileHash -LiteralPath $profile).Hash -eq $settingsHash) 'Updated application changed the saved profile.'
    Assert-Fixture ([Microsoft.Win32.Registry]::GetValue($runKey,'ClipboardSaver',$null) -eq $runEntry) 'The update reset startup settings.'
    $files = @(Get-ChildItem -LiteralPath $exportDir -Filter '*.txt' -Recurse)
    Assert-Fixture ($files.Count -eq 1 -and (Get-Content -LiteralPath $files[0].FullName -Raw) -eq 'Automatic synthetic export') 'The queued export did not survive the restart.'
    $options = Open-FixtureUpdates $p
    $text = [FixtureWindow]::Text([FixtureWindow]::GetDlgItem($options,610))
    Assert-Fixture ($text.Contains("Current version  $nextVersion") -and $text.Contains('updated and restarted successfully')) 'The updates page did not show success.'
    $setupLog = Get-Content -LiteralPath (Join-Path $trial update.log) -Raw
    Assert-Fixture ($setupLog -match 'confirmed the updated version') 'The installer did not confirm the new application.'
    Assert-Fixture ($setupLog -match 'Need to restart Windows\? No') 'The installer requested a Windows restart.'
    $result.DrainedSaveSettingsAndVerifiedRestart = 'PASS'
    $result.RejectsWrongVersionAndDuplicate = 'PASS'
    $result.From = $previousVersion
    $result.To = $nextVersion
    $result.Status = 'PASS'
} finally {
    if ($gate) { $gate.Set() | Out-Null; $gate.Dispose() }
    if ($setupProcess -and !$setupProcess.HasExited) { $setupProcess.WaitForExit(10000) | Out-Null }
    $running = Find-RestartProcess
    if ($running) { Stop-Fixture $running (Main-Window $running) }
    if (Test-Path -LiteralPath $target) {
        $uninstaller = Get-ChildItem -LiteralPath $target -Filter 'unins*.exe' | Select-Object -First 1
        if ($uninstaller) { Start-Process -FilePath $uninstaller.FullName -ArgumentList '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART' -WindowStyle Hidden -Wait }
    }
    if ([Microsoft.Win32.Registry]::GetValue($runKey,'ClipboardSaver',$null) -eq $runEntry) {
        Remove-ItemProperty -LiteralPath HKCU:\Software\ClipboardSaver\InstallerQA\Run -Name ClipboardSaver
    }
}
