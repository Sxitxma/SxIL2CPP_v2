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

> [!NOTE]
> **Plain-English Overview**
> The **Unity Engine Layer** (`unity.h`, `include/SxIL2CPP/Unity/*.hpp`) wraps Unity's core engine objects, frame lifecycle, wait-free rendering snapshots, projection math, physics queries, rendering/bone/material pipelines, C++20 frame-paced coroutines, and utility services in **pointer-sized, trivially copyable, GC-aware C++20 facades**. Instead of manually resolving `UnityEngine.*` classes, probing field offsets across Unity 2018–6000+, or burning scarce Non-JB iOS hardware breakpoints to run per-frame code, `Sx::Unity` gives you safe, zero-overhead, version-resilient C# ergonomics directly in C++.

> [!NOTE]
> **4-Platform & Unity 2018–6000+ Compatibility**
> - **Unity 2018 – Unity 6 (6000+):** Every facade dynamically probes and caches metadata via [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) and [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md), resetting cleanly on `Sx::Shutdown()` via [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md). Version-sensitive APIs automatically adapt: `Object.FindObjectsByType` (Unity 2022.2+/6000+) falls back to `FindObjectsOfType(Type, bool)` (2020.1+) and `FindObjectsOfType(Type)` (2018–2019); `Rigidbody.linearVelocity` / `linearDamping` (Unity 6) fall back to `velocity` / `drag`; `RaycastHit` / `RaycastHit2D` field offsets are probed at runtime via `il2cpp_class_get_field_from_name`; `Material::SetColorAny()` writes both URP/HDRP `_BaseColor` and Built-in `_Color`; `UnityEngine.LowLevel.PlayerLoop` falls back to `UnityEngine.Experimental.LowLevel.PlayerLoop` (Unity 2018–2019.2).
> - **Non-JB iOS (Titanox 6-Hook Budget):** [Lifecycle](Lifecycle.md) consumes **0 hardware breakpoint slots** by using [VTableHook](../06%20-%20Hooking%20&%20Memory/VTableHook.md) on `UnitySynchronizationContext.ExecuteTasks()` (Tier 1A), lazy `PlayerLoop` injection (Tier 1B), and `Application.onBeforeRender` (Tier 1C). All 6 ARM64 hardware breakpoint comparators remain free for gameplay hooks (see [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md)).
> - **Android Non-Root & BlueStacks (ARM64 / ARM32 / x86 / x86_64):** All Unity facades operate strictly inside the target process via IL2CPP exports and `CallDirect` fast paths—requiring **zero root privileges**, **zero `ptrace`**, and **zero external memory reads**. Works identically on physical non-root Android devices (Gadget/LSPatch/repackaged APK), BlueStacks/LDPlayer x86_64/ARM translation layers, and desktop Windows/Linux.
> - **Modular Include & Compile-Time Toggle:** Include `unity.h` (or `include.h`) for the entire Unity layer. All headers except `Coroutine.hpp` compile unconditionally inside `SxIL2CPP_Core`. `Sx::Unity::Coro<T>` is opt-in via `-DSX_ENABLE_COROUTINES=1` (defaults to `0` so `<coroutine>` is never parsed unless requested; see [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md)).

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
| [UnityObject & UnityObjectPtr](UnityObject%20&%20UnityObjectPtr.md) | `Unity/UnityObject.hpp` | `UnityObject`, `LockedUnityObject<T>`, `UnityObjectPtr<T>` — native `m_CachedPtr` liveness + weak GC rooting | Always On (`Core`) |
| [Engine Facades](Engine%20Facades.md) | `Unity/Engine.hpp` | `Transform`, `Component`, `Behaviour`, `Scene`, `GameObject`, `Camera`, `Time`, `SceneManager` | Always On (`Core`) |
| [Lifecycle](Lifecycle.md) | `Unity/Lifecycle.hpp` | Zero-HW-slot frame/scene/PlayerLoop event engine (`Start`, `Stop`, `OnFrame`, `OnFixedUpdate`, `OnLateUpdate`, `OnBeforeRender`, `OnSceneLoaded`, `OnSceneUnloaded`, `LifecycleToken`) | Always On (`Core`) |
| [TripleSnapshot & ObjectCache](TripleSnapshot%20&%20ObjectCache.md) | `Unity/Snapshot.hpp` | `TripleSnapshot<T>` wait-free SPSC triple buffer + `UnityObjectCache<T>` self-compacting weak handle store | Always On (`Core`) |
| [Screen & CameraProjection](Screen%20&%20CameraProjection.md) | `Unity/Screen.hpp` | `Screen::Width/Height/Dpi/ScaleFactor/SafeArea` + `CameraProjection` render-thread W2S/AABB projection | Always On (`Core`) |
| [Coroutines](Coroutines.md) | `Unity/Coroutine.hpp` | C++20 `Coro<T>`, `CoroHandle`, `NextFrame`, `WaitFrames`, `WaitSeconds`, `WaitUntil`, `WaitWhile`, `BoundTo`, `StartCoroutine`, `StartManagedCoroutine` | `SX_ENABLE_COROUTINES` (Default `0`) |
| [Physics](Physics.md) | `Unity/Physics.hpp` | `Ray`, `LayerMask`, `Collider`, `Rigidbody`, `RaycastHit`, `RaycastHit2D`, `Physics`, `Physics2D` | Always On (`Core`) |
| [Rendering & Shaders](Rendering%20&%20Shaders.md) | `Unity/Rendering.hpp` | `HumanBodyBones`, `Shader`, `Material`, `Renderer`, `SkinnedMeshRenderer`, `Animator`, `Texture2D` | Always On (`Core`) |
| [Unity Services](Unity%20Services.md) | `Unity/Services.hpp` | `CursorLockMode`, `Application`, `Input`, `Cursor`, `PlayerPrefs`, `Resources`, `AssetBundle`, `Json` | Always On (`Core`) |

---

## Core Design Guarantees

1. **Dual Liveness Validation (`IsAlive()`):** Every Unity handle satisfies `Sx::ManagedHandle` (`sizeof(T) == sizeof(void*)`, trivially copyable) and overrides `operator bool()` to call `UnityObject::IsAlive()`—verifying **both** `raw_ != nullptr` **and** native `m_CachedPtr != nullptr` (probed dynamically via [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md)). Destroyed Unity objects never cause native use-after-free crashes.
2. **Zero-Allocation Fast Calls (`CallFast` / `CallFastStatic`):** Hot per-frame getters (`Transform::Position()`, `Camera::WorldToCameraMatrix()`, `Time::DeltaTime()`, `Rigidbody::Velocity()`, `Animator::GetBoneTransform()`) inspect `MethodInfo::methodPointer` and invoke `BoundMethod::CallDirect` directly—bypassing `il2cpp_runtime_invoke` boxing overhead while transparently falling back to `Invoke` if a method pointer is absent.
3. **Strict Thread Separation:** Unity Engine APIs MUST execute on the Unity main thread (driven by [Lifecycle](Lifecycle.md) or marshaled via [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md)). To feed a DX11/DX12/Vulkan/GLES/Metal overlay render thread safely, snapshot plain POD structs (`CameraProjection`, entity world coordinates, screen bounds) into [TripleSnapshot & ObjectCache](TripleSnapshot%20&%20ObjectCache.md)—the render thread performs **zero IL2CPP calls**.
4. **Clean Shutdown & Hot-Reload Safety:** Every internal `BoundClass`/`BoundMethod` binding set registers a reset callback with [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) so `Sx::Shutdown()` releases all cached `MethodInfo*` / `Il2CppClass*` pointers cleanly.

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

> [!WARNING]
> **Never Call Unity Facades Directly from an ImGui / Render Thread**
> Calling `Camera::Main()`, `Transform::Position()`, or `Physics::Raycast()` from `Present` / `eglSwapBuffers` / Metal `presentDrawable` violates Unity's single-threaded native C++ engine invariant and causes random crashes or deadlocks. Always read Unity state inside `Sx::Unity::Lifecycle::OnFrame` (or post via [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md)) and publish plain data into `Sx::Unity::TripleSnapshot<T>`.

> [!TIP]
> **Prefer `UnityObjectPtr<T>` and `UnityObjectCache<T>` for Multi-Frame Storage**
> Never keep raw `Transform`, `GameObject`, or `Camera` handles in global vectors across frames—they are non-owning pointers (`ManagedHandle`). Use `UnityObjectPtr<T>` or `UnityObjectCache<T>` so scene unloads never leak managed wrappers and `LockAlive()` guarantees both GC rooting and live `m_CachedPtr`.

---

## Cross-References (XRefs)

- **Home & Architecture:** [00 - Home](../00%20-%20Home.md) · [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md) · [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) · [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md) · [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md)
- **Core Dependencies:** [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) · [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md) · [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) · [Config & Umbrellas](../02%20-%20Platform%20&%20Core/Config%20&%20Umbrellas.md)
- **System Dependencies:** [Math Suite](../04%20-%20System%20Types/Math%20Suite.md) · [TypeMap](../04%20-%20System%20Types/TypeMap.md) · [Array & ByteArray](../04%20-%20System%20Types/Array%20&%20ByteArray.md) · [String & SmallCStr](../04%20-%20System%20Types/String%20&%20SmallCStr.md) · [Action Func & ManagedCallback](../04%20-%20System%20Types/Action%20Func%20&%20ManagedCallback.md) · [ModernTypes](../04%20-%20System%20Types/ModernTypes.md)
- **Hooking Integration:** [_Hooking & Memory MOC](../06%20-%20Hooking%20&%20Memory/_Hooking%20&%20Memory%20MOC.md) · [VTableHook](../06%20-%20Hooking%20&%20Memory/VTableHook.md) · [SmartRouter & ICallHook](../06%20-%20Hooking%20&%20Memory/SmartRouter%20&%20ICallHook.md)
- **End-to-End Recipes:** [Recipe - ESP & Aimbot Snapshot Pipeline](../08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md) · [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md) · [Recipe - Non-Root Android & BlueStacks Setup](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md)
