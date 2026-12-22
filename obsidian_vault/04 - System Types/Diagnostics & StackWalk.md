---
title: Diagnostics & StackWalk
tags:
  - system
  - diagnostics
  - stackwalk
  - stacktrace
  - debugging
aliases:
  - FastStackWalk
  - StackTrace
  - StackFrameInfo
  - Sx::System::FastStackWalk
  - Sx::System::StackTrace
layer: system
header: include/SxIL2CPP/System/Diagnostics.hpp
namespace: Sx::System
platforms: [windows, linux, android, ios]
---

# `Diagnostics` (`FastStackWalk`, `StackTrace` & `StackFrameInfo`)

> [!abstract] Plain-English Overview
> `Diagnostics.hpp` gives you two complementary ways to inspect the live managed C# call stack from inside a native hook or callback:
> 1. **`FastStackWalk`**: A **zero-allocation** native frame walker built directly on `il2cpp_current_thread_walk_frame_stack`. Use it inside hot hooks to answer *"who called me?"* without touching the GC heap!
> 2. **`StackTrace::Capture()`**: Full managed `System.Diagnostics.StackTrace` capture returning `std::vector<StackFrameInfo>` with method names, declaring class names, IL/native offsets, and optional source file/line info — using dynamically probed `RuntimeLayout::stackFrame` offsets.

---

> [!info] Memory, GC & ABI Guarantees
> - **`FastStackWalk::Walk` / `WalkRaw`**:
>   - **Zero heap allocations** and **zero GC allocations** (`noexcept`).
>   - Works across all IL2CPP versions because `const MethodInfo* method` sits at offset `0` of `Il2CppStackFrameInfo` (`NativeStackFramePrefix`).
>   - Invokes your callback synchronously on the current thread; returning `false` stops forwarding further frames immediately.
> - **`StackTrace::Capture(bool needFileInfo)`**:
>   - Allocates a temporary managed `System.Diagnostics.StackTrace` via `il2cpp_object_new`, disambiguates `.ctor(Boolean)` from `.ctor(Int32)`/`.ctor(Exception)`/`.ctor(StackFrame)`, calls `GetFrames()`, and reads every `StackFrame` field via `Layout().stackFrame` (`ilOffset`, `nativeOffset`, `lineNumber`, `columnNumber`, `fileName`, `methodBase`, `internalMethodName` — see [[RuntimeLayout]]).
>   - Resolves `Sx::Method` via `Sx::Method::FromReflection()` and gracefully falls back to `internalMethodName` if `methodBase` is stripped.
>   - Must be called on an IL2CPP-attached thread (always true inside game hooks and `ManagedCallback`s).
> - **Namespace note**: `StackFrameInfo`, `FastStackWalk`, and `StackTrace` live in `Sx::System::*` (not hoisted into `namespace Sx` by `include.h`).

---

## Complete Struct, Class & Method Reference

### 1. `Sx::System::StackFrameInfo`

```cpp
struct StackFrameInfo {
    std::string methodName;
    std::string className;
    std::string fileName;
    int32_t     lineNumber   = 0;
    int32_t     columnNumber = 0;
    int32_t     ilOffset     = 0;
    int32_t     nativeOffset = 0;
    Sx::Method  method{};
};
```

---

### 2. `Sx::System::FastStackWalk`

| Member | Signature | Description |
|---|---|---|
| Type alias | `using RawCallback = bool (*)(Sx::Method method, void* userData);` | Raw C-style callback returning `false` to stop |
| `WalkRaw` | `static void WalkRaw(RawCallback cb, void* userData) noexcept` | Calls `il2cpp_current_thread_walk_frame_stack` with zero heap allocations |
| `Walk<Fn>` | `template <typename Fn> static void Walk(Fn&& callback) noexcept` | Zero-allocation stack lambda wrapper; supports `void(Sx::Method)` or `bool(Sx::Method)` (return `false` to stop early) |

---

### 3. `Sx::System::StackTrace`

| Member | Signature | Description |
|---|---|---|
| `Capture` | `[[nodiscard]] static std::vector<StackFrameInfo> Capture(bool needFileInfo = true)` | Captures full managed call stack via `System.Diagnostics.StackTrace` + `RuntimeLayout::stackFrame` |

---

## Real-World C++20 Game RE/Modding Examples

### Example 1: Filtering a Hook by Caller Using Zero-Allocation `FastStackWalk`

```cpp
#include "./SxIL2CPP_v2/include.h"

// Common RE pattern: `Random.Range` or `SendPacket` is called everywhere —
// only intercept when called from a specific gameplay class!
int32_t HookedRandomRange(int32_t minVal, int32_t maxVal, const MethodInfo* mi) {
    bool calledFromLootRoll = false;
    int  depth = 0;

    Sx::System::FastStackWalk::Walk([&](Sx::Method m) -> bool {
        if (m.Valid() && m.Name() == "RollLootTable") {
            calledFromLootRoll = true;
            return false; // Stop walking immediately!
        }
        return ++depth < 8; // Bound walk depth for ultra-low latency
    });

    if (calledFromLootRoll) {
        return maxVal - 1; // Guarantee top roll
    }
    return origRandomRange(minVal, maxVal, mi);
}
```

### Example 2: Capturing a Full Managed Stack Trace Inside a `ManagedCallback` or Diagnostic Hook

```cpp
// Trace who triggered a UnityEngine event or C# Action callback!
auto tracerCb = Sx::ManagedCallback::CreateAction<int32_t>([](int32_t delta) {
    SX_LOG_INFO("Trace", "Currency changed by %d; call stack:", delta);
    for (const auto& frame : Sx::System::StackTrace::Capture(/*needFileInfo=*/true)) {
        SX_LOG_INFO("Trace", "  at %s.%s (IL+0x%X, %s:%d)",
                    frame.className.c_str(),
                    frame.methodName.c_str(),
                    frame.ilOffset,
                    frame.fileName.empty() ? "<stripped>" : frame.fileName.c_str(),
                    frame.lineNumber);
    }
});
```

---

> [!warning] Pitfalls & Gotchas
> - **Stripped / Release IL2CPP builds and `FastStackWalk`**: Some Unity release players built without *Script Debugging* or stack-frame metadata omit IL2CPP shadow stack frame pushes, causing `il2cpp_current_thread_walk_frame_stack` to visit 0 frames. Always test on your target binary; for native crash backtraces, pair with [[CrashGuard]] and [[Tracer & Perfetto]].
> - **Don't call `StackTrace::Capture()` inside a signal/SEH crash handler or unattached thread**: `StackTrace::Capture()` allocates managed objects and invokes managed methods. Inside signal handlers or hot paths, use `FastStackWalk` (or [[CrashGuard]]).
> - **Recursive hooks**: Do not call `StackTrace::Capture()` from inside a hook on `il2cpp_object_new` or `System.Diagnostics.StackTrace` itself — that will infinitely recurse!

> [!tip] Performance Tip
> Use `FastStackWalk::Walk` whenever you only need `Sx::Method` pointers or method/class names (zero GC allocation, safe inside tight hooks). Reserve `StackTrace::Capture(true)` for one-shot RE discovery, live debugging via [[DevBridge]], or low-frequency event callbacks.

---

## Cross-References (XRefs)

- **System MOC**: [[_System Types MOC]]
- **Related System Types**: [[Action Func & ManagedCallback]], [[String & SmallCStr]], [[Array & ByteArray]]
- **Core & API**: [[RuntimeLayout]], [[Method]], [[Class]], [[Exports]], [[ThreadGuard]]
- **Diagnostics & Live Tooling**: [[CrashGuard]], [[Tracer & Perfetto]], [[Watch & FieldWatcher]], [[DevBridge]], [[Hook & ScopedHook]]
- **Recipes**: [[Recipe - Mobile Live Debugging with DevBridge & Watch]]
