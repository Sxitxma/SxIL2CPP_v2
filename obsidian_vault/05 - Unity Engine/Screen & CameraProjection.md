---
title: "Screen & CameraProjection"
tags:
  - sxil2cpp
  - unity-engine
  - screen
  - projection
  - w2s
  - mobile
aliases:
  - Screen
  - CameraProjection
  - WorldToScreen
  - Screen.hpp
layer: "05 - Unity Engine"
header: "include/SxIL2CPP/Unity/Screen.hpp"
namespace: "Sx::Unity"
toggle: "Always On (SxIL2CPP_Core)"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# `Screen` & `CameraProjection`

> [!NOTE]
> **Plain-English Overview**
> `include/SxIL2CPP/Unity/Screen.hpp` combines two closely related rendering-geometry tools:
> 1. **`Sx::Unity::Screen`** — Mobile-accurate queries over `UnityEngine.Screen` (`Width`, `Height`, `Dpi`, platform-aware `ScaleFactor`, and notch/Dynamic Island `SafeArea`).
> 2. **`Sx::Unity::CameraProjection`** — A plain, trivially copyable snapshot of a Unity camera's view/projection matrices, `pixelRect`, screen dimensions, DPI scale, and coordinate origin (`originTopLeft`). Captured once per frame on the Unity main thread via `Camera::CaptureProjection()` and published inside [`TripleSnapshot<T>`](TripleSnapshot%20&%20ObjectCache.md), it lets your DX11/DX12/Vulkan/GLES/Metal ImGui render thread project thousands of 3D world points and 3D `Bounds` AABBs to 2D screen rectangles at 1000+ FPS with **zero IL2CPP calls** and **near-plane clipping accuracy**.

> [!NOTE]
> **4-Platform & Unity 2018–6000+ Compatibility**
> - **Retina & High-DPI Mobile Accuracy (`Screen::ScaleFactor()`):**
>   - **iOS (`SX_PLATFORM_IOS`):** Maps Apple DPI buckets accurately to logical Retina scales: `>= 380 DPI` → `3.0f` (`@3x` Pro/Plus/Dynamic Island iPhones), `>= 210 DPI` → `2.0f` (`@2x` standard iPhones/iPads), else `1.0f`. Dividing physical pixels by `dpiScale` aligns ESP boxes cleanly with UIKit/Metal logical points.
>   - **Android (`SX_PLATFORM_ANDROID`):** Computes `dpi / 160.0f` (matching Android `DisplayMetrics.density`). Works identically on non-root phones and BlueStacks high-DPI windows.
>   - **Windows & Linux:** Computes `dpi / 96.0f` (standard desktop baseline).
> - **Unity 2018 – Unity 6 (6000+):** `Screen::SafeArea()` probes `Screen.get_safeArea` (added in Unity 2017.2/2018) and gracefully falls back to `Rect{0, 0, Width(), Height()}` if stripped or returning empty dimensions.
> - **Coordinate Origins Across Graphics APIs:** Set `originTopLeft = true` for DX11 / DX12 / Metal / ImGui (`y = 0` at top), or `originTopLeft = false` for OpenGL / Unity bottom-left screen space (`y = 0` at bottom). Honors non-fullscreen `pixelRect` (split-screen, letterbox, pillarbox, mobile notch cutouts).
> - **Non-JB iOS (Titanox 6-Hook Budget):** Consumes **0 hardware breakpoint slots**.

---

## Complete API Reference

### `Sx::Unity::Screen` Namespace

| Signature | Description |
| --- | --- |
| `int32_t Width() noexcept` | Physical screen width in pixels (`UnityEngine.Screen.width`). |
| `int32_t Height() noexcept` | Physical screen height in pixels (`UnityEngine.Screen.height`). |
| `float Dpi() noexcept` | Reported screen DPI (`UnityEngine.Screen.dpi`; may be `0.0f` if unknown on desktop/emulators). |
| `float ScaleFactor() noexcept` | Platform-normalized logical scale factor (`1.0f` if `Dpi() <= 0.0f`; iOS 1x/2x/3x Retina buckets, Android `dpi/160.0f`, Desktop `dpi/96.0f`). |
| `System::Rect SafeArea() noexcept` | Usable screen rectangle avoiding iOS notch / Dynamic Island / Android display cutouts (bottom-left physical pixels; falls back to full screen rect if unavailable). |

---

### `Sx::Unity::CameraProjection`

Guaranteed `static_assert(std::is_trivially_copyable_v<CameraProjection>)` for lock-free transport in `TripleSnapshot<T>`.

#### Data Fields

| Field | Type | Default | Description |
| --- | --- | --- | --- |
| `viewMatrix` | `System::Matrix4x4` | `{}` | Camera `worldToCameraMatrix`. |
| `projMatrix` | `System::Matrix4x4` | `{}` | Camera `projectionMatrix`. |
| `viewProj` | `System::Matrix4x4` | `{}` | Pre-multiplied `projMatrix * viewMatrix`. |
| `pixelRect` | `System::Rect` | `{}` | Camera viewport in Unity bottom-left physical pixels (`x`, `y`, `width`, `height`). |
| `screenWidth` | `float` | `0.0f` | Full screen physical width. |
| `screenHeight` | `float` | `0.0f` | Full screen physical height (used for top-left Y-flip). |
| `dpiScale` | `float` | `1.0f` | Logical coordinate divisor (set to `1.0f` for physical pixels, or `Screen::ScaleFactor()` for iOS Retina logical points). |
| `originTopLeft` | `bool` | `true` | `true` = D3D/Metal/ImGui top-left (`y=0` top); `false` = OpenGL/Unity bottom-left (`y=0` bottom). |
| `valid` | `bool` | `false` | `true` iff dimensions are positive and `viewProj` is non-zero. |

#### Methods

| Signature | Description |
| --- | --- |
| `static CameraProjection FromMatrices(const Matrix4x4& view, const Matrix4x4& proj, const Rect& pixelRect, float screenW, float screenH, float dpiScale = 1.0f, bool originTopLeft = true) noexcept` | Builds a `CameraProjection`, computes `viewProj = proj * view`, normalizes `dpiScale`, and validates dimensions/matrix. |
| `bool WorldToViewport(const Vector3& worldPos, Vector3& outViewport) const noexcept` | Projects `worldPos` into Unity viewport space: `x, y` in `[0, 1]` (bottom-left origin), `z = NDC depth`. Returns `false` if `!valid` or behind camera (`clip.w <= 1e-6f`). |
| `bool WorldToScreen(const Vector3& worldPos, Vector3& outScreen) const noexcept` | Projects `worldPos` into screen coordinates honoring `pixelRect`, `originTopLeft`, and `dpiScale` (`outScreen.z = NDC depth`). Returns `false` if behind camera. |
| `bool WorldBoundsToScreenRect(const Bounds& bounds, Rect& outRect) const noexcept` | Projects all 8 corners of a 3D world-space AABB into a tight 2D screen `Rect` (`x`, `y`, `width`, `height`). **Near-plane edge clipping:** when an AABB straddles the camera plane (`0 < visibleCount < 8`), all 12 AABB edges crossing `w = 1e-3f` are clipped in clip space so close-up ESP boxes never explode or invert! Returns `false` only if all 8 corners are behind the camera. |

---

## Real-World C++20 Examples

### 1. Cross-Platform ImGui World-to-Screen & Straddling-Safe 2D Box ESP

```cpp
#include "./SxIL2CPP_v2/unity.h"

// Main thread: capture once per frame
Sx::Unity::CameraProjection CaptureForOverlay() {
    auto cam = Sx::Unity::Camera::Main();
    if (!cam) return {};

    // On iOS Metal/UIKit overlays rendered in logical points, pass Screen::ScaleFactor().
    // On Windows DX11/DX12 & Android GLES/Vulkan rendered in physical pixels, pass 1.0f.
#if SX_PLATFORM_IOS
    const float scale = Sx::Unity::Screen::ScaleFactor();
#else
    const float scale = 1.0f;
#endif
    return cam.CaptureProjection(/*originTopLeft=*/true, scale);
}

// Render thread: project arbitrary 3D points and Renderer/Collider AABBs
void DrawEnemyEsp(const Sx::Unity::CameraProjection& proj,
                  const Sx::Unity::Vector3& headWorld,
                  const Sx::Unity::Bounds& colliderBounds) {
    if (!proj.valid) return;

    Sx::Unity::Rect box{};
    if (proj.WorldBoundsToScreenRect(colliderBounds, box)) {
        // Guaranteed stable even when enemy walks right next to/past the camera plane!
        // DrawRect(box.x, box.y, box.x + box.width, box.y + box.height);
    }

    Sx::Unity::Vector3 headScreen{};
    if (proj.WorldToScreen(headWorld, headScreen)) {
        // DrawCircle(headScreen.x, headScreen.y, 4.0f);
    }
}
```

### 2. Positioning a Mobile Mod Menu Button Inside `Screen::SafeArea()`

```cpp
void LayoutMobileMenuButton(float& outBtnX, float& outBtnY) {
    const auto safe  = Sx::Unity::Screen::SafeArea();
    const float h    = static_cast<float>(Sx::Unity::Screen::Height());
    const float scale = Sx::Unity::Screen::ScaleFactor();

    // SafeArea uses Unity's bottom-left physical coordinates; convert to top-left logical points
    const float safeTopPhys = h - (safe.y + safe.height);
    outBtnX = (safe.x + 16.0f) / scale;
    outBtnY = (safeTopPhys + 16.0f) / scale;
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Match `dpiScale` to Your Overlay's Coordinate Space!**
> - If your ImGui viewport uses **physical framebuffer pixels** (standard DX11/DX12, Android `ANativeWindow` / GLES / Vulkan, or iOS Metal with `DisplayFramebufferScale = 1`), pass `dpiScale = 1.0f`.
> - If your overlay renders in **logical UIKit points** (common on iOS `UIView` / `MTKView` overlays where `ImGui::GetIO().DisplaySize` is in points and `DisplayFramebufferScale` is `2.0` or `3.0`), pass `dpiScale = Screen::ScaleFactor()`.
> Mismatching `dpiScale` shifts ESP boxes to 1/2 or 1/3 of the screen!

> [!TIP]
> **Off-Screen Bounds Check After `WorldToScreen()`**
> `WorldToScreen()` returns `true` for any point in front of the camera (`clip.w > 1e-6f`), including points off the left/right/top/bottom edges of the viewport. Check `outScreen.x >= 0 && outScreen.x <= maxX && outScreen.y >= 0 && outScreen.y <= maxY` if you want to cull off-screen markers.

---

## Cross-References (XRefs)

- **Layer MOC:** [_Unity Engine MOC](_Unity%20Engine%20MOC.md)
- **Capture Producer:** [Engine Facades](Engine%20Facades.md) (`Camera::CaptureProjection`)
- **Transport:** [TripleSnapshot & ObjectCache](TripleSnapshot%20&%20ObjectCache.md)
- **Math Primitives:** [Math Suite](../04%20-%20System%20Types/Math%20Suite.md) (`Matrix4x4`, `Vector3`, `Vector4`, `Rect`, `Bounds`)
- **3D Bounds Sources:** [Physics](Physics.md) (`Collider::Bounds`) · [Rendering & Shaders](Rendering%20&%20Shaders.md) (`Renderer::Bounds`, `Animator::GetBoneTransform`)
- **Recipe:** [Recipe - ESP & Aimbot Snapshot Pipeline](../08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md)
