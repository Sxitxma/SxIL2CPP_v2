// Comprehensive host-runnable Mach-mock unit test suite for Titanox
// Compiles third_party/titanox/src/hook.c + titanox_hook.h + titanox_orig.h
// directly on Windows/Linux/macOS (MSVC /W4 /WX x64 & Win32, Clang/GCC)
// against a deterministic mock Darwin/ARM64 Mach kernel.

#define TITANOX_TEST_HOST_MOCK 1
#define TITANOX_LEGACY_API     1

#include <atomic>
#include <condition_variable>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <stdlib.h>
#include <string.h>
#include <thread>
#include <unordered_map>
#include <vector>

#if !defined(_WIN32) || defined(__MINGW32__)
#include <pthread.h>
#endif

// ===========================================================================
// Deterministic Mock Darwin / Mach / ARM64 Kernel Layer
// ===========================================================================
extern "C" {

typedef uint32_t mach_port_t;
typedef uint32_t mach_port_name_t;
typedef int32_t  kern_return_t;
typedef int32_t  mach_msg_return_t;
typedef int32_t  exception_type_t;
typedef uint32_t exception_mask_t;
typedef int32_t  exception_behavior_t;
typedef int32_t  thread_state_flavor_t;
typedef int64_t *mach_exception_data_t;
typedef uint32_t mach_msg_type_number_t;
typedef uint32_t mach_msg_size_t;
typedef uint32_t mach_msg_bits_t;
typedef int32_t  mach_msg_id_t;
typedef uint32_t mach_msg_option_t;
typedef uint32_t mach_msg_timeout_t;
typedef uint32_t natural_t;
typedef natural_t *thread_state_t;
typedef int32_t  vm_prot_t;
typedef uintptr_t vm_address_t;
typedef size_t   vm_size_t;
typedef uint64_t mach_vm_address_t;
typedef uint64_t mach_vm_size_t;
typedef int32_t  boolean_t;
typedef mach_port_t *thread_act_array_t;
typedef natural_t *thread_info_t;
typedef int32_t *vm_region_info_t;

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

#define MACH_PORT_NULL                ((mach_port_t)0u)
#define MACH_PORT_VALID(p)            ((p) != MACH_PORT_NULL && (p) != 0xFFFFFFFFu)
#define MACH_PORT_RIGHT_SEND          0
#define MACH_PORT_RIGHT_RECEIVE       1
#define MACH_MSG_TYPE_COPY_SEND       19
#define MACH_MSG_TYPE_MAKE_SEND       20
#define MACH_MSG_TYPE_MAKE_SEND_ONCE  21
#define MACH_MSG_PORT_DESCRIPTOR      0

#define KERN_SUCCESS                  0
#define KERN_INVALID_ADDRESS          1
#define KERN_PROTECTION_FAILURE       2
#define KERN_INVALID_ARGUMENT         4
#define KERN_FAILURE                  5

#define MACH_MSG_SUCCESS              0
#define MACH_MSG_OPTION_NONE          0x00000000u
#define MACH_SEND_MSG                 0x00000001u
#define MACH_RCV_MSG                  0x00000002u
#define MACH_RCV_LARGE                0x00000004u
#define MACH_MSG_TIMEOUT_NONE         0u
#define MACH_SEND_INVALID_DATA        0x10000002
#define MACH_SEND_INVALID_DEST        0x10000003
#define MACH_SEND_INTERRUPTED         0x10000007
#define MACH_SEND_INVALID_HEADER      0x10000010
#define MACH_RCV_INVALID_NAME         0x10004002
#define MACH_RCV_TOO_LARGE            0x10004004
#define MACH_RCV_INTERRUPTED          0x10004005
#define MACH_RCV_PORT_CHANGED         0x10004006
#define MACH_RCV_PORT_DIED            0x10004009

#define MACH_MSGH_BITS_COMPLEX        0x80000000u
#define MACH_MSGH_BITS(remote, local) ((mach_msg_bits_t)((remote) | ((local) << 8)))

#define EXC_BAD_ACCESS                1
#define EXC_BREAKPOINT                6
#define EXC_MASK_BAD_ACCESS           (1u << EXC_BAD_ACCESS)
#define EXC_MASK_BREAKPOINT           (1u << EXC_BREAKPOINT)
#define EXC_TYPES_COUNT               14

#define EXC_ARM_BREAKPOINT            1
#define EXC_ARM_DA_DEBUG              0x102

#define EXCEPTION_DEFAULT             1
#define EXCEPTION_STATE               2
#define EXCEPTION_STATE_IDENTITY      3
#define MACH_EXCEPTION_CODES          0x80000000

#define THREAD_STATE_NONE             13
#define ARM_THREAD_STATE64            6
#define ARM_DEBUG_STATE64             15
#define THREAD_IDENTIFIER_INFO        4
#define VM_REGION_BASIC_INFO_64       9

#define VM_PROT_NONE                  0x00
#define VM_PROT_READ                  0x01
#define VM_PROT_WRITE                 0x02
#define VM_PROT_EXECUTE               0x04

#define _SC_PAGESIZE                  29

#if UINTPTR_MAX > 0xFFFFFFFFu
#define MACH_VM_MAX_ADDRESS           ((uint64_t)0x0000800000000000ULL)
#else
#define MACH_VM_MAX_ADDRESS           ((uint64_t)0xFFFF0000ULL)
#endif

typedef struct {
    uint64_t __x[29];
    uint64_t __fp;
    uint64_t __lr;
    uint64_t __sp;
    uint64_t __pc;
    uint32_t __cpsr;
    uint32_t __pad;
} arm_thread_state64_t;

#define ARM_THREAD_STATE64_COUNT \
    ((mach_msg_type_number_t)(sizeof(arm_thread_state64_t) / sizeof(natural_t)))

static inline uint64_t arm_thread_state64_get_pc(arm_thread_state64_t ts) {
    return ts.__pc;
}
#define arm_thread_state64_set_pc_fptr(ts, fptr) \
    ((ts).__pc = (uint64_t)(uintptr_t)(fptr))

typedef struct {
    uint64_t __bvr[16];
    uint64_t __bcr[16];
    uint64_t __wvr[16];
    uint64_t __wcr[16];
    uint64_t __mdscr_el1;
} arm_debug_state64_t;

#define ARM_DEBUG_STATE64_COUNT \
    ((mach_msg_type_number_t)(sizeof(arm_debug_state64_t) / sizeof(natural_t)))

typedef struct {
    uint64_t thread_id;
    uint64_t thread_handle;
    uint64_t dispatch_qaddr;
} thread_identifier_info_data_t;

#define THREAD_IDENTIFIER_INFO_COUNT \
    ((mach_msg_type_number_t)(sizeof(thread_identifier_info_data_t) / sizeof(natural_t)))

typedef struct {
    vm_prot_t protection;
    vm_prot_t max_protection;
    uint32_t  inheritance;
    boolean_t shared;
    boolean_t reserved;
    uint64_t  offset;
    int32_t   behavior;
    uint16_t  user_wired_count;
} vm_region_basic_info_data_64_t;

#define VM_REGION_BASIC_INFO_COUNT_64 \
    ((mach_msg_type_number_t)(sizeof(vm_region_basic_info_data_64_t) / sizeof(natural_t)))

#pragma pack(push, 4)
typedef struct {
    mach_msg_bits_t  msgh_bits;
    mach_msg_size_t  msgh_size;
    mach_port_t      msgh_remote_port;
    mach_port_t      msgh_local_port;
    mach_port_name_t msgh_voucher_port;
    mach_msg_id_t    msgh_id;
} mach_msg_header_t;

typedef struct {
    mach_msg_size_t msgh_descriptor_count;
} mach_msg_body_t;

typedef struct {
    mach_port_t     name;
    mach_msg_size_t pad1;
    uint16_t        pad2;
    uint8_t         disposition;
    uint8_t         type;
} mach_msg_port_descriptor_t;

typedef struct {
    uint8_t mig_vers;
    uint8_t if_vers;
    uint8_t reserved1;
    uint8_t mig_encoding;
    uint8_t int_rep;
    uint8_t char_rep;
    uint8_t float_rep;
    uint8_t reserved2;
} NDR_record_t;

typedef struct {
    mach_msg_header_t Head;
    NDR_record_t      NDR;
    kern_return_t     RetCode;
} mig_reply_error_t;

typedef struct {
    uint32_t msgh_trailer_type;
    uint32_t msgh_trailer_size;
} mach_msg_trailer_t;

typedef struct {
    uint32_t msgh_trailer_type;
    uint32_t msgh_trailer_size;
    uint32_t msgh_seqno;
    uint32_t msgh_sender[2];
    uint32_t msgh_audit[8];
    uint64_t msgh_context;
    int32_t  msgh_ad;
    uint32_t msgh_labels;
} mach_msg_max_trailer_t;
#pragma pack(pop)

#define MAX_TRAILER_SIZE sizeof(mach_msg_max_trailer_t)

static const NDR_record_t NDR_record = { 0, 0, 0, 0, 1, 0, 0, 0 };

union __RequestUnion__titanox_catch_mach_exc_subsystem {
    uint8_t raw[6000];
};

typedef boolean_t (*titanox_mig_server_fn)(mach_msg_header_t *, mach_msg_header_t *);

// Minimal spinlock/mutex wrappers for os_unfair_lock & pthreads
typedef struct {
    std::atomic_flag flag;
} os_unfair_lock;

#define OS_UNFAIR_LOCK_INIT { ATOMIC_FLAG_INIT }

static inline void os_unfair_lock_lock(os_unfair_lock *l) {
    while (l->flag.test_and_set(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
}

static inline void os_unfair_lock_unlock(os_unfair_lock *l) {
    l->flag.clear(std::memory_order_release);
}

#if defined(_WIN32) && !defined(__MINGW32__)
typedef struct {
    std::mutex *mu;
} pthread_mutex_t;

typedef struct {
    std::condition_variable *cv;
} pthread_cond_t;

static inline int pthread_mutex_init(pthread_mutex_t *m, const void *) {
    m->mu = new std::mutex();
    return 0;
}
static inline int pthread_mutex_destroy(pthread_mutex_t *m) {
    delete m->mu;
    m->mu = nullptr;
    return 0;
}
static inline int pthread_mutex_lock(pthread_mutex_t *m) {
    m->mu->lock();
    return 0;
}
static inline int pthread_mutex_unlock(pthread_mutex_t *m) {
    m->mu->unlock();
    return 0;
}
static inline int pthread_cond_init(pthread_cond_t *c, const void *) {
    c->cv = new std::condition_variable();
    return 0;
}
static inline int pthread_cond_destroy(pthread_cond_t *c) {
    delete c->cv;
    c->cv = nullptr;
    return 0;
}
static inline int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) {
    std::unique_lock<std::mutex> lk(*m->mu, std::adopt_lock);
    c->cv->wait(lk);
    lk.release();
    return 0;
}
static inline int pthread_cond_signal(pthread_cond_t *c) {
    c->cv->notify_one();
    return 0;
}
#endif

struct mock_pthread_s {
    std::thread *th;
    uint64_t     tid;
};
typedef uintptr_t titanox_mock_pthread_t;
typedef uint32_t  titanox_mock_pthread_key_t;

#undef pthread_t
#undef pthread_key_t
#undef pthread_create
#undef pthread_join
#undef pthread_threadid_np
#undef pthread_key_create
#undef pthread_setspecific
#undef sysctlbyname
#undef sysconf

#define pthread_t           titanox_mock_pthread_t
#define pthread_key_t       titanox_mock_pthread_key_t
#define pthread_create      titanox_mock_pthread_create
#define pthread_join        titanox_mock_pthread_join
#define pthread_threadid_np titanox_mock_pthread_threadid_np
#define pthread_key_create  titanox_mock_pthread_key_create
#define pthread_setspecific titanox_mock_pthread_setspecific
#define sysctlbyname        titanox_mock_sysctlbyname
#define sysconf             titanox_mock_sysconf

// Forward declarations of mock Mach/POSIX kernel routines used by hook.c
static mach_port_t   mach_task_self(void);
static mach_port_t   mach_thread_self(void);
static kern_return_t mach_port_allocate(mach_port_t task, int right, mach_port_t *name);
static kern_return_t mach_port_insert_right(mach_port_t task, mach_port_t name, mach_port_t poly, int polyPoly);
static kern_return_t mach_port_mod_refs(mach_port_t task, mach_port_t name, int right, int delta);
static kern_return_t mach_port_deallocate(mach_port_t task, mach_port_t name);
static mach_port_t   mig_get_reply_port(void);
static void          mig_dealloc_reply_port(mach_port_t port);
static kern_return_t task_swap_exception_ports(
    mach_port_t task, exception_mask_t mask, mach_port_t new_port,
    exception_behavior_t behavior, thread_state_flavor_t flavor,
    exception_mask_t *masks, mach_msg_type_number_t *masksCnt,
    mach_port_t *old_handlers, exception_behavior_t *old_behaviors,
    thread_state_flavor_t *old_flavors);
static kern_return_t task_set_exception_ports(
    mach_port_t task, exception_mask_t mask, mach_port_t new_port,
    exception_behavior_t behavior, thread_state_flavor_t flavor);
static kern_return_t task_get_state(
    mach_port_t task, thread_state_flavor_t flavor,
    thread_state_t state, mach_msg_type_number_t *cnt);
static kern_return_t task_set_state(
    mach_port_t task, thread_state_flavor_t flavor,
    thread_state_t state, mach_msg_type_number_t cnt);
static kern_return_t task_threads(
    mach_port_t task, thread_act_array_t *list, mach_msg_type_number_t *cnt);
static kern_return_t thread_info(
    mach_port_t thread, int flavor, thread_info_t out, mach_msg_type_number_t *cnt);
static kern_return_t thread_get_state(
    mach_port_t thread, thread_state_flavor_t flavor,
    thread_state_t state, mach_msg_type_number_t *cnt);
static kern_return_t thread_set_state(
    mach_port_t thread, thread_state_flavor_t flavor,
    thread_state_t state, mach_msg_type_number_t cnt);
static kern_return_t vm_protect(
    mach_port_t task, vm_address_t addr, vm_size_t size, boolean_t set_max, vm_prot_t prot);
static kern_return_t vm_deallocate(mach_port_t task, vm_address_t addr, vm_size_t size);
static kern_return_t vm_region_64(
    mach_port_t task, vm_address_t *addr, vm_size_t *size,
    int flavor, vm_region_info_t info, mach_msg_type_number_t *info_cnt,
    mach_port_t *object_name);
static kern_return_t vm_read_overwrite(
    mach_port_t task, vm_address_t addr, vm_size_t size,
    vm_address_t data, vm_size_t *outsize);
static kern_return_t mach_msg_server(
    titanox_mig_server_fn demux, mach_msg_size_t max_size,
    mach_port_t rcv_name, mach_msg_option_t options);
static mach_msg_return_t mach_msg(
    mach_msg_header_t *msg, mach_msg_option_t option,
    mach_msg_size_t send_size, mach_msg_size_t rcv_size,
    mach_port_t rcv_name, mach_msg_timeout_t timeout, mach_port_t notify);
static boolean_t titanox_mach_exc_server(mach_msg_header_t *in_h, mach_msg_header_t *out_h);
static int sysctlbyname(const char *name, void *oldp, size_t *oldlenp, void *newp, size_t newlen);
static long sysconf(int name);
static int pthread_create(pthread_t *thread, const void *attr, void *(*start)(void *), void *arg);
static int pthread_join(pthread_t thread, void **retval);
static int pthread_threadid_np(pthread_t thread, uint64_t *tid);
static int pthread_key_create(pthread_key_t *key, void (*destructor)(void *));
static int pthread_setspecific(pthread_key_t key, const void *value);
static uint64_t titanox_mock_now_ticks(void);
static bool titanox_mock_is_self_page(uintptr_t page_base, size_t page_len);

} // extern "C"

// ===========================================================================
// Mock Kernel State & Simulator
// ===========================================================================
namespace MockKernel {

constexpr size_t    kPageSize = 16384u; // iOS ARM64 16 KB page
constexpr uintptr_t kCodeBase = 0x10000000u;

struct PortInfo {
    int  send_refs = 0;
    int  recv_refs = 0;
    bool dead      = false;
};

struct ExcPortSlot {
    mach_port_t           port     = MACH_PORT_NULL;
    exception_behavior_t  behavior = EXCEPTION_DEFAULT;
    thread_state_flavor_t flavor   = THREAD_STATE_NONE;
};

struct MockThread {
    mach_port_t          port = MACH_PORT_NULL;
    uint64_t             tid  = 0;
    arm_debug_state64_t  dbg{};
    arm_thread_state64_t ts{};
    bool                 alive = true;
};

struct MockPage {
    vm_prot_t prot     = VM_PROT_READ | VM_PROT_EXECUTE;
    vm_prot_t max_prot = VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE;
};

struct ForwardRecord {
    mach_port_t            target_port = MACH_PORT_NULL;
    mach_msg_id_t          msg_id      = 0;
    exception_type_t       exception   = 0;
    mach_msg_type_number_t code_cnt    = 0;
    int64_t                code[2]     = { 0, 0 };
    int                    flavor      = 0;
    mach_msg_type_number_t state_cnt   = 0;
    arm_thread_state64_t   ts{};
};

using ForwardHandlerFn = std::function<kern_return_t(
    const ForwardRecord &req, arm_thread_state64_t *reply_ts)>;

struct State {
    std::mutex              mu;
    std::condition_variable cv;

    mach_port_t next_port  = 100u;
    mach_port_t task_port  = 1u;
    mach_port_t reply_port = 50u;
    int         hw_slots   = 6;

    std::unordered_map<mach_port_t, PortInfo>   ports;
    std::unordered_map<mach_port_t, MockThread> threads;
    std::unordered_map<uint64_t, mach_port_t>   tid_to_port;
    std::map<uintptr_t, MockPage>               pages;
    std::unordered_map<uintptr_t, uint32_t>     insns;
    arm_debug_state64_t                         task_dbg{};
    ExcPortSlot                                 exc_ports[EXC_TYPES_COUNT]{};

    // TLS key simulation
    pthread_key_t next_key = 1u;
    std::unordered_map<pthread_key_t, void (*)(void *)>              tls_dtors;
    std::unordered_map<uint64_t, std::unordered_map<pthread_key_t, void *>> tls_vals;

    // Self-page simulation
    uintptr_t mock_self_page_base = 0u;
    size_t    mock_self_page_len  = 0u;

    // Instrumentation & fault injection
    int  task_set_state_calls         = 0;
    int  vm_protect_calls             = 0;
    int  thread_info_calls            = 0;
    int  reply_port_dealloc_calls     = 0;
    bool fail_task_set_state_once     = false;
    bool fail_thread_set_state_once   = false;
    int  fail_thread_set_state_after  = -1; // fail N-th thread_set_state call (0-based)
    bool fail_swap_exc_ports_once     = false;
    bool fail_pthread_threadid_once   = false;
    bool fail_vm_protect_once         = false;
    mach_msg_return_t next_mach_msg_err = MACH_MSG_SUCCESS;
    bool truncate_next_mach_reply     = false;
    mach_msg_option_t last_server_options = 0u;
    std::atomic<uint64_t> ticks{ 1000u };

    std::function<void()> on_task_set_state;
    std::function<void()> on_vm_protect;

    // Forwarded Mach RPC tracking
    std::unordered_map<mach_port_t, ForwardHandlerFn> saved_handlers;
    std::vector<ForwardRecord>                        forwards;

    uint64_t next_tid = 1000u;
};

static State g_k;
static thread_local uint64_t g_current_mock_tid = 1u;

static void Reset(int hw_slots = 6) {
    std::lock_guard<std::mutex> lk(g_k.mu);
    g_k.next_port = 100u;
    g_k.hw_slots  = hw_slots;
    g_k.ports.clear();
    g_k.threads.clear();
    g_k.tid_to_port.clear();
    g_k.pages.clear();
    g_k.insns.clear();
    std::memset(&g_k.task_dbg, 0, sizeof(g_k.task_dbg));
    for (int i = 0; i < EXC_TYPES_COUNT; ++i) {
        g_k.exc_ports[i] = ExcPortSlot{};
    }
    g_k.tls_dtors.clear();
    g_k.tls_vals.clear();
    g_k.next_key = 1u;
    g_k.mock_self_page_base = 0u;
    g_k.mock_self_page_len  = 0u;
    g_k.task_set_state_calls = 0;
    g_k.vm_protect_calls = 0;
    g_k.thread_info_calls = 0;
    g_k.reply_port_dealloc_calls = 0;
    g_k.fail_task_set_state_once = false;
    g_k.fail_thread_set_state_once = false;
    g_k.fail_thread_set_state_after = -1;
    g_k.fail_swap_exc_ports_once = false;
    g_k.fail_pthread_threadid_once = false;
    g_k.fail_vm_protect_once = false;
    g_k.next_mach_msg_err = MACH_MSG_SUCCESS;
    g_k.truncate_next_mach_reply = false;
    g_k.last_server_options = 0u;
    g_k.on_task_set_state = nullptr;
    g_k.on_vm_protect = nullptr;
    g_k.saved_handlers.clear();
    g_k.forwards.clear();
    g_k.next_tid = 1000u;

    g_k.ports[g_k.task_port]  = PortInfo{ 1000, 1, false };
    g_k.ports[g_k.reply_port] = PortInfo{ 1000, 1, false };

    // Register main thread (tid = 1, port = 10)
    g_current_mock_tid = 1u;
    MockThread main_th{};
    main_th.port = 10u;
    main_th.tid  = 1u;
    g_k.threads[main_th.port] = main_th;
    g_k.tid_to_port[1u] = main_th.port;
    g_k.ports[main_th.port] = PortInfo{ 1, 1, false };
}

static mach_port_t AddThread(uint64_t tid) {
    std::lock_guard<std::mutex> lk(g_k.mu);
    mach_port_t p = g_k.next_port++;
    MockThread th{};
    th.port = p;
    th.tid  = tid;
    th.dbg  = g_k.task_dbg; // inherit task debug template
    g_k.threads[p] = th;
    g_k.tid_to_port[tid] = p;
    g_k.ports[p] = PortInfo{ 1, 1, false };
    return p;
}

static void SimulateThreadExit(uint64_t tid) {
    std::vector<std::pair<void (*)(void *), void *>> to_call;
    {
        std::lock_guard<std::mutex> lk(g_k.mu);
        auto it = g_k.tls_vals.find(tid);
        if (it != g_k.tls_vals.end()) {
            for (const auto &kv : it->second) {
                auto dit = g_k.tls_dtors.find(kv.first);
                if (dit != g_k.tls_dtors.end() && dit->second != nullptr && kv.second != nullptr) {
                    to_call.push_back({ dit->second, kv.second });
                }
            }
            g_k.tls_vals.erase(it);
        }
    }
    uint64_t prev_tid = g_current_mock_tid;
    g_current_mock_tid = tid;
    for (auto &fn : to_call) {
        fn.first(fn.second);
    }
    g_current_mock_tid = prev_tid;
}

static mach_port_t RegisterSavedPort(exception_type_t exc,
                                     exception_behavior_t behavior,
                                     thread_state_flavor_t flavor,
                                     ForwardHandlerFn handler) {
    std::lock_guard<std::mutex> lk(g_k.mu);
    mach_port_t p = g_k.next_port++;
    g_k.ports[p] = PortInfo{ 1, 1, false };
    g_k.exc_ports[exc] = ExcPortSlot{ p, behavior, flavor };
    g_k.saved_handlers[p] = std::move(handler);
    return p;
}

static void MapPage(uintptr_t page_base, vm_prot_t prot = VM_PROT_READ | VM_PROT_EXECUTE) {
    std::lock_guard<std::mutex> lk(g_k.mu);
    g_k.pages[page_base] = MockPage{ prot, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE };
}

static void WriteInsn(uintptr_t addr, uint32_t insn) {
    std::lock_guard<std::mutex> lk(g_k.mu);
    g_k.insns[addr] = insn;
    uintptr_t base = addr & ~(uintptr_t)(kPageSize - 1u);
    if (g_k.pages.find(base) == g_k.pages.end()) {
        g_k.pages[base] = MockPage{ VM_PROT_READ | VM_PROT_EXECUTE,
                                    VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE };
    }
}

static vm_prot_t GetPageProt(uintptr_t page_base) {
    std::lock_guard<std::mutex> lk(g_k.mu);
    auto it = g_k.pages.find(page_base);
    return it != g_k.pages.end() ? it->second.prot : VM_PROT_NONE;
}

static arm_debug_state64_t GetThreadDbg(mach_port_t th_port) {
    std::lock_guard<std::mutex> lk(g_k.mu);
    return g_k.threads.at(th_port).dbg;
}

static void SetThreadDbg(mach_port_t th_port, const arm_debug_state64_t &dbg) {
    std::lock_guard<std::mutex> lk(g_k.mu);
    g_k.threads.at(th_port).dbg = dbg;
}

static int GetSendRefs(mach_port_t p) {
    std::lock_guard<std::mutex> lk(g_k.mu);
    auto it = g_k.ports.find(p);
    return it != g_k.ports.end() ? it->second.send_refs : -999;
}

} // namespace MockKernel

// ===========================================================================
// Mock Mach/POSIX Implementations
// ===========================================================================
extern "C" {

static mach_port_t mach_task_self(void) {
    return MockKernel::g_k.task_port;
}

static mach_port_t mach_thread_self(void) {
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    auto it = MockKernel::g_k.tid_to_port.find(MockKernel::g_current_mock_tid);
    if (it == MockKernel::g_k.tid_to_port.end()) return MACH_PORT_NULL;
    MockKernel::g_k.ports[it->second].send_refs++;
    return it->second;
}

static kern_return_t mach_port_allocate(mach_port_t, int right, mach_port_t *name) {
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    mach_port_t p = MockKernel::g_k.next_port++;
    MockKernel::PortInfo info{};
    if (right == MACH_PORT_RIGHT_RECEIVE) info.recv_refs = 1;
    MockKernel::g_k.ports[p] = info;
    *name = p;
    return KERN_SUCCESS;
}

static kern_return_t mach_port_insert_right(mach_port_t, mach_port_t name, mach_port_t, int) {
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    auto it = MockKernel::g_k.ports.find(name);
    if (it == MockKernel::g_k.ports.end()) return KERN_INVALID_ARGUMENT;
    it->second.send_refs++;
    return KERN_SUCCESS;
}

static kern_return_t mach_port_mod_refs(mach_port_t, mach_port_t name, int right, int delta) {
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    auto it = MockKernel::g_k.ports.find(name);
    if (it == MockKernel::g_k.ports.end()) return KERN_INVALID_ARGUMENT;
    if (right == MACH_PORT_RIGHT_SEND) {
        it->second.send_refs += delta;
    } else if (right == MACH_PORT_RIGHT_RECEIVE) {
        it->second.recv_refs += delta;
        if (it->second.recv_refs <= 0) {
            it->second.dead = true;
            MockKernel::g_k.cv.notify_all();
        }
    }
    return KERN_SUCCESS;
}

static kern_return_t mach_port_deallocate(mach_port_t, mach_port_t name) {
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    auto it = MockKernel::g_k.ports.find(name);
    if (it == MockKernel::g_k.ports.end()) return KERN_INVALID_ARGUMENT;
    it->second.send_refs--;
    return KERN_SUCCESS;
}

static mach_port_t mig_get_reply_port(void) {
    return MockKernel::g_k.reply_port;
}

static void mig_dealloc_reply_port(mach_port_t) {
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    MockKernel::g_k.reply_port_dealloc_calls++;
}

static kern_return_t task_swap_exception_ports(
    mach_port_t, exception_mask_t mask, mach_port_t new_port,
    exception_behavior_t behavior, thread_state_flavor_t flavor,
    exception_mask_t *masks, mach_msg_type_number_t *masksCnt,
    mach_port_t *old_handlers, exception_behavior_t *old_behaviors,
    thread_state_flavor_t *old_flavors) {
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    if (MockKernel::g_k.fail_swap_exc_ports_once) {
        MockKernel::g_k.fail_swap_exc_ports_once = false;
        return KERN_FAILURE;
    }
    mach_msg_type_number_t out = 0u;
    for (int e = 0; e < EXC_TYPES_COUNT; ++e) {
        if ((mask & (1u << (unsigned)e)) != 0u) {
            if (MACH_PORT_VALID(MockKernel::g_k.exc_ports[e].port) && out < *masksCnt) {
                masks[out]         = (1u << (unsigned)e);
                old_handlers[out]  = MockKernel::g_k.exc_ports[e].port;
                old_behaviors[out] = MockKernel::g_k.exc_ports[e].behavior;
                old_flavors[out]   = MockKernel::g_k.exc_ports[e].flavor;
                // Transfer send right to caller
                MockKernel::g_k.ports[old_handlers[out]].send_refs++;
                out++;
            }
            MockKernel::g_k.exc_ports[e] = MockKernel::ExcPortSlot{ new_port, behavior, flavor };
        }
    }
    *masksCnt = out;
    return KERN_SUCCESS;
}

static kern_return_t task_set_exception_ports(
    mach_port_t, exception_mask_t mask, mach_port_t new_port,
    exception_behavior_t behavior, thread_state_flavor_t flavor) {
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    for (int e = 0; e < EXC_TYPES_COUNT; ++e) {
        if ((mask & (1u << (unsigned)e)) != 0u) {
            MockKernel::g_k.exc_ports[e] = MockKernel::ExcPortSlot{ new_port, behavior, flavor };
        }
    }
    return KERN_SUCCESS;
}

static kern_return_t task_get_state(
    mach_port_t, thread_state_flavor_t flavor,
    thread_state_t state, mach_msg_type_number_t *cnt) {
    if (flavor != ARM_DEBUG_STATE64 || *cnt < ARM_DEBUG_STATE64_COUNT) {
        return KERN_INVALID_ARGUMENT;
    }
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    std::memcpy(state, &MockKernel::g_k.task_dbg, sizeof(arm_debug_state64_t));
    *cnt = ARM_DEBUG_STATE64_COUNT;
    return KERN_SUCCESS;
}

static kern_return_t task_set_state(
    mach_port_t, thread_state_flavor_t flavor,
    thread_state_t state, mach_msg_type_number_t cnt) {
    if (flavor != ARM_DEBUG_STATE64 || cnt != ARM_DEBUG_STATE64_COUNT) {
        return KERN_INVALID_ARGUMENT;
    }
    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
        MockKernel::g_k.task_set_state_calls++;
        cb = MockKernel::g_k.on_task_set_state;
        if (MockKernel::g_k.fail_task_set_state_once) {
            MockKernel::g_k.fail_task_set_state_once = false;
            return KERN_INVALID_ARGUMENT;
        }
        std::memcpy(&MockKernel::g_k.task_dbg, state, sizeof(arm_debug_state64_t));
    }
    if (cb) cb();
    return KERN_SUCCESS;
}

static kern_return_t task_threads(
    mach_port_t, thread_act_array_t *list, mach_msg_type_number_t *cnt) {
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    mach_msg_type_number_t n = (mach_msg_type_number_t)MockKernel::g_k.threads.size();
    mach_port_t *arr = (mach_port_t *)std::malloc((size_t)n * sizeof(mach_port_t));
    if (!arr) return KERN_FAILURE;
    mach_msg_type_number_t idx = 0u;
    for (auto &kv : MockKernel::g_k.threads) {
        arr[idx++] = kv.first;
        MockKernel::g_k.ports[kv.first].send_refs++;
    }
    *list = arr;
    *cnt  = n;
    return KERN_SUCCESS;
}

static kern_return_t thread_info(
    mach_port_t thread, int flavor, thread_info_t out, mach_msg_type_number_t *cnt) {
    if (flavor != THREAD_IDENTIFIER_INFO || *cnt < THREAD_IDENTIFIER_INFO_COUNT) {
        return KERN_INVALID_ARGUMENT;
    }
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    MockKernel::g_k.thread_info_calls++;
    auto it = MockKernel::g_k.threads.find(thread);
    if (it == MockKernel::g_k.threads.end()) return KERN_INVALID_ARGUMENT;
    thread_identifier_info_data_t info{};
    info.thread_id = it->second.tid;
    std::memcpy(out, &info, sizeof(info));
    *cnt = THREAD_IDENTIFIER_INFO_COUNT;
    return KERN_SUCCESS;
}

static kern_return_t thread_get_state(
    mach_port_t thread, thread_state_flavor_t flavor,
    thread_state_t state, mach_msg_type_number_t *cnt) {
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    auto it = MockKernel::g_k.threads.find(thread);
    if (it == MockKernel::g_k.threads.end()) return KERN_INVALID_ARGUMENT;
    if (flavor == ARM_DEBUG_STATE64) {
        if (*cnt < ARM_DEBUG_STATE64_COUNT) return KERN_INVALID_ARGUMENT;
        std::memcpy(state, &it->second.dbg, sizeof(arm_debug_state64_t));
        *cnt = ARM_DEBUG_STATE64_COUNT;
        return KERN_SUCCESS;
    }
    if (flavor == ARM_THREAD_STATE64) {
        if (*cnt < ARM_THREAD_STATE64_COUNT) return KERN_INVALID_ARGUMENT;
        std::memcpy(state, &it->second.ts, sizeof(arm_thread_state64_t));
        *cnt = ARM_THREAD_STATE64_COUNT;
        return KERN_SUCCESS;
    }
    return KERN_INVALID_ARGUMENT;
}

static kern_return_t thread_set_state(
    mach_port_t thread, thread_state_flavor_t flavor,
    thread_state_t state, mach_msg_type_number_t cnt) {
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    if (MockKernel::g_k.fail_thread_set_state_once) {
        MockKernel::g_k.fail_thread_set_state_once = false;
        return KERN_INVALID_ARGUMENT;
    }
    if (MockKernel::g_k.fail_thread_set_state_after >= 0) {
        if (MockKernel::g_k.fail_thread_set_state_after == 0) {
            MockKernel::g_k.fail_thread_set_state_after = -1;
            return KERN_INVALID_ARGUMENT;
        }
        MockKernel::g_k.fail_thread_set_state_after--;
    }
    auto it = MockKernel::g_k.threads.find(thread);
    if (it == MockKernel::g_k.threads.end()) return KERN_INVALID_ARGUMENT;
    if (flavor == ARM_DEBUG_STATE64) {
        if (cnt != ARM_DEBUG_STATE64_COUNT) return KERN_INVALID_ARGUMENT;
        std::memcpy(&it->second.dbg, state, sizeof(arm_debug_state64_t));
        return KERN_SUCCESS;
    }
    if (flavor == ARM_THREAD_STATE64) {
        if (cnt != ARM_THREAD_STATE64_COUNT) return KERN_INVALID_ARGUMENT;
        std::memcpy(&it->second.ts, state, sizeof(arm_thread_state64_t));
        return KERN_SUCCESS;
    }
    return KERN_INVALID_ARGUMENT;
}

static kern_return_t vm_protect(
    mach_port_t, vm_address_t addr, vm_size_t, boolean_t, vm_prot_t prot) {
    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
        MockKernel::g_k.vm_protect_calls++;
        cb = MockKernel::g_k.on_vm_protect;
        if (MockKernel::g_k.fail_vm_protect_once) {
            MockKernel::g_k.fail_vm_protect_once = false;
            return KERN_PROTECTION_FAILURE;
        }
        uintptr_t base = (uintptr_t)addr & ~(uintptr_t)(MockKernel::kPageSize - 1u);
        auto it = MockKernel::g_k.pages.find(base);
        if (it == MockKernel::g_k.pages.end()) {
            MockKernel::g_k.pages[base] = MockKernel::MockPage{ prot, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE };
        } else {
            it->second.prot = prot;
        }
    }
    if (cb) cb();
    return KERN_SUCCESS;
}

static kern_return_t vm_deallocate(mach_port_t, vm_address_t addr, vm_size_t) {
    std::free((void *)(uintptr_t)addr);
    return KERN_SUCCESS;
}

static kern_return_t vm_region_64(
    mach_port_t, vm_address_t *addr, vm_size_t *size,
    int flavor, vm_region_info_t info, mach_msg_type_number_t *info_cnt,
    mach_port_t *object_name) {
    if (flavor != VM_REGION_BASIC_INFO_64 || *info_cnt < VM_REGION_BASIC_INFO_COUNT_64) {
        return KERN_INVALID_ARGUMENT;
    }
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    uintptr_t base = (uintptr_t)(*addr) & ~(uintptr_t)(MockKernel::kPageSize - 1u);
    auto it = MockKernel::g_k.pages.find(base);
    if (it == MockKernel::g_k.pages.end()) {
        return KERN_INVALID_ADDRESS;
    }
    vm_region_basic_info_data_64_t bi{};
    bi.protection     = it->second.prot;
    bi.max_protection = it->second.max_prot;
    std::memcpy(info, &bi, sizeof(bi));
    *addr        = (vm_address_t)base;
    *size        = (vm_size_t)MockKernel::kPageSize;
    *info_cnt    = VM_REGION_BASIC_INFO_COUNT_64;
    *object_name = MACH_PORT_NULL;
    return KERN_SUCCESS;
}

static kern_return_t vm_read_overwrite(
    mach_port_t, vm_address_t addr, vm_size_t size,
    vm_address_t data, vm_size_t *outsize) {
    if (size != sizeof(uint32_t)) return KERN_INVALID_ARGUMENT;
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    auto it = MockKernel::g_k.insns.find((uintptr_t)addr);
    uint32_t val = (it != MockKernel::g_k.insns.end()) ? it->second : 0xD503201Fu; // NOP
    std::memcpy((void *)(uintptr_t)data, &val, sizeof(val));
    *outsize = sizeof(uint32_t);
    return KERN_SUCCESS;
}

static kern_return_t mach_msg_server(
    titanox_mig_server_fn, mach_msg_size_t, mach_port_t rcv_name, mach_msg_option_t options) {
    std::unique_lock<std::mutex> lk(MockKernel::g_k.mu);
    MockKernel::g_k.last_server_options = options;
    MockKernel::g_k.cv.notify_all();
    auto it = MockKernel::g_k.ports.find(rcv_name);
    if (it == MockKernel::g_k.ports.end()) return MACH_RCV_INVALID_NAME;
    MockKernel::g_k.cv.wait(lk, [&]() {
        auto pit = MockKernel::g_k.ports.find(rcv_name);
        return pit == MockKernel::g_k.ports.end() || pit->second.dead;
    });
    return MACH_RCV_PORT_DIED;
}

static mach_msg_return_t mach_msg(
    mach_msg_header_t *msg, mach_msg_option_t,
    mach_msg_size_t send_size, mach_msg_size_t,
    mach_port_t, mach_msg_timeout_t, mach_port_t) {
    {
        std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
        if (MockKernel::g_k.next_mach_msg_err != MACH_MSG_SUCCESS) {
            mach_msg_return_t err = MockKernel::g_k.next_mach_msg_err;
            MockKernel::g_k.next_mach_msg_err = MACH_MSG_SUCCESS;
            return err;
        }
        if (MockKernel::g_k.truncate_next_mach_reply) {
            MockKernel::g_k.truncate_next_mach_reply = false;
            mach_msg_header_t trunc{};
            trunc.msgh_size = (mach_msg_size_t)sizeof(mach_msg_header_t);
            trunc.msgh_id   = msg->msgh_id + 100;
            std::memcpy(msg, &trunc, sizeof(trunc));
            return MACH_MSG_SUCCESS;
        }
    }
    // Parse exact MIG exception RPC packet built by forward_to_saved_port().
    const uint8_t *buf = (const uint8_t *)msg;
    mach_msg_header_t hdr{};
    std::memcpy(&hdr, buf, sizeof(hdr));
    size_t off = sizeof(hdr);

    const bool has_ports = (hdr.msgh_bits & MACH_MSGH_BITS_COMPLEX) != 0u;
    const bool is_64     = (hdr.msgh_id >= 2405 && hdr.msgh_id <= 2407);
    const bool has_state = (hdr.msgh_id == 2402 || hdr.msgh_id == 2403 ||
                            hdr.msgh_id == 2406 || hdr.msgh_id == 2407);

    mach_port_t req_thread = MACH_PORT_NULL;
    if (has_ports) {
        mach_msg_body_t body{};
        std::memcpy(&body, buf + off, sizeof(body));
        off += sizeof(body);
        mach_msg_port_descriptor_t td{}, kd{};
        std::memcpy(&td, buf + off, sizeof(td));
        off += sizeof(td);
        std::memcpy(&kd, buf + off, sizeof(kd));
        off += sizeof(kd);
        req_thread = td.name;
    }

    NDR_record_t ndr{};
    std::memcpy(&ndr, buf + off, sizeof(ndr));
    off += sizeof(ndr);

    MockKernel::ForwardRecord rec{};
    rec.target_port = hdr.msgh_remote_port;
    rec.msg_id      = hdr.msgh_id;
    std::memcpy(&rec.exception, buf + off, sizeof(rec.exception));
    off += sizeof(rec.exception);
    std::memcpy(&rec.code_cnt, buf + off, sizeof(rec.code_cnt));
    off += sizeof(rec.code_cnt);

    for (mach_msg_type_number_t i = 0u; i < rec.code_cnt && i < 2u; ++i) {
        if (is_64) {
            int64_t v = 0;
            std::memcpy(&v, buf + off, sizeof(v));
            off += sizeof(v);
            rec.code[i] = v;
        } else {
            int32_t v = 0;
            std::memcpy(&v, buf + off, sizeof(v));
            off += sizeof(v);
            rec.code[i] = (int64_t)v;
        }
    }

    if (has_state) {
        std::memcpy(&rec.flavor, buf + off, sizeof(rec.flavor));
        off += sizeof(rec.flavor);
        std::memcpy(&rec.state_cnt, buf + off, sizeof(rec.state_cnt));
        off += sizeof(rec.state_cnt);
        if (rec.flavor == ARM_THREAD_STATE64 && rec.state_cnt >= ARM_THREAD_STATE64_COUNT) {
            std::memcpy(&rec.ts, buf + off, sizeof(rec.ts));
        }
        off += (size_t)rec.state_cnt * sizeof(natural_t);
    }

    if (off != (size_t)send_size) {
        return MACH_SEND_INTERRUPTED;
    }

    MockKernel::ForwardHandlerFn fn;
    {
        std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
        MockKernel::g_k.forwards.push_back(rec);
        auto it = MockKernel::g_k.saved_handlers.find(hdr.msgh_remote_port);
        if (it != MockKernel::g_k.saved_handlers.end()) {
            fn = it->second;
        }
    }

    arm_thread_state64_t reply_ts = rec.ts;
    kern_return_t rc = fn ? fn(rec, &reply_ts) : KERN_FAILURE;

    // For EXCEPTION_DEFAULT, if handler modified reply_ts, update mock thread state
    // just like LLDB calling thread_set_state before replying KERN_SUCCESS.
    if (!has_state && rc == KERN_SUCCESS && MACH_PORT_VALID(req_thread)) {
        std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
        auto tit = MockKernel::g_k.threads.find(req_thread);
        if (tit != MockKernel::g_k.threads.end()) {
            tit->second.ts = reply_ts;
        }
    }

    // Write MIG reply packet back into `msg` buffer (same buffer used for rep_buf?
    // Wait: forward_to_saved_port sends req_buf and receives into rep_buf — in Mach,
    // mach_msg receives into the SAME buffer passed as `msg`! Let's check!).
    uint8_t *out = (uint8_t *)msg;
    mig_reply_error_t rep{};
    rep.Head.msgh_id   = hdr.msgh_id + 100;
    rep.Head.msgh_size = (mach_msg_size_t)sizeof(rep);
    rep.NDR            = NDR_record;
    rep.RetCode        = rc;

    if (has_state && rc == KERN_SUCCESS) {
        size_t roff = sizeof(rep);
        int rf = ARM_THREAD_STATE64;
        mach_msg_type_number_t rcnt = ARM_THREAD_STATE64_COUNT;
        std::memcpy(out + roff, &rf, sizeof(rf));
        roff += sizeof(rf);
        std::memcpy(out + roff, &rcnt, sizeof(rcnt));
        roff += sizeof(rcnt);
        std::memcpy(out + roff, &reply_ts, sizeof(reply_ts));
        roff += sizeof(reply_ts);
        rep.Head.msgh_size = (mach_msg_size_t)roff;
    }
    std::memcpy(out, &rep, sizeof(rep));
    return MACH_MSG_SUCCESS;
}

static boolean_t titanox_mach_exc_server(mach_msg_header_t *, mach_msg_header_t *) {
    return FALSE;
}

static int sysctlbyname(const char *name, void *oldp, size_t *oldlenp, void *, size_t) {
    if (name && std::strcmp(name, "hw.optional.breakpoint") == 0 && oldp && oldlenp && *oldlenp >= sizeof(int)) {
        int slots = MockKernel::g_k.hw_slots;
        std::memcpy(oldp, &slots, sizeof(slots));
        *oldlenp = sizeof(int);
        return 0;
    }
    return -1;
}

static long sysconf(int name) {
    if (name == _SC_PAGESIZE) return (long)MockKernel::kPageSize;
    return -1;
}

static int pthread_create(pthread_t *thread, const void *, void *(*start)(void *), void *arg) {
    uint64_t tid = 0u;
    {
        std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
        tid = MockKernel::g_k.next_tid++;
        mach_port_t p = MockKernel::g_k.next_port++;
        MockKernel::MockThread th{};
        th.port = p;
        th.tid  = tid;
        th.dbg  = MockKernel::g_k.task_dbg;
        MockKernel::g_k.threads[p]   = th;
        MockKernel::g_k.tid_to_port[tid] = p;
        MockKernel::g_k.ports[p]     = MockKernel::PortInfo{ 1, 1, false };
    }
    struct mock_pthread_s *p = new mock_pthread_s();
    p->tid = tid;
    p->th  = new std::thread([start, arg, tid]() {
        MockKernel::g_current_mock_tid = tid;
        (void)start(arg);
    });
    *thread = reinterpret_cast<uintptr_t>(p);
    return 0;
}

static int pthread_join(pthread_t thread, void **) {
    if (thread != 0u) {
        auto *p = reinterpret_cast<mock_pthread_s *>(thread);
        if (p->th) {
            if (p->th->joinable()) p->th->join();
            delete p->th;
        }
        delete p;
    }
    return 0;
}

static int pthread_threadid_np(pthread_t thread, uint64_t *tid) {
    if (MockKernel::g_k.fail_pthread_threadid_once) {
        MockKernel::g_k.fail_pthread_threadid_once = false;
        return -1;
    }
    if (thread != 0u) {
        const auto *p = reinterpret_cast<const mock_pthread_s *>(thread);
        *tid = p->tid;
        return 0;
    }
    *tid = MockKernel::g_current_mock_tid;
    return 0;
}

static int pthread_key_create(pthread_key_t *key, void (*destructor)(void *)) {
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    pthread_key_t k = MockKernel::g_k.next_key++;
    MockKernel::g_k.tls_dtors[k] = destructor;
    *key = k;
    return 0;
}

static int pthread_setspecific(pthread_key_t key, const void *value) {
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    if (value == nullptr) {
        MockKernel::g_k.tls_vals[MockKernel::g_current_mock_tid].erase(key);
    } else {
        MockKernel::g_k.tls_vals[MockKernel::g_current_mock_tid][key] = const_cast<void *>(value);
    }
    return 0;
}

static uint64_t titanox_mock_now_ticks(void) {
    return MockKernel::g_k.ticks.fetch_add(1u, std::memory_order_relaxed);
}

static bool titanox_mock_is_self_page(uintptr_t page_base, size_t page_len) {
    std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
    if (MockKernel::g_k.mock_self_page_len == 0u) return false;
    return page_base == MockKernel::g_k.mock_self_page_base &&
           page_len == MockKernel::g_k.mock_self_page_len;
}

} // extern "C"

// Include the REAL Titanox implementation and C++ public wrapper!
#include "../third_party/titanox/include/titanox_hook.h"
#include "../third_party/titanox/src/hook.c"

// ===========================================================================
// Test Harness Helpers
// ===========================================================================
namespace {

int g_passed = 0;
int g_failed = 0;

#define CHECK(expr)                                                               \
    do {                                                                          \
        if (expr) {                                                               \
            g_passed++;                                                           \
        } else {                                                                  \
            g_failed++;                                                           \
            std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #expr);\
        }                                                                         \
    } while (0)

struct ExcResult {
    kern_return_t          kr = KERN_FAILURE;
    arm_thread_state64_t   new_ts{};
    mach_msg_type_number_t new_cnt = 0u;
};

// Deliver an exception through the REAL MIG entry point with intentionally
// 4-byte-misaligned buffers (offset +4 mod 8) just like XNU __MigPackStructs!
ExcResult DeliverException(mach_port_t thread,
                           exception_type_t exception,
                           int64_t c0,
                           int64_t c1,
                           mach_msg_type_number_t code_cnt,
                           uintptr_t pc,
                           mach_msg_type_number_t old_cnt = ARM_THREAD_STATE64_COUNT) {
    // Bump send rights on thread & task as XNU MIG transfer does on every exception.
    {
        std::lock_guard<std::mutex> lk(MockKernel::g_k.mu);
        MockKernel::g_k.ports[thread].send_refs++;
        MockKernel::g_k.ports[MockKernel::g_k.task_port].send_refs++;
    }

    alignas(8) uint8_t old_raw[sizeof(arm_thread_state64_t) + 128];
    alignas(8) uint8_t new_raw[sizeof(arm_thread_state64_t) + 128];
    std::memset(old_raw, 0xCC, sizeof(old_raw));
    std::memset(new_raw, 0xDE, sizeof(new_raw));

    arm_thread_state64_t old_ts{};
    old_ts.__pc = (uint64_t)pc;
    old_ts.__x[0] = 0x1111u;
    old_ts.__x[1] = 0x2222u;
    std::memcpy(old_raw + 4, &old_ts, sizeof(old_ts));

    int flavor = ARM_THREAD_STATE64;
    int64_t code[2] = { c0, c1 };
    mach_msg_type_number_t new_cnt = 1296u;

    kern_return_t kr = titanox_catch_mach_exception_raise_state_identity(
        g_server,
        thread,
        MockKernel::g_k.task_port,
        exception,
        code,
        code_cnt,
        &flavor,
        (thread_state_t)(old_raw + 4),
        old_cnt,
        (thread_state_t)(new_raw + 4),
        &new_cnt);

    // On non-KERN_SUCCESS, simulate XNU mach_msg_server calling mach_msg_destroy()
    // which releases the transferred send rights for thread & task.
    if (kr != KERN_SUCCESS) {
        mach_port_deallocate(mach_task_self(), thread);
        mach_port_deallocate(mach_task_self(), MockKernel::g_k.task_port);
    }

    ExcResult r{};
    r.kr      = kr;
    r.new_cnt = new_cnt;
    if (kr == KERN_SUCCESS && new_cnt == ARM_THREAD_STATE64_COUNT) {
        std::memcpy(&r.new_ts, new_raw + 4, sizeof(r.new_ts));
    }

    // Verify tail bytes beyond ARM_THREAD_STATE64_COUNT were never overwritten!
    if (kr == KERN_SUCCESS) {
        uint8_t tail_sentinel = new_raw[4 + sizeof(arm_thread_state64_t)];
        CHECK(tail_sentinel == 0xDEu);
    }
    return r;
}

void ResetAll(int hw_slots = 6) {
    titanox_shutdown();
    MockKernel::Reset(hw_slots);
    g_hw_slots_queried = false;
    g_hw_slots = 0;
    g_tls_key_created = false;
    g_diag.exceptions_handled.store(0u);
    g_diag.stray_breakpoints.store(0u);
    g_diag.foreign_breakpoints.store(0u);
    g_diag.last_foreign_pc.store(0u);
    g_diag.handler_busy_since_ticks.store(0u);
}

// ===========================================================================
// Test 1: HW Hook Lifecycle, 6-Slot Limit, Reuse, Duplicate & Validation
// ===========================================================================
void TestHwLifecycleAndLimits() {
    ResetAll(6);
    CHECK(titanox_max_hooks() == 256u);
    CHECK(titanox::MaxTotalHooks() == 256u);

    // Querying hw_slots MUST NOT spawn exception server thread
    CHECK(titanox_hw_slots() == 6);
    CHECK(titanox::MaxHooks() == 6);
    CHECK(titanox::HwSlots() == 6);
    CHECK(!g_initialized);

    const uintptr_t p0 = MockKernel::kCodeBase;
    MockKernel::MapPage(p0);
    const uintptr_t detour_base = MockKernel::kCodeBase + 0x40000u;

    // Invalid argument checks
    CHECK(!titanox_hook(nullptr, (void *)detour_base, TITANOX_ENGINE_HW));
    CHECK(titanox_last_error() == TITANOX_ERR_INVALID_ARG);
    CHECK(!titanox_hook((void *)(p0 + 2u), (void *)detour_base, TITANOX_ENGINE_HW)); // unaligned target
    CHECK(titanox_last_error() == TITANOX_ERR_INVALID_ARG);
    CHECK(!titanox_hook((void *)p0, (void *)(detour_base + 2u), TITANOX_ENGINE_HW)); // unaligned repl
    CHECK(titanox_last_error() == TITANOX_ERR_INVALID_ARG);
    CHECK(!titanox_hook((void *)p0, (void *)p0, TITANOX_ENGINE_HW)); // target == repl
    CHECK(titanox_last_error() == TITANOX_ERR_INVALID_ARG);
    CHECK(!titanox_hook((void *)p0, (void *)detour_base, (titanox_engine_t)99));
    CHECK(titanox_last_error() == TITANOX_ERR_INVALID_ARG);
#if UINTPTR_MAX > 0xFFFFFFFFu
    CHECK(!titanox_hook((void *)(uintptr_t)0xFFFF000010000000ULL, (void *)detour_base, TITANOX_ENGINE_HW));
    CHECK(titanox_last_error() == TITANOX_ERR_INVALID_ARG);
#endif

    // Install 6 HW hooks (fills all 6 slots)
    for (int i = 0; i < 6; ++i) {
        uintptr_t t = p0 + (uintptr_t)(i * 0x100u);
        uintptr_t d = detour_base + (uintptr_t)(i * 0x100u);
        CHECK(titanox_hook((void *)t, (void *)d, TITANOX_ENGINE_HW));
        CHECK(titanox_last_error() == TITANOX_OK);
    }
    CHECK(titanox_active_hooks() == 6);
    CHECK(titanox_active_hw_hooks() == 6);
    {
        std::unique_lock<std::mutex> lk(MockKernel::g_k.mu);
        MockKernel::g_k.cv.wait_for(lk, std::chrono::milliseconds(1000), [&]() {
            return MockKernel::g_k.last_server_options != 0;
        });
        CHECK(MockKernel::g_k.last_server_options == MACH_RCV_LARGE);
    }

    // Duplicate target -> TITANOX_ERR_ALREADY_HOOKED (even when HW slots are full!)
    CHECK(!titanox_hook((void *)p0, (void *)(detour_base + 0x1000u), TITANOX_ENGINE_HW));
    CHECK(titanox_last_error() == TITANOX_ERR_ALREADY_HOOKED);

    // 7th HW hook -> TITANOX_ERR_HW_LIMIT
    CHECK(!titanox_hook((void *)(p0 + 0x700u), (void *)(detour_base + 0x700u), TITANOX_ENGINE_HW));
    CHECK(titanox_last_error() == TITANOX_ERR_HW_LIMIT);

    // Dispatch fast path: verify zero thread_info() syscalls when g_step_count == 0
    mach_port_t t2 = MockKernel::AddThread(2u);
    int ti_before = MockKernel::g_k.thread_info_calls;
    ExcResult er = DeliverException(t2, EXC_BREAKPOINT, EXC_ARM_BREAKPOINT, (int64_t)(p0 + 0x200u), 2u, p0 + 0x200u,
                                    ARM_THREAD_STATE64_COUNT + 8u);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(er.new_cnt == ARM_THREAD_STATE64_COUNT); // Exact count, no tail leak (#18)
    CHECK(er.new_ts.__pc == (uint64_t)(uintptr_t)titanox_sign_fptr((void *)(detour_base + 0x200u)));
    CHECK(MockKernel::g_k.thread_info_calls == ti_before); // Fast path skipped thread_info!

    // Slot reuse after unhook
    CHECK(titanox_unhook((void *)(p0 + 0x200u)));
    CHECK(titanox_active_hw_hooks() == 5);
    CHECK(titanox_hook((void *)(p0 + 0x700u), (void *)(detour_base + 0x700u), TITANOX_ENGINE_HW));
    CHECK(titanox_active_hw_hooks() == 6);

    // Verify exception handler thread was NEVER programmed with HW breakpoints
    uint64_t exc_tid = g_exc_tid.load();
    CHECK(exc_tid != 0u);
    mach_port_t exc_port = MockKernel::g_k.tid_to_port[exc_tid];
    arm_debug_state64_t exc_dbg = MockKernel::GetThreadDbg(exc_port);
    for (int s = 0; s < 6; ++s) {
        CHECK(exc_dbg.__bcr[s] == 0u);
    }

    // Verify Mach send right reference balance on t2
    CHECK(MockKernel::GetSendRefs(t2) == 1);
}

// ===========================================================================
// Test 2: PAGE Engine, 256 Table Limit, Original Page Protection Preservation
// ===========================================================================
void TestPageLifecycleAndProtections() {
    ResetAll(6);
    const uintptr_t page_rx  = MockKernel::kCodeBase;
    const uintptr_t page_rwx = MockKernel::kCodeBase + MockKernel::kPageSize;
    const uintptr_t page_xom = MockKernel::kCodeBase + 2u * MockKernel::kPageSize;
    const uintptr_t detour   = MockKernel::kCodeBase + 0x80000u;

    MockKernel::MapPage(page_rx,  VM_PROT_READ | VM_PROT_EXECUTE);
    MockKernel::MapPage(page_rwx, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE);
    MockKernel::MapPage(page_xom, VM_PROT_EXECUTE);

    CHECK(titanox_hook((void *)(page_rx + 0x10u),  (void *)detour, TITANOX_ENGINE_PAGE));
    CHECK(titanox_hook((void *)(page_rwx + 0x10u), (void *)(detour + 0x10u), TITANOX_ENGINE_PAGE));
    CHECK(titanox_hook((void *)(page_xom + 0x10u), (void *)(detour + 0x20u), TITANOX_ENGINE_PAGE));

    // Verify original write/read bits preserved while X was stripped!
    CHECK(MockKernel::GetPageProt(page_rx)  == VM_PROT_READ);
    CHECK(MockKernel::GetPageProt(page_rwx) == (VM_PROT_READ | VM_PROT_WRITE));
    CHECK(MockKernel::GetPageProt(page_xom) == VM_PROT_NONE);

    // PAGE hook dispatch
    mach_port_t t2 = MockKernel::AddThread(2u);
    ExcResult er = DeliverException(t2, EXC_BAD_ACCESS, KERN_PROTECTION_FAILURE, (int64_t)(page_rwx + 0x10u), 2u, page_rwx + 0x10u);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(er.new_ts.__pc == (uint64_t)(uintptr_t)titanox_sign_fptr((void *)(detour + 0x10u)));

    // Non-hook neighbor instruction on RWX page -> opens RWX, single-steps, re-strips to RW!
    er = DeliverException(t2, EXC_BAD_ACCESS, KERN_PROTECTION_FAILURE, (int64_t)(page_rwx + 0x40u), 2u, page_rwx + 0x40u);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(MockKernel::GetPageProt(page_rwx) == (VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE));
    CHECK((MockKernel::GetThreadDbg(t2).__mdscr_el1 & MDSCR_SS) != 0u);

    // Phase 2 completion -> clears MDSCR_SS and re-strips RWX -> RW
    er = DeliverException(t2, EXC_BREAKPOINT, EXC_ARM_BREAKPOINT, 0, 2u, page_rwx + 0x44u);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(MockKernel::GetPageProt(page_rwx) == (VM_PROT_READ | VM_PROT_WRITE));
    CHECK((MockKernel::GetThreadDbg(t2).__mdscr_el1 & MDSCR_SS) == 0u);

    // Unhook restores EXACT original protections!
    CHECK(titanox_unhook((void *)(page_rx + 0x10u)));
    CHECK(titanox_unhook((void *)(page_rwx + 0x10u)));
    CHECK(titanox_unhook((void *)(page_xom + 0x10u)));
    CHECK(MockKernel::GetPageProt(page_rx)  == (VM_PROT_READ | VM_PROT_EXECUTE));
    CHECK(MockKernel::GetPageProt(page_rwx) == (VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE));
    CHECK(MockKernel::GetPageProt(page_xom) == VM_PROT_EXECUTE);

    // 256 combined hook table limit -> TITANOX_ERR_TABLE_FULL
    for (int i = 0; i < 256; ++i) {
        uintptr_t target = page_rx + (uintptr_t)(i * 4u);
        CHECK(titanox_hook((void *)target, (void *)(detour + (uintptr_t)(i * 4u)), TITANOX_ENGINE_PAGE));
    }
    CHECK(titanox_active_hooks() == 256);
    CHECK(!titanox_hook((void *)(page_rx + 256u * 4u), (void *)(detour + 0x2000u), TITANOX_ENGINE_PAGE));
    CHECK(titanox_last_error() == TITANOX_ERR_TABLE_FULL);
}

// ===========================================================================
// Test 3: Unhook / Re-hook Tombstone Race (HW + PAGE + Mid-Phase-2 step_pc)
// ===========================================================================
void TestUnhookRehookTombstoneAndMidStep() {
    ResetAll(6);
    const uintptr_t p0     = MockKernel::kCodeBase;
    const uintptr_t p1     = MockKernel::kCodeBase + MockKernel::kPageSize;
    const uintptr_t detour = MockKernel::kCodeBase + 0x80000u;

    MockKernel::MapPage(p0, VM_PROT_READ | VM_PROT_EXECUTE);
    MockKernel::MapPage(p1, VM_PROT_READ | VM_PROT_EXECUTE);
    MockKernel::WriteInsn(p0 + 0x10u, 0xA9BF7BFDu); // STP x29, x30, [sp, #-16]!
    MockKernel::WriteInsn(p0 + 0x20u, 0xD4200000u); // BRK #0

    mach_port_t saved_bkpt = MockKernel::RegisterSavedPort(
        EXC_BREAKPOINT, (exception_behavior_t)(EXCEPTION_DEFAULT | MACH_EXCEPTION_CODES), ARM_THREAD_STATE64,
        [](const MockKernel::ForwardRecord &, arm_thread_state64_t *) { return KERN_SUCCESS; });
    mach_port_t saved_bad = MockKernel::RegisterSavedPort(
        EXC_BAD_ACCESS, (exception_behavior_t)(EXCEPTION_DEFAULT | MACH_EXCEPTION_CODES), ARM_THREAD_STATE64,
        [](const MockKernel::ForwardRecord &, arm_thread_state64_t *) { return KERN_SUCCESS; });
    (void)saved_bkpt;
    (void)saved_bad;

    mach_port_t t2 = MockKernel::AddThread(2u);

    // 3a) HW tombstone race: unhook fnA, then in-flight EXC_BREAKPOINT arrives -> KERN_SUCCESS!
    CHECK(titanox_hook((void *)(p0 + 0x10u), (void *)detour, TITANOX_ENGINE_HW));
    CHECK(titanox_unhook((void *)(p0 + 0x10u)));
    uint64_t stray_before = titanox_stats().stray_breakpoints;
    size_t fwd_before = MockKernel::g_k.forwards.size();
    ExcResult er = DeliverException(t2, EXC_BREAKPOINT, EXC_ARM_BREAKPOINT, (int64_t)(p0 + 0x10u), 2u, p0 + 0x10u);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(titanox_stats().stray_breakpoints == stray_before + 1u);
    CHECK(MockKernel::g_k.forwards.size() == fwd_before); // NOT forwarded as foreign

    // 3b) HW tombstone MUST NOT swallow BRK #imm at a previously unhooked address!
    MockKernel::WriteInsn(p0 + 0x10u, 0xD4200020u); // BRK #1 placed by debugger after unhook
    er = DeliverException(t2, EXC_BREAKPOINT, EXC_ARM_BREAKPOINT, (int64_t)(p0 + 0x10u), 2u, p0 + 0x10u);
    CHECK(er.kr == KERN_SUCCESS); // Handled by saved_bkpt forwarder!
    CHECK(MockKernel::g_k.forwards.size() == fwd_before + 1u);
    MockKernel::WriteInsn(p0 + 0x10u, 0xA9BF7BFDu); // restore normal insn

    // 3c) PAGE tombstone race: unhook last PAGE hook (restores RX), in-flight NX fault -> KERN_SUCCESS!
    CHECK(titanox_hook((void *)(p1 + 0x10u), (void *)detour, TITANOX_ENGINE_PAGE));
    CHECK(titanox_unhook((void *)(p1 + 0x10u)));
    CHECK(MockKernel::GetPageProt(p1) == (VM_PROT_READ | VM_PROT_EXECUTE));
    stray_before = titanox_stats().stray_breakpoints;
    fwd_before = MockKernel::g_k.forwards.size();
    er = DeliverException(t2, EXC_BAD_ACCESS, KERN_PROTECTION_FAILURE, (int64_t)(p1 + 0x40u), 2u, p1 + 0x40u);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(titanox_stats().stray_breakpoints == stray_before + 1u);
    CHECK(MockKernel::g_k.forwards.size() == fwd_before);

    // 3d) PAGE tombstone MUST NOT swallow fault if page is NOT executable!
    MockKernel::MapPage(p1, VM_PROT_READ); // genuinely non-executable
    er = DeliverException(t2, EXC_BAD_ACCESS, KERN_PROTECTION_FAILURE, (int64_t)(p1 + 0x40u), 2u, p1 + 0x40u);
    CHECK(MockKernel::g_k.forwards.size() == fwd_before + 1u);

    // 3e) Unhook + Re-hook mid-Phase-2 step_pc test!
    CHECK(titanox_hook((void *)(p0 + 0x10u), (void *)detour, TITANOX_ENGINE_HW));
    // Arm orig-call on thread 2 and trigger Phase 1
    MockKernel::g_current_mock_tid = 2u;
    CHECK(titanox_orig_arm((void *)(p0 + 0x10u)));
    MockKernel::g_current_mock_tid = 1u;
    er = DeliverException(t2, EXC_BREAKPOINT, EXC_ARM_BREAKPOINT, (int64_t)(p0 + 0x10u), 2u, p0 + 0x10u);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK((MockKernel::GetThreadDbg(t2).__mdscr_el1 & MDSCR_SS) != 0u);

    // Unhook fnA while T2 is mid-step, then IMMEDIATELY re-hook fnA!
    CHECK(titanox_unhook((void *)(p0 + 0x10u)));
    CHECK(titanox_hook((void *)(p0 + 0x10u), (void *)(detour + 0x20u), TITANOX_ENGINE_HW));

    // Verify program_hw_all_threads_locked kept fnA's HW slot DISABLED on T2 (step_pc match)
    // and preserved MDSCR_SS = 1!
    arm_debug_state64_t t2_dbg = MockKernel::GetThreadDbg(t2);
    CHECK((t2_dbg.__mdscr_el1 & MDSCR_SS) != 0u);
    int rehook_slot = -1;
    for (int s = 0; s < 6; ++s) {
        if (t2_dbg.__bvr[s] == (uint64_t)(p0 + 0x10u)) {
            rehook_slot = s;
            CHECK((t2_dbg.__bcr[s] & 1u) == 0u); // MUST remain disabled until step completes!
        }
    }
    CHECK(rehook_slot >= 0);

    // Corrupt BCR to 0 to also verify Phase 2 writes FULL BCR_ENABLE (0x1e5), never |= 1!
    t2_dbg.__bcr[rehook_slot] = 0u;
    MockKernel::SetThreadDbg(t2, t2_dbg);

    // Complete Phase 2 on T2 at p0 + 0x14
    er = DeliverException(t2, EXC_BREAKPOINT, EXC_ARM_BREAKPOINT, 0, 2u, p0 + 0x14u);
    CHECK(er.kr == KERN_SUCCESS);
    t2_dbg = MockKernel::GetThreadDbg(t2);
    CHECK((t2_dbg.__mdscr_el1 & MDSCR_SS) == 0u);
    CHECK(t2_dbg.__bvr[rehook_slot] == (uint64_t)(p0 + 0x10u));
    CHECK(t2_dbg.__bcr[rehook_slot] == BCR_ENABLE); // Full 0x1e5u restored!
}

// ===========================================================================
// Test 4: HW + PAGE Co-Located on the SAME 16 KB Page (Zero Livelock!)
// ===========================================================================
void TestHwAndPageSamePageCoLocation() {
    ResetAll(6);
    const uintptr_t p0      = MockKernel::kCodeBase;
    const uintptr_t fn_hw   = p0 + 0x100u;
    const uintptr_t fn_pg   = p0 + 0x200u;
    const uintptr_t det_hw  = MockKernel::kCodeBase + 0x80000u;
    const uintptr_t det_pg  = MockKernel::kCodeBase + 0x80100u;

    MockKernel::MapPage(p0, VM_PROT_READ | VM_PROT_EXECUTE);
    CHECK(titanox_hook((void *)fn_hw, (void *)det_hw, TITANOX_ENGINE_HW));
    CHECK(titanox_hook((void *)fn_pg, (void *)det_pg, TITANOX_ENGINE_PAGE));
    CHECK(MockKernel::GetPageProt(p0) == VM_PROT_READ); // NX stripped

    mach_port_t t2 = MockKernel::AddThread(2u);

    // 4a) Calling HW hook on NX page hits EXC_BAD_ACCESS first -> MUST dispatch directly to det_hw!
    ExcResult er = DeliverException(t2, EXC_BAD_ACCESS, KERN_PROTECTION_FAILURE, (int64_t)fn_hw, 2u, fn_hw);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(er.new_ts.__pc == (uint64_t)(uintptr_t)titanox_sign_fptr((void *)det_hw));
    CHECK(MockKernel::GetPageProt(p0) == VM_PROT_READ); // Still NX, zero step needed

    // 4b) Calling orig(fn_hw) on NX page: Phase 1 MUST accept EXC_BAD_ACCESS,
    //     open page to RX, disable fn_hw's HW slot, AND set MDSCR_SS!
    MockKernel::g_current_mock_tid = 2u;
    CHECK(titanox_orig_arm((void *)fn_hw));
    MockKernel::g_current_mock_tid = 1u;

    er = DeliverException(t2, EXC_BAD_ACCESS, KERN_PROTECTION_FAILURE, (int64_t)fn_hw, 2u, fn_hw);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(er.new_ts.__pc == (uint64_t)fn_hw); // Resumes at fn_hw to execute insn 0
    CHECK(MockKernel::GetPageProt(p0) == (VM_PROT_READ | VM_PROT_EXECUTE)); // Page RX
    arm_debug_state64_t dbg = MockKernel::GetThreadDbg(t2);
    CHECK((dbg.__mdscr_el1 & MDSCR_SS) != 0u);
    CHECK((dbg.__bcr[0] & 1u) == 0u); // HW slot disabled so it does NOT fire at fn_hw!

    // Phase 2 completes at fn_hw + 4 -> clears MDSCR_SS, re-arms HW slot, AND re-strips NX!
    er = DeliverException(t2, EXC_BREAKPOINT, EXC_ARM_BREAKPOINT, 0, 2u, fn_hw + 4u);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(MockKernel::GetPageProt(p0) == VM_PROT_READ); // Re-stripped NX!
    dbg = MockKernel::GetThreadDbg(t2);
    CHECK((dbg.__mdscr_el1 & MDSCR_SS) == 0u);
    CHECK(dbg.__bcr[0] == BCR_ENABLE); // HW slot re-armed!

    // 4c) Calling fn_pg and orig(fn_pg) on the same page also works cleanly
    er = DeliverException(t2, EXC_BAD_ACCESS, KERN_PROTECTION_FAILURE, (int64_t)fn_pg, 2u, fn_pg);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(er.new_ts.__pc == (uint64_t)(uintptr_t)titanox_sign_fptr((void *)det_pg));

    MockKernel::g_current_mock_tid = 2u;
    CHECK(titanox_orig_arm((void *)fn_pg));
    MockKernel::g_current_mock_tid = 1u;
    er = DeliverException(t2, EXC_BAD_ACCESS, KERN_PROTECTION_FAILURE, (int64_t)fn_pg, 2u, fn_pg);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(MockKernel::GetPageProt(p0) == (VM_PROT_READ | VM_PROT_EXECUTE));
    er = DeliverException(t2, EXC_BREAKPOINT, EXC_ARM_BREAKPOINT, 0, 2u, fn_pg + 4u);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(MockKernel::GetPageProt(p0) == VM_PROT_READ);
}

// ===========================================================================
// Test 5: Installing 2nd PAGE Hook While Another Thread Is Stepping (#3)
// ===========================================================================
void TestSecondPageHookDuringStep() {
    ResetAll(6);
    const uintptr_t p0     = MockKernel::kCodeBase;
    const uintptr_t fn1    = p0 + 0x100u;
    const uintptr_t fn2    = p0 + 0x200u;
    const uintptr_t neigh  = p0 + 0x300u;
    const uintptr_t detour = MockKernel::kCodeBase + 0x80000u;

    MockKernel::MapPage(p0, VM_PROT_READ | VM_PROT_EXECUTE);
    CHECK(titanox_hook((void *)fn1, (void *)detour, TITANOX_ENGINE_PAGE));
    CHECK(MockKernel::GetPageProt(p0) == VM_PROT_READ);

    mach_port_t t2 = MockKernel::AddThread(2u);
    // T2 faults on neighbor -> enters Phase 2, page p0 becomes RX
    ExcResult er = DeliverException(t2, EXC_BAD_ACCESS, KERN_PROTECTION_FAILURE, (int64_t)neigh, 2u, neigh);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(MockKernel::GetPageProt(p0) == (VM_PROT_READ | VM_PROT_EXECUTE));

    // Unhook fn1 (marks rearm_page = false on T2), then install fn2 while T2 STILL stepping!
    CHECK(titanox_unhook((void *)fn1));
    CHECK(titanox_hook((void *)fn2, (void *)(detour + 0x10u), TITANOX_ENGINE_PAGE));
    // MUST NOT have stripped X prematurely while T2 is stepping!
    CHECK(MockKernel::GetPageProt(p0) == (VM_PROT_READ | VM_PROT_EXECUTE));

    // T2 finishes Phase 2 -> NOW strips X because fn2 marked rearm_page = true!
    er = DeliverException(t2, EXC_BREAKPOINT, EXC_ARM_BREAKPOINT, 0, 2u, neigh + 4u);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(MockKernel::GetPageProt(p0) == VM_PROT_READ);
}

// ===========================================================================
// Test 6: BRK #imm, EXC_ARM_DA_DEBUG Watchpoint, & Saved-Port Chaining (#6, #7)
// ===========================================================================
void TestSubcodesAndExceptionChaining() {
    const exception_behavior_t behaviors[] = {
        (exception_behavior_t)(EXCEPTION_DEFAULT        | MACH_EXCEPTION_CODES),
        (exception_behavior_t)(EXCEPTION_STATE          | MACH_EXCEPTION_CODES),
        (exception_behavior_t)(EXCEPTION_STATE_IDENTITY | MACH_EXCEPTION_CODES),
        EXCEPTION_DEFAULT,
        EXCEPTION_STATE,
        EXCEPTION_STATE_IDENTITY,
    };
    const mach_msg_id_t expected_ids[] = { 2405, 2406, 2407, 2401, 2402, 2403 };

    for (size_t bi = 0; bi < 6; ++bi) {
        ResetAll(6);
        const uintptr_t p0     = MockKernel::kCodeBase;
        const uintptr_t detour = MockKernel::kCodeBase + 0x80000u;
        MockKernel::MapPage(p0, VM_PROT_READ | VM_PROT_EXECUTE);
        MockKernel::WriteInsn(p0 + 0x40u, 0xD4200000u); // BRK #0

        bool handler_saw_unlocked = false;
        mach_port_t saved_bkpt = MockKernel::RegisterSavedPort(
            EXC_BREAKPOINT, behaviors[bi], ARM_THREAD_STATE64,
            [&](const MockKernel::ForwardRecord &rec, arm_thread_state64_t *rep_ts) -> kern_return_t {
                // Calling titanox_active_hooks() proves g_lock is UNLOCKED during forwarding!
                handler_saw_unlocked = (titanox_active_hooks() >= 0);
                // Modify PC as LLDB or custom handler would
                rep_ts->__pc = (uint64_t)(rec.ts.__pc ? rec.ts.__pc + 4u : p0 + 0x44u);
                return KERN_SUCCESS;
            });
        mach_port_t saved_bad = MockKernel::RegisterSavedPort(
            EXC_BAD_ACCESS, behaviors[bi], ARM_THREAD_STATE64,
            [&](const MockKernel::ForwardRecord &, arm_thread_state64_t *) -> kern_return_t {
                return KERN_SUCCESS;
            });

        CHECK(titanox_hook((void *)(p0 + 0x10u), (void *)detour, TITANOX_ENGINE_HW));
        CHECK(titanox_hook((void *)(p0 + 0x20u), (void *)(detour + 0x10u), TITANOX_ENGINE_PAGE));
        mach_port_t t2 = MockKernel::AddThread(2u);

        // 6a) Hardware watchpoint (EXC_ARM_DA_DEBUG = 0x102) MUST NEVER be swallowed!
        MockKernel::g_k.forwards.clear();
        ExcResult er = DeliverException(t2, EXC_BREAKPOINT, EXC_ARM_DA_DEBUG, 0x20001000, 2u, p0 + 0x10u);
        CHECK(er.kr == KERN_SUCCESS); // Handled by saved port
        CHECK(handler_saw_unlocked);
        CHECK(MockKernel::g_k.forwards.size() == 1u);
        CHECK(MockKernel::g_k.forwards[0].target_port == saved_bkpt);
        CHECK(MockKernel::g_k.forwards[0].msg_id == expected_ids[bi]);
        CHECK(MockKernel::g_k.forwards[0].code[0] == EXC_ARM_DA_DEBUG);
        CHECK(er.new_ts.__pc == (uint64_t)(p0 + 0x44u) || er.new_ts.__pc == (uint64_t)(p0 + 0x14u));
        CHECK(titanox_stats().foreign_breakpoints == 1u);
        CHECK(titanox_stats().last_foreign_pc == (uint64_t)(p0 + 0x10u));

        // 6b) BRK #0 during Phase 2 single-step on PAGE-hooked page -> MUST NOT loop/swallow!
        //     Enter Phase 2 at p0 + 0x40 (BRK #0)
        er = DeliverException(t2, EXC_BAD_ACCESS, KERN_PROTECTION_FAILURE, (int64_t)(p0 + 0x40u), 2u, p0 + 0x40u);
        CHECK(er.kr == KERN_SUCCESS);
        CHECK((MockKernel::GetThreadDbg(t2).__mdscr_el1 & MDSCR_SS) != 0u);

        // Executing BRK #0 raises EXC_BREAKPOINT at unchanged PC p0 + 0x40 (even if code[1]==0!)
        MockKernel::g_k.forwards.clear();
        er = DeliverException(t2, EXC_BREAKPOINT, EXC_ARM_BREAKPOINT, 0, 2u, p0 + 0x40u);
        CHECK(er.kr == KERN_SUCCESS); // Forwarded to saved_bkpt!
        CHECK(MockKernel::g_k.forwards.size() == 1u);
        CHECK(MockKernel::g_k.forwards[0].target_port == saved_bkpt);
        CHECK((MockKernel::GetThreadDbg(t2).__mdscr_el1 & MDSCR_SS) == 0u); // Cleaned up!
        CHECK(MockKernel::GetPageProt(p0) == VM_PROT_READ); // NX restored!

        // 6c) Real data EXC_BAD_ACCESS (NULL deref: code[1] = 0 != pc) -> forwarded to saved_bad!
        MockKernel::g_k.forwards.clear();
        er = DeliverException(t2, EXC_BAD_ACCESS, KERN_INVALID_ADDRESS, 0, 2u, p0 + 0x80u);
        CHECK(er.kr == KERN_SUCCESS);
        CHECK(MockKernel::g_k.forwards.size() == 1u);
        CHECK(MockKernel::g_k.forwards[0].target_port == saved_bad);
        CHECK(MockKernel::g_k.forwards[0].msg_id == expected_ids[bi]);

        // 6d) titanox_shutdown() restores BOTH saved exception ports identically!
        titanox_shutdown();
        CHECK(MockKernel::g_k.exc_ports[EXC_BREAKPOINT].port     == saved_bkpt);
        CHECK(MockKernel::g_k.exc_ports[EXC_BREAKPOINT].behavior == behaviors[bi]);
        CHECK(MockKernel::g_k.exc_ports[EXC_BAD_ACCESS].port     == saved_bad);
        CHECK(MockKernel::g_k.exc_ports[EXC_BAD_ACCESS].behavior == behaviors[bi]);
    }
}

// ===========================================================================
// Test 7: Watchpoint (__wvr/__wcr) & Foreign BVR/BCR Preservation (#16)
// ===========================================================================
void TestWatchpointAndForeignBvrPreservation() {
    ResetAll(6);
    const uintptr_t p0     = MockKernel::kCodeBase;
    const uintptr_t detour = MockKernel::kCodeBase + 0x80000u;
    MockKernel::MapPage(p0);

    // Pre-populate task & threads with Sx::Watch hardware watchpoints AND a foreign BVR in slot 0!
    arm_debug_state64_t pre{};
    pre.__bvr[0] = 0x11110000u;
    pre.__bcr[0] = BCR_ENABLE;
    pre.__wvr[0] = 0x22220000u;
    pre.__wcr[0] = 0x1FFu;
    pre.__wvr[1] = 0x33330000u;
    pre.__wcr[1] = 0x1FFu;
    MockKernel::g_k.task_dbg = pre;
    mach_port_t t1 = MockKernel::g_k.tid_to_port[1u];
    MockKernel::SetThreadDbg(t1, pre);
    mach_port_t t2 = MockKernel::AddThread(2u);

    // Install 5 HW hooks -> MUST skip foreign slot 0 and allocate slots 1..5!
    for (int i = 0; i < 5; ++i) {
        CHECK(titanox_hook((void *)(p0 + (uintptr_t)(i * 0x10u)),
                           (void *)(detour + (uintptr_t)(i * 0x10u)),
                           TITANOX_ENGINE_HW));
    }
    // 6th HW hook MUST fail with TITANOX_ERR_HW_LIMIT (slot 0 belongs to foreign debugger!)
    CHECK(!titanox_hook((void *)(p0 + 0x100u), (void *)(detour + 0x100u), TITANOX_ENGINE_HW));
    CHECK(titanox_last_error() == TITANOX_ERR_HW_LIMIT);

    auto verify_preserved = [&](const arm_debug_state64_t &d) {
        CHECK(d.__bvr[0] == 0x11110000u);
        CHECK(d.__bcr[0] == BCR_ENABLE);
        CHECK(d.__wvr[0] == 0x22220000u);
        CHECK(d.__wcr[0] == 0x1FFu);
        CHECK(d.__wvr[1] == 0x33330000u);
        CHECK(d.__wcr[1] == 0x1FFu);
    };

    verify_preserved(MockKernel::g_k.task_dbg);
    verify_preserved(MockKernel::GetThreadDbg(t1));
    verify_preserved(MockKernel::GetThreadDbg(t2));

    // Unhook all & shutdown -> watchpoints & foreign BVR STILL untouched, Titanox slots 1..5 cleared!
    titanox_shutdown();
    verify_preserved(MockKernel::g_k.task_dbg);
    verify_preserved(MockKernel::GetThreadDbg(t1));
    verify_preserved(MockKernel::GetThreadDbg(t2));
    for (int s = 1; s < 6; ++s) {
        CHECK(MockKernel::g_k.task_dbg.__bcr[s] == 0u);
        CHECK(MockKernel::GetThreadDbg(t2).__bcr[s] == 0u);
    }
}

// ===========================================================================
// Test 8: arm_stack, RAII OrigGuard, TLS Exit Cleanup, Growable g_steps, OrigFn
// ===========================================================================
struct CopyOnlyArg {
    int val;
    explicit CopyOnlyArg(int v) : val(v) {}
    CopyOnlyArg(const CopyOnlyArg &o) : val(o.val) {}
    CopyOnlyArg(CopyOnlyArg &&) = delete;
};

#if !defined(TITANOX_TEST_PAC_MOCK)
static int g_host_eval_order = 0;
static int g_host_called_count = 0;

static int HostAddMoveOnly(std::unique_ptr<int> p, int &ref_out, int &&rval, CopyOnlyArg co) {
    g_host_called_count++;
    ref_out = *p + rval + co.val;
    return ref_out;
}

static int HostVariadicSum(int count, ...) {
    va_list ap;
    va_start(ap, count);
    int sum = 0;
    for (int i = 0; i < count; ++i) {
        sum += va_arg(ap, int);
    }
    va_end(ap);
    return sum;
}

static int HostZeroArg(void) {
    g_host_called_count++;
    return 77;
}

static void HostVoidZeroArg(void) {
    g_host_called_count++;
}

static void HostVoidOneArg(int x) {
    g_host_called_count += x;
}

static int g_target_eval_count = 0;
static void *GetHostZeroArgOnce(void) {
    g_target_eval_count++;
    return (void *)(uintptr_t)&HostZeroArg;
}
#endif

void TestOrigGuardTlsGrowthAndOrigFn() {
    ResetAll(6);
    const uintptr_t p0     = MockKernel::kCodeBase;
    const uintptr_t detour = MockKernel::kCodeBase + 0x80000u;
    MockKernel::MapPage(p0);

    CHECK(titanox_hook((void *)(p0 + 0x10u), (void *)detour, TITANOX_ENGINE_PAGE));
    CHECK(titanox_hook((void *)(p0 + 0x20u), (void *)(detour + 0x10u), TITANOX_ENGINE_HW));

    // 8a) arm_stack depth 8 + 9th returns false; unhooked target returns false
    MockKernel::g_current_mock_tid = 1u;
    CHECK(!titanox_orig_arm((void *)(p0 + 0x990u)));
    for (int i = 0; i < 8; ++i) {
        CHECK(titanox_orig_arm((void *)(p0 + 0x10u)));
    }
    CHECK(!titanox_orig_arm((void *)(p0 + 0x10u))); // 9th rejected cleanly!
    for (int i = 0; i < 8; ++i) {
        titanox_orig_disarm((void *)(p0 + 0x10u));
    }
    CHECK(g_step_count == 0);

    // 8b) OrigGuard RAII cleanup across 100 unconsumed PAGE RX-window calls & C++ exceptions!
    for (int i = 0; i < 100; ++i) {
        titanox::OrigGuard guard((void *)(p0 + 0x10u));
        CHECK(guard.Armed());
        // Simulate PAGE RX-window bypass (no fault consumed the frame)
    }
    CHECK(g_step_count == 0);

    try {
        titanox::OrigGuard guard((void *)(p0 + 0x20u));
        CHECK(guard.Armed());
        throw std::runtime_error("simulated unwind");
    } catch (const std::runtime_error &) {
    }
    CHECK(g_step_count == 0);

    // 8c) Thread exit TLS destructor cleans up leaked arm_stack & restores NX if stepping!
    mach_port_t t_dying = MockKernel::AddThread(55u);
    MockKernel::g_current_mock_tid = 55u;
    CHECK(titanox_orig_arm((void *)(p0 + 0x10u)));
    // Trigger Phase 1 so thread 55 is mid-step with page p0 open to RX
    ExcResult er = DeliverException(t_dying, EXC_BAD_ACCESS, KERN_PROTECTION_FAILURE, (int64_t)(p0 + 0x10u), 2u, p0 + 0x10u);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(MockKernel::GetPageProt(p0) == (VM_PROT_READ | VM_PROT_EXECUTE));
    CHECK(g_step_count == 1);

    // Dying thread exits without completing Phase 2 -> destructor purges entry & re-strips NX!
    MockKernel::SimulateThreadExit(55u);
    MockKernel::g_current_mock_tid = 1u;
    CHECK(g_step_count == 0);
    CHECK(MockKernel::GetPageProt(p0) == VM_PROT_READ);

    // 8d) Growable g_steps (> 128 simultaneous threads)
    for (uint64_t tid = 200u; tid < 350u; ++tid) {
        MockKernel::g_current_mock_tid = tid;
        CHECK(titanox_orig_arm((void *)(p0 + 0x20u)));
    }
    CHECK(g_step_count == 150);
    CHECK(g_step_capacity >= 256);
    for (uint64_t tid = 200u; tid < 350u; ++tid) {
        MockKernel::g_current_mock_tid = tid;
        titanox_orig_disarm((void *)(p0 + 0x20u));
    }
    MockKernel::g_current_mock_tid = 1u;
    CHECK(g_step_count == 0);

    // 8e) OrigFn<R(Args...)> forwarding, move-only, copy-only, arg-before-arm, null-safety, variadics
    titanox::OrigFn<int(std::unique_ptr<int>, int &, int &&, CopyOnlyArg)> fn_complex;
    CHECK(!fn_complex);
    int out_ref = -1;
    CHECK(fn_complex(std::make_unique<int>(1), out_ref, 2, CopyOnlyArg(3)) == 0); // Null safe!

#if !defined(TITANOX_TEST_PAC_MOCK)
    fn_complex.Target = (void *)(uintptr_t)&HostAddMoveOnly;
    g_host_called_count = 0;
    g_host_eval_order = 0;
    auto make_arg_before_arm = [&]() -> int {
        // Verify arm_stack is NOT armed yet while evaluating caller arguments!
        CHECK(g_step_count == 0);
        g_host_eval_order = 1;
        return 20;
    };
    int sum = fn_complex(std::make_unique<int>(10), out_ref, make_arg_before_arm(), CopyOnlyArg(30));
    CHECK(g_host_eval_order == 1);
    CHECK(g_host_called_count == 1);
    CHECK(sum == 60);
    CHECK(out_ref == 60);

    // Variadic OrigFn
    titanox::OrigFn<int(int, ...)> fn_var;
    CHECK(fn_var(3, 1, 2, 3) == 0); // Null safe!
    fn_var.Target = (void *)(uintptr_t)&HostVariadicSum;
    CHECK(fn_var(4, 10, 20, 30, 40) == 100);

    // Void null-safe OrigFn
    titanox::OrigFn<void()> fn_void;
    fn_void(); // Null safe no-op!
    fn_void.Target = (void *)(uintptr_t)&HostVoidZeroArg;
    g_host_called_count = 0;
    fn_void();
    CHECK(g_host_called_count == 1);

    // C macros: single TARGET evaluation + 0-arg forms + void forms
    g_target_eval_count = 0;
    g_host_called_count = 0;
    int r0 = TITANOX_CALL_ORIG0(int, GetHostZeroArgOnce());
    CHECK(r0 == 77);
    CHECK(g_target_eval_count == 1); // Evaluated strictly ONCE!
    CHECK(g_host_called_count == 1);

    TITANOX_CALL_ORIG_VOID0((void *)(uintptr_t)&HostVoidZeroArg);
    CHECK(g_host_called_count == 2);
    TITANOX_CALL_ORIG_VOID((int), (void *)(uintptr_t)&HostVoidOneArg, 5);
    CHECK(g_host_called_count == 7);
#endif
}

#if defined(TITANOX_TEST_PAC_MOCK)
void TestPacStripAndSign() {
    ResetAll(6);
    const uintptr_t p0     = MockKernel::kCodeBase;
    const uintptr_t raw_fn = p0 + 0x100u;
    const uintptr_t raw_dt = MockKernel::kCodeBase + 0x80000u;
    void *signed_fn = titanox_sign_fptr((void *)raw_fn);
    void *signed_dt = titanox_sign_fptr((void *)raw_dt);
    CHECK((uintptr_t)signed_fn != raw_fn);
    CHECK(titanox_strip_pac((uintptr_t)signed_fn) == raw_fn);
    CHECK(titanox::SignFunctionPtr((void *)raw_fn) == signed_fn);

    MockKernel::MapPage(p0);
    // Install with unsigned raw pointers -> BVR gets canonical address,
    // out_orig & replace get PAC-signed pointers!
    void *orig_out = nullptr;
    CHECK(titanox_hook_install((void *)raw_fn, (void *)raw_dt, &orig_out, TITANOX_ENGINE_HW));
    CHECK(orig_out == signed_fn);
    CHECK(MockKernel::g_k.task_dbg.__bvr[0] == (uint64_t)raw_fn);

    // Duplicate detection with PAC-signed pointer MUST detect already hooked!
    CHECK(!titanox_hook(signed_fn, signed_dt, TITANOX_ENGINE_HW));
    CHECK(titanox_last_error() == TITANOX_ERR_ALREADY_HOOKED);

    // Dispatch with signed PC -> strips PC, returns PAC-signed replacement!
    mach_port_t t2 = MockKernel::AddThread(2u);
    ExcResult er = DeliverException(t2, EXC_BREAKPOINT, EXC_ARM_BREAKPOINT, (int64_t)(uintptr_t)signed_fn, 2u, (uintptr_t)signed_fn);
    CHECK(er.kr == KERN_SUCCESS);
    CHECK(er.new_ts.__pc == (uint64_t)(uintptr_t)signed_dt);

    // Unhook with signed pointer succeeds!
    CHECK(titanox_unhook(signed_fn));
    CHECK(titanox_active_hooks() == 0);
}
#endif

// ===========================================================================
// Test 9: Publication Order, LL/SC Rejection, Self-Page, Rollback, Batching
// ===========================================================================
void TestPublicationLlscSelfPageRollbackAndBatch() {
    ResetAll(6);
    const uintptr_t p0     = MockKernel::kCodeBase;
    const uintptr_t detour = MockKernel::kCodeBase + 0x80000u;
    MockKernel::MapPage(p0);

    // 9a) titanox_hook_install publication order: *out_orig MUST be non-null BEFORE activation!
    void *orig_slot = nullptr;
    bool seen_published_before_hw_activate = false;
    MockKernel::g_k.on_task_set_state = [&]() {
        if (orig_slot == titanox_sign_fptr((void *)(p0 + 0x10u))) {
            seen_published_before_hw_activate = true;
        }
    };
    CHECK(titanox_hook_install((void *)(p0 + 0x10u), (void *)detour, &orig_slot, TITANOX_ENGINE_HW));
    CHECK(seen_published_before_hw_activate);
    CHECK(orig_slot == titanox_sign_fptr((void *)(p0 + 0x10u)));
    MockKernel::g_k.on_task_set_state = nullptr;

    // On failure, *out_orig MUST be cleared to NULL!
    void *fail_orig = (void *)(uintptr_t)0x1234u;
    CHECK(!titanox_hook_install((void *)(p0 + 0x10u), (void *)detour, &fail_orig, TITANOX_ENGINE_HW));
    CHECK(fail_orig == nullptr);

    // 9b) LL/SC prologue rejection (all ARMv8-A exclusive load variants!)
    const uint32_t llsc_insns[] = {
        0x085F7C20u, // LDXRB w0, [x1]
        0x085FFC20u, // LDAXRB w0, [x1]
        0x485F7C20u, // LDXRH w0, [x1]
        0x485FFC20u, // LDAXRH w0, [x1]
        0x885F7C20u, // LDXR w0, [x1]
        0x885FFC20u, // LDAXR w0, [x1]
        0xC85F7C20u, // LDXR x0, [x1]
        0xC85FFC20u, // LDAXR x0, [x1]
        0x887F0440u, // LDXP w0, w1, [x2]
        0x887F8440u, // LDAXP w0, w1, [x2]
        0xC87F0440u, // LDXP x0, x1, [x2]
        0xC87F8440u, // LDAXP x0, x1, [x2]
    };
    for (size_t i = 0; i < sizeof(llsc_insns) / sizeof(llsc_insns[0]); ++i) {
        uintptr_t addr = p0 + 0x100u + (uintptr_t)(i * 4u);
        MockKernel::WriteInsn(addr, llsc_insns[i]);
        CHECK(!titanox_hook((void *)addr, (void *)detour, TITANOX_ENGINE_HW));
        CHECK(titanox_last_error() == TITANOX_ERR_LLSC_PROLOGUE);
    }

    // Non-exclusive LDAR, STXR, STP, PACIBSP MUST be accepted!
    const uint32_t ok_insns[] = {
        0xC8DFFC20u, // LDAR x0, [x1] (o2=1, non-exclusive)
        0xC8027C20u, // STXR w2, x0, [x1] (L=0)
        0xA9BF7BFDu, // STP x29, x30, [sp, #-16]!
        0xD503237Fu, // PACIBSP
    };
    for (size_t i = 0; i < sizeof(ok_insns) / sizeof(ok_insns[0]); ++i) {
        uintptr_t addr = p0 + 0x200u + (uintptr_t)(i * 4u);
        MockKernel::WriteInsn(addr, ok_insns[i]);
        CHECK(titanox_hook((void *)addr, (void *)detour, TITANOX_ENGINE_PAGE));
    }

    // 9c) Self-page rejection for PAGE engine -> TITANOX_ERR_SELF_PAGE
    const uintptr_t self_pg = MockKernel::kCodeBase + 0x10000u;
    MockKernel::MapPage(self_pg);
    MockKernel::g_k.mock_self_page_base = self_pg;
    MockKernel::g_k.mock_self_page_len  = MockKernel::kPageSize;
    CHECK(!titanox_hook((void *)(self_pg + 0x40u), (void *)detour, TITANOX_ENGINE_PAGE));
    CHECK(titanox_last_error() == TITANOX_ERR_SELF_PAGE);

    // Also test real function address in hook.c (if 4-byte aligned on host)
    uintptr_t real_self_fn = (uintptr_t)&titanox_hook;
    if ((real_self_fn & 3u) == 0u) {
        CHECK(!titanox_hook((void *)real_self_fn, (void *)detour, TITANOX_ENGINE_PAGE));
        CHECK(titanox_last_error() == TITANOX_ERR_SELF_PAGE);
    }

    // 9d) task_set_state failure rollback (no table corruption / no poisoning!)
    ResetAll(6);
    MockKernel::MapPage(p0);
    MockKernel::g_k.fail_task_set_state_once = true;
    CHECK(!titanox_hook((void *)(p0 + 0x10u), (void *)detour, TITANOX_ENGINE_HW));
    CHECK(titanox_last_error() == TITANOX_ERR_BACKEND);
    CHECK(titanox_active_hooks() == 0);
    CHECK(titanox_active_hw_hooks() == 0);
    // Subsequent valid hook succeeds cleanly (no poisoned state!)
    CHECK(titanox_hook((void *)(p0 + 0x10u), (void *)detour, TITANOX_ENGINE_HW));
    CHECK(titanox_active_hw_hooks() == 1);

    // 9e) engine_init_locked failure recovery (task_swap_exception_ports fails -> joins thread & resets!)
    ResetAll(6);
    MockKernel::MapPage(p0);
    MockKernel::g_k.fail_swap_exc_ports_once = true;
    CHECK(!titanox_hook((void *)(p0 + 0x10u), (void *)detour, TITANOX_ENGINE_HW));
    CHECK(titanox_last_error() == TITANOX_ERR_BACKEND);
    CHECK(!g_initialized);
    CHECK(g_exc_tid.load() == 0u);
    CHECK(g_server == MACH_PORT_NULL);
    // Retry succeeds cleanly!
    CHECK(titanox_hook((void *)(p0 + 0x10u), (void *)detour, TITANOX_ENGINE_HW));
    CHECK(g_initialized);

    // 9f) Batched titanox_hook_batch / titanox_unhook_batch & legacy static inline aliases:
    //     MUST perform only a SINGLE task_set_state sweep per batch!
    ResetAll(6);
    MockKernel::MapPage(p0);
    void *targets[4] = {
        (void *)(p0 + 0x10u),
        (void *)(p0 + 0x20u),
        (void *)(p0 + 0x30u),
        (void *)(p0 + 0x40u),
    };
    void *repls[4] = {
        (void *)(detour + 0x10u),
        (void *)(detour + 0x20u),
        (void *)(detour + 0x30u),
        (void *)(detour + 0x40u),
    };
    int before_sweeps = MockKernel::g_k.task_set_state_calls;
    CHECK(hook(targets, repls, 4));
    CHECK(MockKernel::g_k.task_set_state_calls == before_sweeps + 1); // Single sweep for 4 hooks!
    CHECK(titanox_active_hw_hooks() == 4);

    before_sweeps = MockKernel::g_k.task_set_state_calls;
    CHECK(unhook(targets, 4));
    CHECK(MockKernel::g_k.task_set_state_calls == before_sweeps + 1); // Single sweep for 4 unhooks!
    CHECK(titanox_active_hw_hooks() == 0);

    // Clean shutdown + re-init verification
    titanox_shutdown();
    CHECK(!g_initialized);
    CHECK(titanox_hook((void *)(p0 + 0x10u), (void *)detour, TITANOX_ENGINE_HW));
    CHECK(g_initialized);

    // 9g) Phase 1 thread_set_step failure rollback: MUST NOT leave stepping=true or page RX!
    CHECK(titanox_hook((void *)(p0 + 0x50u), (void *)(detour + 0x50u), TITANOX_ENGINE_PAGE));
    CHECK(MockKernel::GetPageProt(p0) == VM_PROT_READ);
    mach_port_t t2 = MockKernel::AddThread(2u);
    MockKernel::g_current_mock_tid = 2u;
    CHECK(titanox_orig_arm((void *)(p0 + 0x50u)));
    MockKernel::g_current_mock_tid = 1u;
    MockKernel::g_k.fail_thread_set_state_once = true;
    ExcResult fail_er = DeliverException(t2, EXC_BAD_ACCESS, KERN_PROTECTION_FAILURE, (int64_t)(p0 + 0x50u), 2u, p0 + 0x50u);
    CHECK(fail_er.kr == KERN_FAILURE);
    CHECK(MockKernel::GetPageProt(p0) == VM_PROT_READ); // Rolled back NX!
    // Verify T2 is NOT stuck stepping
    step_entry_t *t2_st = step_find_locked(2u);
    CHECK(t2_st != nullptr && !t2_st->stepping);
    MockKernel::g_current_mock_tid = 2u;
    titanox_orig_disarm((void *)(p0 + 0x50u));
    MockKernel::g_current_mock_tid = 1u;
    CHECK(g_step_count == 0);

    // 9h) pthread_threadid_np failure fallback to mach_thread_self()
    MockKernel::g_k.fail_pthread_threadid_once = true;
    CHECK(titanox_orig_arm((void *)(p0 + 0x50u)));
    titanox_orig_disarm((void *)(p0 + 0x50u));
    CHECK(g_step_count == 0);

    // 9i) OrigGuard move semantics (moves ownership without double disarm)
    {
        titanox::OrigGuard g1((void *)(p0 + 0x50u));
        CHECK(g1.Armed());
        titanox::OrigGuard g2(std::move(g1));
        CHECK(!g1.Armed());
        CHECK(g2.Armed());
        titanox::OrigGuard g3(nullptr);
        CHECK(!g3.Armed());
        g3 = std::move(g2);
        CHECK(!g2.Armed());
        CHECK(g3.Armed());
        CHECK(g_step_count == 1);
    }
    CHECK(g_step_count == 0);

    // 9j) Batch install rollback on LL/SC in middle of batch
    ResetAll(6);
    MockKernel::MapPage(p0);
    MockKernel::WriteInsn(p0 + 0x30u, 0xC85FFC20u); // LDAXR x0, [x1]
    CHECK(!titanox_hook_batch(targets, repls, 4));
    CHECK(titanox_last_error() == TITANOX_ERR_LLSC_PROLOGUE);
    CHECK(titanox_active_hooks() == 0);

    // 9k) Reject bad flavor / too-small old_stateCnt cleanly
    {
        int bad_flavor = 999;
        natural_t dummy_state[ARM_THREAD_STATE64_COUNT] = { 0u };
        mach_msg_type_number_t out_cnt = 1296u;
        int64_t code[2] = { EXC_ARM_BREAKPOINT, 0 };
        CHECK(handle_state_identity(
                  MockKernel::g_k.tid_to_port[1u], MockKernel::g_k.task_port,
                  EXC_BREAKPOINT, code, 2u, &bad_flavor,
                  dummy_state, ARM_THREAD_STATE64_COUNT, dummy_state, &out_cnt) == KERN_FAILURE);
        int good_flavor = ARM_THREAD_STATE64;
        CHECK(handle_state_identity(
                  MockKernel::g_k.tid_to_port[1u], MockKernel::g_k.task_port,
                  EXC_BREAKPOINT, code, 2u, &good_flavor,
                  dummy_state, ARM_THREAD_STATE64_COUNT - 1u, dummy_state, &out_cnt) == KERN_FAILURE);
    }

    // 9l) Partial HW rollback leak test (#3): task_set_state + thread #1 succeed,
    //     then thread #2 fails with KERN_INVALID_ARGUMENT -> rollback MUST wipe the
    //     failed slot from BOTH task_dbg AND thread #1 and NOT leak it as foreign!
    ResetAll(6);
    MockKernel::MapPage(p0);
    mach_port_t th1 = MockKernel::g_k.tid_to_port[1u];
    mach_port_t th2 = MockKernel::AddThread(2u);
    MockKernel::g_k.fail_thread_set_state_after = 1; // let 1st thread succeed, fail 2nd!
    CHECK(!titanox_hook((void *)(p0 + 0x10u), (void *)detour, TITANOX_ENGINE_HW));
    CHECK(titanox_last_error() == TITANOX_ERR_BACKEND);
    CHECK(titanox_active_hw_hooks() == 0);
    CHECK(MockKernel::g_k.task_dbg.__bcr[0] == 0u);
    CHECK(MockKernel::g_k.task_dbg.__bvr[0] == 0u);
    CHECK(MockKernel::GetThreadDbg(th1).__bcr[0] == 0u);
    CHECK(MockKernel::GetThreadDbg(th2).__bcr[0] == 0u);
    // All 6 slots must STILL be available (slot 0 NOT leaked as foreign)!
    for (int i = 0; i < 6; ++i) {
        CHECK(titanox_hook((void *)(p0 + (uintptr_t)(i * 0x10u)),
                           (void *)(detour + (uintptr_t)(i * 0x10u)),
                           TITANOX_ENGINE_HW));
    }
    CHECK(titanox_active_hw_hooks() == 6);

    // 9m) titanox_shutdown() MUST clear MDSCR_SS even for PAGE-only active steppers (#5)!
    ResetAll(6);
    MockKernel::MapPage(p0);
    // Pre-set a watchpoint to confirm clearing MDSCR_SS still preserves __wvr/__wcr!
    arm_debug_state64_t wp{};
    wp.__wvr[0] = 0x55550000u;
    wp.__wcr[0] = 0x1FFu;
    MockKernel::g_k.task_dbg = wp;
    mach_port_t pg_th = MockKernel::AddThread(7u);
    CHECK(titanox_hook((void *)(p0 + 0x10u), (void *)detour, TITANOX_ENGINE_PAGE));
    ExcResult pg_er = DeliverException(pg_th, EXC_BAD_ACCESS, KERN_PROTECTION_FAILURE, (int64_t)(p0 + 0x80u), 2u, p0 + 0x80u);
    CHECK(pg_er.kr == KERN_SUCCESS);
    CHECK((MockKernel::GetThreadDbg(pg_th).__mdscr_el1 & MDSCR_SS) != 0u);
    titanox_shutdown();
    CHECK((MockKernel::GetThreadDbg(pg_th).__mdscr_el1 & MDSCR_SS) == 0u); // Cleared!
    CHECK(MockKernel::GetThreadDbg(pg_th).__wvr[0] == 0x55550000u);       // Watchpoint preserved!
    CHECK(MockKernel::GetThreadDbg(pg_th).__wcr[0] == 0x1FFu);

    // 9n) Nested same-target OrigGuard token isolation (#6):
    //     Inner guard consumed by Phase 1 MUST NOT pop outer unconsumed guard for same target!
    ResetAll(6);
    MockKernel::MapPage(p0);
    CHECK(titanox_hook((void *)(p0 + 0x10u), (void *)detour, TITANOX_ENGINE_HW));
    mach_port_t th_nest = MockKernel::AddThread(9u);
    MockKernel::g_current_mock_tid = 9u;
    {
        titanox::OrigGuard outer((void *)(p0 + 0x10u));
        CHECK(outer.Armed());
        {
            titanox::OrigGuard inner((void *)(p0 + 0x10u));
            CHECK(inner.Armed());
            CHECK(inner.Token() != outer.Token());
            // Phase 1 consumes ONLY inner (top of stack)
            ExcResult r1 = DeliverException(th_nest, EXC_BREAKPOINT, EXC_ARM_BREAKPOINT, (int64_t)(p0 + 0x10u), 2u, p0 + 0x10u);
            CHECK(r1.kr == KERN_SUCCESS);
            // Phase 2 completes inner single-step
            ExcResult r2 = DeliverException(th_nest, EXC_BREAKPOINT, EXC_ARM_BREAKPOINT, 0, 2u, p0 + 0x14u);
            CHECK(r2.kr == KERN_SUCCESS);
        } // ~inner() calls titanox_orig_disarm_token(inner.Token()) -> MUST be a no-op!
        step_entry_t *se = step_find_locked(9u);
        CHECK(se != nullptr && se->arm_depth == 1);
        CHECK(se != nullptr && se->arm_stack[0].token == outer.Token());
    } // ~outer() pops outer's token cleanly
    CHECK(g_step_count == 0);
    MockKernel::g_current_mock_tid = 1u;

    // 9o) MIG reply port dealloc policy & truncated reply guard (#4)
    ResetAll(6);
    MockKernel::MapPage(p0);
    (void)MockKernel::RegisterSavedPort(
        EXC_BREAKPOINT, (exception_behavior_t)(EXCEPTION_DEFAULT | MACH_EXCEPTION_CODES), ARM_THREAD_STATE64,
        [](const MockKernel::ForwardRecord &, arm_thread_state64_t *) { return KERN_SUCCESS; });
    CHECK(titanox_hook((void *)(p0 + 0x10u), (void *)detour, TITANOX_ENGINE_HW));
    mach_port_t th_fwd = MockKernel::AddThread(11u);

    // MACH_RCV_TOO_LARGE -> MUST dealloc reply port!
    MockKernel::g_k.reply_port_dealloc_calls = 0;
    MockKernel::g_k.next_mach_msg_err = MACH_RCV_TOO_LARGE;
    CHECK(DeliverException(th_fwd, EXC_BREAKPOINT, EXC_ARM_DA_DEBUG, 0x9999, 2u, p0 + 0x10u).kr == KERN_FAILURE);
    CHECK(MockKernel::g_k.reply_port_dealloc_calls == 1);

    // MACH_RCV_PORT_DIED -> MUST dealloc reply port!
    MockKernel::g_k.next_mach_msg_err = MACH_RCV_PORT_DIED;
    CHECK(DeliverException(th_fwd, EXC_BREAKPOINT, EXC_ARM_DA_DEBUG, 0x9999, 2u, p0 + 0x10u).kr == KERN_FAILURE);
    CHECK(MockKernel::g_k.reply_port_dealloc_calls == 2);

    // MACH_SEND_INVALID_DEST -> pre-send error, MUST NOT dealloc reply port!
    MockKernel::g_k.next_mach_msg_err = MACH_SEND_INVALID_DEST;
    CHECK(DeliverException(th_fwd, EXC_BREAKPOINT, EXC_ARM_DA_DEBUG, 0x9999, 2u, p0 + 0x10u).kr == KERN_FAILURE);
    CHECK(MockKernel::g_k.reply_port_dealloc_calls == 2);

    // Truncated reply (msgh_size < sizeof(mig_reply_error_t)) -> safely returns KERN_FAILURE!
    MockKernel::g_k.truncate_next_mach_reply = true;
    CHECK(DeliverException(th_fwd, EXC_BREAKPOINT, EXC_ARM_DA_DEBUG, 0x9999, 2u, p0 + 0x10u).kr == KERN_FAILURE);

    titanox_shutdown();
}

} // namespace

int main() {
    TestHwLifecycleAndLimits();
    TestPageLifecycleAndProtections();
    TestUnhookRehookTombstoneAndMidStep();
    TestHwAndPageSamePageCoLocation();
    TestSecondPageHookDuringStep();
    TestSubcodesAndExceptionChaining();
    TestWatchpointAndForeignBvrPreservation();
    TestOrigGuardTlsGrowthAndOrigFn();
    TestPublicationLlscSelfPageRollbackAndBatch();
#if defined(TITANOX_TEST_PAC_MOCK)
    TestPacStripAndSign();
#endif

    std::printf("[TestTitanox] PASSED=%d FAILED=%d\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
