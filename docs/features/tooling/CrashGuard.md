# Crash Diagnostics (`Sx::CrashGuard`)

`Sx::CrashGuard` installs crash handlers across Windows, Linux, Android, and iOS that write a detailed `sx_last_crash.txt` report when the process faults. Use it to capture the crashing module and RVA, native stack trace, active hooks, and recent `Sx::Log` messages without allocating memory during a crash.

- **Include:** `#include "./SxIL2CPP_v2/diagnostics.h"` (or `#include "./SxIL2CPP_v2/include.h"`)
- **Opt-In Macro:** `#define SX_ENABLE_CRASHGUARD 1` in `config.h` (default `0`; compiles to zero-cost no-op stubs when off)
- **Header:** `include/SxIL2CPP/Diagnostics/CrashGuard.hpp`

## Quick Examples

### 1. Install crash reporting at startup

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_CRASHGUARD
void EnableCrashReports() {
    Sx::CrashGuard::CrashGuardOptions opts{};
    opts.outputDir            = Sx::Platform::Paths::WritableDir();
    opts.captureManagedStack  = false;
    opts.chainPreviousHandler = true;

    if (Sx::CrashGuard::Install(opts)) {
        SX_LOG_INFO("Crash", "Report path: %s", Sx::CrashGuard::LastCrashPath().c_str());
    }
}
#endif
```

### 2. Capture a manual snapshot for a non-fatal bug report

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_CRASHGUARD
void LogManualDiagnostics(uintptr_t suspiciousAddr) {
    if (!Sx::CrashGuard::IsInstalled()) return;
    std::string report = Sx::CrashGuard::FormatDiagnosticsSnapshot(suspiciousAddr, 0);
    SX_LOG_WARN("BugReport", "\n%s", report.c_str());
}

void CleanupCrashGuard() {
    Sx::CrashGuard::Uninstall();
}
#endif
```

## Key APIs

| API | What it does |
| --- | --- |
| `Sx::CrashGuard::Install(opts)` | Installs crash handlers, pre-allocates buffers and output path, and registers auto-cleanup on `Sx::Shutdown()` |
| `Sx::CrashGuard::Uninstall()` | Removes installed crash handlers and releases internal sinks (safe to call more than once) |
| `Sx::CrashGuard::IsInstalled()` | Returns `true` while handlers are active |
| `Sx::CrashGuard::LastCrashPath()` | Returns the resolved full path to `sx_last_crash.txt` set during `Install()` |
| `Sx::CrashGuard::FormatDiagnosticsSnapshot(faultAddr, code)` | Formats environment info, module/RVA, native backtrace, optional managed stack, active hooks, and recent `Sx::Log` entries |
| `CrashGuardOptions` | `outputDir` (defaults to `Paths::WritableDir()`), `captureManagedStack` (`false`), `chainPreviousHandler` (`true`) |

## Good to Know

- All paths and scratch buffers are pre-allocated inside `Install()` so the crash path avoids heap allocations.
- Keep `chainPreviousHandler = true` so `Sx::Platform::SafeMem` (`IsInSafeGuard()`) and IL2CPP's own `NullReferenceException` handlers continue to work normally without false crash reports.
- If you install `CrashGuard` before IL2CPP loads, call `Install()` again after `Sx::Init()` so handlers chain in the right order.

## See Also

- [Log](../core/Log.md) — recent `Sx::Log` entries included automatically in crash reports
- [SafeMem](../platform/SafeMem.md) — non-crashing memory reads that cooperate with `CrashGuard`
- [Paths](../platform/Paths.md) — default writable directory for `sx_last_crash.txt`
- [ImageView](ImageView.md) — map a crash address or RVA back to a C# `Sx::Method`
- [Back to All Features](../../APIReference.md)
