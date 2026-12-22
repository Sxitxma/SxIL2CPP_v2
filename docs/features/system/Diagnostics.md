# FastStackWalk & StackTrace

`Diagnostics.hpp` lets you inspect the current managed C# call stack from native C++. `FastStackWalk` does a zero-allocation walk safe for hot hooks, while `StackTrace::Capture()` collects full `StackFrameInfo` details (including file names and line numbers when present).

**Include:** `#include "./SxIL2CPP_v2/include.h"` (or `#include "./SxIL2CPP_v2/system.h"`) · **Header:** `include/SxIL2CPP/System/Diagnostics.hpp`

## Quick Examples

### 1. Walk the current managed call stack inside a hook (`FastStackWalk::Walk`)

```cpp
// Zero heap allocations — safe to call from frequently triggered hooks
Sx::System::FastStackWalk::Walk([](Sx::Method m) {
    auto cls = m.DeclaringClass().Name();
    auto fn  = m.Name();
    SX_LOG_DEBUG("Stack", "%.*s.%.*s",
                 (int)cls.size(), cls.data(),
                 (int)fn.size(), fn.data());
    return true;                                 // Return false to stop walking early
});
```

### 2. Check whether a specific C# caller is on the stack

```cpp
bool calledFromAI = false;
Sx::System::FastStackWalk::Walk([&](Sx::Method m) {
    if (m.DeclaringClass().Name() == "EnemyAI") {
        calledFromAI = true;
        return false;                            // Stop as soon as we find it
    }
    return true;
});
```

### 3. Capture a full managed stack trace (`StackTrace::Capture`)

```cpp
// Uses System.Diagnostics.StackTrace and runtime-probed StackFrame offsets
auto frames = Sx::System::StackTrace::Capture(/*needFileInfo=*/true);
for (const Sx::System::StackFrameInfo& f : frames) {
    SX_LOG_INFO("Trace", "%s.%s (%s:%d) IL=0x%X",
                f.className.c_str(), f.methodName.c_str(),
                f.fileName.c_str(), f.lineNumber, f.ilOffset);
}
```

### 4. Use a C function pointer with `FastStackWalk::WalkRaw`

```cpp
int depth = 0;
Sx::System::FastStackWalk::WalkRaw(
    [](Sx::Method, void* ud) -> bool {
        return ++(*static_cast<int*>(ud)) < 16;   // Stop after 16 frames
    },
    &depth
);
```

## Key APIs

| API | What it does |
|---|---|
| `FastStackWalk::Walk(callback)` | Zero-allocation managed stack walk invoking `callback(Sx::Method)`; return `false` to stop early. |
| `FastStackWalk::WalkRaw(cb, userData)` | Raw callback form (`bool (*)(Sx::Method, void*)`) backed by `il2cpp_current_thread_walk_frame_stack`. |
| `StackTrace::Capture(needFileInfo = true)` | Allocates a managed `System.Diagnostics.StackTrace` and returns `std::vector<StackFrameInfo>`. |
| `StackFrameInfo` | Holds `methodName`, `className`, `fileName`, `lineNumber`, `columnNumber`, `ilOffset`, `nativeOffset`, and `Sx::Method method`. |

## Good to Know

- Only call `FastStackWalk` or `StackTrace::Capture` on a thread attached to IL2CPP (such as inside a hook or after `Sx::ThreadGuard`).
- Prefer `FastStackWalk::Walk` inside hot hooks — `StackTrace::Capture` allocates managed objects (`System.Diagnostics.StackTrace` and `StackFrame[]`) and runs slower.
- In stripped release Unity builds, `fileName` may be empty and `lineNumber` may be `0`; `className`, `methodName`, and `method` are still populated when metadata is available.

## See Also

- [`Sx::Method`](../api/Method.md)
- [`Sx::ThreadGuard`](../core/ThreadGuard.md)
- [`Sx::Hook`](../hooking/Hook.md)
- [`Sx::Hook::SmartRouter`](../hooking/SmartRouter.md)
- [Back to All Features](../../APIReference.md)
