---
title: Field
tags:
  - api
  - reflection
  - field
  - gc-write-barrier
  - il2cpp
aliases:
  - Sx::Field
  - FieldInfo
layer: api
header: include/SxIL2CPP/API/Field.hpp
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# `Sx::Field`

## Plain-English Overview

`Sx::Field` wraps IL2CPP's `FieldInfo*` metadata handle, giving you both full field metadata inspection (`Name`, `GetType`, `Parent`, `Offset`, `Flags`, `AccessName`, `Pattern`, `Dump`) and typed memory read/write access for both **instance fields** (`Ptr`, `Ref`, `Get`, `Set`) and **static / const literal fields** (`GetStatic`, `SetStatic`).

Its most important safety guarantee: **every reference-type write through `Field::Set` automatically routes through `Sx::GcWriteField`** (`il2cpp_gc_wbarrier_set_field`), preventing incremental/generational GC corruption! In addition, reading/writing `std::string`, `std::string_view`, or `const char*` transparently converts UTF-8 $\leftrightarrow$ managed UTF-16 `Il2CppString*`, and reading/writing any `ManagedHandle` (`Sx::Object`, `Sx::String`, `Sx::List<T>`, [Mirror](Mirror.md) handles, `Unity::Transform`, etc.) works directly without raw casts.

---

## Header, Umbrella & Memory Layout

```cpp
#include "include/SxIL2CPP/API/Field.hpp"  // Direct header (also includes Core/GcHandle.hpp, Core/Marshal.hpp)
#include "./SxIL2CPP_v2/api.h"             // Reflection layer umbrella
#include "./SxIL2CPP_v2/include.h"         // Full library umbrella
```

| Property | Value |
| --- | --- |
| **Namespace** | `Sx` |
| **Wrapped Pointer** | `FieldInfo*` |
| **Layout** | `sizeof(Sx::Field) == sizeof(void*)`, trivially copyable, `constexpr`-constructible |
| **Inherits `ManagedHandleTag`?** | **No** — wraps an immortal IL2CPP VM `FieldInfo*` |
| **GC Write Barrier** | `Field::Set` calls `Sx::GcWriteField` for `ManagedHandle`, `GcRoot`/`GcPinned`, `nullptr_t`, C/C++ strings, and any raw pointer `T*`. `Field::SetStatic` calls `il2cpp_field_static_set_value`. |

---

## Complete Function & Method Reference

### Construction, Validity & Comparison

| Signature | Description |
| --- | --- |
| `constexpr Field() noexcept = default` | Constructs an invalid/null `Field` handle. |
| `constexpr explicit Field(FieldInfo* raw) noexcept` | Wraps a raw `FieldInfo*`. |
| `[[nodiscard]] constexpr FieldInfo* Raw() const noexcept` | Returns the underlying `FieldInfo*`. |
| `[[nodiscard]] constexpr bool Valid() const noexcept` | Returns `true` iff `Raw() != nullptr`. |
| `[[nodiscard]] constexpr explicit operator bool() const noexcept` | Equivalent to `Valid()`. |
| `[[nodiscard]] constexpr bool operator==(const Field&) const noexcept = default` | Pointer equality comparison. |

### Metadata & Formatting

| Signature | Description |
| --- | --- |
| `[[nodiscard]] std::string_view Name() const noexcept` | Field name (`il2cpp_field_get_name`), zero-copy view. |
| `[[nodiscard]] Sx::Type GetType() const noexcept` | Field [Type](Type.md) (`il2cpp_field_get_type`). |
| `[[nodiscard]] Sx::Type Type() const noexcept` | Alias for `GetType()`. |
| `[[nodiscard]] Sx::Class Parent() const noexcept` | Declaring [Class](Class.md) (`il2cpp_field_get_parent`). |
| `[[nodiscard]] size_t Offset() const noexcept` | Byte offset (`il2cpp_field_get_offset`). For instance fields: offset from the `Il2CppObject*` header. For static fields: offset inside `Parent().StaticFieldData()`. |
| `[[nodiscard]] uint32_t Flags() const noexcept` | ECMA-335 `FieldAttributes` bitmask (`Sx::FieldAttr::*` in [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md)). |
| `[[nodiscard]] bool IsStatic() const noexcept` | `(Flags() & FieldAttr::Static) != 0`. (Note: `const` literal fields in C# also have the `Static` bit set!) |
| `[[nodiscard]] bool IsLiteral() const noexcept` | `true` for C# `const` / enum constant fields (`il2cpp_field_is_literal` or `FieldAttr::Literal`). |
| `[[nodiscard]] bool IsConst() const noexcept` | Inline alias for `IsLiteral()`. |
| `[[nodiscard]] bool IsThreadStatic() const noexcept` | `true` for `[ThreadStatic]` fields (`il2cpp_field_is_thread_static` or thread-static offset sentinel). |
| `[[nodiscard]] bool HasFieldRva() const noexcept` | `true` when `(Flags() & FieldAttr::HasFieldRVA) != 0` (PE/ELF RVA-backed static array initializer data). |
| `[[nodiscard]] bool IsReadonly() const noexcept` | `(Flags() & FieldAttr::InitOnly) != 0` (C# `readonly`). |
| `[[nodiscard]] bool IsPrivate() const noexcept` | `(Flags() & FieldAttr::AccessMask) == FieldAttr::Private`. |
| `[[nodiscard]] bool IsPublic() const noexcept` | `(Flags() & FieldAttr::AccessMask) == FieldAttr::Public`. |
| `[[nodiscard]] std::string AccessName() const` | Formats ECMA access + modifiers: e.g. `"public"`, `"private static readonly"`, `"protected internal"`, `"public const"`. |
| `[[nodiscard]] std::string Pattern() const` | Formats `"{<AccessName>, <Type::PatternFullName>, <Name>}"` applying `PatternFormat` to each component (e.g. `"{private, Single, _hp}"` or `"{public, nullptr, nullptr}"`). |
| `[[nodiscard]] std::string Dump() const` | Human-readable C# declaration string: `"<AccessName> <Type::FullName> <Name>"`. |

### Instance Field Access

All instance accessors accept any `Obj` supported by `Detail::UnwrapObject` ([Marshal](../02%20-%20Platform%20&%20Core/Marshal.md)): `Sx::Object`, any `ManagedHandle` ([Mirror](Mirror.md), `Unity::*`, `System::*`), `GcRoot<T>`, `GcPinned<T>`, or raw `Il2CppObject*` / `void*`.

| Signature | Behavior & Safety |
| --- | --- |
| `template <typename T, typename Obj> [[nodiscard]] T* Ptr(const Obj& instance) const noexcept` | Computes `reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(obj) + Offset())`. Returns `nullptr` safely if `!Valid()`, `IsStatic()`, or `obj == nullptr`. |
| `template <typename T, typename Obj> [[nodiscard]] T& Ref(const Obj& instance) const noexcept` | Dereferences `Ptr<T>(instance)`. If `Ptr` returns `nullptr`, returns a zero-reset `thread_local T fallback{}` so dereferencing never segfaults (writes to the fallback are discarded). |
| `template <typename T, typename Obj> [[nodiscard]] T Get(const Obj& instance) const noexcept(!std::is_same_v<std::remove_cvref_t<T>, std::string>)` | Null-safe typed read:<br>• `ManagedHandle<T>` -> loads raw `void*` slot and wraps via `FromRawHandle<T>`.<br>• `std::string` -> reads `Il2CppString*` slot and converts UTF-16 to UTF-8.<br>• Value types -> `std::memcpy` from `Ptr<T>(instance)` (strict-aliasing & alignment safe!). Returns `T{}` on null/invalid. |
| `template <typename T, typename Obj> void Set(const Obj& instance, const T& value) const noexcept` | Null-safe typed write (no-op if `!Valid()`, `IsStatic()`, or null `instance`):<br>• `ManagedHandle`, `GcRoot`/`GcPinned`, `nullptr_t`, raw pointer -> **`GcWriteField(obj, slot, rawPtr)`**.<br>• `const char*` / `char*` / `std::string_view` / `std::string` -> allocates `Il2CppString*` and writes via **`GcWriteField`**.<br>• Value types -> `std::memcpy` into `addr`. |

### Static & Literal Field Access

| Signature | Behavior & Safety |
| --- | --- |
| `template <typename T> [[nodiscard]] T GetStatic() const noexcept(!std::is_same_v<std::remove_cvref_t<T>, std::string>)` | Size-validated static read (`FieldStaticGetRefRaw` / `FieldStaticGetValueRaw`). Handles `ManagedHandle`, `std::string` (UTF-16 -> UTF-8), VM pointers, and value types (including `const`/enum literals!). Returns `T{}` if invalid. |
| `template <typename T> void SetStatic(const T& value) const noexcept` | Passes `Il2CppObject*` directly to `il2cpp_field_static_set_value` for reference fields (`FieldStaticSetRefRaw`) and `&value` for value fields (`FieldStaticSetValueRaw`), safely rejecting non-static, `Literal`, `HasFieldRVA`, or reference/value mismatches. |

---

## Real-World Game RE & Modding Examples

### 1. Reading & Writing Mixed Primitive, String, and Managed Reference Fields

```cpp
#include "./SxIL2CPP_v2/api.h"

void BoostPlayer(Sx::Object playerObj) {
    Sx::Class cls = playerObj.GetClass();

    // Primitive value-type read/write (memcpy-safe)
    Sx::Field hpField = cls.Field("_health");
    if (hpField) {
        float curHp = hpField.Get<float>(playerObj);
        hpField.Set<float>(playerObj, curHp + 500.0f);
    }

    // String field write: allocates Il2CppString* and writes through GcWriteField!
    if (Sx::Field nameField = cls.Field("_displayName")) {
        nameField.Set(playerObj, "BossSlayer");
        std::string readBack = nameField.Get<std::string>(playerObj);
    }

    // Static singleton read (ensure .cctor ran if needed)
    if (Sx::Field instField = cls.Field("Instance")) {
        cls.EnsureStaticInit();
        Sx::Object localPlayer = instField.GetStatic<Sx::Object>();
    }
}
```

### 2. Resolving Obfuscated Fields by Offset, Pattern, or Anchor (`FieldQuery`)

```cpp
#include "./SxIL2CPP_v2/api.h"

Sx::Field FindObfuscatedAmmoField(Sx::Class weaponCls) {
    // Structural FieldQuery: find the 2nd Int32 field situated between a Camera and a String field
    Sx::FieldQuery q;
    q.Type("System.Int32")
     .IsStatic(false)
     .Between(Sx::FieldQuery{}.Type("UnityEngine.Camera"),
              Sx::FieldQuery{}.Type("System.String"))
     .Nth(1);
    return q.Find(weaponCls);
}
```

---

## Gotchas & Best Practices

> [!CAUTION]
> **Never Write Managed Object Pointers Through `Field::Ref<Il2CppObject*>()` or `Field::Ptr<void*>()`**
> `Ref<T>()` and `Ptr<T>()` return raw memory references that **bypass the GC write barrier**. Use them only for primitive/POD value types (`float`, `int32_t`, `Vector3`). For ANY reference type (`Il2CppObject*`, `Sx::String`, `Sx::Object`, [Mirror](Mirror.md) handles), ALWAYS use `Field::Set(...)` so `Sx::GcWriteField` notifies the incremental garbage collector! See [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md).

> [!WARNING]
> **Value-Type (`struct`) Fields Are Unboxed Inline — Do NOT Pass `T*` to `Set`**
> If a C# class has a `UnityEngine.Vector3` field (a `struct`), pass a `Vector3` by value (`field.Set(obj, vec3)`), NOT `&vec3`. Passing a raw pointer `T*` triggers the pointer branch of `Field::Set`, which invokes `GcWriteField` and overwrites 8 bytes with the stack pointer address!

> [!WARNING]
> **`Ptr()` / `Get()` / `Set()` Return Null / No-Op on Static Fields**
> `Ptr`, `Ref`, `Get`, and `Set` explicitly check `if (IsStatic()) return ...`. Always use `GetStatic<T>()` and `SetStatic(val)` for static fields (and call `cls.EnsureStaticInit()` if the class might not have been touched by game code yet).

> [!TIP]
> **Cache Hot Fields with [`MirrorField<T>`](Mirror.md)**
> Every call to `Field::Offset()` invokes `il2cpp_field_get_offset`. In per-frame loops (ESP/Aimbot), use [`MirrorField<T>`](Mirror.md) or [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) to cache the byte offset in a lock-free `std::atomic<size_t>` once!

---

## Cross-References (XRefs)

- **Layer MOC**: [_API & Reflection MOC](_API%20&%20Reflection%20MOC.md)
- **Direct Neighbors**: [Class](Class.md) · [Type](Type.md) · [Object](Object.md) · [Property](Property.md)
- **Caching & Queries**: [Mirror](Mirror.md) · [Query v2](Query%20v2.md) · [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md)
- **Core Dependencies**: [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [Marshal](../02%20-%20Platform%20&%20Core/Marshal.md) · [Exports](../02%20-%20Platform%20&%20Core/Exports.md) · [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md)
- **System & Diagnostics**: [String & SmallCStr](../04%20-%20System%20Types/String%20&%20SmallCStr.md) · [Math Suite](../04%20-%20System%20Types/Math%20Suite.md) · [Watch & FieldWatcher](../07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md) · [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md)
