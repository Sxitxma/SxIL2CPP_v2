#pragma once

#include "../Platform/Platform.hpp"

#include <cstdint>
#include <string>
#include <string_view>

#ifndef SX_ENABLE_CRASHGUARD
    #define SX_ENABLE_CRASHGUARD 0
#endif

namespace Sx::CrashGuard {

struct CrashGuardOptions {
    std::string_view outputDir            = {};
    bool             captureManagedStack  = false;
    bool             chainPreviousHandler = true;
};

#if defined(SX_ENABLE_CRASHGUARD) && SX_ENABLE_CRASHGUARD

// Install opt-in crash diagnostic handlers (pre-allocates output path and scratch
// buffers at Install() time and registers Uninstall() with CacheRegistry).
// Returns false when SX_ENABLE_CRASHGUARD == 0 or installation fails.
[[nodiscard]] bool Install(const CrashGuardOptions& opts = {});

// Remove all installed handlers and release internal diagnostic sinks.
// Safe to call multiple times or when not installed.
void Uninstall();

// Returns true while CrashGuard handlers are actively installed.
[[nodiscard]] bool IsInstalled() noexcept;

// Returns the resolved path of sx_last_crash.txt configured at Install() time.
[[nodiscard]] std::string LastCrashPath();

// Format a full diagnostics snapshot (environment summary, fault/module/RVA,
// native backtrace, optional managed stack, active hooks & telemetry, and recent
// Sx::Log entries). Callable both on crash and manually for bug reports.
[[nodiscard]] std::string FormatDiagnosticsSnapshot(uintptr_t faultAddr = 0, uint32_t code = 0);

#else

[[nodiscard]] inline bool Install(const CrashGuardOptions& = {}) noexcept { return false; }
inline void Uninstall() noexcept {}
[[nodiscard]] inline bool IsInstalled() noexcept { return false; }
[[nodiscard]] inline std::string LastCrashPath() { return {}; }
[[nodiscard]] inline std::string FormatDiagnosticsSnapshot(uintptr_t = 0, uint32_t = 0) { return {}; }

#endif

} // namespace Sx::CrashGuard
