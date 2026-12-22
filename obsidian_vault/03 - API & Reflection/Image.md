---
title: Image
tags:
  - api
  - reflection
  - image
  - il2cpp
aliases:
  - Sx::Image
  - Il2CppImage
layer: api
header: include/SxIL2CPP/API/Image.hpp
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# `Sx::Image`

## Plain-English Overview

`Sx::Image` wraps IL2CPP's `const Il2CppImage*`, representing a loaded managed module such as `Assembly-CSharp.dll`, `mscorlib.dll`, or `UnityEngine.CoreModule.dll`. It is the primary gateway into IL2CPP type discovery: from an `Image`, you look up classes by namespace and name (`GetClass`), resolve full dotted or nested class paths (`Class("Namespace.Outer.Inner")`, `"Outer/Inner"`, `"Outer+Inner"`), iterate every class in the module (`ForEachClass`), or run obfuscation-resilient structural queries (`FindClass`, `FindClasses`).

Under the hood (`src/API/Image.cpp`), `Image::Find` and `Image::Class` maintain thread-safe `std::shared_mutex` caches (`g_imageByNameCache` and `g_classByNameCache`) that resolve IL2CPP exports **outside** any unique lock (preventing IL2CPP loader deadlocks) and automatically clear on `Sx::Shutdown()` via [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md).

---

## Header, Umbrella & Memory Layout

```cpp
#include "include/SxIL2CPP/API/Image.hpp"  // Direct header (also includes Class.hpp)
#include "./SxIL2CPP_v2/api.h"             // Reflection layer umbrella
#include "./SxIL2CPP_v2/include.h"         // Full library umbrella
```

| Property | Value |
| --- | --- |
| **Namespace** | `Sx` |
| **Wrapped Pointer** | `const Il2CppImage*` |
| **Layout** | `sizeof(Sx::Image) == sizeof(void*)`, trivially copyable, `constexpr`-constructible |
| **Inherits `ManagedHandleTag`?** | **No** — wraps an immortal VM metadata pointer |
| **Caching & Teardown** | `Image::Find` and `Image::Class` cache hits under `std::shared_mutex`; cleared automatically via [RegisterShutdownHook](../02%20-%20Platform%20&%20Core/CacheRegistry.md) on `Sx::Shutdown()`. |

---

## Complete Function & Method Reference

### Construction, Validity & Comparison

| Signature | Description |
| --- | --- |
| `constexpr Image() noexcept = default` | Constructs an invalid/null `Image` handle. |
| `constexpr explicit Image(const Il2CppImage* raw) noexcept` | Wraps a raw `const Il2CppImage*`. |
| `[[nodiscard]] constexpr const Il2CppImage* Raw() const noexcept` | Returns the underlying `const Il2CppImage*`. |
| `[[nodiscard]] constexpr bool Valid() const noexcept` | Returns `true` iff `Raw() != nullptr`. |
| `[[nodiscard]] constexpr explicit operator bool() const noexcept` | Same as `Valid()`. |
| `[[nodiscard]] constexpr bool operator==(const Image&) const noexcept = default` | Pointer equality comparison. |

### Static Image Lookups

| Signature | Description |
| --- | --- |
| `[[nodiscard]] static Image Find(std::string_view name)` | Thread-safe cached lookup across all loaded images. Accepts names with or without `.dll` (strips trailing `.dll` case-insensitively). Tries exact match first, then case-insensitive fallback. Negative lookups are **not** cached (safe if a module loads later). |
| `[[nodiscard]] static std::vector<Image> All()` | Enumerates every valid `Image` across `Domain::Current().Assemblies()`. |
| `[[nodiscard]] static Image Corlib()` | Returns the core BCL image via `il2cpp_get_corlib()`, falling back to `Find("mscorlib.dll")`. |
| `[[nodiscard]] static Image AssemblyCSharp()` | Shorthand for `Find("Assembly-CSharp.dll")`. |
| `[[nodiscard]] static Image UnityCore()` | Shorthand for `Find("UnityEngine.CoreModule.dll")`. |

### Metadata Access

| Signature | Description |
| --- | --- |
| `[[nodiscard]] std::string_view Name() const noexcept` | Returns `il2cpp_image_get_name(raw_)` as a zero-copy view (typically `"Assembly-CSharp.dll"`). |
| `[[nodiscard]] std::string_view FileName() const noexcept` | Returns `il2cpp_image_get_filename(raw_)`; falls back to `Name()` on older Unity versions where `il2cpp_image_get_filename` is absent. |
| `[[nodiscard]] Assembly GetAssembly() const noexcept` | Calls `il2cpp_image_get_assembly(raw_)` and returns the owning [Assembly](Assembly.md). |

### Class Enumeration & Lookup

| Signature | Description |
| --- | --- |
| `[[nodiscard]] size_t ClassCount() const noexcept` | Returns the total number of classes in the image (`il2cpp_image_get_class_count`). |
| `[[nodiscard]] Sx::Class ClassAt(size_t index) const noexcept` | Bounds-checked indexed access (`index < ClassCount()`) via `il2cpp_image_get_class`. Returns invalid [Class](Class.md) if out of range. |
| `[[nodiscard]] Sx::Class GetClass(std::string_view ns, std::string_view name) const` | Direct uncached call to `il2cpp_class_from_name(raw_, ns, name)`. Pass `""` for the global namespace. |
| `[[nodiscard]] Sx::Class Class(std::string_view fullName) const` | Thread-safe cached resolver supporting global names (`"PlayerController"`), namespaced names (`"Game.Combat.Weapon"`), and arbitrarily deep nested classes separated by `/`, `+`, or `.` (`"Game.Outer/Inner+Deep"`, `"Game.Outer.Inner"`). |
| `template <typename Fn> void ForEachClass(Fn&& cb) const` | Iterates `0 .. ClassCount() - 1`, skipping invalid entries. If `cb(Sx::Class)` returns a `bool`-convertible value and returns `false`, iteration stops early; `void`-returning callbacks visit every class. |

> [!NOTE]
> **How `Image::Class(fullName)` Resolves Nested Paths**
> 1. **Explicit `/` or `+` separators**: splits at the first `/` or `+`, resolves the outer type recursively, then descends `Class::NestedClass(...)` segment by segment.
> 2. **Standard `Namespace.Name`**: splits at the last `.` and calls `il2cpp_class_from_name(img, ns, name)`.
> 3. **Dotted nested fallback (`Namespace.Outer.Inner` or `Outer.Inner`)**: if step 2 misses, walks `.` splits right-to-left until finding an existing outer class, then descends `NestedClass(...)` along the remaining segments.
>
> All IL2CPP export calls run **outside** `g_imageCacheMutex`'s unique lock to prevent deadlocks if IL2CPP initializes type metadata internally.

### Structural Queries ([Query v2](Query%20v2.md))

| Signature | Description |
| --- | --- |
| `[[nodiscard]] Sx::Class FindClass(const ClassQuery& query) const` | Scans all classes in this image and returns the first class matching `query.Matches(cls)`. If `query.RequiresUnique()` is `true` and a second match is encountered, returns an invalid [Class](Class.md). |
| `[[nodiscard]] std::vector<Sx::Class> FindClasses(const ClassQuery& query) const` | Returns every class in this image satisfying `query.Matches(cls)`. |

---

## Real-World Game RE & Modding Examples

### 1. Resolving Normal, Nested, and Unity Engine Classes

```cpp
#include "./SxIL2CPP_v2/api.h"

void ResolveKeyClasses() {
    Sx::Image game = Sx::Image::AssemblyCSharp();
    Sx::Image unity = Sx::Image::UnityCore();

    // All three nested-class notations resolve identically and hit cache on subsequent calls:
    Sx::Class stateA = game.Class("Game.Player.Inventory/Slot");
    Sx::Class stateB = game.Class("Game.Player.Inventory+Slot");
    Sx::Class stateC = game.Class("Game.Player.Inventory.Slot");

    // Direct namespace + name lookup (no dot parsing needed):
    Sx::Class camera = unity.GetClass("UnityEngine", "Camera");
}
```

### 2. Early-Exit Class Scan with `ForEachClass` (Finding an Obfuscated Singleton)

```cpp
#include "./SxIL2CPP_v2/api.h"

Sx::Class FindFirstObfuscatedManager() {
    Sx::Image game = Sx::Image::AssemblyCSharp();
    Sx::Class found{};

    game.ForEachClass([&](Sx::Class cls) -> bool {
        if (!Sx::IsLikelyObfuscated(cls.Name())) return true; // continue
        // Look for a static self-typed Instance field
        for (FieldInfo* rawF : cls.FieldsSpan()) {
            Sx::Field f(rawF);
            if (f.IsStatic() && f.GetType().GetClass() == cls) {
                found = cls;
                return false; // early stop!
            }
        }
        return true;
    });
    return found;
}
```

### 3. Single-Image vs Indexed Query

```cpp
#include "./SxIL2CPP_v2/api.h"

Sx::Class FindWeaponConfig() {
    Sx::Image game = Sx::Image::AssemblyCSharp();
    Sx::ClassQuery q;
    q.Inherits("ScriptableObject")
     .HasFieldSubsequence({"System.Single", "System.Single", "System.Int32"}, /*maxGap=*/2)
     .Unique();

    // Equivalent to game.FindClass(q), except q.Find(game) also uses MetadataIndex
    // narrowing whenever a Class-handle anchor (Inherits(Class), etc.) is provided:
    return q.Find(game);
}
```

---

## Gotchas & Best Practices

> [!TIP]
> **Prefer `q.Find(img)` Over `img.FindClass(q)` When Using Handle Anchors**
> `Image::FindClass(q)` performs a linear scan over `0 .. ClassCount() - 1` in `this` image. By contrast, `ClassQuery::Find(img)` checks for sharp `Class` handle anchors (`Inherits(Class)`, `Implements(Class)`, `ReferencesClass(Class)`, `DeclaringClass(Class)`) and narrows candidates in $O(\text{degree})$ via [MetadataIndex](MetadataIndex.md) before filtering to `img`.

> [!WARNING]
> **Nested Classes and `ClassCount()` / `ClassAt()`**
> On some Unity/IL2CPP builds, nested classes are omitted from `il2cpp_image_get_class` enumeration and are only reachable through `outer.NestedClasses()` (or via [MetadataIndex](MetadataIndex.md), which explicitly performs a second pass over `NestedClasses()`). Use `Image::Class("Outer.Inner")` or `MetadataIndex::NestedClassesOf(outer)` when hunting nested types.

> [!NOTE]
> **Generic Type Definition Names Require Backtick Arity**
> In IL2CPP metadata, open generic definitions carry their ECMA-335 arity suffix: use ``Image::Corlib().Class("System.Collections.Generic.List`1")`` or better yet [Class::WellKnown::List()](Class.md).

---

## Cross-References (XRefs)

- **Layer MOC**: [_API & Reflection MOC](_API%20&%20Reflection%20MOC.md)
- **Direct Hierarchy**: [Domain](Domain.md) · [Assembly](Assembly.md) · [Class](Class.md)
- **Query & Indexing**: [Query v2](Query%20v2.md) · [MetadataIndex](MetadataIndex.md) · [NameClassifier](NameClassifier.md)
- **Declarative Binding**: [Mirror](Mirror.md) · [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md)
- **Core Dependencies**: [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) · [Exports](../02%20-%20Platform%20&%20Core/Exports.md) · [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md)
- **Related Tools**: [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) · [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md) · [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md)
