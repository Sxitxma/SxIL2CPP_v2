---
title: Tracer & Perfetto Profiler (Sx::Tracer)
tags:
  - diagnostics
  - tracer
  - profiler
  - perfetto
  - zero-hw-slot
  - opt-in
aliases:
  - Sx::Tracer
  - TraceFilter
  - TraceEvent
  - MethodProfileStat
  - ExportPerfettoJson
layer: tooling
header: include/SxIL2CPP/Diagnostics/Tracer.hpp
namespace: Sx::Tracer
toggle: SX_ENABLE_TRACER (default 0)
platforms:
  - windows
  - linux
  - android
  - ios
---

# Tracer & Perfetto Profiler (`Sx::Tracer`)

## Plain-English Overview

`Sx::Tracer` is a **zero-ASM, zero-`.text`-patch, zero-HW-slot** managed call tracer and latency profiler. Instead of installing native inline detours or consuming precious ARM64 hardware breakpoint slots on non-jailbroken iOS, `Sx::Tracer` atomically swaps `MethodInfo::invoker_method` with a single compile-time static C++ dispatcher (`InvokerDispatch`).

Because `MethodInfo` lives in writable runtime metadata memory (never `__TEXT`), you can trace **hundreds of methods on a class simultaneously** with:
- **0 Titanox hardware breakpoint slots** (100% W^X and `arm64e` PAC safe!),
- **0 machine-code patches** and **0 runtime JIT stubs**,
- **Full Unity 2018–6000+ ABI coverage:** Automatically probes whether `invoker_method` sits at `MethodInfo` slot `[1]` (Unity `< 2021.2`) or slot `[2]` (Unity `>= 2021.2` / Unity 6) via `SafeMem::ReadNoFault`, and uses a 5-parameter universal invoker ABI shim compatible with both legacy 4-arg `void*`-returning invokers and Unity 2022.2+/Unity 6 5-arg `retBuf` invokers across `x64`, `x86`, `ARM64`, and `ARM32`.
- **Direct Perfetto UI export:** Exports captured events as Chrome Tracing / Perfetto JSON ready to drag-and-drop into `https://ui.perfetto.dev`.

> [!NOTE]
> **Opt-In Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Diagnostics/Tracer.hpp` (included by `diagnostics.h` and `include.h`)
> - **CMake Target:** `SxIL2CPP_Tracer` (enabled when `-DSX_ENABLE_TRACER=ON`)
> - **Toggle:** `SX_ENABLE_TRACER` — defaults to **`0`** (`OFF`). When disabled, every function compiles to a zero-overhead inline no-op stub returning `false` / `0` / `{}`.
> - **Shutdown Safety:** Automatically registers `Tracer::StopAll()` in [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) and keeps retired slots alive in a tombstone table so calls racing with `UntraceMethod()` / `StopAll()` never UAF or drop their original invoker.
> - **4-Platform Support:** Identical zero-HW-slot behavior on **Windows** (`x64`/`x86`), **Linux** (`x64`/`arm64`), **Android** (Root & Non-Root), and **iOS** (JB & Non-JB `arm64`/`arm64e`, strips PAC before slot comparison via `SX_STRIP_PAC`).

---

## Complete Struct & Function Reference

### `struct TraceFilter`

Controls which methods `TraceClass()` hooks and sets the trace event ring-buffer cap.

| Field | Type | Default | Description |
|---|---|---|---|
| `namePrefix` | `std::string_view` | `{}` | If non-empty, only trace methods whose name starts with `namePrefix`. |
| `nameContains` | `std::string_view` | `{}` | If non-empty, only trace methods whose name contains `nameContains`. |
| `includeStatic` | `bool` | `true` | When `false`, skips static methods. |
| `maxEvents` | `size_t` | `65536u` | Bounded ring-buffer capacity applied to the global event ring (`0` disables event recording while keeping aggregated stats). |

### `struct TraceEvent`

Single traced invocation record stored in the bounded ring buffer.

| Field | Type | Default | Description |
|---|---|---|---|
| `method` | `const MethodInfo*` | `nullptr` | Invoked method metadata pointer (wrap in `Sx::Method(ev.method)`). |
| `timestampNs` | `uint64_t` | `0u` | Steady-clock entry timestamp in nanoseconds. |
| `durationNs` | `uint64_t` | `0u` | Wall-clock call duration in nanoseconds. |
| `threadId` | `uint32_t` | `0u` | Calling OS thread ID. |
| `callerVa` | `uintptr_t` | `0u` | Native caller return address captured via `_ReturnAddress()` / `__builtin_return_address(0)`. |

### `struct MethodProfileStat`

Per-method aggregated call count and latency metrics (updated with lock-free atomics on every call).

| Field | Type | Default | Description |
|---|---|---|---|
| `method` | `const MethodInfo*` | `nullptr` | Traced method metadata pointer. |
| `callCount` | `uint64_t` | `0u` | Total observed invocations. |
| `totalNs` | `uint64_t` | `0u` | Cumulative nanoseconds spent inside the method. |
| `maxNs` | `uint64_t` | `0u` | Maximum single-call latency observed in nanoseconds. |

### Functions

| Function | Signature | Description |
|---|---|---|
| `TraceMethod` | `[[nodiscard]] bool TraceMethod(const Sx::Method& method);` | Hooks `method`'s `invoker_method` slot atomically. Returns `true` if newly traced or already traced; `false` if abstract/invalid/missing invoker. |
| `TraceMethod` | `[[nodiscard]] bool TraceMethod(const MethodInfo* method);` | Raw `MethodInfo*` overload. |
| `UntraceMethod` | `bool UntraceMethod(const Sx::Method& method) noexcept;` | Restores original `invoker_method` pointer while keeping retired slot safe for in-flight calls and preserving stats/events. |
| `UntraceMethod` | `bool UntraceMethod(const MethodInfo* method) noexcept;` | Raw `MethodInfo*` overload. |
| `TraceClass` | `size_t TraceClass(const Sx::Class& klass, const TraceFilter& filter = {});` | Traces every non-abstract, non-generic-definition method on `klass` matching `filter`. Returns count of actively traced methods. |
| `TraceClass` | `size_t TraceClass(Il2CppClass* klass, const TraceFilter& filter = {});` | Raw `Il2CppClass*` overload. |
| `StopAll` | `void StopAll() noexcept;` | Restores **all** hooked `invoker_method` pointers across all traced methods while preserving recorded events and stats for inspection/export. Registered with `CacheRegistry`. |
| `Clear` | `void Clear() noexcept;` | Discards all recorded `TraceEvent`s and accumulated `MethodProfileStat`s. |
| `SetMaxEvents` | `void SetMaxEvents(size_t maxEvents) noexcept;` | Resizes the bounded `TraceEvent` ring-buffer capacity. |
| `IsTracing` | `[[nodiscard]] bool IsTracing(const Sx::Method& method) noexcept;` | Returns `true` if `method` is currently hooked by `Tracer`. |
| `IsTracing` | `[[nodiscard]] bool IsTracing(const MethodInfo* method) noexcept;` | Raw `MethodInfo*` overload. |
| `TracedMethodCount` | `[[nodiscard]] size_t TracedMethodCount() noexcept;` | Returns the number of actively traced methods. |
| `GetEvents` | `[[nodiscard]] std::vector<TraceEvent> GetEvents();` | Returns a chronological snapshot of the event ring buffer. |
| `GetStats` | `[[nodiscard]] std::vector<MethodProfileStat> GetStats();` | Returns aggregated stats for all traced methods. |
| `GetTopMethods` | `[[nodiscard]] std::vector<MethodProfileStat> GetTopMethods(size_t limit = 32u);` | Returns up to `limit` hotspots sorted by descending total time. |
| `FormatPerfettoJson` | `[[nodiscard]] std::string FormatPerfettoJson();` | Serializes recorded `TraceEvent`s as a Chrome Tracing / Perfetto JSON document (`traceEvents` array with `ph: "X"`, `ts`/`dur` in microseconds, `pid`, `tid`, `name`, `args`). |
| `ExportPerfettoJson` | `[[nodiscard]] bool ExportPerfettoJson(std::string_view outputPath);` | Writes `FormatPerfettoJson()` cleanly to `outputPath`. |

---

## Real-World C++20 Example

### Profiling a `MonoBehaviour` Class and Exporting to Perfetto UI

```cpp
#include "./SxIL2CPP_v2/include.h"

void ProfileCombatController() {
#if SX_ENABLE_TRACER
    Sx::Class combatCls = Sx::Domain::Current().FindClass("Game.CombatController");
    if (!combatCls.Valid()) return;

    Sx::Tracer::Clear();

    Sx::Tracer::TraceFilter filter{};
    filter.namePrefix    = "";       // trace all methods on CombatController
    filter.includeStatic = true;
    filter.maxEvents     = 65536u;

    const size_t hooked = Sx::Tracer::TraceClass(combatCls, filter);
    SX_LOG_INFO("Tracer", "Tracing %zu methods (0 HW slots used!)", hooked);

    // ... let gameplay run for several seconds, then stop & inspect ...
#endif
}

void FinishAndExportTrace() {
#if SX_ENABLE_TRACER
    Sx::Tracer::StopAll(); // restores every invoker_method, keeps events & stats

    for (const auto& st : Sx::Tracer::GetTopMethods(10)) {
        const Sx::Method m(st.method);
        const double avgUs = st.callCount
            ? (static_cast<double>(st.totalNs) / static_cast<double>(st.callCount)) / 1000.0
            : 0.0;
        SX_LOG_INFO("Tracer", "%s :: calls=%llu avg=%.2fus max=%lluns",
                    std::string(m.Name()).c_str(),
                    static_cast<unsigned long long>(st.callCount),
                    avgUs,
                    static_cast<unsigned long long>(st.maxNs));
    }

    const std::string outPath = Sx::Platform::Paths::Join(
        Sx::Platform::Paths::WritableDir(), "combat_trace.perfetto.json");
    if (Sx::Tracer::ExportPerfettoJson(outPath)) {
        SX_LOG_INFO("Tracer", "Open %s at https://ui.perfetto.dev", outPath.c_str());
    }
#endif
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Invoker Tracing Captures Invoker-Dispatched Calls Only**
> `Sx::Tracer` hooks `MethodInfo::invoker_method`, which intercepts every call routed through `il2cpp_runtime_invoke`, Unity `MonoBehaviour` engine callbacks (`Awake`, `Start`, `Update`, `FixedUpdate`, `LateUpdate`, `OnTriggerEnter`, etc.), reflection invokes, delegates/events, and `Sx::Method::Invoke()`. **Direct AOT C++-to-C++ calls** compiled directly to `methodPointer` bypass `invoker_method` — to hook a direct AOT call site, use [Sx::Hook::SmartRouter](../06%20-%20Hooking%20&%20Memory/SmartRouter%20&%20ICallHook.md) instead.

> [!TIP]
> **Call `StopAll()` Before Reading `GetTopMethods()` or Exporting**
> `StopAll()` immediately restores every `invoker_method` pointer so tracing overhead drops to zero while keeping all recorded events and stats intact for `GetStats()`, `GetTopMethods()`, and `ExportPerfettoJson()`. Call `Clear()` only when you want to wipe the buffers for the next capture session.

---

## Cross-References (XRefs)

- **Complementary Diagnostics:** [Watch & FieldWatcher](Watch%20&%20FieldWatcher.md) · [CrashGuard](CrashGuard.md) · [DevBridge](DevBridge.md)
- **Zero-Slot Hooking Siblings:** [SmartRouter & ICallHook](../06%20-%20Hooking%20&%20Memory/SmartRouter%20&%20ICallHook.md) · [VTableHook](../06%20-%20Hooking%20&%20Memory/VTableHook.md) · [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md) · [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md)
- **Core Foundations:** [Method](../03%20-%20API%20&%20Reflection/Method.md) · [Class](../03%20-%20API%20&%20Reflection/Class.md) · [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md) · [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md) · [Paths](../02%20-%20Platform%20&%20Core/Paths.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md)
- **Concepts:** [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md)
- **Recipes:** [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md) · [Recipe - Mobile Live Debugging with DevBridge & Watch](../08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md)
- **Layer MOC:** [_Dumpers & Tooling MOC](_Dumpers%20&%20Tooling%20MOC.md)
