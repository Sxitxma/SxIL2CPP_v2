# Runtime Initializer (`Initializer`)

`Initializer.hpp` starts up and tears down `SxIL2CPP_v2` by waiting for the IL2CPP module, resolving exports, attaching the thread, and probing Unity struct layouts. Use `Sx::InitAsync()` when starting from `DllMain`, `JNI_OnLoad`, or an iOS constructor, or `Sx::Init()` from your own worker thread.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Core/Initializer.hpp`

## Quick Examples

### 1. Safe non-blocking startup from `DllMain` / `JNI_OnLoad` / iOS ctor

```cpp
#include "./SxIL2CPP_v2/core.h"

void OnModLoaded() {
    Sx::InitOptions opts{};
    opts.timeoutMs = 15000;

    Sx::InitAsync(opts, [](Sx::InitResult res, void*) {
        if (res != Sx::InitResult::Ok && res != Sx::InitResult::AlreadyInitialized) {
            SX_LOG_ERROR("Init", "Sx::InitAsync failed (%u)", static_cast<unsigned>(res));
            return;
        }
        SX_LOG_INFO("Init", "Ready! Base = 0x%llX",
                    static_cast<unsigned long long>(Sx::ModuleBase()));
    });
}
```

### 2. Blocking startup from your own worker thread

```cpp
#include "./SxIL2CPP_v2/core.h"

void WorkerEntry() {
    Sx::InitOptions opts{};
    opts.moduleName   = SX_GAME_ASSEMBLY_NAME;
    opts.attachThread = true;
    opts.probeLayout  = true;

    if (Sx::Init(opts) == Sx::InitResult::Ok) {
        // Safe to call IL2CPP APIs on this thread now
    }
}
```

### 3. Clean teardown on unload

```cpp
#include "./SxIL2CPP_v2/core.h"

void OnModUnloaded() {
    Sx::CancelInitAsync(); // Safe even if InitAsync already finished
    if (Sx::IsInitialized()) {
        Sx::Shutdown();
    }
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::InitOptions` | Startup settings: `moduleName`, `timeoutMs`, `customExportResolver`, `allowObfuscatedExports`, `attachThread`, `probeLayout`. |
| `Sx::InitResult` | Status enum: `Ok`, `AlreadyInitialized`, `ModuleNotFound`, `MissingRequiredExports`, `DomainUnavailable`. |
| `Sx::Init(options)` | Blocking initialization; waits up to `timeoutMs` for the runtime module and domain. |
| `Sx::InitAsync(options, callback, userData)` | Non-blocking initialization backed by `WatchModule`; calls `callback` outside OS loader locks. |
| `Sx::CancelInitAsync()` | Cancels a pending `InitAsync` and waits if its callback is currently running. |
| `Sx::Shutdown()` | Runs all registered shutdown hooks (`CacheRegistry`), clears caches/bindings, and resets state. |
| `Sx::IsInitialized()` | Returns `true` after successful init and before `Shutdown()`. |
| `Sx::ModuleBase()` / `Sx::Module()` / `Sx::RawDomain()` | Accessors for the loaded runtime base address, `Platform::ModuleHandle` (returned by value), and raw `Il2CppDomain*`. |

## Good to Know

> [!WARNING]
> Never call blocking `Sx::Init()` inside `DllMain`, `JNI_OnLoad`, or a static C++ constructor — waiting for another DLL/shared library while holding the OS loader lock can deadlock the game. Always use `Sx::InitAsync()` there.

- Calling `Sx::Shutdown()` resets exports, layouts, cached bindings, and `Sx::Dispatcher`, so you can cleanly unload or re-initialize later.
- Free any `Sx::GcRoot<T>`, `Sx::GcPinned<T>`, and `Sx::GcWeakRef<T>` handles **before** calling `Sx::Shutdown()`.

## See Also

- [Module Watcher](../platform/ModuleWatcher.md)
- [Thread Guard](../core/ThreadGuard.md)
- [Cache Registry](../core/CacheRegistry.md)
- [Back to All Features](../../APIReference.md)
