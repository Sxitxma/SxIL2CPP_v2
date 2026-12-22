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

> [!NOTE]
> **Layer Overview**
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
| [Config & Umbrellas](Config%20&%20Umbrellas.md) | `config.h`, `include.h`, `core.h`..`dumper.h` | Platform/arch auto-detection, iOS hooking mode, feature toggles, modular umbrellas, and CMake targets |

---

## Platform Abstraction Layer (`include/SxIL2CPP/Platform/`)

| Note | Header | Namespace | Purpose |
|---|---|---|---|
| [Platform & ABI](Platform%20&%20ABI.md) | `Platform/Platform.hpp` | `Sx::Platform` | Pointer width (`SX_PTR_SIZE`), compiler attributes, `arm64e` PAC helpers (`SX_STRIP_PAC`, `SX_SIGN_PAC_FN`), `constexpr` platform predicates |
| [DynLib](DynLib.md) | `Platform/DynLib.hpp` | `Sx::Platform` | Refcount-safe module discovery, single-pass `O(S)` PE/ELF/Mach-O export enumeration, ARM32 Thumb helpers, thread IDs |
| [SafeMem](SafeMem.md) | `Platform/SafeMem.hpp` | `Sx::Platform::SafeMem` | Non-signaling kernel reads (`ReadNoFault`), SEH/chained-signal reads (`TryRead`), leaf-only `SafeCall`, multi-page `IsReadable` |
| [Paths](Paths.md) | `Platform/Paths.hpp` | `Sx::Platform::Paths` | Zero-JNI / zero-ObjC writable data, cache, and executable directories plus `Join` & recursive `EnsureDir` |
| [ModuleWatcher](ModuleWatcher.md) | `Platform/ModuleWatcher.hpp` | `Sx::Platform` | Event-driven module load notifications (`LdrRegisterDllNotification`, dyld add-image, adaptive backoff) outside OS loader locks |
| [Env](Env.md) | `Platform/Env.hpp` | `Sx::Platform::Env` | Wine/Proton, Steam Deck, Android emulators & native-bridge ABI mismatch detection, iOS JB checks, and `ModuleBuildId` |

---

## Core Runtime Layer (`include/SxIL2CPP/Core/`)

| Note | Header | Namespace | Purpose |
|---|---|---|---|
| [Types & Handles](Types%20&%20Handles.md) | `Core/Types.hpp` | Global + `Sx` | Opaque IL2CPP C-ABI structs, `ManagedHandleTag`, `ManagedHandle` concept, `TypeEnum`, and ECMA-335 attribute bitmasks |
| [Exports](Exports.md) | `Core/Exports.hpp` | `Sx` | Master `SX_IL2CPP_EXPORTS` X-macro table, `Exports` struct, `CustomExportResolver`, and single-pass `O(S)` obfuscated export affix recovery |
| [Initializer](Initializer.md) | `Core/Initializer.hpp` | `Sx` | Synchronous `Init`, non-blocking `InitAsync` + `CancelInitAsync`, `Shutdown`, and runtime global accessors |
| [RuntimeLayout](RuntimeLayout.md) | `Core/RuntimeLayout.hpp` | `Sx` | 3-tier (`Name` → `Structural` → `Fallback`) offset/ABI probing for VM headers, BCL containers, Delegates, `UnityObject`, and Unity 6 ICalls |
| [CacheRegistry](CacheRegistry.md) | `Core/CacheRegistry.hpp` | `Sx` | Thread-safe LIFO shutdown-hook registry ensuring every cache and subsystem tears down cleanly on `Sx::Shutdown()` |
| [ThreadGuard](ThreadGuard.md) | `Core/ThreadGuard.hpp` | `Sx` | RAII `il2cpp_thread_attach` / `il2cpp_thread_detach` guard that only detaches threads it attached |
| [GcHandle & WriteBarrier](GcHandle%20&%20WriteBarrier.md) | `Core/GcHandle.hpp` | `Sx` | Move-only RAII `GcRoot<T>`, `GcPinned<T>`, `GcWeakRef<T>`, and `GcWriteField` incremental/generational write barrier |
| [Marshal](Marshal.md) | `Core/Marshal.hpp` | `Sx::Detail` | Call-scoped `MarshalScope<N>`, UTF-16↔UTF-8 conversion, and direct/runtime argument & return value marshaling |
| [Bindings & BindingSet](Bindings%20&%20BindingSet.md) | `Core/Bindings.hpp` | `Sx` | Zero-`<functional>` `TinyResolver`, `ResolveChain`, 3-state atomic `BoundClass`/`BoundField<T>`/`BoundMethod<Sig>`, and `BindingSet` health reports |
| [ICall](ICall.md) | `Core/ICall.hpp` | `Sx` | `ResolveICallRaw`, typed `ResolveICall<FnPtr>`, and lock-free lazily cached `CachedICall<Ret(Args...)>` |
| [Log](Log.md) | `Core/Log.hpp` | `Sx::Log` | Thread-safe severity levels, platform default sinks, up to 8 concurrent extra sinks, 64-entry ring buffer, and `SX_LOG_*` macros |
| [Result & Error](Result%20&%20Error.md) | `Core/Result.hpp` | `Sx` | Zero-allocation `-fno-exceptions`-safe `ErrorCode`, `Error`, and monadic `Result<T, E>` / `Result<void, E>` (`Map`, `AndThen`, `ValueOr`) |
| [DebugChecks](DebugChecks.md) | `Core/DebugChecks.hpp` | `Sx::Debug` | One-shot `SX_CHECK_*` debug assertions (`SX_DEBUG_CHECKS`) and always-available bind-time `VerifyDirectCallAbi<Ret(Args...)>` |
| [UnityDispatcher](UnityDispatcher.md) | `Core/UnityDispatcher.hpp` | `Sx::Dispatcher` | Main-thread task queue (`Post`, deadlock-safe `RunSync`, UAF-proof `RunSyncResult<Fn>`, and `Tick`) |
| [Profile](Profile.md) | `Core/Profile.hpp` | `Sx::Profile` | Opt-in (`SX_ENABLE_PROFILES`) `buildId`-keyed `BindingSet` cache and metadata-validated JSON hotfix overrides |

> [!NOTE]
> **Also Included by `core.h`**
> `core.h` also includes `include/SxIL2CPP/Memory/Patch.hpp` (documented in [Memory Patch](../06%20-%20Hooking%20&%20Memory/Memory%20Patch.md) under [_Hooking & Memory MOC](../06%20-%20Hooking%20&%20Memory/_Hooking%20&%20Memory%20MOC.md)).

---

## Cross-References (XRefs)

- **Vault Navigation:** [00 - Home](../00%20-%20Home.md) · [Architecture Map.canvas](../Architecture%20Map.canvas)
- **Next Layers:** [_API & Reflection MOC](../03%20-%20API%20&%20Reflection/_API%20&%20Reflection%20MOC.md) · [_System Types MOC](../04%20-%20System%20Types/_System%20Types%20MOC.md) · [_Unity Engine MOC](../05%20-%20Unity%20Engine/_Unity%20Engine%20MOC.md) · [_Hooking & Memory MOC](../06%20-%20Hooking%20&%20Memory/_Hooking%20&%20Memory%20MOC.md)
- **Related Concepts:** [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md) · [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) · [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md) · [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) · [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md)
