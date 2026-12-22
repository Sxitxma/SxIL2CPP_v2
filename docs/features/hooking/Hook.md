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

### 2. Manage a named hook and choose an iOS engine hint

```cpp
using namespace Sx::Hook;

void* origFn = nullptr;
// EngineHint::Page uses 0 hardware slots on non-jailbroken iOS (best for rare calls):
Status st = Install("RareCheck", targetAddr, reinterpret_cast<void*>(&MyDetour),
                    &origFn, EngineHint::Page);
if (st == Status::Ok) {
    Disable("RareCheck");
    Enable("RareCheck");
    Remove("RareCheck");
}
```

### 3. Check active backend, hook limits, and telemetry

```cpp
using namespace Sx::Hook;

Backend backend = ActiveBackend();
size_t maxSlots = MaxHooks();
Telemetry stats = GetTelemetry();
// stats.activeHooks, stats.activeHwHooks, stats.maxHwHooks, stats.exceptionsHandled
```

## Key APIs

| API | What it does |
| --- | --- |
| `Init()` / `Shutdown()` | Initializes or shuts down the active hooking backend (auto-registered with `Sx::Shutdown()`). |
| `Install(name, target, detour, &orig, engine)` | Installs and enables a named hook (`EngineHint::Auto`, `Hardware`, or `Page`). |
| `Enable(name)` / `Disable(name)` | Temporarily turns a named hook on or off without forgetting it. |
| `Remove(name)` / `RemoveAll()` | Waits for active detours (`Quiescence`) and removes one or all hooks. |
| `IsHooked(name)` / `Original(name)` / `GetInfo(name)` / `ListHooks()` | Inspects installed hooks and looks up original trampoline pointers. |
| `ActiveBackend()` / `MaxHooks()` / `ActiveHookCount()` / `GetTelemetry()` | Reports the active backend (`MinHook`, `Dobby`, `Titanox`, `Substrate`) and stats. |
| `ScopedHook<Ret(Args...)>` | Move-only RAII typed hook (`InstallHook()`, `Original()`, `EnterQuiescence()`, `Reset()`). |
| `SetQuiescenceTimeoutMs(ms)` / `GetQuiescenceSlot(name)` | Configures safe-unhook drain timeout and accesses a hook's `QuiescenceSlot`. |

## Good to Know

- On non-jailbroken iOS (`SX_IOS_JAILBROKEN == 0`), Titanox hardware breakpoints allow at most **6 active hooks**. Use `EngineHint::Page`, `VTableHook`, or `SmartRouter` for additional hooks.
- Always call `ScopedHook::Original(...)` instead of calling `Target()` directly—on non-jailbroken iOS it arms Titanox's single-step pass-through immediately before the jump.
- For IL2CPP methods, prefer `SmartRouter` or `HookHub` so zero-slot hooking and shared slots are handled automatically.

## See Also

- [SmartRouter](SmartRouter.md) — Automatic zero-slot-first hooking for IL2CPP methods
- [HookHub](HookHub.md) — Sharing one hook slot across multiple priority callbacks
- [Quiescence](Quiescence.md) — Safe detour draining before unhooking or DLL unload
- [Titanox](Titanox.md) — Non-jailbroken iOS ARM64 breakpoint & page-fault engine
- [iOS Setup](../../setup/iOS.md) — Jailbroken vs. non-jailbroken iOS hook setup
- [Back to All Features](../../APIReference.md)
