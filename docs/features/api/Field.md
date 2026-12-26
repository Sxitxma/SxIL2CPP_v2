# Sx::Field

`Sx::Field` is a lightweight handle wrapping `FieldInfo*`, representing a single instance or static field on a managed class. It is mainly used to read and write C# fields safely, inspect offsets and types, and match obfuscated fields by pattern.

Include: `#include "./SxIL2CPP_v2/api.h"` (or `#include "./SxIL2CPP_v2/include/SxIL2CPP/API/Field.hpp"`) · Header: `include/SxIL2CPP/API/Field.hpp`

## Quick Examples

### 1. Read and write instance value fields

```cpp
Sx::Class playerCls = Sx::Image::AssemblyCSharp().Class("Game.Player");
Sx::Field hpField   = playerCls.Field("health");

float hp = hpField.Get<float>(playerObj);
hpField.Set(playerObj, hp + 25.0f);

// Direct pointer access for value types (null-safe)
if (float* hpPtr = hpField.Ptr<float>(playerObj)) {
    *hpPtr = 100.0f;
}
```

### 2. Read and write managed strings and object references

```cpp
Sx::Field nameField   = playerCls.Field("displayName");
Sx::Field weaponField = playerCls.Field("equippedWeapon");

std::string name = nameField.Get<std::string>(playerObj);
nameField.Set(playerObj, "Commander");     // Allocates Il2CppString* + GC write barrier
weaponField.Set(playerObj, newWeaponObj);  // Runs Sx::GcWriteField automatically
```

### 3. Read and write static or `const` fields

```cpp
Sx::Field aliveField = playerCls.Field("AliveCount");
if (aliveField && aliveField.IsStatic() && !aliveField.IsThreadStatic()) {
    int32_t alive = aliveField.GetStatic<int32_t>();
    if (!aliveField.IsLiteral() && !aliveField.HasFieldRva()) {
        aliveField.SetStatic(alive + 1);
    }
}
```

## Key APIs

| API | What it does |
|---|---|
| `Name()` / `GetType()` (`Type()`) / `Parent()` | Returns field name, `Sx::Type`, and declaring `Sx::Class` |
| `Offset()` / `Flags()` | Returns byte offset inside an object instance or raw IL2CPP flags |
| `IsStatic()` / `IsLiteral()` (`IsConst()`) / `IsThreadStatic()` / `HasFieldRva()` / `IsReadonly()` / `IsPublic()` / `IsPrivate()` | Checks field modifiers, `[ThreadStatic]`, PE/ELF RVA static data, and visibility |
| `AccessName()` / `Pattern()` / `Dump()` | Formats access modifiers, obfuscation-safe pattern, or full declaration |
| `Get<T>(instance)` / `Set(instance, value)` | Reads/writes instance fields (`std::string`, handles, and primitives supported) |
| `Ptr<T>(instance)` / `Ref<T>(instance)` | Returns direct pointer/reference to an instance field (`nullptr` for static/invalid) |
| `GetStatic<T>()` / `SetStatic(value)` | Reads or writes static and `const` (literal) fields |

## Good to Know

- Never call `Get()`, `Set()`, `Ptr()`, or `Ref()` on a static field — they return default/`nullptr` safely, so always use `GetStatic<T>()` and `SetStatic(value)` for static fields.
- `Set()` automatically runs `Sx::GcWriteField` for managed handles, VM object pointers, `nullptr`, and strings, while `SetStatic()` safely rejects `Literal`, `HasFieldRva`, or mismatched reference/value writes.
- Modifying managed references through `Ptr<T>()` or `Ref<T>()` skips the GC write barrier — only use `Ptr`/`Ref` for plain value types like `int`, `float`, or structs without object references.

## See Also

- [Sx::Class](Class.md) — Looking up fields by name, offset, or pattern
- [Sx::Object](Object.md) — Quick dynamic `GetField` / `SetField` helpers
- [Sx::Mirror](Mirror.md) — Cached zero-overhead field bindings
- [GcHandle](../core/GcHandle.md) — GC write barriers and object roots
- [Back to All Features](../../APIReference.md)
