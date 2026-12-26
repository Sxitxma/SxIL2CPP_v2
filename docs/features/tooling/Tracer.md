# Managed Call Tracer & Profiler (`Sx::Tracer`)

`Sx::Tracer` records call counts and timings for managed C# methods by swapping `MethodInfo::invoker_method`, using zero hardware hook slots and zero executable code patches. Use it to profile Unity callbacks (`Update`, `Start`, `LateUpdate`), find frame spikes, and export timelines for Perfetto or Chrome Tracing.

- **Include:** `#include "./SxIL2CPP_v2/diagnostics.h"` (or `#include "./SxIL2CPP_v2/include.h"`)
- **Opt-In Macro:** `#define SX_ENABLE_TRACER 1` in `config.h` (default `0`; compiles to zero-cost no-op stubs when off)
- **Header:** `include/SxIL2CPP/Diagnostics/Tracer.hpp`

## Quick Examples

### 1. Trace a whole class and export Perfetto JSON

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_TRACER
void ProfileClassToPerfetto(Sx::Class cls) {
    Sx::Tracer::TraceFilter filter{};
    filter.includeStatic = false;
    filter.maxEvents     = 32768u;

    size_t count = Sx::Tracer::TraceClass(cls, filter);
    SX_LOG_INFO("Tracer", "Tracing %zu methods", count);

    // Later, after letting the game run for a few seconds:
    Sx::Tracer::StopAll(); // Restores invokers but keeps recorded data
    auto outPath = Sx::Platform::Paths::Join(Sx::Platform::Paths::WritableDir(), "trace.json");
    Sx::Tracer::ExportPerfettoJson(outPath);
}
#endif
```

### 2. Trace one method and inspect the hottest calls

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_TRACER
void ProfileSingleMethod(Sx::Method updateMethod) {
    if (!Sx::Tracer::TraceMethod(updateMethod)) return;

    // ... run a few frames ...
    for (const Sx::Tracer::MethodProfileStat& st : Sx::Tracer::GetTopMethods(10)) {
        SX_LOG_INFO("Perf", "calls=%llu total=%lluns max=%lluns",
                    (unsigned long long)st.callCount,
                    (unsigned long long)st.totalNs,
                    (unsigned long long)st.maxNs);
    }
    Sx::Tracer::UntraceMethod(updateMethod);
}
#endif
```

### 3. Read raw trace events and reset buffers

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_TRACER
void DumpRecentEvents() {
    Sx::Tracer::SetMaxEvents(4096u);
    auto events = Sx::Tracer::GetEvents();
    SX_LOG_INFO("Tracer", "Captured %zu events (active methods=%zu)",
                events.size(), Sx::Tracer::TracedMethodCount());
    Sx::Tracer::Clear();
}
#endif
```

## Key APIs

| API | What it does |
| --- | --- |
| `TraceMethod(method)` / `UntraceMethod(method)` | Starts or stops tracing a single `Sx::Method` or `const MethodInfo*` |
| `TraceClass(klass, filter)` | Traces all matching non-abstract, non-generic-definition methods on a class; returns count traced |
| `TraceFilter` | Filters `TraceClass` by `namePrefix`, `nameContains`, `includeStatic` (`true`), and ring cap `maxEvents` (`65536`) |
| `StopAll()` / `Clear()` / `SetMaxEvents(n)` | Restores all invokers (keeping data) / clears events and stats / sets event ring-buffer cap |
| `IsTracing(method)` / `TracedMethodCount()` | Checks if a method is currently traced and returns the total active count |
| `GetEvents()` / `GetStats()` / `GetTopMethods(limit)` | Snapshots raw `TraceEvent` records (`method`, `timestampNs`, `durationNs`, `threadId`, `callerVa`) or aggregated `MethodProfileStat` entries |
| `FormatPerfettoJson()` / `ExportPerfettoJson(path)` | Formats or saves Chrome Tracing / Perfetto JSON (`https://ui.perfetto.dev`) |

## Good to Know

- Uses 0 hardware hook slots and does not patch `.text` memory, making it ideal on Non-JB iOS (where hardware hooks are capped at 6).
- Because it wraps `MethodInfo::invoker_method`, it only captures calls routed through the invoker (Unity lifecycle messages, delegates, reflection, `RuntimeInvoke`), not direct AOT C#-to-C# calls — use `SmartRouter` for those.
- `StopAll()` runs automatically during `Sx::Shutdown()`.

## See Also

- [SmartRouter](../hooking/SmartRouter.md) — hook direct AOT C#-to-C# calls when invoker tracing is not enough
- [Paths](../platform/Paths.md) — pick a writable path for `ExportPerfettoJson`
- [ConfigAndUmbrellas](../platform/ConfigAndUmbrellas.md) — enabling `SX_ENABLE_TRACER` in `config.h`
- [Back to All Features](../../APIReference.md)
