#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"
#include "../../include/SxIL2CPP/Core/UnityDispatcher.hpp"
#include "../../include/SxIL2CPP/Platform/ModuleWatcher.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace Sx {

namespace {

using SteadyClock = std::chrono::steady_clock;

std::mutex                 g_initMutex;
std::atomic<bool>          g_initialized{false};
std::atomic<uintptr_t>     g_moduleBase{0};
std::atomic<Il2CppDomain*> g_domain{nullptr};
Platform::ModuleHandle     g_module{};

InitResult InitWithModule(Platform::ModuleHandle     mod,
                          const InitOptions&         options,
                          const std::atomic<bool>*   cancelFlag,
                          SteadyClock::time_point    deadline) noexcept {
    std::lock_guard lock(g_initMutex);

    if (g_initialized.load(std::memory_order_acquire)) {
        return InitResult::AlreadyInitialized;
    }

    if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_acquire)) {
        return InitResult::ModuleNotFound;
    }

    Dispatcher::Reset();

    if (!mod.Valid() && !options.customExportResolver) {
        SX_LOG_ERROR("Init", "Timed out waiting for module '%.*s' (%u ms).",
                     static_cast<int>(options.moduleName.size()),
                     options.moduleName.data() ? options.moduleName.data() : "",
                     options.timeoutMs);
        return InitResult::ModuleNotFound;
    }

    if (!ResolveExports(mod, options.customExportResolver, options.allowObfuscatedExports)) {
        return InitResult::MissingRequiredExports;
    }

    const Exports& ex     = GetExports();
    Il2CppDomain*  domain = ex.il2cpp_domain_get ? ex.il2cpp_domain_get() : nullptr;

    // When initializing immediately after module load (e.g. InitAsync / LdrDllNotification),
    // Unity may not have called il2cpp_init yet; wait briefly up to deadline if timeoutMs > 0.
    while (domain == nullptr && options.timeoutMs > 0u && SteadyClock::now() < deadline) {
        if (cancelFlag != nullptr && cancelFlag->load(std::memory_order_acquire)) {
            ResetExports();
            return InitResult::DomainUnavailable;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        domain = ex.il2cpp_domain_get ? ex.il2cpp_domain_get() : nullptr;
    }

    if (!domain) {
        SX_LOG_ERROR("Init", "il2cpp_domain_get() returned nullptr.");
        ResetExports();
        return InitResult::DomainUnavailable;
    }

    if (options.attachThread && ex.il2cpp_thread_current && ex.il2cpp_thread_attach) {
        if (!ex.il2cpp_thread_current()) {
            (void)ex.il2cpp_thread_attach(domain);
        }
    }

    g_module = mod;
    g_moduleBase.store(Platform::GetModuleBase(mod), std::memory_order_release);
    g_domain.store(domain, std::memory_order_release);

    if (options.probeLayout) {
        ProbeRuntimeLayout();
    }

    g_initialized.store(true, std::memory_order_release);

    SX_LOG_INFO("Init", "SxIL2CPP initialized (module base: 0x%llx).",
                static_cast<unsigned long long>(g_moduleBase.load(std::memory_order_relaxed)));
    return InitResult::Ok;
}

struct AsyncInitSession {
    std::string                 ownedModuleName;
    InitOptions                 options{};
    InitCallback                callback = nullptr;
    void*                       userData = nullptr;
    SteadyClock::time_point     deadline{};

    std::atomic<bool>           cancelled{false};
    std::mutex                  mutex;
    std::condition_variable     cv;
    bool                        moduleReady = false;
    Platform::ModuleHandle      resolvedMod{};
    Platform::ModuleWatchHandle watchHandle{};
};

struct AsyncInitController {
    std::mutex                        mutex;
    std::shared_ptr<AsyncInitSession> activeSession;
    std::thread                       worker;

    ~AsyncInitController() {
        Cancel();
    }

    void Cancel() noexcept;
};

AsyncInitController& AsyncController() noexcept {
    static AsyncInitController controller;
    return controller;
}

void OnAsyncModuleLoaded(Platform::ModuleHandle mod, void* userData) {
    auto* session = static_cast<AsyncInitSession*>(userData);
    if (session == nullptr) {
        return;
    }
    {
        std::lock_guard lock(session->mutex);
        session->resolvedMod = mod;
        session->moduleReady = true;
    }
    session->cv.notify_all();
}

void AsyncInitWorker(std::shared_ptr<AsyncInitSession> session) {
    if (!session || session->cancelled.load(std::memory_order_acquire)) {
        return;
    }

    if (g_initialized.load(std::memory_order_acquire)) {
        if (!session->cancelled.load(std::memory_order_acquire) && session->callback != nullptr) {
            try {
                session->callback(InitResult::AlreadyInitialized, session->userData);
            } catch (...) {
                SX_LOG_ERROR("Init", "Unhandled exception inside InitAsync callback.");
            }
        }
        return;
    }

    Platform::ModuleHandle resolvedMod{};
    if (!session->ownedModuleName.empty()) {
        const Platform::ModuleWatchHandle watchHandle = Platform::WatchModule(
            session->ownedModuleName,
            &OnAsyncModuleLoaded,
            session.get(),
            session->options.timeoutMs);

        {
            std::unique_lock lock(session->mutex);
            session->watchHandle = watchHandle;
            session->cv.wait(lock, [&session]() {
                return session->moduleReady || session->cancelled.load(std::memory_order_acquire);
            });
            resolvedMod = session->resolvedMod;
        }

        // Always cancel/sync the watch before exiting so ModuleWatcher can never dereference
        // `session.get()` after this worker releases its shared_ptr.
        Platform::CancelModuleWatch(watchHandle);
    }

    if (session->cancelled.load(std::memory_order_acquire)) {
        return;
    }

    const InitResult result = InitWithModule(
        resolvedMod,
        session->options,
        &session->cancelled,
        session->deadline);

    if (!session->cancelled.load(std::memory_order_acquire) && session->callback != nullptr) {
        try {
            session->callback(result, session->userData);
        } catch (...) {
            SX_LOG_ERROR("Init", "Unhandled exception inside InitAsync callback.");
        }
    }
}

void AsyncInitController::Cancel() noexcept {
    std::shared_ptr<AsyncInitSession> session;
    std::thread                       toJoin;

    {
        std::lock_guard lock(mutex);
        session       = std::move(activeSession);
        if (worker.joinable()) {
            if (worker.get_id() == std::this_thread::get_id()) {
                // Called recursively from inside InitCallback — cannot self-join.
                worker.detach();
            } else {
                toJoin = std::move(worker);
            }
        }
    }

    if (session) {
        session->cancelled.store(true, std::memory_order_release);
        Platform::ModuleWatchHandle watchHandle{};
        {
            std::lock_guard lock(session->mutex);
            watchHandle = session->watchHandle;
        }
        session->cv.notify_all();
        if (watchHandle) {
            Platform::CancelModuleWatch(watchHandle);
        }
    }

    if (toJoin.joinable()) {
        try {
            toJoin.join();
        } catch (...) {
        }
    }
}

} // namespace

InitResult Init(const InitOptions& options) noexcept {
    if (g_initialized.load(std::memory_order_acquire)) {
        return InitResult::AlreadyInitialized;
    }

    const auto deadline = SteadyClock::now() + std::chrono::milliseconds(options.timeoutMs);
    Platform::ModuleHandle mod = Platform::WaitForModule(options.moduleName, options.timeoutMs);
    return InitWithModule(mod, options, nullptr, deadline);
}

void InitAsync(const InitOptions& options, InitCallback callback, void* userData) noexcept {
    // Cancel any previously pending async initialization cleanly first.
    CancelInitAsync();

    try {
        auto session              = std::make_shared<AsyncInitSession>();
        session->ownedModuleName  = std::string(options.moduleName);
        session->options          = options;
        session->options.moduleName = session->ownedModuleName;
        session->callback         = callback;
        session->userData         = userData;
        session->deadline         = SteadyClock::now() + std::chrono::milliseconds(options.timeoutMs);

        auto& ctrl = AsyncController();
        std::lock_guard lock(ctrl.mutex);
        ctrl.activeSession = session;
        ctrl.worker        = std::thread(&AsyncInitWorker, session);
    } catch (...) {
        SX_LOG_ERROR("Init", "Failed to start InitAsync worker thread.");
        if (callback != nullptr) {
            try {
                callback(InitResult::ModuleNotFound, userData);
            } catch (...) {
            }
        }
    }
}

void CancelInitAsync() noexcept {
    AsyncController().Cancel();
}

void Shutdown() noexcept {
    // Stop any in-flight InitAsync before acquiring g_initMutex.
    CancelInitAsync();

    std::lock_guard lock(g_initMutex);

    if (!g_initialized.load(std::memory_order_acquire)) {
        return;
    }

    // Stop dispatcher first so background waiters unblock cleanly.
    Dispatcher::Shutdown();

    // Run registered cache/subsystem shutdown hooks while IsInitialized() is still true
    // so hooks holding GcRoot / GcPinned handles can free them cleanly.
    RunShutdownHooks();

    g_initialized.store(false, std::memory_order_release);
    g_domain.store(nullptr, std::memory_order_release);
    g_moduleBase.store(0, std::memory_order_release);
    g_module = {};

    ResetRuntimeLayout();
    ResetExports();

    SX_LOG_INFO("Init", "SxIL2CPP shut down cleanly.");
}

bool IsInitialized() noexcept {
    return g_initialized.load(std::memory_order_acquire);
}

uintptr_t ModuleBase() noexcept {
    return g_moduleBase.load(std::memory_order_acquire);
}

const Platform::ModuleHandle& Module() noexcept {
    return g_module;
}

Il2CppDomain* RawDomain() noexcept {
    return g_domain.load(std::memory_order_acquire);
}

} // namespace Sx
