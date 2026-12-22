#pragma once

#include "../Platform/Platform.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Sx {
class BindingSet;
} // namespace Sx

namespace Sx::Profile {

struct ProfileKey {
    std::string buildId;
    std::string appVersion;
    std::string platform;
    std::string arch;
};

struct ProfileLoadIssue {
    std::string label;
    std::string reason;
};

struct ProfileLoadResult {
    bool                          ok           = false; // True when parsed and (for cache) key matched
    bool                          stale        = false; // True when cache buildId/platform/arch mismatched
    size_t                        totalEntries = 0;     // Entries found in profile JSON
    size_t                        applied      = 0;     // Entries validated against IL2CPP metadata and applied
    size_t                        rejected     = 0;     // Entries rejected due to missing/mismatched metadata or ABI
    size_t                        skipped      = 0;     // Entries whose label does not exist in BindingSet
    std::string                   error;                // Top-level I/O, JSON parse, or key-mismatch message
    std::vector<ProfileLoadIssue> issues;               // Per-entry validation diagnostics

    [[nodiscard]] explicit operator bool() const noexcept { return ok && !stale; }
    [[nodiscard]] std::string Format() const;
};

// Convenience helper populating `platform` and `arch` from compile-time SxIL2CPP macros.
[[nodiscard]] inline ProfileKey MakeKey(std::string_view buildId,
                                        std::string_view appVersion = {}) {
    ProfileKey key{};
    key.buildId    = std::string(buildId);
    key.appVersion = std::string(appVersion);
#if SX_PLATFORM_WINDOWS
    key.platform = "Windows";
#elif SX_PLATFORM_ANDROID
    key.platform = "Android";
#elif SX_PLATFORM_IOS
    key.platform = "iOS";
#elif SX_PLATFORM_LINUX
    key.platform = "Linux";
#else
    key.platform = "Unknown";
#endif
#if SX_ARCH_X64
    key.arch = "x64";
#elif SX_ARCH_ARM64
    key.arch = "arm64";
#elif SX_ARCH_ARM32
    key.arch = "arm32";
#elif SX_ARCH_X86
    key.arch = "x86";
#else
    key.arch = "unknown";
#endif
    return key;
}

#if defined(SX_ENABLE_PROFILES) && SX_ENABLE_PROFILES

// Serializes resolved BindingSet entries (image/namespace/class/field/method names,
// offsets, RVAs, static flags, and metadata TypeEnums) into a compact JSON cache keyed by `key`.
[[nodiscard]] bool SaveCache(const BindingSet& set,
                             std::string_view  filePath,
                             const ProfileKey& key);

// Verifies `buildId`, `platform`, and `arch` (plus `appVersion` when both non-empty)
// against `expectedKey` before applying cached entries to `set` for fast cold start.
// On mismatch, returns `stale = true, ok = false` without mutating `set`.
[[nodiscard]] ProfileLoadResult LoadCache(BindingSet&       set,
                                          std::string_view  filePath,
                                          const ProfileKey& expectedKey);

// Loads hotfix overrides from a JSON file and validates/applies them to `set`.
[[nodiscard]] ProfileLoadResult LoadOverrides(BindingSet&      set,
                                              std::string_view jsonPath);

// Validates every overridden class/field/method in `jsonText` against real IL2CPP metadata
// (TypeEnum, sizeof, static flag, param count, return/param ABI) before applying to `set`.
// Malformed or ABI-mismatched entries are safely rejected so hotfix JSON can never crash the game.
[[nodiscard]] ProfileLoadResult ApplyOverridesJson(BindingSet&      set,
                                                   std::string_view jsonText);

#else

[[nodiscard]] inline bool SaveCache(const BindingSet&,
                                    std::string_view,
                                    const ProfileKey&) noexcept {
    return false;
}

[[nodiscard]] inline ProfileLoadResult LoadCache(BindingSet&,
                                                 std::string_view,
                                                 const ProfileKey&) {
    ProfileLoadResult res{};
    res.error = "SX_ENABLE_PROFILES is disabled";
    return res;
}

[[nodiscard]] inline ProfileLoadResult LoadOverrides(BindingSet&,
                                                     std::string_view) {
    ProfileLoadResult res{};
    res.error = "SX_ENABLE_PROFILES is disabled";
    return res;
}

[[nodiscard]] inline ProfileLoadResult ApplyOverridesJson(BindingSet&,
                                                          std::string_view) {
    ProfileLoadResult res{};
    res.error = "SX_ENABLE_PROFILES is disabled";
    return res;
}

inline std::string ProfileLoadResult::Format() const {
    return error;
}

#endif

} // namespace Sx::Profile
