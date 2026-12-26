// Titanox ARM64 Hardware-Breakpoint & NX Page-Fault Hooking Engine
// Original breakpoint engine: Saagar Jha / Euclid Jan G. / Titanox
// Audited, hardened, and optimized for SxIL2CPP_v2 (non-jailbroken iOS arm64/arm64e).
//
// Everything here is jailed-compatible (zero entitlements, zero executable
// memory allocation, zero code modification):
//   * HW engine: ARM64 hardware breakpoint registers (BVR/BCR) + single-step
//     orig-call via MDSCR_EL1.SS in a Mach EXCEPTION_STATE_IDENTITY handler.
//   * PAGE engine: vm_protect strips VM_PROT_EXECUTE from the target page so
//     instruction fetches fault with EXC_BAD_ACCESS; hook targets redirect and
//     non-hook instructions on the same page single-step through. Cold pages
//     only (up to TITANOX_MAX_HOOKS = 256 combined hooks).

#include "../include/hook.h"

// ---------------------------------------------------------------------------
// Portable thread-local last error (shared by active, mock, and stub builds)
// ---------------------------------------------------------------------------
#if defined(__cplusplus)
static thread_local titanox_error_t g_last_error = TITANOX_OK;
#elif defined(_MSC_VER)
static __declspec(thread) titanox_error_t g_last_error = TITANOX_OK;
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && !defined(__STDC_NO_THREADS__)
static _Thread_local titanox_error_t g_last_error = TITANOX_OK;
#else
static __thread titanox_error_t g_last_error = TITANOX_OK;
#endif

titanox_error_t titanox_last_error(void) {
    return g_last_error;
}

size_t titanox_max_hooks(void) {
    return (size_t)TITANOX_MAX_HOOKS;
}

#if (defined(__APPLE__) && defined(__aarch64__)) || defined(TITANOX_TEST_HOST_MOCK)

#if !defined(TITANOX_TEST_HOST_MOCK)

#include "mach_excServer.h"

#include <mach/arm/exception.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <os/lock.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>

#if defined(__has_feature)
#if __has_feature(ptrauth_calls)
#include <ptrauth.h>
#endif
#endif

#ifndef MACH_VM_MAX_ADDRESS
#define MACH_VM_MAX_ADDRESS ((uint64_t)0x0000007000000000ULL)
#endif

#ifndef MAX_TRAILER_SIZE
#define MAX_TRAILER_SIZE sizeof(mach_msg_max_trailer_t)
#endif

#ifndef EXC_ARM_BREAKPOINT
#define EXC_ARM_BREAKPOINT 1
#endif

#ifndef EXC_ARM_DA_DEBUG
#define EXC_ARM_DA_DEBUG 0x102
#endif

#ifndef TITANOX_MIG_HIDDEN
#define TITANOX_MIG_HIDDEN __attribute__((visibility("hidden")))
#endif

#else /* TITANOX_TEST_HOST_MOCK */

#include <stdlib.h>
#include <string.h>

#ifndef TITANOX_MIG_HIDDEN
#define TITANOX_MIG_HIDDEN
#endif

#endif /* !TITANOX_TEST_HOST_MOCK */

// ---------------------------------------------------------------------------
// Portable atomics & cache-line alignment
// ---------------------------------------------------------------------------
#if defined(__cplusplus)
#include <atomic>
typedef std::atomic<uint64_t> titanox_atomic_u64_t;
#define TITANOX_MO_RELAXED std::memory_order_relaxed
#define TITANOX_MO_ACQUIRE std::memory_order_acquire
#define TITANOX_MO_RELEASE std::memory_order_release
static inline uint64_t titanox_atomic_load_u64(const titanox_atomic_u64_t *p,
                                               std::memory_order order) {
    return p->load(order);
}
static inline void titanox_atomic_store_u64(titanox_atomic_u64_t *p,
                                            uint64_t v,
                                            std::memory_order order) {
    p->store(v, order);
}
static inline uint64_t titanox_atomic_inc_u64(titanox_atomic_u64_t *p) {
    return p->fetch_add(1u, std::memory_order_relaxed) + 1u;
}
#if defined(__GNUC__) || defined(__clang__)
#define TITANOX_CACHELINE_ALIGN __attribute__((aligned(64)))
#elif defined(_MSC_VER)
#define TITANOX_CACHELINE_ALIGN __declspec(align(64))
#else
#define TITANOX_CACHELINE_ALIGN alignas(64)
#endif
#elif defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
typedef volatile long long titanox_atomic_u64_t;
#define TITANOX_MO_RELAXED 0
#define TITANOX_MO_ACQUIRE 1
#define TITANOX_MO_RELEASE 2
static inline uint64_t titanox_atomic_load_u64(const titanox_atomic_u64_t *p, int order) {
    (void)order;
    return (uint64_t)_InterlockedOr64((volatile long long *)p, 0);
}
static inline void titanox_atomic_store_u64(titanox_atomic_u64_t *p, uint64_t v, int order) {
    (void)order;
    (void)_InterlockedExchange64(p, (long long)v);
}
static inline uint64_t titanox_atomic_inc_u64(titanox_atomic_u64_t *p) {
    return (uint64_t)_InterlockedIncrement64(p);
}
#define TITANOX_CACHELINE_ALIGN __declspec(align(64))
#else
#include <stdatomic.h>
typedef _Atomic uint64_t titanox_atomic_u64_t;
#define TITANOX_MO_RELAXED memory_order_relaxed
#define TITANOX_MO_ACQUIRE memory_order_acquire
#define TITANOX_MO_RELEASE memory_order_release
static inline uint64_t titanox_atomic_load_u64(const titanox_atomic_u64_t *p,
                                               memory_order order) {
    return atomic_load_explicit((titanox_atomic_u64_t *)p, order);
}
static inline void titanox_atomic_store_u64(titanox_atomic_u64_t *p,
                                            uint64_t v,
                                            memory_order order) {
    atomic_store_explicit(p, v, order);
}
static inline uint64_t titanox_atomic_inc_u64(titanox_atomic_u64_t *p) {
    return atomic_fetch_add_explicit(p, (uint64_t)1u, memory_order_relaxed) + 1u;
}
#if defined(__GNUC__) || defined(__clang__)
#define TITANOX_CACHELINE_ALIGN __attribute__((aligned(64)))
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define TITANOX_CACHELINE_ALIGN _Alignas(64)
#else
#define TITANOX_CACHELINE_ALIGN
#endif
#endif

// ---------------------------------------------------------------------------
// Architecture & table limits
// ---------------------------------------------------------------------------

// MDSCR_EL1.SS (bit 0) enables hardware single-stepping on the next resume.
#ifndef MDSCR_SS
#define MDSCR_SS 0x1u
#endif

// ARM64 DBGBCR_EL1 value: E=1 (bit 0), PMC=0b10 (EL0, bits 2:1), BAS=0b1111
// (bits 8:5), SSC/HMC=0. Full value must be written on re-arm (never |= 1).
#define BCR_ENABLE 0x1e5u

#define TITANOX_MAX_HW_SLOTS    16   // arm_debug_state64_t::__bvr[16] / __bcr[16]
#define TITANOX_STEP_TABLE_INIT 128
#define TITANOX_STEP_TABLE_MAX  4096
#define TITANOX_ARM_STACK_MAX   8
#define TITANOX_TOMBSTONE_MAX   64

// ---------------------------------------------------------------------------
// ARMv8-A instruction classification helpers
// ---------------------------------------------------------------------------

// BRK #imm16: 1101 0100 001 imm16 00000
static inline bool is_arm64_brk(uint32_t insn) {
    return (insn & 0xFFE0001Fu) == 0xD4200000u;
}

// Load-Exclusive (LL/SC):
//   Single (LDXRB/LDAXRB/LDXRH/LDAXRH/LDXR/LDAXR):
//     size 001000 o2=0 L=1 o1=0 Rs=11111 o0 Rt2=11111 Rn Rt
//     -> (insn & 0x3FFF7C00u) == 0x085F7C00u
//   Pair (LDXP/LDAXP, 32-bit W or 64-bit X, size[1]=1):
//     1 x 001000 o2=0 L=1 o1=1 Rs=11111 o0 Rt2 Rn Rt
//     -> (insn & 0xBFFF0000u) == 0x887F0000u
//   Excludes non-exclusive LDAR/LDARB/LDARH (o2=1) and STXR/STLXR (L=0).
static inline bool is_arm64_llsc_load(uint32_t insn) {
    return ((insn & 0x3FFF7C00u) == 0x085F7C00u) ||
           ((insn & 0xBFFF0000u) == 0x887F0000u);
}

static bool safe_read_insn(uintptr_t addr, uint32_t *out_insn) {
    if (addr == 0u || (addr & 3u) != 0u || !out_insn) {
        return false;
    }
    uint32_t insn = 0u;
    vm_size_t out_size = 0u;
    kern_return_t kr = vm_read_overwrite(
        mach_task_self(),
        (vm_address_t)addr,
        (vm_size_t)sizeof(insn),
        (vm_address_t)(uintptr_t)&insn,
        &out_size);
    if (kr != KERN_SUCCESS || out_size != (vm_size_t)sizeof(insn)) {
        return false;
    }
    *out_insn = insn;
    return true;
}

// ---------------------------------------------------------------------------
// Unused MIG entry points (we register EXCEPTION_STATE_IDENTITY exclusively)
// ---------------------------------------------------------------------------
TITANOX_MIG_HIDDEN kern_return_t titanox_catch_mach_exception_raise(
    mach_port_t exception_port, mach_port_t thread, mach_port_t task,
    exception_type_t exception, mach_exception_data_t code,
    mach_msg_type_number_t codeCnt) {
    (void)exception_port; (void)thread; (void)task;
    (void)exception; (void)code; (void)codeCnt;
    return KERN_FAILURE;
}

TITANOX_MIG_HIDDEN kern_return_t titanox_catch_mach_exception_raise_state(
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
// Global state (cache-line separated: hot read-mostly HW table, lock, stats)
// ---------------------------------------------------------------------------
struct titanox_hook_entry {
    uintptr_t        target;         // canonical (PAC-stripped) target address
    void            *replace;        // PAC-signed replacement function pointer
    titanox_engine_t engine;
    int              hw_index;       // BVR/BCR slot for HW engine, else -1
    uintptr_t        page_base;      // PAGE engine: page start
    size_t           page_len;       // PAGE engine: page length
    vm_prot_t        page_orig_prot; // PAGE engine: original VM protections
    bool             active;
};

typedef struct {
    uintptr_t target;
    void     *replace;
    int       hw_index;
} hw_fast_entry_t;

// Cache-line aligned hot read-mostly HW dispatch table.
typedef struct {
    hw_fast_entry_t entries[TITANOX_MAX_HW_SLOTS];
    int             count;
} hot_hw_table_t;

TITANOX_CACHELINE_ALIGN static hot_hw_table_t g_hot_hw;

// Lock placed on its own cache line away from g_hot_hw and write-heavy stats.
TITANOX_CACHELINE_ALIGN static os_unfair_lock g_lock = OS_UNFAIR_LOCK_INIT;

// Write-heavy lock-free diagnostics isolated on their own cache line.
typedef struct {
    titanox_atomic_u64_t exceptions_handled;
    titanox_atomic_u64_t stray_breakpoints;
    titanox_atomic_u64_t foreign_breakpoints;
    titanox_atomic_u64_t last_foreign_pc;
    titanox_atomic_u64_t handler_busy_since_ticks;
} aligned_diag_t;

TITANOX_CACHELINE_ALIGN static aligned_diag_t g_diag;

static struct titanox_hook_entry g_hooks[TITANOX_MAX_HOOKS];
static int                       g_hook_count = 0;

static mach_port_t               g_server = MACH_PORT_NULL;
static pthread_t                 g_exc_thread;
static bool                      g_exc_thread_valid = false;
static titanox_atomic_u64_t      g_exc_tid;
static titanox_atomic_u64_t      g_arm_token_seq;
static uint32_t                  g_owned_hw_mask = 0u;
static int                       g_hw_slots = 0;
static bool                      g_hw_slots_queried = false;
static bool                      g_initialized = false;
static bool                      g_bad_access_claimed = false;

static pthread_key_t             g_tls_key;
static bool                      g_tls_key_created = false;

// Saved prior task exception ports for forwarding & clean shutdown restoration.
typedef struct {
    exception_mask_t       masks[EXC_TYPES_COUNT];
    mach_port_t            ports[EXC_TYPES_COUNT];
    exception_behavior_t   behaviors[EXC_TYPES_COUNT];
    thread_state_flavor_t  flavors[EXC_TYPES_COUNT];
    mach_msg_type_number_t count;
    bool                   valid;
} saved_exc_ports_t;

static saved_exc_ports_t g_saved_bkpt_ports;
static saved_exc_ports_t g_saved_bad_access_ports;

// Bounded tombstone rings for recently unhooked HW PCs and PAGE ranges.
typedef struct {
    uintptr_t base;
    size_t    len;
} page_tombstone_t;

static uintptr_t        g_hw_tombstones[TITANOX_TOMBSTONE_MAX];
static uint32_t         g_hw_tombstone_head  = 0u;
static uint32_t         g_hw_tombstone_count = 0u;

static page_tombstone_t g_page_tombstones[TITANOX_TOMBSTONE_MAX];
static uint32_t         g_page_tombstone_head  = 0u;
static uint32_t         g_page_tombstone_count = 0u;

static inline void tombstone_add_hw_locked(uintptr_t pc) {
    g_hw_tombstones[g_hw_tombstone_head] = pc;
    g_hw_tombstone_head = (g_hw_tombstone_head + 1u) % TITANOX_TOMBSTONE_MAX;
    if (g_hw_tombstone_count < TITANOX_TOMBSTONE_MAX) {
        g_hw_tombstone_count++;
    }
}

static inline bool tombstone_has_hw_locked(uintptr_t pc) {
    for (uint32_t i = 0u; i < g_hw_tombstone_count; i++) {
        if (g_hw_tombstones[i] == pc) return true;
    }
    return false;
}

static inline void tombstone_add_page_locked(uintptr_t base, size_t len) {
    g_page_tombstones[g_page_tombstone_head].base = base;
    g_page_tombstones[g_page_tombstone_head].len  = len;
    g_page_tombstone_head = (g_page_tombstone_head + 1u) % TITANOX_TOMBSTONE_MAX;
    if (g_page_tombstone_count < TITANOX_TOMBSTONE_MAX) {
        g_page_tombstone_count++;
    }
}

static inline bool tombstone_has_page_locked(uintptr_t pc) {
    for (uint32_t i = 0u; i < g_page_tombstone_count; i++) {
        uintptr_t base = g_page_tombstones[i].base;
        size_t    len  = g_page_tombstones[i].len;
        if (pc >= base && pc < base + len) return true;
    }
    return false;
}

// Fast monotonic time ticks (zero syscalls on Darwin via mach_approximate_time).
static inline uint64_t now_ticks(void) {
#if defined(TITANOX_TEST_HOST_MOCK)
    return titanox_mock_now_ticks();
#else
    return mach_approximate_time();
#endif
}

#if !defined(TITANOX_TEST_HOST_MOCK)
static mach_timebase_info_data_t g_timebase = { 1u, 1u };
static pthread_once_t            g_timebase_once = PTHREAD_ONCE_INIT;

static void init_timebase_once(void) {
    mach_timebase_info_data_t tb = { 0u, 0u };
    if (mach_timebase_info(&tb) == KERN_SUCCESS && tb.denom != 0u) {
        g_timebase = tb;
    }
}
#endif

static inline uint64_t ticks_to_ms(uint64_t delta_ticks) {
#if defined(TITANOX_TEST_HOST_MOCK)
    return delta_ticks;
#else
    (void)pthread_once(&g_timebase_once, init_timebase_once);
    return (uint64_t)(((__uint128_t)delta_ticks * (__uint128_t)g_timebase.numer) /
                      ((__uint128_t)g_timebase.denom * (__uint128_t)1000000ULL));
#endif
}

// ---------------------------------------------------------------------------
// Per-thread single-step & orig-call state (growable compact swap-remove)
// ---------------------------------------------------------------------------
typedef struct {
    uint64_t         token;
    uintptr_t        target;
    int              hw_index;
    uintptr_t        page_base;
    size_t           page_len;
    vm_prot_t        page_orig_prot;
    titanox_engine_t engine;
} arm_frame_t;

typedef struct {
    uint64_t         tid;
    // Phase 2: thread is currently single-stepping 1 instruction.
    bool             stepping;
    uintptr_t        step_pc;             // exact PC being stepped (BRK & re-hook match)
    // Orthogonal HW & PAGE re-arm state (supports co-located HW + PAGE on same page).
    bool             rearm_hw;
    int              step_hw_index;
    uintptr_t        step_hw_bvr;
    bool             rearm_page;
    uintptr_t        step_page_base;
    size_t           step_page_len;
    vm_prot_t        step_page_orig_prot;
    // Phase 1: stack of armed orig-calls (supports nested calls in arg expressions).
    int              arm_depth;
    arm_frame_t      arm_stack[TITANOX_ARM_STACK_MAX];
} step_entry_t;

static step_entry_t  g_steps_inline[TITANOX_STEP_TABLE_INIT];
static step_entry_t *g_steps         = g_steps_inline;
static int           g_step_count    = 0;
static int           g_step_capacity = TITANOX_STEP_TABLE_INIT;

static inline step_entry_t *step_find_locked(uint64_t tid) {
    for (int i = 0; i < g_step_count; i++) {
        if (g_steps[i].tid == tid) return &g_steps[i];
    }
    return NULL;
}

static bool step_grow_locked(int min_capacity) {
    if (g_step_capacity >= min_capacity) return true;
    int new_cap = g_step_capacity;
    while (new_cap < min_capacity && new_cap < TITANOX_STEP_TABLE_MAX) {
        new_cap *= 2;
    }
    if (new_cap > TITANOX_STEP_TABLE_MAX) {
        new_cap = TITANOX_STEP_TABLE_MAX;
    }
    if (new_cap <= g_step_capacity) {
        return false;
    }

    step_entry_t *new_buf = NULL;
    if (g_steps == g_steps_inline) {
        new_buf = (step_entry_t *)malloc((size_t)new_cap * sizeof(step_entry_t));
        if (!new_buf) return false;
        memcpy(new_buf, g_steps_inline, (size_t)g_step_count * sizeof(step_entry_t));
    } else {
        new_buf = (step_entry_t *)realloc(g_steps, (size_t)new_cap * sizeof(step_entry_t));
        if (!new_buf) return false;
    }
    g_steps = new_buf;
    g_step_capacity = new_cap;
    return true;
}

static inline step_entry_t *step_alloc_locked(uint64_t tid) {
    if (g_step_count >= g_step_capacity) {
        if (!step_grow_locked(g_step_capacity * 2)) {
            return NULL;
        }
    }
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
        if (g_steps[i].stepping && g_steps[i].step_page_base == page_base) {
            return true;
        }
    }
    return false;
}

static inline bool page_has_active_hook_locked(uintptr_t page_base) {
    for (int i = 0; i < g_hook_count; i++) {
        if (g_hooks[i].active &&
            g_hooks[i].engine == TITANOX_ENGINE_PAGE &&
            g_hooks[i].page_base == page_base) {
            return true;
        }
    }
    return false;
}

// Find active PAGE hook covering `pc` (if any).
static inline const struct titanox_hook_entry *find_page_hook_for_pc_locked(uintptr_t pc) {
    for (int i = 0; i < g_hook_count; i++) {
        if (g_hooks[i].active &&
            g_hooks[i].engine == TITANOX_ENGINE_PAGE &&
            pc >= g_hooks[i].page_base &&
            pc <  g_hooks[i].page_base + g_hooks[i].page_len) {
            return &g_hooks[i];
        }
    }
    return NULL;
}

// Find active HW slot whose target equals `pc` (or -1).
static inline int find_hw_slot_for_pc_locked(uintptr_t pc) {
    for (int i = 0; i < g_hot_hw.count; i++) {
        if (g_hot_hw.entries[i].target == pc) {
            return g_hot_hw.entries[i].hw_index;
        }
    }
    return -1;
}

// ---------------------------------------------------------------------------
// Thread ID & FPAC-safe PC extraction helpers
// ---------------------------------------------------------------------------
static inline uint64_t thread_id_of(mach_port_t thread) {
    thread_identifier_info_data_t info;
    mach_msg_type_number_t cnt = THREAD_IDENTIFIER_INFO_COUNT;
    if (thread_info(thread, THREAD_IDENTIFIER_INFO, (thread_info_t)&info, &cnt) == KERN_SUCCESS) {
        return info.thread_id;
    }
    return 0u;
}

static inline uint64_t current_thread_id(void) {
    uint64_t tid = 0u;
    if (pthread_threadid_np((pthread_t)0, &tid) == 0 && tid != 0u) {
        return tid;
    }
    mach_port_t self = mach_thread_self();
    if (MACH_PORT_VALID(self)) {
        tid = thread_id_of(self);
        mach_port_deallocate(mach_task_self(), self);
    }
    return tid;
}

static inline uintptr_t ts_get_pc_stripped(const arm_thread_state64_t *ts) {
#if defined(TITANOX_TEST_HOST_MOCK)
    return titanox_strip_pac((uintptr_t)arm_thread_state64_get_pc(*ts));
#elif defined(__has_feature)
#if __has_feature(ptrauth_calls)
    /* Strip PC using XPACI (never AUTIA!) so FPAC silicon cannot trap inside
     * the exception handler thread when inspecting a corrupted/poisoned PC. */
#ifdef __DARWIN_ARM_THREAD_STATE64_FLAGS_NO_PTRAUTH
    if ((ts->__opaque_flags & __DARWIN_ARM_THREAD_STATE64_FLAGS_NO_PTRAUTH) != 0u) {
        return (uintptr_t)ts->__opaque_pc;
    }
#endif
    return (uintptr_t)ptrauth_strip(ts->__opaque_pc,
                                    ptrauth_key_process_independent_code);
#else
    return (uintptr_t)arm_thread_state64_get_pc(*ts);
#endif
#else
    return (uintptr_t)arm_thread_state64_get_pc(*ts);
#endif
}

static inline bool is_arm_bkpt_exception(exception_type_t exception,
                                         const mach_exception_data_t code,
                                         mach_msg_type_number_t codeCnt) {
    return exception == EXC_BREAKPOINT &&
           code != NULL &&
           codeCnt >= 1u &&
           code[0] == EXC_ARM_BREAKPOINT;
}

static inline bool is_exec_fault(const mach_exception_data_t code,
                                 mach_msg_type_number_t codeCnt,
                                 uintptr_t pc) {
    // With MACH_EXCEPTION_CODES, EXC_BAD_ACCESS carries:
    //   code[0] = KERN_PROTECTION_FAILURE (2) for NX violation
    //   code[1] = faulting address (FAR_EL1), which equals PC on instruction fetch.
    if (!code || codeCnt < 2u) return false;
    if (code[0] != KERN_PROTECTION_FAILURE) return false;
    return titanox_strip_pac((uintptr_t)code[1]) == pc;
}

// ---------------------------------------------------------------------------
// Per-thread debug-state & page protection helpers
// ---------------------------------------------------------------------------
static inline bool dbg_get(mach_port_t thread, arm_debug_state64_t *out) {
    mach_msg_type_number_t cnt = ARM_DEBUG_STATE64_COUNT;
    return thread_get_state(thread, ARM_DEBUG_STATE64,
                            (thread_state_t)out, &cnt) == KERN_SUCCESS;
}

static inline kern_return_t dbg_set_kr(mach_port_t thread, arm_debug_state64_t *s) {
    return thread_set_state(thread, ARM_DEBUG_STATE64,
                            (thread_state_t)s, ARM_DEBUG_STATE64_COUNT);
}

static inline bool dbg_set(mach_port_t thread, arm_debug_state64_t *s) {
    return dbg_set_kr(thread, s) == KERN_SUCCESS;
}

static bool thread_set_step(mach_port_t thread,
                            int hw_index,
                            uintptr_t hw_bvr,
                            bool enable_step) {
    arm_debug_state64_t dbg;
    if (!dbg_get(thread, &dbg)) {
        return false;
    }
    if (enable_step) {
        if (hw_index >= 0 && hw_index < TITANOX_MAX_HW_SLOTS) {
            dbg.__bcr[hw_index] &= ~1u;
        }
        dbg.__mdscr_el1 |= MDSCR_SS;
    } else {
        if (hw_index >= 0 && hw_index < TITANOX_MAX_HW_SLOTS) {
            if (hw_bvr != 0u) {
                dbg.__bvr[hw_index] = (uint64_t)hw_bvr;
            }
            dbg.__bcr[hw_index] = BCR_ENABLE;
        }
        dbg.__mdscr_el1 &= ~MDSCR_SS;
    }
    return dbg_set(thread, &dbg);
}

static bool page_query_prot(uintptr_t addr, vm_prot_t *out_cur_prot) {
    vm_address_t region_addr = (vm_address_t)addr;
    vm_size_t region_size = 0u;
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t info_cnt = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object_name = MACH_PORT_NULL;

    memset(&info, 0, sizeof(info));
    kern_return_t kr = vm_region_64(
        mach_task_self(),
        &region_addr,
        &region_size,
        VM_REGION_BASIC_INFO_64,
        (vm_region_info_t)&info,
        &info_cnt,
        &object_name);
    if (MACH_PORT_VALID(object_name)) {
        mach_port_deallocate(mach_task_self(), object_name);
    }
    if (kr != KERN_SUCCESS) {
        return false;
    }
    if ((vm_address_t)addr < region_addr ||
        (vm_address_t)addr >= region_addr + region_size) {
        return false;
    }
    *out_cur_prot = info.protection;
    return true;
}

static bool page_is_currently_exec(uintptr_t addr) {
    vm_prot_t cur_prot = 0;
    if (!page_query_prot(addr, &cur_prot)) {
        return false;
    }
    return (cur_prot & VM_PROT_EXECUTE) != 0;
}

static bool page_set_exec(uintptr_t base, size_t len, vm_prot_t orig_prot, bool exec) {
    vm_prot_t prot = exec
        ? orig_prot
        : (vm_prot_t)(orig_prot & ~VM_PROT_EXECUTE);
    return vm_protect(mach_task_self(), (vm_address_t)base, len, FALSE, prot) == KERN_SUCCESS;
}

static void rebuild_hw_fast_locked(void) {
    g_hot_hw.count = 0;
    for (int i = 0; i < g_hook_count; i++) {
        if (g_hooks[i].active &&
            g_hooks[i].engine == TITANOX_ENGINE_HW &&
            g_hooks[i].hw_index >= 0 &&
            g_hooks[i].hw_index < TITANOX_MAX_HW_SLOTS &&
            g_hot_hw.count < TITANOX_MAX_HW_SLOTS) {
            g_hot_hw.entries[g_hot_hw.count].target   = g_hooks[i].target;
            g_hot_hw.entries[g_hot_hw.count].replace  = g_hooks[i].replace;
            g_hot_hw.entries[g_hot_hw.count].hw_index = g_hooks[i].hw_index;
            g_hot_hw.count++;
        }
    }
}

// ---------------------------------------------------------------------------
// Saved exception-port lookup, restoration, and Mach client RPC forwarding
// ---------------------------------------------------------------------------
static bool lookup_saved_port_locked(exception_type_t exception,
                                     mach_port_t *out_port,
                                     exception_behavior_t *out_behavior,
                                     thread_state_flavor_t *out_flavor) {
    const saved_exc_ports_t *saved = NULL;
    if (exception == EXC_BREAKPOINT) {
        saved = &g_saved_bkpt_ports;
    } else if (exception == EXC_BAD_ACCESS) {
        saved = &g_saved_bad_access_ports;
    } else {
        return false;
    }
    if (!saved->valid || saved->count == 0u) {
        return false;
    }

    exception_mask_t bit = (exception_mask_t)(1u << exception);
    for (mach_msg_type_number_t i = 0u; i < saved->count; i++) {
        if ((saved->masks[i] & bit) != 0u &&
            MACH_PORT_VALID(saved->ports[i]) &&
            saved->ports[i] != g_server) {
            // Retain a send right before unlocking g_lock so shutdown cannot
            // release the port out from under an in-flight forward RPC.
            if (mach_port_mod_refs(mach_task_self(), saved->ports[i],
                                   MACH_PORT_RIGHT_SEND, 1) != KERN_SUCCESS) {
                return false;
            }
            *out_port     = saved->ports[i];
            *out_behavior = saved->behaviors[i];
            *out_flavor   = saved->flavors[i];
            return true;
        }
    }
    return false;
}

static void restore_saved_ports_locked(saved_exc_ports_t *saved,
                                       exception_mask_t claimed_mask) {
    exception_mask_t restored_mask = 0u;
    if (saved->valid) {
        for (mach_msg_type_number_t i = 0u; i < saved->count; i++) {
            exception_mask_t m = (exception_mask_t)(saved->masks[i] & claimed_mask);
            if (m != 0u) {
                if (MACH_PORT_VALID(saved->ports[i])) {
                    (void)task_set_exception_ports(mach_task_self(),
                                                   m,
                                                   saved->ports[i],
                                                   saved->behaviors[i],
                                                   saved->flavors[i]);
                } else {
                    (void)task_set_exception_ports(mach_task_self(),
                                                   m,
                                                   MACH_PORT_NULL,
                                                   EXCEPTION_DEFAULT,
                                                   THREAD_STATE_NONE);
                }
                restored_mask |= m;
            }
            if (MACH_PORT_VALID(saved->ports[i])) {
                mach_port_deallocate(mach_task_self(), saved->ports[i]);
                saved->ports[i] = MACH_PORT_NULL;
            }
        }
    }
    exception_mask_t remaining = (exception_mask_t)(claimed_mask & ~restored_mask);
    if (remaining != 0u) {
        (void)task_set_exception_ports(mach_task_self(),
                                       remaining,
                                       MACH_PORT_NULL,
                                       EXCEPTION_DEFAULT,
                                       THREAD_STATE_NONE);
    }
    memset(saved, 0, sizeof(*saved));
}

// Forward an unhandled/foreign exception to a saved Mach exception port using
// the exact Mach RPC wire layout matching the saved behavior (DEFAULT, STATE,
// or STATE_IDENTITY, with or without MACH_EXCEPTION_CODES). Must be called
// WITHOUT holding g_lock!
static kern_return_t forward_to_saved_port(
    mach_port_t saved_port,
    exception_behavior_t saved_behavior,
    thread_state_flavor_t saved_flavor,
    mach_port_t thread,
    mach_port_t task,
    exception_type_t exception,
    const mach_exception_data_t code,
    mach_msg_type_number_t codeCnt,
    arm_thread_state64_t *io_ts) {

    const bool use_mach_codes = ((saved_behavior & MACH_EXCEPTION_CODES) != 0);
    const exception_behavior_t base_behavior =
        (exception_behavior_t)(saved_behavior & ~MACH_EXCEPTION_CODES);

    if (base_behavior != EXCEPTION_DEFAULT &&
        base_behavior != EXCEPTION_STATE &&
        base_behavior != EXCEPTION_STATE_IDENTITY) {
        return KERN_FAILURE;
    }

    mach_msg_id_t msg_id = 0;
    bool has_ports = false;
    bool has_state = false;
    if (base_behavior == EXCEPTION_DEFAULT) {
        msg_id    = use_mach_codes ? 2405 : 2401;
        has_ports = true;
        has_state = false;
    } else if (base_behavior == EXCEPTION_STATE) {
        msg_id    = use_mach_codes ? 2406 : 2402;
        has_ports = false;
        has_state = true;
    } else {
        msg_id    = use_mach_codes ? 2407 : 2403;
        has_ports = true;
        has_state = true;
    }

    mach_msg_type_number_t clamped_code_cnt = codeCnt;
    if (clamped_code_cnt > 2u) clamped_code_cnt = 2u;

    // Prepare thread state in the flavor requested by the saved port.
    natural_t req_state_words[1296];
    mach_msg_type_number_t req_state_cnt = 0u;
    int req_flavor = (int)ARM_THREAD_STATE64;

    if (has_state) {
        req_flavor = (saved_flavor != THREAD_STATE_NONE)
            ? (int)saved_flavor
            : (int)ARM_THREAD_STATE64;
        if (req_flavor == (int)ARM_THREAD_STATE64) {
            req_state_cnt = ARM_THREAD_STATE64_COUNT;
            memcpy(req_state_words, io_ts, sizeof(*io_ts));
        } else {
            req_state_cnt = 1296u;
            if (thread_get_state(thread,
                                 (thread_state_flavor_t)req_flavor,
                                 (thread_state_t)req_state_words,
                                 &req_state_cnt) != KERN_SUCCESS) {
                return KERN_FAILURE;
            }
            if (req_state_cnt > 1296u) req_state_cnt = 1296u;
        }
    }

    // Serialize MIG request packet into an aligned byte buffer (zero UB).
    // mach_msg(MACH_SEND_MSG | MACH_RCV_MSG) sends from and receives the reply
    // into the SAME buffer, so one unified buffer serves both send and receive.
    union {
        mach_msg_header_t hdr;
        mig_reply_error_t err;
        uint8_t           bytes[256 + 1296 * sizeof(natural_t) + MAX_TRAILER_SIZE];
    } msg_buf;

    memset(&msg_buf, 0, sizeof(msg_buf.hdr) + 128u);

    mach_port_t reply_port = mig_get_reply_port();
    if (!MACH_PORT_VALID(reply_port)) {
        return KERN_FAILURE;
    }

    size_t off = 0u;
    mach_msg_header_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, MACH_MSG_TYPE_MAKE_SEND_ONCE);
    if (has_ports) {
        hdr.msgh_bits |= MACH_MSGH_BITS_COMPLEX;
    }
    hdr.msgh_remote_port = saved_port;
    hdr.msgh_local_port  = reply_port;
    hdr.msgh_id          = msg_id;
    off += sizeof(hdr);

    if (has_ports) {
        mach_msg_body_t body;
        body.msgh_descriptor_count = 2u;
        memcpy(msg_buf.bytes + off, &body, sizeof(body));
        off += sizeof(body);

        mach_msg_port_descriptor_t td;
        memset(&td, 0, sizeof(td));
        td.name        = thread;
        td.disposition = MACH_MSG_TYPE_COPY_SEND;
        td.type        = MACH_MSG_PORT_DESCRIPTOR;
        memcpy(msg_buf.bytes + off, &td, sizeof(td));
        off += sizeof(td);

        mach_msg_port_descriptor_t kd;
        memset(&kd, 0, sizeof(kd));
        kd.name        = task;
        kd.disposition = MACH_MSG_TYPE_COPY_SEND;
        kd.type        = MACH_MSG_PORT_DESCRIPTOR;
        memcpy(msg_buf.bytes + off, &kd, sizeof(kd));
        off += sizeof(kd);
    }

    NDR_record_t ndr = NDR_record;
    memcpy(msg_buf.bytes + off, &ndr, sizeof(ndr));
    off += sizeof(ndr);

    memcpy(msg_buf.bytes + off, &exception, sizeof(exception));
    off += sizeof(exception);

    memcpy(msg_buf.bytes + off, &clamped_code_cnt, sizeof(clamped_code_cnt));
    off += sizeof(clamped_code_cnt);

    if (use_mach_codes) {
        for (mach_msg_type_number_t i = 0u; i < clamped_code_cnt; i++) {
            int64_t c64 = code ? (int64_t)code[i] : 0;
            memcpy(msg_buf.bytes + off, &c64, sizeof(c64));
            off += sizeof(c64);
        }
    } else {
        for (mach_msg_type_number_t i = 0u; i < clamped_code_cnt; i++) {
            int32_t c32 = code ? (int32_t)code[i] : 0;
            memcpy(msg_buf.bytes + off, &c32, sizeof(c32));
            off += sizeof(c32);
        }
    }

    if (has_state) {
        memcpy(msg_buf.bytes + off, &req_flavor, sizeof(req_flavor));
        off += sizeof(req_flavor);

        memcpy(msg_buf.bytes + off, &req_state_cnt, sizeof(req_state_cnt));
        off += sizeof(req_state_cnt);

        if (req_state_cnt > 0u) {
            size_t state_bytes = (size_t)req_state_cnt * sizeof(natural_t);
            memcpy(msg_buf.bytes + off, req_state_words, state_bytes);
            off += state_bytes;
        }
    }

    hdr.msgh_size = (mach_msg_size_t)off;
    memcpy(msg_buf.bytes, &hdr, sizeof(hdr));

    mach_msg_return_t mr = mach_msg(
        &msg_buf.hdr,
        MACH_SEND_MSG | MACH_RCV_MSG | MACH_MSG_OPTION_NONE,
        hdr.msgh_size,
        (mach_msg_size_t)sizeof(msg_buf),
        reply_port,
        MACH_MSG_TIMEOUT_NONE,
        MACH_PORT_NULL);

    if (mr != MACH_MSG_SUCCESS) {
        // Match Apple MIG client stubs: destroy cached reply port on all errors
        // except pre-send validation errors that never touched the reply port.
        if (mr != MACH_SEND_INVALID_DATA &&
            mr != MACH_SEND_INVALID_DEST &&
            mr != MACH_SEND_INVALID_HEADER) {
            mig_dealloc_reply_port(reply_port);
        }
        return KERN_FAILURE;
    }

    mach_msg_header_t rep_hdr;
    memcpy(&rep_hdr, msg_buf.bytes, sizeof(rep_hdr));
    if (rep_hdr.msgh_size < (mach_msg_size_t)sizeof(mig_reply_error_t)) {
        return KERN_FAILURE;
    }

    mig_reply_error_t rep_err;
    memcpy(&rep_err, msg_buf.bytes, sizeof(rep_err));
    if (rep_err.Head.msgh_id != msg_id + 100 || rep_err.RetCode != KERN_SUCCESS) {
        return rep_err.RetCode != KERN_SUCCESS ? rep_err.RetCode : KERN_FAILURE;
    }

    if (has_state) {
        size_t roff = sizeof(mig_reply_error_t);
        if (rep_err.Head.msgh_size >= roff + sizeof(int) + sizeof(mach_msg_type_number_t)) {
            int rep_flavor = 0;
            mach_msg_type_number_t rep_cnt = 0u;
            memcpy(&rep_flavor, msg_buf.bytes + roff, sizeof(rep_flavor));
            roff += sizeof(rep_flavor);
            memcpy(&rep_cnt, msg_buf.bytes + roff, sizeof(rep_cnt));
            roff += sizeof(rep_cnt);

            if (rep_cnt <= 1296u &&
                rep_err.Head.msgh_size >= roff + (size_t)rep_cnt * sizeof(natural_t)) {
                if (rep_flavor == (int)ARM_THREAD_STATE64 &&
                    rep_cnt >= ARM_THREAD_STATE64_COUNT) {
                    memcpy(io_ts, msg_buf.bytes + roff, sizeof(*io_ts));
                } else if (rep_cnt > 0u) {
                    natural_t rep_words[1296];
                    memcpy(rep_words, msg_buf.bytes + roff,
                           (size_t)rep_cnt * sizeof(natural_t));
                    (void)thread_set_state(thread,
                                           (thread_state_flavor_t)rep_flavor,
                                           (thread_state_t)rep_words,
                                           rep_cnt);
                    mach_msg_type_number_t ts_cnt = ARM_THREAD_STATE64_COUNT;
                    (void)thread_get_state(thread,
                                           ARM_THREAD_STATE64,
                                           (thread_state_t)io_ts,
                                           &ts_cnt);
                }
            }
        }
    } else {
        // EXCEPTION_DEFAULT handlers (e.g. LLDB debugserver) mutate thread
        // state directly via thread_set_state before replying KERN_SUCCESS.
        // Refresh io_ts so our STATE_IDENTITY reply does not clobber them.
        mach_msg_type_number_t ts_cnt = ARM_THREAD_STATE64_COUNT;
        (void)thread_get_state(thread,
                               ARM_THREAD_STATE64,
                               (thread_state_t)io_ts,
                               &ts_cnt);
    }

    return KERN_SUCCESS;
}

// ---------------------------------------------------------------------------
// Mach exception handler (EXCEPTION_STATE_IDENTITY)
// ---------------------------------------------------------------------------
static kern_return_t handle_state_identity(
    mach_port_t thread,
    mach_port_t task,
    exception_type_t exception,
    const mach_exception_data_t code,
    mach_msg_type_number_t codeCnt,
    const int *flavor,
    const thread_state_t old_state,
    mach_msg_type_number_t old_stateCnt,
    thread_state_t new_state,
    mach_msg_type_number_t *new_stateCnt) {

    if (!flavor || *flavor != ARM_THREAD_STATE64 ||
        !old_state || !new_state || !new_stateCnt ||
        old_stateCnt < ARM_THREAD_STATE64_COUNT || old_stateCnt > 1296u) {
        return KERN_FAILURE;
    }

    // Aligned local copy eliminates MIG 4-byte-packed UB & strict aliasing.
    arm_thread_state64_t ts;
    memcpy(&ts, old_state, sizeof(ts));

    const uintptr_t pc = ts_get_pc_stripped(&ts);
    const bool is_bkpt = is_arm_bkpt_exception(exception, code, codeCnt);
    const bool is_nx   = (exception == EXC_BAD_ACCESS) && is_exec_fault(code, codeCnt, pc);

    os_unfair_lock_lock(&g_lock);

    // --- Fast path: no active step/orig state + ARM breakpoint hit ----------
    // Skips thread_info() syscall and step-table scan entirely.
    if (g_step_count == 0 && is_bkpt) {
        for (int i = 0; i < g_hot_hw.count; i++) {
            if (g_hot_hw.entries[i].target == pc) {
                arm_thread_state64_set_pc_fptr(ts, g_hot_hw.entries[i].replace);
                os_unfair_lock_unlock(&g_lock);
                memcpy(new_state, &ts, sizeof(ts));
                *new_stateCnt = ARM_THREAD_STATE64_COUNT;
                return KERN_SUCCESS;
            }
        }
    }

    // Lazily query thread ID only when needed (active steps or PAGE fallback).
    uint64_t      tid = 0u;
    step_entry_t *st  = NULL;
    if (g_step_count > 0) {
        tid = thread_id_of(thread);
        if (tid != 0u) {
            st = step_find_locked(tid);
        }
    }

    // --- Phase 2: thread is currently single-stepping 1 instruction ---------
    if (st && st->stepping) {
        const int       rearm_idx   = st->rearm_hw ? st->step_hw_index : -1;
        const uintptr_t rearm_bvr   = st->rearm_hw ? st->step_hw_bvr : 0u;
        const bool      restore_nx  = st->rearm_page;
        const uintptr_t pbase       = st->step_page_base;
        const size_t    plen        = st->step_page_len;
        const vm_prot_t orig_prot   = st->step_page_orig_prot;
        const uintptr_t stepped_pc  = st->step_pc;

        (void)thread_set_step(thread, rearm_idx, rearm_bvr, /*enable_step=*/false);
        st->stepping       = false;
        st->rearm_hw       = false;
        st->rearm_page     = false;
        st->step_hw_index  = -1;
        st->step_hw_bvr    = 0u;
        st->step_page_base = 0u;
        st->step_page_len  = 0u;

        if (restore_nx && pbase != 0u && !page_has_other_stepper_locked(pbase)) {
            (void)page_set_exec(pbase, plen, orig_prot, /*exec=*/false);
        }
        if (st->arm_depth == 0) {
            step_remove_locked(st);
        }

        // Valid XNU single-step completion:
        //   exception == EXC_BREAKPOINT, code[0] == EXC_ARM_BREAKPOINT,
        //   code[1] == 0, and NOT a BRK #imm trap at the unchanged step_pc.
        bool valid_step_done = false;
        if (is_bkpt && codeCnt >= 2u && code[1] == 0) {
            uint32_t insn = 0u;
            bool is_brk_trap = (pc == stepped_pc) &&
                               safe_read_insn(pc, &insn) &&
                               is_arm64_brk(insn);
            valid_step_done = !is_brk_trap;
        }

        if (valid_step_done) {
            os_unfair_lock_unlock(&g_lock);
            memcpy(new_state, &ts, sizeof(ts));
            *new_stateCnt = ARM_THREAD_STATE64_COUNT;
            return KERN_SUCCESS;
        }

        // The stepped instruction raised a real exception (e.g. BRK #imm,
        // EXC_ARM_DA_DEBUG watchpoint, or EXC_BAD_ACCESS NULL dereference).
        // We already cleared MDSCR_SS and re-armed hooks; forward to saved port!
        goto forward_foreign_locked;
    }

    // --- Phase 1: orig-call armed on top of this thread's arm stack ---------
    // Accepts EITHER EXC_ARM_BREAKPOINT OR NX exec-fault regardless of hook
    // engine so HW + PAGE hooks co-located on the same 16 KB page never livelock.
    if (st && st->arm_depth > 0 && (is_bkpt || is_nx)) {
        arm_frame_t *top = &st->arm_stack[st->arm_depth - 1];
        if (top->target == pc) {
            const int hw_slot = find_hw_slot_for_pc_locked(pc);
            const struct titanox_hook_entry *pg_hook = find_page_hook_for_pc_locked(pc);

            const uintptr_t pbase = pg_hook ? pg_hook->page_base : 0u;
            const size_t    plen  = pg_hook ? pg_hook->page_len : 0u;
            const vm_prot_t pprot = pg_hook ? pg_hook->page_orig_prot : 0;

            bool page_opened = false;
            if (pbase != 0u) {
                if (!page_set_exec(pbase, plen, pprot, /*exec=*/true)) {
                    goto forward_foreign_locked;
                }
                page_opened = true;
            }
            if (!thread_set_step(thread, hw_slot, 0u, /*enable_step=*/true)) {
                if (page_opened && !page_has_other_stepper_locked(pbase)) {
                    (void)page_set_exec(pbase, plen, pprot, /*exec=*/false);
                }
                goto forward_foreign_locked;
            }

            st->stepping            = true;
            st->step_pc             = pc;
            st->step_hw_index       = hw_slot;
            st->step_hw_bvr         = (hw_slot >= 0) ? pc : 0u;
            st->rearm_hw            = (hw_slot >= 0);
            st->step_page_base      = pbase;
            st->step_page_len       = plen;
            st->step_page_orig_prot = pprot;
            st->rearm_page          = (pbase != 0u);
            st->arm_depth--;

            os_unfair_lock_unlock(&g_lock);
            memcpy(new_state, &ts, sizeof(ts));
            *new_stateCnt = ARM_THREAD_STATE64_COUNT;
            return KERN_SUCCESS;
        }
    }

    // --- Normal hook entry --------------------------------------------------
    if (is_bkpt) {
        for (int i = 0; i < g_hot_hw.count; i++) {
            if (g_hot_hw.entries[i].target == pc) {
                arm_thread_state64_set_pc_fptr(ts, g_hot_hw.entries[i].replace);
                os_unfair_lock_unlock(&g_lock);
                memcpy(new_state, &ts, sizeof(ts));
                *new_stateCnt = ARM_THREAD_STATE64_COUNT;
                return KERN_SUCCESS;
            }
        }
    } else if (is_nx) {
        // 1) Check ALL active hooks (both PAGE and HW!) for target == pc so a
        //    HW hook sharing an NX-stripped 16 KB page dispatches directly!
        for (int i = 0; i < g_hook_count; i++) {
            if (g_hooks[i].active && g_hooks[i].target == pc) {
                arm_thread_state64_set_pc_fptr(ts, g_hooks[i].replace);
                os_unfair_lock_unlock(&g_lock);
                memcpy(new_state, &ts, sizeof(ts));
                *new_stateCnt = ARM_THREAD_STATE64_COUNT;
                return KERN_SUCCESS;
            }
        }
        // 2) Legitimate (non-hook) instruction fetch on an NX-stripped page:
        //    temporarily restore execute and single-step one instruction.
        //    Also disable any matching HW slot (defensive against co-location).
        const struct titanox_hook_entry *pg_hook = find_page_hook_for_pc_locked(pc);
        if (pg_hook) {
            if (tid == 0u) {
                tid = thread_id_of(thread);
                if (tid != 0u) st = step_find_locked(tid);
            }
            step_entry_t *e = st ? st : (tid != 0u ? step_alloc_locked(tid) : NULL);
            if (e) {
                const int hw_slot = find_hw_slot_for_pc_locked(pc);
                const uintptr_t pbase = pg_hook->page_base;
                const size_t    plen  = pg_hook->page_len;
                const vm_prot_t pprot = pg_hook->page_orig_prot;

                if (page_set_exec(pbase, plen, pprot, /*exec=*/true)) {
                    if (thread_set_step(thread, hw_slot, 0u, /*enable_step=*/true)) {
                        e->stepping            = true;
                        e->step_pc             = pc;
                        e->step_hw_index       = hw_slot;
                        e->step_hw_bvr         = (hw_slot >= 0) ? pc : 0u;
                        e->rearm_hw            = (hw_slot >= 0);
                        e->step_page_base      = pbase;
                        e->step_page_len       = plen;
                        e->step_page_orig_prot = pprot;
                        e->rearm_page          = true;

                        os_unfair_lock_unlock(&g_lock);
                        memcpy(new_state, &ts, sizeof(ts));
                        *new_stateCnt = ARM_THREAD_STATE64_COUNT;
                        return KERN_SUCCESS;
                    }
                    if (!page_has_other_stepper_locked(pbase)) {
                        (void)page_set_exec(pbase, plen, pprot, /*exec=*/false);
                    }
                }
                if (!e->stepping && e->arm_depth == 0) {
                    step_remove_locked(e);
                }
            }
        }
    }

    // --- Unhook-race tombstones & stale Titanox debug-state cleanup ---------
    if (is_bkpt) {
        uint32_t insn = 0u;
        const bool is_brk_insn = safe_read_insn(pc, &insn) && is_arm64_brk(insn);

        if (!is_brk_insn) {
            arm_debug_state64_t dbg;
            if (dbg_get(thread, &dbg)) {
                // Clear stale single-step bit if somehow still set.
                if ((dbg.__mdscr_el1 & MDSCR_SS) != 0u) {
                    dbg.__mdscr_el1 &= ~MDSCR_SS;
                    (void)dbg_set(thread, &dbg);
                    titanox_atomic_inc_u64(&g_diag.stray_breakpoints);
                    os_unfair_lock_unlock(&g_lock);
                    memcpy(new_state, &ts, sizeof(ts));
                    *new_stateCnt = ARM_THREAD_STATE64_COUNT;
                    return KERN_SUCCESS;
                }
                // Clear any stale Titanox-owned BVR matching this PC.
                for (int i = 0; i < g_hw_slots && i < TITANOX_MAX_HW_SLOTS; i++) {
                    if ((g_owned_hw_mask & (1u << (unsigned)i)) != 0u &&
                        (dbg.__bcr[i] & 1u) != 0u &&
                        titanox_strip_pac((uintptr_t)dbg.__bvr[i]) == pc) {
                        dbg.__bcr[i] &= ~1u;
                        (void)dbg_set(thread, &dbg);
                        titanox_atomic_inc_u64(&g_diag.stray_breakpoints);
                        os_unfair_lock_unlock(&g_lock);
                        memcpy(new_state, &ts, sizeof(ts));
                        *new_stateCnt = ARM_THREAD_STATE64_COUNT;
                        return KERN_SUCCESS;
                    }
                }
            }
            // In-flight HW breakpoint that raced with titanox_unhook():
            // slot was already cleared before we ran, PC is tombstoned & not BRK.
            if (tombstone_has_hw_locked(pc)) {
                titanox_atomic_inc_u64(&g_diag.stray_breakpoints);
                os_unfair_lock_unlock(&g_lock);
                memcpy(new_state, &ts, sizeof(ts));
                *new_stateCnt = ARM_THREAD_STATE64_COUNT;
                return KERN_SUCCESS;
            }
        }
    } else if (is_nx) {
        // In-flight NX page fault that raced with titanox_unhook() restoring X:
        // page is tombstoned AND now has VM_PROT_EXECUTE.
        if (tombstone_has_page_locked(pc) && page_is_currently_exec(pc)) {
            titanox_atomic_inc_u64(&g_diag.stray_breakpoints);
            os_unfair_lock_unlock(&g_lock);
            memcpy(new_state, &ts, sizeof(ts));
            *new_stateCnt = ARM_THREAD_STATE64_COUNT;
            return KERN_SUCCESS;
        }
    }

forward_foreign_locked:;
    // --- Foreign exception: record stats, unlock, forward to saved port -----
    titanox_atomic_inc_u64(&g_diag.foreign_breakpoints);
    titanox_atomic_store_u64(&g_diag.last_foreign_pc, (uint64_t)pc, TITANOX_MO_RELAXED);

    mach_port_t           fwd_port     = MACH_PORT_NULL;
    exception_behavior_t  fwd_behavior = EXCEPTION_DEFAULT;
    thread_state_flavor_t fwd_flavor   = THREAD_STATE_NONE;
    const bool has_saved = lookup_saved_port_locked(
        exception, &fwd_port, &fwd_behavior, &fwd_flavor);

    os_unfair_lock_unlock(&g_lock);

    if (has_saved) {
        kern_return_t fkr = forward_to_saved_port(
            fwd_port, fwd_behavior, fwd_flavor,
            thread, task, exception, code, codeCnt, &ts);
        mach_port_deallocate(mach_task_self(), fwd_port);
        if (fkr == KERN_SUCCESS) {
            memcpy(new_state, &ts, sizeof(ts));
            *new_stateCnt = ARM_THREAD_STATE64_COUNT;
            return KERN_SUCCESS;
        }
    }
    return KERN_FAILURE;
}

TITANOX_MIG_HIDDEN kern_return_t titanox_catch_mach_exception_raise_state_identity(
    mach_port_t exception_port, mach_port_t thread, mach_port_t task,
    exception_type_t exception, mach_exception_data_t code,
    mach_msg_type_number_t codeCnt, int *flavor,
    thread_state_t old_state, mach_msg_type_number_t old_stateCnt,
    thread_state_t new_state, mach_msg_type_number_t *new_stateCnt) {
    (void)exception_port;

    titanox_atomic_store_u64(&g_diag.handler_busy_since_ticks, now_ticks(), TITANOX_MO_RELAXED);
    kern_return_t result = handle_state_identity(
        thread, task, exception, code, codeCnt, flavor,
        old_state, old_stateCnt, new_state, new_stateCnt);
    titanox_atomic_store_u64(&g_diag.handler_busy_since_ticks, 0u, TITANOX_MO_RELAXED);
    titanox_atomic_inc_u64(&g_diag.exceptions_handled);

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
// Thread-exit TLS destructor (prevents arm_stack / g_steps leaks)
// ---------------------------------------------------------------------------
static void thread_exit_destructor(void *val) {
    uint64_t tid = current_thread_id();
    if (tid == 0u) {
        tid = (uint64_t)(uintptr_t)val;
    }
    if (tid == 0u) return;

    os_unfair_lock_lock(&g_lock);
    step_entry_t *e = step_find_locked(tid);
    if (e) {
        const bool      restore_nx = e->stepping && e->rearm_page;
        const uintptr_t pbase      = e->step_page_base;
        const size_t    plen       = e->step_page_len;
        const vm_prot_t orig_prot  = e->step_page_orig_prot;
        e->stepping = false;
        step_remove_locked(e);
        if (restore_nx && pbase != 0u && !page_has_other_stepper_locked(pbase)) {
            (void)page_set_exec(pbase, plen, orig_prot, /*exec=*/false);
        }
    }
    os_unfair_lock_unlock(&g_lock);
}

// ---------------------------------------------------------------------------
// Exception server thread & synchronized initialization
// ---------------------------------------------------------------------------
typedef struct {
    mach_port_t     port;
    pthread_mutex_t mu;
    pthread_cond_t  cv;
    bool            ready;
} exc_thread_start_t;

static void *exception_handler(void *arg) {
    exc_thread_start_t *ctx = (exc_thread_start_t *)arg;
    mach_port_t port = ctx->port;

    uint64_t self_tid = current_thread_id();
    titanox_atomic_store_u64(&g_exc_tid, self_tid, TITANOX_MO_RELEASE);

    pthread_mutex_lock(&ctx->mu);
    ctx->ready = true;
    pthread_cond_signal(&ctx->cv);
    pthread_mutex_unlock(&ctx->mu);

    for (;;) {
        kern_return_t kr = mach_msg_server(
            titanox_mach_exc_server,
            sizeof(union __RequestUnion__titanox_catch_mach_exc_subsystem),
            port,
            MACH_RCV_LARGE);
        if (kr == MACH_RCV_INVALID_NAME ||
            kr == MACH_RCV_PORT_DIED ||
            kr == MACH_RCV_PORT_CHANGED) {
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

    if (!g_tls_key_created) {
        if (pthread_key_create(&g_tls_key, thread_exit_destructor) == 0) {
            g_tls_key_created = true;
        }
    }

    mach_port_t server_port = MACH_PORT_NULL;
    kern_return_t kr = mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &server_port);
    if (kr != KERN_SUCCESS) {
        return false;
    }

    kr = mach_port_insert_right(mach_task_self(), server_port, server_port, MACH_MSG_TYPE_MAKE_SEND);
    if (kr != KERN_SUCCESS) {
        mach_port_mod_refs(mach_task_self(), server_port, MACH_PORT_RIGHT_RECEIVE, -1);
        return false;
    }

    // Start the joinable exception server thread and wait until g_exc_tid is
    // published BEFORE swapping task exception ports (zero g_server/tid race).
    exc_thread_start_t start_ctx;
    start_ctx.port  = server_port;
    start_ctx.ready = false;
    pthread_mutex_init(&start_ctx.mu, NULL);
    pthread_cond_init(&start_ctx.cv, NULL);

    if (pthread_create(&g_exc_thread, NULL, exception_handler, &start_ctx) != 0) {
        pthread_cond_destroy(&start_ctx.cv);
        pthread_mutex_destroy(&start_ctx.mu);
        mach_port_deallocate(mach_task_self(), server_port);
        mach_port_mod_refs(mach_task_self(), server_port, MACH_PORT_RIGHT_RECEIVE, -1);
        return false;
    }

    pthread_mutex_lock(&start_ctx.mu);
    while (!start_ctx.ready) {
        pthread_cond_wait(&start_ctx.cv, &start_ctx.mu);
    }
    pthread_mutex_unlock(&start_ctx.mu);
    pthread_cond_destroy(&start_ctx.cv);
    pthread_mutex_destroy(&start_ctx.mu);

    // Fallback if thread itself could not obtain its tid.
    if (titanox_atomic_load_u64(&g_exc_tid, TITANOX_MO_ACQUIRE) == 0u) {
        uint64_t tid = 0u;
        if (pthread_threadid_np(g_exc_thread, &tid) == 0 && tid != 0u) {
            titanox_atomic_store_u64(&g_exc_tid, tid, TITANOX_MO_RELEASE);
        }
    }

    g_server = server_port;
    g_exc_thread_valid = true;

    memset(&g_saved_bkpt_ports, 0, sizeof(g_saved_bkpt_ports));
    g_saved_bkpt_ports.count = EXC_TYPES_COUNT;
    exception_behavior_t behavior =
        (exception_behavior_t)(EXCEPTION_STATE_IDENTITY | MACH_EXCEPTION_CODES);
    kr = task_swap_exception_ports(
        mach_task_self(),
        EXC_MASK_BREAKPOINT,
        server_port,
        behavior,
        ARM_THREAD_STATE64,
        g_saved_bkpt_ports.masks,
        &g_saved_bkpt_ports.count,
        g_saved_bkpt_ports.ports,
        g_saved_bkpt_ports.behaviors,
        g_saved_bkpt_ports.flavors);

    if (kr != KERN_SUCCESS) {
        // Destroy receive right to wake & exit exception_handler, then join!
        g_server = MACH_PORT_NULL;
        g_exc_thread_valid = false;
        mach_port_deallocate(mach_task_self(), server_port);
        mach_port_mod_refs(mach_task_self(), server_port, MACH_PORT_RIGHT_RECEIVE, -1);
        pthread_join(g_exc_thread, NULL);
        titanox_atomic_store_u64(&g_exc_tid, 0u, TITANOX_MO_RELEASE);
        memset(&g_saved_bkpt_ports, 0, sizeof(g_saved_bkpt_ports));
        return false;
    }

    g_saved_bkpt_ports.valid = true;
    g_initialized = true;
    return true;
}

static bool claim_bad_access_locked(void) {
    if (g_bad_access_claimed) return true;

    memset(&g_saved_bad_access_ports, 0, sizeof(g_saved_bad_access_ports));
    g_saved_bad_access_ports.count = EXC_TYPES_COUNT;
    exception_behavior_t behavior =
        (exception_behavior_t)(EXCEPTION_STATE_IDENTITY | MACH_EXCEPTION_CODES);

    kern_return_t kr = task_swap_exception_ports(
        mach_task_self(),
        EXC_MASK_BAD_ACCESS,
        g_server,
        behavior,
        ARM_THREAD_STATE64,
        g_saved_bad_access_ports.masks,
        &g_saved_bad_access_ports.count,
        g_saved_bad_access_ports.ports,
        g_saved_bad_access_ports.behaviors,
        g_saved_bad_access_ports.flavors);

    if (kr == KERN_SUCCESS) {
        g_saved_bad_access_ports.valid = true;
        g_bad_access_claimed = true;
        return true;
    }
    memset(&g_saved_bad_access_ports, 0, sizeof(g_saved_bad_access_ports));
    return false;
}

// ---------------------------------------------------------------------------
// Self-page protection for TITANOX_ENGINE_PAGE (prevents exception deadlock)
// ---------------------------------------------------------------------------
static bool program_hw_all_threads_ex_locked(bool clear_all_ss);
static inline bool program_hw_all_threads_locked(void) {
    return program_hw_all_threads_ex_locked(false);
}

static bool is_self_code_page(uintptr_t page_base, size_t page_len) {
#if defined(TITANOX_TEST_HOST_MOCK)
    if (titanox_mock_is_self_page(page_base, page_len)) {
        return true;
    }
#endif
    const uintptr_t critical_addrs[] = {
        (uintptr_t)&titanox_hook,
        (uintptr_t)&titanox_unhook,
        (uintptr_t)&titanox_orig_arm,
        (uintptr_t)&titanox_orig_disarm,
        (uintptr_t)&titanox_orig_arm_token,
        (uintptr_t)&titanox_orig_disarm_token,
        (uintptr_t)&titanox_shutdown,
        (uintptr_t)&handle_state_identity,
        (uintptr_t)&titanox_catch_mach_exception_raise_state_identity,
        (uintptr_t)&exception_handler,
        (uintptr_t)&program_hw_all_threads_ex_locked,
        (uintptr_t)&forward_to_saved_port,
        (uintptr_t)&thread_set_step,
        (uintptr_t)&page_set_exec,
#if !defined(TITANOX_TEST_HOST_MOCK)
        (uintptr_t)&titanox_mach_exc_server,
        (uintptr_t)&titanox_mach_exc_server_routine,
        (uintptr_t)&os_unfair_lock_lock,
        (uintptr_t)&os_unfair_lock_unlock,
        (uintptr_t)&mach_msg_server,
        (uintptr_t)&mach_msg,
        (uintptr_t)&thread_get_state,
        (uintptr_t)&thread_set_state,
        (uintptr_t)&thread_info,
        (uintptr_t)&vm_protect,
        (uintptr_t)&mach_port_deallocate,
        (uintptr_t)&vm_read_overwrite,
        (uintptr_t)&vm_region_64,
        (uintptr_t)&memcpy,
#endif
    };

    const size_t n = sizeof(critical_addrs) / sizeof(critical_addrs[0]);
    for (size_t i = 0u; i < n; i++) {
        uintptr_t ca = titanox_strip_pac(critical_addrs[i]);
        if (ca >= page_base && ca < page_base + page_len) {
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// HW breakpoint register programming (preserves __wvr/__wcr & foreign BVRs!)
// ---------------------------------------------------------------------------
static bool program_hw_all_threads_ex_locked(bool clear_all_ss) {
    uintptr_t slot_target[TITANOX_MAX_HW_SLOTS];
    memset(slot_target, 0, sizeof(slot_target));
    uint32_t active_mask = 0u;

    for (int i = 0; i < g_hot_hw.count; i++) {
        int slot = g_hot_hw.entries[i].hw_index;
        if (slot >= 0 && slot < TITANOX_MAX_HW_SLOTS) {
            slot_target[slot] = g_hot_hw.entries[i].target;
            active_mask |= (1u << (unsigned)slot);
        }
    }
    const uint32_t clear_mask = g_owned_hw_mask & ~active_mask;
    // Mark newly attempted slots as Titanox-owned BEFORE writing task/thread
    // debug state so a partial failure rollback clears them from task_dbg and
    // threads 0..k-1 instead of leaking them as "foreign" slots!
    g_owned_hw_mask |= active_mask;

    // 1) Update task-level template for newly spawned threads, preserving
    //    watchpoints (__wvr/__wcr) and any foreign BVR/BCR slots.
    arm_debug_state64_t task_dbg;
    memset(&task_dbg, 0, sizeof(task_dbg));
    mach_msg_type_number_t task_cnt = ARM_DEBUG_STATE64_COUNT;
    (void)task_get_state(mach_task_self(), ARM_DEBUG_STATE64,
                         (thread_state_t)&task_dbg, &task_cnt);

    for (int s = 0; s < TITANOX_MAX_HW_SLOTS; s++) {
        const uint32_t bit = (1u << (unsigned)s);
        if ((active_mask & bit) != 0u) {
            task_dbg.__bvr[s] = (uint64_t)slot_target[s];
            task_dbg.__bcr[s] = BCR_ENABLE;
        } else if ((clear_mask & bit) != 0u) {
            task_dbg.__bvr[s] = 0u;
            task_dbg.__bcr[s] = 0u;
        }
    }
    task_dbg.__mdscr_el1 &= ~MDSCR_SS;

    if (task_set_state(mach_task_self(), ARM_DEBUG_STATE64,
                       (thread_state_t)&task_dbg, ARM_DEBUG_STATE64_COUNT) != KERN_SUCCESS) {
        return false;
    }

    // 2) Update all existing threads except our exception server thread.
    thread_act_array_t threads = NULL;
    mach_msg_type_number_t n = 0u;
    if (task_threads(mach_task_self(), &threads, &n) != KERN_SUCCESS) {
        return false;
    }

    const uint64_t exc_tid = titanox_atomic_load_u64(&g_exc_tid, TITANOX_MO_ACQUIRE);
    bool ok = true;

    for (unsigned i = 0u; i < n; i++) {
        uint64_t tid = thread_id_of(threads[i]);
        // Never arm breakpoints on our own Mach exception server thread.
        if (tid != 0u && tid == exc_tid) {
            continue;
        }

        arm_debug_state64_t tstate;
        if (!dbg_get(threads[i], &tstate)) {
            // Thread may have exited concurrently; skip cleanly.
            continue;
        }

        for (int s = 0; s < TITANOX_MAX_HW_SLOTS; s++) {
            const uint32_t bit = (1u << (unsigned)s);
            if ((active_mask & bit) != 0u) {
                tstate.__bvr[s] = (uint64_t)slot_target[s];
                tstate.__bcr[s] = BCR_ENABLE;
            } else if ((clear_mask & bit) != 0u) {
                tstate.__bvr[s] = 0u;
                tstate.__bcr[s] = 0u;
            }
        }

        if (clear_all_ss) {
            // Shutdown teardown: strip MDSCR_SS from all threads so no in-flight
            // stepper traps with SIGTRAP after exception ports are restored.
            tstate.__mdscr_el1 &= ~MDSCR_SS;
        } else {
            // Preserve active Phase 2 single-step state on threads currently stepping.
            // Match against st->step_pc (NOT st->rearm_hw!) so an unhook+rehook mid-step
            // cannot prematurely re-enable a breakpoint at st->step_pc.
            step_entry_t *st = (tid != 0u && g_step_count > 0) ? step_find_locked(tid) : NULL;
            if (st && st->stepping) {
                tstate.__mdscr_el1 |= MDSCR_SS;
                for (int s = 0; s < TITANOX_MAX_HW_SLOTS; s++) {
                    const uint32_t bit = (1u << (unsigned)s);
                    if ((active_mask & bit) != 0u && slot_target[s] == st->step_pc) {
                        tstate.__bcr[s] &= ~1u;
                        st->step_hw_index = s;
                        st->step_hw_bvr   = slot_target[s];
                        st->rearm_hw      = true;
                    }
                }
            }
        }

        kern_return_t kr = dbg_set_kr(threads[i], &tstate);
        if (kr == KERN_INVALID_ARGUMENT) {
            ok = false;
            break;
        }
    }

    for (unsigned i = 0u; i < n; i++) {
        mach_port_deallocate(mach_task_self(), threads[i]);
    }
    vm_deallocate(mach_task_self(), (vm_address_t)(uintptr_t)threads, n * sizeof(*threads));

    if (ok) {
        g_owned_hw_mask = active_mask;
    }
    return ok;
}

static int alloc_hw_index_locked(void) {
    bool taken[TITANOX_MAX_HW_SLOTS];
    memset(taken, 0, sizeof(taken));

    for (int i = 0; i < g_hot_hw.count; i++) {
        int slot = g_hot_hw.entries[i].hw_index;
        if (slot >= 0 && slot < TITANOX_MAX_HW_SLOTS) {
            taken[slot] = true;
        }
    }

    // Avoid stealing any foreign-enabled BVR/BCR slot (e.g. LLDB HW breakpoint).
    arm_debug_state64_t cur_dbg;
    mach_port_t self_thread = mach_thread_self();
    if (MACH_PORT_VALID(self_thread)) {
        if (dbg_get(self_thread, &cur_dbg)) {
            for (int s = 0; s < g_hw_slots && s < TITANOX_MAX_HW_SLOTS; s++) {
                if ((g_owned_hw_mask & (1u << (unsigned)s)) == 0u &&
                    (cur_dbg.__bcr[s] & 1u) != 0u) {
                    taken[s] = true;
                }
            }
        }
        mach_port_deallocate(mach_task_self(), self_thread);
    }

    for (int i = 0; i < g_hw_slots && i < TITANOX_MAX_HW_SLOTS; i++) {
        if (!taken[i]) return i;
    }
    return -1;
}

static bool validate_hook_addrs(void *target,
                                void *replacement,
                                uintptr_t *out_canon_target,
                                void **out_signed_repl) {
    if (!target || !replacement) return false;
    uintptr_t ct = titanox_strip_pac((uintptr_t)target);
    uintptr_t cr = titanox_strip_pac((uintptr_t)replacement);
    if (ct == 0u || cr == 0u) return false;
    // ARM64 instructions are strictly 4-byte aligned.
    if ((ct & 3u) != 0u || (cr & 3u) != 0u) return false;
    if (ct == cr) return false;
#if UINTPTR_MAX > 0xFFFFFFFFu
    if ((uint64_t)ct >= (uint64_t)MACH_VM_MAX_ADDRESS ||
        (uint64_t)cr >= (uint64_t)MACH_VM_MAX_ADDRESS) {
        return false;
    }
#endif
    *out_canon_target = ct;
    *out_signed_repl  = titanox_sign_fptr(replacement);
    return true;
}

// ---------------------------------------------------------------------------
// Public C API
// ---------------------------------------------------------------------------
bool titanox_hook(void *target, void *replacement, titanox_engine_t engine) {
    if (engine != TITANOX_ENGINE_HW && engine != TITANOX_ENGINE_PAGE) {
        g_last_error = TITANOX_ERR_INVALID_ARG;
        return false;
    }

    uintptr_t canon_target = 0u;
    void     *signed_repl  = NULL;
    if (!validate_hook_addrs(target, replacement, &canon_target, &signed_repl)) {
        g_last_error = TITANOX_ERR_INVALID_ARG;
        return false;
    }

    os_unfair_lock_lock(&g_lock);

    for (int i = 0; i < g_hook_count; i++) {
        if (g_hooks[i].active && g_hooks[i].target == canon_target) {
            g_last_error = TITANOX_ERR_ALREADY_HOOKED;
            os_unfair_lock_unlock(&g_lock);
            return false;
        }
    }

    if (g_hook_count >= TITANOX_MAX_HOOKS) {
        g_last_error = TITANOX_ERR_TABLE_FULL;
        os_unfair_lock_unlock(&g_lock);
        return false;
    }

    // Reject LL/SC load-exclusive prologues (LDXR/LDAXR/LDXP/LDAXP) that would
    // livelock under single-step due to exception clearing the exclusive monitor.
    uint32_t first_insn = 0u;
    if (safe_read_insn(canon_target, &first_insn) && is_arm64_llsc_load(first_insn)) {
        g_last_error = TITANOX_ERR_LLSC_PROLOGUE;
        os_unfair_lock_unlock(&g_lock);
        return false;
    }

    struct titanox_hook_entry h;
    memset(&h, 0, sizeof(h));
    h.target   = canon_target;
    h.replace  = signed_repl;
    h.engine   = engine;
    h.hw_index = -1;
    h.active   = true;

    if (engine == TITANOX_ENGINE_PAGE) {
        long ps = sysconf(_SC_PAGESIZE);
        if (ps <= 0) ps = 16384;
        h.page_base = canon_target & ~((uintptr_t)ps - 1u);
        h.page_len  = (size_t)ps;
        if (is_self_code_page(h.page_base, h.page_len)) {
            g_last_error = TITANOX_ERR_SELF_PAGE;
            os_unfair_lock_unlock(&g_lock);
            return false;
        }
    }

    if (!engine_init_locked()) {
        g_last_error = TITANOX_ERR_BACKEND;
        os_unfair_lock_unlock(&g_lock);
        return false;
    }

    if (engine == TITANOX_ENGINE_HW) {
        if (g_hot_hw.count >= g_hw_slots) {
            g_last_error = TITANOX_ERR_HW_LIMIT;
            os_unfair_lock_unlock(&g_lock);
            return false;
        }
        h.hw_index = alloc_hw_index_locked();
        if (h.hw_index < 0) {
            g_last_error = TITANOX_ERR_HW_LIMIT;
            os_unfair_lock_unlock(&g_lock);
            return false;
        }

        const int inserted_idx = g_hook_count;
        g_hooks[g_hook_count++] = h;
        rebuild_hw_fast_locked();

        if (!program_hw_all_threads_locked()) {
            // Roll back completely so failed state never poisons subsequent hooks.
            g_hook_count = inserted_idx;
            memset(&g_hooks[inserted_idx], 0, sizeof(struct titanox_hook_entry));
            rebuild_hw_fast_locked();
            (void)program_hw_all_threads_locked();
            g_last_error = TITANOX_ERR_BACKEND;
            os_unfair_lock_unlock(&g_lock);
            return false;
        }
    } else {
        if (!claim_bad_access_locked()) {
            g_last_error = TITANOX_ERR_BACKEND;
            os_unfair_lock_unlock(&g_lock);
            return false;
        }

        // Preserve original page protections (RX, RWX, --X): reuse saved prot if
        // another PAGE hook already stripped this page; otherwise query VM region.
        bool already_has_page = false;
        vm_prot_t orig_prot = (vm_prot_t)(VM_PROT_READ | VM_PROT_EXECUTE);
        for (int i = 0; i < g_hook_count; i++) {
            if (g_hooks[i].active &&
                g_hooks[i].engine == TITANOX_ENGINE_PAGE &&
                g_hooks[i].page_base == h.page_base) {
                already_has_page = true;
                orig_prot = g_hooks[i].page_orig_prot;
                break;
            }
        }
        if (!already_has_page) {
            vm_prot_t queried = 0;
            if (page_query_prot(h.page_base, &queried)) {
                orig_prot = queried;
            }
        }
        h.page_orig_prot = orig_prot;

        // If another thread is mid-Phase-2 stepping on this page, do NOT strip X
        // prematurely; mark rearm_page=true on active steppers so Phase 2 strips X
        // when the last stepper finishes.
        if (page_has_other_stepper_locked(h.page_base)) {
            for (int i = 0; i < g_step_count; i++) {
                if (g_steps[i].stepping && g_steps[i].step_page_base == h.page_base) {
                    g_steps[i].rearm_page          = true;
                    g_steps[i].step_page_orig_prot = h.page_orig_prot;
                }
            }
        } else if (!already_has_page) {
            if (!page_set_exec(h.page_base, h.page_len, h.page_orig_prot, /*exec=*/false)) {
                g_last_error = TITANOX_ERR_BACKEND;
                os_unfair_lock_unlock(&g_lock);
                return false;
            }
        }
        g_hooks[g_hook_count++] = h;
    }

    g_last_error = TITANOX_OK;
    os_unfair_lock_unlock(&g_lock);
    return true;
}

static void sanitize_steps_for_unhook_locked(uintptr_t canon_target,
                                             titanox_engine_t engine,
                                             int hw_index,
                                             uintptr_t page_base,
                                             bool page_still_needed) {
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
                e->rearm_hw &&
                e->step_hw_index == hw_index) {
                e->rearm_hw      = false;
                e->step_hw_index = -1;
                e->step_hw_bvr   = 0u;
            }
            if (engine == TITANOX_ENGINE_PAGE &&
                !page_still_needed &&
                e->rearm_page &&
                e->step_page_base == page_base) {
                e->rearm_page = false;
            }
        }

        if (!e->stepping && e->arm_depth == 0) {
            step_remove_locked(e);
        }
    }
}

bool titanox_unhook(void *target) {
    if (!target) {
        g_last_error = TITANOX_ERR_INVALID_ARG;
        return false;
    }
    uintptr_t canon_target = titanox_strip_pac((uintptr_t)target);

    os_unfair_lock_lock(&g_lock);

    int idx = -1;
    for (int i = 0; i < g_hook_count; i++) {
        if (g_hooks[i].active && g_hooks[i].target == canon_target) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        g_last_error = TITANOX_ERR_INVALID_ARG;
        os_unfair_lock_unlock(&g_lock);
        return false;
    }

    const titanox_engine_t engine    = g_hooks[idx].engine;
    const int              hw_index  = g_hooks[idx].hw_index;
    const uintptr_t        page_base = g_hooks[idx].page_base;
    const size_t           page_len  = g_hooks[idx].page_len;
    const vm_prot_t        orig_prot = g_hooks[idx].page_orig_prot;

    g_hook_count--;
    if (idx < g_hook_count) {
        g_hooks[idx] = g_hooks[g_hook_count];
    }
    memset(&g_hooks[g_hook_count], 0, sizeof(struct titanox_hook_entry));

    bool page_still_needed = false;
    if (engine == TITANOX_ENGINE_PAGE) {
        page_still_needed = page_has_active_hook_locked(page_base);
    }

    if (engine == TITANOX_ENGINE_HW) {
        tombstone_add_hw_locked(canon_target);
    } else if (!page_still_needed) {
        tombstone_add_page_locked(page_base, page_len);
    }

    sanitize_steps_for_unhook_locked(canon_target, engine, hw_index, page_base, page_still_needed);

    if (engine == TITANOX_ENGINE_HW) {
        rebuild_hw_fast_locked();
        (void)program_hw_all_threads_locked();
    } else if (!page_still_needed) {
        (void)page_set_exec(page_base, page_len, orig_prot, /*exec=*/true);
    }

    g_last_error = TITANOX_OK;
    os_unfair_lock_unlock(&g_lock);
    return true;
}

bool titanox_hook_batch(void *targets[], void *replacements[], int count) {
    if (!targets || !replacements || count <= 0) {
        g_last_error = TITANOX_ERR_INVALID_ARG;
        return false;
    }

    os_unfair_lock_lock(&g_lock);

    if (!engine_init_locked()) {
        g_last_error = TITANOX_ERR_BACKEND;
        os_unfair_lock_unlock(&g_lock);
        return false;
    }

    if (count > TITANOX_MAX_HOOKS - g_hook_count) {
        g_last_error = TITANOX_ERR_TABLE_FULL;
        os_unfair_lock_unlock(&g_lock);
        return false;
    }

    if (count > g_hw_slots - g_hot_hw.count) {
        g_last_error = TITANOX_ERR_HW_LIMIT;
        os_unfair_lock_unlock(&g_lock);
        return false;
    }

    const int saved_hook_count = g_hook_count;
    bool ok = true;

    for (int i = 0; i < count; i++) {
        uintptr_t ct = 0u;
        void     *sr = NULL;
        if (!validate_hook_addrs(targets[i], replacements[i], &ct, &sr)) {
            g_last_error = TITANOX_ERR_INVALID_ARG;
            ok = false;
            break;
        }
        bool dup = false;
        for (int j = 0; j < g_hook_count; j++) {
            if (g_hooks[j].active && g_hooks[j].target == ct) {
                dup = true;
                break;
            }
        }
        if (dup) {
            g_last_error = TITANOX_ERR_ALREADY_HOOKED;
            ok = false;
            break;
        }
        uint32_t insn = 0u;
        if (safe_read_insn(ct, &insn) && is_arm64_llsc_load(insn)) {
            g_last_error = TITANOX_ERR_LLSC_PROLOGUE;
            ok = false;
            break;
        }

        int slot = alloc_hw_index_locked();
        if (slot < 0) {
            g_last_error = TITANOX_ERR_HW_LIMIT;
            ok = false;
            break;
        }

        struct titanox_hook_entry h;
        memset(&h, 0, sizeof(h));
        h.target   = ct;
        h.replace  = sr;
        h.engine   = TITANOX_ENGINE_HW;
        h.hw_index = slot;
        h.active   = true;
        g_hooks[g_hook_count++] = h;
        rebuild_hw_fast_locked();
    }

    if (!ok || !program_hw_all_threads_locked()) {
        for (int i = saved_hook_count; i < g_hook_count; i++) {
            memset(&g_hooks[i], 0, sizeof(struct titanox_hook_entry));
        }
        g_hook_count = saved_hook_count;
        rebuild_hw_fast_locked();
        if (ok) {
            (void)program_hw_all_threads_locked();
            g_last_error = TITANOX_ERR_BACKEND;
        }
        os_unfair_lock_unlock(&g_lock);
        return false;
    }

    g_last_error = TITANOX_OK;
    os_unfair_lock_unlock(&g_lock);
    return true;
}

bool titanox_unhook_batch(void *targets[], int count) {
    if (!targets || count <= 0) {
        g_last_error = TITANOX_ERR_INVALID_ARG;
        return false;
    }

    os_unfair_lock_lock(&g_lock);

    bool all_found = true;
    bool any_hw    = false;

    for (int t = 0; t < count; t++) {
        if (!targets[t]) {
            all_found = false;
            continue;
        }
        uintptr_t canon_target = titanox_strip_pac((uintptr_t)targets[t]);
        int idx = -1;
        for (int i = 0; i < g_hook_count; i++) {
            if (g_hooks[i].active && g_hooks[i].target == canon_target) {
                idx = i;
                break;
            }
        }
        if (idx < 0) {
            all_found = false;
            continue;
        }

        const titanox_engine_t engine    = g_hooks[idx].engine;
        const int              hw_index  = g_hooks[idx].hw_index;
        const uintptr_t        page_base = g_hooks[idx].page_base;
        const size_t           page_len  = g_hooks[idx].page_len;
        const vm_prot_t        orig_prot = g_hooks[idx].page_orig_prot;

        g_hook_count--;
        if (idx < g_hook_count) {
            g_hooks[idx] = g_hooks[g_hook_count];
        }
        memset(&g_hooks[g_hook_count], 0, sizeof(struct titanox_hook_entry));

        bool page_still_needed = (engine == TITANOX_ENGINE_PAGE) &&
                                 page_has_active_hook_locked(page_base);

        if (engine == TITANOX_ENGINE_HW) {
            tombstone_add_hw_locked(canon_target);
            any_hw = true;
        } else if (!page_still_needed) {
            tombstone_add_page_locked(page_base, page_len);
            (void)page_set_exec(page_base, page_len, orig_prot, /*exec=*/true);
        }

        sanitize_steps_for_unhook_locked(canon_target, engine, hw_index,
                                         page_base, page_still_needed);
    }

    if (any_hw) {
        rebuild_hw_fast_locked();
        (void)program_hw_all_threads_locked();
    }

    g_last_error = all_found ? TITANOX_OK : TITANOX_ERR_INVALID_ARG;
    os_unfair_lock_unlock(&g_lock);
    return all_found;
}

void titanox_shutdown(void) {
    os_unfair_lock_lock(&g_lock);

    if (!g_initialized) {
        g_last_error = TITANOX_OK;
        os_unfair_lock_unlock(&g_lock);
        return;
    }

    // 1) Unhook all active hooks, record tombstones for any in-flight faults,
    //    restore PAGE protections, clear stepping state, and clear Titanox-owned
    //    HW BVR/BCR slots + MDSCR_SS across all threads (even if PAGE-only!).
    const bool had_hw = (g_hot_hw.count > 0 || g_owned_hw_mask != 0u);
    bool had_steppers = false;
    for (int i = 0; i < g_step_count; i++) {
        if (g_steps[i].stepping) {
            had_steppers = true;
            g_steps[i].stepping   = false;
            g_steps[i].rearm_hw   = false;
            g_steps[i].rearm_page = false;
        }
    }
    for (int i = 0; i < g_hook_count; i++) {
        if (!g_hooks[i].active) continue;
        if (g_hooks[i].engine == TITANOX_ENGINE_HW) {
            tombstone_add_hw_locked(g_hooks[i].target);
        } else if (g_hooks[i].engine == TITANOX_ENGINE_PAGE) {
            tombstone_add_page_locked(g_hooks[i].page_base, g_hooks[i].page_len);
            (void)page_set_exec(g_hooks[i].page_base,
                                g_hooks[i].page_len,
                                g_hooks[i].page_orig_prot,
                                /*exec=*/true);
        }
    }
    g_hook_count = 0;
    memset(g_hooks, 0, sizeof(g_hooks));
    g_hot_hw.count = 0;
    memset(g_hot_hw.entries, 0, sizeof(g_hot_hw.entries));

    if (had_hw || had_steppers) {
        (void)program_hw_all_threads_ex_locked(/*clear_all_ss=*/true);
        g_owned_hw_mask = 0u;
    }

    // 2) Restore previously saved task exception ports.
    if (g_bad_access_claimed) {
        restore_saved_ports_locked(&g_saved_bad_access_ports, EXC_MASK_BAD_ACCESS);
        g_bad_access_claimed = false;
    }
    restore_saved_ports_locked(&g_saved_bkpt_ports, EXC_MASK_BREAKPOINT);

    // 3) Tear down server receive right to wake & terminate exception_handler.
    mach_port_t server_port = g_server;
    g_server = MACH_PORT_NULL;
    pthread_t join_thread = g_exc_thread;
    const bool should_join = g_exc_thread_valid;
    g_exc_thread_valid = false;
    g_initialized = false;

    if (MACH_PORT_VALID(server_port)) {
        mach_port_deallocate(mach_task_self(), server_port);
        mach_port_mod_refs(mach_task_self(), server_port, MACH_PORT_RIGHT_RECEIVE, -1);
    }

    os_unfair_lock_unlock(&g_lock);

    // 4) Join exception server thread outside g_lock (it may be draining a msg).
    if (should_join) {
        pthread_join(join_thread, NULL);
    }

    // 5) Finalize state cleanup now that exception_handler is stopped.
    //    Keep g_tls_key alive for process lifetime so concurrent unlocked
    //    pthread_setspecific() calls in titanox_orig_arm/disarm can never race
    //    with pthread_key_delete() (thread_exit_destructor safely locks g_lock
    //    and is a fast no-op when g_step_count == 0).
    os_unfair_lock_lock(&g_lock);
    if (!g_initialized) {
        if (g_steps != g_steps_inline) {
            free(g_steps);
            g_steps = g_steps_inline;
            g_step_capacity = TITANOX_STEP_TABLE_INIT;
        }
        g_step_count = 0;
        memset(g_steps_inline, 0, sizeof(g_steps_inline));
        g_hw_tombstone_head    = 0u;
        g_hw_tombstone_count   = 0u;
        g_page_tombstone_head  = 0u;
        g_page_tombstone_count = 0u;
        titanox_atomic_store_u64(&g_exc_tid, 0u, TITANOX_MO_RELEASE);
    }
    g_last_error = TITANOX_OK;
    os_unfair_lock_unlock(&g_lock);
}

uint64_t titanox_orig_arm_token(void *target) {
    if (!target) return 0u;
    uintptr_t canon_target = titanox_strip_pac((uintptr_t)target);

    uint64_t tid = current_thread_id();
    if (tid == 0u) return 0u;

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
        return 0u;
    }

    step_entry_t *e = step_find_locked(tid);
    if (!e) {
        e = step_alloc_locked(tid);
        if (!e) {
            os_unfair_lock_unlock(&g_lock);
            return 0u;
        }
    }
    if (e->arm_depth >= TITANOX_ARM_STACK_MAX) {
        os_unfair_lock_unlock(&g_lock);
        return 0u;
    }

    uint64_t token = titanox_atomic_inc_u64(&g_arm_token_seq);
    if (token == 0u) {
        token = titanox_atomic_inc_u64(&g_arm_token_seq);
    }

    arm_frame_t *f = &e->arm_stack[e->arm_depth++];
    f->token          = token;
    f->target         = canon_target;
    f->engine         = hook_ent->engine;
    f->hw_index       = hook_ent->hw_index;
    f->page_base      = hook_ent->page_base;
    f->page_len       = hook_ent->page_len;
    f->page_orig_prot = hook_ent->page_orig_prot;

    const bool register_tls = g_tls_key_created;
    os_unfair_lock_unlock(&g_lock);

    if (register_tls) {
        (void)pthread_setspecific(g_tls_key, (void *)(uintptr_t)tid);
    }
    return token;
}

void titanox_orig_disarm_token(uint64_t token) {
    if (token == 0u) return;

    uint64_t tid = current_thread_id();
    if (tid == 0u) return;

    os_unfair_lock_lock(&g_lock);
    bool removed_entry = false;
    step_entry_t *e = step_find_locked(tid);
    if (e) {
        for (int j = e->arm_depth - 1; j >= 0; j--) {
            if (e->arm_stack[j].token == token) {
                for (int k = j; k < e->arm_depth - 1; k++) {
                    e->arm_stack[k] = e->arm_stack[k + 1];
                }
                e->arm_depth--;
                break;
            }
        }
        if (!e->stepping && e->arm_depth == 0) {
            step_remove_locked(e);
            removed_entry = true;
        }
    }
    const bool clear_tls = removed_entry && g_tls_key_created;
    os_unfair_lock_unlock(&g_lock);

    if (clear_tls) {
        (void)pthread_setspecific(g_tls_key, NULL);
    }
}

bool titanox_orig_arm(void *target) {
    return titanox_orig_arm_token(target) != 0u;
}

void titanox_orig_disarm(void *target) {
    if (!target) return;
    uintptr_t canon_target = titanox_strip_pac((uintptr_t)target);

    uint64_t tid = current_thread_id();
    if (tid == 0u) return;

    os_unfair_lock_lock(&g_lock);
    bool removed_entry = false;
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
            removed_entry = true;
        }
    }
    const bool clear_tls = removed_entry && g_tls_key_created;
    os_unfair_lock_unlock(&g_lock);

    if (clear_tls) {
        (void)pthread_setspecific(g_tls_key, NULL);
    }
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
    int c = g_hot_hw.count;
    os_unfair_lock_unlock(&g_lock);
    return c;
}

titanox_stats_t titanox_stats(void) {
    titanox_stats_t s;
    s.exceptions_handled  = titanox_atomic_load_u64(&g_diag.exceptions_handled, TITANOX_MO_RELAXED);
    s.stray_breakpoints   = titanox_atomic_load_u64(&g_diag.stray_breakpoints, TITANOX_MO_RELAXED);
    s.foreign_breakpoints = titanox_atomic_load_u64(&g_diag.foreign_breakpoints, TITANOX_MO_RELAXED);
    s.last_foreign_pc     = titanox_atomic_load_u64(&g_diag.last_foreign_pc, TITANOX_MO_RELAXED);
    uint64_t since        = titanox_atomic_load_u64(&g_diag.handler_busy_since_ticks, TITANOX_MO_RELAXED);
    uint64_t now          = since ? now_ticks() : 0u;
    s.handler_busy_ms     = (since && now >= since) ? ticks_to_ms(now - since) : 0u;
    return s;
}

#else /* !(__APPLE__ && __aarch64__) && !TITANOX_TEST_HOST_MOCK */

// Non-iOS-arm64 stub implementation so accidental compilation on other
// platforms fails gracefully instead of breaking the build.
bool titanox_hook(void *target, void *replacement, titanox_engine_t engine) {
    (void)target; (void)replacement; (void)engine;
    g_last_error = TITANOX_ERR_UNSUPPORTED;
    return false;
}
bool titanox_unhook(void *target) {
    (void)target;
    g_last_error = TITANOX_ERR_UNSUPPORTED;
    return false;
}
bool titanox_hook_batch(void *targets[], void *replacements[], int count) {
    (void)targets; (void)replacements; (void)count;
    g_last_error = TITANOX_ERR_UNSUPPORTED;
    return false;
}
bool titanox_unhook_batch(void *targets[], int count) {
    (void)targets; (void)count;
    g_last_error = TITANOX_ERR_UNSUPPORTED;
    return false;
}
void titanox_shutdown(void) {
    g_last_error = TITANOX_OK;
}
int  titanox_hw_slots(void) { return 0; }
int  titanox_active_hooks(void) { return 0; }
int  titanox_active_hw_hooks(void) { return 0; }
uint64_t titanox_orig_arm_token(void *target) { (void)target; return 0u; }
void titanox_orig_disarm_token(uint64_t token) { (void)token; }
bool titanox_orig_arm(void *target) { (void)target; return false; }
void titanox_orig_disarm(void *target) { (void)target; }
titanox_stats_t titanox_stats(void) {
    titanox_stats_t s = { 0u, 0u, 0u, 0u, 0u };
    return s;
}

#endif /* (defined(__APPLE__) && defined(__aarch64__)) || defined(TITANOX_TEST_HOST_MOCK) */
