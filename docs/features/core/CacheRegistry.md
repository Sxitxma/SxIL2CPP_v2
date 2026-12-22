# Shutdown Cache Registry (`CacheRegistry`)

`CacheRegistry.hpp` lets any module or user subsystem register cleanup callbacks that run automatically during `Sx::Shutdown()`. Use it whenever you cache resolved `Il2CppClass*`, `MethodInfo*`, or other runtime pointers that must be cleared on unload or re-initialization.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Core/CacheRegistry.hpp`

## Quick Examples

### 1. Register a persistent C-style cache reset function

```cpp
#include "./SxIL2CPP_v2/core.h"

static Il2CppClass* g_cachedPlayerClass = nullptr;

static void ClearPlayerCache() {
    g_cachedPlayerClass = nullptr;
}

void InitMySubsystem() {
    // Deduplicated by function pointer: safe to call more than once
    Sx::RegisterShutdownHook(&ClearPlayerCache);
}
```

### 2. Register a lambda hook and unregister it early if destroyed first

```cpp
#include "./SxIL2CPP_v2/core.h"

class FeatureModule {
public:
    FeatureModule() {
        token_ = Sx::RegisterShutdownHook([this]() { ClearCache(); }, /*oneShot=*/false);
    }

    ~FeatureModule() {
        // Always unregister before `this` is destroyed!
        Sx::UnregisterShutdownHook(token_);
    }

    void ClearCache() { cachedPtr_ = nullptr; }

private:
    uint64_t token_     = 0;
    void*    cachedPtr_ = nullptr;
};
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::ShutdownHookFn` | Function pointer alias `void (*)()`. |
| `Sx::RegisterShutdownHook(ShutdownHookFn fn)` | Registers a persistent function pointer hook (deduplicated automatically). |
| `Sx::RegisterShutdownHook(std::function<void()> callback, bool oneShot = false)` | Registers a callable hook and returns a non-zero token; `oneShot = true` auto-removes after running once. |
| `Sx::UnregisterShutdownHook(uint64_t token)` | Removes a callable hook using the token returned by `RegisterShutdownHook`. |
| `Sx::RunShutdownHooks()` | Internal helper invoked by `Sx::Shutdown()` to run all hooks in LIFO order. |

## Good to Know

- Hooks run in **LIFO (last-in, first-out)** order during `Sx::Shutdown()`, so higher-level caches clear before lower-level core state resets.
- If a callable hook captures `this` or any local object, always call `Sx::UnregisterShutdownHook(token)` in that object's destructor so `Sx::Shutdown()` never invokes a dangling capture.
- [`BoundClass`, `BoundField<T>`, and `BoundMethod<Sig>`](../core/Bindings.md) already auto-register themselves for shutdown reset — you do not need to register them manually.

## See Also

- [Initializer](../core/Initializer.md)
- [Bindings](../core/Bindings.md)
- [Unity Dispatcher](../core/UnityDispatcher.md)
- [Back to All Features](../../APIReference.md)
