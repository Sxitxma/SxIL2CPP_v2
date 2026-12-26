# Unity Helpers (`Sx::Unity`)

`Sx::Unity` provides lightweight C++20 wrappers for Unity 2018 through Unity 6 (6000+) engine types, frame callbacks, render-thread snapshots, camera projection, coroutines, physics, rendering, and engine services. Use it to read or modify scenes, run per-frame logic without hardware hooks, and safely pass game data to overlays.

Include `#include "./SxIL2CPP_v2/unity.h"` (or `#include "./SxIL2CPP_v2/include.h"`). All 9 headers under `include/SxIL2CPP/Unity/` are enabled by default except `Coroutine.hpp` (`SX_ENABLE_COROUTINES=1`).

> **See also:** [All 80 Features Index](APIReference.md) · [GettingStarted.md](GettingStarted.md) · [ManagedTypesAndGC.md](ManagedTypesAndGC.md) · [Hooking.md](Hooking.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md)

## Feature Guides

Each Unity helper below has its own short guide with quick examples. For the full catalog, see the [All 80 Features Index](APIReference.md).

| Feature Guide | Header | What it covers |
| --- | --- | --- |
| [UnityObject](features/unity/UnityObject.md) | `Unity/UnityObject.hpp` | Alive checks (`m_CachedPtr`) and `UnityObjectPtr<T>` weak handles |
| [Engine](features/unity/Engine.md) | `Unity/Engine.hpp` | `GameObject`, `Transform`, `Component`, `Behaviour`, `Camera`, `Time`, `SceneManager` |
| [Lifecycle](features/unity/Lifecycle.md) | `Unity/Lifecycle.hpp` | Zero-HW-hook frame callbacks, scene events, auto `Dispatcher` pump |
| [Snapshot & Object Cache](features/unity/Snapshot.md) | `Unity/Snapshot.hpp` | Lock-free `TripleSnapshot<T>` for render threads and `UnityObjectCache<T>` |
| [Screen & CameraProjection](features/unity/Screen.md) | `Unity/Screen.hpp` | Screen size, DPI scale, notch safe area, thread-safe `WorldToScreen` |
| [`Coro<T>` (Coroutines)](features/unity/Coroutine.md) | `Unity/Coroutine.hpp` | Opt-in C++20 coroutines (`WaitSeconds`, `WaitUntil`, `BoundTo`) |
| [Physics (3D & 2D)](features/unity/Physics.md) | `Unity/Physics.hpp` | `Physics`, `Physics2D`, raycasts, overlap spheres, `Collider`, `Rigidbody` |
| [Rendering, Bones & Textures](features/unity/Rendering.md) | `Unity/Rendering.hpp` | `Animator` bones, `Renderer`, `Material`, `Shader`, PNG texture export |
| [Unity Services](features/unity/Services.md) | `Unity/Services.hpp` | `Application`, `Input`, `Cursor`, `PlayerPrefs`, `Resources`, `AssetBundle`, `Json` |

---

## 1. Object Liveness & Weak Pointers (`Unity/UnityObject.hpp`)

`UnityObject` is a pointer-sized wrapper over `UnityEngine.Object` that checks both the C# pointer and Unity's native `m_CachedPtr`. Use `UnityObjectPtr<T>` to store long-lived references across frames or scene unloads without leaking memory or crashing on destroyed objects. → Full guide: [UnityObject](features/unity/UnityObject.md)

| API | What it does |
| --- | --- |
| `UnityObject::IsAlive()` / `IsAliveSafe()` / `operator bool()` | Returns `true` only if both the C# object and native `m_CachedPtr` are alive (`IsAliveSafe()` uses `SafeMem::ReadNoFault` on untrusted pointers) |
| `Name()`, `SetName()`, `InstanceId()`, `Destroy()`, `DestroyImmediate()`, `DontDestroyOnLoad()` | Common `UnityEngine.Object` helpers |
| `UnityObjectPtr<T>` (`Reset`, `IsAlive`, `LockAlive`) | Weak GC reference + alive check; `LockAlive()` pins the object in a `LockedUnityObject<T>` |
| `LockedUnityObject<T>` (`Valid`, `Get`, `Raw`) | Move-only guard keeping the object pinned while you use `locked.Get()` |

**Must know:** Always check `if (obj)` (not `obj.Valid()`), because `Object.Destroy()` clears `m_CachedPtr` while the C# wrapper stays non-null until GC runs. Store `UnityObjectPtr<T>` across frames/scenes and call `LockAlive()` before touching it.

```cpp
#include "./SxIL2CPP_v2/unity.h"

static Sx::Unity::UnityObjectPtr<Sx::Unity::GameObject> g_player;

void CacheAndUsePlayer(Sx::Unity::GameObject found) {
    if (found) g_player.Reset(found); // Checks IsAlive()
    if (auto pinned = g_player.LockAlive()) {
        Sx::Unity::GameObject player = pinned.Get();
        SX_LOG_INFO("Player", "Alive: %s (id=%d)", player.Name().c_str(), player.AsUnityObject().InstanceId());
    }
}
```

## 2. Objects, Transforms, Camera, Time & Scenes (`Unity/Engine.hpp`)

`Engine.hpp` wraps Unity's core scene graph (`GameObject`, `Transform`, `Component`, `Behaviour`, `Camera`, `Time`, `Scene`, `SceneManager`) and exposes `Sx::System` math types (`Vector2`, `Vector3`, `Quaternion`, `Bounds`, `Rect`, `Color`, `Matrix4x4`) in `Sx::Unity`. Use it to find objects, move transforms, inspect cameras, and read or change game time. → Full guide: [Engine](features/unity/Engine.md)

| Type | Key methods |
| --- | --- |
| `GameObject` | `IsAlive`, `IsAliveSafe`, `Find`, `FindByPath`, `FindObjectsByType(cls, includeInactive)`, `GetTransform`, `GetComponent`, `GetComponentsInChildren`, `ActiveInHierarchy`, `SetActive`, `Layer`, `Tag` |
| `Transform` | `IsAlive`, `IsAliveSafe`, `Position`/`SetPosition`, `LocalPosition`, `Rotation`/`SetRotation`, `EulerAngles`, `LocalScale`, `Forward`/`Right`/`Up`, `Parent`/`SetParent`, `ChildCount`, `GetChild`, `Find`, `GetGameObject` |
| `Component` / `Behaviour` | `IsAlive`, `IsAliveSafe`, `GetTransform`, `GetGameObject`, `Tag`; `Behaviour` adds `Enabled`, `SetEnabled`, `IsActiveAndEnabled` |
| `Camera` | `IsAlive`, `IsAliveSafe`, `Main`, `Current`, `AllCamerasCount`, `CaptureProjection(originTopLeft, dpiScale)`, `HasTargetTexture`, `FieldOfView`/`SetFieldOfView`, `WorldToScreenPoint`, `GetTransform` |
| `Time` / `SceneManager` | `Time`: `DeltaTime`, `TimeScale`/`SetTimeScale`, `FrameCount`; `Scene`/`SceneManager`: `ActiveScene`, `ActiveSceneName`, `SceneCount`, `SceneAt`, `LoadScene`, `GetRootGameObjects` |

**Must know:** Call `Engine.hpp` methods on Unity's main thread (e.g. inside `Lifecycle::OnFrame` or `Sx::Dispatcher::RunSync` from `Core/UnityDispatcher.hpp`). `GameObject::FindByPath("Root/Child")` finds inactive objects too; cache `Camera::Main()` in `UnityObjectPtr<Camera>` on Unity `<2020.2`.

```cpp
using namespace Sx::Unity;

void MovePlayerUp() {
    GameObject player = GameObject::FindByPath("Player");
    if (!player) return;
    if (Transform tr = player.GetTransform()) tr.SetPosition(tr.Position() + Vector3{0.0f, 2.0f, 0.0f});
    SX_LOG_INFO("Scene", "Active=%s dt=%.4f", SceneManager::ActiveSceneName().c_str(), Time::DeltaTime());
}
```

## 3. Zero-HW-Hook Frame & Scene Loop (`Unity/Lifecycle.hpp`)

`Sx::Unity::Lifecycle` hooks Unity's frame loop and scene events using writable pointer slots (`VTableHook` / managed events — **0 hardware breakpoint slots** and **0 code patches**). Use it to run per-frame updates, clear caches on scene unload, and automatically drain `Sx::Dispatcher` main-thread tasks. → Full guide: [Lifecycle](features/unity/Lifecycle.md)

| API | What it does |
| --- | --- |
| `Start(opts)` / `Stop()` / `IsRunning()` / `ActiveMode()` | Starts/stops the loop (`opts`: `dispatchBudgetPerFrame = 64`, `hookScenes = true`) |
| `OnFrame`, `OnFixedUpdate`, `OnLateUpdate`, `OnBeforeRender` | Subscribes `void(float dt)` or `void()` lambdas; returns a move-only `LifecycleToken` |
| `OnSceneLoaded` / `OnSceneUnloaded` | Fires on scene load `(std::string_view name, int mode)` and unload `(std::string_view name)` |
| `LifecycleToken` / `NotifyManualFrame(dt)` | RAII auto-unsubscribe token / manual frame pump for `AttachMode::Manual` |

**Must know:** Always store the returned `LifecycleToken` — dropping it unsubscribes immediately. Use `OnLateUpdate` for camera/entity snapshots so animations have already finished. `Start()` auto-cleans up on `Sx::Shutdown()`.

```cpp
static Sx::Unity::Lifecycle::LifecycleToken g_frameTok, g_unloadTok;

void SetupLoop() {
    using namespace Sx::Unity;
    Lifecycle::Start({ .dispatchBudgetPerFrame = 64u, .hookScenes = true });
    g_frameTok  = Lifecycle::OnLateUpdate([](float dt) { /* capture frame data */ });
    g_unloadTok = Lifecycle::OnSceneUnloaded([](std::string_view name) {
        SX_LOG_INFO("Scene", "Unloaded %.*s", (int)name.size(), name.data());
    });
}
```

## 4. Render-Thread Snapshots & Object Cache (`Unity/Snapshot.hpp`)

`TripleSnapshot<T>` is a lock-free triple buffer that hands plain C++ structs from Unity's main thread to a render thread. `UnityObjectCache<T>` holds weak `UnityObjectPtr<T>` entries and drops destroyed objects automatically while you iterate. → Full guide: [Snapshot & Object Cache](features/unity/Snapshot.md)

| API | What it does |
| --- | --- |
| `TripleSnapshot<T>::WriteSlot()` / `Publish()` / `PublishValue(v)` | Main thread only: fill the back buffer (reusing vector capacity) and publish |
| `TripleSnapshot<T>::Read()` / `Peek()` / `HasNew()` / `Generation()` | Render thread: grab the latest published `const T&` with zero locks or allocations |
| `UnityObjectCache<T>` (`Add`, `ForEachAlive`, `PruneDead`, `Clear`, `AliveCount`) | Weak entity cache; `ForEachAlive` pins each live object and removes dead ones in one pass |

**Must know:** Never call IL2CPP or `Sx::Unity` from a DX11/DX12/Vulkan/Metal render thread — copy plain math structs into `TripleSnapshot<T>` on `OnLateUpdate` and draw from `Read()`. Use one producer thread and one consumer thread.

```cpp
struct FrameData { Sx::Unity::CameraProjection cam{}; std::vector<Sx::Unity::Vector3> pts; };
static Sx::Unity::TripleSnapshot<FrameData>              g_snap;
static Sx::Unity::UnityObjectCache<Sx::Unity::Transform> g_targets;

void OnLateUpdateCapture() {
    FrameData& dst = g_snap.WriteSlot();
    dst.pts.clear();
    if (auto cam = Sx::Unity::Camera::Main()) dst.cam = cam.CaptureProjection(true, 1.0f);
    g_targets.ForEachAlive([&](Sx::Unity::Transform tr) { dst.pts.push_back(tr.Position()); });
    g_snap.Publish();
}

void OnRenderOverlay() {
    const FrameData& snap = g_snap.Read(); // Safe on render thread, 0 IL2CPP calls
    if (!snap.cam.valid) return;
}
```

## 5. Screen Info & WorldToScreen (`Unity/Screen.hpp`)

`Screen` queries screen dimensions, DPI scale, and notch safe areas, while `CameraProjection` is a plain copyable camera snapshot for fast 3D-to-2D projection on any thread. Use it to draw 2D markers and bounding boxes accurately across desktop, Android cutouts, and iOS Retina displays. → Full guide: [Screen & CameraProjection](features/unity/Screen.md)

| API | What it does |
| --- | --- |
| `Screen::Width()`, `Height()`, `Dpi()`, `ScaleFactor()`, `SafeArea()` | Pixel size, DPI, platform scale (`2x`/`3x` iOS, `dpi/160` Android, `dpi/96` PC), and notch-safe rect |
| `CameraProjection::WorldToScreen(worldPos, outScreen)` | Maps 3D world point to 2D screen coords (`false` if behind camera) |
| `CameraProjection::WorldToViewport` / `WorldBoundsToScreenRect` / `FromMatrices` | Viewport `[0, 1]` projection, near-plane-clipped 8-corner 2D box, or manual construction |

**Must know:** Pass `dpiScale = Screen::ScaleFactor()` for iOS UIKit/Metal logical-point overlays, and `1.0f` for physical pixels (DX11/DX12/Android). Skip cameras where `cam.HasTargetTexture()` is `true` (minimaps).

```cpp
void DrawTarget(const Sx::Unity::CameraProjection& cam, const Sx::Unity::Vector3& head, const Sx::Unity::Bounds& box3d) {
    Sx::Unity::Vector3 screenPos{};
    if (cam.WorldToScreen(head, screenPos)) { /* draw head marker at (screenPos.x, screenPos.y) */ }
    Sx::Unity::Rect rect{};
    if (cam.WorldBoundsToScreenRect(box3d, rect)) { /* draw 2D box (rect.x, rect.y, rect.width, rect.height) */ }
}
```

## 6. C++20 Frame-Paced Coroutines (`Unity/Coroutine.hpp`)

`Sx::Unity::Coro<T>` lets you write C++20 coroutines that pause for frames, seconds, conditions, or Unity `AsyncOperation` / `Task<T>` objects on Unity's main thread. Use it for multi-step gameplay sequences without manual timers. → Full guide: [`Coro<T>`](features/unity/Coroutine.md)

| API | What it does |
| --- | --- |
| `Coro<T>` / `StartCoroutine(Coro<T>&&)` / `CoroHandle` (`Cancel`, `Detach`, `IsDone`) | Starts a coroutine on `Lifecycle::OnFrame`; destroying `CoroHandle` cancels unless detached |
| `NextFrame()`, `WaitFrames(n)`, `WaitSeconds(sec)`, `WaitUntil(pred)`, `WaitWhile(pred)` | Frame, time, and predicate wait awaitables |
| `BoundTo(unityObj)` / `CancelAllCoroutines()` / `StartManagedCoroutine(beh, ienum)` | Auto-cancels when `unityObj` dies / cancels all / starts a C# `IEnumerator` |

**Must know:** Off by default — set `#define SX_ENABLE_COROUTINES 1` in `config.h` (otherwise `<coroutine>` is not included). Requires `Lifecycle::Start()`, and you must store the returned `CoroHandle` (or call `.Detach()`).

```cpp
#if SX_ENABLE_COROUTINES
Sx::Unity::Coro<void> DelayedBoost(Sx::Unity::GameObject player) {
    using namespace Sx::Unity;
    co_await BoundTo(player); // Auto-cancels if player is destroyed
    co_await WaitSeconds(1.5f);
    co_await WaitUntil([&] { return player.ActiveInHierarchy(); });
    if (Transform tr = player.GetTransform()) tr.SetPosition(tr.Position() + Vector3{0, 5, 0});
}
static Sx::Unity::CoroHandle g_boostCoro;
void RunBoost(Sx::Unity::GameObject player) { g_boostCoro = Sx::Unity::StartCoroutine(DelayedBoost(player)); }
#endif
```

## 7. 3D & 2D Physics (`Unity/Physics.hpp`)

`Physics.hpp` wraps `Physics`, `Physics2D`, `Ray`, `LayerMask`, `Collider`, `Rigidbody`, `RaycastHit`, and `RaycastHit2D`. Use it for line-of-sight checks, ground raycasts, radius searches, and reading or pushing rigidbodies. → Full guide: [Physics (3D & 2D)](features/unity/Physics.md)

| API | What it does |
| --- | --- |
| `Physics::Raycast`, `Linecast`, `OverlapSphere(pos, r, mask)`, `Gravity` | 3D ray/segment hits (`bool` + optional `RaycastHit`) and nearby `Collider` list |
| `Physics2D::Raycast(origin, dir, outHit, dist, mask)` / `LayerMask` | 2D raycast (`RaycastHit2D`) and 32-bit layer mask helpers (`FromLayer`, `NameToLayer`, `GetMask`, `All`) |
| `Collider` / `Rigidbody` | `Bounds`, `IsTrigger`, `AttachedRigidbody`; `Velocity`/`SetVelocity`, `Drag`, `Mass`, `AddForce` |

**Must know:** `Rigidbody::Velocity()` and `Drag()` automatically handle Unity 6 (`linearVelocity`/`linearDamping`) and older Unity (`velocity`/`drag`). Missing physics modules safely return `false` or empty vectors.

```cpp
bool HasLineOfSight(const Sx::Unity::Vector3& eye, const Sx::Unity::Vector3& target) {
    Sx::Unity::RaycastHit hit{};
    return !Sx::Unity::Physics::Linecast(eye, target, hit, Sx::Unity::LayerMask::FromLayer(0));
}
```

## 8. Shaders, Materials, Bones & Textures (`Unity/Rendering.hpp`)

`Rendering.hpp` wraps `Shader`, `Material`, `Renderer`, `SkinnedMeshRenderer`, `Animator`, `HumanBodyBones`, and `Texture2D`. Use it to look up character bones, tint materials across render pipelines, and export GPU textures as PNG bytes. → Full guide: [Rendering, Bones & Textures](features/unity/Rendering.md)

| API | What it does |
| --- | --- |
| `Animator` / `SkinnedMeshRenderer` | `IsHuman()`, `GetBoneTransform(HumanBodyBones::Head)`; `Bones()` (`Array<Transform>`), `RootBone()` |
| `Renderer` / `Material` / `Shader` | `Bounds`, `Material`, `SharedMaterial`, `Shader::Find`, `SetShader`, `SetColorAny`, `SetColor`, `SetFloat`, `SetInt` |
| `Texture2D` | `Width`, `Height`, `IsReadable`, `EncodeToPNG()`, `ReadBackPNG()` |

**Must know:** Use `Material::SetColorAny(color)` to work on both URP/HDRP (`_BaseColor`) and Built-in (`_Color`) shaders. Use `Texture2D::ReadBackPNG()` when `IsReadable()` is `false` or the texture is GPU-compressed.

```cpp
using namespace Sx::Unity;

void TintAndDumpTexture(GameObject enemy, Animator anim, Texture2D icon) {
    if (anim && anim.IsHuman()) {
        if (Transform head = anim.GetBoneTransform(HumanBodyBones::Head)) { /* use head.Position() */ }
    }
    Sx::Class rendCls = Sx::Image::UnityCore().GetClass("UnityEngine", "Renderer");
    for (Component c : enemy.GetComponentsInChildren(rendCls)) {
        if (Material mat = Renderer(c).Material()) mat.SetColorAny(Color{1.0f, 0.2f, 0.2f, 1.0f});
    }
    Sx::System::ByteArray png = icon ? (icon.IsReadable() ? icon.EncodeToPNG() : icon.ReadBackPNG()) : Sx::System::ByteArray{};
}
```

## 9. App Info, Input, Prefs, Resources & JSON (`Unity/Services.hpp`)

`Services.hpp` wraps `Application`, `Input`, `Cursor`, `PlayerPrefs`, `Resources`, `AssetBundle`, and `Json`. Use it to read version/paths, unlock the cursor, read input, save settings, load assets, or serialize C# objects to JSON. → Full guide: [Unity Services](features/unity/Services.md)

| Type | Key methods |
| --- | --- |
| `Application` / `Cursor` / `Input` | `Version`, `UnityVersion`, `PersistentDataPath`, `SetTargetFrameRate`; `Cursor::SetVisible`, `SetLockState(CursorLockMode)`; `Input::GetKey*`, `MousePosition`, `UsesNewInputSystem()` |
| `PlayerPrefs` / `Resources` / `AssetBundle` / `Json` | `Get*/Set*/Save`; `Resources::Load`, `FindObjectsOfTypeAll`; `AssetBundle::LoadFromFile`, `LoadAsset`, `Unload`; `Json::ToJson`, `FromJson` |

**Must know:** Check `Input::UsesNewInputSystem()` if `Input::GetKey*` always returns `false`. Call `PlayerPrefs::Save()` to flush changes to disk; `Json` falls back to `Newtonsoft.Json` automatically if `JsonUtility` is missing.

```cpp
using namespace Sx::Unity;

void ConfigureAppAndPrefs() {
    Application::SetTargetFrameRate(120);
    int runs = PlayerPrefs::GetInt("sx_runs", 0) + 1;
    PlayerPrefs::SetInt("sx_runs", runs);
    PlayerPrefs::Save();
    Sx::Class texCls = Sx::Image::UnityCore().GetClass("UnityEngine", "Texture2D");
    UnityObject logo = Resources::Load("UI/Logo", texCls);
    SX_LOG_INFO("App", "v%s (Unity %s) runs=%d logo=%d", Application::Version().c_str(), Application::UnityVersion().c_str(), runs, (bool)logo);
}
```
