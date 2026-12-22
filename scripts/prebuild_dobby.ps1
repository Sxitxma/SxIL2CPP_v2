<#
.SYNOPSIS
    Prebuild static Dobby (libdobby.a) per Android ABI into a cache directory
    for SxIL2CPP_v2's SX_DOBBY_PREBUILT_DIR fast-path.

.DESCRIPTION
    Builds third_party/dobby's dobby_static target for each requested Android
    ABI (arm64-v8a, armeabi-v7a, x86_64, x86) using the Android NDK CMake
    toolchain and copies outputs to <OutDir>\<ABI>\libdobby.a.

.EXAMPLE
    .\scripts\prebuild_dobby.ps1 -Abis arm64-v8a,armeabi-v7a,x86_64 -OutDir .\dobby_prebuilt
    cmake -DSX_DOBBY_PREBUILT_DIR="$PWD\dobby_prebuilt" ...
#>

[CmdletBinding()]
param(
    [string[]]$Abis = @("arm64-v8a", "armeabi-v7a", "x86_64"),
    [string]$OutDir = "",
    [string]$AndroidNdk = "",
    [int]$AndroidApi = 24,
    [ValidateSet("Release", "Debug")]
    [string]$BuildType = "Release",
    [string]$CmakeExe = "cmake",
    [string]$Generator = ""
)

$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$DobbySrc = Join-Path $RepoRoot "third_party\dobby"

if (-not (Test-Path (Join-Path $DobbySrc "CMakeLists.txt"))) {
    throw "Vendored Dobby not found at: $DobbySrc"
}

if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path $RepoRoot "dobby_prebuilt"
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path

if ([string]::IsNullOrWhiteSpace($AndroidNdk)) {
    $AndroidNdk = @(
        $env:ANDROID_NDK_HOME,
        $env:ANDROID_NDK_ROOT,
        $env:ANDROID_NDK_LATEST_HOME
    ) | Where-Object { -not [string]::IsNullOrWhiteSpace($_) } | Select-Object -First 1
}

if ([string]::IsNullOrWhiteSpace($AndroidNdk)) {
    throw "Android NDK not found. Set ANDROID_NDK_HOME / ANDROID_NDK_ROOT or pass -AndroidNdk <path>."
}

$Toolchain = Join-Path $AndroidNdk "build\cmake\android.toolchain.cmake"
if (-not (Test-Path $Toolchain)) {
    throw "Android NDK CMake toolchain not found at: $Toolchain"
}

$GenArgs = @()
if (-not [string]::IsNullOrWhiteSpace($Generator)) {
    $GenArgs += @("-G", $Generator)
} elseif (Get-Command ninja -ErrorAction SilentlyContinue) {
    $GenArgs += @("-G", "Ninja")
} else {
    $NdkMake = Join-Path $AndroidNdk "prebuilt\windows-x86_64\bin\make.exe"
    if (Test-Path $NdkMake) {
        $GenArgs += @("-G", "Unix Makefiles", "-DCMAKE_MAKE_PROGRAM=$NdkMake")
    }
}

$TmpRoot = Join-Path ([System.IO.Path]::GetTempPath()) ("sx_prebuild_dobby_" + [System.Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force -Path $TmpRoot | Out-Null

try {
    foreach ($Abi in $Abis) {
        Write-Host "==> Building static libdobby.a for Android ($Abi, android-$AndroidApi)..."
        $BuildDir = Join-Path $TmpRoot "android-$Abi"

        $ConfigureArgs = @(
            "-S", $DobbySrc,
            "-B", $BuildDir
        ) + $GenArgs + @(
            "-DCMAKE_TOOLCHAIN_FILE=$Toolchain",
            "-DANDROID_ABI=$Abi",
            "-DANDROID_PLATFORM=android-$AndroidApi",
            "-DANDROID_STL=c++_static",
            "-DCMAKE_BUILD_TYPE=$BuildType",
            "-DCMAKE_POSITION_INDEPENDENT_CODE=ON",
            "-DDOBBY_DEBUG=OFF",
            "-DDOBBY_BUILD_EXAMPLE=OFF",
            "-DDOBBY_BUILD_TEST=OFF"
        )

        & $CmakeExe @ConfigureArgs
        if ($LASTEXITCODE -ne 0) {
            throw "CMake configure failed for ABI '$Abi' (exit code $LASTEXITCODE)."
        }

        & $CmakeExe --build $BuildDir --target dobby_static --parallel
        if ($LASTEXITCODE -ne 0) {
            throw "CMake build failed for ABI '$Abi' (exit code $LASTEXITCODE)."
        }

        $BuiltLib = Join-Path $BuildDir "libdobby.a"
        if (-not (Test-Path $BuiltLib)) {
            throw "Expected archive not found: $BuiltLib"
        }

        $AbiOutDir = Join-Path $OutDir $Abi
        New-Item -ItemType Directory -Force -Path $AbiOutDir | Out-Null
        Copy-Item -Force -Path $BuiltLib -Destination (Join-Path $AbiOutDir "libdobby.a")
        Write-Host "    Installed: $(Join-Path $AbiOutDir 'libdobby.a')"
    }
} finally {
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue $TmpRoot
}

Write-Host ""
Write-Host "Done! Pass to CMake:"
Write-Host "  -DSX_DOBBY_PREBUILT_DIR=`"$OutDir`""
Write-Host "Or to ndk-build:"
Write-Host "  SX_DOBBY_PREBUILT_DIR=`"$OutDir`""
