#pragma once

#include "Engine.hpp"
#include "UnityObject.hpp"
#include "../API/Class.hpp"
#include "../System/Math.hpp"
#include "../Core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace Sx::Unity {

class Rigidbody;
class Collider;

// -----------------------------------------------------------------------------
// Ray (24 bytes, matches UnityEngine.Ray: Vector3 origin + Vector3 direction)
// -----------------------------------------------------------------------------
struct Ray {
    Vector3 origin{};
    Vector3 direction{0.0f, 0.0f, 1.0f};

    constexpr Ray() noexcept = default;
    constexpr Ray(const Vector3& origin_, const Vector3& direction_) noexcept
        : origin(origin_), direction(direction_) {}

    [[nodiscard]] static Ray Normalized(const Vector3& origin_, const Vector3& direction_) noexcept {
        return Ray(origin_, direction_.Normalized());
    }

    [[nodiscard]] constexpr Vector3 GetPoint(float distance) const noexcept {
        return origin + direction * distance;
    }

    [[nodiscard]] constexpr bool operator==(const Ray& rhs) const noexcept = default;
};

// -----------------------------------------------------------------------------
// LayerMask (4 bytes, matches UnityEngine.LayerMask)
// -----------------------------------------------------------------------------
struct LayerMask {
    static constexpr int32_t All = ~0;

    int32_t value = 0;

    constexpr LayerMask() noexcept = default;
    constexpr LayerMask(int32_t mask) noexcept : value(mask) {}

    [[nodiscard]] constexpr operator int32_t() const noexcept { return value; }
    [[nodiscard]] constexpr bool operator==(const LayerMask& rhs) const noexcept = default;

    [[nodiscard]] static constexpr LayerMask FromLayer(int32_t layer) noexcept {
        return (layer >= 0 && layer < 32) ? LayerMask(1 << layer) : LayerMask(0);
    }

    [[nodiscard]] static int32_t     NameToLayer(std::string_view layerName) noexcept;
    [[nodiscard]] static std::string LayerToName(int32_t layer);
    [[nodiscard]] static int32_t     GetMask(std::span<const std::string_view> layerNames) noexcept;
};

// -----------------------------------------------------------------------------
// Collider: Lightweight facade over UnityEngine.Collider (inherits Component)
// -----------------------------------------------------------------------------
class Collider : public Component {
public:
    constexpr Collider() noexcept = default;
    constexpr Collider(std::nullptr_t) noexcept : Component(nullptr) {}
    constexpr explicit Collider(Il2CppObject* raw) noexcept : Component(raw) {}
    constexpr explicit Collider(Sx::Object obj) noexcept : Component(obj.Raw()) {}
    constexpr explicit Collider(UnityObject obj) noexcept : Component(obj.Raw()) {}
    constexpr explicit Collider(Component comp) noexcept : Component(comp.Raw()) {}

    [[nodiscard]] constexpr bool operator==(const Collider& other) const noexcept { return raw_ == other.raw_; }
    [[nodiscard]] Component AsComponent() const noexcept { return Component(raw_); }

    [[nodiscard]] System::Bounds Bounds() const noexcept;
    [[nodiscard]] bool           Enabled() const noexcept;
    void                         SetEnabled(bool enabled) const noexcept;
    [[nodiscard]] bool           IsTrigger() const noexcept;
    void                         SetIsTrigger(bool trigger) const noexcept;
    [[nodiscard]] Rigidbody      AttachedRigidbody() const noexcept;
};

// -----------------------------------------------------------------------------
// Rigidbody: Lightweight facade over UnityEngine.Rigidbody (inherits Component)
// Auto-probes Unity 6 linearVelocity/linearDamping -> legacy velocity/drag.
// -----------------------------------------------------------------------------
class Rigidbody : public Component {
public:
    constexpr Rigidbody() noexcept = default;
    constexpr Rigidbody(std::nullptr_t) noexcept : Component(nullptr) {}
    constexpr explicit Rigidbody(Il2CppObject* raw) noexcept : Component(raw) {}
    constexpr explicit Rigidbody(Sx::Object obj) noexcept : Component(obj.Raw()) {}
    constexpr explicit Rigidbody(UnityObject obj) noexcept : Component(obj.Raw()) {}
    constexpr explicit Rigidbody(Component comp) noexcept : Component(comp.Raw()) {}

    [[nodiscard]] constexpr bool operator==(const Rigidbody& other) const noexcept { return raw_ == other.raw_; }
    [[nodiscard]] Component AsComponent() const noexcept { return Component(raw_); }

    [[nodiscard]] Vector3    Position() const noexcept;
    void                     SetPosition(const Vector3& pos) const noexcept;
    [[nodiscard]] Quaternion Rotation() const noexcept;
    void                     SetRotation(const Quaternion& rot) const noexcept;

    [[nodiscard]] Vector3    Velocity() const noexcept;
    void                     SetVelocity(const Vector3& vel) const noexcept;
    [[nodiscard]] Vector3    AngularVelocity() const noexcept;
    void                     SetAngularVelocity(const Vector3& vel) const noexcept;

    [[nodiscard]] float      Drag() const noexcept;
    void                     SetDrag(float drag) const noexcept;
    [[nodiscard]] float      Mass() const noexcept;
    void                     SetMass(float mass) const noexcept;

    [[nodiscard]] bool       UseGravity() const noexcept;
    void                     SetUseGravity(bool useGravity) const noexcept;
    [[nodiscard]] bool       IsKinematic() const noexcept;
    void                     SetIsKinematic(bool kinematic) const noexcept;

    void                     AddForce(const Vector3& force, int32_t forceMode = 0) const noexcept;
};

// -----------------------------------------------------------------------------
// RaycastHit / RaycastHit2D: Version-safe decoded hit results (fields probed at
// runtime via il2cpp_class_get_field_from_name so Unity 2018-6000+ layouts never break).
// -----------------------------------------------------------------------------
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

// -----------------------------------------------------------------------------
// Physics: Static facade over UnityEngine.Physics (graceful when module stripped)
// -----------------------------------------------------------------------------
class Physics {
public:
    [[nodiscard]] static bool Raycast(const Vector3& origin,
                                      const Vector3& direction,
                                      RaycastHit&    outHit,
                                      float          maxDistance = 1e30f,
                                      int32_t        layerMask   = LayerMask::All) noexcept;

    [[nodiscard]] static bool Raycast(const Ray&  ray,
                                      RaycastHit& outHit,
                                      float       maxDistance = 1e30f,
                                      int32_t     layerMask   = LayerMask::All) noexcept;

    [[nodiscard]] static bool Raycast(const Vector3& origin,
                                      const Vector3& direction,
                                      float          maxDistance = 1e30f,
                                      int32_t        layerMask   = LayerMask::All) noexcept;

    [[nodiscard]] static bool Linecast(const Vector3& start,
                                       const Vector3& end,
                                       RaycastHit&    outHit,
                                       int32_t        layerMask = LayerMask::All) noexcept;

    [[nodiscard]] static bool Linecast(const Vector3& start,
                                       const Vector3& end,
                                       int32_t        layerMask = LayerMask::All) noexcept;

    [[nodiscard]] static std::vector<Collider> OverlapSphere(const Vector3& position,
                                                             float          radius,
                                                             int32_t        layerMask = LayerMask::All);

    [[nodiscard]] static Vector3 Gravity() noexcept;
    static void                  SetGravity(const Vector3& gravity) noexcept;
};

// -----------------------------------------------------------------------------
// Physics2D: Static facade over UnityEngine.Physics2D (graceful when stripped)
// -----------------------------------------------------------------------------
class Physics2D {
public:
    [[nodiscard]] static bool Raycast(const Vector2& origin,
                                      const Vector2& direction,
                                      RaycastHit2D&  outHit,
                                      float          distance  = 1e30f,
                                      int32_t        layerMask = LayerMask::All) noexcept;

    [[nodiscard]] static Vector2 Gravity() noexcept;
    static void                  SetGravity(const Vector2& gravity) noexcept;
};

namespace Detail {
[[nodiscard]] Sx::Class ResolvePhysicsType(const char* className) noexcept;
} // namespace Detail

static_assert(sizeof(Ray) == 24 && std::is_trivially_copyable_v<Ray>, "Ray must be 24 bytes and trivially copyable");
static_assert(sizeof(LayerMask) == 4 && std::is_trivially_copyable_v<LayerMask>, "LayerMask must be 4 bytes and trivially copyable");
static_assert(sizeof(Collider) == sizeof(void*) && std::is_trivially_copyable_v<Collider>);
static_assert(sizeof(Rigidbody) == sizeof(void*) && std::is_trivially_copyable_v<Rigidbody>);
static_assert(std::is_base_of_v<Component, Collider>, "Collider must inherit Component");
static_assert(std::is_base_of_v<Component, Rigidbody>, "Rigidbody must inherit Component");
static_assert(Sx::ManagedHandle<Collider>, "Collider must satisfy Sx::ManagedHandle");
static_assert(Sx::ManagedHandle<Rigidbody>, "Rigidbody must satisfy Sx::ManagedHandle");

} // namespace Sx::Unity

namespace Sx::System {

template <typename T>
struct TypeMapTraits;

template <>
struct TypeMapTraits<::Sx::Unity::Ray> {
    [[nodiscard]] static ::Sx::Class Resolve() { return ::Sx::Unity::Detail::ResolvePhysicsType("Ray"); }
};

template <>
struct TypeMapTraits<::Sx::Unity::LayerMask> {
    [[nodiscard]] static ::Sx::Class Resolve() { return ::Sx::Unity::Detail::ResolvePhysicsType("LayerMask"); }
};

template <>
struct TypeMapTraits<::Sx::Unity::Collider> {
    [[nodiscard]] static ::Sx::Class Resolve() { return ::Sx::Unity::Detail::ResolvePhysicsType("Collider"); }
};

template <>
struct TypeMapTraits<::Sx::Unity::Rigidbody> {
    [[nodiscard]] static ::Sx::Class Resolve() { return ::Sx::Unity::Detail::ResolvePhysicsType("Rigidbody"); }
};

} // namespace Sx::System
