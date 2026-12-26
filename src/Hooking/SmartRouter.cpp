#include "../../include/SxIL2CPP/Hooking/SmartRouter.hpp"
#include "../../include/SxIL2CPP/API/Method.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/ICall.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

namespace Sx::Hook {

namespace {

constexpr std::string_view kLogTag = "SmartRouter";

#if SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
constexpr bool kIsNonJbIos = true;
#else
constexpr bool kIsNonJbIos = false;
#endif

std::atomic<size_t> g_tierICall{0u};
std::atomic<size_t> g_tierVTable{0u};
std::atomic<size_t> g_tierPageFault{0u};
std::atomic<size_t> g_tierHardware{0u};
std::atomic<size_t> g_tierInline{0u};
std::atomic<uint64_t> g_nextSmartHookSeq{1u};

std::atomic<size_t>* TierCounterFor(HookTier tier) noexcept {
    switch (tier) {
        case HookTier::ICall:     return &g_tierICall;
        case HookTier::VTable:    return &g_tierVTable;
        case HookTier::PageFault: return &g_tierPageFault;
        case HookTier::Hardware:  return &g_tierHardware;
        case HookTier::Inline:    return &g_tierInline;
        default:                  return nullptr;
    }
}

void IncrementTierCounter(HookTier tier) noexcept {
    if (auto* ctr = TierCounterFor(tier)) {
        ctr->fetch_add(1u, std::memory_order_relaxed);
    }
}

void DecrementTierCounter(HookTier tier) noexcept {
    if (auto* ctr = TierCounterFor(tier)) {
        size_t cur = ctr->load(std::memory_order_relaxed);
        while (cur > 0u && !ctr->compare_exchange_weak(cur, cur - 1u, std::memory_order_relaxed)) {
        }
    }
}

std::string MakeSmartHookName(const char* prefix, void* target) {
    char buf[96]{};
    const uint64_t seq = g_nextSmartHookSeq.fetch_add(1u, std::memory_order_relaxed);
    const unsigned long long addr = static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(target));
    std::snprintf(buf, sizeof(buf), "__sx_%s_%llx_%llu",
                  prefix, addr, static_cast<unsigned long long>(seq));
    return std::string(buf);
}

const char* BackendDisplayName(Backend b) noexcept {
    switch (b) {
        case Backend::MinHook:   return "MinHook";
        case Backend::Dobby:     return "Dobby";
        case Backend::Titanox:   return "Titanox";
        case Backend::Substrate: return "Substrate";
        default:                 return "None";
    }
}

// -----------------------------------------------------------------------------
// Canonical ICall Target Registry
// -----------------------------------------------------------------------------
// Prevents double-attaching InstallICall<Sig> on the same icall name from
// resolving stub1 via il2cpp_resolve_icall and chaining/UAFing a second HookHub
// slot. Always preserves the true pre-hook original icall function pointer!
struct CanonicalICallEntry {
    void* originalTarget = nullptr;
    void* currentDetour  = nullptr;
};

struct ICallRegistryState {
    std::mutex                                          mutex;
    std::unordered_map<std::string, CanonicalICallEntry> byName;
    bool                                                shutdownReg = false;
};

ICallRegistryState& GetICallRegistry() {
    static ICallRegistryState reg;
    return reg;
}

void ClearCanonicalICallRegistry() noexcept {
    SX_TRY {
        auto& reg = GetICallRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        reg.byName.clear();
    } SX_CATCH_ALL {
    }
}

void EnsureICallRegistryShutdownHookLocked(ICallRegistryState& reg) {
    if (!reg.shutdownReg) {
        Sx::RegisterShutdownHook(&ClearCanonicalICallRegistry);
        reg.shutdownReg = true;
    }
}

void* LookupOrResolveCanonicalICall(const std::string& nameStr) noexcept {
    SX_TRY {
        auto& reg = GetICallRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);
        if (auto it = reg.byName.find(nameStr); it != reg.byName.end() && it->second.originalTarget != nullptr) {
            return it->second.originalTarget;
        }
    } SX_CATCH_ALL {
    }
    return Sx::ResolveICallRaw(nameStr.c_str());
}

bool TryInstallICallTableRedirectLocked(const Exports&     ex,
                                        const std::string& nameStr,
                                        void*              knownOriginal,
                                        void*              detour,
                                        void*&             outCanonicalOriginal) {
    auto& reg = GetICallRegistry();
    std::lock_guard<std::mutex> lock(reg.mutex);
    EnsureICallRegistryShutdownHookLocked(reg);

    auto& entry = reg.byName[nameStr];
    if (entry.originalTarget == nullptr) {
        entry.originalTarget = (knownOriginal != nullptr) ? knownOriginal : Sx::ResolveICallRaw(nameStr.c_str());
    }
    outCanonicalOriginal = entry.originalTarget;
    if (entry.currentDetour != nullptr && entry.currentDetour != detour) {
        return false;
    }
    entry.currentDetour = detour;
    if (ex.il2cpp_add_internal_call != nullptr && detour != nullptr) {
        ex.il2cpp_add_internal_call(nameStr.c_str(), Detail::VoidToFnPtr<Il2CppMethodPointer>(detour));
    }
    return true;
}

void RemoveICallTableRedirectLocked(const Exports&     ex,
                                    const std::string& nameStr,
                                    void*              expectedDetour,
                                    void*              fallbackOriginal) noexcept {
    SX_TRY {
        auto& reg = GetICallRegistry();
        std::lock_guard<std::mutex> lock(reg.mutex);

        void* restoreTarget = fallbackOriginal;
        bool  shouldRestore = true;

        auto it = reg.byName.find(nameStr);
        if (it != reg.byName.end()) {
            if (it->second.originalTarget != nullptr) {
                restoreTarget = it->second.originalTarget;
            }
            if (expectedDetour != nullptr &&
                it->second.currentDetour != nullptr &&
                it->second.currentDetour != expectedDetour) {
                // A newer hook already owns the icall table entry; do not clobber it!
                shouldRestore = false;
            } else {
                reg.byName.erase(it);
            }
        }

        if (shouldRestore && ex.il2cpp_add_internal_call != nullptr && restoreTarget != nullptr) {
            ex.il2cpp_add_internal_call(nameStr.c_str(),
                                        Detail::VoidToFnPtr<Il2CppMethodPointer>(restoreTarget));
        }
    } SX_CATCH_ALL {
        if (ex.il2cpp_add_internal_call != nullptr && fallbackOriginal != nullptr) {
            ex.il2cpp_add_internal_call(nameStr.c_str(),
                                        Detail::VoidToFnPtr<Il2CppMethodPointer>(fallbackOriginal));
        }
    }
}

} // namespace

const char* HookTierName(HookTier tier) noexcept {
    switch (tier) {
        case HookTier::Auto:         return "Auto";
        case HookTier::ZeroSlotOnly: return "ZeroSlotOnly";
        case HookTier::ICall:        return "ICall";
        case HookTier::VTable:       return "VTable";
        case HookTier::PageFault:    return "PageFault";
        case HookTier::Hardware:     return "Hardware";
        case HookTier::Inline:       return "Inline";
        default:                     return "Unknown";
    }
}

// -----------------------------------------------------------------------------
// ICallHook Implementation
// -----------------------------------------------------------------------------
ICallHook::ICallHook(ICallHook&& other) noexcept
    : mode_(std::exchange(other.mode_, Mode::None))
    , activeTier_(std::exchange(other.activeTier_, HookTier::Auto))
    , lastStatus_(std::exchange(other.lastStatus_, Status::NotFound))
    , methodHook_(std::move(other.methodHook_))
    , icallName_(std::move(other.icallName_))
    , nativeHookName_(std::move(other.nativeHookName_))
    , target_(std::exchange(other.target_, nullptr))
    , original_(std::exchange(other.original_, nullptr))
    , installedDetour_(std::exchange(other.installedDetour_, nullptr))
    , origSlot_(std::move(other.origSlot_))
    , quiescenceSlot_(std::move(other.quiescenceSlot_))
    , installed_(std::exchange(other.installed_, false)) {}

ICallHook& ICallHook::operator=(ICallHook&& other) noexcept {
    if (this != &other) {
        Restore();
        mode_            = std::exchange(other.mode_, Mode::None);
        activeTier_      = std::exchange(other.activeTier_, HookTier::Auto);
        lastStatus_      = std::exchange(other.lastStatus_, Status::NotFound);
        methodHook_      = std::move(other.methodHook_);
        icallName_       = std::move(other.icallName_);
        nativeHookName_  = std::move(other.nativeHookName_);
        target_          = std::exchange(other.target_, nullptr);
        original_        = std::exchange(other.original_, nullptr);
        installedDetour_ = std::exchange(other.installedDetour_, nullptr);
        origSlot_        = std::move(other.origSlot_);
        quiescenceSlot_  = std::move(other.quiescenceSlot_);
        installed_       = std::exchange(other.installed_, false);
    }
    return *this;
}

bool ICallHook::Install(const MethodInfo* method, void* detour) noexcept {
    Restore();

    if (method == nullptr || detour == nullptr) {
        lastStatus_ = Status::InvalidArgument;
        return false;
    }

    // Pre-publish original pointer before swapping MethodInfo::methodPointer so
    // immediate concurrent calls inside detour see a valid original.
    void* preOrig = nullptr;
    (void)Platform::SafeMem::ReadNoFault(method, preOrig);
    mode_       = Mode::MethodInfo;
    activeTier_ = HookTier::ICall;
    target_     = preOrig;
    original_   = preOrig;

    if (!methodHook_.Install(method, detour)) {
        mode_       = Mode::None;
        activeTier_ = HookTier::Auto;
        target_     = nullptr;
        original_   = nullptr;
        lastStatus_ = Status::BackendFailed;
        return false;
    }

    target_     = methodHook_.OriginalPtr();
    original_   = methodHook_.OriginalPtr();
    lastStatus_ = Status::Ok;
    installed_  = true;
    return true;
}

bool ICallHook::Install(std::string_view icallName,
                        void*            detour,
                        EngineHint       fallbackEngine,
                        bool             zeroSlotOnly) {
    const bool allowICallTable = zeroSlotOnly || (fallbackEngine == EngineHint::Auto);
    return InstallWithOptions(icallName, detour, fallbackEngine, zeroSlotOnly, allowICallTable);
}

bool ICallHook::InstallWithOptions(std::string_view icallName,
                                   void*            detour,
                                   EngineHint       fallbackEngine,
                                   bool             zeroSlotOnly,
                                   bool             allowICallTable) {
    Restore();

    if (icallName.empty() || detour == nullptr) {
        lastStatus_ = Status::InvalidArgument;
        return false;
    }

    std::string nameStr(icallName);
    void* resolved = LookupOrResolveCanonicalICall(nameStr);
    if (resolved == nullptr) {
        SX_LOG_WARN(kLogTag, "ICallHook: il2cpp_resolve_icall('%s') returned null", nameStr.c_str());
        lastStatus_ = Status::NotFound;
        return false;
    }

    const Exports& ex = GetExports();
    const bool useICallTable =
        allowICallTable && (ex.il2cpp_add_internal_call != nullptr);

    if (useICallTable) {
        // Pre-publish original & metadata BEFORE swapping the icall table!
        mode_            = Mode::ICallTable;
        activeTier_      = HookTier::ICall;
        icallName_       = nameStr;
        target_          = resolved;
        original_        = resolved;
        installedDetour_ = detour;
        installed_       = true;

        void* canonicalOrig = resolved;
        if (!TryInstallICallTableRedirectLocked(ex, nameStr, resolved, detour, canonicalOrig)) {
            mode_            = Mode::None;
            activeTier_      = HookTier::Auto;
            icallName_.clear();
            target_          = nullptr;
            original_        = nullptr;
            installedDetour_ = nullptr;
            installed_       = false;
            lastStatus_      = Status::AlreadyHooked;
            return false;
        }
        target_     = canonicalOrig;
        original_   = canonicalOrig;
        lastStatus_ = Status::Ok;
        return true;
    }

    if (zeroSlotOnly) {
        if constexpr (kIsNonJbIos) {
            fallbackEngine = EngineHint::Page;
        } else {
            lastStatus_ = Status::Unsupported;
            return false;
        }
    }

    std::string hookName = MakeSmartHookName("icall", resolved);
    // Pre-publish slots & mode BEFORE activating the native hook so immediate
    // concurrent hits into detour can safely invoke CallOriginal<Fn>(...)!
    origSlot_       = std::make_shared<std::atomic<void*>>(nullptr);
    quiescenceSlot_ = std::make_shared<QuiescenceSlot>();
    mode_           = Mode::NativeHook;
    icallName_      = std::move(nameStr);
    nativeHookName_ = hookName;
    target_         = resolved;
    original_       = kIsNonJbIos ? SX_SIGN_PAC_FN(resolved) : nullptr;
    if constexpr (kIsNonJbIos) {
        activeTier_ = (fallbackEngine == EngineHint::Page) ? HookTier::PageFault : HookTier::Hardware;
    } else {
        activeTier_ = HookTier::Inline;
    }

    const Status st = Detail::InstallWithSlot(hookName, resolved, detour, origSlot_, quiescenceSlot_, fallbackEngine);
    lastStatus_ = st;
    if (st != Status::Ok) {
        mode_       = Mode::None;
        activeTier_ = HookTier::Auto;
        icallName_.clear();
        nativeHookName_.clear();
        target_   = nullptr;
        original_ = nullptr;
        origSlot_.reset();
        quiescenceSlot_.reset();
        return false;
    }

    original_  = origSlot_->load(std::memory_order_acquire);
    installed_ = true;
    return true;
}

void ICallHook::Restore() noexcept {
    if (!installed_) {
        return;
    }

    switch (mode_) {
        case Mode::MethodInfo:
            methodHook_.Restore();
            break;

        case Mode::ICallTable: {
            const Exports& ex = GetExports();
            if (!icallName_.empty()) {
                RemoveICallTableRedirectLocked(ex, icallName_, installedDetour_, original_);
            }
            break;
        }

        case Mode::NativeHook:
            if (!nativeHookName_.empty()) {
                (void)Hook::Remove(nativeHookName_);
            }
            break;

        case Mode::None:
        default:
            break;
    }

    mode_            = Mode::None;
    activeTier_      = HookTier::Auto;
    icallName_.clear();
    nativeHookName_.clear();
    target_          = nullptr;
    original_        = nullptr;
    installedDetour_ = nullptr;
    origSlot_.reset();
    quiescenceSlot_.reset();
    installed_       = false;
}

void* ICallHook::OriginalPtr() const noexcept {
    if (origSlot_) {
        void* p = origSlot_->load(std::memory_order_acquire);
        if (p == nullptr) {
            p = Hook::Detail::ResolveOriginalSlow(origSlot_);
        }
        if (p != nullptr) {
            return p;
        }
    }
    return original_;
}

// -----------------------------------------------------------------------------
// Detail Helpers & SmartHookState
// -----------------------------------------------------------------------------
namespace Detail {

struct BudgetToken {
    enum State : uint8_t {
        kInitial  = 0u,
        kAcquired = 1u,
        kReleased = 2u,
    };

    HookTier             tier = HookTier::Auto;
    std::atomic<uint8_t> state{kInitial};

    explicit BudgetToken(HookTier t) noexcept : tier(t) {}

    ~BudgetToken() noexcept {
        Release();
    }

    void AcquireWithTier(HookTier effectiveTier) noexcept {
        uint8_t expected = kInitial;
        if (state.compare_exchange_strong(expected, kAcquired, std::memory_order_acq_rel)) {
            tier = effectiveTier;
            IncrementTierCounter(tier);
        }
    }

    void Release() noexcept {
        const uint8_t prev = state.exchange(kReleased, std::memory_order_acq_rel);
        if (prev == kAcquired) {
            DecrementTierCounter(tier);
        }
    }
};

struct DetachTokenHolder {
    std::shared_ptr<BudgetToken> token;
};

struct VTableBackingCtx {
    Il2CppClass*      klass               = nullptr;
    const MethodInfo* method              = nullptr;
    bool              propagateSubclasses = true;
    VTableHook        hook{};
};

struct ICallBackingCtx {
    const MethodInfo* method     = nullptr;
    std::string       icallName;
    void*             origTarget = nullptr;
    ICallHook         hook{};
};

struct SmartHookState {
    enum class Kind : uint8_t {
        Empty      = 0,
        Hub        = 1,
        RawVTable  = 2,
        RawICall   = 3,
        RawNative  = 4,
    };

    std::atomic<Kind>                 kind{Kind::Empty};
    std::atomic<Status>               status{Status::NotFound};
    HookTier                          requestedTier   = HookTier::Auto;
    std::atomic<HookTier>             activeTier{HookTier::Auto};
    std::atomic<void*>                target{nullptr};
    std::atomic<void*>                prePublishedOrig{nullptr};
    const MethodInfo*                 methodInfo      = nullptr;
    bool                              isStatic        = false;
    uint32_t                          paramCount      = 0u;
    std::atomic<bool>                 needsTitanoxArm{false};

    std::shared_ptr<BudgetToken>      budgetToken;
    ChainHandle                       chainHandle{};
    std::atomic<std::atomic<void*>*>  earlyOrigAtom{nullptr};
    VTableHook                        vtableHook{};
    ICallHook                         icallHook{};
    std::string                       nativeHookName;
    OriginalSlot                      nativeOrigSlot;
    QuiescenceSlotPtr                 nativeQuiescenceSlot;

    ~SmartHookState() noexcept {
        Teardown();
    }

    void Teardown() noexcept {
        const Kind k = kind.exchange(Kind::Empty, std::memory_order_acq_rel);
        switch (k) {
            case Kind::Hub:
                earlyOrigAtom.store(nullptr, std::memory_order_release);
                chainHandle.Reset();
                break;

            case Kind::RawVTable:
                vtableHook.Restore();
                break;

            case Kind::RawICall:
                icallHook.Restore();
                break;

            case Kind::RawNative:
                if (!nativeHookName.empty()) {
                    (void)Hook::Remove(nativeHookName);
                    nativeHookName.clear();
                }
                nativeOrigSlot.reset();
                nativeQuiescenceSlot.reset();
                break;

            case Kind::Empty:
            default:
                break;
        }

        if (budgetToken) {
            budgetToken->Release();
        }
        prePublishedOrig.store(nullptr, std::memory_order_release);
    }
};

SmartMethodMeta InspectSmartMethod(const MethodInfo* method, Il2CppClass* klassOverride) noexcept {
    SmartMethodMeta meta{};
    if (method == nullptr) {
        return meta;
    }

    meta.method = method;

    void* rawPtr = nullptr;
    if (Platform::SafeMem::ReadNoFault(method, rawPtr)) {
        meta.methodPointer = rawPtr;
    }

    const Exports& ex = GetExports();
    if (ex.il2cpp_method_get_flags != nullptr) {
        uint32_t iflags = 0u;
        meta.flags     = ex.il2cpp_method_get_flags(method, &iflags);
        meta.implFlags = iflags;
    }

    meta.isInternalCall = (meta.implFlags & kMethodImplInternalCall) != 0u;
    meta.isVirtual      = (meta.flags & MethodAttr::Virtual) != 0u;

    if (ex.il2cpp_method_is_instance != nullptr) {
        meta.isStatic = !ex.il2cpp_method_is_instance(method);
    } else {
        meta.isStatic = (meta.flags & MethodAttr::Static) != 0u;
    }

    if (ex.il2cpp_method_get_param_count != nullptr) {
        meta.paramCount = ex.il2cpp_method_get_param_count(method);
    }

    if (klassOverride != nullptr) {
        meta.declaringClass = klassOverride;
    } else if (ex.il2cpp_method_get_declaring_type != nullptr) {
        meta.declaringClass = ex.il2cpp_method_get_declaring_type(method);
    } else if (ex.il2cpp_method_get_class != nullptr) {
        meta.declaringClass = ex.il2cpp_method_get_class(method);
    }

    if (meta.declaringClass != nullptr && ex.il2cpp_class_is_interface != nullptr) {
        meta.isInterface = ex.il2cpp_class_is_interface(meta.declaringClass);
    }

    return meta;
}

SmartMethodMeta InspectSmartMethodObj(const Sx::Method& method) noexcept {
    return InspectSmartMethod(method.Raw(), nullptr);
}

void* ResolveICallTargetRaw(std::string_view icallName) noexcept {
    if (icallName.empty()) {
        return nullptr;
    }
    SX_TRY {
        std::string tmp(icallName);
        return Sx::ResolveICallRaw(tmp.c_str());
    } SX_CATCH_ALL {
        return nullptr;
    }
}

void* ResolveCanonicalICallTarget(std::string_view icallName) noexcept {
    if (icallName.empty()) {
        return nullptr;
    }
    SX_TRY {
        std::string tmp(icallName);
        return LookupOrResolveCanonicalICall(tmp);
    } SX_CATCH_ALL {
        return nullptr;
    }
}

bool HasAddInternalCallExport() noexcept {
    return GetExports().il2cpp_add_internal_call != nullptr;
}

HookTier ResolveMethodTier(const SmartMethodMeta&  meta,
                           const SmartHookOptions& opts,
                           Status&                 outStatus) noexcept {
    outStatus = Status::Ok;

    if (meta.method == nullptr) {
        outStatus = Status::InvalidArgument;
        return HookTier::Auto;
    }

    switch (opts.tier) {
        case HookTier::Auto:
            // 1. Virtual / Interface -> VTableHook with inherited-slot propagation (0 HW slots, 0 .text patches!).
            //    NEVER silently route non-virtual AOT methods (including non-virtual [MethodImpl(InternalCall)]
            //    thunks whose AOT C# callers emit direct BL/CALL instructions bypassing MethodInfo::methodPointer)
            //    to pointer-only swaps when native hooking is enabled!
            if (meta.isVirtual || meta.isInterface) {
                return HookTier::VTable;
            }
#if !SX_ENABLE_HOOKS
            if (meta.isInternalCall) {
                return HookTier::ICall;
            }
#endif
            // 2. Non-JB iOS Cold / OneShot -> Titanox NX Page engine (0 HW slots!).
            if constexpr (kIsNonJbIos) {
                if (opts.freq == HookFreq::Cold || opts.freq == HookFreq::OneShot) {
                    return HookTier::PageFault;
                }
                return HookTier::Hardware;
            } else {
                // 3. Hot / Normal native fallback (MinHook on Windows, Dobby on Linux/Android/JB-iOS).
                return HookTier::Inline;
            }

        case HookTier::ZeroSlotOnly:
            if (meta.isInternalCall) {
                return HookTier::ICall;
            }
            if (meta.isVirtual || meta.isInterface) {
                return HookTier::VTable;
            }
            if constexpr (kIsNonJbIos) {
                return HookTier::PageFault;
            } else {
                outStatus = Status::Unsupported;
                return HookTier::Auto;
            }

        case HookTier::ICall:
            return HookTier::ICall;

        case HookTier::VTable:
            // Explicitly permitted even on non-virtual verified il2cpp_runtime_invoke
            // Unity messages (e.g., MonoBehaviour.Update / Start / ExecuteTasks).
            return HookTier::VTable;

        case HookTier::PageFault:
            if constexpr (kIsNonJbIos) {
                return HookTier::PageFault;
            } else {
                outStatus = Status::Unsupported;
                return HookTier::Auto;
            }

        case HookTier::Hardware:
            if constexpr (kIsNonJbIos) {
                return HookTier::Hardware;
            } else {
                outStatus = Status::Unsupported;
                return HookTier::Auto;
            }

        case HookTier::Inline:
            if constexpr (!kIsNonJbIos) {
                return HookTier::Inline;
            } else {
                outStatus = Status::Unsupported;
                return HookTier::Auto;
            }

        default:
            outStatus = Status::InvalidArgument;
            return HookTier::Auto;
    }
}

HookTier ResolveRawTier(const SmartHookOptions& opts, Status& outStatus) noexcept {
    outStatus = Status::Ok;

    switch (opts.tier) {
        case HookTier::Auto:
            if constexpr (kIsNonJbIos) {
                if (opts.freq == HookFreq::Cold || opts.freq == HookFreq::OneShot) {
                    return HookTier::PageFault;
                }
                return HookTier::Hardware;
            } else {
                return HookTier::Inline;
            }

        case HookTier::ZeroSlotOnly:
            if constexpr (kIsNonJbIos) {
                return HookTier::PageFault;
            } else {
                outStatus = Status::Unsupported;
                return HookTier::Auto;
            }

        case HookTier::PageFault:
            if constexpr (kIsNonJbIos) {
                return HookTier::PageFault;
            } else {
                outStatus = Status::Unsupported;
                return HookTier::Auto;
            }

        case HookTier::Hardware:
            if constexpr (kIsNonJbIos) {
                return HookTier::Hardware;
            } else {
                outStatus = Status::Unsupported;
                return HookTier::Auto;
            }

        case HookTier::Inline:
            if constexpr (!kIsNonJbIos) {
                return HookTier::Inline;
            } else {
                outStatus = Status::Unsupported;
                return HookTier::Auto;
            }

        case HookTier::ICall:
        case HookTier::VTable:
        default:
            outStatus = Status::InvalidArgument;
            return HookTier::Auto;
    }
}

VTableBackingCtx* CreateVTableBackingCtx(Il2CppClass*      klass,
                                         const MethodInfo* method,
                                         bool              propagateSubclasses) {
    auto* ctx = new VTableBackingCtx();
    ctx->klass               = klass;
    ctx->method              = method;
    ctx->propagateSubclasses = propagateSubclasses;
    return ctx;
}

void DestroyVTableBackingCtx(VTableBackingCtx* ctx) noexcept {
    delete ctx;
}

bool InstallVTableBacking(void* rawCtx, void* stubDetour, void** originalOut) noexcept {
    auto* ctx = static_cast<VTableBackingCtx*>(rawCtx);
    if (ctx == nullptr || ctx->method == nullptr || stubDetour == nullptr) {
        return false;
    }
    const bool ok = (ctx->klass != nullptr)
                        ? ctx->hook.Install(ctx->klass, ctx->method, stubDetour, ctx->propagateSubclasses)
                        : ctx->hook.Install(ctx->method, stubDetour);
    if (!ok) {
        return false;
    }
    if (originalOut != nullptr) {
        *originalOut = ctx->hook.OriginalPtr();
    }
    return true;
}

void RemoveVTableBacking(void* rawCtx) noexcept {
    auto* ctx = static_cast<VTableBackingCtx*>(rawCtx);
    if (ctx != nullptr) {
        ctx->hook.Restore();
        delete ctx;
    }
}

ICallBackingCtx* CreateICallMethodBackingCtx(const MethodInfo* method) {
    auto* ctx = new ICallBackingCtx();
    ctx->method = method;
    return ctx;
}

ICallBackingCtx* CreateICallTableBackingCtx(std::string_view icallName, void* origTarget) {
    auto* ctx = new ICallBackingCtx();
    ctx->icallName.assign(icallName.data(), icallName.size());
    ctx->origTarget = origTarget;
    return ctx;
}

void DestroyICallBackingCtx(ICallBackingCtx* ctx) noexcept {
    delete ctx;
}

bool InstallICallBacking(void* rawCtx, void* stubDetour, void** originalOut) noexcept {
    auto* ctx = static_cast<ICallBackingCtx*>(rawCtx);
    if (ctx == nullptr || stubDetour == nullptr) {
        return false;
    }
    bool ok = false;
    if (ctx->method != nullptr) {
        ok = ctx->hook.Install(ctx->method, stubDetour);
    } else if (!ctx->icallName.empty()) {
        SX_TRY {
            ok = ctx->hook.Install(ctx->icallName, stubDetour, EngineHint::Auto, true);
        } SX_CATCH_ALL {
            ok = false;
        }
    }
    if (!ok) {
        return false;
    }
    if (originalOut != nullptr) {
        *originalOut = ctx->hook.OriginalPtr();
    }
    return true;
}

void RemoveICallBacking(void* rawCtx) noexcept {
    auto* ctx = static_cast<ICallBackingCtx*>(rawCtx);
    if (ctx != nullptr) {
        ctx->hook.Restore();
        delete ctx;
    }
}

std::shared_ptr<BudgetToken> CreateBudgetToken(HookTier tier) {
    return std::make_shared<BudgetToken>(tier);
}

void ActivateBudgetToken(const std::shared_ptr<BudgetToken>& token, HookTier effectiveTier) noexcept {
    if (token) {
        token->AcquireWithTier(effectiveTier);
    }
}

DetachTokenHolder* CreateDetachTokenHolder(const std::shared_ptr<BudgetToken>& token) {
    auto* holder = new DetachTokenHolder();
    holder->token = token;
    return holder;
}

void DestroyDetachTokenHolder(DetachTokenHolder* holder) noexcept {
    if (holder != nullptr) {
        if (holder->token) {
            holder->token->Release();
        }
        delete holder;
    }
}

void OnHubTargetTeardown(void* holderCtx) noexcept {
    auto* holder = static_cast<DetachTokenHolder*>(holderCtx);
    if (holder != nullptr) {
        if (holder->token) {
            holder->token->Release();
        }
        delete holder;
    }
}

std::shared_ptr<SmartHookState> PrepareHubSmartState(
    HookTier          requestedTier,
    HookTier          activeTier,
    void*             target,
    const MethodInfo* methodInfo,
    bool              isStatic,
    uint32_t          paramCount,
    bool              needsTitanoxArm,
    void*             prePublishedOrig) {
    auto st = std::make_shared<SmartHookState>();
    st->kind.store(SmartHookState::Kind::Hub, std::memory_order_release);
    st->status.store(Status::Ok, std::memory_order_release);
    st->requestedTier = requestedTier;
    st->activeTier.store(activeTier, std::memory_order_release);
    st->target.store(target, std::memory_order_release);
    st->prePublishedOrig.store(prePublishedOrig, std::memory_order_release);
    st->methodInfo = methodInfo;
    st->isStatic   = isStatic;
    st->paramCount = paramCount;
    st->needsTitanoxArm.store(needsTitanoxArm, std::memory_order_release);
    return st;
}

std::atomic<std::atomic<void*>*>* GetSmartStateEarlyOrigSlotPtr(SmartHookState* state) noexcept {
    return state != nullptr ? &state->earlyOrigAtom : nullptr;
}

void FinalizeHubSmartState(const std::shared_ptr<SmartHookState>& state,
                           ChainHandle                            chain,
                           HookTier                               effectiveTier,
                           bool                                   effectiveNeedsTitanoxArm) noexcept {
    if (!state) {
        return;
    }
    state->activeTier.store(effectiveTier, std::memory_order_release);
    state->needsTitanoxArm.store(effectiveNeedsTitanoxArm, std::memory_order_release);
    if (void* orig = chain.OriginalRaw(); orig != nullptr) {
        state->prePublishedOrig.store(orig, std::memory_order_release);
        if (state->target.load(std::memory_order_acquire) == nullptr) {
            state->target.store(orig, std::memory_order_release);
        }
    }
    state->chainHandle = std::move(chain);
}

std::shared_ptr<SmartHookState> MakeFailedSmartState(Status stCode, HookTier requestedTier) {
    auto st = std::make_shared<SmartHookState>();
    st->kind.store(SmartHookState::Kind::Empty, std::memory_order_release);
    st->status.store(stCode, std::memory_order_release);
    st->requestedTier = requestedTier;
    st->activeTier.store(HookTier::Auto, std::memory_order_release);
    return st;
}

void ResetSmartState(std::shared_ptr<SmartHookState>& state) noexcept {
    if (state) {
        state->Teardown();
        state.reset();
    }
}

bool IsSmartStateActive(const SmartHookState* state) noexcept {
    if (state == nullptr) {
        return false;
    }
    const SmartHookState::Kind k = state->kind.load(std::memory_order_acquire);
    if (k == SmartHookState::Kind::Empty) {
        return false;
    }
    if (k == SmartHookState::Kind::Hub) {
        return state->chainHandle.IsActive();
    }
    return true;
}

Status GetSmartStateStatus(const SmartHookState* state) noexcept {
    return state != nullptr ? state->status.load(std::memory_order_acquire) : Status::NotFound;
}

HookTier GetSmartStateActiveTier(const SmartHookState* state) noexcept {
    return state != nullptr ? state->activeTier.load(std::memory_order_acquire) : HookTier::Auto;
}

HookTier GetSmartStateRequestedTier(const SmartHookState* state) noexcept {
    return state != nullptr ? state->requestedTier : HookTier::Auto;
}

void* GetSmartStateTarget(const SmartHookState* state) noexcept {
    return state != nullptr ? state->target.load(std::memory_order_acquire) : nullptr;
}

void* GetSmartStateOriginalRaw(const SmartHookState* state) noexcept {
    if (state == nullptr) {
        return nullptr;
    }
    switch (state->kind.load(std::memory_order_acquire)) {
        case SmartHookState::Kind::Hub: {
            if (void* p = state->chainHandle.OriginalRaw(); p != nullptr) {
                return p;
            }
            if (auto* early = state->earlyOrigAtom.load(std::memory_order_acquire); early != nullptr) {
                if (void* p = early->load(std::memory_order_acquire); p != nullptr) {
                    return p;
                }
            }
            if (OriginalSlot slotRef = state->chainHandle.OriginalSlotRef()) {
                if (void* p = Hook::Detail::ResolveOriginalSlow(slotRef); p != nullptr) {
                    return p;
                }
            }
            return state->prePublishedOrig.load(std::memory_order_acquire);
        }
        case SmartHookState::Kind::RawVTable: {
            if (void* p = state->vtableHook.OriginalPtr(); p != nullptr) {
                return p;
            }
            return state->prePublishedOrig.load(std::memory_order_acquire);
        }
        case SmartHookState::Kind::RawICall: {
            if (void* p = state->icallHook.OriginalPtr(); p != nullptr) {
                return p;
            }
            return state->prePublishedOrig.load(std::memory_order_acquire);
        }
        case SmartHookState::Kind::RawNative: {
            if (state->nativeOrigSlot) {
                if (void* p = state->nativeOrigSlot->load(std::memory_order_acquire); p != nullptr) {
                    return p;
                }
                if (void* p = Hook::Detail::ResolveOriginalSlow(state->nativeOrigSlot); p != nullptr) {
                    return p;
                }
            }
            return state->prePublishedOrig.load(std::memory_order_acquire);
        }
        case SmartHookState::Kind::Empty:
        default:
            return nullptr;
    }
}

const MethodInfo* GetSmartStateMethodInfo(const SmartHookState* state) noexcept {
    return state != nullptr ? state->methodInfo : nullptr;
}

bool GetSmartStateIsStatic(const SmartHookState* state) noexcept {
    return state != nullptr ? state->isStatic : false;
}

uint32_t GetSmartStateParamCount(const SmartHookState* state) noexcept {
    return state != nullptr ? state->paramCount : 0u;
}

bool GetSmartStateNeedsTitanoxArm(const SmartHookState* state) noexcept {
    return state != nullptr ? state->needsTitanoxArm.load(std::memory_order_acquire) : false;
}

} // namespace Detail

// -----------------------------------------------------------------------------
// SmartHookHandle In-Place Raw Installation (Race-Free Pre-Publication)
// -----------------------------------------------------------------------------
Status SmartHookHandle::InstallMethod(const Sx::Method&       method,
                                      void*                   detour,
                                      const SmartHookOptions& opts) {
    return InstallMethod(nullptr, method.Raw(), detour, opts);
}

Status SmartHookHandle::InstallMethod(const MethodInfo*       method,
                                      void*                   detour,
                                      const SmartHookOptions& opts) {
    return InstallMethod(nullptr, method, detour, opts);
}

Status SmartHookHandle::InstallMethod(Il2CppClass*            klass,
                                      const MethodInfo*       method,
                                      void*                   detour,
                                      const SmartHookOptions& opts) {
    Reset();

    if (method == nullptr || detour == nullptr) {
        state_ = Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier);
        return Status::InvalidArgument;
    }

    const Detail::SmartMethodMeta meta = Detail::InspectSmartMethod(method, klass);
    Status resolveStatus = Status::Ok;
    const HookTier activeTier = Detail::ResolveMethodTier(meta, opts, resolveStatus);
    if (resolveStatus != Status::Ok) {
        state_ = Detail::MakeFailedSmartState(resolveStatus, opts.tier);
        return resolveStatus;
    }

    if (activeTier == HookTier::ICall) {
        auto st = std::make_shared<Detail::SmartHookState>();
        st->kind.store(Detail::SmartHookState::Kind::RawICall, std::memory_order_release);
        st->status.store(Status::Ok, std::memory_order_release);
        st->requestedTier = opts.tier;
        st->activeTier.store(HookTier::ICall, std::memory_order_release);
        st->target.store(meta.methodPointer, std::memory_order_release);
        st->prePublishedOrig.store(meta.methodPointer, std::memory_order_release);
        st->methodInfo = meta.method;
        st->isStatic   = meta.isStatic;
        st->paramCount = meta.paramCount;
        state_         = st; // Pre-publish BEFORE activating hook!

        if (!st->icallHook.Install(meta.method, detour)) {
            const Status err = st->icallHook.LastStatus() != Status::Ok
                                   ? st->icallHook.LastStatus()
                                   : Status::BackendFailed;
            state_ = Detail::MakeFailedSmartState(err, opts.tier);
            return err;
        }
        st->target.store(st->icallHook.OriginalPtr(), std::memory_order_release);
        st->prePublishedOrig.store(st->icallHook.OriginalPtr(), std::memory_order_release);
        st->budgetToken = Detail::CreateBudgetToken(HookTier::ICall);
        st->budgetToken->AcquireWithTier(HookTier::ICall);
        return Status::Ok;
    }

    if (activeTier == HookTier::VTable) {
        auto st = std::make_shared<Detail::SmartHookState>();
        st->kind.store(Detail::SmartHookState::Kind::RawVTable, std::memory_order_release);
        st->status.store(Status::Ok, std::memory_order_release);
        st->requestedTier = opts.tier;
        st->activeTier.store(HookTier::VTable, std::memory_order_release);
        st->target.store(meta.methodPointer, std::memory_order_release);
        st->prePublishedOrig.store(meta.methodPointer, std::memory_order_release);
        st->methodInfo = meta.method;
        st->isStatic   = meta.isStatic;
        st->paramCount = meta.paramCount;
        state_         = st; // Pre-publish BEFORE activating hook!

        const bool ok = (meta.declaringClass != nullptr)
                            ? st->vtableHook.Install(meta.declaringClass, meta.method, detour, opts.propagateSubclasses)
                            : st->vtableHook.Install(meta.method, detour);
        if (!ok) {
            state_ = Detail::MakeFailedSmartState(Status::BackendFailed, opts.tier);
            return Status::BackendFailed;
        }
        st->target.store(st->vtableHook.OriginalPtr(), std::memory_order_release);
        st->prePublishedOrig.store(st->vtableHook.OriginalPtr(), std::memory_order_release);
        st->budgetToken = Detail::CreateBudgetToken(HookTier::VTable);
        st->budgetToken->AcquireWithTier(HookTier::VTable);
        return Status::Ok;
    }

    // Native tier (PageFault / Hardware / Inline)
    if (meta.methodPointer == nullptr) {
        state_ = Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier);
        return Status::InvalidArgument;
    }

    EngineHint engine = EngineHint::Auto;
    if (activeTier == HookTier::PageFault) {
        engine = EngineHint::Page;
    } else if (activeTier == HookTier::Hardware) {
        engine = EngineHint::Hardware;
    }

    const bool needsArm = kIsNonJbIos &&
                          (activeTier == HookTier::Hardware || activeTier == HookTier::PageFault);

    auto st = std::make_shared<Detail::SmartHookState>();
    st->nativeHookName       = MakeSmartHookName("smart", meta.methodPointer);
    st->nativeOrigSlot       = std::make_shared<std::atomic<void*>>(nullptr);
    st->nativeQuiescenceSlot = std::make_shared<QuiescenceSlot>();
    st->kind.store(Detail::SmartHookState::Kind::RawNative, std::memory_order_release);
    st->status.store(Status::Ok, std::memory_order_release);
    st->requestedTier = opts.tier;
    st->activeTier.store(activeTier, std::memory_order_release);
    st->target.store(meta.methodPointer, std::memory_order_release);
    st->prePublishedOrig.store(needsArm ? SX_SIGN_PAC_FN(meta.methodPointer) : nullptr,
                               std::memory_order_release);
    st->methodInfo = meta.method;
    st->isStatic   = meta.isStatic;
    st->paramCount = meta.paramCount;
    st->needsTitanoxArm.store(needsArm, std::memory_order_release);
    state_ = st; // Pre-publish BEFORE activating hook!

    const Status installSt = Detail::InstallWithSlot(
        st->nativeHookName, meta.methodPointer, detour, st->nativeOrigSlot, st->nativeQuiescenceSlot, engine);
    if (installSt != Status::Ok) {
        st->kind.store(Detail::SmartHookState::Kind::Empty, std::memory_order_release);
        state_ = Detail::MakeFailedSmartState(installSt, opts.tier);
        return installSt;
    }

    if (void* orig = st->nativeOrigSlot->load(std::memory_order_acquire); orig != nullptr) {
        st->prePublishedOrig.store(orig, std::memory_order_release);
    }
    st->budgetToken = Detail::CreateBudgetToken(activeTier);
    st->budgetToken->AcquireWithTier(activeTier);
    return Status::Ok;
}

Status SmartHookHandle::InstallICall(std::string_view        icallName,
                                     void*                   detour,
                                     const SmartHookOptions& opts) {
    Reset();

    if (icallName.empty() || detour == nullptr) {
        state_ = Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier);
        return Status::InvalidArgument;
    }

    if (opts.tier == HookTier::VTable) {
        state_ = Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier);
        return Status::InvalidArgument;
    }

    void* resolved = Detail::ResolveCanonicalICallTarget(icallName);
    if (resolved == nullptr) {
        state_ = Detail::MakeFailedSmartState(Status::NotFound, opts.tier);
        return Status::NotFound;
    }

    // Strict cross-platform tier validation matching templated InstallICall<Sig>:
    //   - Auto / ZeroSlotOnly / ICall try 0-slot il2cpp_add_internal_call FIRST!
    //   - ICall without il2cpp_add_internal_call -> Status::Unsupported (no silent fallback)
    //   - Inline on Non-JB iOS -> Status::Unsupported
    //   - PageFault / Hardware on non-iOS -> Status::Unsupported
    const bool hasAddICall = Detail::HasAddInternalCallExport();
    bool       useICallTable = false;
    bool       zeroSlotOnly  = false;
    EngineHint engine        = EngineHint::Auto;

    switch (opts.tier) {
        case HookTier::Auto:
            if (hasAddICall) {
                useICallTable = true;
                zeroSlotOnly  = true;
            } else if constexpr (kIsNonJbIos) {
                engine = (opts.freq == HookFreq::Cold || opts.freq == HookFreq::OneShot)
                             ? EngineHint::Page
                             : EngineHint::Hardware;
            } else {
                engine = EngineHint::Auto;
            }
            break;

        case HookTier::ZeroSlotOnly:
            if (hasAddICall) {
                useICallTable = true;
                zeroSlotOnly  = true;
            } else if constexpr (kIsNonJbIos) {
                zeroSlotOnly = true;
                engine       = EngineHint::Page;
            } else {
                state_ = Detail::MakeFailedSmartState(Status::Unsupported, opts.tier);
                return Status::Unsupported;
            }
            break;

        case HookTier::ICall:
            if (!hasAddICall) {
                state_ = Detail::MakeFailedSmartState(Status::Unsupported, opts.tier);
                return Status::Unsupported;
            }
            useICallTable = true;
            zeroSlotOnly  = true;
            break;

        case HookTier::PageFault:
            if constexpr (!kIsNonJbIos) {
                state_ = Detail::MakeFailedSmartState(Status::Unsupported, opts.tier);
                return Status::Unsupported;
            } else {
                engine = EngineHint::Page;
                break;
            }

        case HookTier::Hardware:
            if constexpr (!kIsNonJbIos) {
                state_ = Detail::MakeFailedSmartState(Status::Unsupported, opts.tier);
                return Status::Unsupported;
            } else {
                engine = EngineHint::Hardware;
                break;
            }

        case HookTier::Inline:
            if constexpr (kIsNonJbIos) {
                state_ = Detail::MakeFailedSmartState(Status::Unsupported, opts.tier);
                return Status::Unsupported;
            } else {
                engine = EngineHint::Auto;
                break;
            }

        default:
            state_ = Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier);
            return Status::InvalidArgument;
    }

    const HookTier predictedTier =
        useICallTable ? HookTier::ICall
                      : (kIsNonJbIos ? (engine == EngineHint::Page ? HookTier::PageFault : HookTier::Hardware)
                                     : HookTier::Inline);
    const bool predictedNeedsArm =
        kIsNonJbIos && (predictedTier == HookTier::Hardware || predictedTier == HookTier::PageFault);

    auto st = std::make_shared<Detail::SmartHookState>();
    st->kind.store(Detail::SmartHookState::Kind::RawICall, std::memory_order_release);
    st->status.store(Status::Ok, std::memory_order_release);
    st->requestedTier = opts.tier;
    st->activeTier.store(predictedTier, std::memory_order_release);
    st->target.store(resolved, std::memory_order_release);
    st->prePublishedOrig.store(
        (useICallTable || predictedNeedsArm) ? SX_SIGN_PAC_FN(resolved) : nullptr,
        std::memory_order_release);
    st->needsTitanoxArm.store(predictedNeedsArm, std::memory_order_release);
    state_ = st; // Pre-publish BEFORE activating hook!

    if (!st->icallHook.InstallWithOptions(icallName, detour, engine, zeroSlotOnly, useICallTable)) {
        const Status err = st->icallHook.LastStatus() != Status::Ok
                               ? st->icallHook.LastStatus()
                               : (zeroSlotOnly ? Status::Unsupported : Status::BackendFailed);
        st->kind.store(Detail::SmartHookState::Kind::Empty, std::memory_order_release);
        state_ = Detail::MakeFailedSmartState(err, opts.tier);
        return err;
    }

    const HookTier activeTier = st->icallHook.ActiveTier();
    const bool     needsArm   = st->icallHook.NeedsTitanoxArm();
    st->activeTier.store(activeTier, std::memory_order_release);
    st->target.store(st->icallHook.Target(), std::memory_order_release);
    st->prePublishedOrig.store(st->icallHook.OriginalPtr(), std::memory_order_release);
    st->needsTitanoxArm.store(needsArm, std::memory_order_release);
    st->budgetToken = Detail::CreateBudgetToken(activeTier);
    st->budgetToken->AcquireWithTier(activeTier);
    return Status::Ok;
}

Status SmartHookHandle::Install(void*                   target,
                                void*                   detour,
                                const SmartHookOptions& opts) {
    Reset();

    if (target == nullptr || detour == nullptr) {
        state_ = Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier);
        return Status::InvalidArgument;
    }

    Status resolveStatus = Status::Ok;
    const HookTier activeTier = Detail::ResolveRawTier(opts, resolveStatus);
    if (resolveStatus != Status::Ok) {
        state_ = Detail::MakeFailedSmartState(resolveStatus, opts.tier);
        return resolveStatus;
    }

    EngineHint engine = EngineHint::Auto;
    if (activeTier == HookTier::PageFault) {
        engine = EngineHint::Page;
    } else if (activeTier == HookTier::Hardware) {
        engine = EngineHint::Hardware;
    }

    const bool needsArm = kIsNonJbIos &&
                          (activeTier == HookTier::Hardware || activeTier == HookTier::PageFault);

    auto st = std::make_shared<Detail::SmartHookState>();
    st->nativeHookName       = MakeSmartHookName("raw", target);
    st->nativeOrigSlot       = std::make_shared<std::atomic<void*>>(nullptr);
    st->nativeQuiescenceSlot = std::make_shared<QuiescenceSlot>();
    st->kind.store(Detail::SmartHookState::Kind::RawNative, std::memory_order_release);
    st->status.store(Status::Ok, std::memory_order_release);
    st->requestedTier = opts.tier;
    st->activeTier.store(activeTier, std::memory_order_release);
    st->target.store(target, std::memory_order_release);
    st->prePublishedOrig.store(needsArm ? SX_SIGN_PAC_FN(target) : nullptr,
                               std::memory_order_release);
    st->needsTitanoxArm.store(needsArm, std::memory_order_release);
    state_ = st; // Pre-publish BEFORE activating hook!

    const Status installSt = Detail::InstallWithSlot(
        st->nativeHookName, target, detour, st->nativeOrigSlot, st->nativeQuiescenceSlot, engine);
    if (installSt != Status::Ok) {
        st->kind.store(Detail::SmartHookState::Kind::Empty, std::memory_order_release);
        state_ = Detail::MakeFailedSmartState(installSt, opts.tier);
        return installSt;
    }

    if (void* orig = st->nativeOrigSlot->load(std::memory_order_acquire); orig != nullptr) {
        st->prePublishedOrig.store(orig, std::memory_order_release);
    }
    st->budgetToken = Detail::CreateBudgetToken(activeTier);
    st->budgetToken->AcquireWithTier(activeTier);
    return Status::Ok;
}

// -----------------------------------------------------------------------------
// SmartRouter Public Methods
// -----------------------------------------------------------------------------
HookTier SmartRouter::ResolveTier(const Sx::Method& method, const SmartHookOptions& opts) noexcept {
    Status st = Status::Ok;
    return Detail::ResolveMethodTier(Detail::InspectSmartMethodObj(method), opts, st);
}

HookTier SmartRouter::ResolveTier(const MethodInfo* method, const SmartHookOptions& opts) noexcept {
    Status st = Status::Ok;
    return Detail::ResolveMethodTier(Detail::InspectSmartMethod(method), opts, st);
}

SmartHookHandle SmartRouter::HookMethod(const Sx::Method&       method,
                                        void*                   detour,
                                        const SmartHookOptions& opts) {
    SmartHookHandle h;
    (void)h.InstallMethod(method, detour, opts);
    return h;
}

SmartHookHandle SmartRouter::HookMethod(const MethodInfo*       method,
                                        void*                   detour,
                                        const SmartHookOptions& opts) {
    SmartHookHandle h;
    (void)h.InstallMethod(method, detour, opts);
    return h;
}

SmartHookHandle SmartRouter::HookMethod(Il2CppClass*            klass,
                                        const MethodInfo*       method,
                                        void*                   detour,
                                        const SmartHookOptions& opts) {
    SmartHookHandle h;
    (void)h.InstallMethod(klass, method, detour, opts);
    return h;
}

SmartHookHandle SmartRouter::InstallICall(std::string_view        icallName,
                                          void*                   detour,
                                          const SmartHookOptions& opts) {
    SmartHookHandle h;
    (void)h.InstallICall(icallName, detour, opts);
    return h;
}

SmartHookHandle SmartRouter::Install(void*                   target,
                                     void*                   detour,
                                     const SmartHookOptions& opts) {
    SmartHookHandle h;
    (void)h.Install(target, detour, opts);
    return h;
}

TierBudget SmartRouter::GetBudget() noexcept {
    TierBudget b{};
    b.activeICall     = g_tierICall.load(std::memory_order_relaxed);
    b.activeVTable    = g_tierVTable.load(std::memory_order_relaxed);
    b.activePageFault = g_tierPageFault.load(std::memory_order_relaxed);
    b.activeHardware  = g_tierHardware.load(std::memory_order_relaxed);
    b.activeInline    = g_tierInline.load(std::memory_order_relaxed);
    b.zeroSlotHooks   = b.activeICall + b.activeVTable + b.activePageFault;
    b.totalSmartHooks = b.zeroSlotHooks + b.activeHardware + b.activeInline;

    b.hubTargets      = HookHub::ActiveTargetCount();
    b.hubSubscribers  = HookHub::ActiveSubscriberCount();
    b.slotsSavedByHub = HookHub::SlotsSaved();

    const Telemetry tel = GetTelemetry();
    b.activeHwSlots     = tel.activeHwHooks;
    b.maxHwSlots        = tel.maxHwHooks;
    b.remainingHwSlots  = (b.maxHwSlots > b.activeHwSlots) ? (b.maxHwSlots - b.activeHwSlots) : 0u;
    return b;
}

std::string SmartRouter::BudgetSummary() {
    const TierBudget b = GetBudget();
    const size_t nativeHooks = b.activeHardware + b.activeInline;

    char buf[512]{};
    if (b.maxHwSlots > 0u) {
        std::snprintf(
            buf, sizeof(buf),
            "Sx::Hook::SmartRouter Budget Summary [Backend: %s]\n"
            "  Active SmartHooks : %zu (Zero-Slot: %zu, Native: %zu)\n"
            "  By Tier           : ICall=%zu, VTable=%zu, Page=%zu, HW=%zu, Inline=%zu\n"
            "  HookHub Sharing   : %zu target(s), %zu subscriber(s) (%zu slot(s) saved)\n"
            "  Titanox HW Slots  : %zu/%zu used (%zu remaining)",
            BackendDisplayName(ActiveBackend()),
            b.totalSmartHooks, b.zeroSlotHooks, nativeHooks,
            b.activeICall, b.activeVTable, b.activePageFault, b.activeHardware, b.activeInline,
            b.hubTargets, b.hubSubscribers, b.slotsSavedByHub,
            b.activeHwSlots, b.maxHwSlots, b.remainingHwSlots);
    } else {
        std::snprintf(
            buf, sizeof(buf),
            "Sx::Hook::SmartRouter Budget Summary [Backend: %s]\n"
            "  Active SmartHooks : %zu (Zero-Slot: %zu, Native: %zu)\n"
            "  By Tier           : ICall=%zu, VTable=%zu, Page=%zu, HW=%zu, Inline=%zu\n"
            "  HookHub Sharing   : %zu target(s), %zu subscriber(s) (%zu slot(s) saved)\n"
            "  Titanox HW Slots  : N/A (remaining: unlimited on %s)",
            BackendDisplayName(ActiveBackend()),
            b.totalSmartHooks, b.zeroSlotHooks, nativeHooks,
            b.activeICall, b.activeVTable, b.activePageFault, b.activeHardware, b.activeInline,
            b.hubTargets, b.hubSubscribers, b.slotsSavedByHub,
            BackendDisplayName(ActiveBackend()));
    }
    return std::string(buf);
}

} // namespace Sx::Hook
