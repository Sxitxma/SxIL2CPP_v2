---
title: SafeMem
tags:
  - api
  - layer/platform-core
  - platform
  - memory
  - fault-safety
aliases:
  - SafeMem.hpp
  - ReadNoFault
  - TryRead
  - SafeCall
layer: Platform & Core
header: include/SxIL2CPP/Platform/SafeMem.hpp
namespace: Sx::Platform::SafeMem
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# SafeMem (`Platform/SafeMem.hpp`)

## Plain-English Overview

Reverse-engineering tools frequently inspect raw pointers from managed heaps, obfuscated metadata tables, or scanned binary sections where an address might be unmapped, guard-paged, XOM (execute-only), or concurrently freed. Dereferencing a bad pointer directly crashes the host game with `ACCESS_VIOLATION` / `SIGSEGV`.

`Sx::Platform::SafeMem` provides **two complementary tiers of fault-safe memory probing**:
1. **Non-signaling kernel reads (`ReadNoFault`, `IsReadable`)**: Ask the OS kernel to validate and copy bytes so **no hardware exception or signal is ever raised** — 100% invisible to debuggers, Android `libsigchain`, and Non-JB iOS Titanox Mach exception handlers.
2. **Fast trap-guarded reads & leaf calls (`TryRead`, `TryReadBytes`, `SafeCall`)**: Execute direct reads inside SEH (`__try`/`__except`) on Windows or chained async-signal-safe `sigaction` + `sigsetjmp`/`siglongjmp` frames on POSIX.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Platform/SafeMem.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx::Platform::SafeMem`
> - **Toggle:** Always-On
> - **4-Platform Support:**
>   - **Windows:** `ReadNoFault` → `ReadProcessMemory(GetCurrentProcess(), ...)`; `TryRead`/`SafeCall` → SEH `__try`/`__except` on MSVC (`_MSC_VER`), or first-chance `AddVectoredExceptionHandler` + non-SEH TLS `setjmp`/`longjmp` fault guard on MinGW-w64 GCC (with accurate `IsInSafeGuard()`); `IsReadable` → multi-region `VirtualQuery` loop checking `MEM_COMMIT`, no `PAGE_GUARD`/`PAGE_NOACCESS`, and readable protection flags.
>   - **Linux & Android:** `ReadNoFault` → `SYS_process_vm_readv` with automatic **seccomp-safe `pipe()` `copy_from_user` fallback** on `EPERM`/`ENOSYS`; `TryRead`/`SafeCall` → one-time atomic `EnsureSignalHandlersInstalled()` (`0` steady-state syscalls, preserving `CrashGuard`/`Watch` signal chains) + TLS `sigsetjmp`/`siglongjmp` (up to nesting depth 8; chains non-guarded faults to `libsigchain` / IL2CPP; auto-delegates to `ReadNoFault` under ASan/TSan); `IsReadable` → non-signaling 4 KB page-boundary `ReadNoFault` probes.
>   - **iOS:** `ReadNoFault` → `mach_vm_read_overwrite` (or `vm_read_overwrite`); `TryRead`/`SafeCall` → chained `sigaction` + `sigsetjmp`; `IsReadable` → non-signaling `ReadNoFault` probes.

---

## Complete Function Reference

All functions reject null-page addresses (`< 0x1000`), `size == 0`, or integer-overflowing ranges `[addr, addr + size)` up front.

### 1. Non-Signaling Kernel Reads (`ReadNoFault`)

```cpp
[[nodiscard]] bool ReadNoFault(const void* addr, void* out, size_t size) noexcept;

template <typename T>
    requires std::is_trivially_copyable_v<T>
[[nodiscard]] inline bool ReadNoFault(const void* addr, T& out) noexcept;
```

- **Parameters:** `addr` (source address to read), `out` (destination buffer or trivially copyable object), `size` (bytes to copy).
- **Returns:** `true` if all `size` bytes were read cleanly without crossing an unmapped/unreadable page; `false` otherwise.
- **When to use:** Always prefer `ReadNoFault` when probing unknown/untrusted pointers, inspecting PE/ELF/Mach-O headers, scanning heap memory under a debugger, or running alongside Titanox on Non-JB iOS.

### 2. Fast Trap-Guarded Reads (`TryReadBytes`, `TryRead`)

```cpp
[[nodiscard]] bool TryReadBytes(const void* addr, void* out, size_t size) noexcept;

template <typename T>
    requires std::is_trivially_copyable_v<T>
[[nodiscard]] inline bool TryRead(const void* addr, T& out) noexcept;
```

- **Parameters:** `addr` (source address), `out` (destination buffer or trivially copyable `T&`), `size` (bytes).
- **Returns:** `true` if the copy succeeded; `false` if a read fault (`EXCEPTION_ACCESS_VIOLATION` / `EXCEPTION_IN_PAGE_ERROR` / `EXCEPTION_DATATYPE_MISALIGNMENT` on Windows, or `SIGSEGV` / `SIGBUS` on POSIX) occurred.
- **Performance:** Zero syscalls on the happy path — ideal for hot-path speculative reads where faults are rare.

### 3. Trap-Guarded Leaf Invocation (`SafeCall`)

```cpp
[[nodiscard]] bool SafeCall(void (*fn)(void*), void* ctx) noexcept;
```

- **Parameters:** `fn` (plain C function pointer to invoke), `ctx` (opaque user context pointer forwarded to `fn`).
- **Returns:** `true` if `fn(ctx)` returned normally; `false` if `fn == nullptr` or if a hardware fault occurred inside `fn` (on Windows also traps `EXCEPTION_ILLEGAL_INSTRUCTION`, `EXCEPTION_PRIV_INSTRUCTION`, `EXCEPTION_INT_DIVIDE_BY_ZERO`).

### 4. Active Fault-Guard Query & Multi-Page Readability Probe (`IsInSafeGuard`, `IsReadable`)

```cpp
[[nodiscard]] bool IsInSafeGuard() noexcept;
[[nodiscard]] bool IsReadable(const void* addr, size_t size) noexcept;
```

- **`IsInSafeGuard()`:** Async-signal-safe and VEH-safe TLS query returning `true` whenever the calling thread is currently executing inside `TryReadBytes`, `TryRead`, or `SafeCall`. Used by `CrashGuard` so intentional probe faults never emit false crash dumps.
- **`IsReadable(addr, size)`:** Returns `true` only if **every memory page** spanned by `[addr, addr + size)` is currently readable (and never triggers `PAGE_GUARD` or `SIGSEGV`).

---

## Real-World Game RE/Modding Examples

### Example 1: Safely Traversing a Potentially Corrupt Pointer Chain

```cpp
#include "./SxIL2CPP_v2/core.h"

bool ReadPlayerHealthSafe(const void* playerObj, size_t statsOff, size_t hpOff, float& outHp) noexcept {
    uintptr_t statsPtr = 0;
    const auto* statsSlot = reinterpret_cast<const uint8_t*>(playerObj) + statsOff;
    if (!Sx::Platform::SafeMem::ReadNoFault(statsSlot, statsPtr) || statsPtr == 0) {
        return false;
    }

    const auto* hpSlot = reinterpret_cast<const uint8_t*>(statsPtr) + hpOff;
    return Sx::Platform::SafeMem::ReadNoFault(hpSlot, outHp);
}
```

### Example 2: Guarding a Trivial Leaf Read Loop with `SafeCall`

```cpp
#include "./SxIL2CPP_v2/core.h"

struct ScanCtx {
    const uint32_t* ptr;
    uint32_t        sum;
};

static void SumFourDwordsLeaf(void* raw) {
    auto* c = static_cast<ScanCtx*>(raw);
    c->sum = c->ptr[0] + c->ptr[1] + c->ptr[2] + c->ptr[3];
}

bool TrySumHeader(const void* addr, uint32_t& outSum) noexcept {
    ScanCtx ctx{static_cast<const uint32_t*>(addr), 0};
    if (!Sx::Platform::SafeMem::SafeCall(&SumFourDwordsLeaf, &ctx)) {
        return false;
    }
    outSum = ctx.sum;
    return true;
}
```

---

## Pitfalls & Best Practices

> [!CAUTION]
> **Mandatory `SafeCall` Leaf-Only Safety Contract**
> On a hardware fault, `SafeCall` unwinds immediately via SEH or `siglongjmp` **without executing C++ destructors**!
> Inside `fn(ctx)`, **NEVER**:
> - Lock a `std::mutex` / `std::lock_guard` (causes permanent deadlock on fault!)
> - Allocate heap memory (`new`, `std::string`, `std::vector`)
> - Construct any non-trivial C++ object with a destructor
> - Throw C++ exceptions or call reentrant runtime/IL2CPP APIs
> Keep `fn` strictly a tiny, trivial leaf function performing raw pointer/scalar operations.

> [!TIP]
> **Prefer `ReadNoFault` Over `TryRead` Under Debuggers & on iOS**
> Visual Studio, LLDB, and GDB break on first-chance `SIGSEGV` / `ACCESS_VIOLATION` exceptions triggered by `TryRead`. `ReadNoFault` asks the kernel directly, so debuggers stay completely quiet and Titanox's Mach exception thread is never interrupted.

---

## Cross-References (XRefs)

- **Built On:** [Platform & ABI](Platform%20&%20ABI.md)
- **Used Directly By:** [RuntimeLayout](RuntimeLayout.md) · [Env](Env.md) · [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md) · [ObjectScanner](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectScanner.md) · [Binary ImageView & FunctionIndex](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ImageView%20&%20FunctionIndex.md) · [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md)
- **Concepts:** [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md) · [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md)
