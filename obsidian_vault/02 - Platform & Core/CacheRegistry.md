---
title: CacheRegistry
tags:
  - api
  - layer/platform-core
  - core
  - lifecycle
  - shutdown
aliases:
  - CacheRegistry.hpp
  - RegisterShutdownHook
  - RunShutdownHooks
layer: Platform & Core
header: include/SxIL2CPP/Core/CacheRegistry.hpp
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# CacheRegistry (`Core/CacheRegistry.hpp`)

## Plain-English Overview

Throughout a mod's lifetime, dozens of subsystems cache resolved `Il2CppClass*`, `FieldInfo*`, `MethodInfo*`, `GcRoot<T>` handles, inverted indexes, or background watchers. If `Sx::Shutdown()` ran without clearing those caches, a subsequent `Sx::Init()` (or DLL unload) would dereference stale pointers or leak GC handles.

`CacheRegistry.hpp` provides a central, thread-safe **LIFO shutdown hook registry**. Subsystems and user code register cleanup callbacks once; during `Sx::Shutdown()`, `RunShutdownHooks()` invokes every registered callback in **reverse registration order (LIFO)** — while `Sx::IsInitialized()` is still `true` — so higher-level caches and GC roots tear down cleanly before lower-level core exports are wiped.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Core/CacheRegistry.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx`
> - **Toggle:** Always-On
> - **4-Platform Support:** Pure C++20 (`std::mutex` + `std::vector` in `.cpp`); identical across Windows, Linux, Android, and iOS.

---

## Complete Type & Function Reference

```cpp
namespace Sx {

using ShutdownHookFn = void (*)();

void     RegisterShutdownHook(ShutdownHookFn fn) noexcept;
uint64_t RegisterShutdownHook(std::function<void()> callback, bool oneShot = false);
void     UnregisterShutdownHook(uint64_t token) noexcept;
void     RunShutdownHooks() noexcept;

} // namespace Sx
```

| Symbol | Parameters / Return | Behavior |
|---|---|---|
| `ShutdownHookFn` | `void (*)()` | Plain function-pointer callback type for persistent, zero-overhead subsystem teardown hooks. |
| `RegisterShutdownHook(ShutdownHookFn fn)` | `fn`: non-null function pointer | Registers a **persistent** C-style hook, **deduplicated by function pointer** (calling it multiple times registers `fn` only once). Runs on every `Sx::Shutdown()`. |
| `RegisterShutdownHook(std::function<void()> callback, bool oneShot = false)` | `callback`: callable; `oneShot`: auto-remove after firing once. Returns non-zero `uint64_t` token (`0` if empty). | Registers a stateful callable hook. Returns a token for explicit removal via `UnregisterShutdownHook(token)`. |
| `UnregisterShutdownHook(uint64_t token)` | `token`: token from callable overload | Removes the hook associated with `token` (no-op if `0` or already removed). Safe to call from destructors. |
| `RunShutdownHooks()` | None | Snapshots registered hooks under lock, removes `oneShot` entries, releases the lock, and runs all hooks in **LIFO order** inside `try`/`catch(...)` guards so one throwing hook cannot block subsequent cleanups. Invoked automatically by `Sx::Shutdown()`. |

---

## Real-World Game RE/Modding Examples

### Example 1: Cleaning Up Global `GcRoot` / `UnityObjectCache` State on `Sx::Shutdown()`

```cpp
#include "./SxIL2CPP_v2/include.h"
#include <mutex>

namespace MyMod {

static std::mutex                       g_cacheMutex;
static Sx::Unity::UnityObjectCache<>    g_enemies;
static Sx::GcRoot<Il2CppObject>         g_gameManager;
static std::once_flag                   g_shutdownRegOnce;

static void ClearModCaches() {
    std::lock_guard lock(g_cacheMutex);
    g_enemies.Clear();
    g_gameManager.Reset(); // Safely calls il2cpp_gchandle_free while Sx::IsInitialized() == true!
}

void RegisterModCaches() {
    std::call_once(g_shutdownRegOnce, []() {
        Sx::RegisterShutdownHook(&ClearModCaches);
    });
}

} // namespace MyMod
```

### Example 2: One-Shot Per-Session Cleanup Token

```cpp
#include "./SxIL2CPP_v2/core.h"

void AttachSessionResource(int* resourceHandle) {
    uint64_t token = Sx::RegisterShutdownHook(
        [resourceHandle]() {
            SX_LOG_INFO("Session", "Releasing session resource %p", static_cast<void*>(resourceHandle));
        },
        /*oneShot=*/true);

    // If torn down earlier manually:
    Sx::UnregisterShutdownHook(token);
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Call `Sx::RegisterShutdownHook` Expecting It to Keep Captured Raw Pointers Alive Past Their Owner**
> If you register a capturing lambda pointing to a stack/heap object (`[this]() { ... }`), always store the returned `uint64_t` token and call `Sx::UnregisterShutdownHook(token)` in that object's destructor — otherwise `Sx::Shutdown()` could invoke a dangling `this` pointer!

> [!TIP]
> **Prefer the Plain Function Pointer Overload for Static Singletons**
> `RegisterShutdownHook(&ClearCache)` is automatically deduplicated by pointer address and `noexcept`, making it safe to call from `std::call_once` or lazy init paths without tracking tokens.

---

## Cross-References (XRefs)

- **Invoked By:** [Initializer](Initializer.md) (`Sx::Shutdown()`)
- **Registered Subsystems:** [Bindings & BindingSet](Bindings%20&%20BindingSet.md) · [ModuleWatcher](ModuleWatcher.md) · [Profile](Profile.md) · [MetadataIndex](../03%20-%20API%20&%20Reflection/MetadataIndex.md) · [NameClassifier](../03%20-%20API%20&%20Reflection/NameClassifier.md) · [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md) · [TypeMap](../04%20-%20System%20Types/TypeMap.md)
- **Concepts:** [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md)
