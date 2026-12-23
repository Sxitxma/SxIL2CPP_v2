# GC Heap Object Scanner (`Sx::Inspector`)

`ObjectScanner` scans IL2CPP's garbage-collected heap (`FindHeapObjects`) or live strong/pinned GCHandles (`FindGCHandleObjects`) to find instances of any C# class or interface. Use it to locate pure C# singletons, managers, or data models (such as `InventoryManager` or `NetworkClient`) that do not inherit `UnityEngine.Object` and cannot be found through Unity scene APIs.

- **Include:** `#include "./SxIL2CPP_v2/inspector.h"` (or `#include "./SxIL2CPP_v2/include.h"`). Always enabled.
- **Header:** `include/SxIL2CPP/Inspector/ObjectScanner.hpp`

## Quick Examples

### 1. Find all live instances of a manager class (including subclasses)

```cpp
#include "./SxIL2CPP_v2/inspector.h"

void FindManagers() {
    Sx::Class cls = Sx::Image::AssemblyCSharp().Class("Game.InventoryManager");
    if (!cls) return;

    auto roots = Sx::Inspector::FindHeapObjects(cls.Raw(), /*includeSubclasses=*/true, /*maxResults=*/64);
    for (const auto& root : roots) {
        SX_LOG_INFO("Heap", "Found instance %p\n%s",
                    root.Get(), Sx::Inspector::DumpObject(root.Get()).c_str());
    }
}
```

### 2. Match one exact class only and cap results

```cpp
#include "./SxIL2CPP_v2/inspector.h"

Sx::GcRoot<Il2CppObject> FindFirstExactInstance(Sx::Class targetClass) {
    if (!targetClass) return {};

    auto roots = Sx::Inspector::FindHeapObjects(targetClass.Raw(), /*includeSubclasses=*/false, /*maxResults=*/1);
    return roots.empty() ? Sx::GcRoot<Il2CppObject>{} : std::move(roots.front());
}
```

### 3. Lightweight GCHandle scan without stopping the world (ImGui-friendly)

```cpp
#include "./SxIL2CPP_v2/inspector.h"

void ListRootedClients() {
    Sx::Class cls = Sx::Image::AssemblyCSharp().Class("Game.NetworkClient");
    if (!cls) return;

    // Walks strong/pinned GCHandles only — never stops Unity threads
    auto roots = Sx::Inspector::FindGCHandleObjects(cls.Raw(), /*includeSubclasses=*/true, /*maxResults=*/64);
    SX_LOG_INFO("Handles", "Found %zu rooted NetworkClient instance(s)", roots.size());
}
```

## Key APIs

| API | What it does |
| --- | --- |
| `Sx::Inspector::FindHeapObjects(Il2CppClass* klass, bool includeSubclasses = true, size_t maxResults = 4096)` | Stops the GC world briefly, walks BoehmGC `hblk` chunks via `il2cpp_gc_foreach_heap` (with automatic `il2cpp_gchandle_foreach_get_target` fallback), and returns `std::vector<Sx::GcRoot<Il2CppObject>>` |
| `Sx::Inspector::FindGCHandleObjects(Il2CppClass* klass, bool includeSubclasses = true, size_t maxResults = 4096)` | Walks live strong/pinned GCHandles via `il2cpp_gchandle_foreach_get_target` with **zero world-stop**; ideal for fast ImGui menu scans or runtimes without `il2cpp_gc_foreach_heap` |

## Good to Know

- `FindHeapObjects` pairs Unity BoehmGC `il2cpp_heap_chunk` `hblk` (4 KB) blocks to walk exact slot strides without probing interior fields or unzeroed free blocks, while holding `il2cpp_gc_disable` + `il2cpp_stop_gc_world` with zero allocations, locks, or IL2CPP calls during the stopped window.
- If `il2cpp_gc_foreach_heap` is absent or emits zero chunks, `FindHeapObjects` automatically falls back to `il2cpp_gchandle_foreach_get_target` (or returns an empty vector cleanly if both are missing).
- Because BoehmGC sweeps lazily, recently dead objects in unswept blocks can still appear in `FindHeapObjects` until the next reclaim — for `UnityEngine.Object` subclasses, check `m_CachedPtr != nullptr` (e.g. `Sx::Unity::UnityObject::IsAlive()`).
- Prefer `FindGCHandleObjects` in ImGui menus when you want a zero-world-stop scan of GC-rooted objects; run `FindHeapObjects` on demand (not every frame).
- Returned handles are strong RAII `GcRoot<Il2CppObject>` wrappers — let the vector go out of scope promptly so objects are not kept alive across scene unloads.

## See Also

- [ObjectInspector](ObjectInspector.md) — print all fields of the objects found on the heap
- [GcHandle](../core/GcHandle.md) — RAII `GcRoot` / `GcWeakRef` handles returned by the scanner
- [Class](../api/Class.md) — look up the `Il2CppClass*` you want to scan for
- [Object](../api/Object.md) — wrap `root.Get()` in `Sx::Object` for easy field and method access
- [Back to All Features](../../APIReference.md)
