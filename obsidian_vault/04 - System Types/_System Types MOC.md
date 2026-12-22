---
title: System Types MOC
tags:
  - moc
  - system
  - bcl
  - managed-types
aliases:
  - System Types
  - Sx::System
  - System Layer
layer: system
header: system.h
namespace: Sx::System
platforms: [windows, linux, android, ios]
---

# 04 — System Types Map of Content (MOC)

> [!NOTE]
> **Plain-English Overview**
> The **System Types** layer (`system.h` / `include/SxIL2CPP/System/*.hpp`) is the C++20 projection of the .NET Base Class Library (BCL) and Unity's core math/async primitives. It lets you read, construct, mutate, pin, and pass managed strings, arrays, collections, delegates, capturing C++20 lambdas, enums, nullables, spans, `DateTime`/`Guid`/`Decimal`/`ValueTuple`/`NativeArray`/`Task`/`AsyncOperation`, stack traces, and Unity math structs with **C#-style ergonomics** and **zero hardcoded IL2CPP struct offsets**.

Include either the modular umbrella `#include "./SxIL2CPP_v2/system.h"` (fast incremental builds) or the all-in-one `#include "./SxIL2CPP_v2/include.h"` (which also exports ergonomic C#-style aliases directly into `namespace Sx`). See [Config & Umbrellas](../02%20-%20Platform%20&%20Core/Config%20&%20Umbrellas.md).

---

> [!NOTE]
> **Memory, GC & ABI Guarantees**
> Every type in `Sx::System` falls into one of **three strict ownership & ABI categories**:
>
> 1. **Non-Owning `ManagedHandle` Wrappers** (`String`, `Array<T>`, `ByteArray`, `List<T>`, `Dictionary<K,V>`, `HashSet<T>`, `Queue<T>`, `Stack<T>`, `Delegate`, `MulticastDelegate`, `Task<T>`, `AsyncOperation`):
>    - Inherit `Sx::ManagedHandleTag` and satisfy the C++20 `Sx::ManagedHandle` concept (`static_assert` verified).
>    - Strictly **pointer-sized** (`sizeof(T) == sizeof(void*)`) and **trivially copyable** — zero overhead when passed by value across registers.
>    - Expose `.Raw()` (typed VM pointer: `Il2CppString*`, `Il2CppArray*`, or `Il2CppObject*`), `.AsObject()` (`Sx::Object`), `.Valid()`, and `explicit operator bool()`.
>    - **Not GC-rooted on their own** — wrap `.Raw()` in `Sx::GcRoot<T>` / `Sx::GcPinned<T>` (or use `String::NewPinned`, `String::Intern`, `List::Pin()`) whenever a handle outlives the current native frame.
> 2. **Plain Value Structs & Non-Owning Memory Views** (`Vector2..Matrix4x4`, `DateTime`, `TimeSpan`, `Guid`, `Decimal`, `ValueTuple<Ts...>`, `NativeArray<T>`, `Nullable<T>`, `NullableMono<T>`, `NullableCoreFX<T>`, `NullableLayout<T>`, `NullableView<T>`, `KeyValuePair<K,V>`, `Span<T>`, `ReadOnlySpan<T>`, `SmallCStr<N>`):
>    - `static_assert`-verified exact byte sizes and trivial copyability matching Mono/.NET 4.x and Unity 2021.2+/Unity 6 CoreFX ABI layouts.
>    - Stored inline on the C++ stack or inside managed objects/arrays; zero heap allocations and zero GC handles required.
> 3. **Move-Only RAII Resource Owners** (`ManagedCallback`, `EventSubscription`, `PinnedListView<T>`):
>    - Non-copyable, move-only owners that hold `Sx::GcRoot<T>` / `Sx::GcPinned<T>` handles (and tombstoned `ClosureMethodBlock` trampolines for zero-JIT C++20 closures).
>    - Deterministically release GC handles, unsubscribe events (safely checking `Sx::IsInitialized()`), and retire native trampolines on destruction.

---

## Subsystem Architecture Map

```mermaid
flowchart TD
    Root["system.h / include.h (namespace Sx::System + Sx::* aliases)"]

    Root --> Bridge["Type Mapping & Ergonomic Adapters"]
    Root --> Handles["ManagedHandle Wrappers (sizeof == void*, trivially copyable)"]
    Root --> Values["Plain Value Structs & Views (exact ABI layout, zero GC)"]
    Root --> Owners["Move-Only RAII Owners & Delegates (GcRoot / GcPinned / Zero-JIT)"]
    Root --> Utils["Reflection & Runtime Diagnostics"]

    Bridge --> TM["TypeMap (ToIl2CppClass, TypeMapTraits)"]
    Bridge --> MA["ManagedArg (C#-style literals & boxing)"]

    Handles --> STR["String (Il2CppString*)"]
    Handles --> ARR["Array / ByteArray (Il2CppArray*)"]
    Handles --> LST["List (Il2CppObject* + ListMethodCache)"]
    Handles --> DCT["Dictionary (Il2CppObject* + ValueProxy)"]
    Handles --> COL["HashSet / Queue / Stack (Collections.hpp)"]
    Handles --> DEL["Delegate / MulticastDelegate (System.Delegate)"]
    Handles --> ASY["Task / AsyncOperation (co_await ready)"]

    Values --> SCS["SmallCStr (stack UTF-8 buffer)"]
    Values --> NUL["Nullable / NullableView / KeyValuePair / Span"]
    Values --> MOD["DateTime / TimeSpan / Guid / Decimal / ValueTuple / NativeArray"]
    Values --> MTH["Math Suite (Vector2..4, Quaternion, Color, Rect, Bounds, Matrix4x4)"]

    Owners --> MCB["ManagedCallback (Action / Func / UnityAction / CreateClosure)"]
    Owners --> EVS["EventSubscription (CLR Event & UnityEvent RAII)"]
    Owners --> PLV["PinnedListView (List::Pin GcPinned snapshot)"]

    Utils --> ENM["Enum (NameOf / Parse / Values)"]
    Utils --> DGN["FastStackWalk & StackTrace"]

    MA -.->|"constructs & nests"| STR
    MA -.->|"constructs & nests"| ARR
    MA -.->|"constructs & nests"| LST
    MA -.->|"constructs & nests"| DCT
    MA -.->|"constructs & nests"| COL
    TM -.->|"resolves Sx::Class for"| ARR
    TM -.->|"resolves Sx::Class for"| LST
    TM -.->|"resolves Sx::Class for"| DCT
    TM -.->|"resolves Sx::Class for"| COL
    TM -.->|"resolves Sx::Class for"| MCB
    TM -.->|"resolves Sx::Class for"| MOD
    TM -.->|"resolves Sx::Class for"| MTH
    MCB -.->|"produces"| DEL
    MCB -.->|"binds into"| EVS
    LST -.->|"Pin()"| PLV
    STR -.->|"ToSmallUtf8()"| SCS
```

---

## Complete Note Directory & Header Reference

| Note | Header | Primary Types | Category |
|---|---|---|---|
| [TypeMap](TypeMap.md) | `System/TypeMap.hpp` | `ToIl2CppClass<T>()`, `TypeMapTraits<T>` | Compile-time → runtime class mapper |
| [ManagedArg](ManagedArg.md) | `System/ManagedArg.hpp` | `ManagedArg<T>` (specialized for `String`, `Array`, `List`, `Dictionary`, `HashSet`, `Queue`, `Stack`, `Sx::Object`) | C#-style literal & boxing adapter |
| [String & SmallCStr](String%20&%20SmallCStr.md) | `System/String.hpp` | `String`, `SmallCStr<N>` | `ManagedHandle` + stack UTF-8 buffer |
| [Array & ByteArray](Array%20&%20ByteArray.md) | `System/Array.hpp` | `Array<T>`, `ByteArray` | `ManagedHandle` (`Il2CppArray*`) |
| [List](List.md) | `System/List.hpp` | `List<T>`, `PinnedListView<T>` | `ManagedHandle` + RAII `GcPinned` view |
| [Dictionary](Dictionary.md) | `System/Dictionary.hpp` | `Dictionary<K, V>`, `Dictionary::Entry`, `Dictionary::ValueProxy` | `ManagedHandle` + subscript proxy |
| [HashSet, Queue & Stack](HashSet%20Queue%20Stack.md) | `System/Collections.hpp` | `HashSet<T>`, `Queue<T>`, `Stack<T>` | `ManagedHandle` generic collections |
| [Delegate & MulticastDelegate](Delegate%20&%20MulticastDelegate.md) | `System/Delegate.hpp` | `Delegate`, `MulticastDelegate` | `ManagedHandle` delegate wrappers |
| [Action, Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md) | `System/Delegate.hpp` | `ManagedCallback`, `EventSubscription` | Move-only RAII zero-JIT closure owners |
| [Enum](Enum.md) | `System/Enum.hpp` | `Enum` | Static reflection utility |
| [Nullable & Span](Nullable%20&%20Span.md) | `System/Nullable.hpp` | `Nullable<T>`, `NullableMono<T>`, `NullableCoreFX<T>`, `NullableLayout<T>`, `NullableView<T>`, `KeyValuePair<K,V>`, `Span<T>`, `ReadOnlySpan<T>` | ABI-aware value structs & views |
| [ModernTypes](ModernTypes.md) | `System/ModernTypes.hpp` | `TimeSpan`, `DateTime`, `DateTimeKind`, `Guid`, `Decimal`, `ValueTuple<Ts...>`, `NativeArray<T>`, `AsyncOperation`, `Task<T>` | Value structs + async `ManagedHandle`s |
| [Diagnostics & StackWalk](Diagnostics%20&%20StackWalk.md) | `System/Diagnostics.hpp` | `StackFrameInfo`, `FastStackWalk`, `StackTrace` | Managed stack walking utilities |
| [Math Suite](Math%20Suite.md) | `System/Math.hpp` | `Vector2`, `Vector3`, `Vector4`, `Quaternion`, `Color`, `Color32`, `Rect`, `Bounds`, `Matrix4x4` | Exact Unity math value structs |

---

## `namespace Sx` Ergonomic Aliases (`include.h` & `TypeMap.hpp`)

Including root `include.h` brings the following 22 aliases directly into `namespace Sx` (in addition to `Sx::ToIl2CppClass` exported by `TypeMap.hpp`):

| Alias in `namespace Sx` | Underlying Type | Documented In |
|---|---|---|
| `Sx::byte` | `uint8_t` | [Array & ByteArray](Array%20&%20ByteArray.md) |
| `Sx::String` | `Sx::System::String` | [String & SmallCStr](String%20&%20SmallCStr.md) |
| `Sx::Array<T>` | `Sx::System::Array<T>` | [Array & ByteArray](Array%20&%20ByteArray.md) |
| `Sx::ByteArray` | `Sx::System::ByteArray` (`Array<uint8_t>`) | [Array & ByteArray](Array%20&%20ByteArray.md) |
| `Sx::List<T>` | `Sx::System::List<T>` | [List](List.md) |
| `Sx::Dictionary<K, V>` | `Sx::System::Dictionary<K, V>` | [Dictionary](Dictionary.md) |
| `Sx::HashSet<T>` | `Sx::System::HashSet<T>` | [HashSet Queue Stack](HashSet%20Queue%20Stack.md) |
| `Sx::Queue<T>` | `Sx::System::Queue<T>` | [HashSet Queue Stack](HashSet%20Queue%20Stack.md) |
| `Sx::Stack<T>` | `Sx::System::Stack<T>` | [HashSet Queue Stack](HashSet%20Queue%20Stack.md) |
| `Sx::DateTime` | `Sx::System::DateTime` | [ModernTypes](ModernTypes.md) |
| `Sx::TimeSpan` | `Sx::System::TimeSpan` | [ModernTypes](ModernTypes.md) |
| `Sx::Guid` | `Sx::System::Guid` | [ModernTypes](ModernTypes.md) |
| `Sx::Decimal` | `Sx::System::Decimal` | [ModernTypes](ModernTypes.md) |
| `Sx::ValueTuple<Ts...>` | `Sx::System::ValueTuple<Ts...>` | [ModernTypes](ModernTypes.md) |
| `Sx::NativeArray<T>` | `Sx::System::NativeArray<T>` | [ModernTypes](ModernTypes.md) |
| `Sx::Task<T>` | `Sx::System::Task<T>` | [ModernTypes](ModernTypes.md) |
| `Sx::AsyncOperation` | `Sx::System::AsyncOperation` | [ModernTypes](ModernTypes.md) |
| `Sx::Delegate` | `Sx::System::Delegate` | [Delegate & MulticastDelegate](Delegate%20&%20MulticastDelegate.md) |
| `Sx::MulticastDelegate` | `Sx::System::MulticastDelegate` | [Delegate & MulticastDelegate](Delegate%20&%20MulticastDelegate.md) |
| `Sx::ManagedCallback` | `Sx::System::ManagedCallback` | [Action Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md) |
| `Sx::EventSubscription` | `Sx::System::EventSubscription` | [Action Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md) |
| `Sx::ManagedArg<T>` | `Sx::System::ManagedArg<T>` | [ManagedArg](ManagedArg.md) |
| `Sx::ToIl2CppClass<T>` | `Sx::System::ToIl2CppClass<T>` | [TypeMap](TypeMap.md) |

> [!TIP]
> **Modular Headers vs `include.h`**
> If you include only `system.h` instead of `include.h`, use the full `Sx::System::*` namespace (only `Sx::ToIl2CppClass` is hoisted into `namespace Sx` by `TypeMap.hpp`). All `Sx::System::*` names remain permanently valid alongside `include.h` aliases.

---

## Real-World C++20 Quick Tour: C#-Style Ergonomics + Delegates + GC Pinning

```cpp
#include "./SxIL2CPP_v2/include.h"

void ShowcaseSystemTypes(Sx::Object playerObj, Sx::Event onPacketEvent) {
    // 1. C#-style managed literals (all GC-collectible, zero permanent handle leaks)
    Sx::String greeting = "Hello, World!";
    Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> packets = {
        { "auth",    u8"token_payload" },
        { "metrics", u8"fps=120" },
    };
    packets["auth"] = u8"refreshed_token"; // ValueProxy write

    // 2. Extracting raw managed pointers for hooks, P/Invoke, or GcRoot
    Il2CppString* rawStr   = greeting.Raw();
    Il2CppObject* rawDict  = packets.Raw();
    Sx::Object    asObj    = packets.AsObject();
    Sx::GcRoot<Il2CppObject> persistedDict(rawDict);

    // 3. Pinning strings & lists safely across GC cycles
    auto pinnedTitle = Sx::String::NewPinned("BossHUD");      // Sx::GcRoot<Il2CppString>
    Sx::String tag   = Sx::String::Intern("MainCamera");      // Bounded intern cache

    Sx::List<Sx::String> names = { "Alpha", "Beta", "Gamma" };
    if (auto pinned = names.Pin()) {                          // PinnedListView<Sx::String>
        for (Sx::String item : pinned) {
            auto utf8 = item.ToSmallUtf8();                   // Zero-alloc SmallCStr<128>
            SX_LOG_INFO("Names", "%s", utf8.c_str());
        }
    }

    // 4. Interop with zero-JIT stateful delegates & RAII EventSubscription
    auto cb = Sx::ManagedCallback::CreateAction<Sx::String, Sx::ByteArray>(
        [&](Sx::String topic, Sx::ByteArray payload) {
            if (topic == "auth") { // Zero-alloc UTF-16 <-> UTF-8 comparison
                SX_LOG_INFO("Net", "Auth bytes: %zu", payload.Length());
            }
        });
    Sx::EventSubscription sub = Sx::EventSubscription::Subscribe(onPacketEvent, playerObj, std::move(cb));
}
```

---

> [!WARNING]
> **Golden Rules for System Types**
> 1. **Never persist raw `ManagedHandle`s across frames**: `String`, `Array`, `List`, `Dictionary`, `HashSet`, `Queue`, `Stack`, `Delegate`, `Task`, and `AsyncOperation` are non-owning pointers. Root them in `Sx::GcRoot<T>` or `Sx::GcPinned<T>` if stored beyond the current native call.
> 2. **Attach non-Unity threads**: Constructing managed objects (`New`, `NewTemp`, `{...}` literals) or invoking managed methods (`List::Add`, `Dictionary::Set`, `HashSet::Add`) requires the calling thread to be attached to IL2CPP (see [ThreadGuard](../02%20-%20Platform%20&%20Core/ThreadGuard.md) and [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md)).
> 3. **Never write raw managed pointers directly into `Array::operator[]` or `List::operator[]`**: Always use `.Set(index, val)` so writes pass through `Sx::GcWriteField` (see [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md)).

---

## Cross-References (XRefs)

- **Vault Home**: [00 - Home](../00%20-%20Home.md)
- **Foundational Concepts**: [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md), [C-Sharp Style Ergonomics](../01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md), [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md), [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md), [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md)
- **Core Layer Dependencies**: [Config & Umbrellas](../02%20-%20Platform%20&%20Core/Config%20&%20Umbrellas.md), [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md), [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md), [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md), [Marshal](../02%20-%20Platform%20&%20Core/Marshal.md), [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md), [Exports](../02%20-%20Platform%20&%20Core/Exports.md), [Initializer](../02%20-%20Platform%20&%20Core/Initializer.md), [ThreadGuard](../02%20-%20Platform%20&%20Core/ThreadGuard.md)
- **API Layer Integration**: [Class](../03%20-%20API%20&%20Reflection/Class.md), [Object](../03%20-%20API%20&%20Reflection/Object.md), [Field](../03%20-%20API%20&%20Reflection/Field.md), [Method](../03%20-%20API%20&%20Reflection/Method.md), [Event](../03%20-%20API%20&%20Reflection/Event.md), [Exception](../03%20-%20API%20&%20Reflection/Exception.md), [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md), [Type](../03%20-%20API%20&%20Reflection/Type.md)
- **Unity Layer Consumers**: [_Unity Engine MOC](../05%20-%20Unity%20Engine/_Unity%20Engine%20MOC.md), [UnityObject & UnityObjectPtr](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md), [Screen & CameraProjection](../05%20-%20Unity%20Engine/Screen%20&%20CameraProjection.md), [Coroutines](../05%20-%20Unity%20Engine/Coroutines.md), [TripleSnapshot & ObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md)
- **Recipes**: [Recipe - ESP & Aimbot Snapshot Pipeline](../08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md), [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md), [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)
