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
    Pending = 0,
    Ready   = 1,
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

struct ReadyDispatch {
    uint64_t             id       = 0u;
    ModuleLoadedCallback cb       = nullptr;
    void*                userData = nullptr;
    ModuleHandle         mod{};
};

struct WatcherState {
    // Lock ordering (strict DAG — never invert):
    //   regMutex -> OS loader/dyld lock -> mutex
    //   NEVER hold `mutex` while invoking user callbacks or OS loader APIs.
#if SX_PLATFORM_WINDOWS || SX_PLATFORM_IOS
    std::mutex              regMutex;
#endif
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

    std::atomic<uint64_t>   nextId{1u};
    std::atomic<bool>       shutdownRegistered{false};

#if SX_PLATFORM_WINDOWS
    PVOID                            ldrCookie       = nullptr;
    SxLdrUnregisterDllNotificationFn ldrUnregisterFn = nullptr;
    std::atomic<bool>                eventDriven{false};
#elif SX_PLATFORM_IOS
    bool                             dyldRegistered  = false;
#endif

    ~WatcherState() {
        Shutdown();
    }

    void Shutdown() noexcept;
};

WatcherState& State() noexcept {
    static WatcherState instance;
    return instance;
}

void ShutdownModuleWatcherHook() {
    State().Shutdown();
}

#if SX_PLATFORM_WINDOWS

VOID CALLBACK LdrDllNotificationCallback(ULONG                           reason,
                                         const SxLdrDllNotificationData* data,
                                         PVOID                           /*context*/) {
    if (reason != kLdrDllNotificationReasonLoaded || data == nullptr || data->Loaded.DllBase == nullptr) {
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

    auto& st      = State();
    bool  matched = false;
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
    std::lock_guard regLock(st.regMutex);
    if (st.ldrCookie != nullptr) {
        return true;
    }

    HMODULE ntdll = ::GetModuleHandleW(L"ntdll.dll");
    if (ntdll == nullptr) {
        return false;
    }

    auto regFn = reinterpret_cast<SxLdrRegisterDllNotificationFn>(
        ::GetProcAddress(ntdll, "LdrRegisterDllNotification"));
    auto unregFn = reinterpret_cast<SxLdrUnregisterDllNotificationFn>(
        ::GetProcAddress(ntdll, "LdrUnregisterDllNotification"));
    if (regFn == nullptr || unregFn == nullptr) {
        return false;
    }

    PVOID cookie = nullptr;
    const LONG status = regFn(0u, &LdrDllNotificationCallback, nullptr, &cookie);
    if (status < 0 || cookie == nullptr) {
        return false;
    }

    st.ldrCookie       = cookie;
    st.ldrUnregisterFn = unregFn;
    st.eventDriven.store(true, std::memory_order_release);
    return true;
}

void UnregisterWindowsLdrNotification(WatcherState& st) noexcept {
    std::lock_guard regLock(st.regMutex);
    if (st.ldrCookie != nullptr && st.ldrUnregisterFn != nullptr) {
        (void)st.ldrUnregisterFn(st.ldrCookie);
    }
    st.ldrCookie       = nullptr;
    st.ldrUnregisterFn = nullptr;
    st.eventDriven.store(false, std::memory_order_release);
}

#elif SX_PLATFORM_IOS

void DyldAddImageCallback(const struct mach_header* mh, intptr_t /*vmaddr_slide*/) {
    if (mh == nullptr) {
        return;
    }

    // Resolve image path before acquiring st.mutex (keeps dyld -> mutex lock order strict).
    Dl_info dlInfo{};
    if (::dladdr(mh, &dlInfo) == 0 || dlInfo.dli_fname == nullptr || dlInfo.dli_fname[0] == '\0') {
        return;
    }

    const std::string_view imgPath(dlInfo.dli_fname);
    const ModuleHandle     mod{nullptr, reinterpret_cast<uintptr_t>(mh)};

    auto& st      = State();
    bool  matched = false;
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
    std::lock_guard regLock(st.regMutex);
    if (st.dyldRegistered) {
        return;
    }
    st.dyldRegistered = true;
    _dyld_register_func_for_add_image(&DyldAddImageCallback);
}

#endif

void DispatchReadyCallbacks(WatcherState& st, const std::vector<ReadyDispatch>& batch) noexcept {
    for (const ReadyDispatch& item : batch) {
        {
            std::lock_guard lock(st.mutex);
            st.inFlightId       = item.id;
            st.dispatchThreadId = CurrentThreadId();
        }

        if (item.cb != nullptr) {
            try {
                item.cb(item.mod, item.userData);
            } catch (...) {
                SX_LOG_ERROR("ModuleWatcher", "Unhandled exception in ModuleLoadedCallback.");
            }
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

    std::vector<ReadyDispatch>                   readyBatch;
    std::vector<std::pair<uint64_t, std::string>> pollSnapshot;

    for (;;) {
        readyBatch.clear();
        pollSnapshot.clear();
        bool needPoll = false;

        {
            std::unique_lock lock(st->mutex);

            for (;;) {
                if (st->stopping) {
                    return;
                }

                if (st->resetBackoff) {
                    backoffMs        = kMinBackoffMs;
                    st->resetBackoff = false;
                }

                const auto now = SteadyClock::now();

                // Harvest Ready entries and timed-out Pending entries.
                for (size_t i = 0u; i < st->entries.size(); ) {
                    WatchEntry& e = st->entries[i];
                    if (e.status == WatchStatus::Ready) {
                        readyBatch.push_back(ReadyDispatch{e.id, e.cb, e.userData, e.resolved});
                        st->entries.erase(st->entries.begin() + static_cast<ptrdiff_t>(i));
                        continue;
                    }
                    if (e.hasDeadline && now >= e.deadline) {
                        readyBatch.push_back(ReadyDispatch{e.id, e.cb, e.userData, ModuleHandle{}});
                        st->entries.erase(st->entries.begin() + static_cast<ptrdiff_t>(i));
                        continue;
                    }
                    ++i;
                }

                if (!readyBatch.empty()) {
                    break;
                }

                if (st->entries.empty()) {
                    backoffMs = kMinBackoffMs;
                    st->cv.wait(lock);
                    continue;
                }

                bool                    hasSoonest = false;
                SteadyClock::time_point soonest{};
                for (const WatchEntry& e : st->entries) {
                    if (e.hasDeadline && (!hasSoonest || e.deadline < soonest)) {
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
                for (size_t i = 0u; i < st->entries.size(); ++i) {
                    if (st->entries[i].id == id) {
                        readyBatch.push_back(ReadyDispatch{
                            st->entries[i].id,
                            st->entries[i].cb,
                            st->entries[i].userData,
                            mod,
                        });
                        st->entries.erase(st->entries.begin() + static_cast<ptrdiff_t>(i));
                        break;
                    }
                }
            }
        }

        if (!readyBatch.empty()) {
            DispatchReadyCallbacks(*st, readyBatch);
        }
    }
}

void EnsureWorkerStartedLocked(WatcherState& st) {
    if (!st.workerRunning) {
        st.stopping      = false;
        st.worker        = std::thread(&WorkerLoop, &st);
        st.workerRunning = true;
    }
}

void WatcherState::Shutdown() noexcept {
    std::thread toJoin;
    {
        std::lock_guard lock(mutex);
        entries.clear();
        stopping = true;
        if (workerRunning && worker.joinable()) {
            if (worker.get_id() != std::this_thread::get_id()) {
                toJoin        = std::move(worker);
                workerRunning = false;
            }
        }
    }
    cv.notify_all();

    if (toJoin.joinable()) {
        try {
            toJoin.join();
        } catch (...) {
        }
    }

    {
        std::lock_guard lock(mutex);
        stopping = false;
    }

#if SX_PLATFORM_WINDOWS
    UnregisterWindowsLdrNotification(*this);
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
        try {
            cb(loaded, userData);
        } catch (...) {
            SX_LOG_ERROR("ModuleWatcher", "Unhandled exception in immediate ModuleLoadedCallback.");
        }
        return ModuleWatchHandle{id};
    }

    // Arm OS event listeners BEFORE inserting watch and re-checking (closes TOCTOU race).
#if SX_PLATFORM_WINDOWS
    (void)EnsureWindowsLdrNotification(st);
#elif SX_PLATFORM_IOS
    EnsureIosDyldRegistration(st);
#endif

    try {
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
            st.resetBackoff = true;
            EnsureWorkerStartedLocked(st);
        }
        st.cv.notify_all();
    } catch (...) {
        SX_LOG_ERROR("ModuleWatcher", "Failed to register watch for module '%.*s'.",
                     static_cast<int>(moduleName.size()), moduleName.data());
        return {};
    }

    // Re-check after registration in case the module finished loading during setup.
    if (const ModuleHandle loaded = GetLoadedModule(moduleName); loaded.Valid()) {
        bool claimed = false;
        {
            std::lock_guard lock(st.mutex);
            for (size_t i = 0u; i < st.entries.size(); ++i) {
                if (st.entries[i].id == id) {
                    st.entries.erase(st.entries.begin() + static_cast<ptrdiff_t>(i));
                    claimed = true;
                    break;
                }
            }
        }
        if (claimed) {
            try {
                cb(loaded, userData);
            } catch (...) {
                SX_LOG_ERROR("ModuleWatcher", "Unhandled exception in post-register ModuleLoadedCallback.");
            }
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
