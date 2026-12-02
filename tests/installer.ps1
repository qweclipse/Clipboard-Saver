[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Iscc,
    [string]$BuildDirectory = 'build/release',
    [string]$PreviousExe,
    [string]$Report = 'build/installer-test.json'
)
$ErrorActionPreference = 'Stop'
$build = (Get-Item -LiteralPath $BuildDirectory).FullName
$qa = (New-Item -ItemType Directory -Path (Join-Path $build "installer-$([guid]::NewGuid())")).FullName
$binary = (Get-Item -LiteralPath "$build/Release/ClipboardSaver.exe").FullName
$version = (Get-Content VERSION -Raw).Trim()
$setup = Join-Path $qa ClipboardSaver-Setup-x64.exe
$legacy = Join-Path (Join-Path $qa portable) ClipboardSaver.ini
New-Item -ItemType Directory -Path (Split-Path -Parent $legacy) | Out-Null
$portableConfig = @('[ClipboardSaver]',
    'uiLanguage=0', 'theme=2', 'memory=128', 'previewSize=665', 'text=0', 'replaceWinV=0',
    'scrollSpeed=130', 'logging=0', 'layout=3', 'autorun=0', 'key0Mods=6', 'key0Vk=86',
    'compactWidth=614', 'compactHeight=510', 'compactPosition=1', 'compactX=-410', 'compactY=27'
) -join [Environment]::NewLine
$portableConfig | Set-Content -Encoding Unicode -LiteralPath $legacy
$log = Join-Path $qa iscc.log
& $Iscc /DTestBuild "/DAppVersion=$version" "/DAppExe=$binary" "/DOutputFolder=$qa" installer/ClipboardSaver.iss > $log
if ($LASTEXITCODE) { throw "QA installer compilation failed. $log" }

function Run-Setup([string]$Target,[string]$Lang,[string]$Label,[string]$Portable = '',[switch]$Startup) {
    $args = @('/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/TASKS="startmenu,desktopicon"',"/LANG=$Lang",
        ('/DIR="{0}"' -f $Target),('/LOG="{0}"' -f (Join-Path $qa "$Label.log")))
    if ($Portable) { $args += '/QAPortableSettings="{0}"' -f $Portable }
    if ($Startup) { $args += '/AUTOSTART=1' }
    $p = Start-Process -FilePath $setup -ArgumentList $args -Wait -PassThru -WindowStyle Hidden
    if ($p.ExitCode) { throw "Installer exited with $($p.ExitCode) during $Label." }
}
function Require($Condition,[string]$Error) {
    if (-not $Condition) { throw $Error }
}
$install = Join-Path $qa 'Selected install'
$local = Join-Path $install QaConfig/ClipboardSaver.ini
$exe = Join-Path $install ClipboardSaver.exe
$payload = Join-Path $qa 'fixture export.txt'
$run = 'HKCU:\Software\ClipboardSaver\InstallerQA\Run'
function Startup-Command {
    [Microsoft.Win32.Registry]::GetValue('HKEY_CURRENT_USER\Software\ClipboardSaver\InstallerQA\Run','ClipboardSaver',$null)
}
$results = [ordered]@{}
try {
    Require (!(Startup-Command)) 'The isolated QA registry value is already in use.'
    Run-Setup $install en 'first'
    Require ((Get-Item -LiteralPath $exe).VersionInfo.ProductVersion -eq $version) 'Product version or destination is wrong.'
    Require ((Get-Content -LiteralPath $local -Raw) -match '(?m)^uiLanguage=1\r?$') 'Initial installer language did not carry over.'
    Require (Test-Path -LiteralPath (Join-Path $install installed.flag)) 'Installed mode marker was not installed.'
    Require (Test-Path -LiteralPath (Join-Path $install LICENSE.txt)) 'Project license was not installed.'
    Require (Test-Path -LiteralPath (Join-Path $install Lucide-LICENSE.txt)) 'Third-party license was not installed.'
    Require ((Get-FileHash -LiteralPath $exe).Hash -eq (Get-FileHash -LiteralPath $binary).Hash) 'Installed EXE differs from the tested Release.'
    Require (!(Startup-Command)) 'Silent installation enabled startup without authorization.'
    Require ((Get-Content -LiteralPath $local -Raw) -notmatch '(?m)^setupComplete=1') 'Clean install suppressed the wizard.'
    $links = @(Get-ChildItem -LiteralPath (Join-Path $install QaShortcuts) -Recurse -Filter '*.lnk')
    Require ($links.Count -eq 2) 'Selected shortcuts were not created.'
    $shell = New-Object -ComObject WScript.Shell
    foreach ($link in $links) { Require ($shell.CreateShortcut($link.FullName).TargetPath -eq $exe) 'Shortcut target is incorrect.' }
    $results.FirstInstall = 'PASS'
    Copy-Item -LiteralPath $legacy -Destination $local -Force
    Set-Content -Encoding utf8 -LiteralPath $payload -Value 'Synthetic export.'
    $before = (Get-FileHash -LiteralPath $local).Hash
    $favorites = Join-Path (Split-Path -Parent $local) Favorites.txt
    $index = Join-Path (Split-Path -Parent $local) SavedIndex.tsv
    'Synthetic pinned item.' | Set-Content -LiteralPath $favorites -Encoding Unicode
    'Synthetic index entry.' | Set-Content -LiteralPath $index -Encoding Unicode
    if ($PreviousExe) {
        $previous = Get-Item -LiteralPath $PreviousExe
        Require ([version]$previous.VersionInfo.ProductVersion -lt [version]$version) 'PreviousExe must be older.'
        Copy-Item -LiteralPath $previous.FullName -Destination $exe -Force
        $results.UpgradedFrom = $previous.VersionInfo.ProductVersion
    }
    Run-Setup $install en 'upgrade'
    Require ((Get-FileHash -LiteralPath $local).Hash -eq $before) 'Upgrade rewrote the user configuration.'
    Require ((Get-Item -LiteralPath $exe).VersionInfo.ProductVersion -eq $version) 'Upgrade left the previous version.'
    $results.UpgradePreservesIni = 'PASS'
    $unins = Get-ChildItem -LiteralPath $install -Filter 'unins*.exe' | Select-Object -First 1
    $p = Start-Process -FilePath $unins.FullName -ArgumentList '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART' -Wait -PassThru -WindowStyle Hidden
    Require ($p.ExitCode -eq 0) 'Uninstaller exited with an error.'
    Require (-not (Test-Path -LiteralPath $exe)) 'Uninstall left the binary.'
    Require ((Get-FileHash -LiteralPath $local).Hash -eq $before) 'Uninstall removed or changed settings.'
    Require (Test-Path -LiteralPath $payload) 'Uninstall removed the export.'
    Require ((Test-Path -LiteralPath $favorites) -and (Test-Path -LiteralPath $index)) 'Uninstall removed local state.'
    $results.UninstallKeepsData = 'PASS'
    $second = Join-Path $qa 'Transfer install'
    Run-Setup $second ru 'transfer' $legacy -Startup
    $migrated = Join-Path $second QaConfig/ClipboardSaver.ini
    Require ((Get-FileHash -LiteralPath $migrated).Hash -eq (Get-FileHash -LiteralPath $legacy).Hash) 'Explicit portable transfer failed.'
    $results.ExplicitPortableTransfer = 'PASS'
    $startupCommand = Startup-Command
    Require ($startupCommand -eq ('"{0}" --startup' -f (Join-Path $second ClipboardSaver.exe))) 'Explicit silent startup command was not installed.'
    Run-Setup $second ru 'startup-preserved'
    Require ((Startup-Command) -eq $startupCommand) 'Upgrade reset the existing startup choice.'
    '[ClipboardSaver]','uiLanguage=0' | Set-Content -Encoding Unicode -LiteralPath $migrated
    Run-Setup $second en 'language-only-reinstall'
    Require ((Get-Content -LiteralPath $migrated -Raw) -notmatch '(?m)^setupComplete=1') 'Reinstall suppressed a deferred wizard.'
    if ($PreviousExe) {
        Copy-Item -LiteralPath $previous.FullName -Destination (Join-Path $second ClipboardSaver.exe) -Force
        Run-Setup $second en 'language-only-upgrade'
        $completed = (Get-Content -LiteralPath $migrated -Raw) -match '(?m)^setupComplete=1\r?$'
        $predatesOnboarding = [version]$previous.VersionInfo.ProductVersion -lt [version]'1.3.0'
        Require ($completed -eq $predatesOnboarding) 'Upgrade did not preserve the expected onboarding state.'
    }
    $unins = Get-ChildItem -LiteralPath $second -Filter 'unins*.exe' | Select-Object -First 1
    $p = Start-Process -FilePath $unins.FullName -ArgumentList '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART' -Wait -PassThru -WindowStyle Hidden
    Require ($p.ExitCode -eq 0) 'QA uninstall after transfer failed.'
    Require (!(Startup-Command)) 'Uninstall did not remove the startup command for this installation.'
    $results.SilentStartupShortcutsAndLegacyLanguage = 'PASS'
} finally {
    if ($second -and (Startup-Command) -eq ('"{0}" --startup' -f (Join-Path $second ClipboardSaver.exe))) {
        Remove-ItemProperty -LiteralPath $run -Name ClipboardSaver
    }
    $reportDir = Split-Path -Parent $Report
    if ($reportDir) { New-Item -ItemType Directory -Force -Path $reportDir | Out-Null }
    $results | ConvertTo-Json | Set-Content -Encoding utf8 -LiteralPath $Report
    $results | ConvertTo-Json
}
