#include "../../include/SxIL2CPP/API/NameClassifier.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace Sx {

namespace {

// =============================================================================
// Custom Classifier Registry (Lock-Free Fast Path + CacheRegistry Cleanup)
// =============================================================================
std::atomic<bool>    g_hasCustomClassifier{false};
std::mutex           g_customClassifierMutex;
CustomNameClassifier g_customClassifierFn   = nullptr;
void*                g_customClassifierData = nullptr;
std::once_flag       g_classifierHookOnce;

void ResetCustomClassifierOnShutdown() {
    NameClassifier::ClearCustomClassifier();
}

void EnsureClassifierShutdownHook() {
    std::call_once(g_classifierHookOnce, []() {
        RegisterShutdownHook(&ResetCustomClassifierOnShutdown);
    });
}

[[nodiscard]] bool InvokeCustomClassifier(std::string_view name) noexcept {
    if (!g_hasCustomClassifier.load(std::memory_order_acquire)) {
        return false;
    }
    CustomNameClassifier fn = nullptr;
    void* ud = nullptr;
    {
        std::lock_guard lock(g_customClassifierMutex);
        fn = g_customClassifierFn;
        ud = g_customClassifierData;
    }
    if (!fn) return false;
    SX_TRY {
        return fn(name, ud);
    } SX_CATCH_ALL {
        return false;
    }
}

// =============================================================================
// Compact 104-byte Plausible English / Identifier Bigram Table
// =============================================================================
// Bit (b - 'a') in kCommonBigrams[a - 'a'] is 1 iff bigram (a, b) is common in
// English words or standard C# / Unity / technical acronyms.
constexpr uint32_t MaskFromStr(const char* letters) noexcept {
    uint32_t m = 0;
    for (size_t i = 0; letters[i] != '\0'; ++i) {
        const char c = letters[i];
        if (c >= 'a' && c <= 'z') {
            m |= (uint32_t{1} << static_cast<unsigned>(c - 'a'));
        }
    }
    return m;
}

constexpr uint32_t kCommonBigrams[26] = {
    MaskFromStr("bcdfghiklmnprstuvwyz"), // a
    MaskFromStr("abdeilorstuy"),         // b
    MaskFromStr("acdehikloqrstuy"),      // c
    MaskFromStr("abdefghilmnorsuvwy"),   // d
    MaskFromStr("abcdefgilmnopqrstuvwxy"), // e
    MaskFromStr("aefilorstuy"),          // f
    MaskFromStr("adeghilmnorstuy"),      // g
    MaskFromStr("aeilmnostuy"),          // h
    MaskFromStr("abcdefgklmnopqrstuvxz"),// i
    MaskFromStr("aeiou"),                // j
    MaskFromStr("aefhilmnorsuy"),        // k
    MaskFromStr("abcdefgiklmnoprstuvwy"),// l
    MaskFromStr("abefilmnopsuy"),        // m
    MaskFromStr("acdefghiklmnoprstuvwy"),// n
    MaskFromStr("bcdefgiklmnoprstuvwxz"),// o
    MaskFromStr("aefhilmnoprstuy"),      // p
    MaskFromStr("u"),                    // q
    MaskFromStr("abcdefgiklmnoprstuvwy"),// r
    MaskFromStr("abcefghiklmnoprstuvwy"),// s
    MaskFromStr("acefhilmnoprstuvwy"),   // t
    MaskFromStr("bcdefgilmnoprstvyz"),   // u
    MaskFromStr("aeilory"),              // v
    MaskFromStr("aefhilnorsuy"),         // w
    MaskFromStr("aceimoptuy"),           // x
    MaskFromStr("abcefghilmnoprstuwz"),  // y
    MaskFromStr("aeilouyz"),             // z
};

[[nodiscard]] constexpr bool IsAsciiUpper(char ch) noexcept {
    return ch >= 'A' && ch <= 'Z';
}

[[nodiscard]] constexpr bool IsAsciiLower(char ch) noexcept {
    return ch >= 'a' && ch <= 'z';
}

[[nodiscard]] constexpr bool IsAsciiAlpha(char ch) noexcept {
    return IsAsciiUpper(ch) || IsAsciiLower(ch);
}

[[nodiscard]] constexpr bool IsAsciiDigit(char ch) noexcept {
    return ch >= '0' && ch <= '9';
}

[[nodiscard]] constexpr bool IsAsciiHex(char ch) noexcept {
    return IsAsciiDigit(ch) || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

[[nodiscard]] constexpr char ToLowerAscii(char ch) noexcept {
    return IsAsciiUpper(ch) ? static_cast<char>(ch - 'A' + 'a') : ch;
}

[[nodiscard]] constexpr bool IsStrictVowel(char lower) noexcept {
    return lower == 'a' || lower == 'e' || lower == 'i' || lower == 'o' || lower == 'u';
}

[[nodiscard]] constexpr bool IsSemiVowel(char lower) noexcept {
    return IsStrictVowel(lower) || lower == 'y';
}

[[nodiscard]] constexpr bool IsConfusableChar(char ch) noexcept {
    return ch == 'O' || ch == '0' || ch == 'o' ||
           ch == 'I' || ch == 'l' || ch == '1' ||
           ch == 'i' || ch == '_';
}

[[nodiscard]] constexpr bool IsCommonBigram(char a, char b) noexcept {
    const char la = ToLowerAscii(a);
    const char lb = ToLowerAscii(b);
    if (la < 'a' || la > 'z' || lb < 'a' || lb > 'z') return false;
    return (kCommonBigrams[static_cast<size_t>(la - 'a')] &
            (uint32_t{1} << static_cast<unsigned>(lb - 'a'))) != 0u;
}

// Strips trailing generic arity (`1, `2, ..., `17) without allocating.
[[nodiscard]] std::string_view StripGenericArityView(std::string_view sv) noexcept {
    const size_t tick = sv.rfind('`');
    if (tick == std::string_view::npos || tick + 1u >= sv.size()) {
        return sv;
    }
    for (size_t i = tick + 1u; i < sv.size(); ++i) {
        if (!IsAsciiDigit(sv[i])) return sv;
    }
    return sv.substr(0, tick);
}

// Strips common property/event/field naming prefixes without allocating.
[[nodiscard]] std::string_view StripCommonPrefixView(std::string_view sv) noexcept {
    constexpr std::string_view kPrefixes[] = {
        "remove_", "raise_", "get_", "set_", "add_", "op_", "m_", "s_", "k_", "g_", "_"
    };
    for (std::string_view p : kPrefixes) {
        if (sv.size() > p.size() && sv.substr(0, p.size()) == p) {
            return sv.substr(p.size());
        }
    }
    return sv;
}

[[nodiscard]] float ComputeShannonEntropy(std::string_view sv) noexcept {
    if (sv.size() <= 1u) return 0.0f;
    uint16_t freq[128]{};
    for (char ch : sv) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 128u) {
            ++freq[c];
        }
    }
    const float invLen = 1.0f / static_cast<float>(sv.size());
    float entropy = 0.0f;
    for (uint16_t count : freq) {
        if (count > 0u) {
            const float p = static_cast<float>(count) * invLen;
            entropy -= p * std::log2(p);
        }
    }
    return entropy;
}

[[nodiscard]] bool IsConfusableToken(std::string_view sv) noexcept {
    if (sv.size() < 6u) return false;
    bool hasNonUnderscore = false;
    for (char ch : sv) {
        if (!IsConfusableChar(ch)) return false;
        if (ch != '_') hasNonUnderscore = true;
    }
    return hasNonUnderscore;
}

// Classifies a single contiguous ASCII identifier token (no '.', '/', '+').
[[nodiscard]] ObfuscationReason ClassifyToken(std::string_view token) noexcept {
    if (token.empty()) return ObfuscationReason::None;

    // 1. Confusable-charset run (e.g. length >= 6 of O/0/o/I/l/1/i/_)
    if (IsConfusableToken(token)) {
        return ObfuscationReason::ConfusableCharset;
    }

    const size_t len = token.size();
    bool   allUpper            = true;
    bool   allHex              = true;
    size_t alphaCount          = 0;
    size_t digitCount          = 0;
    size_t hexLetterCount      = 0;
    size_t strictConsonants    = 0;
    size_t semiConsonants      = 0;
    size_t curConsRun          = 0;
    size_t maxConsRun          = 0;
    size_t caseTransitions     = 0;
    size_t digitAlphaTrans     = 0;
    size_t alphaBigramTotal    = 0;
    size_t alphaBigramCommon   = 0;

    char prev = '\0';
    for (size_t i = 0; i < len; ++i) {
        const char ch = token[i];
        if (!IsAsciiUpper(ch)) allUpper = false;
        if (!IsAsciiHex(ch)) allHex = false;

        if (IsAsciiAlpha(ch)) {
            ++alphaCount;
            const char low = ToLowerAscii(ch);
            if (low >= 'a' && low <= 'f') {
                ++hexLetterCount;
            }
            if (!IsStrictVowel(low)) {
                ++strictConsonants;
            }
            if (!IsSemiVowel(low)) {
                ++semiConsonants;
                ++curConsRun;
                if (curConsRun > maxConsRun) {
                    maxConsRun = curConsRun;
                }
            } else {
                curConsRun = 0;
            }

            if (i > 0u) {
                if (IsAsciiAlpha(prev)) {
                    if (IsAsciiUpper(prev) != IsAsciiUpper(ch)) {
                        ++caseTransitions;
                    }
                    ++alphaBigramTotal;
                    if (IsCommonBigram(prev, ch)) {
                        ++alphaBigramCommon;
                    }
                } else if (IsAsciiDigit(prev)) {
                    ++digitAlphaTrans;
                }
            }
        } else if (IsAsciiDigit(ch)) {
            ++digitCount;
            curConsRun = 0;
            if (i > 0u && IsAsciiAlpha(prev)) {
                ++digitAlphaTrans;
            }
        } else {
            curConsRun = 0;
        }
        prev = ch;
    }

    const size_t commonBigramPct = (alphaBigramTotal > 0u)
                                       ? (alphaBigramCommon * 100u) / alphaBigramTotal
                                       : 100u;

    // 2. BeeByte-style all-uppercase random-consonant runs ([A-Z]{10,})
    if (allUpper && len >= 10u) {
        const bool extremeConsRatio = (strictConsonants * 100u >= len * 90u) ||
                                      ((strictConsonants * 100u >= len * 82u) && (maxConsRun >= 4u) && (commonBigramPct < 75u));
        const bool highConsCluster  = (semiConsonants * 100u >= len * 78u) && (maxConsRun >= 4u) && (commonBigramPct < 65u);
        const bool longConsCluster  = (maxConsRun >= 5u) && (commonBigramPct < 70u);
        const bool randomBigrams    = (commonBigramPct < 45u);
        if (extremeConsRatio || highConsCluster || longConsCluster || randomBigrams) {
            return ObfuscationReason::BeeBytePattern;
        }
    }

    // 3. High-entropy random hex / alphanumeric / gibberish anomalies
    // 3a. Random hex hashes (e.g. "a7f3c9e1b2d4", "9f8e7d6c5b4a")
    if (allHex && len >= 10u && digitCount >= 2u && hexLetterCount >= 2u) {
        if (digitAlphaTrans >= 3u || (len >= 16u && digitCount >= 3u && hexLetterCount >= 3u)) {
            return ObfuscationReason::EntropyAnomaly;
        }
    }

    // 3b. Random alphanumeric interleaving (e.g. "xK9mP2vQ7nR4", "a3Z9kQ1mW7pX")
    if (len >= 8u && digitAlphaTrans >= 4u) {
        const float entropy = ComputeShannonEntropy(token);
        if (entropy >= 2.85f &&
            (digitAlphaTrans >= 5u || alphaBigramTotal == 0u || commonBigramPct < 65u)) {
            return ObfuscationReason::EntropyAnomaly;
        }
    }

    // 3c. Random mixed-case / pure-alpha high-entropy gibberish
    if (len >= 10u && alphaCount >= 10u) {
        const float entropy = ComputeShannonEntropy(token);
        const bool randomCase =
            (caseTransitions * 100u >= (len - 1u) * 45u) &&
            (commonBigramPct < 55u) &&
            (entropy >= 3.0f);
        const bool alphaGibberish =
            (entropy >= 3.10f) &&
            (commonBigramPct < 38u) &&
            ((strictConsonants * 100u >= alphaCount * 70u) || (maxConsRun >= 4u));
        if (randomCase || alphaGibberish) {
            return ObfuscationReason::EntropyAnomaly;
        }
    }

    return ObfuscationReason::None;
}

[[nodiscard]] ObfuscationReason ClassifySegment(std::string_view seg) noexcept {
    if (seg.empty()) return ObfuscationReason::None;
    if (seg == ".ctor" || seg == ".cctor") return ObfuscationReason::None;

    seg = StripGenericArityView(seg);
    if (seg.empty()) return ObfuscationReason::None;

    // Handle compiler-generated identifiers like "<Health>k__BackingField", "<Update>b__0_0", "<>c"
    if (seg.front() == '<') {
        const size_t close = seg.find('>');
        if (close != std::string_view::npos) {
            const std::string_view inner = seg.substr(1u, close - 1u);
            if (inner.empty()) {
                return ObfuscationReason::None;
            }
            return ClassifySegment(inner);
        }
    }

    // Check full-segment confusable charset first (catches underscore-mixed runs like "O0_I1_lO")
    if (IsConfusableToken(seg)) {
        return ObfuscationReason::ConfusableCharset;
    }

    // Check after stripping common C#/Unity naming prefixes (get_, set_, m_, s_, k_, etc.)
    // BEFORE running whole-segment entropy checks so "get_O0I1l1O0" classifies as ConfusableCharset.
    const std::string_view stripped = StripCommonPrefixView(seg);
    if (stripped.size() != seg.size()) {
        if (const ObfuscationReason r = ClassifyToken(stripped); r != ObfuscationReason::None) {
            return r;
        }
    }

    // Check full segment against all rules
    if (const ObfuscationReason r = ClassifyToken(seg); r != ObfuscationReason::None) {
        return r;
    }

    // Check underscore-separated subtokens >= 6 chars (e.g. "Class_a7f3c9e1b2d4", "Field_KDJFHGTPLMN")
    if (seg.find('_') != std::string_view::npos) {
        size_t pos = 0;
        while (pos < seg.size()) {
            const size_t next = seg.find('_', pos);
            const std::string_view part = (next == std::string_view::npos)
                                              ? seg.substr(pos)
                                              : seg.substr(pos, next - pos);
            if (part.size() >= 6u) {
                if (const ObfuscationReason r = ClassifyToken(part); r != ObfuscationReason::None) {
                    return r;
                }
            }
            if (next == std::string_view::npos) break;
            pos = next + 1u;
        }
    }

    return ObfuscationReason::None;
}

[[nodiscard]] bool IsDelegateClass(Class cls) noexcept {
    if (!cls.Valid()) return false;
    SX_TRY {
        const Class delegateCls = Class::WellKnown::Delegate();
        if (delegateCls.Valid() && (cls == delegateCls || cls.IsSubclassOf(delegateCls))) {
            return true;
        }
    } SX_CATCH_ALL {
    }

    Class cur = cls;
    for (int depth = 0; depth < 32 && cur.Valid(); ++depth) {
        const std::string_view n = cur.Name();
        if ((n == "Delegate" || n == "MulticastDelegate") && cur.Namespace() == "System") {
            return true;
        }
        const Class p = cur.Parent();
        if (!p.Valid() || p == cur) break;
        cur = p;
    }
    return false;
}

} // namespace

// =============================================================================
// NameClassifier Public API
// =============================================================================

ObfuscationReason NameClassifier::Classify(std::string_view name) noexcept {
    if (name.empty()) {
        return ObfuscationReason::None;
    }

    if (InvokeCustomClassifier(name)) {
        return ObfuscationReason::UserRule;
    }

    // 1. Non-ASCII / control characters (fast byte scan, zero allocs)
    for (char ch : name) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20u || c >= 0x7Fu) {
            return ObfuscationReason::NonAscii;
        }
    }

    // Special-case exact constructor names before splitting on '.'
    if (name == ".ctor" || name == ".cctor") {
        return ObfuscationReason::None;
    }

    // Split on '.', '/', '+' for full/nested names without allocating
    size_t pos = 0;
    while (pos < name.size()) {
        const size_t next = name.find_first_of("./+", pos);
        const std::string_view seg = (next == std::string_view::npos)
                                         ? name.substr(pos)
                                         : name.substr(pos, next - pos);
        if (!seg.empty()) {
            if (const ObfuscationReason r = ClassifySegment(seg); r != ObfuscationReason::None) {
                return r;
            }
        }
        if (next == std::string_view::npos) break;
        pos = next + 1u;
    }

    return ObfuscationReason::None;
}

bool NameClassifier::IsLikelyObfuscated(std::string_view name) noexcept {
    return Classify(name) != ObfuscationReason::None;
}

void NameClassifier::SetCustomClassifier(CustomNameClassifier fn, void* userData) noexcept {
    SX_TRY {
        EnsureClassifierShutdownHook();
    } SX_CATCH_ALL {
    }
    std::lock_guard lock(g_customClassifierMutex);
    g_customClassifierFn   = fn;
    g_customClassifierData = fn ? userData : nullptr;
    g_hasCustomClassifier.store(fn != nullptr, std::memory_order_release);
}

void NameClassifier::ClearCustomClassifier() noexcept {
    std::lock_guard lock(g_customClassifierMutex);
    g_customClassifierFn   = nullptr;
    g_customClassifierData = nullptr;
    g_hasCustomClassifier.store(false, std::memory_order_release);
}

std::string_view NameClassifier::SemanticObfTag(Class cls) noexcept {
    if (!cls.Valid()) return {};
    if (cls.IsEnum()) return "OBF_ENUM";
    if (IsDelegateClass(cls)) return "OBF_DELEGATE";
    if (cls.IsInterface()) return "OBF_IFACE";
    if (cls.IsValueType()) return "OBF_STRUCT";
    return "OBF_CLASS";
}

bool IsLikelyObfuscated(std::string_view name) noexcept {
    return NameClassifier::IsLikelyObfuscated(name);
}

std::string_view SemanticObfTag(Class cls) noexcept {
    return NameClassifier::SemanticObfTag(cls);
}

} // namespace Sx
