param(
    [switch]$SkipTests,
    [switch]$NoRelaunch
)

$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $PSScriptRoot
$installer = Join-Path $repoRoot "dist\QuickGlance-Setup-1.0.0-x64.exe"

# 1. Build Release and run tests
$buildArgs = @{ Config = "Release" }
if (-not $SkipTests) {
    $buildArgs["RunTests"] = $true
}
Write-Host "[1/4] Building Release..." -ForegroundColor Cyan
& (Join-Path $PSScriptRoot "build.ps1") @buildArgs
if ($LASTEXITCODE -ne 0) {
    throw "Build or tests failed."
}

# 2. Stop any running QuickGlance instance so packaging's clean-PATH smoke test won't forward & exit 0
Write-Host "[2/4] Stopping running QuickGlance (if any) and packaging installer..." -ForegroundColor Cyan
$running = Get-Process QuickGlance -ErrorAction SilentlyContinue
if ($running) {
    $running | Stop-Process -Force
    Start-Sleep -Milliseconds 500
}

& (Join-Path $PSScriptRoot "package.ps1") -SkipBuild
if ($LASTEXITCODE -ne 0) {
    throw "Packaging failed."
}

if (-not (Test-Path $installer)) {
    throw "Installer not found at $installer"
}

# 3. Upgrade existing installation in place (settings and preferences are preserved)
Write-Host "[3/4] Installing update in place..." -ForegroundColor Cyan
$proc = Start-Process -FilePath $installer `
    -ArgumentList '/VERYSILENT /SUPPRESSMSGBOXES /CLOSEAPPLICATIONS /TASKS="autostart,openwith"' `
    -Wait -PassThru
if ($proc.ExitCode -ne 0) {
    throw "Silent installer upgrade failed with exit code $($proc.ExitCode)"
}

# 4. Relaunch quietly in the system tray
$exeCandidates = @(
    "$env:LOCALAPPDATA\Programs\QuickGlance\QuickGlance.exe",
    "C:\Program Files\QuickGlance\QuickGlance.exe"
)
$installedExe = $exeCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $installedExe) {
    throw "Could not locate installed QuickGlance.exe after upgrade."
}

if (-not $NoRelaunch) {
    Write-Host "[4/4] Relaunching $installedExe in system tray..." -ForegroundColor Cyan
    Start-Process -FilePath $installedExe -ArgumentList "--tray"
    Start-Sleep -Milliseconds 900
}

Write-Host "QuickGlance updated cleanly: $installedExe" -ForegroundColor Green
