[CmdletBinding()]
param(
    [string]$BuildDirectory = 'build/release',
    [string]$UpdateRepository = '',
    [string]$UpdateSigner = ''
)
$ErrorActionPreference = 'Stop'
$project = Split-Path -Parent $PSScriptRoot
Push-Location -LiteralPath $project
try {
    $sourceOptions = @("-DCS_UPDATE_SIGNER=$UpdateSigner")
    if ($PSBoundParameters.ContainsKey('UpdateRepository')) { $sourceOptions += "-DCS_UPDATE_REPOSITORY=$UpdateRepository" }
    else { $sourceOptions += '-UCS_UPDATE_REPOSITORY' }
    cmake -S . -B $BuildDirectory -G 'Visual Studio 17 2022' -A x64 -DBUILD_TESTING=ON @sourceOptions
    if ($LASTEXITCODE) { throw 'CMake configuration failed.' }
    cmake --build $BuildDirectory --config Release --parallel
    if ($LASTEXITCODE) { throw 'Release build failed.' }
    ctest --test-dir $BuildDirectory -C Release --output-on-failure
    if ($LASTEXITCODE) { throw 'Release tests failed.' }
} finally {
    Pop-Location
}
