---
title: Assembly
tags:
  - api
  - reflection
  - assembly
  - il2cpp
aliases:
  - Sx::Assembly
  - Il2CppAssembly
layer: api
header: include/SxIL2CPP/API/Assembly.hpp
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# `Sx::Assembly`

## Plain-English Overview

`Sx::Assembly` is a minimal, zero-overhead value handle wrapping IL2CPP's `const Il2CppAssembly*`. In the .NET/IL2CPP metadata model, an **Assembly** is the logical deployment unit loaded into a [Domain](Domain.md) (such as `Assembly-CSharp`, `mscorlib`, or `UnityEngine.CoreModule`), while its associated [Image](Image.md) holds the actual type definitions table (`Il2CppClass*` array).

`Assembly` serves as the lightweight bridge between `Domain::Assemblies()` / `Domain::OpenAssembly(...)` and `Image`: call `GetImage()` to enter the class table or `Name()` to inspect the assembly's name.

---

## Header, Umbrella & Memory Layout

```cpp
#include "include/SxIL2CPP/API/Assembly.hpp"  // Direct header
#include "./SxIL2CPP_v2/api.h"                // Reflection layer umbrella
#include "./SxIL2CPP_v2/include.h"            // Full library umbrella
```

| Property | Value |
| --- | --- |
| **Namespace** | `Sx` |
| **Wrapped Pointer** | `const Il2CppAssembly*` |
| **Layout** | `sizeof(Sx::Assembly) == sizeof(void*)`, trivially copyable, `constexpr`-constructible |
| **Inherits `ManagedHandleTag`?** | **No** — wraps an immortal VM metadata pointer, not a GC heap object |
| **Thread Safety** | Completely stateless and thread-safe once [Sx::Init()](../02%20-%20Platform%20&%20Core/Initializer.md) has populated [Exports](../02%20-%20Platform%20&%20Core/Exports.md) |

---

## Complete Function & Method Reference

### Construction, Validity & Comparison

| Signature | Description |
| --- | --- |
| `constexpr Assembly() noexcept = default` | Constructs a null/invalid `Assembly` handle (`Valid() == false`). |
| `constexpr explicit Assembly(const Il2CppAssembly* raw) noexcept` | Wraps a raw `const Il2CppAssembly*` pointer. |
| `[[nodiscard]] constexpr const Il2CppAssembly* Raw() const noexcept` | Returns the underlying `const Il2CppAssembly*` (or `nullptr`). |
| `[[nodiscard]] constexpr bool Valid() const noexcept` | Returns `true` iff `Raw() != nullptr`. |
| `[[nodiscard]] constexpr explicit operator bool() const noexcept` | Equivalent to `Valid()`. |
| `[[nodiscard]] constexpr bool operator==(const Assembly&) const noexcept = default` | Pointer equality comparison (`==` / `!=`). |

### Metadata & Image Access

| Signature | Description |
| --- | --- |
| `[[nodiscard]] Image GetImage() const noexcept` | Calls `il2cpp_assembly_get_image(raw_)` via [Exports](../02%20-%20Platform%20&%20Core/Exports.md) and returns the owning [Image](Image.md) handle (or an invalid `Image` if `raw_` is null or the export is missing). |
| `[[nodiscard]] std::string_view Name() const noexcept` | Delegates to `GetImage().Name()`. Returns a non-owning view into IL2CPP's immortal metadata string table (e.g., `"Assembly-CSharp.dll"`), or an empty `std::string_view` if invalid. |

---

## Real-World Game RE & Modding Examples

### 1. Walking All Assemblies to Find Third-Party Plugin Modules

```cpp
#include "./SxIL2CPP_v2/api.h"
#include <cstdio>

Sx::Image FindPhotonImage() {
    for (const Sx::Assembly& a : Sx::Domain::Current().Assemblies()) {
        const std::string_view name = a.Name();
        if (name.find("Photon") != std::string_view::npos) {
            std::printf("Found networking assembly: %.*s\n",
                        static_cast<int>(name.size()), name.data());
            return a.GetImage();
        }
    }
    return {};
}
```

### 2. Round-Tripping Between `Image` and `Assembly`

```cpp
#include "./SxIL2CPP_v2/api.h"

void InspectOwningAssembly(Sx::Class cls) {
    Sx::Image img = cls.GetImage();
    Sx::Assembly owningAsm = img.GetAssembly();
    if (owningAsm && owningAsm.GetImage() == img) {
        // Guaranteed round-trip consistency across all Unity versions
    }
}
```

---

## Gotchas & Best Practices

> [!NOTE]
> **`Assembly::Name()` Includes `.dll` on Most Unity Versions**
> Because `Assembly::Name()` returns `GetImage().Name()` (backed by `il2cpp_image_get_name`), the returned string usually includes the `.dll` suffix (for example `"Assembly-CSharp.dll"`). When matching by name, prefer `Image::Find("Assembly-CSharp")` which normalizes `.dll` suffixes and performs case-insensitive fallback automatically.

> [!TIP]
> **Zero-Allocation `std::string_view` Lifetime**
> The `std::string_view` returned by `Name()` points directly into IL2CPP's static metadata string memory — no heap copy is performed, and the view stays valid for the lifetime of the IL2CPP runtime session.

---

## Cross-References (XRefs)

- **Layer MOC**: [_API & Reflection MOC](_API%20&%20Reflection%20MOC.md)
- **Direct Hierarchy**: [Domain](Domain.md) · [Image](Image.md) · [Class](Class.md)
- **Core Dependencies**: [Exports](../02%20-%20Platform%20&%20Core/Exports.md) · [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md) · [Initializer](../02%20-%20Platform%20&%20Core/Initializer.md)
- **Related Tools**: [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) · [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md)
