# Screen & CameraProjection

`Screen.hpp` provides `Sx::Unity::Screen` for screen size, DPI, Retina scale, and mobile notch safe areas, along with `CameraProjection` for fast, off-thread 3D-to-2D projection. Use it to draw accurate overlays across desktop, split-screen, and high-DPI mobile screens without calling IL2CPP on your render thread.

```cpp
#include <SxIL2CPP/Unity/Screen.hpp> // or #include "unity.h"
```

Header: `include/SxIL2CPP/Unity/Screen.hpp`

## Quick Examples

### 1. Capture a camera on the main thread and project on the render thread

```cpp
#include <SxIL2CPP/Unity/Engine.hpp>
#include <SxIL2CPP/Unity/Screen.hpp>

// Unity main thread:
Sx::Unity::CameraProjection proj{};
if (auto cam = Sx::Unity::Camera::Main()) {
    float scale = Sx::Unity::Screen::ScaleFactor();
    proj = cam.CaptureProjection(/*originTopLeft=*/true, scale);
}

// Render thread (zero IL2CPP calls):
Sx::System::Vector3 screenPos{};
if (proj.WorldToScreen({10.0f, 1.5f, 25.0f}, screenPos)) {
    // Draw at (screenPos.x, screenPos.y); screenPos.z is depth
}
```

### 2. Project a 3D bounding box into a 2D screen rectangle

```cpp
Sx::System::Bounds worldBox({10.0f, 1.0f, 25.0f}, {1.0f, 2.0f, 1.0f});
Sx::System::Rect box2D{};
if (proj.WorldBoundsToScreenRect(worldBox, box2D)) {
    // box2D.x, box2D.y, box2D.width, box2D.height ready for 2D box drawing
}
```

### 3. Query display dimensions, Retina scale, and safe area

```cpp
using namespace Sx::Unity;

int32_t w = Screen::Width();
int32_t h = Screen::Height();
float dpi = Screen::Dpi();
float scale = Screen::ScaleFactor();
Sx::System::Rect safe = Screen::SafeArea();
```

## Key APIs

| API | What it does |
| --- | --- |
| `Screen::Width()` / `Height()` | Returns physical screen width and height in pixels. |
| `Screen::Dpi()` | Returns the display's dots-per-inch (`Screen.dpi`). |
| `Screen::ScaleFactor()` | Returns logical-to-physical scale (e.g., `2.0f` or `3.0f` on Retina devices). |
| `Screen::SafeArea()` | Returns the usable screen rectangle avoiding mobile notches and home bars. |
| `CameraProjection::FromMatrices(...)` | Builds a `CameraProjection` manually from view/projection matrices and viewport rect. |
| `CameraProjection::WorldToViewport(worldPos, outViewport)` | Projects a 3D world point to `[0, 1]` Unity viewport space (`false` if behind camera). |
| `CameraProjection::WorldToScreen(worldPos, outScreen)` | Projects a 3D world point to screen pixels honoring `pixelRect`, `originTopLeft`, and `dpiScale`. |
| `CameraProjection::WorldBoundsToScreenRect(bounds, outRect)` | Projects all 8 corners of a 3D `Bounds` into a tight 2D screen `Rect`. |

## Good to Know

- `CameraProjection` is a plain copyable struct (`valid`, matrices, viewport) with zero IL2CPP calls inside `WorldToScreen()`, making it safe on DX11, DX12, Vulkan, GLES, and Metal render threads.
- Set `originTopLeft = true` for Direct3D, Metal, and ImGui (`y = 0` at top), or `false` for OpenGL and Unity UI (`y = 0` at bottom).
- Call `Screen::Width()`, `Screen::SafeArea()`, and `Camera::CaptureProjection()` on the Unity main thread.

## See Also

- [Engine](Engine.md) — `Camera::Main()` and `Camera::CaptureProjection()`
- [Snapshot](Snapshot.md) — Passing `CameraProjection` safely via `TripleSnapshot<T>`
- [Math](../system/Math.md) — `Vector3`, `Rect`, `Bounds`, and `Matrix4x4`
- [Back to All Features](../../APIReference.md)
