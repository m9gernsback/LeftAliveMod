param(
    [ValidateSet("Release", "Debug")]
    [string]$Config = "Release"
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
$SrcDir   = Join-Path $RepoRoot "src\plugin"
$BuildDir = Join-Path $RepoRoot "build\plugin"

Write-Host "[LeftAliveMod] Configuring CMake (VS 2022 x64)..." -ForegroundColor Cyan
cmake -S $SrcDir -B $BuildDir -G "Visual Studio 17 2022" -A x64

Write-Host "[LeftAliveMod] Building version.dll ($Config)..." -ForegroundColor Cyan
cmake --build $BuildDir --config $Config --parallel

$OutDll = Join-Path $BuildDir "$Config\version.dll"
if (-not (Test-Path $OutDll)) {
    throw "Build succeeded but $OutDll was not found!"
}

$Info = Get-Item $OutDll
Write-Host "[LeftAliveMod] Build OK: $($Info.FullName) ($([math]::Round($Info.Length / 1KB, 1)) KB)" -ForegroundColor Green
