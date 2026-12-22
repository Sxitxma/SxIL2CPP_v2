---
title: "Lifecycle"
tags:
  - sxil2cpp
  - unity-engine
  - lifecycle
  - zero-hw-slot
  - playerloop
aliases:
  - Unity::Lifecycle
  - AttachMode
  - LifecycleToken
  - LifecycleOptions
  - Lifecycle.hpp
layer: "05 - Unity Engine"
header: "include/SxIL2CPP/Unity/Lifecycle.hpp"
namespace: "Sx::Unity::Lifecycle"
toggle: "Always On (SxIL2CPP_Core)"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# `Sx::Unity::Lifecycle` (Zero-HW-Slot Frame & Scene Engine)

> [!NOTE]
> **Plain-English Overview**
> `Sx::Unity::Lifecycle` attaches your C++20 mod cleanly to Unity's main-thread frame loop, physics step (`FixedUpdate`), post-animation step (`LateUpdate`), pre-render event (`BeforeRender`), and scene load/unload notifications—**without spending a single hardware breakpoint or inline code patch**. Every tick automatically records the Unity main thread via `Sx::Dispatcher::AttachMainThread()`, drains queued cross-thread tasks via `Sx::Dispatcher::Tick(dispatchBudgetPerFrame)`, and invokes your registered callbacks safely.

> [!NOTE]
> **4-Platform & Unity 2018–6000+ Compatibility**
> - **Zero Hardware Breakpoint Slots on Non-JB iOS (Titanox):** `Start()` uses a **3-tier zero-HW-slot attach cascade** powered by [VTableHook](../06%20-%20Hooking%20&%20Memory/VTableHook.md) and [ManagedCallback](../04%20-%20System%20Types/Action%20Func%20&%20ManagedCallback.md). It burns **0 of your 6 ARM64 hardware breakpoints** on sideloaded/jailed iOS and works even when `SX_ENABLE_HOOKS=0` (because `VTableHook.cpp` lives inside `SxIL2CPP_Core`!).
> - **Unity 2018 – Unity 6 (6000+):**
>   - Automatically detects pre-2021.2 IL2CPP static-method dummy `this` ABI (`Sx::Layout().staticMethodHasDummyThis`) and selects the matching detour signature (`DetourExecuteTasksDummyThis` vs. `DetourExecuteTasksModern`, and likewise for `SceneManager.Internal_SceneLoaded` / `Internal_SceneUnloaded`).
>   - `Scene` value-type parameter size is verified via `il2cpp_class_value_size` before attaching scene hooks.
>   - Lazy Tier 1B `PlayerLoop` probes `UnityEngine.LowLevel.PlayerLoop` (Unity 2019.3–6000+) and automatically falls back to `UnityEngine.Experimental.LowLevel.PlayerLoop` (Unity 2018–2019.2), using dynamic field offsets and [Sx::GcWriteField](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) write barriers when resizing `subSystemList`.
> - **Android Non-Root & BlueStacks:** Pure writable-heap `MethodInfo` / managed delegate hooks—zero `.text` code patching, zero SELinux `execmem` friction, zero root required.
> - **Zero `<functional>` Header Bloat:** Lambda overloads (`OnFrame([](float dt){...})`, `OnSceneLoaded([](std::string_view name){...})`) use custom type-erased thunks without pulling in `<functional>`.

---

## Zero-HW-Slot Attach Cascade

```mermaid
flowchart TD
    S["Lifecycle::Start(opts)"] --> T1A{"Tier 1A: UnitySynchronizationContext.ExecuteTasks() available?"}
    T1A -- "Yes" --> M1["AttachMode::ExecuteTasksVTable (VTableHook, 0 HW slots)"]
    T1A -- "No" --> T1C{"Tier 1C: Application.onBeforeRender available?"}
    T1C -- "Yes" --> M3["AttachMode::BeforeRenderEvent (ManagedCallback, 0 HW slots)"]
    T1C -- "No" --> M4["AttachMode::Manual (pump via NotifyManualFrame)"]

    M1 --> SC{"opts.hookScenes == true?"}
    SC -- "Yes" --> SH["VTableHook SceneManager.Internal_SceneLoaded & Internal_SceneUnloaded"]

    SUB["User calls OnFixedUpdate() or OnLateUpdate()"] --> T1B["Lazy Tier 1B: Mutate UnityEngine.LowLevel.PlayerLoop (FixedUpdate / PreLateUpdate)"]
```

> [!IMPORTANT]
> **Why Tier 1B (`PlayerLoop`) Is Strictly Lazy**
> `Start()` **never** touches `UnityEngine.LowLevel.PlayerLoop` on its own. Some games or anti-cheats inspect `PlayerLoop` during boot, or override it once during scene initialization. `Lifecycle` only injects into `PlayerLoop` if you explicitly subscribe to `OnFixedUpdate` or `OnLateUpdate` (and removes its injected `PlayerLoopSystem` entry cleanly on `Stop()`, tombstoning the `ManagedCallback` *after* removal).

---

## Complete API Reference

### `AttachMode` & Helpers

```cpp
enum class AttachMode : uint8_t {
    Detached = 0,
    ExecuteTasksVTable,
    PlayerLoop,
    BeforeRenderEvent,
    Manual,
};

constexpr const char* AttachModeName(AttachMode mode) noexcept;
```

### `LifecycleOptions` & Callback Typedefs

```cpp
struct LifecycleOptions {
    uint32_t dispatchBudgetPerFrame = 64u;
    bool     hookScenes             = true;
};

using FrameCallback         = void (*)(float deltaTime, void* userData);
using SceneLoadedCallback   = void (*)(std::string_view sceneName, int loadMode, void* userData);
using SceneUnloadedCallback = void (*)(std::string_view sceneName, void* userData);
```

### `LifecycleToken`

Move-only RAII subscription handle. Destroying or calling `Reset()` unsubscribes immediately—safe to destroy **inside its own callback**, from **any thread**, or **after `Stop()` / `Sx::Shutdown()`** (active snapshot holds a `std::shared_ptr` so in-flight userData teardown defers until the callback returns).

| Method | Description |
| --- | --- |
| `LifecycleToken() noexcept = default` | Constructs an empty token (`id_ == 0`). |
| `explicit LifecycleToken(uint64_t id) noexcept` | Wraps an internal subscription ID. |
| `~LifecycleToken() noexcept` | Calls `Reset()`. |
| `LifecycleToken(LifecycleToken&&)` / `operator=(LifecycleToken&&)` | Move-only transfer of ownership. |
| `void Reset() noexcept` | Unsubscribes and clears the token (`id_ = 0`). |
| `uint64_t Id() const noexcept` | Returns internal subscription ID (`0` if inactive). |
| `bool Valid() const noexcept` / `explicit operator bool() const noexcept` | Returns `id_ != 0u`. |

### Control Functions

| Signature | Description |
| --- | --- |
| `AttachMode Start(const LifecycleOptions& opts = {})` | Attaches via Tier 1A → Tier 1C → `Manual` cascade, registers `Stop()` with [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md), optionally hooks `SceneManager.Internal_SceneLoaded`/`Internal_SceneUnloaded`, and runs lazy attachments for any pre-registered `FixedUpdate`/`LateUpdate`/`BeforeRender` subscribers. Idempotent if already running. |
| `void Stop() noexcept` | Marks stopped, restores all `VTableHook`s, removes any lazy `PlayerLoop` entries, unsubscribes `Application.onBeforeRender`, and clears cached `MethodInfo*` pointers. |
| `bool IsRunning() noexcept` | Returns whether lifecycle dispatching is currently active. |
| `AttachMode ActiveMode() noexcept` | Returns the active `AttachMode`. |
| `void NotifyManualFrame(float deltaTime = 0.0f) noexcept` | Manual frame pump for unit tests or heavily stripped games without `ExecuteTasks`/`onBeforeRender`. Auto-attaches `Dispatcher` main thread, drains `Dispatcher::Tick(budget)`, and fires `OnFrame` subscribers. |

### Event Subscriptions (C Function Pointer + Zero-`<functional>` Lambda Overloads)

Every subscription function returns a `[[nodiscard]] LifecycleToken`. All lambda overloads are constrained with C++20 `requires` clauses:

| Subscription | C Callback Overload | Accepted Lambda Signatures |
| --- | --- | --- |
| `OnFrame` | `OnFrame(FrameCallback cb, void* userData = nullptr)` | `void(float dt)` or `void()` |
| `OnFixedUpdate` | `OnFixedUpdate(FrameCallback cb, void* userData = nullptr)` | `void(float fixedDt)` or `void()` (triggers lazy Tier 1B `FixedUpdate` PlayerLoop injection) |
| `OnLateUpdate` | `OnLateUpdate(FrameCallback cb, void* userData = nullptr)` | `void(float dt)` or `void()` (triggers lazy Tier 1B `PreLateUpdate` / `PostLateUpdate` PlayerLoop injection) |
| `OnBeforeRender` | `OnBeforeRender(FrameCallback cb, void* userData = nullptr)` | `void(float dt)` or `void()` (lazily subscribes `Application.onBeforeRender`) |
| `OnSceneLoaded` | `OnSceneLoaded(SceneLoadedCallback cb, void* userData = nullptr)` | `void(std::string_view sceneName, int loadMode)` or `void(std::string_view sceneName)` |
| `OnSceneUnloaded` | `OnSceneUnloaded(SceneUnloadedCallback cb, void* userData = nullptr)` | `void(std::string_view sceneName)` |

---

## Real-World C++20 Example

```cpp
#include "./SxIL2CPP_v2/unity.h"

struct ModRuntime {
    Sx::Unity::Lifecycle::LifecycleToken frameTok;
    Sx::Unity::Lifecycle::LifecycleToken lateTok;
    Sx::Unity::Lifecycle::LifecycleToken sceneLoadedTok;
    Sx::Unity::Lifecycle::LifecycleToken sceneUnloadedTok;
    float scanTimer = 0.0f;

    void Start() {
        using namespace Sx::Unity::Lifecycle;

        LifecycleOptions opts{};
        opts.dispatchBudgetPerFrame = 32u;
        opts.hookScenes             = true;

        const AttachMode mode = Sx::Unity::Lifecycle::Start(opts);
        SX_LOG_INFO("Mod", "Lifecycle attached via %s (0 HW slots used)", AttachModeName(mode));

        sceneLoadedTok = OnSceneLoaded([this](std::string_view name, int loadMode) {
            SX_LOG_INFO("Mod", "Scene loaded: %.*s (mode=%d)",
                        static_cast<int>(name.size()), name.data(), loadMode);
            scanTimer = 0.0f;
        });

        sceneUnloadedTok = OnSceneUnloaded([](std::string_view name) {
            SX_LOG_INFO("Mod", "Scene unloaded: %.*s", static_cast<int>(name.size()), name.data());
        });

        frameTok = OnFrame([this](float dt) {
            scanTimer += dt;
            if (scanTimer >= 1.0f) {
                scanTimer = 0.0f;
                // Periodic entity refresh on main thread
            }
        });

        // LateUpdate runs after animations & camera controllers update Transform positions!
        lateTok = OnLateUpdate([](float /*dt*/) {
            // Capture rock-steady bone & camera matrices for zero-jitter ESP
        });
    }
};
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Always Store the Returned `LifecycleToken`!**
> `LifecycleToken` is `[[nodiscard]]` and **unsubscribes in its destructor**. Writing `Lifecycle::OnFrame([]{ ... });` without storing the token subscribes and immediately unsubscribes on the semicolon!

> [!TIP]
> **Capture Camera Matrices in `OnLateUpdate` (or `OnBeforeRender`) for Zero ESP Jitter**
> `OnFrame` fires inside `UnitySynchronizationContext.ExecuteTasks()`, which runs before `MonoBehaviour.LateUpdate` camera follow scripts finish moving the camera. If your ESP boxes lag 1 frame behind fast camera rotation, capture `Camera::CaptureProjection()` inside `OnLateUpdate` or `OnBeforeRender`.

> [!NOTE]
> **Safe Self-Unsubscription & Exception Isolation**
> Destroying a `LifecycleToken` from inside its own callback is explicitly supported and deadlock-free (`subMutex` is never held while callbacks run). Any C++ exception thrown by a subscriber is caught and logged so one faulty listener never crashes the game's frame loop.

---

## Cross-References (XRefs)

- **Layer MOC:** [_Unity Engine MOC](_Unity%20Engine%20MOC.md)
- **Core Threading & Dispatch:** [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md) · [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) · [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md) · [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md)
- **Zero-Slot Mechanisms Used Internally:** [VTableHook](../06%20-%20Hooking%20&%20Memory/VTableHook.md) · [Action Func & ManagedCallback](../04%20-%20System%20Types/Action%20Func%20&%20ManagedCallback.md) · [Event](../03%20-%20API%20&%20Reflection/Event.md) · [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md)
- **Consumers Built on Lifecycle:** [Coroutines](Coroutines.md) · [TripleSnapshot & ObjectCache](TripleSnapshot%20&%20ObjectCache.md) · [Screen & CameraProjection](Screen%20&%20CameraProjection.md) · [Watch & FieldWatcher](../07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md)
- **Recipes:** [Recipe - ESP & Aimbot Snapshot Pipeline](../08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md) · [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)
