---
title: ModuleWatcher
tags:
  - api
  - layer/platform-core
  - platform
  - loader
  - async
aliases:
  - ModuleWatcher.hpp
  - WatchModule
  - CancelModuleWatch
layer: Platform & Core
header: include/SxIL2CPP/Platform/ModuleWatcher.hpp
namespace: Sx::Platform
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# ModuleWatcher (`Platform/ModuleWatcher.hpp`)

## Plain-English Overview

When a mod is injected early in process startup (`DllMain`, `JNI_OnLoad`, or an iOS dylib constructor), `GameAssembly.dll`, `libil2cpp.so`, or `UnityFramework` is often not mapped yet. Blocking inside the loader entry point deadlocks the OS loader lock, while naive sleep loops waste CPU and delay initialization.

`ModuleWatcher.hpp` delivers **event-driven, loader-lock-safe module load notifications** across all 4 platforms. Callbacks are **always** dispatched on an internal worker thread (or immediately on the caller thread if already loaded), strictly outside OS loader/dyld locks, and `CancelModuleWatch()` synchronizes cleanly so user context pointers can be freed immediately after cancel returns.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Platform/ModuleWatcher.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx::Platform`
> - **Toggle:** Always-On
> - **4-Platform Support:**
>   - **Windows:** Event-driven `ntdll!LdrRegisterDllNotification` (stack-allocated UTF-16→UTF-8 conversion inside loader notification; signals worker thread without heap allocations or loader-lock reentrancy). Matches both `"GameAssembly.dll"` and `"GameAssembly"`.
>   - **iOS:** Event-driven `_dyld_register_func_for_add_image` (resolves path via `dladdr` before locking internal mutex to preserve strict lock DAG order).
>   - **Linux & Android:** Adaptive exponential backoff polling (`5 ms` → `50 ms`) with immediate condition-variable wakeup on new watches, cancel, or shutdown.
> - **Auto-Teardown:** Registers its internal shutdown hook with [CacheRegistry](CacheRegistry.md) on first `WatchModule` call.

---

## Complete Type & Function Reference

### 1. `struct ModuleWatchHandle`

```cpp
struct ModuleWatchHandle {
    uint64_t id = 0;

    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return id != 0;
    }
};
```

- Opaque handle identifying a registered watch. Evaluates to `false` (`id == 0`) only if `WatchModule` was passed an empty `moduleName`, null `cb`, or failed to start the worker.

### 2. `using ModuleLoadedCallback`

```cpp
using ModuleLoadedCallback = void (*)(ModuleHandle mod, void* userData);
```

- Invoked with a valid `ModuleHandle` once the target module loads, **or** with an invalid `ModuleHandle{}` if a non-zero `timeoutMs` expires first.
- Guaranteed **never** to run after `CancelModuleWatch(handle)` returns.

### 3. Functions

| Function | Signature | Description |
|---|---|---|
| `WatchModule` | `ModuleWatchHandle WatchModule(std::string_view moduleName, ModuleLoadedCallback cb, void* userData = nullptr, uint32_t timeoutMs = 0) noexcept` | Watches for `moduleName` to load. **Fast path:** if already loaded, invokes `cb(mod, userData)` immediately on the calling thread without spawning a worker and returns a valid handle whose cancellation is a safe no-op. Closes the TOCTOU race by arming OS notifications *before* inserting and re-checking. `timeoutMs == 0` watches indefinitely until loaded or cancelled. |
| `CancelModuleWatch` | `void CancelModuleWatch(ModuleWatchHandle handle) noexcept` | Cancels an active watch. If its callback is currently executing on the dispatch thread, blocks until that callback finishes so `userData` may be safely destroyed immediately afterward. Deadlock-safe if called recursively from inside its own callback. |

---

## Real-World Game RE/Modding Examples

### Example 1: Waiting for a Secondary Native Plugin (e.g., Anti-Cheat or Graphics DLL)

```cpp
#include "./SxIL2CPP_v2/core.h"

struct GraphicsCtx {
    Sx::Platform::ModuleHandle dxgi{};
};

static GraphicsCtx                   g_gfxCtx;
static Sx::Platform::ModuleWatchHandle g_gfxWatch;

void OnDxgiLoaded(Sx::Platform::ModuleHandle mod, void* userData) {
    auto* ctx = static_cast<GraphicsCtx*>(userData);
    if (!mod) {
        SX_LOG_WARN("Gfx", "Timed out waiting for dxgi.dll");
        return;
    }
    ctx->dxgi = mod;
    SX_LOG_INFO("Gfx", "dxgi.dll loaded at 0x%llx",
                static_cast<unsigned long long>(mod.base));
}

void StartWatchingGraphics() {
    g_gfxWatch = Sx::Platform::WatchModule("dxgi.dll", &OnDxgiLoaded, &g_gfxCtx, 30000);
}

void StopWatchingGraphics() {
    Sx::Platform::CancelModuleWatch(g_gfxWatch);
    g_gfxWatch = {};
}
```

---

## Pitfalls & Best Practices

> [!TIP]
> **Prefer `Sx::InitAsync` When Waiting for the IL2CPP Runtime Itself**
> [Sx::InitAsync](Initializer.md) is built directly on top of `WatchModule` and additionally waits for `il2cpp_domain_get()` to become non-null after module load before probing `RuntimeLayout`. Use `WatchModule` directly when watching *other* native libraries (e.g., `dxgi.dll`, `libunity.so`, `Metal`).

> [!WARNING]
> **Watch Out for Synchronous Immediate Invocation on the Fast Path**
> If the module is **already loaded** when you call `WatchModule(...)`, `cb(mod, userData)` executes **synchronously before `WatchModule` returns**. Do not assume the handle variable (`g_watch = WatchModule(...)`) has already been assigned inside `cb`, and avoid holding locks across `WatchModule` that `cb` also acquires!

---

## Cross-References (XRefs)

- **Built On:** [DynLib](DynLib.md) · [CacheRegistry](CacheRegistry.md) · [Log](Log.md)
- **Used Directly By:** [Initializer](Initializer.md) (`Sx::InitAsync`)
- **Concepts:** [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md) · [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md)
