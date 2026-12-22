#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

#if SX_PLATFORM_WINDOWS
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#elif SX_PLATFORM_IOS
    #include <mach/mach.h>
    #if defined(__has_include)
        #if __has_include(<mach/mach_vm.h>)
            #include <mach/mach_vm.h>
            #define SX_HAS_MACH_VM_H 1
        #else
            #define SX_HAS_MACH_VM_H 0
        #endif
    #else
        #define SX_HAS_MACH_VM_H 0
    #endif
    #include <mutex>
    #include <setjmp.h>
    #include <signal.h>
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    #include <cerrno>
    #include <mutex>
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

SX_NOINLINE bool SehTryReadBytes(const void* addr, void* out, size_t size) noexcept {
    __try {
        std::memcpy(out, addr, size);
        return true;
    } __except (FilterReadException(GetExceptionCode())) {
        return false;
    }
}

SX_NOINLINE bool SehSafeCall(void (*fn)(void*), void* ctx) noexcept {
    __try {
        fn(ctx);
        return true;
    } __except (FilterCallException(GetExceptionCode())) {
        return false;
    }
}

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
__thread ThreadGuardState g_tls{};

struct sigaction g_prevSigsegv{};
struct sigaction g_prevSigbus{};
std::once_flag   g_handlerOnce;

void ChainToPreviousHandler(int sig, siginfo_t* info, void* uctx, const struct sigaction& prev) noexcept {
    if ((prev.sa_flags & SA_SIGINFO) != 0 && prev.sa_sigaction != nullptr) {
        prev.sa_sigaction(sig, info, uctx);
        return;
    }
    if (prev.sa_handler == SIG_IGN) {
        return;
    }
    if (prev.sa_handler != SIG_DFL && prev.sa_handler != nullptr) {
        prev.sa_handler(sig);
        return;
    }

    // Restore default disposition and re-raise so the OS terminates with the original signal.
    struct sigaction dfl{};
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    sigaction(sig, &dfl, nullptr);
    raise(sig);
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

    if (sig == SIGSEGV) {
        ChainToPreviousHandler(sig, info, uctx, g_prevSigsegv);
    } else if (sig == SIGBUS) {
        ChainToPreviousHandler(sig, info, uctx, g_prevSigbus);
    } else {
        struct sigaction dfl{};
        dfl.sa_handler = SIG_DFL;
        sigemptyset(&dfl.sa_mask);
        sigaction(sig, &dfl, nullptr);
        raise(sig);
    }
}

void EnsureSignalHandlersInstalled() noexcept {
    std::call_once(g_handlerOnce, []() {
        // Snapshot existing handlers before installing ours so concurrent faults
        // can always chain safely (IL2CPP NullReferenceException, libsigchain, Titanox).
        sigaction(SIGSEGV, nullptr, &g_prevSigsegv);
        sigaction(SIGBUS, nullptr, &g_prevSigbus);
        std::atomic_thread_fence(std::memory_order_release);

        struct sigaction sa{};
        sa.sa_sigaction = &FaultSignalHandler;
        sa.sa_flags     = SA_SIGINFO | SA_ONSTACK;
        sigemptyset(&sa.sa_mask);

        struct sigaction oldSegv{};
        if (sigaction(SIGSEGV, &sa, &oldSegv) == 0 && oldSegv.sa_sigaction != &FaultSignalHandler) {
            g_prevSigsegv = oldSegv;
        }
        struct sigaction oldBus{};
        if (sigaction(SIGBUS, &sa, &oldBus) == 0 && oldBus.sa_sigaction != &FaultSignalHandler) {
            g_prevSigbus = oldBus;
        }
    });
}

SX_NOINLINE void CopyBytesVolatile(const void* src, void* dst, size_t size) noexcept {
    const volatile uint8_t* s = static_cast<const volatile uint8_t*>(src);
    auto*                   d = static_cast<uint8_t*>(dst);
    for (size_t i = 0u; i < size; ++i) {
        d[i] = s[i];
    }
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
// Non-signaling fallback when seccomp blocks process_vm_readv (EPERM/ENOSYS):
// write() to a local pipe invokes kernel copy_from_user and returns -1/EFAULT on bad memory.
bool PipeReadNoFault(const void* addr, void* out, size_t size) noexcept {
    int fds[2]{-1, -1};
    if (::pipe(fds) != 0) {
        return false;
    }

    const auto* src       = static_cast<const uint8_t*>(addr);
    auto*       dst       = static_cast<uint8_t*>(out);
    size_t      remaining = size;
    bool        ok        = true;

    constexpr size_t kChunkMax = 4096u;
    while (remaining > 0u) {
        const size_t chunk = remaining < kChunkMax ? remaining : kChunkMax;

        ssize_t w = -1;
        do {
            w = ::write(fds[1], src, chunk);
        } while (w < 0 && errno == EINTR);
        if (w != static_cast<ssize_t>(chunk)) {
            ok = false;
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

    ::close(fds[0]);
    ::close(fds[1]);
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
    const uintptr_t uAddr = reinterpret_cast<uintptr_t>(addr);
    #if SX_HAS_MACH_VM_H
    mach_vm_size_t      outSize = 0;
    const kern_return_t kr      = mach_vm_read_overwrite(
        mach_task_self(),
        static_cast<mach_vm_address_t>(uAddr),
        static_cast<mach_vm_size_t>(size),
        reinterpret_cast<mach_vm_address_t>(out),
        &outSize);
    return kr == KERN_SUCCESS && static_cast<size_t>(outSize) == size;
    #else
    vm_size_t           outSize = 0;
    const kern_return_t kr      = vm_read_overwrite(
        mach_task_self(),
        static_cast<vm_address_t>(uAddr),
        static_cast<vm_size_t>(size),
        reinterpret_cast<vm_address_t>(out),
        &outSize);
    return kr == KERN_SUCCESS && static_cast<size_t>(outSize) == size;
    #endif

#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    #ifdef SYS_process_vm_readv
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
