---
title: "HookHub"
tags:
  - sxil2cpp
  - hooking
  - rcu
  - multiplexing
  - zero-jit
  - non-jb-ios
aliases:
  - HookHub
  - HookContext
  - ChainHandle
  - CallbackTraits
  - HookHub.hpp
layer: "06 - Hooking & Memory"
header: "include/SxIL2CPP/Hooking/HookHub.hpp"
namespace: "Sx::Hook"
toggle: "SX_ENABLE_HOOKS (Default: 1)"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# `HookHub` (Zero-JIT RCU Priority Hook Chains & Slot Multiplexer)

> [!NOTE]
> **Plain-English Overview**
> In complex mods (or when combining gameplay mods with [Tracer](../07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md), [Watch](../07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md), or multiple independent features), two modules often want to hook the exact same function. Installing two native hooks on one address fails (`Status::AlreadyHooked`) or wastes precious hardware breakpoints on Non-JB iOS.
>
> `Sx::Hook::HookHub` solves this with a **compile-time zero-JIT stub pool** (`kHookHubSlotsPerSignature = 32` static `__TEXT` functions per unique C++ signature—100% W^X and `arm64e` PAC safe!) combined with **lock-free RCU priority subscriber chains**. Subscribers `#2..#N` attaching to an already-hooked target spend **0 additional backend/Titanox slots**, run in deterministic ascending `priority` order, can override returns (`SkipOriginal(val)`), halt downstream listeners (`StopPropagation()`), or auto-detach after firing once (`AttachOneShot`).

> [!NOTE]
> **4-Platform & Unity 2018–6000+ Compatibility**
> - **100% Zero-JIT / W^X / `arm64e` PAC Safe:** Unlike trampoline-generating hook multiplexers that call `mmap(PROT_READ|PROT_WRITE|PROT_EXEC)` (which is **forbidden on Non-JB iOS** and flagged by anti-cheats on Android/Windows), `Detail::SignaturePool<Ret(Args...)>` instantiates 32 compile-time `Stub<0>..Stub<31>` functions directly inside signed `__TEXT` code!
> - **Non-JB iOS (Titanox 6-Hook Budget):** Massive slot multiplier! Attaching 5 independent features to `Player::Update` consumes **only 1** Titanox slot (`SlotsSaved() == 4`), `HookContext::Target()` is populated across `VTable`, `ICall`, and `Native` backings, and `HookContext::Original(args...)` automatically guards the indirect call with token-based `OriginalCallGuard` + `SX_SIGN_PAC_FN` (safe under nested same-target calls, C++ exceptions, and `arm64e` PAC).
> - **Distinct Backings & LIFO Teardown Safety:** `Detail::HubBacking` separates `Native`, `Custom`, `VTable`, and `ICall` so `TargetKey` never collides between `ICall` and `VTable` hooks on the same `MethodInfo*`. `AttachToHub` always calls `Hook::Init()` before registering `HookHub::Shutdown` (even when the first hook is `VTable`/`ICall`), guaranteeing `HookHub::Shutdown` drains before `Hook::Shutdown` tears down Titanox/MinHook/Dobby in LIFO order.
> - **Zero Mutexes on the Hot Detour Path:** `SignaturePool::Dispatch()` acquires a cache-line-striped [QuiescenceGuard](Quiescence.md) and performs a single `std::atomic::load(memory_order_acquire)` of `const ChainSnapshot*`. Supports non-default-constructible `Ret` cleanly without `-Wreturn-type` warnings (`std::abort()` only if `fn == nullptr` or uninitialized skipped return). Mutating subscribers (`Attach` / `Detach` / `OneShot` cleanup) builds a new sorted `ChainSnapshot`, atomically publishes it, and reclaims retired snapshots only after `WaitForQuiescence` confirms `IsIdle()` (or quarantines a slot if a hung thread times out—zero use-after-free!).
> - **Pre-Publication & Target-Level Teardown:** `HubAttachParams` supports `earlyOriginalSlotOut` (populated before hook activation so `SmartRouter::HookMethodDirect` and in-place handles avoid activation races), `ownerTag` / `installedEngine` / `needsTitanoxArm` metadata (so shared slots preserve the actual installed tier), and `onTargetTeardown` (so tier budgets release once per target, not per subscriber).
> - **Android Non-Root, BlueStacks, Windows, Linux, Jailbroken iOS:** Works identically across all 4 platforms and Unity 2018–6000+.

---

## Complete API Reference

### Constants & `CallbackTraits<Signature>`

```cpp
inline constexpr size_t kHookHubSlotsPerSignature = 32u;

template <typename Ret, typename... Args>
struct CallbackTraits<Ret(Args...)> {
    using Context    = HookContext<Ret(Args...)>;
    using CallbackFn = void (*)(Context&, Args...);
    using FnPtr      = Ret (*)(Args...);
};
```

---

### `Sx::Hook::HookContext<Ret(Args...)>`

Passed by reference as the first parameter to every subscriber callback (`void(HookContext<Ret(Args...)>& ctx, Args...)`).

| Method | Description |
| --- | --- |
| `void SkipOriginal() noexcept` | Prevents `HookHub` from automatically invoking the original function after the subscriber chain completes (for `Ret != void`, returns `ReturnValue()` if set, else default-constructed `Ret{}`). |
| `void SkipOriginal(U&& value)` (`!is_void_v<Ret>`) | Marks original skipped **and** sets the return value to deliver to the caller. |
| `void SetReturnValue(U&& value)` (`!is_void_v<Ret>`) | Sets/overrides the return value stored on the context — works **both** with `SkipOriginal()` and without it (when `!IsSkipped()`, `Dispatch` invokes `Original(args...)` for its side effects and then returns `ReturnValue()`). |
| `bool HasReturnValue() const noexcept` (`!is_void_v<Ret>`) | Returns `true` if a return value was emplaced. |
| `const U& ReturnValue() const noexcept` / `U& ReturnValue() noexcept` | Accesses the emplaced return value. |
| `bool IsSkipped() const noexcept` | Returns whether any subscriber called `SkipOriginal()`. |
| `void StopPropagation() noexcept` | Prevents any lower-priority subscribers later in the chain from running for this invocation. |
| `bool IsStopped() const noexcept` | Returns whether `StopPropagation()` was called. |
| `void* Target() const noexcept` | Returns the hooked target address — populated for **`VTable`**, **`ICall`**, and **`Native`** hooks (pre-published before custom install). |
| `void* UserData() const noexcept` / `template <typename T> T UserDataAs() const noexcept` | Returns subscriber's per-subscription `userData` pointer (automatically switched before each subscriber in the chain!). |
| `void* OriginalRaw() const noexcept` | Loads the original/trampoline pointer atomically (with `ResolveHubOriginalSlow` fallback). |
| `Ret Original(Args... args) const` | Invokes the underlying original function directly from inside your callback (e.g., to inspect or modify its return value, then call `ctx.SkipOriginal(modifiedRet)`). Uses token-based `OriginalCallGuard` (Titanox) + `SX_SIGN_PAC_FN` (`arm64e`) with null/non-default-constructible `Ret` guards! |

---

### `Sx::Hook::ChainHandle`

Move-only RAII subscription handle returned by `HookHub::Attach` / `AttachOneShot`. Destroying the last `ChainHandle` for a target automatically unhooks the underlying backend after [Quiescence](Quiescence.md) draining (and if destroyed *inside* its own detour, defers teardown via `pendingCleanup` until `QuiescenceGuard` releases!).

| Method | Description |
| --- | --- |
| `ChainHandle() noexcept = default` / `~ChainHandle() noexcept` | Default construction & automatic `Reset()` on destruction. |
| `ChainHandle(ChainHandle&&)` / `operator=(ChainHandle&&)` | Move-only transfer of subscription ownership. |
| `void Reset() noexcept` | Detaches this subscriber cleanly (`noexcept`). |
| `bool IsActive() const noexcept` / `explicit operator bool() const noexcept` | `true` iff subscribed and not yet detached (returns `false` automatically after a one-shot fires!). |
| `Status GetStatus() const noexcept` | Returns `Status::Ok`, `Status::InvalidArgument` (e.g., signature mismatch on an already-hooked target), `Status::LimitReached` (all 32 slots for this signature busy or Titanox HW full), or `Status::BackendFailed`. |
| `void* Target() const noexcept` | Target pointer passed to `Attach()`. |
| `int32_t Priority() const noexcept` | Configured priority (`lower` runs first; ties broken by registration order). |
| `bool SharedExistingSlot() const noexcept` | `true` if this subscription reused an existing hook (spent **0** backend/HW slots!). |
| `uint8_t OwnerTag() const noexcept` / `EngineHint InstalledEngine() const noexcept` / `bool NeedsTitanoxArm() const noexcept` / `bool AdoptedTargetTeardown() const noexcept` | Inspects the underlying slot's effective owner tier, Titanox engine, arming requirement, and target-level teardown adoption. |
| `void* OriginalRaw() const noexcept` | Loads current trampoline/original function pointer. |
| `Detail::OriginalSlot OriginalSlotRef() const noexcept` | Shared atomic original slot reference. |

---

### `Sx::Hook::HookHub` (Static Multiplexer Facade)

| Signature | Description |
| --- | --- |
| `template <typename Sig> static ChainHandle Attach(void* target, int32_t priority, CallbackFn<Sig> cb, void* userData = nullptr, InstallOptions opts = {})` | Attaches a priority-ordered subscriber (`lower priority` runs first) to `target`. Subscribers `#2..#N` spend 0 extra slots! |
| `template <typename Sig> static ChainHandle AttachOneShot(void* target, int32_t priority, CallbackFn<Sig> cb, void* userData = nullptr, InstallOptions opts = {})` | Attaches a subscriber guarded by an atomic `oneShotFlag` that executes **at most once** across all threads and auto-detaches immediately after the call finishes (unhooking `target` if it was the sole subscriber). |
| `static size_t ActiveTargetCount() noexcept` | Count of distinct currently hooked targets managed by `HookHub`. |
| `static size_t ActiveSubscriberCount() noexcept` | Total active subscribers across all targets. |
| `static size_t SlotsSaved() noexcept` | Total backend/HW slots saved via multiplexing (`sum(subscribers - 1)`). |
| `static bool IsTargetHooked(void* target) noexcept` | Checks whether `target` (PAC-stripped) is currently hooked via `HookHub` native backing. |
| `static size_t SubscriberCount(void* target) noexcept` | Number of active subscribers on `target`. |
| `static void Shutdown() noexcept` | Detaches and tears down every `HookHub`-managed target cleanly (automatically registered with [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md)). |

---

## Real-World C++20 Examples

### 1. Priority Chain: Logger (`-10`) + Damage Modifier (`0`) + God-Mode Blocker (`+10`) on One Slot

```cpp
#include "./SxIL2CPP_v2/hooks.h"

using DamageSig = float(Il2CppObject* self, float rawDmg, const MethodInfo* mi);

// Priority -10: Telemetry runs first and lets the chain continue
void LogIncomingDamage(Sx::Hook::HookContext<DamageSig>& ctx,
                       Il2CppObject* self, float rawDmg, const MethodInfo*) {
    SX_LOG_INFO("Combat", "Entity %p taking %.1f damage", self, rawDmg);
}

// Priority +10: God-mode intercepts local player, skips original & stops chain
void GodModeFilter(Sx::Hook::HookContext<DamageSig>& ctx,
                   Il2CppObject* self, float /*rawDmg*/, const MethodInfo*) {
    auto* localPlayerPtr = ctx.UserDataAs<Il2CppObject**>();
    if (localPlayerPtr && self == *localPlayerPtr) {
        ctx.SkipOriginal(0.0f); // Returns 0 damage without calling Original()!
        ctx.StopPropagation();
    }
}

void AttachCombatChain(void* applyDamageAddr, Il2CppObject** localPlayerRef) {
    using Sx::Hook::HookHub;
    static auto hLog = HookHub::Attach<DamageSig>(applyDamageAddr, -10, &LogIncomingDamage);
    static auto hGod = HookHub::Attach<DamageSig>(applyDamageAddr, +10, &GodModeFilter, localPlayerRef);

    // hGod.SharedExistingSlot() == true -> 0 additional Titanox/MinHook/Dobby slots used!
    SX_LOG_INFO("Hub", "Slots saved: %zu", HookHub::SlotsSaved());
}
```

### 2. Post-Hook Return Transformation + `AttachOneShot` Session Token Capture

```cpp
using GetTokenSig = Il2CppString*(Il2CppObject* client, const MethodInfo* mi);

void CaptureTokenOnce(Sx::Hook::HookContext<GetTokenSig>& ctx,
                      Il2CppObject* client, const MethodInfo* mi) {
    // Call original explicitly to inspect its return value, then forward it cleanly
    Il2CppString* token = ctx.Original(client, mi);
    SX_LOG_INFO("Auth", "Captured one-time session token: %s", Sx::System::String(token).ToUtf8().c_str());
    ctx.SkipOriginal(token); // Prevent HookHub from calling Original() a second time!
}

void ArmTokenSniffer(void* getTokenAddr) {
    // Fires ONCE and immediately unhooks getTokenAddr — freeing the slot automatically!
    static auto oneShot = Sx::Hook::HookHub::AttachOneShot<GetTokenSig>(
        getTokenAddr, 0, &CaptureTokenOnce, nullptr,
        Sx::Hook::InstallOptions{Sx::Hook::EngineHint::Page});
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Always Call `ctx.SkipOriginal(ret)` After Calling `ctx.Original(...)` Yourself!**
> By default, after all subscribers finish, `HookHub` automatically calls `ctx.Original(args...)` once unless `ctx.IsSkipped()` is `true`. If your callback calls `ctx.Original(...)` itself (to inspect or modify the return value), you **must** call `ctx.SkipOriginal(result)` (or `ctx.SkipOriginal()` for `void`)—otherwise the original function will execute **twice**!

> [!CAUTION]
> **Every Subscriber on the Same Target Must Use the Exact Same `Signature`**
> `HookHub` keys stub pools by `&Detail::SignaturePool<Signature>::kTag`. Attaching a second subscriber to the same `target` with a mismatched C++ signature returns `Status::InvalidArgument` to prevent ABI stack corruption.

> [!NOTE]
> **32 Simultaneous Distinct Targets per Unique C++ Signature**
> Each distinct C++ function signature (`Ret(Args...)`) has a compile-time pool of `kHookHubSlotsPerSignature = 32` static stubs. Unlimited subscribers can share each target, and targets with *different* signatures each have their own 32-slot pool. If a target is unhooked cleanly (quiesced), its stub slot is immediately recycled; if quiescence times out on a hung thread, the slot is safely quarantined rather than causing a use-after-free.

---

## Cross-References (XRefs)

- **Layer MOC:** [_Hooking & Memory MOC](_Hooking%20&%20Memory%20MOC.md)
- **Built On Top Of `HookHub`:** [SmartRouter & ICallHook](SmartRouter%20&%20ICallHook.md)
- **Direct Dependencies:** [Hook & ScopedHook](Hook%20&%20ScopedHook.md) · [Quiescence](Quiescence.md) · [Titanox Non-JB iOS](Titanox%20Non-JB%20iOS.md) · [Platform & ABI](../02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md)
- **Budget Strategy:** [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) · [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)
