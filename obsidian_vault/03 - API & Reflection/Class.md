---
title: Class
tags:
  - api
  - reflection
  - class
  - il2cpp
  - lock-free
aliases:
  - Sx::Class
  - Il2CppClass
  - Class::WellKnown
layer: api
header: include/SxIL2CPP/API/Class.hpp
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# `Sx::Class`

## Plain-English Overview

`Sx::Class` is the centerpiece of SxIL2CPP_v2's reflection model, wrapping IL2CPP's `Il2CppClass*`. Every C# `class`, `struct`, `enum`, `interface`, delegate, array type, and inflated generic specialization is represented at runtime by an `Il2CppClass*`.

From a `Class`, you can inspect inheritance (`Parent`, `Parents`, `Interfaces`, `IsAssignableFrom`, `IsSubclassOf`, `Implements`), walk nested types (`DeclaringType`, `NestedClasses`, `NestedClass`), query fields/methods/properties/events by name, index, offset, pattern, or [Query v2](Query%20v2.md), instantiate managed objects (`Instantiate`), inflate open generics (`Inflate`), and grab 24 cached BCL classes via `Class::WellKnown`.

**Performance architecture (`src/API/Class.cpp`)**: Field and method tables are cached lazily per `Il2CppClass*` in an internal lock-free open-addressed **`FlatClassTable`** holding immutable `ClassMetadataSlab` arrays (with pre-extracted `std::string_view` names and method parameter counts). After first load, `FieldsSpan()`, `MethodsSpan()`, `Field(name)`, and `Method(name, argCount)` execute with **zero mutex locks, zero atomic RMWs, zero vector copies, and zero heap allocations**. Retired table buffers stay alive until `Sx::Shutdown()` invokes [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) cleanup, guaranteeing that returned `std::span`s remain valid for the entire active runtime session.

---

## Header, Umbrella & Memory Layout

```cpp
#include "include/SxIL2CPP/API/Class.hpp"  // Direct header (also includes Field, Method, Property, Event, Type)
#include "./SxIL2CPP_v2/api.h"             // Reflection layer umbrella
#include "./SxIL2CPP_v2/include.h"         // Full library umbrella
```

| Property | Value |
| --- | --- |
| **Namespace** | `Sx` |
| **Wrapped Pointer** | `Il2CppClass*` |
| **Layout** | `sizeof(Sx::Class) == sizeof(void*)`, trivially copyable, `constexpr`-constructible |
| **Inherits `ManagedHandleTag`?** | **No** — wraps an immortal IL2CPP VM type descriptor, not a GC heap object |
| **Internal Caches** | Lock-free `FlatClassTable` (fields/methods slabs), `std::shared_mutex` generic inflation cache (`g_classInflateCache`), and 24 lock-free `std::atomic<Il2CppClass*>` `WellKnown` slots — all cleared cleanly on `Sx::Shutdown()` via [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) |

---

## Complete Function & Method Reference

### Construction, Validity & Comparison

| Signature | Description |
| --- | --- |
| `constexpr Class() noexcept = default` | Constructs a null/invalid `Class` handle. |
| `constexpr explicit Class(Il2CppClass* raw) noexcept` | Wraps a raw `Il2CppClass*`. |
| `explicit Class(const Il2CppClass* raw) noexcept` | Convenience constructor accepting `const Il2CppClass*` (e.g., from `il2cpp_image_get_class` on newer Unity versions); performs `const_cast`. |
| `[[nodiscard]] constexpr Il2CppClass* Raw() const noexcept` | Returns the underlying `Il2CppClass*`. |
| `[[nodiscard]] constexpr bool Valid() const noexcept` | Returns `true` iff `Raw() != nullptr`. |
| `[[nodiscard]] constexpr explicit operator bool() const noexcept` | Equivalent to `Valid()`. |
| `[[nodiscard]] constexpr bool operator==(const Class&) const noexcept = default` | Pointer equality comparison. |

### Metadata & Type Hierarchy

| Signature | Description |
| --- | --- |
| `[[nodiscard]] std::string_view Name() const noexcept` | Unqualified class name (`il2cpp_class_get_name`), e.g. `"PlayerController"` or ``"List`1"``. Zero-copy view. |
| `[[nodiscard]] std::string_view Namespace() const noexcept` | Namespace string (`il2cpp_class_get_namespace`), e.g. `"UnityEngine"` or `""` for global/nested types. |
| `[[nodiscard]] std::string FullName() const` | Walks the entire `DeclaringType()` chain (up to depth 32) and prefixes the outermost type's namespace: `"Namespace.Outer.Inner"`. |
| `[[nodiscard]] Class Parent() const noexcept` | Direct base class (`il2cpp_class_get_parent`), or invalid for `System.Object` and interfaces. |
| `[[nodiscard]] Class DeclaringType() const noexcept` | Enclosing class for nested types (`il2cpp_class_get_declaring_type`), or invalid for top-level types. |
| `[[nodiscard]] Image GetImage() const noexcept` | Owning [Image](Image.md) (`il2cpp_class_get_image`). |
| `[[nodiscard]] std::vector<Class> Parents() const` | Full ancestor chain `[Parent(), Parent().Parent(), ...]` up to `System.Object` (cycle-guarded at depth 64). |
| `[[nodiscard]] std::vector<Class> Interfaces() const` | Direct interfaces reported by `il2cpp_class_get_interfaces`. |
| `[[nodiscard]] std::vector<Class> NestedClasses() const` | Direct nested types reported by `il2cpp_class_get_nested_types`. |
| `[[nodiscard]] Class NestedClass(std::string_view name) const` | Finds a direct nested class whose `Name() == name`. |
| `[[nodiscard]] bool IsAssignableFrom(Class other) const noexcept` | Returns `true` if an instance of `other` can be assigned to `this` (`il2cpp_class_is_assignable_from`, falling back to `other.IsSubclassOf(*this, true)`). |
| `[[nodiscard]] bool IsSubclassOf(Class base, bool checkInterfaces = false) const noexcept` | Returns `true` if `this == base` or derives from `base` (and optionally implements `base` when `checkInterfaces == true`). |
| `[[nodiscard]] bool Implements(Class iface) const noexcept` | Recursively walks both base classes and super-interfaces (up to depth 32) to check whether `this` implements `iface`. |

### Type Flags, Predicates & Runtime Data

| Signature | Description |
| --- | --- |
| `[[nodiscard]] uint32_t Flags() const noexcept` | ECMA-335 `TypeAttributes` bitmask (`Sx::TypeAttr::*` in [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md)). |
| `[[nodiscard]] bool IsValueType() const noexcept` | `true` for C# `struct`s, primitives, and `enum`s (`il2cpp_class_is_valuetype`). |
| `[[nodiscard]] bool IsEnum() const noexcept` | `true` for C# `enum` types (`il2cpp_class_is_enum`). |
| `[[nodiscard]] bool IsInterface() const noexcept` | `true` for interfaces (`il2cpp_class_is_interface`). |
| `[[nodiscard]] bool IsAbstract() const noexcept` | `true` for abstract classes & interfaces (`il2cpp_class_is_abstract`). |
| `[[nodiscard]] bool IsGeneric() const noexcept` | `true` for open generic type definitions such as ``List`1`` (`il2cpp_class_is_generic`). |
| `[[nodiscard]] bool IsInflated() const noexcept` | `true` for closed/inflated generic instances such as `List<int>` (`il2cpp_class_is_inflated`). |
| `[[nodiscard]] int32_t InstanceSize() const noexcept` | Managed instance byte size including `Il2CppObject` header (`il2cpp_class_instance_size`). |
| `[[nodiscard]] Class ElementClass() const noexcept` | Array element class, enum underlying class, or self (`il2cpp_class_get_element_class`). |
| `[[nodiscard]] Sx::Type GetType() const noexcept` | Returns the class's [Type](Type.md) descriptor (`il2cpp_class_get_type`). |
| `[[nodiscard]] Sx::Type Type() const noexcept` | Inline alias for `GetType()`. |
| `[[nodiscard]] void* StaticFieldData() const noexcept` | Raw pointer to the class's static field storage buffer (`il2cpp_class_get_static_field_data`). Call `EnsureStaticInit()` first if the type's `.cctor` may not have run yet. |
| `void EnsureStaticInit() const noexcept` | Invokes `il2cpp_runtime_class_init(raw_)` to guarantee static constructors (`.cctor`) and static field storage are initialized. |

### Zero-Copy Lock-Free Spans & Member Enumeration

| Signature | Description |
| --- | --- |
| `[[nodiscard]] std::span<FieldInfo* const> FieldsSpan() const noexcept` | **Zero-copy, lock-free** span of all declared `FieldInfo*` entries on `this` class (backed by `FlatClassTable`). Valid until `Sx::Shutdown()`. |
| `[[nodiscard]] std::span<const MethodInfo* const> MethodsSpan() const noexcept` | **Zero-copy, lock-free** span of all declared `const MethodInfo*` entries on `this` class. Valid until `Sx::Shutdown()`. |
| `[[nodiscard]] std::vector<Sx::Field> Fields() const` | Copies `FieldsSpan()` into a vector of [Field](Field.md) handles. |
| `[[nodiscard]] std::vector<Sx::Method> Methods() const` | Copies `MethodsSpan()` into a vector of [Method](Method.md) handles. |
| `[[nodiscard]] std::vector<Sx::Property> Properties() const` | Enumerates declared [Property](Property.md) handles via `il2cpp_class_get_properties`. |
| `[[nodiscard]] std::vector<Sx::Event> Events() const` | Enumerates declared [Event](Event.md) handles via `il2cpp_class_get_events`. |

### Field Lookup & Pattern Matching

| Signature | Description |
| --- | --- |
| `[[nodiscard]] Sx::Field Field(std::string_view name, bool includeInherited = true) const` | Lock-free zero-alloc hot-path lookup using `FlatClassTable` slabs; walks up `Parent()` chain (up to depth 64) when `includeInherited == true`. Falls back to `il2cpp_class_get_field_from_name` (stack buffer for names `< 256` bytes) if slab is empty. |
| `[[nodiscard]] Sx::Field Field(size_t index) const` | Bounds-checked access into `FieldsSpan()[index]`. |
| `[[nodiscard]] Sx::Field FieldByOffset(size_t offset, bool isStatic = false) const` | Finds the declared field whose `IsStatic() == isStatic && Offset() == offset`. |
| `[[nodiscard]] Sx::Field FieldByPattern(std::string_view pattern) const` | Exact match against `Field::Pattern()` (e.g. `"{private, Single, _health}"` or `"{private, nullptr, nullptr}"`). |
| `[[nodiscard]] Sx::Field FieldByPatternContains(std::string_view fragment) const` | Substring match against `Field::Pattern()`. |
| `[[nodiscard]] Sx::Field FindField(const FieldQuery& query) const` | Returns the first declared field where `query.Matches(f)` is `true`. Note: for `Between`/`Nth`/`Unique` semantics across declared fields, `query.Find(cls)` is also available directly on [FieldQuery](Query%20v2.md). |
| `[[nodiscard]] std::string FieldPattern() const` | Concatenates every declared field's `Pattern()` into `"{ {f0}, {f1}, ... }"` (parity with AdvancedDumper format). |

### Method Lookup & Pattern Matching

| Signature | Description |
| --- | --- |
| `[[nodiscard]] Sx::Method Method(std::string_view name, int argCount = -1, bool includeInherited = true) const` | Lock-free zero-alloc hot-path lookup via `FlatClassTable`. Pass `argCount = -1` to match any overload, or an exact parameter count (`0`, `1`, `2`, ...). Walks `Parent()` chain when `includeInherited == true`. |
| `[[nodiscard]] Sx::Method Method(size_t index) const` | Bounds-checked access into `MethodsSpan()[index]`. |
| `[[nodiscard]] Sx::Method MethodByPattern(std::string_view pattern, int additionalIndex = 0) const` | Matches `Method::Pattern() == pattern` and returns `MethodsSpan()[matchedIndex + additionalIndex]` (bounds-checked) — useful for anchoring onto a known method and stepping `+/- N` slots to an adjacent obfuscated method! |
| `[[nodiscard]] Sx::Method MethodByPatternContains(std::string_view fragment, int additionalIndex = 0) const` | Same as `MethodByPattern`, using substring match `m.Pattern().find(fragment) != npos`. |
| `[[nodiscard]] Sx::Method FindMethod(const MethodQuery& query) const` | Returns the first declared method where `query.Matches(m)` is `true`. |

### Property & Event Lookup

| Signature | Description |
| --- | --- |
| `[[nodiscard]] Sx::Property Property(std::string_view name, bool includeInherited = true) const` | Looks up a [Property](Property.md) by exact name (using `il2cpp_class_get_property_from_name`, with iterator fallback), optionally walking `Parent()`. |
| `[[nodiscard]] Sx::Event Event(std::string_view name, bool includeInherited = true) const` | Looks up an [Event](Event.md) by exact name (iterating `il2cpp_class_get_events`), optionally walking `Parent()`. |

### Instantiation & Generic Inflation

| Signature | Description |
| --- | --- |
| `[[nodiscard]] Sx::Object Instantiate(bool callCtor = true) const` | Allocates a managed instance via `il2cpp_object_new`. If `callCtor == true`, invokes the parameterless constructor (catching and logging any managed exception via `il2cpp_runtime_object_init_exception`, with fallback to `il2cpp_runtime_object_init` or `.ctor()`). Returns an invalid [Object](Object.md) if the constructor throws! |
| `[[nodiscard]] Sx::Object Instantiate(bool callCtor, Sx::Exception& outException) const` | Same as above, also returning the thrown [Exception](Exception.md) in `outException` if construction fails. |
| `[[nodiscard]] Class Inflate(std::span<const Class> typeArgs) const` | Thread-safe cached generic class inflation (``List`1`` + `[Int32]` -> `List<Int32>`). Performs `System.Type.MakeGenericType(Type[])` reflection **outside** the cache lock (writing array elements with `GcWriteField`), converts via `il2cpp_class_from_system_type`, and caches the resulting `Il2CppClass*`. Returns `*this` if `typeArgs.empty()`. |

### `Class::WellKnown` — Cached BCL Shortcuts

All 24 helpers resolve lazily from `Image::Corlib()` into lock-free `std::atomic<Il2CppClass*>` slots (cleared on `Sx::Shutdown()`):

| Method | Managed Type | Method | Managed Type |
| --- | --- | --- | --- |
| `WellKnown::Void()` | `System.Void` | `WellKnown::Boolean()` | `System.Boolean` |
| `WellKnown::Int32()` | `System.Int32` | `WellKnown::IntPtr()` | `System.IntPtr` |
| `WellKnown::UInt32()` | `System.UInt32` | `WellKnown::UIntPtr()` | `System.UIntPtr` |
| `WellKnown::Int64()` | `System.Int64` | `WellKnown::String()` | `System.String` |
| `WellKnown::UInt64()` | `System.UInt64` | `WellKnown::Object()` | `System.Object` |
| `WellKnown::Int16()` | `System.Int16` | `WellKnown::Type()` | `System.Type` |
| `WellKnown::UInt16()` | `System.UInt16` | `WellKnown::List()` | ``System.Collections.Generic.List`1`` |
| `WellKnown::SByte()` | `System.SByte` | `WellKnown::Dictionary()` | ``System.Collections.Generic.Dictionary`2`` |
| `WellKnown::Byte()` | `System.Byte` | `WellKnown::Delegate()` | `System.Delegate` |
| `WellKnown::Char()` | `System.Char` | `WellKnown::MulticastDelegate()` | `System.MulticastDelegate` |
| `WellKnown::Single()` | `System.Single` | `WellKnown::Array()` | `System.Array` |
| `WellKnown::Double()` | `System.Double` | `WellKnown::Exception()` | `System.Exception` |

---

## Real-World Game RE & Modding Examples

### 1. Inflating `Dictionary<String, Player>` & Instantiating Safely

```cpp
#include "./SxIL2CPP_v2/api.h"
#include <array>

Sx::Object CreatePlayerMap(Sx::Class playerCls) {
    const std::array<Sx::Class, 2> args = {
        Sx::Class::WellKnown::String(),
        playerCls
    };
    Sx::Class dictCls = Sx::Class::WellKnown::Dictionary().Inflate(args);
    if (!dictCls) return {};

    Sx::Exception exc{};
    Sx::Object dictObj = dictCls.Instantiate(/*callCtor=*/true, exc);
    if (!dictObj && exc) {
        SX_LOG_ERROR("Mod", "Dict ctor failed: %s", exc.Format().c_str());
    }
    return dictObj;
}
```

### 2. Anchored Neighbor Method Lookup on an Obfuscated Class

When a game obfuscates every custom method name (`KDJFHGTPLMN`) but Unity's own lifecycle callback (`Awake`, `Update`, `OnDestroy`) stays unobfuscated in the method table:

```cpp
#include "./SxIL2CPP_v2/api.h"

Sx::Method FindObfuscatedMethodAfterUpdate(Sx::Class playerCls) {
    // Match "Update" pattern, then step +1 slot in the class's MethodsSpan():
    Sx::Method m = playerCls.MethodByPatternContains(", Void, Update, {}}", /*additionalIndex=*/+1);
    if (m.Valid()) return m;

    // More resilient across patches: use MethodQuery instead of slot offset:
    Sx::MethodQuery mq;
    mq.Returns("System.Void")
      .Params({"System.Single", "UnityEngine.Vector3"})
      .IsStatic(false);
    return playerCls.FindMethod(mq);
}
```

---

## Gotchas & Best Practices

> [!WARNING]
> **Never `Instantiate(true)` on a `UnityEngine.MonoBehaviour` or `Component`**
> Unity forbids constructing `MonoBehaviour` subclasses via raw `il2cpp_object_new` — it creates a C# shell with no native C++ Unity engine peer (`m_CachedPtr == nullptr`). Use `GameObject::AddComponent` from [Engine Facades](../05%20-%20Unity%20Engine/Engine%20Facades.md) instead. `Class::Instantiate()` is for plain C# classes, `ScriptableObject` derivatives (prefer `ScriptableObject.CreateInstance`), DTOs, and BCL collections.

> [!WARNING]
> **AOT Generic Stripping During `Inflate()`**
> Because IL2CPP compiles generics Ahead-Of-Time, `Class::Inflate({Arg})` only succeeds for generic instantiations whose code/metadata exists in the binary (or shares reference-type codegen with an existing reference-type instantiation like `List<object>`). Value-type arguments (`List<CustomStruct>`) that were never instantiated in the original C# project will fail `MakeGenericType` at runtime.

> [!TIP]
> **Use `FieldsSpan()` / `MethodsSpan()` in Loops and Tools**
> `Fields()` and `Methods()` allocate a `std::vector` copy on every call. In hot loops, dumpers, or scanners, iterate `for (FieldInfo* raw : cls.FieldsSpan())` directly — it costs a single atomic acquire load with zero allocations.

---

## Cross-References (XRefs)

- **Layer MOC**: [_API & Reflection MOC](_API%20&%20Reflection%20MOC.md)
- **Direct Hierarchy**: [Image](Image.md) · [Type](Type.md) · [Field](Field.md) · [Method](Method.md) · [Property](Property.md) · [Event](Event.md) · [Object](Object.md) · [Exception](Exception.md)
- **Query & Mirroring**: [Query v2](Query%20v2.md) · [MetadataIndex](MetadataIndex.md) · [NameClassifier](NameClassifier.md) · [Mirror](Mirror.md)
- **Core Dependencies**: [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) · [Exports](../02%20-%20Platform%20&%20Core/Exports.md) · [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md) · [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md) · [Log](../02%20-%20Platform%20&%20Core/Log.md)
- **System Integration**: [TypeMap](../04%20-%20System%20Types/TypeMap.md) · [List](../04%20-%20System%20Types/List.md) · [Dictionary](../04%20-%20System%20Types/Dictionary.md) · [Array & ByteArray](../04%20-%20System%20Types/Array%20&%20ByteArray.md) · [Enum](../04%20-%20System%20Types/Enum.md)
- **Tooling**: [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) · [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md) · [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md)
