#pragma once

#include "Exports.hpp"
#include "Types.hpp"

#include <atomic>
#include <utility>

namespace Sx {

[[nodiscard]] inline void* ResolveICallRaw(const char* name) noexcept {
    if (!name) return nullptr;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_resolve_icall) return nullptr;
    return reinterpret_cast<void*>(ex.il2cpp_resolve_icall(name));
}

template <typename FnPtr>
[[nodiscard]] inline FnPtr ResolveICall(const char* name) noexcept {
    return reinterpret_cast<FnPtr>(SX_SIGN_PAC_FN(ResolveICallRaw(name)));
}

// Zero-overhead lazily resolved internal call wrapper.
// Automatically invalidates across Sx::Shutdown() / Sx::Init() via GetExportEpoch().
// Example:
//   static Sx::CachedICall<float()> getDeltaTime{"UnityEngine.Time::get_deltaTime"};
//   float dt = getDeltaTime();
template <typename Signature>
class CachedICall;

template <typename Ret, typename... Args>
class CachedICall<Ret(Args...)> {
public:
    using FnPtr = Ret (*)(Args...);

    constexpr explicit CachedICall(const char* name) noexcept
        : name_(name) {}

    [[nodiscard]] FnPtr Resolve() const noexcept {
        const uint32_t curEpoch = GetExportEpoch();
        if (epoch_.load(std::memory_order_acquire) == curEpoch) {
            if (void* p = ptr_.load(std::memory_order_acquire)) {
                return reinterpret_cast<FnPtr>(p);
            }
        }
        void* resolved = SX_SIGN_PAC_FN(ResolveICallRaw(name_));
        if (resolved) {
            ptr_.store(resolved, std::memory_order_release);
            epoch_.store(curEpoch, std::memory_order_release);
        } else {
            ptr_.store(nullptr, std::memory_order_release);
        }
        return reinterpret_cast<FnPtr>(resolved);
    }

    [[nodiscard]] bool Valid() const noexcept {
        return Resolve() != nullptr;
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return Valid();
    }

    Ret operator()(Args... args) const {
        FnPtr fn = Resolve();
        if (!fn) {
            if constexpr (!std::is_void_v<Ret>) {
                return Ret{};
            } else {
                return;
            }
        }
        return fn(std::forward<Args>(args)...);
    }

    void Reset() noexcept {
        epoch_.store(0u, std::memory_order_release);
        ptr_.store(nullptr, std::memory_order_release);
    }

    [[nodiscard]] const char* Name() const noexcept { return name_; }

private:
    const char*                   name_ = nullptr;
    mutable std::atomic<void*>    ptr_{nullptr};
    mutable std::atomic<uint32_t> epoch_{0u};
};

} // namespace Sx
