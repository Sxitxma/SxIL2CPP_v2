// Titanox ARM64 Hardware-Breakpoint & NX Page-Fault Hooking Engine
// Original breakpoint engine: Saagar Jha / Euclid Jan G. / Titanox
// Audited, bugfixed, and optimized for SxIL2CPP_v2 (non-jailbroken iOS arm64).
//
// Everything here is jailed-compatible (zero entitlements, zero executable
// memory allocation, zero code modification):
//   * HW engine: ARM64 hardware breakpoint registers (BVR/BCR) + single-step
//     orig-call via MDSCR_EL1.SS in a Mach EXCEPTION_STATE_IDENTITY handler.
//   * PAGE engine: vm_protect strips VM_PROT_EXECUTE from the target page so
//     instruction fetches fault with EXC_BAD_ACCESS; hook targets redirect and
//     non-hook instructions on the same page single-step through.

#include "../include/hook.h"

#if defined(__APPLE__) && defined(__aarch64__)

#include "mach_excServer.h"

#include <mach/mach.h>
#include <os/lock.h>
#include <pthread.h>
#include <string.h>
#include <sys/sysctl.h>
#include <time.h>
#include <unistd.h>

// ---------------------------------------------------------------------------
// Architecture & table limits
// ---------------------------------------------------------------------------

// MDSCR_EL1.SS (bit 0) enables hardware single-stepping on the next resume.
#ifndef MDSCR_SS
#define MDSCR_SS 0x1u
#endif

// ARM64 DBGBCR_EL1 value: E=1 (bit 0), PMC=0b10 (EL0, bits 2:1), BAS=0b1111
// (bits 8:5), SSC/HMC=0. Low bit (E) toggles enable.
#define BCR_ENABLE 0x1e5u

#define TITANOX_MAX_HOOKS      256
#define TITANOX_MAX_HW_SLOTS   16   // arm_debug_state64_t::__bvr[16] / __bcr[16]
#define TITANOX_STEP_TABLE_SZ  128
#define TITANOX_ARM_STACK_MAX  8

// ---------------------------------------------------------------------------
// Unused MIG entry points (we register EXCEPTION_STATE_IDENTITY exclusively)
// ---------------------------------------------------------------------------
kern_return_t catch_mach_exception_raise(
    mach_port_t exception_port, mach_port_t thread, mach_port_t task,
    exception_type_t exception, mach_exception_data_t code,
    mach_msg_type_number_t codeCnt) {
    (void)exception_port; (void)thread; (void)task;
    (void)exception; (void)code; (void)codeCnt;
    return KERN_FAILURE;
}

kern_return_t catch_mach_exception_raise_state(
    mach_port_t exception_port, exception_type_t exception,
    const mach_exception_data_t code, mach_msg_type_number_t codeCnt,
    int *flavor, const thread_state_t old_state,
    mach_msg_type_number_t old_stateCnt, thread_state_t new_state,
    mach_msg_type_number_t *new_stateCnt) {
    (void)exception_port; (void)exception; (void)code; (void)codeCnt;
    (void)flavor; (void)old_state; (void)old_stateCnt;
    (void)new_state; (void)new_stateCnt;
    return KERN_FAILURE;
}

// ---------------------------------------------------------------------------
// Global state (protected by g_lock unless marked atomic)
// ---------------------------------------------------------------------------
struct titanox_hook_entry {
    uintptr_t        target;     // canonical (PAC-stripped) target address
    void            *replace;    // replacement function pointer (unstripped for PAC)
    titanox_engine_t engine;
    int              hw_index;   // BVR/BCR slot for HW engine, else -1
    uintptr_t        page_base;  // PAGE engine: page start
    size_t           page_len;   // PAGE engine: page length
    bool             active;
};

// Dense hot-path cache for HW hooks (<= 16 entries, fits in 1-2 cache lines).
typedef struct {
    uintptr_t target;
    void     *replace;
    int       hw_index;
} hw_fast_entry_t;

static struct titanox_hook_entry g_hooks[TITANOX_MAX_HOOKS];
static int                       g_hook_count = 0;

static hw_fast_entry_t           g_hw_fast[TITANOX_MAX_HW_SLOTS];
static int                       g_hw_count = 0;

static os_unfair_lock            g_lock = OS_UNFAIR_LOCK_INIT;

static mach_port_t               g_server = MACH_PORT_NULL;
static uint64_t                  g_exc_tid = 0; // exception handler thread ID (never breakpointed)
static int                       g_hw_slots = 0;
static bool                      g_hw_slots_queried = false;
static bool                      g_initialized = false;
static bool                      g_bad_access_claimed = false;

// Lock-free diagnostics (readable from any thread / watchdog).
static uint64_t g_exceptions_handled  = 0;
static uint64_t g_stray_breakpoints   = 0;
static uint64_t g_foreign_breakpoints = 0;
static uint64_t g_last_foreign_pc     = 0;
static uint64_t g_handler_busy_since  = 0;

static inline uint64_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

// ---------------------------------------------------------------------------
// Per-thread single-step & orig-call state (compact array, swap-remove)
// ---------------------------------------------------------------------------
typedef struct {
    uintptr_t        target;
    int              hw_index;
    uintptr_t        page_base;
    size_t           page_len;
    titanox_engine_t engine;
} arm_frame_t;

typedef struct {
    uint64_t         tid;
    // Phase 2: thread is currently single-stepping 1 instruction.
    bool             stepping;
    bool             rearm_hw;   // cleared by titanox_unhook if unhooked mid-step
    bool             rearm_page; // cleared by titanox_unhook if page no longer hooked
    int              step_hw_index;
    uintptr_t        step_page_base;
    size_t           step_page_len;
    titanox_engine_t step_engine;
    // Phase 1: stack of armed orig-calls (supports nested calls in arg expressions).
    int              arm_depth;
    arm_frame_t      arm_stack[TITANOX_ARM_STACK_MAX];
} step_entry_t;

static step_entry_t g_steps[TITANOX_STEP_TABLE_SZ];
static int          g_step_count = 0;

static inline step_entry_t *step_find_locked(uint64_t tid) {
    for (int i = 0; i < g_step_count; i++) {
        if (g_steps[i].tid == tid) return &g_steps[i];
    }
    return NULL;
}

static inline step_entry_t *step_alloc_locked(uint64_t tid) {
    if (g_step_count >= TITANOX_STEP_TABLE_SZ) return NULL;
    step_entry_t *e = &g_steps[g_step_count++];
    memset(e, 0, sizeof(*e));
    e->tid = tid;
    e->step_hw_index = -1;
    return e;
}

static inline void step_remove_locked(step_entry_t *e) {
    int idx = (int)(e - g_steps);
    if (idx < 0 || idx >= g_step_count) return;
    g_step_count--;
    if (idx < g_step_count) {
        g_steps[idx] = g_steps[g_step_count];
    }
    memset(&g_steps[g_step_count], 0, sizeof(step_entry_t));
}

static inline bool page_has_other_stepper_locked(uintptr_t page_base) {
    for (int i = 0; i < g_step_count; i++) {
        if (g_steps[i].stepping &&
            g_steps[i].step_engine == TITANOX_ENGINE_PAGE &&
            g_steps[i].step_page_base == page_base) {
            return true;
        }
    }
    return false;
}

static inline uintptr_t strip_pac(uintptr_t addr) {
#if defined(__arm64e__)
    return (uintptr_t)__builtin_ptrauth_strip((void *)addr, ptrauth_key_asia);
#else
    return addr;
#endif
}

static inline uint64_t thread_id_of(mach_port_t thread) {
    thread_identifier_info_data_t info;
    mach_msg_type_number_t cnt = THREAD_IDENTIFIER_INFO_COUNT;
    if (thread_info(thread, THREAD_IDENTIFIER_INFO, (thread_info_t)&info, &cnt) == KERN_SUCCESS) {
        return info.thread_id;
    }
    return 0;
}

static inline bool is_exec_fault(const mach_exception_data_t code,
                                 mach_msg_type_number_t codeCnt,
                                 uintptr_t pc) {
    // With MACH_EXCEPTION_CODES, EXC_BAD_ACCESS carries:
    //   code[0] = KERN_PROTECTION_FAILURE (2) for NX violation
    //   code[1] = faulting address (FAR_EL1), which equals PC on instruction fetch.
    if (codeCnt < 2) return false;
    if (code[0] != KERN_PROTECTION_FAILURE) return false;
    return strip_pac((uintptr_t)code[1]) == pc;
}

// ---------------------------------------------------------------------------
// Per-thread debug-state & page protection helpers
// ---------------------------------------------------------------------------
static inline bool dbg_get(mach_port_t thread, arm_debug_state64_t *out) {
    mach_msg_type_number_t cnt = ARM_DEBUG_STATE64_COUNT;
    return thread_get_state(thread, ARM_DEBUG_STATE64,
                            (thread_state_t)out, &cnt) == KERN_SUCCESS;
}

static inline bool dbg_set(mach_port_t thread, arm_debug_state64_t *s) {
    return thread_set_state(thread, ARM_DEBUG_STATE64,
                            (thread_state_t)s, ARM_DEBUG_STATE64_COUNT) == KERN_SUCCESS;
}

static void thread_set_step(mach_port_t thread, int hw_index, bool enable_step) {
    arm_debug_state64_t dbg;
    if (!dbg_get(thread, &dbg)) return;
    if (enable_step) {
        if (hw_index >= 0 && hw_index < TITANOX_MAX_HW_SLOTS) {
            dbg.__bcr[hw_index] &= ~1u;
        }
        dbg.__mdscr_el1 |= MDSCR_SS;
    } else {
        if (hw_index >= 0 && hw_index < TITANOX_MAX_HW_SLOTS) {
            dbg.__bcr[hw_index] |= 1u;
        }
        dbg.__mdscr_el1 &= ~MDSCR_SS;
    }
    dbg_set(thread, &dbg);
}

static bool page_set_exec(uintptr_t base, size_t len, bool exec) {
    vm_prot_t prot = exec ? (VM_PROT_READ | VM_PROT_EXECUTE) : VM_PROT_READ;
    return vm_protect(mach_task_self(), (vm_address_t)base, len, FALSE, prot) == KERN_SUCCESS;
}

static void rebuild_hw_fast_locked(void) {
    g_hw_count = 0;
    for (int i = 0; i < g_hook_count; i++) {
        if (g_hooks[i].active &&
            g_hooks[i].engine == TITANOX_ENGINE_HW &&
            g_hooks[i].hw_index >= 0 &&
            g_hooks[i].hw_index < TITANOX_MAX_HW_SLOTS &&
            g_hw_count < TITANOX_MAX_HW_SLOTS) {
            g_hw_fast[g_hw_count].target   = g_hooks[i].target;
            g_hw_fast[g_hw_count].replace  = g_hooks[i].replace;
            g_hw_fast[g_hw_count].hw_index = g_hooks[i].hw_index;
            g_hw_count++;
        }
    }
}

// ---------------------------------------------------------------------------
// Mach exception handler (EXCEPTION_STATE_IDENTITY)
// ---------------------------------------------------------------------------
static kern_return_t handle_state_identity(
    mach_port_t thread,
    exception_type_t exception,
    const mach_exception_data_t code,
    mach_msg_type_number_t codeCnt,
    const int *flavor,
    const thread_state_t old_state,
    mach_msg_type_number_t old_stateCnt,
    thread_state_t new_state,
    mach_msg_type_number_t *new_stateCnt) {

    if (!flavor || *flavor != ARM_THREAD_STATE64 ||
        old_stateCnt < ARM_THREAD_STATE64_COUNT || old_stateCnt > 1296) {
        return KERN_FAILURE;
    }

    const arm_thread_state64_t *old_ts = (const arm_thread_state64_t *)old_state;
    arm_thread_state64_t       *new_ts = (arm_thread_state64_t *)new_state;

    *new_ts = *old_ts;
    *new_stateCnt = old_stateCnt;

    uintptr_t pc = strip_pac((uintptr_t)arm_thread_state64_get_pc(*old_ts));

    os_unfair_lock_lock(&g_lock);

    // --- Fast path: no active step/orig state + HW breakpoint hit -----------
    // Skips thread_info() syscall and step-table scan entirely.
    if (g_step_count == 0 && exception == EXC_BREAKPOINT) {
        for (int i = 0; i < g_hw_count; i++) {
            if (g_hw_fast[i].target == pc) {
                arm_thread_state64_set_pc_fptr(*new_ts, g_hw_fast[i].replace);
                os_unfair_lock_unlock(&g_lock);
                return KERN_SUCCESS;
            }
        }
    }

    // Lazily query thread ID only when needed (active steps or PAGE fallback).
    uint64_t      tid = 0;
    step_entry_t *st  = NULL;
    if (g_step_count > 0) {
        tid = thread_id_of(thread);
        if (tid != 0) {
            st = step_find_locked(tid);
        }
    }

    // --- Phase 2: thread is currently single-stepping 1 instruction ---------
    if (st && st->stepping) {
        int       rearm_idx   = (st->step_engine == TITANOX_ENGINE_HW && st->rearm_hw)
                                ? st->step_hw_index : -1;
        bool      restore_nx  = (st->step_engine == TITANOX_ENGINE_PAGE && st->rearm_page);
        uintptr_t pbase       = st->step_page_base;
        size_t    plen        = st->step_page_len;

        thread_set_step(thread, rearm_idx, /*enable_step=*/false);
        st->stepping = false;

        if (restore_nx && !page_has_other_stepper_locked(pbase)) {
            page_set_exec(pbase, plen, /*exec=*/false);
        }
        if (st->arm_depth == 0) {
            step_remove_locked(st);
        }

        if (exception == EXC_BREAKPOINT) {
            // Normal single-step completion: resume at already-advanced PC.
            os_unfair_lock_unlock(&g_lock);
            return KERN_SUCCESS;
        }

        // The stepped instruction itself raised a non-breakpoint exception
        // (e.g., EXC_BAD_ACCESS on NULL dereference -> IL2CPP NullReferenceException).
        // We cleaned up MDSCR_SS and re-armed the hook; pass the real fault on.
        __atomic_add_fetch(&g_foreign_breakpoints, 1, __ATOMIC_RELAXED);
        __atomic_store_n(&g_last_foreign_pc, (uint64_t)pc, __ATOMIC_RELAXED);
        os_unfair_lock_unlock(&g_lock);
        return KERN_FAILURE;
    }

    // --- Phase 1: orig-call armed on top of this thread's arm stack ---------
    if (st && st->arm_depth > 0) {
        arm_frame_t *top = &st->arm_stack[st->arm_depth - 1];
        bool match_exc =
            (top->engine == TITANOX_ENGINE_HW && exception == EXC_BREAKPOINT) ||
            (top->engine == TITANOX_ENGINE_PAGE && exception == EXC_BAD_ACCESS &&
             is_exec_fault(code, codeCnt, pc));

        if (match_exc && top->target == pc) {
            st->stepping       = true;
            st->step_engine    = top->engine;
            st->step_hw_index  = top->hw_index;
            st->step_page_base = top->page_base;
            st->step_page_len  = top->page_len;
            st->rearm_hw       = (top->engine == TITANOX_ENGINE_HW && top->hw_index >= 0);
            st->rearm_page     = (top->engine == TITANOX_ENGINE_PAGE);
            st->arm_depth--;

            thread_set_step(thread,
                            st->step_engine == TITANOX_ENGINE_HW ? st->step_hw_index : -1,
                            /*enable_step=*/true);
            if (st->step_engine == TITANOX_ENGINE_PAGE) {
                page_set_exec(st->step_page_base, st->step_page_len, /*exec=*/true);
            }
            os_unfair_lock_unlock(&g_lock);
            return KERN_SUCCESS;
        }
    }

    // --- Normal hook entry --------------------------------------------------
    if (exception == EXC_BREAKPOINT) {
        for (int i = 0; i < g_hw_count; i++) {
            if (g_hw_fast[i].target == pc) {
                arm_thread_state64_set_pc_fptr(*new_ts, g_hw_fast[i].replace);
                os_unfair_lock_unlock(&g_lock);
                return KERN_SUCCESS;
            }
        }
    } else if (exception == EXC_BAD_ACCESS && is_exec_fault(code, codeCnt, pc)) {
        // 1) Check if PC is a PAGE-engine hook target.
        for (int i = 0; i < g_hook_count; i++) {
            if (g_hooks[i].active &&
                g_hooks[i].engine == TITANOX_ENGINE_PAGE &&
                g_hooks[i].target == pc) {
                arm_thread_state64_set_pc_fptr(*new_ts, g_hooks[i].replace);
                os_unfair_lock_unlock(&g_lock);
                return KERN_SUCCESS;
            }
        }
        // 2) Legitimate (non-hook) instruction fetch on an NX-stripped page:
        //    temporarily restore execute and single-step one instruction.
        for (int i = 0; i < g_hook_count; i++) {
            if (!g_hooks[i].active || g_hooks[i].engine != TITANOX_ENGINE_PAGE)
                continue;
            if (pc >= g_hooks[i].page_base &&
                pc <  g_hooks[i].page_base + g_hooks[i].page_len) {
                if (tid == 0) {
                    tid = thread_id_of(thread);
                    if (tid != 0) st = step_find_locked(tid);
                }
                step_entry_t *e = st ? st : (tid ? step_alloc_locked(tid) : NULL);
                if (e) {
                    e->stepping       = true;
                    e->rearm_hw       = false;
                    e->rearm_page     = true;
                    e->step_hw_index  = -1;
                    e->step_page_base = g_hooks[i].page_base;
                    e->step_page_len  = g_hooks[i].page_len;
                    e->step_engine    = TITANOX_ENGINE_PAGE;
                    page_set_exec(e->step_page_base, e->step_page_len, /*exec=*/true);
                    thread_set_step(thread, -1, /*enable_step=*/true);
                    os_unfair_lock_unlock(&g_lock);
                    return KERN_SUCCESS;
                }
                break;
            }
        }
    }

    // --- Clear our own stale breakpoints / single-step leftovers ------------
    if (exception == EXC_BREAKPOINT) {
        arm_debug_state64_t dbg;
        if (dbg_get(thread, &dbg)) {
            if (dbg.__mdscr_el1 & MDSCR_SS) {
                dbg.__mdscr_el1 &= ~MDSCR_SS;
                dbg_set(thread, &dbg);
                __atomic_add_fetch(&g_stray_breakpoints, 1, __ATOMIC_RELAXED);
                os_unfair_lock_unlock(&g_lock);
                return KERN_SUCCESS;
            }
            for (int i = 0; i < g_hw_slots && i < TITANOX_MAX_HW_SLOTS; i++) {
                if ((dbg.__bcr[i] & 1u) && strip_pac((uintptr_t)dbg.__bvr[i]) == pc) {
                    dbg.__bcr[i] &= ~1u;
                    dbg_set(thread, &dbg);
                    __atomic_add_fetch(&g_stray_breakpoints, 1, __ATOMIC_RELAXED);
                    os_unfair_lock_unlock(&g_lock);
                    return KERN_SUCCESS;
                }
            }
        }
    }

    // --- Foreign exception: pass through with KERN_FAILURE ------------------
    __atomic_add_fetch(&g_foreign_breakpoints, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&g_last_foreign_pc, (uint64_t)pc, __ATOMIC_RELAXED);
    os_unfair_lock_unlock(&g_lock);
    return KERN_FAILURE;
}

kern_return_t catch_mach_exception_raise_state_identity(
    mach_port_t exception_port, mach_port_t thread, mach_port_t task,
    exception_type_t exception, mach_exception_data_t code,
    mach_msg_type_number_t codeCnt, int *flavor,
    thread_state_t old_state, mach_msg_type_number_t old_stateCnt,
    thread_state_t new_state, mach_msg_type_number_t *new_stateCnt) {
    (void)exception_port;

    __atomic_store_n(&g_handler_busy_since, now_ms(), __ATOMIC_RELAXED);
    kern_return_t result = handle_state_identity(
        thread, exception, code, codeCnt, flavor,
        old_state, old_stateCnt, new_state, new_stateCnt);
    __atomic_store_n(&g_handler_busy_since, 0, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_exceptions_handled, 1, __ATOMIC_RELAXED);

    // mach_msg_server calls mach_msg_destroy() ONLY on non-KERN_SUCCESS replies.
    // On KERN_SUCCESS, we own the transferred send rights for thread and task
    // and must release them to avoid exhausting the task's Mach port urefs.
    if (result == KERN_SUCCESS) {
        if (MACH_PORT_VALID(thread)) mach_port_deallocate(mach_task_self(), thread);
        if (MACH_PORT_VALID(task))   mach_port_deallocate(mach_task_self(), task);
    }
    return result;
}

// ---------------------------------------------------------------------------
// Exception server thread & initialization
// ---------------------------------------------------------------------------
static void *exception_handler(void *unused) {
    (void)unused;
    uint64_t self_tid = 0;
    pthread_threadid_np(NULL, &self_tid);
    __atomic_store_n(&g_exc_tid, self_tid, __ATOMIC_RELEASE);

    for (;;) {
        kern_return_t kr = mach_msg_server(
            mach_exc_server,
            sizeof(union __RequestUnion__catch_mach_exc_subsystem),
            g_server,
            MACH_MSG_OPTION_NONE);
        if (kr == MACH_RCV_INVALID_NAME || kr == MACH_SEND_INVALID_DEST) {
            break;
        }
    }
    return NULL;
}

static int query_hw_slots_locked(void) {
    if (!g_hw_slots_queried) {
        int slots = 0;
        size_t size = sizeof(slots);
        if (sysctlbyname("hw.optional.breakpoint", &slots, &size, NULL, 0) != 0 || slots <= 0) {
            slots = 6;
        }
        if (slots > TITANOX_MAX_HW_SLOTS) {
            slots = TITANOX_MAX_HW_SLOTS;
        }
        g_hw_slots = slots;
        g_hw_slots_queried = true;
    }
    return g_hw_slots;
}

static bool engine_init_locked(void) {
    if (g_initialized) return true;

    query_hw_slots_locked();

    kern_return_t kr = mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &g_server);
    if (kr != KERN_SUCCESS) {
        g_server = MACH_PORT_NULL;
        return false;
    }

    kr = mach_port_insert_right(mach_task_self(), g_server, g_server, MACH_MSG_TYPE_MAKE_SEND);
    if (kr != KERN_SUCCESS) {
        mach_port_mod_refs(mach_task_self(), g_server, MACH_PORT_RIGHT_RECEIVE, -1);
        g_server = MACH_PORT_NULL;
        return false;
    }

    // Start the exception server thread BEFORE registering exception ports so
    // g_exc_tid is known and no breakpoint can fire without a listening thread.
    pthread_t t;
    if (pthread_create(&t, NULL, exception_handler, NULL) != 0) {
        mach_port_deallocate(mach_task_self(), g_server);
        mach_port_mod_refs(mach_task_self(), g_server, MACH_PORT_RIGHT_RECEIVE, -1);
        g_server = MACH_PORT_NULL;
        return false;
    }

    uint64_t tid = 0;
    pthread_threadid_np(t, &tid);
    __atomic_store_n(&g_exc_tid, tid, __ATOMIC_RELEASE);
    pthread_detach(t);

    exception_behavior_t behavior =
        (exception_behavior_t)(EXCEPTION_STATE_IDENTITY | MACH_EXCEPTION_CODES);
    kr = task_set_exception_ports(
        mach_task_self(), EXC_MASK_BREAKPOINT, g_server, behavior, ARM_THREAD_STATE64);
    if (kr != KERN_SUCCESS) {
        mach_port_deallocate(mach_task_self(), g_server);
        mach_port_mod_refs(mach_task_self(), g_server, MACH_PORT_RIGHT_RECEIVE, -1);
        g_server = MACH_PORT_NULL;
        return false;
    }

    g_initialized = true;
    return true;
}

static bool claim_bad_access_locked(void) {
    if (g_bad_access_claimed) return true;
    exception_behavior_t behavior =
        (exception_behavior_t)(EXCEPTION_STATE_IDENTITY | MACH_EXCEPTION_CODES);
    if (task_set_exception_ports(
            mach_task_self(), EXC_MASK_BAD_ACCESS, g_server, behavior, ARM_THREAD_STATE64)
        == KERN_SUCCESS) {
        g_bad_access_claimed = true;
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// HW breakpoint register programming (all threads except exception server)
// ---------------------------------------------------------------------------
static void program_hw_all_threads_locked(void) {
    arm_debug_state64_t base_state;
    memset(&base_state, 0, sizeof(base_state));

    for (int i = 0; i < g_hw_count; i++) {
        int slot = g_hw_fast[i].hw_index;
        if (slot >= 0 && slot < TITANOX_MAX_HW_SLOTS) {
            base_state.__bvr[slot] = g_hw_fast[i].target;
            base_state.__bcr[slot] = BCR_ENABLE;
        }
    }

    // Template for newly spawned threads (never has MDSCR_SS set).
    task_set_state(mach_task_self(), ARM_DEBUG_STATE64,
                   (thread_state_t)&base_state, ARM_DEBUG_STATE64_COUNT);

    thread_act_array_t threads = NULL;
    mach_msg_type_number_t n = 0;
    if (task_threads(mach_task_self(), &threads, &n) != KERN_SUCCESS) return;

    uint64_t exc_tid = __atomic_load_n(&g_exc_tid, __ATOMIC_ACQUIRE);

    for (unsigned i = 0; i < n; i++) {
        uint64_t tid = thread_id_of(threads[i]);
        // Never arm breakpoints on our own Mach exception server thread.
        if (tid != 0 && tid == exc_tid) {
            continue;
        }
        // Preserve active Phase 2 single-step state on threads currently stepping.
        step_entry_t *st = (tid != 0 && g_step_count > 0) ? step_find_locked(tid) : NULL;
        if (st && st->stepping) {
            arm_debug_state64_t tstate = base_state;
            tstate.__mdscr_el1 |= MDSCR_SS;
            if (st->step_engine == TITANOX_ENGINE_HW &&
                st->rearm_hw &&
                st->step_hw_index >= 0 &&
                st->step_hw_index < TITANOX_MAX_HW_SLOTS) {
                tstate.__bcr[st->step_hw_index] &= ~1u;
            }
            thread_set_state(threads[i], ARM_DEBUG_STATE64,
                             (thread_state_t)&tstate, ARM_DEBUG_STATE64_COUNT);
        } else {
            thread_set_state(threads[i], ARM_DEBUG_STATE64,
                             (thread_state_t)&base_state, ARM_DEBUG_STATE64_COUNT);
        }
    }

    for (unsigned i = 0; i < n; i++) {
        mach_port_deallocate(mach_task_self(), threads[i]);
    }
    vm_deallocate(mach_task_self(), (vm_address_t)threads, n * sizeof(*threads));
}

static int alloc_hw_index_locked(void) {
    bool taken[TITANOX_MAX_HW_SLOTS] = { false };
    for (int i = 0; i < g_hw_count; i++) {
        int slot = g_hw_fast[i].hw_index;
        if (slot >= 0 && slot < TITANOX_MAX_HW_SLOTS) {
            taken[slot] = true;
        }
    }
    for (int i = 0; i < g_hw_slots && i < TITANOX_MAX_HW_SLOTS; i++) {
        if (!taken[i]) return i;
    }
    return -1;
}

// ---------------------------------------------------------------------------
// Public C API
// ---------------------------------------------------------------------------
bool titanox_hook(void *target, void *replacement, titanox_engine_t engine) {
    if (!target || !replacement) return false;

    uintptr_t canon_target = strip_pac((uintptr_t)target);
    // ARM64 instructions are strictly 4-byte aligned.
    if ((canon_target & 3u) != 0) return false;

    os_unfair_lock_lock(&g_lock);
    if (!engine_init_locked()) {
        os_unfair_lock_unlock(&g_lock);
        return false;
    }

    if (g_hook_count >= TITANOX_MAX_HOOKS) {
        os_unfair_lock_unlock(&g_lock);
        return false;
    }

    for (int i = 0; i < g_hook_count; i++) {
        if (g_hooks[i].active && g_hooks[i].target == canon_target) {
            os_unfair_lock_unlock(&g_lock);
            return false;
        }
    }

    struct titanox_hook_entry h;
    memset(&h, 0, sizeof(h));
    h.target   = canon_target;
    h.replace  = replacement;
    h.engine   = engine;
    h.hw_index = -1;
    h.active   = true;

    if (engine == TITANOX_ENGINE_HW) {
        if (g_hw_count >= g_hw_slots) {
            os_unfair_lock_unlock(&g_lock);
            return false;
        }
        h.hw_index = alloc_hw_index_locked();
        if (h.hw_index < 0) {
            os_unfair_lock_unlock(&g_lock);
            return false;
        }
        g_hooks[g_hook_count++] = h;
        rebuild_hw_fast_locked();
        program_hw_all_threads_locked();
    } else if (engine == TITANOX_ENGINE_PAGE) {
        if (!claim_bad_access_locked()) {
            os_unfair_lock_unlock(&g_lock);
            return false;
        }
        long ps = sysconf(_SC_PAGESIZE);
        if (ps <= 0) ps = 16384;
        h.page_base = canon_target & ~((uintptr_t)ps - 1u);
        h.page_len  = (size_t)ps;
        if (!page_set_exec(h.page_base, h.page_len, /*exec=*/false)) {
            os_unfair_lock_unlock(&g_lock);
            return false;
        }
        g_hooks[g_hook_count++] = h;
    } else {
        os_unfair_lock_unlock(&g_lock);
        return false;
    }

    os_unfair_lock_unlock(&g_lock);
    return true;
}

bool titanox_unhook(void *target) {
    if (!target) return false;
    uintptr_t canon_target = strip_pac((uintptr_t)target);

    os_unfair_lock_lock(&g_lock);

    int idx = -1;
    for (int i = 0; i < g_hook_count; i++) {
        if (g_hooks[i].active && g_hooks[i].target == canon_target) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        os_unfair_lock_unlock(&g_lock);
        return false;
    }

    titanox_engine_t engine    = g_hooks[idx].engine;
    int              hw_index  = g_hooks[idx].hw_index;
    uintptr_t        page_base = g_hooks[idx].page_base;
    size_t           page_len  = g_hooks[idx].page_len;

    g_hook_count--;
    if (idx < g_hook_count) {
        g_hooks[idx] = g_hooks[g_hook_count];
    }
    memset(&g_hooks[g_hook_count], 0, sizeof(struct titanox_hook_entry));

    bool page_still_needed = false;
    if (engine == TITANOX_ENGINE_PAGE) {
        for (int i = 0; i < g_hook_count; i++) {
            if (g_hooks[i].active &&
                g_hooks[i].engine == TITANOX_ENGINE_PAGE &&
                g_hooks[i].page_base == page_base) {
                page_still_needed = true;
                break;
            }
        }
    }

    // Sanitize any pending armed or in-flight single-step entries for this hook.
    for (int i = g_step_count - 1; i >= 0; i--) {
        step_entry_t *e = &g_steps[i];
        // Purge matching armed frames from arm_stack (preserve order of others).
        int write_pos = 0;
        for (int j = 0; j < e->arm_depth; j++) {
            if (e->arm_stack[j].target != canon_target) {
                if (write_pos != j) e->arm_stack[write_pos] = e->arm_stack[j];
                write_pos++;
            }
        }
        e->arm_depth = write_pos;

        // Prevent Phase 2 completion from re-arming a removed HW slot or NX page.
        if (e->stepping) {
            if (engine == TITANOX_ENGINE_HW &&
                e->step_engine == TITANOX_ENGINE_HW &&
                e->step_hw_index == hw_index) {
                e->rearm_hw = false;
            } else if (engine == TITANOX_ENGINE_PAGE &&
                       !page_still_needed &&
                       e->step_engine == TITANOX_ENGINE_PAGE &&
                       e->step_page_base == page_base) {
                e->rearm_page = false;
            }
        }

        if (!e->stepping && e->arm_depth == 0) {
            step_remove_locked(e);
        }
    }

    if (engine == TITANOX_ENGINE_HW) {
        rebuild_hw_fast_locked();
        program_hw_all_threads_locked();
    } else if (!page_still_needed) {
        page_set_exec(page_base, page_len, /*exec=*/true);
    }

    os_unfair_lock_unlock(&g_lock);
    return true;
}

void titanox_orig_arm(void *target) {
    if (!target) return;
    uintptr_t canon_target = strip_pac((uintptr_t)target);

    uint64_t tid = 0;
    pthread_threadid_np(NULL, &tid);
    if (tid == 0) return;

    os_unfair_lock_lock(&g_lock);

    // Only arm if `target` is actively hooked (prevents leaking step entries).
    const struct titanox_hook_entry *hook_ent = NULL;
    for (int i = 0; i < g_hook_count; i++) {
        if (g_hooks[i].active && g_hooks[i].target == canon_target) {
            hook_ent = &g_hooks[i];
            break;
        }
    }
    if (!hook_ent) {
        os_unfair_lock_unlock(&g_lock);
        return;
    }

    step_entry_t *e = step_find_locked(tid);
    if (!e) e = step_alloc_locked(tid);
    if (e && e->arm_depth < TITANOX_ARM_STACK_MAX) {
        arm_frame_t *f = &e->arm_stack[e->arm_depth++];
        f->target    = canon_target;
        f->engine    = hook_ent->engine;
        f->hw_index  = hook_ent->hw_index;
        f->page_base = hook_ent->page_base;
        f->page_len  = hook_ent->page_len;
    }

    os_unfair_lock_unlock(&g_lock);
}

void titanox_orig_disarm(void *target) {
    if (!target) return;
    uintptr_t canon_target = strip_pac((uintptr_t)target);

    uint64_t tid = 0;
    pthread_threadid_np(NULL, &tid);
    if (tid == 0) return;

    os_unfair_lock_lock(&g_lock);
    step_entry_t *e = step_find_locked(tid);
    if (e) {
        for (int j = e->arm_depth - 1; j >= 0; j--) {
            if (e->arm_stack[j].target == canon_target) {
                for (int k = j; k < e->arm_depth - 1; k++) {
                    e->arm_stack[k] = e->arm_stack[k + 1];
                }
                e->arm_depth--;
                break;
            }
        }
        if (!e->stepping && e->arm_depth == 0) {
            step_remove_locked(e);
        }
    }
    os_unfair_lock_unlock(&g_lock);
}

int titanox_hw_slots(void) {
    os_unfair_lock_lock(&g_lock);
    int s = query_hw_slots_locked();
    os_unfair_lock_unlock(&g_lock);
    return s;
}

int titanox_active_hooks(void) {
    os_unfair_lock_lock(&g_lock);
    int c = g_hook_count;
    os_unfair_lock_unlock(&g_lock);
    return c;
}

int titanox_active_hw_hooks(void) {
    os_unfair_lock_lock(&g_lock);
    int c = g_hw_count;
    os_unfair_lock_unlock(&g_lock);
    return c;
}

titanox_stats_t titanox_stats(void) {
    titanox_stats_t s;
    s.exceptions_handled  = __atomic_load_n(&g_exceptions_handled, __ATOMIC_RELAXED);
    s.stray_breakpoints   = __atomic_load_n(&g_stray_breakpoints, __ATOMIC_RELAXED);
    s.foreign_breakpoints = __atomic_load_n(&g_foreign_breakpoints, __ATOMIC_RELAXED);
    s.last_foreign_pc     = __atomic_load_n(&g_last_foreign_pc, __ATOMIC_RELAXED);
    uint64_t since        = __atomic_load_n(&g_handler_busy_since, __ATOMIC_RELAXED);
    uint64_t now          = since ? now_ms() : 0;
    s.handler_busy_ms     = (since && now >= since) ? (now - since) : 0;
    return s;
}

// ---------------------------------------------------------------------------
// Legacy array API (HW engine)
// ---------------------------------------------------------------------------
bool hook(void *old_arr[], void *new_arr[], int count) {
    if (!old_arr || !new_arr || count <= 0) return false;
    bool ok = true;
    for (int i = 0; i < count; i++) {
        ok &= titanox_hook(old_arr[i], new_arr[i], TITANOX_ENGINE_HW);
    }
    return ok;
}

bool unhook(void *old_arr[], int count) {
    if (!old_arr || count <= 0) return false;
    bool ok = true;
    for (int i = 0; i < count; i++) {
        ok &= titanox_unhook(old_arr[i]);
    }
    return ok;
}

#else /* !(__APPLE__ && __aarch64__) */

// Non-iOS-arm64 stub implementation so accidental compilation on other
// platforms fails gracefully instead of breaking the build.
bool titanox_hook(void *target, void *replacement, titanox_engine_t engine) {
    (void)target; (void)replacement; (void)engine;
    return false;
}
bool titanox_unhook(void *target) { (void)target; return false; }
int  titanox_hw_slots(void) { return 0; }
int  titanox_active_hooks(void) { return 0; }
int  titanox_active_hw_hooks(void) { return 0; }
void titanox_orig_arm(void *target) { (void)target; }
void titanox_orig_disarm(void *target) { (void)target; }
titanox_stats_t titanox_stats(void) {
    titanox_stats_t s = { 0, 0, 0, 0, 0 };
    return s;
}
bool hook(void *o[], void *n[], int c) { (void)o; (void)n; (void)c; return false; }
bool unhook(void *o[], int c) { (void)o; (void)c; return false; }

#endif /* defined(__APPLE__) && defined(__aarch64__) */
