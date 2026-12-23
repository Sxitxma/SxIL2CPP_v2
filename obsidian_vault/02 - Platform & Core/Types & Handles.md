---
title: Types & Handles
tags:
  - api
  - layer/platform-core
  - core
  - types
  - abi
  - ecma-335
aliases:
  - Types.hpp
  - ManagedHandle
  - TypeEnum
  - FieldAttr
  - MethodAttr
  - TypeAttr
  - ParamAttr
layer: Platform & Core
header: include/SxIL2CPP/Core/Types.hpp
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Types & Handles (`Core/Types.hpp`)

## Plain-English Overview

`Core/Types.hpp` defines the ABI-neutral foundation of the entire IL2CPP reflection and managed-object layer:
1. **Opaque C-ABI Forward Declarations** (`Il2CppDomain`, `Il2CppClass`, `FieldInfo`, `MethodInfo`, `Il2CppObject`, etc.) — keeping SxIL2CPP 100% decoupled from Unity version-specific struct headers.
2. **Core C-ABI Type Aliases** (`Il2CppChar`, `Il2CppArraySize`, `Il2CppGCHandle`, `Il2CppMethodPointer`).
3. **`Sx::ManagedHandleTag` & the `Sx::ManagedHandle` C++20 Concept** — enforcing pointer-sized, trivially copyable, non-owning GC handle semantics across `API/`, `System/`, `Unity/`, and user `Sx::Mirror` types.
4. **`Sx::TypeEnum` (`IL2CPP_TYPE_*`)** and **ECMA-335 metadata bitmasks** (`FieldAttr`, `MethodAttr`, `TypeAttr`, `ParamAttr`).

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Core/Types.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** Global C ABI (`Il2Cpp*` structs & aliases) + `Sx` (`ManagedHandleTag`, `ManagedHandle`, `TypeEnum`, `FieldAttr`, `MethodAttr`, `TypeAttr`, `ParamAttr`)
> - **Toggle:** Always-On
> - **4-Platform Support:** Pure C++20 header (`<concepts>`, `<cstddef>`, `<cstdint>`, `<type_traits>`); identical across Windows (`x64`/`x86`), Linux (`x64`/`arm64`), Android (`arm64-v8a`/`armeabi-v7a`/`x86_64`/`x86`), and iOS (`arm64`/`arm64e`).

---

## Complete Type, Concept, Enum & Bitmask Reference

### 1. Opaque IL2CPP VM Forward Declarations & Aliases (Global Scope)

Opaque forward-declared structs:
- `Il2CppDomain`, `Il2CppAssembly`, `Il2CppImage`, `Il2CppClass`, `Il2CppType`
- `FieldInfo`, `MethodInfo`, `PropertyInfo`, `EventInfo`
- `Il2CppObject`, `Il2CppString`, `Il2CppArray`, `Il2CppThread`, `Il2CppException`
- `Il2CppReflectionType`, `Il2CppReflectionMethod`, `Il2CppCustomAttrInfo`, `Il2CppManagedMemorySnapshot`
- `Il2CppGenericClass`, `Il2CppGenericInst`, `Il2CppGenericContext`

Global type aliases:
```cpp
using Il2CppChar          = char16_t;
using Il2CppArraySize     = uintptr_t;
using Il2CppGCHandle      = uintptr_t;
using Il2CppMethodPointer = void (*)();
```

### 2. `Sx::ManagedHandleTag` & `Sx::ManagedHandle` Concept

```cpp
namespace Sx {

struct ManagedHandleTag {
    constexpr bool operator==(const ManagedHandleTag&) const noexcept = default;
};

template <typename T>
concept ManagedHandle =
    std::is_base_of_v<ManagedHandleTag, std::remove_cvref_t<T>> &&
    std::is_trivially_copyable_v<std::remove_cvref_t<T>> &&
    sizeof(std::remove_cvref_t<T>) == sizeof(void*) &&
    requires(const std::remove_cvref_t<T>& h) { h.Raw(); };

} // namespace Sx
```

Any type deriving from `ManagedHandleTag` (e.g., `Sx::Object`, `Sx::String`, `Sx::Array<T>`, `Sx::List<T>`, `Sx::Dictionary<K, V>`, `Sx::Unity::UnityObject`, `Sx::Mirror<...>`) satisfies `Sx::ManagedHandle` and is automatically recognized by [Marshal](Marshal.md), [Bindings & BindingSet](Bindings%20&%20BindingSet.md), and [DebugChecks](DebugChecks.md).

### 3. `enum class Sx::TypeEnum : uint8_t`

Complete ECMA-335 `ELEMENT_TYPE_*` + IL2CPP extensions:

| Enumerator | Value | Managed Type / Meaning |
|---|---|---|
| `End` | `0x00` | Sentinel / invalid |
| `Void` | `0x01` | `System.Void` |
| `Boolean` | `0x02` | `System.Boolean` (`bool`, 1B) |
| `Char` | `0x03` | `System.Char` (`char16_t`, 2B UTF-16) |
| `I1` / `U1` | `0x04` / `0x05` | `System.SByte` (`int8_t`) / `System.Byte` (`uint8_t`) |
| `I2` / `U2` | `0x06` / `0x07` | `System.Int16` (`int16_t`) / `System.UInt16` (`uint16_t`) |
| `I4` / `U4` | `0x08` / `0x09` | `System.Int32` (`int32_t`) / `System.UInt32` (`uint32_t`) |
| `I8` / `U8` | `0x0A` / `0x0B` | `System.Int64` (`int64_t`) / `System.UInt64` (`uint64_t`) |
| `R4` / `R8` | `0x0C` / `0x0D` | `System.Single` (`float`) / `System.Double` (`double`) |
| `String` | `0x0E` | `System.String` (`Il2CppString*`) |
| `Ptr` / `ByRef` | `0x0F` / `0x10` | Unmanaged pointer (`T*`) / managed reference (`ref`/`out`/`in`) |
| `ValueType` / `Class` | `0x11` / `0x12` | Value struct / reference class |
| `Var` / `MVar` | `0x13` / `0x1E` | Class generic type param (`T`) / method generic type param (`M`) |
| `Array` / `SzArray` | `0x14` / `0x1D` | Multi-dimensional array (`T[,]`) / single-dim zero-based array (`T[]`) |
| `GenericInst` | `0x15` | Closed/instantiated generic type (`List<int>`, `Dictionary<K,V>`) |
| `TypedByRef` | `0x16` | `System.TypedReference` |
| `I` / `U` | `0x18` / `0x19` | `System.IntPtr` / `System.UIntPtr` (pointer-width integer) |
| `FnPtr` | `0x1B` | Managed function pointer (`delegate*`) |
| `Object` | `0x1C` | `System.Object` |
| `CModReqd` / `CModOpt` | `0x1F` / `0x20` | Required / optional custom modifier |
| `Internal` | `0x21` | Runtime internal type |
| `Modifier` / `Sentinel` / `Pinned` | `0x40` / `0x41` / `0x45` | Modifier / vararg sentinel / pinned local |
| `Enum` | `0x55` | IL2CPP enum marker |
| `Il2CppTypeIndex` | `0xFF` | IL2CPP internal type index |

### 4. ECMA-335 Metadata Attribute Namespaces (`uint32_t` constants)

- **`Sx::FieldAttr`**:
  - Access: `AccessMask` (`0x0007`), `PrivateScope` (`0x0000`), `Private` (`0x0001`), `FamAndAssem` (`0x0002`), `Assembly` (`0x0003`), `Family` (`0x0004`), `FamOrAssem` (`0x0005`), `Public` (`0x0006`)
  - Flags: `Static` (`0x0010`), `InitOnly` (`0x0020`), `Literal` (`0x0040`), `NotSerialized` (`0x0080`), `HasFieldRVA` (`0x0100`), `SpecialName` (`0x0200`), `RTSpecialName` (`0x0400`), `HasFieldMarshal` (`0x1000`), `PinvokeImpl` (`0x2000`), `HasDefault` (`0x8000`)
- **`Sx::MethodAttr`**:
  - Access: `AccessMask` (`0x0007`), `PrivateScope` (`0x0000`), `Private` (`0x0001`), `FamAndAssem` (`0x0002`), `Assem` (`0x0003`), `Family` (`0x0004`), `FamOrAssem` (`0x0005`), `Public` (`0x0006`)
  - Flags: `UnmanagedExport` (`0x0008`), `Static` (`0x0010`), `Final` (`0x0020`), `Virtual` (`0x0040`), `HideBySig` (`0x0080`), `VtableLayoutMask` (`0x0100`), `ReuseSlot` (`0x0000`), `NewSlot` (`0x0100`), `Strict` (`0x0200`), `Abstract` (`0x0400`), `SpecialName` (`0x0800`), `RTSpecialName` (`0x1000`), `PinvokeImpl` (`0x2000`), `HasSecurity` (`0x4000`), `RequireSecObject` (`0x8000`)
- **`Sx::TypeAttr`**:
  - Visibility: `VisibilityMask` (`0x00000007`), `NotPublic` (`0x00`), `Public` (`0x01`), `NestedPublic` (`0x02`), `NestedPrivate` (`0x03`), `NestedFamily` (`0x04`), `NestedAssembly` (`0x05`), `NestedFamAndAssem` (`0x06`), `NestedFamOrAssem` (`0x07`)
  - Layout: `LayoutMask` (`0x00000018`), `AutoLayout` (`0x00`), `SequentialLayout` (`0x08`), `ExplicitLayout` (`0x10`)
  - Semantics & modifiers: `ClassSemanticsMask` (`0x00000020`), `Class` (`0x00`), `Interface` (`0x20`), `Abstract` (`0x0080`), `Sealed` (`0x0100`), `SpecialName` (`0x0400`), `RTSpecialName` (`0x0800`), `Import` (`0x1000`), `Serializable` (`0x2000`), `HasSecurity` (`0x00040000`), `BeforeFieldInit` (`0x00100000`)
- **`Sx::ParamAttr`**:
  - `In` (`0x0001`), `Out` (`0x0002`), `Lcid` (`0x0004`), `Retval` (`0x0008`), `Optional` (`0x0010`), `HasDefault` (`0x1000`), `HasFieldMarshal` (`0x2000`)

---

## Real-World Game RE/Modding Examples

### Example 1: Writing a Generic Helper Constrained by `Sx::ManagedHandle`

```cpp
#include "./SxIL2CPP_v2/api.h"

template <Sx::ManagedHandle H>
void LogManagedHandleInfo(const char* label, H handle) {
    if (!handle.Raw()) {
        SX_LOG_INFO("Inspect", "%s = <null>", label);
        return;
    }
    Sx::Object obj(reinterpret_cast<Il2CppObject*>(handle.Raw()));
    Sx::Class  cls = obj.GetClass();
    SX_LOG_INFO("Inspect", "%s @ %p (Class=%s, Flags=0x%x)",
                label, handle.Raw(), cls.FullName().c_str(), cls.Flags());
}
```

### Example 2: Filtering Non-Static, Non-Literal Fields with `Sx::FieldAttr`

```cpp
#include "./SxIL2CPP_v2/api.h"

void ListInstanceDataFields(Sx::Class cls) {
    for (Sx::Field f : cls.Fields()) {
        const uint32_t flags = f.Flags();
        if ((flags & (Sx::FieldAttr::Static | Sx::FieldAttr::Literal)) != 0) {
            continue;
        }
        const bool isPublic = (flags & Sx::FieldAttr::AccessMask) == Sx::FieldAttr::Public;
        SX_LOG_INFO("Field", "%s %s @ +0x%zx (TypeEnum=0x%02x)",
                    isPublic ? "public" : "non-public",
                    f.Name().data(), f.Offset(),
                    static_cast<unsigned>(f.GetType().Kind()));
    }
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Add Data Members or Virtual Functions to a `ManagedHandle` Subclass**
> Adding even one `int` field or `virtual` method breaks `sizeof(T) == sizeof(void*)` and `std::is_trivially_copyable_v<T>`, causing `Sx::ManagedHandle<T>` constraints to fail at compile time. Always derive custom wrappers from [`Sx::Mirror<Derived, Base>`](../03%20-%20API%20&%20Reflection/Mirror.md) and keep all metadata bindings in `static` storage!

---

## Cross-References (XRefs)

- **Built On:** [Platform & ABI](Platform%20&%20ABI.md)
- **Used Across Core:** [Exports](Exports.md) · [GcHandle & WriteBarrier](GcHandle%20&%20WriteBarrier.md) · [Marshal](Marshal.md) · [Bindings & BindingSet](Bindings%20&%20BindingSet.md) · [DebugChecks](DebugChecks.md) · [RuntimeLayout](RuntimeLayout.md)
- **Higher-Level Wrappers:** [Object](../03%20-%20API%20&%20Reflection/Object.md) · [Type](../03%20-%20API%20&%20Reflection/Type.md) · [Field](../03%20-%20API%20&%20Reflection/Field.md) · [Method](../03%20-%20API%20&%20Reflection/Method.md) · [Class](../03%20-%20API%20&%20Reflection/Class.md) · [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md)
- **Concepts:** [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md)
