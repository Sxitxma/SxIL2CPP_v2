# Logging (`Log`)

`Sx::Log` provides thread-safe diagnostic logging with platform-native default output, up to 8 custom sinks, and a built-in 64-entry recent log ring buffer. Use `SX_LOG_*` macros for everyday logging and custom sinks to mirror logs into a file, overlay console, or crash report.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Core/Log.hpp` (controlled by `SX_ENABLE_LOGGING`, default `1`)

## Quick Examples

### 1. Set log level and write formatted messages

```cpp
#include "./SxIL2CPP_v2/core.h"

void StartupLog() {
    Sx::Log::SetLevel(Sx::Log::Level::Debug);

    SX_LOG_INFO("Core", "Module base = 0x%llX",
                static_cast<unsigned long long>(Sx::ModuleBase()));
    SX_LOG_WARN("Core", "Optional export missing, using fallback");
    SX_LOG_ERROR("Core", "Binding '%s' failed", "Player.Health");
}
```

### 2. Attach and later remove an extra custom log sink

```cpp
#include "./SxIL2CPP_v2/core.h"
#include <cstdio>

static void FileSink(Sx::Log::Level, std::string_view tag, std::string_view msg, void* ud) {
    auto* f = static_cast<std::FILE*>(ud);
    if (f) {
        std::fprintf(f, "[%.*s] %.*s\n",
                     static_cast<int>(tag.size()), tag.data(),
                     static_cast<int>(msg.size()), msg.data());
    }
}

void AttachFileLogger(std::FILE* logFile) {
    uint32_t token = Sx::Log::AddSink(&FileSink, logFile);
    // ... later before closing logFile:
    Sx::Log::RemoveSink(token);
}
```

### 3. Read recent log history for diagnostics or UI consoles

```cpp
#include "./SxIL2CPP_v2/core.h"

void DumpRecentHistory() {
    for (const Sx::Log::LogEntry& entry : Sx::Log::GetRecentLogs()) {
        // Each entry has timestampMs, level, tag, and message
        (void)entry;
    }
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::Log::Level` | Severity levels: `Trace`, `Debug`, `Info`, `Warn`, `Error`, `Off`. |
| `SetLevel(level)` / `GetLevel()` | Sets or reads the minimum severity level that gets emitted. |
| `SX_LOG_TRACE` / `SX_LOG_DEBUG` / `SX_LOG_INFO` / `SX_LOG_WARN` / `SX_LOG_ERROR` | Printf-style macros `(tag, fmt, ...)`; compiled out to `((void)0)` when `SX_ENABLE_LOGGING == 0`. |
| `Write(level, tag, message)` / `WriteFormatted(level, tag, fmt, ...)` | Direct logging functions without macros. |
| `SetSink(sink, userData)` | Replaces the primary sink; pass `nullptr` to restore the default OS sink. |
| `AddSink(sink, userData)` / `RemoveSink(token)` | Adds/removes up to 8 extra concurrent sinks (`AddSink` returns `0` if full or null). |
| `GetRecentLogs()` / `ClearRecentLogs()` | Returns or clears a chronological snapshot of up to the last 64 `LogEntry` records. |

## Good to Know

- Always call `RemoveSink(token)` before freeing the `userData` pointer (such as a `FILE*` or UI buffer) passed to `AddSink`.
- Do not call `SX_LOG_*` recursively inside your own `SinkFn` callback.
- Set `-DSX_ENABLE_LOGGING=0` in Release builds if you want all `SX_LOG_*` format strings and calls completely removed from the binary.

## See Also

- [Config and Umbrellas](../platform/ConfigAndUmbrellas.md)
- [CrashGuard](../tooling/CrashGuard.md)
- [Debug Checks](../core/DebugChecks.md)
- [Back to All Features](../../APIReference.md)
