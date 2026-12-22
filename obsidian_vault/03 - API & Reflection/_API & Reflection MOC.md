---
title: API & Reflection MOC
tags:
  - moc
  - api
  - reflection
  - il2cpp
aliases:
  - API & Reflection
  - Reflection Layer
  - api.h
layer: api
header: api.h
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# API & Reflection — Map of Content

> [!abstract] Layer Role
> The **API & Reflection** layer (`api.h`, `include/SxIL2CPP/API/*.hpp`) wraps the entire IL2CPP metadata object model (`Il2CppDomain*` down to `FieldInfo*`, `MethodInfo*`, and `Il2CppObject*`) into zero-overhead C++20 value handles, lock-free metadata caches, an obfuscation-resilient relational query engine ([[Query v2]]), a compact inverted graph index ([[MetadataIndex]]), an ASCII/Unicode obfuscation classifier ([[NameClassifier]]), and a declarative C#-like class mirror framework ([[Mirror]]).

## Modular Include & Umbrella

```cpp
// Full library drop-in (includes core.h, api.h, system.h, unity.h, inspector.h, ...)
#include "./SxIL2CPP_v2/include.h"

// Or include ONLY the Core + API & Reflection layer for faster incremental builds:
#include "./SxIL2CPP_v2/api.h"
```

Every type in this layer lives in `namespace Sx` (with `Sx::System::TypeMapTraits<T>` specialized automatically for `MirrorHandle` types inside `Mirror.hpp`). All caches register teardown hooks with [[CacheRegistry]] and reset cleanly on `Sx::Shutdown()`.

---

## Reflection & Query Architecture

```mermaid
flowchart TD
    Dom["Domain (Il2CppDomain*)"] --> Asm["Assembly (const Il2CppAssembly*)"]
    Asm --> Img["Image (const Il2CppImage*)"]
    Img --> Cls["Class (Il2CppClass*)"]

    Cls --> Typ["Type (const Il2CppType*)"]
    Cls --> Fld["Field (FieldInfo*)"]
    Cls --> Mtd["Method (const MethodInfo*)"]
    Cls --> Prp["Property (const PropertyInfo*)"]
    Cls --> Evt["Event (const EventInfo*)"]
    Cls -->|Instantiate| Obj["Object (Il2CppObject*, ManagedHandleTag)"]

    Prp -->|Getter / Setter| Mtd
    Evt -->|Adder / Remover / Raiser| Mtd
    Mtd -->|TryRuntimeInvoke| Exc["Exception & InvokeResult (Il2CppException*, ManagedHandleTag)"]
    Obj -->|GetClass / Field / Call| Cls

    Img --> Idx["MetadataIndex (Compact CSR Inverted Graph)"]
    Cls --> Idx
    Idx --> Qry["Query v2 (ClassQuery / FieldQuery / MethodQuery)"]
    Nc["NameClassifier (BeeByte / Confusable / Entropy)"] --> Qry
    Qry --> Dom
    Qry --> Img
    Qry --> Mir["Mirror (Declarative C++20 Handle + Atomic Caches)"]
    Obj --> Mir
    Fld --> Mir
    Mtd --> Mir
    Prp --> Mir
```

---

## Value Handle Categories & Memory Layout

The API layer splits cleanly into **three structural families** — understanding the boundary between immortal metadata handles and GC-managed object handles prevents GC lifetime bugs:

| Category | Types | Underlying Pointer | Inherits `ManagedHandleTag` | `sizeof` / Copyability | GC Lifetime |
| --- | --- | --- | --- | --- | --- |
| **VM Metadata Handles** | [[Domain]], [[Assembly]], [[Image]], [[Class]], [[Type]], [[Field]], [[Method]], [[Property]], [[Event]] | Immortal IL2CPP VM struct pointers (`Il2CppClass*`, `FieldInfo*`, `const MethodInfo*`, etc.) | No | `sizeof(void*)`, trivially copyable, `constexpr` | Immortal for the runtime session; safe to cache in statics (reset on `Sx::Shutdown()`) |
| **Managed Heap Handles** | [[Object]], [[Exception]], `Sx::Mirror<Derived, Base>` ([[Mirror]]) | GC-tracked heap pointers (`Il2CppObject*`, `Il2CppException*`) | **Yes** (satisfies `Sx::ManagedHandle`) | `sizeof(void*)`, trivially copyable | Non-owning! Never store raw handles across GC safepoints — root with [[GcHandle & WriteBarrier\|GcRoot / GcPinned]] |
| **Query, Index & Cache Engines** | [[Query v2]], [[MetadataIndex]], [[NameClassifier]], `MirrorClass` / `MirrorField` / `MirrorMethod` / `MirrorProperty` ([[Mirror]]) | Flat CSR arenas, atomic metadata cache slots, fluent predicate builders | No | Variable (descriptors are non-copyable atomic cache objects; indices are static utilities) | Auto-registered with [[CacheRegistry]] and cleared on `Sx::Shutdown()` |

> [!tip] Lock-Free Read Performance
> Hot-path metadata queries avoid IL2CPP's internal mutexes: [[Class]] caches field/method arrays in a lock-free open-addressed `FlatClassTable` (exposed via zero-copy `FieldsSpan()` / `MethodsSpan()`), [[MetadataIndex]] builds an immutable flat CSR snapshot (`< 4 MiB` for typical games), and [[Mirror]] resolves class/field/method/property descriptors into single-atomic-load fast paths.

---

## Complete Note Directory

### 1. Core Reflection Hierarchy

| Note | Header | Wraps | Purpose |
| --- | --- | --- | --- |
| [[Domain]] | `include/SxIL2CPP/API/Domain.hpp` | `Il2CppDomain*` | Root IL2CPP app domain; enumerates assemblies, opens images, runs cross-image [[Query v2]] searches |
| [[Assembly]] | `include/SxIL2CPP/API/Assembly.hpp` | `const Il2CppAssembly*` | Loaded managed assembly; bridges [[Domain]] to its [[Image]] |
| [[Image]] | `include/SxIL2CPP/API/Image.hpp` | `const Il2CppImage*` | Managed module (`Assembly-CSharp.dll`, `mscorlib.dll`, `UnityEngine.CoreModule.dll`); cached class lookup & nested path resolution (`Outer.Inner`, `Outer/Inner`, `Outer+Inner`) |
| [[Class]] | `include/SxIL2CPP/API/Class.hpp` | `Il2CppClass*` | Core type descriptor; lock-free `FlatClassTable`, member lookup, pattern matching, `Instantiate`, generic `Inflate`, and 24 `WellKnown` BCL shortcuts |
| [[Type]] | `include/SxIL2CPP/API/Type.hpp` | `const Il2CppType*` | Type signature handle; `TypeEnum` predicates, array/pointer/ByRef/generic formatting, `IsObfuscated`, and `PatternFullName()` |

### 2. Members, Objects & Exceptions

| Note | Header | Wraps | Purpose |
| --- | --- | --- | --- |
| [[Field]] | `include/SxIL2CPP/API/Field.hpp` | `FieldInfo*` | Instance & static field metadata and typed read/write with automatic GC write barriers (`GcWriteField`) and UTF-8/UTF-16 string marshaling |
| [[Method]] | `include/SxIL2CPP/API/Method.hpp` | `const MethodInfo*` | Direct native `Invoke` (trailing `MethodInfo*` + Unity `<2021.2` static dummy `this`), exception-safe `TryRuntimeInvoke`, PAC-stripped `VA`/`RVA`, and cached generic `Inflate` |
| [[Property]] | `include/SxIL2CPP/API/Property.hpp` | `const PropertyInfo*` | C# property descriptor exposing `Getter()`, `Setter()`, and `Get<T>` / `Set<T>` helpers |
| [[Event]] | `include/SxIL2CPP/API/Event.hpp` | `const EventInfo*` | C# event descriptor reading `EventInfo` directly (no C-API exports required) with `Adder`, `Remover`, `Raiser`, `Subscribe`, and `Unsubscribe` |
| [[Object]] | `include/SxIL2CPP/API/Object.hpp` | `Il2CppObject*` | Base `ManagedHandleTag` handle for managed instances; dynamic `GetField`/`SetField`, `Prop`/`SetProp`, `TryCall`/`Call`, and `Box`/`Unbox` |
| [[Exception]] | `include/SxIL2CPP/API/Exception.hpp` | `Il2CppException*` | Managed exception handle (`Message`, `StackTrace`, `Format`) plus `InvokeResult<R>` (and `InvokeResult<void>`) returned by `TryRuntimeInvoke` / `TryCall` |

### 3. Obfuscation Resilience, Indexing & Declarative Mirrors

| Note | Header | Purpose |
| --- | --- | --- |
| [[Query v2]] | `include/SxIL2CPP/API/Query.hpp` | Fluent structural, relational, subsequence, enum-literal, and weighted fuzzy query builders (`ClassQuery`, `FieldQuery`, `MethodQuery`, `ScoredMatch<T>`) |
| [[MetadataIndex]] | `include/SxIL2CPP/API/MetadataIndex.hpp` | Lazy, compact (`< 4 MiB`) flat CSR inverted graph accelerating derived classes, interface implementers, field-type reverse references, and nested classes |
| [[NameClassifier]] | `include/SxIL2CPP/API/NameClassifier.hpp` | Zero-allocation obfuscation detector (non-ASCII, confusables `O0I1l`, BeeByte `[A-Z]{10,}`, Shannon entropy/bigram anomalies, custom user rules) & semantic tags (`OBF_CLASS`, `OBF_STRUCT`, `OBF_ENUM`, `OBF_IFACE`, `OBF_DELEGATE`) |
| [[Mirror]] | `include/SxIL2CPP/API/Mirror.hpp` | Zero-overhead declarative C++20 class mirroring (`Mirror<Derived, Base>`, `MirrorClass`, `MirrorField`, `MirrorStaticField`, `MirrorMethod`, `MirrorProperty`, `SX_MIRROR_*` macros) with `TypeMap` auto-integration |

---

## Choosing the Right Tool

| Task | Recommended Entry Point | Why |
| --- | --- | --- |
| Known unobfuscated class & hot-path access | [[Mirror]] (`SX_MIRROR_CLASS` + `SX_MIRROR_FIELD` + `SX_MIRROR_METHOD`) | Pointer-sized strongly-typed handle; single atomic load on hot path; direct native calls with virtual dispatch and GC write barriers |
| Obfuscated game (BeeByte / Obfuz / Unicode) | [[Query v2]] + [[Mirror]] (`SX_MIRROR_CLASS("Assembly-CSharp.dll", ClassQuery{}...)`) | Structural/relational query resolves once at startup, then caches into lock-free atomic slots for zero-cost frame reads |
| One-off exploration, tooling, or dynamic inspection | [[Image]] -> [[Class]] -> [[Field]] / [[Method]] / [[Object]] | Zero boilerplate; works on arbitrary runtime instances discovered via [[ObjectInspector]] or [[ObjectScanner]] |
| Finding all subclasses or types referencing a target | [[MetadataIndex]] (`DerivedClasses`, `Implementers`, `ClassesWithFieldOfType`) | $O(\text{degree})$ CSR lookup instead of scanning tens of thousands of `Il2CppClass*` entries |
| Binding + hotfix profiles across game patches | [[Bindings & BindingSet]] + [[Profile]] + [[Query v2]] | Caches resolved signatures/offsets and supports declarative JSON hotfixes |

---

## Cross-References (XRefs)

- **Vault Home**: [[00 - Home]]
- **Foundational Concepts**: [[ManagedHandle & GC Safety]], [[C-Sharp Style Ergonomics]], [[Obfuscation & Pattern Matching]], [[Threading & Main-Thread Dispatch]], [[Cross-Platform Architecture]]
- **Platform & Core Layer**: [[_Platform & Core MOC]], [[Config & Umbrellas]], [[Types & Handles]], [[Exports]], [[Initializer]], [[RuntimeLayout]], [[CacheRegistry]], [[GcHandle & WriteBarrier]], [[Marshal]], [[Bindings & BindingSet]], [[DebugChecks]]
- **System Layer (Built on API)**: [[_System Types MOC]], [[TypeMap]], [[String & SmallCStr]], [[Array & ByteArray]], [[List]], [[Dictionary]], [[Delegate & MulticastDelegate]], [[Enum]]
- **Unity & Hooking Consumers**: [[_Unity Engine MOC]], [[UnityObject & UnityObjectPtr]], [[_Hooking & Memory MOC]], [[Hook & ScopedHook]], [[VTableHook]], [[SmartRouter & ICallHook]]
- **Tooling & Recipes**: [[_Dumpers & Tooling MOC]], [[Dumper Pipeline]], [[ObjectInspector]], [[Recipe - Surviving BeeByte Obfuscation & Game Updates]], [[Recipe - ESP & Aimbot Snapshot Pipeline]]
