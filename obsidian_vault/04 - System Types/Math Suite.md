---
title: Math Suite
tags:
  - system
  - math
  - vector
  - quaternion
  - matrix
  - color
  - esp
aliases:
  - Vector2
  - Vector3
  - Vector4
  - Quaternion
  - Color
  - Color32
  - Rect
  - Bounds
  - Matrix4x4
  - Sx::System::Vector3
  - Sx::System::Matrix4x4
layer: system
header: include/SxIL2CPP/System/Math.hpp
namespace: Sx::System
platforms: [windows, linux, android, ios]
---

# Unity Math Suite (`Vector2`..`Vector4`, `Quaternion`, `Color`/`Color32`, `Rect`, `Bounds`, `Matrix4x4`)

> [!NOTE]
> **Plain-English Overview**
> `Math.hpp` provides 9 **bit-for-bit ABI-identical** C++20 structs matching `UnityEngine`'s core math types: `Vector2`, `Vector3`, `Vector4`, `Quaternion`, `Color`, `Color32`, `Rect`, `Bounds`, and column-major `Matrix4x4`. Because they are plain trivially copyable value structs with full native implementations (`src/System/Math.cpp`), you can compute aimbot angles, bone transforms, quaternion rotations, bounding boxes, and **zero-IL2CPP-call `Matrix4x4::WorldToScreen` projections** directly on background/render threads at native C++ speed — while also passing them seamlessly by value to IL2CPP hooks, `Field::Get/Set`, `Method::Invoke`, `ManagedArg<Sx::Object>` boxing, and `ManagedCallback` `Action`/`Func` delegates!

---

> [!NOTE]
> **Memory, GC & ABI Guarantees**
> - **Exact `static_assert`-verified sizes & trivial copyability**:
>   - `Vector2` = **8 B**, `Vector3` = **12 B**, `Vector4` = **16 B**, `Quaternion` = **16 B**, `Color` = **16 B**, `Color32` = **4 B**, `Rect` = **16 B**, `Bounds` = **24 B**, `Matrix4x4` = **64 B**.
>   - Every struct satisfies `std::is_trivially_copyable_v<T>`.
> - **Zero GC / Zero IL2CPP overhead**: All arithmetic, normalization, interpolation, Euler/Quaternion conversion, and `WorldToScreen` projection execute purely in native C++ (`noexcept`), completely thread-safe for render threads and [TripleSnapshot & ObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md) pipelines!
> - **Division-by-zero & Gimbal-lock safe**: Scalar/vector division by `0.0f` returns zero (or `Identity()` for `Quaternion`), `Normalized()` / `Inverse()` guard against near-zero magnitudes (`kSqrEpsilon = 1e-12f`), and `Quaternion::ToEuler()` matches **Unity's intrinsic Y-X-Z Euler order** (`q_y * q_x * q_z`) with NaN-free gimbal-lock folding at `X = +/-90°`.
> - **Full `TypeMap` & `ManagedArg` integration**: All 9 structs are built into [`ToIl2CppClass<T>()`](TypeMap.md) (`UnityEngine.*` in `UnityCore`), so `Array<Vector3>`, `List<Color>`, `Dictionary<String, Object>` auto-boxing, and `ManagedCallback::CreateAction<Vector3, Quaternion>(...)` work out of the box!
> - **Namespace note**: All 9 math structs live in `Sx::System::*` (not hoisted into `namespace Sx` by `include.h`).

---

## Complete Struct, Operator & Method Reference

### 1. `Sx::System::Vector2` (8 bytes)

- **Fields**: `float x = 0.0f; float y = 0.0f;`
- **Constructors**: `Vector2()`, `Vector2(float x_, float y_)`
- **Constants**: `Zero()`, `One()`, `Up()`, `Down()`, `Left()`, `Right()`
- **Operators**: unary `-`, binary `+ - * /` (vector-vector & vector-scalar), compound `+= -= *= /=`, `==`, free scalar-LHS `+ - * /`
- **Methods**: `SqrMagnitude()`, `Magnitude()`, `Normalized()`, `Normalize()`
- **Static Methods**: `Dot(a, b)`, `Distance(a, b)`, `Angle(from, to)` (degrees), `Lerp(a, b, t)` (clamped `[0,1]`), `LerpUnclamped(a, b, t)`

---

### 2. `Sx::System::Vector3` (12 bytes)

- **Fields**: `float x = 0.0f; float y = 0.0f; float z = 0.0f;`
- **Constructors**: `Vector3()`, `Vector3(float x_, float y_, float z_)`, `explicit Vector3(const Vector2& v, float z_ = 0.0f)`
- **Constants**: `Zero()`, `One()`, `Up()`, `Down()`, `Left()`, `Right()`, `Forward()`, `Backward()`
- **Operators**: unary `-`, binary `+ - * /` (vector-vector & vector-scalar), compound `+= -= *= /=`, `==`, free scalar-LHS `+ - * /`
- **Methods**: `SqrMagnitude()`, `Magnitude()`, `Normalized()`, `Normalize()`
- **Static Methods**: `Dot(a, b)`, `Cross(a, b)`, `Distance(a, b)`, `Angle(from, to)` (degrees), `SignedAngle(from, to, axis)` (degrees), `Project(vec, onNormal)`, `ProjectOnPlane(vec, planeNormal)`, `Reflect(inDirection, inNormal)`, `Orthogonal(v)`, `Lerp(a, b, t)`, `LerpUnclamped(a, b, t)`, `MoveTowards(current, target, maxDistanceDelta)`, `ClampMagnitude(vec, maxLength)`

---

### 3. `Sx::System::Vector4` (16 bytes)

- **Fields**: `float x = 0.0f; float y = 0.0f; float z = 0.0f; float w = 0.0f;`
- **Constructors**: `Vector4()`, `Vector4(float x_, float y_, float z_, float w_)`, `explicit Vector4(const Vector3& v, float w_ = 0.0f)`
- **Constants**: `Zero()`, `One()`
- **Operators**: unary `-`, binary `+ - * /` (vector-vector & vector-scalar), `==`, free scalar-LHS `+ - * /`
- **Methods**: `SqrMagnitude()`, `Magnitude()`, `Normalized()`, `static Dot(a, b)`

---

### 4. `Sx::System::Quaternion` (16 bytes)

- **Fields**: `float x = 0.0f; float y = 0.0f; float z = 0.0f; float w = 1.0f;`
- **Constructors**: `Quaternion()`, `Quaternion(float x_, float y_, float z_, float w_)`
- **Constants**: `Identity()`
- **Operators**: unary `-`, `+`, `-`, scalar `* /` (div-by-zero → `Identity()`), `Quaternion * Quaternion` (Hamilton product), `Quaternion * Vector3` (rotates vector), `==`, free scalar-LHS `+ - * /`
- **Methods**: `SqrMagnitude()`, `Magnitude()`, `Normalized()`, `Conjugate()`, `Inverse()`, `ToEuler() -> Vector3` (degrees, Unity Y-X-Z order), `ToAngleAxis(float& outAngleDeg, Vector3& outAxis)`
- **Static Methods**: `Dot(a, b)`, `Angle(a, b)` (degrees), `FromEuler(xDeg, yDeg, zDeg)`, `FromEuler(const Vector3& eulerDeg)`, `AngleAxis(angleDeg, axis)`, `LookRotation(forward, upwards = Vector3::Up())`, `Slerp(a, b, t)` (shortest-path clamped), `Lerp(a, b, t)` (shortest-path normalized)

---

### 5. `Sx::System::Color` (16 bytes) & `Sx::System::Color32` (4 bytes)

| Type | Fields & Defaults | Constants / Methods |
|---|---|---|
| `Color` | `float r=0, g=0, b=0, a=1` | `Color(r, g, b, a = 1.0f)`, `White()`, `Black()`, `Red()`, `Green()`, `Blue()`, `Yellow()`, `Cyan()`, `Magenta()`, `Clear()`, `operator==`, `ToColor32()`, `static Lerp(a, b, t)` |
| `Color32` | `uint8_t r=0, g=0, b=0, a=255` | `Color32(r, g, b, a = 255)`, `operator==`, `ToColor()` |

---

### 6. `Sx::System::Rect` (16 bytes) & `Sx::System::Bounds` (24 bytes)

| Type | Fields | Constructors & Methods |
|---|---|---|
| `Rect` | `float x, y, width, height` | `Rect()`, `Rect(x, y, w, h)`, `XMin()`, `YMin()`, `XMax()`, `YMax()`, `Center() -> Vector2`, `Size() -> Vector2`, `Contains(const Vector2&)`, `operator==` |
| `Bounds` | `Vector3 center, extents` | `Bounds()`, `Bounds(const Vector3& center_, const Vector3& size_)` (stores `size_ * 0.5f` in `extents`), `Size() -> Vector3`, `Min()`, `Max()`, `Contains(const Vector3&)`, `operator==` |

---

### 7. `Sx::System::Matrix4x4` (64 bytes, Column-Major)

- **Fields** (column-major matching `UnityEngine.Matrix4x4`, initialized to identity):
  - Col 0: `m00 = 1, m10 = 0, m20 = 0, m30 = 0`
  - Col 1: `m01 = 0, m11 = 1, m21 = 0, m31 = 0`
  - Col 2: `m02 = 0, m12 = 0, m22 = 1, m32 = 0`
  - Col 3: `m03 = 0, m13 = 0, m23 = 0, m33 = 1`
- **Static Factories**: `Identity()`, `Zero()`
- **Operators**: `operator==`, `operator*(const Matrix4x4& rhs)`, `operator*(const Vector4& v)`
- **Methods**:
  - `MultiplyPoint(const Vector3&)` — full projective transform with perspective divide (`1/w`)
  - `MultiplyPoint3x4(const Vector3&)` — fast affine transform (translation + rotation + scale, skips `w`)
  - `MultiplyVector(const Vector3&)` — direction-only transform (skips translation)
  - `Transpose() -> Matrix4x4`
  - `static bool WorldToScreen(const Vector3& worldPos, const Matrix4x4& viewProjection, float screenWidth, float screenHeight, Vector3& outScreenPos) noexcept`:
    - Projects `worldPos` using `viewProjection = projectionMatrix * worldToCameraMatrix`.
    - Returns `false` if behind the camera (`clip.w <= 1e-6f`).
    - Outputs `outScreenPos.x`, `outScreenPos.y` in **top-left pixel coordinates** (`y = 0` at top of screen, `y = screenHeight` at bottom — ready for ImGui/Canvas/Metal/Vulkan overlays!) and `outScreenPos.z` as NDC depth.

---

## Real-World C++20 Game RE/Modding Examples

### Example 1: Zero-IL2CPP-Call ESP Projection & Smooth Aimbot Rotation on the Render Thread

```cpp
#include "./SxIL2CPP_v2/include.h"

using namespace Sx::System;

void RenderTargetOverlay(const Vector3& camPos,
                         const Quaternion& camRot,
                         const Matrix4x4& viewProj,
                         const Bounds& enemyBounds,
                         float screenW,
                         float screenH) {
    // 1. Project enemy head & feet using pure native Matrix4x4::WorldToScreen (0 IL2CPP calls!)
    Vector3 headWorld = enemyBounds.center + Vector3{ 0.0f, enemyBounds.extents.y, 0.0f };
    Vector3 headScreen{};
    if (!Matrix4x4::WorldToScreen(headWorld, viewProj, screenW, screenH, headScreen)) {
        return; // Behind camera
    }

    // 2. Smooth aimbot quaternion slerp toward target
    Vector3 toTarget = (headWorld - camPos).Normalized();
    Quaternion desiredRot = Quaternion::LookRotation(toTarget, Vector3::Up());
    Quaternion smoothed   = Quaternion::Slerp(camRot, desiredRot, 0.15f);
    Vector3 eulerAngles   = smoothed.ToEuler(); // Unity Y-X-Z Euler degrees

    // 3. Distance-based color lerp (red close -> green far)
    float dist = Vector3::Distance(camPos, enemyBounds.center);
    Color32 boxColor = Color::Lerp(Color::Red(), Color::Green(), dist / 100.0f).ToColor32();
    (void)eulerAngles; (void)boxColor;
}
```

### Example 2: Math Structs Inside Managed Collections, Boxing & `ManagedCallback`

```cpp
// Works seamlessly with Array, List, Dictionary boxing, and Action/UnityAction callbacks!
Sx::Array<Sx::System::Vector3> waypoints = {
    Sx::System::Vector3{ 0.0f, 1.0f, 0.0f },
    Sx::System::Vector3{ 10.0f, 1.0f, 25.0f },
};

Sx::Dictionary<Sx::String, Sx::Object> spawnCfg = {
    { "pos",   Sx::System::Vector3{ 12.0f, 2.0f, -4.0f } }, // Auto-boxed as UnityEngine.Vector3!
    { "rot",   Sx::System::Quaternion::FromEuler(0.0f, 90.0f, 0.0f) },
    { "tint",  Sx::System::Color::Cyan() },
};

auto onTeleport = Sx::ManagedCallback::CreateAction<Sx::System::Vector3, Sx::System::Quaternion>(
    [](Sx::System::Vector3 pos, Sx::System::Quaternion rot) {
        SX_LOG_INFO("TP", "Teleported to (%.1f, %.1f, %.1f)", pos.x, pos.y, pos.z);
    });
```

---

> [!WARNING]
> **Pitfalls & Gotchas**
> - **`WorldToScreen` coordinate origin**: `Matrix4x4::WorldToScreen` outputs **top-left origin** (`y = 0` at top), matching ImGui, DirectX, Metal, and Skia overlays. Unity's `Camera.WorldToScreenPoint` uses **bottom-left origin** (`y = 0` at bottom) — flip with `screenHeight - y` if comparing directly against Unity's managed method!
> - **Matrix multiplication order**: Unity's `Matrix4x4` is **column-major** (`viewProjection = projection * worldToCamera`, NOT `worldToCamera * projection`). Pair with [`Sx::Unity::CameraProjection`](../05%20-%20Unity%20Engine/Screen%20&%20CameraProjection.md) to snapshot the matrices on the main thread once per frame.
> - **`Bounds` constructor takes `size`, not `extents`**: `Bounds(center, size)` stores `size * 0.5f` in `extents`, matching Unity C# `new Bounds(center, size)`.

> [!TIP]
> **Performance Tip**
> Combine `Matrix4x4::WorldToScreen` with [TripleSnapshot & ObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md) and [Screen & CameraProjection](../05%20-%20Unity%20Engine/Screen%20&%20CameraProjection.md): capture `Camera`'s `projectionMatrix * worldToCameraMatrix` + entity `Vector3` positions once on the Unity main thread, then run all ESP box math and projections lock-free on the render thread with **zero IL2CPP calls**!

---

## Cross-References (XRefs)

- **System MOC**: [_System Types MOC](_System%20Types%20MOC.md)
- **Related System Types**: [TypeMap](TypeMap.md), [ManagedArg](ManagedArg.md), [Array & ByteArray](Array%20&%20ByteArray.md), [ModernTypes](ModernTypes.md), [Action Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md)
- **Unity Consumers**: [Screen & CameraProjection](../05%20-%20Unity%20Engine/Screen%20&%20CameraProjection.md), [Engine Facades](../05%20-%20Unity%20Engine/Engine%20Facades.md), [Physics](../05%20-%20Unity%20Engine/Physics.md), [Rendering & Shaders](../05%20-%20Unity%20Engine/Rendering%20&%20Shaders.md), [TripleSnapshot & ObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md)
- **Recipes**: [Recipe - ESP & Aimbot Snapshot Pipeline](../08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md)
