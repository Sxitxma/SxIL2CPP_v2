# Internal Calls (`ICall`)

`ICall.hpp` resolves Unity engine C++ internal calls (`il2cpp_resolve_icall`) either on demand or through a lazily cached wrapper (`Sx::CachedICall<Sig>`). Use it when you need to invoke an internal Unity engine function directly by its `"Namespace.Type::MethodName"` signature.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Core/ICall.hpp`

## Quick Examples

### 1. Call a Unity engine icall with `Sx::CachedICall`

```cpp
#include "./SxIL2CPP_v2/core.h"

float GetFrameDeltaTime() {
    static Sx::CachedICall<float()> getDeltaTime{"UnityEngine.Time::get_deltaTime"};
    if (!getDeltaTime) {
        return 0.0f;
    }
    return getDeltaTime();
}
```

### 2. Resolve an icall function pointer manually

```cpp
#include "./SxIL2CPP_v2/core.h"

void SetTimeScale(float scale) {
    using SetScaleFn = void (*)(float);
    auto fn = Sx::ResolveICall<SetScaleFn>("UnityEngine.Time::set_timeScale");
    if (fn) {
        fn(scale);
    }
}
```

### 3. Reset a cached icall on reload

```cpp
#include "./SxIL2CPP_v2/core.h"

static Sx::CachedICall<int()> g_screenWidth{"UnityEngine.Screen::get_width"};

void OnReload() {
    g_screenWidth.Reset(); // Forces fresh lookup on next call
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::ResolveICallRaw(name)` | Calls `il2cpp_resolve_icall(name)` and returns `void*` (or `nullptr` if missing). |
| `Sx::ResolveICall<FnPtr>(name)` | Typed wrapper over `ResolveICallRaw` returning `FnPtr`. |
| `Sx::CachedICall<Ret(Args...)>` | Lazily resolves and atomically caches the icall pointer on first use. |
| `CachedICall::operator()(args...)` | Calls the resolved icall; returns `Ret{}` (or returns early for `void`) if unresolved. |
| `CachedICall::Resolve()` / `Valid()` / `operator bool()` | Resolves and returns the `FnPtr`, or checks whether the icall exists. |
| `CachedICall::Reset()` / `Name()` | Clears the cached pointer or returns the registered icall name string. |

## Good to Know

- `CachedICall` does not auto-register with `CacheRegistry`, so call `.Reset()` manually (or register a shutdown hook) if your project unloads and re-initializes `SxIL2CPP_v2`.
- Most Unity engine icalls require calling from the Unity main thread — dispatch from worker threads with [`Sx::Dispatcher`](../core/UnityDispatcher.md).
- Unity 6 renamed many engine icalls to `*_Injected` marshalled signatures; check [`Unity Engine Helpers`](../unity/Engine.md) first, as they handle Unity 2018–6000+ differences automatically.

## See Also

- [Unity Engine Helpers](../unity/Engine.md)
- [Runtime Layout](../core/RuntimeLayout.md)
- [Unity Dispatcher](../core/UnityDispatcher.md)
- [Back to All Features](../../APIReference.md)
