#pragma once

#include "Hook.hpp"
#include "HookHub.hpp"
#include "VTableHook.hpp"
#include "../Core/RuntimeLayout.hpp"
#include "../Core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace Sx {
class Method;
} // namespace Sx

namespace Sx::Hook {

// ECMA-335 MethodImplAttributes.InternalCall bitmask.
inline constexpr uint32_t kMethodImplInternalCall = 0x1000u;

// -----------------------------------------------------------------------------
// HookTier & HookFreq: Zero-Slot-First Tiered Routing Controls
// -----------------------------------------------------------------------------
enum class HookTier : uint8_t {
    Auto         = 0,
    ZeroSlotOnly = 1,
    ICall        = 2,
    VTable       = 3,
    PageFault    = 4,
    Hardware     = 5,
    Inline       = 6,
};

enum class HookFreq : uint8_t {
    Hot     = 0,
    Normal  = 1,
    Cold    = 2,
    OneShot = 3,
};

struct SmartHookOptions {
    HookTier tier                = HookTier::Auto;
    HookFreq freq                = HookFreq::Normal;
    bool     propagateSubclasses = true;
    int32_t  priority            = 0;
};

[[nodiscard]] const char* HookTierName(HookTier tier) noexcept;

// Structured tier budget & slot utilization snapshot.
struct TierBudget {
    size_t activeICall      = 0u;
    size_t activeVTable     = 0u;
    size_t activePageFault  = 0u;
    size_t activeHardware   = 0u;
    size_t activeInline     = 0u;
    size_t totalSmartHooks  = 0u;
    size_t zeroSlotHooks    = 0u;
    size_t hubTargets       = 0u;
    size_t hubSubscribers   = 0u;
    size_t slotsSavedByHub  = 0u;
    size_t activeHwSlots    = 0u;
    size_t maxHwSlots       = 0u;
    size_t remainingHwSlots = 0u;
};

// -----------------------------------------------------------------------------
// ICallHook: Zero-slot InternalCall hooker (MethodInfo* swap / icall table / fallback)
// -----------------------------------------------------------------------------
class ICallHook {
public:
    ICallHook() noexcept = default;
    ~ICallHook() noexcept { Restore(); }

    ICallHook(const ICallHook&)            = delete;
    ICallHook& operator=(const ICallHook&) = delete;

    ICallHook(ICallHook&& other) noexcept;
    ICallHook& operator=(ICallHook&& other) noexcept;

    // Zero-slot, zero-.text-patch hook via MethodInfo::methodPointer swap.
    bool Install(const MethodInfo* method, void* detour) noexcept;

    // Hook a raw icall name resolved via il2cpp_resolve_icall.
    // When `zeroSlotOnly` is true, uses il2cpp_add_internal_call if available (or
    // Titanox Page engine on Non-JB iOS) and fails rather than spending a HW/inline slot.
    // When `zeroSlotOnly` is false, falls back to the native hooking backend.
    bool Install(std::string_view icallName,
                 void*            detour,
                 EngineHint       fallbackEngine = EngineHint::Auto,
                 bool             zeroSlotOnly   = false);

    void Restore() noexcept;

    [[nodiscard]] bool     IsInstalled() const noexcept { return installed_; }
    [[nodiscard]] HookTier ActiveTier() const noexcept { return activeTier_; }
    [[nodiscard]] void*    Target() const noexcept { return target_; }
    [[nodiscard]] void*    OriginalPtr() const noexcept;

    template <typename FnPtr>
    [[nodiscard]] FnPtr Original() const noexcept {
        return Detail::VoidToFnPtr<FnPtr>(OriginalPtr());
    }

    [[nodiscard]] explicit operator bool() const noexcept { return installed_; }

private:
    enum class Mode : uint8_t {
        None       = 0,
        MethodInfo = 1,
        ICallTable = 2,
        NativeHook = 3,
    };

    Mode                 mode_       = Mode::None;
    HookTier             activeTier_ = HookTier::Auto;
    VTableHook           methodHook_{};
    std::string          icallName_;
    std::string          nativeHookName_;
    void*                target_     = nullptr;
    void*                original_   = nullptr;
    Detail::OriginalSlot origSlot_;
    bool                 installed_  = false;
};

class SmartHookHandle;

namespace Detail {

struct SmartMethodMeta {
    const MethodInfo* method         = nullptr;
    Il2CppClass*      declaringClass = nullptr;
    void*             methodPointer  = nullptr;
    uint32_t          flags          = 0u;
    uint32_t          implFlags      = 0u;
    uint32_t          paramCount     = 0u;
    bool              isStatic       = false;
    bool              isVirtual      = false;
    bool              isInterface    = false;
    bool              isInternalCall = false;
};

struct SmartHookState;

[[nodiscard]] SmartMethodMeta InspectSmartMethod(const MethodInfo* method,
                                                 Il2CppClass*      klassOverride = nullptr) noexcept;
[[nodiscard]] SmartMethodMeta InspectSmartMethodObj(const Sx::Method& method) noexcept;
[[nodiscard]] void*           ResolveICallTargetRaw(std::string_view icallName) noexcept;
[[nodiscard]] bool            HasAddInternalCallExport() noexcept;

[[nodiscard]] HookTier ResolveMethodTier(const SmartMethodMeta&  meta,
                                         const SmartHookOptions& opts,
                                         Status&                 outStatus) noexcept;
[[nodiscard]] HookTier ResolveRawTier(const SmartHookOptions& opts,
                                      Status&                 outStatus) noexcept;

// Custom HookHub backing contexts (owned by HookHub once installed, freed on teardown).
struct VTableBackingCtx;
struct ICallBackingCtx;

[[nodiscard]] VTableBackingCtx* CreateVTableBackingCtx(Il2CppClass*      klass,
                                                       const MethodInfo* method,
                                                       bool              propagateSubclasses);
void                            DestroyVTableBackingCtx(VTableBackingCtx* ctx) noexcept;
bool                            InstallVTableBacking(void* ctx, void* stubDetour, void** originalOut) noexcept;
void                            RemoveVTableBacking(void* ctx) noexcept;

[[nodiscard]] ICallBackingCtx*  CreateICallMethodBackingCtx(const MethodInfo* method);
[[nodiscard]] ICallBackingCtx*  CreateICallTableBackingCtx(std::string_view icallName, void* origTarget);
void                            DestroyICallBackingCtx(ICallBackingCtx* ctx) noexcept;
bool                            InstallICallBacking(void* ctx, void* stubDetour, void** originalOut) noexcept;
void                            RemoveICallBacking(void* ctx) noexcept;

// Budget token & SmartHookState lifecycle helpers implemented in SmartRouter.cpp.
struct BudgetToken;
struct DetachTokenHolder;

[[nodiscard]] std::shared_ptr<BudgetToken> AcquireBudgetToken(HookTier tier);
[[nodiscard]] DetachTokenHolder*           CreateDetachTokenHolder(const std::shared_ptr<BudgetToken>& token);
void                                       DestroyDetachTokenHolder(DetachTokenHolder* holder) noexcept;
void                                       OnHubSubscriberDetached(void* holderCtx) noexcept;

[[nodiscard]] std::shared_ptr<SmartHookState> MakeHubSmartState(
    ChainHandle                  chain,
    std::shared_ptr<BudgetToken> token,
    HookTier                     requestedTier,
    HookTier                     activeTier,
    void*                        target,
    const MethodInfo*            methodInfo,
    bool                         isStatic,
    uint32_t                     paramCount,
    bool                         needsTitanoxArm);

[[nodiscard]] std::shared_ptr<SmartHookState> MakeFailedSmartState(Status   st,
                                                                   HookTier requestedTier);

void     ResetSmartState(std::shared_ptr<SmartHookState>& state) noexcept;
bool     IsSmartStateActive(const SmartHookState* state) noexcept;
Status   GetSmartStateStatus(const SmartHookState* state) noexcept;
HookTier GetSmartStateActiveTier(const SmartHookState* state) noexcept;
HookTier GetSmartStateRequestedTier(const SmartHookState* state) noexcept;
void*    GetSmartStateTarget(const SmartHookState* state) noexcept;
void*    GetSmartStateOriginalRaw(const SmartHookState* state) noexcept;
const MethodInfo* GetSmartStateMethodInfo(const SmartHookState* state) noexcept;
bool     GetSmartStateIsStatic(const SmartHookState* state) noexcept;
uint32_t GetSmartStateParamCount(const SmartHookState* state) noexcept;
bool     GetSmartStateNeedsTitanoxArm(const SmartHookState* state) noexcept;

// Helpers for ABI-aware CallMethodOriginal<Ret, Args...>
template <typename... Ts>
struct LastArgIsMethodInfo : std::false_type {};

template <typename T>
struct LastArgIsMethodInfo<T>
    : std::bool_constant<
          std::is_same_v<std::decay_t<T>, const MethodInfo*> ||
          std::is_same_v<std::decay_t<T>, MethodInfo*>> {};

template <typename T, typename... Rest>
struct LastArgIsMethodInfo<T, Rest...> : LastArgIsMethodInfo<Rest...> {};

template <typename T>
[[nodiscard]] constexpr auto UnwrapOriginalArg(T&& arg) noexcept {
    using Decayed = std::remove_cvref_t<T>;
    if constexpr (::Sx::ManagedHandle<Decayed>) {
        return arg.Raw();
    } else if constexpr (std::is_same_v<Decayed, std::nullptr_t>) {
        return static_cast<void*>(nullptr);
    } else {
        return static_cast<std::decay_t<T>>(std::forward<T>(arg));
    }
}

template <typename Ret>
struct OriginalNativeReturn {
    static constexpr auto Deduce() noexcept {
        using Decayed = std::remove_cvref_t<Ret>;
        if constexpr (std::is_void_v<Decayed>) {
            return static_cast<void*>(nullptr);
        } else if constexpr (::Sx::ManagedHandle<Decayed>) {
            return static_cast<decltype(std::declval<const Decayed&>().Raw())*>(nullptr);
        } else {
            return static_cast<Ret*>(nullptr);
        }
    }
    using Type = std::conditional_t<
        std::is_void_v<std::remove_cvref_t<Ret>>,
        void,
        std::remove_pointer_t<decltype(Deduce())>>;
};

template <typename Ret>
using OriginalNativeReturnT = typename OriginalNativeReturn<Ret>::Type;

template <typename Ret, typename NativeRet>
[[nodiscard]] inline Ret WrapOriginalReturn(NativeRet&& rawRet) {
    using Decayed = std::remove_cvref_t<Ret>;
    if constexpr (::Sx::ManagedHandle<Decayed>) {
        using RawPtr = decltype(std::declval<const Decayed&>().Raw());
        return Decayed(reinterpret_cast<RawPtr>(rawRet));
    } else {
        return std::forward<NativeRet>(rawRet);
    }
}

// Arguments are evaluated by the caller BEFORE entering InvokeOriginalWithArm,
// ensuring Titanox ArmOriginalCall runs immediately before the indirect call.
template <typename NativeRet, typename FnPtr, typename... CallArgs>
inline NativeRet InvokeOriginalWithArm(void* armTarget, void* origFn, CallArgs&&... callArgs) {
#if SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
    if (armTarget != nullptr) {
        ::Sx::Hook::Detail::ArmOriginalCall(armTarget);
    }
#else
    (void)armTarget;
#endif
    return VoidToFnPtr<FnPtr>(origFn)(std::forward<CallArgs>(callArgs)...);
}

// Adapter allowing direct Ret(*)(Args...) detours to share HookHub slots & OneShot.
template <typename Signature>
struct DirectDetourAdapter;

template <typename Ret, typename... Args>
struct DirectDetourAdapter<Ret(Args...)> {
    using FnPtr = Ret (*)(Args...);

    static void Invoke(HookContext<Ret(Args...)>& ctx, Args... args) {
        FnPtr fn = VoidToFnPtr<FnPtr>(ctx.UserData());
        if (fn == nullptr) {
            return;
        }
        if constexpr (std::is_void_v<Ret>) {
            fn(args...);
            ctx.SkipOriginal();
        } else {
            ctx.SkipOriginal(fn(args...));
        }
    }
};

} // namespace Detail

// -----------------------------------------------------------------------------
// CallMethodOriginal<Ret, Args...>: ABI-Aware Original Method Invoker
// -----------------------------------------------------------------------------
// Automatically bridges:
//   1. IL2CPP's trailing `const MethodInfo*` hidden argument (when not already passed),
//   2. Unity <2021.2 static method dummy `this` (`Layout().staticMethodHasDummyThis`),
//   3. Non-jailbroken iOS Titanox `ArmOriginalCall` right before the indirect jump.
// -----------------------------------------------------------------------------
template <typename Ret, typename... Args>
Ret CallMethodOriginal(const SmartHookHandle& h, Args&&... args);

// -----------------------------------------------------------------------------
// SmartHookHandle: Move-only RAII handle returned by SmartRouter
// -----------------------------------------------------------------------------
class SmartHookHandle {
public:
    SmartHookHandle() noexcept = default;
    ~SmartHookHandle() noexcept { Reset(); }

    SmartHookHandle(const SmartHookHandle&)            = delete;
    SmartHookHandle& operator=(const SmartHookHandle&) = delete;

    SmartHookHandle(SmartHookHandle&& other) noexcept = default;
    SmartHookHandle& operator=(SmartHookHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            state_ = std::move(other.state_);
        }
        return *this;
    }

    void Reset() noexcept {
        Detail::ResetSmartState(state_);
    }

    [[nodiscard]] bool              IsActive() const noexcept { return Detail::IsSmartStateActive(state_.get()); }
    [[nodiscard]] explicit operator bool() const noexcept { return IsActive(); }
    [[nodiscard]] Status            GetStatus() const noexcept { return Detail::GetSmartStateStatus(state_.get()); }
    [[nodiscard]] HookTier          ActiveTier() const noexcept { return Detail::GetSmartStateActiveTier(state_.get()); }
    [[nodiscard]] HookTier          RequestedTier() const noexcept { return Detail::GetSmartStateRequestedTier(state_.get()); }
    [[nodiscard]] void*             Target() const noexcept { return Detail::GetSmartStateTarget(state_.get()); }
    [[nodiscard]] void*             OriginalRaw() const noexcept { return Detail::GetSmartStateOriginalRaw(state_.get()); }
    [[nodiscard]] const MethodInfo* MethodInfoPtr() const noexcept { return Detail::GetSmartStateMethodInfo(state_.get()); }
    [[nodiscard]] bool              IsStaticMethod() const noexcept { return Detail::GetSmartStateIsStatic(state_.get()); }
    [[nodiscard]] uint32_t          ParamCount() const noexcept { return Detail::GetSmartStateParamCount(state_.get()); }
    [[nodiscard]] bool              NeedsTitanoxArm() const noexcept { return Detail::GetSmartStateNeedsTitanoxArm(state_.get()); }

    template <typename Ret, typename... Args>
    Ret CallOriginal(Args&&... args) const {
        return CallMethodOriginal<Ret>(*this, std::forward<Args>(args)...);
    }

private:
    friend class SmartRouter;

    explicit SmartHookHandle(std::shared_ptr<Detail::SmartHookState> state) noexcept
        : state_(std::move(state)) {}

    std::shared_ptr<Detail::SmartHookState> state_;
};

template <typename Ret, typename... Args>
Ret CallMethodOriginal(const SmartHookHandle& h, Args&&... args) {
    void* orig = h.OriginalRaw();
    if (orig == nullptr) {
        if constexpr (std::is_void_v<Ret>) {
            return;
        } else {
            return Ret{};
        }
    }

    void* const       armTarget = h.NeedsTitanoxArm() ? h.Target() : nullptr;
    const MethodInfo* mi        = h.MethodInfoPtr();
    using NativeRet             = Detail::OriginalNativeReturnT<Ret>;

    constexpr bool kHasExplicitMi = Detail::LastArgIsMethodInfo<Args...>::value;

    if (mi == nullptr || kHasExplicitMi) {
        const bool injectDummyThisWithMi =
            (mi != nullptr) &&
            kHasExplicitMi &&
            h.IsStaticMethod() &&
            ::Sx::Layout().staticMethodHasDummyThis &&
            (sizeof...(Args) == static_cast<size_t>(h.ParamCount()) + 1u);

        if (injectDummyThisWithMi) {
            using Fn = NativeRet (*)(void*, decltype(Detail::UnwrapOriginalArg(std::forward<Args>(args)))...);
            if constexpr (std::is_void_v<Ret>) {
                Detail::InvokeOriginalWithArm<void, Fn>(
                    armTarget, orig, static_cast<void*>(nullptr),
                    Detail::UnwrapOriginalArg(std::forward<Args>(args))...);
                return;
            } else {
                return Detail::WrapOriginalReturn<Ret>(
                    Detail::InvokeOriginalWithArm<NativeRet, Fn>(
                        armTarget, orig, static_cast<void*>(nullptr),
                        Detail::UnwrapOriginalArg(std::forward<Args>(args))...));
            }
        } else {
            using Fn = NativeRet (*)(decltype(Detail::UnwrapOriginalArg(std::forward<Args>(args)))...);
            if constexpr (std::is_void_v<Ret>) {
                Detail::InvokeOriginalWithArm<void, Fn>(
                    armTarget, orig, Detail::UnwrapOriginalArg(std::forward<Args>(args))...);
                return;
            } else {
                return Detail::WrapOriginalReturn<Ret>(
                    Detail::InvokeOriginalWithArm<NativeRet, Fn>(
                        armTarget, orig, Detail::UnwrapOriginalArg(std::forward<Args>(args))...));
            }
        }
    }

    // MethodInfo-backed call where caller omitted trailing const MethodInfo*.
    const bool injectDummyThis =
        h.IsStaticMethod() &&
        ::Sx::Layout().staticMethodHasDummyThis &&
        (sizeof...(Args) == static_cast<size_t>(h.ParamCount()));

    if (injectDummyThis) {
        using Fn = NativeRet (*)(void*,
                                 decltype(Detail::UnwrapOriginalArg(std::forward<Args>(args)))...,
                                 const MethodInfo*);
        if constexpr (std::is_void_v<Ret>) {
            Detail::InvokeOriginalWithArm<void, Fn>(
                armTarget, orig, static_cast<void*>(nullptr),
                Detail::UnwrapOriginalArg(std::forward<Args>(args))..., mi);
            return;
        } else {
            return Detail::WrapOriginalReturn<Ret>(
                Detail::InvokeOriginalWithArm<NativeRet, Fn>(
                    armTarget, orig, static_cast<void*>(nullptr),
                    Detail::UnwrapOriginalArg(std::forward<Args>(args))..., mi));
        }
    } else {
        using Fn = NativeRet (*)(decltype(Detail::UnwrapOriginalArg(std::forward<Args>(args)))...,
                                 const MethodInfo*);
        if constexpr (std::is_void_v<Ret>) {
            Detail::InvokeOriginalWithArm<void, Fn>(
                armTarget, orig, Detail::UnwrapOriginalArg(std::forward<Args>(args))..., mi);
            return;
        } else {
            return Detail::WrapOriginalReturn<Ret>(
                Detail::InvokeOriginalWithArm<NativeRet, Fn>(
                    armTarget, orig, Detail::UnwrapOriginalArg(std::forward<Args>(args))..., mi));
        }
    }
}

// -----------------------------------------------------------------------------
// SmartRouter: Tiered Zero-Slot-First Hook Engine
// -----------------------------------------------------------------------------
class SmartRouter {
public:
    // Predict which HookTier will be chosen for `method` given `opts`.
    [[nodiscard]] static HookTier ResolveTier(const Sx::Method&       method,
                                              const SmartHookOptions& opts = {}) noexcept;
    [[nodiscard]] static HookTier ResolveTier(const MethodInfo*       method,
                                              const SmartHookOptions& opts = {}) noexcept;

    // -------------------------------------------------------------------------
    // 1. Raw Detour Method Hooking (automatic zero-slot-first waterfall)
    // -------------------------------------------------------------------------
    [[nodiscard]] static SmartHookHandle HookMethod(const Sx::Method&       method,
                                                    void*                   detour,
                                                    const SmartHookOptions& opts = {});
    [[nodiscard]] static SmartHookHandle HookMethod(const MethodInfo*       method,
                                                    void*                   detour,
                                                    const SmartHookOptions& opts = {});
    [[nodiscard]] static SmartHookHandle HookMethod(Il2CppClass*            klass,
                                                    const MethodInfo*       method,
                                                    void*                   detour,
                                                    const SmartHookOptions& opts = {});

    // -------------------------------------------------------------------------
    // 2. Typed HookHub-Integrated Method Hooking
    //    Supports priority chains, 0-extra-slot sharing on already-hooked targets,
    //    and automatic OneShot unhook on first trigger across ALL tiers.
    // -------------------------------------------------------------------------
    template <typename Signature>
    [[nodiscard]] static SmartHookHandle HookMethod(
        const Sx::Method&                              method,
        typename CallbackTraits<Signature>::CallbackFn callback,
        void*                                          userData = nullptr,
        const SmartHookOptions&                        opts     = {}) {
        const Detail::SmartMethodMeta meta = Detail::InspectSmartMethodObj(method);
        return HookMethodTypedImpl<Signature>(meta, callback, userData, opts);
    }

    template <typename Signature>
    [[nodiscard]] static SmartHookHandle HookMethod(
        const MethodInfo*                              method,
        typename CallbackTraits<Signature>::CallbackFn callback,
        void*                                          userData = nullptr,
        const SmartHookOptions&                        opts     = {}) {
        const Detail::SmartMethodMeta meta = Detail::InspectSmartMethod(method);
        return HookMethodTypedImpl<Signature>(meta, callback, userData, opts);
    }

    template <typename Signature>
    [[nodiscard]] static SmartHookHandle HookMethod(
        Il2CppClass*                                   klass,
        const MethodInfo*                              method,
        typename CallbackTraits<Signature>::CallbackFn callback,
        void*                                          userData = nullptr,
        const SmartHookOptions&                        opts     = {}) {
        const Detail::SmartMethodMeta meta = Detail::InspectSmartMethod(method, klass);
        return HookMethodTypedImpl<Signature>(meta, callback, userData, opts);
    }

    // Typed direct detour overload (`Ret(*)(Args...)`) routed through HookHub for
    // automatic same-target slot sharing, OneShot auto-unhook, and Quiescence.
    template <typename Signature>
    [[nodiscard]] static SmartHookHandle HookMethodDirect(
        const Sx::Method&                         method,
        typename CallbackTraits<Signature>::FnPtr detour,
        const SmartHookOptions&                   opts = {}) {
        if (detour == nullptr) {
            return SmartHookHandle(Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier));
        }
        const Detail::SmartMethodMeta meta = Detail::InspectSmartMethodObj(method);
        return HookMethodTypedImpl<Signature>(
            meta,
            &Detail::DirectDetourAdapter<Signature>::Invoke,
            Detail::FnPtrToVoid(detour),
            opts);
    }

    template <typename Signature>
    [[nodiscard]] static SmartHookHandle HookMethodDirect(
        const MethodInfo*                         method,
        typename CallbackTraits<Signature>::FnPtr detour,
        const SmartHookOptions&                   opts = {}) {
        if (detour == nullptr) {
            return SmartHookHandle(Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier));
        }
        const Detail::SmartMethodMeta meta = Detail::InspectSmartMethod(method);
        return HookMethodTypedImpl<Signature>(
            meta,
            &Detail::DirectDetourAdapter<Signature>::Invoke,
            Detail::FnPtrToVoid(detour),
            opts);
    }

    // -------------------------------------------------------------------------
    // 3. ICall Hooking by Name ("UnityEngine.Time::get_deltaTime")
    // -------------------------------------------------------------------------
    [[nodiscard]] static SmartHookHandle InstallICall(std::string_view        icallName,
                                                      void*                   detour,
                                                      const SmartHookOptions& opts = {});

    template <typename Signature>
    [[nodiscard]] static SmartHookHandle InstallICall(
        std::string_view                               icallName,
        typename CallbackTraits<Signature>::CallbackFn callback,
        void*                                          userData = nullptr,
        const SmartHookOptions&                        opts     = {}) {
        if (icallName.empty() || callback == nullptr) {
            return SmartHookHandle(Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier));
        }
        void* target = Detail::ResolveICallTargetRaw(icallName);
        if (target == nullptr) {
            return SmartHookHandle(Detail::MakeFailedSmartState(Status::NotFound, opts.tier));
        }

        const bool oneShot = (opts.freq == HookFreq::OneShot);

        // Prefer 0-slot il2cpp_add_internal_call table swap when explicitly requested
        // (ZeroSlotOnly / ICall) and the export is present.
        if ((opts.tier == HookTier::ZeroSlotOnly || opts.tier == HookTier::ICall) &&
            Detail::HasAddInternalCallExport()) {
            Detail::ICallBackingCtx* backing = Detail::CreateICallTableBackingCtx(icallName, target);
            auto token = Detail::AcquireBudgetToken(HookTier::ICall);
            auto* holder = Detail::CreateDetachTokenHolder(token);

            ChainHandle chain = HookHub::AttachBacked<Signature>(
                target,
                nullptr,
                Detail::HubBacking::Custom,
                opts.priority,
                callback,
                userData,
                InstallOptions{},
                oneShot,
                false,
                &Detail::InstallICallBacking,
                &Detail::RemoveICallBacking,
                backing,
                &Detail::OnHubSubscriberDetached,
                holder);

            if (chain.GetStatus() != Status::Ok) {
                Detail::DestroyICallBackingCtx(backing);
                Detail::DestroyDetachTokenHolder(holder);
                return SmartHookHandle(Detail::MakeFailedSmartState(chain.GetStatus(), opts.tier));
            }
            if (chain.SharedExistingSlot()) {
                Detail::DestroyICallBackingCtx(backing);
            }

            return SmartHookHandle(Detail::MakeHubSmartState(
                std::move(chain), std::move(token), opts.tier, HookTier::ICall,
                target, nullptr, false, 0u, false));
        }

        if (opts.tier == HookTier::ICall) {
            return SmartHookHandle(Detail::MakeFailedSmartState(Status::Unsupported, opts.tier));
        }

        // Fallback to tiered native HookHub attach (PageFault on Non-JB iOS Cold/OneShot/ZeroSlotOnly,
        // Hardware on Non-JB iOS Hot/Normal, Inline on Windows/Linux/Android/JB-iOS).
        return Install<Signature>(target, callback, userData, opts);
    }

    // -------------------------------------------------------------------------
    // 4. Raw Target Address Hooking (with Tier Waterfall + HookHub Sharing)
    // -------------------------------------------------------------------------
    [[nodiscard]] static SmartHookHandle Install(void*                   target,
                                                 void*                   detour,
                                                 const SmartHookOptions& opts = {});

    template <typename Signature>
    [[nodiscard]] static SmartHookHandle Install(
        void*                                          target,
        typename CallbackTraits<Signature>::CallbackFn callback,
        void*                                          userData = nullptr,
        const SmartHookOptions&                        opts     = {}) {
        if (target == nullptr || callback == nullptr) {
            return SmartHookHandle(Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier));
        }

        Status resolveStatus = Status::Ok;
        const HookTier activeTier = Detail::ResolveRawTier(opts, resolveStatus);
        if (resolveStatus != Status::Ok) {
            return SmartHookHandle(Detail::MakeFailedSmartState(resolveStatus, opts.tier));
        }

        InstallOptions installOpts{};
        if (activeTier == HookTier::PageFault) {
            installOpts.engine = EngineHint::Page;
        } else if (activeTier == HookTier::Hardware) {
            installOpts.engine = EngineHint::Hardware;
        } else {
            installOpts.engine = EngineHint::Auto;
        }

        const bool oneShot   = (opts.freq == HookFreq::OneShot);
        const bool needsArm  = (SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN) &&
                               (activeTier == HookTier::Hardware || activeTier == HookTier::PageFault);

        auto token  = Detail::AcquireBudgetToken(activeTier);
        auto* holder = Detail::CreateDetachTokenHolder(token);

        ChainHandle chain = HookHub::AttachBacked<Signature>(
            target,
            needsArm ? target : nullptr,
            Detail::HubBacking::Native,
            opts.priority,
            callback,
            userData,
            installOpts,
            oneShot,
            needsArm,
            nullptr,
            nullptr,
            nullptr,
            &Detail::OnHubSubscriberDetached,
            holder);

        if (chain.GetStatus() != Status::Ok) {
            Detail::DestroyDetachTokenHolder(holder);
            return SmartHookHandle(Detail::MakeFailedSmartState(chain.GetStatus(), opts.tier));
        }

        return SmartHookHandle(Detail::MakeHubSmartState(
            std::move(chain), std::move(token), opts.tier, activeTier,
            target, nullptr, false, 0u, needsArm));
    }

    // -------------------------------------------------------------------------
    // 5. Budget & Telemetry Report
    // -------------------------------------------------------------------------
    [[nodiscard]] static TierBudget  GetBudget() noexcept;
    [[nodiscard]] static std::string BudgetSummary();

private:
    template <typename Signature>
    [[nodiscard]] static SmartHookHandle HookMethodTypedImpl(
        const Detail::SmartMethodMeta&                 meta,
        typename CallbackTraits<Signature>::CallbackFn callback,
        void*                                          userData,
        const SmartHookOptions&                        opts) {
        if (meta.method == nullptr || callback == nullptr) {
            return SmartHookHandle(Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier));
        }

        Status resolveStatus = Status::Ok;
        const HookTier activeTier = Detail::ResolveMethodTier(meta, opts, resolveStatus);
        if (resolveStatus != Status::Ok) {
            return SmartHookHandle(Detail::MakeFailedSmartState(resolveStatus, opts.tier));
        }

        const bool oneShot = (opts.freq == HookFreq::OneShot);

        if (activeTier == HookTier::ICall) {
            Detail::ICallBackingCtx* backing = Detail::CreateICallMethodBackingCtx(meta.method);
            auto token  = Detail::AcquireBudgetToken(HookTier::ICall);
            auto* holder = Detail::CreateDetachTokenHolder(token);

            ChainHandle chain = HookHub::AttachBacked<Signature>(
                const_cast<MethodInfo*>(meta.method),
                nullptr,
                Detail::HubBacking::Custom,
                opts.priority,
                callback,
                userData,
                InstallOptions{},
                oneShot,
                false,
                &Detail::InstallICallBacking,
                &Detail::RemoveICallBacking,
                backing,
                &Detail::OnHubSubscriberDetached,
                holder);

            if (chain.GetStatus() != Status::Ok) {
                Detail::DestroyICallBackingCtx(backing);
                Detail::DestroyDetachTokenHolder(holder);
                return SmartHookHandle(Detail::MakeFailedSmartState(chain.GetStatus(), opts.tier));
            }
            if (chain.SharedExistingSlot()) {
                Detail::DestroyICallBackingCtx(backing);
            }

            return SmartHookHandle(Detail::MakeHubSmartState(
                std::move(chain), std::move(token), opts.tier, HookTier::ICall,
                meta.methodPointer, meta.method, meta.isStatic, meta.paramCount, false));
        }

        if (activeTier == HookTier::VTable) {
            Detail::VTableBackingCtx* backing =
                Detail::CreateVTableBackingCtx(meta.declaringClass, meta.method, opts.propagateSubclasses);
            auto token  = Detail::AcquireBudgetToken(HookTier::VTable);
            auto* holder = Detail::CreateDetachTokenHolder(token);

            ChainHandle chain = HookHub::AttachBacked<Signature>(
                const_cast<MethodInfo*>(meta.method),
                nullptr,
                Detail::HubBacking::Custom,
                opts.priority,
                callback,
                userData,
                InstallOptions{},
                oneShot,
                false,
                &Detail::InstallVTableBacking,
                &Detail::RemoveVTableBacking,
                backing,
                &Detail::OnHubSubscriberDetached,
                holder);

            if (chain.GetStatus() != Status::Ok) {
                Detail::DestroyVTableBackingCtx(backing);
                Detail::DestroyDetachTokenHolder(holder);
                return SmartHookHandle(Detail::MakeFailedSmartState(chain.GetStatus(), opts.tier));
            }
            if (chain.SharedExistingSlot()) {
                Detail::DestroyVTableBackingCtx(backing);
            }

            return SmartHookHandle(Detail::MakeHubSmartState(
                std::move(chain), std::move(token), opts.tier, HookTier::VTable,
                meta.methodPointer, meta.method, meta.isStatic, meta.paramCount, false));
        }

        // Native tier (PageFault / Hardware / Inline) via HookHub sharing!
        if (meta.methodPointer == nullptr) {
            return SmartHookHandle(Detail::MakeFailedSmartState(Status::InvalidArgument, opts.tier));
        }

        InstallOptions installOpts{};
        if (activeTier == HookTier::PageFault) {
            installOpts.engine = EngineHint::Page;
        } else if (activeTier == HookTier::Hardware) {
            installOpts.engine = EngineHint::Hardware;
        } else {
            installOpts.engine = EngineHint::Auto;
        }

        const bool needsArm = (SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN) &&
                              (activeTier == HookTier::Hardware || activeTier == HookTier::PageFault);

        auto token  = Detail::AcquireBudgetToken(activeTier);
        auto* holder = Detail::CreateDetachTokenHolder(token);

        ChainHandle chain = HookHub::AttachBacked<Signature>(
            meta.methodPointer,
            needsArm ? meta.methodPointer : nullptr,
            Detail::HubBacking::Native,
            opts.priority,
            callback,
            userData,
            installOpts,
            oneShot,
            needsArm,
            nullptr,
            nullptr,
            nullptr,
            &Detail::OnHubSubscriberDetached,
            holder);

        if (chain.GetStatus() != Status::Ok) {
            Detail::DestroyDetachTokenHolder(holder);
            return SmartHookHandle(Detail::MakeFailedSmartState(chain.GetStatus(), opts.tier));
        }

        return SmartHookHandle(Detail::MakeHubSmartState(
            std::move(chain), std::move(token), opts.tier, activeTier,
            meta.methodPointer, meta.method, meta.isStatic, meta.paramCount, needsArm));
    }
};

} // namespace Sx::Hook
