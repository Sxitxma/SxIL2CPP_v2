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

### 2. Hook a raw detour and call original with `CallOriginal<Ret>()`

```cpp
using namespace Sx::Hook;

SmartHookHandle g_rawHook;

void OnFixedUpdate(void* self, const MethodInfo* mi) {
    // Auto-handles trailing MethodInfo*, Unity <2021.2 static dummy `this`, and Titanox arming:
    g_rawHook.CallOriginal<void>(self);
}

SmartHookOptions opts{};
opts.tier = HookTier::VTable; // explicitly allow zero-slot MethodInfo swap for Unity message
g_rawHook = SmartRouter::HookMethod(updateMethod, reinterpret_cast<void*>(&OnFixedUpdate), opts);
```

### 3. Hook a Unity ICall by name and check remaining hook budget

```cpp
using namespace Sx::Hook;

SmartHookOptions opts{};
opts.tier = HookTier::ZeroSlotOnly; // fail instead of spending a HW/inline slot
opts.freq = HookFreq::OneShot;      // auto-unhook after first call

auto icallHandle = SmartRouter::InstallICall<float()>(
    "UnityEngine.Time::get_deltaTime", &OnDeltaTime, nullptr, opts);

TierBudget budget = SmartRouter::GetBudget();
std::string report = SmartRouter::BudgetSummary();
```

## Key APIs

| API | What it does |
| --- | --- |
| `SmartRouter::HookMethod<Sig>(method, cb, userData, opts)` | Hooks an `Sx::Method` or `MethodInfo*` through `HookHub` using the best available tier. |
| `SmartRouter::HookMethod(method, rawDetour, opts)` | Installs a raw C detour using the same automatic tier selection. |
| `SmartRouter::HookMethodDirect<Sig>(method, fnPtr, opts)` | Routes a direct `Ret(*)(Args...)` detour through `HookHub` for slot sharing and `OneShot`. |
| `SmartRouter::InstallICall(icallName, ...)` | Hooks a Unity internal call by name (prefers zero-slot `il2cpp_add_internal_call` when requested). |
| `SmartRouter::Install(target, ...)` | Hooks a raw native address using `PageFault`, `Hardware`, or `Inline` tiers. |
| `SmartRouter::ResolveTier(method, opts)` | Predicts which `HookTier` (`ICall`, `VTable`, `PageFault`, `Hardware`, `Inline`) will be chosen. |
| `SmartRouter::GetBudget()` / `BudgetSummary()` | Reports active hooks per tier, slots saved by `HookHub`, and remaining HW slots. |
| `SmartHookHandle::CallOriginal<Ret>(args...)` | ABI-aware helper (`CallMethodOriginal`) handling hidden `MethodInfo*`, static dummy `this`, and Titanox. |
| `ICallHook::Install(...)` / `Restore()` / `Original<FnPtr>()` | Standalone move-only helper for zero-slot `MethodInfo` or icall-table hooking. |

## Good to Know

- `HookTier::Auto` never silently sends arbitrary non-virtual AOT methods to `VTableHook` (which would miss direct AOT calls). Pass `opts.tier = HookTier::VTable` only for methods Unity invokes via `MethodInfo` (like `MonoBehaviour.Update` or `Start`).
- On non-jailbroken iOS, set `opts.freq = HookFreq::Cold` or `HookFreq::OneShot` so `SmartRouter` uses Titanox's 0-HW-slot `PageFault` engine instead of spending one of your 6 hardware slots.
- Every typed `SmartRouter` hook shares slots via `HookHub` automatically and restores itself when the `SmartHookHandle` is destroyed.

## See Also

- [HookHub](HookHub.md) — `HookContext<Sig>` and priority callback chains
- [VTableHook](VTableHook.md) — Zero-slot pointer hooking used for virtual/interface methods
- [ICall](../core/ICall.md) — Resolving and invoking Unity internal calls
- [Method](../api/Method.md) — Looking up `Sx::Method` handles
- [Back to All Features](../../APIReference.md)
