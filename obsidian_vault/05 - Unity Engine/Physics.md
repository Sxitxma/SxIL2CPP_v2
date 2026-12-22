---
title: "Physics"
tags:
  - sxil2cpp
  - unity-engine
  - physics
  - raycast
  - rigidbody
aliases:
  - Physics
  - Physics2D
  - Ray
  - LayerMask
  - Collider
  - Rigidbody
  - RaycastHit
  - RaycastHit2D
  - Physics.hpp
layer: "05 - Unity Engine"
header: "include/SxIL2CPP/Unity/Physics.hpp"
namespace: "Sx::Unity"
toggle: "Always On (SxIL2CPP_Core)"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# Unity Physics & Physics2D (`Physics`, `Collider`, `Rigidbody`, `RaycastHit`)

> [!NOTE]
> **Plain-English Overview**
> `include/SxIL2CPP/Unity/Physics.hpp` wraps Unity's 3D and 2D physics modules (`UnityEngine.Physics`, `UnityEngine.Physics2D`, `Collider`, `Rigidbody`, `Ray`, `LayerMask`, `RaycastHit`, `RaycastHit2D`) with **automatic Unity 2018–6000+ ABI resilience** and **graceful degradation** when a game strips `PhysicsModule` or `Physics2DModule` (e.g., 2D-only or UI-only games). It is the primary toolkit for **line-of-sight visibility checks**, **aimbot wallbang/occlusion queries**, **collider AABB extraction**, and **movement/velocity manipulation**.

> [!NOTE]
> **4-Platform & Unity 2018–6000+ Compatibility**
> - **Unity 6 (6000+) vs. Unity 2018–2023 Automatic Probing:**
>   - `Rigidbody::Velocity()` / `SetVelocity()` auto-probes Unity 6 `get_linearVelocity` / `set_linearVelocity` first, then seamlessly falls back to legacy `get_velocity` / `set_velocity`.
>   - `Rigidbody::Drag()` / `SetDrag()` auto-probes Unity 6 `get_linearDamping` / `set_linearDamping` first, then falls back to `get_drag` / `set_drag`.
>   - `RaycastHit` and `RaycastHit2D` **never hardcode Unity struct layouts!** Field offsets (`m_Point`/`point`, `m_Normal`/`normal`, `m_Distance`/`distance`, `m_UV`/`uv`, `m_Fraction`/`fraction`, `m_Collider`/`collider`) and value sizes (`il2cpp_class_value_size`) are probed once at runtime into an `alignas(16) uint8_t[256]` staging buffer, and `get_collider()` is invoked automatically when `m_Collider` stores an instance ID instead of an object pointer.
>   - `Physics::Raycast` / `Linecast` / `OverlapSphere` and `Physics2D::Raycast` cascade gracefully across stripped overloads (e.g., 5-arg → 4-arg → 3-arg).
> - **Non-JB iOS (Titanox 6-Hook Budget):** Consumes **0 hardware breakpoint slots**.
> - **Android Non-Root & BlueStacks:** Pure in-process IL2CPP bindings—zero root, zero external reads, safe across ARM64, ARM32, x86, and x86_64.
> - **`TypeMapTraits` Integration:** Specializes `Sx::System::TypeMapTraits<T>` for `Ray`, `LayerMask`, `Collider`, and `Rigidbody` so they resolve cleanly via [TypeMap](../04%20-%20System%20Types/TypeMap.md).

---

## Complete API Reference

### `Sx::Unity::Ray`

24-byte trivially copyable value struct (`static_assert(sizeof(Ray) == 24)`), matching `UnityEngine.Ray`.

| Member / Method | Description |
| --- | --- |
| `Vector3 origin{}` | Ray origin in world space. |
| `Vector3 direction{0.0f, 0.0f, 1.0f}` | Ray direction vector. |
| `constexpr Ray() noexcept = default` / `constexpr Ray(const Vector3& origin_, const Vector3& direction_) noexcept` | Constructors. |
| `static Ray Normalized(const Vector3& origin_, const Vector3& direction_) noexcept` | Constructs a `Ray` with normalized `direction_`. |
| `constexpr Vector3 GetPoint(float distance) const noexcept` | Computes `origin + direction * distance`. |
| `constexpr bool operator==(const Ray& rhs) const noexcept = default` | Component-wise equality. |

---

### `Sx::Unity::LayerMask`

4-byte trivially copyable value struct (`static_assert(sizeof(LayerMask) == 4)`), matching `UnityEngine.LayerMask`.

| Member / Method | Description |
| --- | --- |
| `static constexpr int32_t All = ~0` | Bitmask matching all 32 Unity layers (`-1`). |
| `int32_t value = 0` | Underlying 32-bit layer bitmask. |
| `constexpr LayerMask() noexcept = default` / `constexpr LayerMask(int32_t mask) noexcept` | Constructors. |
| `constexpr operator int32_t() const noexcept` | Implicit conversion to `int32_t`. |
| `constexpr bool operator==(const LayerMask& rhs) const noexcept = default` | Value equality. |
| `static constexpr LayerMask FromLayer(int32_t layer) noexcept` | Returns `1 << layer` for `0 <= layer < 32`, else `0`. |
| `static int32_t NameToLayer(std::string_view layerName) noexcept` | Calls `LayerMask.NameToLayer(string)` (`-1` if invalid/missing). |
| `static std::string LayerToName(int32_t layer)` | Calls `LayerMask.LayerToName(int)`. |
| `static int32_t GetMask(std::span<const std::string_view> layerNames) noexcept` | Combines `1 << NameToLayer(name)` across all provided layer names. |

---

### `Sx::Unity::Collider` (Inherits `Component`)

Pointer-sized, trivially copyable `Sx::ManagedHandle` wrapping `UnityEngine.Collider`.

| Method | Description |
| --- | --- |
| Constructors (`default`, `nullptr_t`, `Il2CppObject*`, `Sx::Object`, `UnityObject`, `Component`), `operator==`, `AsComponent()` | Standard Unity component handle interface. |
| `System::Bounds Bounds() const noexcept` | World-space bounding box (`Collider.bounds`) — ideal input to `CameraProjection::WorldBoundsToScreenRect()`. |
| `bool Enabled() const noexcept` / `void SetEnabled(bool enabled) const noexcept` | Gets/sets `Collider.enabled` (e.g., noclip / hitbox toggle). |
| `bool IsTrigger() const noexcept` / `void SetIsTrigger(bool trigger) const noexcept` | Gets/sets `Collider.isTrigger`. |
| `Rigidbody AttachedRigidbody() const noexcept` | Returns the owning `Rigidbody` (empty handle if static collider). |

---

### `Sx::Unity::Rigidbody` (Inherits `Component`)

Pointer-sized, trivially copyable `Sx::ManagedHandle` wrapping `UnityEngine.Rigidbody`.

| Method | Description |
| --- | --- |
| Constructors (`default`, `nullptr_t`, `Il2CppObject*`, `Sx::Object`, `UnityObject`, `Component`), `operator==`, `AsComponent()` | Standard Unity component handle interface. |
| `Position()` / `SetPosition(const Vector3& pos)` | Physics body world position. |
| `Rotation()` / `SetRotation(const Quaternion& rot)` | Physics body world rotation. |
| `Velocity()` / `SetVelocity(const Vector3& vel)` | **Unity 6 + legacy safe:** auto-selects `linearVelocity` (Unity 6) or `velocity` (2018–2023). |
| `AngularVelocity()` / `SetAngularVelocity(const Vector3& vel)` | Rotational velocity in radians/sec. |
| `Drag()` / `SetDrag(float drag)` | **Unity 6 + legacy safe:** auto-selects `linearDamping` (Unity 6) or `drag` (2018–2023). |
| `Mass()` / `SetMass(float mass)` | Body mass. |
| `UseGravity()` / `SetUseGravity(bool useGravity)` | Whether gravity affects the body. |
| `IsKinematic()` / `SetIsKinematic(bool kinematic)` | Whether physics simulation drives the body. |
| `void AddForce(const Vector3& force, int32_t forceMode = 0) const noexcept` | Applies force (`ForceMode`: `0=Force`, `1=Impulse`, `2=VelocityChange`, `5=Acceleration`; falls back to 1-arg `AddForce(Vector3)` if stripped). |

---

### `RaycastHit` & `RaycastHit2D` (Version-Safe Decoded Structs)

```cpp
struct RaycastHit {
    Vector3  point{};
    Vector3  normal{};
    float    distance   = 0.0f;
    Vector2  textureCoord{};
    int32_t  colliderId = 0;
    Collider collider{};
};

struct RaycastHit2D {
    Vector2   point{};
    Vector2   normal{};
    float     distance   = 0.0f;
    float     fraction   = 0.0f;
    int32_t   colliderId = 0;
    Component collider{};
};
```

---

### `Sx::Unity::Physics` (Static 3D Facade)

| Signature | Description |
| --- | --- |
| `static bool Raycast(const Vector3& origin, const Vector3& direction, RaycastHit& outHit, float maxDistance = 1e30f, int32_t layerMask = LayerMask::All) noexcept` | Casts a 3D ray and decodes `outHit` cleanly across Unity 2018–6000+. |
| `static bool Raycast(const Ray& ray, RaycastHit& outHit, float maxDistance = 1e30f, int32_t layerMask = LayerMask::All) noexcept` | Overload taking a `Ray` (falls back to `origin`/`direction` overload if `Raycast(Ray, ...)` is stripped). |
| `static bool Raycast(const Vector3& origin, const Vector3& direction, float maxDistance = 1e30f, int32_t layerMask = LayerMask::All) noexcept` | Boolean-only raycast using fast direct calls when available. |
| `static bool Linecast(const Vector3& start, const Vector3& end, RaycastHit& outHit, int32_t layerMask = LayerMask::All) noexcept` | Tests line segment `[start, end]` and decodes `outHit`. |
| `static bool Linecast(const Vector3& start, const Vector3& end, int32_t layerMask = LayerMask::All) noexcept` | Fast boolean-only line-of-sight occlusion check between two 3D points! |
| `static std::vector<Collider> OverlapSphere(const Vector3& position, float radius, int32_t layerMask = LayerMask::All)` | Returns all alive `Collider`s intersecting the sphere (falls back to 2-arg overload if stripped). |
| `static Vector3 Gravity() noexcept` / `static void SetGravity(const Vector3& gravity) noexcept` | Gets/sets global 3D `Physics.gravity`. |

---

### `Sx::Unity::Physics2D` (Static 2D Facade)

| Signature | Description |
| --- | --- |
| `static bool Raycast(const Vector2& origin, const Vector2& direction, RaycastHit2D& outHit, float distance = 1e30f, int32_t layerMask = LayerMask::All) noexcept` | Casts a 2D ray, unboxes and dynamically decodes `RaycastHit2D`; returns `true` iff a collider or positive fraction was hit. |
| `static Vector2 Gravity() noexcept` / `static void SetGravity(const Vector2& gravity) noexcept` | Gets/sets global 2D `Physics2D.gravity`. |

---

### `Sx::System::TypeMapTraits` Specializations

`Physics.hpp` specializes `Sx::System::TypeMapTraits` for:
- `Sx::Unity::Ray`
- `Sx::Unity::LayerMask`
- `Sx::Unity::Collider`
- `Sx::Unity::Rigidbody`

---

## Real-World C++20 Examples

### 1. Aimbot / ESP Line-of-Sight Visibility Check (Excluding Ignore-Raycast & Player Layers)

```cpp
#include "./SxIL2CPP_v2/unity.h"
#include <array>

bool IsEnemyVisible(const Sx::Unity::Vector3& camEye,
                    const Sx::Unity::Vector3& enemyHead,
                    Sx::Unity::GameObject enemyRoot) {
    using namespace Sx::Unity;

    // Build mask excluding "Ignore Raycast" and "UI" layers
    static const int32_t ignoreLayers = LayerMask::GetMask(
        std::array<std::string_view, 2>{"Ignore Raycast", "UI"});
    const int32_t worldMask = LayerMask::All & ~ignoreLayers;

    RaycastHit hit{};
    if (!Physics::Linecast(camEye, enemyHead, hit, worldMask)) {
        return true; // Unobstructed line of sight!
    }

    // Check if the ray hit the enemy's own collider (or a child of enemyRoot)
    if (hit.collider && hit.collider.GetGameObject() == enemyRoot) {
        return true;
    }
    return false;
}
```

### 2. Proximity Loot / Enemy Scan with `Physics::OverlapSphere`

```cpp
void ScanNearbyColliders(const Sx::Unity::Vector3& playerPos, float radius) {
    auto hits = Sx::Unity::Physics::OverlapSphere(playerPos, radius);
    for (const auto& col : hits) {
        auto go = col.GetGameObject();
        auto rb = col.AttachedRigidbody();
        if (rb) {
            auto vel = rb.Velocity(); // Works on Unity 6 (linearVelocity) AND Unity 2018-2023 (velocity)!
            SX_LOG_INFO("Phys", "Nearby body '%s' speed=%.2f", go.Name().c_str(), vel.Magnitude());
        }
    }
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Main-Thread Only — Never Raycast from an Overlay Render Thread!**
> PhysX / Box2D queries (`Physics::Raycast`, `Linecast`, `OverlapSphere`) MUST run on the Unity main thread (inside `Lifecycle::OnFrame` or `OnFixedUpdate`). Compute a `bool visible` flag per entity during snapshot collection and publish it via [`TripleSnapshot<T>`](TripleSnapshot%20&%20ObjectCache.md) to your render thread.

> [!TIP]
> **Watch Out for `LayerMask` Defaults on Stripped Games**
> If a game strips the 5-arg `Physics.Raycast(..., layerMask)` overload and falls back to the 3-arg overload, Unity's default mask (`DefaultRaycastLayers = ~4`, excluding `Ignore Raycast`) applies. Verify your target game's layer names once via `LayerMask::LayerToName(0..31)`.

---

## Cross-References (XRefs)

- **Layer MOC:** [_Unity Engine MOC](_Unity%20Engine%20MOC.md)
- **Base Handles & Math:** [UnityObject & UnityObjectPtr](UnityObject%20&%20UnityObjectPtr.md) · [Engine Facades](Engine%20Facades.md) · [Math Suite](../04%20-%20System%20Types/Math%20Suite.md) · [TypeMap](../04%20-%20System%20Types/TypeMap.md)
- **ESP / Aimbot Integration:** [Screen & CameraProjection](Screen%20&%20CameraProjection.md) · [TripleSnapshot & ObjectCache](TripleSnapshot%20&%20ObjectCache.md) · [Lifecycle](Lifecycle.md) · [Recipe - ESP & Aimbot Snapshot Pipeline](../08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md)
