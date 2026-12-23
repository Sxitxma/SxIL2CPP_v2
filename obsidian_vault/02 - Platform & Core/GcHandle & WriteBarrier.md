---
title: GcHandle & WriteBarrier
tags:
  - api
  - layer/platform-core
  - core
  - gc
  - raii
aliases:
  - GcHandle.hpp
  - GcRoot
  - GcPinned
  - GcWeakRef
  - GcWriteField
layer: Platform & Core
header: include/SxIL2CPP/Core/GcHandle.hpp
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# GcHandle & WriteBarrier (`Core/GcHandle.hpp`)

## Plain-English Overview

Because [ManagedHandle](Types%20&%20Handles.md) wrappers are non-owning pointers, any managed heap object stored across frames, inside native heap containers (`std::vector`, `std::unordered_map`), or in globals must be registered with IL2CPP's GC handle table so the garbage collector knows whether to keep it alive, pin its address, or track when it gets collected.

`Core/GcHandle.hpp` provides three **move-only RAII handle wrappers** (`GcRoot<T>`, `GcPinned<T>`, `GcWeakRef<T>`) plus **`Sx::GcWriteField`**, the incremental/generational write barrier required whenever assigning a managed reference into a heap object's field slot.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Core/GcHandle.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx`
> - **Toggle:** Always-On
> - **4-Platform Support:** Uses `il2cpp_gchandle_new`, `il2cpp_gchandle_free`, `il2cpp_gchandle_get_target` (`REQ`), plus `il2cpp_gchandle_new_weakref` and `il2cpp_gc_wbarrier_set_field` (`OPT` with safe fallback) identically across Windows, Linux, Android, and iOS.

---

## Complete Function & Class Reference

### 1. `GcWriteField` (Incremental GC Write Barrier)

```cpp
void GcWriteField(void* obj, void** fieldSlot, void* value) noexcept;
```

- **Parameters:**
  - `obj`: Owning managed object (`Il2CppObject*` base pointer).
  - `fieldSlot`: Address of the reference-type field inside `obj` (`reinterpret_cast<void**>(base + offset)`).
  - `value`: New managed pointer value (or `nullptr`).
- **Behavior:** If `fieldSlot == nullptr`, does nothing. If `obj != nullptr && Sx::IsInitialized()` and `il2cpp_gc_wbarrier_set_field` is exported, calls `il2cpp_gc_wbarrier_set_field(obj, fieldSlot, value)` to notify Unity's incremental GC; otherwise writes `*fieldSlot = value` directly.

### 2. RAII GC Handle Classes (`GcRoot<T>`, `GcPinned<T>`, `GcWeakRef<T>`)

All three class templates default `T = Il2CppObject`, store only an `Il2CppGCHandle handle_ = 0u` (`uintptr_t`, defined in [Types & Handles](Types%20&%20Handles.md) — ABI-safe for both 32-bit `uint32_t` handles in Unity 2019–2022 and 64-bit `void*` pointer handles in Unity 6 `6000.3+`), are **non-copyable and move-only**, and automatically call `il2cpp_gchandle_free(handle_)` on destruction or `Reset()` (guarded by `Sx::IsInitialized()` so teardown after `Sx::Shutdown()` never crashes).

| Class | Underlying IL2CPP Call | Prevents GC Collection? | Prevents GC Relocation? | Extra Methods |
|---|---|---|---|---|
| `Sx::GcRoot<T>` | `il2cpp_gchandle_new(obj, false)` | **Yes** | No | `operator->()` |
| `Sx::GcPinned<T>` | `il2cpp_gchandle_new(obj, true)` | **Yes** | **Yes** | `operator->()` |
| `Sx::GcWeakRef<T>` | `il2cpp_gchandle_new_weakref(obj, false)` (returns `0` if export unavailable — never silently leaks a strong root; if `trackResurrection == true` is passed, logs `SX_LOG_WARN` and downgrades to `false` to prevent Unity BoehmGC `NotSupported`/`IL2CPP_NOT_IMPLEMENTED` aborts) | **No** | No | `Lock()` → `GcRoot<T>`, `IsAlive()` → `bool` |

#### Common Methods Across All Three Templates

| Method | Signature | Description |
|---|---|---|
| Constructors | `constexpr Handle() noexcept = default;`<br>`explicit GcRoot/GcPinned(T* obj) noexcept;`<br>`explicit GcWeakRef(T* obj, bool trackResurrection = false) noexcept;` | Default constructs an empty handle (`handle_ == 0`), or allocates a new GC handle for `obj` if non-null. |
| Move ops | `Handle(Handle&& other) noexcept;`<br>`Handle& operator=(Handle&& other) noexcept;` | Transfers ownership and zeroes `other.handle_`. Move-assignment frees the current handle first. |
| `Reset` | `void Reset(T* obj = nullptr) noexcept;` (plus `bool trackResurrection = false` on `GcWeakRef`) | Frees any existing handle; if `obj != nullptr`, allocates a fresh handle for `obj`. |
| `Release` | `Il2CppGCHandle Release() noexcept` | Relinquishes ownership and returns the raw `Il2CppGCHandle` (`uintptr_t`) without freeing it (caller takes responsibility for `il2cpp_gchandle_free`). |
| `Get` | `T* Get() const noexcept` | Resolves the current managed pointer via `il2cpp_gchandle_get_target(handle_)` (returns `nullptr` if empty or collected). |
| `Handle` | `Il2CppGCHandle Handle() const noexcept` | Returns the raw `Il2CppGCHandle` (`uintptr_t`, `0` if empty). |
| `Valid` | `bool Valid() const noexcept` | Returns `handle_ != 0u` (note: on `GcWeakRef`, `Valid()` can be `true` even after the target object has been collected!). |
| `operator bool` | `explicit operator bool() const noexcept` | Returns `Get() != nullptr` (on `GcWeakRef`, equivalent to `IsAlive()`). |

#### `GcWeakRef<T>`-Specific Methods

- **`GcRoot<T> Lock() const noexcept`**: Atomically promotes the weak reference to a temporary strong `GcRoot<T>` (empty if already collected). Always use `Lock()` before reading fields or invoking methods on a weakly cached object!
- **`bool IsAlive() const noexcept`**: Returns `Get() != nullptr`.

---

## Real-World Game RE/Modding Examples

### Example 1: Caching a Long-Lived Managed Callback & Weakly Tracking an Object

```cpp
#include "./SxIL2CPP_v2/include.h"

static Sx::GcRoot<Il2CppString>  g_cachedTag;
static Sx::GcWeakRef<Il2CppObject> g_lastTarget;

void RememberTagAndTarget(Il2CppObject* target) {
    // Keep a managed string alive across frames
    g_cachedTag.Reset(Sx::String::NewTemp("MarkedTarget").Raw());

    // Track target without preventing GC collection
    g_lastTarget.Reset(target);
}

void InspectTrackedTarget() {
    // Promote weak ref to strong root before touching it
    if (Sx::GcRoot<Il2CppObject> strong = g_lastTarget.Lock()) {
        Sx::Object obj(strong.Get());
        SX_LOG_INFO("Track", "Target alive: %s", obj.GetClass().Name().data());
    }
}
```

### Example 2: Pinning a Managed Byte Array for Native Buffer Access

```cpp
#include "./SxIL2CPP_v2/include.h"
#include <cstring>

bool CopyPacketPayload(Sx::ByteArray managedBuf, uint8_t* dst, size_t maxLen) {
    if (!managedBuf.Valid()) return false;

    Sx::GcPinned<Il2CppArray> pin(managedBuf.Raw());
    if (!pin) return false;

    const size_t n = (managedBuf.Length() < maxLen) ? managedBuf.Length() : maxLen;
    std::memcpy(dst, managedBuf.Data(), n);
    return true; // ~GcPinned() unpins automatically!
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Use `GcWeakRef<T>` Alone for `UnityEngine.Object` Subclasses**
> A destroyed Unity `GameObject` or `Component` can still have a live managed C# shell (`GcWeakRef::IsAlive() == true`) while its native C++ `m_CachedPtr` is already `nullptr`! Always use [`Sx::Unity::UnityObjectPtr<T>`](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md) or [`UnityObjectCache<T>`](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md) for Unity objects.

> [!WARNING]
> **Check `bool(weakRef)` vs `weakRef.Valid()`**
> On `GcWeakRef<T>`, `Valid()` only checks whether the GCHandle slot is non-zero (`handle_ != 0`). Always test `if (auto strong = weak.Lock())` or `if (weak)` (`operator bool()` / `IsAlive()`) to check if the managed object is still alive.

> [!WARNING]
> **Unity 6 (`6000.3+`) 64-Bit Handle Width & BoehmGC `trackResurrection`**
> - Never truncate `Handle()` or `Release()` to `uint32_t` — Unity 6 (`6000.3+`) changed `Il2CppGCHandle` from `uint32_t` to `void*` (a 64-bit pointer on x64/ARM64). Always preserve the full `Il2CppGCHandle` (`uintptr_t`).
> - On IL2CPP BoehmGC, `il2cpp_gchandle_new_weakref(obj, true)` triggers `NotSupported` / `IL2CPP_NOT_IMPLEMENTED` on allocation/free; `GcWeakRef` logs a warning and downgrades `trackResurrection = true` to `false`.
> - Creating GC handles (`il2cpp_gchandle_new` -> `GC_MALLOC_UNCOLLECTABLE`) on an unattached native thread while GC is enabled can trigger a BoehmGC collection abort (`Collecting from unknown thread`); attach via [ThreadGuard](ThreadGuard.md) or create handles on a Unity thread.

> [!TIP]
> **Keep `GcPinned<T>` Scopes Short**
> Holding pinned handles for long periods fragments BDWGC's heap. Pin only for the duration of a buffer copy or native C API call, then let the scope destroy the `GcPinned<T>`.

---

## Cross-References (XRefs)

- **Built On:** [Types & Handles](Types%20&%20Handles.md) · [Exports](Exports.md) · [Initializer](Initializer.md)
- **Used Directly By:** [Marshal](Marshal.md) · [Bindings & BindingSet](Bindings%20&%20BindingSet.md) · [List](../04%20-%20System%20Types/List.md) (`List::Pin()`) · [UnityObject & UnityObjectPtr](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md) · [Action Func & ManagedCallback](../04%20-%20System%20Types/Action%20Func%20&%20ManagedCallback.md)
- **Concepts:** [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md)
