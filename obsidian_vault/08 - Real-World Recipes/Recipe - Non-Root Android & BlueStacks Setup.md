---
title: Recipe — Non-Root Android & BlueStacks Setup
tags:
  - recipe
  - android
  - non-root
  - bluestacks
  - emulator
  - split-apk
  - cmake
  - ndk-build
aliases:
  - Non-Root Android & BlueStacks Setup
  - Recipe Android
layer: recipes
header: include.h
namespace: Sx, Sx::Platform::Env, Sx::Platform::Paths, Sx::Dumper, Sx::CrashGuard
toggle: SX_ENABLE_DUMPER=1, optional SX_ENABLE_CRASHGUARD/DEVBRIDGE/WATCH
platforms:
  - android
---

# Recipe — Non-Root Android & BlueStacks Setup

## Goal

Modern Android Unity games run in strict SELinux app sandboxes, ship as **Android 7+ split-APKs** (`extractNativeLibs="false"` loading `base.apk!/lib/arm64-v8a/libil2cpp.so`), and — on emulators like **BlueStacks**, **MuMu**, **LDPlayer**, or **Android Studio AVD** — frequently execute ARM APKs inside **`libhoudini` / `libndk_translation`** native translation bridges.

This recipe shows how to build, initialize, diagnose ABI mismatches, dump metadata, and debug reliably on **stock non-root Android phones and emulators** with **zero JNI boilerplate** inside SxIL2CPP_v2.

---

## Step 1 — Build Configuration (Gradle + CMake OR `ndk-build`)

### Option A — Android Studio (Gradle + CMake — Recommended)

In `app/build.gradle`:

```groovy
android {
    defaultConfig {
        ndk {
            // Include x86_64 for native x86_64 emulator APKs (BlueStacks/AVD)
            abiFilters "arm64-v8a", "armeabi-v7a", "x86_64"
        }
        externalNativeBuild {
            cmake {
                cppFlags "-std=c++20 -fexceptions -frtti"
                // Optional fast-path: skip recompiling Dobby on clean builds
                // arguments "-DSX_DOBBY_PREBUILT_DIR=${projectDir}/dobby_prebuilt"
            }
        }
    }
    externalNativeBuild {
        cmake { path "src/main/cpp/CMakeLists.txt" }
    }
}
```

In `app/src/main/cpp/CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.22.1)
project(MyAndroidMod LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Opt-in toggles (all OFF by default)
set(SX_ENABLE_CRASHGUARD ON CACHE BOOL "" FORCE)
# Enable DevBridge/Watch in Debug builds ONLY:
# set(SX_ENABLE_DEVBRIDGE ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_WATCH ON CACHE BOOL "" FORCE)

add_subdirectory(SxIL2CPP_v2)

add_library(MyAndroidMod SHARED native-lib.cpp)
target_link_libraries(MyAndroidMod PRIVATE SxIL2CPP::SxIL2CPP_v2) # transitively links -llog -ldl
```

### Option B — `ndk-build` (`jni/Android.mk` + Prebuilt Static Dobby)

Prebuild static `libdobby.a` once per ABI so `ndk-build` enables inline Dobby hooks (without `SX_DOBBY_PREBUILT_DIR`, `Android.mk` sets `SX_ENABLE_HOOKS=0` while keeping `VTableHook` and the rest of the library active):

```powershell
# Windows PowerShell
.\SxIL2CPP_v2\scripts\prebuild_dobby.ps1 -Abis arm64-v8a,armeabi-v7a,x86_64 -OutDir .\dobby_prebuilt
```

In `jni/Android.mk`:

```makefile
LOCAL_PATH := $(call my-dir)

SX_DOBBY_PREBUILT_DIR := $(LOCAL_PATH)/dobby_prebuilt
SX_ENABLE_DUMPER      ?= 1
SX_ENABLE_CRASHGUARD  ?= 1
SX_ENABLE_PROFILES    ?= 1

include $(CLEAR_VARS)
LOCAL_MODULE           := MyAndroidMod
LOCAL_SRC_FILES        := main.cpp
LOCAL_CPPFLAGS         := -std=c++20
LOCAL_STATIC_LIBRARIES := SxIL2CPP_v2
LOCAL_LDLIBS           := -llog -ldl
include $(BUILD_SHARED_LIBRARY)

include $(LOCAL_PATH)/SxIL2CPP_v2/build/Android.mk
```

In `jni/Application.mk`:

```makefile
APP_ABI      := arm64-v8a armeabi-v7a x86_64
APP_STL      := c++_static
APP_PLATFORM := android-24
```

---

## Step 2 — Non-Blocking `JNI_OnLoad` with `Sx::InitAsync` & Emulator ABI Diagnostics

**Never** call blocking `Sx::Init()` inside `JNI_OnLoad` — Unity has not finished loading `libil2cpp.so` yet and blocking `JNI_OnLoad` deadlocks the Android app loader (`ANR`). Use [Sx::InitAsync](../02%20-%20Platform%20&%20Core/Initializer.md) instead!

```cpp
#include "./SxIL2CPP_v2/include.h"
#include <jni.h>

static void OnIl2CppReady(Sx::InitResult result, void* /*userData*/) {
    // 1. Diagnose emulator & native-bridge (BlueStacks libhoudini / libndk_translation) immediately!
    SX_LOG_INFO("Android", "Env: %s", Sx::Platform::Env::Summary().c_str());

    if (const std::string abiWarn = Sx::Platform::Env::DiagnoseAbiMismatch(); !abiWarn.empty()) {
        SX_LOG_WARN("Android", "ABI Mismatch Warning: %s", abiWarn.c_str());
    }
    if (Sx::Platform::Env::IsAndroidEmulator()) {
        SX_LOG_INFO("Android", "Running in Android emulator (nativeBridge=%d)",
                    Sx::Platform::Env::IsAndroidNativeBridge() ? 1 : 0);
    }

    if (result != Sx::InitResult::Ok) {
        SX_LOG_ERROR("Android", "Sx::InitAsync failed (code=%u)", static_cast<unsigned>(result));
        return;
    }

    // 2. Zero-JNI sandbox-writable storage (/data/data/<pkg>/files via /proc/self/cmdline!)
    const std::string writableDir = Sx::Platform::Paths::WritableDir();
    (void)Sx::Platform::Paths::EnsureDir(writableDir);
    SX_LOG_INFO("Android", "WritableDir = %s", writableDir.c_str());

#if SX_ENABLE_CRASHGUARD
    Sx::CrashGuard::CrashGuardOptions cg{};
    cg.outputDir            = writableDir;
    cg.captureManagedStack  = false;
    cg.chainPreviousHandler = true;
    (void)Sx::CrashGuard::Install(cg);
#endif

    // 3. Attach zero-HW-slot Unity main-thread lifecycle
    (void)Sx::Unity::Lifecycle::Start();

    // 4. Optional one-shot dump to sandbox storage (pull later via `adb exec-out run-as ...` or DevBridge!)
    Sx::Dumper::PipelineOptions pipe{};
    pipe.AdvancedPath = writableDir.c_str();
    pipe.JsonPath     = writableDir.c_str();
    pipe.ImageFilter  = "Assembly-CSharp";
    auto dumpRes = Sx::Dumper::RunPipeline(pipe);
    SX_LOG_INFO("Android", "Dump ok=%d classes=%u json=%s",
                dumpRes.Success ? 1 : 0, dumpRes.Classes, dumpRes.Json.Path);
}

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* /*vm*/, void* /*reserved*/) {
    // Non-blocking: returns immediately so Android ActivityThread continues booting libil2cpp.so!
    Sx::InitOptions opts{};
    opts.moduleName = "libil2cpp.so"; // DynLib handles split-APK `base.apk!/lib/.../libil2cpp.so`!
    opts.timeoutMs  = 30000;
    Sx::InitAsync(opts, &OnIl2CppReady, nullptr);
    return JNI_VERSION_1_6;
}
```

---

## Step 3 — BlueStacks, Split-APK & Non-Root Troubleshooting

### Matching the APK's True `libil2cpp.so` ABI on BlueStacks / MuMu

Many Google Play APKs ship **only `arm64-v8a` or `armeabi-v7a`** inside the APK even when installed on an `x86_64` BlueStacks instance. BlueStacks executes those ARM binaries via `libhoudini` / `libndk_translation`:
- Your injected `.so` **must match the architecture of `libil2cpp.so` inside the APK**, NOT the host Windows CPU.
- Always check `Sx::Platform::Env::DiagnoseAbiMismatch()` in `logcat` (`adb logcat -s SxIL2CPP`).
- Prefer installing an **ARM64-v8a BlueStacks Pie/Android 11+ instance** (or extracting the `x86_64` APK split if the publisher provides one) and bundling matching ABIs in `abiFilters`.

### Pulling Dumps & Crash Reports on Non-Root Devices

Because non-root Android prevents reading `/data/data/<pkg>/files` directly from `adb pull` unless the app is debuggable, you have two seamless workflows:
1. **Zero-Storage USB Streaming (Recommended for Dev):** Enable [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md) (`127.0.0.1:9229`), run `adb forward tcp:9229 tcp:9229`, and stream `dump.json` straight to your PC with:
   ```bash
   python tools/sx_cli.py connect 127.0.0.1:9229 --dump-out android_dump.json
   ```
2. **Debuggable Repackaged APK (`run-as`):**
   ```bash
   adb exec-out run-as com.example.game cat files/sx_last_crash.txt > sx_last_crash.txt
   ```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Android 7+ Split-APKs (`extractNativeLibs="false"`)**
> Never open `libil2cpp.so` with hardcoded `/data/app/.../lib/arm64/libil2cpp.so` paths. [DynLib](../02%20-%20Platform%20&%20Core/DynLib.md) preserves the full `dlpi_name` from `dl_iterate_phdr` (including `base.apk!/lib/arm64-v8a/libil2cpp.so`) without leaking `dlopen(..., RTLD_NOLOAD)` refcounts.

> [!WARNING]
> **Non-Root Tier 2 Watchpoints Use One-Shot `mprotect`**
> On non-root Android, `ptrace` and user-mode ARM64 `PSTATE.SS` single-stepping are blocked by the kernel. [WatchManager::InstallDataWatch](../07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md) automatically uses a non-root **one-shot `mprotect(PROT_READ)` page trap** with immediate `PROT_READ|PROT_WRITE` restoration and a 1 ms hot-page throttle. Prefer Tier 1 `FieldWatcher` / `WatchField` for continuous monitoring.

> [!TIP]
> **Watch `adb logcat` Out of the Box**
> [Sx::Log](../02%20-%20Platform%20&%20Core/Log.md) automatically routes all `SX_LOG_*` messages to Android's `__android_log_print` (`logcat`) with zero extra setup — filter with `adb logcat | findstr SxIL2CPP`.

---

## Cross-References (XRefs)

- **Android Platform Primitives:** [Env](../02%20-%20Platform%20&%20Core/Env.md) · [Paths](../02%20-%20Platform%20&%20Core/Paths.md) · [DynLib](../02%20-%20Platform%20&%20Core/DynLib.md) · [ModuleWatcher](../02%20-%20Platform%20&%20Core/ModuleWatcher.md) · [Initializer](../02%20-%20Platform%20&%20Core/Initializer.md) · [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md) · [Log](../02%20-%20Platform%20&%20Core/Log.md)
- **Dumping, Crash Forensics & Debugging:** [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) · [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) · [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md) · [Watch & FieldWatcher](../07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md) · [Offline CLI (sx_cli)](../07%20-%20Dumpers%20Binary%20&%20Tooling/Offline%20CLI%20%28sx_cli%29.md)
- **Concepts:** [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md) · [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md)
- **Next Recipe:** [Recipe - Mobile Live Debugging with DevBridge & Watch](Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md)
- **Layer MOC:** [_Recipes MOC](_Recipes%20MOC.md)
