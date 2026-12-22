// Titanox Unified Public Header for SxIL2CPP_v2
// Exposes both the C API (hook.h / titanox_orig.h) and a clean C++ wrapper
// (namespace titanox) for non-jailbroken iOS ARM64 hooking.

#ifndef TITANOX_HOOK_H
#define TITANOX_HOOK_H

#include "hook.h"
#include "titanox_orig.h"

#ifdef __cplusplus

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

inline int MaxHooks() noexcept {
    return titanox_hw_slots();
}

inline int ActiveHookCount() noexcept {
    return titanox_active_hooks();
}

inline int ActiveHwHookCount() noexcept {
    return titanox_active_hw_hooks();
}

inline void ArmOrig(void *target) noexcept {
    titanox_orig_arm(target);
}

inline void DisarmOrig(void *target) noexcept {
    titanox_orig_disarm(target);
}

inline titanox_stats_t Stats() noexcept {
    return titanox_stats();
}

// Typed original-function callable for C++ detours.
// Arguments are evaluated by the caller BEFORE entering operator(), so
// titanox_orig_arm(Target) runs immediately prior to the indirect call with
// zero intervening user code and full ARM64 ABI register preservation.
template <typename F>
struct OrigFn;

template <typename R, typename... Args>
struct OrigFn<R(Args...)> {
    void *Target = nullptr;

    R operator()(Args... args) const {
        titanox_orig_arm(Target);
        return reinterpret_cast<R (*)(Args...)>(Target)(args...);
    }

    explicit operator bool() const noexcept { return Target != nullptr; }
};

} // namespace titanox

#endif /* __cplusplus */

#endif /* TITANOX_HOOK_H */
