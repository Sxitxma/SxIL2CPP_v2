#pragma once

#include "Screen.hpp"
#include "UnityObject.hpp"
#include "../API/Class.hpp"
#include "../System/Math.hpp"
#include "../Core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace Sx::Unity {

using System::Bounds;
using System::Color;
using System::Color32;
using System::Matrix4x4;
using System::Quaternion;
using System::Rect;
using System::Vector2;
using System::Vector3;
using System::Vector4;

class GameObject;
class Component;
class Behaviour;
struct Scene;

// -----------------------------------------------------------------------------
// Transform: Lightweight facade over UnityEngine.Transform
// -----------------------------------------------------------------------------
class Transform : public Sx::ManagedHandleTag {
public:
    constexpr Transform() noexcept = default;
    constexpr Transform(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit Transform(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit Transform(Sx::Object obj) noexcept : raw_(obj.Raw()) {}
    constexpr explicit Transform(UnityObject obj) noexcept : raw_(obj.Raw()) {}

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] bool IsAlive() const noexcept { return UnityObject(raw_).IsAlive(); }
    [[nodiscard]] bool IsAliveSafe() const noexcept { return UnityObject(raw_).IsAliveSafe(); }
    [[nodiscard]] explicit operator bool() const noexcept { return IsAlive(); }
    [[nodiscard]] constexpr bool operator==(const Transform& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object AsObject() const noexcept { return Sx::Object(raw_); }
    [[nodiscard]] UnityObject AsUnityObject() const noexcept { return UnityObject(raw_); }

    [[nodiscard]] Vector3 Position() const noexcept;
    void SetPosition(const Vector3& pos) const noexcept;
    [[nodiscard]] Vector3 LocalPosition() const noexcept;
    void SetLocalPosition(const Vector3& pos) const noexcept;

    [[nodiscard]] Quaternion Rotation() const noexcept;
    void SetRotation(const Quaternion& rot) const noexcept;
    [[nodiscard]] Quaternion LocalRotation() const noexcept;
    void SetLocalRotation(const Quaternion& rot) const noexcept;

    [[nodiscard]] Vector3 EulerAngles() const noexcept;
    void SetEulerAngles(const Vector3& euler) const noexcept;
    [[nodiscard]] Vector3 LocalScale() const noexcept;
    void SetLocalScale(const Vector3& scale) const noexcept;
    [[nodiscard]] Vector3 LossyScale() const noexcept;

    [[nodiscard]] Vector3 Forward() const noexcept;
    [[nodiscard]] Vector3 Right() const noexcept;
    [[nodiscard]] Vector3 Up() const noexcept;

    [[nodiscard]] Transform Parent() const noexcept;
    void SetParent(Transform parent, bool worldPositionStays = true) const noexcept;
    [[nodiscard]] int32_t ChildCount() const noexcept;
    [[nodiscard]] Transform GetChild(int32_t index) const noexcept;
    [[nodiscard]] Transform Find(std::string_view name) const noexcept;
    [[nodiscard]] GameObject GetGameObject() const noexcept;

private:
    Il2CppObject* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// Component: Lightweight facade over UnityEngine.Component
// -----------------------------------------------------------------------------
class Component : public Sx::ManagedHandleTag {
public:
    constexpr Component() noexcept = default;
    constexpr Component(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit Component(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit Component(Sx::Object obj) noexcept : raw_(obj.Raw()) {}
    constexpr explicit Component(UnityObject obj) noexcept : raw_(obj.Raw()) {}

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] bool IsAlive() const noexcept { return UnityObject(raw_).IsAlive(); }
    [[nodiscard]] bool IsAliveSafe() const noexcept { return UnityObject(raw_).IsAliveSafe(); }
    [[nodiscard]] explicit operator bool() const noexcept { return IsAlive(); }
    [[nodiscard]] constexpr bool operator==(const Component& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object AsObject() const noexcept { return Sx::Object(raw_); }
    [[nodiscard]] UnityObject AsUnityObject() const noexcept { return UnityObject(raw_); }
    [[nodiscard]] Transform GetTransform() const noexcept;
    [[nodiscard]] GameObject GetGameObject() const noexcept;
    [[nodiscard]] std::string Tag() const;

protected:
    Il2CppObject* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// Behaviour: Lightweight facade over UnityEngine.Behaviour (inherits Component)
// -----------------------------------------------------------------------------
class Behaviour : public Component {
public:
    constexpr Behaviour() noexcept = default;
    constexpr Behaviour(std::nullptr_t) noexcept : Component(nullptr) {}
    constexpr explicit Behaviour(Il2CppObject* raw) noexcept : Component(raw) {}
    constexpr explicit Behaviour(Sx::Object obj) noexcept : Component(obj.Raw()) {}
    constexpr explicit Behaviour(UnityObject obj) noexcept : Component(obj.Raw()) {}
    constexpr explicit Behaviour(Component comp) noexcept : Component(comp.Raw()) {}

    [[nodiscard]] constexpr bool operator==(const Behaviour& other) const noexcept { return raw_ == other.raw_; }
    [[nodiscard]] Component AsComponent() const noexcept { return Component(raw_); }

    [[nodiscard]] bool Enabled() const noexcept;
    void SetEnabled(bool enabled) const noexcept;
    [[nodiscard]] bool IsActiveAndEnabled() const noexcept;
};

// -----------------------------------------------------------------------------
// Scene: 4-byte aggregate value struct matching UnityEngine.SceneManagement.Scene
// (Kept as an aggregate with no user-declared constructors so MSVC x64 returns
// it in EAX matching IL2CPP's generated Scene_t ABI instead of via hidden sret.)
// -----------------------------------------------------------------------------
struct Scene {
    int32_t handle = 0;

    [[nodiscard]] bool Valid() const noexcept;
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }
    [[nodiscard]] constexpr bool operator==(const Scene& other) const noexcept = default;

    [[nodiscard]] std::string Name() const;
    [[nodiscard]] std::string Path() const;
    [[nodiscard]] int32_t BuildIndex() const noexcept;
    [[nodiscard]] bool IsLoaded() const noexcept;
    [[nodiscard]] int32_t RootCount() const noexcept;
    [[nodiscard]] std::vector<GameObject> GetRootGameObjects() const;
};

// -----------------------------------------------------------------------------
// GameObject: Lightweight facade over UnityEngine.GameObject
// -----------------------------------------------------------------------------
class GameObject : public Sx::ManagedHandleTag {
public:
    constexpr GameObject() noexcept = default;
    constexpr GameObject(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit GameObject(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit GameObject(Sx::Object obj) noexcept : raw_(obj.Raw()) {}
    constexpr explicit GameObject(UnityObject obj) noexcept : raw_(obj.Raw()) {}

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] bool IsAlive() const noexcept { return UnityObject(raw_).IsAlive(); }
    [[nodiscard]] bool IsAliveSafe() const noexcept { return UnityObject(raw_).IsAliveSafe(); }
    [[nodiscard]] explicit operator bool() const noexcept { return IsAlive(); }
    [[nodiscard]] constexpr bool operator==(const GameObject& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object AsObject() const noexcept { return Sx::Object(raw_); }
    [[nodiscard]] UnityObject AsUnityObject() const noexcept { return UnityObject(raw_); }
    [[nodiscard]] std::string Name() const { return AsUnityObject().Name(); }

    [[nodiscard]] Transform GetTransform() const noexcept;
    [[nodiscard]] bool ActiveSelf() const noexcept;
    [[nodiscard]] bool ActiveInHierarchy() const noexcept;
    void SetActive(bool active) const noexcept;

    [[nodiscard]] int32_t Layer() const noexcept;
    void SetLayer(int32_t layer) const noexcept;
    [[nodiscard]] std::string Tag() const;

    [[nodiscard]] Component GetComponent(Sx::Class componentClass) const noexcept;
    [[nodiscard]] Component GetComponentByName(std::string_view typeName) const noexcept;
    [[nodiscard]] std::vector<Component> GetComponents(Sx::Class componentClass) const;
    [[nodiscard]] std::vector<Component> GetComponentsInChildren(Sx::Class componentClass,
                                                                 bool includeInactive = false) const;
    [[nodiscard]] Component GetComponentInParent(Sx::Class componentClass,
                                                 bool includeInactive = false) const noexcept;

    [[nodiscard]] static GameObject Find(std::string_view name) noexcept;
    [[nodiscard]] static GameObject FindByPath(std::string_view path) noexcept;
    [[nodiscard]] static std::vector<UnityObject> FindObjectsByType(Sx::Class typeClass,
                                                                    bool includeInactive = false);

private:
    Il2CppObject* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// Camera: Lightweight facade over UnityEngine.Camera
// -----------------------------------------------------------------------------
class Camera : public Sx::ManagedHandleTag {
public:
    constexpr Camera() noexcept = default;
    constexpr Camera(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit Camera(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit Camera(Sx::Object obj) noexcept : raw_(obj.Raw()) {}
    constexpr explicit Camera(UnityObject obj) noexcept : raw_(obj.Raw()) {}

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] bool IsAlive() const noexcept { return UnityObject(raw_).IsAlive(); }
    [[nodiscard]] bool IsAliveSafe() const noexcept { return UnityObject(raw_).IsAliveSafe(); }
    [[nodiscard]] explicit operator bool() const noexcept { return IsAlive(); }
    [[nodiscard]] constexpr bool operator==(const Camera& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object AsObject() const noexcept { return Sx::Object(raw_); }
    [[nodiscard]] UnityObject AsUnityObject() const noexcept { return UnityObject(raw_); }
    [[nodiscard]] Transform GetTransform() const noexcept { return Component(raw_).GetTransform(); }

    [[nodiscard]] static Camera Main() noexcept;
    [[nodiscard]] static Camera Current() noexcept;
    [[nodiscard]] static int32_t AllCamerasCount() noexcept;

    [[nodiscard]] Vector3 WorldToScreenPoint(const Vector3& worldPos) const noexcept;
    [[nodiscard]] Vector3 ScreenToWorldPoint(const Vector3& screenPos) const noexcept;
    [[nodiscard]] Matrix4x4 WorldToCameraMatrix() const noexcept;
    [[nodiscard]] Matrix4x4 ProjectionMatrix() const noexcept;
    [[nodiscard]] Matrix4x4 ViewProjectionMatrix() const noexcept;

    [[nodiscard]] Rect PixelRect() const noexcept;
    [[nodiscard]] Rect NormalizedRect() const noexcept;
    [[nodiscard]] bool HasTargetTexture() const noexcept;

    [[nodiscard]] float FieldOfView() const noexcept;
    void SetFieldOfView(float fov) const noexcept;
    [[nodiscard]] float NearClipPlane() const noexcept;
    [[nodiscard]] float FarClipPlane() const noexcept;
    [[nodiscard]] int32_t PixelWidth() const noexcept;
    [[nodiscard]] int32_t PixelHeight() const noexcept;

    [[nodiscard]] CameraProjection CaptureProjection(bool originTopLeft = true,
                                                     float dpiScale = 1.0f) const noexcept;

private:
    Il2CppObject* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// Time: Lightweight facade over UnityEngine.Time
// -----------------------------------------------------------------------------
class Time {
public:
    [[nodiscard]] static float DeltaTime() noexcept;
    [[nodiscard]] static float UnscaledDeltaTime() noexcept;
    [[nodiscard]] static float FixedDeltaTime() noexcept;
    [[nodiscard]] static float TimeSinceStart() noexcept;
    [[nodiscard]] static float UnscaledTime() noexcept;
    [[nodiscard]] static float TimeScale() noexcept;
    static void SetTimeScale(float scale) noexcept;
    [[nodiscard]] static int32_t FrameCount() noexcept;
};

// -----------------------------------------------------------------------------
// SceneManager: Lightweight facade over UnityEngine.SceneManagement.SceneManager
// -----------------------------------------------------------------------------
class SceneManager {
public:
    [[nodiscard]] static Scene ActiveScene() noexcept;
    [[nodiscard]] static int32_t SceneCount() noexcept;
    [[nodiscard]] static Scene SceneAt(int32_t index) noexcept;
    [[nodiscard]] static std::string ActiveSceneName();
    static void LoadScene(std::string_view sceneName) noexcept;
    static void LoadScene(int32_t sceneBuildIndex) noexcept;
};

static_assert(std::is_trivially_copyable_v<Transform> && sizeof(Transform) == sizeof(void*));
static_assert(std::is_trivially_copyable_v<Component> && sizeof(Component) == sizeof(void*));
static_assert(std::is_trivially_copyable_v<Behaviour> && sizeof(Behaviour) == sizeof(void*));
static_assert(std::is_trivially_copyable_v<GameObject> && sizeof(GameObject) == sizeof(void*));
static_assert(std::is_trivially_copyable_v<Camera> && sizeof(Camera) == sizeof(void*));
static_assert(std::is_trivially_copyable_v<Scene> && std::is_aggregate_v<Scene> && sizeof(Scene) == sizeof(int32_t));
static_assert(std::is_base_of_v<Component, Behaviour>, "Behaviour must inherit Component");
static_assert(Sx::ManagedHandle<Transform>, "Transform must satisfy Sx::ManagedHandle");
static_assert(Sx::ManagedHandle<Component>, "Component must satisfy Sx::ManagedHandle");
static_assert(Sx::ManagedHandle<Behaviour>, "Behaviour must satisfy Sx::ManagedHandle");
static_assert(Sx::ManagedHandle<GameObject>, "GameObject must satisfy Sx::ManagedHandle");
static_assert(Sx::ManagedHandle<Camera>, "Camera must satisfy Sx::ManagedHandle");

} // namespace Sx::Unity
