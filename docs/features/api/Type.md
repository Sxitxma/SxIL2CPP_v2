# Sx::Type

`Sx::Type` is a lightweight handle wrapping `const Il2CppType*`, describing the exact managed type of a field, method parameter, or return value. It is mainly used to check type kinds (primitives, arrays, generics, `ref`/`out`), convert to `Sx::Class` or `System.Type`, and format obfuscation-safe pattern strings.

Include: `#include "./SxIL2CPP_v2/api.h"` (or `#include "./SxIL2CPP_v2/include/SxIL2CPP/API/Type.hpp"`) · Header: `include/SxIL2CPP/API/Type.hpp`

## Quick Examples

### 1. Inspect field types using built-in checks

```cpp
Sx::Class player = Sx::Image::AssemblyCSharp().Class("Game.Player");
for (const Sx::Field& f : player.Fields()) {
    Sx::Type t = f.GetType();
    if (t.IsFloat() || t.IsInt()) {
        SX_LOG_INFO("Type", "Numeric field %.*s: %s",
                    (int)f.Name().size(), f.Name().data(), t.FullName().c_str());
    } else if (t.IsArray() || t.IsGenericInst()) {
        SX_LOG_INFO("Type", "Collection field %.*s: %s",
                    (int)f.Name().size(), f.Name().data(), t.FullName().c_str());
    }
}
```

### 2. Check `ref`/`out` parameters and get a `System.Type` object

```cpp
Sx::Method raycast = physicsCls.Method("Raycast", 4);
for (uint32_t i = 0; i < raycast.ParamCount(); ++i) {
    Sx::Type pt = raycast.ParamType(i);
    if (pt.IsByRef()) {
        SX_LOG_INFO("Type", "Param %u is ref/out: %s", i, pt.FullName().c_str());
    }
}
Sx::Object systemTypeObj = player.GetType().ReflectionObject();
```

### 3. Build obfuscation-safe pattern text for non-ASCII symbols

```cpp
Sx::Type t = field.GetType();
std::string safeType = t.PatternFullName(); // Replaces non-ASCII names with "nullptr"
std::string safeName = Sx::PatternFormat(field.Name());

if (Sx::IsObfuscated(field.Name())) {
    SX_LOG_INFO("Type", "Obfuscated field uses pattern type: %s", safeType.c_str());
}
```

## Key APIs

| API | What it does |
|---|---|
| `Kind()` / `Equals(other)` | Returns `Sx::TypeEnum` or compares semantic equality via IL2CPP |
| `IsVoid()` / `IsBoolean()` / `IsChar()` / `IsInt()` / `IsFloat()` / `IsDouble()` / `IsString()` / `IsObject()` | Fast checks for common built-in C# types |
| `IsArray()` / `IsSzArray()` / `IsMultiDimArray()` / `IsPointer()` / `IsByRef()` / `IsStatic()` | Checks arrays, pointers, `ref`/`out`, and static type modifiers |
| `IsClass()` / `IsValueType()` / `IsEnum()` / `IsGeneric()` / `IsGenericInst()` (`IsInflated()`) | Checks class, struct, enum, and generic status |
| `GetClass()` / `ReflectionObject()` | Converts to `Sx::Class` or boxed `System.Type` (`Sx::Object`) |
| `Name()` / `FullName()` / `PatternFullName()` / `RawName()` | Formats short name, full C#-style name, pattern name, or raw IL2CPP name |
| `Sx::IsObfuscated(sv)` / `Sx::PatternFormat(sv)` | Checks for non-ASCII/control characters and replaces them with `"nullptr"` |

## Good to Know

- Avoid calling `GetClass()` on open generic type parameters (`TypeEnum::Var` or `TypeEnum::MVar`); check `Kind()` first or call `Name()`/`FullName()`, which handle them safely.
- `operator==` compares raw `const Il2CppType*` pointers; use `Equals(other)` when checking whether two distinct descriptors represent the same managed type.
- `Sx::IsObfuscated()` only checks for non-ASCII/control characters to stay compatible with dumper patterns; for ASCII obfuscation (BeeByte, `Il1O0o`, random strings), use `Sx::NameClassifier`.

## See Also

- [Sx::Class](Class.md) — Converting between `Sx::Class` and `Sx::Type`
- [Sx::Field](Field.md) — Reading field types and patterns
- [Sx::Method](Method.md) — Inspecting return and parameter types
- [Sx::NameClassifier](NameClassifier.md) — Full ASCII + Unicode obfuscation detector
- [Types](../core/Types.md) — `Sx::TypeEnum` values and IL2CPP ABI handles
- [Back to All Features](../../APIReference.md)
