param(
    [string]$GameBinDir = "E:\SteamLibrary\steamapps\common\LEFT ALIVE\game\bin\win",
    [ValidateSet("Release", "Debug")]
    [string]$Config = "Release",
    [switch]$Uninstall
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
$BuiltDll = Join-Path $RepoRoot "build\plugin\$Config\version.dll"
$TargetDll = Join-Path $GameBinDir "version.dll"
$TargetLog = Join-Path $GameBinDir "LeftAliveMod.log"
$ModsDir   = Join-Path $GameBinDir "mods"

if (-not (Test-Path $GameBinDir)) {
    throw "Game bin directory not found: $GameBinDir"
}

if ($Uninstall) {
    foreach ($f in @($TargetDll, $TargetLog)) {
        if (Test-Path $f) {
            Remove-Item -Force $f
            Write-Host "[LeftAliveMod] Removed $f" -ForegroundColor Yellow
        }
    }
    Write-Host "[LeftAliveMod] Uninstall complete. Original game files were never modified." -ForegroundColor Green
    exit 0
}

if (-not (Test-Path $BuiltDll)) {
    throw "Built DLL not found: $BuiltDll. Run .\scripts\build_plugin.ps1 first."
}

Copy-Item -Force $BuiltDll $TargetDll
if (-not (Test-Path $ModsDir)) {
    New-Item -ItemType Directory -Path $ModsDir | Out-Null
}

Write-Host "[LeftAliveMod] Deployed: $TargetDll" -ForegroundColor Green
Write-Host "[LeftAliveMod] Mods dir: $ModsDir" -ForegroundColor Cyan
Write-Host "[LeftAliveMod] Launch LEFT ALIVE via Steam, press F8 in-game, and check $TargetLog" -ForegroundColor Cyan
