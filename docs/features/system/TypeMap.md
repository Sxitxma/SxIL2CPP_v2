# Sx::ToIl2CppClass (TypeMap)

`Sx::ToIl2CppClass<T>()` converts a C++ type into its runtime `Sx::Class` in IL2CPP. It is mainly used under the hood by generic collections, boxing, and delegate factories — and by your code whenever you need to inflate generics or map custom C++ structs.

**Include:** `#include "./SxIL2CPP_v2/include.h"` (or `#include "./SxIL2CPP_v2/system.h"`) · **Header:** `include/SxIL2CPP/System/TypeMap.hpp`

## Quick Examples

### 1. Look up runtime classes from C++ types

```cpp
Sx::Class intCls   = Sx::ToIl2CppClass<int32_t>();                         // System.Int32
Sx::Class strCls   = Sx::ToIl2CppClass<Sx::String>();                      // System.String
Sx::Class arrCls   = Sx::ToIl2CppClass<Sx::Array<float>>();                // System.Single[]
Sx::Class dictCls  = Sx::ToIl2CppClass<Sx::Dictionary<Sx::String, int>>(); // Dictionary<string, int>
Sx::Class vec3Cls  = Sx::ToIl2CppClass<Sx::System::Vector3>();             // UnityEngine.Vector3
```

### 2. Inflate a generic C# method or box a struct

```cpp
// Inflate Component.GetComponent<T>() or any generic method using C++ types
Sx::Class typeArgs[] = { Sx::ToIl2CppClass<Sx::Unity::Camera>() };
Sx::Method getCam = getCompOpen.Inflate(typeArgs);

// Box a Unity math struct into System.Object
Sx::System::Vector3 pos{ 1.0f, 2.0f, 3.0f };
Sx::Object boxed = Sx::Object::Box(Sx::ToIl2CppClass<Sx::System::Vector3>(), pos);
```

### 3. Map your own custom C++ struct with `TypeMapTraits`

```cpp
struct DamageInfo {
    int32_t amount;
    float   critChance;
};

template <>
struct Sx::System::TypeMapTraits<DamageInfo> {
    static Sx::Class Resolve() {
        return Sx::Image::AssemblyCSharp().GetClass("Game", "DamageInfo");
    }
};

// Now Array<DamageInfo>, List<DamageInfo>, and ManagedArg<Sx::Object>(info) all work
Sx::List<DamageInfo> hits = { DamageInfo{ 50, 0.25f } };
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::ToIl2CppClass<T>()` | Returns the runtime `Sx::Class` for primitives, raw VM pointers, strings, containers, delegates, Unity handles, and math structs. |
| `Sx::System::TypeMapTraits<T>::Resolve()` | Specialization hook to teach `ToIl2CppClass<T>()` how to resolve your own C++ types. |

### Built-in Mapped Types

| C++ Type | Runtime C# Type |
|---|---|
| `bool`, `char16_t`, `int8_t`..`uint64_t`, `float`, `double`, `intptr_t`, `uintptr_t`, `void` | `System.Boolean`, `Char`, `SByte`..`UInt64`, `Single`, `Double`, `IntPtr`, `UIntPtr`, `Void` |
| `Il2CppString*`, `Il2CppObject*`, `Il2CppArray*`, `Il2CppException*`, other `T*` | `System.String`, `Object`, `Array`, `Exception`, `IntPtr` |
| `Sx::String`, `Sx::Object`, `Sx::Exception`, `Sx::Delegate`, `Sx::MulticastDelegate` | Matching `System.*` classes |
| `Array<T>`, `List<T>`, `Dictionary<K, V>`, `HashSet<T>`, `Queue<T>`, `Stack<T>` | Inflated `T[]` and `System.Collections.Generic.*` classes |
| `UnityObject`, `GameObject`, `Transform`, `Component`, `Camera`, `Vector2`..`Matrix4x4` | Matching `UnityEngine.*` classes |
| `DateTime`, `TimeSpan`, `Guid`, `Decimal`, `ValueTuple<...>`, `NativeArray<T>`, `Task<T>`, `AsyncOperation` | Resolved automatically when `ModernTypes.hpp` is included |

## Good to Know

- Call `ToIl2CppClass<T>()` only after `Sx::Init()` has succeeded on an attached thread; otherwise it returns an invalid `Sx::Class`.
- `cv` qualifiers and references are stripped automatically (`const int32_t&` maps the same as `int32_t`).
- Unknown raw pointers like `void*` or `int32_t*` map to `System.IntPtr`, not the pointed-to type.

## See Also

- [`ManagedArg<T>`](ManagedArg.md)
- [`Sx::Class`](../api/Class.md)
- [`Sx::Object`](../api/Object.md)
- [`ModernTypes`](ModernTypes.md)
- [Back to All Features](../../APIReference.md)
