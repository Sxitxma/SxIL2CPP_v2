---
title: CrashGuard — Crash Forensics (Sx::CrashGuard)
tags:
  - diagnostics
  - crashguard
  - crash-reporter
  - tooling
  - opt-in
  - async-signal-safe
aliases:
  - Sx::CrashGuard
  - CrashGuardOptions
  - FormatDiagnosticsSnapshot
layer: tooling
header: include/SxIL2CPP/Diagnostics/CrashGuard.hpp
namespace: Sx::CrashGuard
toggle: SX_ENABLE_CRASHGUARD (default 0)
platforms:
  - windows
  - linux
  - android
  - ios
---

# CrashGuard (`Sx::CrashGuard`)

## Plain-English Overview

`Sx::CrashGuard` is an opt-in, non-intrusive crash forensics handler that writes a complete diagnostic report (`sx_last_crash.txt`) whenever a fatal native fault occurs — without breaking `SafeMem` reads, IL2CPP managed `NullReferenceException` recovery, or the host game's own crash reporters.

To remain safe when the heap or locks are already corrupted at crash time, `CrashGuard::Install()` **pre-allocates everything up front**:
- The resolved UTF-8 (and UTF-16 on Windows) output path (`<outputDir>/sx_last_crash.txt`),
- A static **64 KiB** formatting scratch buffer written via an allocation-free `ScratchWriter` (zero `malloc`, zero `snprintf`),
- Cached `Platform::Env::Summary()`, IL2CPP `ModuleBase()`, and `ModuleBuildId`,
- A lock-free **64-slot seqlock ring mirror** of recent `Sx::Log` lines so crash handlers can read recent log history without acquiring any mutex.

> [!NOTE]
> **Opt-In Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Diagnostics/CrashGuard.hpp` (included by `diagnostics.h` and `include.h`)
> - **CMake Target:** `SxIL2CPP_CrashGuard` (enabled when `-DSX_ENABLE_CRASHGUARD=ON`)
> - **Toggle:** `SX_ENABLE_CRASHGUARD` — defaults to **`0`** (`OFF`). When disabled, every function compiles to a zero-overhead inline no-op stub returning `false` or `{}`.
> - **Shutdown Safety:** Automatically registers `CrashGuard::Uninstall()` in [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) so `Sx::Shutdown()` restores previous OS handlers and unregisters the log sink.
> - **Windows (`x64`/`x86`):** Installs a **last-chance** `AddVectoredExceptionHandler(0, ...)` (checking `SafeMem::IsInSafeGuard()` first, using a leak-on-exit heap-wrapped pre-spawned `StackOverflowWriterLoop` thread on `STATUS_STACK_OVERFLOW` so Windows `LdrpLoaderLock` process exit never deadlocks on `std::thread::join()`, and writing an async-safe Stage 1 snapshot before `SafeCall`-guarded Stage 2 enrichment) plus `SetUnhandledExceptionFilter`, writing via raw Win32 `CreateFileW`/`WriteFile`/`CloseHandle`.
> - **Linux / Android / iOS (POSIX):** Installs `sigaction` with `SA_SIGINFO | SA_ONSTACK` + thread-tracked `sigaltstack` (`g_altStackThread`) on `SIGSEGV`, `SIGBUS`, `SIGABRT`, `SIGILL`, and `SIGFPE`, checks `SafeMem::IsInSafeGuard()` and `Watch::Detail::g_posixFaultPreFilter` first, extracts `arm64e` `__opaque_pc`/`__opaque_fp` and frame-chain `initialFp`/`nextFp` via non-faulting `ptrauth_strip` (`XPACI`/`XPACD`, never `arm_thread_state64_get_pc`/`get_fp` `AUTIA`/`AUTDA` FPAC traps!), unwinds frames strictly via pre-cached module spans + `SafeMem::ReadNoFault` (zero `dladdr`, `backtrace`, `_Unwind_Backtrace`, `malloc`, or mutexes in signal context!), and writes via async-signal-safe `open(O_CLOEXEC)`/`write`/`close`.

---

## Complete Type & Function Reference

### `struct CrashGuardOptions`

```cpp
namespace Sx::CrashGuard {

struct CrashGuardOptions {
    std::string_view outputDir            = {};
    bool             captureManagedStack  = false;
    bool             chainPreviousHandler = true;
};

} // namespace Sx::CrashGuard
```

| Field | Type | Default | Description |
|---|---|---|---|
| `outputDir` | `std::string_view` | `{}` | Target directory for `sx_last_crash.txt`. Empty defaults to [Platform::Paths::WritableDir()](../02%20-%20Platform%20&%20Core/Paths.md). Created via `Paths::EnsureDir()` at `Install()` time. |
| `captureManagedStack` | `bool` | `false` | Opt-in managed stack walk during crash capture (defaults to `false` because walking IL2CPP frames on a corrupted stack can secondary-fault). |
| `chainPreviousHandler` | `bool` | `true` | Chains to the previously installed UEF (Windows) or `sigaction` handler (POSIX) after writing the crash report. |

### Functions

| Function | Signature | Description |
|---|---|---|
| `Install` | `[[nodiscard]] bool Install(const CrashGuardOptions& opts = {});` | Pre-allocates path/env/log-ring state, installs OS crash handlers, and registers `Uninstall()` with `CacheRegistry`. Re-calling updates options and cached build metadata safely. Returns `false` when disabled or path is invalid. |
| `Uninstall` | `void Uninstall();` | Removes VEH/UEF (Windows) or restores `sigaction` handlers (POSIX — only if our handler is still active) and removes the `Sx::Log` sink. Safe to call multiple times. |
| `IsInstalled` | `[[nodiscard]] bool IsInstalled() noexcept;` | Returns `true` while handlers are actively installed. |
| `LastCrashPath` | `[[nodiscard]] std::string LastCrashPath();` | Returns the resolved full path to `sx_last_crash.txt` configured at `Install()` time. |
| `FormatDiagnosticsSnapshot` | `[[nodiscard]] std::string FormatDiagnosticsSnapshot(uintptr_t faultAddr = 0, uint32_t code = 0);` | Formats a complete diagnostics report on demand (environment summary, fault address + module + RVA, native backtrace, optional managed stack, active hooks & Titanox telemetry, and recent logs). Ideal for non-fatal bug reports or `DevBridge` diagnostics. |

---

## Report Contents (`sx_last_crash.txt`)

Every generated crash file (and `FormatDiagnosticsSnapshot()` string) includes:
1. **Runtime Environment Summary:** OS, architecture, process name, Wine/Proton/Emulator/JB flags (`Platform::Env::Summary()`), cached IL2CPP module base & `ModuleBuildId`.
2. **Fault Information:** Exception/signal code, faulting virtual address, owning module basename, and **RVA** relative to module base.
3. **Native Backtrace:** Up to 32 frames resolved with module + RVA offsets.
4. **Optional Managed Stack:** Included when `captureManagedStack == true` and safe to walk.
5. **Active Hooks & Telemetry:** Backend name (`MinHook` / `Dobby` / `Titanox` / `Substrate`), active hook list, HW slot usage, and Titanox exception counters (when `SX_ENABLE_HOOKS == 1`).
6. **Recent Logs:** Up to 64 recent entries from the lock-free async-safe seqlock ring.

---

## Real-World C++20 Examples

### 1. Installing `CrashGuard` Right After `Sx::Init()`

```cpp
#include "./SxIL2CPP_v2/include.h"

void SetupDiagnostics() {
#if SX_ENABLE_CRASHGUARD
    Sx::CrashGuard::CrashGuardOptions opts{};
    opts.outputDir            = Sx::Platform::Paths::WritableDir();
    opts.captureManagedStack  = false; // safest on corrupted stacks
    opts.chainPreviousHandler = true;  // preserve Unity's CrashHandler / IL2CPP NRE

    if (Sx::CrashGuard::Install(opts)) {
        SX_LOG_INFO("CrashGuard", "Armed -> %s", Sx::CrashGuard::LastCrashPath().c_str());
    }
#endif
}
```

### 2. Capturing a Non-Fatal Diagnostics Bundle on Demand

```cpp
#include "./SxIL2CPP_v2/include.h"

void DumpBugReportOnAssertionFailure() {
#if SX_ENABLE_CRASHGUARD
    const std::string report = Sx::CrashGuard::FormatDiagnosticsSnapshot();
    SX_LOG_ERROR("BugReport", "\n%s", report.c_str());
#endif
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Call `Install()` After `Sx::Init()` (or Re-Call It Once Initialized)**
> `Install()` caches `Sx::ModuleBase()` and `Env::ModuleBuildId(Sx::Module())` so crash-time formatting never has to touch loader locks. If you install `CrashGuard` very early during `DllMain`/`JNI_OnLoad` before `Sx::Init()`, call `Install(opts)` a second time after `Sx::Init()` succeeds to refresh the cached module base and build ID.

> [!WARNING]
> **Keep `captureManagedStack = false` in Field Testing**
> Walking IL2CPP's managed stack (`Diagnostics & StackWalk`) inspects thread-local runtime frames, which is helpful for clean logic bugs but risky during heap/stack corruption. Prefer `false` for crash handlers and inspect managed frames explicitly in non-fatal `FormatDiagnosticsSnapshot()` calls.

> [!TIP]
> **Correlate `sx_last_crash.txt` RVAs with `FunctionIndex` or IDA**
> Because `CrashGuard` records the exact `ModuleBuildId` and faulting RVA, you can drop the RVA straight into an IDA/Ghidra database populated by [sx_cli.py export](Offline%20CLI%20%28sx_cli%29.md) or look it up live with [FunctionIndex::FindMethodContaining](Binary%20ImageView%20&%20FunctionIndex.md).

---

## Cross-References (XRefs)

- **Environment & Storage:** [Paths](../02%20-%20Platform%20&%20Core/Paths.md) · [Env](../02%20-%20Platform%20&%20Core/Env.md) · [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md) · [Log](../02%20-%20Platform%20&%20Core/Log.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md)
- **Stack & Hook Forensics:** [Diagnostics & StackWalk](../04%20-%20System%20Types/Diagnostics%20&%20StackWalk.md) · [Hook & ScopedHook](../06%20-%20Hooking%20&%20Memory/Hook%20&%20ScopedHook.md) · [Titanox Non-JB iOS](../06%20-%20Hooking%20&%20Memory/Titanox%20Non-JB%20iOS.md)
- **Post-Crash Analysis:** [Binary ImageView & FunctionIndex](Binary%20ImageView%20&%20FunctionIndex.md) · [Offline CLI (sx_cli)](Offline%20CLI%20%28sx_cli%29.md)
- **Concepts:** [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) · [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md)
- **Recipes:** [Recipe - Non-Root Android & BlueStacks Setup](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md) · [Recipe - Mobile Live Debugging with DevBridge & Watch](../08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md)
- **Layer MOC:** [_Dumpers & Tooling MOC](_Dumpers%20&%20Tooling%20MOC.md)
