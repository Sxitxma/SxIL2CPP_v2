#pragma once

#include "Types.hpp"

#include <cstdint>
#include <utility>

namespace Sx {

namespace Detail {
[[nodiscard]] uint32_t      GcHandleNew(Il2CppObject* obj, bool pinned) noexcept;
[[nodiscard]] uint32_t      GcHandleNewWeak(Il2CppObject* obj, bool trackResurrection) noexcept;
[[nodiscard]] Il2CppObject* GcHandleGetTarget(uint32_t handle) noexcept;
void                        GcHandleFree(uint32_t handle) noexcept;
} // namespace Detail

// GC write-barrier-safe reference field assignment.
// Uses il2cpp_gc_wbarrier_set_field when exported, falling back to direct store.
void GcWriteField(void* obj, void** fieldSlot, void* value) noexcept;

// -----------------------------------------------------------------------------
// GcRoot<T>: Move-only RAII strong GC handle (prevents object collection)
// -----------------------------------------------------------------------------
template <typename T = Il2CppObject>
class GcRoot {
public:
    constexpr GcRoot() noexcept = default;

    explicit GcRoot(T* obj) noexcept {
        Reset(obj);
    }

    ~GcRoot() noexcept {
        Reset();
    }

    GcRoot(const GcRoot&)            = delete;
    GcRoot& operator=(const GcRoot&) = delete;

    GcRoot(GcRoot&& other) noexcept
        : handle_(std::exchange(other.handle_, 0u)) {}

    GcRoot& operator=(GcRoot&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = std::exchange(other.handle_, 0u);
        }
        return *this;
    }

    void Reset(T* obj = nullptr) noexcept {
        if (handle_ != 0u) {
            Detail::GcHandleFree(handle_);
            handle_ = 0u;
        }
        if (obj != nullptr) {
            handle_ = Detail::GcHandleNew(reinterpret_cast<Il2CppObject*>(obj), false);
        }
    }

    [[nodiscard]] uint32_t Release() noexcept {
        return std::exchange(handle_, 0u);
    }

    [[nodiscard]] T* Get() const noexcept {
        return handle_ != 0u ? reinterpret_cast<T*>(Detail::GcHandleGetTarget(handle_)) : nullptr;
    }

    [[nodiscard]] T* operator->() const noexcept { return Get(); }
    [[nodiscard]] uint32_t Handle() const noexcept { return handle_; }
    [[nodiscard]] bool Valid() const noexcept { return handle_ != 0u; }
    [[nodiscard]] explicit operator bool() const noexcept { return Get() != nullptr; }

private:
    uint32_t handle_ = 0u;
};

// -----------------------------------------------------------------------------
// GcPinned<T>: Move-only RAII pinned GC handle (prevents collection & relocation)
// -----------------------------------------------------------------------------
template <typename T = Il2CppObject>
class GcPinned {
public:
    constexpr GcPinned() noexcept = default;

    explicit GcPinned(T* obj) noexcept {
        Reset(obj);
    }

    ~GcPinned() noexcept {
        Reset();
    }

    GcPinned(const GcPinned&)            = delete;
    GcPinned& operator=(const GcPinned&) = delete;

    GcPinned(GcPinned&& other) noexcept
        : handle_(std::exchange(other.handle_, 0u)) {}

    GcPinned& operator=(GcPinned&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = std::exchange(other.handle_, 0u);
        }
        return *this;
    }

    void Reset(T* obj = nullptr) noexcept {
        if (handle_ != 0u) {
            Detail::GcHandleFree(handle_);
            handle_ = 0u;
        }
        if (obj != nullptr) {
            handle_ = Detail::GcHandleNew(reinterpret_cast<Il2CppObject*>(obj), true);
        }
    }

    [[nodiscard]] uint32_t Release() noexcept {
        return std::exchange(handle_, 0u);
    }

    [[nodiscard]] T* Get() const noexcept {
        return handle_ != 0u ? reinterpret_cast<T*>(Detail::GcHandleGetTarget(handle_)) : nullptr;
    }

    [[nodiscard]] T* operator->() const noexcept { return Get(); }
    [[nodiscard]] uint32_t Handle() const noexcept { return handle_; }
    [[nodiscard]] bool Valid() const noexcept { return handle_ != 0u; }
    [[nodiscard]] explicit operator bool() const noexcept { return Get() != nullptr; }

private:
    uint32_t handle_ = 0u;
};

// -----------------------------------------------------------------------------
// GcWeakRef<T>: Move-only RAII weak GC handle (does not prevent collection)
// -----------------------------------------------------------------------------
template <typename T = Il2CppObject>
class GcWeakRef {
public:
    constexpr GcWeakRef() noexcept = default;

    explicit GcWeakRef(T* obj, bool trackResurrection = false) noexcept {
        Reset(obj, trackResurrection);
    }

    ~GcWeakRef() noexcept {
        Reset();
    }

    GcWeakRef(const GcWeakRef&)            = delete;
    GcWeakRef& operator=(const GcWeakRef&) = delete;

    GcWeakRef(GcWeakRef&& other) noexcept
        : handle_(std::exchange(other.handle_, 0u)) {}

    GcWeakRef& operator=(GcWeakRef&& other) noexcept {
        if (this != &other) {
            Reset();
            handle_ = std::exchange(other.handle_, 0u);
        }
        return *this;
    }

    void Reset(T* obj = nullptr, bool trackResurrection = false) noexcept {
        if (handle_ != 0u) {
            Detail::GcHandleFree(handle_);
            handle_ = 0u;
        }
        if (obj != nullptr) {
            handle_ = Detail::GcHandleNewWeak(reinterpret_cast<Il2CppObject*>(obj), trackResurrection);
        }
    }

    [[nodiscard]] uint32_t Release() noexcept {
        return std::exchange(handle_, 0u);
    }

    [[nodiscard]] T* Get() const noexcept {
        return handle_ != 0u ? reinterpret_cast<T*>(Detail::GcHandleGetTarget(handle_)) : nullptr;
    }

    [[nodiscard]] GcRoot<T> Lock() const noexcept {
        return GcRoot<T>(Get());
    }

    [[nodiscard]] bool IsAlive() const noexcept { return Get() != nullptr; }
    [[nodiscard]] uint32_t Handle() const noexcept { return handle_; }
    [[nodiscard]] bool Valid() const noexcept { return handle_ != 0u; }
    [[nodiscard]] explicit operator bool() const noexcept { return IsAlive(); }

private:
    uint32_t handle_ = 0u;
};

} // namespace Sx
