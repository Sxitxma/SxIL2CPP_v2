#include "../../include/SxIL2CPP/Unity/Screen.hpp"
#include "../../include/SxIL2CPP/Core/Bindings.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Platform/Platform.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>

namespace Sx::Unity {

namespace {

constexpr float kClipEpsilon = 1e-6f;
constexpr float kNearClipW   = 1e-3f;

struct ScreenBindings {
    ScreenBindings() = default;
    ScreenBindings(const ScreenBindings&) = delete;
    ScreenBindings& operator=(const ScreenBindings&) = delete;

    BoundClass screenClass{"UnityEngine", "Screen"};
    BoundMethod<int32_t()>      getWidth{screenClass, "get_width", 0};
    BoundMethod<int32_t()>      getHeight{screenClass, "get_height", 0};
    BoundMethod<float()>        getDpi{screenClass, "get_dpi", 0};
    BoundMethod<System::Rect()> getSafeArea{screenClass, "get_safeArea", 0};

    void Reset() noexcept {
        screenClass.Reset();
        getWidth.Reset();
        getHeight.Reset();
        getDpi.Reset();
        getSafeArea.Reset();
    }
};

ScreenBindings& GetScreenBindings() {
    static ScreenBindings bindings;
    static std::once_flag once;
    std::call_once(once, []() {
        RegisterShutdownHook(+[]() { GetScreenBindings().Reset(); });
    });
    return bindings;
}

template <typename Ret, typename... Args, typename... CallArgs>
[[nodiscard]] Ret CallFastStatic(const BoundMethod<Ret(Args...)>& bm, CallArgs&&... args) noexcept {
    if (!Sx::IsInitialized()) {
        if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
    }
    const MethodInfo* m = bm.Raw();
    if (!m) {
        if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
    }
    const Il2CppMethodPointer ptr = *reinterpret_cast<const Il2CppMethodPointer*>(m);
    if (ptr) {
        return bm.CallDirectStatic(std::forward<CallArgs>(args)...);
    }
    return bm.InvokeStatic(std::forward<CallArgs>(args)...);
}

[[nodiscard]] bool ProjectClipToScreen(const CameraProjection& cam,
                                       const System::Vector4& clip,
                                       System::Vector3& outScreen) noexcept {
    if (clip.w <= kClipEpsilon) {
        return false;
    }

    const float invW = 1.0f / clip.w;
    const float ndcX = clip.x * invW;
    const float ndcY = clip.y * invW;
    const float ndcZ = clip.z * invW;

    const float vpX = ndcX * 0.5f + 0.5f;
    const float vpY = ndcY * 0.5f + 0.5f;

    const float physX = cam.pixelRect.x + vpX * cam.pixelRect.width;
    const float physYBottomLeft = cam.pixelRect.y + vpY * cam.pixelRect.height;
    const float physY = cam.originTopLeft
        ? (cam.screenHeight - physYBottomLeft)
        : physYBottomLeft;

    const float invScale = (cam.dpiScale > 0.0f) ? (1.0f / cam.dpiScale) : 1.0f;
    outScreen.x = physX * invScale;
    outScreen.y = physY * invScale;
    outScreen.z = ndcZ;
    return true;
}

} // namespace

// -----------------------------------------------------------------------------
// Screen
// -----------------------------------------------------------------------------
namespace Screen {

int32_t Width() noexcept {
    return CallFastStatic(GetScreenBindings().getWidth);
}

int32_t Height() noexcept {
    return CallFastStatic(GetScreenBindings().getHeight);
}

float Dpi() noexcept {
    return CallFastStatic(GetScreenBindings().getDpi);
}

float ScaleFactor() noexcept {
    const float dpi = Dpi();
    if (dpi <= 0.0f) {
        return 1.0f;
    }
#if SX_PLATFORM_IOS
    // Apple Retina scale buckets: 1x (~132/163 DPI), 2x (~264/326 DPI), 3x (~401/458-476 DPI).
    if (dpi >= 380.0f) return 3.0f;
    if (dpi >= 210.0f) return 2.0f;
    return 1.0f;
#elif SX_PLATFORM_ANDROID
    // Android DisplayMetrics.density = densityDpi / 160.0f.
    return dpi / 160.0f;
#else
    // Desktop (Windows/Linux) baseline DPI = 96.0f.
    return dpi / 96.0f;
#endif
}

System::Rect SafeArea() noexcept {
    if (!Sx::IsInitialized()) {
        return System::Rect{};
    }
    auto& b = GetScreenBindings();
    if (b.getSafeArea.Valid()) {
        const System::Rect r = CallFastStatic(b.getSafeArea);
        if (r.width > 0.0f && r.height > 0.0f) {
            return r;
        }
    }
    const int32_t w = Width();
    const int32_t h = Height();
    if (w > 0 && h > 0) {
        return System::Rect{0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h)};
    }
    return System::Rect{};
}

} // namespace Screen

// -----------------------------------------------------------------------------
// CameraProjection
// -----------------------------------------------------------------------------
CameraProjection CameraProjection::FromMatrices(const System::Matrix4x4& view,
                                                const System::Matrix4x4& proj,
                                                const System::Rect& pixelRect,
                                                float screenW,
                                                float screenH,
                                                float dpiScale,
                                                bool originTopLeft) noexcept {
    CameraProjection out{};
    out.viewMatrix    = view;
    out.projMatrix    = proj;
    out.viewProj      = proj * view;
    out.pixelRect     = pixelRect;
    out.screenWidth   = screenW;
    out.screenHeight  = screenH;
    out.dpiScale      = (dpiScale > 0.0f) ? dpiScale : 1.0f;
    out.originTopLeft = originTopLeft;
    out.valid = (pixelRect.width > 0.0f &&
                 pixelRect.height > 0.0f &&
                 screenW > 0.0f &&
                 screenH > 0.0f &&
                 !(out.viewProj == System::Matrix4x4::Zero()));
    return out;
}

bool CameraProjection::WorldToViewport(const System::Vector3& worldPos,
                                       System::Vector3& outViewport) const noexcept {
    if (!valid) {
        return false;
    }

    const System::Vector4 clip = viewProj * System::Vector4{worldPos.x, worldPos.y, worldPos.z, 1.0f};
    if (clip.w <= kClipEpsilon) {
        return false;
    }

    const float invW = 1.0f / clip.w;
    outViewport.x = (clip.x * invW) * 0.5f + 0.5f;
    outViewport.y = (clip.y * invW) * 0.5f + 0.5f;
    outViewport.z = clip.z * invW;
    return true;
}

bool CameraProjection::WorldToScreen(const System::Vector3& worldPos,
                                     System::Vector3& outScreen) const noexcept {
    if (!valid) {
        return false;
    }

    const System::Vector4 clip = viewProj * System::Vector4{worldPos.x, worldPos.y, worldPos.z, 1.0f};
    return ProjectClipToScreen(*this, clip, outScreen);
}

bool CameraProjection::WorldBoundsToScreenRect(const System::Bounds& bounds,
                                               System::Rect& outRect) const noexcept {
    if (!valid) {
        return false;
    }

    const System::Vector3 mn = bounds.Min();
    const System::Vector3 mx = bounds.Max();

    const System::Vector3 corners[8] = {
        {mn.x, mn.y, mn.z},
        {mx.x, mn.y, mn.z},
        {mn.x, mx.y, mn.z},
        {mx.x, mx.y, mn.z},
        {mn.x, mn.y, mx.z},
        {mx.x, mn.y, mx.z},
        {mn.x, mx.y, mx.z},
        {mx.x, mx.y, mx.z},
    };

    System::Vector4 clips[8]{};
    int visibleCount = 0;

    float minX = (std::numeric_limits<float>::max)();
    float minY = (std::numeric_limits<float>::max)();
    float maxX = -(std::numeric_limits<float>::max)();
    float maxY = -(std::numeric_limits<float>::max)();

    for (int i = 0; i < 8; ++i) {
        clips[i] = viewProj * System::Vector4{corners[i].x, corners[i].y, corners[i].z, 1.0f};
        System::Vector3 sp{};
        if (ProjectClipToScreen(*this, clips[i], sp)) {
            ++visibleCount;
            minX = (std::min)(minX, sp.x);
            minY = (std::min)(minY, sp.y);
            maxX = (std::max)(maxX, sp.x);
            maxY = (std::max)(maxY, sp.y);
        }
    }

    if (visibleCount == 0) {
        return false;
    }

    // If the AABB straddles the camera plane (some corners behind, some in front),
    // clip crossing AABB edges against w = kNearClipW so the 2D box stays accurate.
    if (visibleCount < 8) {
        static constexpr uint8_t kEdges[12][2] = {
            {0, 1}, {2, 3}, {4, 5}, {6, 7}, // X edges
            {0, 2}, {1, 3}, {4, 6}, {5, 7}, // Y edges
            {0, 4}, {1, 5}, {2, 6}, {3, 7}, // Z edges
        };
        for (const auto& edge : kEdges) {
            const System::Vector4& a = clips[edge[0]];
            const System::Vector4& b = clips[edge[1]];
            const bool aIn = (a.w > kClipEpsilon);
            const bool bIn = (b.w > kClipEpsilon);
            if (aIn == bIn) {
                continue;
            }
            const float denom = a.w - b.w;
            if (std::fabs(denom) <= kClipEpsilon) {
                continue;
            }
            const float t = (a.w - kNearClipW) / denom;
            if (t <= 0.0f || t >= 1.0f) {
                continue;
            }
            const System::Vector4 clipped{
                a.x + (b.x - a.x) * t,
                a.y + (b.y - a.y) * t,
                a.z + (b.z - a.z) * t,
                kNearClipW
            };
            System::Vector3 sp{};
            if (ProjectClipToScreen(*this, clipped, sp)) {
                minX = (std::min)(minX, sp.x);
                minY = (std::min)(minY, sp.y);
                maxX = (std::max)(maxX, sp.x);
                maxY = (std::max)(maxY, sp.y);
            }
        }
    }

    outRect.x      = minX;
    outRect.y      = minY;
    outRect.width  = maxX - minX;
    outRect.height = maxY - minY;
    return true;
}

} // namespace Sx::Unity
