# Unity Main-Thread Dispatcher (`UnityDispatcher`)

`Sx::Dispatcher` queues and runs work safely on the Unity main thread from worker, UI, or network threads. Use it whenever a background thread needs to call main-thread-only Unity APIs like `Transform`, `GameObject`, `Camera`, or `Resources`.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Core/UnityDispatcher.hpp`

## Quick Examples

### 1. Post fire-and-forget work to the Unity main thread

```cpp
#include "./SxIL2CPP_v2/unity.h"

void RequestJumpFromWorker() {
    Sx::Dispatcher::Post([]() {
        // Runs safely on the Unity main thread during the next Tick()
        SX_LOG_INFO("Main", "Frame count: %d", Sx::Unity::Time::FrameCount());
    });
}
```

### 2. Read a value synchronously from a background thread with `RunSyncResult`

```cpp
#include "./SxIL2CPP_v2/unity.h"

std::optional<std::string> GetActiveSceneFromWorker() {
    // Deadlock-safe if already on the main thread; returns std::nullopt on timeout/shutdown
    return Sx::Dispatcher::RunSyncResult([]() -> std::string {
        return Sx::Unity::SceneManager::ActiveSceneName();
    }, /*timeoutMs=*/3000);
}
```

### 3. Pump queued tasks inside a Unity main-thread callback

```cpp
#include "./SxIL2CPP_v2/core.h"

// Call from a Unity Update hook (or let Sx::Unity::Lifecycle::Start() pump it for you)
void OnUnityUpdateHook() {
    // First Tick() automatically registers the current thread as the Unity main thread
    Sx::Dispatcher::Tick(/*maxTasks=*/32); // 0 = drain all queued tasks
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::Dispatcher::AttachMainThread()` | Explicitly records the calling thread as the Unity main thread. |
| `HasMainThread()` / `IsMainThread()` | Checks whether a main thread is registered and whether the caller is on it. |
| `Post(task)` | Enqueues a `std::function<void()>` to execute on a future main-thread `Tick()`. |
| `RunSync(task, timeoutMs = 5000)` | Runs `task` on the main thread and waits; runs inline if already on main thread. Returns `false` on timeout/shutdown. |
| `RunSyncResult(fn, timeoutMs = 5000)` | Typed wrapper over `RunSync` returning `std::optional<Ret>` (or `bool` when `Ret` is `void`), safe from stack UAF on timeout. |
| `Tick(maxTasks = 0)` | Drains queued tasks on the main thread (`0` = all queued) and returns how many ran. |
| `PendingCount()` | Returns the number of tasks currently waiting in the queue. |
| `Shutdown()` / `Reset()` | Wakes all waiting `RunSync` callers on unload and re-enables on `Sx::Init()`. |

## Good to Know

- [`Sx::Unity::Lifecycle::Start()`](../unity/Lifecycle.md) automatically calls `Sx::Dispatcher::Tick()` every frame with zero hardware-breakpoint slots — you only need to call `Tick()` manually if you are not using `Lifecycle`.
- `RunSync` and `RunSyncResult` never deadlock if called while already on the main thread; they run your lambda inline immediately.
- Never capture raw pointers to stack variables inside a `RunSync` lambda unless you use `RunSyncResult` (which heap-owns the result box via `std::shared_ptr`), because a timed-out task may still execute later.

## See Also

- [Unity Lifecycle](../unity/Lifecycle.md)
- [Thread Guard](../core/ThreadGuard.md)
- [Debug Checks](../core/DebugChecks.md)
- [Back to All Features](../../APIReference.md)
