# Safe Memory Access (`SafeMem`)

`Sx::Platform::SafeMem` lets you read unverified pointers and run small leaf functions without crashing the game on bad addresses. Use it when inspecting raw memory, walking pointers from untrusted structs, or probing pages that might be unmapped or execute-only.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Platform/SafeMem.hpp`

## Quick Examples

### 1. Non-signaling read (safe under debuggers and exception handlers)

```cpp
#include "./SxIL2CPP_v2/core.h"

bool ReadFloatSafely(const void* ptr, float& outVal) {
    // Uses OS kernel reads (ReadProcessMemory / process_vm_readv / vm_read_overwrite)
    // Never triggers SIGSEGV, SIGBUS, or SEH exceptions
    return Sx::Platform::SafeMem::ReadNoFault(ptr, outVal);
}
```

### 2. Fast trap-guarded read and range check

```cpp
#include "./SxIL2CPP_v2/core.h"

bool ReadHeaderBytes(const void* addr, uint8_t (&buf)[16]) {
    if (!Sx::Platform::SafeMem::IsReadable(addr, sizeof(buf))) {
        return false;
    }
    return Sx::Platform::SafeMem::TryReadBytes(addr, buf, sizeof(buf));
}
```

### 3. Run a tiny leaf helper inside a fault guard

```cpp
#include "./SxIL2CPP_v2/core.h"

struct DerefCtx { const int* ptr; int value; };

bool TryDerefInt(const int* p, int& out) {
    DerefCtx ctx{p, 0};
    bool ok = Sx::Platform::SafeMem::SafeCall([](void* raw) {
        auto* c = static_cast<DerefCtx*>(raw);
        c->value = *c->ptr; // Trivial leaf code only!
    }, &ctx);
    if (ok) out = ctx.value;
    return ok;
}
```

## Key APIs

| API | What it does |
|---|---|
| `ReadNoFault(addr, out, size)` | Kernel-checked read that never raises signals or SEH exceptions. |
| `ReadNoFault<T>(addr, out)` | Typed non-signaling read for any trivially copyable `T`. |
| `TryReadBytes(addr, out, size)` | Fast SEH / chained `SIGSEGV`+`SIGBUS` guarded byte copy. |
| `TryRead<T>(addr, out)` | Typed trap-guarded read for any trivially copyable `T`. |
| `SafeCall(fn, ctx)` | Runs `fn(ctx)` inside a hardware fault guard; returns `false` if it faults or `fn` is null. |
| `IsInSafeGuard()` | Async-signal-safe / VEH-safe check returning `true` when the calling thread is inside `TryRead*` or `SafeCall`. |
| `IsReadable(addr, size)` | Checks without faulting that every page in `[addr, addr + size)` is readable. |

## Good to Know

> [!CAUTION]
> Inside `SafeCall`, your callback **must** be trivial leaf code only. Never lock mutexes, allocate heap memory, construct objects with destructors, throw C++ exceptions, or call IL2CPP APIs inside `SafeCall` — a fault jumps out via SEH or `siglongjmp` without running C++ destructors.

- Prefer `ReadNoFault` when running under a debugger, Titanox Mach exception handlers on iOS, or Android `libsigchain`, because it avoids raising any fault at all.
- Custom crash or signal handlers (like `CrashGuard`) can check `SafeMem::IsInSafeGuard()` to ignore intentional `TryRead` / `SafeCall` probe faults and let `SafeMem` recover cleanly.

## See Also

- [DynLib](../platform/DynLib.md)
- [Memory Patch](../hooking/Patch.md)
- [CrashGuard](../tooling/CrashGuard.md)
- [Back to All Features](../../APIReference.md)
