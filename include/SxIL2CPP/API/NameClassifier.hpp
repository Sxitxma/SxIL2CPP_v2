#pragma once

#include <cstdint>
#include <string_view>

namespace Sx {

class Class;

// -----------------------------------------------------------------------------
// ObfuscationReason: Classification result for ASCII + Unicode symbol names
// -----------------------------------------------------------------------------
enum class ObfuscationReason : uint8_t {
    None              = 0,
    NonAscii,
    ConfusableCharset,
    BeeBytePattern,
    EntropyAnomaly,
    UserRule,
};

using CustomNameClassifier = bool (*)(std::string_view name, void* userData);

// -----------------------------------------------------------------------------
// NameClassifier: Zero-allocation obfuscation detector & semantic tagger
// -----------------------------------------------------------------------------
class NameClassifier {
public:
    [[nodiscard]] static ObfuscationReason Classify(std::string_view name) noexcept;
    [[nodiscard]] static bool IsLikelyObfuscated(std::string_view name) noexcept;

    // Register an optional custom obfuscation rule (cleared on Sx::Shutdown() via CacheRegistry).
    static void SetCustomClassifier(CustomNameClassifier fn, void* userData = nullptr) noexcept;
    static void ClearCustomClassifier() noexcept;

    // Semantic category tag for obfuscation-resilient Query v2 matching
    // (does NOT change canonical Pattern() "nullptr" parity with AdvancedDumper).
    // Returns "OBF_ENUM", "OBF_DELEGATE", "OBF_IFACE", "OBF_STRUCT", or "OBF_CLASS"
    // (or empty string_view for an invalid Class handle).
    [[nodiscard]] static std::string_view SemanticObfTag(Class cls) noexcept;
};

// Convenience free-function wrappers
[[nodiscard]] bool IsLikelyObfuscated(std::string_view name) noexcept;
[[nodiscard]] std::string_view SemanticObfTag(Class cls) noexcept;

} // namespace Sx
