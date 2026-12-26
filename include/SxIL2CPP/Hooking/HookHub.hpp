#pragma once

#include "Hook.hpp"
#include "Quiescence.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace Sx::Hook {

// Maximum distinct targets multiplexed simultaneously per unique C++ signature.
// Zero runtime JIT: every stub is a compile-time function in __TEXT (100% W^X & arm64e PAC safe).
inline constexpr size_t kHookHubSlotsPerSignature = 32u;

template <typename Signature>
class HookContext;

template <typename Signature>
struct CallbackTraits;

template <typename Ret, typename... Args>
struct CallbackTraits<Ret(Args...)> {
    using Context    = HookContext<Ret(Args...)>;
    using CallbackFn = void (*)(Context&, Args...);
    using FnPtr      = Ret (*)(Args...);
};

namespace Detail {

template <typename Signature>
struct SignaturePool;

template <typename FnPtr>
[[nodiscard]] inline void* FnPtrToVoid(FnPtr fn) noexcept {
    return reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(fn));
}

template <typename FnPtr>
[[nodiscard]] inline FnPtr VoidToFnPtr(void* p) noexcept {
    return reinterpret_cast<FnPtr>(reinterpret_cast<uintptr_t>(p));
}

enum class HubBacking : uint8_t {
    Native = 0,
    Custom = 1,
    VTable = 2,
    ICall  = 3,
};

struct ChainEntry {
    uint64_t                           id          = 0u;
    int32_t                            priority    = 0;
    void*                              callback    = nullptr;
    void*                              userData    = nullptr;
    std::shared_ptr<std::atomic<bool>> oneShotFlag; // non-null iff one-shot subscriber
};

struct ChainSnapshot {
    std::vector<ChainEntry> entries;
};

struct HubSlotRuntime {
    std::atomic<const ChainSnapshot*> snapshot{nullptr};
    std::atomic<void*>                target{nullptr};
    std::atomic<uint64_t>             targetRecordId{0u};
    std::atomic<bool>                 needsTitanoxArm{false};
    std::atomic<bool>                 pendingCleanup{false};

    // Permanently owned per static stub slot once initialized under HookHub mutex,
    // shared with Hook::HookEntry via shared_ptr so hot-path raw pointers never dangle.
    OriginalSlot                      originalSlot;
    QuiescenceSlotPtr                 quiescenceSlot;
    std::atomic<std::atomic<void*>*>  originalPtr{nullptr};
    std::atomic<QuiescenceSlot*>      quiescencePtr{nullptr};
};

using CustomInstallFn = bool (*)(void* installCtx, void* stubDetour, void** originalOut) noexcept;
using CustomRemoveFn  = void (*)(void* installCtx) noexcept;
using OnDetachFn      = void (*)(void* detachCtx) noexcept;

struct HubAttachParams {
    void*           key             = nullptr;
    void*           armTarget       = nullptr;
    const void*     signatureTag    = nullptr;
    HubBacking      backing         = HubBacking::Native;
    int32_t         priority        = 0;
    void*           callback        = nullptr;
    void*           userData        = nullptr;
    InstallOptions  installOpts{};
    bool            oneShot         = false;
    bool            needsTitanoxArm = false;
    uint8_t         ownerTag        = 0u;

    HubSlotRuntime* slotsBase       = nullptr;
    void* const*    stubsTable      = nullptr;
    size_t          poolCapacity    = 0u;

    CustomInstallFn customInstall   = nullptr;
    CustomRemoveFn  customRemove    = nullptr;
    void*           customCtx       = nullptr;

    OnDetachFn      onDetach            = nullptr;
    void*           onDetachCtx         = nullptr;
    OnDetachFn      onTargetTeardown    = nullptr;
    void*           onTargetTeardownCtx = nullptr;

    // Optional output pointer populated BEFORE activating the underlying hook so
    // immediate concurrent detours (e.g. SmartRouter::HookMethodDirect) observe
    // the live original-pointer slot without any activation race.
    std::atomic<std::atomic<void*>*>* earlyOriginalSlotOut = nullptr;
};

struct HubAttachResult {
    uint64_t                           subscriptionId        = 0u;
    Status                             status                = Status::BackendFailed;
    OriginalSlot                       originalSlot;
    std::shared_ptr<std::atomic<bool>> activeFlag;
    void*                              target                = nullptr;
    bool                               reusedExisting        = false;
    uint8_t                            ownerTag              = 0u;
    EngineHint                         installedEngine       = EngineHint::Auto;
    bool                               needsTitanoxArm       = false;
    bool                               adoptedTargetTeardown = false;
};

[[nodiscard]] HubAttachResult AttachToHub(const HubAttachParams& params);
void                          DetachFromHub(uint64_t subscriptionId) noexcept;
[[nodiscard]] void*           ResolveHubOriginalSlow(const HubSlotRuntime* slot) noexcept;
void                          CleanupFiredOneShots(uint64_t targetRecordId) noexcept;
void                          TryFinalizeDeferredSlot(uint64_t targetRecordId) noexcept;

} // namespace Detail

// -----------------------------------------------------------------------------
// HookContext<Ret(Args...)>: Passed to each HookHub priority chain subscriber
// -----------------------------------------------------------------------------
template <typename Ret, typename... Args>
class HookContext<Ret(Args...)> {
public:
    using FnPtr = Ret (*)(Args...);

    HookContext(const Detail::HubSlotRuntime* slot,
                void*                         target,
                std::atomic<void*>*           origAtom,
                bool                          needsTitanoxArm) noexcept
        : slot_(slot)
        , target_(target)
        , origAtom_(origAtom)
        , needsTitanoxArm_(needsTitanoxArm) {}

    // Skip the automatic original invocation at the end of the subscriber chain.
    void SkipOriginal() noexcept {
        skipped_ = true;
    }

    // Skip original and set the return value to deliver to the caller (non-void Ret).
    template <typename U = Ret>
        requires (!std::is_void_v<Ret> &&
                  ((std::is_lvalue_reference_v<Ret> && std::is_convertible_v<U&&, Ret> && std::is_lvalue_reference_v<U&&>) ||
                   (!std::is_lvalue_reference_v<Ret> && std::is_constructible_v<Ret, U&&>)))
    void SkipOriginal(U&& value) {
        SetReturnValue(std::forward<U>(value));
        skipped_ = true;
    }

    // Override the return value without necessarily calling SkipOriginal() separately.
    template <typename U = Ret>
        requires (!std::is_void_v<Ret> &&
                  ((std::is_lvalue_reference_v<Ret> && std::is_convertible_v<U&&, Ret> && std::is_lvalue_reference_v<U&&>) ||
                   (!std::is_lvalue_reference_v<Ret> && std::is_constructible_v<Ret, U&&>)))
    void SetReturnValue(U&& value) {
        if constexpr (std::is_lvalue_reference_v<Ret>) {
            Ret ref = value;
            returnValue_.emplace(std::addressof(ref));
        } else {
            returnValue_.emplace(std::forward<U>(value));
        }
    }

    template <typename U = Ret>
        requires (!std::is_void_v<U>)
    [[nodiscard]] bool HasReturnValue() const noexcept {
        return returnValue_.has_value();
    }

    template <typename U = Ret>
        requires (!std::is_void_v<U>)
    [[nodiscard]] const std::remove_reference_t<U>& ReturnValue() const noexcept {
        if constexpr (std::is_lvalue_reference_v<Ret>) {
            return **returnValue_;
        } else {
            return *returnValue_;
        }
    }

    template <typename U = Ret>
        requires (!std::is_void_v<U>)
    [[nodiscard]] std::remove_reference_t<U>& ReturnValue() noexcept {
        if constexpr (std::is_lvalue_reference_v<Ret>) {
            return **returnValue_;
        } else {
            return *returnValue_;
        }
    }

    [[nodiscard]] bool IsSkipped() const noexcept { return skipped_; }

    // Prevent lower-priority subscribers after this one from executing.
    void StopPropagation() noexcept { stopped_ = true; }
    [[nodiscard]] bool IsStopped() const noexcept { return stopped_; }

    [[nodiscard]] void* Target() const noexcept { return target_; }
    [[nodiscard]] void* UserData() const noexcept { return userData_; }

    template <typename T>
    [[nodiscard]] T UserDataAs() const noexcept {
        return reinterpret_cast<T>(userData_);
    }

    [[nodiscard]] void* OriginalRaw() const noexcept {
        void* fn = origAtom_ ? origAtom_->load(std::memory_order_acquire) : nullptr;
        if (fn == nullptr && slot_ != nullptr) {
            fn = Detail::ResolveHubOriginalSlow(slot_);
        }
        return fn;
    }

    // Invoke the underlying original function safely.
    // Arguments are evaluated by the caller BEFORE entering Original(), so
    // Titanox OriginalCallGuard arms immediately before the indirect call.
    Ret Original(Args... args) const {
        void* fn = origAtom_ ? origAtom_->load(std::memory_order_acquire) : nullptr;
        if (fn == nullptr && slot_ != nullptr) {
            fn = Detail::ResolveHubOriginalSlow(slot_);
        }
#if SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
        if (fn == nullptr && needsTitanoxArm_) {
            fn = target_;
        }
#endif
        if (fn == nullptr) {
            if constexpr (std::is_void_v<Ret>) {
                return;
            } else if constexpr (!std::is_lvalue_reference_v<Ret> && std::is_default_constructible_v<Ret>) {
                return Ret{};
            } else {
                std::abort();
            }
        }
        fn = SX_SIGN_PAC_FN(fn);
#if SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
        OriginalCallGuard guard(needsTitanoxArm_ ? (target_ != nullptr ? target_ : fn) : nullptr);
#endif
        return Detail::VoidToFnPtr<FnPtr>(fn)(std::forward<Args>(args)...);
    }

private:
    template <typename Sig>
    friend struct Detail::SignaturePool;

    void SetUserData(void* ud) noexcept { userData_ = ud; }

    struct EmptyReturn {};
    using StoredReturnT = std::conditional_t<
        std::is_lvalue_reference_v<Ret>,
        std::remove_reference_t<Ret>*,
        Ret>;
    using ReturnStorage = std::conditional_t<
        std::is_void_v<Ret>,
        EmptyReturn,
        std::optional<StoredReturnT>>;

    const Detail::HubSlotRuntime* slot_            = nullptr;
    void*                         target_          = nullptr;
    std::atomic<void*>*           origAtom_        = nullptr;
    void*                         userData_        = nullptr;
    bool                          needsTitanoxArm_ = false;
    bool                          skipped_         = false;
    bool                          stopped_         = false;
    ReturnStorage                 returnValue_{};
};

namespace Detail {

// -----------------------------------------------------------------------------
// SignaturePool<Ret(Args...)>: Compile-time 32-slot zero-JIT static stub pool
// -----------------------------------------------------------------------------
template <typename Signature>
struct SignaturePool;

template <typename Ret, typename... Args>
struct SignaturePool<Ret(Args...)> {
    static constexpr size_t kPoolSize = kHookHubSlotsPerSignature;
    using Context    = HookContext<Ret(Args...)>;
    using CallbackFn = void (*)(Context&, Args...);
    using FnPtr      = Ret (*)(Args...);

    static inline constexpr int kTag = 0;

    [[nodiscard]] static HubSlotRuntime* Slots() noexcept {
        static HubSlotRuntime slots[kPoolSize]{};
        return slots;
    }

    template <size_t Index>
    static Ret Stub(Args... args) {
        return Dispatch(Index, std::forward<Args>(args)...);
    }

    [[nodiscard]] static void* const* Stubs() noexcept {
        return StubsImpl(std::make_index_sequence<kPoolSize>{});
    }

private:
    template <typename Arg, typename U>
    [[nodiscard]] static constexpr decltype(auto) ForwardSubscriberArg(U&& arg) noexcept {
        if constexpr (std::is_reference_v<Arg> || !std::is_copy_constructible_v<Arg>) {
            return std::forward<Arg>(arg);
        } else {
            return arg;
        }
    }

    template <size_t... Is>
    [[nodiscard]] static void* const* StubsImpl(std::index_sequence<Is...>) noexcept {
        static void* const table[kPoolSize] = { FnPtrToVoid(&Stub<Is>)... };
        return table;
    }

    static Ret Dispatch(size_t index, Args&&... args) {
        HubSlotRuntime& slot = Slots()[index];

        bool     anyOneShotFired = false;
        uint64_t recordId        = 0u;

        struct EmptyResult {};
        using StoredResultT = std::conditional_t<
            std::is_lvalue_reference_v<Ret>,
            std::remove_reference_t<Ret>*,
            Ret>;
        using ResultStorage = std::conditional_t<
            std::is_void_v<Ret>,
            EmptyResult,
            std::optional<StoredResultT>>;
        ResultStorage result{};

        {
            QuiescenceSlot* q = slot.quiescencePtr.load(std::memory_order_acquire);
            QuiescenceGuard qGuard(q);

            recordId = slot.targetRecordId.load(std::memory_order_acquire);
            void* target = slot.target.load(std::memory_order_acquire);
            std::atomic<void*>* origAtom = slot.originalPtr.load(std::memory_order_acquire);
            const bool needsArm = slot.needsTitanoxArm.load(std::memory_order_acquire);

            Context ctx(&slot, target, origAtom, needsArm);

            // Lock-free RCU snapshot read: zero mutexes on the hot detour path!
            const ChainSnapshot* snap = slot.snapshot.load(std::memory_order_acquire);
            if (snap != nullptr) {
                const size_t count = snap->entries.size();
                for (size_t i = 0u; i < count; ++i) {
                    const ChainEntry& entry = snap->entries[i];
                    if (entry.oneShotFlag != nullptr) {
                        if (entry.oneShotFlag->exchange(true, std::memory_order_acq_rel)) {
                            continue;
                        }
                        anyOneShotFired = true;
                    }
                    ctx.SetUserData(entry.userData);
                    auto cb = VoidToFnPtr<CallbackFn>(entry.callback);
                    cb(ctx, ForwardSubscriberArg<Args>(args)...);
                    if (ctx.IsStopped()) {
                        break;
                    }
                }
            }

            if (!ctx.IsSkipped()) {
                if constexpr (std::is_void_v<Ret>) {
                    ctx.Original(std::forward<Args>(args)...);
                } else if (ctx.HasReturnValue()) {
                    (void)ctx.Original(std::forward<Args>(args)...);
                    if constexpr (std::is_lvalue_reference_v<Ret>) {
                        result.emplace(std::addressof(ctx.ReturnValue()));
                    } else {
                        result.emplace(std::move(ctx.ReturnValue()));
                    }
                } else {
                    if constexpr (std::is_lvalue_reference_v<Ret>) {
                        Ret origRef = ctx.Original(std::forward<Args>(args)...);
                        result.emplace(std::addressof(origRef));
                    } else {
                        result.emplace(ctx.Original(std::forward<Args>(args)...));
                    }
                }
            } else {
                if constexpr (!std::is_void_v<Ret>) {
                    if (ctx.HasReturnValue()) {
                        if constexpr (std::is_lvalue_reference_v<Ret>) {
                            result.emplace(std::addressof(ctx.ReturnValue()));
                        } else {
                            result.emplace(std::move(ctx.ReturnValue()));
                        }
                    } else if constexpr (!std::is_lvalue_reference_v<Ret> && std::is_default_constructible_v<Ret>) {
                        result.emplace();
                    }
                }
            }
        } // QuiescenceGuard released here so post-call cleanup can safely quiesce!

        if (anyOneShotFired && recordId != 0u) [[unlikely]] {
            CleanupFiredOneShots(recordId);
        }
        if (slot.pendingCleanup.load(std::memory_order_acquire) && recordId != 0u) [[unlikely]] {
            TryFinalizeDeferredSlot(recordId);
        }

        if constexpr (!std::is_void_v<Ret>) {
            if (result.has_value()) {
                if constexpr (std::is_lvalue_reference_v<Ret>) {
                    return **result;
                } else {
                    return std::move(*result);
                }
            }
            if constexpr (!std::is_lvalue_reference_v<Ret> && std::is_default_constructible_v<Ret>) {
                return Ret{};
            } else {
                std::abort();
            }
        }
    }
};

} // namespace Detail

// -----------------------------------------------------------------------------
// ChainHandle: Move-only RAII subscription handle for HookHub
// -----------------------------------------------------------------------------
class ChainHandle {
public:
    ChainHandle() noexcept = default;
    ~ChainHandle() noexcept { Reset(); }

    ChainHandle(const ChainHandle&)            = delete;
    ChainHandle& operator=(const ChainHandle&) = delete;

    ChainHandle(ChainHandle&& other) noexcept
        : subscriptionId_(std::exchange(other.subscriptionId_, 0u))
        , status_(std::exchange(other.status_, Status::NotFound))
        , target_(std::exchange(other.target_, nullptr))
        , priority_(std::exchange(other.priority_, 0))
        , originalSlot_(std::move(other.originalSlot_))
        , activeFlag_(std::move(other.activeFlag_))
        , reusedExisting_(std::exchange(other.reusedExisting_, false))
        , ownerTag_(std::exchange(other.ownerTag_, uint8_t{0}))
        , installedEngine_(std::exchange(other.installedEngine_, EngineHint::Auto))
        , needsTitanoxArm_(std::exchange(other.needsTitanoxArm_, false))
        , adoptedTargetTeardown_(std::exchange(other.adoptedTargetTeardown_, false)) {}

    ChainHandle& operator=(ChainHandle&& other) noexcept {
        if (this != &other) {
            Reset();
            subscriptionId_        = std::exchange(other.subscriptionId_, 0u);
            status_                = std::exchange(other.status_, Status::NotFound);
            target_                = std::exchange(other.target_, nullptr);
            priority_              = std::exchange(other.priority_, 0);
            originalSlot_          = std::move(other.originalSlot_);
            activeFlag_            = std::move(other.activeFlag_);
            reusedExisting_        = std::exchange(other.reusedExisting_, false);
            ownerTag_              = std::exchange(other.ownerTag_, uint8_t{0});
            installedEngine_       = std::exchange(other.installedEngine_, EngineHint::Auto);
            needsTitanoxArm_       = std::exchange(other.needsTitanoxArm_, false);
            adoptedTargetTeardown_ = std::exchange(other.adoptedTargetTeardown_, false);
        }
        return *this;
    }

    void Reset() noexcept {
        const uint64_t id = std::exchange(subscriptionId_, 0u);
        if (id != 0u) {
            Detail::DetachFromHub(id);
        }
        target_ = nullptr;
        originalSlot_.reset();
        activeFlag_.reset();
        reusedExisting_        = false;
        ownerTag_              = 0u;
        installedEngine_       = EngineHint::Auto;
        needsTitanoxArm_       = false;
        adoptedTargetTeardown_ = false;
    }

    [[nodiscard]] bool IsActive() const noexcept {
        return subscriptionId_ != 0u &&
               activeFlag_ != nullptr &&
               activeFlag_->load(std::memory_order_acquire);
    }

    [[nodiscard]] explicit operator bool() const noexcept { return IsActive(); }
    [[nodiscard]] Status     GetStatus() const noexcept { return status_; }
    [[nodiscard]] void*      Target() const noexcept { return target_; }
    [[nodiscard]] int32_t    Priority() const noexcept { return priority_; }
    [[nodiscard]] bool       SharedExistingSlot() const noexcept { return reusedExisting_; }
    [[nodiscard]] uint8_t    OwnerTag() const noexcept { return ownerTag_; }
    [[nodiscard]] EngineHint InstalledEngine() const noexcept { return installedEngine_; }
    [[nodiscard]] bool       NeedsTitanoxArm() const noexcept { return needsTitanoxArm_; }
    [[nodiscard]] bool       AdoptedTargetTeardown() const noexcept { return adoptedTargetTeardown_; }

    [[nodiscard]] void* OriginalRaw() const noexcept {
        return originalSlot_ ? originalSlot_->load(std::memory_order_acquire) : nullptr;
    }

    [[nodiscard]] Detail::OriginalSlot OriginalSlotRef() const noexcept {
        return originalSlot_;
    }

private:
    friend class HookHub;
    friend class SmartRouter;

    ChainHandle(uint64_t                           subId,
                Status                             st,
                void*                              target,
                int32_t                            priority,
                Detail::OriginalSlot               origSlot,
                std::shared_ptr<std::atomic<bool>> activeFlag,
                bool                               reused,
                uint8_t                            ownerTag              = 0u,
                EngineHint                         installedEngine       = EngineHint::Auto,
                bool                               needsTitanoxArm       = false,
                bool                               adoptedTargetTeardown = false) noexcept
        : subscriptionId_(subId)
        , status_(st)
        , target_(target)
        , priority_(priority)
        , originalSlot_(std::move(origSlot))
        , activeFlag_(std::move(activeFlag))
        , reusedExisting_(reused)
        , ownerTag_(ownerTag)
        , installedEngine_(installedEngine)
        , needsTitanoxArm_(needsTitanoxArm)
        , adoptedTargetTeardown_(adoptedTargetTeardown) {}

    uint64_t                           subscriptionId_        = 0u;
    Status                             status_                = Status::NotFound;
    void*                              target_                = nullptr;
    int32_t                            priority_              = 0;
    Detail::OriginalSlot               originalSlot_;
    std::shared_ptr<std::atomic<bool>> activeFlag_;
    bool                               reusedExisting_        = false;
    uint8_t                            ownerTag_              = 0u;
    EngineHint                         installedEngine_       = EngineHint::Auto;
    bool                               needsTitanoxArm_       = false;
    bool                               adoptedTargetTeardown_ = false;
};

// -----------------------------------------------------------------------------
// HookHub: RCU Priority Hook Chains & Zero-JIT Slot Multiplexer
// -----------------------------------------------------------------------------
class HookHub {
public:
    template <typename Signature>
    using CallbackFn = typename CallbackTraits<Signature>::CallbackFn;

    // Attach a priority-ordered subscriber (lower `priority` runs first) to `target`.
    // Subscribers #2..#N on an already-hooked target spend 0 additional backend/Titanox slots.
    // Removing the last subscriber cleanly unhooks `target` after Quiescence.
    template <typename Signature>
    [[nodiscard]] static ChainHandle Attach(
        void*                   target,
        int32_t                 priority,
        CallbackFn<Signature>   cb,
        void*                   userData = nullptr,
        InstallOptions          opts     = {}) {
        return AttachImpl<Signature>(target, priority, cb, userData, opts, false);
    }

    // Attach a one-shot subscriber that fires at most once and auto-detaches
    // immediately after the first invocation completes.
    template <typename Signature>
    [[nodiscard]] static ChainHandle AttachOneShot(
        void*                   target,
        int32_t                 priority,
        CallbackFn<Signature>   cb,
        void*                   userData = nullptr,
        InstallOptions          opts     = {}) {
        return AttachImpl<Signature>(target, priority, cb, userData, opts, true);
    }

    // Telemetry & inspection
    [[nodiscard]] static size_t ActiveTargetCount() noexcept;
    [[nodiscard]] static size_t ActiveSubscriberCount() noexcept;
    [[nodiscard]] static size_t SlotsSaved() noexcept;
    [[nodiscard]] static bool   IsTargetHooked(void* target) noexcept;
    [[nodiscard]] static size_t SubscriberCount(void* target) noexcept;

    // Detach and unhook every HookHub-managed target (also hooked into Sx::Shutdown()).
    static void Shutdown() noexcept;

private:
    friend class SmartRouter;

    template <typename Signature>
    [[nodiscard]] static ChainHandle AttachImpl(
        void*                   target,
        int32_t                 priority,
        CallbackFn<Signature>   cb,
        void*                   userData,
        InstallOptions          opts,
        bool                    oneShot) {
        using Pool = Detail::SignaturePool<Signature>;

        Detail::HubAttachParams params{};
        params.key             = target;
        params.armTarget       = target;
        params.signatureTag    = &Pool::kTag;
        params.backing         = Detail::HubBacking::Native;
        params.priority        = priority;
        params.callback        = Detail::FnPtrToVoid(cb);
        params.userData        = userData;
        params.installOpts     = opts;
        params.oneShot         = oneShot;
        params.needsTitanoxArm = (SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN);
        params.slotsBase       = Pool::Slots();
        params.stubsTable      = Pool::Stubs();
        params.poolCapacity    = Pool::kPoolSize;

        Detail::HubAttachResult res = Detail::AttachToHub(params);
        return ChainHandle(res.subscriptionId,
                           res.status,
                           res.target,
                           priority,
                           std::move(res.originalSlot),
                           std::move(res.activeFlag),
                           res.reusedExisting,
                           res.ownerTag,
                           res.installedEngine,
                           res.needsTitanoxArm,
                           res.adoptedTargetTeardown);
    }

    // Internal helper used by SmartRouter to multiplex custom backends (VTable / ICall)
    // and wire up OneShot, target-level budget notifications, and pre-published originals.
    template <typename Signature>
    [[nodiscard]] static ChainHandle AttachBacked(
        void*                             key,
        void*                             armTarget,
        Detail::HubBacking                backing,
        int32_t                           priority,
        CallbackFn<Signature>             cb,
        void*                             userData,
        InstallOptions                    opts,
        bool                              oneShot,
        bool                              needsTitanoxArm,
        uint8_t                           ownerTag,
        Detail::CustomInstallFn           customInstall,
        Detail::CustomRemoveFn            customRemove,
        void*                             customCtx,
        Detail::OnDetachFn                onDetach,
        void*                             onDetachCtx,
        Detail::OnDetachFn                onTargetTeardown     = nullptr,
        void*                             onTargetTeardownCtx  = nullptr,
        std::atomic<std::atomic<void*>*>* earlyOriginalSlotOut = nullptr) {
        using Pool = Detail::SignaturePool<Signature>;

        Detail::HubAttachParams params{};
        params.key                  = key;
        params.armTarget            = armTarget;
        params.signatureTag         = &Pool::kTag;
        params.backing              = backing;
        params.priority             = priority;
        params.callback             = Detail::FnPtrToVoid(cb);
        params.userData             = userData;
        params.installOpts          = opts;
        params.oneShot              = oneShot;
        params.needsTitanoxArm      = needsTitanoxArm;
        params.ownerTag             = ownerTag;
        params.slotsBase            = Pool::Slots();
        params.stubsTable           = Pool::Stubs();
        params.poolCapacity         = Pool::kPoolSize;
        params.customInstall        = customInstall;
        params.customRemove         = customRemove;
        params.customCtx            = customCtx;
        params.onDetach             = onDetach;
        params.onDetachCtx          = onDetachCtx;
        params.onTargetTeardown     = onTargetTeardown;
        params.onTargetTeardownCtx  = onTargetTeardownCtx;
        params.earlyOriginalSlotOut = earlyOriginalSlotOut;

        Detail::HubAttachResult res = Detail::AttachToHub(params);
        return ChainHandle(res.subscriptionId,
                           res.status,
                           res.target,
                           priority,
                           std::move(res.originalSlot),
                           std::move(res.activeFlag),
                           res.reusedExisting,
                           res.ownerTag,
                           res.installedEngine,
                           res.needsTitanoxArm,
                           res.adoptedTargetTeardown);
    }
};

} // namespace Sx::Hook
