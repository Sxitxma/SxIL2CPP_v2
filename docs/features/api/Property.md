# Sx::Property

`Sx::Property` is a lightweight handle wrapping `const PropertyInfo*`, representing a C# property with its `get` and/or `set` methods. It is mainly used to read and write managed properties by name or unwrap the underlying getter and setter `Sx::Method` handles.

Include: `#include "./SxIL2CPP_v2/api.h"` (or `#include "./SxIL2CPP_v2/include/SxIL2CPP/API/Property.hpp"`) · Header: `include/SxIL2CPP/API/Property.hpp`

## Quick Examples

### 1. Read and write an instance property

```cpp
Sx::Class    playerCls = Sx::Image::AssemblyCSharp().Class("Game.Player");
Sx::Property speedProp = playerCls.Property("MoveSpeed");

if (speedProp) {
    float speed = speedProp.Get<float>(playerObj);
    speedProp.Set(playerObj, speed * 1.5f);
}
```

### 2. Read and write a static property

```cpp
Sx::Class    timeCls   = Sx::Image::UnityCore().GetClass("UnityEngine", "Time");
Sx::Property scaleProp = timeCls.Property("timeScale");

if (scaleProp) {
    float current = scaleProp.Get<float>(nullptr);
    scaleProp.Set(nullptr, current * 0.5f); // Pass nullptr for static properties
}
```

### 3. Access the underlying getter and setter methods

```cpp
Sx::Property hpProp = playerCls.Property("Health");
Sx::Method   getter = hpProp.Getter();
Sx::Method   setter = hpProp.Setter();

if (getter) {
    auto res = getter.TryRuntimeInvoke<float>(playerObj);
    if (res.Ok()) {
        SX_LOG_INFO("Property", "Health = %.1f (writable=%d)", res.Value(), setter.Valid());
    }
}
```

## Key APIs

| API | What it does |
|---|---|
| `Valid()` / `operator bool()` / `Raw()` | Checks if the handle is non-null or returns `const PropertyInfo*` |
| `Name()` / `Parent()` / `Flags()` | Returns the property name, declaring `Sx::Class`, and raw flags |
| `Getter()` | Returns the `get_*` `Sx::Method` (invalid for write-only properties) |
| `Setter()` | Returns the `set_*` `Sx::Method` (invalid for read-only properties) |
| `Get<T>(instance)` | Calls `Getter().RuntimeInvoke<T>(instance)` (returns `T{}` if missing) |
| `Set(instance, value)` | Calls `Setter().RuntimeInvoke<void>(instance, value)` |

## Good to Know

- Read-only properties have an invalid `Setter()`, and write-only properties have an invalid `Getter()`; calling `Get()` or `Set()` when missing is a safe no-op that returns `T{}`.
- `Get()` and `Set()` use `Method::RuntimeInvoke`, which swallows C# exceptions — unwrap `Getter()` / `Setter()` and call `TryRuntimeInvoke` if you want to inspect errors.
- Pass `nullptr` as `instance` when reading or writing static properties, or use `Sx::MirrorProperty` for cached direct calls.

## See Also

- [Sx::Method](Method.md) — Calling or hooking `Getter()` and `Setter()` directly
- [Sx::Class](Class.md) — Looking up properties via `Class::Property()` and `Class::Properties()`
- [Sx::Object](Object.md) — Shorthand `Prop<T>()` and `SetProp()` helpers on live objects
- [Sx::Mirror](Mirror.md) — Cached zero-overhead `SX_MIRROR_PROPERTY` bindings
- [Back to All Features](../../APIReference.md)
