#include "../../include/SxIL2CPP/Diagnostics/CrashGuard.hpp"

#if defined(SX_ENABLE_CRASHGUARD) && SX_ENABLE_CRASHGUARD

#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Platform/DynLib.hpp"
#include "../../include/SxIL2CPP/Platform/Env.hpp"
#include "../../include/SxIL2CPP/Platform/Paths.hpp"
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
#elif SX_PLATFORM_POSIX
    #include <cerrno>
    #include <dlfcn.h>
    #include <fcntl.h>
    #include <signal.h>
    #include <unistd.h>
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

constexpr size_t kPathCap         = 1024u;
constexpr size_t kEnvCap          = 1024u;
constexpr size_t kBuildIdCap      = 128u;
constexpr size_t kScratchCap      = 65536u;
constexpr size_t kMaxFrames       = 32u;
constexpr size_t kAsyncLogSlots   = 64u;
constexpr size_t kAsyncLogLineCap = 256u;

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
// Lock-Free Seqlock Log Mirror (64 recent entries, async-signal-safe readable)
// -----------------------------------------------------------------------------
struct AsyncLogSlot {
    std::atomic<uint32_t> seq{0u};
    uint32_t              len = 0u;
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
        ++s;
    }
    slot.seq.store(s + 1u, std::memory_order_release);

    ScratchWriter w(slot.line, sizeof(slot.line));
    w.AppendChar('[');
    w.Append(LogLevelName(level));
    w.Append("][");
    w.Append(tag);
    w.Append("] ");
    w.Append(msg);
    slot.len = static_cast<uint32_t>(w.Size());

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
        const uint32_t n = (slot.len < sizeof(copyBuf)) ? slot.len : static_cast<uint32_t>(sizeof(copyBuf) - 1u);
        std::memcpy(copyBuf, slot.line, n);
        const uint32_t s2 = slot.seq.load(std::memory_order_acquire);
        if (s1 != s2 || n == 0u) continue;
        w.Append(std::string_view(copyBuf, n));
        w.AppendChar('\n');
    }
}

// -----------------------------------------------------------------------------
// Pre-Allocated CrashGuard Global State
// -----------------------------------------------------------------------------
std::mutex            g_stateMutex;
std::atomic<bool>     g_installed{false};
std::atomic<bool>     g_chainPrevious{true};
std::atomic<bool>     g_captureManagedStack{false};
std::atomic<bool>     g_inCrashHandler{false};
bool                  g_shutdownHookRegistered = false;

char                  g_crashPath[kPathCap]{};
char                  g_envSummary[kEnvCap]{};
char                  g_cachedBuildId[kBuildIdCap]{};
uintptr_t             g_cachedModuleBase = 0u;
char                  g_scratchBuf[kScratchCap]{};

#if SX_PLATFORM_WINDOWS
wchar_t               g_crashPathW[kPathCap]{};
PVOID                 g_vehHandle = nullptr;
LPTOP_LEVEL_EXCEPTION_FILTER g_prevUef = nullptr;
std::atomic<uint32_t> g_lastVehCode{0u};
std::atomic<uintptr_t> g_lastVehAddr{0u};
#elif SX_PLATFORM_POSIX
constexpr int kTrackedSignals[] = {SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGFPE};
constexpr size_t kTrackedSignalCount = sizeof(kTrackedSignals) / sizeof(kTrackedSignals[0]);
struct sigaction g_prevSignals[kTrackedSignalCount]{};
#endif

// -----------------------------------------------------------------------------
// Platform Exception/Signal Names & Address Resolution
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

void AppendAddressModuleInfo(ScratchWriter& w, uintptr_t addr) noexcept {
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

void AppendNativeBacktrace(ScratchWriter& w) noexcept {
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
        AppendAddressModuleInfo(w, addrs[i]);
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
                        bool           asyncSignalSafe) {
    w.AppendLine("=== SxIL2CPP CrashGuard Diagnostics ===");

    w.Append("Environment: ");
    if (asyncSignalSafe) {
        w.AppendLine(g_envSummary[0] != '\0' ? g_envSummary : "(not cached)");
    } else {
        const std::string env = Sx::Platform::Env::Summary();
        w.AppendLine(env);
    }

    w.Append("ThreadId: ");
    w.AppendUInt64(Sx::Platform::CurrentThreadId());
    w.AppendChar('\n');

    w.Append("Code: ");
    w.AppendHex(code, 8u);
    w.Append(" (");
    w.Append(ExceptionCodeName(code));
    w.AppendLine(")");

    w.Append("FaultAddress: ");
    w.AppendHex(faultAddr, sizeof(void*) * 2u);
    AppendAddressModuleInfo(w, faultAddr);
    w.AppendChar('\n');

    w.Append("IL2CPP: ");
    if (asyncSignalSafe) {
        if (g_cachedModuleBase != 0u) {
            w.Append("base=");
            w.AppendHex(g_cachedModuleBase, sizeof(void*) * 2u);
            if (g_cachedBuildId[0] != '\0') {
                w.Append(" buildId=");
                w.Append(g_cachedBuildId);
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

    AppendNativeBacktrace(w);

    if (asyncSignalSafe) {
        AppendAsyncLogSnapshot(w);
    } else {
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
    if (!data || len == 0u || g_crashPathW[0] == L'\0') return;
    HANDLE hFile = ::CreateFileW(
        g_crashPathW,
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

void CaptureAndWriteWindowsCrash(EXCEPTION_POINTERS* ep, bool asyncSafeOnly) noexcept {
    if (!ep || !ep->ExceptionRecord) return;
    if (g_inCrashHandler.exchange(true, std::memory_order_acq_rel)) {
        return;
    }

    const uint32_t  code = static_cast<uint32_t>(ep->ExceptionRecord->ExceptionCode);
    const uintptr_t addr = reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress);

    ScratchWriter w(g_scratchBuf, sizeof(g_scratchBuf));
    try {
        FormatSnapshotInto(w, addr, code, asyncSafeOnly);
    } catch (...) {
        ScratchWriter fallback(g_scratchBuf, sizeof(g_scratchBuf));
        FormatSnapshotInto(fallback, addr, code, true);
        WriteCrashFileWin(fallback.Data(), fallback.Size());
        g_inCrashHandler.store(false, std::memory_order_release);
        return;
    }

    WriteCrashFileWin(w.Data(), w.Size());
    g_inCrashHandler.store(false, std::memory_order_release);
}

LONG CALLBACK WinVectoredExceptionHandler(EXCEPTION_POINTERS* ep) {
    if (!g_installed.load(std::memory_order_acquire) || !ep || !ep->ExceptionRecord) {
        return EXCEPTION_CONTINUE_SEARCH;
    }

    const DWORD code  = ep->ExceptionRecord->ExceptionCode;
    const DWORD flags = ep->ExceptionRecord->ExceptionFlags;

    // Never interfere with SEH SafeMem reads or IL2CPP managed NullReferenceException SEH!
    // Only flush immediately from VEH for non-continuable / stack-overflow / illegal-insn
    // crashes that may bypass SetUnhandledExceptionFilter; always return EXCEPTION_CONTINUE_SEARCH.
    if (IsImmediateVehFatalCode(code, flags)) {
        const uintptr_t addr = reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress);
        g_lastVehCode.store(static_cast<uint32_t>(code), std::memory_order_relaxed);
        g_lastVehAddr.store(addr, std::memory_order_relaxed);
        CaptureAndWriteWindowsCrash(ep, code == EXCEPTION_STACK_OVERFLOW);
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
                CaptureAndWriteWindowsCrash(ep, false);
            }
        }
    }

    if (g_chainPrevious.load(std::memory_order_acquire) && g_prevUef != nullptr) {
        return g_prevUef(ep);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

#elif SX_PLATFORM_POSIX

void WriteCrashFilePosix(const char* data, size_t len) noexcept {
    if (!data || len == 0u || g_crashPath[0] == '\0') return;
    const int fd = ::open(g_crashPath, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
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
    const int idx = SignalIndex(sig);

    if (!g_inCrashHandler.exchange(true, std::memory_order_acq_rel)) {
        const uintptr_t faultAddr = (info != nullptr) ? reinterpret_cast<uintptr_t>(info->si_addr) : 0u;
        ScratchWriter   w(g_scratchBuf, sizeof(g_scratchBuf));
        FormatSnapshotInto(w, faultAddr, static_cast<uint32_t>(sig), /*asyncSignalSafe=*/true);
        WriteCrashFilePosix(w.Data(), w.Size());
        // Release guard BEFORE chaining so non-fatal handlers (SafeMem siglongjmp / IL2CPP NRE)
        // never leave CrashGuard permanently latched.
        g_inCrashHandler.store(false, std::memory_order_release);
    }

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

    CopyNullTerminated(fullPath, g_crashPath, sizeof(g_crashPath));
#if SX_PLATFORM_WINDOWS
    ConvertPathToWideWin(fullPath, g_crashPathW, kPathCap);
#endif

    CopyNullTerminated(Sx::Platform::Env::Summary(), g_envSummary, sizeof(g_envSummary));
    if (Sx::IsInitialized()) {
        g_cachedModuleBase = Sx::ModuleBase();
        CopyNullTerminated(Sx::Platform::Env::ModuleBuildId(Sx::Module()),
                           g_cachedBuildId,
                           sizeof(g_cachedBuildId));
    } else {
        g_cachedModuleBase = 0u;
        g_cachedBuildId[0] = '\0';
    }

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
    g_vehHandle = ::AddVectoredExceptionHandler(0u, &WinVectoredExceptionHandler);
    g_prevUef   = ::SetUnhandledExceptionFilter(&WinUnhandledExceptionFilter);
#elif SX_PLATFORM_POSIX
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
#elif SX_PLATFORM_POSIX
    for (size_t i = 0u; i < kTrackedSignalCount; ++i) {
        struct sigaction cur{};
        if (::sigaction(kTrackedSignals[i], nullptr, &cur) == 0 &&
            (cur.sa_flags & SA_SIGINFO) != 0 &&
            cur.sa_sigaction == &PosixSignalHandler) {
            ::sigaction(kTrackedSignals[i], &g_prevSignals[i], nullptr);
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
    return std::string(g_crashPath);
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
