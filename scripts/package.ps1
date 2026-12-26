param(
    [string]$QtPrefix = "C:\Qt\6.8.3\msvc2022_64",
    [string]$VcpkgInstalled = "C:\vcpkg_qv\installed\x64-windows",
    [switch]$SkipBuild,
    [switch]$SkipTests,
    [switch]$SkipInstaller
)

$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $PSScriptRoot
$releaseBin = Join-Path $repoRoot "build\Release\bin"
$distRoot = Join-Path $repoRoot "dist"
$stageDir = Join-Path $distRoot "QuickGlance"
$windeployqt = Join-Path $QtPrefix "bin\windeployqt.exe"
$issPath = Join-Path $repoRoot "installer\QuickGlance.iss"

# Ensure icon exists
$icoPath = Join-Path $repoRoot "src\app\quickview.ico"
if (-not (Test-Path $icoPath)) {
    & (Join-Path $PSScriptRoot "generate_icon.ps1") -OutputPath $icoPath
}

if (-not $SkipBuild) {
    $buildArgs = @{
        Config = "Release"
        QtPrefix = $QtPrefix
        VcpkgInstalled = $VcpkgInstalled
    }
    if (-not $SkipTests) {
        $buildArgs["RunTests"] = $true
    }
    & (Join-Path $PSScriptRoot "build.ps1") @buildArgs
    if ($LASTEXITCODE -ne 0) {
        throw "Release build or tests failed."
    }
}

$exeSrc = Join-Path $releaseBin "QuickGlance.exe"
if (-not (Test-Path $exeSrc)) { throw "QuickGlance.exe not found at $exeSrc" }
if (-not (Test-Path $windeployqt)) { throw "windeployqt.exe not found at $windeployqt" }

Write-Host "Staging standalone bundle -> $stageDir" -ForegroundColor Cyan
if (Test-Path $stageDir) {
    Remove-Item -Recurse -Force $stageDir
}
New-Item -ItemType Directory -Force -Path $stageDir | Out-Null

# Copy executable + MuPDF vcpkg runtime DLLs
Copy-Item -Path $exeSrc -Destination $stageDir -Force
$vcpkgBin = Join-Path $VcpkgInstalled "bin"
if (Test-Path $vcpkgBin) {
    Copy-Item -Path (Join-Path $vcpkgBin "*.dll") -Destination $stageDir -Force
}

# Run windeployqt for Release deployment (including Qt Multimedia, Image Formats, Network, Widgets, FFmpeg DLLs)
Write-Host "Running windeployqt..." -ForegroundColor Cyan
& $windeployqt `
    --release `
    --no-translations `
    --no-opengl-sw `
    --compiler-runtime `
    --dir $stageDir `
    (Join-Path $stageDir "QuickGlance.exe")
if ($LASTEXITCODE -ne 0) {
    throw "windeployqt failed with exit code $LASTEXITCODE"
}

# Ensure MSVC 2022 CRT runtime DLLs are present so a clean PC without VC++ Redistributable still runs.
$crtDirs = Get-ChildItem "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Redist\MSVC" -Recurse -Filter "Microsoft.VC143.CRT" -ErrorAction SilentlyContinue
if ($crtDirs) {
    $x64Crt = $crtDirs | Where-Object { $_.FullName -match "\\x64\\" -and $_.FullName -notmatch "onecore" } | Select-Object -First 1
    if ($x64Crt) {
        Write-Host "Copying MSVC CRT DLLs from $($x64Crt.FullName)" -ForegroundColor Cyan
        Copy-Item -Path (Join-Path $x64Crt.FullName "*.dll") -Destination $stageDir -Force
    }
}

# Ensure FFmpeg DLLs and multimedia / imageformats plugins are explicitly present
$qtBin = Join-Path $QtPrefix "bin"
$qtPlugins = Join-Path $QtPrefix "plugins"

foreach ($ffDll in @("avcodec-61.dll", "avformat-61.dll", "avutil-59.dll", "swresample-5.dll", "swscale-8.dll")) {
    $dst = Join-Path $stageDir $ffDll
    $src = Join-Path $qtBin $ffDll
    if (-not (Test-Path $dst) -and (Test-Path $src)) {
        Copy-Item -Path $src -Destination $stageDir -Force
    }
}

foreach ($sub in @("imageformats", "multimedia")) {
    $srcDir = Join-Path $qtPlugins $sub
    $dstDir = Join-Path $stageDir $sub
    if (Test-Path $srcDir) {
        New-Item -ItemType Directory -Force -Path $dstDir | Out-Null
        Get-ChildItem $srcDir -Filter "*.dll" | Where-Object { $_.Name -notmatch "d\.dll$" } | ForEach-Object {
            Copy-Item -Path $_.FullName -Destination $dstDir -Force
        }
    }
}

# Verify critical files exist in staged bundle
$required = @(
    "QuickGlance.exe",
    "Qt6Core.dll",
    "Qt6Gui.dll",
    "Qt6Widgets.dll",
    "Qt6Network.dll",
    "Qt6Multimedia.dll",
    "Qt6MultimediaWidgets.dll",
    "platforms\qwindows.dll",
    "imageformats\qjpeg.dll",
    "imageformats\qwebp.dll",
    "imageformats\qtiff.dll",
    "multimedia\ffmpegmediaplugin.dll",
    "avcodec-61.dll",
    "avformat-61.dll",
    "freetype.dll",
    "harfbuzz.dll",
    "libz.dll",
    "vcruntime140.dll",
    "vcruntime140_1.dll",
    "msvcp140.dll"
)
$missing = @()
foreach ($rel in $required) {
    if (-not (Test-Path (Join-Path $stageDir $rel))) {
        $missing += $rel
    }
}
if ($missing.Count -gt 0) {
    throw "Missing required files in staged bundle:`n  - $($missing -join "`n  - ")"
}

# Clean-PATH standalone launch smoke test (no Qt, no vcpkg, no VS, no MinGW on PATH)
Write-Host "Running clean-PATH standalone smoke test..." -ForegroundColor Cyan
$oldPath = $env:PATH
try {
    $env:PATH = "C:\Windows\System32;C:\Windows"
    $stagedExe = Join-Path $stageDir "QuickGlance.exe"
    $proc = Start-Process -FilePath $stagedExe -PassThru
    Start-Sleep -Milliseconds 1500
    if ($proc.HasExited) {
        throw "Standalone QuickGlance.exe exited prematurely with code $($proc.ExitCode)!"
    }
    $proc.Kill()
    $proc.WaitForExit()
    Write-Host "Clean-PATH smoke test passed!" -ForegroundColor Green
} finally {
    $env:PATH = $oldPath
}

$bundleSizeMb = [math]::Round(((Get-ChildItem $stageDir -Recurse -File | Measure-Object -Property Length -Sum).Sum / 1MB), 1)
Write-Host "Staged bundle ready: $stageDir ($bundleSizeMb MB)" -ForegroundColor Green

if ($SkipInstaller) {
    exit 0
}

# Find Inno Setup compiler (ISCC.exe)
$isccCandidates = @(
    "C:\Program Files (x86)\Inno Setup 6\ISCC.exe",
    "C:\Program Files\Inno Setup 6\ISCC.exe",
    "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
)
$iscc = $isccCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) {
    $cmd = Get-Command iscc -ErrorAction SilentlyContinue
    if ($cmd) { $iscc = $cmd.Source }
}
if (-not $iscc) {
    throw "Inno Setup 6 (ISCC.exe) not found. Install JRSoftware.InnoSetup or pass -SkipInstaller."
}

Write-Host "Compiling installer with $iscc..." -ForegroundColor Cyan
& $iscc $issPath
if ($LASTEXITCODE -ne 0) {
    throw "Inno Setup compilation failed with exit code $LASTEXITCODE"
}

$installerExe = Join-Path $distRoot "QuickGlance-Setup-1.0.0-x64.exe"
if (Test-Path $installerExe) {
    $instMb = [math]::Round(((Get-Item $installerExe).Length / 1MB), 1)
    Write-Host "Installer created: $installerExe ($instMb MB)" -ForegroundColor Green
}
