---
title: ManagedHandle & GC Safety
tags:
  - concept
  - gc
  - memory-safety
  - handles
aliases:
  - GC Safety
  - ManagedHandle Concept
  - Write Barriers
layer: Concepts
header: include/SxIL2CPP/Core/Types.hpp
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# ManagedHandle & GC Safety

Every managed heap wrapper in `SxIL2CPP_v2` — `Sx::Object`, `Sx::Exception`, `Sx::String`, `Sx::Array<T>`, `Sx::List<T>`, `Sx::Dictionary<K, V>`, `Sx::Delegate`, `Sx::Unity::UnityObject`, and user-defined `Sx::Mirror` subclasses — follows one unified contract: the **`Sx::ManagedHandle` concept**.

Understanding the boundary between **non-owning handles** and **GC-tracked roots** is the single most important habit for writing crash-free, leak-free IL2CPP mods.

---

## 1. The `Sx::ManagedHandle` Invariant

Defined in `include/SxIL2CPP/Core/Types.hpp` (see [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md)):

```cpp
struct ManagedHandleTag {
    constexpr bool operator==(const ManagedHandleTag&) const noexcept = default;
};

template <typename T>
concept ManagedHandle =
    std::is_base_of_v<ManagedHandleTag, std::remove_cvref_t<T>> &&
    std::is_trivially_copyable_v<std::remove_cvref_t<T>> &&
    sizeof(std::remove_cvref_t<T>) == sizeof(void*) &&
    requires(const std::remove_cvref_t<T>& h) { h.Raw(); };
```

### Why These Four Constraints Matter

1. **Zero ABI Overhead (`sizeof(T) == sizeof(void*)` + trivially copyable):** A `ManagedHandle` passes in a single register (`RCX`/`RDI`/`X0`), just like a raw `Il2CppObject*`. You can pass `Sx::String` or a `Sx::Mirror` subclass directly across `BoundMethod::CallDirect` or inside a `std::memcpy`-copied managed array slot without paying constructor/destructor costs.
2. **Non-Owning by Design:** Copying a `ManagedHandle` never calls `il2cpp_gchandle_new`, and destroying one never calls `il2cpp_gchandle_free`. Temporary handles inside a single frame or call stack have **zero GC handle table pressure** and **zero leak risk**.
3. **Automatic Detection by Reflection & Marshaling:** `Sx::Detail::MarshalRuntimeArg`, `MarshalDirectArg`, `BoundField<T>::Get/Set`, and `Sx::Debug::VerifyDirectCallAbi` all branch on `if constexpr (ManagedHandle<T>)` to unwrap `.Raw()`, apply write barriers, and validate ABI layout automatically.

---

## 2. When a Handle Is Safe vs. When It Can Dangle

IL2CPP uses **Boehm-Demers-Weiser (BDWGC)** (and incremental GC in modern Unity 2019+). While BDWGC conservatively scans the **current attached thread's C++ stack and CPU registers**, it **does NOT scan**:

- Native `malloc` / `new` / `std::vector` / `std::unordered_map` heap allocations.
- Arbitrary global or `static` C++ variables outside IL2CPP's registered static roots.
- Native threads that are not attached to the IL2CPP domain.

```mermaid
flowchart LR
    Local["Local ManagedHandle on attached thread stack"] -->|"Safe for current call/frame"| OK["Scanned by BDWGC stack scan"]
    Heap["Stored in global, static, std::vector, or across frames"] -->|"DANGER: invisible to GC!"| UAF["Collectable -> Dangling Pointer / Crash"]
    Heap -->|"Wrap in RAII handle"| Safe["GcRoot<T> / GcWeakRef<T> / UnityObjectPtr<T>"]
```

### Rule of Thumb: Choosing the Right Lifetime Wrapper

| Scenario | Recommended Type | Prevents GC? | Prevents Move? | Reference |
|---|---|---|---|---|
| Local variable during one frame / hook | `ManagedHandle` (`Sx::Object`, `Sx::String`, `Sx::Mirror`) | Stack-scanned only | No | [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md) |
| Long-lived non-Unity managed object (`List`, `String`, `Delegate`) | `Sx::GcRoot<T>` | **Yes** (strong root) | No | [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) |
| Passing buffer pointer to native API / long-lived raw element span | `Sx::GcPinned<T>` | **Yes** | **Yes** | [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) |
| Caching non-Unity objects without extending lifetime | `Sx::GcWeakRef<T>` | No (promotes via `Lock()`) | No | [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) |
| Caching `UnityEngine.Object` (`GameObject`, `Component`, `Player`) | `Sx::Unity::UnityObjectPtr<T>` or `UnityObjectCache<T>` | No (checks GC **and** `m_CachedPtr`) | No | [UnityObject & UnityObjectPtr](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md), [TripleSnapshot & ObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md) |

> [!WARNING]
> **Never Store Strong `GcRoot` Handles to Scene `UnityEngine.Object`s**
> Unity destroys native C++ engine objects on scene transitions by zeroing `m_CachedPtr` while leaving the managed shell alive until GC runs. Holding a strong `GcRoot` on a destroyed `Component` leaks the managed wrapper and tricks naive null checks. Always use [`UnityObjectPtr<T>`](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md) or [`UnityObjectCache<T>`](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md) for Unity objects!

---

## 3. Temporary Allocations & Call-Scoped Rooting (`MarshalScope`)

Whenever you pass a C++ string literal (`"Hello"`) or `std::string_view` to `BoundMethod::Invoke` or `CallDirect`, SxIL2CPP must allocate a temporary `Il2CppString*` on the managed heap before calling the target function.

If a method takes **two or more** string arguments:
1. Allocating the second `Il2CppString*` can trigger an incremental GC cycle.
2. Without rooting, the first temporary `Il2CppString*` could be collected before the target method even starts!

`Sx::Detail::MarshalScope<N>` (see [Marshal](../02%20-%20Platform%20&%20Core/Marshal.md)) solves this automatically:
- At compile time, `BoundMethod` counts string-like parameters via a fold expression (`kStrCount`).
- When `kStrCount == 0`, `MarshalScope<0>` is a **zero-overhead empty struct**.
- When `kStrCount > 0`, `MarshalScope<kStrCount>` stores a fixed stack `std::array<GcRoot<Il2CppString>, kStrCount>`, keeping every temporary string rooted for the exact duration of the call and releasing all handles automatically on return.

---

## 4. Incremental GC & Write Barriers (`GcWriteField`)

Unity's **Incremental Garbage Collector** tracks pointers from already-marked (black) heap objects to newly allocated (white) heap objects using a **write barrier**.

If you overwrite a reference-type field inside a managed object using raw pointer assignment (`*(void**)(obj + offset) = newString;`), the incremental GC can miss the new edge, collect `newString` while `obj` still points to it, and crash several seconds later with heap corruption.

Always route reference-field writes through:
- **`Sx::GcWriteField(obj, fieldSlot, value)`** (see [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md)), which invokes `il2cpp_gc_wbarrier_set_field` whenever exported (and safely falls back to `*fieldSlot = value`).
- Or higher-level APIs that automatically call `GcWriteField` for every reference / pointer / `ManagedHandle` / string write:
  - `Sx::BoundField<T>::Set(...)` ([Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md))
  - `Sx::Field::Set(...)` ([Field](../03%20-%20API%20&%20Reflection/Field.md))
  - `SX_MIRROR_FIELD` setters ([Mirror](../03%20-%20API%20&%20Reflection/Mirror.md))
  - `Sx::Array<T>::Set(...)` & `Sx::List<T>` mutations ([Array & ByteArray](../04%20-%20System%20Types/Array%20&%20ByteArray.md), [List](../04%20-%20System%20Types/List.md))

```cpp
// Safe reference field write:
Sx::GcRoot<Il2CppString> keptName = Sx::String::NewPinned("Boss_Phase2");
// BoundField<Sx::String>::Set automatically invokes Sx::GcWriteField!
playerDisplayNameField.Set(playerObj, Sx::String(keptName.Get()));

// Unsafe raw pointer write — NEVER do this for reference fields:
// *reinterpret_cast<Il2CppString**>(rawBytes + nameOffset) = Sx::String::NewTemp("Boss").Raw();
```

---

## 5. `List::Pin()` & Raw Backing Buffers

When iterating a `Sx::List<T>` or `Sx::Array<T>` in a tight loop, a concurrent GC or list resize could collect or relocate the backing `T[]` array if you only hold an unrooted raw pointer.
- `Sx::List<T>::Pin()` returns an RAII pin guard holding a `GcPinned<Il2CppArray>` on `_items` alongside the exact element count (`_size`), giving you a safe `std::span<T>` for the scope of the guard.
- Release `GcPinned<T>` handles as soon as the scope ends — long-lived pinned objects fragment the GC heap.

---

## 6. Shutdown Ordering & Avoiding Dangling `GcHandleFree`

During `Sx::Shutdown()` (see [Initializer](../02%20-%20Platform%20&%20Core/Initializer.md) and [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md)):
1. `Sx::Dispatcher::Shutdown()` unblocks pending `RunSync` callers.
2. `Sx::RunShutdownHooks()` runs all registered teardown hooks in **LIFO order** **while `Sx::IsInitialized()` is still `true`**.
3. Only *after* shutdown hooks finish does `Shutdown()` clear `g_initialized`, `RuntimeLayout`, and `Exports`.

This guarantees that subsystems and user caches storing `GcRoot<T>`, `GcPinned<T>`, or `GcWeakRef<T>` can release their GC handles cleanly via `il2cpp_gchandle_free` before the runtime export table is wiped.

> [!TIP]
> **Best Practice for Global `GcRoot` / `GcWeakRef` Objects**
> Register a cleanup callback with `Sx::RegisterShutdownHook` ([CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md)) to call `.Reset()` on any global or static `GcRoot`/`GcPinned`/`GcWeakRef` containers so they release cleanly on `Sx::Shutdown()` rather than waiting for DLL unload after IL2CPP has already torn down.

---

## Cross-References (XRefs)

- **Core Types & Lifetimes:** [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md) · [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [Marshal](../02%20-%20Platform%20&%20Core/Marshal.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) · [Initializer](../02%20-%20Platform%20&%20Core/Initializer.md)
- **Managed Wrappers:** [Object](../03%20-%20API%20&%20Reflection/Object.md) · [String & SmallCStr](../04%20-%20System%20Types/String%20&%20SmallCStr.md) · [Array & ByteArray](../04%20-%20System%20Types/Array%20&%20ByteArray.md) · [List](../04%20-%20System%20Types/List.md) · [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md)
- **Unity Object Lifetimes:** [UnityObject & UnityObjectPtr](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md) · [TripleSnapshot & ObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md)
- **Related Concepts:** [C-Sharp Style Ergonomics](C-Sharp%20Style%20Ergonomics.md) · [Threading & Main-Thread Dispatch](Threading%20&%20Main-Thread%20Dispatch.md)
