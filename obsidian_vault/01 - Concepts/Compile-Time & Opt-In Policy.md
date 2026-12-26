---
title: Compile-Time & Opt-In Policy
tags:
  - concept
  - build-system
  - configuration
  - header-hygiene
  - opt-in
aliases:
  - Opt-In Policy
  - Thin-Header Hygiene
  - Feature Toggles
layer: Concepts
header: config.h
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Compile-Time & Opt-In Policy

`SxIL2CPP_v2` enforces a strict **pay-for-what-you-use** build philosophy: production game mods ship lean, fast-compiling binaries with zero unused debugging servers, disassemblers, or coroutine headers, while developers can flip any tooling subsystem on with a single `-D` or CMake option.

---

## 1. Core vs. Opt-In Feature Toggles (`config.h`)

All toggles live in `config.h` (see [Config & Umbrellas](../02%20-%20Platform%20&%20Core/Config%20&%20Umbrellas.md)) and can be overridden via compiler `-D` flags or CMake `-DSX_ENABLE_*=ON|OFF` options:

| Toggle Macro | Default | Subsystem | Behavior When `0` |
|---|---|---|---|
| `SX_ENABLE_LOGGING` | `1` | [Log](../02%20-%20Platform%20&%20Core/Log.md) | `SX_LOG_*` macros compile to `((void)0)`; `Write()`/`WriteFormatted()` become no-ops |
| `SX_ENABLE_HOOKS` | `1` | [Hooking](../06%20-%20Hooking%20&%20Memory/_Hooking%20&%20Memory%20MOC.md) | Excluded from `include.h`; MinHook/Dobby/Titanox not compiled (`VTableHook` remains in `Core`!) |
| `SX_ENABLE_DUMPER` | `1` | [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) | Excluded from `include.h` & CMake umbrella |
| `SX_ENABLE_DEVBRIDGE` | `0` | [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md) | Inline no-op stubs; zero socket/HTTP/WebSocket code (`ws2_32` not linked); emits `#pragma message` warning if enabled in Release |
| `SX_ENABLE_PROFILES` | `0` | [Profile](../02%20-%20Platform%20&%20Core/Profile.md) | Inline stubs returning `false` / `"SX_ENABLE_PROFILES is disabled"`; `src/Core/Profile.cpp` not compiled |
| `SX_ENABLE_CRASHGUARD` | `0` | [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) | Inline no-op stubs; zero VEH/signal crash handler installed |
| `SX_ENABLE_BINARY_ANALYSIS` | `0` | [Binary::*](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ImageView%20&%20FunctionIndex.md) | Inline no-op stubs; `SxIL2CPP::Binary` target not built |
| `SX_ENABLE_COROUTINES` | `0` | [Coroutines](../05%20-%20Unity%20Engine/Coroutines.md) | **Zero `<coroutine>` header inclusion!** `src/Unity/Coroutine.cpp` not compiled |
| `SX_ENABLE_TRACER` | `0` | [Tracer & Perfetto](../07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md) | Inline no-op stubs; `SxIL2CPP::Tracer` target not built |
| `SX_ENABLE_WATCH` | `0` | [Watch & FieldWatcher](../07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md) | Inline no-op stubs; `SxIL2CPP::Watch` target not built |
| `SX_DEBUG_CHECKS` | `1` Debug / `0` Release | [DebugChecks](../02%20-%20Platform%20&%20Core/DebugChecks.md) | `SX_CHECK_*` macros compile to `((void)0)` (`VerifyDirectCallAbi` stays callable in all builds) |

> [!NOTE]
> **Zero-Overhead Call Sites**
> Because disabled opt-in headers still compile cleanly with inline no-op stubs, you do **not** need `#if SX_ENABLE_PROFILES` / `#if SX_ENABLE_CRASHGUARD` clutter around your startup code — calls compile cleanly and optimize away completely when toggled off!

---

## 2. Strict Thin-Header Hygiene Gate

`CMakeLists.txt` includes an automated compile-time gate (`-DSX_HEADER_HYGIENE_TESTS=ON`) that compiles standalone translation units for every umbrella (`core.h`, `api.h`, `system.h`, `unity.h`, `hooks.h`, `inspector.h`, `dumper.h`, `binary.h`, `diagnostics.h`, `devbridge.h`, `include.h`) with **zero `-I` include directories** and fails compilation (`#error`) if any public header leaks:

- **Forbidden OS headers:** `<Windows.h>`, `<winsock2.h>`, `<dlfcn.h>`, `<elf.h>`, `<mach-o/loader.h>`
- **Forbidden heavy STL headers:** `<iostream>`, `<fstream>`, `<sstream>`, `<regex>`, `<thread>`, `<mutex>`
- **Forbidden conditional STL:** `<coroutine>` when `SX_ENABLE_COROUTINES == 0`
- **Forbidden third-party headers:** MinHook (`MH_ALL_HOOKS`), Dobby (`dobby_h`), Titanox (`TITANOX_HOOK_H`)
- **Standalone isolation gate:** `dumper.h` must **never** pull `SX_IL2CPP_EXPORTS` (`Core/Exports.hpp`)

---

## 3. Modular Umbrella Headers & Zero `-I` Drop-In Inclusion

Every root header uses clean relative paths so consumers need **zero `-I` flags** if they drop `SxIL2CPP_v2/` into their repo:

| Umbrella Header | Pulls In | Typical Use Case |
|---|---|---|
| `core.h` | `config.h`, `Platform/*`, `Core/*`, `Memory/Patch.hpp` | Low-level patchers, minimal launchers, fast-compile translation units |
| `api.h` | `core.h` + `API/*` (Reflection, `Query v2`, `MetadataIndex`, `Mirror`) | Metadata tools, structural resolvers without BCL/Unity overhead |
| `system.h` | `api.h` + `System/*` (Math, `String`, collections, `Delegate`, `Diagnostics`) | Managed data processing and C#-style collection code |
| `unity.h` | `system.h` + `Unity/*` (`UnityObject`, `Lifecycle`, `TripleSnapshot`, `Engine`, `Physics`, `Rendering`, `Services`, `Coroutine`) | Gameplay & ESP logic without hooking headers |
| `hooks.h` | `core.h` + `Hooking/*` (`Quiescence`, `Hook`, `VTableHook`, `HookHub`, `SmartRouter`) | Pure hooking translation units |
| `inspector.h` | `api.h` + `Inspector/*` (`ObjectInspector`, `ObjectScanner`) | Heap inspection and object graph scanning |
| `dumper.h` | `config.h` + `Dumper/*` (**100% standalone!**) | Standalone runtime dumper DLL/dylib with zero `Sx::Init()` dependency |
| `binary.h` | `core.h` + opt-in `Binary/*` (`ImageView`, `Pattern`, `XRefEngine`, `GlobalMetadata`, `ExportRecovery`) | In-process binary analysis and stripped export recovery without full `include.h` |
| `diagnostics.h` | `core.h` + opt-in `Diagnostics/*` (`CrashGuard`, `Tracer`, `Watch`) | Crash forensics, call tracing, and field watchpoints |
| `devbridge.h` | `core.h` + opt-in `DevBridge/DevBridge.hpp` | Remote localhost HTTP/WebSocket live explorer |
| `include.h` | Everything enabled + `binary.h`, `diagnostics.h`, `devbridge.h` + `namespace Sx` C# aliases | Drop-in one-liner for rapid development |

---

## 4. Modular CMake Static Targets

Match your umbrella headers with lean CMake link targets:

- `SxIL2CPP::Core` — `Platform`, `Core`, `Memory::Patch`, `API`, `System`, `Unity`, plus zero-dep `VTableHook` (required by `Unity::Lifecycle` even when `SX_ENABLE_HOOKS=OFF`).
- `SxIL2CPP::Hooks` — `Quiescence`, `Hook`, `HookHub`, `SmartRouter` + vendored static backend.
- `SxIL2CPP::Inspector` — `ObjectInspector`, `ObjectScanner`.
- `SxIL2CPP::Dumper` — 100% standalone dumper library (links only `dl` on Linux/Android).
- Opt-in targets (created only when toggled `ON`): `SxIL2CPP::Binary`, `SxIL2CPP::Tracer`, `SxIL2CPP::Watch`, `SxIL2CPP::CrashGuard`, `SxIL2CPP::DevBridge`.
- `SxIL2CPP::SxIL2CPP_v2` — Full umbrella target linking all enabled modules.

---

## 5. `-fno-exceptions` Friendliness & `noexcept` Discipline

- `Sx::Result<T, E>` and `Sx::Error` ([Result & Error](../02%20-%20Platform%20&%20Core/Result%20&%20Error.md)) require zero heap allocation and zero C++ exceptions.
- `TinyResolver` in [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) eliminates `<functional>` from hot-path binding storage and uses 32-byte SBO.
- `SafeMem`, `DynLib`, `Exports`, `RuntimeLayout`, `ThreadGuard`, `GcHandle`, and `Log` mark hot paths `noexcept` and never throw across C / OS callback boundaries.

---

## Cross-References (XRefs)

- **Configuration Details:** [Config & Umbrellas](../02%20-%20Platform%20&%20Core/Config%20&%20Umbrellas.md) · [Platform & ABI](../02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md) · [DebugChecks](../02%20-%20Platform%20&%20Core/DebugChecks.md) · [Result & Error](../02%20-%20Platform%20&%20Core/Result%20&%20Error.md)
- **Opt-In Subsystems:** [Profile](../02%20-%20Platform%20&%20Core/Profile.md) · [Coroutines](../05%20-%20Unity%20Engine/Coroutines.md) · [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md) · [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) · [Tracer & Perfetto](../07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md) · [Watch & FieldWatcher](../07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md) · [Binary ImageView & FunctionIndex](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ImageView%20&%20FunctionIndex.md)
- **Related Concepts:** [Cross-Platform Architecture](Cross-Platform%20Architecture.md)
