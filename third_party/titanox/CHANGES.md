# Titanox Breakpoint Hooking Engine — Audit & Optimization Changelog

Integrated into `third_party/titanox/` as a standalone, self-contained C/C++ hooking backend for non-jailbroken iOS (`arm64` / `arm64e`), with per-thread single-step original-call support, 12 audited bugfixes, and 5 optimizations.

---

## Bugs Found & Fixed

1. **Mach Port Reference Leak on Every Handled Exception (Critical)**
   - **Cause:** `EXCEPTION_STATE_IDENTITY` transfers new send rights for `thread` and `task` into the task's IPC port table on every exception. When `catch_mach_exception_raise_state_identity` returns `KERN_SUCCESS`, `mach_msg_server` does **not** call `mach_msg_destroy()` on the request message (it only destroys on error replies). Every hook hit leaked `+1` uref on both `thread` and `task`, eventually exhausting the port reference count (`urefs` saturation/crash on long sessions).
   - **Fix:** Deallocate `thread` and `task` via `mach_port_deallocate(mach_task_self(), ...)` when (and only when) `result == KERN_SUCCESS`. Also removed the unused `task_get_exception_ports()` call in `engine_init_locked()` that leaked existing exception port rights.

2. **Self-Deadlock on Exception Handler Thread (Critical)**
   - **Cause:** `program_hw_all_threads()` armed hardware breakpoints on **every** thread returned by `task_threads()`, including the Mach exception server thread itself. Hooking any function reachable from the exception thread caused an instant self-deadlock.
   - **Fix:** Capture `g_exc_tid` immediately via `pthread_threadid_np()` on thread creation (and on server thread entry) and skip `g_exc_tid` in `program_hw_all_threads_locked()`.

3. **Active Single-Step State Clobbered by Concurrent `titanox_hook` / `titanox_unhook` (Critical)**
   - **Cause:** `program_hw_all_threads()` wrote a zero-initialized `arm_debug_state64_t` (with `MDSCR_SS == 0` and all active `bcr` bits set) to all threads. If another thread was mid-Phase 2 single-step, this cleared `MDSCR_SS` (orphaning its `step_entry_t` in `phase == 2` forever) and re-enabled the breakpoint it was stepping over.
   - **Fix:** Under `g_lock`, `program_hw_all_threads_locked()` checks if each thread has an active Phase 2 `stepping` entry and preserves `MDSCR_SS` plus the disabled `bcr[step_hw_index]` bit in a per-thread copy of the debug state.

4. **Unhooking Mid-Step Re-Enabled Freed HW Slot / Re-Stripped Unhooked NX Page (Critical)**
   - **Cause:** `titanox_unhook()` removed the hook from `g_hooks` without updating `g_steps`. A thread in Phase 1 leaked its step entry; a thread in Phase 2 completed its step and blindly set `dbg.__bcr[hw_index] |= 1` (re-arming an unhooked/cleared slot) or called `page_set_exec(..., false)` (re-stripping execute from an unhooked page, crashing the app).
   - **Fix:** `titanox_unhook()` purges matching frames from all threads' `arm_stack`s and clears `rearm_hw` / `rearm_page` on any in-flight Phase 2 entry so step completion only clears `MDSCR_SS`.

5. **Nested Hooked Calls Inside `TITANOX_CALL_ORIG` Argument Expressions Clobbered Outer Arm State (Critical)**
   - **Cause:** `g_steps` stored only a single `target` per thread (`phase = 1`). In `TITANOX_CALL_ORIG(RET, SIG, targetA, arg_calling_hooked_B())`, the comma operator arms `targetA` before evaluating arguments; when `detourB` called `titanox_orig_arm(targetB)`, it overwrote `targetA`'s entry, causing `targetA(...)` to re-enter `detourA` in infinite recursion.
   - **Fix:** Added a per-thread armed-target stack (`arm_stack[8]`) in `step_entry_t`, added `titanox_orig_disarm()`, and added C++ `titanox::OrigFn<R(Args...)>` (which evaluates arguments before arming). Also made `titanox_orig_arm()` a no-op if `target` is not currently hooked (preventing leaked entries).

6. **Exception Type & Fault Address Not Validated — Real Data Segfaults Swallowed (Critical)**
   - **Cause:** `handle_state_identity` did not check `exception == EXC_BREAKPOINT` in Phase 2, and did not check `code[0] == KERN_PROTECTION_FAILURE && code[1] == pc` for `EXC_BAD_ACCESS` in the PAGE engine. If a single-stepped instruction dereferenced `NULL` (e.g., IL2CPP `NullReferenceException`), Phase 2 or the PAGE fallback swallowed `EXC_BAD_ACCESS` and returned `KERN_SUCCESS` at the same PC in an infinite loop.
   - **Fix:** Phase 2 only returns `KERN_SUCCESS` on `EXC_BREAKPOINT`; on any other exception during Phase 2, it cleans up `MDSCR_SS` + re-arms and returns `KERN_FAILURE` so the real fault propagates. PAGE engine strictly requires `is_exec_fault(code, codeCnt, pc)` (`codeCnt >= 2 && code[0] == KERN_PROTECTION_FAILURE && strip_pac(code[1]) == pc`).

7. **Missing PAC Stripping on `target` & Unaligned Target Acceptance (High)**
   - **Cause:** `strip_pac()` was only applied to `pc`, never to `target` in `titanox_hook`, `titanox_unhook`, or `titanox_orig_arm`. On `arm64e`, signed function pointers failed to match `pc`, failed BVR matching, and corrupted `page_base`. Unaligned addresses were also accepted.
   - **Fix:** Normalize `target` with `strip_pac()` on all entry points and reject non-4-byte-aligned addresses (`(canon_target & 3u) != 0`). Keep `replace` unstripped as `void *` for `arm_thread_state64_set_pc_fptr`.

8. **PAGE Engine Multi-Thread Race Re-Stripping Page While Another Thread Steps (High)**
   - **Cause:** When two threads concurrently stepped on the same NX page, the first thread to finish Phase 2 called `page_set_exec(..., false)`, stripping execute out from under the second stepping thread.
   - **Fix:** Added `page_has_other_stepper_locked(page_base)` refcount check so execute is only re-stripped when the last active stepper on that page finishes.

9. **Buffer Bounds & State Flavor Validation in Exception Handler & HW Slot Allocator (High)**
   - **Cause:** `handle_state_identity` cast `old_state` to `arm_thread_state64_t*` without checking `*flavor == ARM_THREAD_STATE64` or `old_stateCnt >= ARM_THREAD_STATE64_COUNT`. `alloc_hw_index_locked` allowed indices up to 64 while `arm_debug_state64_t::__bvr`/`__bcr` only have 16 elements.
   - **Fix:** Validate `flavor` and `old_stateCnt` bounds on entry; clamp `g_hw_slots` to `[1, 16]` (`TITANOX_MAX_HW_SLOTS`).

10. **Unchecked Mach / `pthread` / `vm_protect` Return Values & Init Failure Recovery (Medium)**
    - **Cause:** `engine_init_locked()` ignored failures from `mach_port_allocate`, `mach_port_insert_right`, `task_set_exception_ports`, and `pthread_create`, setting `g_initialized = true` regardless. `claim_bad_access_locked()` and `page_set_exec()` ignored errors. `exception_handler` spun in `while (1)` even if the port died.
    - **Fix:** Check all return codes, release port rights on failure, propagate `bool` from `engine_init_locked` / `claim_bad_access_locked` / `page_set_exec`, and break out of the server loop on `MACH_RCV_INVALID_NAME` / `MACH_SEND_INVALID_DEST`.

11. **`titanox_hw_slots()` Unintentionally Started Exception Server Thread (Low)**
    - **Cause:** Querying `titanox_hw_slots()` called `engine_init_locked()`, spawning a background thread and hijacking `EXC_MASK_BREAKPOINT` even if no hooks were ever installed.
    - **Fix:** Split `query_hw_slots_locked()` from `engine_init_locked()` so querying slot count is pure read-only `sysctlbyname`.

12. **Diagnostics Underflow Guard (Low)**
    - **Fix:** Guarded `now >= since` in `titanox_stats()` before computing `handler_busy_ms`.

---

## Optimizations Made

1. **Zero-Syscall Hot Path for Normal HW Hook Hits**
   - Previously, every single exception invoked `thread_info(THREAD_IDENTIFIER_INFO)` (a Mach syscall) and scanned 128 `g_steps` entries even when no thread was stepping.
   - Now, when `g_step_count == 0 && exception == EXC_BREAKPOINT`, `handle_state_identity` skips `thread_info()` and `g_steps` completely and scans only the dense `g_hw_fast[0..g_hw_count-1]` cache (at most 6 entries, 1–2 cache lines).

2. **`os_unfair_lock` Replacing `pthread_mutex_t`**
   - Replaced `pthread_mutex_t` with Darwin's low-overhead, priority-inheriting `os_unfair_lock` (`<os/lock.h>`) to minimize uncontended hot-path latency in the exception handler.

3. **Compact Swap-Remove `g_steps` Table**
   - Replaced 128-element sparse scan with a compact `g_steps[0..g_step_count-1]` array using swap-remove, reducing step lookup/cleanup from O(128) to O(active_steppers) (typically 0–2).

4. **Dense HW Hook Cache (`g_hw_fast[16]`)**
   - Maintained a compact HW-only lookup table alongside `g_hooks[256]`, keeping `EXC_BREAKPOINT` dispatch O(hw_hooks <= 6) instead of scanning up to 256 mixed hooks.

5. **Eliminated Unused Heavy Framework Dependencies**
   - Removed unused `<CoreFoundation/CoreFoundation.h>`, `<dlfcn.h>`, `<mach-o/dyld_images.h>`, `<mach-o/nlist.h>`, `<sys/mman.h>`, `<sys/stat.h>`, and `<stdlib.h>` includes from `hook.c`. The engine now compiles with zero Foundation/CoreFoundation/ObjC dependencies and guards all Darwin/ARM64 code behind `#if defined(__APPLE__) && defined(__aarch64__)`.
