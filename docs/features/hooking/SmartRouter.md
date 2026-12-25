# SmartRouter (Tiered Auto-Hooking)

`Sx::Hook::SmartRouter` automatically picks the cheapest, safest hooking method for each IL2CPP method, internal call, or native address—preferring zero-slot `ICall` and `VTable` hooks before touching hardware breakpoints or inline patches. Use it as your default hooking entry point so your hooks work across Windows, Linux, Android, and non-jailbroken iOS without running out of slots.

```cpp
#include <SxIL2CPP/Hooking/SmartRouter.hpp> // or #include "hooks.h"
```

Header: `include/SxIL2CPP/Hooking/SmartRouter.hpp`

## Quick Examples

### 1. Hook an IL2CPP method with automatic tier selection

```cpp
#include <SxIL2CPP/API/Image.hpp>
#include <SxIL2CPP/Hooking/SmartRouter.hpp>

using namespace Sx::Hook;
using DamageSig = void(void* self, float amount, const MethodInfo* mi);

void OnTakeDamage(HookContext<DamageSig>& ctx, void* self, float amount, const MethodInfo* mi) {
    ctx.SkipOriginal();
    ctx.Original(self, amount * 0.5f, mi);
}

Sx::Method m = Sx::Image::AssemblyCSharp().Class("Player").Method("TakeDamage", 1);
SmartHookHandle h = SmartRouter::HookMethod<DamageSig>(m, &OnTakeDamage);
// Auto picks: ICall -> VTable (virtual/interface) -> PageFault (Non-JB iOS Cold/OneShot) -> Hardware / Inline
```

### 2. Install a raw detour race-free in place and call original with `CallOriginal<Ret>()`

```cpp
using namespace Sx::Hook;

SmartHookHandle g_rawHook;

void OnFixedUpdate(void* self, const MethodInfo* mi) {
    // Auto-handles trailing MethodInfo*, Unity <2021.2 static dummy `this`, and Titanox arming:
    g_rawHook.CallOriginal<void>(self);
}

SmartHookOptions opts{};
opts.tier = HookTier::VTable; // explicitly allow zero-slot MethodInfo swap for Unity message
// In-place InstallMethod pre-publishes target & original into g_rawHook BEFORE activating:
Status st = g_rawHook.InstallMethod(updateMethod, reinterpret_cast<void*>(&OnFixedUpdate), opts);
```

### 3. Hook a Unity ICall safely (0-slot first) and check remaining budget

```cpp
using namespace Sx::Hook;

// SmartRouter::InstallICall tries 0-slot il2cpp_add_internal_call first even under HookTier::Auto:
SmartHookOptions opts{};
opts.freq = HookFreq::OneShot; // auto-unhooks after first hit (typed HookHub overloads)

auto icallHandle = SmartRouter::InstallICall<float()>(
    "UnityEngine.Time::get_deltaTime", &OnDeltaTime, nullptr, opts);

// Or with standalone ICallHook (CallOriginal<Fn> is always safe on Titanox even in Mode::NativeHook):
static ICallHook g_scaleIcall;
float OnTimeScale() { return g_scaleIcall.CallOriginal<float()>() * 1.5f; }
g_scaleIcall.Install("UnityEngine.Time::get_timeScale", reinterpret_cast<void*>(&OnTimeScale));

TierBudget  budget = SmartRouter::GetBudget();
std::string report = SmartRouter::BudgetSummary();
```

## Key APIs

| API | What it does |
| --- | --- |
| `SmartRouter::HookMethod<Sig>(method, cb, userData, opts)` | Hooks an `Sx::Method` or `MethodInfo*` through `HookHub` using the best available tier. |
| `SmartRouter::HookMethod(method, rawDetour, opts)` | Installs a raw C detour using the same automatic tier selection. |
| `SmartRouter::HookMethodDirect<Sig>(method, fnPtr, opts)` | Routes a direct `Ret(*)(Args...)` detour through `HookHub` for slot sharing and `OneShot`. |
| `SmartRouter::InstallICall(icallName, ...)` | Hooks a Unity internal call by name; tries 0-slot `il2cpp_add_internal_call` first under default `HookTier::Auto`, `ZeroSlotOnly`, and `ICall`. |
| `SmartRouter::Install(target, ...)` | Hooks a raw native address using `PageFault`, `Hardware`, or `Inline` tiers. |
| `SmartHookHandle::InstallMethod` / `InstallMethodDirect` / `InstallICall` / `Install` | Race-free in-place install overloads that pre-publish target, metadata, and original slot before activating the hook. |
| `SmartRouter::ResolveTier(method, opts)` | Predicts which `HookTier` (`ICall`, `VTable`, `PageFault`, `Hardware`, `Inline`) will be chosen. |
| `SmartRouter::GetBudget()` / `BudgetSummary()` | Reports active hooks per tier (without double-counting shared slots), `HookHub` savings, and remaining HW slots. |
| `SmartHookHandle::CallOriginal<Ret>(args...)` | ABI-aware helper (`CallMethodOriginal`) handling hidden `MethodInfo*`, static dummy `this`, PAC signing, and Titanox `OriginalCallGuard`. |
| `ICallHook::Install(...)` / `Restore()` / `CallOriginal<Fn>(args...)` / `LastStatus()` / `NeedsTitanoxArm()` | Standalone move-only RAII ICall hooker; `CallOriginal<Fn>` is always Titanox-safe (even in `Mode::NativeHook`). |

## Good to Know

- `HookTier::Auto` never silently sends arbitrary non-virtual AOT methods to `VTableHook` (which would miss direct AOT calls). Pass `opts.tier = HookTier::VTable` only for methods Unity invokes via `MethodInfo` (like `MonoBehaviour.Update` or `Start`).
- For raw detours that reference their own `SmartHookHandle` inside the callback, use **`g_hook.InstallMethod(...)`** / **`g_hook.Install(...)`** / **`g_hook.InstallMethodDirect<Sig>(...)`** instead of `g_hook = SmartRouter::HookMethod(...)` so immediate concurrent calls never observe an empty handle.
- `HookFreq::OneShot` auto-unhooking applies to **typed `HookHub` overloads** (`HookMethod<Sig>`, `HookMethodDirect<Sig>`, `InstallICall<Sig>`, `Install<Sig>`), not raw `void*` overloads.
- On non-jailbroken iOS, set `opts.freq = HookFreq::Cold` or `HookFreq::OneShot` so `SmartRouter` uses Titanox's 0-HW-slot `PageFault` engine instead of spending one of your 6 hardware slots.
- With standalone `ICallHook`, prefer **`CallOriginal<Fn>(args...)`** over raw `Original<FnPtr>()(...)`—if `il2cpp_add_internal_call` is absent and `ICallHook` falls back to `Mode::NativeHook` (`NeedsTitanoxArm() == true`), calling raw `Original<FnPtr>()(...)` loops forever on Titanox.

## See Also

- [HookHub](HookHub.md) — `HookContext<Sig>` and priority callback chains
- [VTableHook](VTableHook.md) — Zero-slot pointer hooking used for virtual/interface methods
- [ICall](../core/ICall.md) — Resolving and invoking Unity internal calls
- [Method](../api/Method.md) — Looking up `Sx::Method` handles
- [Back to All Features](../../APIReference.md)
