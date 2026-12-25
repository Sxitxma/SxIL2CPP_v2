# Hook (Native Function Hooking)

`Sx::Hook` provides a single cross-platform API to intercept native functions using MinHook (Windows), Dobby (Linux, Android, jailbroken iOS), ElleKit/Substrate (optional on jailbroken iOS), or Titanox (non-jailbroken iOS). Use `ScopedHook<Ret(Args...)>` or the named `Install`/`Remove` functions when you need direct native detours with safe original-call forwarding.

```cpp
// Enabled by default (SX_ENABLE_HOOKS == 1); set to 0 in config.h or CMake to disable
#include <SxIL2CPP/Hooking/Hook.hpp> // or #include "hooks.h"
```

Header: `include/SxIL2CPP/Hooking/Hook.hpp`

## Quick Examples

### 1. Install a typed RAII hook with `ScopedHook`

```cpp
#include <SxIL2CPP/Hooking/Hook.hpp>

using UpdateSig = void(void* self, float dt);
Sx::Hook::ScopedHook<UpdateSig> g_updateHook;

void OnUpdate(void* self, float dt) {
    auto guard = g_updateHook.EnterQuiescence();
    g_updateHook.Original(self, dt * 2.0f);
}

// Install once (automatically removed when g_updateHook is destroyed):
g_updateHook.InstallHook("PlayerUpdate", targetAddr, reinterpret_cast<void*>(&OnUpdate));
```

### 2. Manage a named hook and call the original safely on all platforms

```cpp
using namespace Sx::Hook;

static void* g_rareTarget = nullptr;
static void* g_rareOrig   = nullptr;

bool MyDetour(int code) {
    // Always use CallOriginal<Fn> (or OriginalCallGuard) with raw Install() pointers!
    return CallOriginal<bool(int)>(g_rareTarget, g_rareOrig, code);
}

// EngineHint::Page uses 0 hardware slots on non-jailbroken iOS (best for cold calls):
g_rareTarget = targetAddr;
Status st = Install("RareCheck", targetAddr, reinterpret_cast<void*>(&MyDetour),
                    &g_rareOrig, EngineHint::Page);
if (st == Status::Ok) {
    Disable("RareCheck");
    Enable("RareCheck");
    Remove("RareCheck");
}
```

### 3. Check active backend, hook limits, and telemetry

```cpp
using namespace Sx::Hook;

Backend backend    = ActiveBackend();
size_t  maxSlots   = MaxHooks();
HookTelemetry stat = GetTelemetry(); // HookTelemetry is an alias for Telemetry
// stat.activeHooks, stat.activeHwHooks, stat.maxHwHooks,
// stat.exceptionsHandled, stat.strayBreakpoints, stat.foreignBreakpoints, stat.lastForeignPc
```

## Key APIs

| API | What it does |
| --- | --- |
| `Init()` / `Shutdown()` | Initializes or shuts down the active hooking backend (auto-registered with `Sx::Shutdown()`). |
| `Install(name, target, detour, &orig, engine)` | Installs and enables a named hook (`EngineHint::Auto`, `Hardware`, or `Page`). |
| `CallOriginal<Fn>(target, origFn, args...)` | Portable safe original invoker (`Ret(*)(Args...)` or `Ret(Args...)`); PAC-signs on `arm64e` and uses `OriginalCallGuard` on Titanox. |
| `OriginalCallGuard` | Token-based RAII guard arming/disarming Titanox single-step pass-through (zero-overhead no-op on other backends). |
| `Enable(name)` / `Disable(name)` | Temporarily turns a named hook on or off without forgetting it. |
| `Remove(name)` / `RemoveAll()` | Disables, waits for active detours (`Quiescence`), and removes one or all hooks. |
| `IsHooked(name)` / `Original(name)` / `GetInfo(name)` / `ListHooks()` | Inspects installed hooks and looks up original trampoline pointers. |
| `ActiveBackend()` / `MaxHooks()` / `ActiveHookCount()` / `GetTelemetry()` | Reports the active backend (`MinHook`, `Dobby`, `Titanox`, `Substrate`) and `HookTelemetry` (including `lastForeignPc`). |
| `ScopedHook<Ret(Args...)>` | Move-only RAII typed hook (`InstallHook()`, `Original()`, `EnterQuiescence()`, `Reset()`). |
| `SetQuiescenceTimeoutMs(ms)` / `GetQuiescenceSlot(name)` | Configures safe-unhook drain timeout and accesses a hook's `QuiescenceSlot`. |

## Good to Know

- **Warning (Titanox infinite loop):** On non-jailbroken iOS (`Backend::Titanox`), `*originalOut`, `Hook::Original(name)`, and `ScopedHook::OriginalFn()` point straight to `target` without a trampoline. Calling any of them directly without `CallOriginal<Fn>` or an active `OriginalCallGuard` immediately re-triggers the hook in an infinite loop! Always call **`ScopedHook::Original(...)`** or **`Sx::Hook::CallOriginal<Fn>(target, origFn, args...)`**.
- On non-jailbroken iOS (`SX_IOS_JAILBROKEN == 0`), Titanox hardware breakpoints allow at most **6 active hooks** (and up to **256** combined `HW + PAGE` hooks). Use `EngineHint::Page`, `VTableHook`, or `SmartRouter` for additional hooks.
- For IL2CPP methods, prefer `SmartRouter` or `HookHub` so zero-slot hooking and shared slots are handled automatically.

## See Also

- [SmartRouter](SmartRouter.md) — Automatic zero-slot-first hooking for IL2CPP methods
- [HookHub](HookHub.md) — Sharing one hook slot across multiple priority callbacks
- [Quiescence](Quiescence.md) — Safe detour draining before unhooking or DLL unload
- [Titanox](Titanox.md) — Non-jailbroken iOS ARM64 breakpoint & page-fault engine
- [iOS Setup](../../setup/iOS.md) — Jailbroken vs. non-jailbroken iOS hook setup
- [Back to All Features](../../APIReference.md)
