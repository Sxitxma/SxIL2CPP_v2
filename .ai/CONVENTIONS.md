# `SxIL2CPP_v2` Coding & Project Conventions

## Language & Compiler Standards

- **C++ Standard:** C++20 (`-std=c++20` / `/std:c++20`).
- **Warning Level:** Must compile with **zero warnings** at `/W4 /WX` (MSVC `x64` & `Win32`) and `-Wall -Wextra -Wpedantic -Werror` (Clang/GCC).
- **Exceptions & RTTI:** Never require RTTI in public headers (use zero-RTTI tag addresses like `SignaturePool<Sig>::kTag`). The entire library must compile cleanly under `-fno-exceptions` and `/EHs-c- /D_HAS_EXCEPTIONS=0` — guard internal exception blocks with `SX_HAS_EXCEPTIONS`, `SX_TRY`, and `SX_CATCH_ALL` (`Platform/Platform.hpp`). Prefer `bool`, `std::optional`, `Sx::Result<T, Error>`, or status enums over throwing across IL2CPP/hook boundaries.
- **Variadic Macros:** Use standard C++20 `__VA_OPT__(,) __VA_ARGS__` (with `_MSVC_TRADITIONAL` fallback for default MSVC without `/Zc:preprocessor`). Never use GNU `##__VA_ARGS__`.

---

## Directory Layout

| Path | Purpose |
|---|---|
| `config.h` | User-editable platform, architecture, iOS mode, and feature toggles |
| `include.h` | Single drop-in header + `namespace Sx` ergonomic aliases |
| `core.h` .. `devbridge.h` | 10 modular umbrella headers (`core`, `api`, `system`, `unity`, `hooks`, `inspector`, `dumper`, `binary`, `diagnostics`, `devbridge`) |
| `include/SxIL2CPP/` | 77 thin public C++20 `.hpp` headers across 12 subsystems |
| `src/` | 64 `.cpp` implementation files + internal `DumperEngine.hpp` |
| `third_party/` | Cleanly vendored static backends (`minhook/`, `dobby/`, `titanox/`) |
| `tools/sx_cli.py` | Zero-pip Python 3.10+ stdlib-only CLI (`diff`, `sdkgen`, `export`, `connect`) |
| `scripts/` | Dobby prebuild helpers (`prebuild_dobby.sh`, `prebuild_dobby.ps1`) |
| `build/` | `Android.mk`, `Application.mk`, `SxIL2CPP_v2.theos.mk` |
| `tests/` | Portable 4-profile `MockGameAssembly.cpp` & `TestRunner.cpp` |
| `docs/` | Standalone human documentation (`APIReference.md` + 80 `docs/features/` pages + 9 overview guides + 4 `docs/setup/` OS guides; zero `obsidian_vault/` links) |
| `obsidian_vault/` | AI-only internal knowledge graph (105 files: deep header/ABI notes, MOCs, recipes, JSON Canvas) |
| `.ai/` | Persistent AI handoff memory (`ARCHITECTURE.md`, `CONVENTIONS.md`, `GOTCHAS.md`, `WORKLOG.md`) |

---

## Naming & Namespace Conventions

- **Namespaces:**
  - Root & Reflection API: `Sx`
  - Platform utilities: `Sx::Platform`, `Sx::Platform::SafeMem`, `Sx::Platform::Paths`, `Sx::Platform::Env`
  - Debug & Profile: `Sx::Debug`, `Sx::Profile`
  - Atomic Memory Patching: `Sx::Memory`
  - Managed BCL & Math: `Sx::System` (ergonomic aliases mirrored into `Sx` via `include.h`)
  - Unity Helpers: `Sx::Unity`, `Sx::Unity::Lifecycle`, `Sx::Unity::Screen`
  - Hooking: `Sx::Hook`
  - Live Inspection: `Sx::Inspector`
  - Standalone Dumpers: `Sx::Dumper`
  - Opt-In Diagnostics / Explorer / Binary Analysis: `Sx::CrashGuard`, `Sx::Tracer`, `Sx::Watch`, `Sx::DevBridge`, `Sx::Binary`
  - Internal Details: `Sx::Detail` / `Sx::<Sub>::Detail`
- **Macros:** Uppercase `SNAKE_CASE` prefixed with `SX_` (e.g., `SX_PLATFORM_WINDOWS`, `SX_ENABLE_DEVBRIDGE`, `SX_MIRROR_FIELD`).
- **Types & Public Methods:** `PascalCase` (`BoundMethod`, `SmartRouter`, `TripleSnapshot`, `FindClass`).
- **Member Variables:** Trailing underscore `member_` (preferred across v2 modules).
- **Files:** `PascalCase.hpp` / `PascalCase.cpp` (except root `config.h`, modular root umbrellas `*.h`, and `tools/sx_cli.py`).

---

## Strict Header Hygiene Rules

1. Every header begins with `#pragma once`.
2. Public headers under `include/SxIL2CPP/` use **relative includes only** (`#include "../Core/Types.hpp"`) and must pass standalone compilation with **zero `-I` compiler flags**.
3. **Forbidden in ALL `include/SxIL2CPP/**/*.hpp` and root `*.h`:**
   - OS SDK headers: `<windows.h>`, `<winsock2.h>`, `<dlfcn.h>`, `<mach/mach.h>`, `<elf.h>`, `<mach-o/loader.h>`, `<unistd.h>`, `<sys/*>`.
   - Third-party hooking headers: `MinHook.h`, `dobby.h`, `titanox_hook.h`.
   - Heavy STL headers: `<iostream>`, `<sstream>`, `<fstream>`, `<regex>`, `<thread>`, `<mutex>`.
   - `<functional>` in hot/core headers (`Exports.hpp`, `CacheRegistry.hpp`, `UnityDispatcher.hpp`, `Result.hpp`, `DebugChecks.hpp`, `Bindings.hpp`, `Mirror.hpp`, `Query.hpp`, `Lifecycle.hpp`, `Snapshot.hpp`, `HookHub.hpp`, `SmartRouter.hpp`, `Binary/*.hpp`, `Diagnostics/*.hpp`, `DevBridge.hpp`, `Collections.hpp`, `ModernTypes.hpp`).
   - `<coroutine>` whenever `SX_ENABLE_COROUTINES == 0`.
4. `dumper.h` / `Dumper/*.hpp` must NEVER include `Core/`, `API/`, or `System/` headers.
5. Never allocate `std::string` or call throwing operations inside `noexcept` functions (`Log.cpp`, `DynLib.cpp`, `Exports.cpp`).
6. Always test config macros with `#if SX_PLATFORM_*` / `#if defined(SX_ENABLE_*) && SX_ENABLE_*`, **never** `#ifdef` (unset macros normalize to `0`).

---

## Opt-In Module Pattern (`SX_ENABLE_* = 0` Default)

Every opt-in module (`DevBridge`, `Profile`, `CrashGuard`, `Binary`, `Coroutine`, `Tracer`, `Watch`) follows this exact pattern:
1. Default `#define SX_ENABLE_<NAME> 0` in `config.h` (and defensive `#ifndef` fallback in its `.hpp`).
2. When `0`, the `.hpp` provides inline `noexcept` no-op stubs so callers compile without `#ifdef` clutter and link cleanly even when the `.cpp` is omitted (CMake / `Android.mk` / Theos).
3. When `0`, the `.cpp` compiles a single tiny disabled anchor function (e.g., `namespace Sx::Profile::Detail { void DisabledProfileAnchor() noexcept {} }`) so Visual Studio `.vcxproj` static archives (`lib.exe /WX`) never warn about empty object files (`LNK4221`).
4. Any stateful singleton MUST register cleanup with `Sx::RegisterShutdownHook(...)` (`CacheRegistry`) so `Sx::Shutdown()` + re-`Sx::Init()` cycles are leak-free.

---

## Build System & Security Hygiene

- Whenever a new `.hpp` or `.cpp` is added, wire it into **all 4 build systems** (`CMakeLists.txt`, `SxIL2CPP_v2.vcxproj`, `SxIL2CPP_v2.vcxproj.filters`, `build/Android.mk`, `build/SxIL2CPP_v2.theos.mk`) and the appropriate modular umbrella header.
- Update `.ai/WORKLOG.md` at the end of every session.
- **Security:** NEVER commit or write git passwords, API tokens, credentials, build directories (`build_out/`), or `.cs`/`.json` game dumps into the repository.
