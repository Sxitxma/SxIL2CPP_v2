# IL2CPP Thread Guard (`ThreadGuard`)

`Sx::ThreadGuard` safely attaches the current native OS thread to the IL2CPP runtime domain and automatically detaches it when leaving scope. Use it at the entry of any worker, render, or network thread that touches IL2CPP metadata, GC objects, or C# methods.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Core/ThreadGuard.hpp`

## Quick Examples

### 1. Attach a custom background thread cleanly

```cpp
#include "./SxIL2CPP_v2/api.h"

void BackgroundScanThread() {
    Sx::ThreadGuard guard;
    if (!guard) {
        SX_LOG_ERROR("Worker", "Failed to attach thread to IL2CPP");
        return;
    }

    // Safe to inspect metadata or read non-Unity-main-thread managed data
    auto cls = Sx::Image::AssemblyCSharp().GetClass("Game", "Player");
    if (cls) {
        SX_LOG_INFO("Worker", "Found %s", cls.FullName().c_str());
    }
} // Automatically detaches here if this guard attached the thread
```

### 2. Nest safely on threads that may already be attached

```cpp
#include "./SxIL2CPP_v2/core.h"

void HelperCallableFromAnyThread() {
    // If already attached (e.g. Unity main thread), ThreadGuard is a safe no-op
    // and will NOT detach the thread on scope exit.
    Sx::ThreadGuard guard;
    if (!Sx::IsThreadAttached()) return;

    SX_LOG_DEBUG("Thread", "AttachedByGuard=%d", guard.AttachedByGuard() ? 1 : 0);
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::ThreadGuard()` | Attaches the calling thread to `il2cpp_domain_get()` if not already attached. |
| `~ThreadGuard()` | Detaches the thread **only** if this guard performed the attach and `SxIL2CPP_v2` is still initialized. |
| `guard.AttachedByGuard()` | Returns `true` if this guard actually called `il2cpp_thread_attach`. |
| `guard.Thread()` | Returns the raw `Il2CppThread*` (or `nullptr` if attach failed). |
| `explicit operator bool()` | Returns `true` when `Thread() != nullptr`. |
| `Sx::IsThreadAttached()` | Returns `true` if `il2cpp_thread_current()` is non-null on the calling thread. |

## Good to Know

> [!WARNING]
> Calling IL2CPP APIs on an unattached native thread will crash the game or corrupt GC state. Put `Sx::ThreadGuard guard;` near the top of every worker thread you create.

- `ThreadGuard` only attaches to IL2CPP — it does **not** make a background thread into the Unity main thread. For Unity engine calls (`Transform`, `GameObject`, `Camera`), use [`Sx::Dispatcher`](../core/UnityDispatcher.md).
- `ThreadGuard` is non-copyable and non-movable; keep it as a local stack variable.

## See Also

- [Unity Dispatcher](../core/UnityDispatcher.md)
- [Debug Checks](../core/DebugChecks.md)
- [Initializer](../core/Initializer.md)
- [Back to All Features](../../APIReference.md)
