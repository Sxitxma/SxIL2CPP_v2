# Titanox (Non-Jailbroken iOS Hook Engine)

Titanox is the vendored ARM64 Mach-exception hooking engine that powers `Sx::Hook` on non-jailbroken (sideloaded/jailed) iOS without modifying executable code pages or needing JIT entitlements. It offers a fast hardware-breakpoint engine (up to ~6 slots) and an unlimited NX page-fault engine for cold hooks.

```cpp
// Used automatically by Sx::Hook when SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN.
// Direct C++ header (or use "hook.h" + "titanox_orig.h" in C):
#include "titanox_hook.h"
```

Headers: `third_party/titanox/include/hook.h`, `third_party/titanox/include/titanox_orig.h`, `third_party/titanox/include/titanox_hook.h`

## Quick Examples

### 1. Install a C++ hook and call the original safely with `titanox::OrigFn`

```cpp
#include "titanox_hook.h"

static titanox::OrigFn<int(void*, int)> g_origCalc;

int MyCalc(void* self, int value) {
    // OrigFn evaluates arguments BEFORE arming single-step pass-through:
    return g_origCalc(self, value * 2);
}

void InstallOnJailedIOS(void* targetAddr) {
    g_origCalc.Target = targetAddr;
    titanox::InstallHook(targetAddr, reinterpret_cast<void*>(&MyCalc),
                         nullptr, TITANOX_ENGINE_HW);
}
```

### 2. Use the NX page-fault engine for cold hooks and inspect stats

```cpp
#include "titanox_hook.h"

// Consumes 0 hardware breakpoint slots (best for rarely called functions):
bool ok = titanox::InstallHook(rareTarget, reinterpret_cast<void*>(&OnRareCall),
                               nullptr, TITANOX_ENGINE_PAGE);

int hwLimit = titanox::MaxHooks();          // typically 6 on Apple Silicon
int hwUsed  = titanox::ActiveHwHookCount();
titanox_stats_t st = titanox::Stats();      // lock-free runtime diagnostics
```

### 3. Call the original function from C using `TITANOX_CALL_ORIG`

```c
#include "hook.h"
#include "titanox_orig.h"

static void *g_target = NULL;

int my_detour(int a, int b) {
    return TITANOX_CALL_ORIG(int, (int, int), g_target, a + 1, b);
}

void install_c_hook(void *fn) {
    titanox_hook_install(fn, (void *)my_detour, &g_target, TITANOX_ENGINE_HW);
}
```

## Key APIs

| API | What it does |
| --- | --- |
| `titanox::InstallHook(target, detour, &orig, engine)` / `titanox_hook_install(...)` | Installs a hook using `TITANOX_ENGINE_HW` (fast, ~6 limit) or `TITANOX_ENGINE_PAGE` (0 HW slots). |
| `titanox::RemoveHook(target)` / `titanox_unhook(target)` | Removes an active Titanox hook from `target`. |
| `titanox::OrigFn<R(Args...)>` | Typed C++ callable that arms single-step pass-through right before calling the original. |
| `TITANOX_CALL_ORIG` / `TITANOX_CALL_ORIG_VOID` | C macros that arm single-step and invoke the original function (non-void or `void`). |
| `titanox::ArmOrig(target)` / `DisarmOrig(target)` (`titanox_orig_arm` / `titanox_orig_disarm`) | Low-level per-thread one-shot single-step pass-through (supports nesting up to 8 deep). |
| `titanox::MaxHooks()` (`titanox_hw_slots`) | Returns how many ARM64 hardware breakpoint slots the CPU supports (typically `6`). |
| `titanox::ActiveHookCount()` / `ActiveHwHookCount()` | Returns total active hooks (`HW + PAGE`) or active hardware-slot hooks only. |
| `titanox::Stats()` (`titanox_stats`) | Returns lock-free counters (`exceptions_handled`, `stray_breakpoints`, `foreign_breakpoints`, `handler_busy_ms`). |

## Good to Know

- Most projects should use `Sx::Hook` or `Sx::Hook::SmartRouter` instead of calling Titanox directly; `Sx::Hook` selects Titanox automatically when `SX_IOS_JAILBROKEN == 0`.
- `TITANOX_ENGINE_HW` is strictly capped by the CPU's hardware breakpoint registers (usually **6** on Apple Silicon). Save HW slots for hot native functions and use `TITANOX_ENGINE_PAGE` (or `VTableHook`) for everything else.
- Never call a hooked `target` directly inside its detour without `titanox::OrigFn` or `titanox_orig_arm()`—it will immediately hit the breakpoint again and loop forever.

## See Also

- [Hook](Hook.md) — High-level `Sx::Hook` wrapper over Titanox (`EngineHint::Hardware` / `EngineHint::Page`)
- [SmartRouter](SmartRouter.md) — Automatically conserves iOS hardware slots using `ICall`, `VTable`, and `PageFault`
- [VTableHook](VTableHook.md) — Zero-slot IL2CPP pointer hooking that never touches Titanox slots
- [iOS Setup](../../setup/iOS.md) — Non-jailbroken vs. jailbroken iOS build configuration
- [Back to All Features](../../APIReference.md)
