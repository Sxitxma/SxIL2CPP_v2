# Titanox Breakpoint & NX Page-Fault Hooking Engine — Audit & Hardening Changelog

Integrated into `third_party/titanox/` as a standalone, self-contained C/C++ hooking backend for non-jailbroken iOS (`arm64` / `arm64e`), with per-thread single-step original-call support, saved Mach exception-port chaining, structured error reporting (`titanox_last_error()`), clean teardown (`titanox_shutdown()`), and host-runnable Mach-mock unit test coverage (`tests/TestTitanox.cpp`).

---

## Round 2 Hardening Audit (27 Findings Resolved)

### Critical Fixes

1. **Unhook / Re-hook Race Tombstones & `step_pc` Matching**
   - Added bounded tombstone rings (`TITANOX_TOMBSTONE_MAX = 64`) for recently unhooked HW PCs and PAGE ranges. In-flight `EXC_BREAKPOINT` hits at a tombstoned non-`BRK` PC and in-flight `EXC_BAD_ACCESS` exec-faults on a tombstoned page that now carries `VM_PROT_EXECUTE` return `KERN_SUCCESS` instead of crashing the process.
   - Recorded `step_pc` in `step_entry_t`; `program_hw_all_threads_ex_locked()` now matches active BVR slots against `st->step_pc` instead of `st->rearm_hw`, preventing mid-step unhook + re-hook races from prematurely re-enabling a breakpoint before the thread steps off the instruction.

2. **HW + PAGE Co-Location on the Same 16 KB Page (Livelock Eliminated)**
   - Replaced mutually-exclusive `step_engine` tracking with orthogonal `(rearm_hw, step_hw_index, step_hw_bvr)` and `(rearm_page, step_page_base, step_page_len, step_page_orig_prot)` fields.
   - `EXC_BAD_ACCESS` exec-fault dispatch now checks **all** active hooks (both `PAGE` and `HW`) for `target == pc`, and Phase 1 orig-call matching accepts either `EXC_ARM_BREAKPOINT` or an NX exec-fault regardless of engine, disabling any matching HW slot during single-step and re-arming both on Phase 2 completion.

3. **2nd PAGE Hook Installed While Another Thread Is Stepping**
   - `titanox_hook(..., TITANOX_ENGINE_PAGE)` now checks `page_has_other_stepper_locked(h.page_base)` before stripping `VM_PROT_EXECUTE`. If a thread is actively stepping on that page, execute is left enabled and `rearm_page = true` is marked on active steppers so the last stepper strips execute cleanly on Phase 2 completion.

4. **PAGE Open-`RX` Window & Unconsumed `arm_stack` Leak Prevention**
   - Added token-based `titanox_orig_arm_token()` / `titanox_orig_disarm_token()` and `titanox::OrigGuard` RAII scope guard (arms a unique token in constructor, disarms ONLY that token in destructor — safe even under nested same-target calls where an inner frame is consumed by Phase 1!) used by `titanox::OrigFn` and C macros (`TITANOX_CALL_ORIG*`), plus `bool` return from `titanox_orig_arm()`.
   - Documented the inherent cross-thread `RX` window of `TITANOX_ENGINE_PAGE` (cold pages only).

5. **`arm64e` PAC & FPAC Safety**
   - Guarded `<ptrauth.h>` with `#if defined(__has_feature)` / `#if __has_feature(ptrauth_calls)`.
   - Added `titanox_strip_pac()` and `titanox_sign_fptr()`; signed `replacement` on hook install, signed `*out_orig` in `titanox_hook_install()`, and signed targets before indirect calls in `titanox::OrigFn` and `TITANOX_CALL_ORIG*`.
   - Extracted PC in `handle_state_identity()` via `ptrauth_strip(__opaque_pc, ptrauth_key_process_independent_code)` (`XPACI`, never `AUTIA`) so FPAC CPUs (A14+/M1+) cannot trap inside the exception handler thread on corrupted/poisoned PCs.

6. **`EXC_BREAKPOINT` Subcode Filtering (`EXC_ARM_BREAKPOINT` vs `EXC_ARM_DA_DEBUG` & `BRK #imm`)**
   - Included `<mach/arm/exception.h>` and required `codeCnt >= 1 && code[0] == EXC_ARM_BREAKPOINT` everywhere Titanox handles breakpoints, immediately forwarding hardware watchpoints (`EXC_ARM_DA_DEBUG = 0x102`).
   - Phase 2 now requires the exact XNU software-step signature (`codeCnt >= 2 && code[0] == EXC_ARM_BREAKPOINT && code[1] == 0`) AND verifies via `vm_read_overwrite` (`<mach/mach.h>`, iOS SDK-safe) that the instruction at an unchanged `step_pc` is not `BRK #imm` (`(insn & 0xFFE0001Fu) == 0xD4200000u`).

7. **Saved Exception-Port Chaining & Forwarding**
   - Replaced `task_set_exception_ports()` with `task_swap_exception_ports()` for both `EXC_MASK_BREAKPOINT` and lazy `EXC_MASK_BAD_ACCESS` claiming, saving prior `(mask, port, behavior, flavor)` tuples.
   - Added full Mach client RPC forwarding (`forward_to_saved_port()`, called **outside** `g_lock`) supporting all 6 Mach exception behaviors (`EXCEPTION_DEFAULT`, `EXCEPTION_STATE`, `EXCEPTION_STATE_IDENTITY`, with and without `MACH_EXCEPTION_CODES`) and refreshing `ARM_THREAD_STATE64` after `EXCEPTION_DEFAULT` replies (preserving LLDB register edits).

8. **Self-Page Deadlock Protection (`TITANOX_ERR_SELF_PAGE`) & Cache-Line Separation**
   - `titanox_hook(..., TITANOX_ENGINE_PAGE)` rejects any target whose page overlaps `hook.c`, `mach_excServer.c`, or critical Mach/lock routines with `TITANOX_ERR_SELF_PAGE`.
   - Isolated read-mostly `g_hot_hw`, `g_lock`, and write-heavy atomic diagnostics `g_diag` onto separate 64-byte cache lines.

9. **Aligned MIG Thread-State Copy & Exact `new_stateCnt`**
   - Eliminated misaligned 4-byte-packed `arm_thread_state64_t*` dereferences by copying `old_state` into a stack-aligned local `arm_thread_state64_t ts` via `memcpy`, copying back via `memcpy`, and setting `*new_stateCnt = ARM_THREAD_STATE64_COUNT` (eliminating uninitialized reply tail bytes).

### High-Severity Fixes

10. **Publication Order in `titanox_hook_install()`**
    - Publishes `*out_orig = titanox_sign_fptr(target)` with release semantics **before** activating the hook via `titanox_hook()`, clearing `*out_orig = NULL` on failure.

11. **Error Propagation, Rollback, Input Validation, and Full `BCR_ENABLE` Re-Arm**
    - Validated non-null, 4-byte alignment, `target != replacement`, and `< MACH_VM_MAX_ADDRESS` for both target and replacement.
    - Made `program_hw_all_threads_locked()` and `thread_set_step()` return `bool`, rolling back `g_hooks`/`g_hot_hw`/`st->stepping`/NX state on failure, and writing full `BCR_ENABLE` (`0x1e5u`) + `bvr` on re-arm (never `|= 1u`).

12. **Thread-Exit TLS Destructor & Growable `g_steps` Table**
    - Registered a `pthread_key_create` destructor (`thread_exit_destructor`) to purge a dying thread's `step_entry_t` and re-strip NX if needed.
    - Made `g_steps` dynamically growable beyond the 128-entry inline buffer (up to 4096) so high thread counts do not crash innocent threads on PAGE fallback.

13. **LL/SC Atomic Prologue Guard (`TITANOX_ERR_LLSC_PROLOGUE`)**
    - Safely reads the first 32-bit instruction via `vm_read_overwrite` (`<mach/mach.h>`) and rejects ARMv8-A exclusive load prologues (`LDXR`/`LDAXR`/`LDXRB`/`LDAXRB`/`LDXRH`/`LDAXRH`/`LDXP`/`LDAXP`) that would livelock under single-step.

14. **`titanox::OrigFn` Forwarding, Null Safety, PAC Signing, & Variadics**
    - Included `<utility>`, `<type_traits>`, `<cstdlib>`; added perfect forwarding (`detail::ForwardArg`), null-target safety, RAII `OrigGuard`, `titanox_sign_fptr`, and C-variadic specialization `OrigFn<R(Args..., ...)>`.

15. **Synchronized Exception Server Startup & `pthread_threadid_np` Fallback**
    - Synchronized `exception_handler` startup via `exc_thread_start_t` (passing `server_port` directly, waiting until `g_exc_tid` is stored, using `mach_thread_self()` fallback if `pthread_threadid_np` fails, and joining/cleaning up cleanly if `task_swap_exception_ports` fails).

16. **Hardware Watchpoint (`__wvr`/`__wcr`) & Foreign Breakpoint Preservation**
    - Tracked Titanox-owned HW slots in `g_owned_hw_mask`. `program_hw_all_threads_locked()` reads existing debug state (`task_get_state` / `dbg_get`) and updates **only** Titanox-owned BVR/BCR indices, preserving all hardware watchpoints (`Sx::Watch` / LLDB) and foreign HW breakpoints. `alloc_hw_index_locked()` skips foreign-enabled BVR/BCR slots.

### Medium & Low Fixes

17. **MIG Server Loop Options & Termination Codes**: Passed `MACH_RCV_LARGE` to `mach_msg_server()` and broke out cleanly on `MACH_RCV_INVALID_NAME`, `MACH_RCV_PORT_DIED`, or `MACH_RCV_PORT_CHANGED`.
18. **Structured Error API & Capacity Query**: Added `titanox_error_t`, `titanox_last_error()`, `titanox_max_hooks()` (`256`), and C++ wrappers `titanox::LastError()`, `titanox::MaxTotalHooks()`, `titanox::HwSlots()`, `titanox::Shutdown()`, `titanox::SignFunctionPtr()`, `titanox::StripPac()`.
19. **Symbol Hygiene & Prefixed MIG Stubs**: Prefixed MIG symbols (`titanox_mach_exc_server`, `titanox_catch_mach_exception_raise*`, `titanox_catch_mach_exc_subsystem`) with hidden visibility; introduced `titanox_hook_batch()`/`titanox_unhook_batch()` performing a single thread-state sweep and guarded unprefixed `hook()`/`unhook()` as `static inline` under `#ifdef TITANOX_LEGACY_API`.
20. **Clean Teardown (`titanox_shutdown()`)**: Unhooks all active hooks, clears `MDSCR_SS` on all stepping threads (including PAGE-only steppers!), restores saved task exception ports, destroys `g_server` receive right to wake `exception_handler`, joins the thread outside `g_lock`, and frees dynamic `g_steps` (retaining `g_tls_key` for process lifetime to avoid unlocked `pthread_setspecific` races).
21. **`TITANOX_CALL_ORIG` Macro Hardening**: Single evaluation of `TARGET`, `uintptr_t` casts (zero `-Wpedantic` warnings), PAC signing, `TITANOX_CALL_ORIG0` / `TITANOX_CALL_ORIG_VOID0` for ISO C 0-arg calls, and automatic disarm.
22. **Fast Hot-Path Timing & Batch Sweeps**: Replaced `clock_gettime` in the exception handler with user-space `mach_approximate_time()` converted lazily inside `titanox_stats()`; batched `titanox_hook_batch`/`titanox_unhook_batch` into one `program_hw_all_threads_locked()` sweep.
23. **Portability Hygiene**: Non-empty stub TU in `mach_excServer.c` `#else`; `extern "C"` wrapper in `mach_excServer.h`; `iPhoneOS.sdk`-compatible `vm_region_64` / `vm_read_overwrite` (`<mach/mach.h>`, no missing `<mach/mach_vm.h>`) preserving original page protections (`RWX <-> RW`, `RX <-> R`, `--X <-> ---`); `pthread_once` + 128-bit `ticks_to_ms`; C11 `_Atomic uint64_t` / C++ `std::atomic<uint64_t>` diagnostics.

---

## Round 1 Baseline Audit Summary (Preserved)

- Mach port send-right deallocation (`thread`, `task`) on `KERN_SUCCESS` replies only (preventing uref exhaustion).
- Exception handler thread (`g_exc_tid`) excluded from HW breakpoint programming.
- Zero-syscall fast path (`g_step_count == 0 && is_bkpt`) scanning dense `g_hot_hw` cache.
- Read-only `titanox_hw_slots()` (`sysctlbyname("hw.optional.breakpoint")` clamped to `[1, 16]`) without spawning the exception server thread.
- Zero Foundation/CoreFoundation/ObjC dependencies.
