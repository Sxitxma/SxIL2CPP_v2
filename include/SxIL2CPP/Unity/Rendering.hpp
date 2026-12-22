#pragma once

#include "Engine.hpp"
#include "UnityObject.hpp"
#include "../System/Array.hpp"
#include "../System/Math.hpp"
#include "../Core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>

namespace Sx::Unity {

// -----------------------------------------------------------------------------
// HumanBodyBones: Exact UnityEngine.HumanBodyBones indices (Unity 2018-6000+)
// -----------------------------------------------------------------------------
enum class HumanBodyBones : int32_t {
    Hips          = 0,
    LeftUpperLeg  = 1,
    RightUpperLeg = 2,
    LeftLowerLeg  = 3,
    RightLowerLeg = 4,
    LeftFoot      = 5,
    RightFoot     = 6,
    Spine         = 7,
    Chest         = 8,
    Neck          = 9,
    Head          = 10,
    LeftShoulder  = 11,
    RightShoulder = 12,
    LeftUpperArm  = 13,
    RightUpperArm = 14,
    LeftLowerArm  = 15,
    RightLowerArm = 16,
    LeftHand      = 17,
    RightHand     = 18,
    LeftToes      = 19,
    RightToes     = 20,
    LeftEye       = 21,
    RightEye      = 22,
    Jaw           = 23,
    UpperChest    = 54,
    LastBone      = 55,
};

// -----------------------------------------------------------------------------
// Shader: Lightweight facade over UnityEngine.Shader
// -----------------------------------------------------------------------------
class Shader : public Sx::ManagedHandleTag {
public:
    constexpr Shader() noexcept = default;
    constexpr Shader(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit Shader(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit Shader(Sx::Object obj) noexcept : raw_(obj.Raw()) {}
    constexpr explicit Shader(UnityObject obj) noexcept : raw_(obj.Raw()) {}

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] bool IsAlive() const noexcept { return UnityObject(raw_).IsAlive(); }
    [[nodiscard]] explicit operator bool() const noexcept { return IsAlive(); }
    [[nodiscard]] constexpr bool operator==(const Shader& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object  AsObject() const noexcept { return Sx::Object(raw_); }
    [[nodiscard]] UnityObject AsUnityObject() const noexcept { return UnityObject(raw_); }
    [[nodiscard]] std::string Name() const { return AsUnityObject().Name(); }

    [[nodiscard]] static Shader Find(std::string_view name) noexcept;

private:
    Il2CppObject* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// Material: Lightweight facade over UnityEngine.Material (URP/HDRP + Built-in)
// -----------------------------------------------------------------------------
class Material : public Sx::ManagedHandleTag {
public:
    constexpr Material() noexcept = default;
    constexpr Material(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit Material(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit Material(Sx::Object obj) noexcept : raw_(obj.Raw()) {}
    constexpr explicit Material(UnityObject obj) noexcept : raw_(obj.Raw()) {}

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] bool IsAlive() const noexcept { return UnityObject(raw_).IsAlive(); }
    [[nodiscard]] explicit operator bool() const noexcept { return IsAlive(); }
    [[nodiscard]] constexpr bool operator==(const Material& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object  AsObject() const noexcept { return Sx::Object(raw_); }
    [[nodiscard]] UnityObject AsUnityObject() const noexcept { return UnityObject(raw_); }
    [[nodiscard]] std::string Name() const { return AsUnityObject().Name(); }

    [[nodiscard]] Shader GetShader() const noexcept;
    void                 SetShader(Shader shader) const noexcept;

    void                 SetColor(std::string_view propName, const Color& color) const noexcept;
    void                 SetColor(int32_t propId, const Color& color) const noexcept;
    // Sets BOTH URP/HDRP "_BaseColor" and Built-in "_Color" shader properties.
    void                 SetColorAny(const Color& color) const noexcept;

    [[nodiscard]] Color  GetColor(std::string_view propName) const noexcept;
    [[nodiscard]] Color  GetColor(int32_t propId) const noexcept;

    void                 SetFloat(std::string_view propName, float value) const noexcept;
    void                 SetFloat(int32_t propId, float value) const noexcept;
    [[nodiscard]] float  GetFloat(std::string_view propName) const noexcept;

    void                 SetInt(std::string_view propName, int32_t value) const noexcept;
    void                 SetInt(int32_t propId, int32_t value) const noexcept;
    [[nodiscard]] int32_t GetInt(std::string_view propName) const noexcept;

    [[nodiscard]] bool   HasProperty(std::string_view propName) const noexcept;

private:
    Il2CppObject* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// Renderer: Lightweight facade over UnityEngine.Renderer (inherits Component)
// -----------------------------------------------------------------------------
class Renderer : public Component {
public:
    constexpr Renderer() noexcept = default;
    constexpr Renderer(std::nullptr_t) noexcept : Component(nullptr) {}
    constexpr explicit Renderer(Il2CppObject* raw) noexcept : Component(raw) {}
    constexpr explicit Renderer(Sx::Object obj) noexcept : Component(obj.Raw()) {}
    constexpr explicit Renderer(UnityObject obj) noexcept : Component(obj.Raw()) {}
    constexpr explicit Renderer(Component comp) noexcept : Component(comp.Raw()) {}

    [[nodiscard]] constexpr bool operator==(const Renderer& other) const noexcept { return raw_ == other.raw_; }
    [[nodiscard]] Component AsComponent() const noexcept { return Component(raw_); }

    [[nodiscard]] bool                Enabled() const noexcept;
    void                              SetEnabled(bool enabled) const noexcept;
    [[nodiscard]] System::Bounds      Bounds() const noexcept;
    [[nodiscard]] Sx::Unity::Material SharedMaterial() const noexcept;
    [[nodiscard]] Sx::Unity::Material Material() const noexcept;
    void                              SetMaterial(Sx::Unity::Material mat) const noexcept;
    void                              SetSharedMaterial(Sx::Unity::Material mat) const noexcept;
    [[nodiscard]] bool                IsVisible() const noexcept;
};

// -----------------------------------------------------------------------------
// SkinnedMeshRenderer: Lightweight facade over UnityEngine.SkinnedMeshRenderer
// -----------------------------------------------------------------------------
class SkinnedMeshRenderer : public Renderer {
public:
    constexpr SkinnedMeshRenderer() noexcept = default;
    constexpr SkinnedMeshRenderer(std::nullptr_t) noexcept : Renderer(nullptr) {}
    constexpr explicit SkinnedMeshRenderer(Il2CppObject* raw) noexcept : Renderer(raw) {}
    constexpr explicit SkinnedMeshRenderer(Sx::Object obj) noexcept : Renderer(obj.Raw()) {}
    constexpr explicit SkinnedMeshRenderer(UnityObject obj) noexcept : Renderer(obj.Raw()) {}
    constexpr explicit SkinnedMeshRenderer(Component comp) noexcept : Renderer(comp.Raw()) {}
    constexpr explicit SkinnedMeshRenderer(Renderer rend) noexcept : Renderer(rend.Raw()) {}

    [[nodiscard]] constexpr bool operator==(const SkinnedMeshRenderer& other) const noexcept { return raw_ == other.raw_; }
    [[nodiscard]] Renderer AsRenderer() const noexcept { return Renderer(raw_); }

    [[nodiscard]] System::Array<Transform> Bones() const noexcept;
    [[nodiscard]] Transform                RootBone() const noexcept;
};

// -----------------------------------------------------------------------------
// Animator: Lightweight facade over UnityEngine.Animator (inherits Behaviour)
// -----------------------------------------------------------------------------
class Animator : public Behaviour {
public:
    constexpr Animator() noexcept = default;
    constexpr Animator(std::nullptr_t) noexcept : Behaviour(nullptr) {}
    constexpr explicit Animator(Il2CppObject* raw) noexcept : Behaviour(raw) {}
    constexpr explicit Animator(Sx::Object obj) noexcept : Behaviour(obj.Raw()) {}
    constexpr explicit Animator(UnityObject obj) noexcept : Behaviour(obj.Raw()) {}
    constexpr explicit Animator(Component comp) noexcept : Behaviour(comp.Raw()) {}
    constexpr explicit Animator(Behaviour beh) noexcept : Behaviour(beh.Raw()) {}

    [[nodiscard]] constexpr bool operator==(const Animator& other) const noexcept { return raw_ == other.raw_; }
    [[nodiscard]] Behaviour AsBehaviour() const noexcept { return Behaviour(raw_); }

    [[nodiscard]] Transform GetBoneTransform(int32_t humanBodyBone) const noexcept;
    [[nodiscard]] Transform GetBoneTransform(HumanBodyBones bone) const noexcept {
        return GetBoneTransform(static_cast<int32_t>(bone));
    }
    [[nodiscard]] bool      IsHuman() const noexcept;
};

// -----------------------------------------------------------------------------
// Texture2D: Lightweight facade over UnityEngine.Texture2D
// -----------------------------------------------------------------------------
class Texture2D : public Sx::ManagedHandleTag {
public:
    constexpr Texture2D() noexcept = default;
    constexpr Texture2D(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit Texture2D(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit Texture2D(Sx::Object obj) noexcept : raw_(obj.Raw()) {}
    constexpr explicit Texture2D(UnityObject obj) noexcept : raw_(obj.Raw()) {}

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] bool IsAlive() const noexcept { return UnityObject(raw_).IsAlive(); }
    [[nodiscard]] explicit operator bool() const noexcept { return IsAlive(); }
    [[nodiscard]] constexpr bool operator==(const Texture2D& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object  AsObject() const noexcept { return Sx::Object(raw_); }
    [[nodiscard]] UnityObject AsUnityObject() const noexcept { return UnityObject(raw_); }
    [[nodiscard]] std::string Name() const { return AsUnityObject().Name(); }

    [[nodiscard]] int32_t           Width() const noexcept;
    [[nodiscard]] int32_t           Height() const noexcept;
    [[nodiscard]] bool              IsReadable() const noexcept;
    [[nodiscard]] System::ByteArray EncodeToPNG() const noexcept;
    // GPU-safe readback via RenderTexture.GetTemporary + Graphics.Blit + ReadPixels
    // (works even on non-readable or GPU-compressed textures; restores RenderTexture.active).
    [[nodiscard]] System::ByteArray ReadBackPNG() const noexcept;

private:
    Il2CppObject* raw_ = nullptr;
};

namespace Detail {
[[nodiscard]] Sx::Class ResolveRenderingType(const char* className) noexcept;
} // namespace Detail

static_assert(sizeof(Shader) == sizeof(void*) && std::is_trivially_copyable_v<Shader>);
static_assert(sizeof(Material) == sizeof(void*) && std::is_trivially_copyable_v<Material>);
static_assert(sizeof(Renderer) == sizeof(void*) && std::is_trivially_copyable_v<Renderer>);
static_assert(sizeof(SkinnedMeshRenderer) == sizeof(void*) && std::is_trivially_copyable_v<SkinnedMeshRenderer>);
static_assert(sizeof(Animator) == sizeof(void*) && std::is_trivially_copyable_v<Animator>);
static_assert(sizeof(Texture2D) == sizeof(void*) && std::is_trivially_copyable_v<Texture2D>);

static_assert(std::is_base_of_v<Component, Renderer>, "Renderer must inherit Component");
static_assert(std::is_base_of_v<Renderer, SkinnedMeshRenderer>, "SkinnedMeshRenderer must inherit Renderer");
static_assert(std::is_base_of_v<Behaviour, Animator>, "Animator must inherit Behaviour");

static_assert(Sx::ManagedHandle<Shader>);
static_assert(Sx::ManagedHandle<Material>);
static_assert(Sx::ManagedHandle<Renderer>);
static_assert(Sx::ManagedHandle<SkinnedMeshRenderer>);
static_assert(Sx::ManagedHandle<Animator>);
static_assert(Sx::ManagedHandle<Texture2D>);

} // namespace Sx::Unity

namespace Sx::System {

template <typename T>
struct TypeMapTraits;

template <>
struct TypeMapTraits<::Sx::Unity::Shader> {
    [[nodiscard]] static ::Sx::Class Resolve() { return ::Sx::Unity::Detail::ResolveRenderingType("Shader"); }
};

template <>
struct TypeMapTraits<::Sx::Unity::Material> {
    [[nodiscard]] static ::Sx::Class Resolve() { return ::Sx::Unity::Detail::ResolveRenderingType("Material"); }
};

template <>
struct TypeMapTraits<::Sx::Unity::Renderer> {
    [[nodiscard]] static ::Sx::Class Resolve() { return ::Sx::Unity::Detail::ResolveRenderingType("Renderer"); }
};

template <>
struct TypeMapTraits<::Sx::Unity::SkinnedMeshRenderer> {
    [[nodiscard]] static ::Sx::Class Resolve() { return ::Sx::Unity::Detail::ResolveRenderingType("SkinnedMeshRenderer"); }
};

template <>
struct TypeMapTraits<::Sx::Unity::Animator> {
    [[nodiscard]] static ::Sx::Class Resolve() { return ::Sx::Unity::Detail::ResolveRenderingType("Animator"); }
};

template <>
struct TypeMapTraits<::Sx::Unity::Texture2D> {
    [[nodiscard]] static ::Sx::Class Resolve() { return ::Sx::Unity::Detail::ResolveRenderingType("Texture2D"); }
};

} // namespace Sx::System
