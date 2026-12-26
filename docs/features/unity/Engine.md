# Engine (Core Unity Types)

`Engine.hpp` provides lightweight C++ handles for Unity's core runtime classes: `GameObject`, `Transform`, `Component`, `Behaviour`, `Camera`, `Time`, `Scene`, and `SceneManager`. Use it to find objects in a scene, move transforms, inspect cameras, control game speed, and switch scenes.

```cpp
#include <SxIL2CPP/Unity/Engine.hpp> // or #include "unity.h"
```

Header: `include/SxIL2CPP/Unity/Engine.hpp`

## Quick Examples

### 1. Find a GameObject, move it, and toggle a component

```cpp
#include <SxIL2CPP/Unity/Engine.hpp>

using namespace Sx::Unity;

if (GameObject player = GameObject::Find("Player")) {
    Transform tr = player.GetTransform();
    tr.SetPosition(tr.Position() + tr.Forward() * 5.0f);

    if (Component comp = player.GetComponentByName("PlayerController")) {
        Behaviour beh(comp);
        beh.SetEnabled(true);
    }
}
```

### 2. Use the main Camera to project a point and change FOV

```cpp
using namespace Sx::Unity;

if (Camera cam = Camera::Main()) {
    cam.SetFieldOfView(90.0f);
    Vector3 screenPos = cam.WorldToScreenPoint({0.0f, 2.0f, 10.0f});

    // Capture a render-thread-safe projection snapshot:
    CameraProjection proj = cam.CaptureProjection(/*originTopLeft=*/true);
}
```

### 3. Read frame timing and list objects in the active scene

```cpp
using namespace Sx::Unity;

float dt = Time::DeltaTime();
Time::SetTimeScale(0.5f); // slow motion

Scene active = SceneManager::ActiveScene();
if (active.Valid()) {
    for (GameObject root : active.GetRootGameObjects()) {
        std::string name = root.Name();
    }
}
```

## Key APIs

| API | What it does |
| --- | --- |
| `GameObject::Find(name)` / `FindByPath(path)` | Finds an active `GameObject` by name or hierarchy path (`FindByPath` also finds inactive objects). |
| `IsAlive()` / `IsAliveSafe()` | Available on `GameObject`, `Transform`, `Component` (`Behaviour`), and `Camera` (`IsAliveSafe()` uses `SafeMem::ReadNoFault` on untrusted pointers). |
| `GameObject::FindObjectsByType(cls, includeInactive)` | Finds all live `UnityObject` instances of a given `Sx::Class`. |
| `GameObject::GetTransform()` / `SetActive(bool)` | Gets the object's `Transform` or enables/disables it. |
| `GameObject::GetComponent(cls)` / `GetComponentByName(name)` | Fetches a `Component` by `Sx::Class` or type name string. |
| `GameObject::GetComponents(cls)` / `GetComponentsInChildren(cls)` | Returns all matching components on the object or its children. |
| `Transform::Position()` / `SetPosition(v)` | Gets or sets world position (also `LocalPosition`, `Rotation`, `EulerAngles`, `LocalScale`). |
| `Transform::Forward()` / `Right()` / `Up()` | Returns world-space basis direction vectors. |
| `Transform::Parent()` / `ChildCount()` / `GetChild(i)` / `Find(name)` | Navigates the scene transform hierarchy. |
| `Component::GetTransform()` / `GetGameObject()` / `Tag()` | Accesses the owning `Transform`, `GameObject`, and tag string. |
| `Behaviour::Enabled()` / `SetEnabled(bool)` / `IsActiveAndEnabled()` | Reads or toggles whether a `Behaviour` (such as a `MonoBehaviour`) runs. |
| `Camera::Main()` / `Current()` / `WorldToScreenPoint(pos)` | Accesses cameras and converts world/screen coordinates. |
| `Camera::CaptureProjection(originTopLeft, dpiScale)` | Captures a plain `CameraProjection` struct safe for render threads. |
| `Time::DeltaTime()` / `TimeScale()` / `SetTimeScale(s)` / `FrameCount()` | Reads frame delta/count or changes Unity's time scale. |
| `SceneManager::ActiveScene()` / `ActiveSceneName()` / `LoadScene(...)` | Inspects loaded scenes or loads a scene by name or build index. |

## Good to Know

- Unity engine calls (`Find`, `Transform`, `Camera`, `SceneManager`) must run on the Unity main thread. Use `Sx::Unity::Lifecycle::OnFrame` or `Sx::Dispatcher`.
- Never call `Camera::Main()` from a DX11/Vulkan/Metal render thread—call `CaptureProjection()` on the main thread and pass it through `TripleSnapshot<T>`.
- Every handle's `operator bool()` calls `IsAlive()`, checking both the managed pointer and Unity's native `m_CachedPtr`; call `IsAliveSafe()` directly on `Transform`, `Component` (`Behaviour`), `GameObject`, or `Camera` whenever probing unverified or potentially stale pointers.

## See Also

- [UnityObject](UnityObject.md) — `IsAlive()`, `Destroy()`, and weak `UnityObjectPtr<T>` handles
- [Screen](Screen.md) — `CameraProjection` math and DPI/SafeArea queries
- [Lifecycle](Lifecycle.md) — Running code safely every Unity frame
- [UnityDispatcher](../core/UnityDispatcher.md) — Dispatching tasks onto the Unity main thread
- [Back to All Features](../../APIReference.md)
