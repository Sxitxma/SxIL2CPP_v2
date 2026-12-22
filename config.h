#pragma once

// =============================================================================
// SxIL2CPP_v2 — User Configuration Header
// =============================================================================
// Edit this file (or pass compiler -D flags) to configure platform targeting,
// hooking backends, and optional library features.
//
// Drop-in usage:
//   #include "./SxIL2CPP_v2/include.h"
// =============================================================================

// -----------------------------------------------------------------------------
// 1. Platform & Architecture Detection
// -----------------------------------------------------------------------------
// Enabled by default: automatically detects OS and CPU architecture from
// standard compiler predefined macros.
//
// To override manually, set SX_AUTO_DETECT_PLATFORM to 0 (or #undef it) and
// define ONE platform macro and ONE architecture macro below (or via -D flags):
//
//   Platforms (define exactly one to 1):
//     #define SX_PLATFORM_WINDOWS  1
//     #define SX_PLATFORM_ANDROID  1
//     #define SX_PLATFORM_IOS      1
//     #define SX_PLATFORM_LINUX    1
//
//   Architectures (define exactly one to 1):
//     #define SX_ARCH_X64          1
//     #define SX_ARCH_ARM64        1
//     #define SX_ARCH_ARM32        1
//     #define SX_ARCH_X86          1
//
#ifndef SX_AUTO_DETECT_PLATFORM
    #define SX_AUTO_DETECT_PLATFORM 1
#endif

#if defined(SX_AUTO_DETECT_PLATFORM) && SX_AUTO_DETECT_PLATFORM

    // --- Auto-detect OS ---
    #if defined(_WIN32) || defined(_WIN64)
        #ifndef SX_PLATFORM_WINDOWS
            #define SX_PLATFORM_WINDOWS 1
        #endif
    #elif defined(__ANDROID__)
        #ifndef SX_PLATFORM_ANDROID
            #define SX_PLATFORM_ANDROID 1
        #endif
    #elif defined(__APPLE__)
        #include <TargetConditionals.h>
        #if defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE
            #ifndef SX_PLATFORM_IOS
                #define SX_PLATFORM_IOS 1
            #endif
        #else
            #error "SxIL2CPP_v2: Unsupported Apple target. Only iOS (TARGET_OS_IPHONE) is supported, or set SX_AUTO_DETECT_PLATFORM 0 to override."
        #endif
    #elif defined(__linux__)
        #ifndef SX_PLATFORM_LINUX
            #define SX_PLATFORM_LINUX 1
        #endif
    #else
        #error "SxIL2CPP_v2: Could not auto-detect target OS. Set SX_AUTO_DETECT_PLATFORM 0 and define one of SX_PLATFORM_WINDOWS, SX_PLATFORM_ANDROID, SX_PLATFORM_IOS, or SX_PLATFORM_LINUX."
    #endif

    // --- Auto-detect CPU Architecture ---
    #if defined(__x86_64__) || defined(_M_X64) || defined(_M_AMD64)
        #ifndef SX_ARCH_X64
            #define SX_ARCH_X64 1
        #endif
    #elif defined(__aarch64__) || defined(_M_ARM64)
        #ifndef SX_ARCH_ARM64
            #define SX_ARCH_ARM64 1
        #endif
    #elif defined(__arm__) || defined(_M_ARM)
        #ifndef SX_ARCH_ARM32
            #define SX_ARCH_ARM32 1
        #endif
    #elif defined(__i386__) || defined(_M_IX86)
        #ifndef SX_ARCH_X86
            #define SX_ARCH_X86 1
        #endif
    #else
        #error "SxIL2CPP_v2: Could not auto-detect target architecture. Set SX_AUTO_DETECT_PLATFORM 0 and define one of SX_ARCH_X64, SX_ARCH_ARM64, SX_ARCH_ARM32, or SX_ARCH_X86."
    #endif

#else
    // --- Manual Platform & Architecture Override ---
    // Uncomment your target platform and architecture below, or pass via -D:
    // #define SX_PLATFORM_WINDOWS 1
    // #define SX_PLATFORM_ANDROID 1
    // #define SX_PLATFORM_IOS     1
    // #define SX_PLATFORM_LINUX   1
    //
    // #define SX_ARCH_X64         1
    // #define SX_ARCH_ARM64       1
    // #define SX_ARCH_ARM32       1
    // #define SX_ARCH_X86         1
#endif

// Normalize unset platform macros to 0
#ifndef SX_PLATFORM_WINDOWS
    #define SX_PLATFORM_WINDOWS 0
#endif
#ifndef SX_PLATFORM_ANDROID
    #define SX_PLATFORM_ANDROID 0
#endif
#ifndef SX_PLATFORM_IOS
    #define SX_PLATFORM_IOS 0
#endif
#ifndef SX_PLATFORM_LINUX
    #define SX_PLATFORM_LINUX 0
#endif

// Normalize unset architecture macros to 0
#ifndef SX_ARCH_X64
    #define SX_ARCH_X64 0
#endif
#ifndef SX_ARCH_ARM64
    #define SX_ARCH_ARM64 0
#endif
#ifndef SX_ARCH_ARM32
    #define SX_ARCH_ARM32 0
#endif
#ifndef SX_ARCH_X86
    #define SX_ARCH_X86 0
#endif

// Validate exactly one platform and one architecture are selected
#if (SX_PLATFORM_WINDOWS + SX_PLATFORM_ANDROID + SX_PLATFORM_IOS + SX_PLATFORM_LINUX) == 0
    #error "SxIL2CPP_v2: No target platform defined. Enable SX_AUTO_DETECT_PLATFORM 1 or define one of SX_PLATFORM_WINDOWS, SX_PLATFORM_ANDROID, SX_PLATFORM_IOS, SX_PLATFORM_LINUX."
#elif (SX_PLATFORM_WINDOWS + SX_PLATFORM_ANDROID + SX_PLATFORM_IOS + SX_PLATFORM_LINUX) > 1
    #error "SxIL2CPP_v2: Multiple target platforms defined. Define only one SX_PLATFORM_* macro."
#endif

#if (SX_ARCH_X64 + SX_ARCH_ARM64 + SX_ARCH_ARM32 + SX_ARCH_X86) == 0
    #error "SxIL2CPP_v2: No target architecture defined. Enable SX_AUTO_DETECT_PLATFORM 1 or define one of SX_ARCH_X64, SX_ARCH_ARM64, SX_ARCH_ARM32, SX_ARCH_X86."
#elif (SX_ARCH_X64 + SX_ARCH_ARM64 + SX_ARCH_ARM32 + SX_ARCH_X86) > 1
    #error "SxIL2CPP_v2: Multiple target architectures defined. Define only one SX_ARCH_* macro."
#endif

// Convenience platform-family macros
#if SX_PLATFORM_ANDROID || SX_PLATFORM_IOS || SX_PLATFORM_LINUX
    #define SX_PLATFORM_POSIX 1
#else
    #define SX_PLATFORM_POSIX 0
#endif

#if SX_ARCH_X64 || SX_ARCH_ARM64
    #define SX_ARCH_64BIT 1
    #define SX_ARCH_32BIT 0
#else
    #define SX_ARCH_64BIT 0
    #define SX_ARCH_32BIT 1
#endif

// -----------------------------------------------------------------------------
// 2. iOS Hooking Mode
// -----------------------------------------------------------------------------
// SX_IOS_JAILBROKEN:
//   0 (default) = Non-jailbroken iOS (sideloaded / jailed). Uses Titanox
//                 hardware-breakpoint hooking.
//                 WARNING: ARM64 hardware breakpoints impose a strict limit of
//                 at most 6 active hooks simultaneously!
//   1           = Jailbroken iOS. Uses Dobby inline hooking by default, or
//                 ElleKit / Cydia Substrate if SX_IOS_USE_SUBSTRATE is set to 1.
#ifndef SX_IOS_JAILBROKEN
    #define SX_IOS_JAILBROKEN 0
#endif

// Optional jailbroken iOS override: use ElleKit / Cydia Substrate (MSHookFunction)
// instead of Dobby when SX_IOS_JAILBROKEN == 1.
#ifndef SX_IOS_USE_SUBSTRATE
    #define SX_IOS_USE_SUBSTRATE 0
#endif

// -----------------------------------------------------------------------------
// 3. Feature Toggles
// -----------------------------------------------------------------------------
// Enable/disable internal diagnostic logging (0 = compiled out).
#ifndef SX_ENABLE_LOGGING
    #define SX_ENABLE_LOGGING 1
#endif

// Enable/disable the hooking subsystem (MinHook / Dobby / Titanox / Substrate).
#ifndef SX_ENABLE_HOOKS
    #define SX_ENABLE_HOOKS 1
#endif

// Enable/disable the standalone runtime IL2CPP dumper.
#ifndef SX_ENABLE_DUMPER
    #define SX_ENABLE_DUMPER 1
#endif

// Enable/disable the opt-in remote HTTP/WebSocket live explorer server (Sx::DevBridge).
// Defaults to 0 (compiled out to zero-overhead inline no-op stubs).
// WARNING: Development tool only — do NOT ship enabled in Release builds.
#ifndef SX_ENABLE_DEVBRIDGE
    #define SX_ENABLE_DEVBRIDGE 0
#endif

// Enable/disable the opt-in binding cache & hotfix override store (Sx::Profile).
// Defaults to 0 (compiled out to zero-overhead inline no-op stubs).
#ifndef SX_ENABLE_PROFILES
    #define SX_ENABLE_PROFILES 0
#endif

// Enable/disable the opt-in crash diagnostics handler (Sx::CrashGuard).
// Defaults to 0 (compiled out to zero-overhead inline no-op stubs).
#ifndef SX_ENABLE_CRASHGUARD
    #define SX_ENABLE_CRASHGUARD 0
#endif

// Enable/disable opt-in binary analysis (Sx::Binary: ImageView, Pattern,
// XRefEngine, GlobalMetadataView, ExportRecovery).
// Defaults to 0 (compiled out to zero-overhead inline no-op stubs).
#ifndef SX_ENABLE_BINARY_ANALYSIS
    #define SX_ENABLE_BINARY_ANALYSIS 0
#endif

// Enable/disable opt-in C++20 frame-paced coroutines (Sx::Unity::Coro<T>).
// Defaults to 0 (compiled out with zero <coroutine> header inclusion).
#ifndef SX_ENABLE_COROUTINES
    #define SX_ENABLE_COROUTINES 0
#endif

// Enable/disable opt-in zero-HW-slot managed call tracer & profiler (Sx::Tracer).
// Defaults to 0 (compiled out to zero-overhead inline no-op stubs).
#ifndef SX_ENABLE_TRACER
    #define SX_ENABLE_TRACER 0
#endif

// Enable/disable opt-in field diff watcher & trap attribution (Sx::Watch).
// Defaults to 0 (compiled out to zero-overhead inline no-op stubs).
#ifndef SX_ENABLE_WATCH
    #define SX_ENABLE_WATCH 0
#endif

// Enable/disable runtime debug checks (thread attachment, main thread, null
// handle, and bind-time ABI diagnostics). Defaults to 1 in Debug builds and 0
// in Release builds (compiles out to ((void)0) with zero overhead).
#ifndef SX_DEBUG_CHECKS
    #if !defined(NDEBUG)
        #define SX_DEBUG_CHECKS 1
    #else
        #define SX_DEBUG_CHECKS 0
    #endif
#endif

// -----------------------------------------------------------------------------
// 4. Runtime Initialization Defaults
// -----------------------------------------------------------------------------
// Default timeout (in milliseconds) for Sx::Init() to wait for the IL2CPP
// runtime module and exports to become ready.
#ifndef SX_INIT_TIMEOUT_MS
    #define SX_INIT_TIMEOUT_MS 15000
#endif

// Default IL2CPP runtime binary/module name per platform.
#ifndef SX_GAME_ASSEMBLY_NAME
    #if SX_PLATFORM_WINDOWS
        #define SX_GAME_ASSEMBLY_NAME "GameAssembly.dll"
    #elif SX_PLATFORM_ANDROID || SX_PLATFORM_LINUX
        #define SX_GAME_ASSEMBLY_NAME "libil2cpp.so"
    #elif SX_PLATFORM_IOS
        #define SX_GAME_ASSEMBLY_NAME "UnityFramework"
    #endif
#endif
