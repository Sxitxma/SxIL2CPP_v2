---
title: Type
tags:
  - api
  - reflection
  - type
  - patterns
  - il2cpp
aliases:
  - Sx::Type
  - Il2CppType
  - IsObfuscated
  - PatternFormat
layer: api
header: include/SxIL2CPP/API/Type.hpp
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# `Sx::Type`

## Plain-English Overview

`Sx::Type` wraps IL2CPP's `const Il2CppType*` — the **type signature** attached to every [Field](Field.md), [Method](Method.md) return/parameter, [Event](Event.md), and [Class](Class.md). While a [Class](Class.md) describes the type *definition* (`System.Int32`, `Player`), a `Type` describes *how that type is used in a signature*: primitive `TypeEnum` kind (`I4`, `R4`, `String`, `SzArray`, `Array`, `GenericInst`, `Ptr`, `Var`, `MVar`), whether it is passed by reference (`ref`/`out` -> `IsByRef()`), pointer indirection (`IsPointer()`), or static modifiers (`IsStatic()`).

`Type.hpp` also exposes the canonical pattern-formatting helpers (`IsObfuscated`, `PatternFormat`, and `Type::PatternFullName()`) that convert obfuscated non-ASCII names into `"nullptr"` and enums into `"ENUM"` while preserving nested classes, generic arguments, pointer stars (`*`), array ranks (`[]`, `[,]`), and ByRef suffixes (`&`).

---

## Header, Umbrella & Memory Layout

```cpp
#include "include/SxIL2CPP/API/Type.hpp"  // Direct header
#include "./SxIL2CPP_v2/api.h"            // Reflection layer umbrella
#include "./SxIL2CPP_v2/include.h"        // Full library umbrella
```

| Property | Value |
| --- | --- |
| **Namespace** | `Sx` |
| **Wrapped Pointer** | `const Il2CppType*` |
| **Layout** | `sizeof(Sx::Type) == sizeof(void*)`, trivially copyable, `constexpr`-constructible |
| **Inherits `ManagedHandleTag`?** | **No** — wraps an immortal IL2CPP VM metadata descriptor |
| **Thread Safety** | Completely stateless and thread-safe; `RawName()` allocates via `il2cpp_type_get_name` and immediately frees the VM buffer via `il2cpp_free`. |

---

## Complete Function & Method Reference

### Free Functions in `Type.hpp`

| Signature | Description |
| --- | --- |
| `[[nodiscard]] bool IsObfuscated(std::string_view sv) noexcept` | Fast canonical byte check: returns `true` if any byte in `sv` is outside printable ASCII (`c < 0x20 \|\| c >= 0x7F`). Preserves exact parity with AdvancedDumper's `"nullptr"` pattern format. For ASCII BeeByte / Confusable / Entropy obfuscation detection, see [Sx::IsLikelyObfuscated](NameClassifier.md). |
| `[[nodiscard]] std::string PatternFormat(std::string_view sv)` | Returns `"nullptr"` if `IsObfuscated(sv)` is `true`, otherwise returns `std::string(sv)`. |

### Construction, Validity & Comparison

| Signature | Description |
| --- | --- |
| `constexpr Type() noexcept = default` | Constructs an invalid/null `Type` handle. |
| `constexpr explicit Type(const Il2CppType* raw) noexcept` | Wraps a raw `const Il2CppType*`. |
| `[[nodiscard]] constexpr const Il2CppType* Raw() const noexcept` | Returns the underlying `const Il2CppType*`. |
| `[[nodiscard]] constexpr bool Valid() const noexcept` | Returns `true` iff `Raw() != nullptr`. |
| `[[nodiscard]] constexpr explicit operator bool() const noexcept` | Same as `Valid()`. |
| `[[nodiscard]] constexpr bool operator==(const Type&) const noexcept = default` | Raw pointer equality. Note: two distinct `Il2CppType*` structs can describe the same semantic type (e.g., differing `attrs`) — use `Equals()` for semantic equality! |
| `[[nodiscard]] bool Equals(Type other) const noexcept` | Semantic type equality via `il2cpp_type_equals(raw_, other.raw_)` (fast-paths pointer identity). |
| `[[nodiscard]] TypeEnum Kind() const noexcept` | Returns `static_cast<TypeEnum>(il2cpp_type_get_type(raw_) & 0xFF)` (see `Sx::TypeEnum` in [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md)). Returns `TypeEnum::End` if invalid. |

### Type Predicates

| Signature | Exact Implementation / Semantics |
| --- | --- |
| `[[nodiscard]] bool IsVoid() const noexcept` | `Kind() == TypeEnum::Void` |
| `[[nodiscard]] bool IsBoolean() const noexcept` | `Kind() == TypeEnum::Boolean` |
| `[[nodiscard]] bool IsChar() const noexcept` | `Kind() == TypeEnum::Char` |
| `[[nodiscard]] bool IsInt() const noexcept` | `Kind() == TypeEnum::I4` (32-bit signed `System.Int32` specifically) |
| `[[nodiscard]] bool IsFloat() const noexcept` | `Kind() == TypeEnum::R4` (`System.Single`) |
| `[[nodiscard]] bool IsDouble() const noexcept` | `Kind() == TypeEnum::R8` (`System.Double`) |
| `[[nodiscard]] bool IsString() const noexcept` | `Kind() == TypeEnum::String` |
| `[[nodiscard]] bool IsObject() const noexcept` | `Kind() == TypeEnum::Object` |
| `[[nodiscard]] bool IsSzArray() const noexcept` | `Kind() == TypeEnum::SzArray` (single-dimensional 0-based `T[]`) |
| `[[nodiscard]] bool IsMultiDimArray() const noexcept` | `Kind() == TypeEnum::Array` (multi-dimensional `T[,]`, `T[,,]`) |
| `[[nodiscard]] bool IsArray() const noexcept` | `IsSzArray() \|\| IsMultiDimArray()` |
| `[[nodiscard]] bool IsGenericInst() const noexcept` | `Kind() == TypeEnum::GenericInst` (closed generic such as `List<Player>`) |
| `[[nodiscard]] bool IsInflated() const noexcept` | Inline alias for `IsGenericInst()` |
| `[[nodiscard]] bool IsGeneric() const noexcept` | `GetClass().IsGeneric()` (open generic definition) |
| `[[nodiscard]] bool IsByRef() const noexcept` | `il2cpp_type_is_byref(raw_)` (`true` for C# `ref`, `out`, `in` parameters) |
| `[[nodiscard]] bool IsPointer() const noexcept` | `il2cpp_type_is_pointer_type(raw_)` (falls back to `Kind() == TypeEnum::Ptr`) |
| `[[nodiscard]] bool IsStatic() const noexcept` | `il2cpp_type_is_static(raw_)` |
| `[[nodiscard]] bool IsValueType() const noexcept` | `GetClass().IsValueType()` |
| `[[nodiscard]] bool IsEnum() const noexcept` | `GetClass().IsEnum()` |
| `[[nodiscard]] bool IsClass() const noexcept` | `Kind() == TypeEnum::Class` |

### Conversions

| Signature | Description |
| --- | --- |
| `[[nodiscard]] Sx::Class GetClass() const noexcept` | Calls `il2cpp_class_from_type(raw_)` and returns the corresponding [Class](Class.md). **Guard against `TypeEnum::Var` / `TypeEnum::MVar` before calling!** |
| `[[nodiscard]] Sx::Object ReflectionObject() const noexcept` | Returns the managed `System.Type` (`Il2CppReflectionType*`) wrapped in [Object](Object.md) via `il2cpp_type_get_object(raw_)`. Essential for passing `typeof(T)` into Unity/C# APIs like `GetComponent(Type)` or `MakeGenericType(Type[])`. |

### Naming & Obfuscation-Resistant Formatting

All formatting functions guard against open generic type parameters (`Var`/`MVar`), properly distinguish `SzArray` (`data = Il2CppType*`) from multi-dimensional `Array` (`data = Il2CppArrayType*`), strip generic arity suffixes (`` `1 ``, `` `2 ``), walk full nested `DeclaringType` chains, and enforce a recursion depth cap (`kMaxTypeDepth = 32`).

| Signature | Example Output (`Dictionary<String, Foo/Bar>[]&`) | Details |
| --- | --- | --- |
| `[[nodiscard]] std::string Name() const` | ``"Dictionary`2[]"`` (or raw `"T"` for `Var`/`MVar`) | Nested class chain without namespace (`Outer.Inner`). |
| `[[nodiscard]] std::string FullName() const` | `"System.Collections.Generic.Dictionary<System.String, Game.Foo.Bar>[]&"` | Full human-readable C#-style signature with namespace, generic args, array rank commas (`[,]`), `*`, and `&`. |
| `[[nodiscard]] std::string PatternFullName() const` | `"Dictionary<String, nullptr>[]&"` (if `Foo/Bar` is non-ASCII) | Unqualified pattern signature: `Var`/`MVar` -> `"nullptr"`, any `Enum` -> `"ENUM"`, non-ASCII obfuscated names -> `"nullptr"`, preserving `[]`, `[,]`, `*`, `&`, and `<...>`. |
| `[[nodiscard]] std::string RawName() const` | Raw IL2CPP VM string | Direct output of `il2cpp_type_get_name(raw_)` (automatically freed via `il2cpp_free`). |

---

## Real-World Game RE & Modding Examples

### 1. Passing `typeof(T)` to Unity's `FindObjectsOfType(System.Type)`

```cpp
#include "./SxIL2CPP_v2/api.h"

Sx::Object GetManagedSystemType(Sx::Class cls) {
    // Converts Il2CppClass* -> const Il2CppType* -> System.Type (Il2CppObject*)
    return cls.GetType().ReflectionObject();
}
```

### 2. Inspecting `ref`/`out` Parameters & Detecting Value vs Reference Types

```cpp
#include "./SxIL2CPP_v2/api.h"
#include <cstdio>

void PrintMethodSignatureDetails(Sx::Method m) {
    std::printf("%s %.*s(\n",
                m.ReturnType().FullName().c_str(),
                static_cast<int>(m.Name().size()), m.Name().data());

    for (uint32_t i = 0; i < m.ParamCount(); ++i) {
        Sx::Type pt = m.ParamType(i);
        std::printf("  [%u] %-40s  byref=%d  enum=%d  pattern=%s\n",
                    i,
                    pt.FullName().c_str(),
                    pt.IsByRef() ? 1 : 0,
                    pt.IsEnum() ? 1 : 0,
                    pt.PatternFullName().c_str());
    }
    std::printf(")\n");
}
```

---

## Gotchas & Best Practices

> [!CAUTION]
> **Never Call `GetClass()` Blindly on Open Generic Parameters (`Var` / `MVar`)**
> When inspecting methods or fields of an open generic class definition (such as ``List`1`` or ``Dictionary`2``), parameter/field types may have `Kind() == TypeEnum::Var` or `TypeEnum::MVar`. Calling `il2cpp_class_from_type` on a `Var`/`MVar` can crash or assert inside some IL2CPP builds! Always check `kind != TypeEnum::Var && kind != TypeEnum::MVar` before invoking `GetClass()`, `IsValueType()`, `IsEnum()`, or `IsGeneric()`. Notice that `FullName()`, `PatternFullName()`, and `Name()` already perform this guard internally.

> [!WARNING]
> **`IsObfuscated()` vs `NameClassifier::IsLikelyObfuscated()`**
> `Sx::IsObfuscated(sv)` in `Type.hpp` intentionally checks **only** non-ASCII/control bytes so that `Field::Pattern()`, `Method::Pattern()`, and `Type::PatternFullName()` stay 100% compatible with legacy AdvancedDumper `"nullptr"` patterns. To catch ASCII obfuscators (BeeByte `KDJFHGTPLMN`, confusables `O0I1l1O0`, random hex/alphanumeric), use [NameClassifier](NameClassifier.md) (`Sx::IsLikelyObfuscated` / `Sx::SemanticObfTag`).

> [!NOTE]
> **`IsInt()` Matches Only 32-Bit Signed `Int32`**
> `Type::IsInt()` checks `Kind() == TypeEnum::I4`. For `Int64`, `UInt32`, `Byte`, `Int16`, etc., switch directly on `type.Kind()` using `Sx::TypeEnum` from [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md).

---

## Cross-References (XRefs)

- **Layer MOC**: [_API & Reflection MOC](_API%20&%20Reflection%20MOC.md)
- **Direct Neighbors**: [Class](Class.md) · [Field](Field.md) · [Method](Method.md) · [Event](Event.md) · [Object](Object.md)
- **Obfuscation & Queries**: [NameClassifier](NameClassifier.md) · [Query v2](Query%20v2.md) · [MetadataIndex](MetadataIndex.md) · [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md)
- **Core Dependencies**: [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md) · [Exports](../02%20-%20Platform%20&%20Core/Exports.md)
- **System Mapping**: [TypeMap](../04%20-%20System%20Types/TypeMap.md) · [Enum](../04%20-%20System%20Types/Enum.md)
- **Tooling**: [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) · [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md)
