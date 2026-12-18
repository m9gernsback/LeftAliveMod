param(
    [string]$GameBinDir = "E:\SteamLibrary\steamapps\common\LEFT ALIVE\game\bin\win",
    [ValidateSet("Release", "Debug")]
    [string]$Config = "Release",
    [switch]$Uninstall,
    [switch]$SkipM2Patch
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
$BuiltDll = Join-Path $RepoRoot "build\plugin\$Config\version.dll"
$TargetDll = Join-Path $GameBinDir "version.dll"
$TargetLog = Join-Path $GameBinDir "LeftAliveMod.log"
$ModsDir   = Join-Path $GameBinDir "mods"
$ModPatch  = Join-Path $ModsDir "GxArchivedFile004.mod.dat"

if (-not (Test-Path $GameBinDir)) {
    throw "Game bin directory not found: $GameBinDir"
}

if ($Uninstall) {
    foreach ($f in @($TargetDll, $TargetLog, $ModPatch, (Join-Path $ModsDir "wave_state.txt"), (Join-Path $ModsDir "wave_cmd.txt"))) {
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

if (-not $SkipM2Patch) {
    $GameResDir = [System.IO.Path]::GetFullPath((Join-Path $GameBinDir "..\..\resource\masterWin64"))
    Write-Host "[LeftAliveMod] Building M4 Wave Skirmish GDAT override archive (all 16 chapters) -> $ModPatch..." -ForegroundColor Cyan
    & python (Join-Path $RepoRoot "tools\build_m2_patch.py") --game-res $GameResDir --output $ModPatch
    if ($LASTEXITCODE -ne 0) {
        throw "build_m2_patch.py failed with exit code $LASTEXITCODE"
    }
}

Write-Host "[LeftAliveMod] Deployed: $TargetDll" -ForegroundColor Green
Write-Host "[LeftAliveMod] Mods dir: $ModsDir" -ForegroundColor Cyan
Write-Host "[LeftAliveMod] Launch LEFT ALIVE via Steam: F8 Hangar & Wave Mode | F9 Resupply Mech | F10 Next Wave | F11 Restart Wave 1." -ForegroundColor Cyan
