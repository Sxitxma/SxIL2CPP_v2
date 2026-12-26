#pragma once

#include "ImageView.hpp"
#include "../Platform/Platform.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#ifndef SX_ENABLE_BINARY_ANALYSIS
    #define SX_ENABLE_BINARY_ANALYSIS 0
#endif

namespace Sx::Binary {

inline constexpr size_t kPatternNotFound = static_cast<size_t>(-1);

// -----------------------------------------------------------------------------
// Unified IDA-Style Byte Pattern ("48 89 5C 24 ? 57" / "??" wildcards)
// -----------------------------------------------------------------------------
struct BytePattern {
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> mask;        // 0xFF = exact match, 0x00 = wildcard
    size_t               anchorIndex = 0;
    bool                 hasAnchor   = false;

    [[nodiscard]] bool   Empty() const noexcept { return bytes.empty(); }
    [[nodiscard]] bool   Valid() const noexcept {
        return !bytes.empty() && bytes.size() == mask.size() &&
               (!hasAnchor || (anchorIndex < bytes.size() && mask[anchorIndex] != 0u));
    }
    [[nodiscard]] size_t Size() const noexcept { return bytes.size(); }
};

// -----------------------------------------------------------------------------
// Register-Agnostic 32-Bit Masked ARM64 Instruction Pattern
// Syntax: "90000000/9F000000 91000000/FF800000 *"
// Matches 4-byte aligned instructions where (insn & mask) == value.
// -----------------------------------------------------------------------------
struct Arm64InsnRule {
    uint32_t value = 0;
    uint32_t mask  = 0; // 0 = wildcard ("*")
};

struct Arm64Pattern {
    std::vector<Arm64InsnRule> rules;
    size_t                     anchorIndex = 0;
    bool                       hasAnchor   = false;

    [[nodiscard]] bool   Empty() const noexcept { return rules.empty(); }
    [[nodiscard]] bool   Valid() const noexcept {
        return !rules.empty() &&
               (!hasAnchor || (anchorIndex < rules.size() && rules[anchorIndex].mask != 0u));
    }
    [[nodiscard]] size_t Count() const noexcept { return rules.size(); }
    [[nodiscard]] size_t ByteSize() const noexcept { return rules.size() * sizeof(uint32_t); }
};

#if defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS

// Parse IDA byte pattern string ("48 89 5C 24 ? 57" or "??").
[[nodiscard]] BytePattern ParseIdaPattern(std::string_view pat);

// Scan raw byte buffer using SSE2 (x86/x64), NEON (ARM64), or portable fallback.
// Returns byte offsets into [data, data + size).
[[nodiscard]] std::vector<size_t> Scan(const uint8_t* data, size_t size, const BytePattern& pat);

// Return first matching byte offset into [data, data + size), or kPatternNotFound.
[[nodiscard]] size_t ScanFirst(const uint8_t* data, size_t size, const BytePattern& pat) noexcept;

// XOM-safe chunked scan across readable segments of an ImageView.
[[nodiscard]] std::vector<uintptr_t> ScanModule(const ImageView& view,
                                                std::string_view pat,
                                                bool             execOnly = true);
[[nodiscard]] std::vector<uintptr_t> ScanModule(const ImageView&   view,
                                                const BytePattern& pat,
                                                bool               execOnly = true);

// Parse register-agnostic 32-bit masked ARM64 instruction pattern.
[[nodiscard]] Arm64Pattern ParseArm64Pattern(std::string_view pat);

// 4-byte aligned masked instruction scan returning byte offsets into [data, data + size).
[[nodiscard]] std::vector<size_t> ScanArm64(const uint8_t*      data,
                                            size_t              size,
                                            const Arm64Pattern& pat);

// XOM-safe chunked ARM64 masked instruction scan across an ImageView.
[[nodiscard]] std::vector<uintptr_t> ScanModuleArm64(const ImageView& view,
                                                     std::string_view pat,
                                                     bool             execOnly = true);
[[nodiscard]] std::vector<uintptr_t> ScanModuleArm64(const ImageView&    view,
                                                     const Arm64Pattern& pat,
                                                     bool                execOnly = true);

#else

[[nodiscard]] inline BytePattern ParseIdaPattern(std::string_view) { return {}; }
[[nodiscard]] inline std::vector<size_t> Scan(const uint8_t*, size_t, const BytePattern&) { return {}; }
[[nodiscard]] inline size_t ScanFirst(const uint8_t*, size_t, const BytePattern&) noexcept {
    return kPatternNotFound;
}
[[nodiscard]] inline std::vector<uintptr_t> ScanModule(const ImageView&,
                                                       std::string_view,
                                                       bool = true) {
    return {};
}
[[nodiscard]] inline std::vector<uintptr_t> ScanModule(const ImageView&,
                                                       const BytePattern&,
                                                       bool = true) {
    return {};
}
[[nodiscard]] inline Arm64Pattern ParseArm64Pattern(std::string_view) { return {}; }
[[nodiscard]] inline std::vector<size_t> ScanArm64(const uint8_t*, size_t, const Arm64Pattern&) { return {}; }
[[nodiscard]] inline std::vector<uintptr_t> ScanModuleArm64(const ImageView&,
                                                            std::string_view,
                                                            bool = true) {
    return {};
}
[[nodiscard]] inline std::vector<uintptr_t> ScanModuleArm64(const ImageView&,
                                                            const Arm64Pattern&,
                                                            bool = true) {
    return {};
}

#endif

} // namespace Sx::Binary
