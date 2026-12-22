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

> [!NOTE]
> **Layer Role**
> The **API & Reflection** layer (`api.h`, `include/SxIL2CPP/API/*.hpp`) wraps the entire IL2CPP metadata object model (`Il2CppDomain*` down to `FieldInfo*`, `MethodInfo*`, and `Il2CppObject*`) into zero-overhead C++20 value handles, lock-free metadata caches, an obfuscation-resilient relational query engine ([Query v2](Query%20v2.md)), a compact inverted graph index ([MetadataIndex](MetadataIndex.md)), an ASCII/Unicode obfuscation classifier ([NameClassifier](NameClassifier.md)), and a declarative C#-like class mirror framework ([Mirror](Mirror.md)).

## Modular Include & Umbrella

```cpp
// Full library drop-in (includes core.h, api.h, system.h, unity.h, inspector.h, ...)
#include "./SxIL2CPP_v2/include.h"

// Or include ONLY the Core + API & Reflection layer for faster incremental builds:
#include "./SxIL2CPP_v2/api.h"
```

Every type in this layer lives in `namespace Sx` (with `Sx::System::TypeMapTraits<T>` specialized automatically for `MirrorHandle` types inside `Mirror.hpp`). All caches register teardown hooks with [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) and reset cleanly on `Sx::Shutdown()`.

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
| **VM Metadata Handles** | [Domain](Domain.md), [Assembly](Assembly.md), [Image](Image.md), [Class](Class.md), [Type](Type.md), [Field](Field.md), [Method](Method.md), [Property](Property.md), [Event](Event.md) | Immortal IL2CPP VM struct pointers (`Il2CppClass*`, `FieldInfo*`, `const MethodInfo*`, etc.) | No | `sizeof(void*)`, trivially copyable, `constexpr` | Immortal for the runtime session; safe to cache in statics (reset on `Sx::Shutdown()`) |
| **Managed Heap Handles** | [Object](Object.md), [Exception](Exception.md), `Sx::Mirror<Derived, Base>` ([Mirror](Mirror.md)) | GC-tracked heap pointers (`Il2CppObject*`, `Il2CppException*`) | **Yes** (satisfies `Sx::ManagedHandle`) | `sizeof(void*)`, trivially copyable | Non-owning! Never store raw handles across GC safepoints — root with [GcRoot / GcPinned](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) |
| **Query, Index & Cache Engines** | [Query v2](Query%20v2.md), [MetadataIndex](MetadataIndex.md), [NameClassifier](NameClassifier.md), `MirrorClass` / `MirrorField` / `MirrorMethod` / `MirrorProperty` ([Mirror](Mirror.md)) | Flat CSR arenas, atomic metadata cache slots, fluent predicate builders | No | Variable (descriptors are non-copyable atomic cache objects; indices are static utilities) | Auto-registered with [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) and cleared on `Sx::Shutdown()` |

> [!TIP]
> **Lock-Free Read Performance**
> Hot-path metadata queries avoid IL2CPP's internal mutexes: [Class](Class.md) caches field/method arrays in a lock-free open-addressed `FlatClassTable` (exposed via zero-copy `FieldsSpan()` / `MethodsSpan()`), [MetadataIndex](MetadataIndex.md) builds an immutable flat CSR snapshot (`< 4 MiB` for typical games), and [Mirror](Mirror.md) resolves class/field/method/property descriptors into single-atomic-load fast paths.

---

## Complete Note Directory

### 1. Core Reflection Hierarchy

| Note | Header | Wraps | Purpose |
| --- | --- | --- | --- |
| [Domain](Domain.md) | `include/SxIL2CPP/API/Domain.hpp` | `Il2CppDomain*` | Root IL2CPP app domain; enumerates assemblies, opens images, runs cross-image [Query v2](Query%20v2.md) searches |
| [Assembly](Assembly.md) | `include/SxIL2CPP/API/Assembly.hpp` | `const Il2CppAssembly*` | Loaded managed assembly; bridges [Domain](Domain.md) to its [Image](Image.md) |
| [Image](Image.md) | `include/SxIL2CPP/API/Image.hpp` | `const Il2CppImage*` | Managed module (`Assembly-CSharp.dll`, `mscorlib.dll`, `UnityEngine.CoreModule.dll`); cached class lookup & nested path resolution (`Outer.Inner`, `Outer/Inner`, `Outer+Inner`) |
| [Class](Class.md) | `include/SxIL2CPP/API/Class.hpp` | `Il2CppClass*` | Core type descriptor; lock-free `FlatClassTable`, member lookup, pattern matching, `Instantiate`, generic `Inflate`, and 24 `WellKnown` BCL shortcuts |
| [Type](Type.md) | `include/SxIL2CPP/API/Type.hpp` | `const Il2CppType*` | Type signature handle; `TypeEnum` predicates, array/pointer/ByRef/generic formatting, `IsObfuscated`, and `PatternFullName()` |

### 2. Members, Objects & Exceptions

| Note | Header | Wraps | Purpose |
| --- | --- | --- | --- |
| [Field](Field.md) | `include/SxIL2CPP/API/Field.hpp` | `FieldInfo*` | Instance & static field metadata and typed read/write with automatic GC write barriers (`GcWriteField`) and UTF-8/UTF-16 string marshaling |
| [Method](Method.md) | `include/SxIL2CPP/API/Method.hpp` | `const MethodInfo*` | Direct native `Invoke` (trailing `MethodInfo*` + Unity `<2021.2` static dummy `this`), exception-safe `TryRuntimeInvoke`, PAC-stripped `VA`/`RVA`, and cached generic `Inflate` |
| [Property](Property.md) | `include/SxIL2CPP/API/Property.hpp` | `const PropertyInfo*` | C# property descriptor exposing `Getter()`, `Setter()`, and `Get<T>` / `Set<T>` helpers |
| [Event](Event.md) | `include/SxIL2CPP/API/Event.hpp` | `const EventInfo*` | C# event descriptor reading `EventInfo` directly (no C-API exports required) with `Adder`, `Remover`, `Raiser`, `Subscribe`, and `Unsubscribe` |
| [Object](Object.md) | `include/SxIL2CPP/API/Object.hpp` | `Il2CppObject*` | Base `ManagedHandleTag` handle for managed instances; dynamic `GetField`/`SetField`, `Prop`/`SetProp`, `TryCall`/`Call`, and `Box`/`Unbox` |
| [Exception](Exception.md) | `include/SxIL2CPP/API/Exception.hpp` | `Il2CppException*` | Managed exception handle (`Message`, `StackTrace`, `Format`) plus `InvokeResult<R>` (and `InvokeResult<void>`) returned by `TryRuntimeInvoke` / `TryCall` |

### 3. Obfuscation Resilience, Indexing & Declarative Mirrors

| Note | Header | Purpose |
| --- | --- | --- |
| [Query v2](Query%20v2.md) | `include/SxIL2CPP/API/Query.hpp` | Fluent structural, relational, subsequence, enum-literal, and weighted fuzzy query builders (`ClassQuery`, `FieldQuery`, `MethodQuery`, `ScoredMatch<T>`) |
| [MetadataIndex](MetadataIndex.md) | `include/SxIL2CPP/API/MetadataIndex.hpp` | Lazy, compact (`< 4 MiB`) flat CSR inverted graph accelerating derived classes, interface implementers, field-type reverse references, and nested classes |
| [NameClassifier](NameClassifier.md) | `include/SxIL2CPP/API/NameClassifier.hpp` | Zero-allocation obfuscation detector (non-ASCII, confusables `O0I1l`, BeeByte `[A-Z]{10,}`, Shannon entropy/bigram anomalies, custom user rules) & semantic tags (`OBF_CLASS`, `OBF_STRUCT`, `OBF_ENUM`, `OBF_IFACE`, `OBF_DELEGATE`) |
| [Mirror](Mirror.md) | `include/SxIL2CPP/API/Mirror.hpp` | Zero-overhead declarative C++20 class mirroring (`Mirror<Derived, Base>`, `MirrorClass`, `MirrorField`, `MirrorStaticField`, `MirrorMethod`, `MirrorProperty`, `SX_MIRROR_*` macros) with `TypeMap` auto-integration |

---

## Choosing the Right Tool

| Task | Recommended Entry Point | Why |
| --- | --- | --- |
| Known unobfuscated class & hot-path access | [Mirror](Mirror.md) (`SX_MIRROR_CLASS` + `SX_MIRROR_FIELD` + `SX_MIRROR_METHOD`) | Pointer-sized strongly-typed handle; single atomic load on hot path; direct native calls with virtual dispatch and GC write barriers |
| Obfuscated game (BeeByte / Obfuz / Unicode) | [Query v2](Query%20v2.md) + [Mirror](Mirror.md) (`SX_MIRROR_CLASS("Assembly-CSharp.dll", ClassQuery{}...)`) | Structural/relational query resolves once at startup, then caches into lock-free atomic slots for zero-cost frame reads |
| One-off exploration, tooling, or dynamic inspection | [Image](Image.md) -> [Class](Class.md) -> [Field](Field.md) / [Method](Method.md) / [Object](Object.md) | Zero boilerplate; works on arbitrary runtime instances discovered via [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md) or [ObjectScanner](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectScanner.md) |
| Finding all subclasses or types referencing a target | [MetadataIndex](MetadataIndex.md) (`DerivedClasses`, `Implementers`, `ClassesWithFieldOfType`) | $O(\text{degree})$ CSR lookup instead of scanning tens of thousands of `Il2CppClass*` entries |
| Binding + hotfix profiles across game patches | [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) + [Profile](../02%20-%20Platform%20&%20Core/Profile.md) + [Query v2](Query%20v2.md) | Caches resolved signatures/offsets and supports declarative JSON hotfixes |

---

## Cross-References (XRefs)

- **Vault Home**: [00 - Home](../00%20-%20Home.md)
- **Foundational Concepts**: [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md), [C-Sharp Style Ergonomics](../01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md), [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md), [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md), [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md)
- **Platform & Core Layer**: [_Platform & Core MOC](../02%20-%20Platform%20&%20Core/_Platform%20&%20Core%20MOC.md), [Config & Umbrellas](../02%20-%20Platform%20&%20Core/Config%20&%20Umbrellas.md), [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md), [Exports](../02%20-%20Platform%20&%20Core/Exports.md), [Initializer](../02%20-%20Platform%20&%20Core/Initializer.md), [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md), [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md), [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md), [Marshal](../02%20-%20Platform%20&%20Core/Marshal.md), [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md), [DebugChecks](../02%20-%20Platform%20&%20Core/DebugChecks.md)
- **System Layer (Built on API)**: [_System Types MOC](../04%20-%20System%20Types/_System%20Types%20MOC.md), [TypeMap](../04%20-%20System%20Types/TypeMap.md), [String & SmallCStr](../04%20-%20System%20Types/String%20&%20SmallCStr.md), [Array & ByteArray](../04%20-%20System%20Types/Array%20&%20ByteArray.md), [List](../04%20-%20System%20Types/List.md), [Dictionary](../04%20-%20System%20Types/Dictionary.md), [Delegate & MulticastDelegate](../04%20-%20System%20Types/Delegate%20&%20MulticastDelegate.md), [Enum](../04%20-%20System%20Types/Enum.md)
- **Unity & Hooking Consumers**: [_Unity Engine MOC](../05%20-%20Unity%20Engine/_Unity%20Engine%20MOC.md), [UnityObject & UnityObjectPtr](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md), [_Hooking & Memory MOC](../06%20-%20Hooking%20&%20Memory/_Hooking%20&%20Memory%20MOC.md), [Hook & ScopedHook](../06%20-%20Hooking%20&%20Memory/Hook%20&%20ScopedHook.md), [VTableHook](../06%20-%20Hooking%20&%20Memory/VTableHook.md), [SmartRouter & ICallHook](../06%20-%20Hooking%20&%20Memory/SmartRouter%20&%20ICallHook.md)
- **Tooling & Recipes**: [_Dumpers & Tooling MOC](../07%20-%20Dumpers%20Binary%20&%20Tooling/_Dumpers%20&%20Tooling%20MOC.md), [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md), [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md), [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md), [Recipe - ESP & Aimbot Snapshot Pipeline](../08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md)
