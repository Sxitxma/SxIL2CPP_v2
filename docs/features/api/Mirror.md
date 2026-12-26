# Sx::Mirror

`Sx::Mirror` lets you declare typed C++20 structs that mirror C# game classes with cached field offsets, direct/virtual method calls, properties, inheritance, and zero size overhead (`sizeof == sizeof(void*)`). It is mainly used to write clean mod code that also works directly inside `Sx::List<T>`, `Sx::Array<T>`, and `Sx::Dictionary<K, V>`.

Include: `#include "./SxIL2CPP_v2/api.h"` (or `#include "./SxIL2CPP_v2/include/SxIL2CPP/API/Mirror.hpp"`) · Header: `include/SxIL2CPP/API/Mirror.hpp`

## Quick Examples

### 1. Define a mirrored game class (supports names or `Sx::ClassQuery`)

```cpp
struct Enemy : Sx::Mirror<Enemy, Sx::Unity::Component> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll",
        Sx::ClassQuery{}.Inherits("UnityEngine.MonoBehaviour")
                        .HasFieldSubsequence({ "Single", "Single" }, 2).Unique())
    SX_MIRROR_FIELD(float, Health, Sx::FieldQuery{}.Type("Single").Nth(0))
    SX_MIRROR_STATIC_FIELD(int32_t, AliveCount, "AliveCount")
    SX_MIRROR_METHOD(void, TakeDamage, (float amount), "TakeDamage")
    SX_MIRROR_METHOD(bool, TryGetTarget, (Sx::Object& outTarget), "TryGetTarget") // C# `out` / `ref` ByRef
    SX_MIRROR_PROPERTY(float, MoveSpeed, "MoveSpeed")
};
```

### 2. Inherit mirrors, safely downcast, and iterate `Sx::List<Enemy>`

```cpp
struct BossEnemy : Sx::Mirror<BossEnemy, Enemy> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll", "Game.BossEnemy")
    SX_MIRROR_FIELD(int32_t, Phase, "currentPhase")
};

for (Enemy e : enemyList) {
    if (!e || !e.IsInstance()) continue;
    e.Set_Health(1.0f);
    (void)e.Try_TakeDamage(10.0f); // Exception-safe managed call
    if (BossEnemy boss = e.As<BossEnemy>()) {
        SX_LOG_INFO("Boss", "Phase=%d", boss.Phase());
    }
}
```

### 3. Use macro-free cached mirror descriptors directly

```cpp
static Sx::MirrorClassBase          g_playerCls("Assembly-CSharp.dll", "Game.Player");
static Sx::MirrorField<float>       g_health(g_playerCls, "health");
static Sx::MirrorMethod<void(float)> g_heal(g_playerCls, "Heal");

if (g_health && g_heal) {
    float hp = g_health.Get(playerObj);
    if (hp < 50.0f) g_heal.Call(playerObj, 25.0f);
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::Mirror<Derived, Base>` | Base class providing `IsInstance()`, `Is<T>()`, `As<T>()`, `Cast(obj)`, `CastUnchecked<T>()`, `New(callCtor)`, `AsObject()`, `AsBase()` |
| `SX_MIRROR_CLASS(img, nameOrQuery)` / `SX_MIRROR_CLASS_RESOLVER(fn)` | Binds the C# class and generates `ClassBinding()` and `StaticClass()` |
| `SX_MIRROR_FIELD(T, Name, nameOrQuery)` / `SX_MIRROR_STATIC_FIELD(...)` | Generates `Name()`, `Set_Name(val)`, and `Field_Name()` (`MirrorField` / `MirrorStaticField`) |
| `SX_MIRROR_METHOD(Ret, Name, (Args...), nameOrQuery)` / `SX_MIRROR_STATIC_METHOD(...)` | Generates direct `Name(...)`, safe `Try_Name(...)`, and `Method_Name()`; supports C++ overloads and C# `ref`/`out` `ByRef` args (`T&`, `Sx::String&`, `Sx::Object&`) |
| `SX_MIRROR_PROPERTY(T, Name, propName)` / `SX_MIRROR_STATIC_PROPERTY(...)` | Generates `Name()`, `Set_Name(val)`, and `Prop_Name()` (`MirrorProperty`) |
| `MirrorClass` / `MirrorField` / `MirrorStaticField` / `MirrorMethod` / `MirrorProperty` | Macro-free atomic cached descriptors (`Get`, `Set`, `Call`, `CallDirect`, `TryInvoke`, `Valid`, `Reset`) |

## Good to Know

- Never add non-static data members to a `Sx::Mirror` struct — it must stay pointer-sized and trivially copyable so `Sx::List<T>`, `Sx::Array<T>`, and `Sx::System::TypeMapTraits<T>` work seamlessly.
- All mirror caches resolve lazily on first use with a lock-free atomic fast path and auto-reset on `Sx::Shutdown()`.
- When `SX_DEBUG_CHECKS == 1`, `MirrorMethod` and `MirrorProperty` check your C++ parameter and return types against IL2CPP on first bind and log any mismatch.

## See Also

- [Sx::Object](Object.md) — Default base handle for `Sx::Mirror`
- [Query Builders](Query.md) — Passing `ClassQuery`, `FieldQuery`, and `MethodQuery` to mirror bindings
- [Bindings](../core/Bindings.md) — Standalone cached bindings with fallback chains and patch-day reports
- [TypeMap](../system/TypeMap.md) — Automatic `List<T>` / `Array<T>` / `Dictionary<K, V>` integration
- [DebugChecks](../core/DebugChecks.md) — Compile-time toggle for automatic mirror ABI checks
- [Back to All Features](../../APIReference.md)
