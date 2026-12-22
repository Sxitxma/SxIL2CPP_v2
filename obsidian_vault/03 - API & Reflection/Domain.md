---
title: Domain
tags:
  - api
  - reflection
  - domain
  - il2cpp
aliases:
  - Sx::Domain
  - Il2CppDomain
layer: api
header: include/SxIL2CPP/API/Domain.hpp
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# `Sx::Domain`

## Plain-English Overview

`Sx::Domain` is the root entry point of the IL2CPP managed metadata hierarchy, wrapping the VM's `Il2CppDomain*` (equivalent to `System.AppDomain` in C#). In IL2CPP games there is normally a single active root domain retrieved via `Domain::Current()`. From a `Domain`, you can enumerate every loaded [Assembly](Assembly.md), open a specific assembly or [Image](Image.md) by name, or execute cross-image structural and fuzzy [ClassQuery](Query%20v2.md) searches accelerated by [MetadataIndex](MetadataIndex.md).

For routine lookups into well-known modules (`Assembly-CSharp.dll`, `mscorlib.dll`, `UnityEngine.CoreModule.dll`), [Image](Image.md) provides cached static shortcuts (`Image::AssemblyCSharp()`, `Image::Find(...)`). Reach for `Domain` when enumerating all loaded assemblies, opening an assembly explicitly, or running whole-process [Query v2](Query%20v2.md) searches.

---

## Header, Umbrella & Memory Layout

```cpp
#include "include/SxIL2CPP/API/Domain.hpp"  // Direct header
#include "./SxIL2CPP_v2/api.h"              // Reflection layer umbrella
#include "./SxIL2CPP_v2/include.h"          // Full library umbrella
```

| Property | Value |
| --- | --- |
| **Namespace** | `Sx` |
| **Wrapped Pointer** | `Il2CppDomain*` |
| **Layout** | `sizeof(Sx::Domain) == sizeof(void*)`, trivially copyable, `constexpr`-constructible |
| **Inherits `ManagedHandleTag`?** | **No** — wraps an immortal VM runtime pointer, not a GC-collected `Il2CppObject*` |
| **Thread Safety** | `Domain::Current()` reads the cached root domain set during [Sx::Init()](../02%20-%20Platform%20&%20Core/Initializer.md) (falling back to `il2cpp_domain_get`). All methods are read-only and thread-safe once initialized. |

> [!NOTE]
> **Metadata Handle vs Managed Handle**
> Unlike [Object](Object.md) or [Exception](Exception.md), `Sx::Domain` does **not** inherit `ManagedHandleTag` and is never moved or freed by the Boehm/SGen garbage collector. It stays valid until `Sx::Shutdown()` or process exit. See [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md).

---

## Complete Function & Method Reference

### Type Aliases Declared in `Domain.hpp`

```cpp
template <typename T>
struct ScoredMatch;

using ScoredClassMatch = ScoredMatch<Class>;
```

### Construction, Validity & Comparison

| Signature | Description |
| --- | --- |
| `constexpr Domain() noexcept = default` | Constructs an empty/null handle (`Valid() == false`). |
| `constexpr explicit Domain(Il2CppDomain* raw) noexcept` | Wraps a raw `Il2CppDomain*` pointer without taking ownership. |
| `[[nodiscard]] constexpr Il2CppDomain* Raw() const noexcept` | Returns the underlying `Il2CppDomain*` (or `nullptr`). |
| `[[nodiscard]] constexpr bool Valid() const noexcept` | Returns `true` iff `Raw() != nullptr`. |
| `[[nodiscard]] constexpr explicit operator bool() const noexcept` | Same as `Valid()`. Enables `if (auto dom = Sx::Domain::Current())`. |
| `[[nodiscard]] constexpr bool operator==(const Domain&) const noexcept = default` | Pointer equality comparison (C++20 defaulted `==` / `!=`). |

### Root Domain Acquisition

| Signature | Description |
| --- | --- |
| `[[nodiscard]] static Domain Current() noexcept` | Returns the active root IL2CPP domain. First checks the cached `Sx::RawDomain()` populated by [Sx::Init()](../02%20-%20Platform%20&%20Core/Initializer.md); if unset, calls `il2cpp_domain_get()` via [Exports](../02%20-%20Platform%20&%20Core/Exports.md). Returns an invalid `Domain` if the runtime is not initialized. |

### Assembly & Image Enumeration

| Signature | Description |
| --- | --- |
| `[[nodiscard]] std::vector<Assembly> Assemblies() const` | Calls `il2cpp_domain_get_assemblies(raw_, &count)` and returns a vector of all non-null loaded [Assembly](Assembly.md) handles in this domain. Returns empty vector if invalid. |
| `[[nodiscard]] Assembly OpenAssembly(std::string_view name) const` | Opens or finds a loaded assembly by name. First invokes `il2cpp_domain_assembly_open(raw_, name)` (allocating a null-terminated copy); if that returns `nullptr` (e.g., name lacks or includes `.dll` differently), falls back to `FindImage(name)` and returns `img.GetAssembly()`. |
| `[[nodiscard]] Image FindImage(std::string_view name) const` | Returns an empty `Image` if `Domain` is invalid or `name` is empty; otherwise delegates to `Image::Find(name)` (which is cached, strips `.dll`, and supports case-insensitive fallback). |

### Cross-Image Structural & Fuzzy Queries ([Query v2](Query%20v2.md))

All three query methods take a fast path whenever `raw_ == Domain::Current().Raw()`: they delegate directly to `ClassQuery::Find(Image{})` / `FindAll(Image{})` / `FindBest(Image{}, ...)`, which leverages [MetadataIndex](MetadataIndex.md)'s flat CSR graph for $O(\text{degree})$ candidate narrowing instead of scanning all loaded assemblies linearly. If called on a non-root custom `Domain`, they gracefully fall back to iterating `Assemblies() -> GetImage() -> ClassAt(i)`.

| Signature | Description |
| --- | --- |
| `[[nodiscard]] Class FindClass(const ClassQuery& q) const` | Finds the first class matching `q` across all images in the domain. If `q.Unique()` was specified and more than one class matches, returns an invalid [Class](Class.md) (ambiguous-match protection). |
| `[[nodiscard]] std::vector<Class> FindClasses(const ClassQuery& q) const` | Returns every [Class](Class.md) across the domain satisfying `q.Matches(cls)`. |
| `[[nodiscard]] ScoredClassMatch FindBestClass(const ClassQuery& q, float minScore = 0.5f, float minMargin = 0.1f) const` | Evaluates hard predicates + weighted soft predicates (`PreferFieldType`, `PreferMethod`, `PreferInherits`, `PreferFieldCountNear`), stable-sorts candidates by score descending, computes `runnerUpScore`, and returns the winner **only** if `best.score >= minScore && best.Margin() >= minMargin`; otherwise returns an empty `ScoredClassMatch`. |

---

## Real-World Game RE & Modding Examples

### 1. Listing All Loaded Assemblies & Class Counts (Boot Diagnostics)

```cpp
#include "./SxIL2CPP_v2/api.h"
#include <cstdio>

void DumpLoadedModules() {
    Sx::Domain dom = Sx::Domain::Current();
    if (!dom.Valid()) return;

    for (const Sx::Assembly& asmHandle : dom.Assemblies()) {
        Sx::Image img = asmHandle.GetImage();
        if (!img.Valid()) continue;
        std::printf("[Module] %-40.*s  classes=%zu\n",
                    static_cast<int>(img.Name().size()), img.Name().data(),
                    img.ClassCount());
    }
}
```

### 2. Finding an Obfuscated Game Manager Across Split Assemblies (BeeByte / Obfuz)

Many modern Unity games split gameplay logic across `Assembly-CSharp.dll`, `GameLogic.dll`, or Addressables/Hotfix assemblies whose names change across builds. `Domain::FindBestClass` searches every loaded image in one accelerated pass:

```cpp
#include "./SxIL2CPP_v2/api.h"

Sx::Class LocateGameManager() {
    Sx::Domain dom = Sx::Domain::Current();
    if (!dom) return {};

    Sx::ClassQuery q;
    q.Inherits("MonoBehaviour")
     .HasFieldType("UnityEngine.Camera")
     .FieldCountRange(6, 40)
     .PreferFieldType("OBF_CLASS", 1.5f)
     .PreferMethod(Sx::MethodQuery{}.Returns("System.Void").ParamCount(0), 1.0f)
     .AcrossAllImages();

    Sx::ScoredClassMatch match = dom.FindBestClass(q, /*minScore=*/0.6f, /*minMargin=*/0.15f);
    return match.Valid() ? match.klass : Sx::Class{};
}
```

---

## Gotchas & Best Practices

> [!WARNING]
> **Calling Before `Sx::Init()` Completes**
> `Domain::Current()` returns an invalid handle if `GameAssembly.dll` / `libil2cpp.so` / `UnityFramework` has not finished booting or `Sx::Init()` has not resolved exports yet. Always initialize via [Sx::Init()](../02%20-%20Platform%20&%20Core/Initializer.md) (and attach worker threads with [ThreadGuard](../02%20-%20Platform%20&%20Core/ThreadGuard.md)) before touching `Domain`.

> [!TIP]
> **Prefer `Image::Find` Over Repeated `Domain::OpenAssembly`**
> `Domain::OpenAssembly` calls `il2cpp_domain_assembly_open` with a freshly allocated `std::string` before falling back to `Image::Find`. If you only need the [Image](Image.md), call `Image::Find("Assembly-CSharp")` or `Image::AssemblyCSharp()` directly — both hit a `std::shared_mutex`-backed cache.

> [!NOTE]
> **Non-Root Domain Fallback Cost**
> When `FindClass` / `FindClasses` / `FindBestClass` are called on `Domain::Current()`, they automatically use [MetadataIndex](MetadataIndex.md) ($O(\text{degree})$ narrowing when `Inherits(Class)`, `Implements(Class)`, `ReferencesClass(Class)`, or `DeclaringClass(Class)` is set). Calling `FindBestClass` without narrow anchors on huge games (40k+ classes) triggers a one-time `MetadataIndex` build (~few milliseconds, `< 4 MiB` RAM) and reuses it for all subsequent queries.

---

## Cross-References (XRefs)

- **Layer MOC**: [_API & Reflection MOC](_API%20&%20Reflection%20MOC.md)
- **Direct Hierarchy**: [Assembly](Assembly.md) · [Image](Image.md) · [Class](Class.md)
- **Query & Indexing**: [Query v2](Query%20v2.md) · [MetadataIndex](MetadataIndex.md) · [NameClassifier](NameClassifier.md)
- **Core Dependencies**: [Initializer](../02%20-%20Platform%20&%20Core/Initializer.md) · [Exports](../02%20-%20Platform%20&%20Core/Exports.md) · [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md) · [ThreadGuard](../02%20-%20Platform%20&%20Core/ThreadGuard.md)
- **Downstream Consumers**: [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) · [ObjectScanner](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectScanner.md) · [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md)
