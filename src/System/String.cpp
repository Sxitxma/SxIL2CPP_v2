#include "../../include/SxIL2CPP/System/String.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"

#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>

namespace Sx::System {

namespace {

constexpr size_t kMaxInternEntries = 4096;

struct StringViewHash {
    using is_transparent = void;

    size_t operator()(std::string_view sv) const noexcept {
        return std::hash<std::string_view>{}(sv);
    }
    size_t operator()(const std::string& s) const noexcept {
        return std::hash<std::string_view>{}(s);
    }
    size_t operator()(const char* s) const noexcept {
        return std::hash<std::string_view>{}(s ? std::string_view(s) : std::string_view{});
    }
};

struct InternCacheState {
    std::shared_mutex mutex;
    std::unordered_map<std::string, Sx::GcRoot<Il2CppString>, StringViewHash, std::equal_to<>> map;
    std::deque<std::string> fifoOrder;
    bool shutdownHookRegistered = false;
};

InternCacheState& GetInternCache() {
    static InternCacheState state;
    return state;
}

void ClearInternCache() {
    auto& cache = GetInternCache();
    std::unique_lock lock(cache.mutex);
    cache.map.clear();
    cache.fifoOrder.clear();
}

// Encodes a single Unicode code point into 1..4 UTF-8 bytes without allocating.
[[nodiscard]] size_t EncodeUtf8CodePoint(uint32_t cp, uint8_t out[4]) noexcept {
    if (cp <= 0x7Fu) {
        out[0] = static_cast<uint8_t>(cp);
        return 1u;
    }
    if (cp <= 0x7FFu) {
        out[0] = static_cast<uint8_t>(0xC0u | (cp >> 6));
        out[1] = static_cast<uint8_t>(0x80u | (cp & 0x3Fu));
        return 2u;
    }
    if (cp <= 0xFFFFu) {
        out[0] = static_cast<uint8_t>(0xE0u | (cp >> 12));
        out[1] = static_cast<uint8_t>(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = static_cast<uint8_t>(0x80u | (cp & 0x3Fu));
        return 3u;
    }
    if (cp <= 0x10FFFFu) {
        out[0] = static_cast<uint8_t>(0xF0u | (cp >> 18));
        out[1] = static_cast<uint8_t>(0x80u | ((cp >> 12) & 0x3Fu));
        out[2] = static_cast<uint8_t>(0x80u | ((cp >> 6) & 0x3Fu));
        out[3] = static_cast<uint8_t>(0x80u | (cp & 0x3Fu));
        return 4u;
    }
    // Replacement character U+FFFD
    out[0] = 0xEFu;
    out[1] = 0xBFu;
    out[2] = 0xBDu;
    return 3u;
}

// Decodes the next code point from a UTF-16 view, combining valid surrogate pairs
// and advancing `index` past the consumed code unit(s).
[[nodiscard]] uint32_t DecodeNextUtf16(std::u16string_view view, size_t& index) noexcept {
    const uint32_t unit = static_cast<uint32_t>(view[index++]);
    if (unit >= 0xD800u && unit <= 0xDBFFu && index < view.size()) {
        const uint32_t low = static_cast<uint32_t>(view[index]);
        if (low >= 0xDC00u && low <= 0xDFFFu) {
            ++index;
            return 0x10000u + (((unit - 0xD800u) << 10) | (low - 0xDC00u));
        }
    }
    return unit;
}

} // namespace

int32_t String::Length() const noexcept {
    if (!raw_) return 0;
    const Exports& ex = GetExports();
    if (ex.il2cpp_string_length) {
        const int32_t len = ex.il2cpp_string_length(raw_);
        return len > 0 ? len : 0;
    }
    const auto& layout = Layout();
    const auto* base = reinterpret_cast<const uint8_t*>(raw_);
    int32_t len = 0;
    std::memcpy(&len, base + layout.stringLengthOffset, sizeof(int32_t));
    return len > 0 ? len : 0;
}

const Il2CppChar* String::Chars() const noexcept {
    if (!raw_) return nullptr;
    const Exports& ex = GetExports();
    if (ex.il2cpp_string_chars) {
        return ex.il2cpp_string_chars(raw_);
    }
    const auto& layout = Layout();
    const auto* base = reinterpret_cast<const uint8_t*>(raw_);
    return reinterpret_cast<const Il2CppChar*>(base + layout.stringCharsOffset);
}

std::u16string_view String::ViewUtf16() const noexcept {
    const int32_t len = Length();
    const Il2CppChar* chars = Chars();
    if (!chars || len <= 0) return {};
    return std::u16string_view(chars, static_cast<size_t>(len));
}

std::string String::ToUtf8() const {
    const std::u16string_view view = ViewUtf16();
    if (view.empty()) return {};

    std::string out;
    out.reserve(view.size());

    size_t i = 0u;
    uint8_t encoded[4];
    while (i < view.size()) {
        const uint32_t cp   = DecodeNextUtf16(view, i);
        const size_t   need = EncodeUtf8CodePoint(cp, encoded);
        out.append(reinterpret_cast<const char*>(encoded), need);
    }
    return out;
}

size_t String::ToUtf8Impl(std::span<char> outBuf, bool* outTruncated) const noexcept {
    if (outTruncated) {
        *outTruncated = false;
    }

    const std::u16string_view view = ViewUtf16();
    if (outBuf.empty() || !outBuf.data()) {
        if (outTruncated && !view.empty()) {
            *outTruncated = true;
        }
        return 0u;
    }

    if (view.empty()) {
        outBuf[0] = '\0';
        return 0u;
    }

    const size_t maxBytes = outBuf.size() - 1u;
    size_t       written  = 0u;
    size_t       i        = 0u;
    uint8_t      encoded[4];

    while (i < view.size()) {
        const uint32_t cp   = DecodeNextUtf16(view, i);
        const size_t   need = EncodeUtf8CodePoint(cp, encoded);
        if (written + need > maxBytes) {
            if (outTruncated) {
                *outTruncated = true;
            }
            break;
        }
        std::memcpy(outBuf.data() + written, encoded, need);
        written += need;
    }

    outBuf[written] = '\0';
    return written;
}

size_t String::ToUtf8(std::span<char> outBuf) const noexcept {
    return ToUtf8Impl(outBuf, nullptr);
}

SmallCStr<128> String::ToSmallUtf8() const noexcept {
    return ToSmallUtf8<128>();
}

bool String::operator==(const String& other) const noexcept {
    if (raw_ == other.raw_) return true;
    if (!raw_ || !other.raw_) return false;
    const int32_t lenA = Length();
    const int32_t lenB = other.Length();
    if (lenA != lenB) return false;
    if (lenA == 0) return true;
    const Il2CppChar* a = Chars();
    const Il2CppChar* b = other.Chars();
    if (!a || !b) return false;
    return std::memcmp(a, b, static_cast<size_t>(lenA) * sizeof(Il2CppChar)) == 0;
}

bool String::Equals(std::string_view utf8) const noexcept {
    if (!raw_) return false;

    const std::u16string_view view = ViewUtf16();
    if (view.empty()) {
        return utf8.empty();
    }

    // Every UTF-16 code unit produces at least 1 UTF-8 byte (surrogate pair: 2 units -> 4 bytes).
    const size_t ulen = view.size();
    const size_t blen = utf8.size();
    if (blen < ulen) {
        return false;
    }

    size_t ui = 0u;
    size_t bi = 0u;
    uint8_t expected[4];

    while (ui < ulen && bi < blen) {
        const uint32_t unit = static_cast<uint32_t>(view[ui]);
        if (unit < 0x80u) {
            if (static_cast<uint8_t>(utf8[bi]) != unit) {
                return false;
            }
            ++ui;
            ++bi;
            continue;
        }

        const uint32_t cp   = DecodeNextUtf16(view, ui);
        const size_t   need = EncodeUtf8CodePoint(cp, expected);
        if (blen - bi < need) {
            return false;
        }
        for (size_t k = 0u; k < need; ++k) {
            if (static_cast<uint8_t>(utf8[bi + k]) != expected[k]) {
                return false;
            }
        }
        bi += need;
    }

    return ui == ulen && bi == blen;
}

String String::NewTemp(std::string_view utf8) noexcept {
    const Exports& ex = GetExports();
    if (!ex.il2cpp_string_new_len) return {};
    const char* ptr = utf8.data() ? utf8.data() : "";
    return String(ex.il2cpp_string_new_len(ptr, static_cast<uint32_t>(utf8.size())));
}

String String::NewTempUtf16(std::u16string_view utf16) noexcept {
    const Exports& ex = GetExports();
    if (!ex.il2cpp_string_new_utf16) return {};
    static constexpr Il2CppChar kEmpty[1] = {u'\0'};
    const Il2CppChar* ptr = utf16.data() ? utf16.data() : kEmpty;
    return String(ex.il2cpp_string_new_utf16(ptr, static_cast<int32_t>(utf16.size())));
}

Sx::GcRoot<Il2CppString> String::NewPinned(std::string_view utf8) noexcept {
    String temp = NewTemp(utf8);
    return Sx::GcRoot<Il2CppString>(temp.Raw());
}

String String::Intern(std::string_view utf8) {
    auto& cache = GetInternCache();

    // Fast path: C++20 transparent lookup (zero temporary std::string allocation on hit)
    {
        std::shared_lock lock(cache.mutex);
        auto it = cache.map.find(utf8);
        if (it != cache.map.end()) {
            if (Il2CppString* s = it->second.Get()) {
                return String(s);
            }
        }
    }

    // Allocate outside any lock so IL2CPP GC/runtime never contends with cache lock
    Sx::GcRoot<Il2CppString> pinned = NewPinned(utf8);
    Il2CppString* rawStr = pinned.Get();
    if (!rawStr) return {};

    std::unique_lock lock(cache.mutex);
    if (!cache.shutdownHookRegistered) {
        RegisterShutdownHook(&ClearInternCache);
        cache.shutdownHookRegistered = true;
    }

    auto existing = cache.map.find(utf8);
    if (existing != cache.map.end()) {
        if (Il2CppString* s = existing->second.Get()) {
            return String(s);
        }
        existing->second = std::move(pinned);
        return String(rawStr);
    }

    // Enforce bounded cache size via FIFO eviction
    while (cache.map.size() >= kMaxInternEntries && !cache.fifoOrder.empty()) {
        cache.map.erase(cache.fifoOrder.front());
        cache.fifoOrder.pop_front();
    }

    std::string key(utf8);
    cache.fifoOrder.push_back(key);
    cache.map.emplace(std::move(key), std::move(pinned));
    return String(rawStr);
}

} // namespace Sx::System
