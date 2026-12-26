# Sx::Object

`Sx::Object` is a lightweight, non-owning handle wrapping `Il2CppObject*`, representing any live managed object on the IL2CPP heap. It is mainly used for quick runtime type checks, dynamic field/property/method access without pre-binding handles, and boxing or unboxing C# value types.

Include: `#include "./SxIL2CPP_v2/api.h"` (or `#include "./SxIL2CPP_v2/include/SxIL2CPP/API/Object.hpp"`) · Header: `include/SxIL2CPP/API/Object.hpp`

## Quick Examples

### 1. Check runtime type and read/write fields and properties

```cpp
Sx::Class playerCls = Sx::Image::AssemblyCSharp().Class("Game.Player");
if (obj && obj.Is(playerCls)) {
    float hp = obj.GetField<float>("health");
    obj.SetField("health", hp + 50.0f);

    float speed = obj.Prop<float>("MoveSpeed");
    obj.SetProp("MoveSpeed", speed * 1.2f);
}
```

### 2. Call methods dynamically with `Call` and exception-safe `TryCall`

```cpp
// Quick fire-and-forget call (returns default on failure/exception)
obj.Call<void>("Respawn");

// Exception-safe call with return value
auto res = obj.TryCall<bool>("CanAttack", 5.0f);
if (res.Ok() && res.Value()) {
    obj.Call<void>("Attack");
} else if (res.HasException()) {
    SX_LOG_WARN("Object", "CanAttack threw: %s", res.Exception().Message().c_str());
}
```

### 3. Box and unbox C# value types (including `Nullable<T>`)

```cpp
Sx::Object boxedInt = Sx::Object::Box(Sx::Class::WellKnown::Int32(), int32_t{42});
if (boxedInt) {
    int32_t value = boxedInt.Unbox<int32_t>();
    auto optVal   = boxedInt.Unbox<Sx::System::Nullable<int32_t>>(); // ECMA-335: null -> empty, boxed T -> value
    SX_LOG_INFO("Object", "Unboxed=%d (hasOpt=%d)", value, optVal.HasValue() ? 1 : 0);
}
```

## Key APIs

| API | What it does |
|---|---|
| `Valid()` / `operator bool()` / `Raw()` | Checks if `Il2CppObject*` is non-null or returns the raw pointer |
| `GetClass()` / `Is(klass)` | Gets the object's runtime `Sx::Class` or checks C#-style `is` compatibility |
| `Field(name)` / `GetField<T>(name)` / `SetField(name, val)` | Resolves and reads/writes an instance field by name |
| `Prop<T>(name)` / `SetProp(name, val)` | Reads or writes an instance property by name |
| `Call<R>(methodName, args...)` | Calls an instance method by name and exact arg count (returns `R{}` on error) |
| `TryCall<R>(methodName, args...)` | Same as `Call`, returning `Sx::InvokeResult<R>` so you can inspect C# exceptions |
| `Object::Box<T>(valueTypeClass, value)` | Boxes a C++ value type (or `Nullable<T>`, returning empty `Object{}` when `!HasValue()`) into an `Il2CppObject*` |
| `Unbox<T>()` | Size-validated unbox of a boxed value type into `T` (supports `Nullable<T>` and `ManagedHandle`) |

## Good to Know

- `Sx::Object` is **non-owning** (`sizeof == sizeof(void*)`) — if you keep an object across frames, store it in [`Sx::GcRoot<Sx::Object>`](../core/GcHandle.md) so the garbage collector does not free it.
- `GetField`, `Prop`, and `Call` resolve metadata on every call; for hot per-frame loops, prefer [`Sx::Mirror`](Mirror.md) or cached [`Sx::Field`](Field.md) / [`Sx::Method`](Method.md) handles.
- Only call `Unbox<T>()` on a boxed value type whose C# layout matches `T` — check `obj.GetClass().IsValueType()` when working with unknown objects.

## See Also

- [Sx::Class](Class.md) — Creating instances with `Instantiate()` and checking types
- [Sx::Exception](Exception.md) — Inspecting `InvokeResult<R>` returned by `TryCall()`
- [Sx::Mirror](Mirror.md) — Zero-overhead typed C++ wrappers derived from `Sx::Object`
- [GcHandle](../core/GcHandle.md) — Pinning objects across frames with `Sx::GcRoot`
- [Back to All Features](../../APIReference.md)
