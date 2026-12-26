#include "../../include/SxIL2CPP/Diagnostics/CrashGuard.hpp"

#if defined(SX_ENABLE_CRASHGUARD) && SX_ENABLE_CRASHGUARD

#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Diagnostics/Watch.hpp"
#include "../../include/SxIL2CPP/Platform/DynLib.hpp"
#include "../../include/SxIL2CPP/Platform/Env.hpp"
#include "../../include/SxIL2CPP/Platform/Paths.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"
#include "../../include/SxIL2CPP/System/Diagnostics.hpp"

#if SX_ENABLE_HOOKS
    #include "../../include/SxIL2CPP/Hooking/Hook.hpp"
#endif

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#if SX_PLATFORM_WINDOWS
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
    #include <TlHelp32.h>
    #include <thread>
#elif SX_PLATFORM_POSIX
    #include <cerrno>
    #include <dlfcn.h>
    #include <fcntl.h>
    #include <pthread.h>
    #include <signal.h>
    #include <unistd.h>
    #if SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
        #include <ucontext.h>
    #elif SX_PLATFORM_IOS
        #if SX_ARCH_ARM64
            #include <mach/arm/thread_status.h>
        #endif
        #if defined(__has_feature)
            #if __has_feature(ptrauth_calls)
                #include <ptrauth.h>
                #define SX_CRASHGUARD_HAS_PTRAUTH 1
            #endif
        #endif
        #ifndef SX_CRASHGUARD_HAS_PTRAUTH
            #define SX_CRASHGUARD_HAS_PTRAUTH 0
        #endif
        #include <mach-o/dyld.h>
        #include <mach-o/loader.h>
        #include <sys/ucontext.h>
    #endif
    #if defined(__has_include)
        #if __has_include(<execinfo.h>) && !SX_PLATFORM_ANDROID
            #include <execinfo.h>
            #define SX_CRASHGUARD_HAS_EXECINFO 1
        #else
            #define SX_CRASHGUARD_HAS_EXECINFO 0
        #endif
        #if __has_include(<unwind.h>)
            #include <unwind.h>
            #define SX_CRASHGUARD_HAS_UNWIND 1
        #else
            #define SX_CRASHGUARD_HAS_UNWIND 0
        #endif
    #else
        #define SX_CRASHGUARD_HAS_EXECINFO 0
        #define SX_CRASHGUARD_HAS_UNWIND 0
    #endif
#endif

namespace Sx::CrashGuard {

namespace {

constexpr size_t kPathCap           = 1024u;
constexpr size_t kEnvCap            = 1024u;
constexpr size_t kBuildIdCap        = 128u;
constexpr size_t kScratchCap        = 65536u;
constexpr size_t kMaxFrames         = 32u;
constexpr size_t kAsyncLogSlots     = 64u;
constexpr size_t kAsyncLogLineCap   = 256u;
constexpr size_t kMaxCachedModules  = 128u;
constexpr size_t kModuleNameCap     = 64u;
constexpr size_t kAltSignalStackCap = 65536u;

// -----------------------------------------------------------------------------
// Async-Signal-Safe Fixed Buffer Writer (zero malloc, zero snprintf)
// -----------------------------------------------------------------------------
class ScratchWriter {
public:
    ScratchWriter(char* buf, size_t cap) noexcept
        : buf_(buf), cap_(cap), len_(0u) {
        if (buf_ && cap_ > 0u) {
            buf_[0] = '\0';
        }
    }

    void AppendChar(char c) noexcept {
        if (!buf_ || len_ + 1u >= cap_) return;
        buf_[len_++] = c;
        buf_[len_]   = '\0';
    }

    void Append(std::string_view sv) noexcept {
        if (!buf_ || !sv.data() || sv.empty() || len_ + 1u >= cap_) return;
        const size_t avail = cap_ - 1u - len_;
        const size_t n     = (sv.size() < avail) ? sv.size() : avail;
        std::memcpy(buf_ + len_, sv.data(), n);
        len_ += n;
        buf_[len_] = '\0';
    }

    void AppendLine(std::string_view sv) noexcept {
        Append(sv);
        AppendChar('\n');
    }

    void AppendHex(uint64_t v, size_t minDigits = 1u) noexcept {
        static constexpr char kHex[] = "0123456789abcdef";
        char tmp[16];
        size_t pos = sizeof(tmp);
        do {
            tmp[--pos] = kHex[v & 0x0Fu];
            v >>= 4u;
        } while (v != 0u);
        while ((sizeof(tmp) - pos) < minDigits && pos > 0u) {
            tmp[--pos] = '0';
        }
        Append("0x");
        Append(std::string_view(tmp + pos, sizeof(tmp) - pos));
    }

    void AppendUInt64(uint64_t v) noexcept {
        char tmp[24];
        size_t pos = sizeof(tmp);
        do {
            tmp[--pos] = static_cast<char>('0' + (v % 10u));
            v /= 10u;
        } while (v != 0u);
        Append(std::string_view(tmp + pos, sizeof(tmp) - pos));
    }

    [[nodiscard]] const char* Data() const noexcept { return buf_; }
    [[nodiscard]] size_t      Size() const noexcept { return len_; }

private:
    char*  buf_ = nullptr;
    size_t cap_ = 0u;
    size_t len_ = 0u;
};

const char* LogLevelName(Sx::Log::Level level) noexcept {
    switch (level) {
        case Sx::Log::Level::Trace: return "TRACE";
        case Sx::Log::Level::Debug: return "DEBUG";
        case Sx::Log::Level::Info:  return "INFO";
        case Sx::Log::Level::Warn:  return "WARN";
        case Sx::Log::Level::Error: return "ERROR";
        default:                    return "OFF";
    }
}

#if SX_ENABLE_HOOKS
const char* BackendName(Sx::Hook::Backend backend) noexcept {
    switch (backend) {
        case Sx::Hook::Backend::MinHook:   return "MinHook";
        case Sx::Hook::Backend::Dobby:     return "Dobby";
        case Sx::Hook::Backend::Titanox:   return "Titanox";
        case Sx::Hook::Backend::Substrate: return "Substrate";
        default:                           return "None";
    }
}
#endif

std::string_view BasenameOf(std::string_view path) noexcept {
    if (path.empty()) return {};
    const size_t pos = path.find_last_of("/\\");
    return (pos == std::string_view::npos) ? path : path.substr(pos + 1u);
}

void CopyNullTerminated(std::string_view src, char* dst, size_t cap) noexcept {
    if (!dst || cap == 0u) return;
    const size_t n = (src.size() < cap - 1u) ? src.size() : (cap - 1u);
    if (n > 0u && src.data()) {
        std::memcpy(dst, src.data(), n);
    }
    dst[n] = '\0';
}

// -----------------------------------------------------------------------------
// Multi-Producer Wait-Free Seqlock Log Mirror (ARM64-fenced, async-signal-safe)
// -----------------------------------------------------------------------------
struct AsyncLogSlot {
    std::atomic<uint32_t> seq{0u};
    std::atomic<uint32_t> len{0u};
    char                  line[kAsyncLogLineCap]{};
};

AsyncLogSlot          g_asyncLogs[kAsyncLogSlots]{};
std::atomic<uint64_t> g_asyncLogCount{0u};
std::atomic<uint32_t> g_logSinkToken{0u};

void PushAsyncLogLine(Sx::Log::Level level, std::string_view tag, std::string_view msg) noexcept {
    const uint64_t seqIdx = g_asyncLogCount.fetch_add(1u, std::memory_order_relaxed);
    AsyncLogSlot&  slot   = g_asyncLogs[seqIdx % kAsyncLogSlots];

    uint32_t s = slot.seq.load(std::memory_order_relaxed);
    if ((s & 1u) != 0u) {
        // Another producer is concurrently writing to this wrapped slot; skip wait-free.
        return;
    }
    if (!slot.seq.compare_exchange_strong(
            s, s + 1u, std::memory_order_acq_rel, std::memory_order_relaxed)) {
        return;
    }
    // Prevent subsequent plain byte stores into slot.line from hoisting before odd seq on ARM64.
    std::atomic_thread_fence(std::memory_order_release);

    ScratchWriter w(slot.line, sizeof(slot.line));
    w.AppendChar('[');
    w.Append(LogLevelName(level));
    w.Append("][");
    w.Append(tag);
    w.Append("] ");
    w.Append(msg);
    slot.len.store(static_cast<uint32_t>(w.Size()), std::memory_order_relaxed);

    slot.seq.store(s + 2u, std::memory_order_release);
}

void AsyncLogSinkCallback(Sx::Log::Level   level,
                          std::string_view tag,
                          std::string_view message,
                          void*            /*userData*/) {
    PushAsyncLogLine(level, tag, message);
}

void AppendAsyncLogSnapshot(ScratchWriter& w) noexcept {
    const uint64_t total = g_asyncLogCount.load(std::memory_order_acquire);
    w.AppendLine("--- Recent Logs (Async-Safe Ring) ---");
    if (total == 0u) {
        w.AppendLine("(none)");
        return;
    }
    const uint64_t count = (total < kAsyncLogSlots) ? total : kAsyncLogSlots;
    const uint64_t start = total - count;
    char copyBuf[kAsyncLogLineCap];

    for (uint64_t i = 0u; i < count; ++i) {
        const AsyncLogSlot& slot = g_asyncLogs[(start + i) % kAsyncLogSlots];
        const uint32_t s1 = slot.seq.load(std::memory_order_acquire);
        if ((s1 & 1u) != 0u) continue;
        const uint32_t rawLen = slot.len.load(std::memory_order_relaxed);
        const uint32_t n = (rawLen < sizeof(copyBuf))
                               ? rawLen
                               : static_cast<uint32_t>(sizeof(copyBuf) - 1u);
        if (n == 0u) continue;
        std::memcpy(copyBuf, slot.line, n);
        // Prevent prior plain byte loads from slot.line from sinking after s2 acquire load on ARM64.
        std::atomic_thread_fence(std::memory_order_acquire);
        const uint32_t s2 = slot.seq.load(std::memory_order_acquire);
        if (s1 != s2) continue;
        w.Append(std::string_view(copyBuf, n));
        w.AppendChar('\n');
    }
}

// -----------------------------------------------------------------------------
// Pre-Allocated Double-Buffered CrashGuard State (Race-Free Re-Install & Read)
// -----------------------------------------------------------------------------
struct CachedModuleSpan {
    uintptr_t base = 0u;
    uintptr_t end  = 0u;
    char      name[kModuleNameCap]{};
};

struct PreAllocatedConfig {
    char             crashPath[kPathCap]{};
#if SX_PLATFORM_WINDOWS
    wchar_t          crashPathW[kPathCap]{};
#endif
    char             envSummary[kEnvCap]{};
    char             cachedBuildId[kBuildIdCap]{};
    uintptr_t        cachedModuleBase = 0u;
    CachedModuleSpan modules[kMaxCachedModules]{};
    size_t           moduleCount = 0u;
};

std::mutex            g_stateMutex;
std::atomic<bool>     g_installed{false};
std::atomic<bool>     g_chainPrevious{true};
std::atomic<bool>     g_captureManagedStack{false};
std::atomic<bool>     g_inCrashHandler{false};
std::atomic<uint32_t> g_activeConfigIdx{0u};
bool                  g_shutdownHookRegistered = false;

PreAllocatedConfig    g_configs[2]{};
char                  g_scratchBuf[kScratchCap]{};
#if SX_PLATFORM_WINDOWS
char                  g_enrichedScratchBuf[kScratchCap]{};
#endif

#if SX_PLATFORM_WINDOWS
PVOID                        g_vehHandle = nullptr;
LPTOP_LEVEL_EXCEPTION_FILTER g_prevUef   = nullptr;
std::atomic<uint32_t>        g_lastVehCode{0u};
std::atomic<uintptr_t>       g_lastVehAddr{0u};

// Pre-spawned stack-overflow writer thread (zero stack usage on blown guard page)
HANDLE                 g_overflowReqEvent  = nullptr;
HANDLE                 g_overflowDoneEvent = nullptr;
std::atomic<bool>      g_overflowStop{false};
std::atomic<uintptr_t> g_overflowFaultAddr{0u};
std::atomic<uint32_t>  g_overflowCode{0u};
std::atomic<uintptr_t> g_overflowPc{0u};
std::atomic<uintptr_t> g_overflowFp{0u};
std::atomic<uint64_t>  g_overflowTid{0u};
// Leak-on-exit heap wrapper: prevents std::thread::~thread() std::terminate() or
// Windows LdrpLoaderLock join() deadlocks if the host exits without Uninstall().
std::thread& OverflowThread() noexcept {
    static std::thread* t = new std::thread();
    return *t;
}
#elif SX_PLATFORM_POSIX
constexpr int          kTrackedSignals[]    = {SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGFPE};
constexpr size_t       kTrackedSignalCount  = sizeof(kTrackedSignals) / sizeof(kTrackedSignals[0]);
struct sigaction       g_prevSignals[kTrackedSignalCount]{};
alignas(16) uint8_t    g_altSignalStack[kAltSignalStackCap]{};
bool                   g_altStackInstalled = false;
pthread_t              g_altStackThread{};
#endif

// -----------------------------------------------------------------------------
// Pre-Cached Module Table Population (Called at Install() Time Outside Signal)
// -----------------------------------------------------------------------------
void PopulateCachedModules(PreAllocatedConfig& cfg) noexcept {
    cfg.moduleCount = 0u;

#if SX_PLATFORM_WINDOWS
    HANDLE snap = ::CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32,
                                             ::GetCurrentProcessId());
    if (snap == INVALID_HANDLE_VALUE) return;

    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    if (::Module32FirstW(snap, &me)) {
        do {
            if (cfg.moduleCount >= kMaxCachedModules) break;
            const uintptr_t base = reinterpret_cast<uintptr_t>(me.modBaseAddr);
            const uintptr_t size = static_cast<uintptr_t>(me.modBaseSize);
            if (base == 0u || size == 0u || base > ~uintptr_t{0} - size) continue;

            CachedModuleSpan& slot = cfg.modules[cfg.moduleCount];
            slot.base = base;
            slot.end  = base + size;
            slot.name[0] = '\0';
            const int n = ::WideCharToMultiByte(
                CP_UTF8, 0, me.szModule, -1, slot.name, static_cast<int>(kModuleNameCap), nullptr, nullptr);
            if (n <= 0) {
                CopyNullTerminated("module", slot.name, kModuleNameCap);
            } else {
                slot.name[kModuleNameCap - 1u] = '\0';
            }
            ++cfg.moduleCount;
        } while (::Module32NextW(snap, &me));
    }
    ::CloseHandle(snap);

#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    const int fd = ::open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;

    char   buf[4096];
    size_t carry = 0u;
    auto parseHex = [](std::string_view sv, uintptr_t& out) noexcept -> bool {
        if (sv.empty()) return false;
        uintptr_t v = 0u;
        for (char c : sv) {
            uint32_t d = 0u;
            if (c >= '0' && c <= '9') d = static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') d = 10u + static_cast<uint32_t>(c - 'a');
            else if (c >= 'A' && c <= 'F') d = 10u + static_cast<uint32_t>(c - 'A');
            else return false;
            v = (v << 4u) | static_cast<uintptr_t>(d);
        }
        out = v;
        return true;
    };

    for (;;) {
        const ssize_t r = ::read(fd, buf + carry, sizeof(buf) - carry);
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        const size_t total = carry + static_cast<size_t>(r);
        if (total == 0u) break;

        size_t lineStart = 0u;
        for (size_t i = 0u; i < total; ++i) {
            if (buf[i] != '\n' && !(r == 0 && i + 1u == total)) continue;
            const size_t lineEnd = (buf[i] == '\n') ? i : (i + 1u);
            std::string_view line(buf + lineStart, lineEnd - lineStart);
            lineStart = i + 1u;

            const size_t sp = line.find(' ');
            const size_t dash = line.find('-');
            if (dash == std::string_view::npos || sp == std::string_view::npos || dash >= sp) continue;

            uintptr_t lo = 0u, hi = 0u;
            if (!parseHex(line.substr(0u, dash), lo) ||
                !parseHex(line.substr(dash + 1u, sp - dash - 1u), hi) ||
                hi <= lo) {
                continue;
            }

            const size_t slash = line.find('/');
            if (slash == std::string_view::npos) continue;
            std::string_view path = line.substr(slash);
            while (!path.empty() && (path.back() == '\r' || path.back() == ' ')) {
                path.remove_suffix(1u);
            }
            const std::string_view baseName = BasenameOf(path);
            if (baseName.empty()) continue;

            if (cfg.moduleCount > 0u) {
                CachedModuleSpan& prev = cfg.modules[cfg.moduleCount - 1u];
                if (std::string_view(prev.name) == baseName && lo >= prev.base && lo <= prev.end + 0x10000u) {
                    if (hi > prev.end) prev.end = hi;
                    continue;
                }
            }
            if (cfg.moduleCount < kMaxCachedModules) {
                CachedModuleSpan& slot = cfg.modules[cfg.moduleCount++];
                slot.base = lo;
                slot.end  = hi;
                CopyNullTerminated(baseName, slot.name, kModuleNameCap);
            }
        }

        if (r == 0) break;
        carry = total - lineStart;
        if (carry >= sizeof(buf)) {
            carry = 0u; // Single line longer than 4 KB; discard carry safely.
        } else if (carry > 0u) {
            std::memmove(buf, buf + lineStart, carry);
        }
    }
    ::close(fd);

#elif SX_PLATFORM_IOS
    const uint32_t imgCount = ::_dyld_image_count();
    for (uint32_t i = 0u; i < imgCount && cfg.moduleCount < kMaxCachedModules; ++i) {
        const auto* hdr = reinterpret_cast<const mach_header_64*>(::_dyld_get_image_header(i));
        if (!hdr || hdr->magic != MH_MAGIC_64) continue;
        const intptr_t    slide = ::_dyld_get_image_vmaddr_slide(i);
        const char*       nm    = ::_dyld_get_image_name(i);
        const std::string_view baseName = nm ? BasenameOf(nm) : std::string_view("image");

        const auto* cmdPtr = reinterpret_cast<const uint8_t*>(hdr) + sizeof(mach_header_64);
        uintptr_t modBase = reinterpret_cast<uintptr_t>(hdr);
        uintptr_t modEnd  = modBase;
        for (uint32_t c = 0u; c < hdr->ncmds; ++c) {
            const auto* lc = reinterpret_cast<const load_command*>(cmdPtr);
            if (!lc || lc->cmdsize < sizeof(load_command)) break;
            if (lc->cmd == LC_SEGMENT_64 && lc->cmdsize >= sizeof(segment_command_64)) {
                const auto* seg = reinterpret_cast<const segment_command_64*>(lc);
                if (std::strncmp(seg->segname, "__PAGEZERO", 10) != 0 && seg->vmsize > 0u) {
                    const uintptr_t sLo = static_cast<uintptr_t>(
                        static_cast<intptr_t>(seg->vmaddr) + slide);
                    const uintptr_t sHi = sLo + static_cast<uintptr_t>(seg->vmsize);
                    if (modEnd == modBase || sLo < modBase) modBase = sLo;
                    if (sHi > modEnd) modEnd = sHi;
                }
            }
            cmdPtr += lc->cmdsize;
        }
        if (modEnd > modBase) {
            CachedModuleSpan& slot = cfg.modules[cfg.moduleCount++];
            slot.base = modBase;
            slot.end  = modEnd;
            CopyNullTerminated(baseName, slot.name, kModuleNameCap);
        }
    }
#endif
}

// -----------------------------------------------------------------------------
// Platform Exception/Signal Names & Async-Safe vs Normal Address Resolution
// -----------------------------------------------------------------------------
const char* ExceptionCodeName(uint32_t code) noexcept {
    if (code == 0u) return "ManualSnapshot";
#if SX_PLATFORM_WINDOWS
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION:         return "EXCEPTION_ACCESS_VIOLATION";
        case EXCEPTION_IN_PAGE_ERROR:            return "EXCEPTION_IN_PAGE_ERROR";
        case EXCEPTION_ILLEGAL_INSTRUCTION:      return "EXCEPTION_ILLEGAL_INSTRUCTION";
        case EXCEPTION_PRIV_INSTRUCTION:         return "EXCEPTION_PRIV_INSTRUCTION";
        case EXCEPTION_INT_DIVIDE_BY_ZERO:       return "EXCEPTION_INT_DIVIDE_BY_ZERO";
        case EXCEPTION_FLT_DIVIDE_BY_ZERO:       return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
        case EXCEPTION_STACK_OVERFLOW:           return "EXCEPTION_STACK_OVERFLOW";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:    return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
        case EXCEPTION_DATATYPE_MISALIGNMENT:    return "EXCEPTION_DATATYPE_MISALIGNMENT";
        case EXCEPTION_NONCONTINUABLE_EXCEPTION: return "EXCEPTION_NONCONTINUABLE_EXCEPTION";
        default:                                 return "WINDOWS_EXCEPTION";
    }
#elif SX_PLATFORM_POSIX
    switch (static_cast<int>(code)) {
        case SIGSEGV: return "SIGSEGV";
        case SIGBUS:  return "SIGBUS";
        case SIGABRT: return "SIGABRT";
        case SIGILL:  return "SIGILL";
        case SIGFPE:  return "SIGFPE";
        default:      return "POSIX_SIGNAL";
    }
#else
    return "UNKNOWN";
#endif
}

void AppendAddressModuleInfoAsyncSafe(ScratchWriter&            w,
                                      uintptr_t                 addr,
                                      const PreAllocatedConfig& cfg) noexcept {
    if (addr == 0u) return;
    for (size_t i = 0u; i < cfg.moduleCount; ++i) {
        const CachedModuleSpan& m = cfg.modules[i];
        if (addr >= m.base && addr < m.end) {
            w.Append(" [");
            w.Append(m.name[0] != '\0' ? m.name : "module");
            w.Append("+");
            w.AppendHex(addr - m.base);
            w.Append("]");
            return;
        }
    }
    if (cfg.cachedModuleBase != 0u && addr >= cfg.cachedModuleBase &&
        (addr - cfg.cachedModuleBase) < 0x20000000u) {
        w.Append(" [");
        w.Append(SX_GAME_ASSEMBLY_NAME);
        w.Append("+");
        w.AppendHex(addr - cfg.cachedModuleBase);
        w.Append("]");
    }
}

void AppendAddressModuleInfoNormal(ScratchWriter& w, uintptr_t addr) noexcept {
    if (addr == 0u) return;
#if SX_PLATFORM_WINDOWS
    HMODULE hMod = nullptr;
    if (::GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(addr),
            &hMod) &&
        hMod != nullptr) {
        const uintptr_t modBase = reinterpret_cast<uintptr_t>(hMod);
        const uintptr_t rva     = (addr >= modBase) ? (addr - modBase) : 0u;
        char modPath[512]{};
        const DWORD len = ::GetModuleFileNameA(hMod, modPath, static_cast<DWORD>(sizeof(modPath)));
        w.Append(" [");
        if (len > 0u && len < sizeof(modPath)) {
            w.Append(BasenameOf(std::string_view(modPath, static_cast<size_t>(len))));
        } else {
            w.Append("unknown_module");
        }
        w.Append("+");
        w.AppendHex(rva);
        w.Append("]");
    }
#elif SX_PLATFORM_POSIX
    Dl_info dli{};
    if (::dladdr(reinterpret_cast<const void*>(addr), &dli) != 0 && dli.dli_fbase != nullptr) {
        const uintptr_t modBase = reinterpret_cast<uintptr_t>(dli.dli_fbase);
        const uintptr_t rva     = (addr >= modBase) ? (addr - modBase) : 0u;
        w.Append(" [");
        if (dli.dli_fname && dli.dli_fname[0] != '\0') {
            w.Append(BasenameOf(dli.dli_fname));
        } else {
            w.Append("unknown_module");
        }
        w.Append("+");
        w.AppendHex(rva);
        if (dli.dli_sname && dli.dli_sname[0] != '\0') {
            w.Append(" ");
            w.Append(dli.dli_sname);
        }
        w.Append("]");
    }
#endif
}

#if SX_PLATFORM_POSIX && !SX_CRASHGUARD_HAS_EXECINFO && SX_CRASHGUARD_HAS_UNWIND
struct UnwindCaptureState {
    uintptr_t* frames = nullptr;
    size_t     count  = 0u;
    size_t     max    = 0u;
};

_Unwind_Reason_Code UnwindCaptureCallback(struct _Unwind_Context* ctx, void* arg) {
    auto* st = static_cast<UnwindCaptureState*>(arg);
    if (!st || st->count >= st->max) {
        return _URC_END_OF_STACK;
    }
    const uintptr_t pc = static_cast<uintptr_t>(_Unwind_GetIP(ctx));
    if (pc != 0u) {
        st->frames[st->count++] = pc;
    }
    return _URC_NO_REASON;
}
#endif

// Zero-malloc, zero-dladdr, non-faulting frame-pointer walk via SafeMem::ReadNoFault.
void AppendNativeBacktraceAsyncSafe(ScratchWriter&            w,
                                    const PreAllocatedConfig& cfg,
                                    uintptr_t                 initialPc,
                                    uintptr_t                 initialFp) noexcept {
    w.AppendLine("--- Native Backtrace ---");
    uintptr_t addrs[kMaxFrames]{};
    size_t    captured = 0u;

    const uintptr_t strippedPc = reinterpret_cast<uintptr_t>(
        SX_STRIP_PAC(reinterpret_cast<void*>(initialPc)));
    if (strippedPc != 0u) {
        addrs[captured++] = strippedPc;
    }

    uintptr_t fp = reinterpret_cast<uintptr_t>(
        SX_STRIP_PAC(reinterpret_cast<void*>(initialFp)));
    while (captured < kMaxFrames && fp != 0u && (fp & (sizeof(uintptr_t) - 1u)) == 0u) {
        uintptr_t frame[2]{}; // [0] = savedFp, [1] = savedLr / returnAddress
        if (!Sx::Platform::SafeMem::ReadNoFault(reinterpret_cast<const void*>(fp), frame, sizeof(frame))) {
            break;
        }
        const uintptr_t nextFp = reinterpret_cast<uintptr_t>(
            SX_STRIP_PAC(reinterpret_cast<void*>(frame[0])));
        const uintptr_t retPc  = reinterpret_cast<uintptr_t>(
            SX_STRIP_PAC(reinterpret_cast<void*>(frame[1])));
        if (retPc == 0u) {
            break;
        }
        addrs[captured++] = retPc;
        if (nextFp <= fp || (nextFp - fp) > (16u * 1024u * 1024u)) {
            break;
        }
        fp = nextFp;
    }

    if (captured == 0u) {
        w.AppendLine("(unavailable)");
        return;
    }

    for (size_t i = 0u; i < captured; ++i) {
        w.Append("  #");
        w.AppendUInt64(i);
        w.Append(" ");
        w.AppendHex(addrs[i], sizeof(void*) * 2u);
        AppendAddressModuleInfoAsyncSafe(w, addrs[i], cfg);
        w.AppendChar('\n');
    }
}

void AppendNativeBacktraceNormal(ScratchWriter& w) noexcept {
    w.AppendLine("--- Native Backtrace ---");
    uintptr_t addrs[kMaxFrames]{};
    size_t    captured = 0u;

#if SX_PLATFORM_WINDOWS
    void* rawFrames[kMaxFrames]{};
    const USHORT n = ::CaptureStackBackTrace(0u, static_cast<DWORD>(kMaxFrames), rawFrames, nullptr);
    captured = static_cast<size_t>(n);
    for (size_t i = 0u; i < captured; ++i) {
        addrs[i] = reinterpret_cast<uintptr_t>(rawFrames[i]);
    }
#elif SX_PLATFORM_POSIX
    #if SX_CRASHGUARD_HAS_EXECINFO
    void* rawFrames[kMaxFrames]{};
    const int n = ::backtrace(rawFrames, static_cast<int>(kMaxFrames));
    if (n > 0) {
        captured = (static_cast<size_t>(n) < kMaxFrames) ? static_cast<size_t>(n) : kMaxFrames;
        for (size_t i = 0u; i < captured; ++i) {
            addrs[i] = reinterpret_cast<uintptr_t>(rawFrames[i]);
        }
    }
    #elif SX_CRASHGUARD_HAS_UNWIND
    UnwindCaptureState st{addrs, 0u, kMaxFrames};
    _Unwind_Backtrace(&UnwindCaptureCallback, &st);
    captured = st.count;
    #endif
#endif

    if (captured == 0u) {
        w.AppendLine("(unavailable)");
        return;
    }

    for (size_t i = 0u; i < captured; ++i) {
        w.Append("  #");
        w.AppendUInt64(i);
        w.Append(" ");
        w.AppendHex(addrs[i], sizeof(void*) * 2u);
        AppendAddressModuleInfoNormal(w, addrs[i]);
        w.AppendChar('\n');
    }
}

void AppendManagedStackIfEnabled(ScratchWriter& w) noexcept {
    if (!g_captureManagedStack.load(std::memory_order_acquire) || !Sx::IsInitialized()) {
        return;
    }
    w.AppendLine("--- Managed Stack ---");
    struct ManagedWalkCtx {
        ScratchWriter* writer = nullptr;
        size_t         count  = 0u;
    };
    ManagedWalkCtx ctx{&w, 0u};
    Sx::System::FastStackWalk::WalkRaw(
        [](Sx::Method m, void* ud) -> bool {
            auto* c = static_cast<ManagedWalkCtx*>(ud);
            if (!c || c->count >= kMaxFrames) return false;
            c->writer->Append("  #");
            c->writer->AppendUInt64(c->count++);
            c->writer->Append(" ");
            if (const Sx::Class decl = m.DeclaringClass(); decl.Valid()) {
                if (const std::string_view ns = decl.Namespace(); !ns.empty()) {
                    c->writer->Append(ns);
                    c->writer->AppendChar('.');
                }
                c->writer->Append(decl.Name());
                c->writer->Append("::");
            }
            c->writer->Append(m.Name());
            c->writer->AppendChar('\n');
            return true;
        },
        &ctx);
    if (ctx.count == 0u) {
        w.AppendLine("(none)");
    }
}

void AppendHooksSection(ScratchWriter& w) {
    w.AppendLine("--- Hooks & Telemetry ---");
#if SX_ENABLE_HOOKS
    const Sx::Hook::Telemetry t = Sx::Hook::GetTelemetry();
    w.Append("Backend: ");
    w.AppendLine(BackendName(Sx::Hook::ActiveBackend()));
    w.Append("Telemetry: activeHooks=");
    w.AppendUInt64(t.activeHooks);
    w.Append(" activeHwHooks=");
    w.AppendUInt64(t.activeHwHooks);
    w.Append(" maxHwHooks=");
    w.AppendUInt64(t.maxHwHooks);
    w.Append(" exceptionsHandled=");
    w.AppendUInt64(t.exceptionsHandled);
    w.Append(" strayBreakpoints=");
    w.AppendUInt64(t.strayBreakpoints);
    w.Append(" foreignBreakpoints=");
    w.AppendUInt64(t.foreignBreakpoints);
    w.Append(" handlerBusyMs=");
    w.AppendUInt64(t.handlerBusyMs);
    w.AppendChar('\n');

    const std::vector<Sx::Hook::HookInfo> hooks = Sx::Hook::ListHooks();
    if (hooks.empty()) {
        w.AppendLine("Active Hooks: (none)");
    } else {
        w.Append("Active Hooks (");
        w.AppendUInt64(hooks.size());
        w.AppendLine("):");
        for (const auto& h : hooks) {
            w.Append("  - ");
            w.Append(h.name);
            w.Append(h.enabled ? " [ENABLED]" : " [DISABLED]");
            w.Append(" target=");
            w.AppendHex(reinterpret_cast<uintptr_t>(h.target), sizeof(void*) * 2u);
            w.Append(" detour=");
            w.AppendHex(reinterpret_cast<uintptr_t>(h.detour), sizeof(void*) * 2u);
            w.Append(" orig=");
            w.AppendHex(reinterpret_cast<uintptr_t>(h.original), sizeof(void*) * 2u);
            w.AppendChar('\n');
        }
    }
#else
    w.AppendLine("Hooks: disabled (SX_ENABLE_HOOKS=0)");
#endif
}

void AppendRecentLogsNormal(ScratchWriter& w) {
    w.AppendLine("--- Recent Logs (Last 64) ---");
    const std::vector<Sx::Log::LogEntry> logs = Sx::Log::GetRecentLogs();
    if (logs.empty()) {
        w.AppendLine("(none)");
        return;
    }
    for (const auto& entry : logs) {
        w.AppendChar('[');
        w.AppendUInt64(entry.timestampMs);
        w.Append("ms][");
        w.Append(LogLevelName(entry.level));
        w.Append("][");
        w.Append(entry.tag);
        w.Append("] ");
        w.AppendLine(entry.message);
    }
}

void FormatSnapshotInto(ScratchWriter& w,
                        uintptr_t      faultAddr,
                        uint32_t       code,
                        bool           asyncSignalSafe,
                        uintptr_t      crashPc = 0u,
                        uintptr_t      crashFp = 0u,
                        uint64_t       explicitTid = 0u) {
    const PreAllocatedConfig& cfg = g_configs[g_activeConfigIdx.load(std::memory_order_acquire) & 1u];

    w.AppendLine("=== SxIL2CPP CrashGuard Diagnostics ===");

    w.Append("Environment: ");
    if (asyncSignalSafe) {
        w.AppendLine(cfg.envSummary[0] != '\0' ? cfg.envSummary : "(not cached)");
    } else {
        const std::string env = Sx::Platform::Env::Summary();
        w.AppendLine(env);
    }

    w.Append("ThreadId: ");
    w.AppendUInt64(explicitTid != 0u ? explicitTid : Sx::Platform::CurrentThreadId());
    w.AppendChar('\n');

    w.Append("Code: ");
    w.AppendHex(code, 8u);
    w.Append(" (");
    w.Append(ExceptionCodeName(code));
    w.AppendLine(")");

    w.Append("FaultAddress: ");
    w.AppendHex(faultAddr, sizeof(void*) * 2u);
    if (asyncSignalSafe) {
        AppendAddressModuleInfoAsyncSafe(w, faultAddr, cfg);
    } else {
        AppendAddressModuleInfoNormal(w, faultAddr);
    }
    w.AppendChar('\n');

    w.Append("IL2CPP: ");
    if (asyncSignalSafe) {
        if (cfg.cachedModuleBase != 0u) {
            w.Append("base=");
            w.AppendHex(cfg.cachedModuleBase, sizeof(void*) * 2u);
            if (cfg.cachedBuildId[0] != '\0') {
                w.Append(" buildId=");
                w.Append(cfg.cachedBuildId);
            }
            w.AppendChar('\n');
        } else {
            w.AppendLine("uninitialized");
        }
    } else if (Sx::IsInitialized()) {
        w.Append("initialized base=");
        w.AppendHex(Sx::ModuleBase(), sizeof(void*) * 2u);
        const std::string buildId = Sx::Platform::Env::ModuleBuildId(Sx::Module());
        if (!buildId.empty()) {
            w.Append(" buildId=");
            w.Append(buildId);
        }
        w.AppendChar('\n');
    } else {
        w.AppendLine("uninitialized");
    }

    if (asyncSignalSafe) {
        AppendNativeBacktraceAsyncSafe(w, cfg, crashPc, crashFp);
        AppendAsyncLogSnapshot(w);
    } else {
        AppendNativeBacktraceNormal(w);
        AppendManagedStackIfEnabled(w);
        AppendHooksSection(w);
        AppendRecentLogsNormal(w);
    }
}

#if SX_PLATFORM_WINDOWS

void ConvertPathToWideWin(std::string_view utf8, wchar_t* out, size_t cap) noexcept {
    if (!out || cap == 0u) return;
    out[0] = L'\0';
    if (utf8.empty()) return;
    const int n = ::MultiByteToWideChar(
        CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out, static_cast<int>(cap - 1u));
    if (n > 0) {
        out[n] = L'\0';
    }
}

void WriteCrashFileWin(const char* data, size_t len) noexcept {
    const PreAllocatedConfig& cfg = g_configs[g_activeConfigIdx.load(std::memory_order_acquire) & 1u];
    if (!data || len == 0u || cfg.crashPathW[0] == L'\0') return;
    HANDLE hFile = ::CreateFileW(
        cfg.crashPathW,
        GENERIC_WRITE,
        FILE_SHARE_READ,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return;

    size_t offset = 0u;
    while (offset < len) {
        const DWORD chunk = static_cast<DWORD>(
            ((len - offset) > 0x40000000u) ? 0x40000000u : (len - offset));
        DWORD written = 0u;
        if (!::WriteFile(hFile, data + offset, chunk, &written, nullptr) || written == 0u) {
            break;
        }
        offset += static_cast<size_t>(written);
    }
    ::CloseHandle(hFile);
}

void ExtractWinPcFp(const CONTEXT* ctx, uintptr_t& outPc, uintptr_t& outFp) noexcept {
    outPc = 0u;
    outFp = 0u;
    if (!ctx) return;
#if SX_ARCH_X64
    outPc = static_cast<uintptr_t>(ctx->Rip);
    outFp = static_cast<uintptr_t>(ctx->Rbp);
#elif SX_ARCH_X86
    outPc = static_cast<uintptr_t>(ctx->Eip);
    outFp = static_cast<uintptr_t>(ctx->Ebp);
#elif SX_ARCH_ARM64
    outPc = static_cast<uintptr_t>(ctx->Pc);
    outFp = static_cast<uintptr_t>(ctx->Fp);
#endif
}

void StackOverflowWriterLoop() noexcept {
    while (g_overflowReqEvent != nullptr) {
        if (::WaitForSingleObject(g_overflowReqEvent, INFINITE) != WAIT_OBJECT_0) {
            break;
        }
        if (g_overflowStop.load(std::memory_order_acquire)) {
            break;
        }
        ScratchWriter w(g_scratchBuf, sizeof(g_scratchBuf));
        FormatSnapshotInto(w,
                           g_overflowFaultAddr.load(std::memory_order_acquire),
                           g_overflowCode.load(std::memory_order_acquire),
                           /*asyncSignalSafe=*/true,
                           g_overflowPc.load(std::memory_order_acquire),
                           g_overflowFp.load(std::memory_order_acquire),
                           g_overflowTid.load(std::memory_order_acquire));
        WriteCrashFileWin(w.Data(), w.Size());
        if (g_overflowDoneEvent != nullptr) {
            ::SetEvent(g_overflowDoneEvent);
        }
    }
}

bool IsFatalWindowsCode(DWORD code) noexcept {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION:
        case EXCEPTION_IN_PAGE_ERROR:
        case EXCEPTION_ILLEGAL_INSTRUCTION:
        case EXCEPTION_PRIV_INSTRUCTION:
        case EXCEPTION_INT_DIVIDE_BY_ZERO:
        case EXCEPTION_FLT_DIVIDE_BY_ZERO:
        case EXCEPTION_STACK_OVERFLOW:
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
        case EXCEPTION_DATATYPE_MISALIGNMENT:
        case EXCEPTION_NONCONTINUABLE_EXCEPTION:
            return true;
        default:
            return false;
    }
}

bool IsImmediateVehFatalCode(DWORD code, DWORD flags) noexcept {
    if ((flags & EXCEPTION_NONCONTINUABLE) != 0u) return true;
    switch (code) {
        case EXCEPTION_STACK_OVERFLOW:
        case EXCEPTION_ILLEGAL_INSTRUCTION:
        case EXCEPTION_PRIV_INSTRUCTION:
        case EXCEPTION_NONCONTINUABLE_EXCEPTION:
            return true;
        default:
            return false;
    }
}

struct EnrichedTryCtx {
    uintptr_t addr;
    uint32_t  code;
    size_t    outLen;
};

void FormatEnrichedBody(void* rawCtx) {
    auto* c = static_cast<EnrichedTryCtx*>(rawCtx);
    ScratchWriter enriched(g_enrichedScratchBuf, sizeof(g_enrichedScratchBuf));
    FormatSnapshotInto(enriched, c->addr, c->code, /*asyncSignalSafe=*/false);
    c->outLen = enriched.Size();
}

void CaptureAndWriteWindowsCrash(EXCEPTION_POINTERS* ep, bool allowEnrichedSecondPass) noexcept {
    if (!ep || !ep->ExceptionRecord) return;
    if (g_inCrashHandler.exchange(true, std::memory_order_acq_rel)) {
        return;
    }

    const uint32_t  code = static_cast<uint32_t>(ep->ExceptionRecord->ExceptionCode);
    const uintptr_t addr = reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress);
    uintptr_t       pc   = addr;
    uintptr_t       fp   = 0u;
    ExtractWinPcFp(ep->ContextRecord, pc, fp);
    if (pc == 0u) pc = addr;

    // Offload EXCEPTION_STACK_OVERFLOW to the pre-spawned dedicated stack thread
    // so formatting & CreateFileW never exhaust the tiny remaining guard page.
    if (code == EXCEPTION_STACK_OVERFLOW &&
        g_overflowReqEvent != nullptr &&
        g_overflowDoneEvent != nullptr &&
        !g_overflowStop.load(std::memory_order_acquire)) {
        g_overflowFaultAddr.store(addr, std::memory_order_release);
        g_overflowCode.store(code, std::memory_order_release);
        g_overflowPc.store(pc, std::memory_order_release);
        g_overflowFp.store(fp, std::memory_order_release);
        g_overflowTid.store(Sx::Platform::CurrentThreadId(), std::memory_order_release);
        ::SetEvent(g_overflowReqEvent);
        (void)::WaitForSingleObject(g_overflowDoneEvent, 3000u);
        g_inCrashHandler.store(false, std::memory_order_release);
        return;
    }

    // Stage 1: ALWAYS write the zero-malloc, zero-lock async-safe snapshot FIRST
    // so corrupted heaps or held mutexes can never prevent the crash file from landing on disk.
    {
        ScratchWriter safeWriter(g_scratchBuf, sizeof(g_scratchBuf));
        FormatSnapshotInto(safeWriter, addr, code, /*asyncSignalSafe=*/true, pc, fp);
        WriteCrashFileWin(safeWriter.Data(), safeWriter.Size());
    }

    // Stage 2: Optional enriched pass (only in UEF when not stack-overflow / heap-corruption),
    // guarded by SafeMem::SafeCall + try/catch so any secondary fault preserves Stage 1's file.
    constexpr uint32_t kStatusHeapCorruption = 0xC0000374u;
    if (allowEnrichedSecondPass && code != kStatusHeapCorruption) {
        EnrichedTryCtx ctx{addr, code, 0u};
        const bool ok = Sx::Platform::SafeMem::SafeCall(
            [](void* p) {
                SX_TRY {
                    FormatEnrichedBody(p);
                } SX_CATCH_ALL {
                }
            },
            &ctx);
        if (ok && ctx.outLen > 0u) {
            WriteCrashFileWin(g_enrichedScratchBuf, ctx.outLen);
        }
    }

    g_inCrashHandler.store(false, std::memory_order_release);
}

LONG CALLBACK WinVectoredExceptionHandler(EXCEPTION_POINTERS* ep) {
    if (!g_installed.load(std::memory_order_acquire) || !ep || !ep->ExceptionRecord) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    // Never fire on faults intentionally guarded by SafeMem::TryReadBytes / SafeMem::SafeCall!
    if (Sx::Platform::SafeMem::IsInSafeGuard()) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    const DWORD code  = ep->ExceptionRecord->ExceptionCode;
    const DWORD flags = ep->ExceptionRecord->ExceptionFlags;

    // Only flush immediately from VEH for non-continuable / stack-overflow / illegal-insn
    // crashes that may bypass SetUnhandledExceptionFilter; strictly async-safe (no malloc/locks).
    if (IsImmediateVehFatalCode(code, flags)) {
        const uintptr_t addr = reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress);
        g_lastVehCode.store(static_cast<uint32_t>(code), std::memory_order_relaxed);
        g_lastVehAddr.store(addr, std::memory_order_relaxed);
        CaptureAndWriteWindowsCrash(ep, /*allowEnrichedSecondPass=*/false);
    }

    return EXCEPTION_CONTINUE_SEARCH;
}

LONG WINAPI WinUnhandledExceptionFilter(EXCEPTION_POINTERS* ep) {
    if (g_installed.load(std::memory_order_acquire) && ep && ep->ExceptionRecord) {
        const DWORD     code = ep->ExceptionRecord->ExceptionCode;
        const uintptr_t addr = reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress);
        if (IsFatalWindowsCode(code)) {
            const bool alreadyWrote =
                (g_lastVehCode.load(std::memory_order_relaxed) == static_cast<uint32_t>(code)) &&
                (g_lastVehAddr.load(std::memory_order_relaxed) == addr);
            if (!alreadyWrote) {
                CaptureAndWriteWindowsCrash(ep, /*allowEnrichedSecondPass=*/true);
            }
        }
    }

    if (g_chainPrevious.load(std::memory_order_acquire) && g_prevUef != nullptr) {
        return g_prevUef(ep);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

#elif SX_PLATFORM_POSIX

void ExtractPosixPcFp(void* uctx, uintptr_t& outPc, uintptr_t& outFp) noexcept {
    outPc = 0u;
    outFp = 0u;
    if (uctx == nullptr) return;
#if SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    const auto* uc = static_cast<const ucontext_t*>(uctx);
    #if SX_ARCH_ARM64
    outPc = static_cast<uintptr_t>(uc->uc_mcontext.pc);
    outFp = static_cast<uintptr_t>(uc->uc_mcontext.regs[29]);
    #elif SX_ARCH_ARM32
    outPc = static_cast<uintptr_t>(uc->uc_mcontext.arm_pc);
    outFp = static_cast<uintptr_t>(uc->uc_mcontext.arm_fp);
    #elif SX_ARCH_X64
    outPc = static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_RIP]);
    outFp = static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_RBP]);
    #elif SX_ARCH_X86
    outPc = static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_EIP]);
    outFp = static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_EBP]);
    #else
    (void)uc;
    #endif
#elif SX_PLATFORM_IOS && SX_ARCH_ARM64
    const auto* uc = static_cast<const ucontext_t*>(uctx);
    if (uc->uc_mcontext != nullptr) {
        const auto& ss = uc->uc_mcontext->__ss;
    #if defined(__DARWIN_OPAQUE_ARM_THREAD_STATE64) && __DARWIN_OPAQUE_ARM_THREAD_STATE64
        #if SX_CRASHGUARD_HAS_PTRAUTH
        const void* rawPc = ss.__opaque_pc;
        const void* rawFp = ss.__opaque_fp;
            #if defined(__DARWIN_ARM_THREAD_STATE64_FLAGS_NO_PTRAUTH)
        if ((ss.__opaque_flags & __DARWIN_ARM_THREAD_STATE64_FLAGS_NO_PTRAUTH) != 0) {
            outPc = reinterpret_cast<uintptr_t>(rawPc);
            outFp = reinterpret_cast<uintptr_t>(rawFp);
        } else
            #endif
        {
            // Non-faulting XPACI/XPACD strip: never execute AUTIA/AUTDA (arm_thread_state64_get_pc/fp)
            // inside a crash handler, which synchronously faults under FPAC on corrupted PC/FP!
            outPc = reinterpret_cast<uintptr_t>(
                ptrauth_strip(rawPc, ptrauth_key_process_independent_code));
            outFp = reinterpret_cast<uintptr_t>(
                ptrauth_strip(rawFp, ptrauth_key_process_independent_data));
        }
        #else
        outPc = static_cast<uintptr_t>(arm_thread_state64_get_pc(ss));
        outFp = static_cast<uintptr_t>(arm_thread_state64_get_fp(ss));
        #endif
    #else
        outPc = static_cast<uintptr_t>(ss.__pc);
        outFp = static_cast<uintptr_t>(ss.__fp);
    #endif
    }
#endif
}

void WriteCrashFilePosix(const char* data, size_t len) noexcept {
    const PreAllocatedConfig& cfg = g_configs[g_activeConfigIdx.load(std::memory_order_acquire) & 1u];
    if (!data || len == 0u || cfg.crashPath[0] == '\0') return;
    const int fd = ::open(cfg.crashPath, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;

    size_t offset = 0u;
    while (offset < len) {
        const ssize_t w = ::write(fd, data + offset, len - offset);
        if (w < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (w == 0) break;
        offset += static_cast<size_t>(w);
    }
    ::close(fd);
}

int SignalIndex(int sig) noexcept {
    for (size_t i = 0u; i < kTrackedSignalCount; ++i) {
        if (kTrackedSignals[i] == sig) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void ChainPosixSignal(int sig, siginfo_t* info, void* uctx, const struct sigaction& prev) noexcept {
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

    struct sigaction dfl{};
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    ::sigaction(sig, &dfl, nullptr);
    ::raise(sig);
}

void PosixSignalHandler(int sig, siginfo_t* info, void* uctx) {
    const int savedErrno = errno;
    const int idx        = SignalIndex(sig);

    // 1. Skip faults actively guarded by SafeMem::TryReadBytes / SafeMem::SafeCall
    //    so probing unreadable memory never overwrites sx_last_crash.txt!
    if (Sx::Platform::SafeMem::IsInSafeGuard()) {
        if (idx >= 0) {
            errno = savedErrno;
            ChainPosixSignal(sig, info, uctx, g_prevSignals[idx]);
            return;
        }
    }

    // 2. Skip non-fatal Sx::Watch mprotect(PROT_READ) page write-traps regardless of
    //    whether CrashGuard::Install() ran before or after WatchManager::InstallDataWatch()!
    if (sig == SIGSEGV) {
        if (const auto watchFilter =
                Sx::Watch::Detail::g_posixFaultPreFilter.load(std::memory_order_acquire)) {
            if (watchFilter(sig, info, uctx)) {
                errno = savedErrno;
                return;
            }
        }
    }

    if (!g_inCrashHandler.exchange(true, std::memory_order_acq_rel)) {
        const uintptr_t faultAddr = (info != nullptr) ? reinterpret_cast<uintptr_t>(info->si_addr) : 0u;
        uintptr_t       pc        = 0u;
        uintptr_t       fp        = 0u;
        ExtractPosixPcFp(uctx, pc, fp);
        if (pc == 0u) pc = faultAddr;

        ScratchWriter w(g_scratchBuf, sizeof(g_scratchBuf));
        FormatSnapshotInto(
            w, faultAddr, static_cast<uint32_t>(sig), /*asyncSignalSafe=*/true, pc, fp);
        WriteCrashFilePosix(w.Data(), w.Size());
        // Release guard BEFORE chaining so non-fatal downstream handlers (e.g. IL2CPP NRE)
        // never leave CrashGuard permanently latched.
        g_inCrashHandler.store(false, std::memory_order_release);
    }

    errno = savedErrno;
    if (g_chainPrevious.load(std::memory_order_acquire) && idx >= 0) {
        ChainPosixSignal(sig, info, uctx, g_prevSignals[idx]);
        return;
    }

    struct sigaction dfl{};
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    ::sigaction(sig, &dfl, nullptr);
    ::raise(sig);
}

#endif // platform

} // namespace

bool Install(const CrashGuardOptions& opts) {
    std::lock_guard lock(g_stateMutex);

    std::string dir = !opts.outputDir.empty()
                          ? std::string(opts.outputDir)
                          : Sx::Platform::Paths::WritableDir();
    if (!dir.empty()) {
        (void)Sx::Platform::Paths::EnsureDir(dir);
    }
    const std::string fullPath = Sx::Platform::Paths::Join(dir, "sx_last_crash.txt");
    if (fullPath.empty() || fullPath.size() >= kPathCap) {
        return false;
    }

    // Populate inactive double-buffer slot first so concurrent crash handlers never read torn state.
    const uint32_t curIdx  = g_activeConfigIdx.load(std::memory_order_relaxed) & 1u;
    const uint32_t nextIdx = g_installed.load(std::memory_order_acquire) ? (curIdx ^ 1u) : 0u;
    PreAllocatedConfig& nextCfg = g_configs[nextIdx];

    CopyNullTerminated(fullPath, nextCfg.crashPath, sizeof(nextCfg.crashPath));
#if SX_PLATFORM_WINDOWS
    ConvertPathToWideWin(fullPath, nextCfg.crashPathW, kPathCap);
#endif

    CopyNullTerminated(Sx::Platform::Env::Summary(), nextCfg.envSummary, sizeof(nextCfg.envSummary));
    if (Sx::IsInitialized()) {
        nextCfg.cachedModuleBase = Sx::ModuleBase();
        CopyNullTerminated(Sx::Platform::Env::ModuleBuildId(Sx::Module()),
                           nextCfg.cachedBuildId,
                           sizeof(nextCfg.cachedBuildId));
    } else {
        nextCfg.cachedModuleBase = 0u;
        nextCfg.cachedBuildId[0] = '\0';
    }
    PopulateCachedModules(nextCfg);

    g_activeConfigIdx.store(nextIdx, std::memory_order_release);
    g_chainPrevious.store(opts.chainPreviousHandler, std::memory_order_release);
    g_captureManagedStack.store(opts.captureManagedStack, std::memory_order_release);

    if (g_installed.load(std::memory_order_acquire)) {
        return true;
    }

    // Seed async-safe log ring from existing Log entries and subscribe live sink.
    g_asyncLogCount.store(0u, std::memory_order_release);
    const auto recent = Sx::Log::GetRecentLogs();
    for (const auto& e : recent) {
        PushAsyncLogLine(e.level, e.tag, e.message);
    }
    const uint32_t tok = Sx::Log::AddSink(&AsyncLogSinkCallback, nullptr);
    g_logSinkToken.store(tok, std::memory_order_release);

#if SX_PLATFORM_WINDOWS
    g_lastVehCode.store(0u, std::memory_order_relaxed);
    g_lastVehAddr.store(0u, std::memory_order_relaxed);

    g_overflowStop.store(false, std::memory_order_release);
    g_overflowReqEvent  = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_overflowDoneEvent = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (g_overflowReqEvent != nullptr && g_overflowDoneEvent != nullptr) {
        SX_TRY {
            OverflowThread() = std::thread(&StackOverflowWriterLoop);
        } SX_CATCH_ALL {
            ::CloseHandle(g_overflowReqEvent);
            ::CloseHandle(g_overflowDoneEvent);
            g_overflowReqEvent  = nullptr;
            g_overflowDoneEvent = nullptr;
        }
    }

    g_vehHandle = ::AddVectoredExceptionHandler(0u, &WinVectoredExceptionHandler);
    g_prevUef   = ::SetUnhandledExceptionFilter(&WinUnhandledExceptionFilter);
#elif SX_PLATFORM_POSIX
    stack_t curStack{};
    if (::sigaltstack(nullptr, &curStack) == 0 && (curStack.ss_flags & SS_DISABLE) != 0) {
        stack_t altStack{};
        altStack.ss_sp    = g_altSignalStack;
        altStack.ss_size  = sizeof(g_altSignalStack);
        altStack.ss_flags = 0;
        if (::sigaltstack(&altStack, nullptr) == 0) {
            g_altStackInstalled = true;
            g_altStackThread    = ::pthread_self();
        }
    }

    for (size_t i = 0u; i < kTrackedSignalCount; ++i) {
        ::sigaction(kTrackedSignals[i], nullptr, &g_prevSignals[i]);
    }
    std::atomic_thread_fence(std::memory_order_release);

    struct sigaction sa{};
    sa.sa_sigaction = &PosixSignalHandler;
    sa.sa_flags     = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);

    for (size_t i = 0u; i < kTrackedSignalCount; ++i) {
        struct sigaction prev{};
        if (::sigaction(kTrackedSignals[i], &sa, &prev) == 0 &&
            prev.sa_sigaction != &PosixSignalHandler) {
            g_prevSignals[i] = prev;
        }
    }
#endif

    if (!g_shutdownHookRegistered) {
        Sx::RegisterShutdownHook(&Uninstall);
        g_shutdownHookRegistered = true;
    }

    g_installed.store(true, std::memory_order_release);
    return true;
}

void Uninstall() {
    std::lock_guard lock(g_stateMutex);
    if (!g_installed.exchange(false, std::memory_order_acq_rel)) {
        return;
    }

#if SX_PLATFORM_WINDOWS
    if (g_vehHandle != nullptr) {
        ::RemoveVectoredExceptionHandler(g_vehHandle);
        g_vehHandle = nullptr;
    }
    ::SetUnhandledExceptionFilter(g_prevUef);
    g_prevUef = nullptr;

    g_overflowStop.store(true, std::memory_order_release);
    if (g_overflowReqEvent != nullptr) {
        ::SetEvent(g_overflowReqEvent);
    }
    std::thread& ovThread = OverflowThread();
    if (ovThread.joinable()) {
        if (ovThread.get_id() == std::this_thread::get_id()) {
            ovThread.detach();
        } else {
            SX_TRY {
                ovThread.join();
            } SX_CATCH_ALL {
            }
        }
    }
    if (g_overflowReqEvent != nullptr) {
        ::CloseHandle(g_overflowReqEvent);
        g_overflowReqEvent = nullptr;
    }
    if (g_overflowDoneEvent != nullptr) {
        ::CloseHandle(g_overflowDoneEvent);
        g_overflowDoneEvent = nullptr;
    }
#elif SX_PLATFORM_POSIX
    for (size_t i = 0u; i < kTrackedSignalCount; ++i) {
        struct sigaction cur{};
        if (::sigaction(kTrackedSignals[i], nullptr, &cur) == 0 &&
            (cur.sa_flags & SA_SIGINFO) != 0 &&
            cur.sa_sigaction == &PosixSignalHandler) {
            ::sigaction(kTrackedSignals[i], &g_prevSignals[i], nullptr);
        }
    }
    if (g_altStackInstalled && ::pthread_equal(::pthread_self(), g_altStackThread) != 0) {
        stack_t curStack{};
        if (::sigaltstack(nullptr, &curStack) == 0 &&
            curStack.ss_sp == g_altSignalStack &&
            (curStack.ss_flags & SS_ONSTACK) == 0) {
            stack_t dis{};
            dis.ss_flags = SS_DISABLE;
            if (::sigaltstack(&dis, nullptr) == 0) {
                g_altStackInstalled = false;
            }
        }
    }
#endif

    const uint32_t tok = g_logSinkToken.exchange(0u, std::memory_order_acq_rel);
    if (tok != 0u) {
        (void)Sx::Log::RemoveSink(tok);
    }
}

bool IsInstalled() noexcept {
    return g_installed.load(std::memory_order_acquire);
}

std::string LastCrashPath() {
    std::lock_guard lock(g_stateMutex);
    const PreAllocatedConfig& cfg = g_configs[g_activeConfigIdx.load(std::memory_order_acquire) & 1u];
    return std::string(cfg.crashPath);
}

std::string FormatDiagnosticsSnapshot(uintptr_t faultAddr, uint32_t code) {
    std::string buf(kScratchCap, '\0');
    ScratchWriter w(buf.data(), buf.size());
    FormatSnapshotInto(w, faultAddr, code, /*asyncSignalSafe=*/false);
    buf.resize(w.Size());
    return buf;
}

} // namespace Sx::CrashGuard

#else // !(defined(SX_ENABLE_CRASHGUARD) && SX_ENABLE_CRASHGUARD)

namespace Sx::CrashGuard::Detail {
void DisabledCrashGuardAnchor() noexcept {}
} // namespace Sx::CrashGuard::Detail

#endif // defined(SX_ENABLE_CRASHGUARD) && SX_ENABLE_CRASHGUARD
