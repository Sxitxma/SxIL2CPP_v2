#include "../../include/SxIL2CPP/Platform/ModuleWatcher.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if SX_PLATFORM_WINDOWS
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#elif SX_PLATFORM_IOS
    #include <dlfcn.h>
    #include <mach-o/dyld.h>
#endif

namespace Sx::Platform {

namespace {

using SteadyClock = std::chrono::steady_clock;

#if SX_PLATFORM_WINDOWS || SX_PLATFORM_IOS
bool EqualsInsensitive(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0u; i < a.size(); ++i) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[i]);
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb + ('a' - 'A'));
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

bool MatchesModulePath(std::string_view loadedPath, std::string_view query) noexcept {
    if (loadedPath.empty() || query.empty()) {
        return false;
    }
    if (EqualsInsensitive(loadedPath, query)) {
        return true;
    }

    const bool queryHasSep = (query.find('/') != std::string_view::npos) ||
                             (query.find('\\') != std::string_view::npos);
    if (queryHasSep) {
        if (query.size() < loadedPath.size()) {
            const size_t offset = loadedPath.size() - query.size();
            const char   prev   = loadedPath[offset - 1u];
            if (prev == '/' || prev == '\\') {
                return EqualsInsensitive(loadedPath.substr(offset), query);
            }
        }
        return false;
    }

    const size_t           sep      = loadedPath.find_last_of("/\\");
    const std::string_view baseName = (sep == std::string_view::npos) ? loadedPath : loadedPath.substr(sep + 1u);
    if (EqualsInsensitive(baseName, query)) {
        return true;
    }

#if SX_PLATFORM_WINDOWS
    // Match "GameAssembly" against "GameAssembly.dll" (GetModuleHandleA parity).
    if (query.find('.') == std::string_view::npos && baseName.size() > 4u) {
        const std::string_view ext = baseName.substr(baseName.size() - 4u);
        if (EqualsInsensitive(ext, ".dll") &&
            EqualsInsensitive(baseName.substr(0u, baseName.size() - 4u), query)) {
            return true;
        }
    }
#endif
    return false;
}
#endif // SX_PLATFORM_WINDOWS || SX_PLATFORM_IOS

#if SX_PLATFORM_WINDOWS
// Minimal self-contained NTDLL DLL notification ABI (avoids <winternl.h> collisions).
struct SxUnicodeString {
    USHORT Length;
    USHORT MaximumLength;
    PWSTR  Buffer;
};

struct SxLdrDllLoadedData {
    ULONG                  Flags;
    const SxUnicodeString* FullDllName;
    const SxUnicodeString* BaseDllName;
    PVOID                  DllBase;
    ULONG                  SizeOfImage;
};

struct SxLdrDllUnloadedData {
    ULONG                  Flags;
    const SxUnicodeString* FullDllName;
    const SxUnicodeString* BaseDllName;
    PVOID                  DllBase;
    ULONG                  SizeOfImage;
};

union SxLdrDllNotificationData {
    SxLdrDllLoadedData   Loaded;
    SxLdrDllUnloadedData Unloaded;
};

using SxLdrDllNotificationFn = VOID(CALLBACK*)(ULONG                           NotificationReason,
                                               const SxLdrDllNotificationData* NotificationData,
                                               PVOID                           Context);

using SxLdrRegisterDllNotificationFn = LONG(NTAPI*)(ULONG                  Flags,
                                                    SxLdrDllNotificationFn NotificationFunction,
                                                    PVOID                  Context,
                                                    PVOID*                 Cookie);

using SxLdrUnregisterDllNotificationFn = LONG(NTAPI*)(PVOID Cookie);

constexpr ULONG kLdrDllNotificationReasonLoaded = 1u;

std::string_view UnicodeStringToUtf8Stack(const SxUnicodeString* us,
                                          char*                  buf,
                                          size_t                 cap) noexcept {
    if (us == nullptr || us->Buffer == nullptr || us->Length == 0u || buf == nullptr || cap < 2u) {
        return {};
    }
    const int wcharCount = static_cast<int>(us->Length / sizeof(wchar_t));
    if (wcharCount <= 0) {
        return {};
    }
    const int written = ::WideCharToMultiByte(
        CP_UTF8, 0, us->Buffer, wcharCount, buf, static_cast<int>(cap - 1u), nullptr, nullptr);
    if (written <= 0) {
        return {};
    }
    buf[written] = '\0';
    return std::string_view(buf, static_cast<size_t>(written));
}
#endif

enum class WatchStatus : uint8_t {
    Pending    = 0,
    Ready      = 1,
    Dispatched = 2,
};

struct WatchEntry {
    uint64_t                id          = 0u;
    std::string             moduleName;
    ModuleLoadedCallback    cb          = nullptr;
    void*                   userData    = nullptr;
    bool                    hasDeadline = false;
    SteadyClock::time_point deadline{};
    WatchStatus             status      = WatchStatus::Pending;
    ModuleHandle            resolved{};
};

struct WatcherState {
    // Lock ordering (strict DAG — never invert):
    //   OS loader/dyld lock -> mutex
    //   NEVER hold `mutex` while invoking user callbacks or OS loader APIs.
    std::mutex              mutex;
    std::condition_variable cv;
    std::condition_variable doneCv;

    std::vector<WatchEntry> entries;
    std::thread             worker;
    bool                    workerRunning    = false;
    bool                    stopping         = false;
    bool                    resetBackoff     = false;
    uint64_t                inFlightId       = 0u;
    uint64_t                dispatchThreadId = 0u;

    std::atomic<size_t>     activeWatchCount{0u};
    std::atomic<uint64_t>   nextId{1u};
    std::atomic<bool>       shutdownRegistered{false};

#if SX_PLATFORM_WINDOWS
    // 0 = Unregistered, 1 = Transitioning, 2 = Registered (lock-free: avoids ABBA with LdrpLoaderLock).
    std::atomic<uint8_t>                          ldrRegState{0u};
    std::atomic<PVOID>                            ldrCookie{nullptr};
    std::atomic<SxLdrUnregisterDllNotificationFn> ldrUnregisterFn{nullptr};
    std::atomic<bool>                             eventDriven{false};
#elif SX_PLATFORM_IOS
    std::atomic<bool>                             dyldRegistered{false};
#endif

    ~WatcherState() {
        Shutdown(true);
    }

    void Shutdown(bool fromDestructor = false) noexcept;
};

WatcherState& State() noexcept {
    static WatcherState instance;
    return instance;
}

void ShutdownModuleWatcherHook() {
    State().Shutdown(false);
}

#if SX_PLATFORM_WINDOWS

VOID CALLBACK LdrDllNotificationCallback(ULONG                           reason,
                                         const SxLdrDllNotificationData* data,
                                         PVOID                           /*context*/) {
    if (reason != kLdrDllNotificationReasonLoaded || data == nullptr || data->Loaded.DllBase == nullptr) {
        return;
    }

    auto& st = State();
    if (st.activeWatchCount.load(std::memory_order_acquire) == 0u) {
        return;
    }

    // Runs under the Windows OS loader lock: convert names on stack (zero heap alloc)
    // and signal watcher state only. NEVER invoke user callbacks or Win32 loader APIs here.
    char baseBuf[512];
    char fullBuf[1024];
    const std::string_view baseName = UnicodeStringToUtf8Stack(data->Loaded.BaseDllName, baseBuf, sizeof(baseBuf));
    const std::string_view fullName = UnicodeStringToUtf8Stack(data->Loaded.FullDllName, fullBuf, sizeof(fullBuf));
    if (baseName.empty() && fullName.empty()) {
        return;
    }

    const ModuleHandle mod{
        data->Loaded.DllBase,
        reinterpret_cast<uintptr_t>(data->Loaded.DllBase),
    };

    bool matched = false;
    {
        std::lock_guard lock(st.mutex);
        for (WatchEntry& entry : st.entries) {
            if (entry.status != WatchStatus::Pending) {
                continue;
            }
            if ((!baseName.empty() && MatchesModulePath(baseName, entry.moduleName)) ||
                (!fullName.empty() && MatchesModulePath(fullName, entry.moduleName))) {
                entry.status   = WatchStatus::Ready;
                entry.resolved = mod;
                matched        = true;
            }
        }
    }
    if (matched) {
        st.cv.notify_all();
    }
}

bool EnsureWindowsLdrNotification(WatcherState& st) noexcept {
    if (st.ldrRegState.load(std::memory_order_acquire) == 2u) {
        return true;
    }

    uint8_t expected = 0u;
    if (!st.ldrRegState.compare_exchange_strong(expected, 1u, std::memory_order_acq_rel)) {
        return expected == 2u;
    }

    HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
    if (ntdll == nullptr) {
        st.ldrRegState.store(0u, std::memory_order_release);
        return false;
    }

    auto regFn = reinterpret_cast<SxLdrRegisterDllNotificationFn>(
        reinterpret_cast<void*>(::GetProcAddress(ntdll, "LdrRegisterDllNotification")));
    auto unregFn = reinterpret_cast<SxLdrUnregisterDllNotificationFn>(
        reinterpret_cast<void*>(::GetProcAddress(ntdll, "LdrUnregisterDllNotification")));
    if (regFn == nullptr || unregFn == nullptr) {
        st.ldrRegState.store(0u, std::memory_order_release);
        return false;
    }

    PVOID cookie = nullptr;
    const LONG status = regFn(0u, &LdrDllNotificationCallback, nullptr, &cookie);
    if (status < 0 || cookie == nullptr) {
        st.ldrRegState.store(0u, std::memory_order_release);
        return false;
    }

    st.ldrCookie.store(cookie, std::memory_order_release);
    st.ldrUnregisterFn.store(unregFn, std::memory_order_release);
    st.eventDriven.store(true, std::memory_order_release);
    st.ldrRegState.store(2u, std::memory_order_release);
    return true;
}

void UnregisterWindowsLdrNotification(WatcherState& st) noexcept {
    uint8_t expected = 2u;
    if (!st.ldrRegState.compare_exchange_strong(expected, 1u, std::memory_order_acq_rel)) {
        return;
    }

    st.eventDriven.store(false, std::memory_order_release);
    PVOID cookie = st.ldrCookie.exchange(nullptr, std::memory_order_acq_rel);
    auto  unregFn = st.ldrUnregisterFn.exchange(nullptr, std::memory_order_acq_rel);
    if (cookie != nullptr && unregFn != nullptr) {
        (void)unregFn(cookie);
    }
    st.ldrRegState.store(0u, std::memory_order_release);
}

#elif SX_PLATFORM_IOS

void DyldAddImageCallback(const struct mach_header* mh, intptr_t /*vmaddr_slide*/) {
    if (mh == nullptr) {
        return;
    }

    auto& st = State();
    // Fast lock-free exit when no watches are pending (skips 400+ initial dyld image dladdr calls).
    if (st.activeWatchCount.load(std::memory_order_acquire) == 0u) {
        return;
    }

    // Resolve image path before acquiring st.mutex (keeps dyld -> mutex lock order strict).
    Dl_info dlInfo{};
    if (::dladdr(mh, &dlInfo) == 0 || dlInfo.dli_fname == nullptr || dlInfo.dli_fname[0] == '\0') {
        return;
    }

    const std::string_view imgPath(dlInfo.dli_fname);
    const ModuleHandle     mod{nullptr, reinterpret_cast<uintptr_t>(mh)};

    bool matched = false;
    {
        std::lock_guard lock(st.mutex);
        for (WatchEntry& entry : st.entries) {
            if (entry.status != WatchStatus::Pending) {
                continue;
            }
            if (MatchesModulePath(imgPath, entry.moduleName)) {
                entry.status   = WatchStatus::Ready;
                entry.resolved = mod;
                matched        = true;
            }
        }
    }
    if (matched) {
        st.cv.notify_all();
    }
}

void EnsureIosDyldRegistration(WatcherState& st) noexcept {
    if (!st.dyldRegistered.exchange(true, std::memory_order_acq_rel)) {
        _dyld_register_func_for_add_image(&DyldAddImageCallback);
    }
}

#endif

void DispatchReadyCallbacks(WatcherState& st, const std::vector<uint64_t>& readyIds) noexcept {
    for (const uint64_t itemId : readyIds) {
        ModuleLoadedCallback cb       = nullptr;
        void*                userData = nullptr;
        ModuleHandle         mod{};
        {
            std::lock_guard lock(st.mutex);
            if (st.stopping) {
                return;
            }
            bool found = false;
            for (size_t i = 0u; i < st.entries.size(); ++i) {
                if (st.entries[i].id == itemId) {
                    cb       = st.entries[i].cb;
                    userData = st.entries[i].userData;
                    mod      = st.entries[i].resolved;
                    st.entries.erase(st.entries.begin() + static_cast<ptrdiff_t>(i));
                    st.activeWatchCount.store(st.entries.size(), std::memory_order_release);
                    st.inFlightId       = itemId;
                    st.dispatchThreadId = CurrentThreadId();
                    found               = true;
                    break;
                }
            }
            if (!found) {
                // Cancelled via CancelModuleWatch before callback execution began.
                continue;
            }
        }

        if (cb != nullptr) {
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
            try {
                cb(mod, userData);
            } catch (...) {
                SX_LOG_ERROR("ModuleWatcher", "Unhandled exception in ModuleLoadedCallback.");
            }
#else
            cb(mod, userData);
#endif
        }

        {
            std::lock_guard lock(st.mutex);
            st.inFlightId       = 0u;
            st.dispatchThreadId = 0u;
        }
        st.doneCv.notify_all();
    }
}

void WorkerLoop(WatcherState* st) {
    constexpr uint32_t kMinBackoffMs = 5u;
    constexpr uint32_t kMaxBackoffMs = 50u;
    uint32_t           backoffMs     = kMinBackoffMs;

    std::vector<uint64_t>                         readyIds;
    std::vector<std::pair<uint64_t, std::string>> pollSnapshot;

    for (;;) {
        readyIds.clear();
        pollSnapshot.clear();
        bool needPoll = false;

        {
            std::unique_lock lock(st->mutex);

            for (;;) {
                if (st->stopping) {
                    st->workerRunning = false;
                    return;
                }

                if (st->resetBackoff) {
                    backoffMs        = kMinBackoffMs;
                    st->resetBackoff = false;
                }

                const auto now = SteadyClock::now();

                // Mark Ready and timed-out Pending entries as Dispatched (retaining them in
                // st->entries until DispatchReadyCallbacks atomically transitions to inFlightId
                // so CancelModuleWatch never misses a queued item).
                for (WatchEntry& e : st->entries) {
                    if (e.status == WatchStatus::Dispatched) {
                        readyIds.push_back(e.id);
                        continue;
                    }
                    if (e.status == WatchStatus::Ready) {
                        e.status = WatchStatus::Dispatched;
                        readyIds.push_back(e.id);
                        continue;
                    }
                    if (e.hasDeadline && now >= e.deadline) {
                        e.status   = WatchStatus::Dispatched;
                        e.resolved = ModuleHandle{};
                        readyIds.push_back(e.id);
                        continue;
                    }
                }

                if (!readyIds.empty()) {
                    break;
                }

                if (st->entries.empty()) {
                    // Exit cleanly when idle so zero background threads remain active during
                    // gameplay or at DLL_PROCESS_DETACH / process exit.
                    st->workerRunning = false;
                    return;
                }

                bool                    hasSoonest = false;
                SteadyClock::time_point soonest{};
                for (const WatchEntry& e : st->entries) {
                    if (e.status == WatchStatus::Pending && e.hasDeadline && (!hasSoonest || e.deadline < soonest)) {
                        soonest    = e.deadline;
                        hasSoonest = true;
                    }
                }

                bool useEventWait = false;
#if SX_PLATFORM_WINDOWS
                useEventWait = st->eventDriven.load(std::memory_order_acquire);
#elif SX_PLATFORM_IOS
                useEventWait = true;
#endif

                if (useEventWait) {
                    if (hasSoonest) {
                        (void)st->cv.wait_until(lock, soonest);
                    } else {
                        st->cv.wait(lock);
                    }
                    continue;
                }

                // Linux / Android (or Windows fallback if LdrRegisterDllNotification unavailable):
                // adaptive backoff polling with immediate wakeup on cancel / shutdown / new watch.
                auto wakeAt = now + std::chrono::milliseconds(backoffMs);
                if (hasSoonest && soonest < wakeAt) {
                    wakeAt = soonest;
                }

                const std::cv_status waitRes = st->cv.wait_until(lock, wakeAt);
                if (st->stopping) {
                    st->workerRunning = false;
                    return;
                }
                if (waitRes == std::cv_status::timeout && !st->entries.empty()) {
                    pollSnapshot.reserve(st->entries.size());
                    for (const WatchEntry& e : st->entries) {
                        if (e.status == WatchStatus::Pending) {
                            pollSnapshot.emplace_back(e.id, e.moduleName);
                        }
                    }
                    needPoll = !pollSnapshot.empty();
                    if (backoffMs < kMaxBackoffMs) {
                        const uint32_t next = backoffMs * 2u;
                        backoffMs           = next < kMaxBackoffMs ? next : kMaxBackoffMs;
                    }
                    if (needPoll) {
                        break;
                    }
                }
            }
        }

        // Perform module lookups strictly OUTSIDE st->mutex.
        if (needPoll) {
            for (const auto& [id, name] : pollSnapshot) {
                const ModuleHandle mod = GetLoadedModule(name);
                if (!mod.Valid()) {
                    continue;
                }

                std::lock_guard lock(st->mutex);
                for (WatchEntry& e : st->entries) {
                    if (e.id == id && e.status == WatchStatus::Pending) {
                        e.status   = WatchStatus::Dispatched;
                        e.resolved = mod;
                        readyIds.push_back(e.id);
                        break;
                    }
                }
            }
        }

        if (!readyIds.empty()) {
            DispatchReadyCallbacks(*st, readyIds);
        }
    }
}

void EnsureWorkerStartedLocked(WatcherState& st, std::thread& outRetiredWorker) {
    if (!st.workerRunning) {
        if (st.worker.joinable()) {
            outRetiredWorker = std::move(st.worker);
        }
        st.stopping      = false;
        st.worker        = std::thread(&WorkerLoop, &st);
        st.workerRunning = true;
    }
}

void WatcherState::Shutdown(bool fromDestructor) noexcept {
    std::thread toJoin;
    bool        selfShutdown = false;
    {
        std::lock_guard lock(mutex);
        entries.clear();
        activeWatchCount.store(0u, std::memory_order_release);
        stopping = true;
        if (worker.joinable()) {
            if (worker.get_id() == std::this_thread::get_id()) {
                // Invoked from inside a ModuleLoadedCallback running on worker: detach
                // and leave `stopping == true` so WorkerLoop exits on callback return.
                worker.detach();
                workerRunning = false;
                selfShutdown  = true;
            } else {
#if SX_PLATFORM_WINDOWS
                if (fromDestructor) {
                    // Never block inside std::thread::join() during static destruction under
                    // the Windows loader lock (DLL_PROCESS_DETACH / ExitProcess).
                    worker.detach();
                    workerRunning = false;
                } else
#else
                (void)fromDestructor;
#endif
                {
                    toJoin        = std::move(worker);
                    workerRunning = false;
                }
            }
        } else {
            workerRunning = false;
        }
    }
    cv.notify_all();

    if (toJoin.joinable()) {
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
        try {
            toJoin.join();
        } catch (...) {
        }
#else
        toJoin.join();
#endif
    }

    if (!selfShutdown) {
        std::lock_guard lock(mutex);
        stopping = false;
    }

#if SX_PLATFORM_WINDOWS
    if (!fromDestructor) {
        UnregisterWindowsLdrNotification(*this);
    }
#endif
}

} // namespace

ModuleWatchHandle WatchModule(std::string_view     moduleName,
                              ModuleLoadedCallback cb,
                              void*                userData,
                              uint32_t             timeoutMs) noexcept {
    if (moduleName.empty() || cb == nullptr) {
        return {};
    }

    auto& st = State();
    if (!st.shutdownRegistered.exchange(true, std::memory_order_acq_rel)) {
        Sx::RegisterShutdownHook(&ShutdownModuleWatcherHook);
    }

    const uint64_t id = st.nextId.fetch_add(1u, std::memory_order_relaxed);

    // Fast path: module is already loaded — invoke callback immediately without spawning a thread.
    if (const ModuleHandle loaded = GetLoadedModule(moduleName); loaded.Valid()) {
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
        try {
            cb(loaded, userData);
        } catch (...) {
            SX_LOG_ERROR("ModuleWatcher", "Unhandled exception in immediate ModuleLoadedCallback.");
        }
#else
        cb(loaded, userData);
#endif
        return ModuleWatchHandle{id};
    }

    // Arm OS event listeners BEFORE inserting watch and re-checking (closes TOCTOU race).
#if SX_PLATFORM_WINDOWS
    (void)EnsureWindowsLdrNotification(st);
#elif SX_PLATFORM_IOS
    EnsureIosDyldRegistration(st);
#endif

    std::thread retiredWorker;
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
    try {
#endif
        WatchEntry entry{};
        entry.id         = id;
        entry.moduleName = std::string(moduleName);
        entry.cb         = cb;
        entry.userData   = userData;
        if (timeoutMs > 0u) {
            entry.hasDeadline = true;
            entry.deadline    = SteadyClock::now() + std::chrono::milliseconds(timeoutMs);
        }

        {
            std::lock_guard lock(st.mutex);
            st.entries.push_back(std::move(entry));
            st.activeWatchCount.store(st.entries.size(), std::memory_order_release);
            st.resetBackoff = true;
            EnsureWorkerStartedLocked(st, retiredWorker);
        }
        st.cv.notify_all();
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
    } catch (...) {
        if (retiredWorker.joinable()) {
            try { retiredWorker.join(); } catch (...) {}
        }
        SX_LOG_ERROR("ModuleWatcher", "Failed to register watch for module '%.*s'.",
                     static_cast<int>(moduleName.size()), moduleName.data());
        return {};
    }
#endif

    if (retiredWorker.joinable()) {
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
        try {
            retiredWorker.join();
        } catch (...) {
        }
#else
        retiredWorker.join();
#endif
    }

    // Re-check after registration in case the module finished loading during setup.
    if (const ModuleHandle loaded = GetLoadedModule(moduleName); loaded.Valid()) {
        bool claimed = false;
        {
            std::lock_guard lock(st.mutex);
            for (size_t i = 0u; i < st.entries.size(); ++i) {
                if (st.entries[i].id == id) {
                    st.entries.erase(st.entries.begin() + static_cast<ptrdiff_t>(i));
                    st.activeWatchCount.store(st.entries.size(), std::memory_order_release);
                    claimed = true;
                    break;
                }
            }
        }
        if (claimed) {
#if defined(__cpp_exceptions) || (defined(_MSC_VER) && defined(_CPPUNWIND))
            try {
                cb(loaded, userData);
            } catch (...) {
                SX_LOG_ERROR("ModuleWatcher", "Unhandled exception in post-register ModuleLoadedCallback.");
            }
#else
            cb(loaded, userData);
#endif
        }
    }

    return ModuleWatchHandle{id};
}

void CancelModuleWatch(ModuleWatchHandle handle) noexcept {
    if (handle.id == 0u) {
        return;
    }

    auto& st = State();
    const uint64_t selfTid = CurrentThreadId();

    std::unique_lock lock(st.mutex);
    for (size_t i = 0u; i < st.entries.size(); ++i) {
        if (st.entries[i].id == handle.id) {
            st.entries.erase(st.entries.begin() + static_cast<ptrdiff_t>(i));
            st.activeWatchCount.store(st.entries.size(), std::memory_order_release);
            st.cv.notify_all();
            return;
        }
    }

    // If the callback for this handle is currently executing on the dispatch thread,
    // wait for it to finish (unless CancelModuleWatch was called recursively from inside it).
    while (st.inFlightId == handle.id && st.dispatchThreadId != selfTid) {
        st.doneCv.wait(lock);
    }
}

} // namespace Sx::Platform
