---
title: ObjectScanner (Sx::Inspector)
tags:
  - inspector
  - tooling
  - gc-heap
  - scanner
  - gc-safe
aliases:
  - Sx::Inspector::FindHeapObjects
  - FindHeapObjects
layer: tooling
header: include/SxIL2CPP/Inspector/ObjectScanner.hpp
namespace: Sx::Inspector
toggle: Always enabled (modular inspector.h / SxIL2CPP::Inspector)
platforms:
  - windows
  - linux
  - android
  - ios
---

# ObjectScanner (`Sx::Inspector`)

## Plain-English Overview

`ObjectScanner` finds **every live managed instance of a class or interface directly on IL2CPP's BoehmGC heap** — including pure C# classes (such as `PlayerData`, `Inventory`, `NetworkClient`, `MatchState`, or singleton managers) that do **not** derive from `UnityEngine.Object` and therefore cannot be found via `Unity::GameObject::FindObjectsByType`.

Walking a live garbage-collected heap is notoriously fragile because BoehmGC allocates both managed objects and raw pointer-free `GC_malloc_atomic` byte buffers on the same heap. `FindHeapObjects()` solves this cleanly:
1. Pre-collects all matching `Il2CppClass*` pointers (including subclasses or interface implementers) into an open-addressed `FlatPtrSet`.
2. Disables BoehmGC across `[il2cpp_gc_foreach_heap .. GcRoot creation]` via an RAII `ScopedGcDisable` guard so matched instances cannot be swept before they are rooted.
3. Inside the heap callback, reads word-0 (`Il2CppObject::klass`) via `std::memcpy` and performs a **pointer-value hash lookup only — never dereferencing word-0** (completely safe on raw `GC_malloc_atomic` blocks!) and performing **zero managed or GCHandle allocations** inside the callback.
4. Roots every matched raw pointer into an RAII [`GcRoot<Il2CppObject>`](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) after the heap walk returns, then re-enables GC.

> [!NOTE]
> **Umbrella, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Inspector/ObjectScanner.hpp`
> - **Umbrellas:** `#include "./SxIL2CPP_v2/inspector.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **CMake Target:** `SxIL2CPP::Inspector`
> - **Toggle:** Always enabled (requires `Sx::Init()` and runtime export `il2cpp_gc_foreach_heap`)
> - **4-Platform Support:** Works on **Windows**, **Linux**, **Android** (Root/Non-Root), and **iOS** (JB/Non-JB) whenever the target IL2CPP runtime exports `il2cpp_gc_foreach_heap`. If `il2cpp_gc_foreach_heap` is stripped or absent on a build, `FindHeapObjects` logs a warning and returns an empty vector cleanly without crashing.

---

## Complete Function Reference

### `FindHeapObjects`

```cpp
namespace Sx::Inspector {

[[nodiscard]] std::vector<GcRoot<Il2CppObject>> FindHeapObjects(
    Il2CppClass* klass,
    bool         includeSubclasses = true,
    size_t       maxResults        = 4096);

} // namespace Sx::Inspector
```

| Parameter | Type | Default | Description |
|---|---|---|---|
| `klass` | `Il2CppClass*` | — | Target class or interface to match (e.g., `cls.Raw()` or `MyMirror::StaticClass().Raw()`). Returns empty vector if `nullptr`. |
| `includeSubclasses` | `bool` | `true` | When `true`, matches `klass` plus all loaded subclasses (via `il2cpp_class_is_subclass_of` / parent chain) or all classes implementing `klass` if `klass` is an interface (`il2cpp_class_is_assignable_from`). Uses `il2cpp_class_for_each` with automatic fallback to enumerating all loaded images. |
| `maxResults` | `size_t` | `4096` | Upper bound on returned instances (also pre-reserves internal match buffer so the heap callback performs zero reallocations). |

- **Return Value:** `std::vector<GcRoot<Il2CppObject>>` — move-only RAII strong GC roots keeping each found instance alive until the vector is destroyed. Access raw pointers with `root.Get()` or wrap into `Sx::Object(root.Get())` / `MyMirror(root.Get())`.

---

## Real-World C++20 Examples

### 1. Locating a Pure C# Singleton & Registering It in `DevBridge`

```cpp
#include "./SxIL2CPP_v2/include.h"

void FindAndInspectNetworkClients() {
    Sx::Class netClientCls = Sx::Domain::Current().FindClass("Game.Net.NetworkClient");
    if (!netClientCls.Valid()) return;

    // Works for non-UnityEngine.Object C# classes & interfaces!
    auto roots = Sx::Inspector::FindHeapObjects(netClientCls.Raw(), /*includeSubclasses=*/true, /*maxResults=*/64);
    SX_LOG_INFO("Scanner", "Found %zu live NetworkClient instances", roots.size());

    for (const auto& root : roots) {
        std::string dump = Sx::Inspector::DumpObject(root.Get());
        SX_LOG_INFO("Scanner", "%s", dump.c_str());

#if SX_ENABLE_DEVBRIDGE
        std::string handle = Sx::DevBridge::RegisterObject(root.Get());
        SX_LOG_INFO("Scanner", "Exposed in DevBridge as handle '%s'", handle.c_str());
#endif
    }
}
```

### 2. Scanning for an Obfuscated Interface Implementation

```cpp
#include "./SxIL2CPP_v2/include.h"

void DumpAllDamageables(Sx::Class iDamageableInterface) {
    // When klass is an interface and includeSubclasses == true, FindHeapObjects
    // matches every loaded class assignable to that interface!
    auto instances = Sx::Inspector::FindHeapObjects(iDamageableInterface.Raw(), true, 256);
    for (const auto& root : instances) {
        Sx::Object obj(root.Get());
        SX_LOG_INFO("Damageable", "Instance of %s @ %p",
                    obj.GetClass().FullName().c_str(), static_cast<void*>(obj.Raw()));
    }
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Run `FindHeapObjects` Inside a Per-Frame Render Loop**
> `il2cpp_gc_foreach_heap` walks the entire managed heap and temporarily suspends GC collection via `il2cpp_gc_disable`/`il2cpp_gc_enable`. Call it **on demand** (e.g., on scene load, hotkey, or DevBridge action), never every frame! For per-frame entity tracking, cache Unity objects in [UnityObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md) instead.

> [!WARNING]
> **Release `GcRoot` Vectors Promptly**
> Every `GcRoot<Il2CppObject>` returned holds a strong `GCHandle` preventing garbage collection. Do not store the returned vector indefinitely across scene unloads — inspect or copy the handles you need (converting long-lived references to [GcWeakRef](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) or [UnityObjectPtr](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md)) and let the vector go out of scope.

> [!TIP]
> **Prefer `GameObject::FindObjectsByType` for `UnityEngine.Object` Subclasses**
> For `MonoBehaviour` / `Component` subclasses, [Unity::GameObject::FindObjectsByType](../05%20-%20Unity%20Engine/Engine%20Facades.md) uses Unity's native instance list and excludes destroyed-but-uncollected managed shells (`m_CachedPtr == nullptr`). Use `FindHeapObjects` when targeting non-Unity C# classes, interfaces, or when Unity's own APIs are stripped.

---

## Cross-References (XRefs)

- **Companion Object Dumper:** [ObjectInspector](ObjectInspector.md)
- **GC Safety & Weak Caching:** [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) · [TripleSnapshot & ObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md) · [UnityObject & UnityObjectPtr](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md)
- **Live Debugging Integration:** [DevBridge](DevBridge.md) (`RegisterObject`) · [Watch & FieldWatcher](Watch%20&%20FieldWatcher.md)
- **Unity Alternative:** [Engine Facades](../05%20-%20Unity%20Engine/Engine%20Facades.md) (`GameObject::FindObjectsByType`)
- **Layer MOC:** [_Dumpers & Tooling MOC](_Dumpers%20&%20Tooling%20MOC.md)
