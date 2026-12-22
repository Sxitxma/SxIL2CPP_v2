---
title: MetadataIndex
tags:
  - api
  - reflection
  - index
  - csr-graph
  - performance
  - il2cpp
aliases:
  - Sx::MetadataIndex
layer: api
header: include/SxIL2CPP/API/MetadataIndex.hpp
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# `Sx::MetadataIndex`

## Plain-English Overview

`Sx::MetadataIndex` is SxIL2CPP_v2's lazy, compact (`< 4 MiB` typical footprint) **Compressed Sparse Row (CSR) inverted metadata graph** across all loaded IL2CPP assemblies.

IL2CPP's native C API only stores *forward* metadata edges (`Derived -> Parent`, `Owner -> FieldType`, `Nested -> DeclaringType`, `Class -> Interfaces`). Answering reverse questions ("find every class inheriting `MonoBehaviour`", "find every class holding a field of type `WeaponData`", "find every class implementing `IDamageable`") normally requires scanning 30,000+ `Il2CppClass*` entries across every loaded assembly.

`MetadataIndex` builds four flat inverted CSR adjacency tables once on first use (thread-safe double-checked initialization), turning all reverse-edge lookups into **$O(\text{degree})$ lock-free array reads** that power [Query v2](Query%20v2.md), [Domain](Domain.md), [ObjectScanner](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectScanner.md), and [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md).

---

## Header, Umbrella & Memory Layout

```cpp
#include "include/SxIL2CPP/API/MetadataIndex.hpp"  // Direct header
#include "./SxIL2CPP_v2/api.h"                     // Reflection layer umbrella
#include "./SxIL2CPP_v2/include.h"                 // Full library umbrella
```

| Property | Details |
| --- | --- |
| **Namespace** | `Sx` (static utility class — not instantiated) |
| **Inherits `ManagedHandleTag`?** | **No** — indexes immortal `Il2CppClass*` metadata pointers |
| **Memory Layout (`src/API/MetadataIndex.cpp`)** | Immutable `IndexSnapshot` holding:<br>1. `std::vector<Il2CppClass*> classes` (dense contiguous ID space `0 .. N-1`, including nested types missed by `il2cpp_image_get_class`).<br>2. Split parallel open-addressed hash table (`hashKeys[cap]` + `hashIds[cap]`, **12 bytes/slot on 64-bit, 8 bytes/slot on 32-bit, zero struct padding**).<br>3. Four flat CSR tables (`offsets[N+1]` + `edges[E]`): `derived`, `implementers`, `fieldRefs`, and `nested`. |
| **Concurrency & Lifetime** | Readers perform a single `std::atomic<const IndexSnapshot*>` acquire load (lock-free!). `Rebuild()` atomically swaps in a fresh snapshot and parks the previous snapshot in `g_retiredSnapshots` so previously returned `AllClasses()` spans remain valid until `Clear()` or `Sx::Shutdown()` (auto-registered with [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md)). |

### How `fieldRefs` Unwraps Complex Field Types

When building the `fieldRefs` CSR table via zero-copy `Class::FieldsSpan()`, `MetadataIndex` recursively unwraps compound types (up to depth 8, guarded by [Platform::SafeMem::IsReadable](../02%20-%20Platform%20&%20Core/SafeMem.md) and skipping open generic `Var`/`MVar` parameters):
- **Single-dim arrays (`T[]`) & pointers (`T*`)**: indexes both the array/pointer class and the unwrapped element class `T`.
- **Multi-dim arrays (`T[,]`)**: unwraps `ArrayTypeView::elementType` and `ElementClass()`.
- **Closed generics (`List<Enemy>`, `Dictionary<String, Weapon>`)**: indexes the generic class AND every type argument in `GenericInstView::argv`!
- **Enums**: explicitly skips an enum's own literal constant fields (whose type is the enum itself) so `ClassesWithFieldOfType(myEnum)` returns only external classes that *use* the enum.

---

## Complete Function & Method Reference

### Lifecycle & Diagnostics

| Signature | Description |
| --- | --- |
| `static void EnsureBuilt()` | Lazily builds the CSR index if not yet active (fast lock-free atomic check, double-checked under `g_buildMutex`). No-op if already built or if no classes exist yet. |
| `[[nodiscard]] static bool IsBuilt() noexcept` | Lock-free check returning `true` iff an active index snapshot exists. |
| `static void Rebuild()` | Forces a fresh full rebuild across all currently loaded assemblies (useful after dynamically loading an Addressable/DLC assembly at runtime). Retires prior snapshots safely until `Clear()` / `Sx::Shutdown()`. |
| `static void Clear() noexcept` | Frees the active snapshot and all retired snapshots immediately (also invoked automatically on `Sx::Shutdown()` via [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md)). |
| `[[nodiscard]] static std::span<Il2CppClass* const> AllClasses() noexcept` | Lazily builds the index if needed and returns a zero-copy contiguous `std::span` of every unique `Il2CppClass*` across all images (including nested classes). Valid until `Clear()` / `Sx::Shutdown()`. |
| `[[nodiscard]] static size_t ClassCount() noexcept` | Returns `AllClasses().size()` (lazily builds if needed). |
| `[[nodiscard]] static size_t ApproxMemoryBytes() noexcept` | Returns approximate heap bytes consumed by the active `IndexSnapshot` (or `0` if not yet built — does **not** trigger a build). |

### Reverse-Edge Graph Queries

All four query methods lazily trigger `EnsureBuilt()` on first call and return an empty vector if the argument is invalid or absent from the snapshot.

| Signature | Complexity & Behavior |
| --- | --- |
| `[[nodiscard]] static std::vector<Class> DerivedClasses(Class parent, bool transitive = true)` | Returns subclasses of `parent`. When `transitive == false`, returns direct children (`derived.Neighbors(rootId)`) in $O(\text{direct})$. When `transitive == true`, performs an iterative cycle-safe BFS across the entire inheritance subtree (excluding `parent` itself). |
| `[[nodiscard]] static std::vector<Class> Implementers(Class iface)` | Returns every class implementing `iface` directly, through a base class, or through a sub-interface (`CollectInterfacesRecursive` deduplicates during build). |
| `[[nodiscard]] static std::vector<Class> ClassesWithFieldOfType(Class fieldType)` | Returns every class declaring a field whose type (or unwrapped array element / pointer target / generic type argument!) is `fieldType`. |
| `[[nodiscard]] static std::vector<Class> NestedClassesOf(Class declaring)` | Returns all direct nested classes whose `DeclaringType() == declaring`. |

---

## Real-World Game RE & Modding Examples

### 1. Finding All `MonoBehaviour` Subclasses Holding a `Camera` or `Weapon` Reference

```cpp
#include "./SxIL2CPP_v2/api.h"
#include <cstdio>

void FindCameraOwners() {
    Sx::Class camCls = Sx::Image::UnityCore().GetClass("UnityEngine", "Camera");
    if (!camCls) return;

    // O(degree) reverse lookup — catches direct Camera fields, Camera[], AND List<Camera>!
    std::vector<Sx::Class> owners = Sx::MetadataIndex::ClassesWithFieldOfType(camCls);
    std::printf("Found %zu classes referencing UnityEngine.Camera (index RAM: %.2f MiB)\n",
                owners.size(),
                static_cast<double>(Sx::MetadataIndex::ApproxMemoryBytes()) / (1024.0 * 1024.0));

    for (const Sx::Class& cls : owners) {
        std::printf("  - %s\n", cls.FullName().c_str());
    }
}
```

### 2. Enumerating All Implementers of an Obfuscated `IDamageable` Interface

```cpp
#include "./SxIL2CPP_v2/api.h"
#include <cstdio>

void ListAllDamageableTargets(Sx::Class damageableIface) {
    for (const Sx::Class& impl : Sx::MetadataIndex::Implementers(damageableIface)) {
        if (!impl.IsInterface() && !impl.IsAbstract()) {
            std::printf("Concrete IDamageable: %s\n", impl.FullName().c_str());
        }
    }
}
```

### 3. Pre-Warming the Index During Initialization & Rebuilding After Mod/DLC Load

```cpp
#include "./SxIL2CPP_v2/api.h"

void OnGameBootComplete() {
    // Optional pre-warm on a background attached thread before opening the mod menu:
    Sx::MetadataIndex::EnsureBuilt();
}

void OnDynamicAssemblyLoaded() {
    // Refresh CSR tables to include newly loaded assemblies:
    Sx::MetadataIndex::Rebuild();
}
```

---

## Gotchas & Best Practices

> [!NOTE]
> **Dynamically Inflated Generic Classes Are Not in the Static TypeDef Snapshot**
> `MetadataIndex` indexes every class reachable via `Image::All()` and `NestedClasses()` at build time. Generic classes inflated *after* the index was built (e.g., via `Class::Inflate`) will not have a node ID in `IndexSnapshot` unless `MetadataIndex::Rebuild()` is called. (Note: `ClassQuery::ReferencedByFieldOf(Class)` already handles this automatically with a direct fallback check!)

> [!WARNING]
> **Invalidating `AllClasses()` Spans on `Clear()` / `Sx::Shutdown()`**
> While `Rebuild()` safely keeps retired snapshots alive so existing `AllClasses()` spans never dangle during live play, calling `MetadataIndex::Clear()` or `Sx::Shutdown()` **frees** all snapshots immediately. Never keep a `std::span<Il2CppClass* const>` from `AllClasses()` past shutdown.

> [!TIP]
> **Pay-As-You-Go Zero Cost When Unused**
> If your mod uses only direct name lookups (`Image::Class(...)`) or name-based [Mirror](Mirror.md) bindings without relational [Query v2](Query%20v2.md) searches, `MetadataIndex` is **never built** and consumes **0 bytes** of RAM.

---

## Cross-References (XRefs)

- **Layer MOC**: [_API & Reflection MOC](_API%20&%20Reflection%20MOC.md)
- **Primary Consumers**: [Query v2](Query%20v2.md) · [Domain](Domain.md) · [ObjectScanner](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectScanner.md) · [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md)
- **Indexed Entities**: [Image](Image.md) · [Class](Class.md) · [Type](Type.md) · [Field](Field.md)
- **Core Dependencies**: [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) · [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md) · [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md)
- **Recipes**: [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md)
