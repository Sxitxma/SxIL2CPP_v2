#pragma once

#include "../../../config.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>

// -----------------------------------------------------------------------------
// Pointer Width Derived from config.h Architecture Selection
// -----------------------------------------------------------------------------
#ifndef SX_PTR_SIZE
    #if SX_ARCH_64BIT
        #define SX_PTR_SIZE 8
    #else
        #define SX_PTR_SIZE 4
    #endif
#endif

// -----------------------------------------------------------------------------
// Compiler Helpers
// -----------------------------------------------------------------------------
#if defined(_MSC_VER)
    #define SX_COMPILER_MSVC 1
    #define SX_COMPILER_CLANG 0
    #define SX_COMPILER_GCC 0
    #define SX_FORCEINLINE __forceinline
    #define SX_NOINLINE __declspec(noinline)
#elif defined(__clang__)
    #define SX_COMPILER_MSVC 0
    #define SX_COMPILER_CLANG 1
    #define SX_COMPILER_GCC 0
    #define SX_FORCEINLINE __attribute__((always_inline)) inline
    #define SX_NOINLINE __attribute__((noinline))
#elif defined(__GNUC__)
    #define SX_COMPILER_MSVC 0
    #define SX_COMPILER_CLANG 0
    #define SX_COMPILER_GCC 1
    #define SX_FORCEINLINE __attribute__((always_inline)) inline
    #define SX_NOINLINE __attribute__((noinline))
#else
    #define SX_COMPILER_MSVC 0
    #define SX_COMPILER_CLANG 0
    #define SX_COMPILER_GCC 0
    #define SX_FORCEINLINE inline
    #define SX_NOINLINE
#endif

// -----------------------------------------------------------------------------
// Exception Portability Helpers (supports -fno-exceptions & /EHs-c- _HAS_EXCEPTIONS=0)
// -----------------------------------------------------------------------------
#if (!defined(_HAS_EXCEPTIONS) || _HAS_EXCEPTIONS != 0) && \
    (defined(__cpp_exceptions) || defined(__EXCEPTIONS) || (defined(_MSC_VER) && defined(_CPPUNWIND)))
    #define SX_HAS_EXCEPTIONS 1
    #define SX_TRY try
    #define SX_CATCH_ALL catch (...)
#else
    #define SX_HAS_EXCEPTIONS 0
    #define SX_TRY if constexpr (true)
    #define SX_CATCH_ALL else
#endif

// -----------------------------------------------------------------------------
// ARM64e Pointer Authentication (PAC) Helpers
// Active on arm64e toolchains with ptrauth_calls; zero-cost no-op elsewhere.
// -----------------------------------------------------------------------------
#if defined(__has_feature)
    #if __has_feature(ptrauth_calls)
        #include <ptrauth.h>
        #define SX_HAS_PAC 1
    #endif
#endif

#ifndef SX_HAS_PAC
    #define SX_HAS_PAC 0
#endif

namespace Sx::Platform {

namespace Detail {

template <typename T>
[[nodiscard]] inline T StripPacValue(T val) noexcept {
#if SX_HAS_PAC
    if constexpr (std::is_pointer_v<T>) {
        return val ? ptrauth_strip(val, ptrauth_key_function_pointer) : val;
    } else {
        return val
            ? reinterpret_cast<T>(ptrauth_strip(reinterpret_cast<void*>(val), ptrauth_key_function_pointer))
            : val;
    }
#else
    return val;
#endif
}

template <typename T>
[[nodiscard]] inline T SignPacFnValue(T val) noexcept {
#if SX_HAS_PAC
    if constexpr (std::is_pointer_v<T>) {
        if (!val) return val;
        return ptrauth_sign_unauthenticated(
            ptrauth_strip(val, ptrauth_key_function_pointer),
            ptrauth_key_function_pointer,
            0);
    } else {
        if (!val) return val;
        return reinterpret_cast<T>(ptrauth_sign_unauthenticated(
            ptrauth_strip(reinterpret_cast<void*>(val), ptrauth_key_function_pointer),
            ptrauth_key_function_pointer,
            0));
    }
#else
    return val;
#endif
}

} // namespace Detail

constexpr bool IsWindows = (SX_PLATFORM_WINDOWS != 0);
constexpr bool IsAndroid = (SX_PLATFORM_ANDROID != 0);
constexpr bool IsIOS     = (SX_PLATFORM_IOS != 0);
constexpr bool IsLinux   = (SX_PLATFORM_LINUX != 0);
constexpr bool IsPosix   = (SX_PLATFORM_POSIX != 0);
constexpr bool Is64Bit   = (SX_ARCH_64BIT != 0);
constexpr bool HasPac    = (SX_HAS_PAC != 0);

constexpr std::size_t PointerSize = sizeof(void*);

} // namespace Sx::Platform

#define SX_STRIP_PAC(ptr)   (::Sx::Platform::Detail::StripPacValue((ptr)))
#define SX_SIGN_PAC_FN(ptr) (::Sx::Platform::Detail::SignPacFnValue((ptr)))
