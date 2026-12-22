# Module Watcher (`ModuleWatcher`)

`ModuleWatcher` notifies your callback as soon as a target shared library (such as `GameAssembly.dll`, `libil2cpp.so`, or `UnityFramework`) loads into the process. Use it when your mod is injected early and you must wait for a module without blocking OS loader locks.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Platform/ModuleWatcher.hpp`

## Quick Examples

### 1. Watch for a module to load safely from early startup

```cpp
#include "./SxIL2CPP_v2/core.h"

static Sx::Platform::ModuleWatchHandle g_watch{};

void StartWatching() {
    g_watch = Sx::Platform::WatchModule(
        "GameAssembly.dll",
        [](Sx::Platform::ModuleHandle mod, void*) {
            if (!mod) return; // Timed out
            SX_LOG_INFO("Watch", "GameAssembly base: 0x%llX",
                        static_cast<unsigned long long>(mod.base));
        },
        nullptr,
        0 // 0 = wait indefinitely until loaded or canceled
    );
}
```

### 2. Watch with a timeout and cancel safely before destroying state

```cpp
#include "./SxIL2CPP_v2/core.h"

struct WatchState { bool loaded = false; };

void WatchWithCancel(WatchState* state) {
    auto handle = Sx::Platform::WatchModule(
        "libil2cpp.so",
        [](Sx::Platform::ModuleHandle mod, void* ud) {
            auto* st = static_cast<WatchState*>(ud);
            st->loaded = mod.Valid();
        },
        state,
        10000 // 10-second timeout
    );

    // Safe to call even if the callback already ran or is currently running
    Sx::Platform::CancelModuleWatch(handle);
}
```

## Key APIs

| API | What it does |
|---|---|
| `ModuleWatchHandle` | Handle wrapping an internal watch `id`; `operator bool()` is `true` when non-zero. |
| `ModuleLoadedCallback` | Callback type `void (*)(ModuleHandle mod, void* userData)`. Receives an invalid `ModuleHandle{}` on timeout. |
| `WatchModule(name, cb, userData, timeoutMs)` | Registers a module load watch. Fires immediately if already loaded; `timeoutMs = 0` waits forever. |
| `CancelModuleWatch(handle)` | Stops the watch and waits if the callback is currently running on another thread. |

## Good to Know

- Callbacks always run **outside** OS loader locks (using DLL notifications on Windows, dyld add-image hooks on iOS, and adaptive polling on Linux/Android).
- Once `CancelModuleWatch(handle)` returns, your callback is guaranteed never to run again, so it is safe to free `userData` right away.
- For initializing `SxIL2CPP_v2` itself from `DllMain`, `JNI_OnLoad`, or an iOS constructor, prefer [`Sx::InitAsync`](../core/Initializer.md), which already builds on `WatchModule`.

## See Also

- [Initializer](../core/Initializer.md)
- [DynLib](../platform/DynLib.md)
- [Platform Helpers](../platform/Platform.md)
- [Back to All Features](../../APIReference.md)
