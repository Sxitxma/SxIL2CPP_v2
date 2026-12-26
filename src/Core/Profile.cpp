#include "../../include/SxIL2CPP/Core/Profile.hpp"

#if defined(SX_ENABLE_PROFILES) && SX_ENABLE_PROFILES

#include "../../include/SxIL2CPP/Core/Bindings.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Platform/DynLib.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#if SX_PLATFORM_WINDOWS
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <Windows.h>
#endif

namespace Sx::Detail {

struct ProfileBindingAccess {
    static const auto& Entries(const BindingSet& set) noexcept {
        return set.entries_;
    }

    static auto& Entries(BindingSet& set) noexcept {
        return set.entries_;
    }

    static Il2CppClass* GetOrResolveClass(const BoundClass& b) noexcept {
        const uint8_t st = b.state_.load(std::memory_order_acquire);
        if (st == static_cast<uint8_t>(BindState::Resolved)) {
            return b.cached_.load(std::memory_order_relaxed);
        }
        if (st == static_cast<uint8_t>(BindState::Failed)) {
            return nullptr;
        }
        return b.Raw();
    }

    static FieldInfo* GetOrResolveField(const BoundFieldBase& b) noexcept {
        const uint8_t st = b.state_.load(std::memory_order_acquire);
        if (st == static_cast<uint8_t>(BindState::Resolved)) {
            return b.field_.load(std::memory_order_relaxed);
        }
        if (st == static_cast<uint8_t>(BindState::Failed)) {
            return nullptr;
        }
        return b.Raw();
    }

    static const MethodInfo* GetOrResolveMethod(const BoundMethodBase& b) noexcept {
        const uint8_t st = b.state_.load(std::memory_order_acquire);
        if (st == static_cast<uint8_t>(BindState::Resolved)) {
            return b.method_.load(std::memory_order_relaxed);
        }
        if (st == static_cast<uint8_t>(BindState::Failed)) {
            return nullptr;
        }
        return b.Raw();
    }

    static void SeedClass(BoundClass& b, Il2CppClass* cls) noexcept {
        b.SeedResolved(cls);
    }

    static void SeedField(BoundFieldBase& b, FieldInfo* field, size_t offset, bool isStatic) noexcept {
        b.SeedResolved(field, offset, isStatic);
    }

    static void SeedMethod(BoundMethodBase& b, const MethodInfo* method) noexcept {
        b.SeedResolved(method);
    }
};

} // namespace Sx::Detail

namespace Sx::Profile {

namespace {

constexpr size_t kMaxProfileJsonBytes = 8u * 1024u * 1024u; // 8 MiB safety cap
constexpr int    kMaxJsonDepth        = 64;

// =============================================================================
// Internal Shutdown-Registered State (Image Cache Reset on Sx::Shutdown())
// =============================================================================
struct ProfileRuntimeState {
    std::mutex mutex;
    uint64_t   loadsCount = 0;
};

ProfileRuntimeState& GetProfileState() noexcept {
    static ProfileRuntimeState state;
    return state;
}

std::once_flag g_profileShutdownOnce;

void OnProfileShutdown() {
    auto& st = GetProfileState();
    std::lock_guard lock(st.mutex);
    st.loadsCount = 0;
}

void EnsureShutdownHookRegistered() noexcept {
    std::call_once(g_profileShutdownOnce, []() {
        RegisterShutdownHook(&OnProfileShutdown);
    });
}

// =============================================================================
// Zero-External-Dep Minimal JSON Reader & Writer
// =============================================================================
struct JsonValue {
    enum class Kind : uint8_t {
        Null = 0,
        Bool,
        Int,
        Uint,
        Double,
        String,
        Array,
        Object,
    };

    Kind                                         kind = Kind::Null;
    bool                                         boolVal = false;
    int64_t                                      intVal = 0;
    uint64_t                                     uintVal = 0;
    double                                       doubleVal = 0.0;
    std::string                                  strVal;
    std::vector<JsonValue>                       arrVal;
    std::vector<std::pair<std::string, JsonValue>> objVal;

    [[nodiscard]] bool IsNull()   const noexcept { return kind == Kind::Null; }
    [[nodiscard]] bool IsBool()   const noexcept { return kind == Kind::Bool; }
    [[nodiscard]] bool IsNumber() const noexcept { return kind == Kind::Int || kind == Kind::Uint || kind == Kind::Double; }
    [[nodiscard]] bool IsString() const noexcept { return kind == Kind::String; }
    [[nodiscard]] bool IsArray()  const noexcept { return kind == Kind::Array; }
    [[nodiscard]] bool IsObject() const noexcept { return kind == Kind::Object; }

    [[nodiscard]] const JsonValue* Find(std::string_view key) const noexcept {
        if (kind != Kind::Object) return nullptr;
        for (const auto& kv : objVal) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }

    [[nodiscard]] bool TryGetString(std::string_view key, std::string& out) const {
        const JsonValue* v = Find(key);
        if (!v || !v->IsString()) return false;
        out = v->strVal;
        return true;
    }

    [[nodiscard]] bool TryGetBool(std::string_view key, bool& out) const noexcept {
        const JsonValue* v = Find(key);
        if (!v || !v->IsBool()) return false;
        out = v->boolVal;
        return true;
    }

    [[nodiscard]] bool TryGetUint64(std::string_view key, uint64_t& out) const noexcept {
        const JsonValue* v = Find(key);
        if (!v) return false;
        if (v->kind == Kind::Uint) {
            out = v->uintVal;
            return true;
        }
        if (v->kind == Kind::Int && v->intVal >= 0) {
            out = static_cast<uint64_t>(v->intVal);
            return true;
        }
        if (v->kind == Kind::String && !v->strVal.empty()) {
            std::string_view sv(v->strVal);
            int base = 10;
            if (sv.size() > 2u && sv[0] == '0' && (sv[1] == 'x' || sv[1] == 'X')) {
                sv.remove_prefix(2u);
                base = 16;
            }
            if (sv.empty()) return false;
            uint64_t parsed = 0;
            const auto res = std::from_chars(sv.data(), sv.data() + sv.size(), parsed, base);
            if (res.ec == std::errc{} && res.ptr == sv.data() + sv.size()) {
                out = parsed;
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool TryGetInt64(std::string_view key, int64_t& out) const noexcept {
        const JsonValue* v = Find(key);
        if (!v) return false;
        if (v->kind == Kind::Int) {
            out = v->intVal;
            return true;
        }
        if (v->kind == Kind::Uint && v->uintVal <= static_cast<uint64_t>((std::numeric_limits<int64_t>::max)())) {
            out = static_cast<int64_t>(v->uintVal);
            return true;
        }
        return false;
    }
};

void AppendUtf8CodePoint(std::string& out, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

class JsonParser {
public:
    explicit JsonParser(std::string_view input) noexcept : src_(input) {}

    bool Parse(JsonValue& out, std::string& outError) {
        if (src_.size() > kMaxProfileJsonBytes) {
            outError = "JSON payload exceeds maximum allowed size";
            return false;
        }
        SkipWs();
        if (!ParseValue(out, 0, outError)) {
            return false;
        }
        SkipWs();
        if (pos_ != src_.size()) {
            outError = "Trailing unexpected characters after JSON document";
            return false;
        }
        return true;
    }

private:
    void SkipWs() noexcept {
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool ParseHex4(uint32_t& out) noexcept {
        if (pos_ + 4u > src_.size()) return false;
        uint32_t val = 0;
        for (size_t i = 0; i < 4u; ++i) {
            const char c = src_[pos_++];
            val <<= 4u;
            if (c >= '0' && c <= '9')      val |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(10 + (c - 'a'));
            else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(10 + (c - 'A'));
            else return false;
        }
        out = val;
        return true;
    }

    bool ParseString(std::string& out, std::string& err) {
        if (pos_ >= src_.size() || src_[pos_] != '"') {
            err = "Expected '\"'";
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            const char c = src_[pos_++];
            if (c == '"') {
                return true;
            }
            if (static_cast<unsigned char>(c) < 0x20u) {
                err = "Unescaped control character in JSON string";
                return false;
            }
            if (c == '\\') {
                if (pos_ >= src_.size()) {
                    err = "Unterminated escape sequence in JSON string";
                    return false;
                }
                const char esc = src_[pos_++];
                switch (esc) {
                    case '"':  out.push_back('"');  break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/');  break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        uint32_t u1 = 0;
                        if (!ParseHex4(u1)) {
                            err = "Invalid \\uXXXX escape";
                            return false;
                        }
                        if (u1 >= 0xD800u && u1 <= 0xDBFFu) {
                            if (pos_ + 2u <= src_.size() && src_[pos_] == '\\' && src_[pos_ + 1u] == 'u') {
                                pos_ += 2u;
                                uint32_t u2 = 0;
                                if (!ParseHex4(u2) || u2 < 0xDC00u || u2 > 0xDFFFu) {
                                    err = "Invalid UTF-16 surrogate pair in JSON string";
                                    return false;
                                }
                                const uint32_t cp = 0x10000u + (((u1 - 0xD800u) << 10u) | (u2 - 0xDC00u));
                                AppendUtf8CodePoint(out, cp);
                            } else {
                                err = "Unpaired high surrogate in JSON string";
                                return false;
                            }
                        } else if (u1 >= 0xDC00u && u1 <= 0xDFFFu) {
                            err = "Unpaired low surrogate in JSON string";
                            return false;
                        } else {
                            AppendUtf8CodePoint(out, u1);
                        }
                        break;
                    }
                    default:
                        err = "Invalid escape character in JSON string";
                        return false;
                }
            } else {
                out.push_back(c);
            }
        }
        err = "Unterminated JSON string";
        return false;
    }

    bool ParseNumber(JsonValue& out, std::string& err) {
        const size_t start = pos_;
        bool isNeg = false;
        if (pos_ < src_.size() && src_[pos_] == '-') {
            isNeg = true;
            ++pos_;
        }
        if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
            err = "Invalid JSON number";
            return false;
        }
        if (src_[pos_] == '0') {
            ++pos_;
        } else {
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                ++pos_;
            }
        }
        bool isFloat = false;
        if (pos_ < src_.size() && src_[pos_] == '.') {
            isFloat = true;
            ++pos_;
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                err = "Invalid fractional JSON number";
                return false;
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                ++pos_;
            }
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            isFloat = true;
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) {
                ++pos_;
            }
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                err = "Invalid exponent in JSON number";
                return false;
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                ++pos_;
            }
        }

        const std::string_view token = src_.substr(start, pos_ - start);
        if (!isFloat) {
            if (isNeg) {
                int64_t iv = 0;
                const auto r = std::from_chars(token.data(), token.data() + token.size(), iv);
                if (r.ec == std::errc{} && r.ptr == token.data() + token.size()) {
                    out.kind   = JsonValue::Kind::Int;
                    out.intVal = iv;
                    return true;
                }
            } else {
                uint64_t uv = 0;
                const auto r = std::from_chars(token.data(), token.data() + token.size(), uv);
                if (r.ec == std::errc{} && r.ptr == token.data() + token.size()) {
                    out.kind    = JsonValue::Kind::Uint;
                    out.uintVal = uv;
                    return true;
                }
            }
        }

        std::string tmp(token);
        char* endPtr = nullptr;
        const double dv = std::strtod(tmp.c_str(), &endPtr);
        if (!endPtr || static_cast<size_t>(endPtr - tmp.c_str()) != tmp.size() || !std::isfinite(dv)) {
            err = "JSON number out of range";
            return false;
        }
        out.kind      = JsonValue::Kind::Double;
        out.doubleVal = dv;
        return true;
    }

    bool ParseValue(JsonValue& out, int depth, std::string& err) {
        if (depth > kMaxJsonDepth) {
            err = "JSON nesting depth exceeded";
            return false;
        }
        SkipWs();
        if (pos_ >= src_.size()) {
            err = "Unexpected end of JSON input";
            return false;
        }

        const char c = src_[pos_];
        if (c == '"') {
            out.kind = JsonValue::Kind::String;
            return ParseString(out.strVal, err);
        }
        if (c == '{') {
            ++pos_;
            out.kind = JsonValue::Kind::Object;
            out.objVal.clear();
            SkipWs();
            if (pos_ < src_.size() && src_[pos_] == '}') {
                ++pos_;
                return true;
            }
            while (pos_ < src_.size()) {
                SkipWs();
                std::string key;
                if (!ParseString(key, err)) return false;
                SkipWs();
                if (pos_ >= src_.size() || src_[pos_] != ':') {
                    err = "Expected ':' in JSON object";
                    return false;
                }
                ++pos_;
                JsonValue val;
                if (!ParseValue(val, depth + 1, err)) return false;
                out.objVal.emplace_back(std::move(key), std::move(val));
                SkipWs();
                if (pos_ < src_.size() && src_[pos_] == ',') {
                    ++pos_;
                    continue;
                }
                if (pos_ < src_.size() && src_[pos_] == '}') {
                    ++pos_;
                    return true;
                }
                err = "Expected ',' or '}' in JSON object";
                return false;
            }
            err = "Unterminated JSON object";
            return false;
        }
        if (c == '[') {
            ++pos_;
            out.kind = JsonValue::Kind::Array;
            out.arrVal.clear();
            SkipWs();
            if (pos_ < src_.size() && src_[pos_] == ']') {
                ++pos_;
                return true;
            }
            while (pos_ < src_.size()) {
                JsonValue elem;
                if (!ParseValue(elem, depth + 1, err)) return false;
                out.arrVal.push_back(std::move(elem));
                SkipWs();
                if (pos_ < src_.size() && src_[pos_] == ',') {
                    ++pos_;
                    continue;
                }
                if (pos_ < src_.size() && src_[pos_] == ']') {
                    ++pos_;
                    return true;
                }
                err = "Expected ',' or ']' in JSON array";
                return false;
            }
            err = "Unterminated JSON array";
            return false;
        }
        if (src_.substr(pos_, 4u) == "true") {
            pos_ += 4u;
            out.kind    = JsonValue::Kind::Bool;
            out.boolVal = true;
            return true;
        }
        if (src_.substr(pos_, 5u) == "false") {
            pos_ += 5u;
            out.kind    = JsonValue::Kind::Bool;
            out.boolVal = false;
            return true;
        }
        if (src_.substr(pos_, 4u) == "null") {
            pos_ += 4u;
            out.kind = JsonValue::Kind::Null;
            return true;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return ParseNumber(out, err);
        }

        err = "Unexpected token in JSON input";
        return false;
    }

    std::string_view src_;
    size_t           pos_ = 0;
};

void AppendJsonEscaped(std::string& out, std::string_view s) {
    out.push_back('"');
    for (unsigned char ch : s) {
        switch (ch) {
            case '"':  out.append("\\\""); break;
            case '\\': out.append("\\\\"); break;
            case '\b': out.append("\\b");  break;
            case '\f': out.append("\\f");  break;
            case '\n': out.append("\\n");  break;
            case '\r': out.append("\\r");  break;
            case '\t': out.append("\\t");  break;
            default:
                if (ch < 0x20u) {
                    char buf[8]{};
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(ch));
                    out.append(buf);
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
}

void AppendHex64(std::string& out, uint64_t val) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "\"0x%" PRIx64 "\"", val);
    out.append(buf);
}

// =============================================================================
// String / Metadata / IL2CPP Lookup Helpers
// =============================================================================
std::string ToLowerAscii(std::string_view sv) {
    std::string res;
    res.reserve(sv.size());
    for (unsigned char c : sv) {
        res.push_back(static_cast<char>(std::tolower(c)));
    }
    return res;
}

bool EndsWithIgnoreCase(std::string_view sv, std::string_view suffix) noexcept {
    if (sv.size() < suffix.size()) return false;
    const size_t off = sv.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(sv[off + i])) !=
            std::tolower(static_cast<unsigned char>(suffix[i]))) {
            return false;
        }
    }
    return true;
}

bool EqualsIgnoreCase(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool ParseTypeEnumName(std::string_view name, TypeEnum& out) noexcept {
    if (EqualsIgnoreCase(name, "Void"))        { out = TypeEnum::Void;        return true; }
    if (EqualsIgnoreCase(name, "Boolean") || EqualsIgnoreCase(name, "Bool")) { out = TypeEnum::Boolean; return true; }
    if (EqualsIgnoreCase(name, "Char"))        { out = TypeEnum::Char;        return true; }
    if (EqualsIgnoreCase(name, "I1") || EqualsIgnoreCase(name, "SByte"))  { out = TypeEnum::I1; return true; }
    if (EqualsIgnoreCase(name, "U1") || EqualsIgnoreCase(name, "Byte"))   { out = TypeEnum::U1; return true; }
    if (EqualsIgnoreCase(name, "I2") || EqualsIgnoreCase(name, "Int16"))  { out = TypeEnum::I2; return true; }
    if (EqualsIgnoreCase(name, "U2") || EqualsIgnoreCase(name, "UInt16")) { out = TypeEnum::U2; return true; }
    if (EqualsIgnoreCase(name, "I4") || EqualsIgnoreCase(name, "Int32"))  { out = TypeEnum::I4; return true; }
    if (EqualsIgnoreCase(name, "U4") || EqualsIgnoreCase(name, "UInt32")) { out = TypeEnum::U4; return true; }
    if (EqualsIgnoreCase(name, "I8") || EqualsIgnoreCase(name, "Int64"))  { out = TypeEnum::I8; return true; }
    if (EqualsIgnoreCase(name, "U8") || EqualsIgnoreCase(name, "UInt64")) { out = TypeEnum::U8; return true; }
    if (EqualsIgnoreCase(name, "R4") || EqualsIgnoreCase(name, "Single") || EqualsIgnoreCase(name, "Float")) { out = TypeEnum::R4; return true; }
    if (EqualsIgnoreCase(name, "R8") || EqualsIgnoreCase(name, "Double")) { out = TypeEnum::R8; return true; }
    if (EqualsIgnoreCase(name, "String"))      { out = TypeEnum::String;      return true; }
    if (EqualsIgnoreCase(name, "Ptr"))         { out = TypeEnum::Ptr;         return true; }
    if (EqualsIgnoreCase(name, "ByRef"))       { out = TypeEnum::ByRef;       return true; }
    if (EqualsIgnoreCase(name, "ValueType"))   { out = TypeEnum::ValueType;   return true; }
    if (EqualsIgnoreCase(name, "Class"))       { out = TypeEnum::Class;       return true; }
    if (EqualsIgnoreCase(name, "Array"))       { out = TypeEnum::Array;       return true; }
    if (EqualsIgnoreCase(name, "GenericInst")) { out = TypeEnum::GenericInst; return true; }
    if (EqualsIgnoreCase(name, "I") || EqualsIgnoreCase(name, "IntPtr"))  { out = TypeEnum::I; return true; }
    if (EqualsIgnoreCase(name, "U") || EqualsIgnoreCase(name, "UIntPtr")) { out = TypeEnum::U; return true; }
    if (EqualsIgnoreCase(name, "FnPtr"))       { out = TypeEnum::FnPtr;       return true; }
    if (EqualsIgnoreCase(name, "Object"))      { out = TypeEnum::Object;      return true; }
    if (EqualsIgnoreCase(name, "SzArray"))     { out = TypeEnum::SzArray;     return true; }
    if (EqualsIgnoreCase(name, "Enum"))        { out = TypeEnum::Enum;        return true; }
    return false;
}

struct ImageLookupCache {
    std::vector<const Il2CppImage*>                   allImages;
    std::unordered_map<std::string, const Il2CppImage*> byLowerName;

    void Build(const Exports& ex) {
        allImages.clear();
        byLowerName.clear();
        if (!ex.il2cpp_domain_get || !ex.il2cpp_domain_get_assemblies || !ex.il2cpp_assembly_get_image) {
            return;
        }
        Il2CppDomain* domain = ex.il2cpp_domain_get();
        if (!domain) return;
        size_t count = 0;
        const Il2CppAssembly** assemblies = ex.il2cpp_domain_get_assemblies(domain, &count);
        if (!assemblies || count == 0) return;

        allImages.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const Il2CppImage* img = ex.il2cpp_assembly_get_image(assemblies[i]);
            if (!img) continue;
            allImages.push_back(img);
            if (ex.il2cpp_image_get_name) {
                if (const char* nm = ex.il2cpp_image_get_name(img); nm && nm[0] != '\0') {
                    std::string lower = ToLowerAscii(nm);
                    byLowerName.emplace(lower, img);
                    if (EndsWithIgnoreCase(lower, ".dll") && lower.size() > 4u) {
                        byLowerName.emplace(lower.substr(0, lower.size() - 4u), img);
                    }
                }
            }
        }
    }

    [[nodiscard]] const Il2CppImage* FindImage(std::string_view name) const {
        if (name.empty()) return nullptr;
        const std::string key = ToLowerAscii(name);
        if (auto it = byLowerName.find(key); it != byLowerName.end()) {
            return it->second;
        }
        return nullptr;
    }
};

Il2CppClass* FindNestedSegment(const Exports& ex, Il2CppClass* outer, std::string_view seg) noexcept {
    if (!outer || seg.empty() || !ex.il2cpp_class_get_nested_types || !ex.il2cpp_class_get_name) {
        return nullptr;
    }
    void* iter = nullptr;
    while (Il2CppClass* nested = ex.il2cpp_class_get_nested_types(outer, &iter)) {
        const char* nm = ex.il2cpp_class_get_name(nested);
        if (nm && std::string_view(nm) == seg) {
            return nested;
        }
    }
    return nullptr;
}

Il2CppClass* ResolveNestedPath(const Exports& ex, Il2CppClass* outer, std::string_view path) noexcept {
    Il2CppClass* cur = outer;
    size_t pos = 0;
    while (cur && pos < path.size()) {
        const size_t sep = path.find_first_of("./+", pos);
        const std::string_view seg = (sep == std::string_view::npos)
            ? path.substr(pos)
            : path.substr(pos, sep - pos);
        cur = FindNestedSegment(ex, cur, seg);
        if (sep == std::string_view::npos) break;
        pos = sep + 1u;
    }
    return cur;
}

Il2CppClass* LookupClassInImage(const Exports& ex,
                                const Il2CppImage* img,
                                std::string_view ns,
                                std::string_view name,
                                std::string_view fullName) {
    if (!img || !ex.il2cpp_class_from_name) return nullptr;

    // 1. Direct (ns, name) fast path (handles declaring chains if fullName has nested separator)
    if (!name.empty() && fullName.find_first_of("/+") == std::string_view::npos) {
        std::string nsStr(ns);
        std::string nmStr(name);
        if (Il2CppClass* direct = ex.il2cpp_class_from_name(img, nsStr.c_str(), nmStr.c_str())) {
            return direct;
        }
    }

    // 2. FullName parsing (supports Namespace.Class and nested Outer/Inner, Outer+Inner, Ns.Outer.Inner)
    if (fullName.empty()) {
        return nullptr;
    }

    const size_t explicitNest = fullName.find_first_of("/+");
    if (explicitNest != std::string_view::npos) {
        const std::string_view outerPart = fullName.substr(0, explicitNest);
        const std::string_view innerPart = fullName.substr(explicitNest + 1u);
        Il2CppClass* outer = LookupClassInImage(ex, img, {}, {}, outerPart);
        return outer ? ResolveNestedPath(ex, outer, innerPart) : nullptr;
    }

    const size_t lastDot = fullName.rfind('.');
    if (lastDot == std::string_view::npos) {
        std::string nmStr(fullName);
        return ex.il2cpp_class_from_name(img, "", nmStr.c_str());
    }

    {
        std::string nsStr(fullName.substr(0, lastDot));
        std::string nmStr(fullName.substr(lastDot + 1u));
        if (Il2CppClass* direct = ex.il2cpp_class_from_name(img, nsStr.c_str(), nmStr.c_str())) {
            return direct;
        }
    }

    // Try dot-separated nested path
    size_t split = lastDot;
    while (split != std::string_view::npos) {
        const std::string_view prefix = fullName.substr(0, split);
        const std::string_view suffix = fullName.substr(split + 1u);
        const size_t prevDot = prefix.rfind('.');
        const std::string nsStr = (prevDot == std::string_view::npos) ? std::string{} : std::string(prefix.substr(0, prevDot));
        const std::string outerStr = (prevDot == std::string_view::npos) ? std::string(prefix) : std::string(prefix.substr(prevDot + 1u));
        if (Il2CppClass* outer = ex.il2cpp_class_from_name(img, nsStr.c_str(), outerStr.c_str())) {
            if (Il2CppClass* nested = ResolveNestedPath(ex, outer, suffix)) {
                return nested;
            }
        }
        split = prevDot;
    }

    return nullptr;
}

Il2CppClass* ResolveClassSpec(const Exports& ex,
                              const ImageLookupCache& imgCache,
                              std::string_view imageName,
                              std::string_view ns,
                              std::string_view name,
                              std::string_view fullName) {
    if (!imageName.empty()) {
        if (const Il2CppImage* img = imgCache.FindImage(imageName)) {
            if (Il2CppClass* cls = LookupClassInImage(ex, img, ns, name, fullName)) {
                return cls;
            }
        }
    }
    for (const Il2CppImage* img : imgCache.allImages) {
        if (Il2CppClass* cls = LookupClassInImage(ex, img, ns, name, fullName)) {
            return cls;
        }
    }
    return nullptr;
}

std::string FormatClassCanonicalFullName(const Exports& ex, Il2CppClass* cls) {
    if (!cls) return {};
    std::vector<Il2CppClass*> chain;
    for (Il2CppClass* cur = cls; cur != nullptr && chain.size() < 16u;
         cur = ex.il2cpp_class_get_declaring_type ? ex.il2cpp_class_get_declaring_type(cur) : nullptr) {
        chain.push_back(cur);
    }
    std::string out;
    Il2CppClass* outermost = chain.back();
    const char* ns = ex.il2cpp_class_get_namespace ? ex.il2cpp_class_get_namespace(outermost) : nullptr;
    if (ns && ns[0] != '\0') {
        out.append(ns);
        out.push_back('.');
    }
    for (size_t i = chain.size(); i > 0u; --i) {
        if (i < chain.size()) out.push_back('+');
        const char* nm = ex.il2cpp_class_get_name ? ex.il2cpp_class_get_name(chain[i - 1u]) : nullptr;
        if (nm) out.append(nm);
    }
    return out;
}

bool MethodIsStatic(const Exports& ex, const MethodInfo* m) noexcept {
    if (!m) return false;
    if (ex.il2cpp_method_is_instance) {
        return !ex.il2cpp_method_is_instance(m);
    }
    if (ex.il2cpp_method_get_flags) {
        return (ex.il2cpp_method_get_flags(m, nullptr) & MethodAttr::Static) != 0u;
    }
    return false;
}

uint64_t MethodRva(const MethodInfo* m) noexcept {
    if (!m) return 0u;
    const uintptr_t base = ModuleBase();
    if (base == 0u) return 0u;
    void* rawPtr = nullptr;
    std::memcpy(&rawPtr, m, sizeof(rawPtr));
    uintptr_t va = reinterpret_cast<uintptr_t>(SX_STRIP_PAC(rawPtr));
#if SX_ARCH_ARM32
    va &= ~uintptr_t(1u);
#endif
    if (va == 0u || va < base) return 0u;
    return static_cast<uint64_t>(va - base);
}

bool ValidateMethodAbi(const Exports& ex,
                       const MethodInfo* m,
                       ExpectedStatic expectedStatic,
                       bool hasJsonStatic,
                       bool jsonStatic,
                       size_t expectedArgCount,
                       Detail::CppTypeAbi returnAbi,
                       const std::vector<Detail::CppTypeAbi>& paramAbis,
                       std::string& outReason) {
    if (!m) {
        outReason = "null MethodInfo";
        return false;
    }

    const bool isStatic = MethodIsStatic(ex, m);
    if (hasJsonStatic && isStatic != jsonStatic) {
        outReason = isStatic
            ? "static flag mismatch (profile expects instance, metadata is static)"
            : "static flag mismatch (profile expects static, metadata is instance)";
        return false;
    }
    if (expectedStatic == ExpectedStatic::Static && !isStatic) {
        outReason = "static mismatch (BindingSet expects static method, metadata is instance)";
        return false;
    }
    if (expectedStatic == ExpectedStatic::Instance && isStatic) {
        outReason = "static mismatch (BindingSet expects instance method, metadata is static)";
        return false;
    }

    if (ex.il2cpp_method_get_param_count) {
        const uint32_t actualArgs = ex.il2cpp_method_get_param_count(m);
        if (static_cast<size_t>(actualArgs) != expectedArgCount) {
            char buf[128]{};
            std::snprintf(buf, sizeof(buf),
                          "param count mismatch (BindingSet expects %zu, metadata has %u)",
                          expectedArgCount, actualArgs);
            outReason = buf;
            return false;
        }
    }

    if (ex.il2cpp_method_get_return_type) {
        const Il2CppType* retType = ex.il2cpp_method_get_return_type(m);
        if (!Detail::BindingVerifyTypeAbi(returnAbi, retType, "return type", outReason)) {
            return false;
        }
    }

    if (ex.il2cpp_method_get_param) {
        for (size_t i = 0; i < paramAbis.size(); ++i) {
            const Il2CppType* pType = ex.il2cpp_method_get_param(m, static_cast<uint32_t>(i));
            char pCtx[32]{};
            std::snprintf(pCtx, sizeof(pCtx), "param[%zu]", i);
            if (!Detail::BindingVerifyTypeAbi(paramAbis[i], pType, pCtx, outReason)) {
                return false;
            }
        }
    }

    return true;
}

#if SX_PLATFORM_WINDOWS
bool Utf8ToWidePath(std::string_view utf8, std::wstring& outWide) {
    outWide.clear();
    if (utf8.empty()) return false;
    if (utf8.size() > static_cast<size_t>((std::numeric_limits<int>::max)())) return false;

    int needed = ::MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (needed <= 0) {
        flags  = 0;
        needed = ::MultiByteToWideChar(
            CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    }
    if (needed <= 0) return false;

    outWide.resize(static_cast<size_t>(needed));
    const int written = ::MultiByteToWideChar(
        CP_UTF8, flags, utf8.data(), static_cast<int>(utf8.size()), outWide.data(), needed);
    return written == needed;
}
#endif

std::FILE* OpenFileSafe(std::string_view path, const char* mode) noexcept {
    if (path.empty() || !mode) return nullptr;
#if SX_PLATFORM_WINDOWS
    std::wstring wpath;
    std::wstring wmode;
    if (!Utf8ToWidePath(path, wpath) || !Utf8ToWidePath(mode, wmode)) {
        return nullptr;
    }
    std::FILE* fp = nullptr;
    if (_wfopen_s(&fp, wpath.c_str(), wmode.c_str()) != 0) {
        return nullptr;
    }
    return fp;
#else
    std::string pathStr(path);
    return std::fopen(pathStr.c_str(), mode);
#endif
}

bool ReadFileToString(std::string_view filePath, std::string& outText, std::string& outError) {
    if (filePath.empty()) {
        outError = "Empty file path";
        return false;
    }
    std::FILE* fp = OpenFileSafe(filePath, "rb");
    if (!fp) {
        outError = "Failed to open file: " + std::string(filePath);
        return false;
    }

    std::string buf;
    char chunk[4096];
    for (;;) {
        const size_t n = std::fread(chunk, 1, sizeof(chunk), fp);
        if (n > 0) {
            if (buf.size() + n > kMaxProfileJsonBytes) {
                std::fclose(fp);
                outError = "Profile file exceeds maximum allowed size";
                return false;
            }
            buf.append(chunk, n);
        }
        if (n < sizeof(chunk)) {
            if (std::ferror(fp)) {
                std::fclose(fp);
                outError = "I/O read error while reading file: " + std::string(filePath);
                return false;
            }
            break;
        }
    }
    std::fclose(fp);
    outText = std::move(buf);
    return true;
}

bool WriteStringAtomic(std::string_view filePath, std::string_view content) {
    if (filePath.empty()) return false;

    static std::atomic<uint64_t> s_tmpSeq{0u};
    const uint64_t               seq = s_tmpSeq.fetch_add(1u, std::memory_order_relaxed) + 1u;
    const uint64_t               tid = Platform::CurrentThreadId();

    char suffix[64]{};
    std::snprintf(suffix, sizeof(suffix), ".%" PRIx64 ".%" PRIx64 ".tmp", tid, seq);

    std::string targetPath(filePath);
    std::string tmpPath = targetPath + suffix;

    std::lock_guard fileLock(GetProfileState().mutex);

    std::FILE* fp = OpenFileSafe(tmpPath, "wb");
    if (!fp) {
        // Fallback: direct write if sibling temp file cannot be created
        fp = OpenFileSafe(targetPath, "wb");
        if (!fp) return false;
        const size_t written = content.empty() ? 0u : std::fwrite(content.data(), 1, content.size(), fp);
        const bool   ok      = (written == content.size()) && (std::fflush(fp) == 0);
        std::fclose(fp);
        return ok;
    }

    const size_t written = content.empty() ? 0u : std::fwrite(content.data(), 1, content.size(), fp);
    const bool   writeOk = (written == content.size()) && (std::fflush(fp) == 0);
    std::fclose(fp);

#if SX_PLATFORM_WINDOWS
    std::wstring wTmp;
    std::wstring wTarget;
    const bool   haveWide = Utf8ToWidePath(tmpPath, wTmp) && Utf8ToWidePath(targetPath, wTarget);
    if (!writeOk) {
        if (haveWide) (void)::_wremove(wTmp.c_str());
        else          (void)std::remove(tmpPath.c_str());
        return false;
    }
    if (haveWide &&
        ::MoveFileExW(wTmp.c_str(), wTarget.c_str(), MOVEFILE_REPLACE_EXISTING) != 0) {
        return true;
    }
    if (haveWide) (void)::_wremove(wTmp.c_str());
    else          (void)std::remove(tmpPath.c_str());
    return false;
#else
    if (!writeOk) {
        (void)std::remove(tmpPath.c_str());
        return false;
    }
    if (std::rename(tmpPath.c_str(), targetPath.c_str()) == 0) {
        return true;
    }
    (void)std::remove(tmpPath.c_str());
    return false;
#endif
}

// =============================================================================
// Normalized Binding Record Parsed from Cache or Override JSON
// =============================================================================
struct ParsedEntrySpec {
    std::string label;
    std::string kindHint;

    // Class fields
    std::string image;
    std::string ns;
    std::string name;
    std::string fullName;
    bool        hasToken = false;
    uint32_t    token    = 0;

    // Owner class fields (for field/method entries)
    std::string ownerImage;
    std::string ownerNs;
    std::string ownerName;
    std::string ownerFullName;

    // Field/Method specifics
    bool        hasOffset   = false;
    size_t      offset      = 0;
    bool        hasStatic   = false;
    bool        isStatic    = false;
    bool        hasTypeEnum = false;
    TypeEnum    typeEnum    = TypeEnum::End;
    bool        hasArgCount = false;
    int32_t     argCount    = -1;
    bool        hasRva      = false;
    uint64_t    rva         = 0;
};

bool ParseEntrySpecFromObject(std::string_view defaultLabel,
                              const JsonValue& obj,
                              ParsedEntrySpec& out) {
    if (!obj.IsObject()) return false;

    if (!obj.TryGetString("label", out.label)) {
        out.label.assign(defaultLabel.data(), defaultLabel.size());
    }
    if (out.label.empty()) return false;

    (void)obj.TryGetString("kind", out.kindHint);
    (void)obj.TryGetString("image", out.image);
    if (out.image.empty()) (void)obj.TryGetString("assembly", out.image);
    (void)obj.TryGetString("namespace", out.ns);
    (void)obj.TryGetString("name", out.name);
    if (out.name.empty()) (void)obj.TryGetString("className", out.name);
    (void)obj.TryGetString("fullName", out.fullName);

    uint64_t tok = 0;
    if (obj.TryGetUint64("token", tok) && tok <= 0xFFFFFFFFull) {
        out.hasToken = true;
        out.token    = static_cast<uint32_t>(tok);
    }

    (void)obj.TryGetString("ownerImage", out.ownerImage);
    (void)obj.TryGetString("ownerNamespace", out.ownerNs);
    (void)obj.TryGetString("ownerName", out.ownerName);
    (void)obj.TryGetString("ownerFullName", out.ownerFullName);
    if (out.ownerFullName.empty()) (void)obj.TryGetString("owner", out.ownerFullName);

    uint64_t offVal = 0;
    if (obj.TryGetUint64("offset", offVal)) {
        out.hasOffset = true;
        out.offset    = static_cast<size_t>(offVal);
    }

    if (obj.TryGetBool("isStatic", out.isStatic) || obj.TryGetBool("static", out.isStatic)) {
        out.hasStatic = true;
    }

    if (const JsonValue* teVal = obj.Find("typeEnum")) {
        if (teVal->IsString()) {
            TypeEnum parsed = TypeEnum::End;
            if (ParseTypeEnumName(teVal->strVal, parsed)) {
                out.hasTypeEnum = true;
                out.typeEnum    = parsed;
            }
        } else {
            uint64_t teNum = 0;
            if (obj.TryGetUint64("typeEnum", teNum) && teNum <= 0xFFull) {
                out.hasTypeEnum = true;
                out.typeEnum    = static_cast<TypeEnum>(teNum);
            }
        }
    } else if (const JsonValue* tNameVal = obj.Find("type")) {
        if (tNameVal->IsString()) {
            TypeEnum parsed = TypeEnum::End;
            if (ParseTypeEnumName(tNameVal->strVal, parsed)) {
                out.hasTypeEnum = true;
                out.typeEnum    = parsed;
            }
        }
    }

    int64_t ac = 0;
    if (obj.TryGetInt64("argCount", ac) && ac >= 0 && ac <= 255) {
        out.hasArgCount = true;
        out.argCount    = static_cast<int32_t>(ac);
    } else if (obj.TryGetInt64("paramCount", ac) && ac >= 0 && ac <= 255) {
        out.hasArgCount = true;
        out.argCount    = static_cast<int32_t>(ac);
    }

    uint64_t rvaVal = 0;
    if (obj.TryGetUint64("rva", rvaVal)) {
        out.hasRva = true;
        out.rva    = rvaVal;
    }

    return true;
}

bool ExtractEntrySpecs(const JsonValue& root,
                       std::vector<ParsedEntrySpec>& outSpecs,
                       std::string& outError) {
    if (!root.IsObject()) {
        outError = "Profile JSON root must be an object";
        return false;
    }

    const JsonValue* listNode = root.Find("bindings");
    if (!listNode) listNode = root.Find("overrides");
    if (!listNode) {
        outError = "Profile JSON missing 'bindings' or 'overrides' section";
        return false;
    }

    if (listNode->IsArray()) {
        outSpecs.reserve(listNode->arrVal.size());
        for (const JsonValue& item : listNode->arrVal) {
            ParsedEntrySpec spec{};
            if (!ParseEntrySpecFromObject({}, item, spec)) {
                outError = "Invalid binding entry object (missing 'label')";
                return false;
            }
            outSpecs.push_back(std::move(spec));
        }
        return true;
    }

    if (listNode->IsObject()) {
        outSpecs.reserve(listNode->objVal.size());
        for (const auto& kv : listNode->objVal) {
            ParsedEntrySpec spec{};
            if (!ParseEntrySpecFromObject(kv.first, kv.second, spec)) {
                outError = "Invalid override entry for label '" + kv.first + "'";
                return false;
            }
            outSpecs.push_back(std::move(spec));
        }
        return true;
    }

    outError = "'bindings'/'overrides' must be a JSON array or object";
    return false;
}

// =============================================================================
// Core Validated Application Engine (Shared by LoadCache & ApplyOverridesJson)
// =============================================================================
ProfileLoadResult ApplyParsedEntries(BindingSet& set,
                                     const std::vector<ParsedEntrySpec>& specs,
                                     bool strictCacheMode) {
    EnsureShutdownHookRegistered();

    ProfileLoadResult res{};
    res.totalEntries = specs.size();

    if (!IsInitialized()) {
        res.ok    = false;
        res.error = "SxIL2CPP runtime is not initialized";
        return res;
    }

    const Exports& ex = GetExports();
    if (!ex.il2cpp_domain_get || !ex.il2cpp_class_from_name) {
        res.ok    = false;
        res.error = "Required IL2CPP exports are unavailable";
        return res;
    }

    ImageLookupCache imgCache;
    imgCache.Build(ex);

    auto& entries = Detail::ProfileBindingAccess::Entries(set);
    std::unordered_map<std::string_view, size_t> labelToIndex;
    labelToIndex.reserve(entries.size());
    for (size_t i = 0; i < entries.size(); ++i) {
        labelToIndex.emplace(entries[i].label, i);
    }

    auto recordReject = [&](const std::string& label, std::string reason) {
        ++res.rejected;
        res.issues.push_back(ProfileLoadIssue{label, std::move(reason)});
    };

    // Pass 1: Classes first so dependent fields/methods see updated owner classes!
    std::vector<std::pair<size_t, size_t>> deferredMembers; // (specIdx, entryIdx)
    deferredMembers.reserve(specs.size());

    for (size_t sIdx = 0; sIdx < specs.size(); ++sIdx) {
        const ParsedEntrySpec& spec = specs[sIdx];
        const auto it = labelToIndex.find(spec.label);
        if (it == labelToIndex.end()) {
            ++res.skipped;
            continue;
        }

        auto& entry = entries[it->second];

        if (entry.kind != BindingKind::Class) {
            deferredMembers.emplace_back(sIdx, it->second);
            continue;
        }

        if (!spec.kindHint.empty() && !EqualsIgnoreCase(spec.kindHint, "class")) {
            recordReject(spec.label, "kind mismatch (expected 'class', got '" + spec.kindHint + "')");
            continue;
        }
        if (!entry.classBinding) {
            recordReject(spec.label, "internal BindingSet class pointer is null");
            continue;
        }

        if (spec.name.empty() && spec.fullName.empty()) {
            recordReject(spec.label, "class override/cache entry missing 'name' and 'fullName'");
            continue;
        }

        Il2CppClass* cls = ResolveClassSpec(ex, imgCache, spec.image, spec.ns, spec.name, spec.fullName);
        if (!cls) {
            recordReject(spec.label, "class not found in IL2CPP metadata");
            continue;
        }

        if (strictCacheMode && spec.hasToken && spec.token != 0u && ex.il2cpp_class_get_type_token) {
            const uint32_t actualTok = ex.il2cpp_class_get_type_token(cls);
            if (actualTok != 0u && actualTok != spec.token) {
                recordReject(spec.label, "cached class type token mismatch");
                continue;
            }
        }

        Detail::ProfileBindingAccess::SeedClass(*entry.classBinding, cls);
        ++res.applied;
    }

    // Pass 2: Fields & Methods (strictly validated against real IL2CPP metadata & C++ ABI!)
    for (const auto& [sIdx, eIdx] : deferredMembers) {
        const ParsedEntrySpec& spec  = specs[sIdx];
        auto&                  entry = entries[eIdx];

        if (entry.kind == BindingKind::Field) {
            if (!spec.kindHint.empty() && !EqualsIgnoreCase(spec.kindHint, "field")) {
                recordReject(spec.label, "kind mismatch (expected 'field', got '" + spec.kindHint + "')");
                continue;
            }
            if (!entry.fieldBinding) {
                recordReject(spec.label, "internal BindingSet field pointer is null");
                continue;
            }

            Il2CppClass* ownerCls = nullptr;
            if (!spec.ownerName.empty() || !spec.ownerFullName.empty()) {
                ownerCls = ResolveClassSpec(ex, imgCache,
                                            spec.ownerImage.empty() ? spec.image : spec.ownerImage,
                                            spec.ownerNs, spec.ownerName, spec.ownerFullName);
            } else if (entry.fieldBinding->HintOwner()) {
                ownerCls = Detail::ProfileBindingAccess::GetOrResolveClass(*entry.fieldBinding->HintOwner());
            }

            if (!ownerCls) {
                recordReject(spec.label, "owner class could not be resolved for field");
                continue;
            }

            FieldInfo* resolvedField = nullptr;
            if (!spec.name.empty()) {
                resolvedField = Detail::FindFieldOnClass(ownerCls, spec.name.c_str());
            } else if (spec.hasOffset && ex.il2cpp_class_get_fields && ex.il2cpp_field_get_offset) {
                // Locate REAL FieldInfo* matching offset (+ static constraint) in hierarchy
                Il2CppClass* cur = ownerCls;
                for (int depth = 0; cur && depth < 64 && !resolvedField; ++depth) {
                    void* iter = nullptr;
                    while (FieldInfo* f = ex.il2cpp_class_get_fields(cur, &iter)) {
                        const bool fStatic = ex.il2cpp_field_get_flags &&
                            ((static_cast<uint32_t>(ex.il2cpp_field_get_flags(f)) & FieldAttr::Static) != 0u);
                        if (spec.hasStatic && fStatic != spec.isStatic) continue;
                        if (entry.expectedStatic == ExpectedStatic::Static && !fStatic) continue;
                        if (entry.expectedStatic == ExpectedStatic::Instance && fStatic) continue;
                        if (ex.il2cpp_field_get_offset(f) == spec.offset) {
                            resolvedField = f;
                            break;
                        }
                    }
                    Il2CppClass* next = ex.il2cpp_class_get_parent ? ex.il2cpp_class_get_parent(cur) : nullptr;
                    if (!next || next == cur) break;
                    cur = next;
                }
            }

            if (!resolvedField) {
                recordReject(spec.label, "field not found in IL2CPP metadata on owner class");
                continue;
            }

            const bool actualStatic = ex.il2cpp_field_get_flags &&
                ((static_cast<uint32_t>(ex.il2cpp_field_get_flags(resolvedField)) & FieldAttr::Static) != 0u);
            const size_t actualOffset = ex.il2cpp_field_get_offset
                ? ex.il2cpp_field_get_offset(resolvedField)
                : Detail::BoundFieldBase::kUnresolved;

            if (spec.hasOffset && actualOffset != spec.offset) {
                char buf[128]{};
                std::snprintf(buf, sizeof(buf),
                              "field offset mismatch (profile 0x%zx vs real metadata 0x%zx)",
                              spec.offset, actualOffset);
                recordReject(spec.label, buf);
                continue;
            }

            if (spec.hasStatic && actualStatic != spec.isStatic) {
                recordReject(spec.label,
                             actualStatic
                                 ? "static flag mismatch (profile expects instance, metadata is static)"
                                 : "static flag mismatch (profile expects static, metadata is instance)");
                continue;
            }

            if (entry.expectedStatic == ExpectedStatic::Static && !actualStatic) {
                recordReject(spec.label, "static mismatch (BindingSet expects static field, metadata is instance)");
                continue;
            }
            if (entry.expectedStatic == ExpectedStatic::Instance && actualStatic) {
                recordReject(spec.label, "static mismatch (BindingSet expects instance field, metadata is static)");
                continue;
            }

            const Il2CppType* fType = ex.il2cpp_field_get_type ? ex.il2cpp_field_get_type(resolvedField) : nullptr;
            if (!fType || !ex.il2cpp_type_get_type) {
                recordReject(spec.label, "field metadata type unavailable");
                continue;
            }

            if (spec.hasTypeEnum) {
                const auto actualEnum = static_cast<TypeEnum>(ex.il2cpp_type_get_type(fType) & 0xFF);
                if (actualEnum != spec.typeEnum) {
                    char buf[128]{};
                    std::snprintf(buf, sizeof(buf),
                                  "field TypeEnum mismatch (profile 0x%02x vs metadata 0x%02x)",
                                  static_cast<unsigned int>(spec.typeEnum),
                                  static_cast<unsigned int>(actualEnum));
                    recordReject(spec.label, buf);
                    continue;
                }
            }

            std::string abiReason;
            if (!Detail::BindingVerifyTypeAbi(entry.returnOrFieldAbi, fType, "field type", abiReason)) {
                recordReject(spec.label, std::move(abiReason));
                continue;
            }

            Detail::ProfileBindingAccess::SeedField(*entry.fieldBinding, resolvedField, actualOffset, actualStatic);
            ++res.applied;
            continue;
        }

        if (entry.kind == BindingKind::Method) {
            if (!spec.kindHint.empty() && !EqualsIgnoreCase(spec.kindHint, "method")) {
                recordReject(spec.label, "kind mismatch (expected 'method', got '" + spec.kindHint + "')");
                continue;
            }
            if (!entry.methodBinding) {
                recordReject(spec.label, "internal BindingSet method pointer is null");
                continue;
            }

            if (spec.hasArgCount && static_cast<size_t>(spec.argCount) != entry.expectedArgCount) {
                char buf[128]{};
                std::snprintf(buf, sizeof(buf),
                              "argCount mismatch (profile %d vs BindingSet %zu)",
                              spec.argCount, entry.expectedArgCount);
                recordReject(spec.label, buf);
                continue;
            }

            Il2CppClass* ownerCls = nullptr;
            if (!spec.ownerName.empty() || !spec.ownerFullName.empty()) {
                ownerCls = ResolveClassSpec(ex, imgCache,
                                            spec.ownerImage.empty() ? spec.image : spec.ownerImage,
                                            spec.ownerNs, spec.ownerName, spec.ownerFullName);
            } else if (entry.methodBinding->HintOwner()) {
                ownerCls = Detail::ProfileBindingAccess::GetOrResolveClass(*entry.methodBinding->HintOwner());
            }

            const MethodInfo* resolvedMethod = nullptr;
            std::string       lastRejectReason;

            auto considerCandidate = [&](const MethodInfo* m) -> bool {
                if (!m) return false;
                if (spec.hasRva && spec.rva != 0u) {
                    const uint64_t actualRva = MethodRva(m);
                    if (actualRva != 0u && actualRva != spec.rva) {
                        char buf[128]{};
                        std::snprintf(buf, sizeof(buf),
                                      "method RVA mismatch (profile 0x%" PRIx64 " vs metadata 0x%" PRIx64 ")",
                                      spec.rva, actualRva);
                        lastRejectReason = buf;
                        return false;
                    }
                }
                if (strictCacheMode && spec.hasToken && spec.token != 0u && ex.il2cpp_method_get_token) {
                    const uint32_t actualTok = ex.il2cpp_method_get_token(m);
                    if (actualTok != 0u && actualTok != spec.token) {
                        lastRejectReason = "cached method token mismatch";
                        return false;
                    }
                }
                std::string reason;
                if (!ValidateMethodAbi(ex, m, entry.expectedStatic, spec.hasStatic, spec.isStatic,
                                       entry.expectedArgCount, entry.returnOrFieldAbi, entry.paramAbis, reason)) {
                    lastRejectReason = std::move(reason);
                    return false;
                }
                resolvedMethod = m;
                return true;
            };

            if (ownerCls && ex.il2cpp_class_get_methods) {
                Il2CppClass* cur = ownerCls;
                for (int depth = 0; cur && depth < 64 && !resolvedMethod; ++depth) {
                    void* iter = nullptr;
                    while (const MethodInfo* m = ex.il2cpp_class_get_methods(cur, &iter)) {
                        if (!spec.name.empty()) {
                            const char* nm = ex.il2cpp_method_get_name ? ex.il2cpp_method_get_name(m) : nullptr;
                            if (!nm || spec.name != nm) continue;
                        } else if (spec.hasRva && spec.rva != 0u) {
                            const uint64_t actualRva = MethodRva(m);
                            if (actualRva == 0u || actualRva != spec.rva) continue;
                        } else {
                            continue;
                        }

                        if (considerCandidate(m)) {
                            break;
                        }
                    }
                    Il2CppClass* next = ex.il2cpp_class_get_parent ? ex.il2cpp_class_get_parent(cur) : nullptr;
                    if (!next || next == cur) break;
                    cur = next;
                }
            } else if (!ownerCls && spec.hasRva && spec.rva != 0u &&
                       ex.il2cpp_image_get_class_count && ex.il2cpp_image_get_class && ex.il2cpp_class_get_methods) {
                // RVA-only hotfix lookup across loaded images (still validated against real MethodInfo*)
                for (const Il2CppImage* img : imgCache.allImages) {
                    const size_t clsCount = ex.il2cpp_image_get_class_count(img);
                    for (size_t ci = 0; ci < clsCount && !resolvedMethod; ++ci) {
                        const Il2CppClass* rawCls = ex.il2cpp_image_get_class(img, ci);
                        if (!rawCls) continue;
                        void* iter = nullptr;
                        while (const MethodInfo* m = ex.il2cpp_class_get_methods(const_cast<Il2CppClass*>(rawCls), &iter)) {
                            const uint64_t actualRva = MethodRva(m);
                            if (actualRva != 0u && actualRva == spec.rva) {
                                if (considerCandidate(m)) break;
                            }
                        }
                    }
                    if (resolvedMethod) break;
                }
            }

            if (!resolvedMethod) {
                if (!lastRejectReason.empty()) {
                    recordReject(spec.label, std::move(lastRejectReason));
                } else if (!ownerCls && !spec.hasRva) {
                    recordReject(spec.label, "owner class could not be resolved for method");
                } else {
                    recordReject(spec.label, "method not found in IL2CPP metadata");
                }
                continue;
            }

            Detail::ProfileBindingAccess::SeedMethod(*entry.methodBinding, resolvedMethod);
            ++res.applied;
        }
    }

    {
        auto& st = GetProfileState();
        std::lock_guard lock(st.mutex);
        ++st.loadsCount;
    }

    res.ok = true;
    return res;
}

} // namespace

// =============================================================================
// Public Sx::Profile API Implementation
// =============================================================================
std::string ProfileLoadResult::Format() const {
    char hdr[192]{};
    std::snprintf(hdr, sizeof(hdr),
                  "ProfileLoadResult: ok=%s stale=%s applied=%zu/%zu rejected=%zu skipped=%zu",
                  ok ? "true" : "false",
                  stale ? "true" : "false",
                  applied, totalEntries, rejected, skipped);
    std::string out(hdr);
    if (!error.empty()) {
        out.append(" | error: ");
        out.append(error);
    }
    for (const auto& issue : issues) {
        out.append("\n  [REJECT] ");
        out.append(issue.label);
        out.append(" - ");
        out.append(issue.reason);
    }
    return out;
}

bool SaveCache(const BindingSet& set,
               std::string_view  filePath,
               const ProfileKey& key) {
    EnsureShutdownHookRegistered();

    if (filePath.empty() || !IsInitialized()) {
        return false;
    }

    const Exports& ex = GetExports();
    const auto& entries = Detail::ProfileBindingAccess::Entries(set);

    std::string out;
    out.reserve(512u + entries.size() * 192u);

    out.append("{\n  \"schema\": 1,\n  \"kind\": \"cache\",\n  \"key\": {\n");
    out.append("    \"buildId\": ");    AppendJsonEscaped(out, key.buildId);    out.append(",\n");
    out.append("    \"appVersion\": "); AppendJsonEscaped(out, key.appVersion); out.append(",\n");
    out.append("    \"platform\": ");   AppendJsonEscaped(out, key.platform);   out.append(",\n");
    out.append("    \"arch\": ");       AppendJsonEscaped(out, key.arch);       out.append("\n  },\n");
    out.append("  \"bindings\": [\n");

    auto writeOwnerInfo = [&](Il2CppClass* cls) {
        const Il2CppImage* img = (cls && ex.il2cpp_class_get_image) ? ex.il2cpp_class_get_image(cls) : nullptr;
        const char* imgName = (img && ex.il2cpp_image_get_name) ? ex.il2cpp_image_get_name(img) : "";
        const char* ns = (cls && ex.il2cpp_class_get_namespace) ? ex.il2cpp_class_get_namespace(cls) : "";
        const char* nm = (cls && ex.il2cpp_class_get_name) ? ex.il2cpp_class_get_name(cls) : "";
        const std::string full = FormatClassCanonicalFullName(ex, cls);

        out.append(", \"ownerImage\": ");     AppendJsonEscaped(out, imgName ? imgName : "");
        out.append(", \"ownerNamespace\": "); AppendJsonEscaped(out, ns ? ns : "");
        out.append(", \"ownerName\": ");      AppendJsonEscaped(out, nm ? nm : "");
        out.append(", \"ownerFullName\": ");  AppendJsonEscaped(out, full);
    };

    bool first = true;
    for (const auto& entry : entries) {
        if (entry.kind == BindingKind::Class) {
            if (!entry.classBinding) continue;
            Il2CppClass* cls = Detail::ProfileBindingAccess::GetOrResolveClass(*entry.classBinding);
            if (!cls) continue;

            const Il2CppImage* img = ex.il2cpp_class_get_image ? ex.il2cpp_class_get_image(cls) : nullptr;
            const char* imgName = (img && ex.il2cpp_image_get_name) ? ex.il2cpp_image_get_name(img) : "";
            const char* ns = ex.il2cpp_class_get_namespace ? ex.il2cpp_class_get_namespace(cls) : "";
            const char* nm = ex.il2cpp_class_get_name ? ex.il2cpp_class_get_name(cls) : "";
            const std::string full = FormatClassCanonicalFullName(ex, cls);
            const uint32_t tok = ex.il2cpp_class_get_type_token ? ex.il2cpp_class_get_type_token(cls) : 0u;

            if (!first) out.append(",\n");
            first = false;
            out.append("    {\"label\": ");     AppendJsonEscaped(out, entry.label);
            out.append(", \"kind\": \"class\"");
            out.append(", \"image\": ");        AppendJsonEscaped(out, imgName ? imgName : "");
            out.append(", \"namespace\": ");    AppendJsonEscaped(out, ns ? ns : "");
            out.append(", \"name\": ");         AppendJsonEscaped(out, nm ? nm : "");
            out.append(", \"fullName\": ");     AppendJsonEscaped(out, full);
            if (tok != 0u) {
                char tokBuf[32]{};
                std::snprintf(tokBuf, sizeof(tokBuf), ", \"token\": %u", tok);
                out.append(tokBuf);
            }
            out.push_back('}');
            continue;
        }

        if (entry.kind == BindingKind::Field) {
            if (!entry.fieldBinding) continue;
            FieldInfo* field = Detail::ProfileBindingAccess::GetOrResolveField(*entry.fieldBinding);
            if (!field) continue;

            Il2CppClass* owner = ex.il2cpp_field_get_parent ? ex.il2cpp_field_get_parent(field) : nullptr;
            if (!owner && entry.fieldBinding->HintOwner()) {
                owner = Detail::ProfileBindingAccess::GetOrResolveClass(*entry.fieldBinding->HintOwner());
            }
            const char* fName = ex.il2cpp_field_get_name ? ex.il2cpp_field_get_name(field) : "";
            const size_t offset = ex.il2cpp_field_get_offset ? ex.il2cpp_field_get_offset(field) : 0u;
            const bool isStatic = ex.il2cpp_field_get_flags &&
                ((static_cast<uint32_t>(ex.il2cpp_field_get_flags(field)) & FieldAttr::Static) != 0u);
            const Il2CppType* fType = ex.il2cpp_field_get_type ? ex.il2cpp_field_get_type(field) : nullptr;
            const uint32_t te = (fType && ex.il2cpp_type_get_type)
                ? static_cast<uint32_t>(ex.il2cpp_type_get_type(fType) & 0xFF)
                : 0u;

            if (!first) out.append(",\n");
            first = false;
            out.append("    {\"label\": ");     AppendJsonEscaped(out, entry.label);
            out.append(", \"kind\": \"field\"");
            writeOwnerInfo(owner);
            out.append(", \"name\": ");         AppendJsonEscaped(out, fName ? fName : "");
            char numBuf[128]{};
            std::snprintf(numBuf, sizeof(numBuf),
                          ", \"offset\": %zu, \"isStatic\": %s, \"typeEnum\": %u}",
                          offset, isStatic ? "true" : "false", te);
            out.append(numBuf);
            continue;
        }

        if (entry.kind == BindingKind::Method) {
            if (!entry.methodBinding) continue;
            const MethodInfo* method = Detail::ProfileBindingAccess::GetOrResolveMethod(*entry.methodBinding);
            if (!method) continue;

            Il2CppClass* owner = ex.il2cpp_method_get_declaring_type
                ? ex.il2cpp_method_get_declaring_type(method)
                : nullptr;
            if (!owner && entry.methodBinding->HintOwner()) {
                owner = Detail::ProfileBindingAccess::GetOrResolveClass(*entry.methodBinding->HintOwner());
            }
            const char* mName = ex.il2cpp_method_get_name ? ex.il2cpp_method_get_name(method) : "";
            const uint32_t argCount = ex.il2cpp_method_get_param_count ? ex.il2cpp_method_get_param_count(method) : 0u;
            const bool isStatic = MethodIsStatic(ex, method);
            const uint64_t rva = MethodRva(method);
            const uint32_t tok = ex.il2cpp_method_get_token ? ex.il2cpp_method_get_token(method) : 0u;

            if (!first) out.append(",\n");
            first = false;
            out.append("    {\"label\": ");     AppendJsonEscaped(out, entry.label);
            out.append(", \"kind\": \"method\"");
            writeOwnerInfo(owner);
            out.append(", \"name\": ");         AppendJsonEscaped(out, mName ? mName : "");
            char numBuf[96]{};
            std::snprintf(numBuf, sizeof(numBuf),
                          ", \"argCount\": %u, \"isStatic\": %s",
                          argCount, isStatic ? "true" : "false");
            out.append(numBuf);
            if (rva != 0u) {
                out.append(", \"rva\": ");
                AppendHex64(out, rva);
            }
            if (tok != 0u) {
                char tokBuf[32]{};
                std::snprintf(tokBuf, sizeof(tokBuf), ", \"token\": %u", tok);
                out.append(tokBuf);
            }
            out.push_back('}');
        }
    }

    out.append("\n  ]\n}\n");

    const bool ok = WriteStringAtomic(filePath, out);
    if (!ok) {
        SX_LOG_WARN("Profile", "Failed to write binding cache to '%.*s'.",
                    static_cast<int>(filePath.size()), filePath.data());
    }
    return ok;
}

ProfileLoadResult LoadCache(BindingSet&       set,
                            std::string_view  filePath,
                            const ProfileKey& expectedKey) {
    EnsureShutdownHookRegistered();

    ProfileLoadResult res{};
    std::string jsonText;
    if (!ReadFileToString(filePath, jsonText, res.error)) {
        res.ok = false;
        return res;
    }

    JsonValue root;
    JsonParser parser(jsonText);
    if (!parser.Parse(root, res.error)) {
        res.ok = false;
        return res;
    }

    const JsonValue* keyObj = root.Find("key");
    if (!keyObj || !keyObj->IsObject()) {
        res.ok    = false;
        res.stale = true;
        res.error = "Cache file missing 'key' metadata object";
        return res;
    }

    std::string cachedBuildId;
    std::string cachedAppVersion;
    std::string cachedPlatform;
    std::string cachedArch;
    (void)keyObj->TryGetString("buildId", cachedBuildId);
    (void)keyObj->TryGetString("appVersion", cachedAppVersion);
    (void)keyObj->TryGetString("platform", cachedPlatform);
    (void)keyObj->TryGetString("arch", cachedArch);

    // Strictly verify buildId, platform, and arch before applying any cached binding
    if (cachedBuildId != expectedKey.buildId ||
        cachedPlatform != expectedKey.platform ||
        cachedArch != expectedKey.arch ||
        (!expectedKey.appVersion.empty() && !cachedAppVersion.empty() && cachedAppVersion != expectedKey.appVersion)) {
        res.ok    = false;
        res.stale = true;
        res.error = "Stale binding cache (key mismatch: cached=[" + cachedBuildId + "|" +
                    cachedPlatform + "|" + cachedArch + "|" + cachedAppVersion +
                    "] vs expected=[" + expectedKey.buildId + "|" +
                    expectedKey.platform + "|" + expectedKey.arch + "|" + expectedKey.appVersion + "])";
        SX_LOG_INFO("Profile", "%s", res.error.c_str());
        return res;
    }

    std::vector<ParsedEntrySpec> specs;
    if (!ExtractEntrySpecs(root, specs, res.error)) {
        res.ok = false;
        return res;
    }

    return ApplyParsedEntries(set, specs, /*strictCacheMode=*/true);
}

ProfileLoadResult LoadOverrides(BindingSet&      set,
                                std::string_view jsonPath) {
    ProfileLoadResult res{};
    std::string jsonText;
    if (!ReadFileToString(jsonPath, jsonText, res.error)) {
        res.ok = false;
        return res;
    }
    return ApplyOverridesJson(set, jsonText);
}

ProfileLoadResult ApplyOverridesJson(BindingSet&      set,
                                     std::string_view jsonText) {
    EnsureShutdownHookRegistered();

    ProfileLoadResult res{};
    if (jsonText.empty()) {
        res.ok    = false;
        res.error = "Empty override JSON text";
        return res;
    }

    JsonValue root;
    JsonParser parser(jsonText);
    if (!parser.Parse(root, res.error)) {
        res.ok = false;
        return res;
    }

    std::vector<ParsedEntrySpec> specs;
    if (!ExtractEntrySpecs(root, specs, res.error)) {
        res.ok = false;
        return res;
    }

    return ApplyParsedEntries(set, specs, /*strictCacheMode=*/false);
}

} // namespace Sx::Profile

#else

namespace Sx::Profile::Detail {
void DisabledProfileAnchor() noexcept {}
} // namespace Sx::Profile::Detail

#endif
