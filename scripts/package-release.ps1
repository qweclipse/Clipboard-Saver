[CmdletBinding()]
param(
    [string]$BuildDirectory = 'build/release',
    [string]$Iscc,
    [string]$OutputDirectory = 'dist',
    [switch]$UseExistingBuild
)
$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
Push-Location -LiteralPath $project
try {
    if (-not $UseExistingBuild) {
        & "$PSScriptRoot/build-release.ps1" -BuildDirectory $BuildDirectory
    } else {
        ctest --test-dir $BuildDirectory -C Release --output-on-failure
        if ($LASTEXITCODE) { throw 'Release tests failed.' }
    }
    if (-not $Iscc) {
        $tool = Get-Command ISCC.exe -ErrorAction SilentlyContinue
        if ($tool) { $Iscc = $tool.Source }
        else { $Iscc = Join-Path ([Environment]::GetEnvironmentVariable('ProgramFiles(x86)')) 'Inno Setup 6\ISCC.exe' }
    }
    if (-not (Test-Path -LiteralPath $Iscc -PathType Leaf)) {
        throw 'Supply the Inno Setup compiler with -Iscc or add ISCC.exe to PATH.'
    }

    $version = (Get-Content -LiteralPath VERSION -Raw).Trim()
    $exe = (Get-Item -LiteralPath "$BuildDirectory/Release/ClipboardSaver.exe")
    if ($exe.VersionInfo.ProductVersion -ne $version) { throw 'EXE version differs from VERSION.' }

    $stage = New-Item -ItemType Directory -Path "$BuildDirectory/pack-$([guid]::NewGuid())"
    $portable = New-Item -ItemType Directory -Path (Join-Path $stage Portable)
    Copy-Item -LiteralPath $exe.FullName,THIRD_PARTY_NOTICES.md,LICENSE -Destination $portable.FullName
    Copy-Item -LiteralPath resources/icons/LICENSE -Destination (Join-Path $portable Lucide-LICENSE.txt)
    Copy-Item -LiteralPath docs/PORTABLE.txt -Destination (Join-Path $portable README.txt)
    '[ClipboardSaver]' | Set-Content -LiteralPath (Join-Path $portable ClipboardSaver.ini) -Encoding Unicode
    Compress-Archive -Path (Join-Path $portable '*') -DestinationPath (Join-Path $stage ClipboardSaver-Portable-x64.zip)
    & $Iscc "/DAppVersion=$version" "/DAppExe=$($exe.FullName)" "/DOutputFolder=$($stage.FullName)" installer/ClipboardSaver.iss
    if ($LASTEXITCODE) { throw 'Installer compilation failed.' }

    $artifacts = 'ClipboardSaver-Setup-x64.exe', 'ClipboardSaver-Portable-x64.zip'
    $artifacts | ForEach-Object {
        $hash = Get-FileHash -LiteralPath (Join-Path $stage $_) -Algorithm SHA256
        "$($hash.Hash.ToLowerInvariant())  $_"
    } | Set-Content -LiteralPath (Join-Path $stage SHA256SUMS.txt) -Encoding ascii
    $dist = New-Item -ItemType Directory -Path $OutputDirectory -Force
    foreach ($file in ($artifacts + 'SHA256SUMS.txt')) {
        Move-Item -LiteralPath (Join-Path $stage $file) -Destination (Join-Path $dist $file) -Force
    }
    Get-Content -LiteralPath (Join-Path $dist SHA256SUMS.txt)
} finally {
    Pop-Location
}
