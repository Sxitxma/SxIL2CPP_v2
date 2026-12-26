#include "../../include/SxIL2CPP/Diagnostics/Tracer.hpp"

#if defined(SX_ENABLE_TRACER) && SX_ENABLE_TRACER

#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Method.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"
#include "../../include/SxIL2CPP/Platform/DynLib.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#if SX_COMPILER_MSVC
    #include <intrin.h>
#endif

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
    #include <fcntl.h>
    #include <unistd.h>
#endif

namespace Sx::Tracer {

namespace {

constexpr std::string_view kLogTag          = "Tracer";
constexpr size_t           kDefaultMaxEvents = 65536u;
constexpr size_t           kMaxPreReserveCap = 262144u;

// Universal IL2CPP invoker ABI shim:
//   - Unity <= 2021.x: void* (*)(Il2CppMethodPointer, const MethodInfo*, void*, void**)
//   - Unity >= 2022.2: void  (*)(Il2CppMethodPointer, const MethodInfo*, void*, void**, void*)
// Forwarding all 5 parameters and returning void* preserves registers and stack
// cleanliness under x64 (Win64/SysV), x86 (cdecl), ARM64 (AAPCS64), and ARM32 (AAPCS).
using InvokerFn = void* (*)(Il2CppMethodPointer, const MethodInfo*, void*, void**, void*);

#if SX_COMPILER_MSVC
    #pragma warning(push)
    #pragma warning(disable : 4324) // structure was padded due to alignment specifier
#endif
struct TracedSlot {
    const MethodInfo* method      = nullptr;
    void**            invokerSlot = nullptr;
    void*             origInvoker = nullptr;
    std::string       displayName;
    uintptr_t         va          = 0u;
    uintptr_t         rva         = 0u;
    std::atomic<bool> active{false};
    std::atomic<bool> hiddenFromStats{false};

    // Isolate hot write-heavy counters on a separate cache line from read-mostly origInvoker/active.
    alignas(64) std::atomic<uint64_t> callCount{0u};
    std::atomic<uint64_t>             totalNs{0u};
    std::atomic<uint64_t>             maxNs{0u};
};
#if SX_COMPILER_MSVC
    #pragma warning(pop)
#endif

std::shared_mutex                                                g_slotsMutex;
std::unordered_map<const MethodInfo*, std::shared_ptr<TracedSlot>> g_activeSlots;
// Keeps tombstoned slots so calls racing with UntraceMethod()/StopAll() still
// forward cleanly to the original invoker without losing origInvoker or UAF.
std::unordered_map<const MethodInfo*, std::shared_ptr<TracedSlot>> g_retiredSlots;

std::mutex              g_eventsMutex;
std::vector<TraceEvent> g_eventRing;
size_t                  g_eventHead    = 0u;
size_t                  g_eventCount   = 0u;
size_t                  g_eventCap     = kDefaultMaxEvents;
uint64_t                g_epochNs      = 0u;

std::atomic<bool>       g_shutdownHookRegistered{false};

uint64_t NowNs() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

uint32_t CurrentProcessId() noexcept {
#if SX_PLATFORM_WINDOWS
    return static_cast<uint32_t>(::GetCurrentProcessId());
#elif SX_PLATFORM_POSIX
    return static_cast<uint32_t>(::getpid());
#else
    return 1u;
#endif
}

uintptr_t CaptureCallerReturnAddress() noexcept {
#if SX_COMPILER_MSVC
    return reinterpret_cast<uintptr_t>(_ReturnAddress());
#elif SX_COMPILER_CLANG || SX_COMPILER_GCC
    return reinterpret_cast<uintptr_t>(__builtin_return_address(0));
#else
    return 0u;
#endif
}

void AtomicStorePtr(void** slot, void* value) noexcept {
#if defined(__cpp_lib_atomic_ref) && __cpp_lib_atomic_ref >= 201806L
    std::atomic_ref<void*> ref(*slot);
    ref.store(value, std::memory_order_release);
#elif SX_COMPILER_CLANG || SX_COMPILER_GCC
    __atomic_store_n(slot, value, __ATOMIC_RELEASE);
#elif SX_COMPILER_MSVC
    _InterlockedExchangePointer(slot, value);
#else
    std::atomic_thread_fence(std::memory_order_release);
    *slot = value;
    std::atomic_thread_fence(std::memory_order_seq_cst);
#endif
}

void UpdateAtomicMax(std::atomic<uint64_t>& target, uint64_t candidate) noexcept {
    uint64_t cur = target.load(std::memory_order_relaxed);
    while (candidate > cur &&
           !target.compare_exchange_weak(cur, candidate, std::memory_order_relaxed, std::memory_order_relaxed)) {
    }
}

void PushTraceEvent(const TraceEvent& ev) noexcept {
    std::lock_guard lock(g_eventsMutex);
    if (g_eventCap == 0u) {
        return;
    }
    if (g_epochNs == 0u) {
        g_epochNs = ev.timestampNs;
    }
    SX_TRY {
        if (g_eventRing.empty()) {
            g_eventRing.reserve((std::min)(g_eventCap, kMaxPreReserveCap));
        }
        if (g_eventRing.size() < g_eventCap) {
            g_eventRing.push_back(ev);
            g_eventCount = g_eventRing.size();
            g_eventHead  = 0u;
        } else {
            g_eventRing[g_eventHead] = ev;
            g_eventHead              = (g_eventHead + 1u) % g_eventCap;
            g_eventCount             = g_eventCap;
        }
    } SX_CATCH_ALL {
    }
}

// Probe MethodInfo::invoker_method slot index across Unity <2021.2 (slot[1])
// and Unity >=2021.2 / Unity 6 (slot[2]).
bool LocateInvokerSlot(const MethodInfo* method, void**& outSlot, void*& outOrig) noexcept {
    outSlot = nullptr;
    outOrig = nullptr;
    if (method == nullptr) {
        return false;
    }

    void* slots[5]{};
    if (!Platform::SafeMem::ReadNoFault(method, slots, sizeof(void*) * 2u)) {
        return false;
    }
    const bool readFive = Platform::SafeMem::ReadNoFault(method, slots, sizeof(slots));

    const Exports& ex   = GetExports();
    const char* namePtr = ex.il2cpp_method_get_name ? ex.il2cpp_method_get_name(method) : nullptr;
    Il2CppClass* decl   = ex.il2cpp_method_get_declaring_type ? ex.il2cpp_method_get_declaring_type(method) : nullptr;

    size_t invokerIdx = 2u;
    if (readFive) {
        // Unity < 2021.2: slot[0]=methodPointer, slot[1]=invoker_method, slot[2]=name, slot[3]=klass
        const bool isPre2021 =
            (namePtr != nullptr && slots[2] == static_cast<const void*>(namePtr)) ||
            (decl != nullptr && slots[3] == static_cast<const void*>(decl));

        // Unity >= 2021.2: slot[0]=methodPointer, slot[1]=virtualMethodPointer, slot[2]=invoker_method,
        //                  slot[3]=name, slot[4]=klass
        const bool is2021Plus =
            (namePtr != nullptr && slots[3] == static_cast<const void*>(namePtr)) ||
            (decl != nullptr && slots[4] == static_cast<const void*>(decl));

        if (is2021Plus && !isPre2021) {
            invokerIdx = 2u;
        } else if (isPre2021 && !is2021Plus) {
            invokerIdx = 1u;
        } else if (slots[1] != nullptr && slots[0] != nullptr &&
                   SX_STRIP_PAC(slots[1]) == SX_STRIP_PAC(slots[0])) {
            invokerIdx = 2u;
        } else {
            invokerIdx = Layout().staticMethodHasDummyThis ? 1u : 2u;
        }
    } else {
        invokerIdx = 1u;
    }

    if (invokerIdx >= 5u || (invokerIdx >= 2u && !readFive)) {
        return false;
    }

    auto* mutableSlots = reinterpret_cast<void**>(const_cast<MethodInfo*>(method));
    outSlot            = &mutableSlots[invokerIdx];
    outOrig            = slots[invokerIdx];
    return outOrig != nullptr;
}

std::string FormatMethodDisplayName(const MethodInfo* method) {
    if (method == nullptr) {
        return "<null>";
    }
    const Sx::Method m(method);
    std::string      out;
    if (const Sx::Class decl = m.DeclaringClass(); decl.Valid()) {
        out = decl.FullName();
        if (!out.empty()) {
            out.append("::");
        }
    }
    const std::string_view name = m.Name();
    if (!name.empty()) {
        out.append(name);
    } else {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "Method_%p", static_cast<const void*>(method));
        out.append(buf);
    }
    return out;
}

// -----------------------------------------------------------------------------
// Zero-ASM Compile-Time Static Invoker Dispatcher
// -----------------------------------------------------------------------------
void* InvokerDispatch(Il2CppMethodPointer fn,
                      const MethodInfo*   method,
                      void*               obj,
                      void**              args,
                      void*               retBuf) {
    std::shared_ptr<TracedSlot> slot;
    {
        std::shared_lock lock(g_slotsMutex);
        if (auto it = g_activeSlots.find(method); it != g_activeSlots.end()) {
            slot = it->second;
        } else if (auto rit = g_retiredSlots.find(method); rit != g_retiredSlots.end()) {
            slot = rit->second;
        }
    }

    if (!slot || slot->origInvoker == nullptr) {
        return nullptr;
    }

    const auto origFn = reinterpret_cast<InvokerFn>(reinterpret_cast<uintptr_t>(slot->origInvoker));
    if (!slot->active.load(std::memory_order_acquire)) {
        return origFn(fn, method, obj, args, retBuf);
    }

    const uintptr_t callerVa = CaptureCallerReturnAddress();
    const uint32_t  tid      = static_cast<uint32_t>(Platform::CurrentThreadId());
    const uint64_t  t0       = NowNs();

    struct RecordGuard {
        TracedSlot*       slot;
        const MethodInfo* method;
        uint64_t          t0;
        uint32_t          tid;
        uintptr_t         callerVa;

        ~RecordGuard() noexcept {
            const uint64_t t1  = NowNs();
            const uint64_t dur = (t1 >= t0) ? (t1 - t0) : 0u;
            slot->callCount.fetch_add(1u, std::memory_order_relaxed);
            slot->totalNs.fetch_add(dur, std::memory_order_relaxed);
            UpdateAtomicMax(slot->maxNs, dur);
            PushTraceEvent(TraceEvent{method, t0, dur, tid, callerVa});
        }
    };

    RecordGuard guard{slot.get(), method, t0, tid, callerVa};
    return origFn(fn, method, obj, args, retBuf);
}

void ShutdownCleanup() {
    StopAll();
    Clear();
}

void EnsureShutdownHook() noexcept {
    if (!g_shutdownHookRegistered.exchange(true, std::memory_order_acq_rel)) {
        Sx::RegisterShutdownHook(&ShutdownCleanup);
    }
}

void AppendJsonEscaped(std::string& out, std::string_view sv) {
    out.push_back('"');
    for (unsigned char ch : sv) {
        switch (ch) {
            case '"':  out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\b': out.append("\\b");  break;
            case '\f': out.append("\\f");  break;
            case '\n': out.append("\\n");  break;
            case '\r': out.append("\\r");  break;
            case '\t': out.append("\\t");  break;
            default:
                if (ch < 0x20u) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(ch));
                    out.append(buf);
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
}

void AppendMicrosDecimal(std::string& out, uint64_t ns) {
    const uint64_t whole = ns / 1000u;
    const uint64_t frac  = ns % 1000u;
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%" PRIu64 ".%03" PRIu64, whole, frac);
    out.append(buf);
}

void AppendHexQuoted(std::string& out, uintptr_t v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "\"0x%" PRIxPTR "\"", v);
    out.append(buf);
}

bool WriteTextFile(std::string_view path, std::string_view content) noexcept {
    if (path.empty()) {
        return false;
    }
#if SX_PLATFORM_WINDOWS
    const int wideLen = ::MultiByteToWideChar(
        CP_UTF8, 0, path.data(), static_cast<int>(path.size()), nullptr, 0);
    if (wideLen <= 0) {
        return false;
    }
    std::wstring widePath(static_cast<size_t>(wideLen), L'\0');
    if (::MultiByteToWideChar(
            CP_UTF8, 0, path.data(), static_cast<int>(path.size()), widePath.data(), wideLen) <= 0) {
        return false;
    }

    HANDLE hFile = ::CreateFileW(
        widePath.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }

    size_t offset = 0u;
    bool   ok     = true;
    while (offset < content.size()) {
        const size_t rem   = content.size() - offset;
        const DWORD  chunk = static_cast<DWORD>(rem > 0x40000000u ? 0x40000000u : rem);
        DWORD        wrote = 0u;
        if (!::WriteFile(hFile, content.data() + offset, chunk, &wrote, nullptr) || wrote == 0u) {
            ok = false;
            break;
        }
        offset += static_cast<size_t>(wrote);
    }
    ::CloseHandle(hFile);
    return ok;
#elif SX_PLATFORM_POSIX
    std::string pathStr(path);
    const int fd = ::open(pathStr.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        return false;
    }
    size_t offset = 0u;
    bool   ok     = true;
    while (offset < content.size()) {
        const ssize_t w = ::write(fd, content.data() + offset, content.size() - offset);
        if (w < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        if (w == 0) {
            ok = false;
            break;
        }
        offset += static_cast<size_t>(w);
    }
    ::close(fd);
    return ok;
#else
    return false;
#endif
}

} // namespace

// -----------------------------------------------------------------------------
// Public API
// -----------------------------------------------------------------------------
bool TraceMethod(const Sx::Method& method) {
    return TraceMethod(method.Raw());
}

bool TraceMethod(const MethodInfo* method) {
    if (method == nullptr) {
        return false;
    }

    EnsureShutdownHook();

    void* const signedDispatch = SX_SIGN_PAC_FN(
        reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(&InvokerDispatch)));

    {
        std::shared_lock rlock(g_slotsMutex);
        if (g_activeSlots.find(method) != g_activeSlots.end()) {
            return true;
        }
    }

    // Probe invoker slot, format display metadata, and log OUTSIDE g_slotsMutex
    // to eliminate hot-path reader stalls and lock-order inversions with log sinks.
    void** probedSlot = nullptr;
    void*  probedOrig = nullptr;
    if (!LocateInvokerSlot(method, probedSlot, probedOrig)) {
        SX_LOG_WARN(kLogTag, "MethodInfo %p has no hookable invoker_method slot",
                    static_cast<const void*>(method));
        return false;
    }

    std::string      displayName = FormatMethodDisplayName(method);
    const Sx::Method m(method);
    const uintptr_t  methodVa    = m.VA();
    const uintptr_t  methodRva   = m.RVA();

    {
        std::unique_lock lock(g_slotsMutex);
        if (g_activeSlots.find(method) != g_activeSlots.end()) {
            return true;
        }

        void* curInvoker = probedOrig;
        (void)Platform::SafeMem::ReadNoFault(probedSlot, curInvoker);
        if (curInvoker == nullptr) {
            return false;
        }

        // Reuse existing retired slot if previously traced so historical stats survive
        // (unless Clear() hid them) and we never record InvokerDispatch as origInvoker.
        std::shared_ptr<TracedSlot> slot;
        if (auto rit = g_retiredSlots.find(method); rit != g_retiredSlots.end()) {
            slot = rit->second;
            g_retiredSlots.erase(rit);
            slot->invokerSlot = probedSlot;
            if (SX_STRIP_PAC(curInvoker) != SX_STRIP_PAC(signedDispatch)) {
                slot->origInvoker = curInvoker;
            }
            if (slot->displayName.empty()) {
                slot->displayName = std::move(displayName);
                slot->va          = methodVa;
                slot->rva         = methodRva;
            }
        } else {
            if (SX_STRIP_PAC(curInvoker) == SX_STRIP_PAC(signedDispatch)) {
                return false;
            }
            slot              = std::make_shared<TracedSlot>();
            slot->method      = method;
            slot->invokerSlot = probedSlot;
            slot->origInvoker = curInvoker;
            slot->displayName = std::move(displayName);
            slot->va          = methodVa;
            slot->rva         = methodRva;
        }

        slot->hiddenFromStats.store(false, std::memory_order_relaxed);
        slot->active.store(true, std::memory_order_release);
        g_activeSlots.emplace(method, slot);
        AtomicStorePtr(probedSlot, signedDispatch);
    }

    return true;
}

bool UntraceMethod(const Sx::Method& method) noexcept {
    return UntraceMethod(method.Raw());
}

bool UntraceMethod(const MethodInfo* method) noexcept {
    if (method == nullptr) {
        return false;
    }

    std::unique_lock lock(g_slotsMutex);
    auto it = g_activeSlots.find(method);
    if (it == g_activeSlots.end()) {
        return false;
    }

    std::shared_ptr<TracedSlot> slot = std::move(it->second);
    g_activeSlots.erase(it);

    slot->active.store(false, std::memory_order_release);
    if (slot->invokerSlot != nullptr && slot->origInvoker != nullptr) {
        AtomicStorePtr(slot->invokerSlot, slot->origInvoker);
    }

    SX_TRY {
        g_retiredSlots.insert_or_assign(method, std::move(slot));
    } SX_CATCH_ALL {
    }
    return true;
}

size_t TraceClass(const Sx::Class& klass, const TraceFilter& filter) {
    return TraceClass(klass.Raw(), filter);
}

size_t TraceClass(Il2CppClass* klass, const TraceFilter& filter) {
    if (klass == nullptr) {
        return 0u;
    }

    if (filter.maxEvents > 0u) {
        SetMaxEvents(filter.maxEvents);
    }

    const Sx::Class cls(klass);
    const auto      methods = cls.Methods();
    size_t          traced  = 0u;

    for (const Sx::Method& m : methods) {
        if (!m.Valid()) continue;
        if (m.IsAbstract()) continue;
        if (m.IsGeneric() && !m.IsInflated()) continue;
        if (!filter.includeStatic && m.IsStatic()) continue;

        const std::string_view name = m.Name();
        if (!filter.namePrefix.empty() && !name.starts_with(filter.namePrefix)) {
            continue;
        }
        if (!filter.nameContains.empty() && name.find(filter.nameContains) == std::string_view::npos) {
            continue;
        }

        if (TraceMethod(m.Raw())) {
            ++traced;
        }
    }
    return traced;
}

void StopAll() noexcept {
    std::unique_lock lock(g_slotsMutex);
    for (auto& [method, slot] : g_activeSlots) {
        if (!slot) continue;
        slot->active.store(false, std::memory_order_release);
        if (slot->invokerSlot != nullptr && slot->origInvoker != nullptr) {
            AtomicStorePtr(slot->invokerSlot, slot->origInvoker);
        }
        SX_TRY {
            g_retiredSlots.insert_or_assign(method, slot);
        } SX_CATCH_ALL {
        }
    }
    g_activeSlots.clear();
}

void Clear() noexcept {
    {
        std::lock_guard lock(g_eventsMutex);
        g_eventRing.clear();
        g_eventHead  = 0u;
        g_eventCount = 0u;
        g_epochNs    = 0u;
    }

    std::unique_lock lock(g_slotsMutex);
    for (auto& [_, slot] : g_activeSlots) {
        if (!slot) continue;
        slot->callCount.store(0u, std::memory_order_relaxed);
        slot->totalNs.store(0u, std::memory_order_relaxed);
        slot->maxNs.store(0u, std::memory_order_relaxed);
        slot->hiddenFromStats.store(false, std::memory_order_relaxed);
    }
    // Preserve origInvoker tombstones in g_retiredSlots so any thread racing with
    // StopAll() + Clear() (or Shutdown()) still forwards cleanly to origInvoker!
    for (auto& [_, slot] : g_retiredSlots) {
        if (!slot) continue;
        slot->callCount.store(0u, std::memory_order_relaxed);
        slot->totalNs.store(0u, std::memory_order_relaxed);
        slot->maxNs.store(0u, std::memory_order_relaxed);
        slot->hiddenFromStats.store(true, std::memory_order_release);
    }
}

void SetMaxEvents(size_t maxEvents) noexcept {
    std::lock_guard lock(g_eventsMutex);
    g_eventCap = maxEvents;
    if (g_eventCap == 0u) {
        g_eventRing.clear();
        g_eventHead  = 0u;
        g_eventCount = 0u;
    } else if (g_eventRing.size() > g_eventCap) {
        // Keep the newest g_eventCap events chronologically.
        std::vector<TraceEvent> trimmed;
        SX_TRY {
            trimmed.reserve(g_eventCap);
            const size_t total = g_eventCount;
            const size_t drop  = total - g_eventCap;
            for (size_t i = drop; i < total; ++i) {
                trimmed.push_back(g_eventRing[(g_eventHead + i) % g_eventRing.size()]);
            }
            g_eventRing  = std::move(trimmed);
            g_eventHead  = 0u;
            g_eventCount = g_eventRing.size();
        } SX_CATCH_ALL {
        }
    } else {
        // Linearize any previously wrapped ring before push_back grows g_eventRing.
        if (g_eventHead != 0u && !g_eventRing.empty()) {
            const size_t pivot = g_eventHead % g_eventRing.size();
            if (pivot != 0u) {
                std::rotate(g_eventRing.begin(),
                            g_eventRing.begin() + static_cast<std::ptrdiff_t>(pivot),
                            g_eventRing.end());
            }
            g_eventHead = 0u;
        }
        SX_TRY {
            const size_t targetReserve = (std::min)(g_eventCap, kMaxPreReserveCap);
            if (g_eventRing.capacity() < targetReserve) {
                g_eventRing.reserve(targetReserve);
            }
        } SX_CATCH_ALL {
        }
    }
}

bool IsTracing(const Sx::Method& method) noexcept {
    return IsTracing(method.Raw());
}

bool IsTracing(const MethodInfo* method) noexcept {
    if (method == nullptr) return false;
    std::shared_lock lock(g_slotsMutex);
    return g_activeSlots.find(method) != g_activeSlots.end();
}

size_t TracedMethodCount() noexcept {
    std::shared_lock lock(g_slotsMutex);
    return g_activeSlots.size();
}

std::vector<TraceEvent> GetEvents() {
    std::lock_guard lock(g_eventsMutex);
    std::vector<TraceEvent> out;
    out.reserve(g_eventCount);
    if (g_eventRing.empty() || g_eventCount == 0u) {
        return out;
    }
    const size_t ringSize = g_eventRing.size();
    for (size_t i = 0u; i < g_eventCount; ++i) {
        out.push_back(g_eventRing[(g_eventHead + i) % ringSize]);
    }
    return out;
}

std::vector<MethodProfileStat> GetStats() {
    std::shared_lock lock(g_slotsMutex);
    std::vector<MethodProfileStat> out;
    out.reserve(g_activeSlots.size() + g_retiredSlots.size());

    auto collect = [&](const std::unordered_map<const MethodInfo*, std::shared_ptr<TracedSlot>>& map,
                       bool                                                                      skipHidden) {
        for (const auto& [method, slot] : map) {
            if (!slot) continue;
            if (skipHidden && slot->hiddenFromStats.load(std::memory_order_acquire)) {
                continue;
            }
            MethodProfileStat st{};
            st.method    = method;
            st.callCount = slot->callCount.load(std::memory_order_relaxed);
            st.totalNs   = slot->totalNs.load(std::memory_order_relaxed);
            st.maxNs     = slot->maxNs.load(std::memory_order_relaxed);
            out.push_back(st);
        }
    };

    collect(g_activeSlots, false);
    collect(g_retiredSlots, true);
    return out;
}

std::vector<MethodProfileStat> GetTopMethods(size_t limit) {
    std::vector<MethodProfileStat> stats = GetStats();
    std::sort(stats.begin(), stats.end(), [](const MethodProfileStat& a, const MethodProfileStat& b) {
        if (a.totalNs != b.totalNs) return a.totalNs > b.totalNs;
        if (a.callCount != b.callCount) return a.callCount > b.callCount;
        return a.maxNs > b.maxNs;
    });
    if (limit < stats.size()) {
        stats.resize(limit);
    }
    return stats;
}

std::string FormatPerfettoJson() {
    const std::vector<TraceEvent> events = GetEvents();

    // Snapshot cached method display metadata under shared lock.
    struct MethodMeta {
        std::string name;
        uintptr_t   va  = 0u;
        uintptr_t   rva = 0u;
    };
    std::unordered_map<const MethodInfo*, MethodMeta> metaMap;
    {
        std::shared_lock lock(g_slotsMutex);
        metaMap.reserve(g_activeSlots.size() + g_retiredSlots.size());
        for (const auto& [m, slot] : g_activeSlots) {
            if (slot) metaMap.emplace(m, MethodMeta{slot->displayName, slot->va, slot->rva});
        }
        for (const auto& [m, slot] : g_retiredSlots) {
            if (slot) metaMap.try_emplace(m, MethodMeta{slot->displayName, slot->va, slot->rva});
        }
    }

    uint64_t baseNs = 0u;
    if (!events.empty()) {
        baseNs = events[0].timestampNs;
        for (const TraceEvent& ev : events) {
            if (ev.timestampNs < baseNs) {
                baseNs = ev.timestampNs;
            }
        }
    }

    const uint32_t pid = CurrentProcessId();

    std::string out;
    out.reserve(128u + events.size() * 192u);
    out.append("{\"displayTimeUnit\":\"ms\",\"traceEvents\":[");

    char numBuf[64];
    for (size_t i = 0u; i < events.size(); ++i) {
        const TraceEvent& ev = events[i];
        if (i > 0u) {
            out.push_back(',');
        }

        std::string_view nameView = "<unknown>";
        uintptr_t        va       = 0u;
        uintptr_t        rva      = 0u;
        if (auto it = metaMap.find(ev.method); it != metaMap.end()) {
            nameView = it->second.name;
            va       = it->second.va;
            rva      = it->second.rva;
        }

        const uint64_t relNs = (ev.timestampNs >= baseNs) ? (ev.timestampNs - baseNs) : 0u;

        out.append("{\"name\":");
        AppendJsonEscaped(out, nameView);
        out.append(",\"cat\":\"il2cpp\",\"ph\":\"X\",\"ts\":");
        AppendMicrosDecimal(out, relNs);
        out.append(",\"dur\":");
        AppendMicrosDecimal(out, ev.durationNs);

        std::snprintf(numBuf, sizeof(numBuf), ",\"pid\":%" PRIu32 ",\"tid\":%" PRIu32 ",\"args\":{\"method\":",
                      pid, ev.threadId);
        out.append(numBuf);
        AppendHexQuoted(out, reinterpret_cast<uintptr_t>(ev.method));
        out.append(",\"va\":");
        AppendHexQuoted(out, va);
        out.append(",\"rva\":");
        AppendHexQuoted(out, rva);
        out.append(",\"callerVa\":");
        AppendHexQuoted(out, ev.callerVa);
        out.append("}}");
    }

    out.append("]}\n");
    return out;
}

bool ExportPerfettoJson(std::string_view outputPath) {
    if (outputPath.empty()) {
        return false;
    }
    const std::string json = FormatPerfettoJson();
    return WriteTextFile(outputPath, json);
}

} // namespace Sx::Tracer

#else // !(defined(SX_ENABLE_TRACER) && SX_ENABLE_TRACER)

namespace Sx::Tracer::Detail {
void DisabledTracerAnchor() noexcept {}
} // namespace Sx::Tracer::Detail

#endif // defined(SX_ENABLE_TRACER) && SX_ENABLE_TRACER
