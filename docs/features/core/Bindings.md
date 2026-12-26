# Cached Bindings & Health Checks (`Bindings`)

`Bindings.hpp` gives you thread-safe, lazily cached handles for IL2CPP classes, fields, and methods (`BoundClass`, `BoundField<T>`, `BoundMethod<Ret(Args...)>`), fallback chains (`ResolveChain`), and startup diagnostics (`BindingSet`). Use them to resolve game metadata once, keep hot paths fast, and spot broken names immediately on patch day.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Core/Bindings.hpp`

## Quick Examples

### 1. Define cached class, field, and method bindings

```cpp
#include "./SxIL2CPP_v2/core.h"

static Sx::BoundClass                      kPlayer{"Assembly-CSharp.dll", "Game", "Player"};
static Sx::BoundField<float>               kHp{kPlayer, "_health"};
static Sx::BoundMethod<void(float)>        kDamage{kPlayer, "TakeDamage", 1};
static Sx::BoundMethod<bool(int32_t&)>     kTryGetAmmo{kPlayer, "TryGetAmmo", 1}; // C# ref/out ByRef

void HitPlayer(Il2CppObject* player, float dmg) {
    int32_t ammo = 0;
    (void)kTryGetAmmo.CallDirect(player, ammo); // Stages & writes back ByRef `out int ammo`
    float cur = kHp.Get(player);
    if (cur > 0.0f) {
        kDamage.CallDirect(player, dmg);        // Fast native call (zero GC boxing)
    }
}
```

### 2. Capture C# exceptions with `TryInvoke` and build fallback chains

```cpp
#include "./SxIL2CPP_v2/core.h"

void SetupFallbacksAndCall(Il2CppObject* player) {
    kHp.Or("m_Health").Or("hp");

    Sx::ResolveChain<const MethodInfo*> chain;
    chain.ThenMethod(kPlayer, "TakeDamage", 1)
         .ThenMethod(kPlayer, "ApplyDamage", 1);
    kDamage.Or(std::move(chain));

    // Safe managed path: catches C# exceptions instead of crashing C++
    auto res = kDamage.TryInvoke(player, 25.0f);
    if (res.HasException()) {
        SX_LOG_WARN("Bindings", "Managed exception: %s", res.Exception().Message().c_str());
    }
}
```

### 3. Validate all bindings at startup with `BindingSet`

```cpp
#include "./SxIL2CPP_v2/core.h"

bool VerifyAllBindings() {
    Sx::BindingSet set;
    set.Add(kPlayer, "Player")
       .Add(kHp, "Player.Health", Sx::ExpectedStatic::Instance)
       .Add(kDamage, "Player.TakeDamage", Sx::ExpectedStatic::Instance);

    Sx::BindingHealthReport report = set.ResolveAll();
    if (!report.AllOk()) {
        // Prints exact ABI/lookup errors plus top-3 closest candidate names
        SX_LOG_ERROR("Bindings", "%s", report.Format().c_str());
        return false;
    }
    return true;
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::BoundClass` | 3-state atomic cached `Il2CppClass*` (`Unresolved`, `Resolved`, `Failed`) with `.Or(...)`, `.Raw()`, `.Valid()`, `.Reset()`. |
| `Sx::BoundField<T>` | Cached field handle with `Ptr(obj)`, `Get(obj)`, `Set(obj, val)` (GC write-barrier safe), `GetStatic()`, `SetStatic(val)`. Rejects `std::string_view` / `char*` at compile time (`static_assert`). |
| `Sx::BoundMethod<Ret(Args...)>` | Cached method handle supporting fast direct calls (`CallDirect`, `CallDirectStatic`, `CallVirtual`) and exception-safe calls (`TryInvoke`, `TryInvokeStatic`, `Invoke`, `InvokeEx`, `InvokeStatic`), including C# `ref`/`out` `ByRef` parameters (`T&`, `Sx::String&`, `Sx::Object&`, `std::string&`). |
| `Sx::ResolveChain<PtrT>` | Ordered fallback list (`.Then(fn)`, `.ThenName(...)`, `.ThenField(...)`, `.ThenMethod(...)`, `.Resolve()`). |
| `Sx::BindingSet` | Groups bindings (`.Add(...)`) for one-shot `.ResolveAll()` validation, ABI checks, and `.ResetAll()`. |
| `Sx::BindingHealthReport` | Summary (`total`, `resolved`, `failed`, `failures`, `AllOk()`, `Format()`) with top-3 candidate names per failure. |
| `Sx::BindState` / `Sx::ExpectedStatic` | Resolution state enum (`Unresolved`, `Resolved`, `Failed`) and staticness check (`Any`, `Instance`, `Static`). |

## Good to Know

- `BoundClass`, `BoundField<T>`, and `BoundMethod<Sig>` are non-copyable and non-movable; declare them as `static` variables or direct struct members (call `.Or(...)` during init or pass a `ResolveChain` to the constructor).
- Failed lookups are cached (`BindState::Failed`) so hot loops never re-scan metadata every frame; call `.Reset()` or `BindingSet::ResetAll()` to retry.
- Use `BoundField<Sx::String>` or `BoundField<std::string>` for string fields — `BoundField<std::string_view>` and `BoundField<char*>` fail at compile time so temporary UTF-8 views can never dangle.
- Every `Bound*` object automatically resets itself during `Sx::Shutdown()`.

## See Also

- [Binding Profiles](../core/Profile.md)
- [Mirror](../api/Mirror.md)
- [Query](../api/Query.md)
- [Back to All Features](../../APIReference.md)
