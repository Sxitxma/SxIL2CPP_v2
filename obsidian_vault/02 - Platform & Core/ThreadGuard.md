---
title: ThreadGuard
tags:
  - api
  - layer/platform-core
  - core
  - threading
  - raii
aliases:
  - ThreadGuard.hpp
  - Sx::ThreadGuard
  - IsThreadAttached
layer: Platform & Core
header: include/SxIL2CPP/Core/ThreadGuard.hpp
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# ThreadGuard (`Core/ThreadGuard.hpp`)

## Plain-English Overview

IL2CPP requires every OS thread that calls into its VM APIs (`il2cpp_class_*`, `il2cpp_string_new`, `il2cpp_runtime_invoke`, `il2cpp_gchandle_*`) to be **registered with the IL2CPP garbage collector and domain** via `il2cpp_thread_attach(domain)`. Calling IL2CPP from an unattached native thread triggers null TLS crashes or BDWGC memory corruption; conversely, detaching a thread owned by Unity crashes the engine immediately.

`Sx::ThreadGuard` is a non-copyable, non-movable **RAII scope guard** that attaches the current thread *only* if `il2cpp_thread_current()` returns `nullptr`, and detaches it on destruction *only* if this guard performed the attach **and** `Sx::IsInitialized()` is still `true`.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Core/ThreadGuard.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx`
> - **Toggle:** Always-On
> - **4-Platform Support:** Calls `il2cpp_thread_current`, `il2cpp_thread_attach`, and `il2cpp_thread_detach` (`REQ` exports) identically on Windows, Linux, Android, and iOS.

---

## Complete Class & Function Reference

### 1. `class ThreadGuard`

```cpp
class ThreadGuard {
public:
    ThreadGuard() noexcept;
    ~ThreadGuard() noexcept;

    ThreadGuard(const ThreadGuard&)            = delete;
    ThreadGuard& operator=(const ThreadGuard&) = delete;
    ThreadGuard(ThreadGuard&&)                 = delete;
    ThreadGuard& operator=(ThreadGuard&&)      = delete;

    [[nodiscard]] bool          AttachedByGuard() const noexcept;
    [[nodiscard]] Il2CppThread* Thread() const noexcept;
    [[nodiscard]] explicit operator bool() const noexcept;
};
```

| Member | Behavior |
|---|---|
| `ThreadGuard()` | Checks `Sx::IsInitialized()`. Calls `il2cpp_thread_current()`. If `nullptr`, calls `il2cpp_thread_attach(il2cpp_domain_get())` and sets `attached_ = (thread_ != nullptr)`. If already attached (e.g., Unity main thread or outer `ThreadGuard`), records `thread_` with `attached_ = false`. |
| `~ThreadGuard()` | If `attached_ && thread_ && Sx::IsInitialized()`, calls `il2cpp_thread_detach(thread_)`. Safe if `Sx::Shutdown()` ran while the guard was alive. |
| `AttachedByGuard()` | Returns `true` iff this guard instance performed the attach (and will detach on exit). |
| `Thread()` | Returns the `Il2CppThread*` for the current thread, or `nullptr` if uninitialized/failed. |
| `operator bool()` | Returns `thread_ != nullptr` (true whenever the current thread is attached, whether by this guard or already attached). |

### 2. Free Function `IsThreadAttached()`

```cpp
[[nodiscard]] bool IsThreadAttached() noexcept;
```

- Returns `true` if `Sx::IsInitialized()` is `true` and `il2cpp_thread_current() != nullptr`.
- Used directly by `SX_CHECK_THREAD_ATTACHED()` in [DebugChecks](DebugChecks.md).

---

## Real-World Game RE/Modding Examples

### Example 1: Safe Background Metadata Worker Thread

```cpp
#include "./SxIL2CPP_v2/include.h"
#include <thread>

void SpawnAsyncMetadataWorker() {
    std::thread([]() {
        Sx::ThreadGuard guard;
        if (!guard) {
            SX_LOG_ERROR("Worker", "Failed to attach worker thread to IL2CPP domain");
            return;
        }

        // Safe: thread is now visible to BDWGC and IL2CPP TLS
        Sx::MetadataIndex::EnsureBuilt();
        SX_LOG_INFO("Worker", "Indexed %zu classes (%zu KiB)",
                    Sx::MetadataIndex::ClassCount(),
                    Sx::MetadataIndex::ApproxMemoryBytes() / 1024);

        // ~ThreadGuard() detaches cleanly before std::thread exits!
    }).detach();
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Attach the Graphics/Render Thread Repeatedly Inside `Present`**
> Attaching and detaching a thread every frame inside DX11/Vulkan/Metal `Present` acquires BDWGC global locks and causes micro-stutters or Stop-The-World deadlocks. Keep the render thread **100% IL2CPP-free** by reading snapshots from [`TripleSnapshot<T>`](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md) instead!

> [!WARNING]
> **`ThreadGuard` Does NOT Make Unity Main-Thread APIs Safe on Background Threads**
> Attaching a thread makes **IL2CPP** calls safe, **not** Unity native-engine calls (`Camera::Main`, `Transform::Position`, `GameObject::Find`). Always dispatch Unity engine calls to the main thread via [Sx::Dispatcher::Post / RunSync](UnityDispatcher.md).

---

## Cross-References (XRefs)

- **Built On:** [Types & Handles](Types%20&%20Handles.md) · [Exports](Exports.md) · [Initializer](Initializer.md)
- **Used With:** [DebugChecks](DebugChecks.md) (`SX_CHECK_THREAD_ATTACHED`) · [UnityDispatcher](UnityDispatcher.md) · [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md) · [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md)
- **Concepts:** [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md) · [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md)
