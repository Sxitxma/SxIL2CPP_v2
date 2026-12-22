---
title: "Titanox Non-JB iOS"
tags:
  - sxil2cpp
  - hooking
  - titanox
  - ios
  - non-jb
  - arm64
  - mach-exception
aliases:
  - Titanox
  - titanox_hook.h
  - TITANOX_ENGINE_HW
  - TITANOX_ENGINE_PAGE
  - titanox::OrigFn
layer: "06 - Hooking & Memory"
header: "third_party/titanox/include/titanox_hook.h"
namespace: "titanox (C++ wrapper) / global C API"
toggle: "SX_ENABLE_HOOKS && SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN"
platforms:
  - iOS (Non-JB / Titanox)
---

# Titanox — Audited Non-Jailbroken iOS ARM64 Hooking Engine

> [!NOTE]
> **Plain-English Overview**
> On stock (non-jailbroken / sideloaded) iOS, Apple's kernel strictly enforces **W^X code signing**: you cannot allocate RWX JIT pages, cannot call `vm_protect` to make `__TEXT` writable (`SIGBUS` / `CS_KILL`), and hold zero debugging entitlements.
>
> **Titanox** (`third_party/titanox/`) bypasses this completely without breaking W^X by using **Mach `EXCEPTION_STATE_IDENTITY` interception** with two complementary engines:
> 1. **`TITANOX_ENGINE_HW` (Hardware Breakpoint Engine):** Programs ARM64 debug breakpoint comparators (`DBGBVR_EL1` / `DBGBCR_EL1`) across all threads (plus the task template for newly spawned threads). Fast zero-syscall hot path, zero `.text` writes, **strict CPU limit of typically 6 comparators** on Apple Silicon (`sysctlbyname("hw.optional.breakpoint")`, clamped to `[1, 16]`).
> 2. **`TITANOX_ENGINE_PAGE` (NX Page-Fault Engine):** Strips `VM_PROT_EXECUTE` from the target 16 KB page via `vm_protect(..., VM_PROT_READ)` and claims `EXC_MASK_BAD_ACCESS`. Instruction fetches on the hooked address redirect to the detour; non-hook instruction fetches on the same page temporarily restore execute and hardware single-step (`MDSCR_EL1.SS`). Consumes **0 HW slots** (up to `TITANOX_MAX_HOOKS = 256` total hooks), ideal for **cold or one-shot hooks**!

> [!NOTE]
> **4-Platform & SxIL2CPP_v2 Integration Notes**
> - **Platform Scope:** Active exclusively when `SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN` (`defined(__APPLE__) && defined(__aarch64__)`). On all other platforms (Windows, Linux, Android Non-Root/BlueStacks, Jailbroken iOS), `hook.c` compiles safe no-op stubs returning `false` / `0` so accidental inclusion never breaks a build.
> - **Zero Framework Bloat:** Audited and stripped of all `<CoreFoundation>`, `<dlfcn.h>`, `<mach-o/dyld_images.h>`, `<sys/mman.h>`, and Objective-C dependencies—compiles purely with Mach kernel headers, `<os/lock.h>`, and `<pthread.h>`.
> - **Full `arm64e` PAC Support:** Normalizes every `target` via `strip_pac()` (`__builtin_ptrauth_strip(..., ptrauth_key_asia)`), rejects unaligned addresses (`(canon_target & 3u) != 0`), and preserves unstripped `replacement` pointers for `arm_thread_state64_set_pc_fptr()`.
> - **Usually Used Indirectly:** Most SxIL2CPP_v2 code interacts with Titanox transparently through [SmartRouter](SmartRouter%20&%20ICallHook.md), [HookHub](HookHub.md), or [ScopedHook](Hook%20&%20ScopedHook.md)—you rarely need to call raw `titanox_*` APIs directly unless debugging exception telemetry or writing low-level C detours.

---

## Single-Step Original-Call State Machine (Zero Trampolines, Zero JIT)

Because neither Titanox engine ever modifies target instructions, calling the original function requires **zero executable trampolines**. Instead, Titanox executes a 2-phase hardware single-step pass-through per thread:

```mermaid
stateDiagram-v2
    [*] --> NormalHit: Thread hits target PC
    NormalHit --> Detour: Handler sets PC = replacement (0 syscalls on HW fast path!)
    Detour --> Phase1Armed: titanox_orig_arm(target) pushes arm_stack[depth++]
    Phase1Armed --> Phase2Stepping: Thread calls target; handler disables BCR[idx] (or restores page RX) + sets MDSCR_EL1.SS = 1
    Phase2Stepping --> Resumed: CPU executes 1 original instruction -> EXC_BREAKPOINT -> handler clears MDSCR_EL1.SS + re-arms BCR/NX -> continues at PC+4!
    Phase2Stepping --> RealFault: Stepped instruction throws real EXC_BAD_ACCESS (e.g. IL2CPP NullReferenceException) -> cleanup SS + return KERN_FAILURE!
    Resumed --> [*]
```

---

## Complete C & C++ API Reference

### Engine Enum & Diagnostics Struct (`hook.h`)

```c
typedef enum {
    TITANOX_ENGINE_HW   = 0, // ARM64 BVR/BCR hardware breakpoints (typically 6 slots)
    TITANOX_ENGINE_PAGE = 1, // NX vm_protect page-fault engine (0 HW slots)
} titanox_engine_t;

typedef struct {
    uint64_t exceptions_handled;   // total Mach exceptions processed
    uint64_t stray_breakpoints;    // stale SS / BVR cleared and resumed
    uint64_t foreign_breakpoints;  // non-Titanox exceptions passed with KERN_FAILURE
    uint64_t last_foreign_pc;      // PC of most recent foreign exception
    uint64_t handler_busy_ms;      // elapsed ms inside current exception, 0 if idle
} titanox_stats_t;
```

### Core C API (`hook.h` & `titanox_orig.h`)

| Signature / Macro | Description |
| --- | --- |
| `bool titanox_hook(void *target, void *replacement, titanox_engine_t engine)` | Installs a hook on 4-byte-aligned `target` using `TITANOX_ENGINE_HW` or `TITANOX_ENGINE_PAGE`. Rejects `NULL`, unaligned, duplicate, or exhausted HW/table slots (`TITANOX_MAX_HOOKS = 256`). |
| `static inline bool titanox_hook_install(void *target, void *detour, void **out_orig, titanox_engine_t engine)` | Convenience wrapper that writes `target` into `*out_orig` (if non-NULL). |
| `bool titanox_unhook(void *target)` | Removes hook, purges matching `arm_stack` frames, clears `rearm_hw`/`rearm_page` on in-flight Phase 2 steppers, and reprograms debug registers or restores page `VM_PROT_EXECUTE`. |
| `bool hook(void *o[], void *n[], int c)` / `bool unhook(void *o[], int c)` | Legacy batch HW-engine array API. |
| `int titanox_hw_slots(void)` | Pure read-only `sysctlbyname("hw.optional.breakpoint")` query (clamped to `[1, 16]`, defaults to `6`). **Does NOT spawn the Mach exception thread.** |
| `int titanox_active_hooks(void)` | Total active hooks (`HW + PAGE`). |
| `int titanox_active_hw_hooks(void)` | Active `TITANOX_ENGINE_HW` hooks. |
| `void titanox_orig_arm(void *target)` | Pushes a one-shot pass-through frame onto the current thread's `arm_stack[8]`. No-op if `target` is not actively hooked. |
| `void titanox_orig_disarm(void *target)` | Pops the most recent pending `arm_stack` entry for `target` on the current thread (if caller aborts before calling original). |
| `titanox_stats_t titanox_stats(void)` | Lock-free atomic snapshot of runtime exception diagnostics (safe from any watchdog thread). |
| `TITANOX_CALL_ORIG(RET, SIG, TARGET, ...)` | C comma-operator macro arming and invoking `TARGET`. |
| `TITANOX_CALL_ORIG_VOID(SIG, TARGET, ...)` | C `do { ... } while (0)` macro for `void`-returning originals. |

### Unified C++ Wrapper (`titanox_hook.h`, `namespace titanox`)

| Signature | Description |
| --- | --- |
| `bool InstallHook(void *target, void *detour, void **orig = nullptr, titanox_engine_t engine = TITANOX_ENGINE_HW) noexcept` | Calls `titanox_hook_install`. |
| `bool RemoveHook(void *target) noexcept` | Calls `titanox_unhook`. |
| `int MaxHooks() noexcept` / `int ActiveHookCount() noexcept` / `int ActiveHwHookCount() noexcept` | Read-only slot/count queries. |
| `void ArmOrig(void *target) noexcept` / `void DisarmOrig(void *target) noexcept` | Per-thread original-call arming/disarming. |
| `titanox_stats_t Stats() noexcept` | Lock-free diagnostics snapshot. |
| `template <typename R, typename... Args> struct OrigFn<R(Args...)>` | Typed C++ callable (`void* Target`, `R operator()(Args...) const`, `explicit operator bool() const noexcept`). **Evaluates all call arguments BEFORE invoking `titanox_orig_arm(Target)`**, preventing nested-argument arm clobbering and preserving full ARM64 ABI registers! |

---

## SxIL2CPP_v2 Audit: 12 Critical Bugs Fixed & 5 Hot-Path Optimizations

From `third_party/titanox/CHANGES.md`, the vendored Titanox engine in SxIL2CPP_v2 received a full production security & reliability overhaul over upstream `libtitanox`:

| # | Category | Key Improvement |
| --- | --- | --- |
| 1 | **Critical Fix** | **Mach Port Reference Leak Eliminated:** Explicitly calls `mach_port_deallocate` on `thread` and `task` when `result == KERN_SUCCESS` (since `mach_msg_server` only destroys request rights on error replies!), preventing `urefs` exhaustion crashes on long sessions. |
| 2 | **Critical Fix** | **Exception Thread Self-Deadlock Fixed:** Captures `g_exc_tid` via `pthread_threadid_np` and excludes it from `program_hw_all_threads_locked()` so the Mach handler thread is never breakpointed. |
| 3 | **Critical Fix** | **Active Single-Step Preserved Across Concurrent Hook/Unhook:** `program_hw_all_threads_locked()` preserves `MDSCR_SS` and disabled `bcr[step_hw_index]` for threads currently in Phase 2 instead of clobbering them. |
| 4 | **Critical Fix** | **Mid-Step Unhook Sanitization:** `titanox_unhook()` purges matching `arm_stack` frames and clears `rearm_hw`/`rearm_page` so completing steppers never re-enable freed slots or re-strip unhooked NX pages. |
| 5 | **Critical Fix** | **Nested Armed-Call Stack (`arm_stack[8]`) + `titanox::OrigFn`:** Prevents nested hooked calls inside argument expressions from clobbering outer armed calls; `titanox_orig_arm()` is a no-op for unhooked targets. |
| 6 | **Critical Fix** | **Real IL2CPP `NullReferenceException` / Data Segfaults Preserved:** Phase 2 only consumes `EXC_BREAKPOINT` (other faults clean up `MDSCR_SS` and return `KERN_FAILURE`); PAGE engine validates `is_exec_fault` (`code[0] == KERN_PROTECTION_FAILURE && strip_pac(code[1]) == pc`) so data faults propagate to IL2CPP's signal handler cleanly! |
| 7 | **High Fix** | **Full `arm64e` PAC Normalization & 4-Byte Alignment Validation:** Strips PAC on all entry points and rejects non-4-byte-aligned addresses. |
| 8 | **High Fix** | **Multi-Thread PAGE Engine Refcount:** `page_has_other_stepper_locked(page_base)` prevents thread A from re-stripping `VM_PROT_EXECUTE` while thread B is still single-stepping on the same 16 KB page. |
| 9 | **High Fix** | **Flavor/Bounds Validation:** Validates `*flavor == ARM_THREAD_STATE64`, `old_stateCnt` bounds, and clamps `g_hw_slots` to `[1, 16]`. |
| 10–12 | **Medium/Low Fixes** | Full Mach/pthread/`vm_protect` error checks + server loop exit on dead port; `titanox_hw_slots()` no longer spawns the exception server thread; underflow guard in `handler_busy_ms`. |
| Opt 1–5 | **Performance** | **Zero-syscall hot path** when `g_step_count == 0 && exception == EXC_BREAKPOINT` (skips `thread_info()` and scans dense 1–2 cache-line `g_hw_fast[16]`); `os_unfair_lock` replaces `pthread_mutex_t`; swap-remove compact `g_steps[128]`; zero Foundation/ObjC dependencies. |

---

## Real-World C++20 Example (Direct C++ Usage)

> [!TIP]
> **Prefer `SmartRouter` / `HookHub` / `ScopedHook` Over Direct Titanox Calls**
> Calling `Sx::Hook::SmartRouter::HookMethod()` or `Sx::Hook::ScopedHook` automatically invokes Titanox on Non-JB iOS while remaining portable to Windows, Linux, Android, and Jailbroken iOS. Use `titanox::OrigFn` directly only in iOS-specific low-level C/C++ code.

```cpp
#if SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
#include "third_party/titanox/include/titanox_hook.h"

static titanox::OrigFn<int(void*, int)> g_origCalc;

int DetourCalc(void* self, int x) {
    // Arguments are evaluated BEFORE titanox_orig_arm(Target) runs!
    int base = g_origCalc(self, x);
    return base * 2;
}

bool InstallDirectTitanox(void* targetAddr) {
    g_origCalc.Target = targetAddr;
    // Choose TITANOX_ENGINE_HW for hot loops (<= 6 total) or TITANOX_ENGINE_PAGE for cold functions
    return titanox::InstallHook(targetAddr,
                                reinterpret_cast<void*>(&DetourCalc),
                                nullptr,
                                TITANOX_ENGINE_HW);
}
#endif
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Beware PAGE-Engine Co-Location Penalty on Hot 16 KB Pages**
> Apple Silicon iOS pages are **16 KB** (`16384` bytes). Stripping `VM_PROT_EXECUTE` via `TITANOX_ENGINE_PAGE` causes *every* non-hooked function residing on that same 16 KB page to fault and single-step! Only assign `EngineHint::Page` / `HookFreq::Cold` / `HookFreq::OneShot` to **cold** functions (login, shop, init, infrequent callbacks) — never to a function sitting on the same page as `Update()` or tight math loops.

> [!CAUTION]
> **Never Debug a Titanox-Hooked App with Xcode LLDB Attached on `EXC_BREAKPOINT`**
> LLDB claims the task's `EXC_MASK_BREAKPOINT` Mach exception port. Running Titanox under an active debugger causes port contention (`task_set_exception_ports` override). Test Titanox hooks detached from Xcode (launch the sideloaded app normally on-device) and inspect live state via [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md) or [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) / `Sx::Hook::GetTelemetry()`.

> [!NOTE]
> **Respect the Hard Architectural Limits**
> - `TITANOX_MAX_HW_SLOTS`: Hardware-limited to `titanox_hw_slots()` (typically **6** on Apple A-series/M-series iOS devices).
> - `TITANOX_MAX_HOOKS`: **256** combined `HW + PAGE` hooks.
> - `TITANOX_STEP_TABLE_SZ`: **128** concurrently stepping/armed threads.
> - `TITANOX_ARM_STACK_MAX`: **8** nested armed original calls per thread.

---

## Cross-References (XRefs)

- **Layer MOC:** [_Hooking & Memory MOC](_Hooking%20&%20Memory%20MOC.md)
- **SxIL2CPP Hooking Wrappers:** [SmartRouter & ICallHook](SmartRouter%20&%20ICallHook.md) · [HookHub](HookHub.md) · [Hook & ScopedHook](Hook%20&%20ScopedHook.md) · [VTableHook](VTableHook.md) · [Memory Patch](Memory%20Patch.md)
- **Zero-HW-Slot Lifecycle:** [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md)
- **Strategy & Recipes:** [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) · [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md) · [Recipe - Mobile Live Debugging with DevBridge & Watch](../08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md)
- **Diagnostics:** [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) · [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md)
