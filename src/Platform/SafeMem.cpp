#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

#if SX_PLATFORM_WINDOWS
    #if !defined(_MSC_VER)
        #ifndef __USE_MINGW_SETJMP_NON_SEH
            #define __USE_MINGW_SETJMP_NON_SEH 1
        #endif
        #include <mutex>
        #include <setjmp.h>
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#elif SX_PLATFORM_IOS
    #include <mach/mach.h>
    #include <mutex>
    #include <setjmp.h>
    #include <signal.h>
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    #include <cerrno>
    #include <cstdlib>
    #include <fcntl.h>
    #include <mutex>
    #include <pthread.h>
    #include <setjmp.h>
    #include <signal.h>
    #include <sys/syscall.h>
    #include <sys/uio.h>
    #include <unistd.h>
#endif

#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
    #define SX_SAFEMEM_SANITIZER_ACTIVE 1
#elif defined(__has_feature)
    #if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
        #define SX_SAFEMEM_SANITIZER_ACTIVE 1
    #else
        #define SX_SAFEMEM_SANITIZER_ACTIVE 0
    #endif
#else
    #define SX_SAFEMEM_SANITIZER_ACTIVE 0
#endif

namespace Sx::Platform::SafeMem {

namespace {

// Reject null-page reads (< 4 KB) early while allowing non-null unmapped addresses
// such as 0x1000 to exercise real kernel / SEH / signal-guard probing.
constexpr uintptr_t kNullPageLimit = 0x1000u;

bool ValidateRange(const void* addr, size_t size) noexcept {
    if (addr == nullptr || size == 0u) {
        return false;
    }
    const uintptr_t start = reinterpret_cast<uintptr_t>(addr);
    if (start < kNullPageLimit) {
        return false;
    }
    if (start > (std::numeric_limits<uintptr_t>::max)() - size) {
        return false;
    }
    return true;
}

#if (SX_PLATFORM_WINDOWS && !defined(_MSC_VER)) || SX_PLATFORM_POSIX
SX_NOINLINE void CopyBytesVolatile(const void* src, void* dst, size_t size) noexcept {
    const volatile uint8_t* s = static_cast<const volatile uint8_t*>(src);
    auto*                   d = static_cast<uint8_t*>(dst);
    for (size_t i = 0u; i < size; ++i) {
        d[i] = s[i];
    }
}
#endif

#if SX_PLATFORM_WINDOWS

DWORD FilterReadException(DWORD code) noexcept {
    if (code == EXCEPTION_ACCESS_VIOLATION ||
        code == EXCEPTION_IN_PAGE_ERROR ||
        code == EXCEPTION_DATATYPE_MISALIGNMENT) {
        return EXCEPTION_EXECUTE_HANDLER;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

DWORD FilterCallException(DWORD code) noexcept {
    if (code == EXCEPTION_ACCESS_VIOLATION ||
        code == EXCEPTION_IN_PAGE_ERROR ||
        code == EXCEPTION_DATATYPE_MISALIGNMENT ||
        code == EXCEPTION_ILLEGAL_INSTRUCTION ||
        code == EXCEPTION_PRIV_INSTRUCTION ||
        code == EXCEPTION_INT_DIVIDE_BY_ZERO) {
        return EXCEPTION_EXECUTE_HANDLER;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

#if defined(_MSC_VER)

__declspec(thread) int g_sehGuardDepth = 0;

SX_NOINLINE bool SehTryReadBytes(const void* addr, void* out, size_t size) noexcept {
    ++g_sehGuardDepth;
    __try {
        std::memcpy(out, addr, size);
        --g_sehGuardDepth;
        return true;
    } __except (FilterReadException(GetExceptionCode())) {
        --g_sehGuardDepth;
        return false;
    }
}

SX_NOINLINE bool SehSafeCall(void (*fn)(void*), void* ctx) noexcept {
    ++g_sehGuardDepth;
    __try {
        fn(ctx);
        --g_sehGuardDepth;
        return true;
    } __except (FilterCallException(GetExceptionCode())) {
        --g_sehGuardDepth;
        return false;
    }
}

#else // MinGW-w64 GCC / non-MSVC Windows: VEH + non-SEH setjmp/longjmp TLS fault guard

constexpr int kMaxVehGuardDepth = 8;

enum class VehGuardMode : uint8_t {
    Read = 0,
    Call = 1,
};

struct VehGuardFrame {
    jmp_buf      jmpBuf;
    volatile int active;
    VehGuardMode mode;
};

struct VehThreadState {
    VehGuardFrame frames[kMaxVehGuardDepth];
    volatile int  depth;
};

__thread VehThreadState g_vehTls{};
std::mutex              g_vehMutex;
std::atomic<bool>       g_vehInstalled{false};
PVOID                   g_vehHandle = nullptr;

LONG CALLBACK MinGwVehHandler(PEXCEPTION_POINTERS ep) noexcept {
    if (!ep || !ep->ExceptionRecord) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    const int depth = g_vehTls.depth;
    if (depth <= 0 || depth > kMaxVehGuardDepth) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    VehGuardFrame& frame = g_vehTls.frames[depth - 1];
    if (frame.active == 0) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    const DWORD code   = ep->ExceptionRecord->ExceptionCode;
    const DWORD action = (frame.mode == VehGuardMode::Call)
                             ? FilterCallException(code)
                             : FilterReadException(code);
    if (action != EXCEPTION_EXECUTE_HANDLER) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    frame.active = 0;
    longjmp(frame.jmpBuf, 1);
}

void EnsureVehInstalled() noexcept {
    if (g_vehInstalled.load(std::memory_order_acquire)) {
        return;
    }
    std::lock_guard lock(g_vehMutex);
    if (g_vehInstalled.load(std::memory_order_relaxed)) {
        return;
    }
    g_vehHandle = ::AddVectoredExceptionHandler(1u, &MinGwVehHandler);
    if (g_vehHandle != nullptr) {
        g_vehInstalled.store(true, std::memory_order_release);
    }
}

SX_NOINLINE bool SehTryReadBytes(const void* addr, void* out, size_t size) noexcept {
    EnsureVehInstalled();
    if (!g_vehInstalled.load(std::memory_order_relaxed)) {
        return ReadNoFault(addr, out, size);
    }
    if (g_vehTls.depth < 0 || g_vehTls.depth >= kMaxVehGuardDepth) {
        return false;
    }

    const int idx               = g_vehTls.depth;
    g_vehTls.frames[idx].mode   = VehGuardMode::Read;
    g_vehTls.frames[idx].active = 0;
    g_vehTls.depth              = idx + 1;
    std::atomic_signal_fence(std::memory_order_seq_cst);

    if (setjmp(g_vehTls.frames[idx].jmpBuf) == 0) {
        g_vehTls.frames[g_vehTls.depth - 1].active = 1;
        std::atomic_signal_fence(std::memory_order_seq_cst);
        CopyBytesVolatile(addr, out, size);
        std::atomic_signal_fence(std::memory_order_seq_cst);
        g_vehTls.frames[g_vehTls.depth - 1].active = 0;
        g_vehTls.depth                             = g_vehTls.depth - 1;
        return true;
    }

    g_vehTls.frames[g_vehTls.depth - 1].active = 0;
    g_vehTls.depth                             = g_vehTls.depth - 1;
    return false;
}

SX_NOINLINE bool SehSafeCall(void (*fn)(void*), void* ctx) noexcept {
    EnsureVehInstalled();
    if (!g_vehInstalled.load(std::memory_order_relaxed) ||
        g_vehTls.depth < 0 || g_vehTls.depth >= kMaxVehGuardDepth) {
        return false;
    }

    const int idx               = g_vehTls.depth;
    g_vehTls.frames[idx].mode   = VehGuardMode::Call;
    g_vehTls.frames[idx].active = 0;
    g_vehTls.depth              = idx + 1;
    std::atomic_signal_fence(std::memory_order_seq_cst);

    if (setjmp(g_vehTls.frames[idx].jmpBuf) == 0) {
        g_vehTls.frames[g_vehTls.depth - 1].active = 1;
        std::atomic_signal_fence(std::memory_order_seq_cst);
        fn(ctx);
        std::atomic_signal_fence(std::memory_order_seq_cst);
        g_vehTls.frames[g_vehTls.depth - 1].active = 0;
        g_vehTls.depth                             = g_vehTls.depth - 1;
        return true;
    }

    g_vehTls.frames[g_vehTls.depth - 1].active = 0;
    g_vehTls.depth                             = g_vehTls.depth - 1;
    return false;
}

#endif // defined(_MSC_VER)

#elif SX_PLATFORM_POSIX

constexpr sig_atomic_t kMaxGuardDepth = 8;

struct GuardFrame {
    sigjmp_buf            jmpBuf;
    volatile sig_atomic_t active;
};

struct ThreadGuardState {
    GuardFrame            frames[kMaxGuardDepth];
    volatile sig_atomic_t depth;
};

// Static zero-initialized TLS: async-signal-safe without dynamic initialization.
__thread ThreadGuardState      g_tls{};
__thread volatile sig_atomic_t g_inFaultChain = 0;

struct sigaction  g_prevSigsegv{};
struct sigaction  g_prevSigbus{};
std::mutex        g_handlerMutex;
std::atomic<bool> g_handlersInstalled{false};

void RestoreDefaultAndRaise(int sig) noexcept {
    struct sigaction dfl{};
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    sigaction(sig, &dfl, nullptr);
    raise(sig);
}

void ChainToPreviousHandler(int sig, siginfo_t* info, void* uctx, const struct sigaction& prev) noexcept {
    if (prev.sa_handler == SIG_IGN) {
        return;
    }
    if ((prev.sa_flags & SA_SIGINFO) != 0) {
        if (prev.sa_sigaction != nullptr && prev.sa_handler != SIG_DFL) {
            prev.sa_sigaction(sig, info, uctx);
            return;
        }
    } else if (prev.sa_handler != SIG_DFL && prev.sa_handler != nullptr) {
        prev.sa_handler(sig);
        return;
    }

    RestoreDefaultAndRaise(sig);
}

void FaultSignalHandler(int sig, siginfo_t* info, void* uctx) {
    const sig_atomic_t depth = g_tls.depth;
    if (depth > 0 && depth <= kMaxGuardDepth) {
        GuardFrame& frame = g_tls.frames[depth - 1];
        if (frame.active != 0) {
            frame.active = 0;
            siglongjmp(frame.jmpBuf, 1);
        }
    }

    // Cycle / re-entrancy guard: if chaining loops back into FaultSignalHandler,
    // break the cycle immediately instead of overflowing the signal stack.
    if (g_inFaultChain != 0) {
        RestoreDefaultAndRaise(sig);
        return;
    }

    g_inFaultChain = 1;
    if (sig == SIGSEGV) {
        ChainToPreviousHandler(sig, info, uctx, g_prevSigsegv);
    } else if (sig == SIGBUS) {
        ChainToPreviousHandler(sig, info, uctx, g_prevSigbus);
    } else {
        RestoreDefaultAndRaise(sig);
    }
    g_inFaultChain = 0;
}

void EnsureSignalHandlersInstalled() noexcept {
    if (g_handlersInstalled.load(std::memory_order_acquire)) {
        return;
    }

    std::lock_guard lock(g_handlerMutex);
    if (g_handlersInstalled.load(std::memory_order_relaxed)) {
        return;
    }

    struct sigaction sa{};
    sa.sa_sigaction = &FaultSignalHandler;
    sa.sa_flags     = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);

    struct sigaction curSegv{};
    if (sigaction(SIGSEGV, nullptr, &curSegv) == 0 && curSegv.sa_sigaction != &FaultSignalHandler) {
        struct sigaction oldSegv{};
        if (sigaction(SIGSEGV, &sa, &oldSegv) == 0 && oldSegv.sa_sigaction != &FaultSignalHandler) {
            g_prevSigsegv = oldSegv;
        }
    }
    struct sigaction curBus{};
    if (sigaction(SIGBUS, nullptr, &curBus) == 0 && curBus.sa_sigaction != &FaultSignalHandler) {
        struct sigaction oldBus{};
        if (sigaction(SIGBUS, &sa, &oldBus) == 0 && oldBus.sa_sigaction != &FaultSignalHandler) {
            g_prevSigbus = oldBus;
        }
    }
    g_handlersInstalled.store(true, std::memory_order_release);
}

SX_NOINLINE bool PosixTryReadBytes(const void* addr, void* out, size_t size) noexcept {
    EnsureSignalHandlersInstalled();
    if (g_tls.depth < 0 || g_tls.depth >= kMaxGuardDepth) {
        return false;
    }

    const sig_atomic_t idx = g_tls.depth;
    g_tls.depth            = idx + 1;
    std::atomic_signal_fence(std::memory_order_seq_cst);

    if (sigsetjmp(g_tls.frames[idx].jmpBuf, 1) == 0) {
        g_tls.frames[g_tls.depth - 1].active = 1;
        std::atomic_signal_fence(std::memory_order_seq_cst);
        CopyBytesVolatile(addr, out, size);
        std::atomic_signal_fence(std::memory_order_seq_cst);
        g_tls.frames[g_tls.depth - 1].active = 0;
        g_tls.depth                          = g_tls.depth - 1;
        return true;
    }

    g_tls.frames[g_tls.depth - 1].active = 0;
    g_tls.depth                          = g_tls.depth - 1;
    return false;
}

SX_NOINLINE bool PosixSafeCall(void (*fn)(void*), void* ctx) noexcept {
    EnsureSignalHandlersInstalled();
    if (g_tls.depth < 0 || g_tls.depth >= kMaxGuardDepth) {
        return false;
    }

    const sig_atomic_t idx = g_tls.depth;
    g_tls.depth            = idx + 1;
    std::atomic_signal_fence(std::memory_order_seq_cst);

    if (sigsetjmp(g_tls.frames[idx].jmpBuf, 1) == 0) {
        g_tls.frames[g_tls.depth - 1].active = 1;
        std::atomic_signal_fence(std::memory_order_seq_cst);
        fn(ctx);
        std::atomic_signal_fence(std::memory_order_seq_cst);
        g_tls.frames[g_tls.depth - 1].active = 0;
        g_tls.depth                          = g_tls.depth - 1;
        return true;
    }

    g_tls.frames[g_tls.depth - 1].active = 0;
    g_tls.depth                          = g_tls.depth - 1;
    return false;
}

#if SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
std::atomic<bool> g_pvmUnsupported{false};
pthread_key_t     g_pipeTlsKey{};
pthread_once_t    g_pipeKeyOnce = PTHREAD_ONCE_INIT;
bool              g_pipeKeyValid = false;

struct ThreadPipe {
    int fds[2]{-1, -1};
};

bool OpenCloexecPipe(int (&fds)[2]) noexcept {
    fds[0] = -1;
    fds[1] = -1;
    if (::pipe2(fds, O_CLOEXEC) == 0) {
        return true;
    }
    if (::pipe(fds) != 0) {
        return false;
    }
    (void)::fcntl(fds[0], F_SETFD, FD_CLOEXEC);
    (void)::fcntl(fds[1], F_SETFD, FD_CLOEXEC);
    return true;
}

void ClosePipePair(int (&fds)[2]) noexcept {
    if (fds[0] >= 0) {
        ::close(fds[0]);
        fds[0] = -1;
    }
    if (fds[1] >= 0) {
        ::close(fds[1]);
        fds[1] = -1;
    }
}

void DestroyThreadPipe(void* ptr) noexcept {
    if (!ptr) return;
    auto* tp = static_cast<ThreadPipe*>(ptr);
    ClosePipePair(tp->fds);
    std::free(tp);
}

void InitPipeTlsKey() noexcept {
    if (::pthread_key_create(&g_pipeTlsKey, &DestroyThreadPipe) == 0) {
        g_pipeKeyValid = true;
    }
}

ThreadPipe* AcquireThreadPipe() noexcept {
    ::pthread_once(&g_pipeKeyOnce, &InitPipeTlsKey);
    if (!g_pipeKeyValid) {
        return nullptr;
    }
    auto* tp = static_cast<ThreadPipe*>(::pthread_getspecific(g_pipeTlsKey));
    if (!tp) {
        tp = static_cast<ThreadPipe*>(std::malloc(sizeof(ThreadPipe)));
        if (!tp) {
            return nullptr;
        }
        tp->fds[0] = -1;
        tp->fds[1] = -1;
        if (::pthread_setspecific(g_pipeTlsKey, tp) != 0) {
            std::free(tp);
            return nullptr;
        }
    }
    if (tp->fds[0] < 0 || tp->fds[1] < 0) {
        if (!OpenCloexecPipe(tp->fds)) {
            return nullptr;
        }
    }
    return tp;
}

// Non-signaling fallback when seccomp blocks process_vm_readv (EPERM/ENOSYS):
// write() to a thread-local O_CLOEXEC pipe invokes kernel copy_from_user and returns -1/EFAULT on bad memory.
bool PipeReadNoFault(const void* addr, void* out, size_t size) noexcept {
    ThreadPipe* tp = AcquireThreadPipe();
    int         tempFds[2]{-1, -1};
    int*        fds = nullptr;
    if (tp) {
        fds = tp->fds;
    } else {
        if (!OpenCloexecPipe(tempFds)) {
            return false;
        }
        fds = tempFds;
    }

    constexpr size_t kChunkMax = 4096u;
    uint8_t          singleScratch[kChunkMax];
    const bool       useSingleScratch = (size <= kChunkMax);

    const auto* src       = static_cast<const uint8_t*>(addr);
    auto*       dst       = useSingleScratch ? singleScratch : static_cast<uint8_t*>(out);
    size_t      remaining = size;
    bool        ok        = true;

    while (remaining > 0u) {
        const size_t chunk = remaining < kChunkMax ? remaining : kChunkMax;

        ssize_t w = -1;
        do {
            w = ::write(fds[1], src, chunk);
        } while (w < 0 && errno == EINTR);
        if (w != static_cast<ssize_t>(chunk)) {
            ok = false;
            if (tp && w > 0) {
                // Partial page-crossing write put `w` bytes into the cached pipe; recycle fds cleanly.
                ClosePipePair(tp->fds);
            }
            break;
        }

        size_t got = 0u;
        while (got < chunk) {
            ssize_t r = ::read(fds[0], dst + got, chunk - got);
            if (r < 0 && errno == EINTR) {
                continue;
            }
            if (r <= 0) {
                ok = false;
                if (tp) {
                    ClosePipePair(tp->fds);
                }
                break;
            }
            got += static_cast<size_t>(r);
        }
        if (!ok) {
            break;
        }

        src += chunk;
        dst += chunk;
        remaining -= chunk;
    }

    if (!tp) {
        ClosePipePair(tempFds);
    }
    if (ok && useSingleScratch) {
        std::memcpy(out, singleScratch, size);
    }
    return ok;
}
#endif

#endif // platform

} // namespace

bool ReadNoFault(const void* addr, void* out, size_t size) noexcept {
    if (out == nullptr || !ValidateRange(addr, size)) {
        return false;
    }

#if SX_PLATFORM_WINDOWS
    SIZE_T bytesRead = 0;
    return ::ReadProcessMemory(::GetCurrentProcess(), addr, out, size, &bytesRead) != 0 &&
           bytesRead == size;

#elif SX_PLATFORM_IOS
    const uintptr_t     uAddr   = reinterpret_cast<uintptr_t>(addr);
    vm_size_t           outSize = 0;
    const kern_return_t kr      = vm_read_overwrite(
        mach_task_self(),
        static_cast<vm_address_t>(uAddr),
        static_cast<vm_size_t>(size),
        reinterpret_cast<vm_address_t>(out),
        &outSize);
    return kr == KERN_SUCCESS && static_cast<size_t>(outSize) == size;

#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    #ifdef SYS_process_vm_readv
    if (!g_pvmUnsupported.load(std::memory_order_relaxed)) {
        struct iovec local{out, size};
        struct iovec remote{const_cast<void*>(addr), size};
        const long   n = ::syscall(SYS_process_vm_readv, ::getpid(), &local, 1UL, &remote, 1UL, 0UL);
        if (n == static_cast<long>(size)) {
            return true;
        }
        if (n >= 0) {
            return false; // Partial read across an unmapped/protected page boundary.
        }
        if (errno != ENOSYS && errno != EPERM) {
            return false;
        }
        g_pvmUnsupported.store(true, std::memory_order_relaxed);
    }
    #endif

    // Seccomp-blocked fallback: stay strictly non-signaling via kernel pipe copy_from_user.
    return PipeReadNoFault(addr, out, size);
#endif
}

bool TryReadBytes(const void* addr, void* out, size_t size) noexcept {
    if (out == nullptr || !ValidateRange(addr, size)) {
        return false;
    }

#if SX_PLATFORM_WINDOWS
    return SehTryReadBytes(addr, out, size);

#elif SX_PLATFORM_POSIX
    #if SX_SAFEMEM_SANITIZER_ACTIVE
    // Under ASan/TSan, direct dereference of unmapped addresses triggers sanitizer aborts
    // before user SIGSEGV handlers run; delegate to kernel ReadNoFault instead.
    return ReadNoFault(addr, out, size);
    #else
    return PosixTryReadBytes(addr, out, size);
    #endif
#endif
}

bool SafeCall(void (*fn)(void*), void* ctx) noexcept {
    if (fn == nullptr) {
        return false;
    }

#if SX_PLATFORM_WINDOWS
    return SehSafeCall(fn, ctx);

#elif SX_PLATFORM_POSIX
    return PosixSafeCall(fn, ctx);
#endif
}

bool IsInSafeGuard() noexcept {
#if SX_PLATFORM_WINDOWS
    #if defined(_MSC_VER)
    return g_sehGuardDepth > 0;
    #else
    const int depth = g_vehTls.depth;
    return depth > 0 && depth <= kMaxVehGuardDepth && g_vehTls.frames[depth - 1].active != 0;
    #endif
#elif SX_PLATFORM_POSIX
    const sig_atomic_t depth = g_tls.depth;
    return depth > 0 && depth <= kMaxGuardDepth && g_tls.frames[depth - 1].active != 0;
#endif
}

bool IsReadable(const void* addr, size_t size) noexcept {
    if (!ValidateRange(addr, size)) {
        return false;
    }

    const uintptr_t start = reinterpret_cast<uintptr_t>(addr);
    const uintptr_t end   = start + size;

#if SX_PLATFORM_WINDOWS
    constexpr DWORD kReadableProtectMask =
        PAGE_READONLY |
        PAGE_READWRITE |
        PAGE_WRITECOPY |
        PAGE_EXECUTE_READ |
        PAGE_EXECUTE_READWRITE |
        PAGE_EXECUTE_WRITECOPY;

    uintptr_t cur = start;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (::VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == 0) {
            return false;
        }
        if (mbi.State != MEM_COMMIT || mbi.RegionSize == 0u) {
            return false;
        }
        if ((mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0u) {
            return false;
        }
        if ((mbi.Protect & kReadableProtectMask) == 0u) {
            return false;
        }

        const uintptr_t regionBase = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        if (regionBase > (std::numeric_limits<uintptr_t>::max)() - mbi.RegionSize) {
            return true;
        }
        const uintptr_t regionEnd = regionBase + mbi.RegionSize;
        if (regionEnd <= cur) {
            return false;
        }
        cur = regionEnd;
    }
    return true;

#elif SX_PLATFORM_IOS
    if (size <= 64u) {
        uint8_t scratch[64];
        return ReadNoFault(addr, scratch, size);
    }

    vm_address_t       cur   = static_cast<vm_address_t>(start);
    const vm_address_t endVm = static_cast<vm_address_t>(end);
    while (cur < endVm) {
        vm_address_t                   regionAddr = cur;
        vm_size_t                      regionSize = 0;
        vm_region_basic_info_data_64_t info{};
        mach_msg_type_number_t         infoCount  = VM_REGION_BASIC_INFO_COUNT_64;
        mach_port_t                    objectName = MACH_PORT_NULL;
        const kern_return_t            kr         = vm_region_64(
            mach_task_self(),
            &regionAddr,
            &regionSize,
            VM_REGION_BASIC_INFO_64,
            reinterpret_cast<vm_region_info_t>(&info),
            &infoCount,
            &objectName);
        if (objectName != MACH_PORT_NULL) {
            mach_port_deallocate(mach_task_self(), objectName);
        }
        if (kr != KERN_SUCCESS || regionAddr > cur || regionSize == 0) {
            return false;
        }
        if ((info.protection & VM_PROT_READ) == 0) {
            return false;
        }
        if (regionAddr > (std::numeric_limits<vm_address_t>::max)() - regionSize) {
            return true;
        }
        const vm_address_t regionEnd = regionAddr + regionSize;
        if (regionEnd <= cur) {
            return false;
        }
        cur = regionEnd;
    }
    return true;

#elif SX_PLATFORM_POSIX
    // Fast path for small probes (single non-signaling kernel read covers page boundaries).
    if (size <= 64u) {
        uint8_t scratch[64];
        return ReadNoFault(addr, scratch, size);
    }

    // For larger spans, probe 1 byte on every 4 KB page boundary plus the final byte.
    constexpr uintptr_t kMinPageStep = 4096u;
    uint8_t             probe        = 0u;
    uintptr_t           cur          = start;
    while (cur < end) {
        if (!ReadNoFault(reinterpret_cast<const void*>(cur), &probe, 1u)) {
            return false;
        }
        if (cur > (std::numeric_limits<uintptr_t>::max)() - kMinPageStep) {
            break;
        }
        const uintptr_t nextPage = (cur & ~(kMinPageStep - 1u)) + kMinPageStep;
        if (nextPage <= cur) {
            break;
        }
        cur = nextPage;
    }

    return ReadNoFault(reinterpret_cast<const void*>(end - 1u), &probe, 1u);
#endif
}

} // namespace Sx::Platform::SafeMem
