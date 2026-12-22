---
title: UnityDispatcher
tags:
  - api
  - layer/platform-core
  - core
  - threading
  - main-thread
aliases:
  - UnityDispatcher.hpp
  - Sx::Dispatcher
  - RunSync
  - RunSyncResult
layer: Platform & Core
header: include/SxIL2CPP/Core/UnityDispatcher.hpp
namespace: Sx::Dispatcher
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# UnityDispatcher (`Core/UnityDispatcher.hpp`)

## Plain-English Overview

Almost every Unity native engine API (`Camera::Main`, `Transform::Position`, `GameObject::Find`, `Physics::Raycast`, `Instantiate`, `Destroy`) throws or crashes if called from a background thread (such as a `DevBridge` HTTP handler, hotkey thread, or `InitAsync` worker).

`Sx::Dispatcher` is a thread-safe, deadlock-safe **Unity main-thread task queue** that pairs directly with [Sx::Unity::Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md):
- **`Post(task)`**: Fire-and-forget enqueue onto the Unity main thread.
- **`RunSync(task, timeoutMs)`**: Synchronous main-thread execution that executes **inline immediately** if already on the main thread (eliminating self-deadlock), cancels cleanly if timed out before starting, and wakes cleanly on `Sx::Shutdown()`.
- **`RunSyncResult(fn, timeoutMs)`**: Typed synchronous helper that heap-allocates both its return `ResultBox<Ret>` and callable via `std::shared_ptr` so **stack use-after-free is structurally impossible** even if a timeout expires while the main thread is mid-execution!

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Core/UnityDispatcher.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx::Dispatcher`
> - **Toggle:** Always-On (automatically reset on `Sx::Init()` and shut down on `Sx::Shutdown()`)
> - **4-Platform Support:** Uses `Sx::Platform::CurrentThreadId()` + standard C++ synchronization across Windows, Linux, Android, and iOS.

---

## Complete Function Reference (`namespace Sx::Dispatcher`)

```cpp
void   AttachMainThread() noexcept;
[[nodiscard]] bool   HasMainThread() noexcept;
[[nodiscard]] bool   IsMainThread() noexcept;

void   Post(std::function<void()> task);
[[nodiscard]] bool   RunSync(std::function<void()> task, uint32_t timeoutMs = 5000);

template <typename Fn>
[[nodiscard]] auto   RunSyncResult(Fn&& fn, uint32_t timeoutMs = 5000)
    -> std::conditional_t<std::is_void_v<std::invoke_result_t<Fn>>,
                          bool,
                          std::optional<std::invoke_result_t<Fn>>>;

size_t Tick(size_t maxTasks = 0) noexcept;
[[nodiscard]] size_t PendingCount() noexcept;
void   Shutdown() noexcept;
void   Reset() noexcept;
```

| Function | Parameters / Return | Behavior |
|---|---|---|
| `AttachMainThread()` | None | Records `Platform::CurrentThreadId()` as the Unity main thread ID. (`Tick()` also records it automatically on its first call.) |
| `HasMainThread()` | Returns `bool` | Returns `true` once a main thread ID has been registered via `AttachMainThread()` or `Tick()`. |
| `IsMainThread()` | Returns `bool` | Returns `true` iff `HasMainThread()` and `CurrentThreadId()` matches the registered main thread. |
| `Post(task)` | `task`: callable (`void()`) | Enqueues `task` to execute on a subsequent `Tick()`. Silently ignored if empty or dispatcher is shutting down. |
| `RunSync(task, timeoutMs = 5000)` | Returns `bool` (`true` if executed without throwing) | **If `IsMainThread()`:** executes `task()` inline immediately! **Otherwise:** enqueues with a shared `SyncState` (`Pending` → `Running` → `Completed` / `TimedOut`) and waits up to `timeoutMs`. If timed out while `Pending`, marks `TimedOut` so `Tick()` skips it cleanly; if already `Running`, waits up to 50 ms grace period. Returns `false` on timeout, exception, or `Shutdown()`. |
| `RunSyncResult(fn, timeoutMs = 5000)` | Returns `bool` (for `void` `fn`) or `std::optional<Ret>` | Wraps `fn` and `Detail::ResultBox<Ret>` in `std::shared_ptr` so `fn` never writes to a caller's stack frame after timeout. Returns `std::nullopt` on timeout/failure. |
| `Tick(maxTasks = 0)` | `maxTasks`: cap per frame (`0` = drain all). Returns tasks executed. | Call on the Unity main thread (done automatically every frame by [Unity::Lifecycle::Start](../05%20-%20Unity%20Engine/Lifecycle.md)). Pops up to `maxTasks` under lock, executes each outside the lock inside `try`/`catch(...)`, releases task captures **on the main thread** before notifying `RunSync` waiters! |
| `PendingCount()` | Returns `size_t` | Returns current queued task count. |
| `Shutdown()` | None | Sets shutting-down flag, drains remaining queued tasks, wakes all waiting `RunSync` callers with `false`, and clears `mainThreadId`. Called automatically by `Sx::Shutdown()`. |
| `Reset()` | None | Re-enables the dispatcher after `Shutdown()`. Called automatically by `Sx::Init()`. |

---

## Real-World Game RE/Modding Examples

### Example 1: Querying Main-Thread Unity State Safely from a Background Command Handler

```cpp
#include "./SxIL2CPP_v2/include.h"
#include <string>

// Called from a hotkey / TCP / DevBridge background thread:
void PrintActiveCameraInfoFromBackground() {
    auto camName = Sx::Dispatcher::RunSyncResult([]() -> std::string {
        auto cam = Sx::Unity::Camera::Main();
        return cam ? cam.Name() : std::string("<none>");
    }, /*timeoutMs=*/2000);

    if (camName) {
        SX_LOG_INFO("Cmd", "Main Camera: %s", camName->c_str());
    } else {
        SX_LOG_WARN("Cmd", "Timed out waiting for Unity main thread");
    }
}

void SpawnEffectOnNextFrame(Sx::Unity::Vector3 pos) {
    // Capture plain value types by copy (never capture local stack references!)
    Sx::Dispatcher::Post([pos]() {
        SX_LOG_INFO("FX", "Running on main thread at (%.1f, %.1f, %.1f)", pos.x, pos.y, pos.z);
    });
}
```

---

## Pitfalls & Best Practices

> [!CAUTION]
> **Never Capture Local Stack References (`[&]`) Inside `RunSync` or `Post`!**
> With `Post`, the caller returns immediately before the lambda runs. Even with `RunSync`, if a timeout occurs while the task is already `TaskState::Running`, the caller unwinds its stack while the main thread finishes the lambda! Always capture by **value** or **`std::shared_ptr`**, and use **`RunSyncResult`** to return values safely.

> [!WARNING]
> **Remember to Pump `Tick()`!**
> If you don't start [Sx::Unity::Lifecycle::Start()](../05%20-%20Unity%20Engine/Lifecycle.md) (which calls `Tick(dispatchBudgetPerFrame)` automatically every frame via zero-HW-slot `ExecuteTasks` VTable hooking), you must call `Sx::Dispatcher::Tick()` manually inside a Unity main-thread hook — otherwise `RunSync` calls from background threads will time out!

---

## Cross-References (XRefs)

- **Built On:** [DynLib](DynLib.md) (`CurrentThreadId`) · [Log](Log.md)
- **Pumped Automatically By:** [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md) (`Unity::Lifecycle::Start` / `NotifyManualFrame`)
- **Lifecycle & Diagnostics:** [Initializer](Initializer.md) · [DebugChecks](DebugChecks.md) (`SX_CHECK_MAIN_THREAD`) · [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md) · [Coroutines](../05%20-%20Unity%20Engine/Coroutines.md)
- **Concepts:** [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md)
