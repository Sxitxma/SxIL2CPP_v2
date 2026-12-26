---
title: Platform & ABI
tags:
  - api
  - layer/platform-core
  - platform
  - abi
  - pac
aliases:
  - Platform.hpp
  - PAC Helpers
  - Sx::Platform
layer: Platform & Core
header: include/SxIL2CPP/Platform/Platform.hpp
namespace: Sx::Platform
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Platform & ABI (`Platform/Platform.hpp`)

## Plain-English Overview

`Platform.hpp` sits immediately above `config.h` and supplies compile-time architecture width (`SX_PTR_SIZE`), compiler identification and inlining attributes (`SX_FORCEINLINE`, `SX_NOINLINE`), exception-portability macros (`SX_HAS_EXCEPTIONS`, `SX_TRY`, `SX_CATCH_ALL` for `-fno-exceptions` and `/EHs-c-` builds), `constexpr` C++ platform predicates (`Sx::Platform::IsWindows`, `IsAndroid`, `IsIOS`, `IsLinux`, `IsPosix`, `Is64Bit`, `HasPac`, `PointerSize`), and **ARM64e Pointer Authentication (PAC)** helpers (`SX_STRIP_PAC`, `SX_SIGN_PAC_FN`).

Because `constexpr` flags work inside `if constexpr (...)`, both library internals and user mods can branch on platform/architecture without preprocessor `#if` spaghetti while guaranteeing dead branches are eliminated at compile time.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Platform/Platform.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx::Platform`
> - **Toggle:** Always-On
> - **4-Platform Support:**
>   - **Windows:** `IsWindows == true`, `IsPosix == false`, `SX_HAS_PAC == 0`
>   - **Linux:** `IsLinux == true`, `IsPosix == true`, `SX_HAS_PAC == 0`
>   - **Android:** `IsAndroid == true`, `IsPosix == true`, `SX_HAS_PAC == 0`
>   - **iOS:** `IsIOS == true`, `IsPosix == true`, `SX_HAS_PAC == 1` when built with `arm64e` + `__has_feature(ptrauth_calls)`

---

## Complete Macro, Constant & Function Reference

### 1. Pointer Width & Compiler Macros

| Macro | Value / Expansion | Description |
|---|---|---|
| `SX_PTR_SIZE` | `8` (64-bit) or `4` (32-bit) | Derived from `SX_ARCH_64BIT` unless manually pre-defined. |
| `SX_COMPILER_MSVC` | `1` on `_MSC_VER`, else `0` | Detects Microsoft Visual C++. |
| `SX_COMPILER_CLANG` | `1` on `__clang__` (non-MSVC), else `0` | Detects Clang / Apple Clang / Android NDK Clang. |
| `SX_COMPILER_GCC` | `1` on `__GNUC__` (non-Clang), else `0` | Detects GNU GCC. |
| `SX_FORCEINLINE` | `__forceinline` (MSVC) / `__attribute__((always_inline)) inline` (Clang/GCC) | Forces function inlining for hot-path accessors. |
| `SX_NOINLINE` | `__declspec(noinline)` (MSVC) / `__attribute__((noinline))` (Clang/GCC) | Prevents inlining (critical for SEH / `sigsetjmp` frames in [SafeMem](SafeMem.md)). |
| `SX_HAS_EXCEPTIONS` | `1` when C++ exceptions are active, else `0` | Detects `-fno-exceptions`, `/EHs-c-` (`!_CPPUNWIND`), and `_HAS_EXCEPTIONS=0`. |
| `SX_TRY` / `SX_CATCH_ALL` | `try` / `catch (...)` when `SX_HAS_EXCEPTIONS == 1`; `if constexpr (true)` / `else` when `0` | Warning-free (zero MSVC `C4702`) exception-portability guards used across all subsystems. |
| `SX_HAS_PAC` | `1` iff `__has_feature(ptrauth_calls)`, else `0` | Enables `<ptrauth.h>` PAC stripping and signing on Apple `arm64e` toolchains. |

### 2. Compile-Time `constexpr` Predicates (`namespace Sx::Platform`)

```cpp
namespace Sx::Platform {
    constexpr bool IsWindows = (SX_PLATFORM_WINDOWS != 0);
    constexpr bool IsAndroid = (SX_PLATFORM_ANDROID != 0);
    constexpr bool IsIOS     = (SX_PLATFORM_IOS != 0);
    constexpr bool IsLinux   = (SX_PLATFORM_LINUX != 0);
    constexpr bool IsPosix   = (SX_PLATFORM_POSIX != 0);
    constexpr bool Is64Bit   = (SX_ARCH_64BIT != 0);
    constexpr bool HasPac    = (SX_HAS_PAC != 0);

    constexpr std::size_t PointerSize = sizeof(void*);
}
```

### 3. ARM64e Pointer Authentication (PAC) Helpers

| Symbol | Signature / Macro | Behavior |
|---|---|---|
| `SX_STRIP_PAC(ptr)` | Calls `Sx::Platform::Detail::StripPacValue(ptr)` | Strips `ptrauth_key_function_pointer` PAC signature bits from a pointer or integer address (`uintptr_t`). Returns `ptr` unchanged if null or when `SX_HAS_PAC == 0`. |
| `SX_SIGN_PAC_FN(ptr)` | Calls `Sx::Platform::Detail::SignPacFnValue(ptr)` | Strips any existing PAC bits and signs `ptr` with `ptrauth_sign_unauthenticated(..., ptrauth_key_function_pointer, 0)` so indirect calls / vtable swaps pass `arm64e` authentication. Returns `ptr` unchanged if null or when `SX_HAS_PAC == 0`. |

---

## Real-World Game RE/Modding Examples

### Example 1: Computing PAC-Safe & Thumb-Safe RVAs for Logging

```cpp
#include "./SxIL2CPP_v2/core.h"

uintptr_t ComputeCleanMethodRva(const MethodInfo* mi) noexcept {
    if (!mi) return 0;
    const uintptr_t base = Sx::ModuleBase();
    auto rawPtr = *reinterpret_cast<const uintptr_t*>(mi);

    // Strip arm64e PAC bits (no-op outside arm64e) and ARM32 Thumb bit (no-op outside arm32)
    uintptr_t cleanAddr = Sx::Platform::StripThumbBit(SX_STRIP_PAC(rawPtr));
    return (cleanAddr >= base) ? (cleanAddr - base) : 0;
}
```

### Example 2: Clean Platform Dispatch Using `if constexpr`

```cpp
#include "./SxIL2CPP_v2/core.h"

void LogPlatformCapabilities() {
    if constexpr (Sx::Platform::IsIOS) {
        SX_LOG_INFO("Boot", "iOS target (64-bit=%d, arm64e PAC=%d)",
                    Sx::Platform::Is64Bit ? 1 : 0,
                    Sx::Platform::HasPac ? 1 : 0);
    } else if constexpr (Sx::Platform::IsAndroid) {
        SX_LOG_INFO("Boot", "Android target (ptr=%zuB)", Sx::Platform::PointerSize);
    } else if constexpr (Sx::Platform::IsWindows) {
        SX_LOG_INFO("Boot", "Windows target (ptr=%zuB)", Sx::Platform::PointerSize);
    } else {
        SX_LOG_INFO("Boot", "Linux target (ptr=%zuB)", Sx::Platform::PointerSize);
    }
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Subtract `ModuleBase()` from an Unstripped `arm64e` Function Pointer**
> On `arm64e` iOS devices, raw `MethodInfo::methodPointer` values carry non-zero PAC authentication bits in bits 48..63. Subtracting `ModuleBase()` without `SX_STRIP_PAC(...)` yields a corrupted multi-petabyte RVA and triggers an access violation if dereferenced as data!

> [!TIP]
> **Always Re-Sign Function Pointers Written Into Executable Tables on `arm64e`**
> When patching function pointers manually into C++ vtables or IL2CPP `VirtualInvokeData` slots, wrap the detour address with `SX_SIGN_PAC_FN(detour)` (or use [VTableHook](../06%20-%20Hooking%20&%20Memory/VTableHook.md), which handles PAC signing automatically).

---

## Cross-References (XRefs)

- **Built On:** [Config & Umbrellas](Config%20&%20Umbrellas.md)
- **Used Directly By:** [DynLib](DynLib.md) · [SafeMem](SafeMem.md) · [Paths](Paths.md) · [Env](Env.md) · [Types & Handles](Types%20&%20Handles.md) · [VTableHook](../06%20-%20Hooking%20&%20Memory/VTableHook.md) · [Memory Patch](../06%20-%20Hooking%20&%20Memory/Memory%20Patch.md)
- **Concepts:** [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md) · [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) · [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md)
