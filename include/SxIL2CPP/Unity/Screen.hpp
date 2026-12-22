#pragma once

#include "../System/Math.hpp"

#include <cstdint>
#include <type_traits>

namespace Sx::Unity {

// -----------------------------------------------------------------------------
// Screen: Mobile-accurate UnityEngine.Screen queries (DPI, Retina scale, SafeArea)
// -----------------------------------------------------------------------------
namespace Screen {

[[nodiscard]] int32_t      Width() noexcept;
[[nodiscard]] int32_t      Height() noexcept;
[[nodiscard]] float        Dpi() noexcept;
[[nodiscard]] float        ScaleFactor() noexcept;
[[nodiscard]] System::Rect SafeArea() noexcept;

} // namespace Screen

// -----------------------------------------------------------------------------
// CameraProjection: Plain trivially-copyable snapshot of a Unity Camera's
// projection state. Safe to publish inside TripleSnapshot<T> and read on any
// DX11/DX12/Vulkan/GLES/Metal render thread at 1000+ FPS with ZERO IL2CPP calls.
//
// Coordinate conventions:
//   - pixelRect uses Unity's native bottom-left physical pixel coordinates
//     (x = left edge, y = bottom edge, width/height = viewport dimensions).
//   - WorldToViewport() returns Unity viewport coordinates: x in [0, 1] left-to-right,
//     y in [0, 1] bottom-to-top, z = NDC depth.
//   - WorldToScreen() maps into screen coordinates honoring:
//       * pixelRect offset & size (split-screen, letterbox, pillarbox, mobile notch)
//       * originTopLeft == true  -> D3D / Metal / ImGui top-left origin (y=0 at top)
//       * originTopLeft == false -> OpenGL / Unity bottom-left origin (y=0 at bottom)
//       * dpiScale (> 0)         -> divides physical pixels by dpiScale for Retina
//                                   logical point coordinate spaces (e.g. 2x / 3x).
// -----------------------------------------------------------------------------
struct CameraProjection {
    System::Matrix4x4 viewMatrix{};
    System::Matrix4x4 projMatrix{};
    System::Matrix4x4 viewProj{};
    System::Rect      pixelRect{};
    float             screenWidth   = 0.0f;
    float             screenHeight  = 0.0f;
    float             dpiScale      = 1.0f;
    bool              originTopLeft = true;
    bool              valid         = false;

    [[nodiscard]] static CameraProjection FromMatrices(
        const System::Matrix4x4& view,
        const System::Matrix4x4& proj,
        const System::Rect& pixelRect,
        float screenW,
        float screenH,
        float dpiScale = 1.0f,
        bool originTopLeft = true) noexcept;

    [[nodiscard]] bool WorldToViewport(const System::Vector3& worldPos,
                                       System::Vector3& outViewport) const noexcept;

    [[nodiscard]] bool WorldToScreen(const System::Vector3& worldPos,
                                     System::Vector3& outScreen) const noexcept;

    [[nodiscard]] bool WorldBoundsToScreenRect(const System::Bounds& bounds,
                                               System::Rect& outRect) const noexcept;
};

static_assert(std::is_trivially_copyable_v<CameraProjection>,
              "CameraProjection must be trivially copyable for TripleSnapshot");

} // namespace Sx::Unity
