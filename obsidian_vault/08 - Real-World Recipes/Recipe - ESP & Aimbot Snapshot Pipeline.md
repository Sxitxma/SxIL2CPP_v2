---
title: Recipe — ESP & Aimbot Snapshot Pipeline
tags:
  - recipe
  - esp
  - aimbot
  - triple-snapshot
  - imgui
  - lifecycle
  - zero-hw-slot
aliases:
  - ESP & Aimbot Snapshot Pipeline
  - Recipe ESP
layer: recipes
header: include.h
namespace: Sx, Sx::Unity, Sx::System
toggle: Core + Unity (always enabled, 0 opt-in toggles required)
platforms:
  - windows
  - linux
  - android
  - ios
---

# Recipe — ESP & Aimbot Snapshot Pipeline

## Goal & Architectural Contract

The #1 cause of crashes, stutters, and random `NullReferenceException` / GC corruption in Unity overlays (DX11/DX12/Vulkan/OpenGL ES/Metal + ImGui) is **calling IL2CPP or reading Unity objects from the graphics render thread**.

This recipe builds a **crash-proof, wait-free, 1000+ FPS ESP & aimbot pipeline** with:
- **0 IL2CPP calls on the render thread** (strict SPSC handoff via [`TripleSnapshot<T>`](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md)),
- **0 mutexes and 0 allocations on the render hot path**,
- **0 hardware hook slots** (driven by [Unity::Lifecycle::Start()](../05%20-%20Unity%20Engine/Lifecycle.md) on `UnitySynchronizationContext.ExecuteTasks`),
- **Automatic GC & scene-unload safety** via [`UnityObjectCache<T>`](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md) (`GcWeakRef` + `m_CachedPtr` liveness check), and
- **DPI / Retina / notch / letterbox accuracy** via [CameraProjection](../05%20-%20Unity%20Engine/Screen%20&%20CameraProjection.md) (`pixelRect`, `dpiScale`, `originTopLeft`).

```mermaid
flowchart LR
    subgraph Main["Unity Main Thread (Lifecycle::OnFrame — 0 HW Slots)"]
        Scan["Periodic Entity Scan<br/>FindObjectsByType -> UnityObjectCache&lt;Player&gt;"]
        Cap["Camera::Main().CaptureProjection(...)"]
        Loop["cache.ForEachAlive -> Read Transform &amp; Mirror Fields"]
        Pub["g_snapshot.Publish() (Wait-Free Atomic Swap)"]
        Scan --> Loop
        Cap --> Pub
        Loop --> Pub
    end

    subgraph Render["DX11 / Vulkan / Metal Render Thread (Zero IL2CPP Calls)"]
        Read["const auto&amp; snap = g_snapshot.Read()"]
        Proj["snap.camera.WorldToScreen(...)<br/>WorldBoundsToScreenRect(...)"]
        Draw["ImGui DrawList (Boxes, HP Bars, Snaplines, Aimbot FOV)"]
        Read --> Proj --> Draw
    end

    Pub -.->|"Lock-Free SPSC Triple Buffer"| Read
```

---

## Step 1 — Define a Zero-Overhead Declarative `Sx::Mirror`

Using [Sx::Mirror](../03%20-%20API%20&%20Reflection/Mirror.md) gives pointer-sized (`sizeof == sizeof(void*)`), trivially-copyable, GC-barrier-aware access to your game's `PlayerController` without manual offset math:

```cpp
#include "./SxIL2CPP_v2/include.h"
#include <cmath>
#include <string>
#include <vector>

struct PlayerMirror : Sx::Mirror<PlayerMirror, Sx::Unity::Behaviour> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll", "Game.PlayerController")

    SX_MIRROR_FIELD(float,             Health,    "health")
    SX_MIRROR_FIELD(float,             MaxHealth, "maxHealth")
    SX_MIRROR_FIELD(int32_t,           TeamId,    "teamId")
    SX_MIRROR_FIELD(bool,              IsLocal,   "isLocalPlayer")
    SX_MIRROR_FIELD(Sx::System::String, Nickname, "displayName")
};
```

> [!TIP]
> **Obfuscated Game?**
> Replace the field name strings with [Sx::FieldQuery](../03%20-%20API%20&%20Reflection/Query%20v2.md) predicates (e.g., `(Sx::FieldQuery{}.Pattern("{private, Single, nullptr}").Unique())`). See [Recipe - Surviving BeeByte Obfuscation & Game Updates](Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md).

---

## Step 2 — Define Plain-Data Snapshot Structs & Global `TripleSnapshot`

Every struct stored inside `TripleSnapshot<T>` must contain **only plain C++ data** (no `Sx::Object`, no `Il2CppObject*`, no `Sx::String` handles — convert strings to `std::string` on the main thread!).

```cpp
struct EspEntity {
    Sx::System::Vector3 feetPos{};
    Sx::System::Vector3 headPos{};
    Sx::System::Bounds  worldBounds{};
    float               health    = 0.0f;
    float               maxHealth = 100.0f;
    int32_t             teamId    = 0;
    bool                isEnemy   = false;
    std::string         name;
};

struct EspFrameSnapshot {
    Sx::Unity::CameraProjection camera{};
    Sx::System::Vector3         localPos{};
    int32_t                     localTeam = -1;
    std::vector<EspEntity>      entities;
};

namespace {
    Sx::Unity::TripleSnapshot<EspFrameSnapshot> g_espSnapshot;
    Sx::Unity::UnityObjectCache<PlayerMirror>   g_playerCache;
    Sx::Unity::Lifecycle::LifecycleToken        g_frameToken;
    Sx::Unity::Lifecycle::LifecycleToken        g_sceneUnloadToken;
    float                                       g_rescanTimer = 0.0f;
}
```

---

## Step 3 — Producer: Populate & Publish on the Unity Main Thread

Attach via `Sx::Unity::Lifecycle::Start()` (consumes **0 hardware hook slots** on Non-JB iOS!). Rescan the scene only every `0.5s` (never every frame!) and reuse the back-buffer `std::vector` capacity inside `g_espSnapshot.WriteSlot()` so steady-state publishing performs **zero heap allocations**.

```cpp
void RefreshPlayerCache() {
    Sx::Class playerCls = PlayerMirror::StaticClass();
    if (!playerCls.Valid()) return;

    g_playerCache.Clear();
    const auto found = Sx::Unity::GameObject::FindObjectsByType(playerCls, /*includeInactive=*/false);
    g_playerCache.Reserve(found.size());
    for (const Sx::Unity::UnityObject& uo : found) {
        if (PlayerMirror p = PlayerMirror::Cast(uo.AsObject()); p.IsAlive()) {
            g_playerCache.Add(p);
        }
    }
}

void StartEspPipeline() {
    auto mode = Sx::Unity::Lifecycle::Start();
    SX_LOG_INFO("ESP", "Lifecycle attached via %s (0 HW slots)",
                Sx::Unity::Lifecycle::AttachModeName(mode));

    // Automatically purge weak cache on scene unload so no stale entities linger
    g_sceneUnloadToken = Sx::Unity::Lifecycle::OnSceneUnloaded([](std::string_view /*scene*/) {
        g_playerCache.Clear();
        g_rescanTimer = 999.0f; // force immediate rescan in new scene
    });

    g_frameToken = Sx::Unity::Lifecycle::OnFrame([](float dt) {
        g_rescanTimer += dt;
        if (g_rescanTimer >= 0.5f) {
            g_rescanTimer = 0.0f;
            RefreshPlayerCache();
        }

        EspFrameSnapshot& dst = g_espSnapshot.WriteSlot();
        dst.entities.clear(); // preserves allocated capacity!

        // Capture CameraProjection with accurate DPI scaling (Retina 2x/3x on iOS/Android)
        const Sx::Unity::Camera mainCam = Sx::Unity::Camera::Main();
        const float dpiScale = Sx::Unity::Screen::ScaleFactor();
        dst.camera = mainCam.IsAlive()
            ? mainCam.CaptureProjection(/*originTopLeft=*/true, dpiScale)
            : Sx::Unity::CameraProjection{};

        if (!dst.camera.valid) {
            g_espSnapshot.Publish();
            return;
        }

        // First pass: find local player team/pos (ForEachAlive strongly pins & compacts dead entries)
        dst.localTeam = -1;
        g_playerCache.ForEachAlive([&](PlayerMirror p) {
            if (p.IsLocal()) {
                dst.localTeam = p.TeamId();
                if (auto tr = p.GetTransform(); tr.IsAlive()) {
                    dst.localPos = tr.Position();
                }
            }
        });

        // Second pass: collect live entities into plain C++ PODs
        g_playerCache.ForEachAlive([&](PlayerMirror p) {
            if (p.IsLocal()) return;
            const float hp = p.Health();
            if (hp <= 0.0f) return;

            const Sx::Unity::Transform tr = p.GetTransform();
            if (!tr.IsAlive()) return;

            const Sx::System::Vector3 feet = tr.Position();
            const Sx::System::Vector3 head{feet.x, feet.y + 1.75f, feet.z};

            EspEntity e{};
            e.feetPos     = feet;
            e.headPos     = head;
            e.worldBounds = Sx::System::Bounds{
                Sx::System::Vector3{feet.x, feet.y + 0.9f, feet.z},
                Sx::System::Vector3{0.4f, 0.9f, 0.4f}
            };
            e.health    = hp;
            e.maxHealth = p.MaxHealth();
            e.teamId    = p.TeamId();
            e.isEnemy   = (dst.localTeam < 0 || e.teamId != dst.localTeam);
            if (Sx::System::String nick = p.Nickname(); nick.Valid()) {
                e.name = nick.ToUtf8();
            }
            dst.entities.push_back(std::move(e));
        });

        // Wait-free atomic publish for the render thread
        g_espSnapshot.Publish();
    });
}
```

---

## Step 4 — Consumer: Render ESP & Pick Aimbot Target on the Render Thread

Inside your DX11 `Present`, Vulkan `vkQueuePresentKHR`, OpenGL `eglSwapBuffers`, or Metal `presentDrawable` hook:

```cpp
// Runs purely on the render thread — ZERO locks, ZERO IL2CPP calls!
void RenderEspOverlay(float overlayCenterX, float overlayCenterY, float aimFovPx) {
    const EspFrameSnapshot& snap = g_espSnapshot.Read();
    if (!snap.camera.valid) return;

    const EspEntity* bestAimTarget = nullptr;
    float            bestDistSq    = aimFovPx * aimFovPx;
    Sx::System::Vector3 bestHeadScreen{};

    for (const EspEntity& e : snap.entities) {
        if (!e.isEnemy) continue;

        // 1. Accurate 3D AABB -> 2D screen bounding box (respects pixelRect, notch & DPI!)
        Sx::System::Rect box{};
        if (snap.camera.WorldBoundsToScreenRect(e.worldBounds, box)) {
            // Draw2DBox(box.x, box.y, box.width, box.height, hpFraction, e.name);
            (void)box;
        }

        // 2. Project head position for FOV-based aimbot selection
        Sx::System::Vector3 headScreen{};
        if (snap.camera.WorldToScreen(e.headPos, headScreen)) {
            const float dx = headScreen.x - overlayCenterX;
            const float dy = headScreen.y - overlayCenterY;
            const float d2 = dx * dx + dy * dy;
            if (d2 < bestDistSq) {
                bestDistSq     = d2;
                bestAimTarget  = &e;
                bestHeadScreen = headScreen;
            }
        }
    }

    if (bestAimTarget != nullptr) {
        // DrawAimSnapline(overlayCenterX, overlayCenterY, bestHeadScreen.x, bestHeadScreen.y);
        (void)bestHeadScreen;
    }
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Store `Sx::Unity::Transform` or `Sx::Object` Inside `EspFrameSnapshot`**
> Anything read on the render thread must be **pure C++ value data** (`Vector3`, `Bounds`, `CameraProjection`, `std::string`). Storing managed handles in the snapshot and calling `.Position()` on the render thread violates Unity's single-thread engine contract and causes random crashes on `m_CachedPtr` destruction.

> [!WARNING]
> **Match `originTopLeft` and `dpiScale` to Your Overlay Coordinate Space**
> - **ImGui / Direct3D / Metal:** `originTopLeft = true` (`y = 0` at top).
> - **OpenGL bottom-left overlays:** `originTopLeft = false`.
> - **iOS Metal / UIKit overlays using logical points:** pass `Sx::Unity::Screen::ScaleFactor()` (2.0 or 3.0 on Retina displays) so `WorldToScreen` outputs points rather than physical pixels. If your overlay renders in raw physical pixels (e.g., Windows DX11 backbuffer), pass `1.0f`.

> [!TIP]
> **Keep Aimbot Writes on the Main Thread**
> If your aimbot writes camera pitch/yaw or invokes a Unity method, write the chosen target's coordinates to a small atomic struct or enqueue it via [Sx::Dispatcher::Post()](../02%20-%20Platform%20&%20Core/UnityDispatcher.md) so the actual Unity write executes on the next main-thread frame.

---

## Cross-References (XRefs)

- **Core Pipeline Components:** [TripleSnapshot & ObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md) · [Screen & CameraProjection](../05%20-%20Unity%20Engine/Screen%20&%20CameraProjection.md) · [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md) · [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md) · [Engine Facades](../05%20-%20Unity%20Engine/Engine%20Facades.md) · [UnityObject & UnityObjectPtr](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md) · [Math Suite](../04%20-%20System%20Types/Math%20Suite.md)
- **Thread & GC Safety:** [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md) · [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) · [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md)
- **Next Recipes:** [Recipe - Surviving BeeByte Obfuscation & Game Updates](Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md) · [Recipe - Non-JB iOS Mod Under 6-Hook Limit](Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)
- **Layer MOC:** [_Recipes MOC](_Recipes%20MOC.md)
