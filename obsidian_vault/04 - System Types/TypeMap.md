---
title: TypeMap
tags:
  - system
  - typemap
  - reflection
  - generics
aliases:
  - ToIl2CppClass
  - TypeMapTraits
  - Sx::ToIl2CppClass
layer: system
header: include/SxIL2CPP/System/TypeMap.hpp
namespace: Sx::System
platforms: [windows, linux, android, ios]
---

# TypeMap (`ToIl2CppClass<T>` & `TypeMapTraits<T>`)

> [!NOTE]
> **Plain-English Overview**
> `TypeMap.hpp` is the compile-time-to-runtime type bridge of `SxIL2CPP_v2`. Given any C++ primitive, raw pointer, managed BCL handle, generic collection (`Array<T>`, `List<T>`, `Dictionary<K,V>`, `HashSet<T>`, `Queue<T>`, `Stack<T>`), Unity object handle, Unity math struct, modern .NET value type (`DateTime`, `Guid`, `Decimal`, `ValueTuple`, `NativeArray`, `Task`, `AsyncOperation`), or user-defined type, `Sx::ToIl2CppClass<T>()` resolves its exact runtime `Sx::Class` (`Il2CppClass*`).
>
> It powers automatic generic inflation (`List<T>::New`, `Dictionary<K,V>::New`, `HashSet<T>::New`), `Array<T>::New`, `ManagedArg<Sx::Object>` automatic boxing (`Sx::Object::Box`), and `ManagedCallback::CreateAction<Args...>` / `CreateFunc<Ret, Args...>` / `CreateUnityAction<Args...>` delegate class inflation!

---

> [!NOTE]
> **Memory, GC & ABI Guarantees**
> - **Zero allocations on built-in primitive/well-known mappings**: Primitives and core BCL types resolve directly through `Sx::Class::WellKnown::*()` (cached inside [Class](../03%20-%20API%20&%20Reflection/Class.md)).
> - **Pointer-preservation rule**: Raw pointers (`void*`, `int32_t*`, `MyStruct*`) map to **`System.IntPtr`**, NOT to their stripped pointee type (`Void`/`Int32`). Only the 4 well-known VM pointer types (`Il2CppString*`, `Il2CppObject*`, `Il2CppArray*`, `Il2CppException*`) map directly to their managed class.
> - **Platform-width aware**: `char` checks `std::is_signed_v<char>` (`SByte` vs `Byte`); `long` / `unsigned long` checks `sizeof(long) == 8` (`Int64`/`UInt64` on LP64 Linux/macOS/Android64/iOS vs `Int32`/`UInt32` on LLP64 Windows).
> - **Recursive generic inflation**: Nested generic types like `Dictionary<String, List<Array<uint8_t>>>` recursively resolve inner element classes and invoke `Class::Inflate()` / `il2cpp_array_class_get`.
> - **Header-only & ultra-thin**: Forward-declares `Sx::Unity::*` handles to avoid circular header dependencies with `Unity/`.

---

## Complete Function & Struct Reference

### `Sx::System::ToIl2CppClass<T>()` (aliased as `Sx::ToIl2CppClass<T>()`)

```cpp
namespace Sx::System {
    template <typename T>
    [[nodiscard]] Sx::Class ToIl2CppClass();
}

namespace Sx {
    using System::ToIl2CppClass;
}
```

Strips `const`, `volatile`, and reference qualifiers (`using Clean = std::remove_cvref_t<T>;`) and maps `Clean` according to the exact compile-time dispatch table below:

#### 1. Raw Pointers

| C++ Type (`Clean`) | Resolved Managed Class | Resolution Path |
|---|---|---|
| `Il2CppString*` | `System.String` | `Sx::Class::WellKnown::String()` |
| `Il2CppObject*` | `System.Object` | `Sx::Class::WellKnown::Object()` |
| `Il2CppArray*` | `System.Array` | `Sx::Class::WellKnown::Array()` |
| `Il2CppException*` | `System.Exception` | `Sx::Class::WellKnown::Exception()` |
| Any other `T*` (e.g., `void*`, `int32_t*`, `float*`) | `System.IntPtr` | `Sx::Class::WellKnown::IntPtr()` |

#### 2. C++ Primitives

| C++ Type (`Clean`) | Resolved Managed Class | Notes |
|---|---|---|
| `void` | `System.Void` | `WellKnown::Void()` |
| `bool` | `System.Boolean` | `WellKnown::Boolean()` |
| `char16_t` (`Il2CppChar`) | `System.Char` | `WellKnown::Char()` |
| `int8_t`, `signed char` | `System.SByte` | `WellKnown::SByte()` |
| `uint8_t` (`Sx::byte`), `unsigned char` | `System.Byte` | `WellKnown::Byte()` |
| `char` | `System.SByte` or `System.Byte` | Follows `std::is_signed_v<char>` |
| `int16_t` | `System.Int16` | `WellKnown::Int16()` |
| `uint16_t` | `System.UInt16` | `WellKnown::UInt16()` |
| `int32_t` | `System.Int32` | `WellKnown::Int32()` |
| `uint32_t` | `System.UInt32` | `WellKnown::UInt32()` |
| `int64_t` | `System.Int64` | `WellKnown::Int64()` |
| `uint64_t` | `System.UInt64` | `WellKnown::UInt64()` |
| `intptr_t` | `System.IntPtr` | `WellKnown::IntPtr()` |
| `uintptr_t` | `System.UIntPtr` | `WellKnown::UIntPtr()` |
| `long` | `System.Int64` (8 B) / `System.Int32` (4 B) | LP64 vs LLP64 safe |
| `unsigned long` | `System.UInt64` (8 B) / `System.UInt32` (4 B) | LP64 vs LLP64 safe |
| `float` | `System.Single` | `WellKnown::Single()` |
| `double` | `System.Double` | `WellKnown::Double()` |

#### 3. Built-In Managed Handles & Generic Collections

| C++ Type (`Clean`) | Resolved Managed Class | Resolution Path |
|---|---|---|
| `Sx::System::String` | `System.String` | `WellKnown::String()` |
| `Sx::Object` | `System.Object` | `WellKnown::Object()` |
| `Sx::Exception` | `System.Exception` | `WellKnown::Exception()` |
| `Sx::System::Delegate` | `System.Delegate` | `WellKnown::Delegate()` |
| `Sx::System::MulticastDelegate` | `System.MulticastDelegate` | `WellKnown::MulticastDelegate()` |
| `Sx::System::Array<Elem>` | `Elem[]` (1-D SZArray) | `il2cpp_array_class_get(ToIl2CppClass<Elem>().Raw(), 1)` |
| `Sx::System::List<Elem>` | ``System.Collections.Generic.List`1<Elem>`` | `WellKnown::List().Inflate({ ToIl2CppClass<Elem>() })` |
| `Sx::System::Dictionary<K, V>` | ``System.Collections.Generic.Dictionary`2<K, V>`` | `WellKnown::Dictionary().Inflate({ K, V })` |

#### 4. Built-In Unity Handles & Math Structs

| C++ Type (`Clean`) | Resolved Managed Class | Image |
|---|---|---|
| `Sx::Unity::UnityObject` | `UnityEngine.Object` | `Sx::Image::UnityCore()` |
| `Sx::Unity::GameObject` | `UnityEngine.GameObject` | `Sx::Image::UnityCore()` |
| `Sx::Unity::Transform` | `UnityEngine.Transform` | `Sx::Image::UnityCore()` |
| `Sx::Unity::Component` | `UnityEngine.Component` | `Sx::Image::UnityCore()` |
| `Sx::Unity::Camera` | `UnityEngine.Camera` | `Sx::Image::UnityCore()` |
| `Vector2`, `Vector3`, `Vector4`, `Quaternion`, `Color`, `Color32`, `Rect`, `Bounds`, `Matrix4x4` | `UnityEngine.<Name>` | `Sx::Image::UnityCore()` |

#### 5. Built-In `TypeMapTraits<T>` Specializations (Other System Headers)

When `Clean` does not match the hard-coded branches above, `ToIl2CppClass<T>()` calls `Sx::System::TypeMapTraits<Clean>::Resolve()`. The following headers ship ready-to-use specializations:

| Header | Specialized Types |
|---|---|
| [Collections.hpp](HashSet%20Queue%20Stack.md) | `HashSet<T>`, `Queue<T>`, `Stack<T>` (searches `mscorlib`, `System.Core.dll`, `System.dll`, `System.Collections.dll`, `netstandard.dll`, then all images) |
| [ModernTypes.hpp](ModernTypes.md) | `DateTime`, `TimeSpan`, `Guid`, `Decimal`, `ValueTuple<>`, `ValueTuple<Ts...>` (1..7 + recursive ``ValueTuple`8``), `NativeArray<T>`, `AsyncOperation`, `Task<void>`, `Task<T>` |

---

### `Sx::System::TypeMapTraits<T>` (User Extension Point)

```cpp
namespace Sx::System {
    template <typename T>
    struct TypeMapTraits {
        [[nodiscard]] static Sx::Class Resolve() { return {}; }
    };
}
```

Specialize `Sx::System::TypeMapTraits<YourType>` for any game-specific struct or custom `ManagedHandle` wrapper so it works automatically everywhere `ToIl2CppClass<T>()` is used:
- `Sx::Array<YourType>::New(...)` and `{ ... }` initializer lists
- `Sx::List<YourType>`, `Sx::Dictionary<K, YourType>`, `Sx::HashSet<YourType>`, `Sx::Queue<YourType>`, `Sx::Stack<YourType>`
- `Sx::ManagedArg<Sx::Object>` automatic boxing (`dict["item"] = myStruct;`)
- `Sx::ManagedCallback::CreateAction<YourType>(...)`, `CreateFunc<YourType, ...>(...)`, `CreateUnityAction<YourType>(...)`

---

## Real-World C++20 Game RE/Modding Examples

### Example 1: Custom Game Struct Specialization Enabling Collections, Boxing & Delegates

```cpp
#include "./SxIL2CPP_v2/include.h"

struct DamageInfo {
    float   amount;
    int32_t sourceId;
    bool    isCrit;
};

// Register DamageInfo with TypeMap so every System container & delegate knows its runtime Class
template <>
struct Sx::System::TypeMapTraits<DamageInfo> {
    [[nodiscard]] static Sx::Class Resolve() {
        return Sx::Image::Find("Assembly-CSharp.dll").GetClass("Game.Combat", "DamageInfo");
    }
};

void SetupCombatHooks(Sx::Object combatManager, Sx::Event onDamageEvent) {
    // 1. Works in generic collections & arrays automatically
    Sx::List<DamageInfo> history = {
        DamageInfo{ 45.0f, 1, false },
        DamageInfo{ 90.0f, 2, true  },
    };

    // 2. Works in heterogeneous Dictionary<String, Object> via automatic Sx::Object::Box!
    Sx::Dictionary<Sx::String, Sx::Object> payload = {
        { "lastHit", DamageInfo{ 120.5f, 7, true } },
        { "history", history },
    };

    // 3. Works in zero-JIT System.Action<DamageInfo> delegates!
    auto cb = Sx::ManagedCallback::CreateAction<DamageInfo>([](DamageInfo info) {
        SX_LOG_INFO("Combat", "Hit for %.1f (crit=%d)", info.amount, info.isCrit ? 1 : 0);
    });
    auto sub = Sx::EventSubscription::Subscribe(onDamageEvent, combatManager, std::move(cb));
}
```

### Example 2: Inspecting Inflated Generic Classes at Runtime

```cpp
// Inflates System.Collections.Generic.Dictionary`2<System.String, System.Byte[]>
Sx::Class dictCls = Sx::ToIl2CppClass<Sx::Dictionary<Sx::String, Sx::ByteArray>>();
if (dictCls.Valid()) {
    SX_LOG_INFO("TypeMap", "Resolved: %s", dictCls.FullName().c_str());
}

// Inflates UnityEngine.Vector3[]
Sx::Class vecArrCls = Sx::ToIl2CppClass<Sx::Array<Sx::System::Vector3>>();
```

---

> [!WARNING]
> **Pitfalls & IL2CPP AOT Generic Stripping**
> - **AOT generic inflation limits**: IL2CPP compiles generic instantiations Ahead-Of-Time. `ToIl2CppClass<List<MyStruct>>()` calls `Class::Inflate()`, which succeeds only if the target value-type instantiation exists in the game binary (or shares reference-type codegen — **reference-type generics** like `List<Il2CppObject*>`, `Dictionary<String, ByteArray>`, or `Action<String>` almost always inflate cleanly because IL2CPP shares `__Il2CppFullySharedGenericType` / reference codegen). Always check `.Valid()` on returned classes and handles!
> - **Avoid resolving before `Sx::Init()`**: `ToIl2CppClass<T>()` relies on `Sx::GetExports()` and `Sx::Image::Corlib()` / `UnityCore()`. Calling it before `Sx::Init()` returns an invalid `Sx::Class{}`.

> [!TIP]
> **Performance Tip**
> `Sx::Class::WellKnown::*()` caches core classes after first lookup, whereas `Class::Inflate()` and `Sx::Image::GetClass()` perform runtime queries. Cache frequently reused `Sx::Class` results (or use `ListMethodCache` / `DictMethodCache`, which already cache resolved `MethodInfo*` pointers lock-free per `Il2CppClass*`).

---

## Cross-References (XRefs)

- **System MOC**: [_System Types MOC](_System%20Types%20MOC.md)
- **Direct Consumers in System Layer**: [ManagedArg](ManagedArg.md), [Array & ByteArray](Array%20&%20ByteArray.md), [List](List.md), [Dictionary](Dictionary.md), [HashSet Queue Stack](HashSet%20Queue%20Stack.md), [Action Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md), [ModernTypes](ModernTypes.md), [Math Suite](Math%20Suite.md)
- **Core & API Foundations**: [Class](../03%20-%20API%20&%20Reflection/Class.md), [Image](../03%20-%20API%20&%20Reflection/Image.md), [Object](../03%20-%20API%20&%20Reflection/Object.md), [Exports](../02%20-%20Platform%20&%20Core/Exports.md), [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md), [UnityObject & UnityObjectPtr](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md)
- **Concepts**: [C-Sharp Style Ergonomics](../01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md), [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md)
