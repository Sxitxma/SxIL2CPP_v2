# Unity Engine Helpers Reference (`Sx::Unity`)

Complete reference for all **9 Unity headers** under `include/SxIL2CPP/Unity/*.hpp` (aggregated by `#include "./SxIL2CPP_v2/unity.h"` and `#include "./SxIL2CPP_v2/include.h"`), plus main-thread `Sx::Dispatcher` (`Core/UnityDispatcher.hpp`) and `Sx::CachedICall` (`Core/ICall.hpp`) integration.

`Sx::Unity` wraps Unity 2018–6000+ engine types, zero-HW-hook frame & scene lifecycle events, wait-free main-to-render-thread snapshots, mobile-accurate DPI/clip-space camera projection, opt-in C++20 frame-paced coroutines, physics queries, rendering/shader/bone/texture helpers, and engine services in pointer-sized, trivially copyable, GC-aware C++20 facades.

> **See also:** [APIReference.md](APIReference.md) · [GettingStarted.md](GettingStarted.md) · [ManagedTypesAndGC.md](ManagedTypesAndGC.md) · [ResolverAndPatterns.md](ResolverAndPatterns.md) · [Hooking.md](Hooking.md) · [Platforms.md](Platforms.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) · [Obsidian Vault — Unity Engine MOC](../obsidian_vault/05%20-%20Unity%20Engine/_Unity%20Engine%20MOC.md)

---

## Table of Contents

1. [Umbrella, Build Toggles & Design Guarantees](#1-umbrella-build-toggles--design-guarantees)
2. [Unity Engine Cross-Reference Matrix](#2-unity-engine-cross-reference-matrix)
3. [Object Liveness & Weak Rooting (`Unity/UnityObject.hpp`)](#3-object-liveness--weak-rooting-unityunityobjecthpp)
4. [Core Scene-Graph & Camera Facades (`Unity/Engine.hpp`)](#4-core-scene-graph--camera-facades-unityenginehpp)
5. [Zero-HW-Hook Lifecycle Engine (`Unity/Lifecycle.hpp`)](#5-zero-hw-hook-lifecycle-engine-unitylifecyclehpp)
6. [Wait-Free Snapshots & Weak Object Cache (`Unity/Snapshot.hpp`)](#6-wait-free-snapshots--weak-object-cache-unitysnapshothpp)
7. [Mobile-Accurate Screen & Camera Projection (`Unity/Screen.hpp`)](#7-mobile-accurate-screen--camera-projection-unityscreenhpp)
8. [Opt-In C++20 Frame-Paced Coroutines (`Unity/Coroutine.hpp`)](#8-opt-in-c20-frame-paced-coroutines-unitycoroutinehpp)
9. [3D & 2D Physics Facades (`Unity/Physics.hpp`)](#9-3d--2d-physics-facades-unityphysicshpp)
10. [Rendering, Shaders, Bones & GPU Texture Readback (`Unity/Rendering.hpp`)](#10-rendering-shaders-bones--gpu-texture-readback-unityrenderinghpp)
11. [Unity Services: Application, Input, Cursor, Prefs, Resources, Bundles & JSON (`Unity/Services.hpp`)](#11-unity-services-application-input-cursor-prefs-resources-bundles--json-unityserviceshpp)
12. [Main-Thread Dispatcher (`Core/UnityDispatcher.hpp`), `ICall` (`Core/ICall.hpp`) & `Math` (`System/Math.hpp`)](#12-main-thread-dispatcher-coreunitydispatcherhpp-icall-coreicallhpp--math-systemmathhpp)
13. [Real-World C++20 Examples](#13-real-world-c20-examples)

---

## 1. Umbrella, Build Toggles & Design Guarantees

Include `./SxIL2CPP_v2/unity.h` (which transitively includes `system.h`, `api.h`, `core.h`, and `config.h`) or `./SxIL2CPP_v2/include.h` for all 9 Unity headers:

| Header | Namespace | CMake Target | Toggle (`config.h`) | Vault Deep-Dive |
| --- | --- | --- | --- | --- |
| `include/SxIL2CPP/Unity/UnityObject.hpp` | `Sx::Unity` | `SxIL2CPP::Core` | Always On | [UnityObject & UnityObjectPtr](../obsidian_vault/05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md) |
| `include/SxIL2CPP/Unity/Engine.hpp` | `Sx::Unity` | `SxIL2CPP::Core` | Always On | [Engine Facades](../obsidian_vault/05%20-%20Unity%20Engine/Engine%20Facades.md) |
| `include/SxIL2CPP/Unity/Lifecycle.hpp` | `Sx::Unity::Lifecycle` | `SxIL2CPP::Core` | Always On | [Lifecycle](../obsidian_vault/05%20-%20Unity%20Engine/Lifecycle.md) |
| `include/SxIL2CPP/Unity/Snapshot.hpp` | `Sx::Unity` | `SxIL2CPP::Core` | Always On | [TripleSnapshot & ObjectCache](../obsidian_vault/05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md) |
| `include/SxIL2CPP/Unity/Screen.hpp` | `Sx::Unity` / `Sx::Unity::Screen` | `SxIL2CPP::Core` | Always On | [Screen & CameraProjection](../obsidian_vault/05%20-%20Unity%20Engine/Screen%20&%20CameraProjection.md) |
| `include/SxIL2CPP/Unity/Coroutine.hpp` | `Sx::Unity` | `SxIL2CPP::Core` | `SX_ENABLE_COROUTINES` (default `0`) | [Coroutines](../obsidian_vault/05%20-%20Unity%20Engine/Coroutines.md) |
| `include/SxIL2CPP/Unity/Physics.hpp` | `Sx::Unity` | `SxIL2CPP::Core` | Always On | [Physics](../obsidian_vault/05%20-%20Unity%20Engine/Physics.md) |
| `include/SxIL2CPP/Unity/Rendering.hpp` | `Sx::Unity` | `SxIL2CPP::Core` | Always On | [Rendering & Shaders](../obsidian_vault/05%20-%20Unity%20Engine/Rendering%20&%20Shaders.md) |
| `include/SxIL2CPP/Unity/Services.hpp` | `Sx::Unity` | `SxIL2CPP::Core` | Always On | [Unity Services](../obsidian_vault/05%20-%20Unity%20Engine/Unity%20Services.md) |

### Core Guarantees Across Unity 2018 – Unity 6 (6000+)

- **Dual Liveness Validation (`IsAlive()`):** Every managed Unity handle (`UnityObject`, `Transform`, `Component`, `Behaviour`, `GameObject`, `Camera`, `Collider`, `Rigidbody`, `Shader`, `Material`, `Renderer`, `SkinnedMeshRenderer`, `Animator`, `Texture2D`, `AssetBundle`) inherits `Sx::ManagedHandleTag`, satisfies `Sx::ManagedHandle`, is pointer-sized (`sizeof == sizeof(void*)`) and trivially copyable, and defines `operator bool()` to call `UnityObject::IsAlive()` — checking **both** managed `raw_ != nullptr` **and** native `m_CachedPtr != nullptr` (probed dynamically via `Sx::Layout().unityObject.cachedPtr`).
- **Zero-Boxing Fast Paths (`CallDirect` / `CallDirectStatic`):** All engine facades invoke `MethodInfo::methodPointer` directly via `BoundMethod::CallDirect` / `CallDirectStatic` with automatic `Invoke` fallback — **never** calling Unity 6's `MarshalledUnityObject` `*_Injected` ICalls directly with raw `Il2CppObject*`.
- **Pre-`Sx::Init()` & Shutdown Safety:** Facades guard against calls before `Sx::Init()` without poisoning negative binding caches, and automatically register reset hooks with `Core/CacheRegistry.hpp` (`Sx::RegisterShutdownHook`) so `Sx::Shutdown()` releases all cached `Il2CppClass*` / `MethodInfo*` pointers cleanly.
- **Zero Hardware Breakpoint Consumption:** `Unity::Lifecycle` uses `VTableHook` and `ManagedCallback` (0 Titanox HW breakpoint slots on Non-JB iOS, 0 `.text` patches on Android/Windows/Linux), even when `SX_ENABLE_HOOKS == 0`.

---

## 2. Unity Engine Cross-Reference Matrix

| Component | Primary Collaborators | Dataflow / Role | Related Guides & Vault Notes |
| --- | --- | --- | --- |
| `UnityObject`, `UnityObjectPtr<T>`, `LockedUnityObject<T>` | `Sx::GcWeakRef`, `Sx::GcRoot`, `Sx::Layout().unityObject` | Weak GC storage + atomic promotion & `m_CachedPtr` liveness checks across scene unloads | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) · [ManagedHandle & GC Safety](../obsidian_vault/01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) |
| `Engine.hpp` (`Transform`, `Component`, `Behaviour`, `GameObject`, `Camera`, `Time`, `Scene`, `SceneManager`) | `UnityObject`, `System::Math`, `CameraProjection`, `Sx::Class` | Main-thread scene graph, component discovery, camera matrices & viewport capture | [Engine Facades](../obsidian_vault/05%20-%20Unity%20Engine/Engine%20Facades.md) · [Math Suite](../obsidian_vault/04%20-%20System%20Types/Math%20Suite.md) |
| `Lifecycle` (`Start`, `OnFrame`, `OnFixedUpdate`, `OnLateUpdate`, `OnBeforeRender`, `OnSceneLoaded`, `OnSceneUnloaded`) | `VTableHook`, `ManagedCallback`, `Sx::Dispatcher`, `Coro<T>`, `WatchManager::PollAll` | 0-HW-slot Unity main-thread pump; drives `Dispatcher::Tick()` and coroutines | [Hooking.md](Hooking.md) · [Threading & Main-Thread Dispatch](../obsidian_vault/01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md) |
| `TripleSnapshot<T>` & `UnityObjectCache<T>` | `UnityObjectPtr<T>`, `CameraProjection`, `Lifecycle::OnLateUpdate` | Main-thread entity compaction + lock-free, wait-free SPSC transfer to render thread | [TripleSnapshot & ObjectCache](../obsidian_vault/05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md) · [ESP & Aimbot Recipe](../obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md) |
| `Screen` & `CameraProjection` | `Camera::CaptureProjection`, `TripleSnapshot<T>`, `Collider::Bounds`, `Renderer::Bounds` | Render-thread pure-C++ W2S & near-plane-clipped 8-corner AABB projection with DPI/notch handling | [Screen & CameraProjection](../obsidian_vault/05%20-%20Unity%20Engine/Screen%20&%20CameraProjection.md) |
| `Coro<T>`, `CoroHandle`, awaitables (`NextFrame`, `WaitSeconds`, `BoundTo`, ...) | `Lifecycle::OnFrame`, `UnityObjectPtr<T>`, `Sx::AsyncOperation`, `Sx::Task<T>` | Frame-paced C++20 async workflows on Unity's main thread with auto-cancel on object destruction | [Coroutines](../obsidian_vault/05%20-%20Unity%20Engine/Coroutines.md) · [ModernTypes](../obsidian_vault/04%20-%20System%20Types/ModernTypes.md) |
| `Physics` & `Physics2D` (`Ray`, `LayerMask`, `Collider`, `Rigidbody`, `RaycastHit`, `RaycastHit2D`) | `Component`, `System::Math`, `TypeMapTraits` | Visibility line-of-sight checks, trigger/collider bounds, Unity 6 `linearVelocity`/`linearDamping` bridging | [Physics](../obsidian_vault/05%20-%20Unity%20Engine/Physics.md) · [TypeMap](../obsidian_vault/04%20-%20System%20Types/TypeMap.md) |
| `Rendering` (`HumanBodyBones`, `Shader`, `Material`, `Renderer`, `SkinnedMeshRenderer`, `Animator`, `Texture2D`) | `Component`, `Behaviour`, `System::Array<Transform>`, `System::ByteArray`, `TypeMapTraits` | Skeleton bone transforms, chams/material tinting (`_BaseColor` + `_Color`), GPU-safe PNG readback | [Rendering & Shaders](../obsidian_vault/05%20-%20Unity%20Engine/Rendering%20&%20Shaders.md) · [Array & ByteArray](../obsidian_vault/04%20-%20System%20Types/Array%20&%20ByteArray.md) |
| `Services` (`Application`, `Input`, `Cursor`, `PlayerPrefs`, `Resources`, `AssetBundle`, `Json`) | `UnityObject`, `Sx::Class`, `Sx::Object`, `Sx::Profile::MakeKey`, `TypeMapTraits` | App version/path queries, input & cursor state, persistence, asset loading, JSON serialization | [Unity Services](../obsidian_vault/05%20-%20Unity%20Engine/Unity%20Services.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |
| `Sx::Dispatcher` & `Sx::CachedICall<Sig>` | `Lifecycle`, `DevBridge`, `Sx::Exports`, `Sx::Layout().unity6MarshalledICalls` | Cross-thread main-thread execution (`Post`/`RunSync`/`RunSyncResult`) and atomic ICall caching | [UnityDispatcher](../obsidian_vault/02%20-%20Platform%20&%20Core/UnityDispatcher.md) · [ICall](../obsidian_vault/02%20-%20Platform%20&%20Core/ICall.md) |

---

## 3. Object Liveness & Weak Rooting (`Unity/UnityObject.hpp`)

In Unity, calling `Object.Destroy(obj)` immediately zeroes the native C++ peer pointer (`UnityEngine.Object.m_CachedPtr`) while the managed IL2CPP wrapper shell stays allocated on BoehmGC's heap until collection. Checking only `ptr != nullptr` causes native UAF crashes; `UnityObject.hpp` enforces dual managed + native liveness.

> **See also:** [ManagedTypesAndGC.md](ManagedTypesAndGC.md) · [GcHandle & WriteBarrier](../obsidian_vault/02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [UnityObject & UnityObjectPtr](../obsidian_vault/05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md)

### `Sx::Unity::UnityObject`

Non-owning, trivially copyable handle (`sizeof(UnityObject) == sizeof(void*)`, satisfies `Sx::ManagedHandle`) wrapping `UnityEngine.Object`.

| Member / Signature | Description |
| --- | --- |
| `constexpr UnityObject() noexcept = default`<br>`constexpr UnityObject(std::nullptr_t) noexcept`<br>`constexpr explicit UnityObject(Il2CppObject* raw) noexcept`<br>`constexpr explicit UnityObject(Sx::Object obj) noexcept` | Lightweight handle constructors (zero runtime calls). |
| `constexpr Il2CppObject* Raw() const noexcept` | Returns the raw `Il2CppObject*` pointer. |
| `constexpr bool Valid() const noexcept` | Managed pointer check only (`raw_ != nullptr`); does **not** probe `m_CachedPtr`. |
| `void* CachedPtr() const noexcept` | Reads native `UnityEngine.Object.m_CachedPtr` via `RuntimeLayout::Layout().unityObject.cachedPtr`. |
| `bool IsAlive() const noexcept` | Returns `true` iff `raw_ != nullptr` **and** `CachedPtr() != nullptr`. |
| `explicit operator bool() const noexcept` | Calls `IsAlive()`. Always prefer `if (obj)` over `if (obj.Valid())` on Unity handles. |
| `constexpr bool operator==(const UnityObject& other) const noexcept` | Raw pointer equality (`raw_ == other.raw_`). |
| `Sx::Object AsObject() const noexcept` | Converts to untyped `Sx::Object`. |
| `std::string Name() const` | Reads `UnityEngine.Object.name` (returns empty string if dead). |
| `void SetName(std::string_view newName) const` | Sets `UnityEngine.Object.name`. |
| `int32_t InstanceId() const noexcept` | Invokes `UnityEngine.Object.GetInstanceID()` (`0` if dead). |
| `void Destroy(float delay = 0.0f) const noexcept` | Schedules deferred native destruction (`Object.Destroy(obj, delay)`). |
| `void DestroyImmediate(bool allowDestroyingAssets = false) const noexcept` | Immediate destruction (`Object.DestroyImmediate(obj, allowDestroyingAssets)`). |
| `void DontDestroyOnLoad() const noexcept` | Marks object persistent across scene loads (`Object.DontDestroyOnLoad(obj)`). |

### `Sx::Unity::LockedUnityObject<T = UnityObject>`

Move-only RAII strong GC root returned by `UnityObjectPtr<T>::LockAlive()`. Pins the managed object via `Sx::GcRoot<Il2CppObject>` for the lifetime of the scope so GC cannot collect it while you inspect or mutate it.

| Member / Signature | Description |
| --- | --- |
| `LockedUnityObject() noexcept = default`<br>`explicit LockedUnityObject(Sx::GcRoot<Il2CppObject> root) noexcept` | Default empty handle or takes ownership of a strong `GcRoot`. |
| `bool Valid() const noexcept`<br>`explicit operator bool() const noexcept` | Returns `true` iff `root_.Get() != nullptr && UnityObject(root_.Get()).IsAlive()`. |
| `Il2CppObject* Raw() const noexcept` | Underlying pinned `Il2CppObject*`. |
| `T Get() const noexcept` | Constructs typed handle `T(root_.Get())` (e.g., `GameObject`, `Transform`, `Camera`). |

### `Sx::Unity::UnityObjectPtr<T = UnityObject>`

Long-lived weak reference combining `Sx::GcWeakRef<Il2CppObject>` with `m_CachedPtr` liveness checking. Safe to store globally or across scene unloads without leaking memory.

| Member / Signature | Description |
| --- | --- |
| `UnityObjectPtr() noexcept = default`<br>`explicit UnityObjectPtr(Il2CppObject* raw) noexcept`<br>`explicit UnityObjectPtr(const T& handle) noexcept` | Initializes a weak GC handle targeting `raw` / `handle.Raw()`. |
| `void Reset(Il2CppObject* raw = nullptr) noexcept`<br>`void Reset(const T& handle) noexcept` | Rebinds or releases the underlying weak GC handle. |
| `bool IsAlive() const noexcept`<br>`explicit operator bool() const noexcept` | Non-pinning check: returns `true` iff GC target is still reachable and `m_CachedPtr != nullptr`. |
| `LockedUnityObject<T> LockAlive() const noexcept` | Atomically promotes the weak handle to a strong `Sx::GcRoot<Il2CppObject>` via `weak_.Lock()`, verifies `UnityObject(p).IsAlive()`, and returns an empty `LockedUnityObject<T>` if collected or destroyed. |

---

## 4. Core Scene-Graph & Camera Facades (`Unity/Engine.hpp`)

`Unity/Engine.hpp` imports `Sx::System` math types (`Bounds`, `Color`, `Color32`, `Matrix4x4`, `Quaternion`, `Rect`, `Vector2`, `Vector3`, `Vector4`) directly into `namespace Sx::Unity` and defines 8 core Unity facades.

> **See also:** [Screen & CameraProjection](#7-mobile-accurate-screen--camera-projection-unityscreenhpp) · [Engine Facades Vault Note](../obsidian_vault/05%20-%20Unity%20Engine/Engine%20Facades.md)

### Handle Interface Common to `Transform`, `Component`, `Behaviour`, `GameObject`, `Camera`

Every reference facade in `Engine.hpp` (plus `Collider`, `Rigidbody`, `Shader`, `Material`, `Renderer`, `SkinnedMeshRenderer`, `Animator`, `Texture2D`, and `AssetBundle`) provides:
- `constexpr Handle() noexcept = default`, `constexpr Handle(std::nullptr_t) noexcept`, `constexpr explicit Handle(Il2CppObject*) noexcept`, `constexpr explicit Handle(Sx::Object) noexcept`, `constexpr explicit Handle(UnityObject) noexcept` (plus base-facade constructors on derived types such as `Behaviour(Component)`).
- `Raw()`, `Valid()`, `IsAlive()`, `explicit operator bool() const noexcept` (calls `IsAlive()`), `operator==`, `AsObject()`, `AsUnityObject()`.

### `Sx::Unity::Transform`

Facade over `UnityEngine.Transform`.

| Method | Return / Behavior |
| --- | --- |
| `Position()` / `SetPosition(const Vector3& pos)` | World-space position (`Vector3::Zero()` if dead). |
| `LocalPosition()` / `SetLocalPosition(const Vector3& pos)` | Parent-relative local position. |
| `Rotation()` / `SetRotation(const Quaternion& rot)` | World-space quaternion rotation (`Quaternion::Identity()` if dead). |
| `LocalRotation()` / `SetLocalRotation(const Quaternion& rot)` | Parent-relative local rotation. |
| `EulerAngles()` / `SetEulerAngles(const Vector3& euler)` | World-space Euler angles in degrees. |
| `LocalScale()` / `SetLocalScale(const Vector3& scale)` | Parent-relative scale (`Vector3::One()` if dead). |
| `LossyScale()` | Read-only approximate global scale (`Vector3::One()` if dead). |
| `Forward()` / `Right()` / `Up()` | World-space orthonormal basis vectors. |
| `Parent()` | Parent `Transform` (empty handle if scene root or dead). |
| `SetParent(Transform parent, bool worldPositionStays = true)` | Re-parents transform; cascades `SetParent(Transform, bool)` → `SetParent(Transform)` → `set_parent(Transform)`. |
| `ChildCount()` | Direct child count (`0` if dead). |
| `GetChild(int32_t index)` | Bounds-checked child lookup (`index < 0 \|\| index >= ChildCount()` returns empty `Transform`). |
| `Find(std::string_view name)` | Relative path lookup supporting inactive children (e.g., `"Armature/Hips/Spine/Head"`). |
| `GetGameObject()` | Owning `GameObject`. |

### `Sx::Unity::Component` & `Sx::Unity::Behaviour`

`Component` is the base class for `Behaviour`, `Collider`, `Rigidbody`, and `Renderer`. `Behaviour` inherits `Component` and is the base class for `Animator` (and can wrap any `MonoBehaviour` instance).

| Class | Method | Description |
| --- | --- | --- |
| `Component` | `GetTransform()` | Attached `Transform`. |
| `Component` | `GetGameObject()` | Owning `GameObject`. |
| `Component` | `Tag()` | Unity tag string (`Component.get_tag`). |
| `Behaviour` | `explicit Behaviour(Component comp)` / `AsComponent()` | Explicit conversion from/to `Component`. |
| `Behaviour` | `Enabled()` / `SetEnabled(bool enabled)` | Gets/sets `Behaviour.enabled`. |
| `Behaviour` | `IsActiveAndEnabled()` | Returns `true` iff `Enabled()` and `GetGameObject().ActiveInHierarchy()`. |

### `Sx::Unity::Scene` & `Sx::Unity::SceneManager`

`Scene` is a **4-byte trivially copyable aggregate** (`struct Scene { int32_t handle = 0; ... };`, `std::is_aggregate_v<Scene> == true`) with **no user-declared constructors** so MSVC x64 returns it in `EAX` matching IL2CPP's generated `Scene_t` ABI instead of passing a hidden `sret` pointer.

| Type | Member / Method | Description |
| --- | --- | --- |
| `Scene` | `int32_t handle = 0` | Underlying Unity scene handle (`m_Handle`). |
| `Scene` | `Valid()` / `explicit operator bool()` / `operator==` | Checks `handle != 0 && Scene.IsValid()`. |
| `Scene` | `Name()` / `Path()` | Scene name and asset path (`std::string`). |
| `Scene` | `BuildIndex()` / `IsLoaded()` / `RootCount()` | Build index (`-1` if invalid), loaded state, and root `GameObject` count. |
| `Scene` | `GetRootGameObjects()` | Returns `std::vector<GameObject>` filtered to alive root objects. |
| `SceneManager` | `static Scene ActiveScene() noexcept` | `SceneManager.GetActiveScene()`. |
| `SceneManager` | `static int32_t SceneCount() noexcept` | `SceneManager.sceneCount`. |
| `SceneManager` | `static Scene SceneAt(int32_t index) noexcept` | Bounds-checked `SceneManager.GetSceneAt(index)`. |
| `SceneManager` | `static std::string ActiveSceneName()` | Shorthand for `ActiveScene().Name()`. |
| `SceneManager` | `static void LoadScene(std::string_view sceneName) noexcept`<br>`static void LoadScene(int32_t sceneBuildIndex) noexcept` | Loads scene by name or build index. |

### `Sx::Unity::GameObject`

Facade over `UnityEngine.GameObject`.

| Method | Description |
| --- | --- |
| `Name()` | Forwards to `AsUnityObject().Name()`. |
| `GetTransform()` | Attached `Transform`. |
| `ActiveSelf()` / `ActiveInHierarchy()` / `SetActive(bool active)` | Local and hierarchy active state. |
| `Layer()` / `SetLayer(int32_t layer)` | Unity 0–31 layer index. |
| `Tag()` | Unity tag string (`GameObject.get_tag`). |
| `GetComponent(Sx::Class componentClass)` | Resolves `System.Type` reflection object and invokes `GetComponent(Type)`. |
| `GetComponentByName(std::string_view typeName)` | Invokes `GetComponentByName(string)` / `GetComponent(string)`. |
| `GetComponents(Sx::Class componentClass)` | Returns `std::vector<Component>` of all alive matching components on this `GameObject`. |
| `GetComponentsInChildren(Sx::Class componentClass, bool includeInactive = false)` | Searches self and descendants; automatically falls back from 2-arg `(Type, bool)` to 1-arg `(Type)` if stripped. |
| `GetComponentInParent(Sx::Class componentClass, bool includeInactive = false)` | Searches self and ancestors; automatically falls back from Unity 2020.1+ 2-arg `(Type, bool)` to 2018–2019 1-arg `(Type)`. |
| `static GameObject Find(std::string_view name) noexcept` | Wraps `GameObject.Find(string)` (active objects only). |
| `static GameObject FindByPath(std::string_view path) noexcept` | Strips leading/trailing `/`, searches `GameObject::Find` **and** loaded scene roots (finding inactive roots too), then traverses children via `Transform::Find` (finding inactive children too). |
| `static std::vector<UnityObject> FindObjectsByType(Sx::Class typeClass, bool includeInactive = false)` | Version-adaptive scan: Unity 2022.2+/6000+ `Object.FindObjectsByType(Type, FindObjectsInactive, FindObjectsSortMode.None)` → Unity 2020.1+ `FindObjectsOfType(Type, bool)` → Unity 2018–2019 `FindObjectsOfType(Type)`. Filters out dead `m_CachedPtr` shells. |

### `Sx::Unity::Camera`

Facade over `UnityEngine.Camera`.

| Method | Description |
| --- | --- |
| `GetTransform()` | Attached camera `Transform`. |
| `static Camera Main() noexcept` | `Camera.main` (cache in `UnityObjectPtr<Camera>` on Unity `<2020.2` where `Camera.main` searches by tag). |
| `static Camera Current() noexcept` | `Camera.current` (valid inside render callbacks). |
| `static int32_t AllCamerasCount() noexcept` | `Camera.allCamerasCount`. |
| `WorldToScreenPoint(const Vector3& worldPos)` / `ScreenToWorldPoint(const Vector3& screenPos)` | Direct Unity camera projections (main-thread only; Unity bottom-left pixels). |
| `WorldToCameraMatrix()` / `ProjectionMatrix()` / `ViewProjectionMatrix()` | Camera view matrix, projection matrix, and `ProjectionMatrix() * WorldToCameraMatrix()`. |
| `PixelRect()` / `NormalizedRect()` | Viewport `Rect` in physical pixels or `[0, 1]` normalized coordinates. |
| `HasTargetTexture()` | Returns `true` if `Camera.targetTexture` is alive (use to skip minimap / render-to-texture cameras). |
| `FieldOfView()` / `SetFieldOfView(float fov)` | Vertical field of view in degrees. |
| `NearClipPlane()` / `FarClipPlane()` | Near and far clipping plane distances. |
| `PixelWidth()` / `PixelHeight()` | Camera render target pixel dimensions. |
| `CaptureProjection(bool originTopLeft = true, float dpiScale = 1.0f)` | Captures a plain trivially copyable `CameraProjection` snapshot ready for `TripleSnapshot<T>`. |

### `Sx::Unity::Time`

Static facade over `UnityEngine.Time`:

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

## 5. Zero-HW-Hook Lifecycle Engine (`Unity/Lifecycle.hpp`)

`Sx::Unity::Lifecycle` attaches to Unity's frame loop, `FixedUpdate`, `LateUpdate`, `BeforeRender`, and scene load/unload callbacks with **0 Titanox hardware breakpoint slots** and **0 `.text` patches**. Every frame automatically calls `Sx::Dispatcher::AttachMainThread()`, drains `Sx::Dispatcher::Tick(dispatchBudgetPerFrame)`, and invokes your subscribers with exception isolation. `Start()` registers `Stop()` with `Core/CacheRegistry.hpp` (`Sx::RegisterShutdownHook`) for automatic teardown on `Sx::Shutdown()`.

> **See also:** [Hooking.md](Hooking.md#5-native-patch-free-vtablehook-hookingvtablehookhpp) · [Lifecycle Vault Note](../obsidian_vault/05%20-%20Unity%20Engine/Lifecycle.md) · [Non-JB iOS 6-Hook Budget Strategy](../obsidian_vault/01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md)

### Attach Cascade (`AttachMode`)

| Enum Value | `AttachModeName()` | Mechanism & Behavior |
| --- | --- | --- |
| `AttachMode::Detached` (`0`) | `"Detached"` | Lifecycle is not running. |
| `AttachMode::ExecuteTasksVTable` | `"ExecuteTasksVTable"` | **Tier 1A (Default):** `VTableHook` on `UnityEngine.UnitySynchronizationContext.ExecuteTasks()` (automatically handles Unity `<2021.2` static dummy-`this` vs. `>=2021.2` ABI) + optional `VTableHook` on `SceneManager.Internal_SceneLoaded` / `Internal_SceneUnloaded` when `hookScenes == true`. |
| `AttachMode::PlayerLoop` | `"PlayerLoop"` | **Tier 1B (Strictly Lazy):** Dynamically field-probed `UnityEngine.LowLevel.PlayerLoop` (falling back to `UnityEngine.Experimental.LowLevel.PlayerLoop` on Unity 2018–2019.2) mutated **only** when `OnFixedUpdate` or `OnLateUpdate` is explicitly subscribed — never touched by `Start()` alone, and cleanly unlinked on `Stop()`. |
| `AttachMode::BeforeRenderEvent` | `"BeforeRenderEvent"` | **Tier 1C (Fallback / On-Demand):** Subscribes `Application.onBeforeRender` via `ManagedCallback` + `EventSubscription` when `ExecuteTasks` is absent (or lazily when `OnBeforeRender` is subscribed alongside Tier 1A without double-firing `OnFrame`). |
| `AttachMode::Manual` | `"Manual"` | Fallback mode pumped explicitly by calling `NotifyManualFrame(deltaTime)` (ideal for unit tests or heavily stripped builds). |

### Options, Callback Typedefs & `LifecycleToken`

```cpp
namespace Sx::Unity::Lifecycle {
    struct LifecycleOptions {
        uint32_t dispatchBudgetPerFrame = 64u;
        bool     hookScenes             = true;
    };

    using FrameCallback         = void (*)(float deltaTime, void* userData);
    using SceneLoadedCallback   = void (*)(std::string_view sceneName, int loadMode, void* userData);
    using SceneUnloadedCallback = void (*)(std::string_view sceneName, void* userData);
}
```

**`struct LifecycleToken`** — Move-only RAII subscription handle (`[[nodiscard]]` returned by all `On*` functions). Unsubscribes automatically on destruction or `Reset()`. Explicitly safe to destroy **from inside its own callback**, from **any thread**, or after `Stop()` / `Sx::Shutdown()`.

| Member / Function | Description |
| --- | --- |
| `LifecycleToken()` / `explicit LifecycleToken(uint64_t id)` / `~LifecycleToken()` / move-only | Construct, move, and RAII-unsubscribe. |
| `void Reset() noexcept` | Unsubscribes immediately and clears `Id()` to `0`. |
| `uint64_t Id() const noexcept` / `bool Valid() const noexcept` / `explicit operator bool() const noexcept` | Subscription identity & active state. |
| `AttachMode Start(const LifecycleOptions& opts = {})` | Attaches via Tier 1A → Tier 1C → `Manual` cascade and registers `Stop()` in `CacheRegistry`. Idempotent if already running. |
| `void Stop() noexcept` | Restores all `VTableHook`s, removes injected `PlayerLoop` entries, unsubscribes `onBeforeRender`, and clears caches. |
| `bool IsRunning() noexcept` / `AttachMode ActiveMode() noexcept` | Queries current lifecycle state. |
| `void NotifyManualFrame(float deltaTime = 0.0f) noexcept` | Manually attaches `Dispatcher` main thread, drains `Dispatcher::Tick(budget)`, and dispatches `OnFrame`. |

### Event Subscriptions (C Function Pointer + Zero-`<functional>` Lambda Overloads)

Every subscription function has both a raw C callback overload and a C++20 `requires`-constrained zero-`<functional>` lambda overload:

| Subscription | C Callback Signature | Accepted Lambda Signatures |
| --- | --- | --- |
| `OnFrame` | `OnFrame(FrameCallback cb, void* userData = nullptr)` | `void(float dt)` or `void()` |
| `OnFixedUpdate` | `OnFixedUpdate(FrameCallback cb, void* userData = nullptr)` | `void(float fixedDt)` or `void()` *(triggers lazy Tier 1B `PlayerLoop`)* |
| `OnLateUpdate` | `OnLateUpdate(FrameCallback cb, void* userData = nullptr)` | `void(float dt)` or `void()` *(triggers lazy Tier 1B `PlayerLoop`; best for zero-jitter camera capture)* |
| `OnBeforeRender` | `OnBeforeRender(FrameCallback cb, void* userData = nullptr)` | `void(float dt)` or `void()` *(lazily hooks `Application.onBeforeRender`)* |
| `OnSceneLoaded` | `OnSceneLoaded(SceneLoadedCallback cb, void* userData = nullptr)` | `void(std::string_view name, int loadMode)` or `void(std::string_view name)` |
| `OnSceneUnloaded` | `OnSceneUnloaded(SceneUnloadedCallback cb, void* userData = nullptr)` | `void(std::string_view name)` |

> **Important:** Always store the returned `LifecycleToken`! Discarding it unsubscribes immediately at the end of the full-expression.

---

## 6. Wait-Free Snapshots & Weak Object Cache (`Unity/Snapshot.hpp`)

Never call IL2CPP or Unity APIs from a DX11/DX12/Vulkan/GLES/Metal render thread. Instead, maintain weak handles on the Unity main thread with `UnityObjectCache<T>`, write plain data structs into `TripleSnapshot<T>` on `Lifecycle::OnLateUpdate` / `OnFrame`, and read them wait-free on the render thread.

> **See also:** [TripleSnapshot & ObjectCache Vault Note](../obsidian_vault/05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md) · [ESP & Aimbot Snapshot Recipe](../obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md)

### `Sx::Unity::TripleSnapshot<T>`

Strictly wait-free SPSC (Single-Producer, Single-Consumer) triple buffer using one atomic byte (`state_`, encoding `{readyIdx, dirtyBit}`) and one monotonic `generation_` counter — **0 locks, 0 CAS retry loops, 0 heap allocations on `Read()`/`Publish()`, 0 IL2CPP calls on the consumer**. Non-copyable, non-movable.

| Method | Thread Contract | Description |
| --- | --- | --- |
| `TripleSnapshot() = default`<br>`explicit TripleSnapshot(const T& initialValue)` | Construction | Default-constructs or copies `initialValue` into all 3 buffer slots. |
| `T& WriteSlot() noexcept` | Producer (Unity main thread) | Mutable reference to the inactive back-buffer slot. Clear and reuse `std::vector` capacities inside `T` without reallocating. |
| `void Publish() noexcept` | Producer | Atomically publishes `WriteSlot()` via `state_.exchange(..., acq_rel)`, rotates to the returned spare slot, and increments `Generation()`. |
| `void PublishValue(const T& value)`<br>`void PublishValue(T&& value)` | Producer | Convenience: copies/moves `value` into `WriteSlot()` and calls `Publish()`. |
| `const T& Read() noexcept` | Consumer (render thread) | Wait-free: swaps to the latest published slot if dirty and returns a `const T&` stable until the next `Read()`. |
| `const T& Peek() const noexcept` | Consumer | Inspects the currently held read slot without swapping. |
| `bool HasNew() const noexcept` | Any thread | Returns `true` if a newer unpublished-to-consumer snapshot is waiting. |
| `uint64_t Generation() const noexcept` | Any thread | Monotonically increasing count of completed `Publish()` calls. |

### `Sx::Unity::UnityObjectCache<T = UnityObject>`

Self-compacting, move-only collection of `UnityObjectPtr<T>`. Prevents leaks across scene unloads and prunes dead/collected entries in a single linear pass.

| Method | Description |
| --- | --- |
| `UnityObjectCache() noexcept = default` / move-only | Empty construction and move transfer (`copy` deleted). |
| `bool Add(T obj)` | Verifies `UnityObject(obj.Raw()).IsAlive()` and appends a `UnityObjectPtr<T>`. Returns `false` and ignores null/dead handles. |
| `void Clear() noexcept` / `void Reserve(size_t capacity)` | Empties or pre-allocates internal vector capacity. |
| `size_t PruneDead() noexcept` | Linearly compacts out all GC-collected or Unity-destroyed entries; returns number removed. |
| `template <typename Fn> void ForEachAlive(Fn&& fn)` | Linearly compacts dead entries while invoking `fn` with each live entry strongly pinned via `LockedUnityObject<T>` for the duration of the callback. Accepts callbacks taking `T` **or** `const LockedUnityObject<T>&`, returning `void` **or** `bool` (`false` stops early while preserving unvisited tail entries). |
| `size_t AliveCount() const noexcept` | Counts currently alive entries without compacting. |
| `size_t Size() const noexcept` / `bool Empty() const noexcept` | Total stored slot count (alive + not-yet-pruned dead) and emptiness test. |
| `std::span<const UnityObjectPtr<T>> Entries() const noexcept` | Read-only view over stored weak entries. |

---

## 7. Mobile-Accurate Screen & Camera Projection (`Unity/Screen.hpp`)

`Unity/Screen.hpp` combines platform-aware `Screen` DPI/notch queries with a trivially copyable `CameraProjection` snapshot built for render-thread projection at 1000+ FPS.

> **See also:** [Screen & CameraProjection Vault Note](../obsidian_vault/05%20-%20Unity%20Engine/Screen%20&%20CameraProjection.md)

### `namespace Sx::Unity::Screen`

| Function | Description |
| --- | --- |
| `int32_t Width() noexcept` | Physical framebuffer width in pixels (`UnityEngine.Screen.width`). |
| `int32_t Height() noexcept` | Physical framebuffer height in pixels (`UnityEngine.Screen.height`). |
| `float Dpi() noexcept` | Reported screen DPI (`UnityEngine.Screen.dpi`; may be `0.0f` on desktop/emulators). |
| `float ScaleFactor() noexcept` | Platform-aware logical scale (`1.0f` if `Dpi() <= 0`): **iOS** Retina buckets (`>= 380` → `3.0f`, `>= 210` → `2.0f`, else `1.0f`), **Android** `dpi / 160.0f`, **Desktop** `dpi / 96.0f`. |
| `System::Rect SafeArea() noexcept` | Usable screen rect avoiding iOS notch / Dynamic Island / Android display cutouts (Unity bottom-left physical pixels; falls back to `{0, 0, Width(), Height()}` if stripped). |

### `Sx::Unity::CameraProjection`

Guaranteed `std::is_trivially_copyable_v<CameraProjection>` for wait-free transport in `TripleSnapshot<T>`.

| Field / Method | Type / Signature | Description |
| --- | --- | --- |
| `viewMatrix`, `projMatrix`, `viewProj` | `System::Matrix4x4` | `worldToCameraMatrix`, `projectionMatrix`, and pre-multiplied `projMatrix * viewMatrix`. |
| `pixelRect` | `System::Rect` | Unity bottom-left physical pixel viewport (honors split-screen, letterboxing, pillarboxing, notches). |
| `screenWidth`, `screenHeight` | `float` | Full screen physical dimensions (used for top-left Y-flip when resizing/rotating). |
| `dpiScale` | `float` (`1.0f`) | Coordinate divisor: pass `1.0f` for physical pixel overlays (DX11/DX12/Android GLES/Vulkan) or `Screen::ScaleFactor()` for logical UIKit/Metal point overlays on iOS. |
| `originTopLeft` | `bool` (`true`) | `true` = D3D / Metal / ImGui top-left (`y = 0` at top); `false` = OpenGL / Unity bottom-left (`y = 0` at bottom). |
| `valid` | `bool` (`false`) | `true` iff viewport dimensions are positive and `viewProj` is non-zero. |
| `FromMatrices(...)` | `static CameraProjection FromMatrices(const Matrix4x4& view, const Matrix4x4& proj, const Rect& pixelRect, float screenW, float screenH, float dpiScale = 1.0f, bool originTopLeft = true) noexcept` | Builds and validates a `CameraProjection`, computing `viewProj = proj * view`. |
| `WorldToViewport(...)` | `bool WorldToViewport(const Vector3& worldPos, Vector3& outViewport) const noexcept` | Maps `worldPos` into Unity viewport space (`x, y` in `[0, 1]` bottom-left, `z = NDC depth`). Returns `false` if `!valid` or behind camera (`clip.w <= 1e-6f`). |
| `WorldToScreen(...)` | `bool WorldToScreen(const Vector3& worldPos, Vector3& outScreen) const noexcept` | Maps `worldPos` into screen coordinates honoring `pixelRect`, `originTopLeft`, and `dpiScale` (`outScreen.z = NDC depth`). Returns `false` if behind camera. |
| `WorldBoundsToScreenRect(...)` | `bool WorldBoundsToScreenRect(const Bounds& bounds, Rect& outRect) const noexcept` | Projects all 8 AABB corners into a tight 2D `Rect`. **Clip-space near-plane edge clipping:** when an AABB straddles the camera plane (`0 < visibleCount < 8`), all 12 AABB edges crossing `w = 1e-3f` are clipped in homogeneous clip space so close-up ESP boxes never explode or invert. Returns `false` only when all 8 corners are behind the camera. |

---

## 8. Opt-In C++20 Frame-Paced Coroutines (`Unity/Coroutine.hpp`)

Controlled by `SX_ENABLE_COROUTINES` in `config.h` (defaults to **`0`** — zero `<coroutine>` header inclusion, compiling `CoroHandle`, `CancelAllCoroutines()`, `ActiveCoroutineCount()`, and `StartManagedCoroutine()` to minimal inline no-op stubs). When `SX_ENABLE_COROUTINES == 1`, `Sx::Unity::Coro<T>` runs frame-paced C++20 coroutines directly on Unity's main thread driven by `Unity::Lifecycle::OnFrame`.

> **See also:** [Coroutines Vault Note](../obsidian_vault/05%20-%20Unity%20Engine/Coroutines.md) · [ModernTypes (`AsyncOperation`, `Task<T>`)](../obsidian_vault/04%20-%20System%20Types/ModernTypes.md)

### `enum class CoroStatus : uint8_t`

`Created = 0`, `Running = 1`, `Completed = 2`, `Canceled = 3`, `Faulted = 4`.

### `Sx::Unity::CoroHandle` & `Sx::Unity::Coro<T = void>`

Both `Coro<T>` (including explicit `Coro<void>` specialization) and `CoroHandle` are **move-only RAII cancellation handles**: destroying an active handle cancels the coroutine automatically unless `.Detach()` is called. All active coroutines also auto-cancel on bound `UnityObject` death or `Sx::Shutdown()`.

| Type | Member / Method | Description |
| --- | --- | --- |
| `CoroHandle` | `Cancel()` / `Detach()` | Explicitly cancels or releases RAII cancellation ownership (fire-and-forget; still auto-cancels on bound object death or `Sx::Shutdown()`). |
| `CoroHandle` | `Valid()`, `Status()`, `IsRunning()`, `IsDone()`, `IsCanceled()`, `IsFaulted()`, `explicit operator bool()` | Lifecycle status inspection (`operator bool()` returns `Valid() && !IsDone()`). |
| `Coro<T>` | `Start()` / `Cancel()` / `Detach()` / `TakeHandle()` | Schedules on `Lifecycle::OnFrame` and runs synchronously up to the first suspension point (matching Unity's `StartCoroutine`), cancels, detaches, or transfers RAII ownership to a `CoroHandle` while keeping `Result()` readable on `Coro<T>`. |
| `Coro<T>` | `Valid()`, `Status()`, `IsRunning()`, `IsDone()`, `IsCanceled()`, `IsFaulted()`, `Exception()` | Status and captured `std::exception_ptr` (when `Faulted`). |
| `Coro<T>` *(non-void)* | `HasResult()`, `TryGetResult(T& outValue)`, `Result()` | Retrieves `co_return` value once `Status() == CoroStatus::Completed`. |
| `Coro<T>` | `operator co_await() && noexcept` | Supports nested `T val = co_await ChildCoro();` (or `co_await VoidChildCoro();`) inside another `Coro<R>`, rethrowing child exceptions on resume. |

### Frame-Paced Awaitables & Launch Functions

| Function / Awaiter | Description |
| --- | --- |
| `NextFrame()` (`WaitFramesAwaiter{1}`) | Suspends until the next `Lifecycle::OnFrame` tick. |
| `WaitFrames(uint32_t frameCount)` | Suspends for `frameCount` frames (`0` completes immediately without suspending). |
| `WaitSeconds(float seconds)` | Accumulates `deltaTime` across frames (`<= 0` or non-finite completes immediately). |
| `WaitUntil(bool (*pred)(void*), void* userData = nullptr)`<br>`WaitUntil(Pred&& pred)` | Suspends until `pred` returns `true` (lambda awaiter lives inside the coroutine frame — zero heap allocation). |
| `WaitWhile(bool (*pred)(void*), void* userData = nullptr)`<br>`WaitWhile(Pred&& pred)` | Suspends while `pred` returns `true` (resumes when `false`). |
| `BoundTo(UnityObject obj)`<br>`BoundTo(const HandleT& handle)` *(any handle with `.AsUnityObject()`)* | Binds coroutine lifetime to `obj` via `UnityObjectPtr`. If `obj` is alive, binds and continues on the **same frame** without wasting a tick; if already dead (or destroyed on any future frame), immediately cancels the coroutine cleanly. |
| `co_await asyncOp` / `co_await task` | Hooks `CoroPromiseBase::SuspendUntilPoll()` to await `Sx::AsyncOperation` and `Sx::Task<T>` with GC-pinned polling on Unity's main thread. |
| `CoroHandle StartCoroutine(Coro<T>&& coro)` | Starts `coro` immediately up to its first suspend point and returns its RAII `CoroHandle`. |
| `void CancelAllCoroutines() noexcept` | Cancels all active coroutines (auto-registered for `Sx::Shutdown()`). |
| `size_t ActiveCoroutineCount() noexcept` | Number of currently scheduled/running coroutines. |
| `Sx::Object StartManagedCoroutine(Behaviour owner, Sx::Object ienumerator) noexcept` | Thin interop wrapper invoking `MonoBehaviour.StartCoroutine(IEnumerator)`. |

---

## 9. 3D & 2D Physics Facades (`Unity/Physics.hpp`)

All physics facades degrade gracefully (returning `false` / defaults) when `UnityEngine.PhysicsModule` or `UnityEngine.Physics2DModule` is stripped, probe `RaycastHit`/`RaycastHit2D` field offsets dynamically across Unity 2018–6000+, and specialize `Sx::System::TypeMapTraits` for `Ray`, `LayerMask`, `Collider`, and `Rigidbody`.

> **See also:** [Physics Vault Note](../obsidian_vault/05%20-%20Unity%20Engine/Physics.md)

### Value Structs (`Ray`, `LayerMask`, `RaycastHit`, `RaycastHit2D`)

| Struct | Layout / Members | Methods |
| --- | --- | --- |
| `Ray` | 24 B trivially copyable (`Vector3 origin`, `Vector3 direction{0,0,1}`) | `Ray()`, `Ray(origin, direction)`, `static Normalized(origin, direction)`, `GetPoint(float distance)`, `operator==`. |
| `LayerMask` | 4 B trivially copyable (`int32_t value = 0`, `static constexpr int32_t All = ~0`) | `LayerMask()`, `LayerMask(int32_t)`, `operator int32_t()`, `operator==`, `static FromLayer(int32_t layer)`, `static NameToLayer(std::string_view)`, `static LayerToName(int32_t)`, `static GetMask(std::span<const std::string_view>)`. |
| `RaycastHit` | `Vector3 point`, `Vector3 normal`, `float distance`, `Vector2 textureCoord`, `int32_t colliderId`, `Collider collider` | Dynamically field-probed from managed `UnityEngine.RaycastHit`. |
| `RaycastHit2D` | `Vector2 point`, `Vector2 normal`, `float distance`, `float fraction`, `int32_t colliderId`, `Component collider` | Dynamically field-probed from managed `UnityEngine.RaycastHit2D`. |

### Component Facades (`Collider`, `Rigidbody`) & Static Facades (`Physics`, `Physics2D`)

| Class | Inherits | Methods |
| --- | --- | --- |
| `Collider` | `Component` | `AsComponent()`, `Bounds()`, `Enabled()` / `SetEnabled(bool)`, `IsTrigger()` / `SetIsTrigger(bool)`, `AttachedRigidbody()`. |
| `Rigidbody` | `Component` | `AsComponent()`, `Position()` / `SetPosition`, `Rotation()` / `SetRotation`, `Velocity()` / `SetVelocity` *(auto-probes Unity 6 `linearVelocity` → legacy `velocity`)*, `AngularVelocity()` / `SetAngularVelocity`, `Drag()` / `SetDrag` *(auto-probes Unity 6 `linearDamping` → legacy `drag`)*, `Mass()` / `SetMass`, `UseGravity()` / `SetUseGravity`, `IsKinematic()` / `SetIsKinematic`, `AddForce(const Vector3& force, int32_t forceMode = 0)`. |
| `Physics` | *(static)* | `Raycast(origin, direction, outHit, maxDistance = 1e30f, layerMask = LayerMask::All)`<br>`Raycast(ray, outHit, maxDistance = 1e30f, layerMask = LayerMask::All)`<br>`Raycast(origin, direction, maxDistance = 1e30f, layerMask = LayerMask::All)`<br>`Linecast(start, end, outHit, layerMask = LayerMask::All)`<br>`Linecast(start, end, layerMask = LayerMask::All)`<br>`OverlapSphere(position, radius, layerMask = LayerMask::All)` → `std::vector<Collider>`<br>`Gravity()` / `SetGravity(const Vector3&)`. |
| `Physics2D` | *(static)* | `Raycast(origin, direction, outHit, distance = 1e30f, layerMask = LayerMask::All)`<br>`Gravity()` / `SetGravity(const Vector2&)`. |

---

## 10. Rendering, Shaders, Bones & GPU Texture Readback (`Unity/Rendering.hpp`)

Specializes `Sx::System::TypeMapTraits` for `Shader`, `Material`, `Renderer`, `SkinnedMeshRenderer`, `Animator`, and `Texture2D`.

> **See also:** [Rendering & Shaders Vault Note](../obsidian_vault/05%20-%20Unity%20Engine/Rendering%20&%20Shaders.md)

### `enum class HumanBodyBones : int32_t`

Matches `UnityEngine.HumanBodyBones` across Unity 2018–6000+: `Hips = 0`, `LeftUpperLeg = 1`, `RightUpperLeg = 2`, `LeftLowerLeg = 3`, `RightLowerLeg = 4`, `LeftFoot = 5`, `RightFoot = 6`, `Spine = 7`, `Chest = 8`, `Neck = 9`, `Head = 10`, `LeftShoulder = 11`, `RightShoulder = 12`, `LeftUpperArm = 13`, `RightUpperArm = 14`, `LeftLowerArm = 15`, `RightLowerArm = 16`, `LeftHand = 17`, `RightHand = 18`, `LeftToes = 19`, `RightToes = 20`, `LeftEye = 21`, `RightEye = 22`, `Jaw = 23`, `UpperChest = 54`, `LastBone = 55`.

### Rendering Facades

| Class | Inherits | Methods |
| --- | --- | --- |
| `Shader` | `ManagedHandleTag` | `Name()`, `static Shader Find(std::string_view name) noexcept`. |
| `Material` | `ManagedHandleTag` | `Name()`, `GetShader()` / `SetShader(Shader)`, `SetColor(propName\|propId, color)`, **`SetColorAny(const Color&)`** *(writes both URP/HDRP `"_BaseColor"` and Built-in `"_Color"`)*, `GetColor(propName\|propId)`, `SetFloat(propName\|propId, val)` / `GetFloat(propName)`, `SetInt(propName\|propId, val)` / `GetInt(propName)`, `HasProperty(std::string_view)`. |
| `Renderer` | `Component` | `AsComponent()`, `Enabled()` / `SetEnabled(bool)`, `Bounds()`, `SharedMaterial()` / `SetSharedMaterial(Material)`, `Material()` / `SetMaterial(Material)`, `IsVisible()`. |
| `SkinnedMeshRenderer` | `Renderer` | `AsRenderer()`, `Bones()` → `System::Array<Transform>`, `RootBone()` → `Transform`. |
| `Animator` | `Behaviour` | `AsBehaviour()`, `GetBoneTransform(int32_t)` / `GetBoneTransform(HumanBodyBones)`, `IsHuman()`. |
| `Texture2D` | `ManagedHandleTag` | `Name()`, `Width()`, `Height()`, `IsReadable()`, `EncodeToPNG()` *(probes `UnityEngine.ImageConversion.EncodeToPNG` → legacy `Texture2D.EncodeToPNG`)*, **`ReadBackPNG()`** *(GPU-safe readback via `RenderTexture.GetTemporary` + `Graphics.Blit` + `ReadPixels` with RAII restoration of `RenderTexture.active`; works on non-readable & GPU-compressed textures)*. |

---

## 11. Unity Services: Application, Input, Cursor, Prefs, Resources, Bundles & JSON (`Unity/Services.hpp`)

Specializes `Sx::System::TypeMapTraits` for `AssetBundle`.

> **See also:** [Unity Services Vault Note](../obsidian_vault/05%20-%20Unity%20Engine/Unity%20Services.md)

### `enum class CursorLockMode : int32_t`

`None = 0`, `Locked = 1`, `Confined = 2`.

### Service Facades

| Class | Kind | Methods |
| --- | --- | --- |
| `Application` | Static | `Version()`, `UnityVersion()`, `ProductName()`, `Identifier()`, `PersistentDataPath()`, `TargetFrameRate()` / `SetTargetFrameRate(int32_t)`, `IsFocused()`. |
| `Input` | Static | `GetKey(int32_t keyCode)`, `GetKeyDown(int32_t)`, `GetKeyUp(int32_t)`, `GetMouseButton(int32_t)`, `GetMouseButtonDown(int32_t)`, `MousePosition()` → `Vector3`, `TouchCount()`, `UsesNewInputSystem()` *(detects whether legacy `UnityEngine.Input` was stripped/replaced by `UnityEngine.InputSystem`)*. |
| `Cursor` | Static | `Visible()` / `SetVisible(bool)`, `LockState()` → `CursorLockMode`, `SetLockState(CursorLockMode)` / `SetLockState(int32_t)`. |
| `PlayerPrefs` | Static | `GetInt(key, defaultValue = 0)` / `SetInt(key, val)`, `GetFloat(key, defaultValue = 0.0f)` / `SetFloat(key, val)`, `GetString(key, defaultValue = {})` / `SetString(key, val)`, `HasKey(key)`, `DeleteKey(key)`, `Save()`. |
| `Resources` | Static | `FindObjectsOfTypeAll(Sx::Class typeClass)` → `std::vector<UnityObject>`, `Load(std::string_view path, Sx::Class typeClass = {})` → `UnityObject`. |
| `AssetBundle` | `ManagedHandleTag` | `Name()`, `static AssetBundle LoadFromFile(std::string_view path)`, `LoadAsset(std::string_view name, Sx::Class typeClass = {})`, `Unload(bool unloadAllLoadedObjects = false)`. |
| `Json` | Static | `ToJson(Sx::Object obj, bool pretty = false)`, `FromJson(std::string_view json, Sx::Class typeClass)` *(uses `UnityEngine.JsonUtility` with automatic fallback to `Newtonsoft.Json.JsonConvert` if shipped)*. |

---

## 12. Main-Thread Dispatcher (`Core/UnityDispatcher.hpp`), `ICall` (`Core/ICall.hpp`) & `Math` (`System/Math.hpp`)

### `namespace Sx::Dispatcher` (`Core/UnityDispatcher.hpp`)

Automatically ticked by `Unity::Lifecycle` every frame (or pump `Tick(maxTasks)` manually from any main-thread hook):

| Function | Description |
| --- | --- |
| `void AttachMainThread() noexcept` | Records the calling thread as Unity's main thread (also called automatically by `Tick()`). |
| `bool HasMainThread() noexcept` / `bool IsMainThread() noexcept` | Queries main-thread registration and identity. |
| `void Post(std::function<void()> task)` | Fire-and-forget enqueue onto Unity's main thread. |
| `bool RunSync(std::function<void()> task, uint32_t timeoutMs = 5000)` | Runs `task` synchronously on the main thread (deadlock-safe: executes inline if already on main thread). Returns `false` on timeout or shutdown. |
| `auto RunSyncResult(Fn&& fn, uint32_t timeoutMs = 5000)` | Returns `bool` for `void` callables or `std::optional<Ret>` for value-returning callables. Heap-allocates `ResultBox<Ret>` via `std::shared_ptr` so stack UAF is structurally impossible even if a slow task finishes after timeout. |
| `size_t Tick(size_t maxTasks = 0) noexcept` | Drains up to `maxTasks` (`0` = all queued) on Unity's main thread; returns count executed. |
| `size_t PendingCount() noexcept` / `void Shutdown() noexcept` / `void Reset() noexcept` | Queue inspection and `Sx::Shutdown()`/`Sx::Init()` lifecycle hooks. |

### `Sx::CachedICall<Ret(Args...)>` & `ResolveICall` (`Core/ICall.hpp`)

| Symbol | Description |
| --- | --- |
| `void* ResolveICallRaw(const char* name) noexcept` | Direct `il2cpp_resolve_icall` wrapper. |
| `template <typename FnPtr> FnPtr ResolveICall(const char* name) noexcept` | Typed `il2cpp_resolve_icall` wrapper. |
| `CachedICall<Ret(Args...)>` | Atomic acquire/release one-time `il2cpp_resolve_icall` cache (`explicit CachedICall(const char* name)`, `Resolve()`, `Valid()`, `operator bool()`, `operator()(Args...)`, `Reset()`, `Name()`). |

> **Unity 6 (`6000+`) Caution:** Never invoke Unity 6 `*_Injected` internal calls directly with raw `Il2CppObject*` pointers — Unity 6 marshals `UnityEngine.Object` via `MarshalledUnityObject` pointers (check `Sx::Layout().unity6MarshalledICalls`). Prefer managed wrapper methods or `Sx::Unity::*` facades instead.

### `Math` Suite (`System/Math.hpp`)

Exact ABI-matching value types imported into `Sx::Unity`: `Vector2`, `Vector3`, `Vector4`, `Quaternion` (including Unity intrinsic Y-X-Z `ToEuler()` with gimbal-lock handling), `Color`, `Color32`, `Rect`, `Bounds`, and `Matrix4x4`. See [ManagedTypesAndGC.md](ManagedTypesAndGC.md) and [Math Suite](../obsidian_vault/04%20-%20System%20Types/Math%20Suite.md).

---

## 13. Real-World C++20 Examples

### Example 1: Zero-Jitter ESP & Visibility-Checked Aimbot Pipeline (`Lifecycle` + `TripleSnapshot` + `Physics` + `Animator`)

```cpp
#include "./SxIL2CPP_v2/unity.h"
#include <vector>

struct EspTarget {
    Sx::Unity::Vector3 headWorld;
    Sx::Unity::Bounds  bounds;
    bool               visible = false;
};

struct EspFrame {
    Sx::Unity::CameraProjection cam{};
    std::vector<EspTarget>      targets; // capacity reused across frames
};

static Sx::Unity::TripleSnapshot<EspFrame>              g_esp;
static Sx::Unity::UnityObjectCache<Sx::Unity::Animator> g_enemies;
static Sx::Unity::UnityObjectPtr<Sx::Unity::Camera>     g_cachedCam;
static Sx::Unity::Lifecycle::LifecycleToken             g_lateTok;
static Sx::Unity::Lifecycle::LifecycleToken             g_sceneTok;

void StartEspPipeline() {
    using namespace Sx::Unity;

    // 0 Titanox HW breakpoint slots used!
    Lifecycle::Start({ .dispatchBudgetPerFrame = 64u, .hookScenes = true });

    g_sceneTok = Lifecycle::OnSceneUnloaded([](std::string_view) {
        g_enemies.Clear();
        g_cachedCam.Reset();
    });

    // Capture in LateUpdate (after animations & follow-camera scripts update Transforms)
    g_lateTok = Lifecycle::OnLateUpdate([](float /*dt*/) {
        EspFrame& dst = g_esp.WriteSlot();
        dst.targets.clear();

        auto lockedCam = g_cachedCam.LockAlive();
        Camera cam = lockedCam ? lockedCam.Get() : Camera::Main();
        if (cam && !lockedCam) {
            g_cachedCam.Reset(cam);
        }
        if (!cam || cam.HasTargetTexture()) {
            dst.cam = {};
            g_esp.Publish();
            return;
        }

#if SX_PLATFORM_IOS
        const float scale = Screen::ScaleFactor(); // UIKit/Metal logical points
#else
        const float scale = 1.0f;                  // DX11/DX12/Android physical pixels
#endif
        dst.cam = cam.CaptureProjection(/*originTopLeft=*/true, scale);
        const Vector3 eyePos = cam.GetTransform().Position();
        const int32_t worldMask = LayerMask::FromLayer(0); // Default world geometry layer

        g_enemies.ForEachAlive([&](Animator anim) {
            Transform head = anim.IsHuman() ? anim.GetBoneTransform(HumanBodyBones::Head) : anim.GetTransform();
            if (!head) return;

            const Vector3 headPos = head.Position();
            const Vector3 rootPos = anim.GetTransform().Position();
            const bool los = !Physics::Linecast(eyePos, headPos, worldMask);

            dst.targets.push_back(EspTarget{
                headPos,
                Bounds{ rootPos + Vector3{0.0f, 0.9f, 0.0f}, Vector3{0.8f, 1.8f, 0.8f} },
                los,
            });
        });

        g_esp.Publish(); // Wait-free O(1) handoff
    });
}

// Render thread (ImGui / DX11 / Metal / Vulkan) — ZERO IL2CPP calls!
void RenderEspOverlay() {
    const EspFrame& snap = g_esp.Read();
    if (!snap.cam.valid) return;

    for (const EspTarget& t : snap.targets) {
        Sx::Unity::Rect box{};
        if (snap.cam.WorldBoundsToScreenRect(t.bounds, box)) {
            // Draw 2D box at (box.x, box.y, box.width, box.height); color by t.visible
        }
        Sx::Unity::Vector3 headScreen{};
        if (snap.cam.WorldToScreen(t.headWorld, headScreen)) {
            // Draw head marker at (headScreen.x, headScreen.y)
        }
    }
}
```

### Example 2: URP/Built-In Chams Tint & GPU-Safe Texture PNG Readback (`Rendering.hpp`)

```cpp
void HighlightEnemyAndDumpIcon(Sx::Unity::GameObject enemy, Sx::Unity::Texture2D iconTex) {
    using namespace Sx::Unity;

    const Sx::Class rendCls = Sx::Image::UnityCore().GetClass("UnityEngine", "Renderer");
    for (Component comp : enemy.GetComponentsInChildren(rendCls, /*includeInactive=*/false)) {
        Renderer rend(comp);
        if (Material mat = rend.Material()) {
            // Works on BOTH URP/HDRP (_BaseColor) and Built-in RP (_Color)!
            mat.SetColorAny(Color{ 1.0f, 0.15f, 0.15f, 1.0f });
        }
    }

    if (iconTex) {
        // ReadBackPNG succeeds even when Texture2D.IsReadable() == false or GPU-compressed!
        Sx::System::ByteArray png = iconTex.IsReadable() ? iconTex.EncodeToPNG() : iconTex.ReadBackPNG();
        if (png.Valid()) {
            SX_LOG_INFO("Texture", "Captured %s (%dx%d): %zu PNG bytes",
                        iconTex.Name().c_str(), iconTex.Width(), iconTex.Height(), png.Length());
        }
    }
}
```

### Example 3: Object-Bound C++20 Frame-Paced Coroutine (`SX_ENABLE_COROUTINES=1`)

```cpp
#if SX_ENABLE_COROUTINES
Sx::Unity::Coro<int> DelayedTeleportAndLoad(Sx::Unity::GameObject player, Sx::AsyncOperation sceneOp) {
    using namespace Sx::Unity;

    // Auto-cancels immediately if `player` is destroyed on any frame (zero wasted frame if alive)
    co_await BoundTo(player);
    co_await WaitSeconds(1.0f);
    co_await WaitUntil([&] { return player.ActiveInHierarchy(); });

    if (Transform tr = player.GetTransform()) {
        tr.SetPosition(tr.Position() + Vector3{ 0.0f, 5.0f, 0.0f });
    }

    co_await NextFrame();
    co_await sceneOp; // GC-pinned awaiter for UnityEngine.AsyncOperation (also supports Sx::Task<T>)
    co_return Time::FrameCount();
}

static Sx::Unity::CoroHandle g_activeCoro;

void TriggerSequence(Sx::Unity::GameObject player, Sx::AsyncOperation op) {
    g_activeCoro = Sx::Unity::StartCoroutine(DelayedTeleportAndLoad(player, op));
}
#endif
```
