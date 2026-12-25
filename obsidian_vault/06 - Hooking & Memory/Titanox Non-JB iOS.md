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
  - titanox::OrigGuard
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
> **Titanox** (`third_party/titanox/`) bypasses this completely without breaking W^X by using **Mach `EXCEPTION_STATE_IDENTITY` interception** with two complementary engines supporting **up to `TITANOX_MAX_HOOKS = 256` combined hooks**:
> 1. **`TITANOX_ENGINE_HW` (Hardware Breakpoint Engine):** Programs ARM64 debug breakpoint comparators (`DBGBVR_EL1` / `DBGBCR_EL1`) across all threads (plus the task template for newly spawned threads). Fast zero-syscall hot path, zero `.text` writes, **strict CPU limit of typically 6 comparators** on Apple Silicon (`sysctlbyname("hw.optional.breakpoint")`, clamped to `[1, 16]`).
> 2. **`TITANOX_ENGINE_PAGE` (NX Page-Fault Engine):** Strips `VM_PROT_EXECUTE` from the target 16 KB page via `vm_protect` (preserving original `vm_region_64` `cur_prot` for `RWX <-> RW`, `RX <-> R`, `--X <-> ---`) and lazily claims `EXC_MASK_BAD_ACCESS`. Instruction fetches on hooked addresses redirect to the detour; non-hook instruction fetches on the same page temporarily restore execute and hardware single-step (`MDSCR_EL1.SS`). Consumes **0 HW slots** (up to **256** combined hooks), intended strictly for **cold pages**!

> [!NOTE]
> **4-Platform, iOS SDK & SxIL2CPP_v2 Integration Notes**
> - **Platform Scope:** Active exclusively when `SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN` (`defined(__APPLE__) && defined(__aarch64__)`), plus a zero-overhead `TITANOX_TEST_HOST_MOCK` seam powering the host-runnable 1,054-assertion `tests/TestTitanox.cpp` CTest suite (`SxIL2CPP_v2_TitanoxTests`). On all other platforms, `hook.c` compiles safe no-op stubs returning `false` / `0`.
> - **Direct Include Ready:** `third_party/titanox/include` is exported `PUBLIC` on `SxIL2CPP_Hooks` in `CMakeLists.txt` and added to both `SXIL2CPP_CCFLAGS` and `SXIL2CPP_CFLAGS` in `build/SxIL2CPP_v2.theos.mk`, so `#include "titanox_hook.h"` works directly everywhere.
> - **Zero Framework Bloat & `iPhoneOS.sdk` Clean:** Audited and stripped of `<CoreFoundation>`, `<dlfcn.h>`, `<mach/mach_vm.h>` (missing on `iPhoneOS.sdk`!), `<mach-o/dyld_images.h>`, `<sys/mman.h>`, and Objective-C dependencies — uses standard `<mach/mach.h>` (`vm_read_overwrite`, `vm_region_64`), `<mach/arm/exception.h>`, `<os/lock.h>`, and `<pthread.h>`.
> - **Full `arm64e` PAC & FPAC Support:** Guards `<ptrauth.h>` with `__has_feature(ptrauth_calls)`, exposes `titanox_strip_pac()` and `titanox_sign_fptr()`, extracts PC via `ptrauth_strip(__opaque_pc, ptrauth_key_process_independent_code)` (`XPACI`, never `AUTIA`, preventing FPAC traps on A14+/M1+), signs `replacement` and `*out_orig`, and rejects unaligned or out-of-range addresses.
> - **Saved Exception-Port Chaining & Watchpoint Preservation:** Uses `task_swap_exception_ports()` and forwards foreign breakpoints/faults via full 6-behavior Mach RPC (`forward_to_saved_port()`, outside `g_lock`) so crash reporters and LLDB remain chained; tracks Titanox-owned HW slots in `g_owned_hw_mask` so `__wvr`/`__wcr` hardware watchpoints (`Sx::Watch`) and foreign HW breakpoints are never clobbered.
> - **Usually Used Indirectly:** Most SxIL2CPP_v2 code interacts with Titanox transparently through [SmartRouter](SmartRouter%20&%20ICallHook.md), [HookHub](HookHub.md), or [Hook & ScopedHook](Hook%20&%20ScopedHook.md).

---

## Single-Step Original-Call State Machine (Zero Trampolines, Zero JIT)

Because neither Titanox engine ever modifies target instructions, calling the original function requires **zero executable trampolines**. Instead, Titanox executes a 2-phase hardware single-step pass-through per thread with **orthogonal HW + PAGE state** (eliminating livelock when HW and PAGE hooks coexist on the same 16 KB page):

```mermaid
stateDiagram-v2
    [*] --> NormalHit: Thread hits target PC
    NormalHit --> Detour: Handler sets PC = signed replacement (0 syscalls on HW fast path!)
    Detour --> Phase1Armed: titanox_orig_arm_token(target) pushes tokenized arm_stack[depth++]
    Phase1Armed --> Phase2Stepping: Thread calls target; handler disables matching BCR[idx] and/or restores page RX + sets MDSCR_EL1.SS = 1
    Phase2Stepping --> Resumed: CPU executes 1 original instruction -> EXC_ARM_BREAKPOINT (code[1]==0, non-BRK) -> clears MDSCR_EL1.SS + re-arms BCR/NX -> continues at PC+4!
    Phase2Stepping --> RealFault: Stepped instruction throws real EXC_BAD_ACCESS (e.g. IL2CPP NullReferenceException) -> cleanup SS + chain saved port / KERN_FAILURE!
    Resumed --> [*]
```

---

## Complete C & C++ API Reference

### Constants, Engine Enum, Error Codes & Diagnostics Struct (`hook.h`)

```c
#define TITANOX_MAX_HOOKS 256

typedef enum {
    TITANOX_ENGINE_HW   = 0, // ARM64 BVR/BCR hardware breakpoints (typically 6 slots)
    TITANOX_ENGINE_PAGE = 1, // NX vm_protect page-fault engine (0 HW slots, cold pages only)
} titanox_engine_t;

typedef enum {
    TITANOX_OK = 0,
    TITANOX_ERR_INVALID_ARG,
    TITANOX_ERR_ALREADY_HOOKED,
    TITANOX_ERR_HW_LIMIT,
    TITANOX_ERR_TABLE_FULL,
    TITANOX_ERR_SELF_PAGE,
    TITANOX_ERR_LLSC_PROLOGUE,
    TITANOX_ERR_UNSUPPORTED,
    TITANOX_ERR_BACKEND,
} titanox_error_t;

typedef struct {
    uint64_t exceptions_handled;   // total Mach exceptions processed
    uint64_t stray_breakpoints;    // stale SS / BVR / tombstone faults cleared
    uint64_t foreign_breakpoints;  // non-Titanox exceptions forwarded / passed on
    uint64_t last_foreign_pc;      // PC of most recent foreign exception
    uint64_t handler_busy_ms;      // elapsed ms inside current exception, 0 if idle
} titanox_stats_t;
```

### Core C API (`hook.h` & `titanox_orig.h`)

| Signature / Macro | Description |
| --- | --- |
| `bool titanox_hook(void *target, void *replacement, titanox_engine_t engine)` | Installs a hook on 4-byte-aligned `target` using `TITANOX_ENGINE_HW` or `TITANOX_ENGINE_PAGE`. Rejects `NULL`, unaligned, `target == replacement`, out-of-range, duplicate, LL/SC prologue (`TITANOX_ERR_LLSC_PROLOGUE`), self-page (`TITANOX_ERR_SELF_PAGE`), or exhausted HW/table slots (`TITANOX_MAX_HOOKS = 256`). |
| `static inline bool titanox_hook_install(void *target, void *detour, void **out_orig, titanox_engine_t engine)` | Publishes `titanox_sign_fptr(target)` into `*out_orig` with release ordering **before** arming the hook across threads (eliminating the activation race), clearing `*out_orig = NULL` on failure. |
| `bool titanox_unhook(void *target)` | Removes hook, records an unhook tombstone (for in-flight race safety), purges matching `arm_stack` frames, clears `rearm_hw`/`rearm_page` on in-flight Phase 2 steppers, and reprograms owned debug registers or restores page `VM_PROT_EXECUTE`. |
| `bool titanox_hook_batch(void *targets[], void *replacements[], int count)` / `bool titanox_unhook_batch(void *targets[], int count)` | Batched HW-engine install/remove performing a single thread-state sweep. Legacy unprefixed `hook()` / `unhook()` aliases are opt-in under `#ifdef TITANOX_LEGACY_API`. |
| `void titanox_shutdown(void)` | Unhooks all hooks, clears `MDSCR_SS` on all active steppers (including PAGE-only steppers), restores saved Mach exception ports, destroys the server receive right, joins `exception_handler`, and frees dynamic `g_steps` (retaining `g_tls_key` for process lifetime). |
| `titanox_error_t titanox_last_error(void)` | Returns the thread-local error code from the most recent `titanox_hook` / `titanox_unhook` / batch call. |
| `int titanox_hw_slots(void)` | Pure read-only `sysctlbyname("hw.optional.breakpoint")` query (clamped to `[1, 16]`, defaults to `6`; `0` on unsupported platforms). **Does NOT spawn the Mach exception thread.** |
| `size_t titanox_max_hooks(void)` | Returns `TITANOX_MAX_HOOKS` (`256`). |
| `int titanox_active_hooks(void)` / `int titanox_active_hw_hooks(void)` | Total active hooks (`HW + PAGE`) or active HW hooks only. |
| `uint64_t titanox_orig_arm_token(void *target)` / `void titanox_orig_disarm_token(uint64_t token)` | Pushes a uniquely tokenized one-shot pass-through frame onto the current thread's `arm_stack[8]` (`0` on failure) and disarms **only** that exact token (no-op if already consumed by Phase 1; safe under nested same-target calls!). |
| `bool titanox_orig_arm(void *target)` / `void titanox_orig_disarm(void *target)` | Convenience boolean wrapper and target-based pop (prefer token-based disarm for nested same-target safety). |
| `uintptr_t titanox_strip_pac(uintptr_t addr)` / `void *titanox_sign_fptr(void *ptr)` | `arm64e` PAC strip/sign helpers (guarded on `__has_feature(ptrauth_calls)` + `TITANOX_TEST_PAC_MOCK`). |
| `titanox_stats_t titanox_stats(void)` | Lock-free atomic snapshot of runtime exception diagnostics (safe from any watchdog thread). |
| `TITANOX_CALL_ORIG` / `TITANOX_CALL_ORIG0` / `TITANOX_CALL_ORIG_VOID` / `TITANOX_CALL_ORIG_VOID0` | C macros that evaluate `TARGET` once, PAC-sign, arm a token, invoke original, and disarm automatically (`*0` forms for strict ISO C 0-arg calls). |

### Unified C++ Wrapper (`titanox_hook.h`, `namespace titanox`)

| Signature | Description |
| --- | --- |
| `bool InstallHook(void *target, void *detour, void **orig = nullptr, titanox_engine_t engine = TITANOX_ENGINE_HW) noexcept` | Calls `titanox_hook_install` (pre-publishes PAC-signed `*orig` before arming). |
| `bool RemoveHook(void *target) noexcept` / `void Shutdown() noexcept` | Removes one hook or cleanly shuts down the Titanox runtime. |
| `titanox_error_t LastError() noexcept` | Returns thread-local `titanox_error_t`. |
| `int MaxHooks() noexcept` / `int HwSlots() noexcept` / `size_t MaxTotalHooks() noexcept` | Read-only HW slot count (`~6`) and combined max capacity (`256`). |
| `int ActiveHookCount() noexcept` / `int ActiveHwHookCount() noexcept` | Active total (`HW + PAGE`) and HW-only hook counts. |
| `uint64_t ArmOrigToken(void *target) noexcept` / `void DisarmOrigToken(uint64_t token) noexcept` | Token-based per-thread pass-through arming/disarming. |
| `bool ArmOrig(void *target) noexcept` / `void DisarmOrig(void *target) noexcept` | Backwards-compatible boolean/target wrappers. |
| `uintptr_t StripPac(uintptr_t addr) noexcept` / `void *SignFunctionPtr(void *ptr) noexcept` | `arm64e` PAC helpers. |
| `titanox_stats_t Stats() noexcept` | Lock-free diagnostics snapshot (`exceptions_handled`, `stray_breakpoints`, `foreign_breakpoints`, `last_foreign_pc`, `handler_busy_ms`). |
| `class OrigGuard` | Move-only token-based RAII guard (`OrigGuard(target)`, `Armed()`, `Token()`, `Release()`). Disarms only its exact token on scope exit — zero leaks on C++ exceptions or PAGE RX-window skips, never pops outer same-target frames. |
| `template <typename R, typename... Args> struct OrigFn<R(Args...)>` (+ variadic `OrigFn<R(Args..., ...)>`) | Typed C++ callable (`void* Target`, `operator()`, `explicit operator bool()`). Evaluates args before constructing `OrigGuard`, perfect-forwards move-only/copy-only args, PAC-signs `Target`, and null-checks `Target`. |

---

## SxIL2CPP_v2 Audit Summary (Round 1 + Round 2 Hardening — 35+ Fixes)

From `third_party/titanox/CHANGES.md`, the vendored Titanox engine underwent two full hardening rounds and is verified by `tests/TestTitanox.cpp` (`PASSED=1054 FAILED=0` x64 & x64 PAC mock, `PASSED=1052 FAILED=0` Win32, plus pure C11 `/TC /std:c11 /W4 /WX` clean):

| Area | Key Hardening Improvements |
| --- | --- |
| **Unhook/Re-hook & Stepper Races** | Bounded HW + PAGE tombstone rings (`TITANOX_TOMBSTONE_MAX = 64`), `step_pc` matching in `program_hw_all_threads_ex_locked()`, 2nd PAGE hook while stepping defers `page_set_exec(..., false)` and marks `rearm_page = true`, rollback on `program_hw_all_threads_locked()`/`thread_set_step()` failures, full `BCR_ENABLE` (`0x1e5u`) re-arm, synchronized `exc_thread_start_t` startup. |
| **HW + PAGE Co-Location** | Orthogonal `(rearm_hw, step_hw_index, step_hw_bvr)` + `(rearm_page, step_page_base, step_page_len, step_page_orig_prot)` fields + unified `EXC_BAD_ACCESS` active-hook check across HW & PAGE eliminate same-16KB-page livelock. |
| **Exception Chaining & Subcodes** | `task_swap_exception_ports()` + 6-behavior Mach RPC `forward_to_saved_port()` (outside `g_lock`, `MAX_TRAILER_SIZE` buffer, `mig_reply_error_t` size check, refreshes `ARM_THREAD_STATE64` after `EXCEPTION_DEFAULT`); `<mach/arm/exception.h>` requires `EXC_ARM_BREAKPOINT` (`EXC_ARM_DA_DEBUG` watchpoints forwarded); Phase 2 requires `code[1] == 0` and non-`BRK #imm` verification via `vm_read_overwrite`. |
| **Watchpoints & `arm64e` FPAC** | `g_owned_hw_mask` preserves `__wvr`/`__wcr` (`Sx::Watch` / LLDB) and foreign BVR/BCR slots; FPAC-safe `ptrauth_strip(__opaque_pc, ptrauth_key_process_independent_code)` (`XPACI`, never `AUTIA`); PAC-signed `replacement` & pre-published `*out_orig`. |
| **Prologue, Self-Page & Teardown** | Rejects ARMv8-A exclusive-load prologues (`LDXR`/`LDAXR`/`LDXP`/`LDAXP` -> `TITANOX_ERR_LLSC_PROLOGUE`); rejects pages overlapping Titanox itself (`TITANOX_ERR_SELF_PAGE`); `titanox_shutdown()` strips `MDSCR_SS` on all steppers (incl. PAGE-only), restores saved ports, joins thread, frees dynamic `g_steps` (128->4096) while keeping `g_tls_key` for process lifetime; `pthread_key_create` destructor cleans dying threads. |
| **Portability, Symbols & Perf** | Zero `<mach/mach_vm.h>` (uses `<mach/mach.h>` `vm_read_overwrite` & `vm_region_64`); direct `static TITANOX_CACHELINE_ALIGN os_unfair_lock g_lock = OS_UNFAIR_LOCK_INIT;` (valid Clang C11); prefixed hidden MIG symbols (`titanox_mach_exc_server`, `titanox_catch_mach_exception_raise*`); cache-line separation of `g_hot_hw`/`g_lock`/`g_diag`; `mach_approximate_time()` + `pthread_once` 128-bit `ticks_to_ms()`; aligned stack `memcpy` MIG thread-state copy + exact `*new_stateCnt = ARM_THREAD_STATE64_COUNT`; `MACH_RCV_LARGE` + dead-port exit. |

---

## Real-World C++20 Example (Direct C++ Usage)

> [!TIP]
> **Prefer `SmartRouter` / `HookHub` / `ScopedHook` Over Direct Titanox Calls**
> Calling `Sx::Hook::SmartRouter::HookMethod()` or `Sx::Hook::ScopedHook` automatically invokes Titanox on Non-JB iOS while remaining portable to Windows, Linux, Android, and Jailbroken iOS.

```cpp
#if SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
#include "titanox_hook.h"

static titanox::OrigFn<int(void*, int)> g_origCalc;

int DetourCalc(void* self, int x) {
    // Arguments are evaluated BEFORE OrigGuard arms; Target is PAC-signed on arm64e:
    int base = g_origCalc(self, x);
    return base * 2;
}

bool InstallDirectTitanox(void* targetAddr) {
    // Pre-publishes PAC-signed g_origCalc.Target BEFORE activating across threads!
    return titanox::InstallHook(targetAddr,
                                reinterpret_cast<void*>(&DetourCalc),
                                &g_origCalc.Target,
                                TITANOX_ENGINE_HW);
}
#endif
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Beware `TITANOX_ENGINE_PAGE` Cold-Page Penalty & Multi-Thread 16 KB `RX` Window**
> Apple Silicon iOS pages are **16 KB** (`16384` bytes). Stripping `VM_PROT_EXECUTE` via `TITANOX_ENGINE_PAGE` causes every non-hooked instruction on that same 16 KB page to fault and single-step — and while any thread is single-stepping a neighbor instruction, the page briefly opens `RX` process-wide, so concurrent threads calling your hooked target during that window can silently bypass the hook. Assign `EngineHint::Page` / `HookFreq::Cold` / `HookFreq::OneShot` strictly to **cold pages** (login, shop, init) — never hot 60 FPS pages. Also note functions beginning with an ARMv8-A LL/SC exclusive load (`LDXR`/`LDAXR`/`LDXP`/`LDAXP`) are rejected with `TITANOX_ERR_LLSC_PROLOGUE`.

> [!CAUTION]
> **Test Titanox Detached from Xcode LLDB When Possible**
> Although Titanox chains unrecognized exceptions to saved task exception ports via `task_swap_exception_ports()`, LLDB can still contend for `EXC_MASK_BREAKPOINT` and stall single-stepping. Test Titanox hooks detached from Xcode and inspect live state via [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md), [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md), or `Sx::Hook::GetTelemetry()` (including `lastForeignPc`).

> [!NOTE]
> **Hard Architectural Limits**
> - `titanox_hw_slots()`: Hardware-limited to CPU breakpoint comparators (typically **6** on Apple Silicon).
> - `TITANOX_MAX_HOOKS` (`titanox::MaxTotalHooks()`): **256** combined `HW + PAGE` hooks.
> - `g_steps` (concurrently stepping/armed threads): 128 inline, dynamically growable up to **4096** (freed in `titanox_shutdown()`).
> - `TITANOX_ARM_STACK_MAX`: **8** nested armed original calls per thread.

---

## Cross-References (XRefs)

- **Layer MOC:** [_Hooking & Memory MOC](_Hooking%20&%20Memory%20MOC.md)
- **SxIL2CPP Hooking Wrappers:** [SmartRouter & ICallHook](SmartRouter%20&%20ICallHook.md) · [HookHub](HookHub.md) · [Hook & ScopedHook](Hook%20&%20ScopedHook.md) · [VTableHook](VTableHook.md) · [Memory Patch](Memory%20Patch.md)
- **Zero-HW-Slot Lifecycle:** [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md)
- **Strategy & Recipes:** [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) · [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md) · [Recipe - Mobile Live Debugging with DevBridge & Watch](../08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md)
- **Diagnostics:** [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) · [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md)
