# Android Setup Guide (Root, Non-Root, Multi-ABI & Emulators)

This guide walks you step by step through building, packaging, loading, and debugging a **`SxIL2CPP_v2`** native library (`.so`) for **every Android target** — stock **non-root** phones, **rooted** devices (Zygisk / Magisk / KernelSU), **all ABIs** (`arm64-v8a`, `armeabi-v7a`, `x86_64`), and **PC emulators** (**BlueStacks**, **MuMu**, **LDPlayer**, **Nox**, **Android Studio AVD**, and **WSA**).

> **Zero experience required:** Every command, Gradle file, `CMakeLists.txt`, `Android.mk`, and C++ starter snippet below is complete and copy-paste ready.

---

## Table of Contents

1. [Overview: Root vs. Non-Root & Supported ABIs](#1-overview-root-vs-non-root--supported-abis)
2. [Crucial First Step: How to Check Your Target Game's Real ABI (Phones & Emulators!)](#2-crucial-first-step-how-to-check-your-target-games-real-abi-phones--emulators)
3. [Prerequisites](#3-prerequisites)
4. [Method A: Android Studio (Gradle + CMake — Recommended for Beginners)](#4-method-a-android-studio-gradle--cmake--recommended-for-beginners)
5. [Method B: `ndk-build` (`build/Android.mk` + `build/Application.mk`)](#5-method-b-ndk-build-buildandroidmk--buildapplicationmk)
6. [Manual `config.h` Override (Optional)](#6-manual-configh-override-optional)
7. [Complete Minimal Working `entry.cpp` (`JNI_OnLoad` Starter)](#7-complete-minimal-working-entrycpp-jni_onload-starter)
8. [Loading, Logging & Pulling Dumps (Non-Root vs. Root Workflows)](#8-loading-logging--pulling-dumps-non-root-vs-root-workflows)
9. [Dedicated Emulator & Beginner Troubleshooting Table](#9-dedicated-emulator--beginner-troubleshooting-table)
10. [Next Steps & Cross-References](#10-next-steps--cross-references)

---

## 1. Overview: Root vs. Non-Root & Supported ABIs

`SxIL2CPP_v2` targets `libil2cpp.so` (`SX_GAME_ASSEMBLY_NAME`) on Android and vendors a static **Dobby** inline hooking backend (`third_party/dobby/`, CMake target `dobby_static`), transitively linking only system `-llog` and `-ldl`.

| Android ABI | CPU Architecture | Typical Devices & Games | `SxIL2CPP_v2` Support Notes |
| --- | --- | --- | --- |
| **`arm64-v8a`** | 64-bit ARM (`AArch64`) | Almost all modern Android phones (Android 9+), Play Store mandatory 64-bit builds, BlueStacks Pie 64-bit / Android 11 ARM translation | **Primary target.** Full static Dobby inline hooks, `SmartRouter`, `Memory::Patch`, `Dumper`, and `DevBridge`. |
| **`armeabi-v7a`** | 32-bit ARM (`ARMv7-A`) | Older 32-bit-only phones, legacy Unity APKs, 32-bit emulator instances (BlueStacks Nougat 32-bit, LDPlayer 32-bit) | Full static Dobby support. ARM32 **Thumb interworking** (bit 0 = `1` on Thumb function pointers) is handled automatically by `Sx::Hook` and `Sx::Platform::IsThumbAddress` / `StripThumbBit`. |
| **`x86_64`** | 64-bit x86 (`AMD64`) | Native `x86_64` APKs running on Android Studio AVD, WSA, Chromebooks, or x86_64 emulator instances | Full static Dobby support. Only use when the APK **actually ships** `lib/x86_64/libil2cpp.so` (see [Section 2](#2-crucial-first-step-how-to-check-your-target-games-real-abi-phones--emulators)). |
| **`x86`** *(legacy)* | 32-bit x86 (`IA-32`) | Very old 32-bit x86 emulators shipping `lib/x86/libil2cpp.so` | Supported via `SX_ARCH_X86` and static Dobby, though rare in modern Unity games. |

> **Why Non-Root Android Works Out of the Box**
>
> Many beginners assume native hooking requires root. On Android, **it does not** — as long as your `.so` is loaded inside the game's own process (e.g., packaged into the APK and loaded with `System.loadLibrary`):
>
> 1. **In-process `mprotect` needs zero root:** Once inside the game process, `Dobby`, `Sx::Memory::Patch`, and `Sx::Watch` Tier 2 one-shot page traps (`mprotect(PROT_READ)`) operate entirely on the process's own virtual memory — never needing `ptrace` or `su`.
> 2. **Static `libdobby.a` = zero external `.so` dependencies:** Dobby is compiled directly into your `.so` (and paired with `c++_static` STL), so Android's linker never has to hunt for missing shared libraries.
> 3. **Zero-JNI writable storage (`Sx::Platform::Paths::WritableDir()`):** Reads `/proc/self/cmdline` directly to resolve `/data/data/<package>/files` (and `CacheDir()` resolves `/data/data/<package>/cache`, falling back to `/data/local/tmp`). You never need `WRITE_EXTERNAL_STORAGE`, runtime permission prompts, or JNI boilerplate.
> 4. **Android 7+ Split-APK (`extractNativeLibs="false"`) safe:** Modern Play Store bundles map `libil2cpp.so` straight from inside a zip entry like `split_config.arm64_v8a.apk!/lib/arm64-v8a/libil2cpp.so`. `Sx::Platform::GetLoadedModule` walks `dl_iterate_phdr`, preserves the full `dlpi_name` path, and never leaks `dlopen(..., RTLD_NOLOAD)` refcounts.
> 5. **Seccomp & `libsigchain` safe memory reads:** `Sx::Platform::SafeMem::ReadNoFault` uses `process_vm_readv` with an automatic non-signaling pipe fallback under strict Android seccomp policies, and `TryRead` chains `SIGSEGV`/`SIGBUS` cleanly to Android's `libsigchain` and IL2CPP.

---

## 2. Crucial First Step: How to Check Your Target Game's Real ABI (Phones & Emulators!)

Before writing a single line of CMake or Gradle config, **always verify which `lib/<abi>/libil2cpp.so` your target game actually ships**. Building the wrong ABI is the #1 reason mods fail to load on Android.

### Step 2.1 — Inspect the APK / XAPK on Your PC

An Android `.apk` (and `.xapk` / `.apks` split bundle) is just a standard ZIP archive. Check which `lib/<abi>/libil2cpp.so` folders exist inside it:

**Linux / macOS (Bash):**

```bash
# Single APK:
unzip -l game.apk | grep libil2cpp.so

# Split APK bundle (.xapk / .apks): list all contained APKs first, then inspect the ABI split:
unzip -l game.xapk
unzip -p game.xapk config.arm64_v8a.apk > split_abi.apk
unzip -l split_abi.apk | grep libil2cpp.so
```

**Windows (PowerShell):**

```powershell
# Works on Windows 10/11 with built-in tar.exe (no extra tools needed):
tar -tf game.apk | Select-String "libil2cpp.so"
```

Example output:

```text
lib/arm64-v8a/libil2cpp.so
```

This tells you the APK only contains **`arm64-v8a`**. If you also see `lib/armeabi-v7a/libil2cpp.so` or `lib/x86_64/libil2cpp.so`, note every ABI listed.

### Step 2.2 — Inspect an Already-Installed Game via `adb`

If the game is already installed on your phone or emulator, query its APK paths (including Play Store splits):

```bash
adb shell pm path com.company.game
```

Example split-APK output:

```text
package:/data/app/~~abc123==/com.company.game-xyz==/base.apk
package:/data/app/~~abc123==/com.company.game-xyz==/split_config.arm64_v8a.apk
package:/data/app/~~abc123==/com.company.game-xyz==/split_config.en.apk
```

Notice `split_config.arm64_v8a.apk` — that immediately tells you the installed ABI is **`arm64-v8a`**.

### Step 2.3 — Emulators (BlueStacks, MuMu, LDPlayer, Nox, AVD, WSA): The Native Bridge Trap!

> **READ THIS CAREFULLY — #1 Beginner Pitfall on Emulators**
>
> Your Windows/Linux PC has an **`x86_64`** CPU, so emulators like **BlueStacks**, **MuMu**, **LDPlayer**, **Nox**, **Android Studio AVD**, and **Windows Subsystem for Android (WSA)** run an `x86_64` Android kernel — **but** they include an **ARM Native Bridge** (`libhoudini` by Intel or `libndk_translation` by Google) so ARM-only Play Store games can run on x86 PCs!

There are **two completely different cases** on an `x86_64` emulator:

| Scenario | What's Inside the Game APK? | What Runs Inside the Game Process? | Which ABI Must You Build for `libmymod.so`? |
| --- | --- | --- | --- |
| **Case 1: Native `x86_64` APK** | Ships `lib/x86_64/libil2cpp.so` | Native `x86_64` instructions (no ARM translation) | **`x86_64`** |
| **Case 2: ARM APK on Native Bridge** *(most Play Store games!)* | Ships **only** `lib/arm64-v8a/libil2cpp.so` (or `lib/armeabi-v7a/libil2cpp.so`) | Translated ARM process via **`libhoudini`** or **`libndk_translation`** | **`arm64-v8a`** (or **`armeabi-v7a`**) — **NOT `x86_64`!** |

**Why?** Because a single process cannot mix `x86_64` and `arm64` native shared libraries inside the game's translated address space. When BlueStacks Pie 64-bit / Android 11 runs an `arm64-v8a` Unity game under `libhoudini` / `libndk_translation`, Android's loader expects your mod `.so` to ALSO be **`arm64-v8a`** so it runs in the exact same ARM address space as `libil2cpp.so`!

#### 100% Certain Runtime Verification Command

Launch the game on your phone or emulator and run:

```bash
adb shell "cat /proc/$(pidof com.company.game)/maps | grep libil2cpp"
```

*(On some non-root devices, reading `/proc/<pid>/maps` from `adb shell` requires root or `run-as com.company.game`; if it returns permission denied on non-root, use Step 2.1 / 2.2 above or log `Sx::Platform::Env::Summary()` and `Sx::Platform::Env::DiagnoseAbiMismatch()` at startup as shown in [Section 7](#7-complete-minimal-working-entrycpp-jni_onload-starter).)*

How to read the output:

- `.../lib/arm64/libil2cpp.so` or `...apk!/lib/arm64-v8a/libil2cpp.so` → build **`arm64-v8a`**
- `.../lib/arm/libil2cpp.so` or `...apk!/lib/armeabi-v7a/libil2cpp.so` → build **`armeabi-v7a`**
- `.../lib/x86_64/libil2cpp.so` or `...apk!/lib/x86_64/libil2cpp.so` → build **`x86_64`**

And if you also check `grep -E 'libhoudini|libndk_translation' /proc/$(pidof com.company.game)/maps`, seeing either library confirms the game is running under an ARM Native Bridge on an `x86_64` emulator.

---

## 3. Prerequisites

You need **C++20 support**, which requires **Android NDK r25c or newer** (NDK r26 / r27 recommended) and **CMake 3.22+**.

### Option 1: Android Studio (Easiest for Beginners)

1. Install **Android Studio** (Giraffe / Iguana / Jellyfish / Ladybug or newer).
2. Open **Settings → Languages & Frameworks → Android SDK → SDK Tools** and check:
   - **NDK (Side by side)** — version **25.2.9519653 (r25c)** or **26.x / 27.x**
   - **CMake** — version **3.22.1** or newer (includes **Ninja**)
   - **Android SDK Platform-Tools** (includes **`adb`**)
3. Click **Apply** to install them.

### Option 2: Standalone NDK + Platform Tools (CLI / `ndk-build`)

1. Download the **Android NDK** (r25c or r26+) and **Android SDK Platform-Tools** (`adb`).
2. Install **CMake 3.22+** and **Ninja** (optional, speeds up builds dramatically).
3. Set `ANDROID_NDK_HOME` and add `platform-tools` + NDK root to your `PATH`.

### Verify Your Environment in Terminal

**Windows (PowerShell):**

```powershell
# Example if installed via Android Studio SDK Manager (adjust NDK version folder):
$env:ANDROID_NDK_HOME = "$env:LOCALAPPDATA\Android\Sdk\ndk\26.3.11579264"
$env:PATH += ";$env:LOCALAPPDATA\Android\Sdk\platform-tools;$env:ANDROID_NDK_HOME"

# Verify tools:
Test-Path "$env:ANDROID_NDK_HOME\build\cmake\android.toolchain.cmake"
cmake --version
ndk-build --version
adb version
```

**Linux / macOS (Bash):**

```bash
# Example if installed via Android Studio SDK Manager (adjust NDK version folder):
export ANDROID_NDK_HOME="$HOME/Android/Sdk/ndk/26.3.11579264"
export PATH="$HOME/Android/Sdk/platform-tools:$ANDROID_NDK_HOME:$PATH"

# Verify tools:
test -f "$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" && echo "NDK toolchain OK"
cmake --version
ndk-build --version
adb version
```

Make sure `cmake` prints **3.22+**, `ndk-build` runs without errors, and `adb devices` sees your phone or emulator.

---

## 4. Method A: Android Studio (Gradle + CMake — Recommended for Beginners)

CMake automatically builds vendored static **Dobby** (`third_party/dobby/`) for every ABI you configure — zero extra scripts required!

### Step 4.1 — Recommended Project Folder Layout

Create a standard **Native C++** Android Studio project (or an Android library module) and drop `SxIL2CPP_v2` directly inside `app/src/main/cpp/`:

```text
MyAndroidMod/
├── gradlew / gradlew.bat
├── settings.gradle(.kts)
└── app/
    ├── build.gradle(.kts)
    └── src/
        └── main/
            ├── AndroidManifest.xml
            └── cpp/
                ├── CMakeLists.txt
                ├── entry.cpp
                └── SxIL2CPP_v2/         <-- Drop the SxIL2CPP_v2 repo here
                    ├── CMakeLists.txt
                    ├── config.h
                    ├── include.h
                    ├── include/
                    ├── src/
                    └── third_party/dobby/
```

### Step 4.2 — Configure `app/build.gradle` (Groovy) OR `app/build.gradle.kts` (Kotlin DSL)

Pick whichever file your Android Studio project uses.

> **Why `-DANDROID_STL=c++_static` is Strongly Recommended for Non-Root Injection**
>
> By default, Android Studio sometimes uses `c++_shared`, which makes your `libmymod.so` depend on `libc++_shared.so` at runtime. Most Unity APKs do **not** ship `libc++_shared.so` (or ship an older incompatible version), causing an immediate crash on `System.loadLibrary`:
> `dlopen failed: library "libc++_shared.so" not found`
>
> Passing **`-DANDROID_STL=c++_static`** embeds the C++20 standard library directly inside `libmymod.so` so your mod is **100% self-contained**.

#### Option A1: `app/build.gradle` (Groovy DSL)

```groovy
plugins {
    id 'com.android.application' // or 'com.android.library'
}

android {
    namespace 'com.example.mymod'
    compileSdk 34

    defaultConfig {
        minSdk 24
        targetSdk 34

        ndk {
            // Build all 3 common ABIs, OR narrow to the exact ABI your target APK ships:
            // e.g. abiFilters 'arm64-v8a'
            abiFilters 'arm64-v8a', 'armeabi-v7a', 'x86_64'
        }

        externalNativeBuild {
            cmake {
                cppFlags "-std=c++20 -fexceptions -frtti"
                arguments "-DANDROID_STL=c++_static"
                // Optional fast-path: skip recompiling Dobby on clean builds
                // arguments "-DANDROID_STL=c++_static", "-DSX_DOBBY_PREBUILT_DIR=${projectDir}/dobby_prebuilt"
            }
        }
    }

    buildTypes {
        release {
            minifyEnabled false
        }
    }

    externalNativeBuild {
        cmake {
            path file('src/main/cpp/CMakeLists.txt')
            version '3.22.1'
        }
    }
}
```

#### Option A2: `app/build.gradle.kts` (Kotlin DSL)

```kotlin
plugins {
    id("com.android.application") // or id("com.android.library")
}

android {
    namespace = "com.example.mymod"
    compileSdk = 34

    defaultConfig {
        minSdk = 24
        targetSdk = 34

        ndk {
            // Build all 3 common ABIs, OR narrow to the exact ABI your target APK ships:
            // e.g. abiFilters += listOf("arm64-v8a")
            abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64")
        }

        externalNativeBuild {
            cmake {
                cppFlags += listOf("-std=c++20", "-fexceptions", "-frtti")
                arguments += listOf("-DANDROID_STL=c++_static")
                // Optional fast-path: skip recompiling Dobby on clean builds
                // arguments += listOf("-DSX_DOBBY_PREBUILT_DIR=${projectDir}/dobby_prebuilt")
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }
}
```

### Step 4.3 — Configure `app/src/main/cpp/CMakeLists.txt`

`SxIL2CPP_v2` exposes both the all-in-one umbrella target **`SxIL2CPP::SxIL2CPP_v2`** and lean modular targets (`SxIL2CPP::Core`, `SxIL2CPP::Hooks`, `SxIL2CPP::Inspector`, `SxIL2CPP::Dumper`, plus opt-in `SxIL2CPP::Binary`, `SxIL2CPP::Tracer`, `SxIL2CPP::Watch`, `SxIL2CPP::CrashGuard`, `SxIL2CPP::DevBridge`).

```cmake
cmake_minimum_required(VERSION 3.22.1)
project(mymod LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# -----------------------------------------------------------------------------
# SxIL2CPP_v2 Feature Toggles (set BEFORE add_subdirectory)
# -----------------------------------------------------------------------------
# Enabled by default: SX_ENABLE_HOOKS=ON, SX_ENABLE_DUMPER=ON, SX_ENABLE_LOGGING=ON
set(SX_ENABLE_CRASHGUARD ON CACHE BOOL "" FORCE)

# Enable live debugging tools ONLY in Debug builds!
# (DevBridge emits a compile-time warning if left ON in Release/NDEBUG builds.)
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(SX_ENABLE_DEVBRIDGE ON CACHE BOOL "" FORCE)
    set(SX_ENABLE_WATCH     ON CACHE BOOL "" FORCE)
else()
    set(SX_ENABLE_DEVBRIDGE OFF CACHE BOOL "" FORCE)
    set(SX_ENABLE_WATCH     OFF CACHE BOOL "" FORCE)
endif()

add_subdirectory(SxIL2CPP_v2)

# Produces libmymod.so
add_library(mymod SHARED entry.cpp)

# Option 1 (Recommended): Link the full umbrella target (includes Core, Hooks,
# Inspector, Dumper, and any enabled opt-in modules; transitively links log + dl)
target_link_libraries(mymod PRIVATE
    SxIL2CPP::SxIL2CPP_v2
    log
    android
)

# Option 2 (Modular lean build): Link only the subsystems you actually use
# target_link_libraries(mymod PRIVATE
#     SxIL2CPP::Core
#     SxIL2CPP::Hooks
#     SxIL2CPP::Dumper
#     log
#     android
# )
```

### Step 4.4 — Build & Locate Your Compiled `libmymod.so`

- **From Android Studio GUI:** Open **Build → Select Build Variant**, choose **`release`** (or **`debug`** when using `DevBridge`), then click **Build → Make Project**.
- **From Command Line:**

```bash
# Linux / macOS:
./gradlew assembleRelease

# Windows PowerShell:
.\gradlew.bat assembleRelease
```

Find your compiled `.so` per ABI here:

```text
app/build/intermediates/cmake/release/obj/
├── arm64-v8a/libmymod.so
├── armeabi-v7a/libmymod.so
└── x86_64/libmymod.so
```

*(For Debug builds, replace `release` with `debug`. Android Gradle Plugin also produces stripped binaries under `app/build/intermediates/stripped_native_libs/release/out/lib/<abi>/libmymod.so`.)*

---

## 5. Method B: `ndk-build` (`build/Android.mk` + `build/Application.mk`)

If you prefer standalone NDK builds without Android Studio or Gradle, `SxIL2CPP_v2` ships [`build/Android.mk`](../../build/Android.mk) and [`build/Application.mk`](../../build/Application.mk).

> **Important `ndk-build` Dobby Note:** Because `third_party/dobby/` uses CMake, `build/Android.mk` links static Dobby automatically when you set **`SX_DOBBY_PREBUILT_DIR`** (setting `SX_ENABLE_HOOKS=1`). If you omit `SX_DOBBY_PREBUILT_DIR`, `build/Android.mk` defaults `SX_ENABLE_HOOKS` to `0` — keeping `VTableHook`, `Memory::Patch`, reflection, and `Dumper` active without inline hooks.

### Step 5.1 — Prebuild Static `libdobby.a` Once Per ABI

Run the bundled prebuild helper script once (you can reuse `dobby_prebuilt/` across clean rebuilds — and it also works with CMake's `-DSX_DOBBY_PREBUILT_DIR`!):

**Windows (PowerShell) — [`scripts/prebuild_dobby.ps1`](../../scripts/prebuild_dobby.ps1):**

```powershell
# Default ABIs are arm64-v8a, armeabi-v7a, x86_64; default API is 24; default BuildType is Release.
# Optional flags: -AndroidNdk <path> -AndroidApi 24 -BuildType Release|Debug -CmakeExe cmake -Generator Ninja
.\SxIL2CPP_v2\scripts\prebuild_dobby.ps1 `
    -Abis arm64-v8a,armeabi-v7a,x86_64 `
    -OutDir .\dobby_prebuilt `
    -AndroidApi 24 `
    -BuildType Release
```

**Linux / macOS (Bash) — [`scripts/prebuild_dobby.sh`](../../scripts/prebuild_dobby.sh):**

```bash
# Optional flags: --ndk <path> --api 24 --build-type Release|Debug -j <N>
./SxIL2CPP_v2/scripts/prebuild_dobby.sh \
    --target android \
    --abis "arm64-v8a armeabi-v7a x86_64" \
    --api 24 \
    --out ./dobby_prebuilt
```

Verify the generated cache layout:

```text
dobby_prebuilt/
├── arm64-v8a/libdobby.a
├── armeabi-v7a/libdobby.a
└── x86_64/libdobby.a
```

### Step 5.2 — Create `jni/Android.mk` and `jni/Application.mk`

Organize your project as:

```text
MyNdkMod/
├── dobby_prebuilt/
└── jni/
    ├── Android.mk
    ├── Application.mk
    ├── entry.cpp
    └── SxIL2CPP_v2/
```

**`jni/Android.mk`** (configure `SX_DOBBY_PREBUILT_DIR` and feature toggles **BEFORE** including `build/Android.mk`):

```makefile
LOCAL_PATH := $(call my-dir)

# Configure SxIL2CPP_v2 BEFORE including build/Android.mk
SX_DOBBY_PREBUILT_DIR     := $(LOCAL_PATH)/../dobby_prebuilt
SX_ENABLE_DUMPER          ?= 1
SX_ENABLE_LOGGING         ?= 1
SX_ENABLE_CRASHGUARD      ?= 1
SX_ENABLE_PROFILES        ?= 0
SX_ENABLE_DEVBRIDGE       ?= 0
SX_ENABLE_BINARY_ANALYSIS ?= 0
SX_ENABLE_COROUTINES      ?= 0
SX_ENABLE_TRACER          ?= 0
SX_ENABLE_WATCH           ?= 0

# Build SxIL2CPP_v2 (and import dobby_static per ABI)
include $(LOCAL_PATH)/SxIL2CPP_v2/build/Android.mk

# Build your shared library (produces libmymod.so)
include $(CLEAR_VARS)
LOCAL_MODULE           := mymod
LOCAL_SRC_FILES        := entry.cpp
LOCAL_CPPFLAGS         := -std=c++20 -fexceptions -frtti
LOCAL_STATIC_LIBRARIES := SxIL2CPP_v2
LOCAL_LDLIBS           := -llog -ldl -landroid
include $(BUILD_SHARED_LIBRARY)
```

**`jni/Application.mk`:**

```makefile
# Build all three ABIs, or pick just one (e.g. APP_ABI := arm64-v8a)
APP_ABI      := arm64-v8a armeabi-v7a x86_64
APP_PLATFORM := android-24
APP_STL      := c++_static
APP_CPPFLAGS := -std=c++20 -fexceptions -frtti
APP_OPTIM    := release
```

### Step 5.3 — Run `ndk-build` & Collect Outputs

Run from inside `MyNdkMod/`:

```bash
# Linux / macOS:
ndk-build -j"$(nproc)"

# Windows PowerShell:
ndk-build -j8
```

Your stripped, ready-to-deploy libraries appear under:

```text
libs/
├── arm64-v8a/libmymod.so
├── armeabi-v7a/libmymod.so
└── x86_64/libmymod.so
```

*(Unstripped debug-symbol copies are placed in `obj/local/<abi>/libmymod.so`.)*

---

## 6. Manual `config.h` Override (Optional)

Out of the box, [`config.h`](../../config.h) defines `SX_AUTO_DETECT_PLATFORM 1` and automatically detects Android (`__ANDROID__`) plus the target CPU architecture (`__aarch64__`, `__arm__`, `__x86_64__`, or `__i386__`) from the Android NDK Clang compiler macros — **most users never need to edit `config.h`**.

If you are using a custom toolchain or want to lock the target explicitly via compiler `-D` flags (or by editing `config.h`), set `SX_AUTO_DETECT_PLATFORM` to `0` and define **exactly one** platform macro and **exactly one** architecture macro:

```cpp
// Manual override example (in config.h or via -D compiler flags)
#define SX_AUTO_DETECT_PLATFORM 0
#define SX_PLATFORM_ANDROID     1

// Pick EXACTLY ONE architecture:
#define SX_ARCH_ARM64           1   // arm64-v8a
// #define SX_ARCH_ARM32        1   // armeabi-v7a
// #define SX_ARCH_X64          1   // x86_64
// #define SX_ARCH_X86          1   // x86 (legacy)
```

> **Macro Rule:** `config.h` normalizes every unset `SX_PLATFORM_*` and `SX_ARCH_*` macro to `0`. Always test them with **`#if SX_PLATFORM_ANDROID`**, never `#ifdef SX_PLATFORM_ANDROID`.

---

## 7. Complete Minimal Working `entry.cpp` (`JNI_OnLoad` Starter)

This complete starter demonstrates every Android best practice:

1. **Never blocks `JNI_OnLoad`** — calls `Sx::InitAsync(...)` and returns `JNI_VERSION_1_6` immediately so Android never deadlocks or hits an ANR while Unity finishes loading `libil2cpp.so` (including split APKs with `extractNativeLibs="false"`).
2. **Logs runtime ABI, emulator/native-bridge diagnostics, ELF GNU Build-ID, and sandbox-safe writable storage** directly to Android `logcat`.
3. **Installs a safe cross-ABI hook via `Sx::Hook::SmartRouter`** — works identically on `arm64-v8a`, `armeabi-v7a` (Thumb handled automatically), and `x86_64`.

```cpp
#include "./SxIL2CPP_v2/include.h"

#include <jni.h>
#include <string>

namespace {

constexpr const char* kLogTag = "SxIL2CPP";

// Keep handles alive for the lifetime of the mod (RAII: Reset() unhooks cleanly)
Sx::Hook::SmartHookHandle g_damageHook;

// Example C# method signature:
//   public class PlayerHealth { public void TakeDamage(float amount); }
// In IL2CPP, instance methods take (Il2CppObject* thisPtr, <params...>, const MethodInfo* methodInfo).
using TakeDamageSig = void(Il2CppObject*, float, const MethodInfo*);

void OnTakeDamage(Sx::Hook::HookContext<TakeDamageSig>& ctx,
                  Il2CppObject*                         self,
                  float                                 amount,
                  const MethodInfo*                     methodInfo) {
    SX_LOG_INFO(kLogTag, "TakeDamage intercepted! original=%.2f -> halving damage", amount);
    // Skip automatic original call and invoke original ourselves with modified damage
    ctx.SkipOriginal();
    ctx.Original(self, amount * 0.5f, methodInfo);
}

void OnIl2CppReady(Sx::InitResult result, void* /*userData*/) {
    namespace Env   = Sx::Platform::Env;
    namespace Paths = Sx::Platform::Paths;

    // 1. Log OS/ABI summary, emulator status, and native-bridge diagnostics
    SX_LOG_INFO(kLogTag, "Runtime Env: %s", Env::Summary().c_str());

    if (const std::string abiWarn = Env::DiagnoseAbiMismatch(); !abiWarn.empty()) {
        SX_LOG_WARN(kLogTag, "%s", abiWarn.c_str());
    }
    if (Env::IsAndroidEmulator()) {
        SX_LOG_INFO(kLogTag, "Android emulator detected (nativeBridge=%d)",
                    Env::IsAndroidNativeBridge() ? 1 : 0);
    }

    if (result != Sx::InitResult::Ok) {
        SX_LOG_ERROR(kLogTag, "Sx::InitAsync failed (InitResult=%u)",
                     static_cast<unsigned>(result));
        return;
    }

    // 2. Log loaded libil2cpp.so base address & ELF NT_GNU_BUILD_ID
    const std::string buildId = Env::ModuleBuildId(Sx::Module());
    SX_LOG_INFO(kLogTag, "libil2cpp.so base=0x%llx buildId=%s",
                static_cast<unsigned long long>(Sx::ModuleBase()),
                buildId.empty() ? "<none>" : buildId.c_str());

    // 3. Zero-JNI sandbox-safe writable directory (/data/data/<pkg>/files)
    const std::string writableDir = Paths::WritableDir();
    (void)Paths::EnsureDir(writableDir);
    SX_LOG_INFO(kLogTag, "WritableDir = %s", writableDir.c_str());

#if SX_ENABLE_CRASHGUARD
    Sx::CrashGuard::CrashGuardOptions cg{};
    cg.outputDir            = writableDir;
    cg.captureManagedStack  = false;
    cg.chainPreviousHandler = true;
    (void)Sx::CrashGuard::Install(cg);
#endif

    // 4. Attach zero-slot Unity lifecycle (auto-pumps main-thread Dispatcher)
    (void)Sx::Unity::Lifecycle::Start();

#if SX_ENABLE_DEVBRIDGE
    // Debug-only USB live explorer (forward with: adb forward tcp:9229 tcp:9229)
    Sx::DevBridge::Options db{};
    db.bindAddress = "127.0.0.1";
    db.port        = 9229;
    if (Sx::DevBridge::Start(db)) {
        SX_LOG_INFO(kLogTag, "DevBridge listening at %s", Sx::DevBridge::EndpointUrl().c_str());
    }
#endif

    // 5. Look up a managed method and hook it with SmartRouter (safe on arm64/arm32-Thumb/x86_64)
    Sx::Image img = Sx::Image::AssemblyCSharp();
    if (!img) {
        SX_LOG_WARN(kLogTag, "Assembly-CSharp image not found");
        return;
    }

    // Replace "PlayerHealth" and "TakeDamage" with a real class/method from your game's dump!
    if (Sx::Class cls = img.Class("PlayerHealth")) {
        if (Sx::Method method = cls.Method("TakeDamage", /*argCount=*/1)) {
            g_damageHook = Sx::Hook::SmartRouter::HookMethod<TakeDamageSig>(
                method, &OnTakeDamage);

            SX_LOG_INFO(kLogTag, "Hook active=%d tier=%s backend=%u",
                        g_damageHook.IsActive() ? 1 : 0,
                        Sx::Hook::HookTierName(g_damageHook.ActiveTier()),
                        static_cast<unsigned>(Sx::Hook::ActiveBackend()));
        }
    }
}

} // namespace

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* /*vm*/, void* /*reserved*/) {
    // Non-blocking: waits in background for libil2cpp.so (even inside split APKs!)
    // so ActivityThread continues booting Unity normally.
    Sx::InitOptions opts{};
    opts.moduleName = SX_GAME_ASSEMBLY_NAME; // "libil2cpp.so"
    opts.timeoutMs  = 30000;
    Sx::InitAsync(opts, &OnIl2CppReady, nullptr);
    return JNI_VERSION_1_6;
}
```

---

## 8. Loading, Logging & Pulling Dumps (Non-Root vs. Root Workflows)

### 8.1 Non-Root Workflow (Stock Phones & Emulators)

#### Step 1 — Package `libmymod.so` into the Game APK

1. Decode the APK (e.g., with `apktool d game.apk -o unpacked`) — or merge split APKs into a standalone APK first if the game came as `.xapk` / `.apks`.
2. Copy your compiled `libmymod.so` into the **matching ABI folder** inside `unpacked/lib/`:
   - `unpacked/lib/arm64-v8a/libmymod.so` (if the game ships `lib/arm64-v8a/libil2cpp.so`)
   - `unpacked/lib/armeabi-v7a/libmymod.so` (if the game ships `lib/armeabi-v7a/libil2cpp.so`)
   - `unpacked/lib/x86_64/libmymod.so` (if the game ships `lib/x86_64/libil2cpp.so`)
3. Load `mymod` early in the game's main Activity (typically `com.unity3d.player.UnityPlayerActivity` or the app's launcher Activity subclass) by adding a static initializer:
   - In Java/Kotlin:
     ```java
     static {
         System.loadLibrary("mymod");
     }
     ```
   - In Smali (`<clinit>` of `UnityPlayerActivity.smali`):
     ```smali
     .method static constructor <clinit>()V
         .locals 1
         const-string v0, "mymod"
         invoke-static {v0}, Ljava/lang/System;->loadLibrary(Ljava/lang/String;)V
         return-void
     .end method
     ```
   *(Android automatically maps `System.loadLibrary("mymod")` → `lib/<abi>/libmymod.so` and invokes `JNI_OnLoad`.)*
4. Rebuild, page-align (critical on Android 6+ when `extractNativeLibs="false"`!), and re-sign the APK:
   ```bash
   apktool b unpacked -o unsigned.apk
   zipalign -p -f 4 unsigned.apk aligned.apk
   apksigner sign --ks my-debug.keystore --out signed.apk aligned.apk
   adb install -r signed.apk
   ```
   *(If you want `adb shell run-as com.company.game` access on a non-root phone, set `android:debuggable="true"` on the `<application>` tag in `AndroidManifest.xml` before rebuilding.)*

#### Step 2 — Watch Live Logs via `adb logcat`

`Sx::Log` automatically routes every `SX_LOG_*` call to Android's `__android_log_write` using the tag you passed (`"SxIL2CPP"` in the starter above, plus internal tags such as `"Init"` and `"Hook"`):

```bash
# Filter for your starter tag + SxIL2CPP internal tags:
adb logcat -s SxIL2CPP Init Hook

# Or clear old logs first and stream live:
adb logcat -c && adb logcat -s SxIL2CPP Init Hook
```

#### Step 3 — Pull Dumps & Crash Reports on Non-Root Devices

Because `Sx::Platform::Paths::WritableDir()` resolves to **`/data/data/<pkg>/files`** (without needing root or `WRITE_EXTERNAL_STORAGE`), direct `adb pull /data/data/...` is blocked by SELinux on non-root phones. You have two clean ways to retrieve files:

**Way A — Zero-Storage Live USB Streaming via `DevBridge` (Recommended for Development):**

Works even if the APK is **not** marked `android:debuggable="true"`. Build with `SX_ENABLE_DEVBRIDGE=1` (Debug only), start `Sx::DevBridge::Start()`, and forward TCP port **`9229`** (the default `Sx::DevBridge::Options::port`; if you configured a custom port such as `8765`, forward that port instead):

```bash
# Forward local PC port 9229 -> device loopback 127.0.0.1:9229 over USB/emulator ADB
adb forward tcp:9229 tcp:9229

# Open http://127.0.0.1:9229 in your browser for the built-in SxExplorer UI,
# OR use the zero-pip Python CLI:
python tools/sx_cli.py connect 127.0.0.1:9229

# Stream a full JSON dump straight to your PC without writing to device storage:
python tools/sx_cli.py connect 127.0.0.1:9229 --dump-out android_dump.json
```

**Way B — Pull Files via `run-as` (Debuggable Repackaged APK):**

```bash
# List dumps / crash logs written to Paths::WritableDir():
adb shell run-as com.company.game ls -la files

# Copy a dump or CrashGuard report to your PC:
adb exec-out run-as com.company.game cat files/sx_last_crash.txt > sx_last_crash.txt
```

---

### 8.2 Root Workflow (Zygisk / Magisk / KernelSU / Native Injector)

On a rooted phone or rooted emulator:

1. **Deploy via Zygisk or Injector:**
   - **Zygisk module (recommended on root):** Place `libmymod.so` inside your Zygisk module's `zygisk/<abi>.so` (or `dlopen` it from your Zygisk `postAppSpecialize` hook when `nice_name` matches `com.company.game`).
   - **Runtime injector:** Push `libmymod.so` to `/data/local/tmp/libmymod.so`, `chmod 755`, and inject into `pidof com.company.game`.
2. **Verify Both Libraries Are Loaded in `/proc/<pid>/maps`:**
   ```bash
   adb shell su -c "grep -E 'libil2cpp|libmymod' /proc/\$(pidof com.company.game)/maps"
   ```
   Confirm that both `libil2cpp.so` and `libmymod.so` appear under the **same ABI architecture**.
3. **Pull Dumps Directly with Root:**
   ```bash
   # Copy out of /data/data/<pkg>/files/ to /data/local/tmp, then adb pull:
   adb shell su -c "cp /data/data/com.company.game/files/sx_last_crash.txt /data/local/tmp/"
   adb pull /data/local/tmp/sx_last_crash.txt .
   ```
   *(Or use `DevBridge` over `adb forward tcp:9229 tcp:9229` just like in Non-Root mode!)*

---

## 9. Dedicated Emulator & Beginner Troubleshooting Table

| Symptom / Error Message | Root Cause | Exact Fix |
| --- | --- | --- |
| `dlopen failed: "libmymod.so" is 64-bit instead of 32-bit` (or `32-bit instead of 64-bit`) / `EM_X86_64` vs `EM_AARCH64` / `EM_ARM` mismatch on BlueStacks / MuMu / LDPlayer | Your `.so` ABI doesn't match the game's `libil2cpp.so` ABI — most often building `x86_64` for an ARM-only APK running under **`libhoudini`** / **`libndk_translation`**. | Check the APK's real ABI ([Section 2](#2-crucial-first-step-how-to-check-your-target-games-real-abi-phones--emulators)) and rebuild `libmymod.so` for that exact ABI (`arm64-v8a` or `armeabi-v7a` for translated ARM APKs; `x86_64` only if `lib/x86_64/libil2cpp.so` exists). Check `Sx::Platform::Env::DiagnoseAbiMismatch()` in `logcat`. |
| `dlopen failed: library "libc++_shared.so" not found` | Your `.so` was linked against `c++_shared`, and the target Unity APK does not ship `libc++_shared.so`. | Switch to static C++ STL: pass **`-DANDROID_STL=c++_static`** in Gradle/CMake (`build.gradle`) or set **`APP_STL := c++_static`** in `jni/Application.mk`, then rebuild cleanly. |
| Game uses Split APKs / App Bundle (`extractNativeLibs="false"`), and `libil2cpp.so` is inside `split_config.arm64_v8a.apk!/lib/arm64-v8a/libil2cpp.so` | Hand-rolled loaders hardcode `/data/app/.../lib/arm64/libil2cpp.so` or fail to find zip-mapped `.so` entries. | **`SxIL2CPP_v2` handles this automatically** — `DynLib` walks `dl_iterate_phdr` and preserves the full `dlpi_name` path without `dlopen` refcount leaks. Just pass `"libil2cpp.so"` (the default `SX_GAME_ASSEMBLY_NAME`) to `Sx::InitAsync`. When repackaging your own `.so` into an APK with `extractNativeLibs="false"`, run `zipalign -p -f 4` before signing so `.so` entries are page-aligned. |
| Crash or illegal instruction (`SIGILL` / `SIGSEGV`) on **`armeabi-v7a`** when hooking or inspecting raw RVAs manually | On 32-bit ARM, **Thumb** function pointers have **bit 0 set** (`addr \| 1`). Computing raw byte offsets or reading prologue bytes without clearing bit 0 misaligns by 1 byte, while calling a Thumb function without bit 0 switches the CPU into ARM mode! | Always use **`Sx::Hook::SmartRouter`** / **`Sx::Hook`** (which preserve Thumb interworking automatically). When inspecting instruction bytes or computing relative offsets manually, use **`Sx::Platform::IsThumbAddress(addr)`** and **`Sx::Platform::StripThumbBit(addr)`** (`include/SxIL2CPP/Platform/DynLib.hpp`). |
| `Sx::Init()` returns `InitResult::ModuleNotFound`, or app freezes (ANR) on launch | Calling synchronous `Sx::Init()` inside `JNI_OnLoad` blocks Android's loader thread before Unity loads `libil2cpp.so`. | Always use non-blocking **`Sx::InitAsync(opts, &OnIl2CppReady, nullptr)`** inside `JNI_OnLoad` and return `JNI_VERSION_1_6` immediately ([Section 7](#7-complete-minimal-working-entrycpp-jni_onload-starter)). |
| `adb devices` does not list **BlueStacks** | Android Debug Bridge is disabled by default in BlueStacks, or a non-default port is used by a multi-instance VM. | In BlueStacks, open **Settings → Advanced → Enable Android Debug Bridge (ADB)** and note the port shown (usually `5555` for the first instance; `5565`, `5575`, etc. for extra instances). Then run **`adb connect 127.0.0.1:5555`** and verify with `adb devices`. |
| `DevBridge` connection refused (`http://127.0.0.1:9229` or `tools/sx_cli.py connect`) | Either ADB port forwarding wasn't set up, `SX_ENABLE_DEVBRIDGE` was `OFF`, or a custom port was configured in `Sx::DevBridge::Options::port`. | 1) Confirm `SX_ENABLE_DEVBRIDGE=ON` in your Debug build and check `logcat` for `"DevBridge listening at http://127.0.0.1:9229"`. 2) Run **`adb forward tcp:9229 tcp:9229`** (matching `Options::port` if you changed it). 3) Connect with `python tools/sx_cli.py connect 127.0.0.1:9229`. |
| `ndk-build` succeeds, but `Sx::Hook::Install` / `SmartRouter` inline hooks return `Status::Unsupported` (`ActiveBackend() == Backend::None`) | `SX_DOBBY_PREBUILT_DIR` was not defined before `include .../build/Android.mk`, so `build/Android.mk` defaulted `SX_ENABLE_HOOKS` to `0`. | Run `scripts/prebuild_dobby.ps1` (Windows) or `scripts/prebuild_dobby.sh` (Linux/macOS), set `SX_DOBBY_PREBUILT_DIR` **above** `include $(LOCAL_PATH)/SxIL2CPP_v2/build/Android.mk` ([Section 5](#5-method-b-ndk-build-buildandroidmk--buildapplicationmk)), and rebuild with `ndk-build -B`. |

---

## 10. Next Steps & Cross-References

- **Sibling Platform Setup Guides:**
  - [Windows Setup Guide](Windows.md) (Visual Studio 2022 `.vcxproj`/`.props`, CMake, MinHook, Wine/Proton/Steam Deck)
  - [Linux Setup Guide](Linux.md) (CMake, prebuilt static Dobby, `x86_64` & `aarch64`)
  - [iOS Setup Guide](iOS.md) (Non-Jailbroken Titanox 6-Hook Budget & Jailbroken Dobby/Substrate via Theos)
- **Core & Subsystem References:**
  - [Platforms.md](../Platforms.md) — Full Platform ABI matrix and `Platform/*` subsystem reference (`DynLib`, `SafeMem`, `Paths`, `Env`, `ModuleWatcher`)
  - [GettingStarted.md](../GettingStarted.md) — `config.h` toggles, `Sx::Init` / `InitAsync`, `ThreadGuard`, `Dispatcher`, and `BindingSet`
  - [Hooking.md](../Hooking.md) — `SmartRouter`, `HookHub`, `VTableHook`, `ScopedHook`, `Quiescence`, and `Sx::Memory::Patch`
  - [DevBridgeAndTooling.md](../DevBridgeAndTooling.md) — `DevBridge` live explorer, `CrashGuard`, `Watch`, `Tracer`, `Profile`, and `tools/sx_cli.py`
  - [APIReference.md](../APIReference.md) — Complete `Sx::Domain`, `Assembly`, `Image`, `Class`, `Method`, `Field`, `Object`, and `Query` API
  - [Dumpers.md](../Dumpers.md) — Standalone `Normal`, `Advanced`, `Json`, and `RunPipeline` runtime dumpers
- **Obsidian Vault Deep-Dive Recipe:**
  - [Recipe — Non-Root Android & BlueStacks Setup](../../obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md)
