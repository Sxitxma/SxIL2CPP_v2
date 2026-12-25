# Titanox (Non-Jailbroken iOS Hook Engine)

Titanox is the vendored ARM64 Mach-exception hooking engine that powers `Sx::Hook` on non-jailbroken (sideloaded/jailed) iOS without modifying executable code pages or needing JIT entitlements. It offers a fast hardware-breakpoint engine (up to ~6 slots) and an NX page-fault engine for cold hooks, supporting **up to 256 combined hooks** (`TITANOX_MAX_HOOKS = 256`, `titanox::MaxTotalHooks()`).

```cpp
// Used automatically by Sx::Hook when SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN.
// Direct include works out of the box in both CMake (PUBLIC on SxIL2CPP_Hooks)
// and Theos (added to SXIL2CPP_CCFLAGS and SXIL2CPP_CFLAGS):
#include "titanox_hook.h"
```

Headers: `third_party/titanox/include/hook.h`, `third_party/titanox/include/titanox_orig.h`, `third_party/titanox/include/titanox_hook.h`

## Quick Examples

### 1. Install a C++ hook and call the original safely with `titanox::OrigFn`

```cpp
#include "titanox_hook.h"

static titanox::OrigFn<int(void*, int)> g_origCalc;

int MyCalc(void* self, int value) {
    // Evaluates arguments BEFORE arming a token-based OrigGuard and PAC-signs Target:
    return g_origCalc(self, value * 2);
}

void InstallOnJailedIOS(void* targetAddr) {
    // Pre-publishes PAC-signed *out_orig BEFORE arming across threads (clears to NULL on failure):
    if (!titanox::InstallHook(targetAddr, reinterpret_cast<void*>(&MyCalc),
                              &g_origCalc.Target, TITANOX_ENGINE_HW)) {
        titanox_error_t err = titanox::LastError();
        (void)err;
    }
}
```

### 2. Use the NX page-fault engine for cold hooks, inspect stats, and shut down

```cpp
#include "titanox_hook.h"

// Consumes 0 hardware breakpoint slots (cold pages only; up to 256 combined hooks):
bool ok = titanox::InstallHook(rareTarget, reinterpret_cast<void*>(&OnRareCall),
                               nullptr, TITANOX_ENGINE_PAGE);

int    hwLimit  = titanox::MaxHooks();      // typically 6 on Apple Silicon
size_t totalCap = titanox::MaxTotalHooks(); // 256 (TITANOX_MAX_HOOKS)
int    hwUsed   = titanox::ActiveHwHookCount();
titanox_stats_t st = titanox::Stats();      // includes st.last_foreign_pc

// On clean teardown, unhooks everything, restores saved exception ports, and joins the server thread:
titanox::Shutdown();
```

### 3. Token-based RAII `OrigGuard` (C++) or `TITANOX_CALL_ORIG` (C)

```cpp
#include "titanox_hook.h"

// C++ manual call with token-based RAII guard (nested-call and exception safe):
int CallManual(void* target, int a, int b) {
    auto fn = reinterpret_cast<int(*)(int, int)>(titanox::SignFunctionPtr(target));
    titanox::OrigGuard guard(target);
    return fn(a, b);
}
```

```c
#include "hook.h"
#include "titanox_orig.h"

static void *g_target = NULL;

int my_detour(int a, int b) {
    // Use TITANOX_CALL_ORIG0 / TITANOX_CALL_ORIG_VOID0 for 0-argument C calls:
    return TITANOX_CALL_ORIG(int, (int, int), g_target, a + 1, b);
}

void install_c_hook(void *fn) {
    titanox_hook_install(fn, (void *)my_detour, &g_target, TITANOX_ENGINE_HW);
}
```

## Key APIs

| API | What it does |
| --- | --- |
| `titanox::InstallHook(target, detour, &orig, engine)` / `titanox_hook_install(...)` | Pre-publishes PAC-signed `*orig` before arming using `TITANOX_ENGINE_HW` (~6 slots) or `TITANOX_ENGINE_PAGE` (0 HW slots, up to 256 total). |
| `titanox::RemoveHook(target)` / `titanox_unhook(target)` | Removes an active Titanox hook (`titanox_hook_batch` / `titanox_unhook_batch` for single-sweep HW batches). |
| `titanox::Shutdown()` / `titanox_shutdown()` | Unhooks all hooks, clears stepping state, restores saved Mach exception ports, and joins the handler thread. |
| `titanox::LastError()` / `titanox_last_error()` | Returns the thread-local `titanox_error_t` (`TITANOX_ERR_HW_LIMIT`, `TITANOX_ERR_TABLE_FULL`, `TITANOX_ERR_SELF_PAGE`, `TITANOX_ERR_LLSC_PROLOGUE`, etc.). |
| `titanox::OrigFn<R(Args...)>` | Typed C++ callable (also supports C-variadics) that PAC-signs `Target` and arms `OrigGuard` right before calling. |
| `titanox::OrigGuard` | Token-based RAII scope guard (`titanox_orig_arm_token` / `titanox_orig_disarm_token`); safe under nested same-target calls and exceptions. |
| `TITANOX_CALL_ORIG` / `_ORIG0` / `_ORIG_VOID` / `_ORIG_VOID0` | C macros that PAC-sign, arm a token, call the original, and disarm automatically. |
| `titanox::MaxHooks()` (`HwSlots()`) / `MaxTotalHooks()` | Returns CPU HW breakpoint slots (typically `6`) or max combined hooks (`TITANOX_MAX_HOOKS = 256`). |
| `titanox::ActiveHookCount()` / `ActiveHwHookCount()` | Returns total active hooks (`HW + PAGE`) or active hardware-slot hooks only. |
| `titanox::Stats()` (`titanox_stats`) | Returns lock-free counters (`exceptions_handled`, `stray_breakpoints`, `foreign_breakpoints`, `last_foreign_pc`, `handler_busy_ms`). |

## Good to Know

- Most projects should use `Sx::Hook` or `Sx::Hook::SmartRouter` instead of calling Titanox directly; `Sx::Hook` selects Titanox automatically when `SX_IOS_JAILBROKEN == 0` and calls `titanox::Shutdown()` inside `Sx::Hook::Shutdown()`.
- `TITANOX_ENGINE_HW` is capped by CPU hardware breakpoint registers (usually **6** on Apple Silicon); total combined `HW + PAGE` capacity is **256** (`TITANOX_MAX_HOOKS`).
- **Use `TITANOX_ENGINE_PAGE` on cold pages only:** Stripping execute affects the whole **16 KB** iOS page (neighbor instructions incur Mach exception + single-step overhead), and while another thread single-steps a neighbor instruction, the page briefly opens `RX`—so concurrent calls to your hooked target during that window can bypass the hook. Pages overlapping Titanox itself are rejected with `TITANOX_ERR_SELF_PAGE`.
- **LL/SC first-instruction limit:** Functions whose first ARM64 instruction is an exclusive load (`LDXR`/`LDAXR`/`LDXRB`/`LDAXRB`/`LDXRH`/`LDAXRH`/`LDXP`/`LDAXP`) cannot be single-stepped safely and are rejected with `TITANOX_ERR_LLSC_PROLOGUE`.
- **Exception chaining & watchpoint preservation:** Titanox chains unrecognized breakpoints and faults to previously registered task exception ports (preserving LLDB and crash reporters) and preserves hardware watchpoints (`__wvr`/`__wcr`) and foreign breakpoints.
- Never call a hooked `target` directly inside its detour without `titanox::OrigFn`, `titanox::OrigGuard`, or `TITANOX_CALL_ORIG*`—it will immediately re-trigger the hook in an infinite loop.

## See Also

- [Hook](Hook.md) — High-level `Sx::Hook` wrapper over Titanox (`EngineHint::Hardware` / `EngineHint::Page`)
- [SmartRouter](SmartRouter.md) — Automatically conserves iOS hardware slots using `ICall`, `VTable`, and `PageFault`
- [VTableHook](VTableHook.md) — Zero-slot IL2CPP pointer hooking that never touches Titanox slots
- [iOS Setup](../../setup/iOS.md) — Non-jailbroken vs. jailbroken iOS build configuration
- [Back to All Features](../../APIReference.md)
