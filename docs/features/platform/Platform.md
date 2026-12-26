# Platform Detection, Exceptions & PAC Helpers

`Platform.hpp` gives you compile-time OS, architecture, pointer-size, compiler, and exception-portability flags alongside ARM64e Pointer Authentication (PAC) helpers. Use it to write clean cross-platform branches, support `-fno-exceptions` / `/EHs-c-` builds cleanly, and safely handle signed function pointers on modern iOS devices.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Platform/Platform.hpp`

## Quick Examples

### 1. Branch cleanly at compile time with `if constexpr`

```cpp
#include "./SxIL2CPP_v2/core.h"

const char* DefaultRuntimeName() {
    if constexpr (Sx::Platform::IsWindows) {
        return "GameAssembly.dll";
    } else if constexpr (Sx::Platform::IsIOS) {
        return "UnityFramework";
    } else {
        return "libil2cpp.so";
    }
}
```

### 2. Strip and sign ARM64e PAC pointers safely

```cpp
#include "./SxIL2CPP_v2/core.h"

uintptr_t RawCodeAddress(void (*fn)()) {
    // Removes PAC signature bits on arm64e; zero-cost no-op on other targets
    return reinterpret_cast<uintptr_t>(SX_STRIP_PAC(fn));
}

void (*MakeCallable(void* rawTarget))() {
    auto fn = reinterpret_cast<void (*)()>(rawTarget);
    return SX_SIGN_PAC_FN(fn);
}
```

### 3. Guard optional exception handling for `-fno-exceptions` / `/EHs-c-` builds

```cpp
#include "./SxIL2CPP_v2/core.h"

SX_FORCEINLINE uintptr_t AlignPointer(uintptr_t addr) noexcept {
    constexpr uintptr_t mask = Sx::Platform::PointerSize - 1;
    return (addr + mask) & ~mask;
}

bool RunSafeCallback(void (*fn)()) noexcept {
    if (!fn) return false;
    SX_TRY {
        fn();
        return true;
    } SX_CATCH_ALL {
        return false; // Compiles cleanly even with -fno-exceptions or /EHs-c-
    }
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::Platform::IsWindows` / `IsAndroid` / `IsIOS` / `IsLinux` | `constexpr bool` flags for the active target OS. |
| `Sx::Platform::IsPosix` / `Is64Bit` / `HasPac` | `constexpr bool` flags for POSIX family, 64-bit ABI, and ARM64e PAC support. |
| `Sx::Platform::PointerSize` / `SX_PTR_SIZE` | Pointer width in bytes (`8` on 64-bit, `4` on 32-bit). |
| `SX_COMPILER_MSVC` / `SX_COMPILER_CLANG` / `SX_COMPILER_GCC` | `1` for the active compiler, `0` for the others. |
| `SX_FORCEINLINE` / `SX_NOINLINE` | Portable inlining attributes (`__forceinline`/`always_inline`, `noinline`). |
| `SX_HAS_EXCEPTIONS` | `1` when C++ exceptions are enabled, `0` under `-fno-exceptions` or `/EHs-c-` (`_HAS_EXCEPTIONS=0`). |
| `SX_TRY` / `SX_CATCH_ALL` | Expands to `try` / `catch (...)` when `SX_HAS_EXCEPTIONS == 1`, or warning-free `if constexpr (true)` / `else` when `0`. |
| `SX_HAS_PAC` | `1` when building on an `arm64e` toolchain with `ptrauth_calls`, else `0`. |
| `SX_STRIP_PAC(ptr)` | Strips ARM64e PAC bits from a pointer or integer address (no-op when `SX_HAS_PAC == 0`). |
| `SX_SIGN_PAC_FN(ptr)` | Strips and re-signs a function pointer with the default PAC key (no-op when `SX_HAS_PAC == 0`). |

## Good to Know

- Always call `SX_STRIP_PAC(ptr)` before reading instruction bytes, comparing code addresses, or subtracting a module base on `arm64e`.
- Both `SX_STRIP_PAC` and `SX_SIGN_PAC_FN` preserve `nullptr` / `0` safely, so you do not need an extra null check before calling them.
- All `SxIL2CPP_v2` modules build cleanly with or without C++ exceptions — use `SX_TRY` / `SX_CATCH_ALL` (and `#if SX_HAS_EXCEPTIONS`) if your mod targets both standard and `-fno-exceptions` / `/EHs-c-` toolchains.
- `if constexpr (Sx::Platform::IsWindows)` (or `IsAndroid` / `IsIOS` / `IsLinux`) lets the compiler check types while skipping dead platform code without noisy `#ifdef` blocks.

## See Also

- [Config and Umbrellas](../platform/ConfigAndUmbrellas.md)
- [DynLib](../platform/DynLib.md)
- [Environment Detection](../platform/Env.md)
- [Back to All Features](../../APIReference.md)
