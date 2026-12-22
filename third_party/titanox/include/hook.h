// Titanox ARM64 Hardware-Breakpoint & NX Page-Fault Hooking Engine
// Original breakpoint engine: Saagar Jha / Euclid Jan G. / Titanox
// Audited, bugfixed, and optimized for SxIL2CPP_v2 (non-jailbroken iOS arm64).

#ifndef TITANOX_HOOK_CORE_H
#define TITANOX_HOOK_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// Engine selection
// ---------------------------------------------------------------------------
// TITANOX_ENGINE_HW   : ARM64 hardware breakpoint registers (BVR/BCR).
//                       Fast, zero code modification, zero entitlements,
//                       capped by CPU breakpoint comparators (usually 6).
// TITANOX_ENGINE_PAGE : vm_protect strips VM_PROT_EXECUTE from the target page
//                       so execution faults with EXC_BAD_ACCESS. Hook targets
//                       are redirected; non-hook instructions on the same page
//                       are single-stepped. Consumes zero HW slots (unlimited
//                       hooks), zero entitlements, heavier on hot pages.
typedef enum {
    TITANOX_ENGINE_HW   = 0,
    TITANOX_ENGINE_PAGE = 1,
} titanox_engine_t;

// ---------------------------------------------------------------------------
// Legacy batch API (HW engine, source-compatible)
// ---------------------------------------------------------------------------
bool hook(void *o[], void *n[], int c);
bool unhook(void *o[], int c);

// ---------------------------------------------------------------------------
// Core C API
// ---------------------------------------------------------------------------

// Install a single hook on `target` redirecting to `replacement`.
// Returns true on success. Rejects NULL, unaligned, duplicate, or full slots.
bool titanox_hook(void *target, void *replacement, titanox_engine_t engine);

// Convenience install that also writes `target` into `*out_orig` (if non-NULL).
// Because Titanox never overwrites target instructions, calling the original
// invokes `target` after arming a one-shot single-step via titanox_orig_arm()
// (or TITANOX_CALL_ORIG / titanox::OrigFn).
static inline bool titanox_hook_install(void *target,
                                        void *detour,
                                        void **out_orig,
                                        titanox_engine_t engine) {
    if (!titanox_hook(target, detour, engine)) {
        return false;
    }
    if (out_orig) {
        *out_orig = target;
    }
    return true;
}

// Remove a hook previously installed with titanox_hook / hook.
bool titanox_unhook(void *target);

// Number of hardware breakpoint comparators exposed by this CPU (typically 6
// on Apple Silicon, clamped to [1, 16]). Does NOT spawn the exception thread.
int titanox_hw_slots(void);

// Total active hooks (HW + PAGE engines combined).
int titanox_active_hooks(void);

// Active hooks using the hardware breakpoint engine.
int titanox_active_hw_hooks(void);

// ---------------------------------------------------------------------------
// Per-thread single-step orig-call support
// ---------------------------------------------------------------------------

// Arm a one-shot single-step pass-through for `target` on the CURRENT thread.
// Supports nested arming (up to 8 frames deep per thread) so argument
// expressions that invoke other hooked functions do not clobber outer frames.
// No-op if `target` is not currently hooked.
void titanox_orig_arm(void *target);

// Cancel the most recent pending titanox_orig_arm(target) on the CURRENT
// thread (e.g., if a caller aborts before invoking the original function).
void titanox_orig_disarm(void *target);

// ---------------------------------------------------------------------------
// Lock-free runtime diagnostics (safe to read from any thread / watchdog)
// ---------------------------------------------------------------------------
typedef struct {
    uint64_t exceptions_handled;   // total Mach exceptions processed
    uint64_t stray_breakpoints;    // stale SS / BVR cleared and resumed
    uint64_t foreign_breakpoints;  // non-Titanox exceptions passed with KERN_FAILURE
    uint64_t last_foreign_pc;      // PC of most recent foreign exception
    uint64_t handler_busy_ms;      // elapsed ms inside current exception, 0 if idle
} titanox_stats_t;

titanox_stats_t titanox_stats(void);

#ifdef __cplusplus
}
#endif

#endif /* TITANOX_HOOK_CORE_H */
