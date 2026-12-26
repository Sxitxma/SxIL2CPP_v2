#include "../../include/SxIL2CPP/Hooking/Hook.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"

#include <algorithm>
#include <cstdio>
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
        #if defined(__clang__)
            #pragma clang diagnostic push
            #pragma clang diagnostic ignored "-Wvariadic-macros"
        #elif defined(__GNUC__)
            #pragma GCC diagnostic push
            #pragma GCC diagnostic ignored "-Wvariadic-macros"
        #endif
        #include "../../third_party/dobby/include/dobby.h"
        #if defined(__clang__)
            #pragma clang diagnostic pop
        #elif defined(__GNUC__)
            #pragma GCC diagnostic pop
        #endif
    #elif SX_PLATFORM_IOS
        #if SX_IOS_JAILBROKEN
            #if SX_IOS_USE_SUBSTRATE
                #include <dlfcn.h>
            #else
                #if defined(__clang__)
                    #pragma clang diagnostic push
                    #pragma clang diagnostic ignored "-Wvariadic-macros"
                #elif defined(__GNUC__)
                    #pragma GCC diagnostic push
                    #pragma GCC diagnostic ignored "-Wvariadic-macros"
                #endif
                #include "../../third_party/dobby/include/dobby.h"
                #if defined(__clang__)
                    #pragma clang diagnostic pop
                #elif defined(__GNUC__)
                    #pragma GCC diagnostic pop
                #endif
            #endif
        #else
            #if defined(__clang__)
                #pragma clang diagnostic push
                #pragma clang diagnostic ignored "-W#pragma-messages"
            #endif
            #pragma message("SxIL2CPP [Hook]: Non-jailbroken iOS mode (SX_IOS_JAILBROKEN == 0) uses Titanox — HW engine has a 6-slot limit; use EngineHint::Page or VTableHook for extra hooks.")
            #if defined(__clang__)
                #pragma clang diagnostic pop
            #endif
            #include "../../third_party/titanox/include/titanox_hook.h"
        #endif
    #endif
#endif

namespace Sx::Hook {

namespace {

[[maybe_unused]] constexpr std::string_view kLogTag = "Hook";

struct PendingLog {
    enum class Kind : uint8_t { None = 0, Warn = 1, Error = 2 };
    Kind kind = Kind::None;
    char text[256]{};

    void Flush() const noexcept {
        if (kind == Kind::Error) {
            SX_LOG_ERROR(kLogTag, "%s", text);
        } else if (kind == Kind::Warn) {
            SX_LOG_WARN(kLogTag, "%s", text);
        }
    }
};

struct HookEntry {
    std::string               name;
    void*                     target = nullptr;
    void*                     detour = nullptr;
    Detail::OriginalSlot      originalSlot;
    Detail::QuiescenceSlotPtr quiescenceSlot;
    EngineHint                engine               = EngineHint::Auto;
    bool                      enabled              = false;
    bool                      removing             = false;
    bool                      usesGlobalQuiescence = false;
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

Status MapTitanoxError(titanox_error_t err) noexcept {
    switch (err) {
        case TITANOX_OK:                 return Status::Ok;
        case TITANOX_ERR_INVALID_ARG:    return Status::InvalidArgument;
        case TITANOX_ERR_ALREADY_HOOKED: return Status::AlreadyHooked;
        case TITANOX_ERR_HW_LIMIT:
        case TITANOX_ERR_TABLE_FULL:     return Status::LimitReached;
        case TITANOX_ERR_UNSUPPORTED:    return Status::Unsupported;
        case TITANOX_ERR_SELF_PAGE:
        case TITANOX_ERR_LLSC_PROLOGUE:
        case TITANOX_ERR_BACKEND:
        default:                         return Status::BackendFailed;
    }
}
#endif

Status InitLocked(HookState& state, PendingLog& pendingLog) {
#if !SX_ENABLE_HOOKS
    (void)state;
    (void)pendingLog;
    return Status::Unsupported;
#else
    (void)pendingLog;
    if (state.initialized) {
        return Status::Ok;
    }

#if SX_PLATFORM_WINDOWS
    const MH_STATUS mh = MH_Initialize();
    if (mh != MH_OK && mh != MH_ERROR_ALREADY_INITIALIZED) {
        pendingLog.kind = PendingLog::Kind::Error;
        std::snprintf(pendingLog.text, sizeof(pendingLog.text),
                      "MH_Initialize failed: %s", MH_StatusToString(mh));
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

#if SX_ENABLE_HOOKS

Status BackendEnable(HookEntry& entry, PendingLog& pendingLog) {
    (void)pendingLog;
#if SX_PLATFORM_WINDOWS
    const MH_STATUS mh = MH_EnableHook(entry.target);
    if (mh != MH_OK && mh != MH_ERROR_ENABLED) {
        pendingLog.kind = PendingLog::Kind::Error;
        std::snprintf(pendingLog.text, sizeof(pendingLog.text),
                      "MH_EnableHook(%p) failed: %s", entry.target, MH_StatusToString(mh));
        return Status::BackendFailed;
    }
    return Status::Ok;
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    void* orig = nullptr;
    if (DobbyHook(entry.target, entry.detour, &orig) != 0) {
        pendingLog.kind = PendingLog::Kind::Error;
        std::snprintf(pendingLog.text, sizeof(pendingLog.text),
                      "DobbyHook(%p) failed on re-enable", entry.target);
        return Status::BackendFailed;
    }
    if (entry.originalSlot) {
        entry.originalSlot->store(orig, std::memory_order_release);
    }
    return Status::Ok;
#elif SX_PLATFORM_IOS
    #if !SX_IOS_JAILBROKEN
        const titanox_engine_t engine = ToTitanoxEngine(entry.engine);
        const size_t maxHw = MaxHooks();
        if (engine == TITANOX_ENGINE_HW && maxHw > 0u &&
            static_cast<size_t>(titanox_active_hw_hooks()) >= maxHw) {
            return Status::LimitReached;
        }
        // Save previous slot value in case re-enable fails, and publish PAC-signed
        // target BEFORE arming the breakpoint/page hook.
        void* const signedTarget = SX_SIGN_PAC_FN(entry.target);
        void* prevOrig = nullptr;
        if (entry.originalSlot) {
            prevOrig = entry.originalSlot->load(std::memory_order_acquire);
            entry.originalSlot->store(signedTarget, std::memory_order_release);
        }
        void* orig = nullptr;
        if (!titanox_hook_install(entry.target, entry.detour, &orig, engine)) {
            const titanox_error_t txErr = titanox_last_error();
            if (entry.originalSlot) {
                // Keep originalSlot intact for a still-tracked disabled hook.
                entry.originalSlot->store(prevOrig != nullptr ? prevOrig : signedTarget,
                                          std::memory_order_release);
            }
            return MapTitanoxError(txErr);
        }
        if (entry.originalSlot && orig != nullptr) {
            entry.originalSlot->store(SX_SIGN_PAC_FN(orig), std::memory_order_release);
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

Status BackendDisable(HookEntry& entry, PendingLog& pendingLog) {
    (void)pendingLog;
#if SX_PLATFORM_WINDOWS
    const MH_STATUS mh = MH_DisableHook(entry.target);
    if (mh != MH_OK && mh != MH_ERROR_DISABLED) {
        pendingLog.kind = PendingLog::Kind::Error;
        std::snprintf(pendingLog.text, sizeof(pendingLog.text),
                      "MH_DisableHook(%p) failed: %s", entry.target, MH_StatusToString(mh));
        return Status::BackendFailed;
    }
    return Status::Ok;
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    if (DobbyDestroy(entry.target) != 0) {
        return Status::BackendFailed;
    }
    // DobbyDestroy restores the original prologue at entry.target while keeping
    // the trampoline mapped. Keep originalSlot pointing to PAC-signed entry.target
    // until Phase 3 BackendRemove so in-flight detours draining in Phase 2 (and
    // callers while disabled) invoke the restored original instead of seeing nullptr.
    if (entry.originalSlot) {
        entry.originalSlot->store(SX_SIGN_PAC_FN(entry.target), std::memory_order_release);
    }
    return Status::Ok;
#elif SX_PLATFORM_IOS
    #if !SX_IOS_JAILBROKEN
        if (!titanox_unhook(entry.target)) {
            return MapTitanoxError(titanox_last_error());
        }
        // Keep originalSlot alive while disabled or draining in Phase 2 quiescence.
        return Status::Ok;
    #else
        #if SX_IOS_USE_SUBSTRATE
        (void)entry;
        pendingLog.kind = PendingLog::Kind::Warn;
        std::snprintf(pendingLog.text, sizeof(pendingLog.text),
                      "Substrate/ElleKit does not support disabling hooks at runtime");
        return Status::Unsupported;
        #else
        if (DobbyDestroy(entry.target) != 0) {
            return Status::BackendFailed;
        }
        if (entry.originalSlot) {
            entry.originalSlot->store(SX_SIGN_PAC_FN(entry.target), std::memory_order_release);
        }
        return Status::Ok;
        #endif
    #endif
#else
    (void)entry;
    return Status::Unsupported;
#endif
}

Status BackendRemove(HookEntry& entry, PendingLog& pendingLog) {
    (void)pendingLog;
#if SX_PLATFORM_WINDOWS
    const MH_STATUS mh = MH_RemoveHook(entry.target);
    if (mh != MH_OK && mh != MH_ERROR_NOT_CREATED) {
        pendingLog.kind = PendingLog::Kind::Error;
        std::snprintf(pendingLog.text, sizeof(pendingLog.text),
                      "MH_RemoveHook(%p) failed: %s", entry.target, MH_StatusToString(mh));
        return Status::BackendFailed;
    }
    if (entry.originalSlot) {
        entry.originalSlot->store(nullptr, std::memory_order_release);
    }
    return Status::Ok;
#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
    if (entry.enabled && DobbyDestroy(entry.target) != 0) {
        return Status::BackendFailed;
    }
    entry.enabled = false;
    if (entry.originalSlot) {
        entry.originalSlot->store(nullptr, std::memory_order_release);
    }
    return Status::Ok;
#elif SX_PLATFORM_IOS
    #if !SX_IOS_JAILBROKEN
        if (entry.enabled && !titanox_unhook(entry.target)) {
            return MapTitanoxError(titanox_last_error());
        }
        entry.enabled = false;
        if (entry.originalSlot) {
            entry.originalSlot->store(nullptr, std::memory_order_release);
        }
        return Status::Ok;
    #else
        #if SX_IOS_USE_SUBSTRATE
        pendingLog.kind = PendingLog::Kind::Warn;
        std::snprintf(pendingLog.text, sizeof(pendingLog.text),
                      "Substrate/ElleKit does not support unhooking; untracking '%s'", entry.name.c_str());
        // Intentionally preserve entry.originalSlot: MSHookFunction cannot unhook
        // target, so detours remain active and still need the trampoline pointer.
        return Status::Ok;
        #else
        if (entry.enabled && DobbyDestroy(entry.target) != 0) {
            return Status::BackendFailed;
        }
        entry.enabled = false;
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

#endif // SX_ENABLE_HOOKS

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

    PendingLog pendingLog{};
    Status     result = Status::Unsupported;

    {
        auto& state = GetState();
        std::lock_guard<std::mutex> lock(state.mutex);

        if (!state.initialized) {
            const Status initStatus = InitLocked(state, pendingLog);
            if (initStatus != Status::Ok) {
                result = initStatus;
                goto done;
            }
        }

        const std::string key(name);
        if (state.hooks.find(key) != state.hooks.end()) {
            result = Status::AlreadyHooked;
            goto done;
        }

        void* const strippedTarget = SX_STRIP_PAC(target);
        for (const auto& [existingName, existingEntry] : state.hooks) {
            if (SX_STRIP_PAC(existingEntry.target) == strippedTarget) {
                result = Status::AlreadyHooked;
                goto done;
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

        const bool usesGlobalQuiescence = (quiescenceInOut == nullptr);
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
            result = Status::AlreadyHooked;
            goto done;
        }
        if (createStatus != MH_OK) {
            pendingLog.kind = PendingLog::Kind::Error;
            std::snprintf(pendingLog.text, sizeof(pendingLog.text),
                          "MH_CreateHook(%p) failed: %s", target, MH_StatusToString(createStatus));
            result = Status::BackendFailed;
            goto done;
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
        entry.engine               = engine;
        entry.enabled              = true;
        entry.usesGlobalQuiescence = usesGlobalQuiescence;

        auto [it, inserted] = state.hooks.emplace(key, std::move(entry));
        (void)inserted;

        const MH_STATUS enableStatus = MH_EnableHook(target);
        if (enableStatus != MH_OK) {
            pendingLog.kind = PendingLog::Kind::Error;
            std::snprintf(pendingLog.text, sizeof(pendingLog.text),
                          "MH_EnableHook(%p) failed: %s", target, MH_StatusToString(enableStatus));
            (void)MH_RemoveHook(target);
            state.hooks.erase(it);
            origSlot->store(nullptr, std::memory_order_release);
            if (originalOut != nullptr) {
                *originalOut = nullptr;
            }
            result = Status::BackendFailed;
            goto done;
        }

        result = Status::Ok;

#elif SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID
        HookEntry entry;
        entry.name           = key;
        entry.target         = target;
        entry.detour         = detour;
        entry.originalSlot   = origSlot;
        entry.quiescenceSlot = qSlot;
        entry.engine               = engine;
        entry.enabled              = true;
        entry.usesGlobalQuiescence = usesGlobalQuiescence;

        auto [it, inserted] = state.hooks.emplace(key, std::move(entry));
        (void)inserted;

        void* orig = nullptr;
        if (DobbyHook(target, detour, &orig) != 0) {
            pendingLog.kind = PendingLog::Kind::Error;
            std::snprintf(pendingLog.text, sizeof(pendingLog.text),
                          "DobbyHook(%p) failed", target);
            state.hooks.erase(it);
            result = Status::BackendFailed;
            goto done;
        }

        origSlot->store(orig, std::memory_order_release);
        if (originalOut != nullptr) {
            *originalOut = orig;
        }
        result = Status::Ok;

#elif SX_PLATFORM_IOS
    #if !SX_IOS_JAILBROKEN
        const titanox_engine_t titanoxEngine = ToTitanoxEngine(engine);
        const size_t maxHw = MaxHooks();
        if (titanoxEngine == TITANOX_ENGINE_HW && maxHw > 0u &&
            static_cast<size_t>(titanox_active_hw_hooks()) >= maxHw) {
            pendingLog.kind = PendingLog::Kind::Warn;
            std::snprintf(pendingLog.text, sizeof(pendingLog.text),
                          "Titanox hardware breakpoint limit (%zu) reached (use EngineHint::Page or VTableHook)",
                          maxHw);
            result = Status::LimitReached;
            goto done;
        }

        // Titanox never rewrites instructions; original call targets `target` with
        // single-step pass-through, so publish PAC-signed target BEFORE arming.
        void* const signedTarget = SX_SIGN_PAC_FN(target);
        origSlot->store(signedTarget, std::memory_order_release);
        if (originalOut != nullptr) {
            *originalOut = signedTarget;
        }

        HookEntry entry;
        entry.name           = key;
        entry.target         = target;
        entry.detour         = detour;
        entry.originalSlot   = origSlot;
        entry.quiescenceSlot = qSlot;
        entry.engine               = engine;
        entry.enabled              = true;
        entry.usesGlobalQuiescence = usesGlobalQuiescence;

        auto [it, inserted] = state.hooks.emplace(key, std::move(entry));
        (void)inserted;

        void* orig = nullptr;
        if (!titanox_hook_install(target, detour, &orig, titanoxEngine)) {
            const titanox_error_t txErr = titanox_last_error();
            pendingLog.kind = PendingLog::Kind::Error;
            std::snprintf(pendingLog.text, sizeof(pendingLog.text),
                          "titanox_hook_install(%p) failed (err=%d)", target, static_cast<int>(txErr));
            state.hooks.erase(it);
            origSlot->store(nullptr, std::memory_order_release);
            if (originalOut != nullptr) {
                *originalOut = nullptr;
            }
            result = MapTitanoxError(txErr);
            goto done;
        }

        if (orig != nullptr) {
            void* const signedOrig = SX_SIGN_PAC_FN(orig);
            origSlot->store(signedOrig, std::memory_order_release);
            if (originalOut != nullptr) {
                *originalOut = signedOrig;
            }
        }
        result = Status::Ok;

    #else
        #if SX_IOS_USE_SUBSTRATE
        auto msHook = ResolveSubstrate();
        if (msHook == nullptr) {
            pendingLog.kind = PendingLog::Kind::Error;
            std::snprintf(pendingLog.text, sizeof(pendingLog.text),
                          "MSHookFunction symbol not found (Substrate/ElleKit unavailable)");
            result = Status::BackendFailed;
            goto done;
        }

        HookEntry entry;
        entry.name           = key;
        entry.target         = target;
        entry.detour         = detour;
        entry.originalSlot   = origSlot;
        entry.quiescenceSlot = qSlot;
        entry.engine               = engine;
        entry.enabled              = true;
        entry.usesGlobalQuiescence = usesGlobalQuiescence;

        state.hooks.emplace(key, std::move(entry));

        void* orig = nullptr;
        msHook(target, detour, &orig);
        origSlot->store(orig, std::memory_order_release);
        if (originalOut != nullptr) {
            *originalOut = orig;
        }
        result = Status::Ok;
        #else
        HookEntry entry;
        entry.name           = key;
        entry.target         = target;
        entry.detour         = detour;
        entry.originalSlot   = origSlot;
        entry.quiescenceSlot = qSlot;
        entry.engine               = engine;
        entry.enabled              = true;
        entry.usesGlobalQuiescence = usesGlobalQuiescence;

        auto [it, inserted] = state.hooks.emplace(key, std::move(entry));
        (void)inserted;

        void* orig = nullptr;
        if (DobbyHook(target, detour, &orig) != 0) {
            pendingLog.kind = PendingLog::Kind::Error;
            std::snprintf(pendingLog.text, sizeof(pendingLog.text),
                          "DobbyHook(%p) failed", target);
            state.hooks.erase(it);
            result = Status::BackendFailed;
            goto done;
        }

        origSlot->store(orig, std::memory_order_release);
        if (originalOut != nullptr) {
            *originalOut = orig;
        }
        result = Status::Ok;
        #endif
    #endif
#else
        (void)origSlot;
        (void)qSlot;
        (void)originalOut;
        result = Status::Unsupported;
#endif
    }

done:
    pendingLog.Flush();
    return result;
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
    PendingLog phase1Log{};

    {
        std::lock_guard<std::mutex> lock(state.mutex);
        waitSlots.reserve(state.hooks.size());
        ownedKeys.reserve(state.hooks.size());

        // Phase 1 (all platforms): disable active hooks so no new callers enter
        // detours while keeping entries tracked (and MinHook/Titanox originalSlot
        // valid) until quiescence completes.
        for (auto& [key, entry] : state.hooks) {
            if (entry.quiescenceSlot) {
                waitSlots.push_back(entry.quiescenceSlot);
            }
            if (!entry.removing) {
                entry.removing = true;
                if (entry.enabled) {
                    const Status st = BackendDisable(entry, phase1Log);
                    if (st == Status::Ok) {
                        entry.enabled = false;
                    } else if (st != Status::Unsupported) {
                        lastError = st;
                    }
                }
                ownedKeys.push_back(key);
            }
        }
    }
    phase1Log.Flush();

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

    // Phase 3 (re-locked): finalize backend removal, clear original slots, and
    // erase entries whose removal succeeded (plus optional backend shutdown).
    PendingLog phase3Log{};
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        if (uninitializeBackend) {
            for (auto& [key, entry] : state.hooks) {
                const Status st = BackendRemove(entry, phase3Log);
                if (st != Status::Ok) {
                    lastError = st;
                }
            }
            state.hooks.clear();
        } else {
            for (const std::string& key : ownedKeys) {
                auto it = state.hooks.find(key);
                if (it != state.hooks.end()) {
                    const Status st = BackendRemove(it->second, phase3Log);
                    if (st == Status::Ok) {
                        state.hooks.erase(it);
                    } else {
                        it->second.removing = false;
                        lastError = st;
                    }
                }
            }
        }

        if (uninitializeBackend && state.initialized) {
#if SX_PLATFORM_WINDOWS
            (void)MH_Uninitialize();
#elif SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
            titanox_shutdown();
#endif
            state.initialized = false;
        }
    }
    phase3Log.Flush();

    return lastError;
#endif
}

} // namespace

namespace Detail {

uint64_t ArmOriginalCallToken(void* target) noexcept {
#if SX_ENABLE_HOOKS && SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
    if (target != nullptr) {
        return titanox_orig_arm_token(target);
    }
#else
    (void)target;
#endif
    return 0u;
}

void DisarmOriginalCallToken(uint64_t token) noexcept {
#if SX_ENABLE_HOOKS && SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
    if (token != 0u) {
        titanox_orig_disarm_token(token);
    }
#else
    (void)token;
#endif
}

bool ArmOriginalCall(void* target) noexcept {
#if SX_ENABLE_HOOKS && SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
    if (target != nullptr) {
        return titanox_orig_arm(target);
    }
#else
    (void)target;
#endif
    return false;
}

void DisarmOriginalCall(void* target) noexcept {
#if SX_ENABLE_HOOKS && SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
    if (target != nullptr) {
        titanox_orig_disarm(target);
    }
#else
    (void)target;
#endif
}

void* ResolveOriginalSlow(const OriginalSlot& slot) noexcept {
    if (!slot) {
        return nullptr;
    }
    SX_TRY {
        auto& state = GetState();
        std::lock_guard<std::mutex> lock(state.mutex);
        return slot->load(std::memory_order_acquire);
    } SX_CATCH_ALL {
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
    const int slots = titanox_hw_slots();
    return slots > 0 ? static_cast<size_t>(slots) : 0u;
#else
    return (std::numeric_limits<size_t>::max)();
#endif
}

size_t ActiveHookCount() noexcept {
#if !SX_ENABLE_HOOKS
    return 0u;
#else
    SX_TRY {
        auto& state = GetState();
        std::lock_guard<std::mutex> lock(state.mutex);
        size_t count = 0;
        for (const auto& [key, entry] : state.hooks) {
            if (entry.enabled && !entry.removing) {
                ++count;
            }
        }
        return count;
    } SX_CATCH_ALL {
        return 0u;
    }
#endif
}

Telemetry GetTelemetry() noexcept {
    Telemetry t{};
#if !SX_ENABLE_HOOKS
    return t;
#elif SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
    const int active   = titanox_active_hooks();
    const int activeHw = titanox_active_hw_hooks();
    t.activeHooks      = active > 0 ? static_cast<size_t>(active) : 0u;
    t.activeHwHooks    = activeHw > 0 ? static_cast<size_t>(activeHw) : 0u;
    t.maxHwHooks       = MaxHooks();

    const titanox_stats_t s = titanox_stats();
    t.exceptionsHandled     = s.exceptions_handled;
    t.strayBreakpoints      = s.stray_breakpoints;
    t.foreignBreakpoints    = s.foreign_breakpoints;
    t.lastForeignPc         = s.last_foreign_pc;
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
    PendingLog pendingLog{};
    Status     st = Status::Unsupported;
    {
        auto& state = GetState();
        std::lock_guard<std::mutex> lock(state.mutex);
        st = InitLocked(state, pendingLog);
    }
    pendingLog.Flush();
    return st;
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

    PendingLog pendingLog{};
    Status     st = Status::NotFound;
    {
        auto& state = GetState();
        std::lock_guard<std::mutex> lock(state.mutex);

        auto it = state.hooks.find(std::string(name));
        if (it == state.hooks.end() || it->second.removing) {
            return Status::NotFound;
        }
        if (it->second.enabled) {
            return Status::Ok;
        }

        st = BackendEnable(it->second, pendingLog);
        if (st == Status::Ok) {
            it->second.enabled = true;
        }
    }
    pendingLog.Flush();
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

    PendingLog pendingLog{};
    Status     st = Status::NotFound;
    {
        auto& state = GetState();
        std::lock_guard<std::mutex> lock(state.mutex);

        auto it = state.hooks.find(std::string(name));
        if (it == state.hooks.end() || it->second.removing) {
            return Status::NotFound;
        }
        if (!it->second.enabled) {
            return Status::Ok;
        }

        st = BackendDisable(it->second, pendingLog);
        if (st == Status::Ok) {
            it->second.enabled = false;
        }
    }
    pendingLog.Flush();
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
    bool       waitGlobal   = false;
    Status     phase1Status = Status::Ok;
    PendingLog phase1Log{};

    {
        std::lock_guard<std::mutex> lock(state.mutex);
        auto it = state.hooks.find(key);
        if (it == state.hooks.end() || it->second.removing) {
            return Status::NotFound;
        }

        it->second.removing = true;
        qSlot      = it->second.quiescenceSlot;
        waitGlobal = it->second.usesGlobalQuiescence;

        // Phase 1 (all platforms): disable the hook so no new callers enter the
        // detour while keeping the entry tracked (and originalSlot alive) until
        // in-flight detours finish draining below.
        if (it->second.enabled) {
            const Status dis = BackendDisable(it->second, phase1Log);
            if (dis == Status::Ok) {
                it->second.enabled = false;
            } else if (dis != Status::Unsupported) {
                phase1Status = dis;
            }
        }
    }
    phase1Log.Flush();

    // Phase 2 (unlocked): wait for in-flight detours on this hook (plus GlobalQuiescenceSlot
    // for raw Hook::Install hooks whose detours guard via GlobalQuiescenceSlot()) to quiesce.
    QuiescenceSlot* waitSlots[2]{};
    size_t          waitCount = 0u;
    if (qSlot) {
        waitSlots[waitCount++] = qSlot.get();
    }
    if (waitGlobal) {
        waitSlots[waitCount++] = &GlobalQuiescenceSlot();
    }
    if (waitCount > 0u && !WaitForQuiescenceBatch(waitSlots, waitCount, timeoutMs)) {
        SX_LOG_WARN(kLogTag, "Timed out (%u ms) waiting for hook '%s' to quiesce on Remove",
                    timeoutMs, key.c_str());
    }

    // Phase 3 (re-locked): finalize backend removal and erase ONLY on success.
    PendingLog phase3Log{};
    Status     finalStatus = phase1Status;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        auto it = state.hooks.find(key);
        if (it != state.hooks.end()) {
            const Status removeStatus = BackendRemove(it->second, phase3Log);
            if (removeStatus == Status::Ok) {
                state.hooks.erase(it);
                finalStatus = Status::Ok;
            } else {
                it->second.removing = false;
                finalStatus = removeStatus;
            }
        }
    }
    phase3Log.Flush();
    return finalStatus;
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
    // Intentionally keep returning originalSlot while `removing` is true during
    // Phase 2 quiescence so in-flight detours can finish invoking the original.
    if (it == state.hooks.end() || !it->second.originalSlot) {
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
