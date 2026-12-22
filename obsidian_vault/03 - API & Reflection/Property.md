---
title: Property
tags:
  - api
  - reflection
  - property
  - il2cpp
aliases:
  - Sx::Property
  - PropertyInfo
layer: api
header: include/SxIL2CPP/API/Property.hpp
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# `Sx::Property`

## Plain-English Overview

`Sx::Property` wraps IL2CPP's `const PropertyInfo*`, representing a C# property such as `Transform.position`, `Camera.main`, or `Player.Health`. In C#/.NET metadata, a property is a thin named wrapper pairing an optional getter [[Method]] (`get_<Name>`) and an optional setter [[Method]] (`set_<Name>`).

`Property` exposes metadata inspection (`Name`, `Parent`, `Flags`), direct access to its backing methods (`Getter()`, `Setter()`), and ergonomic `Get<T>(instance)` / `Set<T>(instance, value)` helpers backed by `Method::RuntimeInvoke`.

---

## Header, Umbrella & Memory Layout

```cpp
#include "include/SxIL2CPP/API/Property.hpp"  // Direct header (also includes Method.hpp)
#include "./SxIL2CPP_v2/api.h"                // Reflection layer umbrella
#include "./SxIL2CPP_v2/include.h"            // Full library umbrella
```

| Property | Value |
| --- | --- |
| **Namespace** | `Sx` |
| **Wrapped Pointer** | `const PropertyInfo*` |
| **Layout** | `sizeof(Sx::Property) == sizeof(void*)`, trivially copyable, `constexpr`-constructible |
| **Inherits `ManagedHandleTag`?** | **No** — wraps an immortal IL2CPP VM `const PropertyInfo*` |
| **Thread Safety** | Metadata getters are stateless and thread-safe. Calling `Get<T>` / `Set<T>` executes managed code — attach worker threads via [[ThreadGuard]] and dispatch UnityEngine properties onto the main thread via [[UnityDispatcher]]. |

---

## Complete Function & Method Reference

### Construction, Validity & Comparison

| Signature | Description |
| --- | --- |
| `constexpr Property() noexcept = default` | Constructs an invalid/null `Property` handle. |
| `constexpr explicit Property(const PropertyInfo* raw) noexcept` | Wraps a raw `const PropertyInfo*`. |
| `[[nodiscard]] constexpr const PropertyInfo* Raw() const noexcept` | Returns the underlying `const PropertyInfo*`. |
| `[[nodiscard]] constexpr bool Valid() const noexcept` | Returns `true` iff `Raw() != nullptr`. |
| `[[nodiscard]] constexpr explicit operator bool() const noexcept` | Equivalent to `Valid()`. |
| `[[nodiscard]] constexpr bool operator==(const Property&) const noexcept = default` | Pointer equality comparison. |

### Metadata & Accessor Methods

| Signature | Description |
| --- | --- |
| `[[nodiscard]] std::string_view Name() const noexcept` | Property name (`il2cpp_property_get_name`), e.g. `"position"` or `"main"`. Zero-copy view. |
| `[[nodiscard]] Sx::Class Parent() const noexcept` | Declaring [[Class]] (`il2cpp_property_get_parent`). |
| `[[nodiscard]] uint32_t Flags() const noexcept` | ECMA-335 `PropertyAttributes` bitmask (`il2cpp_property_get_flags`). |
| `[[nodiscard]] Method Getter() const noexcept` | Backing getter [[Method]] (`il2cpp_property_get_get_method`), or invalid `Method` if write-only. |
| `[[nodiscard]] Method Setter() const noexcept` | Backing setter [[Method]] (`il2cpp_property_get_set_method`), or invalid `Method` if read-only. |

### Managed Get / Set Helpers

| Signature | Description |
| --- | --- |
| `template <typename T, typename Obj> [[nodiscard]] T Get(const Obj& instance) const` | Fetches `Getter()` and calls `getter.RuntimeInvoke<T>(instance)`. Returns `T{}` if the property has no getter or if the getter throws. Pass `nullptr` as `instance` for static properties! |
| `template <typename T, typename Obj> void Set(const Obj& instance, const T& value) const` | Fetches `Setter()` and calls `setter.RuntimeInvoke<void>(instance, value)`. No-op if read-only. Pass `nullptr` as `instance` for static properties! |

---

## Real-World Game RE & Modding Examples

### 1. Reading a Static Property & Writing an Instance Property

```cpp
#include "./SxIL2CPP_v2/api.h"

void SetMainCameraFov(float fov) {
    Sx::Class camCls = Sx::Image::UnityCore().GetClass("UnityEngine", "Camera");
    if (!camCls) return;

    // Static property: pass nullptr as instance
    Sx::Property mainProp = camCls.Property("main");
    Sx::Object mainCam = mainProp.Get<Sx::Object>(nullptr);
    if (!mainCam) return;

    // Instance property write
    Sx::Property fovProp = camCls.Property("fieldOfView");
    if (fovProp && fovProp.Setter()) {
        fovProp.Set<float>(mainCam, fov);
    }
}
```

### 2. Inspecting Indexer or Obfuscated Properties

```cpp
#include "./SxIL2CPP_v2/api.h"
#include <cstdio>

void DumpProperties(Sx::Class cls) {
    for (const Sx::Property& p : cls.Properties()) {
        Sx::Method g = p.Getter();
        Sx::Method s = p.Setter();
        std::printf("  %.*s  { %s%s }  type=%s\n",
                    static_cast<int>(p.Name().size()), p.Name().data(),
                    g ? "get; " : "",
                    s ? "set; " : "",
                    g ? g.ReturnType().FullName().c_str()
                      : (s && s.ParamCount() > 0 ? s.ParamType(0).FullName().c_str() : "?"));
    }
}
```

---

## Gotchas & Best Practices

> [!warning] IL2CPP Code Stripping Can Erase `PropertyInfo` While Keeping `get_*`/`set_*` Methods
> Many obfuscators (BeeByte, Obfuz) and aggressive IL2CPP stripping settings drop or scramble `PropertyInfo` metadata entries while leaving the underlying `get_*` / `set_*` methods intact in `Class::MethodsSpan()`. If `cls.Property("Health")` returns invalid on an obfuscated game, resolve the getter/setter [[Method]] directly with [[Query v2|MethodQuery]] instead!

> [!warning] Indexer Properties (`this[int index]`) Have Parameters
> `Property::Get<T>(instance)` passes zero arguments, so it only works for non-indexed properties. For C# indexers (typically named `"Item"`), call `prop.Getter().RuntimeInvoke<T>(instance, index)` or `prop.Setter().RuntimeInvoke<void>(instance, index, value)` directly.

> [!tip] Hot-Path Properties: Use [[Mirror|MirrorProperty<T>]]
> `Property::Get` / `Set` calls `il2cpp_runtime_invoke` on every access. For per-frame properties, declare `SX_MIRROR_PROPERTY(Type, CppName, "PropName")` (or `Sx::MirrorProperty<T>`) to cache both `MethodInfo*` and `methodPointer` atomically and call natively with automatic virtual dispatch!

---

## Cross-References (XRefs)

- **Layer MOC**: [[_API & Reflection MOC]]
- **Direct Neighbors**: [[Class]] · [[Method]] · [[Field]] · [[Object]]
- **Zero-Overhead Caching**: [[Mirror]] · [[Bindings & BindingSet]]
- **Core Dependencies**: [[Exports]] · [[Marshal]] · [[ThreadGuard]] · [[UnityDispatcher]]
- **Related Tools**: [[Dumper Pipeline]] · [[ObjectInspector]]
