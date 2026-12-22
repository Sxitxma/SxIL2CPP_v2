---
title: HashSet Queue Stack
tags:
  - system
  - hashset
  - queue
  - stack
  - collections
aliases:
  - HashSet
  - Queue
  - Stack
  - Collections
  - Sx::HashSet
  - Sx::Queue
  - Sx::Stack
layer: system
header: include/SxIL2CPP/System/Collections.hpp
namespace: Sx::System
platforms: [windows, linux, android, ios]
---

# `HashSet<T>`, `Queue<T>` & `Stack<T>`

> [!NOTE]
> **Plain-English Overview**
> `Collections.hpp` provides three pointer-sized, trivially copyable `ManagedHandle` wrappers for ``System.Collections.Generic.HashSet`1<T>``, ``Queue`1<T>``, and ``Stack`1<T>`` (aliased as `Sx::HashSet<T>`, `Sx::Queue<T>`, and `Sx::Stack<T>` in `include.h`). All three feature **cross-assembly generic resolution** (Unity 2018–6000+ Mono & CoreFX), **lock-free per-class method caches**, **C#-style `{...}` initializers**, full [TypeMap](TypeMap.md) and [ManagedArg](ManagedArg.md) specializations (so they nest freely inside `Dictionary`, `List`, and `Array` literals!), and version-resilient `TryDequeue`/`TryPop`/`TryPeek`/`ForEach`.

---

> [!NOTE]
> **Memory, GC & ABI Guarantees**
> - **ABI**: `static_assert` verified for all three (`HashSet<T>`, `Queue<T>`, `Stack<T>`): `sizeof == sizeof(void*)`, `std::is_trivially_copyable_v`, and satisfies `Sx::ManagedHandle`.
> - **Cross-Assembly Generic Resolution (`Detail::GenericCollectionDefs`)**: ``HashSet`1``, ``Queue`1``, and ``Stack`1`` moved between `System.Core.dll`, `System.dll`, `mscorlib.dll`, `System.Collections.dll`, and `netstandard.dll` across Unity/Mono/CoreFX versions. `GenericCollectionDefs` probes `Corlib`, then those known assemblies, then falls back to scanning `Sx::Image::All()`, caching the resolved open `Il2CppClass*` atomically and clearing on `Sx::Shutdown()`.
> - **Lock-Free Per-Class Method Caches**: `HashSetMethodCache`, `QueueMethodCache`, and `StackMethodCache` each use a 128-slot seqlock-protected `PerClassMethodCache`, cleared automatically on `Sx::Shutdown()` via [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md).
> - **Layout-Independent `HashSet::ForEach`**: Avoids fragile Mono vs CoreFX internal `Slot`/`Entry` struct layouts! Uses a **single `CopyTo(T[])` call** (fast path), with an automatic **`GetEnumerator()` → `MoveNext()` / `get_Current()` / `Dispose()`** fallback (pinning the boxed enumerator in `Sx::GcRoot<Il2CppObject>` so GC cannot collect it mid-loop!).
> - **Unity 2018–6000+ `TryDequeue` / `TryPop` / `TryPeek`**: Calls native CoreFX `TryDequeue`/`TryPop`/`TryPeek` when present, and automatically falls back to `Count() > 0` + exception-safe `TryRuntimeInvoke` of `Dequeue`/`Pop`/`Peek` on older Mono/.NET 4.x runtimes!
> - **GC Lifetime**: All three are non-owning handles; wrap `.Raw()` in `Sx::GcRoot<Il2CppObject>` if kept across frames.

---

## Complete Class, Constructor & Method Reference

### 1. `Sx::System::HashSet<T>` (aliased as `Sx::HashSet<T>`)

| Member | Signature | Notes |
|---|---|---|
| Type alias | `using value_type = T;` | Element type |
| Constructors | `constexpr HashSet() noexcept = default`<br>`constexpr HashSet(std::nullptr_t) noexcept`<br>`constexpr explicit HashSet(Il2CppObject* raw) noexcept`<br>`constexpr explicit HashSet(Sx::Object obj) noexcept`<br>`HashSet(std::initializer_list<ManagedArg<T>> values)` | Braced list validates capacity (`CheckedManagedCapacity`) and calls `New(cap)` + `Add()` |
| Handle access | `Raw()`, `Valid()`, `explicit operator bool()`, `operator==`, `AsObject()` | Standard `ManagedHandle` API |
| `Count()` / `Empty()` | `[[nodiscard]] int32_t Count() const`<br>`[[nodiscard]] bool Empty() const` | Uses cached `get_Count()`, falling back to `_count`/`m_count` field offset |
| `Contains(const T&)` | `[[nodiscard]] bool Contains(const T& value) const` | Also has `U&&` overload via `ManagedArg<Sx::Object>` when `T == Sx::Object` |
| `Add(const T&)` | `bool Add(const T& value) const` | Returns `true` if newly inserted; also has `U&&` overload when `T == Sx::Object` |
| `Remove(const T&)` | `bool Remove(const T& value) const` | Returns `true` if removed; also has `U&&` overload when `T == Sx::Object` |
| `Clear()` | `void Clear() const` | Calls cached managed `Clear()` |
| `ForEach(Fn&& callback)` | `template <typename Fn> void ForEach(Fn&& callback) const` | Layout-independent (`CopyTo(T[])` fast path + `GetEnumerator()` fallback); return `false` from `bool`-returning callback to stop early |
| `New(int32_t capacity = 0)` | `[[nodiscard]] static HashSet<T> New(int32_t capacity = 0)` | Inflates ``HashSet`1<T>``, allocates, and invokes `.ctor(Int32)` or `.ctor()` |

---

### 2. `Sx::System::Queue<T>` (aliased as `Sx::Queue<T>`)

| Member | Signature | Notes |
|---|---|---|
| Type alias | `using value_type = T;` | Element type |
| Constructors | `constexpr Queue() noexcept = default`<br>`constexpr Queue(std::nullptr_t) noexcept`<br>`constexpr explicit Queue(Il2CppObject* raw) noexcept`<br>`constexpr explicit Queue(Sx::Object obj) noexcept`<br>`Queue(std::initializer_list<ManagedArg<T>> values)` | Enqueues items in initializer order (first element is dequeued first) |
| Handle access | `Raw()`, `Valid()`, `explicit operator bool()`, `operator==`, `AsObject()` | Standard `ManagedHandle` API |
| `Count()` / `Empty()` | `[[nodiscard]] int32_t Count() const`<br>`[[nodiscard]] bool Empty() const` | Uses cached `get_Count()`, falling back to `_size`/`m_size` field offset |
| `Enqueue(const T&)` | `void Enqueue(const T& value) const` | Also has `U&&` overload via `ManagedArg<Sx::Object>` when `T == Sx::Object` |
| `Dequeue()` | `[[nodiscard]] T Dequeue() const` | Null- & empty-safe (returns `T{}` if empty) |
| `TryDequeue(T& outValue)` | `[[nodiscard]] bool TryDequeue(T& outValue) const` | Uses `TryDequeue(out T)` on CoreFX or `Count() > 0` + `TryRuntimeInvoke(Dequeue)` on Mono |
| `Peek()` | `[[nodiscard]] T Peek() const` | Null- & empty-safe (returns `T{}` if empty) |
| `TryPeek(T& outValue)` | `[[nodiscard]] bool TryPeek(T& outValue) const` | Uses `TryPeek(out T)` on CoreFX or `Count() > 0` + `TryRuntimeInvoke(Peek)` on Mono |
| `Contains(const T&)` | `[[nodiscard]] bool Contains(const T& value) const` | Calls cached managed `Contains(T)` |
| `Clear()` | `void Clear() const` | Calls cached managed `Clear()` |
| `New(int32_t capacity = 0)` | `[[nodiscard]] static Queue<T> New(int32_t capacity = 0)` | Inflates ``Queue`1<T>``, allocates, and invokes `.ctor(Int32)` or `.ctor()` |

---

### 3. `Sx::System::Stack<T>` (aliased as `Sx::Stack<T>`)

| Member | Signature | Notes |
|---|---|---|
| Type alias | `using value_type = T;` | Element type |
| Constructors | `constexpr Stack() noexcept = default`<br>`constexpr Stack(std::nullptr_t) noexcept`<br>`constexpr explicit Stack(Il2CppObject* raw) noexcept`<br>`constexpr explicit Stack(Sx::Object obj) noexcept`<br>`Stack(std::initializer_list<ManagedArg<T>> values)` | Pushes items in initializer order (last element in `{1, 2, 3}` is on top!) |
| Handle access | `Raw()`, `Valid()`, `explicit operator bool()`, `operator==`, `AsObject()` | Standard `ManagedHandle` API |
| `Count()` / `Empty()` | `[[nodiscard]] int32_t Count() const`<br>`[[nodiscard]] bool Empty() const` | Uses cached `get_Count()`, falling back to `_size`/`m_size` field offset |
| `Push(const T&)` | `void Push(const T& value) const` | Also has `U&&` overload via `ManagedArg<Sx::Object>` when `T == Sx::Object` |
| `Pop()` | `[[nodiscard]] T Pop() const` | Null- & empty-safe (returns `T{}` if empty) |
| `TryPop(T& outValue)` | `[[nodiscard]] bool TryPop(T& outValue) const` | Uses `TryPop(out T)` on CoreFX or `Count() > 0` + `TryRuntimeInvoke(Pop)` on Mono |
| `Peek()` | `[[nodiscard]] T Peek() const` | Null- & empty-safe (returns `T{}` if empty) |
| `TryPeek(T& outValue)` | `[[nodiscard]] bool TryPeek(T& outValue) const` | Uses `TryPeek(out T)` on CoreFX or `Count() > 0` + `TryRuntimeInvoke(Peek)` on Mono |
| `Contains(const T&)` | `[[nodiscard]] bool Contains(const T& value) const` | Calls cached managed `Contains(T)` |
| `Clear()` | `void Clear() const` | Calls cached managed `Clear()` |
| `New(int32_t capacity = 0)` | `[[nodiscard]] static Stack<T> New(int32_t capacity = 0)` | Inflates ``Stack`1<T>``, allocates, and invokes `.ctor(Int32)` or `.ctor()` |

---

### 4. Seamless `TypeMapTraits` & `ManagedArg` Specializations

`Collections.hpp` automatically registers:
- `TypeMapTraits<HashSet<T>>`, `TypeMapTraits<Queue<T>>`, `TypeMapTraits<Stack<T>>`
- `ManagedArg<HashSet<T>>`, `ManagedArg<Queue<T>>`, `ManagedArg<Stack<T>>`

This enables arbitrary nesting like `Dictionary<String, HashSet<int32_t>>`, `List<Queue<String>>`, `Array<Stack<int32_t>>`, and `ManagedCallback::CreateAction<HashSet<String>>(...)`!

---

## Real-World C++20 Game RE/Modding Examples

### Example 1: Nested C#-Style Construction, Draining Queues & Stacks, and Inspecting Sets

```cpp
#include "./SxIL2CPP_v2/include.h"

void ManageGameCollections() {
    // 1. Nested Dictionary<String, HashSet<int32_t>> with braced literals
    Sx::Dictionary<Sx::String, Sx::HashSet<int32_t>> factionMembers = {
        { "guildA", { 1001, 1002, 1003 } },
        { "guildB", { 2001, 2002 } },
    };

    Sx::HashSet<int32_t> guildA = factionMembers["guildA"];
    guildA.Add(1004);
    guildA.ForEach([](int32_t uid) -> bool {
        SX_LOG_INFO("Guild", "Member UID: %d", uid);
        return true; // return false to break early
    });

    // 2. FIFO Queue<String>
    Sx::Queue<Sx::String> commandQueue = { "spawn", "buff", "teleport" };
    commandQueue.Enqueue("save");
    Sx::String nextCmd{};
    while (commandQueue.TryDequeue(nextCmd)) {
        SX_LOG_INFO("Cmd", "Exec: %s", nextCmd.ToSmallUtf8().c_str());
    }

    // 3. LIFO Stack<int32_t> (30 is pushed last -> popped first!)
    Sx::Stack<int32_t> uiScreenStack = { 10, 20, 30 };
    int32_t topScreen = 0;
    if (uiScreenStack.TryPeek(topScreen)) {
        SX_LOG_INFO("UI", "Active screen ID: %d", topScreen); // 30
    }
}
```

### Example 2: Pinning & Receiving a `HashSet<String>` in a `ManagedCallback`

```cpp
// Root a live HashSet across frames
Sx::GcRoot<Il2CppObject> g_AllowedUsers(Sx::HashSet<Sx::String>({ "Admin", "Mod" }).Raw());

// Interop directly with ManagedCallback::CreateAction<HashSet<String>>
auto onWhitelistSync = Sx::ManagedCallback::CreateAction<Sx::HashSet<Sx::String>>(
    [](Sx::HashSet<Sx::String> whitelist) {
        if (whitelist.Contains("Admin")) {
            SX_LOG_INFO("Auth", "Admin present (%d entries)", whitelist.Count());
        }
    });
```

---

> [!WARNING]
> **Pitfalls & Gotchas**
> - **AOT Generic Stripping**: Just like `List<T>` and `Dictionary<K, V>`, calling `HashSet<MyCustomStruct>::New()` requires that IL2CPP AOT-compiled `HashSet<MyCustomStruct>` (or shares reference codegen when `T` is a reference type like `String` or `Object`). Always check `.Valid()` on newly created handles!
> - **Stack initializer order**: `Sx::Stack<int32_t> s = { 1, 2, 3 };` pushes `1`, then `2`, then `3` — so `s.Peek()` / `s.Pop()` yields **`3`** (LIFO).
> - **Thread safety**: Managed `HashSet`, `Queue`, and `Stack` are not thread-safe for concurrent mutation. Always mutate from the Unity main thread (see [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md) and [ThreadGuard](../02%20-%20Platform%20&%20Core/ThreadGuard.md)).

> [!TIP]
> **Performance Tip**
> `HashSet::ForEach` allocates a single temporary `Array<T>` and invokes `CopyTo(T[])` once — avoiding N managed `MoveNext()`/`get_Current()` transitions across the native/managed boundary.

---

## Cross-References (XRefs)

- **System MOC**: [_System Types MOC](_System%20Types%20MOC.md)
- **Related System Types**: [TypeMap](TypeMap.md), [ManagedArg](ManagedArg.md), [Array & ByteArray](Array%20&%20ByteArray.md), [List](List.md), [Dictionary](Dictionary.md), [String & SmallCStr](String%20&%20SmallCStr.md), [Action Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md)
- **Core & GC**: [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md), [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md), [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md), [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md), [Marshal](../02%20-%20Platform%20&%20Core/Marshal.md), [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md)
- **API**: [Class](../03%20-%20API%20&%20Reflection/Class.md), [Image](../03%20-%20API%20&%20Reflection/Image.md), [Method](../03%20-%20API%20&%20Reflection/Method.md), [Field](../03%20-%20API%20&%20Reflection/Field.md), [Object](../03%20-%20API%20&%20Reflection/Object.md)
- **Concepts**: [C-Sharp Style Ergonomics](../01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md), [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md)
