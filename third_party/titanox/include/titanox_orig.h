// Titanox: orig-call helpers for breakpoint / page-fault hooks.
//
// Because neither engine overwrites the original instructions, calling the
// original function simply arms a per-thread one-shot single-step pass-through
// and branches to the original address. No executable memory allocation or JIT
// entitlements are required.

#ifndef TITANOX_ORIG_H
#define TITANOX_ORIG_H

#include "hook.h"

#ifdef __cplusplus
extern "C" {
#endif

// Helper for ISO C (non-GNU) non-void macro path: evaluates target once,
// arms pass-through, and returns PAC-signed address as uintptr_t.
static inline uintptr_t titanox_orig_arm_and_sign_(void *target) {
    (void)titanox_orig_arm(target);
    return (uintptr_t)titanox_sign_fptr(target);
}

#ifdef __cplusplus
}
#endif

// C macro forms:
//   RET    : return type (use TITANOX_CALL_ORIG_VOID / _VOID0 for void)
//   SIG    : parenthesized parameter type list, e.g. (int, int)
//   TARGET : function/void* address of the hooked function (evaluated ONCE)
//   ...    : 1+ arguments to forward (use TITANOX_CALL_ORIG0 / _VOID0 for 0 args)
//
// Note: In C++, prefer titanox::OrigFn<RET SIG> (defined in titanox_hook.h),
// which evaluates arguments BEFORE arming and disarms via RAII OrigGuard.

#if defined(__GNUC__) || defined(__clang__)

#define TITANOX_CALL_ORIG(RET, SIG, TARGET, ...)                               \
    __extension__ ({                                                           \
        void *const _titanox_t = (void *)(uintptr_t)(TARGET);                  \
        const uint64_t _titanox_tok = titanox_orig_arm_token(_titanox_t);      \
        RET _titanox_r = ((RET (*) SIG)(uintptr_t)titanox_sign_fptr(           \
            _titanox_t))(__VA_ARGS__);                                         \
        if (_titanox_tok != 0u) {                                              \
            titanox_orig_disarm_token(_titanox_tok);                           \
        }                                                                      \
        _titanox_r;                                                            \
    })

#define TITANOX_CALL_ORIG0(RET, TARGET)                                        \
    __extension__ ({                                                           \
        void *const _titanox_t = (void *)(uintptr_t)(TARGET);                  \
        const uint64_t _titanox_tok = titanox_orig_arm_token(_titanox_t);      \
        RET _titanox_r = ((RET (*)(void))(uintptr_t)titanox_sign_fptr(         \
            _titanox_t))();                                                    \
        if (_titanox_tok != 0u) {                                              \
            titanox_orig_disarm_token(_titanox_tok);                           \
        }                                                                      \
        _titanox_r;                                                            \
    })

#else /* Strict ISO C / MSVC */

#define TITANOX_CALL_ORIG(RET, SIG, TARGET, ...)                               \
    (((RET (*) SIG)titanox_orig_arm_and_sign_(                                 \
        (void *)(uintptr_t)(TARGET)))(__VA_ARGS__))

#define TITANOX_CALL_ORIG0(RET, TARGET)                                        \
    (((RET (*)(void))titanox_orig_arm_and_sign_(                               \
        (void *)(uintptr_t)(TARGET)))())

#endif

#define TITANOX_CALL_ORIG_VOID(SIG, TARGET, ...)                               \
    do {                                                                       \
        void *const _titanox_t = (void *)(uintptr_t)(TARGET);                  \
        const uint64_t _titanox_tok = titanox_orig_arm_token(_titanox_t);      \
        ((void (*) SIG)(uintptr_t)titanox_sign_fptr(_titanox_t))(__VA_ARGS__); \
        if (_titanox_tok != 0u) {                                              \
            titanox_orig_disarm_token(_titanox_tok);                           \
        }                                                                      \
    } while (0)

#define TITANOX_CALL_ORIG_VOID0(TARGET)                                        \
    do {                                                                       \
        void *const _titanox_t = (void *)(uintptr_t)(TARGET);                  \
        const uint64_t _titanox_tok = titanox_orig_arm_token(_titanox_t);      \
        ((void (*)(void))(uintptr_t)titanox_sign_fptr(_titanox_t))();          \
        if (_titanox_tok != 0u) {                                              \
            titanox_orig_disarm_token(_titanox_tok);                           \
        }                                                                      \
    } while (0)

#endif /* TITANOX_ORIG_H */
