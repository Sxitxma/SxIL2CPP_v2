---
title: "Engine Facades"
tags:
  - sxil2cpp
  - unity-engine
  - facades
  - transform
  - camera
  - gameobject
aliases:
  - Transform
  - Component
  - Behaviour
  - Scene
  - GameObject
  - Camera
  - Time
  - SceneManager
  - Engine.hpp
layer: "05 - Unity Engine"
header: "include/SxIL2CPP/Unity/Engine.hpp"
namespace: "Sx::Unity"
toggle: "Always On (SxIL2CPP_Core)"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# Engine Facades (`Transform`, `GameObject`, `Camera`, `Time`, `SceneManager`)

> [!NOTE]
> **Plain-English Overview**
> `include/SxIL2CPP/Unity/Engine.hpp` provides lightweight, zero-overhead C++20 facades for the core Unity scene-graph and frame primitives: `Transform`, `Component`, `Behaviour`, `Scene`, `GameObject`, `Camera`, `Time`, and `SceneManager`. Every reference-type facade is a pointer-sized, trivially copyable `Sx::ManagedHandle` (`sizeof == sizeof(void*)`) that validates native Unity liveness via `UnityObject::IsAlive()` and dispatches hot getters/setters through direct `MethodInfo::methodPointer` fast paths (`CallFast` / `CallFastStatic`).
>
> `Engine.hpp` also brings `Sx::System` math types (`Bounds`, `Color`, `Color32`, `Matrix4x4`, `Quaternion`, `Rect`, `Vector2`, `Vector3`, `Vector4`) directly into `Sx::Unity` via `using` declarations.

> [!NOTE]
> **4-Platform & Unity 2018–6000+ Compatibility**
> - **Unity 2018 – Unity 6 (6000+):**
>   - `GameObject::FindObjectsByType()` automatically selects the fastest available Unity API at runtime: Unity 2022.2+/2023+/6000+ `Object.FindObjectsByType(Type, FindObjectsInactive, FindObjectsSortMode.None)` (probed via `Layout().hasFindObjectsByType`) → falls back to Unity 2020.1+ `FindObjectsOfType(Type, bool)` → falls back to Unity 2018–2019 `FindObjectsOfType(Type)`.
>   - `Transform::SetParent()` cascades across `SetParent(Transform, bool)` → `SetParent(Transform)` → `set_parent(Transform)`.
>   - `GameObject::GetComponentsInChildren()` and `GetComponentInParent()` gracefully fall back from 2-arg `(Type, bool)` to 1-arg `(Type)` when stripped.
>   - `Scene` is deliberately kept as a 4-byte aggregate (`int32_t handle = 0`) with **no user-declared constructors** so MSVC x64 returns it in `EAX` (matching IL2CPP's generated `Scene_t` ABI instead of passing a hidden `sret` pointer).
> - **Non-JB iOS (Titanox 6-Hook Budget):** Consumes **0 hardware breakpoint slots**. All calls go through direct `BoundMethod::CallDirect` or `il2cpp_runtime_invoke`.
> - **Android Non-Root & BlueStacks:** 100% in-process IL2CPP calls—no root, no external memory scanners, safe on ARM64, ARM32, x86, and BlueStacks x86_64/ARM translation layers.
> - **Compile-Time Toggle:** Always on in `SxIL2CPP_Core` (`unity.h`).

---

## Complete API Reference

### Math Aliases Imported into `Sx::Unity`

`Bounds`, `Color`, `Color32`, `Matrix4x4`, `Quaternion`, `Rect`, `Vector2`, `Vector3`, `Vector4` (see [Math Suite](../04%20-%20System%20Types/Math%20Suite.md)).

---

### `Sx::Unity::Transform`

Inherits `Sx::ManagedHandleTag`. Pointer-sized, trivially copyable, satisfies `Sx::ManagedHandle`.

| Method / Overload | Returns / Behavior |
| --- | --- |
| `Transform()`, `(std::nullptr_t)`, `explicit (Il2CppObject*)`, `explicit (Sx::Object)`, `explicit (UnityObject)` | Lightweight handle constructors. |
| `Raw()`, `Valid()`, `IsAlive()`, `IsAliveSafe()`, `operator bool()`, `operator==` | Handle identity & native `m_CachedPtr` liveness checks (`IsAliveSafe()` delegates to `UnityObject::IsAliveSafe()` via `SafeMem::ReadNoFault`). |
| `AsObject()`, `AsUnityObject()` | Converts to [Sx::Object](../03%20-%20API%20&%20Reflection/Object.md) or [UnityObject](UnityObject%20&%20UnityObjectPtr.md). |
| `Position()` / `SetPosition(const Vector3& pos)` | World-space position (`Vector3::Zero()` if dead). |
| `LocalPosition()` / `SetLocalPosition(const Vector3& pos)` | Parent-relative local position. |
| `Rotation()` / `SetRotation(const Quaternion& rot)` | World-space rotation (`Quaternion::Identity()` if dead). |
| `LocalRotation()` / `SetLocalRotation(const Quaternion& rot)` | Parent-relative local rotation. |
| `EulerAngles()` / `SetEulerAngles(const Vector3& euler)` | World-space Euler angles in degrees. |
| `LocalScale()` / `SetLocalScale(const Vector3& scale)` | Local scale (`Vector3::One()` if dead). |
| `LossyScale()` | Read-only approximate global scale (`Vector3::One()` if dead). |
| `Forward()` / `Right()` / `Up()` | World-space basis vectors (defaults to `Vector3::Forward/Right/Up()` if dead). |
| `Parent()` | Parent `Transform` (null handle if root or dead). |
| `SetParent(Transform parent, bool worldPositionStays = true)` | Re-parents the transform (auto-cascades 2-arg → 1-arg → `set_parent`). |
| `ChildCount()` | Number of direct child transforms. |
| `GetChild(int32_t index)` | Bounds-checked child lookup (returns empty handle if `index < 0 \|\| index >= ChildCount()`). |
| `Find(std::string_view name)` | Finds child by relative path (supports inactive children, e.g., `"Rig/Spine/Head"`). |
| `GetGameObject()` | Owning `GameObject` (delegates to `Component::GetGameObject()`). |

---

### `Sx::Unity::Component`

Inherits `Sx::ManagedHandleTag`. Base class for `Behaviour`, `Collider`, `Rigidbody`, `Renderer`. Pointer-sized, trivially copyable, satisfies `Sx::ManagedHandle`.

| Method / Overload | Returns / Behavior |
| --- | --- |
| `Component()`, `(std::nullptr_t)`, `explicit (Il2CppObject*)`, `explicit (Sx::Object)`, `explicit (UnityObject)` | Lightweight handle constructors. |
| `Raw()`, `Valid()`, `IsAlive()`, `IsAliveSafe()`, `operator bool()`, `operator==` | Handle identity & liveness (`IsAliveSafe()` uses `SafeMem::ReadNoFault`; inherited by `Behaviour`). |
| `AsObject()`, `AsUnityObject()` | Converts to `Sx::Object` / `UnityObject`. |
| `GetTransform()` | Attached `Transform`. |
| `GetGameObject()` | Owning `GameObject`. |
| `Tag()` | `std::string` Unity tag (`Component.get_tag()`). |

---

### `Sx::Unity::Behaviour`

Inherits `Sx::Unity::Component`. Base class for `MonoBehaviour` and `Animator`. Pointer-sized, trivially copyable, satisfies `Sx::ManagedHandle`.

| Method / Overload | Returns / Behavior |
| --- | --- |
| `Behaviour()`, `(std::nullptr_t)`, `explicit (Il2CppObject*)`, `explicit (Sx::Object)`, `explicit (UnityObject)`, `explicit (Component)` | Lightweight handle constructors. |
| `operator==`, `AsComponent()` | Identity comparison & explicit upcast to `Component`. |
| `Enabled()` / `SetEnabled(bool enabled)` | Gets/sets `Behaviour.enabled`. |
| `IsActiveAndEnabled()` | Returns `true` iff both `Behaviour.enabled` and owning `GameObject.activeInHierarchy` are `true`. |

---

### `Sx::Unity::Scene`

4-byte trivially copyable aggregate (`std::is_aggregate_v<Scene> && sizeof(Scene) == sizeof(int32_t)`) matching `UnityEngine.SceneManagement.Scene`.

| Member / Method | Description |
| --- | --- |
| `int32_t handle = 0` | Underlying Unity scene handle (`m_Handle`). |
| `Valid()` / `explicit operator bool()` | Checks `handle != 0` and invokes `Scene.IsValid()`. |
| `operator==` | Defaulted value equality on `handle`. |
| `Name()` / `Path()` | Scene name and asset path (`std::string`). |
| `BuildIndex()` | Scene build index (`-1` if invalid). |
| `IsLoaded()` | Whether the scene has finished loading. |
| `RootCount()` | Number of root `GameObject`s in the scene. |
| `GetRootGameObjects()` | Returns `std::vector<GameObject>` filtered to alive root objects. |

---

### `Sx::Unity::GameObject`

Inherits `Sx::ManagedHandleTag`. Pointer-sized, trivially copyable, satisfies `Sx::ManagedHandle`.

| Method / Overload | Description |
| --- | --- |
| Constructors + `Raw()`, `Valid()`, `IsAlive()`, `IsAliveSafe()`, `operator bool()`, `operator==`, `AsObject()`, `AsUnityObject()`, `Name()` | Standard Unity handle interface (`Name()` forwards to `AsUnityObject().Name()`). |
| `GetTransform()` | Attached `Transform`. |
| `ActiveSelf()` / `ActiveInHierarchy()` / `SetActive(bool active)` | Local and hierarchy active state. |
| `Layer()` / `SetLayer(int32_t layer)` | 0–31 Unity physics/rendering layer index. |
| `Tag()` | `std::string` tag (`GameObject.get_tag()`). |
| `GetComponent(Sx::Class componentClass)` | Resolves `System.Type` reflection object and calls non-generic `GetComponent(Type)`. |
| `GetComponentByName(std::string_view typeName)` | Calls `GetComponentByName(string)` or `GetComponent(string)`. |
| `GetComponents(Sx::Class componentClass)` | Returns `std::vector<Component>` of all alive matching components on this object. |
| `GetComponentsInChildren(Sx::Class componentClass, bool includeInactive = false)` | Searches self + children (falls back to 1-arg overload if 2-arg is stripped). |
| `GetComponentInParent(Sx::Class componentClass, bool includeInactive = false)` | Searches self + parent chain (falls back to 1-arg overload if stripped). |
| `static GameObject Find(std::string_view name)` | Calls `UnityEngine.GameObject.Find(string)` (active objects only). |
| `static GameObject FindByPath(std::string_view path)` | **Enhanced path finder:** strips leading/trailing `/`, finds root via `GameObject::Find` **or** active/loaded scene roots (finds inactive roots too!), then walks children via `Transform::Find` (including inactive children) with segment-by-segment fallback. |
| `static std::vector<UnityObject> FindObjectsByType(Sx::Class typeClass, bool includeInactive = false)` | Version-adaptive object scan (Unity 2022.2+/6000+ `FindObjectsByType` → 2020.1+ `FindObjectsOfType(Type, bool)` → 2018–2019 `FindObjectsOfType(Type)`), filtering out dead `m_CachedPtr` objects. |

---

### `Sx::Unity::Camera`

Inherits `Sx::ManagedHandleTag`. Pointer-sized, trivially copyable, satisfies `Sx::ManagedHandle`.

| Method / Overload | Description |
| --- | --- |
| Constructors + `Raw()`, `Valid()`, `IsAlive()`, `IsAliveSafe()`, `operator bool()`, `operator==`, `AsObject()`, `AsUnityObject()`, `GetTransform()` | Standard Unity handle interface. |
| `static Camera Main()` | Returns `Camera.main`. |
| `static Camera Current()` | Returns `Camera.current` (valid during rendering callbacks). |
| `static int32_t AllCamerasCount()` | Returns `Camera.allCamerasCount`. |
| `WorldToScreenPoint(const Vector3& worldPos)` | Invokes Unity's `Camera.WorldToScreenPoint` (bottom-left pixel coordinates; main-thread only). |
| `ScreenToWorldPoint(const Vector3& screenPos)` | Invokes Unity's `Camera.ScreenToWorldPoint`. |
| `WorldToCameraMatrix()` / `ProjectionMatrix()` / `ViewProjectionMatrix()` | Returns view matrix, projection matrix, or `ProjectionMatrix() * WorldToCameraMatrix()`. |
| `PixelRect()` / `NormalizedRect()` | Viewport `Rect` in physical pixels or normalized `[0, 1]` coordinates. |
| `HasTargetTexture()` | Returns `true` if `Camera.targetTexture` is alive (useful to skip minimap / render-to-texture cameras!). |
| `FieldOfView()` / `SetFieldOfView(float fov)` | Gets/sets vertical FoV in degrees. |
| `NearClipPlane()` / `FarClipPlane()` | Near and far clipping plane distances. |
| `PixelWidth()` / `PixelHeight()` | Camera render target pixel dimensions. |
| `CaptureProjection(bool originTopLeft = true, float dpiScale = 1.0f)` | Captures a plain trivially copyable [CameraProjection](Screen%20&%20CameraProjection.md) snapshot (with fallbacks if `PixelRect` is empty) ready for [TripleSnapshot](TripleSnapshot%20&%20ObjectCache.md). |

---

### `Sx::Unity::Time` (Static Facade)

| Method | Unity Property |
| --- | --- |
| `static float DeltaTime() noexcept` | `Time.deltaTime` |
| `static float UnscaledDeltaTime() noexcept` | `Time.unscaledDeltaTime` |
| `static float FixedDeltaTime() noexcept` | `Time.fixedDeltaTime` |
| `static float TimeSinceStart() noexcept` | `Time.time` |
| `static float UnscaledTime() noexcept` | `Time.unscaledTime` |
| `static float TimeScale() noexcept` | `Time.timeScale` |
| `static void SetTimeScale(float scale) noexcept` | `Time.timeScale = scale` |
| `static int32_t FrameCount() noexcept` | `Time.frameCount` |

---

### `Sx::Unity::SceneManager` (Static Facade)

| Method | Unity API |
| --- | --- |
| `static Scene ActiveScene() noexcept` | `SceneManager.GetActiveScene()` |
| `static int32_t SceneCount() noexcept` | `SceneManager.sceneCount` |
| `static Scene SceneAt(int32_t index) noexcept` | Bounds-checked `SceneManager.GetSceneAt(index)` |
| `static std::string ActiveSceneName()` | Shorthand for `ActiveScene().Name()` |
| `static void LoadScene(std::string_view sceneName) noexcept` | `SceneManager.LoadScene(string)` |
| `static void LoadScene(int32_t sceneBuildIndex) noexcept` | `SceneManager.LoadScene(int)` |

---

## Real-World C++20 Examples

### 1. Finding an Inactive UI Panel with `GameObject::FindByPath`

```cpp
// Unity's GameObject.Find() fails on inactive objects; FindByPath walks scene roots
// and Transform::Find() so even disabled HUD/Menu canvases are discovered!
auto debugPanel = Sx::Unity::GameObject::FindByPath("Canvas/Overlays/DebugMenu");
if (debugPanel) {
    debugPanel.SetActive(true);
}
```

### 2. Walking All Loaded Scenes & Discovering Real Player Cameras

```cpp
void DumpSceneCameras() {
    auto camCls = Sx::ToIl2CppClass<Sx::Unity::Camera>();
    for (auto obj : Sx::Unity::GameObject::FindObjectsByType(camCls, /*includeInactive=*/false)) {
        Sx::Unity::Camera cam(obj);
        if (!cam || cam.HasTargetTexture()) {
            continue; // Skip minimap / scope RenderTexture cameras
        }
        auto pos = cam.GetTransform().Position();
        SX_LOG_INFO("Cam", "Active Screen Camera '%s' FoV=%.1f pos=(%.1f, %.1f, %.1f)",
                    cam.AsUnityObject().Name().c_str(), cam.FieldOfView(), pos.x, pos.y, pos.z);
    }
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Don't Call `GameObject::FindObjectsByType()` Every Frame**
> `FindObjectsByType` scans Unity's global native object registry and allocates a managed array. Call it on a timer (e.g., every 1–2 seconds or on `OnSceneLoaded`) and store results inside [`UnityObjectCache<T>`](TripleSnapshot%20&%20ObjectCache.md) for O(N) per-frame iteration.

> [!TIP]
> **Prefer `Camera::CaptureProjection()` Over `Camera::WorldToScreenPoint()` for Overlays**
> Calling `WorldToScreenPoint()` in a loop for 100 entities crosses the managed/native boundary 100 times per frame and cannot run on a render thread. Call `CaptureProjection()` **once per frame** on the Unity main thread and project all 100 entities locally on the render thread with zero IL2CPP overhead!

> [!NOTE]
> **Beware `Camera::Main()` Performance in Older Unity (<2020.2)**
> In Unity 2018–2020.1, `Camera.main` performs a `FindGameObjectsWithTag("MainCamera")` search internally. Cache the returned `Camera` in a `UnityObjectPtr<Camera>` and only refresh when `!cachedCam.IsAlive()` or on scene change.

---

## Cross-References (XRefs)

- **Layer MOC:** [_Unity Engine MOC](_Unity%20Engine%20MOC.md)
- **Core & Types:** [UnityObject & UnityObjectPtr](UnityObject%20&%20UnityObjectPtr.md) · [Math Suite](../04%20-%20System%20Types/Math%20Suite.md) · [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) · [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md) · [Class](../03%20-%20API%20&%20Reflection/Class.md) · [Type](../03%20-%20API%20&%20Reflection/Type.md)
- **Companion Unity Modules:** [Screen & CameraProjection](Screen%20&%20CameraProjection.md) · [TripleSnapshot & ObjectCache](TripleSnapshot%20&%20ObjectCache.md) · [Lifecycle](Lifecycle.md) · [Physics](Physics.md) · [Rendering & Shaders](Rendering%20&%20Shaders.md) · [Unity Services](Unity%20Services.md)
- **Recipes:** [Recipe - ESP & Aimbot Snapshot Pipeline](../08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md)
