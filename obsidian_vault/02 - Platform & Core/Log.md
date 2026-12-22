---
title: Log
tags:
  - api
  - layer/platform-core
  - core
  - logging
  - diagnostics
aliases:
  - Log.hpp
  - Sx::Log
  - SX_LOG_INFO
  - GetRecentLogs
layer: Platform & Core
header: include/SxIL2CPP/Core/Log.hpp
namespace: Sx::Log
toggle: SX_ENABLE_LOGGING
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Log (`Core/Log.hpp`)

## Plain-English Overview

`Sx::Log` is a zero-allocation-on-format, thread-safe logging system with 6 severity levels, platform-native default sinks (Win32 `OutputDebugStringA` + `stderr`, Android `logcat` with 1023-byte line chunking, Linux/iOS `stderr`), a **primary sink override** (`SetSink`), **up to 8 concurrent secondary sinks** (`AddSink` / `RemoveSink` — used by `DevBridge` live log streaming or file writers), and a built-in **64-entry chronological ring buffer** (`GetRecentLogs`) consumed by [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) and [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md).

When `SX_ENABLE_LOGGING` is set to `0` in `config.h`, every `SX_LOG_*` macro compiles completely out to `((void)0)` with zero binary string or formatting overhead.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Core/Log.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx::Log`
> - **Toggle:** `SX_ENABLE_LOGGING` (default `1`; `0` compiles out all `SX_LOG_*` macros and turns `Write`/`WriteFormatted` into no-ops)
> - **4-Platform Support:**
>   - **Windows:** Formats `[SxIL2CPP][LEVEL][tag] message\n` into a 2048B stack buffer → `OutputDebugStringA` + `stderr`.
>   - **Android:** Maps levels to `ANDROID_LOG_VERBOSE..ERROR` and automatically chunks long messages into ≤1023-byte `__android_log_write` calls so `logcat` never truncates dump/report output!
>   - **Linux & iOS:** Formats `[SxIL2CPP][LEVEL][tag] message\n` → `stderr`.

---

## Complete Enum, Struct, Function & Macro Reference

### 1. `enum class Level : uint8_t`

```cpp
enum class Level : uint8_t {
    Trace = 0,
    Debug = 1,
    Info  = 2, // Default active level
    Warn  = 3,
    Error = 4,
    Off   = 5,
};
```

### 2. `struct LogEntry` & `using SinkFn`

```cpp
struct LogEntry {
    uint64_t    timestampMs = 0; // Steady-clock milliseconds
    Level       level       = Level::Info;
    std::string tag;             // Up to 64B preserved in ring buffer
    std::string message;         // Up to 512B preserved in ring buffer
};

using SinkFn = void (*)(Level level, std::string_view tag, std::string_view message, void* userData);
```

### 3. Functions (`namespace Sx::Log`)

| Function | Signature | Behavior |
|---|---|---|
| `SetLevel` | `void SetLevel(Level level) noexcept` | Atomically sets the minimum log level (default `Level::Info`). Set `Level::Off` to silence all logs at runtime. |
| `GetLevel` | `Level GetLevel() noexcept` | Atomically reads the active minimum log level. |
| `SetSink` | `void SetSink(SinkFn sink, void* userData = nullptr) noexcept` | Overrides the primary sink (replacing the default platform sink). Pass `nullptr` to restore the default OS sink. |
| `AddSink` | `uint32_t AddSink(SinkFn sink, void* userData = nullptr) noexcept` | Adds a concurrent extra sink (up to **8** active extra sinks alongside the primary/default sink). Returns a non-zero token on success, or `0` if `sink == nullptr` or all 8 slots are full. |
| `RemoveSink` | `bool RemoveSink(uint32_t token) noexcept` | Removes an extra sink previously added with `AddSink`. Returns `true` if found and removed. |
| `GetRecentLogs` | `std::vector<LogEntry> GetRecentLogs()` | Returns a chronological snapshot of up to the **last 64** logged entries (recorded whenever `level >= GetLevel()`). |
| `ClearRecentLogs` | `void ClearRecentLogs() noexcept` | Clears the 64-entry ring buffer. |
| `Write` | `void Write(Level level, std::string_view tag, std::string_view message) noexcept` | Records into the ring buffer, then invokes the primary (or default) sink plus all active extra sinks **outside** the sink mutex (prevents deadlock if a sink logs or locks). |
| `WriteFormatted` | `void WriteFormatted(Level level, std::string_view tag, const char* fmt, ...) noexcept` | `printf`-style formatting into a 2048-byte stack buffer, forwarding to `Write()`. |

### 4. Convenience Macros

```cpp
SX_LOG_TRACE(tag, fmt, ...)
SX_LOG_DEBUG(tag, fmt, ...)
SX_LOG_INFO(tag, fmt, ...)
SX_LOG_WARN(tag, fmt, ...)
SX_LOG_ERROR(tag, fmt, ...)
```

- Supports both zero-vararg (`SX_LOG_INFO("Boot", "Initialized")`) and formatted arguments across MSVC (both traditional and `/Zc:preprocessor`), Clang, and GCC via `__VA_OPT__`.
- Compiles to `((void)0)` when `SX_ENABLE_LOGGING == 0`.

---

## Real-World Game RE/Modding Examples

### Example 1: Adding a File Logger Sink Alongside Default Console/Logcat Output

```cpp
#include "./SxIL2CPP_v2/core.h"
#include <cstdio>

static std::FILE* g_logFile = nullptr;
static uint32_t   g_fileSinkToken = 0;

static void FileSink(Sx::Log::Level lvl, std::string_view tag, std::string_view msg, void* ud) {
    auto* fp = static_cast<std::FILE*>(ud);
    if (!fp) return;
    std::fprintf(fp, "[L%u][%.*s] %.*s\n",
                 static_cast<unsigned>(lvl),
                 static_cast<int>(tag.size()), tag.data(),
                 static_cast<int>(msg.size()), msg.data());
    std::fflush(fp);
}

void EnableModFileLogging() {
    std::string dir = Sx::Platform::Paths::WritableDir();
    if (!Sx::Platform::Paths::EnsureDir(dir)) return;
    std::string path = Sx::Platform::Paths::Join(dir, "mod.log");

#if defined(_MSC_VER)
    (void)fopen_s(&g_logFile, path.c_str(), "a");
#else
    g_logFile = std::fopen(path.c_str(), "a");
#endif
    if (g_logFile) {
        Sx::Log::SetLevel(Sx::Log::Level::Debug);
        // Keeps default Windows DebugView / Android logcat active too!
        g_fileSinkToken = Sx::Log::AddSink(&FileSink, g_logFile);
        SX_LOG_INFO("Boot", "File logging attached at %s", path.c_str());
    }
}
```

---

## Pitfalls & Best Practices

> [!TIP]
> **Use `AddSink` Instead of `SetSink` When Adding Extra Observers**
> `SetSink` *replaces* the default OS sink (`OutputDebugStringA` / `logcat` / `stderr`). Use `AddSink` to attach ImGui log windows, file loggers, or telemetry listeners without losing native debugger output — and always call `RemoveSink(token)` before freeing `userData`.

> [!WARNING]
> **Never Call `SX_LOG_*` Recursively From Inside Your Own `SinkFn`**
> Calling `Sx::Log::Write` from inside a registered sink invokes that sink again, causing infinite stack recursion.

---

## Cross-References (XRefs)

- **Built On:** [Platform & ABI](Platform%20&%20ABI.md) · [Config & Umbrellas](Config%20&%20Umbrellas.md)
- **Consumers of `GetRecentLogs()` / `AddSink()`:** [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) · [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md) · [DebugChecks](DebugChecks.md) · [Bindings & BindingSet](Bindings%20&%20BindingSet.md)
- **Concepts:** [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) · [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md)
