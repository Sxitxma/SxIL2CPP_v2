---
title: "TripleSnapshot & ObjectCache"
tags:
  - sxil2cpp
  - unity-engine
  - concurrency
  - wait-free
  - esp
aliases:
  - TripleSnapshot
  - UnityObjectCache
  - Snapshot.hpp
layer: "05 - Unity Engine"
header: "include/SxIL2CPP/Unity/Snapshot.hpp"
namespace: "Sx::Unity"
toggle: "Always On (SxIL2CPP_Core)"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# `TripleSnapshot<T>` & `UnityObjectCache<T>`

> [!NOTE]
> **Plain-English Overview**
> `include/SxIL2CPP/Unity/Snapshot.hpp` solves the two hardest engineering problems in real-time Unity mods and ESP overlays:
> 1. **`TripleSnapshot<T>`** — A strictly **O(1) wait-free SPSC (Single-Producer, Single-Consumer) triple buffer** designed to hand off frame snapshots (camera matrices, entity coordinates, bone skeletons, HUD telemetry) from the Unity main thread to a DX11/DX12/Vulkan/GLES/Metal ImGui render thread at 1000+ FPS with **zero mutexes, zero CAS retry loops, zero allocations on `Read()`/`Publish()`, and zero IL2CPP calls on the render thread**.
> 2. **`UnityObjectCache<T>`** — A **self-compacting weak handle container** holding `UnityObjectPtr<T>`. It caches discovered entities across frames without ever leaking across scene unloads or dereferencing destroyed native Unity objects; `ForEachAlive()` promotes each live object to a temporary strong `GcRoot` and compacts away dead entries in a single linear pass.

> [!NOTE]
> **4-Platform & Unity 2018–6000+ Compatibility**
> - **Unity 2018 – Unity 6 (6000+):** `TripleSnapshot<T>` is pure standard C++20 (`<atomic>`, `<array>`) with zero Unity version coupling. `UnityObjectCache<T>` inherits full Unity 2018–6000+ liveness safety from [`UnityObjectPtr<T>`](UnityObject%20&%20UnityObjectPtr.md).
> - **Non-JB iOS (Titanox 6-Hook Budget):** Zero hooks, zero syscalls. `TripleSnapshot<T>` uses single-instruction `std::atomic<uint8_t>::exchange` (ARM64 `SWPALB` / `LDAXRB`+`STLXRB`), making it ideal for Metal `CAMetalDrawable` overlays on jailed iOS.
> - **Android Non-Root & BlueStacks:** Wait-free memory synchronization (`memory_order_acq_rel` / `acquire` / `release`) guarantees proper visibility on weakly-ordered ARM64/ARM32 mobile CPUs as well as x86/x86_64 BlueStacks emulators, with zero root permissions required.
> - **Header-Only Templates:** Both `TripleSnapshot<T>` and `UnityObjectCache<T>` are header-only templates in `include/SxIL2CPP/Unity/Snapshot.hpp` (included by `unity.h`).

---

## How `TripleSnapshot<T>` Maintains Wait-Free Invariants

`TripleSnapshot<T>` stores three slots `buf_[0..2]` and packs `{readyIdx (bits 0..1), dirtyBit (bit 2)}` into a single `std::atomic<uint8_t> state_` (`kIdxMask = 0x03u`, `kDirtyBit = 0x04u`).

**Core Invariant:** At every instant, `{readIdx_, state_ & 0x03, writeIdx_}` is a permutation of `{0, 1, 2}`:
- **Producer (`Publish()`):** Atomically swaps `writeIdx_ | kDirtyBit` into `state_` via `exchange(..., memory_order_acq_rel)` and receives the previously unconsumed/spare index as its new `writeIdx_`, then increments `generation_`. Because `std::atomic::exchange` never retries, the producer can never block the Unity main thread even if the render thread is paused.
- **Consumer (`Read()`):** Checks `kDirtyBit` with a relaxed load; if set, atomically swaps `readIdx_` (with `dirty = 0`) into `state_` via `exchange(..., memory_order_acq_rel)` and takes ownership of the newly published slot. The returned `const T&` remains 100% immutable until the consumer's next `Read()`.

---

## Complete API Reference

### `Sx::Unity::TripleSnapshot<T>`

Non-copyable, non-movable (`delete`d copy/move constructors and assignment operators).

| Method | Threading Contract | Description |
| --- | --- | --- |
| `TripleSnapshot() = default` | Construction | Default-constructs all 3 internal slots (`readIdx_=0`, `ready=1`, `writeIdx_=2`). |
| `explicit TripleSnapshot(const T& initialValue)` | Construction | Initializes all 3 internal slots to `initialValue`. |
| `T& WriteSlot() noexcept` | **Producer only** | Returns mutable reference to the inactive back-buffer slot. Call `.clear()` on internal `std::vector`s inside `T` to reuse heap capacity with zero per-frame allocations! |
| `void Publish() noexcept` | **Producer only** | Atomically publishes `WriteSlot()` and rotates to the spare slot (`O(1)` wait-free). Increments `Generation()`. |
| `void PublishValue(const T& value)` | **Producer only** | Assigns `value` into `WriteSlot()` and calls `Publish()`. |
| `void PublishValue(T&& value)` | **Producer only** | Move-assigns `value` into `WriteSlot()` and calls `Publish()`. |
| `const T& Read() noexcept` | **Consumer only** | If a newer snapshot exists, atomically swaps to it and returns a stable `const T&` valid until the next `Read()`. |
| `const T& Peek() const noexcept` | **Consumer only** | Inspects the currently held read slot without swapping. |
| `bool HasNew() const noexcept` | **Any thread** | Returns `true` if a newer snapshot is waiting to be consumed. |
| `uint64_t Generation() const noexcept` | **Any thread** | Monotonically increasing count of completed `Publish()` calls. |

---

### `Sx::Unity::UnityObjectCache<T = UnityObject>`

Move-only (copy deleted, move defaulted). Internally stores `std::vector<UnityObjectPtr<T>>`.

| Method | Description |
| --- | --- |
| `UnityObjectCache() noexcept = default` | Constructs an empty cache. |
| `bool Add(T obj)` | Checks `UnityObject(obj.Raw()).IsAlive()`; if alive, appends `UnityObjectPtr<T>(obj)` and returns `true`. Ignores null/dead handles (`false`). |
| `void Clear() noexcept` | Releases all weak GC handles immediately (recommended on `OnSceneUnloaded`). |
| `void Reserve(size_t capacity)` | Pre-allocates underlying vector capacity. |
| `size_t PruneDead() noexcept` | Removes all GC-collected or Unity-destroyed entries in one linear compaction pass; returns the number of pruned entries. |
| `template <typename Fn> void ForEachAlive(Fn&& fn)` | Single-pass iteration + compaction: calls `LockAlive()` on every entry, removes dead slots in-place, and invokes `fn` while each entry is strongly rooted via `LockedUnityObject<T>`. Supports callbacks taking either `T` or `const LockedUnityObject<T>&`, returning either `void` or `bool` (`false` stops early while preserving unvisited tail entries!). |
| `size_t AliveCount() const noexcept` | Counts entries where `entry.IsAlive()` is `true` without mutating the container. |
| `size_t Size() const noexcept` | Total tracked entries (including not-yet-pruned dead entries). |
| `bool Empty() const noexcept` | Returns `entries_.empty()`. |
| `std::span<const UnityObjectPtr<T>> Entries() const noexcept` | Read-only view over internal `UnityObjectPtr<T>` storage. |

---

## Real-World C++20 Examples

### 1. Zero-Allocation ESP Frame Pipeline (Main Thread → ImGui Render Thread)

```cpp
#include "./SxIL2CPP_v2/unity.h"

struct ActorSnap {
    Sx::Unity::Vector3 feetPos;
    Sx::Unity::Vector3 headPos;
    Sx::Unity::Bounds  bounds;
    bool               isEnemy;
};

struct RenderFrame {
    Sx::Unity::CameraProjection proj{};
    std::vector<ActorSnap>      actors;
};

static Sx::Unity::TripleSnapshot<RenderFrame>               g_snap;
static Sx::Unity::UnityObjectCache<Sx::Unity::GameObject>   g_actorCache;

// Called on Unity Main Thread (Sx::Unity::Lifecycle::OnLateUpdate)
void ProduceFrame() {
    RenderFrame& dst = g_snap.WriteSlot();
    dst.actors.clear(); // Reuses vector capacity — ZERO heap allocations!

    auto cam = Sx::Unity::Camera::Main();
    dst.proj = cam.CaptureProjection(/*originTopLeft=*/true, Sx::Unity::Screen::ScaleFactor());

    // Compacts dead actors & roots each live actor during extraction
    g_actorCache.ForEachAlive([&](Sx::Unity::GameObject go) {
        if (!go.ActiveInHierarchy()) return;
        auto pos = go.GetTransform().Position();
        dst.actors.push_back(ActorSnap{
            pos,
            pos + Sx::Unity::Vector3{0.0f, 1.75f, 0.0f},
            Sx::System::Bounds{pos + Sx::Unity::Vector3{0.0f, 0.9f, 0.0f},
                               Sx::Unity::Vector3{0.7f, 1.8f, 0.7f}},
            true
        });
    });

    g_snap.Publish();
}

// Called on DX11 / Vulkan / GLES / Metal Render Thread (ZERO IL2CPP calls!)
void RenderOverlay() {
    const RenderFrame& frame = g_snap.Read();
    if (!frame.proj.valid) return;

    for (const ActorSnap& a : frame.actors) {
        Sx::Unity::Rect box{};
        if (frame.proj.WorldBoundsToScreenRect(a.bounds, box)) {
            // Draw ImGui 2D bounding box at (box.x, box.y, box.width, box.height)
        }
    }
}
```

### 2. Early-Exit Nearest-Target Query with `ForEachAlive`

```cpp
Sx::Unity::GameObject FindFirstVisibleEnemy() {
    Sx::Unity::GameObject found{};
    g_actorCache.ForEachAlive([&](Sx::Unity::GameObject go) -> bool {
        if (go.ActiveInHierarchy()) {
            found = go;
            return false; // Stop early — unvisited tail entries remain preserved!
        }
        return true;
    });
    return found;
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Store Managed Pointers (`Il2CppObject*`, `GameObject`, `System::String`) Inside `TripleSnapshot<T>`**
> `TripleSnapshot<T>` is read on a non-Unity render thread that is **not** attached to the IL2CPP GC and cannot safely read Unity native memory. Store only plain C++ POD structs (`CameraProjection`, `Vector3`, `Bounds`, `std::string`, `int`, `float`) inside `T`.

> [!CAUTION]
> **Respect the SPSC Contract of `TripleSnapshot<T>`**
> `TripleSnapshot<T>` is strictly **Single-Producer, Single-Consumer**:
> - Only **one** thread (Unity main thread) may call `WriteSlot()` / `Publish()` / `PublishValue()`.
> - Only **one** thread (the overlay render thread) may call `Read()` / `Peek()`.
> Calling `Publish()` concurrently from two threads corrupts `writeIdx_`.

> [!TIP]
> **Avoid Duplicate Entries in `UnityObjectCache<T>`**
> `UnityObjectCache::Add()` does not deduplicate automatically (keeping `Add()` O(1)). When periodically re-scanning the scene via `GameObject::FindObjectsByType()`, either `Clear()` the cache first (on scene change or rescan) or deduplicate by `InstanceId()` before calling `Add()`.

---

## Cross-References (XRefs)

- **Layer MOC:** [_Unity Engine MOC](_Unity%20Engine%20MOC.md)
- **Direct Dependencies:** [UnityObject & UnityObjectPtr](UnityObject%20&%20UnityObjectPtr.md) · [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md)
- **Used Together With:** [Screen & CameraProjection](Screen%20&%20CameraProjection.md) · [Lifecycle](Lifecycle.md) · [Engine Facades](Engine%20Facades.md) · [Math Suite](../04%20-%20System%20Types/Math%20Suite.md)
- **End-to-End Recipe:** [Recipe - ESP & Aimbot Snapshot Pipeline](../08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md)
