param(
    [string]$InstallDir = "$PSScriptRoot\..\build\luajit-2.0"
)

$ErrorActionPreference = "Stop"

$InstallDir = [System.IO.Path]::GetFullPath($InstallDir)
$LuajitExe = Join-Path $InstallDir "src\luajit.exe"

if (Test-Path $LuajitExe) {
    Write-Host "[OK] LuaJIT 2.0 already built at: $LuajitExe"
    & $LuajitExe -v
    exit 0
}

if (-not (Test-Path $InstallDir)) {
    Write-Host "[1/2] Cloning official LuaJIT v2.0 branch to $InstallDir ..."
    git clone --depth 1 --branch v2.0 https://github.com/LuaJIT/LuaJIT.git $InstallDir
}

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vcvars = $null
if (Test-Path $vswhere) {
    $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($vsPath) {
        $cand = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"
        if (Test-Path $cand) { $vcvars = $cand }
    }
}
if (-not $vcvars) {
    $fallbacks = @(
        "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat",
        "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat",
        "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat",
        "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
    )
    foreach ($f in $fallbacks) {
        if (Test-Path $f) { $vcvars = $f; break }
    }
}
if (-not $vcvars) {
    throw "Unable to locate VS2022 vcvars64.bat"
}

Write-Host "[2/2] Building LuaJIT 2.0 (x64) via msvcbuild.bat ..."
cmd /c "`"$vcvars`" && cd /d `"$InstallDir\src`" && msvcbuild.bat"
if (-not (Test-Path $LuajitExe)) {
    throw "LuaJIT build failed: $LuajitExe not found"
}

Write-Host "[OK] Built LuaJIT 2.0:"
& $LuajitExe -v
