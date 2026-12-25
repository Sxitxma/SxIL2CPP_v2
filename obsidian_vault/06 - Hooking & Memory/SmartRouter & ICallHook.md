---
title: "SmartRouter & ICallHook"
tags:
  - sxil2cpp
  - hooking
  - smartrouter
  - icall
  - zero-hw-slot
  - abi
aliases:
  - SmartRouter
  - ICallHook
  - SmartHookHandle
  - SmartHookOptions
  - HookTier
  - HookFreq
  - TierBudget
  - CallMethodOriginal
  - SmartRouter.hpp
layer: "06 - Hooking & Memory"
header: "include/SxIL2CPP/Hooking/SmartRouter.hpp"
namespace: "Sx::Hook"
toggle: "SX_ENABLE_HOOKS (Default: 1)"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# `SmartRouter`, `ICallHook` & `CallMethodOriginal`

> [!NOTE]
> **Plain-English Overview**
> `include/SxIL2CPP/Hooking/SmartRouter.hpp` is the **recommended high-level hooking entry point** in SxIL2CPP_v2. Given any `Sx::Method`, `MethodInfo*`, icall string (`"UnityEngine.Time::get_deltaTime"`), or raw function address, `SmartRouter` automatically inspects the method's IL2CPP metadata flags and routes through a **zero-slot-first waterfall** (`ICall` → `VTable` → Non-JB iOS `PageFault` → Non-JB iOS `Hardware` / Inline `MinHook`/`Dobby`/`Substrate`), integrates seamlessly with [HookHub](HookHub.md) for priority chains & `OneShot` auto-unhooking across **all** tiers, and tracks real-time slot usage via `TierBudget` / `BudgetSummary()`.
>
> It also provides **`ICallHook`** (for zero-slot InternalCall interception) and **`CallMethodOriginal<Ret>(handle, args...)`** (an ABI-aware original-call invoker that automatically handles `ManagedHandle` unwrapping, IL2CPP's trailing `const MethodInfo*`, Unity `< 2021.2` static dummy `this`, and Non-JB iOS Titanox single-step arming!).

> [!NOTE]
> **4-Platform & Unity 2018–6000+ Compatibility**
> - **Automatic Tier Waterfall (`HookTier::Auto`):**
>   1. **Tier 1 (`HookTier::ICall` — 0 HW slots, 0 `.text` patch):** Selected automatically when `implFlags & kMethodImplInternalCall` (`0x1000`). For name-based `SmartRouter::InstallICall` (both raw and templated), **also tries 0-slot `il2cpp_add_internal_call` FIRST under default `HookTier::Auto`** (as well as `ZeroSlotOnly` and `ICall`), backed by a canonical `icallName -> originalTarget` registry (cleared on `Sx::Shutdown()`) so attaching twice shares one `HookHub` slot cleanly without chaining stubs or UAF.
>   2. **Tier 2 (`HookTier::VTable` — 0 HW slots, 0 `.text` patch):** Selected automatically when `flags & MethodAttr::Virtual` or declaring class is an interface. Installs [VTableHook](VTableHook.md) with optional subclass propagation (`opts.propagateSubclasses = true`, distinct `HubBacking::VTable` key). **Never** silently routes arbitrary non-virtual AOT methods here (explicit `HookTier::VTable` IS permitted when you know Unity dispatches the method via `il2cpp_runtime_invoke`, such as `MonoBehaviour.Update`).
>   3. **Tier 3 (`HookTier::PageFault` — 0 HW slots, Non-JB iOS only):** Selected automatically on Non-JB iOS for non-virtual AOT methods when `opts.freq == HookFreq::Cold` or `HookFreq::OneShot` (or under `HookTier::ZeroSlotOnly`). Uses Titanox NX `EngineHint::Page` (up to `TITANOX_MAX_HOOKS = 256` combined hooks; cold pages only).
>   4. **Tier 4 (`HookTier::Hardware` — 1 of 6 HW slots, Non-JB iOS only):** Selected on Non-JB iOS for `Hot`/`Normal` non-virtual AOT methods. Uses Titanox ARM64 `EngineHint::Hardware`.
>   5. **Tier 5 (`HookTier::Inline` — Unlimited on Windows / Linux / Android / JB-iOS):** Uses MinHook (Windows) or Dobby/Substrate (Linux, Android Non-Root & BlueStacks, Jailbroken iOS). Explicitly rejected (`Status::Unsupported`) on Non-JB iOS.
> - **Unity 2018 – Unity 6 (6000+) ABI Bridging (`CallMethodOriginal`):**
>   - Unwraps `Sx::ManagedHandle` arguments automatically (`arg.Raw()`) and wraps `ManagedHandle` return types automatically.
>   - Injects the hidden trailing `const MethodInfo*` automatically if omitted by the caller.
>   - Injects `void* dummyThis = nullptr` automatically on static methods when `Sx::Layout().staticMethodHasDummyThis == true` (Unity `< 2021.2`)!
>   - Falls back to `h.Target()` when `OriginalRaw() == nullptr && NeedsTitanoxArm()`, PAC-signs via `SX_SIGN_PAC_FN`, and guards the indirect jump with token-based `OriginalCallGuard` on Non-JB iOS.
> - **Race-Free In-Place Install & Shared-Slot Budget Accuracy:** `SmartHookHandle::InstallMethod`, `InstallMethodDirect`, `InstallICall`, and `Install` pre-publish target, metadata, and original slots into `*this` *before* activating the underlying hook. `BudgetToken` has an RAII `~BudgetToken()` and binds to target-level `HookHub` teardown (`onTargetTeardown`), so sharing one target across mixed tiers never double-counts `TierBudget` and always reports the real underlying `ActiveTier()`. `HookContext::Target()` is populated across `VTable`, `ICall`, and `Native`.

---

## Complete API Reference

### Constants, Enums & Options

```cpp
inline constexpr uint32_t kMethodImplInternalCall = 0x1000u;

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

const char* HookTierName(HookTier tier) noexcept;
```

### `TierBudget` Struct

```cpp
struct TierBudget {
    size_t activeICall      = 0u;
    size_t activeVTable     = 0u;
    size_t activePageFault  = 0u;
    size_t activeHardware   = 0u;
    size_t activeInline     = 0u;
    size_t totalSmartHooks  = 0u;
    size_t zeroSlotHooks    = 0u; // activeICall + activeVTable + activePageFault
    size_t hubTargets       = 0u;
    size_t hubSubscribers   = 0u;
    size_t slotsSavedByHub  = 0u;
    size_t activeHwSlots    = 0u; // Titanox active HW comparators
    size_t maxHwSlots       = 0u; // Titanox max HW comparators (typically 6 on iOS, 0 elsewhere)
    size_t remainingHwSlots = 0u;
};
```

---

### `Sx::Hook::ICallHook`

Move-only RAII zero-slot InternalCall hooker.

| Signature | Description |
| --- | --- |
| `ICallHook() noexcept = default` / `~ICallHook() noexcept` | Default construction & automatic `Restore()`. |
| `ICallHook(ICallHook&&)` / `operator=(ICallHook&&)` | Move-only ownership transfer. |
| `bool Install(const MethodInfo* method, void* detour) noexcept` | Zero-slot, zero-`.text`-patch hook via `VTableHook::Install(method, detour)` (`ActiveTier() == HookTier::ICall`). |
| `bool Install(std::string_view icallName, void* detour, EngineHint fallbackEngine = EngineHint::Auto, bool zeroSlotOnly = false)` | Resolves `icallName` via `il2cpp_resolve_icall`. Prefers 0-slot `il2cpp_add_internal_call` whenever available and `fallbackEngine == EngineHint::Auto` (or `zeroSlotOnly == true`). When `zeroSlotOnly == true` and `il2cpp_add_internal_call` is absent, uses Titanox `EngineHint::Page` on Non-JB iOS or fails with `Status::Unsupported`. Pre-publishes `original_` before activating and records exact `LastStatus()`. |
| `void Restore() noexcept` | Restores `MethodInfo`, re-registers original pointer in `il2cpp_add_internal_call`, or removes native hook cleanly. |
| `template <typename Fn, typename... Args> auto CallOriginal(Args&&... args) const` | **Recommended original invoker:** Safe across all modes (`MethodInfo`, `ICallTable`, `NativeHook`) and all platforms! Automatically guards with `OriginalCallGuard` when `NeedsTitanoxArm()` is true on Non-JB iOS and PAC-signs via `SX_SIGN_PAC_FN`. |
| `IsInstalled()`, `ActiveTier()`, `LastStatus()`, `NeedsTitanoxArm()`, `Target()`, `OriginalPtr()`, `template <typename FnPtr> Original()`, `explicit operator bool()` | State, status, Titanox-arming query, and raw original pointer inspection (**warning:** never call raw `Original<FnPtr>()(...)` when `NeedsTitanoxArm()` is true!). |

---

### `Sx::Hook::SmartHookHandle` & `CallMethodOriginal`

Move-only RAII handle returned by all `SmartRouter` install methods. Releases its underlying hook/subscription and decrements `TierBudget` cleanly on `Reset()` or destruction (or automatically when a `HookFreq::OneShot` fires!).

| Signature | Description |
| --- | --- |
| `void Reset() noexcept` | Tears down hook/subscription and releases budget token. |
| `Status InstallMethod(...)` / `InstallMethodDirect<Sig>(...)` / `InstallICall(...)` / `Install(...)` | **Race-free in-place install overloads** (both raw `void*` and typed `HookHub` callbacks) that pre-publish target, metadata, and original slot into `*this` *before* activating the hook so immediate concurrent detours never observe an empty handle! |
| `bool IsActive() const noexcept` / `explicit operator bool() const noexcept` | `true` iff installed and still active (becomes `false` automatically after a typed `HookHub` `OneShot` completes!). |
| `Status GetStatus() const noexcept` | Installation result (`Status::Ok`, `Status::Unsupported`, `Status::LimitReached`, `Status::NotFound`, etc.). |
| `HookTier ActiveTier() const noexcept` / `HookTier RequestedTier() const noexcept` | Actual chosen tier vs. requested tier. |
| `void* Target() const noexcept` / `void* OriginalRaw() const noexcept` | Target code address and original/trampoline pointer. |
| `const MethodInfo* MethodInfoPtr() const noexcept` / `bool IsStaticMethod() const noexcept` / `uint32_t ParamCount() const noexcept` / `bool NeedsTitanoxArm() const noexcept` | Captured IL2CPP ABI metadata for `CallOriginal`. |
| `template <typename Ret, typename... Args> Ret CallOriginal(Args&&... args) const` | Forwards to `CallMethodOriginal<Ret>(*this, std::forward<Args>(args)...)` — handles `ManagedHandle` unwrapping/wrapping, Unity `< 2021.2` static dummy `this`, trailing `const MethodInfo*`, and Titanox single-step arming! |
| `template <typename Ret, typename... Args> Ret CallMethodOriginal(const SmartHookHandle& h, Args&&... args)` | Free-function form of `h.CallOriginal<Ret>(args...)`. |

---

### `Sx::Hook::SmartRouter` (Static Tiered Engine)

#### 1. Tier Prediction
- `static HookTier ResolveTier(const Sx::Method& method, const SmartHookOptions& opts = {}) noexcept`
- `static HookTier ResolveTier(const MethodInfo* method, const SmartHookOptions& opts = {}) noexcept`

#### 2. Managed Method Hooking (Raw Detour, Typed HookHub Chain, & Typed Direct Detour)

| Overload | Features |
| --- | --- |
| `HookMethod(const Sx::Method& method, void* detour, const SmartHookOptions& opts = {})` | Raw detour with automatic zero-slot-first routing (`ICall` / `VTable` / `PageFault` / `Hardware` / `Inline`). Also overloaded for `(const MethodInfo*, void*, opts)` and `(Il2CppClass*, const MethodInfo*, void*, opts)`. *(Note: raw `void*` overloads do NOT auto-unhook `HookFreq::OneShot`; prefer `SmartHookHandle::InstallMethod` to avoid activation races.)* |
| `template <typename Sig> HookMethod(const Sx::Method& method, CallbackFn<Sig> callback, void* userData = nullptr, const SmartHookOptions& opts = {})` | **Best choice:** Combines zero-slot-first tiering WITH [HookHub](HookHub.md) priority chains, 0-extra-slot target sharing, `QuiescenceGuard`, and `HookFreq::OneShot` auto-unhook across **all tiers** (including `ICall` & `VTable`!). Also overloaded for `(const MethodInfo*, ...)` and `(Il2CppClass*, const MethodInfo*, ...)`. |
| `template <typename Sig> HookMethodDirect(const Sx::Method& method, FnPtr<Sig> detour, const SmartHookOptions& opts = {})` | Typed direct detour (`Ret(*)(Args...)`) adapted through `HookHub` for automatic same-target sharing, `OneShot` auto-unhook, and `Quiescence`. Prefer `g_hook.InstallMethodDirect<Sig>(...)` when calling `CallMethodOriginal(g_hook, ...)` inside the detour! |

#### 3. ICall Hooking by Name
- `InstallICall(std::string_view icallName, void* detour, const SmartHookOptions& opts = {})`
- `template <typename Sig> InstallICall(std::string_view icallName, CallbackFn<Sig> callback, void* userData = nullptr, const SmartHookOptions& opts = {})`

#### 4. Raw Native Address Hooking
- `Install(void* target, void* detour, const SmartHookOptions& opts = {})`
- `template <typename Sig> Install(void* target, CallbackFn<Sig> callback, void* userData = nullptr, const SmartHookOptions& opts = {})`

#### 5. Budget & Telemetry Reporting
- `static TierBudget GetBudget() noexcept`
- `static std::string BudgetSummary()` — Human-readable multi-line breakdown of active hooks by tier, `HookHub` sharing savings, and Titanox HW slot budget (`X/6 used`).

---

## Real-World C++20 Examples

### 1. Zero-Slot-First Method Hooking + `BudgetSummary()` Audit

```cpp
#include "./SxIL2CPP_v2/hooks.h"
#include "./SxIL2CPP_v2/api.h"

using UpdateSig = void(Il2CppObject* self, const MethodInfo* mi);
using SpeedSig  = float(Il2CppObject* self, const MethodInfo* mi);

void OnPlayerSpeed(Sx::Hook::HookContext<SpeedSig>& ctx, Il2CppObject* self, const MethodInfo* mi) {
    const float baseSpeed = ctx.Original(self, mi);
    ctx.SkipOriginal(baseSpeed * 1.5f);
}

void InstallModHooks() {
    using namespace Sx::Hook;

    auto playerCls = Sx::Image::AssemblyCSharp().GetClass("Game", "PlayerController");

    // 1. Virtual or InternalCall -> automatically routed to VTable / ICall (0 HW slots!)
    //    Non-virtual AOT -> PageFault on Non-JB iOS if Cold/OneShot, Hardware if Hot, Inline on Win/Android.
    static auto hSpeed = SmartRouter::HookMethod<SpeedSig>(
        playerCls.Method("GetMoveSpeed", 0),
        &OnPlayerSpeed,
        nullptr,
        SmartHookOptions{.tier = HookTier::Auto, .freq = HookFreq::Hot});

    // 2. Unity engine message (MonoBehaviour.Update) is dispatched via il2cpp_runtime_invoke ->
    //    explicit HookTier::VTable guarantees 0 HW slots even on non-virtual Update()!
    static auto hUpdate = SmartRouter::HookMethod<UpdateSig>(
        playerCls.Method("Update", 0),
        [](HookContext<UpdateSig>&, Il2CppObject*, const MethodInfo*) {
            // Runs every frame on player!
        },
        nullptr,
        SmartHookOptions{.tier = HookTier::VTable});

    // 3. Cold anti-cheat check -> strictly 0 HW slots (PageFault on Non-JB iOS)!
    static auto hAntiCheat = SmartRouter::InstallICall(
        "UnityEngine.Application::get_genuine",
        reinterpret_cast<void*>(+[]() -> bool { return true; }),
        SmartHookOptions{.tier = HookTier::ZeroSlotOnly, .freq = HookFreq::Cold});

    SX_LOG_INFO("Budget", "\n%s", SmartRouter::BudgetSummary().c_str());
}
```

### 2. Race-Free In-Place Raw Detour Using `SmartHookHandle::InstallMethod` & `CallOriginal<Ret>()`

```cpp
static Sx::Hook::SmartHookHandle g_getHealthHook;

// Handles Unity <2021.2 dummy `this`, trailing `MethodInfo*`, ManagedHandle unwrapping,
// PAC signing, AND Non-JB iOS Titanox OriginalCallGuard automatically!
float DetourGetHealth(Il2CppObject* self, const MethodInfo*) {
    return g_getHealthHook.CallOriginal<float>(Sx::Object(self)) * 2.0f;
}

void InstallRawHealthHook(const Sx::Method& getHealth) {
    // Pre-publishes target/metadata/original into g_getHealthHook BEFORE activating:
    (void)g_getHealthHook.InstallMethod(getHealth, reinterpret_cast<void*>(&DetourGetHealth));
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Always Use `ICallHook::CallOriginal<Fn>(...)` (Never Raw `Original<FnPtr>()(...)`) on Non-JB iOS!**
> If `il2cpp_add_internal_call` is absent and `ICallHook` falls back to `Mode::NativeHook` (`NeedsTitanoxArm() == true`), invoking `g_icall.Original<FnPtr>()(...)` directly bypasses `OriginalCallGuard` and loops infinitely on Titanox. `g_icall.CallOriginal<Fn>(args...)` is always safe across all modes and platforms.

> [!WARNING]
> **`HookFreq::OneShot` Auto-Unhook Only Applies to Typed `HookHub` Overloads**
> Typed `SmartRouter` / `SmartHookHandle` overloads (`HookMethod<Sig>`, `HookMethodDirect<Sig>`, `InstallICall<Sig>`, `Install<Sig>`) route through `HookHub` and automatically detach/unhook after the first hit. Raw `void*` overloads still select `HookTier::PageFault` on Non-JB iOS for `OneShot`, but do **not** wrap the detour in a `HookHub` one-shot stub.

> [!WARNING]
> **`il2cpp_add_internal_call` Only Affects *Future* `il2cpp_resolve_icall` Lookups!**
> Under `HookTier::Auto`, `ZeroSlotOnly`, and `ICall`, name-based `InstallICall("Class::Method", ...)` tries 0-slot `il2cpp_add_internal_call` first (updating IL2CPP's global icall hash map). If AOT code already cached the resolved pointer in a static local variable before your mod attached, the table swap won't intercept already-cached call sites. In that case, hook the managed `Sx::Method` via `SmartRouter::HookMethod()` (which patches `MethodInfo::methodPointer`) or pass an explicit native tier (`HookTier::PageFault` / `Hardware` / `Inline`).

> [!TIP]
> **Mark Cold / Initialization / Shop / Login Hooks with `HookFreq::Cold` or `HookFreq::OneShot`**
> On Non-JB iOS, setting `.freq = HookFreq::Cold` automatically routes non-virtual AOT methods to Titanox's 0-HW-slot `PageFault` engine, and `.freq = HookFreq::OneShot` auto-detaches immediately after the first call—saving all 6 ARM64 hardware breakpoints for hot per-frame gameplay loops!

---

## Cross-References (XRefs)

- **Layer MOC:** [_Hooking & Memory MOC](_Hooking%20&%20Memory%20MOC.md) (includes the full `SmartRouter` Mermaid waterfall diagram!)
- **Underlying Engines:** [HookHub](HookHub.md) · [VTableHook](VTableHook.md) · [Hook & ScopedHook](Hook%20&%20ScopedHook.md) · [Quiescence](Quiescence.md) · [Titanox Non-JB iOS](Titanox%20Non-JB%20iOS.md)
- **Core & Reflection:** [ICall](../02%20-%20Platform%20&%20Core/ICall.md) · [Method](../03%20-%20API%20&%20Reflection/Method.md) · [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md) · [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) · [Exports](../02%20-%20Platform%20&%20Core/Exports.md)
- **Strategy & Recipes:** [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) · [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)
