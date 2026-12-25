param(
    [ValidateSet("Debug", "Release")]
    [string]$Config = "Release",
    [string]$QtPrefix = "C:\Qt\6.8.3\msvc2022_64",
    [switch]$RunTests
)

$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $repoRoot "build\$Config"

$vsRoot = "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
$vcvars = Join-Path $vsRoot "VC\Auxiliary\Build\vcvars64.bat"
$cmakeExe = Join-Path $vsRoot "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
$ninjaExe = Join-Path $vsRoot "Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
$ctestExe = Join-Path $vsRoot "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe"

if (-not (Test-Path $vcvars)) { throw "vcvars64.bat not found at $vcvars" }
if (-not (Test-Path $cmakeExe)) { throw "cmake.exe not found at $cmakeExe" }
if (-not (Test-Path $ninjaExe)) { throw "ninja.exe not found at $ninjaExe" }

if (-not (Test-Path $QtPrefix)) {
    # Auto-detect newest Qt 6.8.* msvc2022_64 installation under C:\Qt
    $candidate = Get-ChildItem "C:\Qt" -Directory -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -match "^6\.\d+\.\d+$" } |
        Sort-Object Name -Descending |
        ForEach-Object { Join-Path $_.FullName "msvc2022_64" } |
        Where-Object { Test-Path $_ } |
        Select-Object -First 1
    if ($candidate) {
        $QtPrefix = $candidate
    } else {
        throw "Qt 6 MSVC 2022 x64 not found at $QtPrefix or under C:\Qt"
    }
}

Write-Host "Using Qt6 prefix: $QtPrefix" -ForegroundColor Cyan
Write-Host "Build config: $Config -> $buildDir" -ForegroundColor Cyan

$qtBin = Join-Path $QtPrefix "bin"
$tempBat = Join-Path $env:TEMP ("quickview_build_" + [guid]::NewGuid().ToString("N") + ".cmd")
try {
    $batLines = @(
        "@echo off",
        "call `"$vcvars`" >nul",
        "if errorlevel 1 exit /b %errorlevel%",
        "set `"PATH=$qtBin;%PATH%`"",
        "`"$cmakeExe`" -S `"$repoRoot`" -B `"$buildDir`" -G Ninja -DCMAKE_MAKE_PROGRAM=`"$ninjaExe`" -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl -DCMAKE_BUILD_TYPE=$Config -DCMAKE_PREFIX_PATH=`"$QtPrefix`" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
        "if errorlevel 1 exit /b %errorlevel%",
        "`"$cmakeExe`" --build `"$buildDir`" --parallel",
        "if errorlevel 1 exit /b %errorlevel%"
    )
    if ($RunTests) {
        $batLines += "`"$ctestExe`" --test-dir `"$buildDir`" --output-on-failure"
        $batLines += "if errorlevel 1 exit /b %errorlevel%"
    }
    Set-Content -Path $tempBat -Value ($batLines -join "`r`n") -Encoding ASCII
    cmd /c "`"$tempBat`""
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }
} finally {
    if (Test-Path $tempBat) { Remove-Item -Force $tempBat -ErrorAction SilentlyContinue }
}

Write-Host "Build succeeded: $(Join-Path $buildDir 'bin\QuickView.exe')" -ForegroundColor Green
