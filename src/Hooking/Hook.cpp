#include "../../include/SxIL2CPP/Hooking/Hook.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"

#include <algorithm>
#include <limits>
#include <mutex>
#include <unordered_map>

#if SX_ENABLE_HOOKS
    #if SX_PLATFORM_WINDOWS
        #ifndef WIN32_LEAN_AND_MEAN
            #define WIN32_LEAN_AND_MEAN
        #endif
        #ifndef NOMINMAX
            #define NOMINMAX
        #endif
        #include "../../third_party/minhook/include/MinHook.h"
    #elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
        #include "../../third_party/dobby/include/dobby.h"
    #elif SX_PLATFORM_IOS
        #if SX_IOS_JAILBROKEN
            #if SX_IOS_USE_SUBSTRATE
                #include <dlfcn.h>
            #else
                #include "../../third_party/dobby/include/dobby.h"
            #endif
        #else
            #pragma message("SxIL2CPP [Hook]: Non-jailbroken iOS mode (SX_IOS_JAILBROKEN == 0) uses Titanox — HW engine has a 6-slot limit; use EngineHint::Page or VTableHook for extra hooks.")
            #include "../../third_party/titanox/include/titanox_hook.h"
        #endif
    #endif
#endif

namespace Sx::Hook {

namespace {

constexpr std::string_view kLogTag = "Hook";

struct HookEntry {
    std::string               name;
    void*                     target = nullptr;
    void*                     detour = nullptr;
    Detail::OriginalSlot      originalSlot;
    Detail::QuiescenceSlotPtr quiescenceSlot;
    EngineHint                engine   = EngineHint::Auto;
    bool                      enabled  = false;
    bool                      removing = false;
};

struct HookState {
    std::mutex                                 mutex;
    std::unordered_map<std::string, HookEntry> hooks;
    bool                                       initialized     = false;
    bool                                       shutdownHookReg = false;
};

std::atomic<uint32_t> g_quiescenceTimeoutMs{kDefaultQuiescenceTimeoutMs};

HookState& GetState() {
    static HookState state;
    return state;
}

#if SX_ENABLE_HOOKS && SX_PLATFORM_IOS && SX_IOS_JAILBROKEN && SX_IOS_USE_SUBSTRATE
using MSHookFunctionFn = void (*)(void* symbol, void* replace, void** result);

MSHookFunctionFn ResolveSubstrate() noexcept {
    static MSHookFunctionFn fn = reinterpret_cast<MSHookFunctionFn>(dlsym(RTLD_DEFAULT, "MSHookFunction"));
    return fn;
}
#endif

#if SX_ENABLE_HOOKS && SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
titanox_engine_t ToTitanoxEngine(EngineHint hint) noexcept {
    return (hint == EngineHint::Page) ? TITANOX_ENGINE_PAGE : TITANOX_ENGINE_HW;
}
#endif

Status InitLocked(HookState& state) {
#if !SX_ENABLE_HOOKS
    (void)state;
    return Status::Unsupported;
#else
    if (state.initialized) {
        return Status::Ok;
    }

#if SX_PLATFORM_WINDOWS
    const MH_STATUS mh = MH_Initialize();
    if (mh != MH_OK && mh != MH_ERROR_ALREADY_INITIALIZED) {
        SX_LOG_ERROR(kLogTag, "MH_Initialize failed: %s", MH_StatusToString(mh));
        return Status::BackendFailed;
    }
#endif

    if (!state.shutdownHookReg) {
        Sx::RegisterShutdownHook(&Sx::Hook::Shutdown);
        state.shutdownHookReg = true;
    }

    state.initialized = true;
    return Status::Ok;
#endif
}

Status BackendEnable(HookEntry& entry) {
#if !SX_ENABLE_HOOKS
    (void)entry;
    return Status::Unsupported;
#elif SX_PLATFORM_WINDOWS
    const MH_STATUS mh = MH_EnableHook(entry.target);
    if (mh != MH_OK && mh != MH_ERROR_ENABLED) {
        SX_LOG_ERROR(kLogTag, "MH_EnableHook(%p) failed: %s", entry.target, MH_StatusToString(mh));
        return Status::BackendFailed;
    }
    return Status::Ok;
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    void* orig = nullptr;
    if (DobbyHook(entry.target, entry.detour, &orig) != 0) {
        SX_LOG_ERROR(kLogTag, "DobbyHook(%p) failed on re-enable", entry.target);
        return Status::BackendFailed;
    }
    if (entry.originalSlot) {
        entry.originalSlot->store(orig, std::memory_order_release);
    }
    return Status::Ok;
#elif SX_PLATFORM_IOS
    #if !SX_IOS_JAILBROKEN
        const titanox_engine_t engine = ToTitanoxEngine(entry.engine);
        if (engine == TITANOX_ENGINE_HW &&
            static_cast<size_t>(titanox::ActiveHwHookCount()) >= MaxHooks()) {
            return Status::LimitReached;
        }
        // Publish target as original BEFORE arming breakpoint/page hook.
        if (entry.originalSlot) {
            entry.originalSlot->store(entry.target, std::memory_order_release);
        }
        void* orig = nullptr;
        if (!titanox::InstallHook(entry.target, entry.detour, &orig, engine)) {
            if (entry.originalSlot) {
                entry.originalSlot->store(nullptr, std::memory_order_release);
            }
            return Status::BackendFailed;
        }
        if (entry.originalSlot && orig != nullptr) {
            entry.originalSlot->store(orig, std::memory_order_release);
        }
        return Status::Ok;
    #else
        #if SX_IOS_USE_SUBSTRATE
        (void)entry;
        return Status::Unsupported;
        #else
        void* orig = nullptr;
        if (DobbyHook(entry.target, entry.detour, &orig) != 0) {
            return Status::BackendFailed;
        }
        if (entry.originalSlot) {
            entry.originalSlot->store(orig, std::memory_order_release);
        }
        return Status::Ok;
        #endif
    #endif
#else
    (void)entry;
    return Status::Unsupported;
#endif
}

Status BackendDisable(HookEntry& entry) {
#if !SX_ENABLE_HOOKS
    (void)entry;
    return Status::Unsupported;
#elif SX_PLATFORM_WINDOWS
    const MH_STATUS mh = MH_DisableHook(entry.target);
    if (mh != MH_OK && mh != MH_ERROR_DISABLED) {
        SX_LOG_ERROR(kLogTag, "MH_DisableHook(%p) failed: %s", entry.target, MH_StatusToString(mh));
        return Status::BackendFailed;
    }
    return Status::Ok;
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    if (DobbyDestroy(entry.target) != 0) {
        return Status::BackendFailed;
    }
    // DobbyDestroy frees the old trampoline; clear the shared slot so no
    // ScopedHook can dereference a stale trampoline pointer.
    if (entry.originalSlot) {
        entry.originalSlot->store(nullptr, std::memory_order_release);
    }
    return Status::Ok;
#elif SX_PLATFORM_IOS
    #if !SX_IOS_JAILBROKEN
        if (!titanox::RemoveHook(entry.target)) {
            return Status::BackendFailed;
        }
        return Status::Ok;
    #else
        #if SX_IOS_USE_SUBSTRATE
        (void)entry;
        SX_LOG_WARN(kLogTag, "Substrate/ElleKit does not support disabling hooks at runtime");
        return Status::Unsupported;
        #else
        if (DobbyDestroy(entry.target) != 0) {
            return Status::BackendFailed;
        }
        if (entry.originalSlot) {
            entry.originalSlot->store(nullptr, std::memory_order_release);
        }
        return Status::Ok;
        #endif
    #endif
#else
    (void)entry;
    return Status::Unsupported;
#endif
}

Status BackendRemove(HookEntry& entry) {
#if !SX_ENABLE_HOOKS
    (void)entry;
    return Status::Unsupported;
#elif SX_PLATFORM_WINDOWS
    const MH_STATUS mh = MH_RemoveHook(entry.target);
    if (entry.originalSlot) {
        entry.originalSlot->store(nullptr, std::memory_order_release);
    }
    if (mh != MH_OK && mh != MH_ERROR_NOT_CREATED) {
        SX_LOG_ERROR(kLogTag, "MH_RemoveHook(%p) failed: %s", entry.target, MH_StatusToString(mh));
        return Status::BackendFailed;
    }
    return Status::Ok;
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    const int rc = entry.enabled ? DobbyDestroy(entry.target) : 0;
    if (entry.originalSlot) {
        entry.originalSlot->store(nullptr, std::memory_order_release);
    }
    return rc == 0 ? Status::Ok : Status::BackendFailed;
#elif SX_PLATFORM_IOS
    #if !SX_IOS_JAILBROKEN
        const bool ok = !entry.enabled || titanox::RemoveHook(entry.target);
        if (entry.originalSlot) {
            entry.originalSlot->store(nullptr, std::memory_order_release);
        }
        return ok ? Status::Ok : Status::BackendFailed;
    #else
        #if SX_IOS_USE_SUBSTRATE
        SX_LOG_WARN(kLogTag, "Substrate/ElleKit does not support unhooking; untracking '%s'", entry.name.c_str());
        return Status::Ok;
        #else
        const int rc = entry.enabled ? DobbyDestroy(entry.target) : 0;
        if (entry.originalSlot) {
            entry.originalSlot->store(nullptr, std::memory_order_release);
        }
        return rc == 0 ? Status::Ok : Status::BackendFailed;
        #endif
    #endif
#else
    (void)entry;
    return Status::Unsupported;
#endif
}

Status InstallImpl(std::string_view           name,
                   void*                      target,
                   void*                      detour,
                   void**                     originalOut,
                   Detail::OriginalSlot*      slotInOut,
                   Detail::QuiescenceSlotPtr* quiescenceInOut,
                   EngineHint                 engine) {
#if !SX_ENABLE_HOOKS
    (void)name;
    (void)target;
    (void)detour;
    (void)originalOut;
    (void)slotInOut;
    (void)quiescenceInOut;
    (void)engine;
    return Status::Unsupported;
#else
    if (name.empty() || target == nullptr || detour == nullptr) {
        return Status::InvalidArgument;
    }

    auto& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);

    if (!state.initialized) {
        const Status initStatus = InitLocked(state);
        if (initStatus != Status::Ok) {
            return initStatus;
        }
    }

    const std::string key(name);
    if (state.hooks.find(key) != state.hooks.end()) {
        return Status::AlreadyHooked;
    }

    for (const auto& [existingName, existingEntry] : state.hooks) {
        if (existingEntry.target == target) {
            return Status::AlreadyHooked;
        }
    }

    Detail::OriginalSlot origSlot;
    if (slotInOut && *slotInOut) {
        origSlot = *slotInOut;
        origSlot->store(nullptr, std::memory_order_release);
    } else {
        origSlot = std::make_shared<std::atomic<void*>>(nullptr);
        if (slotInOut) {
            *slotInOut = origSlot;
        }
    }

    Detail::QuiescenceSlotPtr qSlot;
    if (quiescenceInOut && *quiescenceInOut) {
        qSlot = *quiescenceInOut;
    } else {
        qSlot = std::make_shared<QuiescenceSlot>();
        if (quiescenceInOut) {
            *quiescenceInOut = qSlot;
        }
    }

#if SX_PLATFORM_WINDOWS
    void* orig = nullptr;
    const MH_STATUS createStatus = MH_CreateHook(target, detour, &orig);
    if (createStatus == MH_ERROR_ALREADY_CREATED) {
        return Status::AlreadyHooked;
    }
    if (createStatus != MH_OK) {
        SX_LOG_ERROR(kLogTag, "MH_CreateHook(%p) failed: %s", target, MH_StatusToString(createStatus));
        return Status::BackendFailed;
    }

    // Publish trampoline & state entry BEFORE enabling the hook so any thread
    // entering the detour immediately after MH_EnableHook sees the valid original.
    origSlot->store(orig, std::memory_order_release);
    if (originalOut != nullptr) {
        *originalOut = orig;
    }

    HookEntry entry;
    entry.name           = key;
    entry.target         = target;
    entry.detour         = detour;
    entry.originalSlot   = origSlot;
    entry.quiescenceSlot = qSlot;
    entry.engine         = engine;
    entry.enabled        = true;

    auto [it, inserted] = state.hooks.emplace(key, std::move(entry));
    (void)inserted;

    const MH_STATUS enableStatus = MH_EnableHook(target);
    if (enableStatus != MH_OK) {
        SX_LOG_ERROR(kLogTag, "MH_EnableHook(%p) failed: %s", target, MH_StatusToString(enableStatus));
        (void)MH_RemoveHook(target);
        state.hooks.erase(it);
        origSlot->store(nullptr, std::memory_order_release);
        if (originalOut != nullptr) {
            *originalOut = nullptr;
        }
        return Status::BackendFailed;
    }

    return Status::Ok;

#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    HookEntry entry;
    entry.name           = key;
    entry.target         = target;
    entry.detour         = detour;
    entry.originalSlot   = origSlot;
    entry.quiescenceSlot = qSlot;
    entry.engine         = engine;
    entry.enabled        = true;

    auto [it, inserted] = state.hooks.emplace(key, std::move(entry));
    (void)inserted;

    void* orig = nullptr;
    if (DobbyHook(target, detour, &orig) != 0) {
        SX_LOG_ERROR(kLogTag, "DobbyHook(%p) failed", target);
        state.hooks.erase(it);
        return Status::BackendFailed;
    }

    origSlot->store(orig, std::memory_order_release);
    if (originalOut != nullptr) {
        *originalOut = orig;
    }
    return Status::Ok;

#elif SX_PLATFORM_IOS
    #if !SX_IOS_JAILBROKEN
        const titanox_engine_t titanoxEngine = ToTitanoxEngine(engine);
        if (titanoxEngine == TITANOX_ENGINE_HW &&
            static_cast<size_t>(titanox::ActiveHwHookCount()) >= MaxHooks()) {
            SX_LOG_WARN(kLogTag, "Titanox hardware breakpoint limit (%zu) reached (use EngineHint::Page or VTableHook)",
                        MaxHooks());
            return Status::LimitReached;
        }

        // Titanox never rewrites instructions; original call targets `target` with
        // single-step pass-through, so publish it BEFORE arming the hook.
        origSlot->store(target, std::memory_order_release);
        if (originalOut != nullptr) {
            *originalOut = target;
        }

        HookEntry entry;
        entry.name           = key;
        entry.target         = target;
        entry.detour         = detour;
        entry.originalSlot   = origSlot;
        entry.quiescenceSlot = qSlot;
        entry.engine         = engine;
        entry.enabled        = true;

        auto [it, inserted] = state.hooks.emplace(key, std::move(entry));
        (void)inserted;

        void* orig = nullptr;
        if (!titanox::InstallHook(target, detour, &orig, titanoxEngine)) {
            SX_LOG_ERROR(kLogTag, "titanox::InstallHook(%p) failed", target);
            state.hooks.erase(it);
            origSlot->store(nullptr, std::memory_order_release);
            if (originalOut != nullptr) {
                *originalOut = nullptr;
            }
            return Status::BackendFailed;
        }

        if (orig != nullptr && orig != target) {
            origSlot->store(orig, std::memory_order_release);
            if (originalOut != nullptr) {
                *originalOut = orig;
            }
        }
        return Status::Ok;

    #else
        #if SX_IOS_USE_SUBSTRATE
        auto msHook = ResolveSubstrate();
        if (msHook == nullptr) {
            SX_LOG_ERROR(kLogTag, "MSHookFunction symbol not found (Substrate/ElleKit unavailable)");
            return Status::BackendFailed;
        }

        HookEntry entry;
        entry.name           = key;
        entry.target         = target;
        entry.detour         = detour;
        entry.originalSlot   = origSlot;
        entry.quiescenceSlot = qSlot;
        entry.engine         = engine;
        entry.enabled        = true;

        state.hooks.emplace(key, std::move(entry));

        void* orig = nullptr;
        msHook(target, detour, &orig);
        origSlot->store(orig, std::memory_order_release);
        if (originalOut != nullptr) {
            *originalOut = orig;
        }
        return Status::Ok;
        #else
        HookEntry entry;
        entry.name           = key;
        entry.target         = target;
        entry.detour         = detour;
        entry.originalSlot   = origSlot;
        entry.quiescenceSlot = qSlot;
        entry.engine         = engine;
        entry.enabled        = true;

        auto [it, inserted] = state.hooks.emplace(key, std::move(entry));
        (void)inserted;

        void* orig = nullptr;
        if (DobbyHook(target, detour, &orig) != 0) {
            SX_LOG_ERROR(kLogTag, "DobbyHook(%p) failed", target);
            state.hooks.erase(it);
            return Status::BackendFailed;
        }

        origSlot->store(orig, std::memory_order_release);
        if (originalOut != nullptr) {
            *originalOut = orig;
        }
        return Status::Ok;
        #endif
    #endif
#else
    (void)origSlot;
    (void)qSlot;
    (void)originalOut;
    return Status::Unsupported;
#endif
#endif
}

Status DrainAndRemoveAll(bool uninitializeBackend) {
#if !SX_ENABLE_HOOKS
    (void)uninitializeBackend;
    return Status::Ok;
#else
    auto& state = GetState();
    const uint32_t timeoutMs = g_quiescenceTimeoutMs.load(std::memory_order_relaxed);

    Status lastError = Status::Ok;
    std::vector<std::string> ownedKeys;
    std::vector<Detail::QuiescenceSlotPtr> waitSlots;

    {
        std::lock_guard<std::mutex> lock(state.mutex);
        waitSlots.reserve(state.hooks.size());
        ownedKeys.reserve(state.hooks.size());

#if SX_PLATFORM_WINDOWS
        // Phase 1 (Windows MinHook): disable hooks so no new calls enter detours
        // while keeping trampolines valid for in-flight calls until quiescence.
        for (auto& [key, entry] : state.hooks) {
            if (entry.quiescenceSlot) {
                waitSlots.push_back(entry.quiescenceSlot);
            }
            if (!entry.removing) {
                entry.removing = true;
                if (entry.enabled) {
                    const Status st = BackendDisable(entry);
                    if (st != Status::Ok) {
                        lastError = st;
                    }
                    entry.enabled = false;
                }
                ownedKeys.push_back(key);
            }
        }
#else
        for (auto it = state.hooks.begin(); it != state.hooks.end(); ) {
            if (it->second.quiescenceSlot) {
                waitSlots.push_back(it->second.quiescenceSlot);
            }
            if (!it->second.removing) {
                it->second.removing = true;
                const Status st = BackendRemove(it->second);
                if (st != Status::Ok) {
                    lastError = st;
                }
                it = state.hooks.erase(it);
            } else {
                ++it;
            }
        }
#endif
    }

    // Phase 2 (unlocked): wait for all in-flight detours across all hooks + global slot.
    std::vector<QuiescenceSlot*> rawSlots;
    rawSlots.reserve(waitSlots.size() + 1u);
    for (const auto& sp : waitSlots) {
        if (sp) {
            rawSlots.push_back(sp.get());
        }
    }
    rawSlots.push_back(&GlobalQuiescenceSlot());

    if (!WaitForQuiescenceBatch(rawSlots.data(), rawSlots.size(), timeoutMs)) {
        SX_LOG_WARN(kLogTag, "Timed out (%u ms) waiting for in-flight hooks to quiesce during %s",
                    timeoutMs, uninitializeBackend ? "Shutdown" : "RemoveAll");
    }

    // Phase 3 (re-locked): finalize trampoline removal & optional backend uninit.
    {
        std::lock_guard<std::mutex> lock(state.mutex);
#if SX_PLATFORM_WINDOWS
        if (uninitializeBackend) {
            for (auto& [key, entry] : state.hooks) {
                const Status st = BackendRemove(entry);
                if (st != Status::Ok) {
                    lastError = st;
                }
            }
            state.hooks.clear();
        } else {
            for (const std::string& key : ownedKeys) {
                auto it = state.hooks.find(key);
                if (it != state.hooks.end()) {
                    const Status st = BackendRemove(it->second);
                    if (st != Status::Ok) {
                        lastError = st;
                    }
                    state.hooks.erase(it);
                }
            }
        }
#else
        (void)ownedKeys;
        if (uninitializeBackend) {
            state.hooks.clear();
        }
#endif

        if (uninitializeBackend && state.initialized) {
#if SX_PLATFORM_WINDOWS
            (void)MH_Uninitialize();
#endif
            state.initialized = false;
        }
    }

    return lastError;
#endif
}

} // namespace

namespace Detail {

void ArmOriginalCall(void* target) noexcept {
#if SX_ENABLE_HOOKS && SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
    if (target != nullptr) {
        titanox::ArmOrig(target);
    }
#else
    (void)target;
#endif
}

void* ResolveOriginalSlow(const OriginalSlot& slot) noexcept {
    if (!slot) {
        return nullptr;
    }
    try {
        auto& state = GetState();
        std::lock_guard<std::mutex> lock(state.mutex);
        return slot->load(std::memory_order_acquire);
    } catch (...) {
        return slot->load(std::memory_order_acquire);
    }
}

Status InstallWithSlot(std::string_view name,
                       void*            target,
                       void*            detour,
                       OriginalSlot&    slotInOut,
                       EngineHint       engine) {
    return InstallImpl(name, target, detour, nullptr, &slotInOut, nullptr, engine);
}

Status InstallWithSlot(std::string_view   name,
                       void*              target,
                       void*              detour,
                       OriginalSlot&      slotInOut,
                       QuiescenceSlotPtr& quiescenceInOut,
                       EngineHint         engine) {
    return InstallImpl(name, target, detour, nullptr, &slotInOut, &quiescenceInOut, engine);
}

} // namespace Detail

Backend ActiveBackend() noexcept {
#if !SX_ENABLE_HOOKS
    return Backend::None;
#elif SX_PLATFORM_WINDOWS
    return Backend::MinHook;
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    return Backend::Dobby;
#elif SX_PLATFORM_IOS
    #if !SX_IOS_JAILBROKEN
        return Backend::Titanox;
    #else
        #if SX_IOS_USE_SUBSTRATE
        return ResolveSubstrate() != nullptr ? Backend::Substrate : Backend::None;
        #else
        return Backend::Dobby;
        #endif
    #endif
#else
    return Backend::None;
#endif
}

size_t MaxHooks() noexcept {
#if !SX_ENABLE_HOOKS
    return 0u;
#elif SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
    const int slots = titanox::MaxHooks();
    return slots > 0 ? static_cast<size_t>(slots) : 6u;
#else
    return (std::numeric_limits<size_t>::max)();
#endif
}

size_t ActiveHookCount() noexcept {
#if !SX_ENABLE_HOOKS
    return 0u;
#else
    try {
        auto& state = GetState();
        std::lock_guard<std::mutex> lock(state.mutex);
        size_t count = 0;
        for (const auto& [key, entry] : state.hooks) {
            if (entry.enabled && !entry.removing) {
                ++count;
            }
        }
        return count;
    } catch (...) {
        return 0u;
    }
#endif
}

Telemetry GetTelemetry() noexcept {
    Telemetry t{};
#if !SX_ENABLE_HOOKS
    return t;
#elif SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
    const int active   = titanox::ActiveHookCount();
    const int activeHw = titanox::ActiveHwHookCount();
    t.activeHooks      = active > 0 ? static_cast<size_t>(active) : 0u;
    t.activeHwHooks    = activeHw > 0 ? static_cast<size_t>(activeHw) : 0u;
    t.maxHwHooks       = MaxHooks();

    const titanox_stats_t s = titanox::Stats();
    t.exceptionsHandled     = s.exceptions_handled;
    t.strayBreakpoints      = s.stray_breakpoints;
    t.foreignBreakpoints    = s.foreign_breakpoints;
    t.handlerBusyMs         = s.handler_busy_ms;
    return t;
#else
    t.activeHooks   = ActiveHookCount();
    t.activeHwHooks = 0u;
    t.maxHwHooks    = 0u;
    return t;
#endif
}

Status Init() {
    auto& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);
    return InitLocked(state);
}

void Shutdown() {
    (void)DrainAndRemoveAll(true);
}

Status Install(std::string_view name,
               void*            target,
               void*            detour,
               void**           originalOut,
               EngineHint       engine) {
    return InstallImpl(name, target, detour, originalOut, nullptr, nullptr, engine);
}

Status Install(std::string_view name,
               void*            target,
               void*            detour,
               EngineHint       engine) {
    return InstallImpl(name, target, detour, nullptr, nullptr, nullptr, engine);
}

Status Install(std::string_view      name,
               void*                 target,
               void*                 detour,
               const InstallOptions& options,
               void**                originalOut) {
    return InstallImpl(name, target, detour, originalOut, nullptr, nullptr, options.engine);
}

Status Enable(std::string_view name) {
#if !SX_ENABLE_HOOKS
    (void)name;
    return Status::Unsupported;
#else
    if (name.empty()) {
        return Status::InvalidArgument;
    }

    auto& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);

    auto it = state.hooks.find(std::string(name));
    if (it == state.hooks.end() || it->second.removing) {
        return Status::NotFound;
    }
    if (it->second.enabled) {
        return Status::Ok;
    }

    const Status st = BackendEnable(it->second);
    if (st == Status::Ok) {
        it->second.enabled = true;
    }
    return st;
#endif
}

Status Disable(std::string_view name) {
#if !SX_ENABLE_HOOKS
    (void)name;
    return Status::Unsupported;
#else
    if (name.empty()) {
        return Status::InvalidArgument;
    }

    auto& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);

    auto it = state.hooks.find(std::string(name));
    if (it == state.hooks.end() || it->second.removing) {
        return Status::NotFound;
    }
    if (!it->second.enabled) {
        return Status::Ok;
    }

    const Status st = BackendDisable(it->second);
    if (st == Status::Ok) {
        it->second.enabled = false;
    }
    return st;
#endif
}

Status Remove(std::string_view name) {
#if !SX_ENABLE_HOOKS
    (void)name;
    return Status::Unsupported;
#else
    if (name.empty()) {
        return Status::InvalidArgument;
    }

    const std::string key(name);
    auto& state = GetState();
    const uint32_t timeoutMs = g_quiescenceTimeoutMs.load(std::memory_order_relaxed);

    Detail::QuiescenceSlotPtr qSlot;
    Status phase1Status = Status::Ok;

    {
        std::lock_guard<std::mutex> lock(state.mutex);
        auto it = state.hooks.find(key);
        if (it == state.hooks.end() || it->second.removing) {
            return Status::NotFound;
        }

        it->second.removing = true;
        qSlot = it->second.quiescenceSlot;

#if SX_PLATFORM_WINDOWS
        // Disable first so new callers bypass the detour while the MinHook
        // trampoline remains valid for any in-flight detours draining below.
        if (it->second.enabled) {
            phase1Status = BackendDisable(it->second);
            it->second.enabled = false;
        }
#else
        phase1Status = BackendRemove(it->second);
        state.hooks.erase(it);
#endif
    }

    if (qSlot && !WaitForQuiescence(*qSlot, timeoutMs)) {
        SX_LOG_WARN(kLogTag, "Timed out (%u ms) waiting for hook '%s' to quiesce on Remove",
                    timeoutMs, key.c_str());
    }

#if SX_PLATFORM_WINDOWS
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        auto it = state.hooks.find(key);
        if (it == state.hooks.end()) {
            return phase1Status;
        }
        const Status removeStatus = BackendRemove(it->second);
        state.hooks.erase(it);
        return removeStatus != Status::Ok ? removeStatus : phase1Status;
    }
#else
    return phase1Status;
#endif
#endif
}

Status RemoveAll() {
    return DrainAndRemoveAll(false);
}

bool IsHooked(std::string_view name) {
    if (name.empty()) {
        return false;
    }
    auto& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);
    auto it = state.hooks.find(std::string(name));
    return it != state.hooks.end() && !it->second.removing;
}

void* Original(std::string_view name) {
    if (name.empty()) {
        return nullptr;
    }
    auto& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);
    auto it = state.hooks.find(std::string(name));
    if (it == state.hooks.end() || it->second.removing || !it->second.originalSlot) {
        return nullptr;
    }
    return it->second.originalSlot->load(std::memory_order_acquire);
}

std::optional<HookInfo> GetInfo(std::string_view name) {
    if (name.empty()) {
        return std::nullopt;
    }
    auto& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);
    auto it = state.hooks.find(std::string(name));
    if (it == state.hooks.end() || it->second.removing) {
        return std::nullopt;
    }
    const auto& e = it->second;
    void* orig = e.originalSlot ? e.originalSlot->load(std::memory_order_acquire) : nullptr;
    return HookInfo{e.name, e.target, e.detour, orig, e.enabled};
}

std::vector<HookInfo> ListHooks() {
    auto& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);
    std::vector<HookInfo> out;
    out.reserve(state.hooks.size());
    for (const auto& [key, e] : state.hooks) {
        if (e.removing) {
            continue;
        }
        void* orig = e.originalSlot ? e.originalSlot->load(std::memory_order_acquire) : nullptr;
        out.push_back(HookInfo{e.name, e.target, e.detour, orig, e.enabled});
    }
    return out;
}

QuiescenceSlot& GlobalQuiescenceSlot() noexcept {
    static QuiescenceSlot globalSlot;
    return globalSlot;
}

std::shared_ptr<QuiescenceSlot> GetQuiescenceSlot(std::string_view name) {
    if (name.empty()) {
        return {};
    }
    auto& state = GetState();
    std::lock_guard<std::mutex> lock(state.mutex);
    auto it = state.hooks.find(std::string(name));
    if (it == state.hooks.end() || it->second.removing) {
        return {};
    }
    return it->second.quiescenceSlot;
}

void SetQuiescenceTimeoutMs(uint32_t timeoutMs) noexcept {
    g_quiescenceTimeoutMs.store(timeoutMs, std::memory_order_relaxed);
}

uint32_t GetQuiescenceTimeoutMs() noexcept {
    return g_quiescenceTimeoutMs.load(std::memory_order_relaxed);
}

} // namespace Sx::Hook
