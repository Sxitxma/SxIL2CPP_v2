---
title: "Unity Engine Layer (MOC)"
tags:
  - sxil2cpp
  - moc
  - unity-engine
  - layer-05
aliases:
  - Unity Engine MOC
  - Sx::Unity
  - unity.h
layer: "05 - Unity Engine"
header: "unity.h"
namespace: "Sx::Unity"
toggle: "Always On (SxIL2CPP_Core); Coroutines opt-in via SX_ENABLE_COROUTINES"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# Unity Engine Layer (`Sx::Unity`)

> [!abstract] Plain-English Overview
> The **Unity Engine Layer** (`unity.h`, `include/SxIL2CPP/Unity/*.hpp`) wraps Unity's core engine objects, frame lifecycle, wait-free rendering snapshots, projection math, physics queries, rendering/bone/material pipelines, C++20 frame-paced coroutines, and utility services in **pointer-sized, trivially copyable, GC-aware C++20 facades**. Instead of manually resolving `UnityEngine.*` classes, probing field offsets across Unity 2018–6000+, or burning scarce Non-JB iOS hardware breakpoints to run per-frame code, `Sx::Unity` gives you safe, zero-overhead, version-resilient C# ergonomics directly in C++.

> [!info] 4-Platform & Unity 2018–6000+ Compatibility
> - **Unity 2018 – Unity 6 (6000+):** Every facade dynamically probes and caches metadata via [[Bindings & BindingSet]] and [[RuntimeLayout]], resetting cleanly on `Sx::Shutdown()` via [[CacheRegistry]]. Version-sensitive APIs automatically adapt: `Object.FindObjectsByType` (Unity 2022.2+/6000+) falls back to `FindObjectsOfType(Type, bool)` (2020.1+) and `FindObjectsOfType(Type)` (2018–2019); `Rigidbody.linearVelocity` / `linearDamping` (Unity 6) fall back to `velocity` / `drag`; `RaycastHit` / `RaycastHit2D` field offsets are probed at runtime via `il2cpp_class_get_field_from_name`; `Material::SetColorAny()` writes both URP/HDRP `_BaseColor` and Built-in `_Color`; `UnityEngine.LowLevel.PlayerLoop` falls back to `UnityEngine.Experimental.LowLevel.PlayerLoop` (Unity 2018–2019.2).
> - **Non-JB iOS (Titanox 6-Hook Budget):** [[Lifecycle]] consumes **0 hardware breakpoint slots** by using [[VTableHook]] on `UnitySynchronizationContext.ExecuteTasks()` (Tier 1A), lazy `PlayerLoop` injection (Tier 1B), and `Application.onBeforeRender` (Tier 1C). All 6 ARM64 hardware breakpoint comparators remain free for gameplay hooks (see [[Non-JB iOS 6-Hook Budget Strategy]]).
> - **Android Non-Root & BlueStacks (ARM64 / ARM32 / x86 / x86_64):** All Unity facades operate strictly inside the target process via IL2CPP exports and `CallDirect` fast paths—requiring **zero root privileges**, **zero `ptrace`**, and **zero external memory reads**. Works identically on physical non-root Android devices (Gadget/LSPatch/repackaged APK), BlueStacks/LDPlayer x86_64/ARM translation layers, and desktop Windows/Linux.
> - **Modular Include & Compile-Time Toggle:** Include `unity.h` (or `include.h`) for the entire Unity layer. All headers except `Coroutine.hpp` compile unconditionally inside `SxIL2CPP_Core`. `Sx::Unity::Coro<T>` is opt-in via `-DSX_ENABLE_COROUTINES=1` (defaults to `0` so `<coroutine>` is never parsed unless requested; see [[Compile-Time & Opt-In Policy]]).

---

## Architecture & Dataflow

```mermaid
flowchart TD
    UM["Unity Main Thread"] --> LC["Lifecycle (0 HW Slots)"]
    LC --> DISP["UnityDispatcher::Tick(budget)"]
    LC --> CORO["Coro Scheduler (SX_ENABLE_COROUTINES)"]
    LC --> FAC["Engine / Physics / Rendering / Services Facades"]
    FAC --> UO["UnityObject & UnityObjectPtr (m_CachedPtr + GcWeakRef)"]
    UO --> CACHE["UnityObjectCache (Self-Compacting)"]
    CACHE --> SNAP["TripleSnapshot (Wait-Free SPSC)"]
    FAC --> PROJ["Screen & CameraProjection"]
    PROJ --> SNAP
    SNAP --> RT["Render Thread (DX11/DX12/Vulkan/GLES/Metal ImGui - 0 IL2CPP calls)"]
```

---

## Subsystems in This Layer

| Note | Header | Core Types & Responsibilities | Opt-In Toggle |
| --- | --- | --- | --- |
| [[UnityObject & UnityObjectPtr\|UnityObject & UnityObjectPtr]] | `Unity/UnityObject.hpp` | `UnityObject`, `LockedUnityObject<T>`, `UnityObjectPtr<T>` — native `m_CachedPtr` liveness + weak GC rooting | Always On (`Core`) |
| [[Engine Facades\|Engine Facades]] | `Unity/Engine.hpp` | `Transform`, `Component`, `Behaviour`, `Scene`, `GameObject`, `Camera`, `Time`, `SceneManager` | Always On (`Core`) |
| [[Lifecycle\|Lifecycle]] | `Unity/Lifecycle.hpp` | Zero-HW-slot frame/scene/PlayerLoop event engine (`Start`, `Stop`, `OnFrame`, `OnFixedUpdate`, `OnLateUpdate`, `OnBeforeRender`, `OnSceneLoaded`, `OnSceneUnloaded`, `LifecycleToken`) | Always On (`Core`) |
| [[TripleSnapshot & ObjectCache\|TripleSnapshot & ObjectCache]] | `Unity/Snapshot.hpp` | `TripleSnapshot<T>` wait-free SPSC triple buffer + `UnityObjectCache<T>` self-compacting weak handle store | Always On (`Core`) |
| [[Screen & CameraProjection\|Screen & CameraProjection]] | `Unity/Screen.hpp` | `Screen::Width/Height/Dpi/ScaleFactor/SafeArea` + `CameraProjection` render-thread W2S/AABB projection | Always On (`Core`) |
| [[Coroutines\|Coroutines]] | `Unity/Coroutine.hpp` | C++20 `Coro<T>`, `CoroHandle`, `NextFrame`, `WaitFrames`, `WaitSeconds`, `WaitUntil`, `WaitWhile`, `BoundTo`, `StartCoroutine`, `StartManagedCoroutine` | `SX_ENABLE_COROUTINES` (Default `0`) |
| [[Physics\|Physics]] | `Unity/Physics.hpp` | `Ray`, `LayerMask`, `Collider`, `Rigidbody`, `RaycastHit`, `RaycastHit2D`, `Physics`, `Physics2D` | Always On (`Core`) |
| [[Rendering & Shaders\|Rendering & Shaders]] | `Unity/Rendering.hpp` | `HumanBodyBones`, `Shader`, `Material`, `Renderer`, `SkinnedMeshRenderer`, `Animator`, `Texture2D` | Always On (`Core`) |
| [[Unity Services\|Unity Services]] | `Unity/Services.hpp` | `CursorLockMode`, `Application`, `Input`, `Cursor`, `PlayerPrefs`, `Resources`, `AssetBundle`, `Json` | Always On (`Core`) |

---

## Core Design Guarantees

1. **Dual Liveness Validation (`IsAlive()`):** Every Unity handle satisfies `Sx::ManagedHandle` (`sizeof(T) == sizeof(void*)`, trivially copyable) and overrides `operator bool()` to call `UnityObject::IsAlive()`—verifying **both** `raw_ != nullptr` **and** native `m_CachedPtr != nullptr` (probed dynamically via [[RuntimeLayout]]). Destroyed Unity objects never cause native use-after-free crashes.
2. **Zero-Allocation Fast Calls (`CallFast` / `CallFastStatic`):** Hot per-frame getters (`Transform::Position()`, `Camera::WorldToCameraMatrix()`, `Time::DeltaTime()`, `Rigidbody::Velocity()`, `Animator::GetBoneTransform()`) inspect `MethodInfo::methodPointer` and invoke `BoundMethod::CallDirect` directly—bypassing `il2cpp_runtime_invoke` boxing overhead while transparently falling back to `Invoke` if a method pointer is absent.
3. **Strict Thread Separation:** Unity Engine APIs MUST execute on the Unity main thread (driven by [[Lifecycle]] or marshaled via [[UnityDispatcher]]). To feed a DX11/DX12/Vulkan/GLES/Metal overlay render thread safely, snapshot plain POD structs (`CameraProjection`, entity world coordinates, screen bounds) into [[TripleSnapshot & ObjectCache]]—the render thread performs **zero IL2CPP calls**.
4. **Clean Shutdown & Hot-Reload Safety:** Every internal `BoundClass`/`BoundMethod` binding set registers a reset callback with [[CacheRegistry]] so `Sx::Shutdown()` releases all cached `MethodInfo*` / `Il2CppClass*` pointers cleanly.

---

## Real-World Quickstart: Main-Thread Snapshot to Overlay Render Thread

```cpp
#include "./SxIL2CPP_v2/unity.h"

struct EspEntity {
    Sx::Unity::Vector3 headPos;
    Sx::Unity::Bounds  bounds;
    float              hp;
};

struct FrameData {
    Sx::Unity::CameraProjection camera{};
    std::vector<EspEntity>      entities;
};

static Sx::Unity::TripleSnapshot<FrameData> g_frame;
static Sx::Unity::UnityObjectCache<Sx::Unity::GameObject> g_actors;
static Sx::Unity::Lifecycle::LifecycleToken g_frameTok;
static Sx::Unity::Lifecycle::LifecycleToken g_sceneTok;

void StartOverlayPipeline() {
    // 0 hardware breakpoint slots used!
    Sx::Unity::Lifecycle::Start();

    g_sceneTok = Sx::Unity::Lifecycle::OnSceneUnloaded([](std::string_view) {
        g_actors.Clear();
    });

    g_frameTok = Sx::Unity::Lifecycle::OnFrame([](float /*dt*/) {
        auto& slot = g_frame.WriteSlot();
        slot.entities.clear();

        auto cam = Sx::Unity::Camera::Main();
        const float scale = Sx::Unity::Screen::ScaleFactor();
        slot.camera = cam.CaptureProjection(/*originTopLeft=*/true, scale);

        g_actors.ForEachAlive([&](Sx::Unity::GameObject go) {
            auto tr = go.GetTransform();
            slot.entities.push_back(EspEntity{
                tr.Position() + Sx::Unity::Vector3{0.0f, 1.7f, 0.0f},
                Sx::System::Bounds{tr.Position(), Sx::Unity::Vector3{0.8f, 1.8f, 0.8f}},
                100.0f
            });
        });

        g_frame.Publish(); // Wait-free O(1) handoff to render thread
    });
}
```

---

## Pitfalls & Best Practices

> [!warning] Never Call Unity Facades Directly from an ImGui / Render Thread
> Calling `Camera::Main()`, `Transform::Position()`, or `Physics::Raycast()` from `Present` / `eglSwapBuffers` / Metal `presentDrawable` violates Unity's single-threaded native C++ engine invariant and causes random crashes or deadlocks. Always read Unity state inside `Sx::Unity::Lifecycle::OnFrame` (or post via [[UnityDispatcher]]) and publish plain data into `Sx::Unity::TripleSnapshot<T>`.

> [!tip] Prefer `UnityObjectPtr<T>` and `UnityObjectCache<T>` for Multi-Frame Storage
> Never keep raw `Transform`, `GameObject`, or `Camera` handles in global vectors across frames—they are non-owning pointers (`ManagedHandle`). Use `UnityObjectPtr<T>` or `UnityObjectCache<T>` so scene unloads never leak managed wrappers and `LockAlive()` guarantees both GC rooting and live `m_CachedPtr`.

---

## Cross-References (XRefs)

- **Home & Architecture:** [[00 - Home]] · [[Cross-Platform Architecture]] · [[ManagedHandle & GC Safety]] · [[Threading & Main-Thread Dispatch]] · [[Non-JB iOS 6-Hook Budget Strategy]]
- **Core Dependencies:** [[Bindings & BindingSet]] · [[RuntimeLayout]] · [[GcHandle & WriteBarrier]] · [[UnityDispatcher]] · [[CacheRegistry]] · [[Config & Umbrellas]]
- **System Dependencies:** [[Math Suite]] · [[TypeMap]] · [[Array & ByteArray]] · [[String & SmallCStr]] · [[Action Func & ManagedCallback]] · [[ModernTypes]]
- **Hooking Integration:** [[_Hooking & Memory MOC]] · [[VTableHook]] · [[SmartRouter & ICallHook]]
- **End-to-End Recipes:** [[Recipe - ESP & Aimbot Snapshot Pipeline]] · [[Recipe - Non-JB iOS Mod Under 6-Hook Limit]] · [[Recipe - Non-Root Android & BlueStacks Setup]]
