# Android Setup Guide (Root, Non-Root, Multi-ABI & Emulators)

Build, package, load, and debug a `SxIL2CPP_v2` C++20 `.so` mod for **Android phones** (stock Non-Root or Rooted) and **PC emulators** (**BlueStacks**, **MuMu**, **LDPlayer**, **Nox**, **AVD**, **WSA**). Vendored static **Dobby** (`third_party/dobby/`) links right into your `.so`, targeting `libil2cpp.so` with zero extra runtime libraries.

> [!NOTE]
> **Other docs:** [Platforms Overview](../Platforms.md) · [Getting Started](../GettingStarted.md) · [Hooking](../Hooking.md) · [DevBridge & Tooling](../DevBridgeAndTooling.md) · **Other OS:** [Windows](Windows.md) · [Linux](Linux.md) · [iOS](iOS.md)

---

## 1. Root vs Non-Root & Supported ABIs

**Why Non-Root works out of the box:** Once your `.so` is loaded inside the game process (e.g., via `System.loadLibrary`), hooking needs **zero root**:

- **In-process memory edits need no root:** Static Dobby, `Sx::Memory::Patch`, and `Sx::Watch` page traps use `mprotect` on the game's own memory — never `ptrace` or `su`.
- **Self-contained `.so`:** Static `libdobby.a` + `c++_static` means zero missing shared `.so` dependencies.
- **Zero-JNI writable paths:** `Sx::Platform::Paths::WritableDir()` reads `/proc/self/cmdline` to find `/data/data/<pkg>/files` with no JNI or storage permissions.
- **Split-APK & seccomp safe:** `DynLib` handles `base.apk!/lib/arm64-v8a/libil2cpp.so` automatically, and `SafeMem` handles strict Android seccomp + `libsigchain`.

| Android ABI | CPU | Where It's Used | Notes |
| --- | --- | --- | --- |
| **`arm64-v8a`** | 64-bit ARM | Most modern phones & 64-bit Play Store games; BlueStacks/MuMu ARM translation | **Primary target.** Full static Dobby, `SmartRouter`, `Dumper`, `DevBridge`. |
| **`armeabi-v7a`** | 32-bit ARM | Older phones, 32-bit APKs, 32-bit emulator instances | Full Dobby support. Thumb bit (`addr \| 1`) handled automatically by `Sx::Hook` & `StripThumbBit`. |
| **`x86_64`** | 64-bit x86 | Emulators/Chromebooks running **native `x86_64` APKs only** | Only use if the APK actually ships `lib/x86_64/libil2cpp.so`! |
| **`x86`** *(rare)* | 32-bit x86 | Older 32-bit x86 emulator APKs | Full source-built `dobby_static` & `SxIL2CPP_v2` support (`SX_ARCH_X86`). |

---

## 2. Check Your Game's Real ABI First (Phones & Emulators!)

Building the wrong ABI is the **#1 beginner mistake** on Android. Always check which `lib/<abi>/libil2cpp.so` your game actually runs before building.

**1. Check the `.apk` / `.xapk` file on your PC:**

```bash
# Linux / macOS (Bash)
unzip -l game.apk | grep libil2cpp.so
# Split bundle (.xapk / .apks): unzip -l game.xapk, then check the ABI split apk
```

```powershell
# Windows PowerShell (uses built-in tar.exe)
tar -tf game.apk | Select-String "libil2cpp.so"
```

**2. Or check an already-installed game over ADB:**

```bash
adb shell pm path com.company.game
# Seeing "split_config.arm64_v8a.apk" immediately tells you it's arm64-v8a!

# 100% live runtime check (root or debuggable run-as):
adb shell "cat /proc/$(pidof com.company.game)/maps | grep -E 'libil2cpp|libhoudini|libndk_translation'"
```

> [!WARNING]
> **Emulator Native Bridge Trap (BlueStacks, MuMu, LDPlayer, Nox, AVD, WSA):**
> Your PC CPU is `x86_64`, so emulators use an **ARM Native Bridge** (`libhoudini` or `libndk_translation`) to run ARM Play Store games. A single process **cannot** mix `x86_64` and ARM `.so` files!

| What Your Game APK Ships | How the Emulator Runs It | ABI You MUST Build |
| --- | --- | --- |
| `lib/x86_64/libil2cpp.so` | Native `x86_64` | **`x86_64`** |
| Only `lib/arm64-v8a/libil2cpp.so` *(most Play Store games)* | Translated via `libhoudini` / `libndk_translation` | **`arm64-v8a`** — **NOT `x86_64`!** |
| Only `lib/armeabi-v7a/libil2cpp.so` | 32-bit ARM translation | **`armeabi-v7a`** — **NOT `x86`!** |

Always log `Sx::Platform::Env::DiagnoseAbiMismatch()` at startup to catch translation mismatches immediately.

---

## 3. Prerequisites

You need **Android NDK r25c+** (r26 or r27 recommended for C++20), **CMake 3.22+**, and **Android SDK Platform-Tools** (`adb`). Install them via **Android Studio → Settings → Android SDK → SDK Tools** (`NDK (Side by side)`, `CMake`, `Platform-Tools`), or standalone.

Set and verify your environment:

```powershell
# Windows PowerShell (adjust NDK version folder)
$env:ANDROID_NDK_HOME = "$env:LOCALAPPDATA\Android\Sdk\ndk\26.3.11579264"
$env:PATH += ";$env:LOCALAPPDATA\Android\Sdk\platform-tools;$env:ANDROID_NDK_HOME"
cmake --version; ndk-build --version; adb devices
```

```bash
# Linux / macOS Bash (adjust NDK version folder)
export ANDROID_NDK_HOME="$HOME/Android/Sdk/ndk/26.3.11579264"
export PATH="$HOME/Android/Sdk/platform-tools:$ANDROID_NDK_HOME:$PATH"
cmake --version && ndk-build --version && adb devices
```

---

## 4. Method A: Android Studio (Gradle + CMake — Recommended)

CMake compiles vendored static `dobby_static` (`third_party/dobby/`) directly from source across **all 4 Android ABIs** (`arm64-v8a`, `armeabi-v7a`, `x86_64`, `x86`) — no prebuild scripts or binary `.a` blobs needed. CMake enables `-fexceptions` by default on Android, and the entire `SxIL2CPP_v2` library also compiles cleanly if your project passes `-fno-exceptions` (`-fno-exceptions -fno-rtti`).

Drop `SxIL2CPP_v2/` inside `app/src/main/cpp/` next to `CMakeLists.txt` and `entry.cpp`.

> [!IMPORTANT]
> Always pass **`-DANDROID_STL=c++_static`**. Most Unity APKs do not ship `libc++_shared.so`, so using `c++_shared` causes `dlopen failed: library "libc++_shared.so" not found` on launch.

**`app/build.gradle`** (Groovy — for Kotlin DSL `build.gradle.kts`, use `abiFilters += listOf(...)` and `arguments += listOf(...)`):

```groovy
android {
    namespace 'com.example.mymod'
    compileSdk 34
    defaultConfig {
        minSdk 24; targetSdk 34
        ndk {
            // Keep all needed ABIs (all 4: 'arm64-v8a', 'armeabi-v7a', 'x86_64', 'x86' build from source)
            abiFilters 'arm64-v8a', 'armeabi-v7a', 'x86_64'
        }
        externalNativeBuild {
            cmake {
                cppFlags "-std=c++20 -fexceptions -frtti"
                arguments "-DANDROID_STL=c++_static"
                // Optional fast-path: "-DSX_DOBBY_PREBUILT_DIR=${projectDir}/dobby_prebuilt"
            }
        }
    }
    externalNativeBuild {
        cmake { path file('src/main/cpp/CMakeLists.txt'); version '3.22.1' }
    }
}
```

**`app/src/main/cpp/CMakeLists.txt`:**

```cmake
cmake_minimum_required(VERSION 3.22.1)
project(mymod LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(SX_ENABLE_CRASHGUARD ON CACHE BOOL "" FORCE)
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(SX_ENABLE_DEVBRIDGE ON CACHE BOOL "" FORCE) # DEV ONLY - never ship in Release!
endif()

add_subdirectory(SxIL2CPP_v2)

add_library(mymod SHARED entry.cpp)
target_link_libraries(mymod PRIVATE SxIL2CPP::SxIL2CPP_v2 log android)
# Or lean build: target_link_libraries(mymod PRIVATE SxIL2CPP::Core SxIL2CPP::Hooks log android)
```

Build and collect your `.so`:

```bash
./gradlew assembleRelease     # Windows: .\gradlew.bat assembleRelease
# Output: app/build/intermediates/cmake/release/obj/<abi>/libmymod.so
```

---

## 5. Method B: `ndk-build` (`build/Android.mk` + `Application.mk`)

For standalone NDK builds without Gradle, use [`build/Android.mk`](../../build/Android.mk) and [`build/Application.mk`](../../build/Application.mk). Because Dobby uses CMake, prebuild `libdobby.a` once per ABI so `Android.mk` enables `SX_ENABLE_HOOKS=1` (without `SX_DOBBY_PREBUILT_DIR`, `SX_ENABLE_HOOKS` defaults to `0`, leaving `VTableHook`, reflection, and `Dumper` active).

**Step 1 — Prebuild `libdobby.a` once** ([`scripts/prebuild_dobby.ps1`](../../scripts/prebuild_dobby.ps1) / [`scripts/prebuild_dobby.sh`](../../scripts/prebuild_dobby.sh)):

```powershell
# Windows PowerShell
.\SxIL2CPP_v2\scripts\prebuild_dobby.ps1 -Abis arm64-v8a,armeabi-v7a,x86_64 -OutDir .\dobby_prebuilt -AndroidApi 24
```

```bash
# Linux / macOS Bash
./SxIL2CPP_v2/scripts/prebuild_dobby.sh --target android --abis "arm64-v8a armeabi-v7a x86_64" --api 24 --out ./dobby_prebuilt
```

**Step 2 — Put `jni/Android.mk` and `jni/Application.mk` in `MyNdkMod/jni/`:**

```makefile
# jni/Android.mk (set SX_DOBBY_PREBUILT_DIR and flags BEFORE including build/Android.mk)
LOCAL_PATH := $(call my-dir)

SX_DOBBY_PREBUILT_DIR := $(LOCAL_PATH)/../dobby_prebuilt
SX_ENABLE_DUMPER      ?= 1
SX_ENABLE_CRASHGUARD  ?= 1
SX_ENABLE_DEVBRIDGE   ?= 0

include $(LOCAL_PATH)/SxIL2CPP_v2/build/Android.mk

include $(CLEAR_VARS)
LOCAL_MODULE           := mymod
LOCAL_SRC_FILES        := entry.cpp
LOCAL_CPPFLAGS         := -std=c++20 -fexceptions -frtti
LOCAL_STATIC_LIBRARIES := SxIL2CPP_v2
LOCAL_LDLIBS           := -llog -ldl -landroid
include $(BUILD_SHARED_LIBRARY)
```

```makefile
# jni/Application.mk
APP_ABI      := arm64-v8a armeabi-v7a x86_64
APP_PLATFORM := android-24
APP_STL      := c++_static
APP_CPPFLAGS := -std=c++20 -fexceptions -frtti
APP_OPTIM    := release
```

Run `ndk-build -j8` from `MyNdkMod/` → outputs land in `libs/<abi>/libmymod.so`. `build/Android.mk` automatically exports `-std=c++20` and every `-DSX_ENABLE_*` flag via `LOCAL_EXPORT_CPPFLAGS` (plus `-llog -ldl` via `LOCAL_EXPORT_LDLIBS`), so your downstream module always sees the exact same feature toggles as `SxIL2CPP_v2`.

---

## 6. Manual `config.h` Override (Optional)

[`config.h`](../../config.h) detects Android and your CPU automatically. Override only for custom toolchains:

```cpp
#define SX_AUTO_DETECT_PLATFORM 0
#define SX_PLATFORM_ANDROID     1
#define SX_ARCH_ARM64           1   // Or SX_ARCH_ARM32 / SX_ARCH_X64 / SX_ARCH_X86
```

Always check with `#if SX_PLATFORM_ANDROID`, never `#ifdef`.

---

## 7. Minimal `JNI_OnLoad` Starter (`entry.cpp`)

**Never call blocking `Sx::Init()` inside `JNI_OnLoad`** — it stalls Android's loader thread before Unity loads `libil2cpp.so`. Call `Sx::InitAsync` and return `JNI_VERSION_1_6` right away.

```cpp
#include "./SxIL2CPP_v2/include.h"
#include <jni.h>

static Sx::Hook::SmartHookHandle g_hook;

using TakeDamageSig = void(Il2CppObject*, float, const MethodInfo*);
void OnTakeDamage(Sx::Hook::HookContext<TakeDamageSig>& ctx, Il2CppObject* self, float dmg, const MethodInfo* mi) {
    ctx.SkipOriginal();
    ctx.Original(self, dmg * 0.5f, mi);
}

void OnIl2CppReady(Sx::InitResult res, void*) {
    namespace Env = Sx::Platform::Env;
    SX_LOG_INFO("SxIL2CPP", "Env: %s | Dir: %s", Env::Summary().c_str(), Sx::Platform::Paths::WritableDir().c_str());
    if (auto warn = Env::DiagnoseAbiMismatch(); !warn.empty()) SX_LOG_WARN("SxIL2CPP", "%s", warn.c_str());
    if (res != Sx::InitResult::Ok && res != Sx::InitResult::AlreadyInitialized) return;

    (void)Sx::Unity::Lifecycle::Start();
#if SX_ENABLE_DEVBRIDGE
    (void)Sx::DevBridge::Start(); // listens on 127.0.0.1:9229 (use adb forward)
#endif
    if (auto cls = Sx::Image::AssemblyCSharp().Class("PlayerHealth")) {
        if (auto m = cls.Method("TakeDamage", 1))
            g_hook = Sx::Hook::SmartRouter::HookMethod<TakeDamageSig>(m, &OnTakeDamage);
    }
}

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM*, void*) {
    Sx::InitOptions opts{};
    opts.timeoutMs = 30000; // waits in background for libil2cpp.so (Split-APK safe)
    Sx::InitAsync(opts, &OnIl2CppReady, nullptr);
    return JNI_VERSION_1_6;
}
```

---

## 8. Loading, `logcat` & Pulling Dumps (Non-Root vs Root)

**Non-Root (repackaged APK — stock phones & emulators):**

1. Copy `libmymod.so` into the matching `unpacked/lib/<abi>/` folder inside the decoded APK (`apktool d game.apk -o unpacked`).
2. Load it in `UnityPlayerActivity` (Java: `static { System.loadLibrary("mymod"); }`, or in Smali `<clinit>`: `const-string v0, "mymod"` + `invoke-static {v0}, Ljava/lang/System;->loadLibrary(Ljava/lang/String;)V`).
3. Rebuild, **page-align** (required when `extractNativeLibs="false"`), sign, and install:

```bash
apktool b unpacked -o unsigned.apk
zipalign -p -f 4 unsigned.apk aligned.apk
apksigner sign --ks my-debug.keystore --out signed.apk aligned.apk
adb install -r signed.apk
```

**Root (Zygisk / Magisk / KernelSU / Injector):** Drop `libmymod.so` into your Zygisk module's `zygisk/<abi>.so` (or push to `/data/local/tmp/libmymod.so` with `chmod 755` and inject), then confirm with `adb shell su -c "grep -E 'libil2cpp|libmymod' /proc/\$(pidof com.company.game)/maps"`.

**Live logs & pulling dumps (works on both Non-Root & Root):**

```bash
# Watch live SxIL2CPP logs
adb logcat -c && adb logcat -s SxIL2CPP Init Hook

# Stream live explorer + dumps over USB (Debug build with SX_ENABLE_DEVBRIDGE=ON)
adb forward tcp:9229 tcp:9229
# Open http://127.0.0.1:9229 OR run the zero-pip CLI:
python3 SxIL2CPP_v2/tools/sx_cli.py connect 127.0.0.1:9229 --dump-out android_dump.json

# Or pull files saved to Paths::WritableDir() (/data/data/<pkg>/files):
adb exec-out run-as com.company.game cat files/sx_last_crash.txt > sx_last_crash.txt # Non-Root (debuggable APK)
adb shell su -c "cp /data/data/com.company.game/files/sx_last_crash.txt /data/local/tmp/" && adb pull /data/local/tmp/sx_last_crash.txt .
```

---

## 9. Troubleshooting

| Problem / Error | Cause | Fix |
| --- | --- | --- |
| `64-bit instead of 32-bit` or `EM_X86_64` vs `EM_AARCH64` on BlueStacks/MuMu/LDPlayer | Built `x86_64` for an ARM APK running under `libhoudini` / `libndk_translation`. | Match the APK's `libil2cpp.so` ABI ([Section 2](#2-check-your-games-real-abi-first-phones--emulators)) — usually `arm64-v8a`. Check `DiagnoseAbiMismatch()` in `logcat`. |
| `dlopen failed: library "libc++_shared.so" not found` | Linked with `c++_shared`, which the game APK doesn't ship. | Set `-DANDROID_STL=c++_static` (Gradle) or `APP_STL := c++_static` (`Application.mk`) and rebuild. |
| Split APK / `extractNativeLibs="false"` fails to load mod | Repackaged `.so` isn't 4 KB page-aligned inside the APK zip. | Always run `zipalign -p -f 4` before `apksigner`. (`SxIL2CPP_v2` finds zip-mapped `libil2cpp.so` automatically.) |
| `SIGILL` / `SIGSEGV` on `armeabi-v7a` manual code reads | ARM32 Thumb function pointers set bit 0 (`addr \| 1`). | Use `SmartRouter` / `Sx::Hook`, or strip bit 0 via `Sx::Platform::StripThumbBit(addr)` ([`DynLib.hpp`](../../include/SxIL2CPP/Platform/DynLib.hpp)). |
| App freezes (ANR) or `ModuleNotFound` on launch | Called blocking `Sx::Init()` inside `JNI_OnLoad`. | Call `Sx::InitAsync(...)` in `JNI_OnLoad` and return `JNI_VERSION_1_6` right away ([Section 7](#7-minimal-jni_onload-starter-entrycpp)). |
| `adb devices` doesn't show **BlueStacks** | ADB is off in BlueStacks settings or uses port `5555`+. | Enable **Settings → Advanced → Android Debug Bridge (ADB)**, then run `adb connect 127.0.0.1:5555`. |
| `DevBridge` connection refused (`127.0.0.1:9229`) | Forgot `adb forward` or built without `SX_ENABLE_DEVBRIDGE=ON`. | Build Debug with `SX_ENABLE_DEVBRIDGE=ON`, check `logcat`, and run `adb forward tcp:9229 tcp:9229`. |
| `ndk-build` hooks return `Status::Unsupported` | `SX_DOBBY_PREBUILT_DIR` wasn't set before `include .../build/Android.mk`. | Run `scripts/prebuild_dobby.ps1`/`.sh`, set `SX_DOBBY_PREBUILT_DIR` above the `include`, and run `ndk-build -B`. |
