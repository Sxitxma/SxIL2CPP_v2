// Titanox Unified Public Header for SxIL2CPP_v2
// Exposes both the C API (hook.h / titanox_orig.h) and a clean C++ wrapper
// (namespace titanox) for non-jailbroken iOS ARM64/ARM64e hooking.

#ifndef TITANOX_HOOK_H
#define TITANOX_HOOK_H

#include "hook.h"
#include "titanox_orig.h"

#ifdef __cplusplus

#include <cstdlib>
#include <type_traits>
#include <utility>

namespace titanox {

inline bool InstallHook(void *target,
                        void *detour,
                        void **orig = nullptr,
                        titanox_engine_t engine = TITANOX_ENGINE_HW) noexcept {
    return titanox_hook_install(target, detour, orig, engine);
}

inline bool RemoveHook(void *target) noexcept {
    return titanox_unhook(target);
}

inline void Shutdown() noexcept {
    titanox_shutdown();
}

inline titanox_error_t LastError() noexcept {
    return titanox_last_error();
}

// Hardware breakpoint comparator count (backwards-compatible with Sx::Hook).
inline int MaxHooks() noexcept {
    return titanox_hw_slots();
}

inline int HwSlots() noexcept {
    return titanox_hw_slots();
}

// Maximum combined hooks supported across HW + PAGE engines (256).
inline size_t MaxTotalHooks() noexcept {
    return titanox_max_hooks();
}

inline int ActiveHookCount() noexcept {
    return titanox_active_hooks();
}

inline int ActiveHwHookCount() noexcept {
    return titanox_active_hw_hooks();
}

inline uint64_t ArmOrigToken(void *target) noexcept {
    return titanox_orig_arm_token(target);
}

inline void DisarmOrigToken(uint64_t token) noexcept {
    titanox_orig_disarm_token(token);
}

inline bool ArmOrig(void *target) noexcept {
    return titanox_orig_arm(target);
}

inline void DisarmOrig(void *target) noexcept {
    titanox_orig_disarm(target);
}

inline uintptr_t StripPac(uintptr_t addr) noexcept {
    return titanox_strip_pac(addr);
}

inline void *SignFunctionPtr(void *ptr) noexcept {
    return titanox_sign_fptr(ptr);
}

inline titanox_stats_t Stats() noexcept {
    return titanox_stats();
}

// Token-based RAII guard for per-thread single-step pass-through.
// Arms a uniquely tokenized frame in the constructor and disarms ONLY that
// exact token in the destructor. If Phase 1 already consumed the frame,
// DisarmOrigToken is a guaranteed no-op (never popping an outer same-target
// frame); if a C++ exception unwinds or a PAGE-engine RX window skipped the
// fault, the destructor guarantees zero arm_stack leaks.
class OrigGuard {
public:
    explicit OrigGuard(void *target) noexcept
        : m_token(target != nullptr ? titanox_orig_arm_token(target) : 0u) {}

    ~OrigGuard() noexcept {
        if (m_token != 0u) {
            titanox_orig_disarm_token(m_token);
        }
    }

    OrigGuard(const OrigGuard &) = delete;
    OrigGuard &operator=(const OrigGuard &) = delete;

    OrigGuard(OrigGuard &&other) noexcept
        : m_token(other.m_token) {
        other.m_token = 0u;
    }

    OrigGuard &operator=(OrigGuard &&other) noexcept {
        if (this != &other) {
            if (m_token != 0u) {
                titanox_orig_disarm_token(m_token);
            }
            m_token = other.m_token;
            other.m_token = 0u;
        }
        return *this;
    }

    bool Armed() const noexcept { return m_token != 0u; }

    uint64_t Token() const noexcept { return m_token; }

    void Release() noexcept { m_token = 0u; }

private:
    uint64_t m_token = 0u;
};

namespace detail {

template <typename Declared, typename T>
constexpr decltype(auto) ForwardArg(T &arg) noexcept {
    if constexpr (std::is_lvalue_reference_v<Declared>) {
        return arg;
    } else if constexpr (std::is_rvalue_reference_v<Declared>) {
        return std::move(arg);
    } else if constexpr (std::is_move_constructible_v<Declared>) {
        return std::move(arg);
    } else {
        return arg;
    }
}

} // namespace detail

// Typed original-function callable for C++ detours.
// Arguments are evaluated by the caller BEFORE entering operator(), so
// OrigGuard arms immediately prior to the indirect call with zero intervening
// user code, full ARM64 ABI register preservation, PAC signing on arm64e,
// and leak-free cleanup on exceptions or PAGE RX-window bypasses.
template <typename F>
struct OrigFn;

template <typename R, typename... Args>
struct OrigFn<R(Args...)> {
    void *Target = nullptr;

    R operator()(Args... args) const {
        if (!Target) {
            if constexpr (std::is_void_v<R>) {
                return;
            } else if constexpr (std::is_default_constructible_v<R>) {
                return R{};
            } else {
                std::abort();
            }
        }
        void *const signedTarget = titanox_sign_fptr(Target);
        const auto fn = reinterpret_cast<R (*)(Args...)>(
            reinterpret_cast<uintptr_t>(signedTarget));
        OrigGuard guard(Target);
        return fn(detail::ForwardArg<Args>(args)...);
    }

    explicit operator bool() const noexcept { return Target != nullptr; }
};

// C-variadic specialization (e.g. OrigFn<int(const char*, ...)>).
template <typename R, typename... Args>
struct OrigFn<R(Args..., ...)> {
    void *Target = nullptr;

    template <typename... VarArgs>
    R operator()(Args... args, VarArgs &&...varArgs) const {
        if (!Target) {
            if constexpr (std::is_void_v<R>) {
                return;
            } else if constexpr (std::is_default_constructible_v<R>) {
                return R{};
            } else {
                std::abort();
            }
        }
        void *const signedTarget = titanox_sign_fptr(Target);
        const auto fn = reinterpret_cast<R (*)(Args..., ...)>(
            reinterpret_cast<uintptr_t>(signedTarget));
        OrigGuard guard(Target);
        return fn(detail::ForwardArg<Args>(args)...,
                  std::forward<VarArgs>(varArgs)...);
    }

    explicit operator bool() const noexcept { return Target != nullptr; }
};

} // namespace titanox

#endif /* __cplusplus */

#endif /* TITANOX_HOOK_H */
