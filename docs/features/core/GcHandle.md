# GC Handles & Write Barrier (`GcHandle`)

`GcHandle.hpp` provides move-only RAII wrappers (`Sx::GcRoot<T>`, `Sx::GcPinned<T>`, `Sx::GcWeakRef<T>`) to safely hold C# heap objects across frames, plus `Sx::GcWriteField` for GC-safe reference field writes. Use them anytime you store a managed object pointer outside a single call stack.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Core/GcHandle.hpp`

## Quick Examples

### 1. Keep a managed object alive across frames with `GcRoot<T>`

```cpp
#include "./SxIL2CPP_v2/core.h"

class SessionCache {
public:
    void SetPlayer(Il2CppObject* player) {
        player_.Reset(player); // Allocates a strong GC handle; frees any old one
    }

    Il2CppObject* Player() const {
        return player_.Get();
    }

private:
    Sx::GcRoot<Il2CppObject> player_;
};
```

### 2. Track an object weakly without blocking GC (`GcWeakRef<T>`)

```cpp
#include "./SxIL2CPP_v2/core.h"

void UseIfStillAlive(const Sx::GcWeakRef<Il2CppObject>& weakObj) {
    // Upgrade to a temporary strong GcRoot before using the pointer
    Sx::GcRoot<Il2CppObject> strong = weakObj.Lock();
    if (!strong) {
        return; // Object was already collected by the GC
    }
    Il2CppObject* raw = strong.Get();
    (void)raw;
}
```

### 3. Pin an array briefly and write reference fields safely

```cpp
#include "./SxIL2CPP_v2/core.h"

void PinAndAssign(Il2CppArray* buf, void* ownerObj, void** fieldSlot, Il2CppObject* newVal) {
    Sx::GcPinned<Il2CppArray> pinned(buf); // Prevents collection and relocation in this scope
    if (pinned) {
        // Safe to read raw array elements while `pinned` is alive
    }

    // Always use GcWriteField (or Field::Set / BoundField::Set) for reference fields
    Sx::GcWriteField(ownerObj, fieldSlot, newVal);
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::GcRoot<T>` | Move-only strong GC handle that prevents the GC from collecting `T*`. |
| `Sx::GcPinned<T>` | Move-only pinned GC handle that prevents both collection and memory relocation. |
| `Sx::GcWeakRef<T>` | Move-only weak GC handle that does not block collection; call `.Lock()` to get a temporary `GcRoot<T>`. |
| `Reset(obj)` / `Get()` / `Release()` | Replace or free the handle, fetch the current `T*`, or detach the raw `Il2CppGCHandle` (`uintptr_t`) without freeing. |
| `Handle()` / `Valid()` / `operator bool()` | Inspect the raw `Il2CppGCHandle` (`uintptr_t`) value or check whether the handle points to a live object (`IsAlive()` on `GcWeakRef`). |
| `Sx::GcWriteField(obj, fieldSlot, value)` | Assigns a reference field using `il2cpp_gc_wbarrier_set_field` when available (with direct-store fallback). |

## Good to Know

- `Handle()` and `Release()` use `Il2CppGCHandle` (`uintptr_t`), staying ABI-safe for both 32-bit Unity 2019–2022 handles and 64-bit pointer handles in Unity 6 (`6000.3+`).
- Passing `trackResurrection = true` to `GcWeakRef<T>` logs a warning and safely downgrades to `false`, avoiding BoehmGC `NotSupported` / `IL2CPP_NOT_IMPLEMENTED` aborts.
- Never cache a raw `Il2CppObject*`, `Sx::Object`, or `Sx::String` in a global or C++ heap struct without a `GcRoot<T>` or `GcWeakRef<T>` — IL2CPP's garbage collector cannot scan C++ heap memory.
- Keep `GcPinned<T>` scopes short; long-lived pinned objects hurt GC performance.
- Destroy or `.Reset()` all global GC handles before calling `Sx::Shutdown()`. For `UnityEngine.Object` subclasses, prefer [`UnityObjectPtr<T>`](../unity/UnityObject.md), which also checks native `m_CachedPtr` destruction.

## See Also

- [UnityObject](../unity/UnityObject.md)
- [String](../system/String.md)
- [List](../system/List.md)
- [Back to All Features](../../APIReference.md)
