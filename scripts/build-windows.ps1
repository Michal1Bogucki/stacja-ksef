<#
.SYNOPSIS
    Builds and packages Stacja KSeF BETA (ksefstation.exe) + Polish Windows 11 Installer.

.DESCRIPTION
    Configures CMake with Qt 6 + OpenSSL, builds Release binaries, runs the
    automated offscreen Qt test suite, deploys Qt6 + QML + OpenSSL DLLs via
    windeployqt, creates a portable ZIP archive, and builds the native Polish
    Windows 11 Inno Setup installer.

.EXAMPLE
    .\scripts\build-windows.ps1 -QtDir "C:\Qt\6.8.3\msvc2022_64" -OpenSslRoot "C:\Qt\Tools\OpenSSLv3\Win_x64"
#>
param(
    [string]$QtDir = $(if ($env:QT_ROOT_DIR) { $env:QT_ROOT_DIR } else { $env:Qt6_DIR }),
    [string]$OpenSslRoot = $env:OPENSSL_ROOT_DIR,
    [string]$BuildDir = "build-win64",
    [string]$DistDir = "dist\KSeFStation-Windows11-x64",
    [switch]$SkipTests,
    [switch]$SkipInstaller
)

$ErrorActionPreference = "Stop"
$PSNativeCommandUseErrorActionPreference = $true

function Assert-LastExit([string]$Step) {
    if ($LASTEXITCODE -ne 0) {
        throw "$Step failed with exit code $LASTEXITCODE"
    }
}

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
Assert-LastExit "CMake configure"

Write-Host "==> Building ksefstation (Release)..." -ForegroundColor Cyan
cmake --build $BuildDir --config Release --parallel
Assert-LastExit "CMake build"

if (-not $SkipTests) {
    Write-Host "==> Running automated tests offscreen..." -ForegroundColor Cyan
    $env:QT_QPA_PLATFORM = "offscreen"
    ctest --test-dir $BuildDir -C Release --output-on-failure
    Assert-LastExit "CTest"
}

Write-Host "==> Installing to $DistDir..." -ForegroundColor Cyan
if (Test-Path $DistDir) { Remove-Item -Recurse -Force $DistDir }
cmake --install $BuildDir --config Release --prefix $DistDir
Assert-LastExit "CMake install"

$windeployqt = if ($QtDir -and (Test-Path "$QtDir\bin\windeployqt.exe")) {
    "$QtDir\bin\windeployqt.exe"
} else {
    "windeployqt.exe"
}

Write-Host "==> Bundling Qt6 & QML runtime with windeployqt..." -ForegroundColor Cyan
& $windeployqt --release --qmldir src --no-translations "$DistDir\ksefstation.exe"
Assert-LastExit "windeployqt"

if ($OpenSslRoot) {
    foreach ($dll in @("libcrypto-3-x64.dll", "libssl-3-x64.dll")) {
        foreach ($sub in @("bin", ".")) {
            $srcDll = Join-Path (Join-Path $OpenSslRoot $sub) $dll
            if (Test-Path $srcDll) {
                Copy-Item $srcDll -Destination $DistDir -Force
                break
            }
        }
    }
}

$zipPath = "$DistDir.zip"
if (Test-Path $zipPath) { Remove-Item -Force $zipPath }
Compress-Archive -Path "$DistDir\*" -DestinationPath $zipPath
Write-Host "==> Portable ZIP created: $zipPath" -ForegroundColor Green

if (-not $SkipInstaller) {
    $isccCandidates = @(
        (Get-Command "ISCC.exe" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source),
        "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
        "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
        "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe"
    ) | Where-Object { $_ -and (Test-Path $_) }

    $iscc = $isccCandidates | Select-Object -First 1
    if ($iscc) {
        Write-Host "==> Building Polish Windows 11 Installer with Inno Setup..." -ForegroundColor Cyan
        & $iscc "installer\ksefstation.iss"
        Assert-LastExit "Inno Setup"
        Write-Host "==> Installer created in dist\" -ForegroundColor Green
    } else {
        Write-Warning "Inno Setup 6 (ISCC.exe) not found. Install Inno Setup 6 to build the .exe installer, or use the portable ZIP."
    }
}
