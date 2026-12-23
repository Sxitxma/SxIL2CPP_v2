# Core IL2CPP Types & Flags (`Types`)

`Types.hpp` forward-declares every opaque IL2CPP C handle (`Il2CppClass`, `Il2CppObject`, `MethodInfo`, etc.) and defines `Sx::ManagedHandle`, `Sx::TypeEnum`, and ECMA-335 metadata attribute flags. Use it when inspecting raw metadata flags, switching on IL2CPP type kinds, or writing templates that accept any `SxIL2CPP` managed handle.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Core/Types.hpp`

## Quick Examples

### 1. Check ECMA-335 field and method attribute flags

```cpp
#include "./SxIL2CPP_v2/core.h"

bool IsPublicStaticField(uint32_t flags) {
    bool isPublic = (flags & Sx::FieldAttr::AccessMask) == Sx::FieldAttr::Public;
    bool isStatic = (flags & Sx::FieldAttr::Static) != 0;
    return isPublic && isStatic;
}

bool IsVirtualMethod(uint32_t flags) {
    return (flags & Sx::MethodAttr::Virtual) != 0 &&
           (flags & Sx::MethodAttr::Abstract) == 0;
}
```

### 2. Inspect a managed `Sx::TypeEnum` kind

```cpp
#include "./SxIL2CPP_v2/api.h"

bool IsNumericType(Sx::Type type) {
    switch (type.Kind()) {
        case Sx::TypeEnum::I4:
        case Sx::TypeEnum::I8:
        case Sx::TypeEnum::R4:
        case Sx::TypeEnum::R8:
            return true;
        default:
            return false;
    }
}
```

### 3. Constrain a C++20 template with `Sx::ManagedHandle`

```cpp
#include "./SxIL2CPP_v2/core.h"

template <Sx::ManagedHandle H>
uintptr_t HandleAddress(H handle) noexcept {
    return reinterpret_cast<uintptr_t>(handle.Raw());
}
```

## Key APIs

| API | What it does |
|---|---|
| `Il2CppDomain`, `Il2CppClass`, `Il2CppObject`, `MethodInfo`, `FieldInfo`, ... | Forward-declared opaque IL2CPP C ABI handles in the global namespace. |
| `Il2CppChar` / `Il2CppArraySize` / `Il2CppGCHandle` / `Il2CppMethodPointer` | Standard IL2CPP typedefs (`char16_t`, `uintptr_t`, `uintptr_t`, `void (*)()`). |
| `Sx::ManagedHandleTag` | Empty base tag inherited by all pointer-sized non-owning managed handles (`Sx::Object`, `Sx::String`, `Array<T>`, etc.). |
| `Sx::ManagedHandle<T>` | C++20 concept matching trivially copyable, `sizeof(void*)` handles derived from `ManagedHandleTag` with `.Raw()`. |
| `Sx::TypeEnum` | `uint8_t` enum of IL2CPP/ECMA-335 type codes (`Void`, `Boolean`, `I4`, `R4`, `String`, `ValueType`, `Class`, `SzArray`, `GenericInst`, `Enum`, etc.). |
| `Sx::FieldAttr::*` | ECMA-335 field flags (`AccessMask`, `Public`, `Private`, `Static`, `InitOnly`, `Literal`, `HasDefault`, ...). |
| `Sx::MethodAttr::*` | ECMA-335 method flags (`AccessMask`, `Public`, `Static`, `Final`, `Virtual`, `Abstract`, `NewSlot`, `SpecialName`, ...). |
| `Sx::TypeAttr::*` | ECMA-335 type flags (`VisibilityMask`, `Public`, `Interface`, `Abstract`, `Sealed`, `SequentialLayout`, `ExplicitLayout`, ...). |
| `Sx::ParamAttr::*` | ECMA-335 parameter flags (`In`, `Out`, `Retval`, `Optional`, `HasDefault`, `HasFieldMarshal`). |

## Good to Know

- Always mask visibility bits first (`flags & Sx::FieldAttr::AccessMask`) before comparing against `Public` or `Private`.
- Any custom wrapper inheriting `Sx::ManagedHandleTag` must stay exactly `sizeof(void*)` and trivially copyable so `Sx::ManagedHandle` and marshaling work with zero overhead.
- `Il2Cpp*` structs are forward-declared without definitions, so `Types.hpp` never conflicts with Unity's own internal headers.

## See Also

- [Marshal](../core/Marshal.md)
- [Type](../api/Type.md)
- [Exports](../core/Exports.md)
- [Back to All Features](../../APIReference.md)
