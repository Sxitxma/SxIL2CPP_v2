#pragma once

#include "Engine.hpp"
#include "UnityObject.hpp"
#include "../API/Class.hpp"
#include "../API/Object.hpp"
#include "../System/Math.hpp"
#include "../Core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace Sx::Unity {

// -----------------------------------------------------------------------------
// CursorLockMode: Matches UnityEngine.CursorLockMode
// -----------------------------------------------------------------------------
enum class CursorLockMode : int32_t {
    None     = 0,
    Locked   = 1,
    Confined = 2,
};

// -----------------------------------------------------------------------------
// Application: Static facade over UnityEngine.Application
// -----------------------------------------------------------------------------
class Application {
public:
    [[nodiscard]] static std::string Version();
    [[nodiscard]] static std::string UnityVersion();
    [[nodiscard]] static std::string ProductName();
    [[nodiscard]] static std::string Identifier();
    [[nodiscard]] static std::string PersistentDataPath();
    [[nodiscard]] static int32_t     TargetFrameRate() noexcept;
    static void                      SetTargetFrameRate(int32_t fps) noexcept;
    [[nodiscard]] static bool        IsFocused() noexcept;
};

// -----------------------------------------------------------------------------
// Input: Static facade over UnityEngine.Input (graceful when stripped or
// replaced by UnityEngine.InputSystem)
// -----------------------------------------------------------------------------
class Input {
public:
    [[nodiscard]] static bool    GetKey(int32_t keyCode) noexcept;
    [[nodiscard]] static bool    GetKeyDown(int32_t keyCode) noexcept;
    [[nodiscard]] static bool    GetKeyUp(int32_t keyCode) noexcept;
    [[nodiscard]] static bool    GetMouseButton(int32_t button) noexcept;
    [[nodiscard]] static bool    GetMouseButtonDown(int32_t button) noexcept;
    [[nodiscard]] static Vector3 MousePosition() noexcept;
    [[nodiscard]] static int32_t TouchCount() noexcept;
    [[nodiscard]] static bool    UsesNewInputSystem() noexcept;
};

// -----------------------------------------------------------------------------
// Cursor: Static facade over UnityEngine.Cursor
// -----------------------------------------------------------------------------
class Cursor {
public:
    [[nodiscard]] static bool           Visible() noexcept;
    static void                         SetVisible(bool visible) noexcept;
    [[nodiscard]] static CursorLockMode LockState() noexcept;
    static void                         SetLockState(CursorLockMode mode) noexcept;
    static void                         SetLockState(int32_t mode) noexcept {
        SetLockState(static_cast<CursorLockMode>(mode));
    }
};

// -----------------------------------------------------------------------------
// PlayerPrefs: Static facade over UnityEngine.PlayerPrefs
// -----------------------------------------------------------------------------
class PlayerPrefs {
public:
    [[nodiscard]] static int32_t     GetInt(std::string_view key, int32_t defaultValue = 0) noexcept;
    static void                      SetInt(std::string_view key, int32_t value) noexcept;
    [[nodiscard]] static float       GetFloat(std::string_view key, float defaultValue = 0.0f) noexcept;
    static void                      SetFloat(std::string_view key, float value) noexcept;
    [[nodiscard]] static std::string GetString(std::string_view key, std::string_view defaultValue = {});
    static void                      SetString(std::string_view key, std::string_view value) noexcept;
    [[nodiscard]] static bool        HasKey(std::string_view key) noexcept;
    static void                      DeleteKey(std::string_view key) noexcept;
    static void                      Save() noexcept;
};

// -----------------------------------------------------------------------------
// Resources: Static facade over UnityEngine.Resources
// -----------------------------------------------------------------------------
class Resources {
public:
    [[nodiscard]] static std::vector<UnityObject> FindObjectsOfTypeAll(Sx::Class typeClass);
    [[nodiscard]] static UnityObject              Load(std::string_view path, Sx::Class typeClass = {}) noexcept;
};

// -----------------------------------------------------------------------------
// AssetBundle: Lightweight facade over UnityEngine.AssetBundle
// -----------------------------------------------------------------------------
class AssetBundle : public Sx::ManagedHandleTag {
public:
    constexpr AssetBundle() noexcept = default;
    constexpr AssetBundle(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit AssetBundle(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit AssetBundle(Sx::Object obj) noexcept : raw_(obj.Raw()) {}
    constexpr explicit AssetBundle(UnityObject obj) noexcept : raw_(obj.Raw()) {}

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] bool IsAlive() const noexcept { return UnityObject(raw_).IsAlive(); }
    [[nodiscard]] explicit operator bool() const noexcept { return IsAlive(); }
    [[nodiscard]] constexpr bool operator==(const AssetBundle& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object  AsObject() const noexcept { return Sx::Object(raw_); }
    [[nodiscard]] UnityObject AsUnityObject() const noexcept { return UnityObject(raw_); }
    [[nodiscard]] std::string Name() const { return AsUnityObject().Name(); }

    [[nodiscard]] static AssetBundle LoadFromFile(std::string_view path) noexcept;
    [[nodiscard]] UnityObject        LoadAsset(std::string_view name, Sx::Class typeClass = {}) const noexcept;
    void                             Unload(bool unloadAllLoadedObjects = false) const noexcept;

private:
    Il2CppObject* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// Json: Static facade over UnityEngine.JsonUtility with automatic fallback
// to Newtonsoft.Json.JsonConvert if shipped.
// -----------------------------------------------------------------------------
class Json {
public:
    [[nodiscard]] static std::string ToJson(Sx::Object obj, bool pretty = false);
    [[nodiscard]] static Sx::Object  FromJson(std::string_view json, Sx::Class typeClass);
};

namespace Detail {
[[nodiscard]] Sx::Class ResolveServicesType(const char* className) noexcept;
} // namespace Detail

static_assert(sizeof(AssetBundle) == sizeof(void*) && std::is_trivially_copyable_v<AssetBundle>,
              "AssetBundle must be pointer-sized and trivially copyable");
static_assert(Sx::ManagedHandle<AssetBundle>, "AssetBundle must satisfy Sx::ManagedHandle");

} // namespace Sx::Unity

namespace Sx::System {

template <typename T>
struct TypeMapTraits;

template <>
struct TypeMapTraits<::Sx::Unity::AssetBundle> {
    [[nodiscard]] static ::Sx::Class Resolve() { return ::Sx::Unity::Detail::ResolveServicesType("AssetBundle"); }
};

} // namespace Sx::System
