#pragma once

#include "../API/Object.hpp"
#include "../Core/GcHandle.hpp"
#include "../Core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace Sx::Unity {

// -----------------------------------------------------------------------------
// UnityObject: Trivially copyable non-owning handle wrapping UnityEngine.Object.
// IsAlive() verifies both managed non-null AND native m_CachedPtr != nullptr
// via RuntimeLayout::Layout().unityObject.cachedPtr.
// -----------------------------------------------------------------------------
class UnityObject : public Sx::ManagedHandleTag {
public:
    constexpr UnityObject() noexcept = default;
    constexpr UnityObject(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit UnityObject(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit UnityObject(Sx::Object obj) noexcept : raw_(obj.Raw()) {}

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] explicit operator bool() const noexcept { return IsAlive(); }
    [[nodiscard]] constexpr bool operator==(const UnityObject& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object AsObject() const noexcept { return Sx::Object(raw_); }

    // Checks dynamically probed UnityEngine.Object.m_CachedPtr
    [[nodiscard]] void* CachedPtr() const noexcept;
    [[nodiscard]] bool IsAlive() const noexcept;
    [[nodiscard]] bool IsAliveSafe() const noexcept;

    [[nodiscard]] std::string Name() const;
    void SetName(std::string_view newName) const;
    [[nodiscard]] int32_t InstanceId() const noexcept;

    void Destroy(float delay = 0.0f) const noexcept;
    void DestroyImmediate(bool allowDestroyingAssets = false) const noexcept;
    void DontDestroyOnLoad() const noexcept;

private:
    Il2CppObject* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// LockedUnityObject<T>: Move-only RAII strong root + typed Unity handle
// returned by UnityObjectPtr<T>::LockAlive().
// -----------------------------------------------------------------------------
template <typename T = UnityObject>
class LockedUnityObject {
public:
    LockedUnityObject() noexcept = default;

    explicit LockedUnityObject(Sx::GcRoot<Il2CppObject> root) noexcept
        : root_(std::move(root)) {}

    [[nodiscard]] bool Valid() const noexcept {
        Il2CppObject* p = root_.Get();
        return p != nullptr && UnityObject(p).IsAlive();
    }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    [[nodiscard]] Il2CppObject* Raw() const noexcept { return root_.Get(); }
    [[nodiscard]] T Get() const noexcept { return T(root_.Get()); }

private:
    Sx::GcRoot<Il2CppObject> root_;
};

// -----------------------------------------------------------------------------
// UnityObjectPtr<T>: Weak GC reference + Unity native m_CachedPtr alive check.
// Prevents leaks across scene unloads while guaranteeing no use-after-destroy.
// -----------------------------------------------------------------------------
template <typename T = UnityObject>
class UnityObjectPtr {
public:
    UnityObjectPtr() noexcept = default;

    explicit UnityObjectPtr(Il2CppObject* raw) noexcept
        : weak_(raw) {}

    explicit UnityObjectPtr(const T& handle) noexcept
        : weak_(handle.Raw()) {}

    void Reset(Il2CppObject* raw = nullptr) noexcept {
        weak_.Reset(raw);
    }

    void Reset(const T& handle) noexcept {
        weak_.Reset(handle.Raw());
    }

    [[nodiscard]] bool IsAlive() const noexcept {
        Il2CppObject* p = weak_.Get();
        return p != nullptr && UnityObject(p).IsAlive();
    }

    [[nodiscard]] explicit operator bool() const noexcept { return IsAlive(); }

    // Atomically promotes the weak reference to a strong GcRoot and verifies
    // Unity's native m_CachedPtr is still alive. Returns an empty handle if dead.
    [[nodiscard]] LockedUnityObject<T> LockAlive() const noexcept {
        Sx::GcRoot<Il2CppObject> root = weak_.Lock();
        Il2CppObject* p = root.Get();
        if (!p || !UnityObject(p).IsAlive()) {
            return {};
        }
        return LockedUnityObject<T>(std::move(root));
    }

private:
    Sx::GcWeakRef<Il2CppObject> weak_;
};

static_assert(std::is_trivially_copyable_v<UnityObject>, "UnityObject must be trivially copyable");
static_assert(sizeof(UnityObject) == sizeof(void*), "UnityObject must be pointer-sized");
static_assert(Sx::ManagedHandle<UnityObject>, "UnityObject must satisfy Sx::ManagedHandle");

} // namespace Sx::Unity
