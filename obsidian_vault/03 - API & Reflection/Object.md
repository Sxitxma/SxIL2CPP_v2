---
title: Object
tags:
  - api
  - reflection
  - object
  - managed-handle
  - gc
  - il2cpp
aliases:
  - Sx::Object
  - Il2CppObject
layer: api
header: include/SxIL2CPP/API/Object.hpp
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# `Sx::Object`

## Plain-English Overview

`Sx::Object` is the universal base handle for **every GC-managed heap object** in IL2CPP, wrapping `Il2CppObject*` (the C++ equivalent of C#'s `System.Object`). Every concrete reference-type handle in SxIL2CPP_v2 — including [`Sx::Mirror<Derived, Base>`](Mirror.md), [Sx::String](../04%20-%20System%20Types/String%20&%20SmallCStr.md), [`Sx::Array<T>`](../04%20-%20System%20Types/Array%20&%20ByteArray.md), [`Sx::List<T>`](../04%20-%20System%20Types/List.md), [`Sx::Dictionary<K, V>`](../04%20-%20System%20Types/Dictionary.md), [Sx::Delegate](../04%20-%20System%20Types/Delegate%20&%20MulticastDelegate.md), and [Sx::Unity::UnityObject](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md) — shares the same `ManagedHandleTag` layout invariants (`sizeof == sizeof(void*)`, trivially copyable).

`Object` provides a dynamic, C#-like reflection API right on any runtime instance: inspect its concrete runtime [Class](Class.md) (`GetClass`, `Is`), read/write fields (`Field`, `GetField<T>`, `SetField<T>`), read/write properties (`Prop<T>`, `SetProp<T>`), invoke methods by name (`TryCall<R>`, `Call<R>`), and `Box` / `Unbox` C# value types (`int`, `float`, `Vector3`, `enum`s).

---

## Header, Umbrella & Memory Layout

```cpp
#include "include/SxIL2CPP/API/Object.hpp"  // Direct header (also includes Class, Exception, Field, Method, Property, Marshal)
#include "./SxIL2CPP_v2/api.h"              // Reflection layer umbrella
#include "./SxIL2CPP_v2/include.h"          // Full library umbrella
```

| Property | Value |
| --- | --- |
| **Namespace** | `Sx` |
| **Wrapped Pointer** | `Il2CppObject*` |
| **Inherits `ManagedHandleTag`?** | **Yes** (`class Object : public ManagedHandleTag`) |
| **Compile-Time Invariants** | `static_assert(sizeof(Object) == sizeof(void*) && std::is_trivially_copyable_v<Object>)`<br>`static_assert(ManagedHandle<Object>)` |
| **GC Ownership** | **Non-owning weak-style raw pointer wrapper.** Does NOT keep the managed object alive across GC safepoints! Store long-lived references inside [`Sx::GcRoot<Il2CppObject>`](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) or [Sx::Unity::UnityObjectPtr](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md). |

> [!CAUTION]
> **GC Lifetime Rule for All `ManagedHandle` Types**
> `Sx::Object` (and every `ManagedHandleTag` subclass) is a **pointer-sized value view**, NOT a GC root. It is completely safe on the stack while executing on an attached thread within a single frame/callback, or when the object is already rooted by Unity's scene graph. If you hold an `Object` in a global, queue, or background thread across frames, root it with [Sx::GcRoot](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md)! See [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md).

---

## Complete Function & Method Reference

### Construction, Validity & Comparison

| Signature | Description |
| --- | --- |
| `constexpr Object() noexcept = default` | Constructs a null `Object` handle (`Valid() == false`). |
| `constexpr explicit Object(Il2CppObject* raw) noexcept` | Wraps a raw `Il2CppObject*`. |
| `[[nodiscard]] constexpr Il2CppObject* Raw() const noexcept` | Returns the underlying `Il2CppObject*`. |
| `[[nodiscard]] constexpr bool Valid() const noexcept` | Returns `true` iff `Raw() != nullptr`. |
| `[[nodiscard]] constexpr explicit operator bool() const noexcept` | Equivalent to `Valid()`. |
| `[[nodiscard]] constexpr bool operator==(const Object&) const noexcept = default` | Reference identity comparison (`Object.ReferenceEquals`). |

### Runtime Type Inspection

| Signature | Description |
| --- | --- |
| `[[nodiscard]] Sx::Class GetClass() const noexcept` | Returns the object's concrete runtime [Class](Class.md) (`il2cpp_object_get_class(raw_)`). |
| `[[nodiscard]] bool Is(Sx::Class klass) const noexcept` | Runtime `is` check: returns `klass.IsAssignableFrom(GetClass())`. Supports inheritance chains and interface checks! |

### Dynamic Field Access

| Signature | Description |
| --- | --- |
| `[[nodiscard]] Sx::Field Field(std::string_view name) const` | Resolves `GetClass().Field(name)` (lock-free `FlatClassTable` lookup, walking inherited classes). |
| `template <typename T> [[nodiscard]] T GetField(std::string_view name) const` | Looks up `Field(name)` and calls `f.Get<T>(*this)`. Supports primitives, structs, `std::string`, and any `ManagedHandle`. Returns `T{}` if missing/null. |
| `template <typename T> void SetField(std::string_view name, const T& value) const` | Looks up `Field(name)` and calls `f.Set<T>(*this, value)` — automatically applying `GcWriteField` for all managed reference/string writes! |

### Dynamic Property Access

| Signature | Description |
| --- | --- |
| `template <typename T> [[nodiscard]] T Prop(std::string_view name) const` | Looks up `GetClass().Property(name)` and invokes `p.Get<T>(*this)`. Returns `T{}` if missing/write-only/throws. |
| `template <typename T> void SetProp(std::string_view name, const T& value) const` | Looks up `GetClass().Property(name)` and invokes `p.Set<T>(*this, value)`. |

### Dynamic Method Invocation

| Signature | Description |
| --- | --- |
| `template <typename R = void, typename... Args> [[nodiscard]] InvokeResult<R> TryCall(std::string_view methodName, Args&&... args) const` | Resolves `GetClass().Method(methodName, sizeof...(Args))` and calls `m.TryRuntimeInvoke<R>(*this, std::forward<Args>(args)...)`. Returns `InvokeResult<R>::Failure()` if the class or method isn't found, or `Failure(exc)` if managed code throws. |
| `template <typename R = void, typename... Args> R Call(std::string_view methodName, Args&&... args) const` | Convenience wrapper over `TryCall<R>`: returns `res.Value()` on success or `R{}` on error/exception. |

### Boxing & Unboxing Value Types

| Signature | Description |
| --- | --- |
| `template <typename T> [[nodiscard]] T Unbox() const noexcept` | If `T` is `Sx::System::Nullable<U>`, unboxes per ECMA-335 (`nullptr` -> empty `Nullable<U>{}`, boxed `U` -> populated `Nullable<U>(val)`). If `T` satisfies `ManagedHandle<T>`, wraps `raw_` directly via `FromRawHandle<T>(raw_)`. Otherwise validates boxed value size (`ValidateObjectUnboxSize`), calls `il2cpp_object_unbox(raw_)`, and copies `sizeof(T)` bytes via `std::memcpy`. Returns `T{}` on null or size mismatch. |
| `template <typename T> [[nodiscard]] static Object Box(Sx::Class valueTypeClass, const T& value) noexcept` | Boxes a C++ value type (or `Sx::System::Nullable<U>`, returning empty `Object{}` when `!value.HasValue()`) into a managed `Il2CppObject*` via `il2cpp_value_box(valueTypeClass.Raw(), &copy)`. |

---

## Real-World Game RE & Modding Examples

### 1. Zero-Boilerplate Exploration & Dynamic Manipulation

```cpp
#include "./SxIL2CPP_v2/api.h"
#include <cstdio>

void DebugLogManagedObject(Sx::Object obj) {
    if (!obj) return;

    // Call System.Object.ToString() safely
    auto strRes = obj.TryCall<std::string>("ToString");
    std::printf("[%s] ToString() = %s\n",
                obj.GetClass().FullName().c_str(),
                strRes.Ok() ? strRes.Value().c_str() : "<threw>");

    // Check interface/base type dynamically
    Sx::Class compCls = Sx::Image::UnityCore().GetClass("UnityEngine", "Component");
    if (obj.Is(compCls)) {
        Sx::Object go = obj.Prop<Sx::Object>("gameObject");
        std::string goName = go.Prop<std::string>("name");
        std::printf("  Attached to GameObject '%s'\n", goName.c_str());
    }
}
```

### 2. Boxing a Value Type for `Dictionary<string, object>` & Unboxing the Result

```cpp
#include "./SxIL2CPP_v2/api.h"

void PassBoxedScore(Sx::Object analyticsDict) {
    // Box a 32-bit integer into a managed System.Object
    Sx::Object boxedScore = Sx::Object::Box<int32_t>(Sx::Class::WellKnown::Int32(), 9999);
    analyticsDict.Call("set_Item", "high_score", boxedScore);

    // Retrieve and unbox back to int32_t
    Sx::Object fetched = analyticsDict.Call<Sx::Object>("get_Item", "high_score");
    int32_t score = fetched.Unbox<int32_t>();
    (void)score;
}
```

---

## Gotchas & Best Practices

> [!TIP]
> **Dynamic `Object` Helpers vs Compiled [Mirror](Mirror.md) Accessors**
> `obj.GetField<float>("_hp")` and `obj.Call<void>("Heal", 50.0f)` resolve the class and member name on every call (and `Call` goes through `il2cpp_runtime_invoke`). They are fantastic for rapid prototyping, debug consoles, and one-off tools, whereas hot per-frame code should wrap the class with [Mirror](Mirror.md) (`SX_MIRROR_CLASS` + `SX_MIRROR_FIELD` + `SX_MIRROR_METHOD`) for single-atomic-load offset reads and direct zero-boxing calls!

> [!WARNING]
> **Never `Unbox<T>()` an Unverified Object Type**
> `Object::Unbox<T>()` copies `sizeof(T)` bytes straight out of `il2cpp_object_unbox(raw_)`. Calling `obj.Unbox<double>()` on a boxed `int32_t` reads 4 bytes past the boxed allocation! Always verify `obj.GetClass() == Sx::Class::WellKnown::Double()` (or check `obj.GetClass().IsValueType()`) before unboxing unknown `System.Object` values.

> [!WARNING]
> **`Object::Valid()` Does NOT Detect Destroyed Unity Objects**
> In Unity, a destroyed `MonoBehaviour` or `GameObject` still has a non-null C# wrapper (`raw_ != nullptr`, so `Object::Valid() == true`), while its native engine pointer (`m_CachedPtr`) is `nullptr`! For Unity engine types, wrap with [Sx::Unity::UnityObject](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md) and check `IsAlive()`.

---

## Cross-References (XRefs)

- **Layer MOC**: [_API & Reflection MOC](_API%20&%20Reflection%20MOC.md)
- **Direct Neighbors**: [Class](Class.md) · [Field](Field.md) · [Method](Method.md) · [Property](Property.md) · [Event](Event.md) · [Exception](Exception.md)
- **Typed Mirrors**: [Mirror](Mirror.md) · [C-Sharp Style Ergonomics](../01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md)
- **GC & Core Safety**: [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) · [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [Marshal](../02%20-%20Platform%20&%20Core/Marshal.md) · [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md)
- **Derived Handle Families**: [String & SmallCStr](../04%20-%20System%20Types/String%20&%20SmallCStr.md) · [Array & ByteArray](../04%20-%20System%20Types/Array%20&%20ByteArray.md) · [List](../04%20-%20System%20Types/List.md) · [Dictionary](../04%20-%20System%20Types/Dictionary.md) · [UnityObject & UnityObjectPtr](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md)
- **Runtime Inspection**: [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md) · [ObjectScanner](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectScanner.md) · [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md)
