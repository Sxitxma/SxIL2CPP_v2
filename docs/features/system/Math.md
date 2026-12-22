# Unity Math Types (`Sx::System`)

`Math.hpp` defines 9 layout-exact C++ structs matching Unity's core math types: `Vector2`, `Vector3`, `Vector4`, `Quaternion`, `Color`, `Color32`, `Rect`, `Bounds`, and column-major `Matrix4x4`. They are mainly used to read/write Unity fields and methods by value, compute rotations/distances, and run `WorldToScreen` projections in native C++.

**Include:** `#include "./SxIL2CPP_v2/include.h"` (or `#include "./SxIL2CPP_v2/system.h"`) · **Header:** `include/SxIL2CPP/System/Math.hpp`

## Quick Examples

### 1. Compute directions, distances, and rotations (`Vector3` & `Quaternion`)

```cpp
using namespace Sx::System;

Vector3 toTarget = targetPos - myPos;
float   dist     = Vector3::Distance(myPos, targetPos);
Vector3 dir      = toTarget.Normalized();

Quaternion aimRot    = Quaternion::LookRotation(dir);
Quaternion smoothRot = Quaternion::Slerp(currentRot, aimRot, 0.15f);
Vector3    eulerDeg  = smoothRot.ToEuler();
```

### 2. Project a 3D world position onto screen pixels (`Matrix4x4::WorldToScreen`)

```cpp
using namespace Sx::System;

// viewProj = projMatrix * worldToCameraMatrix (Unity column-major)
Vector3 screen{};
if (Matrix4x4::WorldToScreen(enemyPos, viewProj, 1920.0f, 1080.0f, screen)) {
    // screen.x, screen.y are top-left pixel coords (y=0 at top); screen.z is NDC depth
    DrawMarker(screen.x, screen.y);
}
```

### 3. Work with `Color`, `Color32`, `Rect`, and `Bounds`

```cpp
using namespace Sx::System;

Color   tint    = Color::Lerp(Color::Red(), Color::Yellow(), 0.5f);
Color32 rgba8   = tint.ToColor32();              // 4-byte RGBA (0..255)

Rect   hudBox(10.0f, 20.0f, 200.0f, 80.0f);
bool   hovered = hudBox.Contains(Vector2{ 50.0f, 40.0f });

Bounds hitbox(Vector3{ 0.0f, 1.0f, 0.0f }, Vector3{ 1.0f, 2.0f, 1.0f });
bool   inside  = hitbox.Contains(hitPoint);
```

### 4. Pass math structs directly to C# fields, methods, or boxed `Sx::Object`

```cpp
using namespace Sx::System;

// Value structs pass directly by value (zero boxing unless targeting System.Object)
Vector3 pos = transformObj.Prop<Vector3>("position");
setPosMethod.Invoke<void>(transformObj, pos + Vector3::Up() * 2.0f);

// Works with TypeMap & ManagedArg when boxing into System.Object
Sx::Object boxedPos = Sx::ManagedArg<Sx::Object>(pos).Get();
```

## Key APIs

| API | What it does |
|---|---|
| `Vector2` (8B) | 2D vector: `Zero`..`Right`, `Magnitude`, `SqrMagnitude`, `Normalized`, `Dot`, `Distance`, `Angle`, `Lerp`, `LerpUnclamped`, arithmetic ops. |
| `Vector3` (12B) | 3D vector: `Zero`..`Backward`, `Magnitude`, `Normalized`, `Dot`, `Cross`, `Distance`, `Angle`, `SignedAngle`, `Project`, `ProjectOnPlane`, `Reflect`, `Lerp`, `MoveTowards`, `ClampMagnitude`. |
| `Vector4` (16B) | 4D vector: `Zero`, `One`, `Magnitude`, `SqrMagnitude`, `Normalized`, `Dot`, component and scalar arithmetic ops. |
| `Quaternion` (16B) | Rotation: `Identity`, `operator*(Quaternion)`, `operator*(Vector3)`, `Normalized`, `Conjugate`, `Inverse`, `ToEuler`, `ToAngleAxis`, `FromEuler`, `AngleAxis`, `LookRotation`, `Slerp`, `Lerp`, `Dot`, `Angle`. |
| `Color` (16B) / `Color32` (4B) | Float & 8-bit RGBA: `White`, `Black`, `Red`, `Green`, `Blue`, `Yellow`, `Cyan`, `Magenta`, `Clear`, `Lerp`, `ToColor32()`, `ToColor()`. |
| `Rect` (16B) / `Bounds` (24B) | 2D/3D boxes: `Rect` (`XMin`/`YMin`/`XMax`/`YMax`, `Center`, `Size`, `Contains`); `Bounds` (`center`, `extents`, `Size`, `Min`, `Max`, `Contains`). |
| `Matrix4x4` (64B) | Column-major 4×4 matrix: `Identity`, `Zero`, `operator*`, `MultiplyPoint`, `MultiplyPoint3x4`, `MultiplyVector`, `Transpose`, `WorldToScreen(...)`. |

## Good to Know

- All 9 structs are plain, trivially copyable value types in `namespace Sx::System` — no GC handles or `.Raw()` pointers are needed.
- `Matrix4x4` uses Unity's column-major memory order (`m00, m10, m20, m30, m01, ...`).
- For `Ray` (`Sx::Unity::Ray`), see `Unity/Physics.hpp`; for split-screen/Retina/notch-aware screen projection (`CameraProjection`), see [`Screen.md`](../unity/Screen.md).

## See Also

- [`Screen` & `CameraProjection`](../unity/Screen.md)
- [`Unity Engine` (`Transform`, `Camera`)](../unity/Engine.md)
- [`TypeMap`](TypeMap.md)
- [`ManagedArg<T>`](ManagedArg.md)
- [Back to All Features](../../APIReference.md)
