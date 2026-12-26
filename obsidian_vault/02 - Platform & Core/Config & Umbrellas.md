---
title: Config & Umbrellas
tags:
  - api
  - layer/platform-core
  - config
  - build
aliases:
  - config.h
  - include.h
  - Umbrella Headers
layer: Platform & Core
header: config.h
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Config & Umbrellas (`config.h`, `include.h`, `core.h`..`devbridge.h`)

## Plain-English Overview

`config.h` is the single compile-time configuration hub for `SxIL2CPP_v2`. It auto-detects the target operating system and CPU architecture from standard compiler macros (with optional manual override), selects the iOS hooking mode (Non-Jailbroken Titanox vs. Jailbroken Dobby/Substrate), controls all core and opt-in feature toggles, and sets default initialization constants (`SX_INIT_TIMEOUT_MS`, `SX_GAME_ASSEMBLY_NAME`).

Paired with `config.h` are **11 root umbrella headers** (`include.h` plus 10 modular headers `core.h`, `api.h`, `system.h`, `unity.h`, `hooks.h`, `inspector.h`, `dumper.h`, `binary.h`, `diagnostics.h`, `devbridge.h`). Every umbrella uses relative paths so you can drop the repository into any C++20 project and `#include "./SxIL2CPP_v2/include.h"` with **zero `-I` compiler flags**.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Primary Headers:** `config.h`, `include.h`, `core.h`, `api.h`, `system.h`, `unity.h`, `hooks.h`, `inspector.h`, `dumper.h`, `binary.h`, `diagnostics.h`, `devbridge.h`
> - **Drop-In Include:** `#include "./SxIL2CPP_v2/include.h"` or `#include "./SxIL2CPP_v2/core.h"`
> - **Namespace:** `Sx` (C#-style type aliases declared in `include.h`)
> - **Toggle:** Always-On (`config.h` defines all `SX_*` toggles)
> - **4-Platform Support:**
>   - **Windows:** `x64`, `x86` (`GameAssembly.dll`)
>   - **Linux:** `x64`, `arm64` (`libil2cpp.so`)
>   - **Android:** `arm64-v8a`, `armeabi-v7a`, `x86_64`, `x86` (`libil2cpp.so`)
>   - **iOS:** `arm64`, `arm64e` (`UnityFramework`, `TARGET_OS_IPHONE`)

---

## Complete Macro, Umbrella & Alias Reference

### 1. Platform & Architecture Detection Macros (`config.h`)

| Macro | Default | Meaning |
|---|---|---|
| `SX_AUTO_DETECT_PLATFORM` | `1` | When `1`, auto-detects OS & CPU from `_WIN32`/`_WIN64`, `__ANDROID__`, `__APPLE__` (`TARGET_OS_IPHONE`), `__linux__`, and arch compiler macros. Set to `0` to override manually via `-D`. |
| `SX_PLATFORM_WINDOWS` | Auto (`0`/`1`) | Windows target (`_WIN32` or `_WIN64`). |
| `SX_PLATFORM_ANDROID` | Auto (`0`/`1`) | Android NDK target (`__ANDROID__`). |
| `SX_PLATFORM_IOS` | Auto (`0`/`1`) | iOS target (`__APPLE__` + `TARGET_OS_IPHONE`; non-iOS Apple targets emit `#error` unless overridden). |
| `SX_PLATFORM_LINUX` | Auto (`0`/`1`) | Desktop/server Linux target (`__linux__` without `__ANDROID__`). |
| `SX_ARCH_X64` | Auto (`0`/`1`) | x86-64 (`__x86_64__`, `_M_X64`, `_M_AMD64`). |
| `SX_ARCH_ARM64` | Auto (`0`/`1`) | ARM64 / AArch64 (`__aarch64__`, `_M_ARM64`). |
| `SX_ARCH_ARM32` | Auto (`0`/`1`) | 32-bit ARM (`__arm__`, `_M_ARM`). |
| `SX_ARCH_X86` | Auto (`0`/`1`) | 32-bit x86 (`__i386__`, `_M_IX86`). |
| `SX_PLATFORM_POSIX` | Derived (`0`/`1`) | `1` when `SX_PLATFORM_ANDROID \|\| SX_PLATFORM_IOS \|\| SX_PLATFORM_LINUX`; `0` on Windows. |
| `SX_ARCH_64BIT` | Derived (`0`/`1`) | `1` when `SX_ARCH_X64 \|\| SX_ARCH_ARM64`; `0` otherwise. |
| `SX_ARCH_32BIT` | Derived (`0`/`1`) | `1` when `SX_ARCH_ARM32 \|\| SX_ARCH_X86`; `0` otherwise. |

`config.h` normalizes every unset `SX_PLATFORM_*` and `SX_ARCH_*` macro to `0` and emits a `#error` if zero or more than one platform/architecture macro is enabled.

### 2. iOS Hooking Mode Macros (`config.h`)

| Macro | Default | Meaning |
|---|---|---|
| `SX_IOS_JAILBROKEN` | `0` | `0` = Non-jailbroken (sideloaded/jailed) iOS using vendored **Titanox** (strict 6 active HW breakpoint limit + NX Page engine). `1` = Jailbroken iOS using **Dobby** inline hooking (or Substrate). |
| `SX_IOS_USE_SUBSTRATE` | `0` | When `SX_IOS_JAILBROKEN == 1`, setting this to `1` switches from Dobby to ElleKit / Cydia Substrate (`MSHookFunction`). |

### 3. Feature Toggle Macros (`config.h`)

| Macro | Default | Controls |
|---|---|---|
| `SX_ENABLE_LOGGING` | `1` | Internal diagnostic logging (`SX_LOG_*` macros & `Sx::Log::Write*`). `0` compiles out all log calls. |
| `SX_ENABLE_HOOKS` | `1` | Hooking subsystem (`hooks.h`, MinHook/Dobby/Titanox/Substrate). Note: zero-dep `VTableHook` remains compiled in `SxIL2CPP::Core` for `Unity::Lifecycle`. |
| `SX_ENABLE_DUMPER` | `1` | Standalone runtime IL2CPP dumper (`dumper.h`). |
| `SX_ENABLE_DEVBRIDGE` | `0` | Opt-in localhost HTTP/WebSocket live explorer (`Sx::DevBridge`). Development tool only! |
| `SX_ENABLE_PROFILES` | `0` | Opt-in `buildId`-keyed `BindingSet` cache & validated JSON hotfix override loader (`Sx::Profile`). |
| `SX_ENABLE_CRASHGUARD` | `0` | Opt-in VEH / async-signal-safe crash diagnostics handler (`Sx::CrashGuard`). |
| `SX_ENABLE_BINARY_ANALYSIS` | `0` | Opt-in `Sx::Binary::*` (`ImageView`, `Pattern`, `XRefEngine`, `GlobalMetadataView`, `ExportRecovery`). |
| `SX_ENABLE_COROUTINES` | `0` | Opt-in C++20 frame-paced coroutines (`Sx::Unity::Coro<T>`). Zero `<coroutine>` inclusion when `0`. |
| `SX_ENABLE_TRACER` | `0` | Opt-in zero-HW-slot `MethodInfo::invoker_method` tracer & Perfetto JSON exporter (`Sx::Tracer`). |
| `SX_ENABLE_WATCH` | `0` | Opt-in field diff watcher & 4-platform write-trap attribution (`Sx::Watch`). |
| `SX_DEBUG_CHECKS` | `!defined(NDEBUG)` | `1` in Debug builds, `0` in Release builds. Controls `SX_CHECK_THREAD_ATTACHED`, `SX_CHECK_MAIN_THREAD`, `SX_CHECK_NON_NULL`. |

### 4. Runtime Initialization Defaults (`config.h`)

| Macro | Default | Meaning |
|---|---|---|
| `SX_INIT_TIMEOUT_MS` | `15000` | Default timeout (ms) used by `Sx::InitOptions::timeoutMs` and `Sx::Platform::WaitForModule`. |
| `SX_GAME_ASSEMBLY_NAME` | Platform-specific | `"GameAssembly.dll"` (Windows), `"libil2cpp.so"` (Android/Linux), `"UnityFramework"` (iOS). |

### 5. Modular Umbrella Headers

| Header | Includes | Standalone? |
|---|---|---|
| `core.h` | `config.h`, all 6 `Platform/*.hpp`, all 15 `Core/*.hpp`, `Memory/Patch.hpp` | Yes |
| `api.h` | `core.h` + all 15 `API/*.hpp` (`Exception`, `Type`, `Field`, `Method`, `Property`, `Event`, `Class`, `Object`, `NameClassifier`, `MetadataIndex`, `Query`, `Image`, `Assembly`, `Domain`, `Mirror`) | Depends on `core.h` |
| `system.h` | `api.h` + all 13 `System/*.hpp` (`Math`, `Nullable`, `String`, `TypeMap`, `Array`, `List`, `Dictionary`, `ManagedArg`, `Collections`, `ModernTypes`, `Delegate`, `Enum`, `Diagnostics`) | Depends on `api.h` |
| `unity.h` | `system.h` + all 9 `Unity/*.hpp` (`UnityObject`, `Snapshot`, `Screen`, `Engine`, `Lifecycle`, `Coroutine`, `Physics`, `Rendering`, `Services`) | Depends on `system.h` |
| `hooks.h` | `core.h` + all 5 `Hooking/*.hpp` (`Quiescence`, `Hook`, `VTableHook`, `HookHub`, `SmartRouter`) | Depends on `core.h` |
| `inspector.h` | `api.h` + `Inspector/ObjectInspector.hpp`, `Inspector/ObjectScanner.hpp` | Depends on `api.h` |
| `dumper.h` | `config.h` + `Dumper/DumperCommon.hpp`, `Dumper/Dumper.hpp` | **100% standalone** (zero `Core`/`API`/`Sx::Init` dependency!) |
| `binary.h` | `core.h` + `Binary/{ImageView,Pattern,XRefEngine,GlobalMetadata,ExportRecovery}.hpp` | Depends on `core.h` (opt-in `SX_ENABLE_BINARY_ANALYSIS`) |
| `diagnostics.h` | `core.h` + `Diagnostics/{CrashGuard,Tracer,Watch}.hpp` | Depends on `core.h` (opt-in `SX_ENABLE_CRASHGUARD`/`TRACER`/`WATCH`) |
| `devbridge.h` | `core.h` + `DevBridge/DevBridge.hpp` | Depends on `core.h` (opt-in `SX_ENABLE_DEVBRIDGE`) |
| `include.h` | `core.h`, `api.h`, `system.h`, `unity.h`, `inspector.h`, conditional `hooks.h`/`dumper.h`, `binary.h`, `diagnostics.h`, `devbridge.h`, plus `namespace Sx` convenience aliases | Full drop-in umbrella |

### 6. Ergonomic `namespace Sx` Convenience Aliases (`include.h`)

`include.h` defines the following aliases inside `namespace Sx`:
- `Sx::byte` (`uint8_t`)
- `Sx::String`, `Sx::Array`, `Sx::ByteArray`, `Sx::List`, `Sx::Dictionary`, `Sx::HashSet`, `Sx::Queue`, `Sx::Stack`
- `Sx::DateTime`, `Sx::TimeSpan`, `Sx::Guid`, `Sx::Decimal`, `Sx::ValueTuple`, `Sx::NativeArray`, `Sx::Task`, `Sx::AsyncOperation`
- `Sx::Delegate`, `Sx::MulticastDelegate`, `Sx::ManagedCallback`, `Sx::EventSubscription`, `Sx::ManagedArg`

---

## Real-World Game RE/Modding Examples

### Example 1: Lean Modular Compilation Units

```cpp
// hook_setup.cpp — fast incremental compile (no Unity/System/Dumper headers pulled in)
#include "./SxIL2CPP_v2/hooks.h"
#include "./SxIL2CPP_v2/api.h"

void SetupHooks() {
    Sx::Class player = Sx::Image::AssemblyCSharp().GetClass("Game", "Player");
    if (Sx::Method dmg = player.Method("TakeDamage", 1)) {
        SX_LOG_INFO("Hooks", "Ready to hook TakeDamage at %p", dmg.MethodPointer());
    }
}
```

### Example 2: CMake Production vs. Development Build Flags

```cmake
# Development build with DevBridge, Profiles, and CrashGuard enabled:
# cmake -S . -B build-dev -DSX_ENABLE_DEVBRIDGE=ON -DSX_ENABLE_PROFILES=ON -DSX_ENABLE_CRASHGUARD=ON

# Lean Non-JB iOS production build:
# cmake -S . -B build-ios -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_ARCHITECTURES=arm64 -DSX_IOS_JAILBROKEN=OFF
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Define `SX_ENABLE_*` Differently Across Translation Units**
> Always configure `SX_ENABLE_*`, `SX_IOS_JAILBROKEN`, and `SX_DEBUG_CHECKS` consistently via `config.h` or target-level `PUBLIC` CMake compile definitions — mismatched toggles between the static library and your mod `.cpp` files cause ODR violations or missing symbol errors.

> [!TIP]
> **Keep `dumper.h` Isolated for Standalone Dumper Binaries**
> If you only need a lightweight runtime dumper injected into a target game, include `./SxIL2CPP_v2/dumper.h` and link only `SxIL2CPP::Dumper` — it never pulls `Core`, `Exports`, or any hooking backend.

---

## Cross-References (XRefs)

- **Core Siblings:** [Platform & ABI](Platform%20&%20ABI.md) · [Initializer](Initializer.md) · [DebugChecks](DebugChecks.md) · [Profile](Profile.md) · [Log](Log.md)
- **Opt-In Modules Controlled Here:** [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md) · [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) · [Tracer & Perfetto](../07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md) · [Watch & FieldWatcher](../07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md) · [Coroutines](../05%20-%20Unity%20Engine/Coroutines.md) · [Binary ImageView & FunctionIndex](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ImageView%20&%20FunctionIndex.md) · [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md)
- **Concepts:** [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) · [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md) · [C-Sharp Style Ergonomics](../01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md)
