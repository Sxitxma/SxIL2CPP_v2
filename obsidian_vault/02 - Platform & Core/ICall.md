---
title: ICall
tags:
  - api
  - layer/platform-core
  - core
  - icall
  - unity
aliases:
  - ICall.hpp
  - CachedICall
  - ResolveICall
layer: Platform & Core
header: include/SxIL2CPP/Core/ICall.hpp
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# ICall (`Core/ICall.hpp`)

## Plain-English Overview

Unity's C# scripts communicate with Unity's native C++ engine (`UnityPlayer.dll`, `libunity.so`, `UnityFramework`) through **Internal Calls (ICalls)** — native C/C++ functions registered in IL2CPP's icall table under strings like `"UnityEngine.Time::get_deltaTime"` or `"UnityEngine.Transform::get_position_Injected"`.

`Core/ICall.hpp` provides thin, zero-overhead wrappers over `il2cpp_resolve_icall`: raw resolution (`ResolveICallRaw`), typed resolution (`ResolveICall<FnPtr>`), and **`Sx::CachedICall<Ret(Args...)>`** — a lock-free, lazily cached callable functor whose hot path is a single atomic pointer load.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Core/ICall.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx`
> - **Toggle:** Always-On
> - **4-Platform Support:** Uses `il2cpp_resolve_icall` (`OPT` export) identically across Windows, Linux, Android, and iOS. Safe no-op (returns `nullptr` / `Ret{}`) if the export or named icall is stripped.

---

## Complete Function & Class Reference

### 1. Free Functions

```cpp
[[nodiscard]] inline void* ResolveICallRaw(const char* name) noexcept;

template <typename FnPtr>
[[nodiscard]] inline FnPtr ResolveICall(const char* name) noexcept;
```

- **`ResolveICallRaw(name)`**: Calls `GetExports().il2cpp_resolve_icall(name)` if `name` and the export are non-null; returns the native function pointer as `void*`, or `nullptr`.
- **`ResolveICall<FnPtr>(name)`**: Convenience cast returning `reinterpret_cast<FnPtr>(ResolveICallRaw(name))`.

### 2. `class CachedICall<Ret(Args...)>`

```cpp
template <typename Ret, typename... Args>
class CachedICall<Ret(Args...)> {
public:
    using FnPtr = Ret (*)(Args...);

    constexpr explicit CachedICall(const char* name) noexcept;

    [[nodiscard]] FnPtr Resolve() const noexcept;
    [[nodiscard]] bool Valid() const noexcept;
    [[nodiscard]] explicit operator bool() const noexcept;
    Ret operator()(Args... args) const;
    void Reset() noexcept;
    [[nodiscard]] const char* Name() const noexcept;
};
```

| Member | Behavior |
|---|---|
| `CachedICall(const char* name)` | `constexpr` constructor storing the icall string literal (zero static init overhead). |
| `Resolve()` | Loads cached pointer with `memory_order_acquire`; if null, calls `ResolveICallRaw(name_)` and stores non-null results with `memory_order_release`. |
| `Valid()` / `operator bool()` | Resolves (if needed) and returns `true` iff the icall exists. |
| `operator()(Args... args)` | Calls `Resolve()` and invokes `fn(args...)`. If unresolved, safely returns `Ret{}` (or returns cleanly for `void`) without crashing! |
| `Reset()` | Clears the cached atomic pointer back to `nullptr`. |
| `Name()` | Returns the stored icall string name. |

---

## Real-World Game RE/Modding Examples

### Example 1: Reading Frame Timing & Time Scale via `CachedICall`

```cpp
#include "./SxIL2CPP_v2/core.h"

namespace EngineTime {

static Sx::CachedICall<float()>     g_getDeltaTime{"UnityEngine.Time::get_deltaTime"};
static Sx::CachedICall<float()>     g_getTimeScale{"UnityEngine.Time::get_timeScale"};
static Sx::CachedICall<void(float)> g_setTimeScale{"UnityEngine.Time::set_timeScale"};

void ToggleSlowMotion(bool enable) {
    if (!g_setTimeScale.Valid()) {
        SX_LOG_WARN("Time", "Time::set_timeScale icall unavailable");
        return;
    }
    g_setTimeScale(enable ? 0.25f : 1.0f);
    SX_LOG_INFO("Time", "timeScale=%.2f, dt=%.4f", g_getTimeScale(), g_getDeltaTime());
}

} // namespace EngineTime
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Watch Out for Unity 6 Marshalled ICall Signatures (`IntPtr _unity_self`)**
> In Unity 6 / 6000+, many `*_Injected` instance ICalls changed their first parameter from `Il2CppObject*` (the managed wrapper) to `void*` (the raw native `m_CachedPtr` / `IntPtr _unity_self`)!
> Check **`Sx::Layout().unity6MarshalledICalls`** ([RuntimeLayout](RuntimeLayout.md)) before calling raw instance `*_Injected` ICalls manually — or prefer the pre-built Unity 2018–6000+ facades in [Engine Facades](../05%20-%20Unity%20Engine/Engine%20Facades.md), [Physics](../05%20-%20Unity%20Engine/Physics.md), [Rendering & Shaders](../05%20-%20Unity%20Engine/Rendering%20&%20Shaders.md), and [Unity Services](../05%20-%20Unity%20Engine/Unity%20Services.md) which handle both ABIs automatically.

> [!TIP]
> **Hooking ICalls Costs 0 Hardware Slots on Non-JB iOS!**
> If you want to intercept an Internal Call (rather than just invoke it), use [Sx::Hook::ICallHook](../06%20-%20Hooking%20&%20Memory/SmartRouter%20&%20ICallHook.md) or `SmartRouter::HookMethod` — it patches `MethodInfo::methodPointer` or the icall table with **zero `.text` patches and zero Titanox HW slots**.

---

## Cross-References (XRefs)

- **Built On:** [Exports](Exports.md) · [Types & Handles](Types%20&%20Handles.md)
- **Paired With:** [RuntimeLayout](RuntimeLayout.md) (`unity6MarshalledICalls`) · [SmartRouter & ICallHook](../06%20-%20Hooking%20&%20Memory/SmartRouter%20&%20ICallHook.md) · [Engine Facades](../05%20-%20Unity%20Engine/Engine%20Facades.md) · [Physics](../05%20-%20Unity%20Engine/Physics.md) · [Rendering & Shaders](../05%20-%20Unity%20Engine/Rendering%20&%20Shaders.md) · [Unity Services](../05%20-%20Unity%20Engine/Unity%20Services.md)
- **Concepts:** [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md)
