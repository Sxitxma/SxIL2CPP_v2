#include "../../include/SxIL2CPP/Hooking/SmartRouter.hpp"
#include "../../include/SxIL2CPP/API/Method.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/ICall.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <atomic>
#include <cstdio>
#include <string>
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
    , methodHook_(std::move(other.methodHook_))
    , icallName_(std::move(other.icallName_))
    , nativeHookName_(std::move(other.nativeHookName_))
    , target_(std::exchange(other.target_, nullptr))
    , original_(std::exchange(other.original_, nullptr))
    , origSlot_(std::move(other.origSlot_))
    , installed_(std::exchange(other.installed_, false)) {}

ICallHook& ICallHook::operator=(ICallHook&& other) noexcept {
    if (this != &other) {
        Restore();
        mode_           = std::exchange(other.mode_, Mode::None);
        activeTier_     = std::exchange(other.activeTier_, HookTier::Auto);
        methodHook_     = std::move(other.methodHook_);
        icallName_      = std::move(other.icallName_);
        nativeHookName_ = std::move(other.nativeHookName_);
        target_         = std::exchange(other.target_, nullptr);
        original_       = std::exchange(other.original_, nullptr);
        origSlot_       = std::move(other.origSlot_);
        installed_      = std::exchange(other.installed_, false);
    }
    return *this;
}

bool ICallHook::Install(const MethodInfo* method, void* detour) noexcept {
    Restore();

    if (method == nullptr || detour == nullptr) {
        return false;
    }

    if (!methodHook_.Install(method, detour)) {
        return false;
    }

    mode_       = Mode::MethodInfo;
    activeTier_ = HookTier::ICall;
    target_     = methodHook_.OriginalPtr();
    original_   = methodHook_.OriginalPtr();
    installed_  = true;
    return true;
}

bool ICallHook::Install(std::string_view icallName,
                        void*            detour,
                        EngineHint       fallbackEngine,
                        bool             zeroSlotOnly) {
    Restore();

    if (icallName.empty() || detour == nullptr) {
        return false;
    }

    std::string nameStr(icallName);
    void* resolved = Sx::ResolveICallRaw(nameStr.c_str());
    if (resolved == nullptr) {
        SX_LOG_WARN(kLogTag, "ICallHook: il2cpp_resolve_icall('%s') returned null", nameStr.c_str());
        return false;
    }

    const Exports& ex = GetExports();
    if (zeroSlotOnly) {
        if (ex.il2cpp_add_internal_call != nullptr) {
            ex.il2cpp_add_internal_call(nameStr.c_str(), Detail::VoidToFnPtr<Il2CppMethodPointer>(detour));
            mode_       = Mode::ICallTable;
            activeTier_ = HookTier::ICall;
            icallName_  = std::move(nameStr);
            target_     = resolved;
            original_   = resolved;
            installed_  = true;
            return true;
        }
        if constexpr (kIsNonJbIos) {
            fallbackEngine = EngineHint::Page;
        } else {
            return false;
        }
    }

    std::string hookName = MakeSmartHookName("icall", resolved);
    Detail::OriginalSlot slot = std::make_shared<std::atomic<void*>>(nullptr);
    const Status st = Detail::InstallWithSlot(hookName, resolved, detour, slot, fallbackEngine);
    if (st != Status::Ok) {
        return false;
    }

    mode_           = Mode::NativeHook;
    icallName_      = std::move(nameStr);
    nativeHookName_ = std::move(hookName);
    target_         = resolved;
    origSlot_       = std::move(slot);
    original_       = origSlot_->load(std::memory_order_acquire);
    if constexpr (kIsNonJbIos) {
        activeTier_ = (fallbackEngine == EngineHint::Page) ? HookTier::PageFault : HookTier::Hardware;
    } else {
        activeTier_ = HookTier::Inline;
    }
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
            if (ex.il2cpp_add_internal_call != nullptr && !icallName_.empty() && original_ != nullptr) {
                ex.il2cpp_add_internal_call(icallName_.c_str(),
                                            Detail::VoidToFnPtr<Il2CppMethodPointer>(original_));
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

    mode_       = Mode::None;
    activeTier_ = HookTier::Auto;
    icallName_.clear();
    nativeHookName_.clear();
    target_   = nullptr;
    original_ = nullptr;
    origSlot_.reset();
    installed_ = false;
}

void* ICallHook::OriginalPtr() const noexcept {
    if (origSlot_) {
        void* p = origSlot_->load(std::memory_order_acquire);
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
    HookTier          tier = HookTier::Auto;
    std::atomic<bool> active{true};
    std::atomic<bool> counted{false};

    explicit BudgetToken(HookTier t) noexcept : tier(t) {}

    void Acquire() noexcept {
        if (!counted.exchange(true, std::memory_order_acq_rel)) {
            IncrementTierCounter(tier);
        }
    }

    void Release() noexcept {
        active.store(false, std::memory_order_release);
        if (counted.exchange(false, std::memory_order_acq_rel)) {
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

    Kind                         kind            = Kind::Empty;
    Status                       status          = Status::NotFound;
    HookTier                     requestedTier   = HookTier::Auto;
    HookTier                     activeTier      = HookTier::Auto;
    void*                        target          = nullptr;
    void*                        staticOriginal  = nullptr;
    const MethodInfo*            methodInfo      = nullptr;
    bool                         isStatic        = false;
    uint32_t                     paramCount      = 0u;
    bool                         needsTitanoxArm = false;

    std::shared_ptr<BudgetToken> budgetToken;
    ChainHandle                  chainHandle{};
    VTableHook                   vtableHook{};
    ICallHook                    icallHook{};
    std::string                  nativeHookName;
    OriginalSlot                 nativeOrigSlot;

    ~SmartHookState() noexcept {
        Teardown();
    }

    void Teardown() noexcept {
        switch (kind) {
            case Kind::Hub:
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
                break;

            case Kind::Empty:
            default:
                break;
        }

        if (budgetToken) {
            budgetToken->Release();
        }
        kind           = Kind::Empty;
        staticOriginal = nullptr;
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
    try {
        std::string tmp(icallName);
        return Sx::ResolveICallRaw(tmp.c_str());
    } catch (...) {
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
            // 1. InternalCall -> 0 HW slots, 0 .text patches!
            if (meta.isInternalCall) {
                return HookTier::ICall;
            }
            // 2. Virtual / Interface -> VTableHook with subclass propagation (0 HW slots, 0 .text patches!).
            //    NEVER silently route arbitrary non-virtual AOT methods to VTableHook!
            if (meta.isVirtual || meta.isInterface) {
                return HookTier::VTable;
            }
            // 3. Non-JB iOS Cold / OneShot -> Titanox NX Page engine (0 HW slots!).
            if constexpr (kIsNonJbIos) {
                if (opts.freq == HookFreq::Cold || opts.freq == HookFreq::OneShot) {
                    return HookTier::PageFault;
                }
                return HookTier::Hardware;
            } else {
                // 4. Hot / Normal native fallback (MinHook on Windows, Dobby on Linux/Android/JB-iOS).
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
        try {
            ok = ctx->hook.Install(ctx->icallName, stubDetour, EngineHint::Auto, true);
        } catch (...) {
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

std::shared_ptr<BudgetToken> AcquireBudgetToken(HookTier tier) {
    auto tok = std::make_shared<BudgetToken>(tier);
    tok->Acquire();
    return tok;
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

void OnHubSubscriberDetached(void* holderCtx) noexcept {
    auto* holder = static_cast<DetachTokenHolder*>(holderCtx);
    if (holder != nullptr) {
        if (holder->token) {
            holder->token->Release();
        }
        delete holder;
    }
}

std::shared_ptr<SmartHookState> MakeHubSmartState(
    ChainHandle                  chain,
    std::shared_ptr<BudgetToken> token,
    HookTier                     requestedTier,
    HookTier                     activeTier,
    void*                        target,
    const MethodInfo*            methodInfo,
    bool                         isStatic,
    uint32_t                     paramCount,
    bool                         needsTitanoxArm) {
    auto st = std::make_shared<SmartHookState>();
    st->kind            = SmartHookState::Kind::Hub;
    st->status          = Status::Ok;
    st->requestedTier   = requestedTier;
    st->activeTier      = activeTier;
    st->target          = target;
    st->methodInfo      = methodInfo;
    st->isStatic        = isStatic;
    st->paramCount      = paramCount;
    st->needsTitanoxArm = needsTitanoxArm;
    st->budgetToken     = std::move(token);
    st->chainHandle     = std::move(chain);
    return st;
}

std::shared_ptr<SmartHookState> MakeFailedSmartState(Status stCode, HookTier requestedTier) {
    auto st = std::make_shared<SmartHookState>();
    st->kind          = SmartHookState::Kind::Empty;
    st->status        = stCode;
    st->requestedTier = requestedTier;
    st->activeTier    = HookTier::Auto;
    return st;
}

void ResetSmartState(std::shared_ptr<SmartHookState>& state) noexcept {
    if (state) {
        state->Teardown();
        state.reset();
    }
}

bool IsSmartStateActive(const SmartHookState* state) noexcept {
    if (state == nullptr || state->kind == SmartHookState::Kind::Empty) {
        return false;
    }
    if (state->budgetToken && !state->budgetToken->active.load(std::memory_order_acquire)) {
        return false;
    }
    if (state->kind == SmartHookState::Kind::Hub) {
        return state->chainHandle.IsActive();
    }
    return true;
}

Status GetSmartStateStatus(const SmartHookState* state) noexcept {
    return state != nullptr ? state->status : Status::NotFound;
}

HookTier GetSmartStateActiveTier(const SmartHookState* state) noexcept {
    return state != nullptr ? state->activeTier : HookTier::Auto;
}

HookTier GetSmartStateRequestedTier(const SmartHookState* state) noexcept {
    return state != nullptr ? state->requestedTier : HookTier::Auto;
}

void* GetSmartStateTarget(const SmartHookState* state) noexcept {
    return state != nullptr ? state->target : nullptr;
}

void* GetSmartStateOriginalRaw(const SmartHookState* state) noexcept {
    if (state == nullptr) {
        return nullptr;
    }
    switch (state->kind) {
        case SmartHookState::Kind::Hub:
            return state->chainHandle.OriginalRaw();
        case SmartHookState::Kind::RawVTable:
            return state->vtableHook.OriginalPtr();
        case SmartHookState::Kind::RawICall:
            return state->icallHook.OriginalPtr();
        case SmartHookState::Kind::RawNative:
            if (state->nativeOrigSlot) {
                void* p = state->nativeOrigSlot->load(std::memory_order_acquire);
                if (p != nullptr) {
                    return p;
                }
            }
            return state->staticOriginal;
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
    return state != nullptr ? state->needsTitanoxArm : false;
}

} // namespace Detail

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
    return HookMethod(nullptr, method.Raw(), detour, opts);
}

SmartHookHandle SmartRouter::HookMethod(const MethodInfo*       method,
                                        void*                   detour,
                                        const SmartHookOptions& opts) {
    return HookMethod(nullptr, method, detour, opts);
}

SmartHookHandle SmartRouter::HookMethod(Il2CppClass*            klass,
                                        const MethodInfo*       method,
                                        void*                   detour,
                                        const SmartHookOptions& opts) {
    if (method == nullptr || detour == nullptr) {
        return SmartHookHandle(Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier));
    }

    const Detail::SmartMethodMeta meta = Detail::InspectSmartMethod(method, klass);
    Status resolveStatus = Status::Ok;
    const HookTier activeTier = Detail::ResolveMethodTier(meta, opts, resolveStatus);
    if (resolveStatus != Status::Ok) {
        return SmartHookHandle(Detail::MakeFailedSmartState(resolveStatus, opts.tier));
    }

    if (activeTier == HookTier::ICall) {
        auto st = std::make_shared<Detail::SmartHookState>();
        if (!st->icallHook.Install(meta.method, detour)) {
            return SmartHookHandle(Detail::MakeFailedSmartState(Status::BackendFailed, opts.tier));
        }
        st->kind          = Detail::SmartHookState::Kind::RawICall;
        st->status        = Status::Ok;
        st->requestedTier = opts.tier;
        st->activeTier    = HookTier::ICall;
        st->target        = st->icallHook.OriginalPtr();
        st->methodInfo    = meta.method;
        st->isStatic      = meta.isStatic;
        st->paramCount    = meta.paramCount;
        st->budgetToken   = Detail::AcquireBudgetToken(HookTier::ICall);
        return SmartHookHandle(std::move(st));
    }

    if (activeTier == HookTier::VTable) {
        auto st = std::make_shared<Detail::SmartHookState>();
        const bool ok = (meta.declaringClass != nullptr)
                            ? st->vtableHook.Install(meta.declaringClass, meta.method, detour, opts.propagateSubclasses)
                            : st->vtableHook.Install(meta.method, detour);
        if (!ok) {
            return SmartHookHandle(Detail::MakeFailedSmartState(Status::BackendFailed, opts.tier));
        }
        st->kind          = Detail::SmartHookState::Kind::RawVTable;
        st->status        = Status::Ok;
        st->requestedTier = opts.tier;
        st->activeTier    = HookTier::VTable;
        st->target        = st->vtableHook.OriginalPtr();
        st->methodInfo    = meta.method;
        st->isStatic      = meta.isStatic;
        st->paramCount    = meta.paramCount;
        st->budgetToken   = Detail::AcquireBudgetToken(HookTier::VTable);
        return SmartHookHandle(std::move(st));
    }

    // Native tier (PageFault / Hardware / Inline)
    if (meta.methodPointer == nullptr) {
        return SmartHookHandle(Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier));
    }

    EngineHint engine = EngineHint::Auto;
    if (activeTier == HookTier::PageFault) {
        engine = EngineHint::Page;
    } else if (activeTier == HookTier::Hardware) {
        engine = EngineHint::Hardware;
    }

    auto st = std::make_shared<Detail::SmartHookState>();
    st->nativeHookName = MakeSmartHookName("smart", meta.methodPointer);
    st->nativeOrigSlot = std::make_shared<std::atomic<void*>>(nullptr);

    const Status installSt = Detail::InstallWithSlot(
        st->nativeHookName, meta.methodPointer, detour, st->nativeOrigSlot, engine);
    if (installSt != Status::Ok) {
        return SmartHookHandle(Detail::MakeFailedSmartState(installSt, opts.tier));
    }

    st->kind            = Detail::SmartHookState::Kind::RawNative;
    st->status          = Status::Ok;
    st->requestedTier   = opts.tier;
    st->activeTier      = activeTier;
    st->target          = meta.methodPointer;
    st->staticOriginal  = st->nativeOrigSlot->load(std::memory_order_acquire);
    st->methodInfo      = meta.method;
    st->isStatic        = meta.isStatic;
    st->paramCount      = meta.paramCount;
    st->needsTitanoxArm = kIsNonJbIos &&
                          (activeTier == HookTier::Hardware || activeTier == HookTier::PageFault);
    st->budgetToken     = Detail::AcquireBudgetToken(activeTier);
    return SmartHookHandle(std::move(st));
}

SmartHookHandle SmartRouter::InstallICall(std::string_view        icallName,
                                          void*                   detour,
                                          const SmartHookOptions& opts) {
    if (icallName.empty() || detour == nullptr) {
        return SmartHookHandle(Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier));
    }

    void* resolved = Detail::ResolveICallTargetRaw(icallName);
    if (resolved == nullptr) {
        return SmartHookHandle(Detail::MakeFailedSmartState(Status::NotFound, opts.tier));
    }

    const bool zeroSlotOnly = (opts.tier == HookTier::ZeroSlotOnly || opts.tier == HookTier::ICall);
    EngineHint engine = EngineHint::Auto;
    if constexpr (kIsNonJbIos) {
        if (opts.tier == HookTier::PageFault ||
            opts.tier == HookTier::ZeroSlotOnly ||
            opts.freq == HookFreq::Cold ||
            opts.freq == HookFreq::OneShot) {
            engine = EngineHint::Page;
        } else {
            engine = EngineHint::Hardware;
        }
    } else if (opts.tier == HookTier::PageFault || opts.tier == HookTier::Hardware) {
        return SmartHookHandle(Detail::MakeFailedSmartState(Status::Unsupported, opts.tier));
    }

    auto st = std::make_shared<Detail::SmartHookState>();
    if (!st->icallHook.Install(icallName, detour, engine, zeroSlotOnly)) {
        const Status err = zeroSlotOnly ? Status::Unsupported : Status::BackendFailed;
        return SmartHookHandle(Detail::MakeFailedSmartState(err, opts.tier));
    }

    const HookTier activeTier = st->icallHook.ActiveTier();
    st->kind            = Detail::SmartHookState::Kind::RawICall;
    st->status          = Status::Ok;
    st->requestedTier   = opts.tier;
    st->activeTier      = activeTier;
    st->target          = st->icallHook.Target();
    st->needsTitanoxArm = kIsNonJbIos &&
                          (activeTier == HookTier::Hardware || activeTier == HookTier::PageFault);
    st->budgetToken     = Detail::AcquireBudgetToken(activeTier);
    return SmartHookHandle(std::move(st));
}

SmartHookHandle SmartRouter::Install(void*                   target,
                                     void*                   detour,
                                     const SmartHookOptions& opts) {
    if (target == nullptr || detour == nullptr) {
        return SmartHookHandle(Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier));
    }

    Status resolveStatus = Status::Ok;
    const HookTier activeTier = Detail::ResolveRawTier(opts, resolveStatus);
    if (resolveStatus != Status::Ok) {
        return SmartHookHandle(Detail::MakeFailedSmartState(resolveStatus, opts.tier));
    }

    EngineHint engine = EngineHint::Auto;
    if (activeTier == HookTier::PageFault) {
        engine = EngineHint::Page;
    } else if (activeTier == HookTier::Hardware) {
        engine = EngineHint::Hardware;
    }

    auto st = std::make_shared<Detail::SmartHookState>();
    st->nativeHookName = MakeSmartHookName("raw", target);
    st->nativeOrigSlot = std::make_shared<std::atomic<void*>>(nullptr);

    const Status installSt = Detail::InstallWithSlot(
        st->nativeHookName, target, detour, st->nativeOrigSlot, engine);
    if (installSt != Status::Ok) {
        return SmartHookHandle(Detail::MakeFailedSmartState(installSt, opts.tier));
    }

    st->kind            = Detail::SmartHookState::Kind::RawNative;
    st->status          = Status::Ok;
    st->requestedTier   = opts.tier;
    st->activeTier      = activeTier;
    st->target          = target;
    st->staticOriginal  = st->nativeOrigSlot->load(std::memory_order_acquire);
    st->needsTitanoxArm = kIsNonJbIos &&
                          (activeTier == HookTier::Hardware || activeTier == HookTier::PageFault);
    st->budgetToken     = Detail::AcquireBudgetToken(activeTier);
    return SmartHookHandle(std::move(st));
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
