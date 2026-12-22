# Physics (3D & 2D)

`Physics.hpp` wraps Unity's 3D and 2D physics APIs: `Physics`, `Physics2D`, `Ray`, `LayerMask`, `Collider`, `Rigidbody`, `RaycastHit`, and `RaycastHit2D`. Use it to run line-of-sight checks, query nearby colliders, read or edit rigidbody velocities, and change gravity across Unity 2018 through Unity 6.

```cpp
#include <SxIL2CPP/Unity/Physics.hpp> // or #include "unity.h"
```

Header: `include/SxIL2CPP/Unity/Physics.hpp`

## Quick Examples

### 1. Cast a 3D ray and inspect what it hits

```cpp
#include <SxIL2CPP/Unity/Physics.hpp>

using namespace Sx::Unity;

if (Camera cam = Camera::Main()) {
    Transform camTr = cam.GetTransform();
    RaycastHit hit{};
    if (Physics::Raycast(camTr.Position(), camTr.Forward(), hit, 200.0f)) {
        GameObject hitObj = hit.collider.GetGameObject();
        float dist = hit.distance;
    }
}
```

### 2. Filter layers and find colliders inside a sphere

```cpp
using namespace Sx::Unity;

std::string_view layers[] = {"Enemies", "Props"};
int32_t mask = LayerMask::GetMask(layers);

std::vector<Collider> nearby = Physics::OverlapSphere({0.0f, 1.0f, 0.0f}, 15.0f, mask);
for (Collider col : nearby) {
    if (Rigidbody rb = col.AttachedRigidbody()) {
        rb.AddForce({0.0f, 500.0f, 0.0f});
    }
}
```

### 3. Edit a Rigidbody and run a 2D raycast

```cpp
using namespace Sx::Unity;

if (Rigidbody rb = Rigidbody(player.GetComponentByName("Rigidbody"))) {
    rb.SetUseGravity(false);
    rb.SetVelocity({0.0f, 10.0f, 0.0f});
}

RaycastHit2D hit2D{};
bool hitGround = Physics2D::Raycast({0.0f, 2.0f}, {0.0f, -1.0f}, hit2D, 5.0f);
```

## Key APIs

| API | What it does |
| --- | --- |
| `Physics::Raycast(origin, dir, outHit, maxDist, mask)` | Casts a 3D ray and fills `RaycastHit` (`point`, `normal`, `distance`, `collider`). |
| `Physics::Linecast(start, end, outHit, mask)` | Checks for any collider blocking the segment between `start` and `end`. |
| `Physics::OverlapSphere(pos, radius, mask)` | Returns all 3D `Collider` handles overlapping a sphere. |
| `Physics::Gravity()` / `SetGravity(v)` | Gets or sets Unity's 3D world gravity vector. |
| `Physics2D::Raycast(origin, dir, outHit, dist, mask)` | Casts a 2D ray and fills `RaycastHit2D` (`point`, `normal`, `fraction`, `collider`). |
| `Physics2D::Gravity()` / `SetGravity(v)` | Gets or sets Unity's 2D world gravity vector. |
| `LayerMask::FromLayer(i)` / `NameToLayer(name)` / `GetMask(names)` | Builds Unity layer bitmasks by index or layer name (`LayerMask::All` hits all layers). |
| `Collider::Bounds()` / `Enabled()` / `IsTrigger()` / `AttachedRigidbody()` | Reads or toggles collider state, world bounds, and parent `Rigidbody`. |
| `Rigidbody::Position()` / `Velocity()` / `Drag()` / `Mass()` / `AddForce()` | Reads and updates rigidbody motion, damping, gravity, and kinematic mode. |

## Good to Know

- `Rigidbody::Velocity()` and `Drag()` automatically adapt to Unity 6's `linearVelocity`/`linearDamping` rename as well as older Unity versions.
- `RaycastHit` and `RaycastHit2D` look up struct fields at runtime, so layout changes between Unity 2018 and Unity 6000+ won't break your build.
- If a game strips the 3D or 2D physics module, calls return `false` or empty defaults instead of crashing. Always run physics calls on the Unity main thread.

## See Also

- [Engine](Engine.md) — `Transform`, `Component`, `GameObject`, and `Camera`
- [Math](../system/Math.md) — `Vector2`, `Vector3`, `Quaternion`, and `Bounds`
- [Lifecycle](Lifecycle.md) — Running physics edits inside `OnFixedUpdate` or `OnFrame`
- [Back to All Features](../../APIReference.md)
