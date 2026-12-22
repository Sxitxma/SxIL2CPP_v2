# Platforms, Build Systems & Platform Subsystem Reference

`SxIL2CPP_v2` is engineered for first-class parity across **Windows** (`x64`, `Win32/x86`), **Linux** (`x86_64`, `aarch64`), **Android** (Root & Non-Root: `arm64-v8a`, `armeabi-v7a`, `x86_64`, `x86` including BlueStacks/emulators), and **iOS** (Jailbroken & Non-Jailbroken: `arm64`, `arm64e`).

All hooking backends (`minhook`, `dobby`, `titanox`) are cleanly vendored inside `third_party/` and compiled **statically**, so your injected DLL / `.so` / `.dylib` ships with **zero external runtime dependencies**, **zero JNI**, and **zero ObjC/Foundation** requirements.

> **See also:** [GettingStarted.md](GettingStarted.md) (`config.h` & Core runtime) · [Hooking.md](Hooking.md) (`SmartRouter`, `HookHub`, `VTableHook`, Titanox) · [APIReference.md](APIReference.md) · [BinaryAnalysis.md](BinaryAnalysis.md) (`Memory::Patch` & `ImageView`) · [Cross-Platform Architecture](../obsidian_vault/01%20-%20Concepts/Cross-Platform%20Architecture.md) · [Platform & Core MOC](../obsidian_vault/02%20-%20Platform%20&%20Core/_Platform%20&%20Core%20MOC.md)

### Step-by-Step Beginner Setup Guides

Looking for a copy-paste, zero-assumption walkthrough for your target OS? Start with the dedicated setup guide below — the rest of this page is the cross-platform ABI matrix, `config.h` macro reference, quick build summary, and complete `Platform/*.hpp` API reference.

| Target Platform | Dedicated Setup Guide | Covered Toolchains, Modes & Pitfalls |
|---|---|---|
| **Windows** | [`setup/Windows.md`](setup/Windows.md) | `x64` & `Win32`/`x86`, Visual Studio 2022, CMake, MinHook, Loader-Lock-safe `DllMain`, Wine/Proton |
| **Linux** | [`setup/Linux.md`](setup/Linux.md) | `x86_64` & `aarch64`, CMake, static Dobby + prebuild, `LD_PRELOAD` / Steam |
| **Android** | [`setup/Android.md`](setup/Android.md) | Root & Non-Root, `arm64-v8a` / `armeabi-v7a` / `x86_64`, Gradle+CMake & `ndk-build`, BlueStacks/MuMu Native Bridge & Split-APK |
| **iOS** | [`setup/iOS.md`](setup/iOS.md) | Non-Jailbroken Titanox 6-hook limit + `.ipa` sideloading AND Jailbroken Rootless/Rootful Theos + Dobby/ElleKit/Substrate |

---

## 1. Platform & ABI Support Matrix

| Target Platform | Supported ABIs | Default Module (`SX_GAME_ASSEMBLY_NAME`) | Static Hooking Backend (`third_party/`) | Executable `.text` Patching (`Memory::Patch`) | Special Platform Guarantees |
|---|---|---|---|---|---|
| **Windows** | `x64`, `Win32` (`x86`) | `GameAssembly.dll` | **MinHook** (`third_party/minhook/`) | `VirtualProtect` + exact perm restore | MSVC VS2022 `.vcxproj`/`.props` + CMake; Wine/Proton/Steam Deck detection (`Env`); `LdrRegisterDllNotification` async watch. |
| **Linux** | `x86_64`, `aarch64` (`arm64`) | `libil2cpp.so` | **Dobby** (`third_party/dobby/`) | `/proc/self/maps` perm capture + `mprotect` | Transitive `dl` + `pthread`; optional `SX_DOBBY_PREBUILT_DIR` fast-path; ELF `DT_SYMTAB`/`DT_GNU_HASH` export walk + `NT_GNU_BUILD_ID`. |
| **Android (Root & Non-Root)** | `arm64-v8a`, `armeabi-v7a`, `x86_64`, `x86` | `libil2cpp.so` | **Dobby** (`third_party/dobby/`) | `/proc/self/maps` perm capture + `mprotect` | Split-APK (`base.apk!/lib/...`) safe `DynLib`; zero-JNI `Paths` via `/proc/self/cmdline`; ARM32 Thumb bit helpers; `libhoudini`/`libndk_translation` ABI mismatch detector; non-root `Sx::Watch` page traps. |
| **iOS (Jailbroken)** | `arm64`, `arm64e` (PAC) | `UnityFramework` (fallback: main binary) | **Dobby** (`SX_IOS_JAILBROKEN=1`) or **ElleKit/Substrate** (`SX_IOS_USE_SUBSTRATE=1`) | `vm_protect(VM_PROT_COPY)` + `mach_vm_remap` CoW bypass | Full `arm64e` PAC (`SX_STRIP_PAC` / `SX_SIGN_PAC_FN`); zero ObjC/Foundation; Mach-O `LC_DYLD_EXPORTS_TRIE` + `LC_SYMTAB` walk + `LC_UUID`. |
| **iOS (Non-Jailbroken / Sideloaded)** | `arm64`, `arm64e` (PAC) | `UnityFramework` (fallback: main binary) | **Audited Titanox** (`third_party/titanox/`, `SX_IOS_JAILBROKEN=0`) | Returns `PatchStatus::CodesignForbidden` on `.text` (writable data pages succeed) | **Strict 6-HW-breakpoint budget** (`DBGBVR0..5`) + NX `EngineHint::Page` fallback; zero-slot `ICallHook`/`VTableHook`/`HookHub`/`Unity::Lifecycle`/`Tracer`/`ManagedCallback`; `mach_vm_read_overwrite` non-signaling reads. |

### Vendored `third_party/` Static Libraries Layout

```text
SxIL2CPP_v2/
├── third_party/
│   ├── minhook/          # Windows x64 (hde64.c) & Win32 (hde32.c) static inline hooks
│   │   ├── include/
│   │   └── src/
│   ├── dobby/            # Linux, Android & Jailbroken iOS static inline hooks (dobby_static)
│   │   ├── include/
│   │   ├── source/
│   │   └── CMakeLists.txt
│   └── titanox/          # Non-Jailbroken iOS ARM64 HW-breakpoint & NX page engine (zero ObjC)
│       ├── include/      # hook.h, titanox_hook.h, titanox_orig.h
│       ├── src/          # hook.c, mach_excServer.c
│       └── CHANGES.md    # Full audit & optimization log (12 fixes + 5 hot-path optimizations)
├── build/
│   ├── Android.mk        # Android ndk-build static module with full opt-in toggle parity
│   ├── Application.mk
│   └── SxIL2CPP_v2.theos.mk  # Drop-in iOS Theos Makefile snippet
└── scripts/
    ├── prebuild_dobby.sh     # Prebuild per-arch libdobby.a (Linux / Android / iOS)
    └── prebuild_dobby.ps1    # Windows PowerShell helper for prebuilding Android libdobby.a
```

---

## 2. Manual vs. Auto-Detect `config.h` Macros

By default, [`config.h`](../config.h) defines `SX_AUTO_DETECT_PLATFORM 1`, detects OS and CPU architecture automatically from compiler predefined macros, normalizes all unset `SX_PLATFORM_*` / `SX_ARCH_*` macros to `0`, and validates at compile time that **exactly one** platform and **exactly one** architecture are selected.

```cpp
// Manual override when cross-compiling with custom toolchains (define via -D or edit config.h)
#define SX_AUTO_DETECT_PLATFORM 0
#define SX_PLATFORM_IOS         1
#define SX_ARCH_ARM64           1
#define SX_IOS_JAILBROKEN       0   // 0 = Non-JB Titanox (6 HW slots), 1 = JB Dobby/Substrate
```

| Derived Convenience Macro | Definition in `config.h` |
|---|---|
| `SX_PLATFORM_POSIX` | `1` on Android, iOS, or Linux; `0` on Windows. |
| `SX_ARCH_64BIT` / `SX_ARCH_32BIT` | `1`/`0` on `x64`/`arm64`; `0`/`1` on `x86`/`arm32`. |
| `SX_GAME_ASSEMBLY_NAME` | `"GameAssembly.dll"` (Win), `"libil2cpp.so"` (Android/Linux), `"UnityFramework"` (iOS) — overridable via `-DSX_GAME_ASSEMBLY_NAME=...`. |

> **Rule:** Always write `#if SX_PLATFORM_ANDROID`, never `#ifdef SX_PLATFORM_ANDROID`. See [GettingStarted.md](GettingStarted.md) for the complete list of all 11 feature toggles.

---

## 3. Platform Build & Integration Guides

> **Need the full beginner walkthrough with prerequisites, starter entrypoints, deployment, and troubleshooting?** Jump straight to your OS guide:

| OS | Step-by-Step Beginner Setup Guide | Scope |
|---|---|---|
| **Windows** | [`setup/Windows.md`](setup/Windows.md) | `x64` & `Win32`/`x86`, Visual Studio 2022, CMake, MinHook, Loader-Lock-safe `DllMain`, Wine/Proton |
| **Linux** | [`setup/Linux.md`](setup/Linux.md) | `x86_64` & `aarch64`, CMake, static Dobby + prebuild, `LD_PRELOAD` / Steam |
| **Android** | [`setup/Android.md`](setup/Android.md) | Root & Non-Root, `arm64-v8a` / `armeabi-v7a` / `x86_64`, Gradle+CMake & `ndk-build`, BlueStacks/MuMu Native Bridge & Split-APK |
| **iOS** | [`setup/iOS.md`](setup/iOS.md) | Non-Jailbroken Titanox 6-hook limit + `.ipa` sideloading AND Jailbroken Rootless/Rootful Theos + Dobby/ElleKit/Substrate |

### 3.1 Windows (Visual Studio 2022 or CMake)

- **Architectures:** `x64`, `Win32` (`x86`)
- **Hooking Backend:** Static **MinHook** (`buffer.c`, `hook.c`, `trampoline.c`, plus `hde64.c` on `x64` or `hde32.c` on `Win32`)

#### Option A: Visual Studio 2022 (`SxIL2CPP_v2.vcxproj` + 1-Click `.props`)

1. Add `SxIL2CPP_v2.vcxproj` to your solution (`Debug|x64`, `Release|x64`, `Debug|Win32`, `Release|Win32`).
2. Right-click your DLL project → **Add → Reference** → check `SxIL2CPP_v2`.
3. Open **Property Manager** and import [`SxIL2CPP_v2.props`](../SxIL2CPP_v2.props) into your consumer project — this sets `/std:c++20`, `ConformanceMode=true`, `$(SxIL2CPPDir)`, and include paths automatically.
4. Include `./SxIL2CPP_v2/include.h` (or any modular header such as `./SxIL2CPP_v2/core.h`).

> When `SX_ENABLE_DEVBRIDGE == 1`, `src/DevBridge/DevBridge.cpp` automatically links `ws2_32.lib` on MSVC via `#pragma comment(lib, "ws2_32.lib")`.

#### Option B: CMake Modular Static Targets ([`CMakeLists.txt`](../CMakeLists.txt))

| CMake Target | Toggle | Contents |
|---|---|---|
| `SxIL2CPP::Core` | Always built | `Platform/*`, `Core/*` (+ `Profile.cpp` if `SX_ENABLE_PROFILES=ON`), `Memory/Patch`, `API/*`, `System/*`, `Unity/*` (+ `Coroutine.cpp` if `SX_ENABLE_COROUTINES=ON`), and zero-dependency `VTableHook`. |
| `SxIL2CPP::Hooks` | Always built (`SX_ENABLE_HOOKS` controls backend) | `Quiescence`, `Hook`, `HookHub`, `SmartRouter` + static MinHook / Dobby / Titanox. |
| `SxIL2CPP::Inspector` | Always built | `ObjectInspector`, `ObjectScanner`. |
| `SxIL2CPP::Dumper` | `SX_ENABLE_DUMPER=ON` | **100% standalone** `Normal`, `Advanced`, `Json`, `DumperPipeline` (zero `Core`/`API` dependency). |
| `SxIL2CPP::Binary` | `SX_ENABLE_BINARY_ANALYSIS=ON` | `ImageView`, `Pattern`, `XRefEngine`, `GlobalMetadata`, `ExportRecovery`. |
| `SxIL2CPP::Tracer` | `SX_ENABLE_TRACER=ON` | Zero-HW-slot `MethodInfo::invoker_method` call tracer & Perfetto exporter. |
| `SxIL2CPP::Watch` | `SX_ENABLE_WATCH=ON` | Field diff watcher & 4-platform write traps. |
| `SxIL2CPP::CrashGuard` | `SX_ENABLE_CRASHGUARD=ON` | Crash diagnostics & report generator. |
| `SxIL2CPP::DevBridge` | `SX_ENABLE_DEVBRIDGE=ON` | Remote HTTP/WebSocket JSON-RPC explorer (transitively links `ws2_32` on Windows). |
| `SxIL2CPP::SxIL2CPP_v2` | Umbrella | Links `Core`, `Hooks`, `Inspector`, plus every enabled optional/opt-in target. |

```cmake
cmake_minimum_required(VERSION 3.20)
project(MyUnityMod LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Opt-in modules (all OFF by default)
# set(SX_ENABLE_PROFILES ON CACHE BOOL "" FORCE)
# set(SX_ENABLE_BINARY_ANALYSIS ON CACHE BOOL "" FORCE)

add_subdirectory(SxIL2CPP_v2)

add_library(MyUnityMod SHARED dllmain.cpp)
target_link_libraries(MyUnityMod PRIVATE SxIL2CPP::SxIL2CPP_v2)
# Or link lean targets directly:
# target_link_libraries(MyUnityMod PRIVATE SxIL2CPP::Core SxIL2CPP::Dumper)
```

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DSX_WARNINGS_AS_ERRORS=ON
cmake --build build --config Release
```

> **Wine / Proton / Steam Deck:** Use `Sx::Platform::Env::IsWineOrProton()` and `IsSteamDeck()` to adapt overlay graphics or data paths when your Windows DLL runs under Steam Proton.

---

### 3.2 Linux (CMake — `x86_64` & `aarch64`)

- **Default Module:** `libil2cpp.so`
- **Hooking Backend:** Static **Dobby** (`dobby_static`), transitively linking `dl` and `pthread`

```cmake
cmake_minimum_required(VERSION 3.20)
project(MyLinuxMod LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(SxIL2CPP_v2)

add_library(MyLinuxMod SHARED entry.cpp)
target_link_libraries(MyLinuxMod PRIVATE SxIL2CPP::SxIL2CPP_v2)
```

```bash
# Fast-path: prebuild libdobby.a once per architecture to skip building Dobby on clean builds
./SxIL2CPP_v2/scripts/prebuild_dobby.sh --target linux --arches "x86_64 aarch64" --out ./dobby_prebuilt
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DSX_DOBBY_PREBUILT_DIR="$(pwd)/dobby_prebuilt"
cmake --build build -j
```

---

### 3.3 Android (Root & Non-Root — Android Studio / NDK / BlueStacks)

> **See also:** [Recipe - Non-Root Android & BlueStacks Setup](../obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md)

- **Architectures:** `arm64-v8a`, `armeabi-v7a`, `x86_64`, `x86`
- **Default Module:** `libil2cpp.so`
- **Hooking Backend:** Static **Dobby** (`third_party/dobby/`), transitively linking `log` and `dl`
- **Non-Root & Split-APK Design:**
  - `DynLib` preserves full `dlpi_name` paths (including Android 7+ `base.apk!/lib/arm64-v8a/libil2cpp.so` when `extractNativeLibs="false"`) with **zero `dlopen(..., RTLD_NOLOAD)` refcount leaks**.
  - `Platform::Paths::WritableDir()` and `CacheDir()` resolve `/data/data/<pkg>/files` and `/data/data/<pkg>/cache` from `/proc/self/cmdline` with **zero JNI** (fallback: `/data/local/tmp/SxIL2CPP`).
  - `SafeMem::ReadNoFault` uses `process_vm_readv` with an automatic non-signaling pipe fallback under strict Android seccomp filters, and `TryRead` chains `SIGSEGV`/`SIGBUS` cleanly to Android `libsigchain` and IL2CPP.
  - `Sx::Watch` Tier 2 uses non-root one-shot `mprotect(PROT_READ)` page traps (never requiring `ptrace` or root).

#### Option A: Android Studio (Gradle + CMake — Recommended)

In `app/build.gradle`:

```groovy
android {
    defaultConfig {
        ndk {
            // Include x86_64 for emulators (BlueStacks, MuMu, AVD)
            abiFilters "arm64-v8a", "armeabi-v7a", "x86_64"
        }
        externalNativeBuild {
            cmake {
                cppFlags "-std=c++20 -fexceptions -frtti"
                // Optional prebuilt Dobby fast-path:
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

add_subdirectory(SxIL2CPP_v2)

add_library(MyAndroidMod SHARED native-lib.cpp)
target_link_libraries(MyAndroidMod PRIVATE SxIL2CPP::SxIL2CPP_v2) # links log + dl
```

#### Option B: `ndk-build` ([`build/Android.mk`](../build/Android.mk))

Prebuild static `libdobby.a` per ABI to enable Dobby inline hooks with `ndk-build` (if `SX_DOBBY_PREBUILT_DIR` is omitted, `SX_ENABLE_HOOKS` defaults to `0`, keeping `VTableHook` and the full toolkit active):

```powershell
# Windows PowerShell
.\SxIL2CPP_v2\scripts\prebuild_dobby.ps1 -Abis arm64-v8a,armeabi-v7a,x86_64 -OutDir .\dobby_prebuilt
# Linux/macOS Bash:
# ./SxIL2CPP_v2/scripts/prebuild_dobby.sh --target android --abis "arm64-v8a armeabi-v7a x86_64" --out ./dobby_prebuilt
```

In `jni/Android.mk`:

```makefile
LOCAL_PATH := $(call my-dir)

# Configure toggles BEFORE including build/Android.mk
SX_DOBBY_PREBUILT_DIR := $(LOCAL_PATH)/dobby_prebuilt
SX_ENABLE_DUMPER      ?= 1
SX_ENABLE_PROFILES    ?= 0
SX_ENABLE_CRASHGUARD  ?= 0
SX_ENABLE_DEVBRIDGE   ?= 0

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

#### Emulator, BlueStacks & Native-Bridge Notes

- **Match the APK's `libil2cpp.so` ABI:** On BlueStacks, MuMu, LDPlayer, Nox, AVD/QEMU, Genymotion, or MEmu, ARM-only APKs run under `libhoudini` or `libndk_translation`. Always log `Sx::Platform::Env::DiagnoseAbiMismatch()` at startup so you catch ARM-under-translation vs. native `x86_64` mismatches immediately.
- **Never block `JNI_OnLoad`:** Call `Sx::InitAsync(...)` inside `JNI_OnLoad` (or your library constructor) rather than blocking on `Sx::Init()`.
- **Writable Paths:** Always write dumps, `Profile` caches, and `CrashGuard` reports under `Sx::Platform::Paths::WritableDir()` or `CacheDir()`.

---

### 3.4 iOS (Jailbroken & Non-Jailbroken — Theos / CMake)

> **See also:** [Hooking.md](Hooking.md) · [Non-JB iOS 6-Hook Budget Strategy](../obsidian_vault/01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) · [Titanox Non-JB iOS](../obsidian_vault/06%20-%20Hooking%20&%20Memory/Titanox%20Non-JB%20iOS.md) · [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)

- **Architectures:** `arm64`, `arm64e` (automatic Pointer Authentication stripping/signing via `SX_STRIP_PAC` / `SX_SIGN_PAC_FN`)
- **Default Module:** `UnityFramework` (automatic main-binary `_dyld_get_image_header(0)` fallback; Mach-O `LC_DYLD_EXPORTS_TRIE` + bounds-validated `LC_SYMTAB` walking)
- **Zero ObjC / Foundation:** Every header, `Paths` (`$HOME/Documents`), `Env`, `SafeMem`, `Titanox`, and `Dumper` compiles as pure C/C++20.

#### Theos `Makefile` Setup ([`build/SxIL2CPP_v2.theos.mk`](../build/SxIL2CPP_v2.theos.mk))

```makefile
TARGET := iphone:clang:latest:14.0
ARCHS  := arm64

include $(THEOS)/makefiles/common.mk

TWEAK_NAME := MyUnityTweak

# Configure BEFORE including SxIL2CPP_v2.theos.mk
SX_IOS_JAILBROKEN    ?= 0   # 0 = Non-JB Titanox (max 6 HW hooks), 1 = JB Dobby/Substrate
SX_IOS_USE_SUBSTRATE ?= 0   # 1 = ElleKit / Cydia Substrate MSHookFunction (skips Dobby)
SX_ENABLE_DUMPER     ?= 1
SX_ENABLE_PROFILES   ?= 0
SX_ENABLE_CRASHGUARD ?= 0
SX_ENABLE_DEVBRIDGE  ?= 0
# Optional for JB Dobby: SX_DOBBY_LIB := ./dobby_prebuilt/arm64/libdobby.a

SXIL2CPP_DIR := ./SxIL2CPP_v2
include $(SXIL2CPP_DIR)/build/SxIL2CPP_v2.theos.mk

$(TWEAK_NAME)_FILES   := Tweak.mm $(SXIL2CPP_SOURCES)
$(TWEAK_NAME)_CFLAGS  := $(SXIL2CPP_CFLAGS)
$(TWEAK_NAME)_CCFLAGS := -std=c++20 $(SXIL2CPP_CCFLAGS)
$(TWEAK_NAME)_LDFLAGS := $(SXIL2CPP_LDFLAGS)

include $(THEOS_MAKE_PATH)/tweak.mk
```

#### Non-Jailbroken (`SX_IOS_JAILBROKEN=0`) vs. Jailbroken (`SX_IOS_JAILBROKEN=1`) Matrix

| Capability | Non-Jailbroken (`SX_IOS_JAILBROKEN=0`) | Jailbroken (`SX_IOS_JAILBROKEN=1`) |
|---|---|---|
| **Native Hook Engine** | Audited **Titanox** (`third_party/titanox/`): ARM64 HW breakpoints (`DBGBVR0..5`, `EngineHint::Hardware`) + NX page faults (`EngineHint::Page`) | Static **Dobby** (`third_party/dobby/`) or dynamic **ElleKit / Cydia Substrate** (`SX_IOS_USE_SUBSTRATE=1`) |
| **Max Active HW Hooks** | **Strict 6-hook hardware limit** (`Sx::Hook::MaxHooks()`). Use `SmartRouter` (`ICall` → `VTable` → `PageFault` → `HookHub` sharing) to intercept 20–50+ methods within 0–2 HW slots! | Unlimited |
| **Calling Originals (`orig`)** | **Never** invoke raw `Hook::Original()` directly — Titanox uses thread-local single-step pass-through (`ArmOriginalCall` with 8-deep per-thread `arm_stack` for nested calls). Always call through `ScopedHook::Original(...)`, `HookContext::Original(...)`, or `SmartHookHandle::CallMethodOriginal<Ret>(...)` (which evaluate arguments **before** arming). | Standard inline trampoline (the same `ScopedHook` / `HookContext` / `SmartHookHandle` API works identically on both modes) |
| **Zero-Slot Unlimited Features** | `ICallHook`, `VTableHook` (PAC-signed), `HookHub` sharing (32 zero-JIT stubs/sig), `Unity::Lifecycle`, `ManagedCallback` closures, `Sx::Tracer` — **all 0 HW slots, 100% W^X safe** | Unlimited |
| **Executable `.text` Patching** | Forbidden by iOS codesigning (`Sx::Memory::Patch` returns `PatchStatus::CodesignForbidden` on `.text`; writable data pages work) | Supported (`vm_protect(VM_PROT_COPY)` + `mach_vm_remap` CoW bypass) |
| **Safe Memory Inspection** | `SafeMem::ReadNoFault` (`mach_vm_read_overwrite`) never raises a Mach exception and never collides with Titanox | Same |
| **Live Debugging (`DevBridge`)** | `127.0.0.1:9229` over USB (`iproxy 9229 9229`) | Same (`iproxy` or authenticated LAN) |

> **Audited Titanox Hardening ([`third_party/titanox/CHANGES.md`](../third_party/titanox/CHANGES.md)):** The vendored Titanox engine includes 12 critical bug fixes (zero Mach port uref leaks on handled exceptions, exception-thread self-deadlock immunity, concurrent single-step preservation, mid-step unhook cleanup, 8-deep per-thread `arm_stack` for nested original calls, strict `EXC_BREAKPOINT`/`is_exec_fault` validation so real IL2CPP `NullReferenceException` faults propagate cleanly, `arm64e` PAC stripping & 4-byte alignment checks, multi-thread NX page refcounting) and 5 hot-path optimizations (zero-syscall `g_hw_fast` dispatch when no thread is stepping, `os_unfair_lock`, compact swap-remove `g_steps`, zero Foundation/ObjC).

---

### 3.5 Multi-ABI Testing, Header Hygiene Gate & CI

`SxIL2CPP_v2` includes a portable Win32/POSIX mock IL2CPP runtime (`tests/MockGameAssembly.cpp` + `tests/TestRunner.cpp`) testing 4 Unity ABI profiles plus a strict zero-`-I` header hygiene compilation gate:

```powershell
cmake -S . -B build_test -A x64 `
  -DSX_WARNINGS_AS_ERRORS=ON `
  -DSX_HEADER_HYGIENE_TESTS=ON `
  -DSX_BUILD_TESTS=ON
cmake --build build_test --config Release
ctest --test-dir build_test -C Release --output-on-failure
```

| `SX_MOCK_PROFILE` | Simulated Unity / IL2CPP Runtime |
|---|---|
| `default` | Modern IL2CPP (`Unity 2021.2+` / CoreFX `Nullable`, standard `il2cpp_*` exports) |
| `unity2022_corefx` | Unity 2022.x CoreFX container & delegate layouts |
| `unity2019_mono` | Unity 2019 Mono 4-word `MethodInfo`, static dummy `this`, Mono `Nullable`/`Dictionary` |
| `unity6_obfuscated` | Unity 6 96-byte `MethodInfo` slab, `FindObjectsByType`, `*_Injected` probe, and obfuscated `game_il2cpp_*_wasting_your_life` exports |

---

## 4. Platform Subsystem API Reference (`include/SxIL2CPP/Platform/*.hpp`)

All **6 headers** in `include/SxIL2CPP/Platform/` are included by [`core.h`](../core.h) and [`include.h`](../include.h), expose zero OS headers publicly, and live under `namespace Sx::Platform`.

### 4.1 Platform, Compiler & `arm64e` PAC Helpers (`Platform/Platform.hpp`)

> **See also:** [Platform & ABI](../obsidian_vault/02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md) · [GettingStarted.md](GettingStarted.md) (`config.h`)

| Macro / Symbol | Value / Signature | Description |
|---|---|---|
| `SX_PTR_SIZE` | `8` (`SX_ARCH_64BIT`) or `4` (`SX_ARCH_32BIT`) | Compile-time pointer byte width. |
| `SX_COMPILER_MSVC` / `SX_COMPILER_CLANG` / `SX_COMPILER_GCC` | `0` or `1` | Active compiler detection flags. |
| `SX_FORCEINLINE` / `SX_NOINLINE` | Compiler-specific attribute | `__forceinline`/`__declspec(noinline)` on MSVC; `always_inline`/`noinline` on Clang/GCC. |
| `SX_HAS_PAC` | `1` when `__has_feature(ptrauth_calls)` (`arm64e`), else `0` | Guards `<ptrauth.h>` inclusion. |
| `SX_STRIP_PAC(ptr)` | Macro → `Sx::Platform::Detail::StripPacValue(ptr)` | Strips `ptrauth_key_function_pointer` signature bits from pointer or integer address on `arm64e`; zero-cost identity elsewhere. |
| `SX_SIGN_PAC_FN(ptr)` | Macro → `Sx::Platform::Detail::SignPacFnValue(ptr)` | Strips and re-signs a function pointer with `ptrauth_key_function_pointer` (`discriminator = 0`) on `arm64e`; zero-cost identity elsewhere. |
| `Sx::Platform::IsWindows` / `IsAndroid` / `IsIOS` / `IsLinux` / `IsPosix` / `Is64Bit` / `HasPac` | `constexpr bool` | Clean `if constexpr` predicates mirroring `config.h` macros. |
| `Sx::Platform::PointerSize` | `constexpr std::size_t PointerSize = sizeof(void*);` | Compile-time pointer size constant. |

---

### 4.2 Dynamic Library, Export Enumeration & ARM32 Thumb Helpers (`Platform/DynLib.hpp`)

> **See also:** [DynLib](../obsidian_vault/02%20-%20Platform%20&%20Core/DynLib.md) · [GettingStarted.md](GettingStarted.md) (`Exports`)

| Symbol (`Sx::Platform`) | Signature / Members | Description |
|---|---|---|
| `ModuleHandle` | `{ void* native = nullptr; uintptr_t base = 0; constexpr bool Valid() const noexcept; constexpr explicit operator bool() const noexcept; }` | Cross-platform loaded image handle (`HMODULE` on Win, `dl_iterate_phdr` base/handle on ELF, `mach_header*` + slide base on iOS). |
| `GetLoadedModule(name)` | `ModuleHandle GetLoadedModule(std::string_view name) noexcept` | Finds an already-loaded module (`"GameAssembly.dll"`, `"libil2cpp.so"`, `"UnityFramework"`) without leaking OS handle refcounts (Split-APK `base.apk!/lib/...` safe on Android). |
| `WaitForModule(name, timeoutMs)` | `ModuleHandle WaitForModule(std::string_view name, uint32_t timeoutMs = SX_INIT_TIMEOUT_MS) noexcept` | Polls until the named module appears or `timeoutMs` elapses. |
| `GetSymbol(mod, symbolName)` | `void* GetSymbol(const ModuleHandle& mod, std::string_view symbolName) noexcept` | Exact exported symbol lookup (`GetProcAddress` / `dlsym` / Mach-O symbol lookup). |
| `ExportEnumCallback` | `using ExportEnumCallback = bool (*)(std::string_view name, void* addr, void* userData);` | Callback invoked per exported symbol. Return `true` to continue, `false` to stop early. **`name` is valid only during the callback** (Mach-O trie reuses a stack buffer). |
| `EnumerateExports(mod, cb, ud)` | `bool EnumerateExports(ModuleHandle mod, ExportEnumCallback cb, void* userData) noexcept` | Single-pass `O(S)` export table walk: PE Export Directory on Windows, ELF `DT_SYMTAB`/`DT_GNU_HASH` on Linux/Android, Mach-O `LC_DYLD_EXPORTS_TRIE` + `LC_SYMTAB` fallback on iOS. |
| `FindExportContaining(mod, substr)` | `void* FindExportContaining(const ModuleHandle& mod, std::string_view substr) noexcept` | Returns the first export address whose name contains `substr`. |
| `IsThumbAddress(addr)` | `constexpr bool IsThumbAddress(uintptr_t addr) noexcept` | On `SX_ARCH_ARM32`, returns `(addr & 1u) != 0`; `false` elsewhere. |
| `StripThumbBit(addr)` | `constexpr uintptr_t StripThumbBit(uintptr_t addr) noexcept` | On `SX_ARCH_ARM32`, clears bit 0 (`addr & ~1u`) before inspecting code bytes or computing offsets; identity elsewhere. |
| `GetModuleBase(mod)` | `uintptr_t GetModuleBase(const ModuleHandle& mod) noexcept` | Returns runtime load base address of `mod`. |
| `CurrentThreadId()` | `uint64_t CurrentThreadId() noexcept` | Returns a stable OS-level unique thread ID (`GetCurrentThreadId` / `gettid` / `pthread_threadid_np`). |

---

### 4.3 Non-Signaling & Fault-Guarded Memory Access (`Platform/SafeMem.hpp`)

> **See also:** [SafeMem](../obsidian_vault/02%20-%20Platform%20&%20Core/SafeMem.md) · [BinaryAnalysis.md](BinaryAnalysis.md) (`ImageView`) · [Hooking.md](Hooking.md)

| Function (`Sx::Platform::SafeMem`) | Signature | Backend Implementation & Safety Contract |
|---|---|---|
| `ReadNoFault(addr, out, size)` | `bool ReadNoFault(const void* addr, void* out, size_t size) noexcept` | **Kernel-checked, non-signaling read** — never raises `SIGSEGV`/`SIGBUS` or Win32 SEH exceptions (100% safe under debuggers, Titanox Mach exception handler, and Android `libsigchain`): Windows `ReadProcessMemory(GetCurrentProcess(), ...)`; Linux/Android `process_vm_readv` (+ non-signaling pipe fallback under seccomp); iOS `mach_vm_read_overwrite` / `vm_read_overwrite`. |
| `ReadNoFault<T>(addr, out)` | `template <typename T> requires std::is_trivially_copyable_v<T> bool ReadNoFault(const void* addr, T& out) noexcept` | Typed non-signaling read into `out`. |
| `TryReadBytes(addr, out, size)` | `bool TryReadBytes(const void* addr, void* out, size_t size) noexcept` | Fast trap-guarded read: MSVC SEH `__try`/`__except` (`EXCEPTION_ACCESS_VIOLATION` / `EXCEPTION_IN_PAGE_ERROR`) on Windows; chained thread-local `sigaction(SIGSEGV/SIGBUS)` + `sigsetjmp`/`siglongjmp` on POSIX (forwards unrelated faults to IL2CPP, `libsigchain`, or Titanox). |
| `TryRead<T>(addr, out)` | `template <typename T> requires std::is_trivially_copyable_v<T> bool TryRead(const void* addr, T& out) noexcept` | Typed trap-guarded read into `out`. |
| `SafeCall(fn, ctx)` | `bool SafeCall(void (*fn)(void*), void* ctx) noexcept` | Executes `fn(ctx)` inside a hardware fault guard; returns `false` on fault or null `fn`. **MANDATORY CONTRACT:** `fn` must be a **trivial/leaf function ONLY** — never acquire locks, allocate heap memory, construct C++ RAII objects with destructors, throw exceptions, or call reentrant runtime APIs (faults unwind via SEH/`siglongjmp` without running destructors). |
| `IsReadable(addr, size)` | `bool IsReadable(const void* addr, size_t size) noexcept` | Non-signaling readability probe verifying **every page** spanned by `[addr, addr + size)` is currently readable. |

---

### 4.4 Zero-JNI / Zero-ObjC Cross-Platform Paths (`Platform/Paths.hpp`)

> **See also:** [Paths](../obsidian_vault/02%20-%20Platform%20&%20Core/Paths.md) · [Dumpers.md](Dumpers.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md)

| Function (`Sx::Platform::Paths`) | Signature | Resolution Per Platform |
|---|---|---|
| `WritableDir()` | `std::string WritableDir()` | **Windows:** `%LOCALAPPDATA%\SxIL2CPP` (fallback `%TEMP%\SxIL2CPP`, then `BinaryDir`). **Linux:** `$XDG_DATA_HOME/SxIL2CPP` (fallback `$HOME/.local/share/SxIL2CPP`, then `/tmp/SxIL2CPP`). **Android:** `/data/data/<pkg>/files` parsed from `/proc/self/cmdline` (fallback `/data/local/tmp/SxIL2CPP`, **zero JNI**). **iOS:** `$HOME/Documents` (fallback `/tmp`, **zero ObjC**). |
| `CacheDir()` | `std::string CacheDir()` | **Windows:** `%TEMP%\SxIL2CPP` (fallback `%LOCALAPPDATA%\SxIL2CPP\Cache`). **Linux:** `$XDG_CACHE_HOME/SxIL2CPP` (fallback `$HOME/.cache/SxIL2CPP`, then `/tmp/SxIL2CPP`). **Android:** `/data/data/<pkg>/cache` (fallback `/data/local/tmp/SxIL2CPP`). **iOS:** `$HOME/Library/Caches` (fallback `$HOME/tmp`, then `/tmp`). |
| `BinaryDir()` | `std::string BinaryDir()` | Directory containing the host executable (`GetModuleFileNameW`, `readlink("/proc/self/exe")`, or `_dyld_get_image_name(0)`). |
| `Join(a, b)` | `std::string Join(std::string_view a, std::string_view b)` | Joins two path segments using `'\\'` on Windows and `'/'` on POSIX, collapsing duplicate separators cleanly. |
| `EnsureDir(path)` | `bool EnsureDir(std::string_view path)` | Recursively creates missing directory components; returns `true` if `path` exists as a directory upon return. |

---

### 4.5 Event-Driven Module Watcher (`Platform/ModuleWatcher.hpp`)

> **See also:** [ModuleWatcher](../obsidian_vault/02%20-%20Platform%20&%20Core/ModuleWatcher.md) · [GettingStarted.md](GettingStarted.md) (`InitAsync`)

| Symbol (`Sx::Platform`) | Signature / Members | Behavior |
|---|---|---|
| `ModuleWatchHandle` | `{ uint64_t id = 0; constexpr explicit operator bool() const noexcept; }` | Opaque active watch token (`id == 0` only when `moduleName` is empty or `cb` is null). |
| `ModuleLoadedCallback` | `void (*)(ModuleHandle mod, void* userData)` | Called with a valid `ModuleHandle` when loaded, or an invalid `ModuleHandle{}` if a non-zero `timeoutMs` expires. **Always executes outside OS loader locks.** |
| `WatchModule(...)` | `ModuleWatchHandle WatchModule(std::string_view moduleName, ModuleLoadedCallback cb, void* userData = nullptr, uint32_t timeoutMs = 0) noexcept` | Fast path: if already loaded, invokes `cb` immediately and returns a valid handle whose cancellation is a safe no-op. Otherwise uses `LdrRegisterDllNotification` (Windows), `_dyld_register_func_for_add_image` (iOS), or adaptive backoff worker (Linux/Android). `timeoutMs == 0` watches indefinitely. |
| `CancelModuleWatch(handle)` | `void CancelModuleWatch(ModuleWatchHandle handle) noexcept` | Cancels an active watch. **Synchronous-cancel guarantee:** if `cb` is currently executing on another thread, blocks until `cb` returns so `userData` may be safely destroyed immediately afterward. |

---

### 4.6 Runtime Environment Fingerprinting & Build IDs (`Platform/Env.hpp`)

> **See also:** [Env](../obsidian_vault/02%20-%20Platform%20&%20Core/Env.md) · [GettingStarted.md](GettingStarted.md) (`Profile`) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) (`CrashGuard`)

| Function (`Sx::Platform::Env`) | Signature | Description |
|---|---|---|
| `IsWineOrProton()` | `bool IsWineOrProton() noexcept` | Windows: checks `ntdll!wine_get_version` / `wine_get_build_id`. Linux: checks `WINEPREFIX` / `SteamAppId`. False elsewhere. |
| `IsSteamDeck()` | `bool IsSteamDeck() noexcept` | Windows (Proton): `SteamDeck=1` env var. Linux: `SteamDeck=1` or DMI `product_name` containing `Jupiter`/`Galileo`. False elsewhere. |
| `IsAndroidEmulator()` | `bool IsAndroidEmulator() noexcept` | Detects BlueStacks, MuMu, LDPlayer, Nox, AVD/QEMU, Genymotion, and MEmu on Android; always `false` elsewhere. |
| `IsAndroidNativeBridge()` | `bool IsAndroidNativeBridge() noexcept` | Scans `/proc/self/maps` for `libhoudini` or `libndk_translation` on Android; `false` elsewhere. |
| `DiagnoseAbiMismatch()` | `std::string DiagnoseAbiMismatch()` | Returns a non-empty actionable warning on Android when an ARM binary is executing under native-bridge translation on an `x86`/`x86_64` host; empty string otherwise. |
| `IsIosJailbrokenRuntime()` | `bool IsIosJailbrokenRuntime() noexcept` | Non-intrusive read-only check for loaded tweak dylibs and JB paths (zero `fork`/write/ObjC). Always `false` outside iOS. |
| `ProcessName()` | `std::string ProcessName()` | Host executable basename (Windows/Linux/iOS) or Android package name. |
| `ModuleBuildId(mod)` | `std::string ModuleBuildId(ModuleHandle mod)` | Stable lowercase hex build ID for caching & `Sx::Profile` invalidation: **Windows** PE `"<TimeDateStamp>-<SizeOfImage>"` (+ `"-<PDB70 GUID>-<Age>"`), **Linux/Android** ELF `PT_NOTE` `NT_GNU_BUILD_ID`, **iOS** Mach-O `LC_UUID`. Empty string if unreadable. |
| `Summary()` | `std::string Summary()` | Concise single-line string summarizing OS, architecture, process name, and active runtime flags. |

---

## 5. Real-World Cross-Platform C++20 Examples

### Example A: Universal Startup Diagnostics, ABI Check & Zero-JNI Output Paths

```cpp
#include "./SxIL2CPP_v2/core.h"

#include <string>

void RunPlatformDiagnostics() {
    namespace Env   = Sx::Platform::Env;
    namespace Paths = Sx::Platform::Paths;

    SX_LOG_INFO("Platform", "Env: %s (tid=%llu, ptr=%zuB, pac=%d)",
                Env::Summary().c_str(),
                static_cast<unsigned long long>(Sx::Platform::CurrentThreadId()),
                Sx::Platform::PointerSize,
                Sx::Platform::HasPac ? 1 : 0);

    // 1. Detect Android emulator / BlueStacks native-bridge ABI mismatches early
    if (std::string mismatch = Env::DiagnoseAbiMismatch(); !mismatch.empty()) {
        SX_LOG_WARN("Platform", "%s", mismatch.c_str());
    }

    // 2. Adapt behavior for Wine/Proton, Steam Deck, or runtime-detected iOS JB
    if constexpr (Sx::Platform::IsWindows) {
        if (Env::IsWineOrProton()) {
            SX_LOG_INFO("Platform", "Running under Wine/Proton (SteamDeck=%d)", Env::IsSteamDeck() ? 1 : 0);
        }
    } else if constexpr (Sx::Platform::IsIOS) {
        SX_LOG_INFO("Platform", "iOS JB runtime detected=%d | build SX_IOS_JAILBROKEN=%d",
                    Env::IsIosJailbrokenRuntime() ? 1 : 0, SX_IOS_JAILBROKEN);
    }

    // 3. Zero-JNI, zero-ObjC writable output directory for dumps / profiles / crash logs
    const std::string outDir = Paths::Join(Paths::WritableDir(), "dumps");
    if (Paths::EnsureDir(outDir)) {
        SX_LOG_INFO("Platform", "Dump directory ready: %s", outDir.c_str());
    }

    // 4. Extract stable build ID (PE GUID / ELF GNU Build-ID / Mach-O LC_UUID)
    if (Sx::Platform::ModuleHandle mod = Sx::Platform::GetLoadedModule(SX_GAME_ASSEMBLY_NAME)) {
        SX_LOG_INFO("Platform", "Module base=0x%llx buildId=%s",
                    static_cast<unsigned long long>(Sx::Platform::GetModuleBase(mod)),
                    Env::ModuleBuildId(mod).c_str());
    }
}
```

### Example B: Non-Signaling Pointer-Chain Read, PAC/Thumb Stripping & Export Walking

```cpp
#include "./SxIL2CPP_v2/core.h"

#include <cstdint>

bool SafeInspectFunctionPrologue(void* rawFnPtr, uint32_t& outFirstWord) {
    // Strip arm64e PAC bits and ARM32 Thumb bit (both zero-cost no-ops elsewhere)
    uintptr_t canon = SX_STRIP_PAC(reinterpret_cast<uintptr_t>(rawFnPtr));
    canon = Sx::Platform::StripThumbBit(canon);

    const void* codeAddr = reinterpret_cast<const void*>(canon);
    if (!Sx::Platform::SafeMem::IsReadable(codeAddr, sizeof(uint32_t))) {
        return false;
    }

    // Non-signaling kernel read: safe under debuggers, Android libsigchain, and iOS Titanox
    return Sx::Platform::SafeMem::ReadNoFault(codeAddr, outFirstWord);
}

size_t CountIl2CppExports(Sx::Platform::ModuleHandle mod) {
    size_t count = 0;
    (void)Sx::Platform::EnumerateExports(
        mod,
        [](std::string_view name, void* /*addr*/, void* ud) -> bool {
            if (name.find("il2cpp_") != std::string_view::npos) {
                ++(*static_cast<size_t*>(ud));
            }
            return true; // continue walk
        },
        &count);
    return count;
}
```

---

## 6. Cross-Reference Matrix & Vault Navigation

| Topic / Header | Public Reference Guide | Obsidian Vault Deep-Dive |
|---|---|---|
| **Core Runtime & `config.h`** | [GettingStarted.md](GettingStarted.md) · [APIReference.md](APIReference.md) | [Config & Umbrellas](../obsidian_vault/02%20-%20Platform%20&%20Core/Config%20&%20Umbrellas.md) · [Cross-Platform Architecture](../obsidian_vault/01%20-%20Concepts/Cross-Platform%20Architecture.md) |
| **`Platform/Platform.hpp`** | [Section 4.1](#41-platform-compiler--arm64e-pac-helpers-platformplatformhpp) | [Platform & ABI](../obsidian_vault/02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md) |
| **`Platform/DynLib.hpp`** | [Section 4.2](#42-dynamic-library-export-enumeration--arm32-thumb-helpers-platformdynlibhpp) | [DynLib](../obsidian_vault/02%20-%20Platform%20&%20Core/DynLib.md) |
| **`Platform/SafeMem.hpp`** | [Section 4.3](#43-non-signaling--fault-guarded-memory-access-platformsafememhpp) | [SafeMem](../obsidian_vault/02%20-%20Platform%20&%20Core/SafeMem.md) |
| **`Platform/Paths.hpp`** | [Section 4.4](#44-zero-jni--zero-objc-cross-platform-paths-platformpathshpp) | [Paths](../obsidian_vault/02%20-%20Platform%20&%20Core/Paths.md) |
| **`Platform/ModuleWatcher.hpp`** | [Section 4.5](#45-event-driven-module-watcher-platformmodulewatcherhpp) | [ModuleWatcher](../obsidian_vault/02%20-%20Platform%20&%20Core/ModuleWatcher.md) |
| **`Platform/Env.hpp`** | [Section 4.6](#46-runtime-environment-fingerprinting--build-ids-platformenvhpp) | [Env](../obsidian_vault/02%20-%20Platform%20&%20Core/Env.md) |
| **Hooking Backends & iOS 6-Hook Budget** | [Hooking.md](Hooking.md) | [Titanox Non-JB iOS](../obsidian_vault/06%20-%20Hooking%20&%20Memory/Titanox%20Non-JB%20iOS.md) · [Non-JB iOS 6-Hook Budget Strategy](../obsidian_vault/01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) · [SmartRouter & ICallHook](../obsidian_vault/06%20-%20Hooking%20&%20Memory/SmartRouter%20&%20ICallHook.md) |
| **Memory Patching, Binary & Tooling** | [BinaryAnalysis.md](BinaryAnalysis.md) · [Dumpers.md](Dumpers.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) | [Memory Patch](../obsidian_vault/06%20-%20Hooking%20&%20Memory/Memory%20Patch.md) · [Recipe - Non-Root Android & BlueStacks Setup](../obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md) · [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md) |
