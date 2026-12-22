# Snapshot & Object Cache

`Snapshot.hpp` provides `TripleSnapshot<T>` for lock-free sharing of frame data between the Unity main thread and a graphics render thread, plus `UnityObjectCache<T>` for tracking live Unity objects without leaking scenes. Use them to build safe overlays and ESP/HUD tools that never touch IL2CPP from a render thread.

```cpp
#include <SxIL2CPP/Unity/Snapshot.hpp> // or #include "unity.h"
```

Header: `include/SxIL2CPP/Unity/Snapshot.hpp`

## Quick Examples

### 1. Publish frame data on the main thread and read on the render thread

```cpp
#include <SxIL2CPP/Unity/Engine.hpp>
#include <SxIL2CPP/Unity/Snapshot.hpp>

struct FrameData {
    Sx::Unity::CameraProjection camera{};
    std::vector<Sx::Unity::Vector3> targets;
};

Sx::Unity::TripleSnapshot<FrameData> g_frame;

// Unity main thread (e.g., Lifecycle::OnFrame):
auto& slot = g_frame.WriteSlot();
slot.targets.clear(); // reuses vector capacity (zero allocations)
if (auto cam = Sx::Unity::Camera::Main()) {
    slot.camera = cam.CaptureProjection(true);
}
g_frame.Publish();

// DX11 / Vulkan / Metal render thread (zero IL2CPP calls, zero locks):
const FrameData& snap = g_frame.Read();
```

### 2. Track live GameObjects with `UnityObjectCache<T>`

```cpp
Sx::Unity::UnityObjectCache<Sx::Unity::GameObject> g_enemies;

// Add newly discovered objects (dead or null handles are ignored):
g_enemies.Add(Sx::Unity::GameObject::Find("Boss"));

// Visit all live entries; dead/destroyed entries are auto-removed in one pass:
g_enemies.ForEachAlive([](Sx::Unity::GameObject enemy) {
    auto pos = enemy.GetTransform().Position();
});
```

### 3. Stop a cache scan early or inspect snapshot updates

```cpp
// Return false from the callback to stop iterating early:
g_enemies.ForEachAlive([](const Sx::Unity::LockedUnityObject<Sx::Unity::GameObject>& locked) {
    if (locked.Get().Name() == "Boss") return false;
    return true;
});

// Check from any thread if a new snapshot arrived:
if (g_frame.HasNew()) {
    uint64_t frameNum = g_frame.Generation();
}
```

## Key APIs

| API | What it does |
| --- | --- |
| `TripleSnapshot<T>::WriteSlot()` | Returns a mutable reference to the writer's private back buffer (producer only). |
| `TripleSnapshot<T>::Publish()` | Atomically publishes `WriteSlot()` for the reader and rotates slots with zero locks. |
| `TripleSnapshot<T>::PublishValue(val)` | Copies or moves `val` into `WriteSlot()` and publishes it. |
| `TripleSnapshot<T>::Read()` | Swaps to the newest published snapshot if available and returns `const T&` (consumer only). |
| `TripleSnapshot<T>::Peek()` | Reads the consumer's current slot without swapping. |
| `TripleSnapshot<T>::HasNew()` / `Generation()` | Thread-safe check for unread data and total publish count. |
| `UnityObjectCache<T>::Add(obj)` | Adds an alive handle as a weak `UnityObjectPtr<T>` (returns `false` if null/dead). |
| `UnityObjectCache<T>::ForEachAlive(fn)` | Strongly roots each live object for `fn` and removes dead entries in the same pass. |
| `UnityObjectCache<T>::PruneDead()` | Removes all destroyed or garbage-collected entries and returns how many were removed. |
| `UnityObjectCache<T>::AliveCount()` / `Size()` / `Clear()` | Inspects live/total entry counts or empties the cache. |

## Good to Know

- `TripleSnapshot<T>` is single-producer, single-consumer: call `WriteSlot()`/`Publish()` only from one thread (Unity main thread) and `Read()`/`Peek()` only from one thread (render thread).
- Clear and reuse `std::vector` fields inside `WriteSlot()` instead of reassigning new vectors so hot frames do zero heap allocations.
- `UnityObjectCache<T>` stores weak refs (`UnityObjectPtr<T>`), so scene objects are never leaked across scene unloads.

## See Also

- [Screen](Screen.md) — `CameraProjection` struct designed to live inside `TripleSnapshot<T>`
- [UnityObject](UnityObject.md) — `UnityObjectPtr<T>` and `LockedUnityObject<T>`
- [Lifecycle](Lifecycle.md) — Pumping main-thread snapshot updates each frame
- [Back to All Features](../../APIReference.md)
