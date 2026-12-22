# GC Heap Object Scanner (`Sx::Inspector`)

`ObjectScanner` scans IL2CPP's garbage-collected heap to find live instances of any C# class or interface. Use it to locate pure C# singletons, managers, or data models (such as `InventoryManager` or `NetworkClient`) that do not inherit `UnityEngine.Object` and cannot be found through Unity scene APIs.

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

## Key APIs

| API | What it does |
| --- | --- |
| `Sx::Inspector::FindHeapObjects(Il2CppClass* klass, bool includeSubclasses = true, size_t maxResults = 4096)` | Walks IL2CPP's GC heap via `il2cpp_gc_foreach_heap` and returns `std::vector<Sx::GcRoot<Il2CppObject>>` for live matching instances |

## Good to Know

- Returned handles are strong RAII `GcRoot<Il2CppObject>` wrappers, so let the vector go out of scope once you finish using them to avoid pinning objects across scene unloads.
- Performs zero managed or GC-handle allocations inside the heap-walk callback itself, making the scan safe against BoehmGC locks.
- If the game binary does not export `il2cpp_gc_foreach_heap`, `FindHeapObjects` safely returns an empty vector instead of crashing.

## See Also

- [ObjectInspector](ObjectInspector.md) — print all fields of the objects found on the heap
- [Class](../api/Class.md) — look up the `Il2CppClass*` you want to scan for
- [Object](../api/Object.md) — wrap `root.Get()` in `Sx::Object` for easy field and method access
- [Back to All Features](../../APIReference.md)
