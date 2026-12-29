<#
.SYNOPSIS
    Builds and packages Stacja KSeF (ksefstation.exe) for Windows 11 (x64).

.DESCRIPTION
    Configures CMake with Qt 6 + OpenSSL, builds Release binaries, runs the
    automated offscreen Qt test suite, deploys Qt6 + QML + OpenSSL DLLs via
    windeployqt, and creates a standalone portable ZIP archive for Windows 11.

.EXAMPLE
    .\scripts\build-windows.ps1 -QtDir "C:\Qt\6.8.3\msvc2022_64" -OpenSslRoot "C:\Program Files\OpenSSL-Win64"
#>
param(
    [string]$QtDir = $env:Qt6_DIR,
    [string]$OpenSslRoot = $env:OPENSSL_ROOT_DIR,
    [string]$BuildDir = "build-win64",
    [string]$DistDir = "dist\KSeFStation-Windows11-x64",
    [switch]$SkipTests
)

$ErrorActionPreference = "Stop"

$cmakeArgs = @(
    "-S", ".",
    "-B", $BuildDir,
    "-DCMAKE_BUILD_TYPE=Release"
)

if ($QtDir) {
    $cmakeArgs += "-DCMAKE_PREFIX_PATH=$QtDir"
}
if ($OpenSslRoot) {
    $cmakeArgs += "-DOPENSSL_ROOT_DIR=$OpenSslRoot"
}

Write-Host "==> Configuring CMake for Windows 11..." -ForegroundColor Cyan
cmake @cmakeArgs

Write-Host "==> Building ksefstation (Release)..." -ForegroundColor Cyan
cmake --build $BuildDir --config Release --parallel

if (-not $SkipTests) {
    Write-Host "==> Running automated tests offscreen..." -ForegroundColor Cyan
    $env:QT_QPA_PLATFORM = "offscreen"
    ctest --test-dir $BuildDir -C Release --output-on-failure
}

Write-Host "==> Installing to $DistDir..." -ForegroundColor Cyan
if (Test-Path $DistDir) { Remove-Item -Recurse -Force $DistDir }
cmake --install $BuildDir --config Release --prefix $DistDir

$windeployqt = if ($QtDir -and (Test-Path "$QtDir\bin\windeployqt.exe")) {
    "$QtDir\bin\windeployqt.exe"
} else {
    "windeployqt.exe"
}

Write-Host "==> Bundling Qt6 & QML runtime with windeployqt..." -ForegroundColor Cyan
& $windeployqt --release --qmldir src --no-translations "$DistDir\ksefstation.exe"

if ($OpenSslRoot) {
    foreach ($dll in @("libcrypto-3-x64.dll", "libssl-3-x64.dll")) {
        $srcDll = Join-Path "$OpenSslRoot\bin" $dll
        if (Test-Path $srcDll) {
            Copy-Item $srcDll -Destination $DistDir -Force
        }
    }
}

$zipPath = "$DistDir.zip"
if (Test-Path $zipPath) { Remove-Item -Force $zipPath }
Compress-Archive -Path "$DistDir\*" -DestinationPath $zipPath

Write-Host "==> Done! Portable Windows 11 bundle created at: $zipPath" -ForegroundColor Green
