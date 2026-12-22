---
title: "Hook & ScopedHook"
tags:
  - sxil2cpp
  - hooking
  - minhook
  - dobby
  - titanox
  - substrate
  - raii
aliases:
  - Sx::Hook
  - ScopedHook
  - EngineHint
  - Hook::Backend
  - Hook::Status
  - Hook.hpp
layer: "06 - Hooking & Memory"
header: "include/SxIL2CPP/Hooking/Hook.hpp"
namespace: "Sx::Hook"
toggle: "SX_ENABLE_HOOKS (Default: 1)"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# `Sx::Hook` & `ScopedHook<Ret(Args...)>`

> [!NOTE]
> **Plain-English Overview**
> `include/SxIL2CPP/Hooking/Hook.hpp` is the foundational native hooking facade of SxIL2CPP_v2. It abstracts four platform-native backends (**MinHook**, **Dobby**, **Titanox**, and **ElleKit/Substrate**) behind one uniform, thread-safe registry (`Install`, `Enable`, `Disable`, `Remove`, `RemoveAll`, `GetTelemetry`), integrated with [Quiescence](Quiescence.md) for crash-free unhooking and DLL unloading.
>
> For C++ callers, `ScopedHook<Ret(Args...)>` provides a move-only, type-safe RAII wrapper backed by a shared atomic trampoline pointer (`OriginalSlot`) and a per-hook `QuiescenceSlot`—ensuring `Original(args...)` never dereferences a freed trampoline across `Disable()` → `Enable()` cycles and automatically arms Titanox single-stepping right before the indirect call on Non-JB iOS.

> [!NOTE]
> **4-Platform & Unity 2018–6000+ Compatibility**
> - **Windows (`Backend::MinHook`):** Uses vendored MinHook (`MH_CreateHook` / `MH_EnableHook` / `MH_DisableHook` / `MH_RemoveHook`). On `Remove()`, `RemoveAll()`, and `Shutdown()`, executes a safe **3-phase drain**: disable hook first (so new callers stop entering the detour while the trampoline stays alive) → `WaitForQuiescence` unlocked → remove trampoline & `MH_Uninitialize`.
> - **Linux & Android Non-Root / BlueStacks (`Backend::Dobby`):** Uses Dobby (`DobbyHook` / `DobbyDestroy`) across ARM64, ARM32, x86, and x86_64—works seamlessly in non-root Android apps and BlueStacks emulators with zero root required. On `Disable()`, clears the shared atomic `originalSlot` immediately so no `ScopedHook` can dereference a freed Dobby trampoline.
> - **iOS Non-Jailbroken (`SX_IOS_JAILBROKEN == 0`, `Backend::Titanox`):** Uses [Titanox](Titanox%20Non-JB%20iOS.md) with `EngineHint::Hardware` (strict 6-slot ARM64 BVR/BCR comparator limit; returns `Status::LimitReached` if full) or `EngineHint::Page` (NX page-fault engine, 0 HW slots). `ScopedHook::Original(args...)` evaluates all call arguments *before* calling `Detail::ArmOriginalCall(target_)`, preserving ARM64 ABI registers and avoiding nested-argument arm clobbering.
> - **iOS Jailbroken (`SX_IOS_JAILBROKEN == 1`):** Uses **Dobby** (`Backend::Dobby`) by default, or dynamically resolves `MSHookFunction` via `dlsym(RTLD_DEFAULT, ...)` for **ElleKit / Cydia Substrate** (`Backend::Substrate`) when `SX_IOS_USE_SUBSTRATE == 1` (note: Substrate/ElleKit cannot disable or unhook at runtime, so `Disable()` returns `Status::Unsupported`).
> - **Unity 2018 – Unity 6 (6000+):** Pure native address hooking—independent of Unity version (for IL2CPP `MethodInfo*` ABI bridging, prefer [SmartRouter](SmartRouter%20&%20ICallHook.md)).
> - **Compile-Time Toggle:** Controlled by `SX_ENABLE_HOOKS` (default `1`). When `0`, `ActiveBackend()` returns `Backend::None`, `MaxHooks()` returns `0`, and mutating calls return `Status::Unsupported`.

---

## Complete API Reference

### Enums & Structs

```cpp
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

enum class EngineHint : uint8_t {
    Auto     = 0, // Platform default (MinHook / Dobby / Substrate; Titanox HW on Non-JB iOS)
    Hardware = 1, // Non-JB iOS Titanox ARM64 hardware breakpoint (fast, 6-slot limit)
    Page     = 2, // Non-JB iOS Titanox NX page-fault (0 HW slots, ideal for cold/rare hooks)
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
    uint64_t handlerBusyMs      = 0;
};
```

### Registry, Inspection & Quiescence Functions (`namespace Sx::Hook`)

| Signature | Description |
| --- | --- |
| `Backend ActiveBackend() noexcept` | Returns active compile-time/runtime backend (`MinHook`, `Dobby`, `Titanox`, `Substrate`, or `None`). |
| `size_t MaxHooks() noexcept` | Returns hardware comparator limit on Non-JB iOS (typically `6`, queried via `titanox::MaxHooks()`), `0` if hooks disabled, or `SIZE_MAX` on unlimited inline backends. |
| `size_t ActiveHookCount() noexcept` | Count of currently enabled, non-removing hooks tracked in the registry. |
| `Telemetry GetTelemetry() noexcept` | Returns active hook counts plus live Titanox Mach exception diagnostics on Non-JB iOS (`exceptionsHandled`, `strayBreakpoints`, `foreignBreakpoints`, `handlerBusyMs`). |
| `Status Init()` | Initializes the hooking backend (e.g., `MH_Initialize`) and registers `Sx::Hook::Shutdown` with [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md). Also called automatically on first `Install()`. |
| `void Shutdown()` | Drains quiescence across all per-hook slots + `GlobalQuiescenceSlot()`, removes all hooks, and uninitializes the backend. |
| `Status Install(std::string_view name, void* target, void* detour, void** originalOut = nullptr, EngineHint engine = EngineHint::Auto)` | Installs and enables a named hook on `target`. Rejects duplicate names OR duplicate target addresses with `Status::AlreadyHooked`. |
| `Status Install(std::string_view name, void* target, void* detour, EngineHint engine)` | Convenience overload when `originalOut` is not needed. |
| `Status Install(std::string_view name, void* target, void* detour, const InstallOptions& options, void** originalOut = nullptr)` | Options-struct overload. |
| `Status Enable(std::string_view name)` | Re-enables a previously disabled hook (on Dobby/Titanox, reinstalls and atomically updates `originalSlot`). |
| `Status Disable(std::string_view name)` | Disables an active hook while keeping its registry entry (`Status::Unsupported` on Substrate). |
| `Status Remove(std::string_view name)` | Unhooks `name` and waits for its `QuiescenceSlot` to drain within `GetQuiescenceTimeoutMs()`. |
| `Status RemoveAll()` | Drains quiescence and removes every tracked hook (without uninitializing the backend). |
| `bool IsHooked(std::string_view name)` | Returns `true` if `name` exists and is not being removed. |
| `void* Original(std::string_view name)` | Loads the current trampoline / original pointer for `name`. |
| `std::optional<HookInfo> GetInfo(std::string_view name)` | Returns snapshot metadata for `name`. |
| `std::vector<HookInfo> ListHooks()` | Returns a vector of `HookInfo` for all active tracked hooks. |
| `QuiescenceSlot& GlobalQuiescenceSlot() noexcept` | Shared fallback quiescence slot drained during `RemoveAll()` and `Shutdown()`. |
| `std::shared_ptr<QuiescenceSlot> GetQuiescenceSlot(std::string_view name)` | Returns the per-hook `QuiescenceSlot` for manual detours. |
| `void SetQuiescenceTimeoutMs(uint32_t timeoutMs) noexcept` / `uint32_t GetQuiescenceTimeoutMs() noexcept` | Configures the quiescence drain timeout (default `2000` ms). |

---

### `Sx::Hook::ScopedHook<Ret(Args...)>`

Move-only RAII typed hook wrapper.

| Member / Method | Description |
| --- | --- |
| `using FnPtr = Ret (*)(Args...)` | Exact function pointer type. |
| `ScopedHook() noexcept = default` | Constructs an inactive hook. |
| `ScopedHook(std::string_view name, void* target, FnPtr detour, EngineHint engine = EngineHint::Auto)` | Immediately installs typed detour. |
| `ScopedHook(std::string_view name, void* target, void* detour, EngineHint engine = EngineHint::Auto)` | Immediately installs raw `void*` detour. |
| `~ScopedHook()` | Calls `Reset()` (removes hook and drains quiescence). |
| `ScopedHook(ScopedHook&&)` / `operator=(ScopedHook&&)` | Move-only ownership transfer. |
| `Status InstallHook(std::string_view name, void* target, void* detour, EngineHint engine = EngineHint::Auto)` | Resets any prior hook, allocates shared `OriginalSlot` + `QuiescenceSlot`, and installs via `Detail::InstallWithSlot`. |
| `void Reset()` | Removes the hook if active and clears state. |
| `Ret Original(Args... args) const` | Loads the atomic original pointer (with `ResolveOriginalSlow` fallback during the Dobby install race window), calls `Detail::ArmOriginalCall(target_)` on Non-JB iOS, and invokes the original function. |
| `bool IsActive() const noexcept` / `explicit operator bool() const noexcept` | Returns whether the hook installed successfully and is active. |
| `Status GetStatus() const noexcept` | Returns last `InstallHook` status. |
| `std::string_view Name() const noexcept` / `void* Target() const noexcept` | Hook metadata. |
| `void* OriginalPtr() const noexcept` / `FnPtr OriginalFn() const noexcept` | Atomic load of raw or typed trampoline pointer. |
| `QuiescenceGuard EnterQuiescence() const noexcept` | Creates an RAII [QuiescenceGuard](Quiescence.md) for this hook's `QuiescenceSlot` (place at top of your detour!). |
| `QuiescenceSlot* GetQuiescenceSlot() const noexcept` | Raw pointer to the hook's `QuiescenceSlot`. |

---

## Real-World C++20 Examples

### 1. Safe Typed Detour with `ScopedHook` & `EnterQuiescence()`

```cpp
#include "./SxIL2CPP_v2/hooks.h"

using ApplyDamageSig = void(void* self, float amount, const MethodInfo* method);
static Sx::Hook::ScopedHook<ApplyDamageSig> g_damageHook;

void DetourApplyDamage(void* self, float amount, const MethodInfo* method) {
    // Guarantees Remove()/Shutdown()/DLL unload cannot free trampoline while we're executing!
    auto qGuard = g_damageHook.EnterQuiescence();

    // Halve incoming damage safely across Windows (MinHook), Android (Dobby), and Non-JB iOS (Titanox)
    g_damageHook.Original(self, amount * 0.5f, method);
}

bool InstallDamageHook(void* targetAddr) {
    // On Non-JB iOS, pass EngineHint::Page if this function is rarely called to save HW slots!
    auto st = g_damageHook.InstallHook("Player::ApplyDamage",
                                       targetAddr,
                                       reinterpret_cast<void*>(&DetourApplyDamage),
                                       Sx::Hook::EngineHint::Auto);
    return st == Sx::Hook::Status::Ok;
}
```

### 2. Inspecting Non-JB iOS Titanox Budget & Exception Telemetry

```cpp
void LogHookDiagnostics() {
    auto tel = Sx::Hook::GetTelemetry();
    SX_LOG_INFO("Hooks", "Backend=%u Active=%zu HW=%zu/%zu Exc=%llu Stray=%llu Foreign=%llu BusyMs=%llu",
                static_cast<unsigned>(Sx::Hook::ActiveBackend()),
                tel.activeHooks, tel.activeHwHooks, tel.maxHwHooks,
                static_cast<unsigned long long>(tel.exceptionsHandled),
                static_cast<unsigned long long>(tel.strayBreakpoints),
                static_cast<unsigned long long>(tel.foreignBreakpoints),
                static_cast<unsigned long long>(tel.handlerBusyMs));
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Call `OriginalFn()` Directly on Non-JB iOS!**
> On Non-JB iOS (Titanox), `OriginalFn()` points directly to `target` without a trampoline. Calling `g_hook.OriginalFn()(args...)` bypasses `Detail::ArmOriginalCall(target_)` and causes **infinite recursion** back into your detour! Always call `g_hook.Original(args...)` instead.

> [!CAUTION]
> **Always Place `auto q = g_hook.EnterQuiescence();` at the Top of Manual `ScopedHook` Detours**
> `Hook::Remove()` and `Hook::Shutdown()` can only wait for detours that enter their `QuiescenceSlot`. If you use [HookHub](HookHub.md) or [SmartRouter](SmartRouter%20&%20ICallHook.md) typed callbacks, `QuiescenceGuard` is entered automatically for you; when writing raw `ScopedHook` detours, always add `auto q = g_hook.EnterQuiescence();` as the first line.

> [!TIP]
> **Prefer `SmartRouter` or `HookHub` Over Raw `ScopedHook` for Managed IL2CPP Methods**
> `Sx::Hook::Install` rejects hooking the same `target` twice (`Status::AlreadyHooked`) and does not automatically check for 0-slot `ICall`/`VTable` tiers. Use [SmartRouter](SmartRouter%20&%20ICallHook.md) for managed methods and [HookHub](HookHub.md) whenever multiple features need to share one hook target.

---

## Cross-References (XRefs)

- **Layer MOC:** [_Hooking & Memory MOC](_Hooking%20&%20Memory%20MOC.md)
- **Higher-Level Abstractions:** [SmartRouter & ICallHook](SmartRouter%20&%20ICallHook.md) · [HookHub](HookHub.md) · [VTableHook](VTableHook.md)
- **Safety & Internals:** [Quiescence](Quiescence.md) · [Titanox Non-JB iOS](Titanox%20Non-JB%20iOS.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) · [Platform & ABI](../02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md)
- **Strategy & Recipes:** [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) · [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)
