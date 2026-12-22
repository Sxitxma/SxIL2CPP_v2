#include "../../include/SxIL2CPP/DevBridge/DevBridge.hpp"

#if defined(SX_ENABLE_DEVBRIDGE) && SX_ENABLE_DEVBRIDGE

#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Domain.hpp"
#include "../../include/SxIL2CPP/API/Event.hpp"
#include "../../include/SxIL2CPP/API/Field.hpp"
#include "../../include/SxIL2CPP/API/Image.hpp"
#include "../../include/SxIL2CPP/API/Method.hpp"
#include "../../include/SxIL2CPP/API/Object.hpp"
#include "../../include/SxIL2CPP/API/Property.hpp"
#include "../../include/SxIL2CPP/API/Query.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/GcHandle.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"
#include "../../include/SxIL2CPP/Core/ThreadGuard.hpp"
#include "../../include/SxIL2CPP/Core/UnityDispatcher.hpp"
#include "../../include/SxIL2CPP/Inspector/ObjectInspector.hpp"
#include "../../include/SxIL2CPP/Platform/Paths.hpp"
#include "../../include/SxIL2CPP/Unity/Engine.hpp"

#if SX_ENABLE_HOOKS
    #include "../../include/SxIL2CPP/Hooking/Hook.hpp"
#endif

#if SX_ENABLE_DUMPER
    #include "../../include/SxIL2CPP/Dumper/Dumper.hpp"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <limits>
#include <mutex>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if SX_PLATFORM_WINDOWS
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #include <windows.h>
    #if defined(_MSC_VER)
        #pragma comment(lib, "ws2_32.lib")
    #endif
#else
    #include <arpa/inet.h>
    #include <dlfcn.h>
    #include <errno.h>
    #include <fcntl.h>
    #include <netinet/in.h>
    #include <poll.h>
    #include <sys/socket.h>
    #include <unistd.h>
#endif

namespace Sx::DevBridge {

namespace {

constexpr size_t kMaxHttpHeaderBytes = 32u * 1024u;
constexpr size_t kMaxHttpBodyBytes   = 2u * 1024u * 1024u;
constexpr size_t kMaxWsFrameBytes    = 2u * 1024u * 1024u;
constexpr size_t kMaxOutBufBytes     = 8u * 1024u * 1024u;
constexpr size_t kStreamChunkBytes   = 64u * 1024u;
constexpr size_t kMaxBroadcastQueue  = 256u;
constexpr int    kMaxJsonDepth       = 64;
constexpr int    kPollTimeoutMs      = 25;

// =============================================================================
// Platform Socket & File Portability Helpers
// =============================================================================
#if SX_PLATFORM_WINDOWS
using SocketFd = SOCKET;
constexpr SocketFd kInvalidSocket = INVALID_SOCKET;
using PollFd = WSAPOLLFD;

void CloseSocket(SocketFd s) noexcept {
    if (s != kInvalidSocket) {
        ::closesocket(s);
    }
}

bool SetNonBlocking(SocketFd s) noexcept {
    u_long mode = 1;
    return ::ioctlsocket(s, FIONBIO, &mode) == 0;
}

int PollSockets(PollFd* fds, size_t count, int timeoutMs) noexcept {
    if (!fds || count == 0) return 0;
    return ::WSAPoll(fds, static_cast<ULONG>(count), timeoutMs);
}

int SendSocket(SocketFd s, const char* data, size_t len) noexcept {
    const int chunk = static_cast<int>((std::min)(len, size_t{65536u}));
    return ::send(s, data, chunk, 0);
}

int RecvSocket(SocketFd s, char* buf, size_t len) noexcept {
    const int chunk = static_cast<int>((std::min)(len, size_t{65536u}));
    return ::recv(s, buf, chunk, 0);
}

bool LastSocketWouldBlock() noexcept {
    const int e = ::WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINTR;
}
#else
using SocketFd = int;
constexpr SocketFd kInvalidSocket = -1;
using PollFd = struct pollfd;

void CloseSocket(SocketFd s) noexcept {
    if (s != kInvalidSocket) {
        ::close(s);
    }
}

bool SetNonBlocking(SocketFd s) noexcept {
    const int flags = ::fcntl(s, F_GETFL, 0);
    if (flags < 0) return false;
    if (::fcntl(s, F_SETFL, flags | O_NONBLOCK) != 0) return false;
#if defined(SO_NOSIGPIPE)
    int one = 1;
    (void)::setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    return true;
}

int PollSockets(PollFd* fds, size_t count, int timeoutMs) noexcept {
    if (!fds || count == 0) return 0;
    return ::poll(fds, static_cast<nfds_t>(count), timeoutMs);
}

int SendSocket(SocketFd s, const char* data, size_t len) noexcept {
    const size_t chunk = (std::min)(len, size_t{65536u});
#if defined(MSG_NOSIGNAL)
    const int flags = MSG_NOSIGNAL;
#else
    const int flags = 0;
#endif
    return static_cast<int>(::send(s, data, chunk, flags));
}

int RecvSocket(SocketFd s, char* buf, size_t len) noexcept {
    const size_t chunk = (std::min)(len, size_t{65536u});
    return static_cast<int>(::recv(s, buf, chunk, 0));
}

bool LastSocketWouldBlock() noexcept {
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}
#endif

std::FILE* OpenFileSafe(const char* path, const char* mode) noexcept {
    if (!path || !mode) return nullptr;
#if defined(_MSC_VER)
    std::FILE* fp = nullptr;
    if (fopen_s(&fp, path, mode) != 0) return nullptr;
    return fp;
#else
    return std::fopen(path, mode);
#endif
}

uint64_t NowEpochMs() noexcept {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

uint64_t NowSteadyMs() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

// =============================================================================
// Self-Contained SHA-1 + Base64 (RFC 6455 WebSocket Handshake, ~80 LOC)
// =============================================================================
inline uint32_t RotL32(uint32_t v, unsigned int bits) noexcept {
    return (v << bits) | (v >> (32u - bits));
}

void Sha1(const uint8_t* data, size_t len, uint8_t digest[20]) noexcept {
    uint32_t h0 = 0x67452301u;
    uint32_t h1 = 0xEFCDAB89u;
    uint32_t h2 = 0x98BADCFEu;
    uint32_t h3 = 0x10325476u;
    uint32_t h4 = 0xC3D2E1F0u;

    const uint64_t bitLen = static_cast<uint64_t>(len) * 8ull;
    const size_t paddedLen = ((len + 9u + 63u) / 64u) * 64u;
    std::vector<uint8_t> buf(paddedLen, 0u);
    if (len > 0u) {
        std::memcpy(buf.data(), data, len);
    }
    buf[len] = 0x80u;
    for (int i = 0; i < 8; ++i) {
        buf[paddedLen - 1u - static_cast<size_t>(i)] = static_cast<uint8_t>((bitLen >> (i * 8)) & 0xFFu);
    }

    for (size_t chunk = 0; chunk < paddedLen; chunk += 64u) {
        uint32_t w[80]{};
        for (size_t i = 0; i < 16u; ++i) {
            const size_t idx = chunk + i * 4u;
            w[i] = (static_cast<uint32_t>(buf[idx]) << 24u) |
                   (static_cast<uint32_t>(buf[idx + 1u]) << 16u) |
                   (static_cast<uint32_t>(buf[idx + 2u]) << 8u) |
                   static_cast<uint32_t>(buf[idx + 3u]);
        }
        for (size_t i = 16u; i < 80u; ++i) {
            w[i] = RotL32(w[i - 3u] ^ w[i - 8u] ^ w[i - 14u] ^ w[i - 16u], 1u);
        }

        uint32_t a = h0, b = h1, c = h2, d = h3, e = h4;
        for (size_t i = 0; i < 80u; ++i) {
            uint32_t f = 0, k = 0;
            if (i < 20u) {
                f = (b & c) | ((~b) & d);
                k = 0x5A827999u;
            } else if (i < 40u) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1u;
            } else if (i < 60u) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDCu;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6u;
            }
            const uint32_t temp = RotL32(a, 5u) + f + e + k + w[i];
            e = d;
            d = c;
            c = RotL32(b, 30u);
            b = a;
            a = temp;
        }
        h0 += a; h1 += b; h2 += c; h3 += d; h4 += e;
    }

    const uint32_t hs[5] = {h0, h1, h2, h3, h4};
    for (size_t i = 0; i < 5u; ++i) {
        digest[i * 4u + 0u] = static_cast<uint8_t>((hs[i] >> 24u) & 0xFFu);
        digest[i * 4u + 1u] = static_cast<uint8_t>((hs[i] >> 16u) & 0xFFu);
        digest[i * 4u + 2u] = static_cast<uint8_t>((hs[i] >> 8u) & 0xFFu);
        digest[i * 4u + 3u] = static_cast<uint8_t>(hs[i] & 0xFFu);
    }
}

std::string Base64Encode(const uint8_t* data, size_t len) {
    static constexpr char kTab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2u) / 3u) * 4u);
    for (size_t i = 0; i < len; i += 3u) {
        const uint32_t v0 = data[i];
        const uint32_t v1 = (i + 1u < len) ? data[i + 1u] : 0u;
        const uint32_t v2 = (i + 2u < len) ? data[i + 2u] : 0u;
        const uint32_t triple = (v0 << 16u) | (v1 << 8u) | v2;
        out.push_back(kTab[(triple >> 18u) & 0x3Fu]);
        out.push_back(kTab[(triple >> 12u) & 0x3Fu]);
        out.push_back((i + 1u < len) ? kTab[(triple >> 6u) & 0x3Fu] : '=');
        out.push_back((i + 2u < len) ? kTab[triple & 0x3Fu] : '=');
    }
    return out;
}

std::string ComputeWebSocketAccept(std::string_view clientKey) {
    static constexpr std::string_view kGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    std::string combined;
    combined.reserve(clientKey.size() + kGuid.size());
    combined.append(clientKey);
    combined.append(kGuid);
    uint8_t digest[20]{};
    Sha1(reinterpret_cast<const uint8_t*>(combined.data()), combined.size(), digest);
    return Base64Encode(digest, sizeof(digest));
}

// =============================================================================
// Security: Constant-Time Compare, Loopback Detection & CSPRNG Hex Token
// =============================================================================
bool ConstantTimeEquals(std::string_view a, std::string_view b) noexcept {
    const size_t maxLen = (std::max)(a.size(), b.size());
    volatile uint8_t diff = static_cast<uint8_t>(a.size() != b.size());
    for (size_t i = 0; i < maxLen; ++i) {
        const uint8_t ca = (i < a.size()) ? static_cast<uint8_t>(a[i]) : 0u;
        const uint8_t cb = (i < b.size()) ? static_cast<uint8_t>(b[i]) : 0u;
        diff = static_cast<uint8_t>(diff | static_cast<uint8_t>(ca ^ cb));
    }
    return diff == 0u;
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

bool ContainsIgnoreCase(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty()) return true;
    if (haystack.size() < needle.size()) return false;
    for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
        bool ok = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
                std::tolower(static_cast<unsigned char>(needle[j]))) {
                ok = false;
                break;
            }
        }
        if (ok) return true;
    }
    return false;
}

std::string_view TrimAscii(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1u);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1u);
    }
    return sv;
}

bool IsLoopbackAddress(std::string_view addr) noexcept {
    const std::string_view trimmed = TrimAscii(addr);
    if (trimmed.empty()) return true;
    if (EqualsIgnoreCase(trimmed, "localhost") || trimmed == "127.0.0.1" || trimmed == "::1") {
        return true;
    }
    if (trimmed.size() > 4u && trimmed.substr(0, 4u) == "127.") {
        return true;
    }
    return false;
}

std::string GenerateRandomHexToken(size_t numBytes = 16u) {
    std::vector<uint8_t> bytes(numBytes, 0u);
    bool filled = false;

#if SX_PLATFORM_WINDOWS
    // Dynamically resolve BCryptGenRandom so consumers need zero extra link libs.
    using BCryptGenRandomFn = long(__stdcall*)(void*, unsigned char*, unsigned long, unsigned long);
    HMODULE hBcrypt = ::LoadLibraryA("bcrypt.dll");
    if (hBcrypt) {
        auto fn = reinterpret_cast<BCryptGenRandomFn>(::GetProcAddress(hBcrypt, "BCryptGenRandom"));
        if (fn && fn(nullptr, bytes.data(), static_cast<unsigned long>(bytes.size()), 0x00000002u) == 0) {
            filled = true;
        }
        ::FreeLibrary(hBcrypt);
    }
#else
    if (std::FILE* fp = std::fopen("/dev/urandom", "rb")) {
        filled = (std::fread(bytes.data(), 1, bytes.size(), fp) == bytes.size());
        std::fclose(fp);
    }
#endif

    if (!filled) {
        std::random_device rd;
        std::mt19937_64 rng(static_cast<uint64_t>(rd()) ^ NowSteadyMs() ^ reinterpret_cast<uintptr_t>(&bytes));
        for (size_t i = 0; i < bytes.size(); ++i) {
            bytes[i] = static_cast<uint8_t>(rng() & 0xFFu);
        }
    }

    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(numBytes * 2u);
    for (uint8_t b : bytes) {
        out.push_back(kHex[(b >> 4u) & 0xFu]);
        out.push_back(kHex[b & 0xFu]);
    }
    return out;
}

std::string UrlDecode(std::string_view sv) {
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    std::string out;
    out.reserve(sv.size());
    for (size_t i = 0; i < sv.size(); ++i) {
        if (sv[i] == '%' && i + 2u < sv.size()) {
            const int hi = hexVal(sv[i + 1u]);
            const int lo = hexVal(sv[i + 2u]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2u;
                continue;
            }
        } else if (sv[i] == '+') {
            out.push_back(' ');
            continue;
        }
        out.push_back(sv[i]);
    }
    return out;
}

// =============================================================================
// Zero-External-Dep Minimal JSON Parser & Builder
// =============================================================================
struct JsonValue {
    enum class Kind : uint8_t { Null = 0, Bool, Int, Uint, Double, String, Array, Object };

    Kind                                           kind      = Kind::Null;
    bool                                           boolVal   = false;
    int64_t                                        intVal    = 0;
    uint64_t                                       uintVal   = 0;
    double                                         doubleVal = 0.0;
    std::string                                    strVal;
    std::vector<JsonValue>                         arrVal;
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

    [[nodiscard]] std::string GetString(std::string_view key, std::string_view def = {}) const {
        const JsonValue* v = Find(key);
        return (v && v->IsString()) ? v->strVal : std::string(def);
    }

    [[nodiscard]] bool TryGetBool(std::string_view key, bool& out) const noexcept {
        const JsonValue* v = Find(key);
        if (!v || !v->IsBool()) return false;
        out = v->boolVal;
        return true;
    }

    [[nodiscard]] bool TryGetInt64(std::string_view key, int64_t& out) const noexcept {
        const JsonValue* v = Find(key);
        if (!v) return false;
        if (v->kind == Kind::Int) { out = v->intVal; return true; }
        if (v->kind == Kind::Uint && v->uintVal <= static_cast<uint64_t>((std::numeric_limits<int64_t>::max)())) {
            out = static_cast<int64_t>(v->uintVal);
            return true;
        }
        return false;
    }

    [[nodiscard]] bool TryGetUint64(std::string_view key, uint64_t& out) const noexcept {
        const JsonValue* v = Find(key);
        if (!v) return false;
        if (v->kind == Kind::Uint) { out = v->uintVal; return true; }
        if (v->kind == Kind::Int && v->intVal >= 0) { out = static_cast<uint64_t>(v->intVal); return true; }
        return false;
    }

    [[nodiscard]] bool TryAsDouble(double& out) const noexcept {
        if (kind == Kind::Double) { out = doubleVal; return true; }
        if (kind == Kind::Int)    { out = static_cast<double>(intVal); return true; }
        if (kind == Kind::Uint)   { out = static_cast<double>(uintVal); return true; }
        return false;
    }

    [[nodiscard]] bool TryAsInt64(int64_t& out) const noexcept {
        if (kind == Kind::Int) { out = intVal; return true; }
        if (kind == Kind::Uint && uintVal <= static_cast<uint64_t>((std::numeric_limits<int64_t>::max)())) {
            out = static_cast<int64_t>(uintVal);
            return true;
        }
        return false;
    }

    [[nodiscard]] bool TryAsUint64(uint64_t& out) const noexcept {
        if (kind == Kind::Uint) { out = uintVal; return true; }
        if (kind == Kind::Int && intVal >= 0) { out = static_cast<uint64_t>(intVal); return true; }
        return false;
    }
};

void AppendUtf8(std::string& out, uint32_t cp) {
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

std::string JsonString(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2u);
    AppendJsonEscaped(out, s);
    return out;
}

std::string SerializeJsonValue(const JsonValue& v) {
    std::string out;
    char buf[64]{};
    switch (v.kind) {
        case JsonValue::Kind::Null:
            return "null";
        case JsonValue::Kind::Bool:
            return v.boolVal ? "true" : "false";
        case JsonValue::Kind::Int:
            std::snprintf(buf, sizeof(buf), "%" PRId64, v.intVal);
            return buf;
        case JsonValue::Kind::Uint:
            std::snprintf(buf, sizeof(buf), "%" PRIu64, v.uintVal);
            return buf;
        case JsonValue::Kind::Double:
            if (!std::isfinite(v.doubleVal)) return "null";
            std::snprintf(buf, sizeof(buf), "%.12g", v.doubleVal);
            return buf;
        case JsonValue::Kind::String:
            return JsonString(v.strVal);
        case JsonValue::Kind::Array:
            out.push_back('[');
            for (size_t i = 0; i < v.arrVal.size(); ++i) {
                if (i > 0) out.push_back(',');
                out.append(SerializeJsonValue(v.arrVal[i]));
            }
            out.push_back(']');
            return out;
        case JsonValue::Kind::Object:
            out.push_back('{');
            for (size_t i = 0; i < v.objVal.size(); ++i) {
                if (i > 0) out.push_back(',');
                AppendJsonEscaped(out, v.objVal[i].first);
                out.push_back(':');
                out.append(SerializeJsonValue(v.objVal[i].second));
            }
            out.push_back('}');
            return out;
    }
    return "null";
}

class JsonParser {
public:
    explicit JsonParser(std::string_view s) noexcept : src_(s) {}

    bool Parse(JsonValue& out, std::string& err) {
        if (src_.size() > kMaxHttpBodyBytes) {
            err = "JSON input too large";
            return false;
        }
        SkipWs();
        if (!ParseValue(out, 0, err)) return false;
        SkipWs();
        if (pos_ != src_.size()) {
            err = "Unexpected trailing data";
            return false;
        }
        return true;
    }

private:
    void SkipWs() noexcept {
        while (pos_ < src_.size()) {
            const char c = src_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
            else break;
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
        if (pos_ >= src_.size() || src_[pos_] != '"') { err = "Expected string"; return false; }
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            const char c = src_[pos_++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20u) { err = "Control char in string"; return false; }
            if (c == '\\') {
                if (pos_ >= src_.size()) { err = "Unterminated escape"; return false; }
                const char e = src_[pos_++];
                switch (e) {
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
                        if (!ParseHex4(u1)) { err = "Invalid \\u escape"; return false; }
                        if (u1 >= 0xD800u && u1 <= 0xDBFFu) {
                            if (pos_ + 2u <= src_.size() && src_[pos_] == '\\' && src_[pos_ + 1u] == 'u') {
                                pos_ += 2u;
                                uint32_t u2 = 0;
                                if (!ParseHex4(u2) || u2 < 0xDC00u || u2 > 0xDFFFu) {
                                    err = "Invalid surrogate pair";
                                    return false;
                                }
                                AppendUtf8(out, 0x10000u + (((u1 - 0xD800u) << 10u) | (u2 - 0xDC00u)));
                            } else {
                                err = "Unpaired surrogate";
                                return false;
                            }
                        } else {
                            AppendUtf8(out, u1);
                        }
                        break;
                    }
                    default: err = "Invalid escape"; return false;
                }
            } else {
                out.push_back(c);
            }
        }
        err = "Unterminated string";
        return false;
    }

    bool ParseNumber(JsonValue& out, std::string& err) {
        const size_t start = pos_;
        bool neg = false;
        if (pos_ < src_.size() && src_[pos_] == '-') { neg = true; ++pos_; }
        if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
            err = "Invalid number"; return false;
        }
        if (src_[pos_] == '0') ++pos_;
        else while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        bool isFloat = false;
        if (pos_ < src_.size() && src_[pos_] == '.') {
            isFloat = true; ++pos_;
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                err = "Invalid fraction"; return false;
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            isFloat = true; ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                err = "Invalid exponent"; return false;
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        }
        const std::string_view tok = src_.substr(start, pos_ - start);
        if (!isFloat) {
            if (neg) {
                int64_t iv = 0;
                const auto r = std::from_chars(tok.data(), tok.data() + tok.size(), iv);
                if (r.ec == std::errc{} && r.ptr == tok.data() + tok.size()) {
                    out.kind = JsonValue::Kind::Int; out.intVal = iv; return true;
                }
            } else {
                uint64_t uv = 0;
                const auto r = std::from_chars(tok.data(), tok.data() + tok.size(), uv);
                if (r.ec == std::errc{} && r.ptr == tok.data() + tok.size()) {
                    out.kind = JsonValue::Kind::Uint; out.uintVal = uv; return true;
                }
            }
        }
        std::string tmp(tok);
        char* endPtr = nullptr;
        const double dv = std::strtod(tmp.c_str(), &endPtr);
        if (!endPtr || static_cast<size_t>(endPtr - tmp.c_str()) != tmp.size() || !std::isfinite(dv)) {
            err = "Number out of range"; return false;
        }
        out.kind = JsonValue::Kind::Double; out.doubleVal = dv;
        return true;
    }

    bool ParseValue(JsonValue& out, int depth, std::string& err) {
        if (depth > kMaxJsonDepth) { err = "JSON nesting too deep"; return false; }
        SkipWs();
        if (pos_ >= src_.size()) { err = "Unexpected EOF"; return false; }
        const char c = src_[pos_];
        if (c == '"') { out.kind = JsonValue::Kind::String; return ParseString(out.strVal, err); }
        if (c == '{') {
            ++pos_; out.kind = JsonValue::Kind::Object; out.objVal.clear();
            SkipWs();
            if (pos_ < src_.size() && src_[pos_] == '}') { ++pos_; return true; }
            while (pos_ < src_.size()) {
                SkipWs();
                std::string k;
                if (!ParseString(k, err)) return false;
                SkipWs();
                if (pos_ >= src_.size() || src_[pos_] != ':') { err = "Expected ':'"; return false; }
                ++pos_;
                JsonValue v;
                if (!ParseValue(v, depth + 1, err)) return false;
                out.objVal.emplace_back(std::move(k), std::move(v));
                SkipWs();
                if (pos_ < src_.size() && src_[pos_] == ',') { ++pos_; continue; }
                if (pos_ < src_.size() && src_[pos_] == '}') { ++pos_; return true; }
                err = "Expected ',' or '}'"; return false;
            }
            err = "Unterminated object"; return false;
        }
        if (c == '[') {
            ++pos_; out.kind = JsonValue::Kind::Array; out.arrVal.clear();
            SkipWs();
            if (pos_ < src_.size() && src_[pos_] == ']') { ++pos_; return true; }
            while (pos_ < src_.size()) {
                JsonValue elem;
                if (!ParseValue(elem, depth + 1, err)) return false;
                out.arrVal.push_back(std::move(elem));
                SkipWs();
                if (pos_ < src_.size() && src_[pos_] == ',') { ++pos_; continue; }
                if (pos_ < src_.size() && src_[pos_] == ']') { ++pos_; return true; }
                err = "Expected ',' or ']'"; return false;
            }
            err = "Unterminated array"; return false;
        }
        if (src_.substr(pos_, 4u) == "true")  { pos_ += 4u; out.kind = JsonValue::Kind::Bool; out.boolVal = true; return true; }
        if (src_.substr(pos_, 5u) == "false") { pos_ += 5u; out.kind = JsonValue::Kind::Bool; out.boolVal = false; return true; }
        if (src_.substr(pos_, 4u) == "null")  { pos_ += 4u; out.kind = JsonValue::Kind::Null; return true; }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return ParseNumber(out, err);
        err = "Unexpected character"; return false;
    }

    std::string_view src_;
    size_t           pos_ = 0;
};

std::string FormatHexPtr(const void* p) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "0x%" PRIxPTR, reinterpret_cast<uintptr_t>(p));
    return buf;
}

std::string FormatHexU64(uint64_t v) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "0x%" PRIx64, v);
    return buf;
}

// =============================================================================
// Bounded GC-Safe Remote HandleTable (FIFO Eviction, Weak GC Refs Only)
// =============================================================================
class HandleTable {
public:
    void Configure(uint32_t maxCapacity) {
        std::lock_guard lock(mutex_);
        maxCapacity_ = (std::max)(uint32_t{16u}, (std::min)(maxCapacity, uint32_t{2048u}));
        while (entries_.size() > maxCapacity_) {
            entries_.pop_front();
        }
    }

    std::string Issue(Il2CppObject* obj) {
        if (!obj || !IsInitialized()) return {};
        std::lock_guard lock(mutex_);

        // Deduplicate against currently live entries & prune dead ones lazily
        for (auto it = entries_.begin(); it != entries_.end(); ) {
            Il2CppObject* target = it->weakRef.Get();
            if (!target) {
                it = entries_.erase(it);
                continue;
            }
            if (target == obj) {
                return "h_" + std::to_string(it->id);
            }
            ++it;
        }

        while (entries_.size() >= maxCapacity_) {
            entries_.pop_front();
        }

        GcWeakRef<Il2CppObject> weak(obj);
        if (!weak.Valid()) {
            return {};
        }

        const uint64_t id = nextId_++;
        entries_.push_back(Entry{id, std::move(weak)});
        return "h_" + std::to_string(id);
    }

    Il2CppObject* Resolve(std::string_view handleId) {
        uint64_t id = 0;
        if (!ParseHandleId(handleId, id)) {
            return nullptr;
        }
        std::lock_guard lock(mutex_);
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->id == id) {
                Il2CppObject* ptr = it->weakRef.Get();
                if (!ptr) {
                    entries_.erase(it);
                    return nullptr;
                }
                return ptr;
            }
        }
        return nullptr;
    }

    std::vector<std::pair<std::string, Il2CppObject*>> ListLive() {
        std::vector<std::pair<std::string, Il2CppObject*>> out;
        std::lock_guard lock(mutex_);
        for (auto it = entries_.begin(); it != entries_.end(); ) {
            Il2CppObject* ptr = it->weakRef.Get();
            if (!ptr) {
                it = entries_.erase(it);
                continue;
            }
            out.emplace_back("h_" + std::to_string(it->id), ptr);
            ++it;
        }
        return out;
    }

    uint32_t Count() {
        std::lock_guard lock(mutex_);
        return static_cast<uint32_t>(entries_.size());
    }

    uint32_t MaxCapacity() const noexcept {
        return maxCapacity_;
    }

    void Clear() {
        std::lock_guard lock(mutex_);
        entries_.clear();
    }

private:
    struct Entry {
        uint64_t                id = 0;
        GcWeakRef<Il2CppObject> weakRef;
    };

    static bool ParseHandleId(std::string_view sv, uint64_t& outId) noexcept {
        if (sv.size() < 3u || sv[0] != 'h' || sv[1] != '_') return false;
        const std::string_view digits = sv.substr(2u);
        uint64_t parsed = 0;
        const auto res = std::from_chars(digits.data(), digits.data() + digits.size(), parsed, 10);
        if (res.ec != std::errc{} || res.ptr != digits.data() + digits.size() || parsed == 0u) {
            return false;
        }
        outId = parsed;
        return true;
    }

    std::mutex        mutex_;
    std::deque<Entry> entries_;
    uint64_t          nextId_      = 1u;
    uint32_t          maxCapacity_ = 2048u;
};

// =============================================================================
// Unity Main-Thread / Attached-Thread Safe Execution Bridge
// =============================================================================
template <typename Fn>
bool RunOnUnityOrAttached(Fn&& fn, uint32_t timeoutMs) {
    if (Dispatcher::HasMainThread() && !Dispatcher::IsMainThread()) {
        return Dispatcher::RunSync([&fn]() { fn(); }, timeoutMs);
    }
    ThreadGuard guard;
    fn();
    return true;
}

// =============================================================================
// C++20 Sx::Mirror Code Generator (Used by class.inspect & query.run)
// =============================================================================
std::string SanitizeCppIdent(std::string_view raw, std::string_view fallbackPrefix, size_t index) {
    // Strip C# auto-property backing field pattern `<Name>k__BackingField`
    if (raw.size() > 16u && raw.front() == '<') {
        const size_t close = raw.find(">k__BackingField");
        if (close != std::string_view::npos && close > 1u) {
            raw = raw.substr(1u, close - 1u);
        }
    }
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (std::isalnum(c) || c == '_') {
            out.push_back(static_cast<char>(c));
        } else if (c == '.') {
            out.push_back('_');
        }
    }
    if (out.empty() || std::isdigit(static_cast<unsigned char>(out[0]))) {
        out = std::string(fallbackPrefix) + "_" + std::to_string(index);
    }
    // Avoid C++ keywords
    if (out == "class" || out == "struct" || out == "default" || out == "operator" ||
        out == "delete" || out == "new" || out == "template" || out == "typename" ||
        out == "register" || out == "switch" || out == "case" || out == "static") {
        out.push_back('_');
    }
    return out;
}

std::string MapIl2CppTypeToCpp(const Type& t) {
    if (!t.Valid()) return "Sx::Object";
    if (t.IsByRef()) return "void*";
    switch (t.Kind()) {
        case TypeEnum::Void:    return "void";
        case TypeEnum::Boolean: return "bool";
        case TypeEnum::Char:    return "char16_t";
        case TypeEnum::I1:      return "int8_t";
        case TypeEnum::U1:      return "uint8_t";
        case TypeEnum::I2:      return "int16_t";
        case TypeEnum::U2:      return "uint16_t";
        case TypeEnum::I4:      return "int32_t";
        case TypeEnum::U4:      return "uint32_t";
        case TypeEnum::I8:      return "int64_t";
        case TypeEnum::U8:      return "uint64_t";
        case TypeEnum::R4:      return "float";
        case TypeEnum::R8:      return "double";
        case TypeEnum::String:  return "std::string";
        case TypeEnum::I:       return "intptr_t";
        case TypeEnum::U:       return "uintptr_t";
        case TypeEnum::Ptr:
        case TypeEnum::FnPtr:   return "void*";
        case TypeEnum::ValueType:
        case TypeEnum::Enum: {
            const Class c = t.GetClass();
            if (c.Valid()) {
                if (c.IsEnum()) return "int32_t";
                const std::string fn = c.FullName();
                if (fn == "UnityEngine.Vector2")    return "Sx::Unity::Vector2";
                if (fn == "UnityEngine.Vector3")    return "Sx::Unity::Vector3";
                if (fn == "UnityEngine.Vector4")    return "Sx::Unity::Vector4";
                if (fn == "UnityEngine.Quaternion") return "Sx::Unity::Quaternion";
                if (fn == "UnityEngine.Color")      return "Sx::Unity::Color";
                if (fn == "UnityEngine.Color32")    return "Sx::Unity::Color32";
                if (fn == "UnityEngine.Rect")       return "Sx::Unity::Rect";
                if (fn == "UnityEngine.Bounds")     return "Sx::Unity::Bounds";
                if (fn == "UnityEngine.Matrix4x4")  return "Sx::Unity::Matrix4x4";
            }
            return "Sx::Object";
        }
        default: {
            const Class c = t.GetClass();
            if (c.Valid()) {
                const std::string fn = c.FullName();
                if (fn == "UnityEngine.Transform")  return "Sx::Unity::Transform";
                if (fn == "UnityEngine.GameObject") return "Sx::Unity::GameObject";
                if (fn == "UnityEngine.Component")  return "Sx::Unity::Component";
                if (fn == "UnityEngine.Behaviour")  return "Sx::Unity::Behaviour";
                if (fn == "UnityEngine.Camera")     return "Sx::Unity::Camera";
            }
            return "Sx::Object";
        }
    }
}

std::string EscapeCppStringLiteral(std::string_view sv) {
    std::string out;
    out.reserve(sv.size() + 4u);
    for (char c : sv) {
        if (c == '\\') out.append("\\\\");
        else if (c == '"') out.append("\\\"");
        else if (c == '\n') out.append("\\n");
        else if (c == '\r') out.append("\\r");
        else out.push_back(c);
    }
    return out;
}

std::string GenerateMirrorCode(Class cls) {
    if (!cls.Valid()) return {};

    const Image img = cls.GetImage();
    const std::string imgName = img.Valid() ? std::string(img.Name()) : std::string{};
    const std::string fullName = cls.FullName();
    const std::string_view rawName = cls.Name();
    const bool obfClass = IsObfuscated(rawName);
    const std::string cppStruct = obfClass
        ? std::string("ObfClassMirror")
        : SanitizeCppIdent(rawName, "ClassMirror", 0);

    std::string baseMirror = "Sx::Object";
    const Class parent = cls.Parent();
    if (parent.Valid()) {
        const std::string pFull = parent.FullName();
        if (pFull == "UnityEngine.MonoBehaviour" || pFull == "UnityEngine.Behaviour") {
            baseMirror = "Sx::Unity::Behaviour";
        } else if (pFull == "UnityEngine.Component") {
            baseMirror = "Sx::Unity::Component";
        }
    }

    std::string code;
    code.reserve(1024u);
    code.append("struct " + cppStruct + " : Sx::Mirror<" + cppStruct);
    if (baseMirror != "Sx::Object") {
        code.append(", " + baseMirror);
    }
    code.append("> {\n");

    if (obfClass) {
        code.append("    SX_MIRROR_CLASS(\"" + EscapeCppStringLiteral(imgName) + "\",\n");
        code.append("        Sx::ClassQuery()");
        if (parent.Valid() && !IsObfuscated(parent.Name())) {
            code.append(".Inherits(\"" + EscapeCppStringLiteral(parent.FullName()) + "\")");
        }
        const auto fields = cls.Fields();
        code.append(".HasFieldCount(" + std::to_string(fields.size()) + ")");
        code.append(");\n");
    } else {
        code.append("    SX_MIRROR_CLASS(\"" + EscapeCppStringLiteral(imgName) + "\", \"" +
                    EscapeCppStringLiteral(fullName) + "\");\n");
    }

    // Fields (up to 24)
    const auto fields = cls.Fields();
    size_t fIdx = 0;
    for (const Field& f : fields) {
        if (fIdx >= 24u) break;
        if (f.IsLiteral()) continue;
        const std::string_view fn = f.Name();
        const std::string cppType = MapIl2CppTypeToCpp(f.GetType());
        const bool obfField = IsObfuscated(fn);
        const std::string cppName = obfField
            ? ("Field_" + std::to_string(fIdx))
            : SanitizeCppIdent(fn, "Field", fIdx);
        const char* macro = f.IsStatic() ? "SX_MIRROR_STATIC_FIELD" : "SX_MIRROR_FIELD";

        code.append("    ");
        code.append(macro);
        code.append("(" + cppType + ", " + cppName + ", ");
        if (obfField) {
            code.append("Sx::FieldQuery().PatternContains(\"" + EscapeCppStringLiteral(f.Pattern()) + "\")");
        } else {
            code.append("\"" + EscapeCppStringLiteral(fn) + "\"");
        }
        code.append(");\n");
        ++fIdx;
    }

    // Methods (up to 24, skip special constructors)
    const auto methods = cls.Methods();
    size_t mIdx = 0;
    for (const Method& m : methods) {
        if (mIdx >= 24u) break;
        const std::string_view mn = m.Name();
        if (mn == ".ctor" || mn == ".cctor") continue;

        const std::string retType = MapIl2CppTypeToCpp(m.ReturnType());
        const bool obfMethod = IsObfuscated(mn);
        const std::string cppName = obfMethod
            ? ("Method_" + std::to_string(mIdx))
            : SanitizeCppIdent(mn, "Method", mIdx);
        const char* macro = m.IsStatic() ? "SX_MIRROR_STATIC_METHOD" : "SX_MIRROR_METHOD";

        std::string paramsTuple = "(";
        const uint32_t pc = m.ParamCount();
        for (uint32_t p = 0; p < pc; ++p) {
            if (p > 0u) paramsTuple.append(", ");
            paramsTuple.append(MapIl2CppTypeToCpp(m.ParamType(p)));
        }
        paramsTuple.push_back(')');

        code.append("    ");
        code.append(macro);
        code.append("(" + retType + ", " + cppName + ", " + paramsTuple + ", ");
        if (obfMethod) {
            code.append("Sx::MethodQuery().PatternContains(\"" + EscapeCppStringLiteral(m.Pattern()) + "\")");
        } else {
            code.append("\"" + EscapeCppStringLiteral(mn) + "\"");
        }
        code.append(");\n");
        ++mIdx;
    }

    code.append("};\n");
    return code;
}

// =============================================================================
// Field Value Reading & Typed Editing Helpers for object.inspect / setField
// =============================================================================
const char* TypeEnumToString(TypeEnum te) noexcept {
    switch (te) {
        case TypeEnum::Void:        return "Void";
        case TypeEnum::Boolean:     return "Boolean";
        case TypeEnum::Char:        return "Char";
        case TypeEnum::I1:          return "SByte";
        case TypeEnum::U1:          return "Byte";
        case TypeEnum::I2:          return "Int16";
        case TypeEnum::U2:          return "UInt16";
        case TypeEnum::I4:          return "Int32";
        case TypeEnum::U4:          return "UInt32";
        case TypeEnum::I8:          return "Int64";
        case TypeEnum::U8:          return "UInt64";
        case TypeEnum::R4:          return "Single";
        case TypeEnum::R8:          return "Double";
        case TypeEnum::String:      return "String";
        case TypeEnum::Ptr:         return "Ptr";
        case TypeEnum::ByRef:       return "ByRef";
        case TypeEnum::ValueType:   return "ValueType";
        case TypeEnum::Class:       return "Class";
        case TypeEnum::Array:       return "Array";
        case TypeEnum::GenericInst: return "GenericInst";
        case TypeEnum::I:           return "IntPtr";
        case TypeEnum::U:           return "UIntPtr";
        case TypeEnum::FnPtr:       return "FnPtr";
        case TypeEnum::Object:      return "Object";
        case TypeEnum::SzArray:     return "SzArray";
        case TypeEnum::Enum:        return "Enum";
        default:                    return "Other";
    }
}

std::string ReadManagedStringUtf8(const Exports& ex, Il2CppString* str) {
    if (!str || !ex.il2cpp_string_length || !ex.il2cpp_string_chars) return {};
    const int32_t len = ex.il2cpp_string_length(str);
    if (len <= 0 || len > 1048576) return {};
    const Il2CppChar* chars = ex.il2cpp_string_chars(str);
    if (!chars) return {};

    std::string out;
    out.reserve(static_cast<size_t>(len));
    for (int32_t i = 0; i < len; ++i) {
        const uint32_t u = static_cast<uint32_t>(chars[i]);
        if (u >= 0xD800u && u <= 0xDBFFu && (i + 1) < len) {
            const uint32_t lo = static_cast<uint32_t>(chars[i + 1]);
            if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                AppendUtf8(out, 0x10000u + (((u - 0xD800u) << 10u) | (lo - 0xDC00u)));
                ++i;
                continue;
            }
        }
        AppendUtf8(out, u);
    }
    return out;
}

TypeEnum ResolveEffectivePrimitiveKind(const Exports& ex, const Il2CppType* fType) noexcept {
    if (!fType || !ex.il2cpp_type_get_type) return TypeEnum::End;
    const auto te = static_cast<TypeEnum>(ex.il2cpp_type_get_type(fType) & 0xFF);
    if (te == TypeEnum::ValueType || te == TypeEnum::Enum) {
        Il2CppClass* cls = ex.il2cpp_class_from_type ? ex.il2cpp_class_from_type(fType) : nullptr;
        if (cls && ex.il2cpp_class_is_enum && ex.il2cpp_class_is_enum(cls)) {
            if (ex.il2cpp_class_enum_basetype) {
                if (const Il2CppType* base = ex.il2cpp_class_enum_basetype(cls)) {
                    return static_cast<TypeEnum>(ex.il2cpp_type_get_type(base) & 0xFF);
                }
            }
            return TypeEnum::I4;
        }
    }
    return te;
}

template <typename T>
T ReadRaw(const void* p) noexcept {
    T val{};
    std::memcpy(&val, p, sizeof(T));
    return val;
}

std::string FormatFieldValueJson(const Exports& ex,
                                 const Il2CppType* fType,
                                 const void* addr,
                                 HandleTable& handles,
                                 bool& outEditable,
                                 std::string& outChildHandle) {
    outEditable = false;
    outChildHandle.clear();
    if (!fType || !addr || !ex.il2cpp_type_get_type) return "null";

    const auto rawKind = static_cast<TypeEnum>(ex.il2cpp_type_get_type(fType) & 0xFF);
    const TypeEnum effKind = ResolveEffectivePrimitiveKind(ex, fType);
    char buf[64]{};

    switch (effKind) {
        case TypeEnum::Boolean:
            outEditable = true;
            return (ReadRaw<uint8_t>(addr) != 0u) ? "true" : "false";
        case TypeEnum::I1:
            outEditable = true;
            std::snprintf(buf, sizeof(buf), "%" PRId8, ReadRaw<int8_t>(addr));
            return buf;
        case TypeEnum::U1:
            outEditable = true;
            std::snprintf(buf, sizeof(buf), "%" PRIu8, ReadRaw<uint8_t>(addr));
            return buf;
        case TypeEnum::Char:
        case TypeEnum::U2:
            outEditable = true;
            std::snprintf(buf, sizeof(buf), "%" PRIu16, ReadRaw<uint16_t>(addr));
            return buf;
        case TypeEnum::I2:
            outEditable = true;
            std::snprintf(buf, sizeof(buf), "%" PRId16, ReadRaw<int16_t>(addr));
            return buf;
        case TypeEnum::I4:
            outEditable = true;
            std::snprintf(buf, sizeof(buf), "%" PRId32, ReadRaw<int32_t>(addr));
            return buf;
        case TypeEnum::U4:
            outEditable = true;
            std::snprintf(buf, sizeof(buf), "%" PRIu32, ReadRaw<uint32_t>(addr));
            return buf;
        case TypeEnum::I8:
            outEditable = true;
            std::snprintf(buf, sizeof(buf), "%" PRId64, ReadRaw<int64_t>(addr));
            return buf;
        case TypeEnum::U8:
            outEditable = true;
            std::snprintf(buf, sizeof(buf), "%" PRIu64, ReadRaw<uint64_t>(addr));
            return buf;
        case TypeEnum::R4: {
            outEditable = true;
            const float f = ReadRaw<float>(addr);
            if (!std::isfinite(f)) return JsonString(std::isnan(f) ? "NaN" : (f > 0 ? "Infinity" : "-Infinity"));
            std::snprintf(buf, sizeof(buf), "%.7g", static_cast<double>(f));
            return buf;
        }
        case TypeEnum::R8: {
            outEditable = true;
            const double d = ReadRaw<double>(addr);
            if (!std::isfinite(d)) return JsonString(std::isnan(d) ? "NaN" : (d > 0 ? "Infinity" : "-Infinity"));
            std::snprintf(buf, sizeof(buf), "%.12g", d);
            return buf;
        }
        case TypeEnum::String: {
            outEditable = true;
            Il2CppString* str = ReadRaw<Il2CppString*>(addr);
            if (!str) return "null";
            return JsonString(ReadManagedStringUtf8(ex, str));
        }
        case TypeEnum::Class:
        case TypeEnum::Object:
        case TypeEnum::SzArray:
        case TypeEnum::Array:
        case TypeEnum::GenericInst: {
            if (rawKind == TypeEnum::GenericInst) {
                Il2CppClass* k = ex.il2cpp_class_from_type ? ex.il2cpp_class_from_type(fType) : nullptr;
                if (k && ex.il2cpp_class_is_valuetype && ex.il2cpp_class_is_valuetype(k)) {
                    return JsonString("<struct " + Class(k).FullName() + ">");
                }
            }
            Il2CppObject* refObj = ReadRaw<Il2CppObject*>(addr);
            if (!refObj) return "null";
            outChildHandle = handles.Issue(refObj);
            Il2CppClass* objCls = ex.il2cpp_object_get_class ? ex.il2cpp_object_get_class(refObj) : nullptr;
            const std::string label = objCls ? Class(objCls).FullName() : std::string("Object");
            return JsonString("<" + label + (outChildHandle.empty() ? "" : (" " + outChildHandle)) + ">");
        }
        case TypeEnum::ValueType: {
            Il2CppClass* k = ex.il2cpp_class_from_type ? ex.il2cpp_class_from_type(fType) : nullptr;
            return JsonString("<struct " + (k ? Class(k).FullName() : std::string("ValueType")) + ">");
        }
        default:
            return JsonString(std::string("<") + TypeEnumToString(rawKind) + ">");
    }
}

bool WriteTypedFieldValue(const Exports& ex,
                          Il2CppObject* instance,
                          FieldInfo* field,
                          bool isStatic,
                          const JsonValue& val,
                          HandleTable& handles,
                          std::string& outError) {
    const Il2CppType* fType = ex.il2cpp_field_get_type ? ex.il2cpp_field_get_type(field) : nullptr;
    if (!fType || !ex.il2cpp_type_get_type) {
        outError = "Field type metadata unavailable";
        return false;
    }

    const TypeEnum effKind = ResolveEffectivePrimitiveKind(ex, fType);
    const size_t offset = ex.il2cpp_field_get_offset ? ex.il2cpp_field_get_offset(field) : 0u;
    uint8_t* instAddr = (!isStatic && instance) ? (reinterpret_cast<uint8_t*>(instance) + offset) : nullptr;

    auto writeBytes = [&](const void* src, size_t sz) -> bool {
        if (isStatic) {
            if (!ex.il2cpp_field_static_set_value) {
                outError = "il2cpp_field_static_set_value unavailable";
                return false;
            }
            ex.il2cpp_field_static_set_value(field, const_cast<void*>(src));
            return true;
        }
        if (!instAddr) {
            outError = "Null object instance";
            return false;
        }
        std::memcpy(instAddr, src, sz);
        return true;
    };

    auto writeRef = [&](void* refPtr) -> bool {
        if (isStatic) {
            if (!ex.il2cpp_field_static_set_value) {
                outError = "il2cpp_field_static_set_value unavailable";
                return false;
            }
            void* copy = refPtr;
            ex.il2cpp_field_static_set_value(field, &copy);
            return true;
        }
        if (!instAddr || !instance) {
            outError = "Null object instance";
            return false;
        }
        GcWriteField(instance, reinterpret_cast<void**>(instAddr), refPtr);
        return true;
    };

    switch (effKind) {
        case TypeEnum::Boolean: {
            uint8_t b = 0;
            if (val.IsBool()) {
                b = val.boolVal ? 1u : 0u;
            } else {
                int64_t iv = 0;
                if (val.TryAsInt64(iv) && (iv == 0 || iv == 1)) {
                    b = static_cast<uint8_t>(iv);
                } else {
                    outError = "Type mismatch: expected boolean";
                    return false;
                }
            }
            return writeBytes(&b, sizeof(b));
        }
        case TypeEnum::I1: {
            int64_t iv = 0;
            if (!val.TryAsInt64(iv) || iv < -128 || iv > 127) { outError = "Type mismatch: expected int8"; return false; }
            const int8_t v = static_cast<int8_t>(iv);
            return writeBytes(&v, sizeof(v));
        }
        case TypeEnum::U1: {
            uint64_t uv = 0;
            if (!val.TryAsUint64(uv) || uv > 255u) { outError = "Type mismatch: expected uint8"; return false; }
            const uint8_t v = static_cast<uint8_t>(uv);
            return writeBytes(&v, sizeof(v));
        }
        case TypeEnum::I2: {
            int64_t iv = 0;
            if (!val.TryAsInt64(iv) || iv < -32768 || iv > 32767) { outError = "Type mismatch: expected int16"; return false; }
            const int16_t v = static_cast<int16_t>(iv);
            return writeBytes(&v, sizeof(v));
        }
        case TypeEnum::Char:
        case TypeEnum::U2: {
            uint64_t uv = 0;
            if (!val.TryAsUint64(uv) || uv > 65535u) { outError = "Type mismatch: expected uint16"; return false; }
            const uint16_t v = static_cast<uint16_t>(uv);
            return writeBytes(&v, sizeof(v));
        }
        case TypeEnum::I4: {
            int64_t iv = 0;
            if (!val.TryAsInt64(iv) || iv < (std::numeric_limits<int32_t>::min)() || iv > (std::numeric_limits<int32_t>::max)()) {
                outError = "Type mismatch: expected int32";
                return false;
            }
            const int32_t v = static_cast<int32_t>(iv);
            return writeBytes(&v, sizeof(v));
        }
        case TypeEnum::U4: {
            uint64_t uv = 0;
            if (!val.TryAsUint64(uv) || uv > 0xFFFFFFFFull) { outError = "Type mismatch: expected uint32"; return false; }
            const uint32_t v = static_cast<uint32_t>(uv);
            return writeBytes(&v, sizeof(v));
        }
        case TypeEnum::I8: {
            int64_t iv = 0;
            if (!val.TryAsInt64(iv)) { outError = "Type mismatch: expected int64"; return false; }
            return writeBytes(&iv, sizeof(iv));
        }
        case TypeEnum::U8: {
            uint64_t uv = 0;
            if (!val.TryAsUint64(uv)) { outError = "Type mismatch: expected uint64"; return false; }
            return writeBytes(&uv, sizeof(uv));
        }
        case TypeEnum::R4: {
            double dv = 0.0;
            if (!val.TryAsDouble(dv) || !std::isfinite(dv)) { outError = "Type mismatch: expected float"; return false; }
            const float v = static_cast<float>(dv);
            return writeBytes(&v, sizeof(v));
        }
        case TypeEnum::R8: {
            double dv = 0.0;
            if (!val.TryAsDouble(dv) || !std::isfinite(dv)) { outError = "Type mismatch: expected double"; return false; }
            return writeBytes(&dv, sizeof(dv));
        }
        case TypeEnum::String: {
            if (val.IsNull()) {
                return writeRef(nullptr);
            }
            if (!val.IsString()) {
                outError = "Type mismatch: expected string or null";
                return false;
            }
            if (!ex.il2cpp_string_new_len) {
                outError = "il2cpp_string_new_len unavailable";
                return false;
            }
            Il2CppString* managed = ex.il2cpp_string_new_len(
                val.strVal.data(), static_cast<uint32_t>(val.strVal.size()));
            return writeRef(managed);
        }
        case TypeEnum::Class:
        case TypeEnum::Object:
        case TypeEnum::GenericInst: {
            if (val.IsNull()) {
                return writeRef(nullptr);
            }
            if (!val.IsString()) {
                outError = "Type mismatch: expected opaque handle string ('h_...') or null";
                return false;
            }
            Il2CppObject* targetObj = handles.Resolve(val.strVal);
            if (!targetObj) {
                outError = "Invalid or expired handle value for reference field";
                return false;
            }
            Il2CppClass* fieldCls = ex.il2cpp_class_from_type ? ex.il2cpp_class_from_type(fType) : nullptr;
            Il2CppClass* valCls   = ex.il2cpp_object_get_class ? ex.il2cpp_object_get_class(targetObj) : nullptr;
            if (fieldCls && valCls && ex.il2cpp_class_is_assignable_from &&
                !ex.il2cpp_class_is_assignable_from(fieldCls, valCls)) {
                outError = "Type mismatch: handle object is not assignable to field type";
                return false;
            }
            return writeRef(targetObj);
        }
        default:
            outError = std::string("Field type '") + TypeEnumToString(effKind) + "' is read-only over RPC";
            return false;
    }
}

// =============================================================================
// Embedded Self-Contained Zero-CDN SxExplorer HTML/JS/CSS UI (~14 KB)
// Split across multiple raw string literals so MSVC C2026 (16380B cap) is never hit.
// =============================================================================
const std::string& GetExplorerHtml() {
    static const std::string kHtml = []() {
        std::string s;
        s.reserve(16384u);

        s.append(R"SXHEAD(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>SxIL2CPP DevBridge Explorer</title>
<style>
:root{--bg:#0d1117;--panel:#161b22;--border:#30363d;--fg:#e6edf3;--muted:#8b949e;--acc:#58a6ff;--ok:#3fb950;--warn:#d29922;--err:#f85149;--code:#0b0f14}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--fg);font:13px/1.45 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif}
header{display:flex;align-items:center;gap:12px;padding:10px 16px;background:var(--panel);border-bottom:1px solid var(--border);flex-wrap:wrap}
header h1{margin:0;font-size:15px;font-weight:600;color:var(--acc)}
.pill{padding:2px 8px;border-radius:12px;font-size:11px;font-weight:600;background:#21262d;border:1px solid var(--border)}
.pill.ok{color:var(--ok);border-color:#238636}.pill.err{color:var(--err);border-color:#da3633}
nav{display:flex;gap:4px;padding:8px 16px 0;background:var(--panel);border-bottom:1px solid var(--border)}
nav button{background:none;border:none;border-bottom:2px solid transparent;color:var(--muted);padding:8px 14px;cursor:pointer;font-weight:600;font-size:13px}
nav button.active{color:var(--fg);border-bottom-color:var(--acc)}
main{padding:16px;max-width:1440px;margin:0 auto}
.tab{display:none}.tab.active{display:block}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(240px,1fr));gap:12px;margin-bottom:14px}
.split{display:grid;grid-template-columns:360px 1fr;gap:14px}
@media(max-width:900px){.split{grid-template-columns:1fr}}
.card{background:var(--panel);border:1px solid var(--border);border-radius:8px;padding:12px;margin-bottom:12px}
.card h2{margin:0 0 8px;font-size:13px;text-transform:uppercase;letter-spacing:.4px;color:var(--muted)}
.kv{display:flex;justify-content:space-between;padding:4px 0;border-bottom:1px solid #21262d;gap:8px}
.kv:last-child{border-bottom:none}.kv span:first-child{color:var(--muted)}
input,select,button.btn{background:#0d1117;color:var(--fg);border:1px solid var(--border);border-radius:6px;padding:6px 9px;font-size:12px}
button.btn{background:#21262d;cursor:pointer;font-weight:600}button.btn:hover{border-color:var(--acc)}
button.btn.primary{background:#1f6feb;border-color:#388bfd;color:#fff}
.row{display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin-bottom:8px}
table{width:100%;border-collapse:collapse;font-size:12px}
th,td{text-align:left;padding:6px 8px;border-bottom:1px solid #21262d;vertical-align:top}
th{color:var(--muted);font-weight:600}
tr.click:hover{background:#1f2937;cursor:pointer}
pre,code{font-family:ui-monospace,SFMono-Regular,Consolas,monospace;font-size:12px}
pre{background:var(--code);border:1px solid var(--border);border-radius:6px;padding:10px;overflow:auto;max-height:380px;margin:6px 0;white-space:pre-wrap;word-break:break-word}
.list{max-height:460px;overflow:auto;border:1px solid var(--border);border-radius:6px}
.list-item{padding:7px 10px;border-bottom:1px solid #21262d;cursor:pointer}
.list-item:hover,.list-item.sel{background:#1f2937}
.log-line{font-family:ui-monospace,Consolas,monospace;font-size:12px;padding:2px 6px;border-bottom:1px solid #161b22}
.lvl-error{color:var(--err)}.lvl-warn{color:var(--warn)}.lvl-info{color:var(--acc)}.lvl-debug,.lvl-trace{color:var(--muted)}
</style></head><body>
)SXHEAD");

        s.append(R"SXBODY(<header>
<h1>SxIL2CPP DevBridge</h1>
<span id="connPill" class="pill">Connecting...</span>
<span id="metaPill" class="pill">...</span>
<div style="margin-left:auto;display:flex;gap:6px;align-items:center">
<input id="tokInput" type="password" placeholder="Auth token (optional)" style="width:170px">
<button class="btn" onclick="applyToken()">Apply</button>
<button class="btn primary" onclick="refreshAll()">Refresh</button>
</div></header>
<nav>
<button class="active" onclick="showTab('overview',this)">Overview &amp; Hooks</button>
<button onclick="showTab('explorer',this)">Class &amp; Query Explorer</button>
<button onclick="showTab('logs',this)">Live Logs</button>
<button onclick="showTab('dump',this)">Dump Download</button>
</nav>
<main>
<section id="tab-overview" class="tab active">
<div class="grid">
<div class="card"><h2>Runtime Info</h2><div id="infoBox">Loading...</div></div>
<div class="card"><h2>Hook Telemetry (Titanox / Backend)</h2><div id="telBox">Loading...</div></div>
<div class="card"><h2>DevBridge Status</h2><div id="srvBox">Loading...</div></div>
</div>
<div class="card"><h2>Active Hooks</h2>
<table><thead><tr><th>Name</th><th>Target</th><th>Detour</th><th>Original</th><th>State</th></tr></thead>
<tbody id="hooksBody"><tr><td colspan="5">Loading...</td></tr></tbody></table></div>
<div class="card"><h2>Scenes &amp; Live GC-Safe Object Inspector</h2>
<div class="row"><button class="btn" onclick="loadScenes()">Load Scenes</button><button class="btn" onclick="loadHandles()">Registered Handles</button></div>
<div class="split">
<div class="list" id="sceneList" style="max-height:300px"></div>
<div><div id="objInspector"><span style="color:var(--muted)">Select a scene object or handle to inspect safely via weak GC handle.</span></div></div>
</div></div>
</section>

<section id="tab-explorer" class="tab">
<div class="card"><h2>Search &amp; Structural ClassQuery Builder</h2>
<div class="row">
<select id="imgSelect"><option value="">All Images</option></select>
<input id="qText" placeholder="Search class name / namespace / pattern..." style="min-width:220px" onkeydown="if(event.key==='Enter')searchClasses()">
<button class="btn primary" onclick="searchClasses()">Search</button>
<input id="qInherits" placeholder="Inherits (e.g. MonoBehaviour)" style="width:180px">
<input id="qFieldTypes" placeholder="Field types (comma: Single,Int32)" style="width:210px">
<input id="qMethod" placeholder="Has method name..." style="width:150px">
<button class="btn" onclick="runQuery()">Run ClassQuery</button>
</div></div>
<div class="split">
<div class="card"><h2>Matches (<span id="matchCount">0</span>)</h2><div class="list" id="classList"></div></div>
<div>
<div class="card"><div class="row" style="justify-content:space-between;margin:0"><h2 style="margin:0">Sx::Mirror C++20 Codegen</h2>
<button class="btn" onclick="copyMirror()">Copy C++20</button></div>
<pre id="mirrorCode">// Select a class or run a ClassQuery to generate Sx::Mirror C++20 code.</pre></div>
<div class="card"><h2>Class Metadata (<span id="clsTitle">none</span>)</h2><div id="clsDetails">Select a class on the left.</div></div>
</div></div>
</section>

<section id="tab-logs" class="tab">
<div class="card">
<div class="row">
<input id="logFilter" placeholder="Filter logs..." oninput="renderLogs()" style="min-width:220px">
<select id="logLvl" onchange="renderLogs()"><option value="0">All Levels</option><option value="1">Debug+</option><option value="2">Info+</option><option value="3">Warn+</option><option value="4">Error</option></select>
<button class="btn" onclick="loadLogs()">Reload Recent</button>
<button class="btn" onclick="logEntries=[];renderLogs()">Clear</button>
</div>
<div id="logBox" style="background:var(--code);border:1px solid var(--border);border-radius:6px;max-height:540px;overflow:auto;padding:6px"></div>
</div></section>

<section id="tab-dump" class="tab">
<div class="card"><h2>Stream Runtime Dump Over HTTP</h2>
<div class="row">
<input id="dumpImg" placeholder="Optional image filter (e.g. Assembly-CSharp)" style="min-width:260px">
<button class="btn primary" onclick="downloadDump('advanced')">Download Advanced Dump (.cs)</button>
<button class="btn" onclick="downloadDump('normal')">Download Normal Dump (.cs)</button>
<button class="btn" onclick="downloadDump('json')">Download Streamed JSON (.json)</button>
</div>
<p style="color:var(--muted);margin:6px 0 0">Dumps stream cleanly chunk-by-chunk over HTTP. When auth is enabled, your token is attached automatically.</p>
<div id="dumpStatus" style="margin-top:8px;color:var(--acc)"></div>
</div></section>
</main>
)SXBODY");

        s.append(R"SXJS(<script>
let token = new URLSearchParams(location.search).get('token') || '';
document.getElementById('tokInput').value = token;
let ws = null, rpcId = 1, pending = new Map(), logEntries = [];
const lvlRank = {trace:0,debug:1,info:2,warn:3,error:4};
function esc(s){return String(s??'').replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]))}
function applyToken(){token=document.getElementById('tokInput').value.trim();connectWs();refreshAll();}
function showTab(name,btn){document.querySelectorAll('.tab').forEach(t=>t.classList.remove('active'));document.getElementById('tab-'+name).classList.add('active');document.querySelectorAll('nav button').forEach(b=>b.classList.remove('active'));if(btn)btn.classList.add('active');}
async function rpc(method,params={}){
  const id = rpcId++;
  if(ws && ws.readyState===1){
    return new Promise((res,rej)=>{
      pending.set(id,{res,rej});
      ws.send(JSON.stringify({jsonrpc:'2.0',id,method,params}));
      setTimeout(()=>{if(pending.has(id)){pending.delete(id);rej(new Error('WS timeout'))}},15000);
    });
  }
  const hdrs={'Content-Type':'application/json'};
  if(token) hdrs['Authorization']='Bearer '+token;
  const r = await fetch('/rpc',{method:'POST',headers:hdrs,body:JSON.stringify({jsonrpc:'2.0',id,method,params})});
  if(!r.ok) throw new Error('HTTP '+r.status);
  const j = await r.json();
  if(j.error) throw new Error(j.error.message||'RPC error');
  return j.result;
}
function connectWs(){
  if(ws){try{ws.close()}catch{}}
  const proto = location.protocol==='https:'?'wss':'ws';
  const qs = token ? '?token='+encodeURIComponent(token) : '';
  const pill = document.getElementById('connPill');
  try{
    ws = new WebSocket(`${proto}://${location.host}/ws${qs}`);
    ws.onopen=()=>{pill.textContent='WS Connected';pill.className='pill ok';};
    ws.onclose=()=>{pill.textContent='HTTP Fallback';pill.className='pill';};
    ws.onerror=()=>{pill.textContent='WS Error';pill.className='pill err';};
    ws.onmessage=(ev)=>{
      try{
        const m = JSON.parse(ev.data);
        if(m.id!==undefined && pending.has(m.id)){
          const p=pending.get(m.id);pending.delete(m.id);
          if(m.error) p.rej(new Error(m.error.message||'RPC error')); else p.res(m.result);
        } else if(m.method==='event.log' && m.params){
          logEntries.push(m.params);
          if(logEntries.length>500) logEntries.shift();
          renderLogs();
        }
      }catch{}
    };
  }catch{pill.textContent='HTTP Only';}
}
function kvHtml(pairs){return pairs.map(([k,v])=>`<div class="kv"><span>${esc(k)}</span><span><code>${esc(v)}</code></span></div>`).join('');}
async function refreshAll(){
  try{
    const [info,tel,hooks] = await Promise.all([rpc('info'),rpc('hooks.telemetry'),rpc('hooks.list')]);
    document.getElementById('metaPill').textContent = `${info.platform} ${info.arch} | ${info.initialized?'Ready':'Idle'} | ${info.moduleBase}`;
    document.getElementById('infoBox').innerHTML = kvHtml([
      ['Platform / Arch', info.platform+' / '+info.arch],
      ['Initialized', info.initialized],['Module Base', info.moduleBase],
      ['Main Thread', info.mainThreadAttached],['Layout', info.layoutSummary||'not probed']
    ]);
    document.getElementById('telBox').innerHTML = kvHtml([
      ['Backend', tel.backend],['Active Hooks', tel.activeHooks],
      ['HW Slots (Titanox)', `${tel.activeHwHooks} / ${tel.maxHwHooks}`],
      ['Exceptions Handled', tel.exceptionsHandled],['Stray / Foreign BPs', `${tel.strayBreakpoints} / ${tel.foreignBreakpoints}`]
    ]);
    const db = info.devBridge||{};
    document.getElementById('srvBox').innerHTML = kvHtml([
      ['Listen', `${db.bindAddress}:${db.boundPort}`],['Auth Required', db.authRequired],
      ['Clients (WS)', `${db.activeClients} (${db.wsClients})`],
      ['GC Handles', `${db.activeHandles} / ${db.maxHandles}`],['Requests Served', db.requestsServed]
    ]);
    const hb = document.getElementById('hooksBody');
    hb.innerHTML = (hooks.hooks&&hooks.hooks.length)
      ? hooks.hooks.map(h=>`<tr><td>${esc(h.name)}</td><td><code>${esc(h.target)}</code></td><td><code>${esc(h.detour)}</code></td><td><code>${esc(h.original)}</code></td><td>${h.enabled?'ON':'OFF'}</td></tr>`).join('')
      : '<tr><td colspan="5" style="color:var(--muted)">No active hooks installed.</td></tr>';
    if(info.initialized){
      const imgs = await rpc('images.list');
      const sel = document.getElementById('imgSelect');
      const cur = sel.value;
      sel.innerHTML = '<option value="">All Images</option>' + (imgs.images||[]).map(i=>`<option value="${esc(i.name)}">${esc(i.name)} (${i.classCount})</option>`).join('');
      sel.value = cur;
    }
    await loadLogs();
  }catch(e){document.getElementById('infoBox').innerHTML='<span class="lvl-error">'+esc(e.message)+'</span>';}
}
async function searchClasses(){
  try{
    const res = await rpc('classes.search',{query:document.getElementById('qText').value,image:document.getElementById('imgSelect').value,limit:150});
    renderClassList(res.classes||[]);
  }catch(e){document.getElementById('classList').innerHTML='<div class="list-item lvl-error">'+esc(e.message)+'</div>';}
}
async function runQuery(){
  const p={image:document.getElementById('imgSelect').value,name:document.getElementById('qText').value,inherits:document.getElementById('qInherits').value,methodName:document.getElementById('qMethod').value};
  const ft=document.getElementById('qFieldTypes').value.trim();
  if(ft) p.fieldTypes = ft.split(',').map(x=>x.trim()).filter(Boolean);
  try{
    const res = await rpc('query.run',p);
    renderClassList(res.matches||[]);
    if(res.mirrorCode) document.getElementById('mirrorCode').textContent = res.mirrorCode;
  }catch(e){document.getElementById('classList').innerHTML='<div class="list-item lvl-error">'+esc(e.message)+'</div>';}
}
function renderClassList(list){
  document.getElementById('matchCount').textContent = list.length;
  const el = document.getElementById('classList');
  el.innerHTML = list.map(c=>`<div class="list-item" onclick='inspectClass(${JSON.stringify(c.image)},${JSON.stringify(c.fullName)})'><b>${esc(c.fullName)}</b><br><span style="color:var(--muted);font-size:11px">${esc(c.image)} | F:${c.fieldCount} M:${c.methodCount}</span></div>`).join('') || '<div class="list-item" style="color:var(--muted)">No classes matched.</div>';
}
async function inspectClass(image,fullName){
  try{
    const c = await rpc('class.inspect',{image,fullName});
    document.getElementById('clsTitle').textContent = c.fullName;
    document.getElementById('mirrorCode').textContent = c.mirrorCode || '';
    let h = kvHtml([['Image',c.image],['Parent',c.parent||'none'],['Size',c.instanceSize+'B'],['FieldPattern',c.fieldPattern||'']]);
    h += '<h2 style="margin-top:10px">Fields</h2><table><tr><th>Name</th><th>Type</th><th>Off</th><th>Pattern</th></tr>' +
      (c.fields||[]).map(f=>`<tr><td>${f.isStatic?'static ':''}${esc(f.name)}</td><td><code>${esc(f.type)}</code></td><td><code>${esc(f.offsetHex)}</code></td><td><code>${esc(f.pattern)}</code></td></tr>`).join('') + '</table>';
    h += '<h2 style="margin-top:10px">Methods</h2><table><tr><th>Signature</th><th>RVA</th><th>Pattern</th></tr>' +
      (c.methods||[]).map(m=>`<tr><td>${m.isStatic?'static ':''}<code>${esc(m.returnType)}</code> <b>${esc(m.name)}</b>(${(m.params||[]).map(p=>esc(p.type)).join(', ')})</td><td><code>${esc(m.rvaHex)}</code></td><td><code>${esc(m.pattern)}</code></td></tr>`).join('') + '</table>';
    document.getElementById('clsDetails').innerHTML = h;
  }catch(e){document.getElementById('clsDetails').innerHTML='<span class="lvl-error">'+esc(e.message)+'</span>';}
}
function copyMirror(){navigator.clipboard?.writeText(document.getElementById('mirrorCode').textContent);}
async function loadLogs(){try{const r=await rpc('logs.recent',{limit:200});logEntries=r.entries||[];renderLogs();}catch{}}
function renderLogs(){
  const flt=document.getElementById('logFilter').value.toLowerCase(), minL=parseInt(document.getElementById('logLvl').value,10);
  const box=document.getElementById('logBox');
  box.innerHTML = logEntries.filter(e=>(lvlRank[e.level]||0)>=minL && (!flt || (e.tag+' '+e.message).toLowerCase().includes(flt)))
    .map(e=>`<div class="log-line lvl-${esc(e.level)}">[${esc(e.level.toUpperCase())}] [${esc(e.tag)}] ${esc(e.message)}</div>`).join('');
  box.scrollTop = box.scrollHeight;
}
async function loadScenes(){
  const el=document.getElementById('sceneList');
  try{
    const r=await rpc('scenes.list');
    let h='';
    (r.scenes||[]).forEach(sc=>{
      h+=`<div class="list-item" style="background:#11161d"><b>Scene: ${esc(sc.name)}</b> (${sc.rootCount})</div>`;
      (sc.roots||[]).forEach(g=>{h+=`<div class="list-item" onclick="inspectObj('${esc(g.handle)}')">${esc(g.name)} <code style="color:var(--acc)">${esc(g.handle)}</code></div>`;});
    });
    el.innerHTML = h || '<div class="list-item" style="color:var(--muted)">No loaded Unity scenes.</div>';
  }catch(e){el.innerHTML='<div class="list-item lvl-error">'+esc(e.message)+'</div>';}
}
async function loadHandles(){
  const el=document.getElementById('sceneList');
  try{
    const r=await rpc('handles.list');
    el.innerHTML = (r.handles||[]).map(x=>`<div class="list-item" onclick="inspectObj('${esc(x.handle)}')"><code>${esc(x.handle)}</code> ${esc(x.class)}</div>`).join('') || '<div class="list-item" style="color:var(--muted)">No active handles.</div>';
  }catch(e){el.innerHTML='<div class="list-item lvl-error">'+esc(e.message)+'</div>';}
}
async function inspectObj(handle){
  const el=document.getElementById('objInspector');
  try{
    const o=await rpc('object.inspect',{handle});
    let h=`<div class="row"><b>${esc(o.class)}</b> <code>${esc(o.handle)}</code></div><table><tr><th>Field</th><th>Type</th><th>Value</th><th>Edit</th></tr>`;
    (o.fields||[]).forEach(f=>{
      const valStr = typeof f.value==='string'?f.value:JSON.stringify(f.value);
      const editCell = f.editable
        ? `<input id="ef_${esc(f.name)}" value="${esc(valStr)}" style="width:120px"> <button class="btn" onclick="setObjField('${esc(o.handle)}','${esc(f.name)}','${esc(f.typeKind)}')">Set</button>`
        : (f.childHandle ? `<button class="btn" onclick="inspectObj('${esc(f.childHandle)}')">Open ${esc(f.childHandle)}</button>` : '');
      h+=`<tr><td>${esc(f.name)}</td><td><code>${esc(f.type)}</code></td><td><code>${esc(valStr)}</code></td><td>${editCell}</td></tr>`;
    });
    h+='</table><pre>'+esc(o.dumpText||'')+'</pre>';
    el.innerHTML=h;
  }catch(e){el.innerHTML='<span class="lvl-error">'+esc(e.message)+'</span>';}
}
async function setObjField(handle,field,kind){
  const raw=document.getElementById('ef_'+field).value;
  let val=raw;
  if(kind==='Boolean') val=(raw==='true'||raw==='1');
  else if(kind==='Single'||kind==='Double') val=parseFloat(raw);
  else if(kind!=='String') val=parseInt(raw,10);
  try{await rpc('object.setField',{handle,field,value:val});await inspectObj(handle);}catch(e){alert(e.message);}
}
function downloadDump(mode){
  const img=document.getElementById('dumpImg').value.trim();
  let url='/dump?mode='+encodeURIComponent(mode);
  if(img) url+='&image='+encodeURIComponent(img);
  if(token) url+='&token='+encodeURIComponent(token);
  document.getElementById('dumpStatus').textContent='Streaming '+mode+' dump...';
  location.href=url;
}
connectWs();refreshAll();
</script></body></html>
)SXJS");

        return s;
    }();
    return kHtml;
}

// =============================================================================
// WebSocket Frame Builder & HTTP Response Builder
// =============================================================================
std::string BuildWsFrame(uint8_t opcode, std::string_view payload) {
    std::string frame;
    frame.reserve(payload.size() + 10u);
    frame.push_back(static_cast<char>(0x80u | (opcode & 0x0Fu))); // FIN=1
    const size_t len = payload.size();
    if (len < 126u) {
        frame.push_back(static_cast<char>(len));
    } else if (len <= 0xFFFFu) {
        frame.push_back(static_cast<char>(126u));
        frame.push_back(static_cast<char>((len >> 8u) & 0xFFu));
        frame.push_back(static_cast<char>(len & 0xFFu));
    } else {
        frame.push_back(static_cast<char>(127u));
        const uint64_t len64 = static_cast<uint64_t>(len);
        for (int shift = 56; shift >= 0; shift -= 8) {
            frame.push_back(static_cast<char>((len64 >> shift) & 0xFFu));
        }
    }
    frame.append(payload);
    return frame;
}

std::string BuildHttpResponse(int statusCode,
                              std::string_view statusText,
                              std::string_view contentType,
                              std::string_view body,
                              bool keepAlive,
                              std::string_view extraHeaders = {}) {
    std::string out;
    out.reserve(256u + body.size() + extraHeaders.size());
    char hdr[160]{};
    std::snprintf(hdr, sizeof(hdr),
                  "HTTP/1.1 %d %.*s\r\n"
                  "Content-Type: %.*s\r\n"
                  "Content-Length: %zu\r\n"
                  "Connection: %s\r\n"
                  "Access-Control-Allow-Origin: *\r\n",
                  statusCode,
                  static_cast<int>(statusText.size()), statusText.data(),
                  static_cast<int>(contentType.size()), contentType.data(),
                  body.size(),
                  keepAlive ? "keep-alive" : "close");
    out.append(hdr);
    if (!extraHeaders.empty()) {
        out.append(extraHeaders);
    }
    out.append("\r\n");
    out.append(body);
    return out;
}

// =============================================================================
// Direct JSON Dump Writer (Zero DOM in RAM — Streams to File for GET /dump?mode=json)
// =============================================================================
bool WriteJsonDumpToFile(std::FILE* fp, std::string_view imageFilter) {
    if (!fp || !IsInitialized()) return false;

    std::string buf;
    buf.reserve(65536u);
    auto flushBuf = [&]() -> bool {
        if (buf.empty()) return true;
        const size_t n = std::fwrite(buf.data(), 1, buf.size(), fp);
        const bool ok = (n == buf.size());
        buf.clear();
        return ok;
    };
    auto maybeFlush = [&]() -> bool {
        return (buf.size() >= 49152u) ? flushBuf() : true;
    };

#if SX_PLATFORM_WINDOWS
    constexpr const char* kPlat = "Windows";
#elif SX_PLATFORM_ANDROID
    constexpr const char* kPlat = "Android";
#elif SX_PLATFORM_IOS
    constexpr const char* kPlat = "iOS";
#elif SX_PLATFORM_LINUX
    constexpr const char* kPlat = "Linux";
#else
    constexpr const char* kPlat = "Unknown";
#endif
#if SX_ARCH_X64
    constexpr const char* kArch = "x64";
#elif SX_ARCH_ARM64
    constexpr const char* kArch = "arm64";
#elif SX_ARCH_ARM32
    constexpr const char* kArch = "arm32";
#elif SX_ARCH_X86
    constexpr const char* kArch = "x86";
#else
    constexpr const char* kArch = "unknown";
#endif

    const auto images = Image::All();
    buf.append("{\"schema\":1,\"meta\":{\"platform\":");
    AppendJsonEscaped(buf, kPlat);
    buf.append(",\"arch\":");
    AppendJsonEscaped(buf, kArch);
    buf.append(",\"moduleBase\":");
    AppendJsonEscaped(buf, FormatHexU64(static_cast<uint64_t>(ModuleBase())));
    buf.append("},\"images\":[");

    bool firstImg = true;
    for (const Image& img : images) {
        const std::string_view nm = img.Name();
        if (!imageFilter.empty() && !ContainsIgnoreCase(nm, imageFilter)) continue;
        if (!firstImg) buf.push_back(',');
        firstImg = false;
        buf.append("{\"name\":");
        AppendJsonEscaped(buf, nm);
        buf.append(",\"classCount\":" + std::to_string(img.ClassCount()) + "}");
    }
    buf.append("],\"classes\":[");
    if (!maybeFlush()) return false;

    bool firstCls = true;
    uint64_t classId = 1u;
    for (const Image& img : images) {
        const std::string_view imgNm = img.Name();
        if (!imageFilter.empty() && !ContainsIgnoreCase(imgNm, imageFilter)) continue;
        const size_t count = img.ClassCount();
        for (size_t ci = 0; ci < count; ++ci) {
            const Class cls = img.ClassAt(ci);
            if (!cls.Valid()) continue;
            if (!firstCls) buf.push_back(',');
            firstCls = false;

            const Class parent = cls.Parent();
            buf.append("{\"id\":" + std::to_string(classId++));
            buf.append(",\"image\":");     AppendJsonEscaped(buf, imgNm);
            buf.append(",\"namespace\":"); AppendJsonEscaped(buf, cls.Namespace());
            buf.append(",\"name\":");      AppendJsonEscaped(buf, cls.Name());
            buf.append(",\"fullName\":");  AppendJsonEscaped(buf, cls.FullName());
            buf.append(",\"parent\":");    AppendJsonEscaped(buf, parent.Valid() ? parent.FullName() : std::string{});
            buf.append(",\"isEnum\":");    buf.append(cls.IsEnum() ? "true" : "false");
            buf.append(",\"isValueType\":"); buf.append(cls.IsValueType() ? "true" : "false");
            buf.append(",\"isInterface\":"); buf.append(cls.IsInterface() ? "true" : "false");
            buf.append(",\"instanceSize\":" + std::to_string(cls.InstanceSize()));
            buf.append(",\"fieldPattern\":"); AppendJsonEscaped(buf, cls.FieldPattern());

            buf.append(",\"fields\":[");
            const auto fields = cls.Fields();
            for (size_t fi = 0; fi < fields.size(); ++fi) {
                const Field& f = fields[fi];
                if (fi > 0u) buf.push_back(',');
                buf.append("{\"name\":");     AppendJsonEscaped(buf, f.Name());
                buf.append(",\"type\":");     AppendJsonEscaped(buf, f.GetType().FullName());
                buf.append(",\"pattern\":");  AppendJsonEscaped(buf, f.Pattern());
                buf.append(",\"offset\":" + std::to_string(f.Offset()));
                buf.append(",\"isStatic\":"); buf.append(f.IsStatic() ? "true" : "false");
                buf.append(",\"isLiteral\":"); buf.append(f.IsLiteral() ? "true" : "false");
                buf.push_back('}');
            }
            buf.append("],\"methods\":[");
            const auto methods = cls.Methods();
            for (size_t mi = 0; mi < methods.size(); ++mi) {
                const Method& m = methods[mi];
                if (mi > 0u) buf.push_back(',');
                buf.append("{\"name\":");       AppendJsonEscaped(buf, m.Name());
                buf.append(",\"returnType\":"); AppendJsonEscaped(buf, m.ReturnType().FullName());
                buf.append(",\"pattern\":");    AppendJsonEscaped(buf, m.Pattern());
                buf.append(",\"rva\":");        AppendJsonEscaped(buf, FormatHexU64(static_cast<uint64_t>(m.RVA())));
                buf.append(",\"isStatic\":");   buf.append(m.IsStatic() ? "true" : "false");
                buf.append(",\"isVirtual\":");  buf.append(m.IsVirtual() ? "true" : "false");
                buf.append(",\"params\":[");
                const uint32_t pc = m.ParamCount();
                for (uint32_t pi = 0; pi < pc; ++pi) {
                    if (pi > 0u) buf.push_back(',');
                    const Type pt = m.ParamType(pi);
                    buf.append("{\"name\":");  AppendJsonEscaped(buf, m.ParamName(pi));
                    buf.append(",\"type\":");  AppendJsonEscaped(buf, pt.FullName());
                    buf.append(",\"byRef\":"); buf.append(pt.IsByRef() ? "true" : "false");
                    buf.push_back('}');
                }
                buf.append("]}");
            }
            buf.append("]}");
            if (!maybeFlush()) return false;
        }
    }

    buf.append("]}\n");
    return flushBuf();
}

// =============================================================================
// Client Connection State & DevBridge Server Core
// =============================================================================
struct ClientConn {
    SocketFd    fd            = kInvalidSocket;
    bool        isWebSocket   = false;
    bool        closing       = false;
    std::string inBuf;
    std::string outBuf;
    std::string wsFragBuf;
    uint8_t     wsFragOpcode  = 0;

    // Optional chunked file streaming (for GET /dump without buffering megabytes in RAM)
    std::FILE*  streamFile    = nullptr;
    std::string streamTmpPath;
    uint64_t    streamLeft    = 0;

    void CloseStream() noexcept {
        if (streamFile) {
            std::fclose(streamFile);
            streamFile = nullptr;
        }
        if (!streamTmpPath.empty()) {
            (void)std::remove(streamTmpPath.c_str());
            streamTmpPath.clear();
        }
        streamLeft = 0;
    }

    ~ClientConn() {
        CloseStream();
        CloseSocket(fd);
    }

    ClientConn() = default;
    ClientConn(const ClientConn&) = delete;
    ClientConn& operator=(const ClientConn&) = delete;
    ClientConn(ClientConn&& other) noexcept
        : fd(std::exchange(other.fd, kInvalidSocket))
        , isWebSocket(other.isWebSocket)
        , closing(other.closing)
        , inBuf(std::move(other.inBuf))
        , outBuf(std::move(other.outBuf))
        , wsFragBuf(std::move(other.wsFragBuf))
        , wsFragOpcode(other.wsFragOpcode)
        , streamFile(std::exchange(other.streamFile, nullptr))
        , streamTmpPath(std::move(other.streamTmpPath))
        , streamLeft(std::exchange(other.streamLeft, 0u)) {}
    ClientConn& operator=(ClientConn&& other) noexcept {
        if (this != &other) {
            CloseStream();
            CloseSocket(fd);
            fd            = std::exchange(other.fd, kInvalidSocket);
            isWebSocket   = other.isWebSocket;
            closing       = other.closing;
            inBuf         = std::move(other.inBuf);
            outBuf        = std::move(other.outBuf);
            wsFragBuf     = std::move(other.wsFragBuf);
            wsFragOpcode  = other.wsFragOpcode;
            streamFile    = std::exchange(other.streamFile, nullptr);
            streamTmpPath = std::move(other.streamTmpPath);
            streamLeft    = std::exchange(other.streamLeft, 0u);
        }
        return *this;
    }
};

struct HttpRequest {
    std::string method;
    std::string rawTarget;
    std::string path;
    std::vector<std::pair<std::string, std::string>> query;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;

    [[nodiscard]] std::string_view Header(std::string_view key) const noexcept {
        for (const auto& kv : headers) {
            if (EqualsIgnoreCase(kv.first, key)) return kv.second;
        }
        return {};
    }

    [[nodiscard]] std::string QueryParam(std::string_view key) const {
        for (const auto& kv : query) {
            if (kv.first == key) return kv.second;
        }
        return {};
    }
};

class DevBridgeServer {
public:
    static DevBridgeServer& Instance() noexcept {
        static DevBridgeServer inst;
        return inst;
    }

    ~DevBridgeServer() {
        Stop();
    }

    bool Start(const Options& opts) {
        std::lock_guard lock(lifecycleMutex_);
        if (running_.load(std::memory_order_acquire)) {
            return true;
        }

        options_ = opts;
        if (options_.bindAddress.empty()) {
            options_.bindAddress = "127.0.0.1";
        }
        if (options_.maxClients == 0u) options_.maxClients = 16u;
        if (options_.maxClients > 128u) options_.maxClients = 128u;
        if (options_.dispatchTimeoutMs == 0u) options_.dispatchTimeoutMs = 3000u;

        // Security rule: binding to non-loopback (e.g. "0.0.0.0") REQUIRES non-empty authToken
        const bool isLoopback = IsLoopbackAddress(options_.bindAddress);
        if (!isLoopback) {
            if (options_.authToken.empty()) {
                options_.authToken = GenerateRandomHexToken(16u);
                SX_LOG_WARN("DevBridge",
                            "Binding to non-loopback '%s' without authToken; auto-generated token: %s",
                            options_.bindAddress.c_str(), options_.authToken.c_str());
            }
            authRequired_ = true;
        } else {
            authRequired_ = !options_.authToken.empty();
        }

        handles_.Configure(options_.maxHandles);

#if SX_PLATFORM_WINDOWS
        WSADATA wsaData{};
        if (::WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
            SX_LOG_ERROR("DevBridge", "WSAStartup failed.");
            return false;
        }
        wsaStarted_ = true;
#endif

        SocketFd listenFd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listenFd == kInvalidSocket) {
            CleanupWsa();
            SX_LOG_ERROR("DevBridge", "Failed to create listening socket.");
            return false;
        }

        int reuse = 1;
        (void)::setsockopt(listenFd, SOL_SOCKET, SO_REUSEADDR,
                           reinterpret_cast<const char*>(&reuse), sizeof(reuse));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port   = htons(options_.port);

        const std::string bindIp = EqualsIgnoreCase(options_.bindAddress, "localhost")
            ? std::string("127.0.0.1")
            : options_.bindAddress;
        if (::inet_pton(AF_INET, bindIp.c_str(), &addr.sin_addr) != 1) {
            CloseSocket(listenFd);
            CleanupWsa();
            SX_LOG_ERROR("DevBridge", "Invalid IPv4 bindAddress '%s'.", options_.bindAddress.c_str());
            return false;
        }

        if (::bind(listenFd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
            CloseSocket(listenFd);
            CleanupWsa();
            SX_LOG_ERROR("DevBridge", "Failed to bind %s:%u.", bindIp.c_str(),
                         static_cast<unsigned int>(options_.port));
            return false;
        }

        if (::listen(listenFd, 16) != 0) {
            CloseSocket(listenFd);
            CleanupWsa();
            SX_LOG_ERROR("DevBridge", "Failed to listen on %s:%u.", bindIp.c_str(),
                         static_cast<unsigned int>(options_.port));
            return false;
        }

        if (!SetNonBlocking(listenFd)) {
            CloseSocket(listenFd);
            CleanupWsa();
            SX_LOG_ERROR("DevBridge", "Failed to set non-blocking mode on listening socket.");
            return false;
        }

        sockaddr_in boundAddr{};
#if SX_PLATFORM_WINDOWS
        int addrLen = sizeof(boundAddr);
#else
        socklen_t addrLen = sizeof(boundAddr);
#endif
        if (::getsockname(listenFd, reinterpret_cast<sockaddr*>(&boundAddr), &addrLen) == 0) {
            boundPort_.store(ntohs(boundAddr.sin_port), std::memory_order_release);
        } else {
            boundPort_.store(options_.port, std::memory_order_release);
        }

        listenFd_      = listenFd;
        startSteadyMs_ = NowSteadyMs();
        requestsServed_.store(0u, std::memory_order_release);
        activeClients_.store(0u, std::memory_order_release);
        wsClients_.store(0u, std::memory_order_release);
        stopRequested_.store(false, std::memory_order_release);
        running_.store(true, std::memory_order_release);

        // Register live log sink to forward logs to connected WS clients
        logSinkToken_ = Log::AddSink(&DevBridgeServer::OnLogEntry, this);

        // Register automatic cleanup with CacheRegistry so Sx::Shutdown() stops cleanly
        RegisterShutdownHook(&DevBridge::Stop);

        try {
            worker_ = std::thread(&DevBridgeServer::EventLoop, this);
        } catch (...) {
            if (logSinkToken_ != 0u) {
                (void)Log::RemoveSink(logSinkToken_);
                logSinkToken_ = 0u;
            }
            running_.store(false, std::memory_order_release);
            CloseSocket(listenFd_);
            listenFd_ = kInvalidSocket;
            boundPort_.store(0u, std::memory_order_release);
            CleanupWsa();
            return false;
        }

        SX_LOG_INFO("DevBridge", "Listening on http://%s:%u (auth=%s)",
                    bindIp.c_str(),
                    static_cast<unsigned int>(boundPort_.load(std::memory_order_relaxed)),
                    authRequired_ ? "required" : "none");
        return true;
    }

    void Stop() noexcept {
        std::thread toJoin;
        {
            std::lock_guard lock(lifecycleMutex_);
            if (!running_.load(std::memory_order_acquire) && !worker_.joinable()) {
                handles_.Clear();
                return;
            }

            if (logSinkToken_ != 0u) {
                (void)Log::RemoveSink(logSinkToken_);
                logSinkToken_ = 0u;
            }

            stopRequested_.store(true, std::memory_order_release);

            if (worker_.joinable()) {
                if (worker_.get_id() == std::this_thread::get_id()) {
                    worker_.detach();
                } else {
                    toJoin = std::move(worker_);
                }
            }
        }

        if (toJoin.joinable()) {
            try {
                toJoin.join();
            } catch (...) {
            }
        }

        {
            std::lock_guard lock(lifecycleMutex_);
            CloseSocket(listenFd_);
            listenFd_ = kInvalidSocket;
            running_.store(false, std::memory_order_release);
            boundPort_.store(0u, std::memory_order_release);
            activeClients_.store(0u, std::memory_order_release);
            wsClients_.store(0u, std::memory_order_release);
            {
                std::lock_guard bLock(broadcastMutex_);
                broadcastQueue_.clear();
            }
            handles_.Clear();
            CleanupWsa();
        }
    }

    bool IsRunning() const noexcept {
        return running_.load(std::memory_order_acquire);
    }

    uint16_t BoundPort() const noexcept {
        return boundPort_.load(std::memory_order_acquire);
    }

    std::string AuthToken() {
        std::lock_guard lock(lifecycleMutex_);
        return options_.authToken;
    }

    std::string EndpointUrl() {
        std::lock_guard lock(lifecycleMutex_);
        if (!running_.load(std::memory_order_acquire)) return {};
        const std::string host = (options_.bindAddress == "0.0.0.0") ? "127.0.0.1" : options_.bindAddress;
        return "http://" + host + ":" + std::to_string(boundPort_.load(std::memory_order_relaxed));
    }

    Status GetStatus() {
        std::lock_guard lock(lifecycleMutex_);
        Status st{};
        st.running        = running_.load(std::memory_order_acquire);
        st.bindAddress    = options_.bindAddress;
        st.boundPort      = boundPort_.load(std::memory_order_acquire);
        st.authRequired   = authRequired_;
        st.activeClients  = activeClients_.load(std::memory_order_acquire);
        st.wsClients      = wsClients_.load(std::memory_order_acquire);
        st.activeHandles  = handles_.Count();
        st.requestsServed = requestsServed_.load(std::memory_order_acquire);
        return st;
    }

    std::string RegisterObject(Il2CppObject* obj) {
        if (!running_.load(std::memory_order_acquire)) return {};
        return handles_.Issue(obj);
    }

    void BroadcastEvent(std::string_view eventName, std::string_view jsonPayload) {
        if (!running_.load(std::memory_order_acquire)) return;
        if (wsClients_.load(std::memory_order_acquire) == 0u) return;

        std::string msg;
        msg.reserve(64u + eventName.size() + jsonPayload.size());
        msg.append("{\"jsonrpc\":\"2.0\",\"method\":\"event.");
        for (char c : eventName) {
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '-') {
                msg.push_back(c);
            }
        }
        msg.append("\",\"params\":");
        msg.append(jsonPayload.empty() ? "null" : jsonPayload);
        msg.push_back('}');

        std::lock_guard lock(broadcastMutex_);
        if (broadcastQueue_.size() >= kMaxBroadcastQueue) {
            broadcastQueue_.pop_front();
        }
        broadcastQueue_.push_back(std::move(msg));
    }

private:
    static const char* LogLevelToStr(Log::Level lv) noexcept {
        switch (lv) {
            case Log::Level::Trace: return "trace";
            case Log::Level::Debug: return "debug";
            case Log::Level::Info:  return "info";
            case Log::Level::Warn:  return "warn";
            case Log::Level::Error: return "error";
            default:                return "info";
        }
    }

    static void OnLogEntry(Log::Level level, std::string_view tag, std::string_view message, void* ud) {
        auto* self = static_cast<DevBridgeServer*>(ud);
        if (!self || !self->IsRunning()) return;
        if (self->wsClients_.load(std::memory_order_relaxed) == 0u) return;

        std::string payload;
        payload.reserve(96u + tag.size() + message.size());
        payload.append("{\"timestampMs\":" + std::to_string(NowEpochMs()));
        payload.append(",\"level\":");   AppendJsonEscaped(payload, LogLevelToStr(level));
        payload.append(",\"tag\":");     AppendJsonEscaped(payload, tag);
        payload.append(",\"message\":"); AppendJsonEscaped(payload, message);
        payload.push_back('}');
        self->BroadcastEvent("log", payload);
    }

    void CleanupWsa() noexcept {
#if SX_PLATFORM_WINDOWS
        if (wsaStarted_) {
            ::WSACleanup();
            wsaStarted_ = false;
        }
#endif
    }

    // -------------------------------------------------------------------------
    // Single-Thread Non-Blocking WSAPoll() / poll() Event Loop
    // -------------------------------------------------------------------------
    void EventLoop() {
        std::vector<ClientConn> clients;
        clients.reserve(options_.maxClients);
        std::vector<PollFd> fds;
        fds.reserve(options_.maxClients + 1u);

        while (!stopRequested_.load(std::memory_order_acquire)) {
            // Drain pending WS broadcast events into all connected WS clients
            {
                std::deque<std::string> pendingEvents;
                {
                    std::lock_guard bLock(broadcastMutex_);
                    pendingEvents.swap(broadcastQueue_);
                }
                if (!pendingEvents.empty()) {
                    for (const std::string& ev : pendingEvents) {
                        const std::string frame = BuildWsFrame(0x1u, ev);
                        for (auto& c : clients) {
                            if (c.isWebSocket && !c.closing && c.outBuf.size() + frame.size() <= kMaxOutBufBytes) {
                                c.outBuf.append(frame);
                            }
                        }
                    }
                }
            }

            // Refill streaming dump buffers when low
            for (auto& c : clients) {
                PumpClientStream(c);
            }

            // Build poll descriptor array: fds[0] = listener, fds[1..] = clients
            fds.clear();
            PollFd lp{};
            lp.fd     = listenFd_;
            lp.events = POLLIN;
            fds.push_back(lp);

            uint32_t wsCount = 0;
            for (const auto& c : clients) {
                PollFd cp{};
                cp.fd     = c.fd;
                cp.events = static_cast<short>((!c.closing ? POLLIN : 0) |
                                               (!c.outBuf.empty() ? POLLOUT : 0));
                fds.push_back(cp);
                if (c.isWebSocket) ++wsCount;
            }
            activeClients_.store(static_cast<uint32_t>(clients.size()), std::memory_order_relaxed);
            wsClients_.store(wsCount, std::memory_order_relaxed);

            const int ready = PollSockets(fds.data(), fds.size(), kPollTimeoutMs);
            if (ready <= 0) {
                continue;
            }

            // 1. Accept incoming connections
            if ((fds[0].revents & POLLIN) != 0) {
                for (;;) {
                    sockaddr_in peer{};
#if SX_PLATFORM_WINDOWS
                    int peerLen = sizeof(peer);
#else
                    socklen_t peerLen = sizeof(peer);
#endif
                    SocketFd cfd = ::accept(listenFd_, reinterpret_cast<sockaddr*>(&peer), &peerLen);
                    if (cfd == kInvalidSocket) {
                        break;
                    }
                    if (clients.size() >= options_.maxClients) {
                        const std::string busy = BuildHttpResponse(
                            503, "Service Unavailable", "application/json",
                            "{\"error\":\"Too many concurrent DevBridge clients\"}", false);
                        (void)SendSocket(cfd, busy.data(), busy.size());
                        CloseSocket(cfd);
                        continue;
                    }
                    if (!SetNonBlocking(cfd)) {
                        CloseSocket(cfd);
                        continue;
                    }
                    ClientConn conn;
                    conn.fd = cfd;
                    clients.push_back(std::move(conn));
                }
            }

            // 2. Service existing client sockets
            const size_t polledClients = fds.size() - 1u;
            for (size_t i = 0; i < polledClients; ++i) {
                ClientConn& c = clients[i];
                const short rev = fds[i + 1u].revents;

                if ((rev & (POLLERR | POLLNVAL)) != 0) {
                    c.closing = true;
                    c.outBuf.clear();
                    c.CloseStream();
                    continue;
                }

                if ((rev & POLLIN) != 0 && !c.closing) {
                    char tmp[8192];
                    for (;;) {
                        const int n = RecvSocket(c.fd, tmp, sizeof(tmp));
                        if (n > 0) {
                            c.inBuf.append(tmp, static_cast<size_t>(n));
                            if (c.inBuf.size() > kMaxHttpBodyBytes + kMaxHttpHeaderBytes) {
                                c.closing = true;
                                break;
                            }
                        } else if (n == 0) {
                            c.closing = true;
                            break;
                        } else {
                            if (!LastSocketWouldBlock()) {
                                c.closing = true;
                            }
                            break;
                        }
                    }

                    if (!c.closing) {
                        if (c.isWebSocket) {
                            ProcessWebSocketInput(c);
                        } else {
                            ProcessHttpInput(c);
                        }
                    }
                }

                if ((rev & POLLHUP) != 0 && c.outBuf.empty() && !c.streamFile) {
                    c.closing = true;
                }

                PumpClientStream(c);

                if (((rev & POLLOUT) != 0 || !c.outBuf.empty()) && !c.outBuf.empty()) {
                    const int sent = SendSocket(c.fd, c.outBuf.data(), c.outBuf.size());
                    if (sent > 0) {
                        c.outBuf.erase(0, static_cast<size_t>(sent));
                    } else if (sent < 0 && !LastSocketWouldBlock()) {
                        c.closing = true;
                        c.outBuf.clear();
                        c.CloseStream();
                    }
                }
            }

            // 3. Remove closed clients whose outbound queues have drained
            for (auto it = clients.begin(); it != clients.end(); ) {
                if (it->closing && it->outBuf.empty() && !it->streamFile) {
                    it = clients.erase(it);
                } else {
                    ++it;
                }
            }
        }

        // Shutdown: cleanly close all clients & temp dump files on worker exit
        clients.clear();
        activeClients_.store(0u, std::memory_order_relaxed);
        wsClients_.store(0u, std::memory_order_relaxed);
    }

    void PumpClientStream(ClientConn& c) {
        if (!c.streamFile) return;
        if (c.outBuf.size() >= kStreamChunkBytes) return;

        char chunk[16384];
        while (c.streamLeft > 0u && c.outBuf.size() < kStreamChunkBytes) {
            const size_t want = static_cast<size_t>((std::min)(static_cast<uint64_t>(sizeof(chunk)), c.streamLeft));
            const size_t n = std::fread(chunk, 1, want, c.streamFile);
            if (n == 0u) {
                c.CloseStream();
                c.closing = true;
                return;
            }
            c.outBuf.append(chunk, n);
            c.streamLeft -= static_cast<uint64_t>(n);
        }
        if (c.streamLeft == 0u) {
            c.CloseStream();
        }
    }

    // -------------------------------------------------------------------------
    // HTTP/1.1 Parser & Route Dispatcher
    // -------------------------------------------------------------------------
    bool ParseHttpRequest(std::string& buf, HttpRequest& out, bool& badRequest) {
        badRequest = false;
        const size_t headerEnd = buf.find("\r\n\r\n");
        if (headerEnd == std::string::npos) {
            if (buf.size() > kMaxHttpHeaderBytes) badRequest = true;
            return false;
        }

        const std::string_view headerBlock(buf.data(), headerEnd);
        const size_t firstLineEnd = headerBlock.find("\r\n");
        const std::string_view reqLine = (firstLineEnd == std::string_view::npos)
            ? headerBlock
            : headerBlock.substr(0, firstLineEnd);

        const size_t sp1 = reqLine.find(' ');
        if (sp1 == std::string_view::npos) { badRequest = true; return false; }
        const size_t sp2 = reqLine.find(' ', sp1 + 1u);
        if (sp2 == std::string_view::npos) { badRequest = true; return false; }

        out = HttpRequest{};
        out.method    = std::string(reqLine.substr(0, sp1));
        out.rawTarget = std::string(reqLine.substr(sp1 + 1u, sp2 - sp1 - 1u));

        // Split path & query string
        const size_t qPos = out.rawTarget.find('?');
        if (qPos == std::string::npos) {
            out.path = out.rawTarget;
        } else {
            out.path = out.rawTarget.substr(0, qPos);
            std::string_view qs(out.rawTarget.data() + qPos + 1u, out.rawTarget.size() - qPos - 1u);
            while (!qs.empty()) {
                const size_t amp = qs.find('&');
                const std::string_view pair = (amp == std::string_view::npos) ? qs : qs.substr(0, amp);
                if (!pair.empty()) {
                    const size_t eq = pair.find('=');
                    if (eq == std::string_view::npos) {
                        out.query.emplace_back(UrlDecode(pair), std::string{});
                    } else {
                        out.query.emplace_back(UrlDecode(pair.substr(0, eq)),
                                               UrlDecode(pair.substr(eq + 1u)));
                    }
                }
                if (amp == std::string_view::npos) break;
                qs.remove_prefix(amp + 1u);
            }
        }

        // Parse headers
        size_t contentLength = 0;
        if (firstLineEnd != std::string_view::npos) {
            size_t pos = firstLineEnd + 2u;
            while (pos < headerBlock.size()) {
                const size_t next = headerBlock.find("\r\n", pos);
                const std::string_view line = (next == std::string_view::npos)
                    ? headerBlock.substr(pos)
                    : headerBlock.substr(pos, next - pos);
                const size_t colon = line.find(':');
                if (colon != std::string_view::npos) {
                    const std::string_view k = TrimAscii(line.substr(0, colon));
                    const std::string_view v = TrimAscii(line.substr(colon + 1u));
                    out.headers.emplace_back(std::string(k), std::string(v));
                    if (EqualsIgnoreCase(k, "Content-Length")) {
                        uint64_t parsedLen = 0;
                        const auto r = std::from_chars(v.data(), v.data() + v.size(), parsedLen, 10);
                        if (r.ec != std::errc{} || r.ptr != v.data() + v.size() || parsedLen > kMaxHttpBodyBytes) {
                            badRequest = true;
                            return false;
                        }
                        contentLength = static_cast<size_t>(parsedLen);
                    }
                }
                if (next == std::string_view::npos) break;
                pos = next + 2u;
            }
        }

        const size_t totalNeeded = headerEnd + 4u + contentLength;
        if (buf.size() < totalNeeded) {
            return false; // Wait for remaining body bytes
        }

        out.body.assign(buf.data() + headerEnd + 4u, contentLength);
        buf.erase(0, totalNeeded);
        return true;
    }

    bool CheckAuth(const HttpRequest& req) const noexcept {
        if (!authRequired_) return true;

        // 1. Authorization: Bearer <token>
        const std::string_view authHdr = req.Header("Authorization");
        if (authHdr.size() > 7u && EqualsIgnoreCase(authHdr.substr(0, 7u), "Bearer ")) {
            const std::string_view candidate = TrimAscii(authHdr.substr(7u));
            if (ConstantTimeEquals(candidate, options_.authToken)) {
                return true;
            }
        }

        // 2. ?token=<token> query parameter
        const std::string qTok = req.QueryParam("token");
        if (!qTok.empty() && ConstantTimeEquals(qTok, options_.authToken)) {
            return true;
        }

        return false;
    }

    void ProcessHttpInput(ClientConn& c) {
        while (!c.isWebSocket && !c.closing) {
            HttpRequest req;
            bool bad = false;
            if (!ParseHttpRequest(c.inBuf, req, bad)) {
                if (bad) {
                    c.outBuf.append(BuildHttpResponse(400, "Bad Request", "application/json",
                                                      "{\"error\":\"Malformed HTTP request\"}", false));
                    c.closing = true;
                }
                break;
            }

            requestsServed_.fetch_add(1u, std::memory_order_relaxed);
            const bool keepAlive = !EqualsIgnoreCase(req.Header("Connection"), "close");

            // CORS preflight
            if (req.method == "OPTIONS") {
                c.outBuf.append(BuildHttpResponse(
                    204, "No Content", "text/plain", {}, keepAlive,
                    "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
                    "Access-Control-Allow-Headers: Content-Type, Authorization\r\n"));
                if (!keepAlive) c.closing = true;
                continue;
            }

            // Enforce authentication when enabled (required on non-loopback / 0.0.0.0)
            if (!CheckAuth(req)) {
                c.outBuf.append(BuildHttpResponse(
                    401, "Unauthorized", "application/json; charset=utf-8",
                    "{\"error\":\"Unauthorized: valid Bearer token or ?token= required\"}",
                    false,
                    "WWW-Authenticate: Bearer realm=\"SxDevBridge\"\r\n"));
                c.closing = true;
                break;
            }

            // Route: GET /ws (RFC 6455 WebSocket upgrade)
            if (req.method == "GET" && req.path == "/ws") {
                const std::string_view upgrade = req.Header("Upgrade");
                const std::string_view wsKey   = req.Header("Sec-WebSocket-Key");
                if (!EqualsIgnoreCase(upgrade, "websocket") || wsKey.empty()) {
                    c.outBuf.append(BuildHttpResponse(
                        400, "Bad Request", "application/json",
                        "{\"error\":\"Missing WebSocket upgrade headers\"}", false));
                    c.closing = true;
                    break;
                }
                const std::string accept = ComputeWebSocketAccept(wsKey);
                c.outBuf.append(
                    "HTTP/1.1 101 Switching Protocols\r\n"
                    "Upgrade: websocket\r\n"
                    "Connection: Upgrade\r\n"
                    "Sec-WebSocket-Accept: " + accept + "\r\n\r\n");
                c.isWebSocket = true;
                // Any remaining bytes in c.inBuf are now WebSocket frames
                if (!c.inBuf.empty()) {
                    ProcessWebSocketInput(c);
                }
                break;
            }

            // Route: GET / or GET /index.html (Embedded SxExplorer Web UI)
            if (req.method == "GET" && (req.path == "/" || req.path == "/index.html")) {
                c.outBuf.append(BuildHttpResponse(
                    200, "OK", "text/html; charset=utf-8", GetExplorerHtml(), keepAlive));
                if (!keepAlive) c.closing = true;
                continue;
            }

            // Route: POST /rpc (JSON-RPC 2.0)
            if (req.method == "POST" && req.path == "/rpc") {
                const std::string resp = HandleJsonRpcPayload(req.body);
                c.outBuf.append(BuildHttpResponse(
                    200, "OK", "application/json; charset=utf-8", resp, keepAlive));
                if (!keepAlive) c.closing = true;
                continue;
            }

            // Route: GET /dump?mode=advanced|normal|json[&image=...]
            if (req.method == "GET" && req.path == "/dump") {
                HandleDumpRoute(c, req);
                break;
            }

            c.outBuf.append(BuildHttpResponse(
                404, "Not Found", "application/json; charset=utf-8",
                "{\"error\":\"Not found\"}", keepAlive));
            if (!keepAlive) c.closing = true;
        }
    }

    void HandleDumpRoute(ClientConn& c, const HttpRequest& req) {
        std::string mode = req.QueryParam("mode");
        if (mode.empty()) mode = "advanced";
        const std::string imgFilter = req.QueryParam("image");

        const std::string cacheDir = Platform::Paths::CacheDir();
        (void)Platform::Paths::EnsureDir(cacheDir);
        const uint64_t seq = dumpCounter_.fetch_add(1u, std::memory_order_relaxed);
        const std::string tmpBase = Platform::Paths::Join(
            cacheDir, "sx_devbridge_dump_" + std::to_string(NowSteadyMs()) + "_" + std::to_string(seq));

        std::string outFilePath;
        std::string downloadName;
        std::string contentType = "text/plain; charset=utf-8";

        if (EqualsIgnoreCase(mode, "json")) {
            if (!IsInitialized()) {
                c.outBuf.append(BuildHttpResponse(
                    503, "Service Unavailable", "application/json; charset=utf-8",
                    "{\"error\":\"SxIL2CPP runtime is not initialized\"}", false));
                c.closing = true;
                return;
            }
            outFilePath  = tmpBase + ".json";
            downloadName = "dump.json";
            contentType  = "application/json; charset=utf-8";

            std::FILE* wf = OpenFileSafe(outFilePath.c_str(), "wb");
            if (!wf) {
                c.outBuf.append(BuildHttpResponse(
                    500, "Internal Server Error", "application/json; charset=utf-8",
                    "{\"error\":\"Failed to create temporary dump file\"}", false));
                c.closing = true;
                return;
            }
            bool ok = false;
            {
                ThreadGuard guard;
                ok = WriteJsonDumpToFile(wf, imgFilter);
            }
            std::fclose(wf);
            if (!ok) {
                (void)std::remove(outFilePath.c_str());
                c.outBuf.append(BuildHttpResponse(
                    500, "Internal Server Error", "application/json; charset=utf-8",
                    "{\"error\":\"Failed to generate JSON dump\"}", false));
                c.closing = true;
                return;
            }
        } else if (EqualsIgnoreCase(mode, "normal") || EqualsIgnoreCase(mode, "advanced")) {
#if SX_ENABLE_DUMPER
            const bool isAdv = EqualsIgnoreCase(mode, "advanced");
            outFilePath  = tmpBase + (isAdv ? "-advanced.cs" : ".cs");
            downloadName = isAdv ? "dump-advanced.cs" : "dump.cs";

            // Resolve IL2CPP module name: explicit ?module=, else auto-detected Sx::Module(), else default.
            std::string modName = req.QueryParam("module");
            if (modName.empty() && IsInitialized()) {
                const auto& mod = Module();
#if SX_PLATFORM_WINDOWS
                if (mod.native) {
                    char pathBuf[512]{};
                    const DWORD n = ::GetModuleFileNameA(
                        static_cast<HMODULE>(mod.native), pathBuf, static_cast<DWORD>(sizeof(pathBuf)));
                    if (n > 0 && n < sizeof(pathBuf)) {
                        std::string_view full(pathBuf, static_cast<size_t>(n));
                        const size_t slash = full.find_last_of("\\/");
                        modName = std::string((slash == std::string_view::npos) ? full : full.substr(slash + 1u));
                    }
                }
#else
                if (mod.base != 0u) {
                    Dl_info info{};
                    if (::dladdr(reinterpret_cast<const void*>(mod.base), &info) != 0 && info.dli_fname) {
                        std::string_view full(info.dli_fname);
                        const size_t slash = full.find_last_of('/');
                        modName = std::string((slash == std::string_view::npos) ? full : full.substr(slash + 1u));
                    }
                }
#endif
            }

            Dumper::Result dres{};
            if (isAdv) {
                Dumper::AdvancedOptions opts{};
                if (!modName.empty()) opts.ModuleName = modName.c_str();
                opts.VersionInFileName = false;
                if (!imgFilter.empty()) opts.ImageFilter = imgFilter.c_str();
                dres = Dumper::Advanced(outFilePath.c_str(), opts);
            } else {
                Dumper::NormalOptions opts{};
                if (!modName.empty()) opts.ModuleName = modName.c_str();
                opts.VersionInFileName = false;
                if (!imgFilter.empty()) opts.ImageFilter = imgFilter.c_str();
                dres = Dumper::Normal(outFilePath.c_str(), opts);
            }

            if (!dres.Success) {
                (void)std::remove(outFilePath.c_str());
                c.outBuf.append(BuildHttpResponse(
                    500, "Internal Server Error", "application/json; charset=utf-8",
                    "{\"error\":" + JsonString(dres.Error[0] ? dres.Error : "Dumper failed") + "}", false));
                c.closing = true;
                return;
            }
            if (dres.Path[0] != '\0') {
                outFilePath = dres.Path;
            }
#else
            c.outBuf.append(BuildHttpResponse(
                501, "Not Implemented", "application/json; charset=utf-8",
                "{\"error\":\"SX_ENABLE_DUMPER is disabled in this build\"}", false));
            c.closing = true;
            return;
#endif
        } else {
            c.outBuf.append(BuildHttpResponse(
                400, "Bad Request", "application/json; charset=utf-8",
                "{\"error\":\"Invalid dump mode; expected advanced, normal, or json\"}", false));
            c.closing = true;
            return;
        }

        std::FILE* rf = OpenFileSafe(outFilePath.c_str(), "rb");
        if (!rf) {
            (void)std::remove(outFilePath.c_str());
            c.outBuf.append(BuildHttpResponse(
                500, "Internal Server Error", "application/json; charset=utf-8",
                "{\"error\":\"Failed to open generated dump file for streaming\"}", false));
            c.closing = true;
            return;
        }

        std::fseek(rf, 0, SEEK_END);
        const long fileLen = std::ftell(rf);
        std::fseek(rf, 0, SEEK_SET);
        const uint64_t totalBytes = (fileLen > 0) ? static_cast<uint64_t>(fileLen) : 0u;

        char hdr[384]{};
        std::snprintf(hdr, sizeof(hdr),
                      "HTTP/1.1 200 OK\r\n"
                      "Content-Type: %s\r\n"
                      "Content-Length: %" PRIu64 "\r\n"
                      "Content-Disposition: attachment; filename=\"%s\"\r\n"
                      "Connection: close\r\n"
                      "Access-Control-Allow-Origin: *\r\n\r\n",
                      contentType.c_str(), totalBytes, downloadName.c_str());
        c.outBuf.append(hdr);
        c.streamFile    = rf;
        c.streamTmpPath = std::move(outFilePath);
        c.streamLeft    = totalBytes;
        c.closing       = true; // Close cleanly after stream finishes
        PumpClientStream(c);
    }

    // -------------------------------------------------------------------------
    // RFC 6455 WebSocket Frame Parser
    // -------------------------------------------------------------------------
    void ProcessWebSocketInput(ClientConn& c) {
        while (c.inBuf.size() >= 2u && !c.closing) {
            const uint8_t b0 = static_cast<uint8_t>(c.inBuf[0]);
            const uint8_t b1 = static_cast<uint8_t>(c.inBuf[1]);
            const bool fin    = (b0 & 0x80u) != 0u;
            const uint8_t op  = b0 & 0x0Fu;
            const bool masked = (b1 & 0x80u) != 0u;
            uint64_t payLen   = b1 & 0x7Fu;
            size_t headerLen  = 2u;

            if (payLen == 126u) {
                if (c.inBuf.size() < 4u) return;
                payLen = (static_cast<uint64_t>(static_cast<uint8_t>(c.inBuf[2])) << 8u) |
                          static_cast<uint64_t>(static_cast<uint8_t>(c.inBuf[3]));
                headerLen = 4u;
            } else if (payLen == 127u) {
                if (c.inBuf.size() < 10u) return;
                payLen = 0u;
                for (size_t i = 0; i < 8u; ++i) {
                    payLen = (payLen << 8u) | static_cast<uint64_t>(static_cast<uint8_t>(c.inBuf[2u + i]));
                }
                headerLen = 10u;
            }

            if (payLen > kMaxWsFrameBytes) {
                c.outBuf.append(BuildWsFrame(0x8u, {}));
                c.closing = true;
                return;
            }

            const size_t maskOff = headerLen;
            if (masked) headerLen += 4u;
            const size_t totalLen = headerLen + static_cast<size_t>(payLen);
            if (c.inBuf.size() < totalLen) return; // Need more bytes

            std::string payload(c.inBuf.data() + headerLen, static_cast<size_t>(payLen));
            if (masked) {
                uint8_t mask[4];
                std::memcpy(mask, c.inBuf.data() + maskOff, 4u);
                for (size_t i = 0; i < payload.size(); ++i) {
                    payload[i] = static_cast<char>(static_cast<uint8_t>(payload[i]) ^ mask[i & 3u]);
                }
            }
            c.inBuf.erase(0, totalLen);

            if (op == 0x8u) { // Close
                c.outBuf.append(BuildWsFrame(0x8u, payload.size() >= 2u ? payload.substr(0, 2u) : std::string{}));
                c.closing = true;
                return;
            }
            if (op == 0x9u) { // Ping -> Pong
                c.outBuf.append(BuildWsFrame(0xAu, payload));
                continue;
            }
            if (op == 0xAu) { // Pong
                continue;
            }

            if (op == 0x1u || op == 0x2u) {
                if (fin) {
                    requestsServed_.fetch_add(1u, std::memory_order_relaxed);
                    const std::string resp = HandleJsonRpcPayload(payload);
                    if (!resp.empty()) {
                        c.outBuf.append(BuildWsFrame(0x1u, resp));
                    }
                } else {
                    c.wsFragOpcode = op;
                    c.wsFragBuf    = std::move(payload);
                }
            } else if (op == 0x0u) { // Continuation
                if (c.wsFragBuf.size() + payload.size() > kMaxWsFrameBytes) {
                    c.outBuf.append(BuildWsFrame(0x8u, {}));
                    c.closing = true;
                    return;
                }
                c.wsFragBuf.append(payload);
                if (fin) {
                    requestsServed_.fetch_add(1u, std::memory_order_relaxed);
                    const std::string resp = HandleJsonRpcPayload(c.wsFragBuf);
                    c.wsFragBuf.clear();
                    c.wsFragOpcode = 0u;
                    if (!resp.empty()) {
                        c.outBuf.append(BuildWsFrame(0x1u, resp));
                    }
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // JSON-RPC 2.0 Envelope & Method Router
    // -------------------------------------------------------------------------
    static std::string RpcOk(std::string_view idJson, std::string_view resultJson) {
        std::string out;
        out.reserve(48u + idJson.size() + resultJson.size());
        out.append("{\"jsonrpc\":\"2.0\",\"id\":");
        out.append(idJson);
        out.append(",\"result\":");
        out.append(resultJson);
        out.push_back('}');
        return out;
    }

    static std::string RpcError(std::string_view idJson, int code, std::string_view message) {
        std::string out;
        out.reserve(80u + idJson.size() + message.size());
        out.append("{\"jsonrpc\":\"2.0\",\"id\":");
        out.append(idJson);
        out.append(",\"error\":{\"code\":" + std::to_string(code) + ",\"message\":");
        AppendJsonEscaped(out, message);
        out.append("}}");
        return out;
    }

    std::string HandleJsonRpcPayload(std::string_view payload) {
        JsonValue doc;
        std::string parseErr;
        JsonParser parser(payload);
        if (!parser.Parse(doc, parseErr)) {
            return RpcError("null", -32700, "Parse error: " + parseErr);
        }

        if (doc.IsArray()) {
            if (doc.arrVal.empty()) {
                return RpcError("null", -32600, "Invalid Request: empty batch");
            }
            std::string out = "[";
            bool first = true;
            for (const JsonValue& item : doc.arrVal) {
                const std::string single = DispatchSingleRpc(item);
                if (!single.empty()) {
                    if (!first) out.push_back(',');
                    first = false;
                    out.append(single);
                }
            }
            out.push_back(']');
            return first ? std::string{} : out;
        }

        return DispatchSingleRpc(doc);
    }

    std::string DispatchSingleRpc(const JsonValue& req) {
        if (!req.IsObject()) {
            return RpcError("null", -32600, "Invalid Request: expected JSON object");
        }

        const JsonValue* idNode = req.Find("id");
        const bool isNotification = (idNode == nullptr);
        const std::string idJson = idNode ? SerializeJsonValue(*idNode) : "null";

        const JsonValue* methodNode = req.Find("method");
        if (!methodNode || !methodNode->IsString() || methodNode->strVal.empty()) {
            return RpcError(idJson, -32600, "Invalid Request: missing 'method'");
        }

        const JsonValue emptyParams{JsonValue::Kind::Object};
        const JsonValue* paramsPtr = req.Find("params");
        if (paramsPtr && !paramsPtr->IsObject() && !paramsPtr->IsNull()) {
            return RpcError(idJson, -32602, "Invalid params: expected object");
        }
        const JsonValue& params = (paramsPtr && paramsPtr->IsObject()) ? *paramsPtr : emptyParams;

        std::string resultJson;
        int errCode = 0;
        std::string errMsg;

        try {
            RouteRpcMethod(methodNode->strVal, params, resultJson, errCode, errMsg);
        } catch (...) {
            errCode = -32603;
            errMsg  = "Unhandled internal exception during RPC execution";
        }

        if (isNotification) {
            return {};
        }
        if (errCode != 0) {
            return RpcError(idJson, errCode, errMsg);
        }
        return RpcOk(idJson, resultJson);
    }

    void RouteRpcMethod(std::string_view method,
                        const JsonValue& params,
                        std::string& outResult,
                        int& outErrCode,
                        std::string& outErrMsg) {
        if (method == "ping") {
            RpcPing(outResult);
        } else if (method == "info") {
            RpcInfo(outResult);
        } else if (method == "logs.recent") {
            RpcLogsRecent(params, outResult);
        } else if (method == "hooks.list") {
            RpcHooksList(outResult);
        } else if (method == "hooks.telemetry") {
            RpcHooksTelemetry(outResult);
        } else if (method == "images.list") {
            RpcImagesList(outResult, outErrCode, outErrMsg);
        } else if (method == "classes.search") {
            RpcClassesSearch(params, outResult, outErrCode, outErrMsg);
        } else if (method == "class.inspect") {
            RpcClassInspect(params, outResult, outErrCode, outErrMsg);
        } else if (method == "query.run") {
            RpcQueryRun(params, outResult, outErrCode, outErrMsg);
        } else if (method == "scenes.list") {
            RpcScenesList(outResult, outErrCode, outErrMsg);
        } else if (method == "handles.list") {
            RpcHandlesList(outResult, outErrCode, outErrMsg);
        } else if (method == "object.inspect") {
            RpcObjectInspect(params, outResult, outErrCode, outErrMsg);
        } else if (method == "object.setField") {
            RpcObjectSetField(params, outResult, outErrCode, outErrMsg);
        } else {
            outErrCode = -32601;
            outErrMsg  = "Method not found: " + std::string(method);
        }
    }

    // -------------------------------------------------------------------------
    // RPC Method Implementations
    // -------------------------------------------------------------------------
    void RpcPing(std::string& out) const {
        const uint64_t up = NowSteadyMs() - startSteadyMs_;
        out = "{\"pong\":true,\"uptimeMs\":" + std::to_string(up) +
              ",\"timestampMs\":" + std::to_string(NowEpochMs()) + "}";
    }

    void RpcInfo(std::string& out) {
#if SX_PLATFORM_WINDOWS
        constexpr const char* kPlat = "Windows";
#elif SX_PLATFORM_ANDROID
        constexpr const char* kPlat = "Android";
#elif SX_PLATFORM_IOS
        constexpr const char* kPlat = "iOS";
#elif SX_PLATFORM_LINUX
        constexpr const char* kPlat = "Linux";
#else
        constexpr const char* kPlat = "Unknown";
#endif
#if SX_ARCH_X64
        constexpr const char* kArch = "x64";
#elif SX_ARCH_ARM64
        constexpr const char* kArch = "arm64";
#elif SX_ARCH_ARM32
        constexpr const char* kArch = "arm32";
#elif SX_ARCH_X86
        constexpr const char* kArch = "x86";
#else
        constexpr const char* kArch = "unknown";
#endif
        const RuntimeLayout& lay = Layout();
        const uint64_t modBase = static_cast<uint64_t>(ModuleBase());

        out.clear();
        out.reserve(512u);
        out.append("{\"platform\":");          AppendJsonEscaped(out, kPlat);
        out.append(",\"arch\":");              AppendJsonEscaped(out, kArch);
        out.append(",\"pointerSize\":" + std::to_string(sizeof(void*)));
        out.append(",\"initialized\":");       out.append(IsInitialized() ? "true" : "false");
        out.append(",\"moduleBase\":");        AppendJsonEscaped(out, FormatHexU64(modBase));
        out.append(",\"moduleBaseDec\":" + std::to_string(modBase));
        out.append(",\"layoutProbed\":");      out.append(lay.probed ? "true" : "false");
        out.append(",\"layoutSummary\":");     AppendJsonEscaped(out, lay.probed ? lay.Summary() : std::string{});
        out.append(",\"mainThreadAttached\":"); out.append(Dispatcher::HasMainThread() ? "true" : "false");
        out.append(",\"hooksEnabled\":");      out.append((SX_ENABLE_HOOKS != 0) ? "true" : "false");
        out.append(",\"dumperEnabled\":");     out.append((SX_ENABLE_DUMPER != 0) ? "true" : "false");
        out.append(",\"profilesEnabled\":");   out.append((SX_ENABLE_PROFILES != 0) ? "true" : "false");
        out.append(",\"devBridge\":{\"bindAddress\":"); AppendJsonEscaped(out, options_.bindAddress);
        out.append(",\"boundPort\":" + std::to_string(boundPort_.load(std::memory_order_relaxed)));
        out.append(",\"authRequired\":");      out.append(authRequired_ ? "true" : "false");
        out.append(",\"activeClients\":" + std::to_string(activeClients_.load(std::memory_order_relaxed)));
        out.append(",\"wsClients\":" + std::to_string(wsClients_.load(std::memory_order_relaxed)));
        out.append(",\"activeHandles\":" + std::to_string(handles_.Count()));
        out.append(",\"maxHandles\":" + std::to_string(handles_.MaxCapacity()));
        out.append(",\"allowWrites\":");       out.append(options_.allowWrites ? "true" : "false");
        out.append(",\"requestsServed\":" + std::to_string(requestsServed_.load(std::memory_order_relaxed)));
        out.append("}}");
    }

    static void RpcLogsRecent(const JsonValue& params, std::string& out) {
        const auto entries = Log::GetRecentLogs();
        uint64_t limit = entries.size();
        (void)params.TryGetUint64("limit", limit);
        const std::string minLvlStr = params.GetString("minLevel");
        int minLevel = 0;
        if (EqualsIgnoreCase(minLvlStr, "debug"))      minLevel = 1;
        else if (EqualsIgnoreCase(minLvlStr, "info"))  minLevel = 2;
        else if (EqualsIgnoreCase(minLvlStr, "warn"))  minLevel = 3;
        else if (EqualsIgnoreCase(minLvlStr, "error")) minLevel = 4;

        out = "{\"entries\":[";
        const size_t start = (entries.size() > limit) ? (entries.size() - static_cast<size_t>(limit)) : 0u;
        bool first = true;
        for (size_t i = start; i < entries.size(); ++i) {
            const auto& e = entries[i];
            if (static_cast<int>(e.level) < minLevel) continue;
            if (!first) out.push_back(',');
            first = false;
            out.append("{\"timestampMs\":" + std::to_string(e.timestampMs));
            out.append(",\"level\":");   AppendJsonEscaped(out, LogLevelToStr(e.level));
            out.append(",\"tag\":");     AppendJsonEscaped(out, e.tag);
            out.append(",\"message\":"); AppendJsonEscaped(out, e.message);
            out.push_back('}');
        }
        out.append("]}");
    }

#if SX_ENABLE_HOOKS
    static const char* HookBackendName(Hook::Backend b) noexcept {
        switch (b) {
            case Hook::Backend::MinHook:   return "MinHook";
            case Hook::Backend::Dobby:     return "Dobby";
            case Hook::Backend::Titanox:   return "Titanox";
            case Hook::Backend::Substrate: return "Substrate";
            case Hook::Backend::None:
            default:                       return "None";
        }
    }
#endif

    static void RpcHooksList(std::string& out) {
#if SX_ENABLE_HOOKS
        const auto list = Hook::ListHooks();
        out = "{\"backend\":";
        AppendJsonEscaped(out, HookBackendName(Hook::ActiveBackend()));
        out.append(",\"hooks\":[");
        for (size_t i = 0; i < list.size(); ++i) {
            if (i > 0u) out.push_back(',');
            const auto& h = list[i];
            out.append("{\"name\":");     AppendJsonEscaped(out, h.name);
            out.append(",\"target\":");   AppendJsonEscaped(out, FormatHexPtr(h.target));
            out.append(",\"detour\":");   AppendJsonEscaped(out, FormatHexPtr(h.detour));
            out.append(",\"original\":"); AppendJsonEscaped(out, FormatHexPtr(h.original));
            out.append(",\"enabled\":");  out.append(h.enabled ? "true" : "false");
            out.push_back('}');
        }
        out.append("]}");
#else
        out = "{\"backend\":\"None\",\"hooks\":[]}";
#endif
    }

    static void RpcHooksTelemetry(std::string& out) {
#if SX_ENABLE_HOOKS
        const Hook::Telemetry t = Hook::GetTelemetry();
        out = "{\"backend\":";
        AppendJsonEscaped(out, HookBackendName(Hook::ActiveBackend()));
        out.append(",\"maxHooks\":" + std::to_string(Hook::MaxHooks()));
        out.append(",\"activeHooks\":" + std::to_string(t.activeHooks));
        out.append(",\"activeHwHooks\":" + std::to_string(t.activeHwHooks));
        out.append(",\"maxHwHooks\":" + std::to_string(t.maxHwHooks));
        out.append(",\"exceptionsHandled\":" + std::to_string(t.exceptionsHandled));
        out.append(",\"strayBreakpoints\":" + std::to_string(t.strayBreakpoints));
        out.append(",\"foreignBreakpoints\":" + std::to_string(t.foreignBreakpoints));
        out.append(",\"handlerBusyMs\":" + std::to_string(t.handlerBusyMs));
        out.push_back('}');
#else
        out = "{\"backend\":\"None\",\"maxHooks\":0,\"activeHooks\":0,\"activeHwHooks\":0,"
              "\"maxHwHooks\":0,\"exceptionsHandled\":0,\"strayBreakpoints\":0,"
              "\"foreignBreakpoints\":0,\"handlerBusyMs\":0}";
#endif
    }

    static void RpcImagesList(std::string& out, int& errCode, std::string& errMsg) {
        if (!IsInitialized()) {
            errCode = -32001;
            errMsg  = "SxIL2CPP runtime is not initialized";
            return;
        }
        ThreadGuard guard;
        const auto imgs = Image::All();
        out = "{\"images\":[";
        for (size_t i = 0; i < imgs.size(); ++i) {
            if (i > 0u) out.push_back(',');
            out.append("{\"name\":");       AppendJsonEscaped(out, imgs[i].Name());
            out.append(",\"fileName\":");   AppendJsonEscaped(out, imgs[i].FileName());
            out.append(",\"classCount\":" + std::to_string(imgs[i].ClassCount()) + "}");
        }
        out.append("]}");
    }

    static void AppendClassSummaryJson(std::string& out, Class cls, std::string_view imgName) {
        const Class parent = cls.Parent();
        out.append("{\"image\":");       AppendJsonEscaped(out, imgName);
        out.append(",\"namespace\":");   AppendJsonEscaped(out, cls.Namespace());
        out.append(",\"name\":");        AppendJsonEscaped(out, cls.Name());
        out.append(",\"fullName\":");    AppendJsonEscaped(out, cls.FullName());
        out.append(",\"parent\":");      AppendJsonEscaped(out, parent.Valid() ? parent.FullName() : std::string{});
        out.append(",\"fieldCount\":" + std::to_string(cls.FieldsSpan().size()));
        out.append(",\"methodCount\":" + std::to_string(cls.MethodsSpan().size()));
        out.append(",\"isEnum\":");      out.append(cls.IsEnum() ? "true" : "false");
        out.append(",\"isValueType\":"); out.append(cls.IsValueType() ? "true" : "false");
        out.append(",\"isInterface\":"); out.append(cls.IsInterface() ? "true" : "false");
        out.append(",\"isAbstract\":");  out.append(cls.IsAbstract() ? "true" : "false");
        out.append(",\"instanceSize\":" + std::to_string(cls.InstanceSize()));
        out.push_back('}');
    }

    static void RpcClassesSearch(const JsonValue& params,
                                 std::string& out,
                                 int& errCode,
                                 std::string& errMsg) {
        if (!IsInitialized()) {
            errCode = -32001;
            errMsg  = "SxIL2CPP runtime is not initialized";
            return;
        }
        ThreadGuard guard;

        std::string query = params.GetString("query");
        if (query.empty()) query = params.GetString("q");
        const std::string imgFilter = params.GetString("image");
        const std::string nsFilter  = params.GetString("namespace");
        const std::string patFilter = params.GetString("pattern");

        uint64_t limit = 100u;
        uint64_t offset = 0u;
        (void)params.TryGetUint64("limit", limit);
        (void)params.TryGetUint64("offset", offset);
        if (limit == 0u) limit = 100u;
        if (limit > 500u) limit = 500u;

        size_t totalMatched = 0;
        size_t returned = 0;
        std::string itemsJson;
        itemsJson.reserve(4096u);

        for (const Image& img : Image::All()) {
            const std::string_view imgNm = img.Name();
            if (!imgFilter.empty() && !ContainsIgnoreCase(imgNm, imgFilter)) continue;

            const size_t cnt = img.ClassCount();
            for (size_t i = 0; i < cnt; ++i) {
                const Class cls = img.ClassAt(i);
                if (!cls.Valid()) continue;

                const std::string_view nm = cls.Name();
                const std::string_view ns = cls.Namespace();
                if (!nsFilter.empty() && !ContainsIgnoreCase(ns, nsFilter)) continue;

                if (!query.empty()) {
                    const std::string fn = cls.FullName();
                    if (!ContainsIgnoreCase(fn, query) &&
                        !ContainsIgnoreCase(nm, query) &&
                        !ContainsIgnoreCase(ns, query)) {
                        continue;
                    }
                }
                if (!patFilter.empty()) {
                    const std::string fp = cls.FieldPattern();
                    if (!ContainsIgnoreCase(fp, patFilter)) continue;
                }

                if (totalMatched >= offset && returned < limit) {
                    if (returned > 0u) itemsJson.push_back(',');
                    AppendClassSummaryJson(itemsJson, cls, imgNm);
                    ++returned;
                }
                ++totalMatched;
            }
        }

        out = "{\"total\":" + std::to_string(totalMatched) +
              ",\"returned\":" + std::to_string(returned) +
              ",\"classes\":[" + itemsJson + "]}";
    }

    static void RpcClassInspect(const JsonValue& params,
                                std::string& out,
                                int& errCode,
                                std::string& errMsg) {
        if (!IsInitialized()) {
            errCode = -32001;
            errMsg  = "SxIL2CPP runtime is not initialized";
            return;
        }
        ThreadGuard guard;

        const std::string imgName  = params.GetString("image");
        const std::string ns       = params.GetString("namespace");
        const std::string name     = params.GetString("name");
        const std::string fullName = params.GetString("fullName");

        if (name.empty() && fullName.empty()) {
            errCode = -32602;
            errMsg  = "class.inspect requires 'fullName' or 'name'";
            return;
        }

        Class cls{};
        auto findInImage = [&](const Image& img) -> Class {
            if (!img.Valid()) return {};
            if (!fullName.empty()) {
                if (Class c = img.Class(fullName); c.Valid()) return c;
            }
            if (!name.empty()) {
                if (Class c = img.GetClass(ns, name); c.Valid()) return c;
            }
            return {};
        };

        if (!imgName.empty()) {
            cls = findInImage(Image::Find(imgName));
        }
        if (!cls.Valid()) {
            for (const Image& img : Image::All()) {
                cls = findInImage(img);
                if (cls.Valid()) break;
            }
        }

        if (!cls.Valid()) {
            errCode = -32602;
            errMsg  = "Class not found";
            return;
        }

        const Image img = cls.GetImage();
        const Class parent = cls.Parent();
        const Class decl = cls.DeclaringType();

        out.clear();
        out.reserve(4096u);
        out.append("{\"image\":");         AppendJsonEscaped(out, img.Valid() ? img.Name() : std::string_view{});
        out.append(",\"namespace\":");     AppendJsonEscaped(out, cls.Namespace());
        out.append(",\"name\":");          AppendJsonEscaped(out, cls.Name());
        out.append(",\"fullName\":");      AppendJsonEscaped(out, cls.FullName());
        out.append(",\"parent\":");        AppendJsonEscaped(out, parent.Valid() ? parent.FullName() : std::string{});
        out.append(",\"declaringType\":"); AppendJsonEscaped(out, decl.Valid() ? decl.FullName() : std::string{});
        out.append(",\"flags\":" + std::to_string(cls.Flags()));
        out.append(",\"isEnum\":");        out.append(cls.IsEnum() ? "true" : "false");
        out.append(",\"isValueType\":");   out.append(cls.IsValueType() ? "true" : "false");
        out.append(",\"isInterface\":");   out.append(cls.IsInterface() ? "true" : "false");
        out.append(",\"isAbstract\":");    out.append(cls.IsAbstract() ? "true" : "false");
        out.append(",\"isGeneric\":");     out.append(cls.IsGeneric() ? "true" : "false");
        out.append(",\"instanceSize\":" + std::to_string(cls.InstanceSize()));
        out.append(",\"fieldPattern\":");  AppendJsonEscaped(out, cls.FieldPattern());

        out.append(",\"interfaces\":[");
        const auto ifaces = cls.Interfaces();
        for (size_t i = 0; i < ifaces.size(); ++i) {
            if (i > 0u) out.push_back(',');
            AppendJsonEscaped(out, ifaces[i].FullName());
        }
        out.append("],\"fields\":[");

        const auto fields = cls.Fields();
        for (size_t i = 0; i < fields.size(); ++i) {
            const Field& f = fields[i];
            if (i > 0u) out.push_back(',');
            const Type ft = f.GetType();
            out.append("{\"name\":");          AppendJsonEscaped(out, f.Name());
            out.append(",\"type\":");          AppendJsonEscaped(out, ft.Name());
            out.append(",\"typeFullName\":");  AppendJsonEscaped(out, ft.FullName());
            out.append(",\"offset\":" + std::to_string(f.Offset()));
            out.append(",\"offsetHex\":");     AppendJsonEscaped(out, FormatHexU64(static_cast<uint64_t>(f.Offset())));
            out.append(",\"flags\":" + std::to_string(f.Flags()));
            out.append(",\"access\":");        AppendJsonEscaped(out, f.AccessName());
            out.append(",\"isStatic\":");      out.append(f.IsStatic() ? "true" : "false");
            out.append(",\"isLiteral\":");     out.append(f.IsLiteral() ? "true" : "false");
            out.append(",\"isReadonly\":");    out.append(f.IsReadonly() ? "true" : "false");
            out.append(",\"pattern\":");       AppendJsonEscaped(out, f.Pattern());
            out.push_back('}');
        }

        out.append("],\"methods\":[");
        const auto methods = cls.Methods();
        for (size_t i = 0; i < methods.size(); ++i) {
            const Method& m = methods[i];
            if (i > 0u) out.push_back(',');
            out.append("{\"name\":");       AppendJsonEscaped(out, m.Name());
            out.append(",\"returnType\":"); AppendJsonEscaped(out, m.ReturnType().FullName());
            out.append(",\"paramCount\":" + std::to_string(m.ParamCount()));
            out.append(",\"params\":[");
            const uint32_t pc = m.ParamCount();
            for (uint32_t pi = 0; pi < pc; ++pi) {
                if (pi > 0u) out.push_back(',');
                const Type pt = m.ParamType(pi);
                out.append("{\"name\":");  AppendJsonEscaped(out, m.ParamName(pi));
                out.append(",\"type\":");  AppendJsonEscaped(out, pt.FullName());
                out.append(",\"byRef\":"); out.append(pt.IsByRef() ? "true" : "false");
                out.push_back('}');
            }
            out.append("],\"rva\":" + std::to_string(static_cast<uint64_t>(m.RVA())));
            out.append(",\"rvaHex\":");     AppendJsonEscaped(out, FormatHexU64(static_cast<uint64_t>(m.RVA())));
            out.append(",\"vaHex\":");      AppendJsonEscaped(out, FormatHexU64(static_cast<uint64_t>(m.VA())));
            out.append(",\"flags\":" + std::to_string(m.Flags()));
            out.append(",\"access\":");     AppendJsonEscaped(out, m.AccessName());
            out.append(",\"isStatic\":");   out.append(m.IsStatic() ? "true" : "false");
            out.append(",\"isVirtual\":");  out.append(m.IsVirtual() ? "true" : "false");
            out.append(",\"isAbstract\":"); out.append(m.IsAbstract() ? "true" : "false");
            out.append(",\"isGeneric\":");  out.append(m.IsGeneric() ? "true" : "false");
            out.append(",\"pattern\":");    AppendJsonEscaped(out, m.Pattern());
            out.push_back('}');
        }

        out.append("],\"properties\":[");
        const auto props = cls.Properties();
        for (size_t i = 0; i < props.size(); ++i) {
            if (i > 0u) out.push_back(',');
            out.append("{\"name\":");       AppendJsonEscaped(out, props[i].Name());
            out.append(",\"hasGetter\":");  out.append(props[i].Getter().Valid() ? "true" : "false");
            out.append(",\"hasSetter\":");  out.append(props[i].Setter().Valid() ? "true" : "false");
            out.push_back('}');
        }

        out.append("],\"events\":[");
        const auto evs = cls.Events();
        for (size_t i = 0; i < evs.size(); ++i) {
            if (i > 0u) out.push_back(',');
            out.append("{\"name\":");  AppendJsonEscaped(out, evs[i].Name());
            out.append(",\"type\":");  AppendJsonEscaped(out, evs[i].GetType().FullName());
            out.push_back('}');
        }

        out.append("],\"mirrorCode\":");
        AppendJsonEscaped(out, GenerateMirrorCode(cls));
        out.push_back('}');
    }

    static void RpcQueryRun(const JsonValue& params,
                            std::string& out,
                            int& errCode,
                            std::string& errMsg) {
        if (!IsInitialized()) {
            errCode = -32001;
            errMsg  = "SxIL2CPP runtime is not initialized";
            return;
        }
        ThreadGuard guard;

        ClassQuery q;
        const std::string imgName      = params.GetString("image");
        const std::string ns           = params.GetString("namespace");
        const std::string name         = params.GetString("name");
        const std::string inherits     = params.GetString("inherits");
        const std::string implements   = params.GetString("implements");
        const std::string fieldPattern = params.GetString("fieldPattern");
        const std::string methodName   = params.GetString("methodName");
        const std::string methodPat    = params.GetString("methodPattern");
        const std::string methodRet    = params.GetString("methodReturn");

        if (!ns.empty())         q.Namespace(ns);
        if (!name.empty())       q.Name(name);
        if (!inherits.empty())   q.Inherits(inherits);
        if (!implements.empty()) q.Implements(implements);
        if (!fieldPattern.empty()) {
            q.HasField(FieldQuery().PatternContains(fieldPattern));
        }

        if (const JsonValue* ftNode = params.Find("fieldTypes")) {
            if (ftNode->IsArray()) {
                for (const JsonValue& ft : ftNode->arrVal) {
                    if (ft.IsString() && !ft.strVal.empty()) {
                        q.HasFieldType(ft.strVal);
                    }
                }
            } else if (ftNode->IsString() && !ftNode->strVal.empty()) {
                std::string_view rem(ftNode->strVal);
                while (!rem.empty()) {
                    const size_t comma = rem.find(',');
                    const std::string_view part = TrimAscii(comma == std::string_view::npos ? rem : rem.substr(0, comma));
                    if (!part.empty()) q.HasFieldType(part);
                    if (comma == std::string_view::npos) break;
                    rem.remove_prefix(comma + 1u);
                }
            }
        }

        uint64_t fc = 0, fcMin = 0, fcMax = 0;
        if (params.TryGetUint64("fieldCount", fc)) {
            q.HasFieldCount(static_cast<size_t>(fc));
        } else if (params.TryGetUint64("fieldCountMin", fcMin) || params.TryGetUint64("fieldCountMax", fcMax)) {
            const size_t lo = params.TryGetUint64("fieldCountMin", fcMin) ? static_cast<size_t>(fcMin) : 0u;
            const size_t hi = params.TryGetUint64("fieldCountMax", fcMax) ? static_cast<size_t>(fcMax) : 9999u;
            q.FieldCountRange(lo, hi);
        }

        if (!methodName.empty() || !methodPat.empty() || !methodRet.empty()) {
            MethodQuery mq;
            if (!methodName.empty()) mq.Name(methodName);
            if (!methodPat.empty())  mq.PatternContains(methodPat);
            if (!methodRet.empty())  mq.Returns(methodRet);
            q.HasMethod(std::move(mq));
        }

        bool bVal = false;
        if (params.TryGetBool("isEnum", bVal))      q.IsEnum(bVal);
        if (params.TryGetBool("isValueType", bVal)) q.IsValueType(bVal);
        if (params.TryGetBool("isInterface", bVal)) q.IsInterface(bVal);
        if (params.TryGetBool("isAbstract", bVal))  q.IsAbstract(bVal);

        uint64_t limit = 50u;
        (void)params.TryGetUint64("limit", limit);
        if (limit == 0u) limit = 50u;
        if (limit > 200u) limit = 200u;

        std::vector<Class> matches;
        if (!imgName.empty()) {
            const Image img = Image::Find(imgName);
            if (img.Valid()) {
                matches = img.FindClasses(q);
            }
        } else {
            q.AcrossAllImages(true);
            matches = Domain::Current().FindClasses(q);
        }

        const size_t returned = (std::min)(matches.size(), static_cast<size_t>(limit));
        out = "{\"count\":" + std::to_string(matches.size()) + ",\"matches\":[";
        for (size_t i = 0; i < returned; ++i) {
            if (i > 0u) out.push_back(',');
            const Image img = matches[i].GetImage();
            AppendClassSummaryJson(out, matches[i], img.Valid() ? img.Name() : std::string_view{});
        }
        out.append("],\"mirrorCode\":");
        AppendJsonEscaped(out, !matches.empty() ? GenerateMirrorCode(matches[0]) : std::string{});
        out.push_back('}');
    }

    void RpcScenesList(std::string& out, int& errCode, std::string& errMsg) {
        if (!IsInitialized()) {
            errCode = -32001;
            errMsg  = "SxIL2CPP runtime is not initialized";
            return;
        }

        std::string json;
        const bool ran = RunOnUnityOrAttached([&]() {
            json = "{\"scenes\":[";
            const int32_t count = Unity::SceneManager::SceneCount();
            const Unity::Scene active = Unity::SceneManager::ActiveScene();
            bool firstScene = true;

            for (int32_t i = 0; i < count && i < 64; ++i) {
                const Unity::Scene sc = Unity::SceneManager::SceneAt(i);
                if (!sc.Valid()) continue;
                if (!firstScene) json.push_back(',');
                firstScene = false;

                json.append("{\"handle\":" + std::to_string(sc.handle));
                json.append(",\"name\":");       AppendJsonEscaped(json, sc.Name());
                json.append(",\"path\":");       AppendJsonEscaped(json, sc.Path());
                json.append(",\"buildIndex\":" + std::to_string(sc.BuildIndex()));
                json.append(",\"isLoaded\":");   json.append(sc.IsLoaded() ? "true" : "false");
                json.append(",\"isActive\":");   json.append((sc.handle == active.handle) ? "true" : "false");
                json.append(",\"rootCount\":" + std::to_string(sc.RootCount()));
                json.append(",\"roots\":[");

                const auto roots = sc.GetRootGameObjects();
                const size_t maxRoots = (std::min)(roots.size(), size_t{256u});
                bool firstRoot = true;
                for (size_t r = 0; r < maxRoots; ++r) {
                    const Unity::GameObject& go = roots[r];
                    if (!go.Valid()) continue;
                    const std::string h = handles_.Issue(go.Raw());
                    if (h.empty()) continue;

                    if (!firstRoot) json.push_back(',');
                    firstRoot = false;
                    json.append("{\"handle\":");             AppendJsonEscaped(json, h);
                    json.append(",\"name\":");               AppendJsonEscaped(json, go.Name());
                    json.append(",\"activeSelf\":");         json.append(go.ActiveSelf() ? "true" : "false");
                    json.append(",\"activeInHierarchy\":");  json.append(go.ActiveInHierarchy() ? "true" : "false");
                    json.append(",\"layer\":" + std::to_string(go.Layer()));
                    json.append(",\"tag\":");                AppendJsonEscaped(json, go.Tag());
                    json.push_back('}');
                }
                json.append("]}");
            }
            json.append("]}");
        }, options_.dispatchTimeoutMs);

        if (!ran) {
            errCode = -32004;
            errMsg  = "Unity main-thread dispatch timed out";
            return;
        }
        out = std::move(json);
    }

    void RpcHandlesList(std::string& out, int& errCode, std::string& errMsg) {
        if (!IsInitialized()) {
            errCode = -32001;
            errMsg  = "SxIL2CPP runtime is not initialized";
            return;
        }
        std::string json;
        const bool ran = RunOnUnityOrAttached([&]() {
            const Exports& ex = GetExports();
            const auto live = handles_.ListLive();
            json = "{\"handles\":[";
            for (size_t i = 0; i < live.size(); ++i) {
                if (i > 0u) json.push_back(',');
                Il2CppClass* cls = (live[i].second && ex.il2cpp_object_get_class)
                    ? ex.il2cpp_object_get_class(live[i].second)
                    : nullptr;
                json.append("{\"handle\":"); AppendJsonEscaped(json, live[i].first);
                json.append(",\"class\":");  AppendJsonEscaped(json, cls ? Class(cls).FullName() : std::string("Object"));
                json.append(",\"alive\":true}");
            }
            json.append("]}");
        }, options_.dispatchTimeoutMs);

        if (!ran) {
            errCode = -32004;
            errMsg  = "Unity main-thread dispatch timed out";
            return;
        }
        out = std::move(json);
    }

    void RpcObjectInspect(const JsonValue& params,
                          std::string& out,
                          int& errCode,
                          std::string& errMsg) {
        if (!IsInitialized()) {
            errCode = -32001;
            errMsg  = "SxIL2CPP runtime is not initialized";
            return;
        }

        const std::string handleId = params.GetString("handle");
        if (handleId.empty()) {
            errCode = -32602;
            errMsg  = "object.inspect requires opaque 'handle' (e.g. 'h_1')";
            return;
        }

        int64_t maxDepth = 2;
        bool includeStatic = false;
        bool includeInherited = true;
        (void)params.TryGetInt64("maxDepth", maxDepth);
        (void)params.TryGetBool("includeStatic", includeStatic);
        (void)params.TryGetBool("includeInherited", includeInherited);
        if (maxDepth < 1) maxDepth = 1;
        if (maxDepth > 6) maxDepth = 6;

        std::string json;
        int localErr = 0;
        std::string localMsg;

        const bool ran = RunOnUnityOrAttached([&]() {
            Il2CppObject* obj = handles_.Resolve(handleId);
            if (!obj) {
                localErr = -32002;
                localMsg = "Invalid or expired object handle '" + handleId + "'";
                return;
            }

            const Exports& ex = GetExports();
            Il2CppClass* klass = ex.il2cpp_object_get_class ? ex.il2cpp_object_get_class(obj) : nullptr;
            if (!klass) {
                localErr = -32002;
                localMsg = "Failed to query runtime class for handle '" + handleId + "'";
                return;
            }

            Inspector::InspectOptions iopts{};
            iopts.maxDepth         = static_cast<int>(maxDepth);
            iopts.includeStatic    = includeStatic;
            iopts.includeInherited = includeInherited;
            const std::string dumpText = Inspector::DumpObject(obj, iopts);

            json.reserve(2048u);
            json.append("{\"handle\":");    AppendJsonEscaped(json, handleId);
            json.append(",\"class\":");     AppendJsonEscaped(json, Class(klass).FullName());
            json.append(",\"dumpText\":");  AppendJsonEscaped(json, dumpText);
            json.append(",\"fields\":[");

            bool firstField = true;
            const auto* objBytes = reinterpret_cast<const uint8_t*>(obj);
            for (Il2CppClass* cur = klass; cur != nullptr;
                 cur = ex.il2cpp_class_get_parent ? ex.il2cpp_class_get_parent(cur) : nullptr) {
                const std::string declName = Class(cur).FullName();
                const void* staticData = (includeStatic && ex.il2cpp_class_get_static_field_data)
                    ? ex.il2cpp_class_get_static_field_data(cur)
                    : nullptr;

                void* iter = nullptr;
                while (ex.il2cpp_class_get_fields) {
                    FieldInfo* field = ex.il2cpp_class_get_fields(cur, &iter);
                    if (!field) break;

                    const uint32_t flags = ex.il2cpp_field_get_flags
                        ? static_cast<uint32_t>(ex.il2cpp_field_get_flags(field))
                        : 0u;
                    const bool isStatic  = (flags & FieldAttr::Static) != 0u;
                    const bool isLiteral = (flags & FieldAttr::Literal) != 0u;
                    if (isLiteral) continue;
                    if (isStatic && !includeStatic) continue;

                    const char* fName = ex.il2cpp_field_get_name ? ex.il2cpp_field_get_name(field) : "";
                    const Il2CppType* fType = ex.il2cpp_field_get_type ? ex.il2cpp_field_get_type(field) : nullptr;
                    const size_t offset = ex.il2cpp_field_get_offset ? ex.il2cpp_field_get_offset(field) : 0u;

                    const void* valAddr = nullptr;
                    if (isStatic) {
                        if (staticData && offset != static_cast<size_t>(-1) && offset <= 0x01000000u) {
                            valAddr = static_cast<const uint8_t*>(staticData) + offset;
                        }
                    } else {
                        valAddr = objBytes + offset;
                    }

                    bool editable = false;
                    std::string childHandle;
                    const std::string valJson = valAddr
                        ? FormatFieldValueJson(ex, fType, valAddr, handles_, editable, childHandle)
                        : std::string("null");
                    if (!options_.allowWrites) editable = false;

                    const TypeEnum te = (fType && ex.il2cpp_type_get_type)
                        ? static_cast<TypeEnum>(ex.il2cpp_type_get_type(fType) & 0xFF)
                        : TypeEnum::End;

                    if (!firstField) json.push_back(',');
                    firstField = false;
                    json.append("{\"name\":");            AppendJsonEscaped(json, fName ? fName : "");
                    json.append(",\"declaringClass\":");  AppendJsonEscaped(json, declName);
                    json.append(",\"type\":");            AppendJsonEscaped(json, Type(fType).FullName());
                    json.append(",\"typeKind\":");        AppendJsonEscaped(json, TypeEnumToString(te));
                    json.append(",\"offset\":" + std::to_string(offset));
                    json.append(",\"offsetHex\":");       AppendJsonEscaped(json, FormatHexU64(static_cast<uint64_t>(offset)));
                    json.append(",\"isStatic\":");        json.append(isStatic ? "true" : "false");
                    json.append(",\"editable\":");        json.append(editable ? "true" : "false");
                    json.append(",\"value\":");           json.append(valJson);
                    if (!childHandle.empty()) {
                        json.append(",\"childHandle\":"); AppendJsonEscaped(json, childHandle);
                    }
                    json.push_back('}');
                }

                if (!includeInherited) break;
            }
            json.append("]}");
        }, options_.dispatchTimeoutMs);

        if (!ran) {
            errCode = -32004;
            errMsg  = "Unity main-thread dispatch timed out";
            return;
        }
        if (localErr != 0) {
            errCode = localErr;
            errMsg  = std::move(localMsg);
            return;
        }
        out = std::move(json);
    }

    void RpcObjectSetField(const JsonValue& params,
                           std::string& out,
                           int& errCode,
                           std::string& errMsg) {
        if (!IsInitialized()) {
            errCode = -32001;
            errMsg  = "SxIL2CPP runtime is not initialized";
            return;
        }
        if (!options_.allowWrites) {
            errCode = -32003;
            errMsg  = "DevBridge writes are disabled (Options::allowWrites == false)";
            return;
        }

        const std::string handleId  = params.GetString("handle");
        const std::string fieldName = params.GetString("field");
        const JsonValue* valueNode  = params.Find("value");
        if (handleId.empty() || fieldName.empty() || !valueNode) {
            errCode = -32602;
            errMsg  = "object.setField requires 'handle', 'field', and 'value'";
            return;
        }

        bool wantStatic = false;
        const bool hasStaticParam = params.TryGetBool("static", wantStatic);

        std::string json;
        int localErr = 0;
        std::string localMsg;

        const bool ran = RunOnUnityOrAttached([&]() {
            Il2CppObject* obj = handles_.Resolve(handleId);
            if (!obj) {
                localErr = -32002;
                localMsg = "Invalid or expired object handle '" + handleId + "'";
                return;
            }

            const Exports& ex = GetExports();
            Il2CppClass* klass = ex.il2cpp_object_get_class ? ex.il2cpp_object_get_class(obj) : nullptr;
            if (!klass) {
                localErr = -32002;
                localMsg = "Unable to resolve class for handle";
                return;
            }

            const Field f = Class(klass).Field(fieldName, true);
            if (!f.Valid()) {
                localErr = -32602;
                localMsg = "Field '" + fieldName + "' not found on '" + Class(klass).FullName() + "'";
                return;
            }
            if (f.IsLiteral()) {
                localErr = -32602;
                localMsg = "Cannot modify const/literal field '" + fieldName + "'";
                return;
            }
            const bool isStatic = f.IsStatic();
            if (hasStaticParam && isStatic != wantStatic) {
                localErr = -32602;
                localMsg = "Static flag mismatch for field '" + fieldName + "'";
                return;
            }

            std::string writeErr;
            if (!WriteTypedFieldValue(ex, obj, f.Raw(), isStatic, *valueNode, handles_, writeErr)) {
                localErr = -32602;
                localMsg = std::move(writeErr);
                return;
            }

            json = "{\"ok\":true,\"handle\":" + JsonString(handleId) +
                   ",\"field\":" + JsonString(fieldName) +
                   ",\"value\":" + SerializeJsonValue(*valueNode) + "}";
        }, options_.dispatchTimeoutMs);

        if (!ran) {
            errCode = -32004;
            errMsg  = "Unity main-thread dispatch timed out";
            return;
        }
        if (localErr != 0) {
            errCode = localErr;
            errMsg  = std::move(localMsg);
            return;
        }
        out = std::move(json);
    }

    std::mutex              lifecycleMutex_;
    Options                 options_{};
    bool                    authRequired_   = false;
    bool                    wsaStarted_     = false;
    SocketFd                listenFd_       = kInvalidSocket;
    std::atomic<bool>       running_{false};
    std::atomic<bool>       stopRequested_{false};
    std::atomic<uint16_t>   boundPort_{0};
    std::atomic<uint32_t>   activeClients_{0};
    std::atomic<uint32_t>   wsClients_{0};
    std::atomic<uint64_t>   requestsServed_{0};
    std::atomic<uint64_t>   dumpCounter_{1};
    uint64_t                startSteadyMs_  = 0;
    uint32_t                logSinkToken_   = 0;
    std::thread             worker_;

    HandleTable             handles_;
    std::mutex              broadcastMutex_;
    std::deque<std::string> broadcastQueue_;
};

} // namespace

// =============================================================================
// Public Sx::DevBridge API
// =============================================================================
bool Start(const Options& options) {
    return DevBridgeServer::Instance().Start(options);
}

void Stop() noexcept {
    DevBridgeServer::Instance().Stop();
}

bool IsRunning() noexcept {
    return DevBridgeServer::Instance().IsRunning();
}

uint16_t BoundPort() noexcept {
    return DevBridgeServer::Instance().BoundPort();
}

std::string AuthToken() {
    return DevBridgeServer::Instance().AuthToken();
}

std::string EndpointUrl() {
    return DevBridgeServer::Instance().EndpointUrl();
}

Status GetStatus() {
    return DevBridgeServer::Instance().GetStatus();
}

std::string RegisterObject(Il2CppObject* obj) {
    return DevBridgeServer::Instance().RegisterObject(obj);
}

void BroadcastEvent(std::string_view eventName, std::string_view jsonPayload) {
    DevBridgeServer::Instance().BroadcastEvent(eventName, jsonPayload);
}

} // namespace Sx::DevBridge

#else

namespace Sx::DevBridge::Detail {
void DisabledDevBridgeAnchor() noexcept {}
} // namespace Sx::DevBridge::Detail

#endif
