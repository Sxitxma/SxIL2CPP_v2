#pragma once

#include "../Platform/Platform.hpp"
#include "Quiescence.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace Sx::Hook {

enum class Backend : uint8_t {
    None      = 0,
    MinHook   = 1,
    Dobby     = 2,
    Titanox   = 3,
    Substrate = 4,
};

enum class Status : uint8_t {
    Ok              = 0,
    AlreadyHooked   = 1,
    NotFound        = 2,
    LimitReached    = 3,
    BackendFailed   = 4,
    InvalidArgument = 5,
    Unsupported     = 6,
};

// Optional engine selection hint (primarily for Non-Jailbroken iOS Titanox).
//   Auto     : Platform default (MinHook / Dobby / Substrate; Titanox HW on Non-JB iOS).
//   Hardware : ARM64 hardware breakpoint engine on Non-JB iOS (fast, strict 6-slot limit).
//   Page     : NX page-fault engine on Non-JB iOS (0 HW slots, best for cold/infrequent hooks).
enum class EngineHint : uint8_t {
    Auto     = 0,
    Hardware = 1,
    Page     = 2,
};

struct InstallOptions {
    EngineHint engine = EngineHint::Auto;
};

struct HookInfo {
    std::string name;
    void*       target   = nullptr;
    void*       detour   = nullptr;
    void*       original = nullptr;
    bool        enabled  = false;
};

struct Telemetry {
    size_t   activeHooks        = 0;
    size_t   activeHwHooks      = 0;
    size_t   maxHwHooks         = 0;
    uint64_t exceptionsHandled  = 0;
    uint64_t strayBreakpoints   = 0;
    uint64_t foreignBreakpoints = 0;
    uint64_t lastForeignPc      = 0;
    uint64_t handlerBusyMs      = 0;
};

using HookTelemetry = Telemetry;

[[nodiscard]] Backend   ActiveBackend() noexcept;
[[nodiscard]] size_t    MaxHooks() noexcept;
[[nodiscard]] size_t    ActiveHookCount() noexcept;
[[nodiscard]] Telemetry GetTelemetry() noexcept;

Status Init();
void   Shutdown();

// Install a named hook.
// NOTE: On non-jailbroken iOS (Titanox), `*originalOut` and `Original(name)` point
// to `target` without a rewritten trampoline. NEVER invoke raw original pointers
// directly on Titanox (doing so infinitely re-triggers the breakpoint/page fault);
// use `Sx::Hook::CallOriginal<Fn>(target, origFn, args...)`, `OriginalCallGuard`,
// `ScopedHook::Original(...)`, `HookHub`, or `SmartRouter::CallMethodOriginal`.
Status Install(std::string_view name,
               void*            target,
               void*            detour,
               void**           originalOut = nullptr,
               EngineHint       engine      = EngineHint::Auto);
Status Install(std::string_view name,
               void*            target,
               void*            detour,
               EngineHint       engine);
Status Install(std::string_view      name,
               void*                 target,
               void*                 detour,
               const InstallOptions& options,
               void**                originalOut = nullptr);
Status Enable(std::string_view name);
Status Disable(std::string_view name);
Status Remove(std::string_view name);
Status RemoveAll();

[[nodiscard]] bool                    IsHooked(std::string_view name);
[[nodiscard]] void*                   Original(std::string_view name);
[[nodiscard]] std::optional<HookInfo> GetInfo(std::string_view name);
[[nodiscard]] std::vector<HookInfo>   ListHooks();

// Quiescence integration for safe unhooking / DLL unload draining.
[[nodiscard]] QuiescenceSlot&                 GlobalQuiescenceSlot() noexcept;
[[nodiscard]] std::shared_ptr<QuiescenceSlot> GetQuiescenceSlot(std::string_view name);
void                                          SetQuiescenceTimeoutMs(uint32_t timeoutMs) noexcept;
[[nodiscard]] uint32_t                        GetQuiescenceTimeoutMs() noexcept;

namespace Detail {

using OriginalSlot      = std::shared_ptr<std::atomic<void*>>;
using QuiescenceSlotPtr = std::shared_ptr<QuiescenceSlot>;

// On non-jailbroken iOS (Titanox), arms a one-shot single-step pass-through for
// the target on the current thread so calling original does not re-trigger the
// hardware breakpoint or NX page fault. Returns a unique non-zero token (0 if
// invalid, not hooked, stack full, or on non-Titanox backends).
[[nodiscard]] uint64_t ArmOriginalCallToken(void* target) noexcept;

// Cancels ONLY the specific armed frame identified by `token` on the current
// thread (safe under nested same-target calls; no-op if already consumed or 0).
void DisarmOriginalCallToken(uint64_t token) noexcept;

// Convenience boolean wrapper around ArmOriginalCallToken().
bool ArmOriginalCall(void* target) noexcept;

// Cancels the most recent unconsumed ArmOriginalCall(target) frame on the
// current thread. Prefer OriginalCallGuard / DisarmOriginalCallToken for
// nested same-target safety. No-op on non-Titanox backends.
void DisarmOriginalCall(void* target) noexcept;

// Slow-path fallback used only if a detour fires during the brief Dobby/Substrate
// install window before the trampoline pointer is stored into the shared slot.
[[nodiscard]] void* ResolveOriginalSlow(const OriginalSlot& slot) noexcept;

// Installs a hook bound to a shared atomic original-pointer slot so ScopedHook
// never observes a stale or freed trampoline across Disable() -> Enable().
Status InstallWithSlot(std::string_view name,
                       void*            target,
                       void*            detour,
                       OriginalSlot&    slotInOut,
                       EngineHint       engine = EngineHint::Auto);

// Installs a hook bound to both an atomic original-pointer slot and a shared
// QuiescenceSlot so Remove() / RemoveAll() / Shutdown() wait safely for
// in-flight detours before freeing trampolines or unloading modules.
Status InstallWithSlot(std::string_view   name,
                       void*              target,
                       void*              detour,
                       OriginalSlot&      slotInOut,
                       QuiescenceSlotPtr& quiescenceInOut,
                       EngineHint         engine = EngineHint::Auto);

template <typename T>
struct FunctionPointerTraits {
    using FnPtr = T;
};

template <typename R, typename... A>
struct FunctionPointerTraits<R(A...)> {
    using FnPtr = R (*)(A...);
};

template <typename R, typename... A>
struct FunctionPointerTraits<R(A..., ...)> {
    using FnPtr = R (*)(A..., ...);
};

template <typename Fn>
struct ReturnTypeOf;

template <typename R, typename... A>
struct ReturnTypeOf<R (*)(A...)> {
    using Type = R;
};

template <typename R, typename... A>
struct ReturnTypeOf<R (*)(A..., ...)> {
    using Type = R;
};

} // namespace Detail

// -----------------------------------------------------------------------------
// OriginalCallGuard: RAII single-step pass-through guard for Titanox detours
// -----------------------------------------------------------------------------
// Arms Titanox single-step pass-through with a unique per-frame token in the
// constructor and disarms ONLY that exact token in the destructor (safe under
// nested same-target calls, C++ exceptions, and Titanox PAGE RX-window skips).
// Zero-overhead no-op on non-Titanox backends.
class OriginalCallGuard {
public:
    explicit OriginalCallGuard(void* target) noexcept
        : token_(target != nullptr ? Detail::ArmOriginalCallToken(target) : 0u) {}

    ~OriginalCallGuard() noexcept {
        if (token_ != 0u) {
            Detail::DisarmOriginalCallToken(token_);
        }
    }

    OriginalCallGuard(const OriginalCallGuard&)            = delete;
    OriginalCallGuard& operator=(const OriginalCallGuard&) = delete;

    OriginalCallGuard(OriginalCallGuard&& other) noexcept
        : token_(std::exchange(other.token_, uint64_t{0})) {}

    OriginalCallGuard& operator=(OriginalCallGuard&& other) noexcept {
        if (this != &other) {
            if (token_ != 0u) {
                Detail::DisarmOriginalCallToken(token_);
            }
            token_ = std::exchange(other.token_, uint64_t{0});
        }
        return *this;
    }

    [[nodiscard]] bool IsArmed() const noexcept { return token_ != 0u; }

private:
    uint64_t token_ = 0u;
};

// -----------------------------------------------------------------------------
// CallOriginal<Fn>(target, origFn, args...): Portable Safe Original Invoker
// -----------------------------------------------------------------------------
// Accepts either a function pointer type `Ret(*)(Args...)` or function type
// `Ret(Args...)`. Arguments are evaluated BEFORE entering CallOriginal so
// Titanox single-step arming executes immediately prior to the indirect call
// with PAC signing on arm64e and RAII OriginalCallGuard cleanup.
template <typename Fn, typename... Args>
auto CallOriginal(void* target, void* origFn, Args&&... args)
    -> typename Detail::ReturnTypeOf<typename Detail::FunctionPointerTraits<Fn>::FnPtr>::Type {
    using FnPtr = typename Detail::FunctionPointerTraits<Fn>::FnPtr;
    using Ret   = typename Detail::ReturnTypeOf<FnPtr>::Type;

    void* fn = origFn;
#if SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
    if (fn == nullptr) {
        fn = target;
    }
#endif
    if (fn == nullptr) {
        if constexpr (std::is_void_v<Ret>) {
            return;
        } else if constexpr (std::is_default_constructible_v<Ret>) {
            return Ret{};
        } else {
            std::abort();
        }
    }

    fn = SX_SIGN_PAC_FN(fn);
#if SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
    OriginalCallGuard guard(target != nullptr ? target : fn);
#else
    (void)target;
#endif
    return reinterpret_cast<FnPtr>(reinterpret_cast<uintptr_t>(fn))(std::forward<Args>(args)...);
}

// -----------------------------------------------------------------------------
// ScopedHook<Ret(Args...)>: Move-only RAII typed hook wrapper
// -----------------------------------------------------------------------------
template <typename Signature>
class ScopedHook;

template <typename Ret, typename... Args>
class ScopedHook<Ret(Args...)> {
public:
    using FnPtr = Ret (*)(Args...);

    ScopedHook() noexcept = default;

    ScopedHook(std::string_view name,
               void*            target,
               FnPtr            detour,
               EngineHint       engine = EngineHint::Auto) {
        InstallHook(name, target, reinterpret_cast<void*>(detour), engine);
    }

    ScopedHook(std::string_view name,
               void*            target,
               void*            detour,
               EngineHint       engine = EngineHint::Auto) {
        InstallHook(name, target, detour, engine);
    }

    ~ScopedHook() {
        Reset();
    }

    ScopedHook(const ScopedHook&)            = delete;
    ScopedHook& operator=(const ScopedHook&) = delete;

    ScopedHook(ScopedHook&& other) noexcept
        : name_(std::move(other.name_))
        , target_(std::exchange(other.target_, nullptr))
        , originalSlot_(std::move(other.originalSlot_))
        , quiescenceSlot_(std::move(other.quiescenceSlot_))
        , status_(std::exchange(other.status_, Status::NotFound))
        , active_(std::exchange(other.active_, false)) {}

    ScopedHook& operator=(ScopedHook&& other) noexcept {
        if (this != &other) {
            Reset();
            name_           = std::move(other.name_);
            target_         = std::exchange(other.target_, nullptr);
            originalSlot_   = std::move(other.originalSlot_);
            quiescenceSlot_ = std::move(other.quiescenceSlot_);
            status_         = std::exchange(other.status_, Status::NotFound);
            active_         = std::exchange(other.active_, false);
        }
        return *this;
    }

    Status InstallHook(std::string_view name,
                       void*            target,
                       void*            detour,
                       EngineHint       engine = EngineHint::Auto) {
        Reset();
        name_.assign(name.data(), name.size());
        target_         = target;
        originalSlot_   = std::make_shared<std::atomic<void*>>(nullptr);
        quiescenceSlot_ = std::make_shared<QuiescenceSlot>();
        status_         = Detail::InstallWithSlot(name_, target_, detour, originalSlot_, quiescenceSlot_, engine);
        active_         = (status_ == Status::Ok);
        if (!active_) {
            name_.clear();
            target_ = nullptr;
            originalSlot_.reset();
            quiescenceSlot_.reset();
        }
        return status_;
    }

    void Reset() {
        if (active_) {
            (void)Remove(name_);
            active_ = false;
        }
        name_.clear();
        target_ = nullptr;
        originalSlot_.reset();
        quiescenceSlot_.reset();
    }

    // Invokes the original function. Arguments are evaluated before entering
    // Original() so Titanox single-step arming (via RAII OriginalCallGuard) runs
    // immediately before the indirect call with zero intervening user code.
    Ret Original(Args... args) const {
        void* fn = originalSlot_ ? originalSlot_->load(std::memory_order_acquire) : nullptr;
        if (fn == nullptr && originalSlot_) {
            fn = Detail::ResolveOriginalSlow(originalSlot_);
        }
#if SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
        if (fn == nullptr) {
            fn = target_;
        }
#endif
        if (fn == nullptr) {
            if constexpr (std::is_void_v<Ret>) {
                return;
            } else if constexpr (std::is_default_constructible_v<Ret>) {
                return Ret{};
            } else {
                std::abort();
            }
        }
        fn = SX_SIGN_PAC_FN(fn);
#if SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
        OriginalCallGuard guard(target_ != nullptr ? target_ : fn);
#endif
        return reinterpret_cast<FnPtr>(reinterpret_cast<uintptr_t>(fn))(std::forward<Args>(args)...);
    }

    [[nodiscard]] bool             IsActive() const noexcept { return active_; }
    [[nodiscard]] Status           GetStatus() const noexcept { return status_; }
    [[nodiscard]] std::string_view Name() const noexcept { return name_; }
    [[nodiscard]] void*            Target() const noexcept { return target_; }
    [[nodiscard]] void*            OriginalPtr() const noexcept {
        return originalSlot_ ? originalSlot_->load(std::memory_order_acquire) : nullptr;
    }
    // WARNING: On non-jailbroken iOS (Titanox), do NOT invoke OriginalFn() directly
    // without an active OriginalCallGuard(Target()); prefer Original(args...) instead.
    [[nodiscard]] FnPtr OriginalFn() const noexcept {
        return reinterpret_cast<FnPtr>(reinterpret_cast<uintptr_t>(SX_SIGN_PAC_FN(OriginalPtr())));
    }
    [[nodiscard]] QuiescenceGuard EnterQuiescence() const noexcept {
        return QuiescenceGuard(quiescenceSlot_.get());
    }
    [[nodiscard]] QuiescenceSlot* GetQuiescenceSlot() const noexcept {
        return quiescenceSlot_.get();
    }
    [[nodiscard]] explicit operator bool() const noexcept { return active_; }

private:
    std::string               name_;
    void*                     target_ = nullptr;
    Detail::OriginalSlot      originalSlot_;
    Detail::QuiescenceSlotPtr quiescenceSlot_;
    Status                    status_ = Status::NotFound;
    bool                      active_ = false;
};

} // namespace Sx::Hook
