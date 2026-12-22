---
title: Platform & Core Map of Content
tags:
  - moc
  - layer/platform-core
  - core
  - platform
aliases:
  - Platform & Core MOC
  - Core MOC
  - Platform MOC
layer: Platform & Core
header: core.h
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Platform & Core Layer (`core.h`)

> [!info] Layer Overview
> **Umbrella Header:** `#include "./SxIL2CPP_v2/core.h"` (or `#include "./SxIL2CPP_v2/include.h"`)
> **CMake Target:** `SxIL2CPP::Core`
> **Header Hygiene:** Zero OS SDK headers (`<Windows.h>`, `<dlfcn.h>`, `<mach/mach.h>`), zero third-party hooking headers, zero heavy STL (`<iostream>`, `<fstream>`, `<regex>`, `<thread>`).

The **Platform & Core** layer is the foundation of `SxIL2CPP_v2`. It isolates all OS/ABI differences behind clean C++20 interfaces, resolves IL2CPP exports (including obfuscated affix-mangled exports), dynamically probes runtime struct layouts across Unity 2018 through Unity 6+, and provides GC handles, thread guards, lock-free bindings, error handling, logging, main-thread dispatch, and optional profile caching.

---

## Architecture Dependency Flow

```mermaid
flowchart TD
    Cfg["Config & Umbrellas"] --> Plat["Platform & ABI"]
    Plat --> Dyn["DynLib"]
    Plat --> Safe["SafeMem"]
    Plat --> Paths["Paths"]
    Dyn --> Watch["ModuleWatcher"]
    Dyn --> Env["Env"]
    Safe --> Env

    Plat --> Types["Types & Handles"]
    Types --> Exp["Exports"]
    Dyn --> Exp
    Exp --> Init["Initializer"]
    Watch --> Init
    Exp --> Layout["RuntimeLayout"]
    Safe --> Layout
    Init --> Layout
    Init --> Cache["CacheRegistry"]

    Types --> Thread["ThreadGuard"]
    Types --> Gc["GcHandle & WriteBarrier"]
    Gc --> Marshal["Marshal"]
    Exp --> Marshal
    Marshal --> Bind["Bindings & BindingSet"]
    Layout --> Bind
    Cache --> Bind
    Bind --> Prof["Profile"]

    Exp --> ICall["ICall"]
    Plat --> Log["Log"]
    Types --> Res["Result & Error"]
    Res --> Dbg["DebugChecks"]
    Thread --> Dbg
    Dyn --> Disp["UnityDispatcher"]
    Disp --> Dbg

    class Cfg,Plat,Dyn,Safe,Paths,Watch,Env,Types,Exp,Init,Layout,Cache,Thread,Gc,Marshal,Bind,Prof,ICall,Log,Res,Dbg,Disp internal-link;
```

---

## Configuration & Build Surface

| Note | Header(s) | Purpose |
|---|---|---|
| [[Config & Umbrellas]] | `config.h`, `include.h`, `core.h`..`dumper.h` | Platform/arch auto-detection, iOS hooking mode, feature toggles, modular umbrellas, and CMake targets |

---

## Platform Abstraction Layer (`include/SxIL2CPP/Platform/`)

| Note | Header | Namespace | Purpose |
|---|---|---|---|
| [[Platform & ABI]] | `Platform/Platform.hpp` | `Sx::Platform` | Pointer width (`SX_PTR_SIZE`), compiler attributes, `arm64e` PAC helpers (`SX_STRIP_PAC`, `SX_SIGN_PAC_FN`), `constexpr` platform predicates |
| [[DynLib]] | `Platform/DynLib.hpp` | `Sx::Platform` | Refcount-safe module discovery, single-pass `O(S)` PE/ELF/Mach-O export enumeration, ARM32 Thumb helpers, thread IDs |
| [[SafeMem]] | `Platform/SafeMem.hpp` | `Sx::Platform::SafeMem` | Non-signaling kernel reads (`ReadNoFault`), SEH/chained-signal reads (`TryRead`), leaf-only `SafeCall`, multi-page `IsReadable` |
| [[Paths]] | `Platform/Paths.hpp` | `Sx::Platform::Paths` | Zero-JNI / zero-ObjC writable data, cache, and executable directories plus `Join` & recursive `EnsureDir` |
| [[ModuleWatcher]] | `Platform/ModuleWatcher.hpp` | `Sx::Platform` | Event-driven module load notifications (`LdrRegisterDllNotification`, dyld add-image, adaptive backoff) outside OS loader locks |
| [[Env]] | `Platform/Env.hpp` | `Sx::Platform::Env` | Wine/Proton, Steam Deck, Android emulators & native-bridge ABI mismatch detection, iOS JB checks, and `ModuleBuildId` |

---

## Core Runtime Layer (`include/SxIL2CPP/Core/`)

| Note | Header | Namespace | Purpose |
|---|---|---|---|
| [[Types & Handles]] | `Core/Types.hpp` | Global + `Sx` | Opaque IL2CPP C-ABI structs, `ManagedHandleTag`, `ManagedHandle` concept, `TypeEnum`, and ECMA-335 attribute bitmasks |
| [[Exports]] | `Core/Exports.hpp` | `Sx` | Master `SX_IL2CPP_EXPORTS` X-macro table, `Exports` struct, `CustomExportResolver`, and single-pass `O(S)` obfuscated export affix recovery |
| [[Initializer]] | `Core/Initializer.hpp` | `Sx` | Synchronous `Init`, non-blocking `InitAsync` + `CancelInitAsync`, `Shutdown`, and runtime global accessors |
| [[RuntimeLayout]] | `Core/RuntimeLayout.hpp` | `Sx` | 3-tier (`Name` → `Structural` → `Fallback`) offset/ABI probing for VM headers, BCL containers, Delegates, `UnityObject`, and Unity 6 ICalls |
| [[CacheRegistry]] | `Core/CacheRegistry.hpp` | `Sx` | Thread-safe LIFO shutdown-hook registry ensuring every cache and subsystem tears down cleanly on `Sx::Shutdown()` |
| [[ThreadGuard]] | `Core/ThreadGuard.hpp` | `Sx` | RAII `il2cpp_thread_attach` / `il2cpp_thread_detach` guard that only detaches threads it attached |
| [[GcHandle & WriteBarrier]] | `Core/GcHandle.hpp` | `Sx` | Move-only RAII `GcRoot<T>`, `GcPinned<T>`, `GcWeakRef<T>`, and `GcWriteField` incremental/generational write barrier |
| [[Marshal]] | `Core/Marshal.hpp` | `Sx::Detail` | Call-scoped `MarshalScope<N>`, UTF-16↔UTF-8 conversion, and direct/runtime argument & return value marshaling |
| [[Bindings & BindingSet]] | `Core/Bindings.hpp` | `Sx` | Zero-`<functional>` `TinyResolver`, `ResolveChain`, 3-state atomic `BoundClass`/`BoundField<T>`/`BoundMethod<Sig>`, and `BindingSet` health reports |
| [[ICall]] | `Core/ICall.hpp` | `Sx` | `ResolveICallRaw`, typed `ResolveICall<FnPtr>`, and lock-free lazily cached `CachedICall<Ret(Args...)>` |
| [[Log]] | `Core/Log.hpp` | `Sx::Log` | Thread-safe severity levels, platform default sinks, up to 8 concurrent extra sinks, 64-entry ring buffer, and `SX_LOG_*` macros |
| [[Result & Error]] | `Core/Result.hpp` | `Sx` | Zero-allocation `-fno-exceptions`-safe `ErrorCode`, `Error`, and monadic `Result<T, E>` / `Result<void, E>` (`Map`, `AndThen`, `ValueOr`) |
| [[DebugChecks]] | `Core/DebugChecks.hpp` | `Sx::Debug` | One-shot `SX_CHECK_*` debug assertions (`SX_DEBUG_CHECKS`) and always-available bind-time `VerifyDirectCallAbi<Ret(Args...)>` |
| [[UnityDispatcher]] | `Core/UnityDispatcher.hpp` | `Sx::Dispatcher` | Main-thread task queue (`Post`, deadlock-safe `RunSync`, UAF-proof `RunSyncResult<Fn>`, and `Tick`) |
| [[Profile]] | `Core/Profile.hpp` | `Sx::Profile` | Opt-in (`SX_ENABLE_PROFILES`) `buildId`-keyed `BindingSet` cache and metadata-validated JSON hotfix overrides |

> [!note] Also Included by `core.h`
> `core.h` also includes `include/SxIL2CPP/Memory/Patch.hpp` (documented in [[Memory Patch]] under [[_Hooking & Memory MOC]]).

---

## Cross-References (XRefs)

- **Vault Navigation:** [[00 - Home]] · [[Architecture Map.canvas]]
- **Next Layers:** [[_API & Reflection MOC]] · [[_System Types MOC]] · [[_Unity Engine MOC]] · [[_Hooking & Memory MOC]]
- **Related Concepts:** [[Cross-Platform Architecture]] · [[ManagedHandle & GC Safety]] · [[Threading & Main-Thread Dispatch]] · [[Compile-Time & Opt-In Policy]] · [[Obfuscation & Pattern Matching]]
