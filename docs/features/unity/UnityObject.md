# UnityObject

`UnityObject` wraps `UnityEngine.Object` with a safe alive check that inspects both the C# pointer and Unity's native `m_CachedPtr`. Use it (along with `UnityObjectPtr<T>`) to safely hold, inspect, rename, or destroy Unity objects without crashing on destroyed instances.

```cpp
#include <SxIL2CPP/Unity/UnityObject.hpp> // or #include "unity.h"
```

Header: `include/SxIL2CPP/Unity/UnityObject.hpp`

## Quick Examples

### 1. Check if an object is alive, rename it, or destroy it

```cpp
#include <SxIL2CPP/Unity/Engine.hpp>
#include <SxIL2CPP/Unity/UnityObject.hpp>

Sx::Unity::GameObject enemy = Sx::Unity::GameObject::Find("Enemy_01");
Sx::Unity::UnityObject obj = enemy.AsUnityObject();
if (obj.IsAlive()) {
    obj.SetName("Target_01");
    int32_t id = obj.InstanceId();
    obj.Destroy(2.0f); // destroy after 2 seconds
}
```

### 2. Hold a weak reference safely across frames

```cpp
// Member or static variable stored across frames:
Sx::Unity::UnityObjectPtr<Sx::Unity::GameObject> g_target;

// Later, inside an OnFrame callback on the Unity main thread:
if (auto locked = g_target.LockAlive()) {
    Sx::Unity::GameObject go = locked.Get();
    auto pos = go.GetTransform().Position();
}
```

### 3. Keep an object alive across scene loads

```cpp
Sx::Unity::GameObject manager = Sx::Unity::GameObject::Find("ModManager");
if (manager) {
    manager.AsUnityObject().DontDestroyOnLoad();
}
```

## Key APIs

| API | What it does |
| --- | --- |
| `UnityObject::IsAlive()` / `operator bool()` | Returns `true` only if both the C# object and native `m_CachedPtr` are non-null. |
| `UnityObject::IsAliveSafe()` | Fault-safe (`SafeMem::ReadNoFault`) liveness check for unverified or potentially stale pointers. |
| `UnityObject::Valid()` | Checks only that the C# pointer is non-null (does not check `m_CachedPtr`). |
| `UnityObject::CachedPtr()` | Reads Unity's native `m_CachedPtr` pointer safely via `SafeMem::ReadNoFault`. |
| `UnityObject::Name()` / `SetName(name)` | Gets or sets `UnityEngine.Object.name`. |
| `UnityObject::InstanceId()` | Returns Unity's unique instance ID (`GetInstanceID()`). |
| `UnityObject::Destroy(delay)` | Schedules object destruction after `delay` seconds. |
| `UnityObject::DestroyImmediate(allowAssets)` | Destroys the object right away instead of at the end of the frame. |
| `UnityObject::DontDestroyOnLoad()` | Prevents Unity from destroying the object during scene changes. |
| `UnityObjectPtr<T>::Reset(handle)` | Stores a weak GC reference to a Unity handle without blocking scene unloads. |
| `UnityObjectPtr<T>::LockAlive()` | Promotes the weak ref to a `LockedUnityObject<T>` strong root if still alive. |
| `LockedUnityObject<T>::Get()` | Returns the typed handle `T` while keeping it pinned against GC. |

## Good to Know

- A destroyed Unity object still has a non-null C# wrapper (`Valid() == true`) while its native `m_CachedPtr` is null. Always check `IsAlive()` (or `if (obj)`) before using it — `IsAliveSafe()` is also available directly on `Transform`, `Component` (`Behaviour`), `GameObject`, and `Camera`.
- Store `UnityObjectPtr<T>` instead of raw `UnityObject` or `GameObject` handles across frames so Unity can free old scenes cleanly.
- Call `Destroy()`, `SetName()`, and `DontDestroyOnLoad()` on the Unity main thread.

## See Also

- [Engine](Engine.md) — `GameObject`, `Transform`, `Component`, `Camera`, `Time`, and `SceneManager`
- [Snapshot](Snapshot.md) — `UnityObjectCache<T>` for auto-cleaning lists of weak Unity handles
- [GcHandle](../core/GcHandle.md) — `GcRoot<T>` and `GcWeakRef<T>` under the hood
- [Back to All Features](../../APIReference.md)
