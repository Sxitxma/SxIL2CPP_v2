---
title: Initializer
tags:
  - api
  - layer/platform-core
  - core
  - lifecycle
  - startup
aliases:
  - Initializer.hpp
  - Sx::Init
  - Sx::InitAsync
  - Sx::Shutdown
layer: Platform & Core
header: include/SxIL2CPP/Core/Initializer.hpp
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Initializer (`Core/Initializer.hpp`)

## Plain-English Overview

`Core/Initializer.hpp` orchestrates the complete startup and teardown lifecycle of `SxIL2CPP_v2`: waiting for the IL2CPP runtime binary (`GameAssembly.dll`, `libil2cpp.so`, or `UnityFramework`), resolving exports (with obfuscated affix recovery or custom resolver), waiting for `il2cpp_domain_get()` to become ready, optionally attaching the calling thread, and probing 3-tier [RuntimeLayout](RuntimeLayout.md).

It offers both **synchronous `Sx::Init()`** (for dedicated worker threads) and **loader-lock-safe, non-blocking `Sx::InitAsync()`** (for `DllMain`, `JNI_OnLoad`, and iOS `__attribute__((constructor))`), plus clean, deterministic teardown via **`Sx::Shutdown()`**.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Core/Initializer.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx`
> - **Toggle:** Always-On
> - **4-Platform Support:** Identical API across Windows (`GameAssembly.dll`), Linux (`libil2cpp.so`), Android (`libil2cpp.so`), and iOS (`UnityFramework`, auto-fallback to image 0). `InitAsync` uses [ModuleWatcher](ModuleWatcher.md) so it never blocks loader locks on any OS.

---

## Complete Type & Function Reference

### 1. `struct InitOptions`

```cpp
struct InitOptions {
    std::string_view     moduleName             = SX_GAME_ASSEMBLY_NAME;
    uint32_t             timeoutMs              = SX_INIT_TIMEOUT_MS;
    CustomExportResolver customExportResolver   = nullptr;
    bool                 allowObfuscatedExports = true;
    bool                 attachThread           = true;
    bool                 probeLayout            = true;
};
```

| Field | Default | Meaning |
|---|---|---|
| `moduleName` | `SX_GAME_ASSEMBLY_NAME` | Target IL2CPP module name (copied internally by `InitAsync`, so temporary strings are safe!). |
| `timeoutMs` | `SX_INIT_TIMEOUT_MS` (`15000`) | Maximum wait time (ms) for module load **and** for `il2cpp_domain_get()` to return non-null after early module load. |
| `customExportResolver` | `nullptr` | Optional `std::function<void*(std::string_view)>` checked before `DynLib::GetSymbol` (e.g., for [Binary ExportRecovery](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ExportRecovery.md) on stripped binaries). |
| `allowObfuscatedExports` | `true` | Enables single-pass `O(S)` export affix recovery in [Exports](Exports.md) if any required export fails exact lookup. |
| `attachThread` | `true` | Automatically calls `il2cpp_thread_attach(domain)` on the initializing thread if not already attached. |
| `probeLayout` | `true` | Automatically runs `Sx::ProbeRuntimeLayout()` ([RuntimeLayout](RuntimeLayout.md)) before marking initialized. |

### 2. `enum class InitResult : uint8_t`

| Enumerator | Meaning |
|---|---|
| `InitResult::Ok` | Initialization succeeded; `IsInitialized() == true`. |
| `InitResult::AlreadyInitialized` | `Sx::Init()` was called when already initialized (not an error; previous state untouched). |
| `InitResult::ModuleNotFound` | Timed out waiting for `moduleName` (and no `customExportResolver` provided), or cancelled. |
| `InitResult::MissingRequiredExports` | One or more `REQ` exports in [Exports](Exports.md) could not be resolved (see `Sx::Log` for exact missing names). |
| `InitResult::DomainUnavailable` | `il2cpp_domain_get()` remained `nullptr` until `timeoutMs` elapsed (exports are cleanly reset). |

### 3. `using InitCallback` & Functions

```cpp
using InitCallback = void (*)(InitResult result, void* userData);

[[nodiscard]] InitResult                    Init(const InitOptions& options = {}) noexcept;
void                                        InitAsync(const InitOptions& options,
                                                      InitCallback       callback,
                                                      void*              userData = nullptr) noexcept;
void                                        CancelInitAsync() noexcept;
void                                        Shutdown() noexcept;
[[nodiscard]] bool                          IsInitialized() noexcept;
[[nodiscard]] uintptr_t                     ModuleBase() noexcept;
[[nodiscard]] Platform::ModuleHandle        Module() noexcept;
[[nodiscard]] Il2CppDomain*                 RawDomain() noexcept;
```

| Function | Behavior |
|---|---|
| `Init(options)` | Synchronously waits via `Platform::WaitForModule`, resolves exports, waits for `il2cpp_domain_get()`, probes layout, and marks initialized. Thread-safe via internal mutex. |
| `InitAsync(options, callback, userData)` | Cancels any prior pending async init, copies `moduleName`, and launches a worker backed by `Platform::WatchModule` that performs `InitWithModule` and invokes `callback(result, userData)` outside OS loader locks. |
| `CancelInitAsync()` | Cancels any in-flight `InitAsync` session, cancels its `ModuleWatcher`, and joins the worker thread (detaches safely if called recursively from inside `callback`). |
| `Shutdown()` | Clean teardown sequence: (1) `CancelInitAsync()`, (2) `Dispatcher::Shutdown()`, (3) `RunShutdownHooks()` in LIFO order **while `IsInitialized()` is still `true`**, (4) clears initialized flag, domain, module base/handle, (5) `ResetRuntimeLayout()`, (6) `ResetExports()`. |
| `IsInitialized()` | Lock-free atomic check (`memory_order_acquire`) returning `true` while runtime is active. |
| `ModuleBase()` | Returns the base load address (`uintptr_t`) of the loaded IL2CPP module, or `0`. |
| `Module()` | Returns a `Platform::ModuleHandle` by value from atomics for the active IL2CPP module (useful for `Env::ModuleBuildId(Sx::Module())` without data races). |
| `RawDomain()` | Returns the cached `Il2CppDomain*` obtained during initialization, or `nullptr`. |

---

## Real-World Game RE/Modding Examples

### Example 1: Loader-Lock-Safe Startup (`DllMain` / `JNI_OnLoad` / iOS Constructor)

```cpp
#include "./SxIL2CPP_v2/include.h"

static void OnIl2CppReady(Sx::InitResult res, void* /*userData*/) {
    if (res != Sx::InitResult::Ok && res != Sx::InitResult::AlreadyInitialized) {
        SX_LOG_ERROR("Boot", "Sx::InitAsync failed (code=%u)", static_cast<unsigned>(res));
        return;
    }

    // InitAsync attached this worker thread (attachThread = true by default)
    SX_LOG_INFO("Boot", "RuntimeLayout:\n%s", Sx::Layout().Summary().c_str());

    // Start zero-HW-hook Unity frame loop & install your hooks
    Sx::Unity::Lifecycle::Start();
}

void ModAttachEntryPoint() {
    Sx::InitOptions opts{};
    opts.timeoutMs = 30000;
    Sx::InitAsync(opts, &OnIl2CppReady, nullptr);
}

void ModDetachEntryPoint() {
    Sx::Unity::Lifecycle::Stop();
    Sx::Shutdown(); // Cancels async init, drains dispatcher, resets all bindings & caches!
}
```

### Example 2: Synchronous Initialization Inside a Dedicated Worker Thread

```cpp
#include "./SxIL2CPP_v2/include.h"

void WorkerThreadMain() {
    if (Sx::Init() != Sx::InitResult::Ok) {
        return;
    }
    Sx::ThreadGuard guard; // Safe no-op since Init attached this thread, ensures clean scope
    // Ready to use Sx::Domain, Sx::Mirror, Sx::Hook::SmartRouter, etc.
}
```

---

## Pitfalls & Best Practices

> [!CAUTION]
> **Never Call Synchronous `Sx::Init()` Inside `DllMain`, `JNI_OnLoad`, or iOS Constructors**
> `Sx::Init()` polls and sleeps waiting for the IL2CPP binary to load and initialize its domain. Calling it inside an OS loader callback causes a permanent loader-lock deadlock. Always call **`Sx::InitAsync(...)`** from loader entry points!

> [!TIP]
> **`Sx::Shutdown()` Supports Full Re-Initialization (`Init` → `Shutdown` → `Init`)**
> Because `Shutdown()` runs every `CacheRegistry` hook (resetting all `BoundClass`/`BoundField`/`BoundMethod`, `MetadataIndex`, `Lifecycle`, and `ModuleWatcher`) and re-enables `Dispatcher::Reset()` on the next `Init()`, you can safely unload and re-initialize your mod without leaking stale pointers.

---

## Cross-References (XRefs)

- **Orchestrates:** [Exports](Exports.md) · [RuntimeLayout](RuntimeLayout.md) · [CacheRegistry](CacheRegistry.md) · [ModuleWatcher](ModuleWatcher.md) · [UnityDispatcher](UnityDispatcher.md) · [DynLib](DynLib.md)
- **Used With:** [ThreadGuard](ThreadGuard.md) · [Env](Env.md) · [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md) · [Binary ExportRecovery](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ExportRecovery.md)
- **Concepts:** [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md) · [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md)
