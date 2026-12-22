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

// C macro form:
//   RET    : return type (use TITANOX_CALL_ORIG_VOID for void)
//   SIG    : parenthesized parameter type list, e.g. (int, int)
//   TARGET : void* address of the hooked function
//   ...    : arguments to forward
//
// Note: In C++, prefer titanox::OrigFn<RET SIG> (defined in titanox_hook.h),
// which evaluates arguments BEFORE arming the single-step.
#define TITANOX_CALL_ORIG(RET, SIG, TARGET, ...)                               \
    ( titanox_orig_arm((void *)(TARGET)),                                      \
      ((RET (*) SIG)(TARGET))(__VA_ARGS__) )

#define TITANOX_CALL_ORIG_VOID(SIG, TARGET, ...)                               \
    do {                                                                       \
        titanox_orig_arm((void *)(TARGET));                                    \
        ((void (*) SIG)(TARGET))(__VA_ARGS__);                                 \
    } while (0)

#ifdef __cplusplus
}
#endif

#endif /* TITANOX_ORIG_H */
