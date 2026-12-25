// Titanox ARM64 Hardware-Breakpoint & NX Page-Fault Hooking Engine
// Original breakpoint engine: Saagar Jha / Euclid Jan G. / Titanox
// Audited, hardened, and optimized for SxIL2CPP_v2 (non-jailbroken iOS arm64/arm64e).

#ifndef TITANOX_HOOK_CORE_H
#define TITANOX_HOOK_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(__has_feature)
#if __has_feature(ptrauth_calls)
#include <ptrauth.h>
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

// ---------------------------------------------------------------------------
// Capacity constants
// ---------------------------------------------------------------------------
#define TITANOX_MAX_HOOKS 256

// ---------------------------------------------------------------------------
// Engine selection
// ---------------------------------------------------------------------------
// TITANOX_ENGINE_HW   : ARM64 hardware breakpoint registers (BVR/BCR).
//                       Fast, zero code modification, zero entitlements,
//                       capped by CPU breakpoint comparators (typically 6).
// TITANOX_ENGINE_PAGE : vm_protect strips VM_PROT_EXECUTE from the target page
//                       so execution faults with EXC_BAD_ACCESS. Hook targets
//                       are redirected; non-hook instructions on the same page
//                       are single-stepped. Consumes zero HW slots (up to
//                       TITANOX_MAX_HOOKS = 256 combined hooks), zero
//                       entitlements. Intended for COLD pages only: neighbor
//                       instructions incur Mach exception + TLB shootdown
//                       overhead and briefly expose a process-wide RX window
//                       while stepping.
typedef enum {
    TITANOX_ENGINE_HW   = 0,
    TITANOX_ENGINE_PAGE = 1,
} titanox_engine_t;

// ---------------------------------------------------------------------------
// Structured error codes (retrieved via titanox_last_error())
// ---------------------------------------------------------------------------
typedef enum {
    TITANOX_OK = 0,
    TITANOX_ERR_INVALID_ARG,
    TITANOX_ERR_ALREADY_HOOKED,
    TITANOX_ERR_HW_LIMIT,
    TITANOX_ERR_TABLE_FULL,
    TITANOX_ERR_SELF_PAGE,
    TITANOX_ERR_LLSC_PROLOGUE,
    TITANOX_ERR_UNSUPPORTED,
    TITANOX_ERR_BACKEND,
} titanox_error_t;

// ---------------------------------------------------------------------------
// ARM64e Pointer Authentication (PAC) helpers
// ---------------------------------------------------------------------------
static inline uintptr_t titanox_strip_pac(uintptr_t addr) {
#if defined(TITANOX_TEST_PAC_MOCK)
    /* Test-only simulated PAC tag in bits [55:48] (64-bit host only). */
    return addr & (uintptr_t)~((uint64_t)0x00FF000000000000ULL);
#elif defined(__has_feature)
#if __has_feature(ptrauth_calls)
    if (addr == 0u) return 0u;
    return (uintptr_t)ptrauth_strip((void *)addr, ptrauth_key_function_pointer);
#else
    return addr;
#endif
#else
    return addr;
#endif
}

static inline void *titanox_sign_fptr(void *ptr) {
    if (!ptr) return NULL;
#if defined(TITANOX_TEST_PAC_MOCK)
    uintptr_t stripped = titanox_strip_pac((uintptr_t)ptr);
    return (void *)(stripped | (uintptr_t)0x00A5000000000000ULL);
#elif defined(__has_feature)
#if __has_feature(ptrauth_calls)
    void *stripped = ptrauth_strip(ptr, ptrauth_key_function_pointer);
    return ptrauth_sign_unauthenticated(stripped, ptrauth_key_function_pointer, 0);
#else
    return ptr;
#endif
#else
    return ptr;
#endif
}

// ---------------------------------------------------------------------------
// Core C API
// ---------------------------------------------------------------------------

// Install a single hook on `target` redirecting to `replacement`.
// Returns true on success; sets thread-local error queryable via
// titanox_last_error(). Rejects NULL, unaligned, out-of-range, duplicate,
// LL/SC-prologue, self-page (PAGE engine), or full-table/HW-limit requests.
bool titanox_hook(void *target, void *replacement, titanox_engine_t engine);

// Convenience install that publishes `titanox_sign_fptr(target)` into
// `*out_orig` with release semantics BEFORE activating the hook across threads
// (eliminating the activation race where concurrent callers enter the detour
// with `*out_orig == NULL`), clearing `*out_orig = NULL` on failure.
static inline bool titanox_hook_install(void *target,
                                        void *detour,
                                        void **out_orig,
                                        titanox_engine_t engine) {
    void *signed_target = target ? titanox_sign_fptr(target) : NULL;
    if (out_orig) {
#if defined(__clang__) || defined(__GNUC__)
        __atomic_store_n(out_orig, signed_target, __ATOMIC_RELEASE);
#else
        *(void *volatile *)out_orig = signed_target;
#endif
    }
    if (!titanox_hook(target, detour, engine)) {
        if (out_orig) {
#if defined(__clang__) || defined(__GNUC__)
            __atomic_store_n(out_orig, NULL, __ATOMIC_RELEASE);
#else
            *(void *volatile *)out_orig = NULL;
#endif
        }
        return false;
    }
    return true;
}

// Remove a hook previously installed with titanox_hook / titanox_hook_batch.
bool titanox_unhook(void *target);

// Batched HW-engine install/remove performing a single thread-state sweep.
bool titanox_hook_batch(void *targets[], void *replacements[], int count);
bool titanox_unhook_batch(void *targets[], int count);

// Shut down the Titanox runtime cleanly: unhooks all active hooks, restores
// saved task exception ports, destroys the server receive right, joins the
// exception handler thread, and releases TLS/internal state.
void titanox_shutdown(void);

// Thread-local last error set by titanox_hook / titanox_unhook / batch APIs.
titanox_error_t titanox_last_error(void);

// Number of hardware breakpoint comparators exposed by this CPU (typically 6
// on Apple Silicon, clamped to [1, 16]; 0 on unsupported platforms).
// Does NOT spawn the exception thread.
int titanox_hw_slots(void);

// Maximum combined hooks supported across HW + PAGE engines (TITANOX_MAX_HOOKS).
size_t titanox_max_hooks(void);

// Total active hooks (HW + PAGE engines combined).
int titanox_active_hooks(void);

// Active hooks using the hardware breakpoint engine.
int titanox_active_hw_hooks(void);

// ---------------------------------------------------------------------------
// Optional legacy unprefixed batch aliases (opt-in to avoid symbol collisions)
// ---------------------------------------------------------------------------
#ifdef TITANOX_LEGACY_API
static inline bool hook(void *o[], void *n[], int c) {
    return titanox_hook_batch(o, n, c);
}
static inline bool unhook(void *o[], int c) {
    return titanox_unhook_batch(o, c);
}
#endif

// ---------------------------------------------------------------------------
// Per-thread single-step orig-call support
// ---------------------------------------------------------------------------

// Arm a one-shot single-step pass-through for `target` on the CURRENT thread,
// returning a unique non-zero token (0 if invalid, not hooked, or stack full).
// Passing the token to titanox_orig_disarm_token() removes ONLY that exact
// frame and is a guaranteed no-op if the exception handler already consumed it
// (safe even under nested same-target calls).
uint64_t titanox_orig_arm_token(void *target);

// Cancel the specific armed frame identified by `token` on the CURRENT thread.
// Safe no-op if `token == 0` or the frame was already consumed by Phase 1.
void titanox_orig_disarm_token(uint64_t token);

// Convenience boolean wrapper around titanox_orig_arm_token().
bool titanox_orig_arm(void *target);

// Cancel the most recent pending arm frame for `target` on the CURRENT thread.
// Safe no-op if the frame was already consumed by the exception handler.
void titanox_orig_disarm(void *target);

// ---------------------------------------------------------------------------
// Lock-free runtime diagnostics (safe to read from any thread / watchdog)
// ---------------------------------------------------------------------------
typedef struct {
    uint64_t exceptions_handled;   // total Mach exceptions processed
    uint64_t stray_breakpoints;    // stale SS / BVR / tombstone faults cleared
    uint64_t foreign_breakpoints;  // non-Titanox exceptions forwarded / passed on
    uint64_t last_foreign_pc;      // PC of most recent foreign exception
    uint64_t handler_busy_ms;      // elapsed ms inside current exception, 0 if idle
} titanox_stats_t;

titanox_stats_t titanox_stats(void);

#ifdef __cplusplus
}
#endif

#endif /* TITANOX_HOOK_CORE_H */
