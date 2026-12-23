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
  - Sx::Inspector::FindGCHandleObjects
  - FindGCHandleObjects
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

`ObjectScanner` finds **live managed instances of a class or interface directly on IL2CPP's BoehmGC heap** (`FindHeapObjects`) or across **live strong/pinned GCHandles without stopping the GC world** (`FindGCHandleObjects`) — including pure C# classes (such as `PlayerData`, `Inventory`, `NetworkClient`, `MatchState`, or singleton managers) that do **not** derive from `UnityEngine.Object` and therefore cannot be found via `Unity::GameObject::FindObjectsByType`.

Walking Unity's BoehmGC heap safely requires honoring BoehmGC's exact `il2cpp_heap_chunk` ABI and world-stop locking discipline. `FindHeapObjects()` implements a hardened 6-stage pipeline:
1. **Two-Phase `PopulateValidClasses`:** Collects raw `Il2CppClass*` pointers inside `il2cpp_class_for_each` with **zero IL2CPP calls** (preventing reentrant metadata-lock / hash-map iterator invalidation), with `il2cpp_image_get_class` fallback, then filters with `ClassMatchesTarget` after the walk returns. Populates an open-addressed `FlatClassTable` (`Il2CppClass* -> {minInstanceSize, isVariableSize}`) plus `minObjectSize`/`maxObjectSize`/`hasVariableSizeTarget`.
2. **Pre-Allocation Before World-Stop:** Pre-reserves `rawMatches` to `effectiveMax` before touching GC state so zero `malloc`/`new`/`std::vector` growth occurs while threads are suspended.
3. **Strict Lock & World-Stop Ordering:** Wraps the scan and rooting window in RAII `ScopedGcDisable` (`il2cpp_gc_disable` -> `il2cpp_gc_enable`), and inside it wraps `il2cpp_gc_foreach_heap` in RAII `ScopedStopGcWorld` (`il2cpp_stop_gc_world` -> `il2cpp_start_gc_world`). Inside the stopped window, performs **zero heap allocations, zero locks, zero logging, and zero IL2CPP API calls**.
4. **BoehmGC `hblk`-Aware Chunk Scanner (`il2cpp_heap_chunk { void* start; uint32_t size; }`):** Uses a single-pass, O(1)-memory 1-chunk lookbehind state machine (`kHblkSize = 4096`) to reconstruct BoehmGC's `heapsections.c` emission pairs:
   - **Used small-object `hblk` pair** (`prev` 4 KB-aligned, `prev.size < 4096`, `curr.start == prev.start + prev.size`, `prev.size + curr.size == 4096`): walks **exact** `slotSize = prev.size` strides only — zero interior-field false positives (e.g., `Il2CppReflectionField::klass` at `+0x10`).
   - **Used large-object `hblk` pair** (`prev` 4 KB-aligned, followed by trailing slack completing a 4 KB multiple): inspects **offset 0 (`prev.start`) only** and skips trailing slack.
   - **Single unsplit 4 KB-multiple chunk:** Skips unzeroed **FREE `hblk`s** (unless a target class can be `>= 4096` bytes or is variable-sized String/Array, in which case only offset 0 is checked).
   - **Non-standard chunk fallback:** Steps by `il2cpp_allocation_granularity()` (default `2 * sizeof(void*)`), advancing by object size on match.
   - **Per-candidate safety:** Guards chunk reads with [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md) (`SafeMem::IsReadable`), reads word-0 (`klass`) via `std::memcpy` and matches by pointer value only (never dereferencing unknown pointers), and validates word-1 (`monitor` is `nullptr` or pointer-aligned, `>= 0x10000`, not in `validClasses`, and not pointing inside `[regionStart, regionEnd)`).
5. **Automatic GCHandle Fallback:** If `il2cpp_gc_foreach_heap` is absent or yields 0 chunks, falls back to `il2cpp_gchandle_foreach_get_target` **outside** `StopWorld` (while GC is still disabled).
6. **Deduplication & Rooting:** Sorts and deduplicates raw pointers, constructs RAII [`GcRoot<Il2CppObject>`](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) handles after `StartWorld` (while `GC_disable` is still active), then re-enables GC.

> [!NOTE]
> **Umbrella, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Inspector/ObjectScanner.hpp`
> - **Umbrellas:** `#include "./SxIL2CPP_v2/inspector.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **CMake Target:** `SxIL2CPP::Inspector`
> - **Toggle:** Always enabled (requires `Sx::Init()`; uses `il2cpp_gc_foreach_heap` + `il2cpp_stop_gc_world`/`il2cpp_start_gc_world` + `il2cpp_gchandle_foreach_get_target` fallback)
> - **4-Platform Support:** Works on **Windows**, **Linux**, **Android** (Root/Non-Root), and **iOS** (JB/Non-JB) across Unity 2019–6000.5 (`il2cpp_heap_chunk { void* start; uint32_t size; }` is ABI-identical on 32-bit and 64-bit). If neither `il2cpp_gc_foreach_heap` nor `il2cpp_gchandle_foreach_get_target` is exported, returns an empty vector cleanly without crashing.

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
| `includeSubclasses` | `bool` | `true` | When `true`, matches `klass` plus all loaded subclasses (via `il2cpp_class_is_subclass_of` / parent chain) or all classes implementing `klass` if `klass` is an interface (`il2cpp_class_is_assignable_from`). Uses two-phase `il2cpp_class_for_each` with automatic fallback to enumerating all loaded images. |
| `maxResults` | `size_t` | `4096` | Upper bound on returned instances (also pre-reserves internal match buffer before `StopWorld` so the heap callback performs zero reallocations). |

- **Return Value:** `std::vector<GcRoot<Il2CppObject>>` — deduplicated, move-only RAII strong GC roots keeping each found instance alive until the vector is destroyed. Access raw pointers with `root.Get()` or wrap into `Sx::Object(root.Get())` / `MyMirror(root.Get())`.

### `FindGCHandleObjects`

```cpp
namespace Sx::Inspector {

[[nodiscard]] std::vector<GcRoot<Il2CppObject>> FindGCHandleObjects(
    Il2CppClass* klass,
    bool         includeSubclasses = true,
    size_t       maxResults        = 4096);

} // namespace Sx::Inspector
```

- **Behavior:** Scans live strong (`HANDLE_NORMAL`) and pinned (`HANDLE_PINNED`) GCHandles via `il2cpp_gchandle_foreach_get_target` **without stopping the GC world** (still brackets scan + rooting under `ScopedGcDisable` and deduplicates matches).
- **When to use:** Ideal for lightweight, zero-world-stop scans from ImGui menus or runtimes where `il2cpp_gc_foreach_heap` is absent. Note that it only sees objects referenced by a strong/pinned GCHandle (a subset of the full GC heap).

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

### 2. Zero-World-Stop GCHandle Scan (ImGui-Friendly)

```cpp
#include "./SxIL2CPP_v2/include.h"

void ScanRootedObjectsFromMenu(Sx::Class targetCls) {
    if (!targetCls.Valid()) return;

    // Zero world-stop: inspects strong/pinned GCHandles via il2cpp_gchandle_foreach_get_target
    auto roots = Sx::Inspector::FindGCHandleObjects(targetCls.Raw(), /*includeSubclasses=*/true, /*maxResults=*/128);
    SX_LOG_INFO("Scanner", "Found %zu GCHandle-rooted instances", roots.size());
}
```

### 3. Scanning for an Obfuscated Interface Implementation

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
> `FindHeapObjects` briefly suspends Unity threads via `il2cpp_stop_gc_world`/`il2cpp_start_gc_world` and walks the managed heap under `il2cpp_gc_disable`. Call it **on demand** (e.g., on scene load, hotkey, or DevBridge action), never every frame! For zero-world-stop UI inspection of GC-rooted objects, use `FindGCHandleObjects`; for per-frame entity tracking, cache Unity objects in [UnityObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md).

> [!WARNING]
> **BoehmGC Lazy-Sweep Caveat (`UnityEngine.Object` `m_CachedPtr`)**
> BoehmGC sweeps partially-full small-object blocks lazily, so a recently-dead object in an unswept `hblk` can still retain its `klass` pointer until the next reclaim and show up in `FindHeapObjects`. For `UnityEngine.Object` subclasses, filter results with `Sx::Unity::UnityObject(root.Get()).IsAlive()` (`m_CachedPtr != nullptr`).

> [!WARNING]
> **Release `GcRoot` Vectors Promptly**
> Every `GcRoot<Il2CppObject>` returned holds a strong `GCHandle` preventing garbage collection. Do not store the returned vector indefinitely across scene unloads — inspect or copy the handles you need (converting long-lived references to [GcWeakRef](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) or [UnityObjectPtr](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md)) and let the vector go out of scope.

> [!TIP]
> **Prefer `GameObject::FindObjectsByType` for `UnityEngine.Object` Subclasses**
> For `MonoBehaviour` / `Component` subclasses, [Unity::GameObject::FindObjectsByType](../05%20-%20Unity%20Engine/Engine%20Facades.md) uses Unity's native instance list and excludes destroyed-but-uncollected managed shells (`m_CachedPtr == nullptr`). Use `FindHeapObjects` / `FindGCHandleObjects` when targeting non-Unity C# classes, interfaces, or when Unity's own APIs are stripped.

---

## Cross-References (XRefs)

- **Companion Object Dumper:** [ObjectInspector](ObjectInspector.md)
- **GC Safety & Weak Caching:** [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) · [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md) · [TripleSnapshot & ObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md) · [UnityObject & UnityObjectPtr](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md)
- **Live Debugging Integration:** [DevBridge](DevBridge.md) (`RegisterObject`) · [Watch & FieldWatcher](Watch%20&%20FieldWatcher.md)
- **Unity Alternative:** [Engine Facades](../05%20-%20Unity%20Engine/Engine%20Facades.md) (`GameObject::FindObjectsByType`)
- **Layer MOC:** [_Dumpers & Tooling MOC](_Dumpers%20&%20Tooling%20MOC.md)
