#pragma once

#include "../Platform/Platform.hpp"

#ifndef SX_ENABLE_COROUTINES
    #define SX_ENABLE_COROUTINES 0
#endif

#include "Nullable.hpp"
#include "TypeMap.hpp"
#include "../API/Class.hpp"
#include "../API/Exception.hpp"
#include "../API/Image.hpp"
#include "../API/Method.hpp"
#include "../API/Object.hpp"
#include "../Core/Exports.hpp"
#include "../Core/GcHandle.hpp"
#include "../Core/Marshal.hpp"
#include "../Core/Types.hpp"

#include <array>
#include <atomic>
#include <cmath>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

#if SX_ENABLE_COROUTINES
    #if __has_include(<coroutine>)
        #include <coroutine>
        #define SX_SYSTEM_HAS_COROUTINE_HEADER 1
        #define SX_SYSTEM_CORO_NS ::std
    #elif __has_include(<experimental/coroutine>)
        #include <experimental/coroutine>
        #define SX_SYSTEM_HAS_COROUTINE_HEADER 1
        #define SX_SYSTEM_CORO_NS ::std::experimental
    #else
        #define SX_SYSTEM_HAS_COROUTINE_HEADER 0
    #endif
#else
    #define SX_SYSTEM_HAS_COROUTINE_HEADER 0
#endif

namespace Sx {

// Forward declaration from Core/CacheRegistry.hpp (keeps ModernTypes.hpp free of <functional>).
using ShutdownHookFn = void (*)();
void RegisterShutdownHook(ShutdownHookFn fn) noexcept;

} // namespace Sx

namespace Sx::System {

namespace Detail {

[[nodiscard]] constexpr int64_t SaturatingAddInt64(int64_t a, int64_t b) noexcept {
    const uint64_t ua  = static_cast<uint64_t>(a);
    const uint64_t ub  = static_cast<uint64_t>(b);
    const uint64_t sum = ua + ub;
    if (((ua ^ sum) & (ub ^ sum) & 0x8000000000000000ULL) != 0ULL) {
        return a >= 0 ? (std::numeric_limits<int64_t>::max)() : (std::numeric_limits<int64_t>::min)();
    }
    return static_cast<int64_t>(sum);
}

[[nodiscard]] constexpr int64_t SaturatingSubInt64(int64_t a, int64_t b) noexcept {
    const uint64_t ua   = static_cast<uint64_t>(a);
    const uint64_t ub   = static_cast<uint64_t>(b);
    const uint64_t diff = ua - ub;
    if (((ua ^ ub) & (ua ^ diff) & 0x8000000000000000ULL) != 0ULL) {
        return a >= 0 ? (std::numeric_limits<int64_t>::max)() : (std::numeric_limits<int64_t>::min)();
    }
    return static_cast<int64_t>(diff);
}

[[nodiscard]] constexpr int64_t SaturatingNegInt64(int64_t a) noexcept {
    if (a == (std::numeric_limits<int64_t>::min)()) {
        return (std::numeric_limits<int64_t>::max)();
    }
    return -a;
}

} // namespace Detail

// -----------------------------------------------------------------------------
// TimeSpan (8 bytes, exact layout of System.TimeSpan)
// -----------------------------------------------------------------------------
struct TimeSpan {
    static constexpr int64_t kTicksPerMillisecond = 10000LL;
    static constexpr int64_t kTicksPerSecond      = 10000000LL;
    static constexpr int64_t kTicksPerMinute      = 600000000LL;
    static constexpr int64_t kTicksPerHour        = 36000000000LL;
    static constexpr int64_t kTicksPerDay         = 864000000000LL;

    int64_t ticks = 0;

    constexpr TimeSpan() noexcept = default;
    constexpr explicit TimeSpan(int64_t rawTicks) noexcept : ticks(rawTicks) {}

    [[nodiscard]] static constexpr TimeSpan Zero() noexcept { return TimeSpan(0); }
    [[nodiscard]] static constexpr TimeSpan FromTicks(int64_t rawTicks) noexcept { return TimeSpan(rawTicks); }

    [[nodiscard]] static TimeSpan FromSeconds(double seconds) noexcept {
        if (!std::isfinite(seconds)) return Zero();
        const double raw = seconds * static_cast<double>(kTicksPerSecond);
        constexpr double kMinD = static_cast<double>((std::numeric_limits<int64_t>::min)());
        constexpr double kMaxD = static_cast<double>((std::numeric_limits<int64_t>::max)());
        if (raw <= kMinD) return TimeSpan((std::numeric_limits<int64_t>::min)());
        if (raw >= kMaxD) return TimeSpan((std::numeric_limits<int64_t>::max)());
        return TimeSpan(static_cast<int64_t>(std::llround(raw)));
    }

    [[nodiscard]] static TimeSpan FromMilliseconds(double ms) noexcept {
        if (!std::isfinite(ms)) return Zero();
        const double raw = ms * static_cast<double>(kTicksPerMillisecond);
        constexpr double kMinD = static_cast<double>((std::numeric_limits<int64_t>::min)());
        constexpr double kMaxD = static_cast<double>((std::numeric_limits<int64_t>::max)());
        if (raw <= kMinD) return TimeSpan((std::numeric_limits<int64_t>::min)());
        if (raw >= kMaxD) return TimeSpan((std::numeric_limits<int64_t>::max)());
        return TimeSpan(static_cast<int64_t>(std::llround(raw)));
    }

    [[nodiscard]] constexpr int64_t Ticks() const noexcept { return ticks; }
    [[nodiscard]] constexpr double  TotalMilliseconds() const noexcept {
        return static_cast<double>(ticks) / static_cast<double>(kTicksPerMillisecond);
    }
    [[nodiscard]] constexpr double  TotalSeconds() const noexcept {
        return static_cast<double>(ticks) / static_cast<double>(kTicksPerSecond);
    }
    [[nodiscard]] constexpr double  TotalMinutes() const noexcept {
        return static_cast<double>(ticks) / static_cast<double>(kTicksPerMinute);
    }
    [[nodiscard]] constexpr double  TotalHours() const noexcept {
        return static_cast<double>(ticks) / static_cast<double>(kTicksPerHour);
    }
    [[nodiscard]] constexpr double  TotalDays() const noexcept {
        return static_cast<double>(ticks) / static_cast<double>(kTicksPerDay);
    }

    [[nodiscard]] constexpr TimeSpan operator-() const noexcept {
        return TimeSpan(Detail::SaturatingNegInt64(ticks));
    }
    [[nodiscard]] constexpr TimeSpan operator+(const TimeSpan& rhs) const noexcept {
        return TimeSpan(Detail::SaturatingAddInt64(ticks, rhs.ticks));
    }
    [[nodiscard]] constexpr TimeSpan operator-(const TimeSpan& rhs) const noexcept {
        return TimeSpan(Detail::SaturatingSubInt64(ticks, rhs.ticks));
    }
    constexpr TimeSpan& operator+=(const TimeSpan& rhs) noexcept {
        ticks = Detail::SaturatingAddInt64(ticks, rhs.ticks);
        return *this;
    }
    constexpr TimeSpan& operator-=(const TimeSpan& rhs) noexcept {
        ticks = Detail::SaturatingSubInt64(ticks, rhs.ticks);
        return *this;
    }

    [[nodiscard]] constexpr bool operator==(const TimeSpan& rhs) const noexcept = default;
    [[nodiscard]] constexpr auto operator<=>(const TimeSpan& rhs) const noexcept = default;
};

// -----------------------------------------------------------------------------
// DateTime (8 bytes, exact layout of System.DateTime)
// Low 62 bits: 100ns ticks since 0001-01-01T00:00:00
// Top 2 bits : DateTimeKind (0 = Unspecified, 1 = Utc, 2/3 = Local)
// -----------------------------------------------------------------------------
enum class DateTimeKind : uint8_t {
    Unspecified = 0,
    Utc         = 1,
    Local       = 2,
};

struct DateTime {
    static constexpr uint64_t kTicksMask      = 0x3FFFFFFFFFFFFFFFULL;
    static constexpr int64_t  kMaxTicks       = 3155378975999999999LL; // 9999-12-31T23:59:59.9999999
    static constexpr int64_t  kUnixEpochTicks = 621355968000000000LL;  // 1970-01-01T00:00:00Z

    uint64_t dateData = 0;

    constexpr DateTime() noexcept = default;
    constexpr explicit DateTime(uint64_t rawDateData) noexcept : dateData(rawDateData) {}
    constexpr DateTime(int64_t ticks, DateTimeKind kind = DateTimeKind::Unspecified) noexcept
        : dateData(Encode(ticks, kind)) {}

    [[nodiscard]] static constexpr uint64_t Encode(int64_t ticks, DateTimeKind kind) noexcept {
        if (ticks < 0) ticks = 0;
        if (ticks > kMaxTicks) ticks = kMaxTicks;
        const uint64_t kindBits = static_cast<uint64_t>(static_cast<uint8_t>(kind) & 0x3u) << 62u;
        return (static_cast<uint64_t>(ticks) & kTicksMask) | kindBits;
    }

    [[nodiscard]] constexpr int64_t Ticks() const noexcept {
        return static_cast<int64_t>(dateData & kTicksMask);
    }

    [[nodiscard]] constexpr DateTimeKind Kind() const noexcept {
        const uint64_t rawKind = (dateData >> 62u) & 0x3ULL;
        if (rawKind == 0ULL) return DateTimeKind::Unspecified;
        if (rawKind == 1ULL) return DateTimeKind::Utc;
        return DateTimeKind::Local;
    }

    [[nodiscard]] constexpr int64_t ToUnixSeconds() const noexcept {
        const int64_t diff = Ticks() - kUnixEpochTicks;
        int64_t q = diff / TimeSpan::kTicksPerSecond;
        const int64_t r = diff % TimeSpan::kTicksPerSecond;
        if (r < 0) --q;
        return q;
    }

    [[nodiscard]] constexpr int64_t ToUnixMilliseconds() const noexcept {
        const int64_t diff = Ticks() - kUnixEpochTicks;
        int64_t q = diff / TimeSpan::kTicksPerMillisecond;
        const int64_t r = diff % TimeSpan::kTicksPerMillisecond;
        if (r < 0) --q;
        return q;
    }

    [[nodiscard]] static constexpr DateTime FromTicks(int64_t ticks,
                                                      DateTimeKind kind = DateTimeKind::Unspecified) noexcept {
        return DateTime(ticks, kind);
    }

    [[nodiscard]] static constexpr DateTime FromUnixSeconds(int64_t unixSeconds) noexcept {
        constexpr int64_t kMinUnixSec = -62135596800LL;
        constexpr int64_t kMaxUnixSec = 253402300799LL;
        if (unixSeconds < kMinUnixSec) return DateTime(0, DateTimeKind::Utc);
        if (unixSeconds > kMaxUnixSec) return DateTime(kMaxTicks, DateTimeKind::Utc);
        return DateTime(kUnixEpochTicks + unixSeconds * TimeSpan::kTicksPerSecond, DateTimeKind::Utc);
    }

    [[nodiscard]] static constexpr DateTime FromUnixMilliseconds(int64_t unixMs) noexcept {
        constexpr int64_t kMinUnixMs = -62135596800000LL;
        constexpr int64_t kMaxUnixMs = 253402300799999LL;
        if (unixMs < kMinUnixMs) return DateTime(0, DateTimeKind::Utc);
        if (unixMs > kMaxUnixMs) return DateTime(kMaxTicks, DateTimeKind::Utc);
        return DateTime(kUnixEpochTicks + unixMs * TimeSpan::kTicksPerMillisecond, DateTimeKind::Utc);
    }

    [[nodiscard]] constexpr DateTime operator+(const TimeSpan& span) const noexcept {
        return DateTime(Detail::SaturatingAddInt64(Ticks(), span.ticks), Kind());
    }

    [[nodiscard]] constexpr DateTime operator-(const TimeSpan& span) const noexcept {
        return DateTime(Detail::SaturatingSubInt64(Ticks(), span.ticks), Kind());
    }

    [[nodiscard]] constexpr TimeSpan operator-(const DateTime& rhs) const noexcept {
        return TimeSpan(Detail::SaturatingSubInt64(Ticks(), rhs.Ticks()));
    }

    [[nodiscard]] constexpr bool operator==(const DateTime& rhs) const noexcept {
        return Ticks() == rhs.Ticks();
    }

    [[nodiscard]] constexpr std::strong_ordering operator<=>(const DateTime& rhs) const noexcept {
        return Ticks() <=> rhs.Ticks();
    }
};

// -----------------------------------------------------------------------------
// Guid (16 bytes, exact layout of System.Guid / Microsoft RFC 4122 UUID)
// -----------------------------------------------------------------------------
struct Guid {
    uint32_t a = 0;
    uint16_t b = 0;
    uint16_t c = 0;
    uint8_t  d = 0;
    uint8_t  e = 0;
    uint8_t  f = 0;
    uint8_t  g = 0;
    uint8_t  h = 0;
    uint8_t  i = 0;
    uint8_t  j = 0;
    uint8_t  k = 0;

    [[nodiscard]] static constexpr Guid Empty() noexcept { return Guid{}; }
    [[nodiscard]] constexpr bool IsEmpty() const noexcept { return *this == Empty(); }
    [[nodiscard]] constexpr bool operator==(const Guid& rhs) const noexcept = default;

    [[nodiscard]] std::string ToString() const {
        static constexpr char kHex[] = "0123456789abcdef";
        char buf[36]{};
        auto putByte = [&](size_t pos, uint8_t v) noexcept {
            buf[pos]     = kHex[(v >> 4u) & 0xFu];
            buf[pos + 1] = kHex[v & 0xFu];
        };
        putByte(0,  static_cast<uint8_t>((a >> 24u) & 0xFFu));
        putByte(2,  static_cast<uint8_t>((a >> 16u) & 0xFFu));
        putByte(4,  static_cast<uint8_t>((a >> 8u)  & 0xFFu));
        putByte(6,  static_cast<uint8_t>(a & 0xFFu));
        buf[8] = '-';
        putByte(9,  static_cast<uint8_t>((b >> 8u) & 0xFFu));
        putByte(11, static_cast<uint8_t>(b & 0xFFu));
        buf[13] = '-';
        putByte(14, static_cast<uint8_t>((c >> 8u) & 0xFFu));
        putByte(16, static_cast<uint8_t>(c & 0xFFu));
        buf[18] = '-';
        putByte(19, d);
        putByte(21, e);
        buf[23] = '-';
        putByte(24, f);
        putByte(26, g);
        putByte(28, h);
        putByte(30, i);
        putByte(32, j);
        putByte(34, k);
        return std::string(buf, sizeof(buf));
    }

    [[nodiscard]] static bool TryParse(std::string_view text, Guid& out) noexcept {
        auto isSpace = [](char ch) noexcept {
            return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
        };
        while (!text.empty() && isSpace(text.front())) text.remove_prefix(1u);
        while (!text.empty() && isSpace(text.back())) text.remove_suffix(1u);

        if (text.size() == 38u &&
            ((text.front() == '{' && text.back() == '}') ||
             (text.front() == '(' && text.back() == ')'))) {
            text.remove_prefix(1u);
            text.remove_suffix(1u);
        }

        auto hexVal = [](char ch, uint8_t& nibble) noexcept -> bool {
            if (ch >= '0' && ch <= '9') { nibble = static_cast<uint8_t>(ch - '0'); return true; }
            if (ch >= 'a' && ch <= 'f') { nibble = static_cast<uint8_t>(ch - 'a' + 10); return true; }
            if (ch >= 'A' && ch <= 'F') { nibble = static_cast<uint8_t>(ch - 'A' + 10); return true; }
            return false;
        };

        auto parseHex = [&](std::string_view sv, uint32_t& acc) noexcept -> bool {
            uint32_t v = 0u;
            for (char ch : sv) {
                uint8_t n = 0u;
                if (!hexVal(ch, n)) return false;
                v = (v << 4u) | static_cast<uint32_t>(n);
            }
            acc = v;
            return true;
        };

        auto parseByte = [&](std::string_view sv, size_t off, uint8_t& dst) noexcept -> bool {
            uint8_t hi = 0u;
            uint8_t lo = 0u;
            if (!hexVal(sv[off], hi) || !hexVal(sv[off + 1u], lo)) return false;
            dst = static_cast<uint8_t>((hi << 4u) | lo);
            return true;
        };

        Guid parsed{};
        if (text.size() == 36u) {
            if (text[8] != '-' || text[13] != '-' || text[18] != '-' || text[23] != '-') {
                return false;
            }
            uint32_t aVal = 0u, bVal = 0u, cVal = 0u;
            if (!parseHex(text.substr(0, 8), aVal) ||
                !parseHex(text.substr(9, 4), bVal) ||
                !parseHex(text.substr(14, 4), cVal) ||
                !parseByte(text, 19, parsed.d) || !parseByte(text, 21, parsed.e) ||
                !parseByte(text, 24, parsed.f) || !parseByte(text, 26, parsed.g) ||
                !parseByte(text, 28, parsed.h) || !parseByte(text, 30, parsed.i) ||
                !parseByte(text, 32, parsed.j) || !parseByte(text, 34, parsed.k)) {
                return false;
            }
            parsed.a = aVal;
            parsed.b = static_cast<uint16_t>(bVal);
            parsed.c = static_cast<uint16_t>(cVal);
            out = parsed;
            return true;
        }

        if (text.size() == 32u) {
            uint32_t aVal = 0u, bVal = 0u, cVal = 0u;
            if (!parseHex(text.substr(0, 8), aVal) ||
                !parseHex(text.substr(8, 4), bVal) ||
                !parseHex(text.substr(12, 4), cVal) ||
                !parseByte(text, 16, parsed.d) || !parseByte(text, 18, parsed.e) ||
                !parseByte(text, 20, parsed.f) || !parseByte(text, 22, parsed.g) ||
                !parseByte(text, 24, parsed.h) || !parseByte(text, 26, parsed.i) ||
                !parseByte(text, 28, parsed.j) || !parseByte(text, 30, parsed.k)) {
                return false;
            }
            parsed.a = aVal;
            parsed.b = static_cast<uint16_t>(bVal);
            parsed.c = static_cast<uint16_t>(cVal);
            out = parsed;
            return true;
        }

        return false;
    }

    [[nodiscard]] constexpr std::array<uint8_t, 16> ToBytes() const noexcept {
        return {
            static_cast<uint8_t>(a & 0xFFu),
            static_cast<uint8_t>((a >> 8u) & 0xFFu),
            static_cast<uint8_t>((a >> 16u) & 0xFFu),
            static_cast<uint8_t>((a >> 24u) & 0xFFu),
            static_cast<uint8_t>(b & 0xFFu),
            static_cast<uint8_t>((b >> 8u) & 0xFFu),
            static_cast<uint8_t>(c & 0xFFu),
            static_cast<uint8_t>((c >> 8u) & 0xFFu),
            d, e, f, g, h, i, j, k
        };
    }

    [[nodiscard]] static constexpr Guid FromBytes(std::span<const uint8_t, 16> bytes) noexcept {
        Guid out{};
        out.a = static_cast<uint32_t>(bytes[0]) |
                (static_cast<uint32_t>(bytes[1]) << 8u) |
                (static_cast<uint32_t>(bytes[2]) << 16u) |
                (static_cast<uint32_t>(bytes[3]) << 24u);
        out.b = static_cast<uint16_t>(bytes[4] | (static_cast<uint16_t>(bytes[5]) << 8u));
        out.c = static_cast<uint16_t>(bytes[6] | (static_cast<uint16_t>(bytes[7]) << 8u));
        out.d = bytes[8];  out.e = bytes[9];  out.f = bytes[10]; out.g = bytes[11];
        out.h = bytes[12]; out.i = bytes[13]; out.j = bytes[14]; out.k = bytes[15];
        return out;
    }
};

// -----------------------------------------------------------------------------
// Decimal (16 bytes, exact .NET / Mono / CoreFX / COM DECIMAL layout)
// Offset  0: int32_t  flags (bit 31 = sign, bits 16..23 = scale 0..28)
// Offset  4: uint32_t hi    (bits 64..95 of 96-bit unsigned mantissa)
// Offset  8: uint32_t lo    (bits  0..31 of 96-bit unsigned mantissa)
// Offset 12: uint32_t mid   (bits 32..63 of 96-bit unsigned mantissa)
// -----------------------------------------------------------------------------
struct Decimal {
    int32_t  flags = 0;
    uint32_t hi    = 0;
    uint32_t lo    = 0;
    uint32_t mid   = 0;

    constexpr Decimal() noexcept = default;
    constexpr Decimal(int32_t flags_, uint32_t hi_, uint32_t lo_, uint32_t mid_) noexcept
        : flags(flags_), hi(hi_), lo(lo_), mid(mid_) {}

    [[nodiscard]] static constexpr Decimal Zero() noexcept { return Decimal{}; }

    [[nodiscard]] static constexpr Decimal FromInt64(int64_t value) noexcept {
        const bool neg     = value < 0;
        const uint64_t mag = neg ? (0ULL - static_cast<uint64_t>(value)) : static_cast<uint64_t>(value);
        const int32_t fl   = neg ? static_cast<int32_t>(0x80000000u) : 0;
        return Decimal(fl,
                       0u,
                       static_cast<uint32_t>(mag & 0xFFFFFFFFULL),
                       static_cast<uint32_t>(mag >> 32u));
    }

    [[nodiscard]] static constexpr Decimal FromUInt64(uint64_t value) noexcept {
        return Decimal(0,
                       0u,
                       static_cast<uint32_t>(value & 0xFFFFFFFFULL),
                       static_cast<uint32_t>(value >> 32u));
    }

    [[nodiscard]] static constexpr Decimal FromInt32(int32_t value) noexcept {
        return FromInt64(value);
    }

    [[nodiscard]] static constexpr Decimal FromParts(int32_t lo_,
                                                     int32_t mid_,
                                                     int32_t hi_,
                                                     bool    isNegative,
                                                     uint8_t scale) noexcept {
        const uint32_t fl = (isNegative ? 0x80000000u : 0u) |
                            (static_cast<uint32_t>(scale <= 28u ? scale : 28u) << 16u);
        return Decimal(static_cast<int32_t>(fl),
                       static_cast<uint32_t>(hi_),
                       static_cast<uint32_t>(lo_),
                       static_cast<uint32_t>(mid_));
    }

    [[nodiscard]] constexpr bool IsNegative() const noexcept {
        return (static_cast<uint32_t>(flags) & 0x80000000u) != 0u;
    }

    [[nodiscard]] constexpr uint8_t Scale() const noexcept {
        return static_cast<uint8_t>((static_cast<uint32_t>(flags) >> 16u) & 0xFFu);
    }

    [[nodiscard]] double ToDouble() const noexcept {
        static constexpr double kPow10[29] = {
            1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,
            1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19,
            1e20, 1e21, 1e22, 1e23, 1e24, 1e25, 1e26, 1e27, 1e28
        };
        double val = static_cast<double>(lo) +
                     static_cast<double>(mid) * 4294967296.0 +
                     static_cast<double>(hi)  * 18446744073709551616.0;
        const uint8_t sc = Scale();
        if (sc > 0u) {
            val /= (sc <= 28u) ? kPow10[sc] : std::pow(10.0, static_cast<double>(sc));
        }
        return IsNegative() ? -val : val;
    }

    [[nodiscard]] constexpr bool operator==(const Decimal& rhs) const noexcept = default;
};

// -----------------------------------------------------------------------------
// ValueTuple<Ts...>: Layout-matching C# System.ValueTuple`1..`8 structs
// -----------------------------------------------------------------------------
template <typename... Ts>
struct ValueTuple;

template <>
struct ValueTuple<> {
    [[nodiscard]] constexpr bool operator==(const ValueTuple&) const noexcept = default;
};

template <typename T1>
struct ValueTuple<T1> {
    T1 item1{};

    [[nodiscard]] constexpr bool operator==(const ValueTuple&) const noexcept = default;

    template <size_t I>
    [[nodiscard]] constexpr auto& Get() noexcept {
        static_assert(I == 0u, "ValueTuple index out of range");
        return item1;
    }
    template <size_t I>
    [[nodiscard]] constexpr const auto& Get() const noexcept {
        static_assert(I == 0u, "ValueTuple index out of range");
        return item1;
    }
};

template <typename T1, typename T2>
struct ValueTuple<T1, T2> {
    T1 item1{};
    T2 item2{};

    [[nodiscard]] constexpr bool operator==(const ValueTuple&) const noexcept = default;

    template <size_t I>
    [[nodiscard]] constexpr auto& Get() noexcept {
        static_assert(I < 2u, "ValueTuple index out of range");
        if constexpr (I == 0u) return item1; else return item2;
    }
    template <size_t I>
    [[nodiscard]] constexpr const auto& Get() const noexcept {
        static_assert(I < 2u, "ValueTuple index out of range");
        if constexpr (I == 0u) return item1; else return item2;
    }
};

template <typename T1, typename T2, typename T3>
struct ValueTuple<T1, T2, T3> {
    T1 item1{};
    T2 item2{};
    T3 item3{};

    [[nodiscard]] constexpr bool operator==(const ValueTuple&) const noexcept = default;

    template <size_t I>
    [[nodiscard]] constexpr auto& Get() noexcept {
        static_assert(I < 3u, "ValueTuple index out of range");
        if constexpr (I == 0u) return item1;
        else if constexpr (I == 1u) return item2;
        else return item3;
    }
    template <size_t I>
    [[nodiscard]] constexpr const auto& Get() const noexcept {
        static_assert(I < 3u, "ValueTuple index out of range");
        if constexpr (I == 0u) return item1;
        else if constexpr (I == 1u) return item2;
        else return item3;
    }
};

template <typename T1, typename T2, typename T3, typename T4>
struct ValueTuple<T1, T2, T3, T4> {
    T1 item1{};
    T2 item2{};
    T3 item3{};
    T4 item4{};

    [[nodiscard]] constexpr bool operator==(const ValueTuple&) const noexcept = default;

    template <size_t I>
    [[nodiscard]] constexpr auto& Get() noexcept {
        static_assert(I < 4u, "ValueTuple index out of range");
        if constexpr (I == 0u) return item1;
        else if constexpr (I == 1u) return item2;
        else if constexpr (I == 2u) return item3;
        else return item4;
    }
    template <size_t I>
    [[nodiscard]] constexpr const auto& Get() const noexcept {
        static_assert(I < 4u, "ValueTuple index out of range");
        if constexpr (I == 0u) return item1;
        else if constexpr (I == 1u) return item2;
        else if constexpr (I == 2u) return item3;
        else return item4;
    }
};

template <typename T1, typename T2, typename T3, typename T4, typename T5>
struct ValueTuple<T1, T2, T3, T4, T5> {
    T1 item1{};
    T2 item2{};
    T3 item3{};
    T4 item4{};
    T5 item5{};

    [[nodiscard]] constexpr bool operator==(const ValueTuple&) const noexcept = default;

    template <size_t I>
    [[nodiscard]] constexpr auto& Get() noexcept {
        static_assert(I < 5u, "ValueTuple index out of range");
        if constexpr (I == 0u) return item1;
        else if constexpr (I == 1u) return item2;
        else if constexpr (I == 2u) return item3;
        else if constexpr (I == 3u) return item4;
        else return item5;
    }
    template <size_t I>
    [[nodiscard]] constexpr const auto& Get() const noexcept {
        static_assert(I < 5u, "ValueTuple index out of range");
        if constexpr (I == 0u) return item1;
        else if constexpr (I == 1u) return item2;
        else if constexpr (I == 2u) return item3;
        else if constexpr (I == 3u) return item4;
        else return item5;
    }
};

template <typename T1, typename T2, typename T3, typename T4, typename T5, typename T6>
struct ValueTuple<T1, T2, T3, T4, T5, T6> {
    T1 item1{};
    T2 item2{};
    T3 item3{};
    T4 item4{};
    T5 item5{};
    T6 item6{};

    [[nodiscard]] constexpr bool operator==(const ValueTuple&) const noexcept = default;

    template <size_t I>
    [[nodiscard]] constexpr auto& Get() noexcept {
        static_assert(I < 6u, "ValueTuple index out of range");
        if constexpr (I == 0u) return item1;
        else if constexpr (I == 1u) return item2;
        else if constexpr (I == 2u) return item3;
        else if constexpr (I == 3u) return item4;
        else if constexpr (I == 4u) return item5;
        else return item6;
    }
    template <size_t I>
    [[nodiscard]] constexpr const auto& Get() const noexcept {
        static_assert(I < 6u, "ValueTuple index out of range");
        if constexpr (I == 0u) return item1;
        else if constexpr (I == 1u) return item2;
        else if constexpr (I == 2u) return item3;
        else if constexpr (I == 3u) return item4;
        else if constexpr (I == 4u) return item5;
        else return item6;
    }
};

template <typename T1, typename T2, typename T3, typename T4, typename T5, typename T6, typename T7>
struct ValueTuple<T1, T2, T3, T4, T5, T6, T7> {
    T1 item1{};
    T2 item2{};
    T3 item3{};
    T4 item4{};
    T5 item5{};
    T6 item6{};
    T7 item7{};

    [[nodiscard]] constexpr bool operator==(const ValueTuple&) const noexcept = default;

    template <size_t I>
    [[nodiscard]] constexpr auto& Get() noexcept {
        static_assert(I < 7u, "ValueTuple index out of range");
        if constexpr (I == 0u) return item1;
        else if constexpr (I == 1u) return item2;
        else if constexpr (I == 2u) return item3;
        else if constexpr (I == 3u) return item4;
        else if constexpr (I == 4u) return item5;
        else if constexpr (I == 5u) return item6;
        else return item7;
    }
    template <size_t I>
    [[nodiscard]] constexpr const auto& Get() const noexcept {
        static_assert(I < 7u, "ValueTuple index out of range");
        if constexpr (I == 0u) return item1;
        else if constexpr (I == 1u) return item2;
        else if constexpr (I == 2u) return item3;
        else if constexpr (I == 3u) return item4;
        else if constexpr (I == 4u) return item5;
        else if constexpr (I == 5u) return item6;
        else return item7;
    }
};

// 8+ elements match C# System.ValueTuple`8<T1..T7, TRest> nesting
template <typename T1, typename T2, typename T3, typename T4,
          typename T5, typename T6, typename T7, typename T8, typename... Rest>
struct ValueTuple<T1, T2, T3, T4, T5, T6, T7, T8, Rest...> {
    T1                         item1{};
    T2                         item2{};
    T3                         item3{};
    T4                         item4{};
    T5                         item5{};
    T6                         item6{};
    T7                         item7{};
    ValueTuple<T8, Rest...>    rest{};

    [[nodiscard]] constexpr bool operator==(const ValueTuple&) const noexcept = default;

    template <size_t I>
    [[nodiscard]] constexpr auto& Get() noexcept {
        static_assert(I < 8u + sizeof...(Rest), "ValueTuple index out of range");
        if constexpr (I == 0u) return item1;
        else if constexpr (I == 1u) return item2;
        else if constexpr (I == 2u) return item3;
        else if constexpr (I == 3u) return item4;
        else if constexpr (I == 4u) return item5;
        else if constexpr (I == 5u) return item6;
        else if constexpr (I == 6u) return item7;
        else return rest.template Get<I - 7u>();
    }
    template <size_t I>
    [[nodiscard]] constexpr const auto& Get() const noexcept {
        static_assert(I < 8u + sizeof...(Rest), "ValueTuple index out of range");
        if constexpr (I == 0u) return item1;
        else if constexpr (I == 1u) return item2;
        else if constexpr (I == 2u) return item3;
        else if constexpr (I == 3u) return item4;
        else if constexpr (I == 4u) return item5;
        else if constexpr (I == 5u) return item6;
        else if constexpr (I == 6u) return item7;
        else return rest.template Get<I - 7u>();
    }
};

template <size_t I, typename... Ts>
[[nodiscard]] constexpr decltype(auto) get(ValueTuple<Ts...>& t) noexcept {
    return t.template Get<I>();
}
template <size_t I, typename... Ts>
[[nodiscard]] constexpr decltype(auto) get(const ValueTuple<Ts...>& t) noexcept {
    return t.template Get<I>();
}
template <size_t I, typename... Ts>
[[nodiscard]] constexpr decltype(auto) get(ValueTuple<Ts...>&& t) noexcept {
    return std::move(t.template Get<I>());
}

// -----------------------------------------------------------------------------
// NativeArray<T>: Zero-copy DOTS / Jobs view matching Unity.Collections.NativeArray<T>
// Release player layout: { void* m_Buffer; int32_t m_Length; int32_t m_AllocatorLabel; }
// -----------------------------------------------------------------------------
template <typename T>
struct NativeArray {
    using value_type = T;

    void*   buffer    = nullptr;
    int32_t length    = 0;
    int32_t allocator = 0;

    constexpr NativeArray() noexcept = default;
    constexpr NativeArray(void* buf, int32_t len, int32_t alloc = 0) noexcept
        : buffer(buf), length(len), allocator(alloc) {}

    [[nodiscard]] constexpr T* Data() const noexcept {
        return static_cast<T*>(buffer);
    }

    [[nodiscard]] constexpr int32_t Length() const noexcept {
        return (buffer != nullptr && length > 0) ? length : 0;
    }

    [[nodiscard]] constexpr bool Empty() const noexcept {
        return buffer == nullptr || length <= 0;
    }

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return buffer != nullptr && length >= 0;
    }

    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return Valid();
    }

    [[nodiscard]] constexpr std::span<T> AsSpan() const noexcept {
        return (!buffer || length <= 0)
            ? std::span<T>{}
            : std::span<T>(static_cast<T*>(buffer), static_cast<size_t>(length));
    }

    [[nodiscard]] constexpr T& operator[](int32_t index) const noexcept {
        return static_cast<T*>(buffer)[index];
    }

    [[nodiscard]] T At(int32_t index) const noexcept {
        if (!buffer || index < 0 || index >= length) return T{};
        T out{};
        std::memcpy(&out, static_cast<const T*>(buffer) + index, sizeof(T));
        return out;
    }

    [[nodiscard]] constexpr T* begin() const noexcept { return Data(); }
    [[nodiscard]] constexpr T* end() const noexcept {
        T* d = Data();
        return d ? (d + Length()) : nullptr;
    }

    [[nodiscard]] constexpr bool operator==(const NativeArray& rhs) const noexcept = default;
};

namespace Detail {

[[nodiscard]] inline Sx::Class FindClassAcrossImages(std::string_view ns,
                                                     std::string_view name,
                                                     bool tryCorlibFirst = true) {
    if (tryCorlibFirst) {
        if (const Sx::Image corlib = Sx::Image::Corlib(); corlib.Valid()) {
            if (const Sx::Class cls = corlib.GetClass(ns, name); cls.Valid()) {
                return cls;
            }
        }
    } else {
        if (const Sx::Image core = Sx::Image::UnityCore(); core.Valid()) {
            if (const Sx::Class cls = core.GetClass(ns, name); cls.Valid()) {
                return cls;
            }
        }
    }
    for (const Sx::Image& img : Sx::Image::All()) {
        if (const Sx::Class cls = img.GetClass(ns, name); cls.Valid()) {
            return cls;
        }
    }
    return {};
}

// Per-Il2CppClass* lock-free cache for AsyncOperation & Task<T> methods (cleared on Shutdown)
struct CachedAsyncOpMethods {
    static constexpr size_t kSlotCount = 6u;

    const MethodInfo* getIsDone               = nullptr;
    const MethodInfo* getProgress             = nullptr;
    const MethodInfo* getAllowSceneActivation = nullptr;
    const MethodInfo* setAllowSceneActivation = nullptr;
    const MethodInfo* getPriority             = nullptr;
    const MethodInfo* setPriority             = nullptr;

    void StoreRelaxed(std::array<std::atomic<const MethodInfo*>, kSlotCount>& dst) const noexcept {
        dst[0].store(getIsDone, std::memory_order_relaxed);
        dst[1].store(getProgress, std::memory_order_relaxed);
        dst[2].store(getAllowSceneActivation, std::memory_order_relaxed);
        dst[3].store(setAllowSceneActivation, std::memory_order_relaxed);
        dst[4].store(getPriority, std::memory_order_relaxed);
        dst[5].store(setPriority, std::memory_order_relaxed);
    }

    static CachedAsyncOpMethods LoadRelaxed(
        const std::array<std::atomic<const MethodInfo*>, kSlotCount>& src) noexcept {
        CachedAsyncOpMethods m{};
        m.getIsDone               = src[0].load(std::memory_order_relaxed);
        m.getProgress             = src[1].load(std::memory_order_relaxed);
        m.getAllowSceneActivation = src[2].load(std::memory_order_relaxed);
        m.setAllowSceneActivation = src[3].load(std::memory_order_relaxed);
        m.getPriority             = src[4].load(std::memory_order_relaxed);
        m.setPriority             = src[5].load(std::memory_order_relaxed);
        return m;
    }
};

struct CachedTaskMethods {
    static constexpr size_t kSlotCount = 6u;

    const MethodInfo* getIsCompleted             = nullptr;
    const MethodInfo* getIsCompletedSuccessfully = nullptr;
    const MethodInfo* getIsFaulted               = nullptr;
    const MethodInfo* getIsCanceled              = nullptr;
    const MethodInfo* getException               = nullptr;
    const MethodInfo* getResult                  = nullptr;

    void StoreRelaxed(std::array<std::atomic<const MethodInfo*>, kSlotCount>& dst) const noexcept {
        dst[0].store(getIsCompleted, std::memory_order_relaxed);
        dst[1].store(getIsCompletedSuccessfully, std::memory_order_relaxed);
        dst[2].store(getIsFaulted, std::memory_order_relaxed);
        dst[3].store(getIsCanceled, std::memory_order_relaxed);
        dst[4].store(getException, std::memory_order_relaxed);
        dst[5].store(getResult, std::memory_order_relaxed);
    }

    static CachedTaskMethods LoadRelaxed(
        const std::array<std::atomic<const MethodInfo*>, kSlotCount>& src) noexcept {
        CachedTaskMethods m{};
        m.getIsCompleted             = src[0].load(std::memory_order_relaxed);
        m.getIsCompletedSuccessfully = src[1].load(std::memory_order_relaxed);
        m.getIsFaulted               = src[2].load(std::memory_order_relaxed);
        m.getIsCanceled              = src[3].load(std::memory_order_relaxed);
        m.getException               = src[4].load(std::memory_order_relaxed);
        m.getResult                  = src[5].load(std::memory_order_relaxed);
        return m;
    }
};

template <typename CachedT, typename ResolverFn>
class SmallAsyncMethodCache {
public:
    static constexpr size_t kCapacity  = 64u;
    static constexpr size_t kMask      = kCapacity - 1u;
    static constexpr size_t kMaxProbes = 16u;

    static SmallAsyncMethodCache& Instance() noexcept {
        static SmallAsyncMethodCache cache;
        return cache;
    }

    [[nodiscard]] CachedT Get(Sx::Class cls) const {
        if (!cls.Valid()) return {};
        CachedT out{};
        if (FindFast(cls.Raw(), out)) return out;
        out = ResolverFn::Resolve(cls);
        const_cast<SmallAsyncMethodCache*>(this)->Insert(cls.Raw(), out);
        return out;
    }

    void Clear() noexcept {
        Lock();
        epoch_.fetch_add(1u, std::memory_order_acq_rel);
        const CachedT empty{};
        for (size_t i = 0u; i < kCapacity; ++i) {
            slots_[i].key.store(nullptr, std::memory_order_relaxed);
            empty.StoreRelaxed(slots_[i].methods);
        }
        count_ = 0u;
        epoch_.fetch_add(1u, std::memory_order_release);
        Unlock();
    }

private:
    struct Slot {
        std::atomic<Il2CppClass*>                                      key{nullptr};
        std::array<std::atomic<const MethodInfo*>, CachedT::kSlotCount> methods{};
    };

    static size_t HashPtr(const void* ptr) noexcept {
        uintptr_t x = reinterpret_cast<uintptr_t>(ptr);
#if SIZE_MAX > 0xFFFFFFFFULL
        x ^= x >> 33;
        x *= static_cast<uintptr_t>(0xff51afd7ed558ccdULL);
        x ^= x >> 33;
        x *= static_cast<uintptr_t>(0xc4ceb9fe1a85ec53ULL);
        x ^= x >> 33;
#else
        x ^= x >> 16;
        x *= static_cast<uintptr_t>(0x7feb352du);
        x ^= x >> 15;
        x *= static_cast<uintptr_t>(0x846ca68bu);
        x ^= x >> 16;
#endif
        return static_cast<size_t>(x);
    }

    [[nodiscard]] bool FindFast(Il2CppClass* klass, CachedT& out) const noexcept {
        const uint32_t e1 = epoch_.load(std::memory_order_acquire);
        if ((e1 & 1u) != 0u) return false;
        size_t idx = HashPtr(klass) & kMask;
        for (size_t p = 0u; p < kMaxProbes; ++p) {
            const Slot& s  = slots_[idx];
            Il2CppClass* k = s.key.load(std::memory_order_acquire);
            if (k == klass) {
                const CachedT copy = CachedT::LoadRelaxed(s.methods);
                if (e1 == epoch_.load(std::memory_order_acquire)) {
                    out = copy;
                    return true;
                }
                return false;
            }
            if (k == nullptr) return false;
            idx = (idx + 1u) & kMask;
        }
        return false;
    }

    void Insert(Il2CppClass* klass, const CachedT& methods) noexcept {
        bool needHook = false;
        Lock();
        if (!hookRegistered_) {
            hookRegistered_ = true;
            needHook        = true;
        }
        const size_t homeIdx = HashPtr(klass) & kMask;
        bool inserted        = false;
        if (count_ < (kCapacity * 3u) / 4u) {
            size_t idx = homeIdx;
            for (size_t p = 0u; p < kMaxProbes; ++p) {
                Slot& s        = slots_[idx];
                Il2CppClass* k = s.key.load(std::memory_order_relaxed);
                if (k == klass) {
                    inserted = true;
                    break;
                }
                if (k == nullptr) {
                    methods.StoreRelaxed(s.methods);
                    s.key.store(klass, std::memory_order_release);
                    ++count_;
                    inserted = true;
                    break;
                }
                idx = (idx + 1u) & kMask;
            }
        }
        if (!inserted) {
            // Seqlock-protected slot replacement prevents permanent cache miss degradation.
            const size_t victimIdx = (homeIdx + (evictCursor_++ & (kMaxProbes - 1u))) & kMask;
            Slot& victim = slots_[victimIdx];
            const bool wasEmpty = (victim.key.load(std::memory_order_relaxed) == nullptr);
            epoch_.fetch_add(1u, std::memory_order_acq_rel);
            victim.key.store(nullptr, std::memory_order_relaxed);
            methods.StoreRelaxed(victim.methods);
            victim.key.store(klass, std::memory_order_release);
            if (wasEmpty) ++count_;
            epoch_.fetch_add(1u, std::memory_order_release);
        }
        Unlock();
        if (needHook) {
            ::Sx::RegisterShutdownHook(&OnShutdown);
        }
    }

    void Lock() noexcept {
        while (lock_.test_and_set(std::memory_order_acquire)) {
            while (lock_.test(std::memory_order_relaxed)) {}
        }
    }

    void Unlock() noexcept { lock_.clear(std::memory_order_release); }

    static void OnShutdown() { Instance().Clear(); }

    Slot                  slots_[kCapacity]{};
    std::atomic<uint32_t> epoch_{0u};
    std::atomic_flag      lock_{};
    size_t                count_          = 0u;
    size_t                evictCursor_    = 0u;
    bool                  hookRegistered_ = false;
};

struct AsyncOpResolver {
    static CachedAsyncOpMethods Resolve(Sx::Class cls) {
        CachedAsyncOpMethods m{};
        m.getIsDone               = cls.Method("get_isDone", 0).Raw();
        m.getProgress             = cls.Method("get_progress", 0).Raw();
        m.getAllowSceneActivation = cls.Method("get_allowSceneActivation", 0).Raw();
        m.setAllowSceneActivation = cls.Method("set_allowSceneActivation", 1).Raw();
        m.getPriority             = cls.Method("get_priority", 0).Raw();
        m.setPriority             = cls.Method("set_priority", 1).Raw();
        return m;
    }
};

struct TaskResolver {
    static CachedTaskMethods Resolve(Sx::Class cls) {
        CachedTaskMethods m{};
        m.getIsCompleted             = cls.Method("get_IsCompleted", 0).Raw();
        m.getIsCompletedSuccessfully = cls.Method("get_IsCompletedSuccessfully", 0).Raw();
        m.getIsFaulted               = cls.Method("get_IsFaulted", 0).Raw();
        m.getIsCanceled              = cls.Method("get_IsCanceled", 0).Raw();
        m.getException               = cls.Method("get_Exception", 0).Raw();
        m.getResult                  = cls.Method("get_Result", 0).Raw();
        return m;
    }
};

using AsyncOpMethodCache = SmallAsyncMethodCache<CachedAsyncOpMethods, AsyncOpResolver>;
using TaskMethodCache    = SmallAsyncMethodCache<CachedTaskMethods, TaskResolver>;

} // namespace Detail

// -----------------------------------------------------------------------------
// AsyncOperation: Trivially copyable managed handle wrapping UnityEngine.AsyncOperation
// -----------------------------------------------------------------------------
class AsyncOperation : public Sx::ManagedHandleTag {
public:
    constexpr AsyncOperation() noexcept = default;
    constexpr AsyncOperation(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit AsyncOperation(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit AsyncOperation(Sx::Object obj) noexcept : raw_(obj.Raw()) {}

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const AsyncOperation& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object AsObject() const noexcept { return Sx::Object(raw_); }

    [[nodiscard]] bool IsDone() const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const Sx::Method m(Detail::AsyncOpMethodCache::Instance().Get(cls).getIsDone);
        return m.Valid() ? m.RuntimeInvoke<bool>(raw_) : false;
    }

    [[nodiscard]] float Progress() const {
        if (!raw_) return 0.0f;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return 0.0f;
        const Sx::Method m(Detail::AsyncOpMethodCache::Instance().Get(cls).getProgress);
        return m.Valid() ? m.RuntimeInvoke<float>(raw_) : 0.0f;
    }

    [[nodiscard]] bool AllowSceneActivation() const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const Sx::Method m(Detail::AsyncOpMethodCache::Instance().Get(cls).getAllowSceneActivation);
        return m.Valid() ? m.RuntimeInvoke<bool>(raw_) : false;
    }

    void SetAllowSceneActivation(bool allow) const {
        if (!raw_) return;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return;
        const Sx::Method m(Detail::AsyncOpMethodCache::Instance().Get(cls).setAllowSceneActivation);
        if (m.Valid()) m.RuntimeInvoke<void>(raw_, allow);
    }

    [[nodiscard]] int32_t Priority() const {
        if (!raw_) return 0;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return 0;
        const Sx::Method m(Detail::AsyncOpMethodCache::Instance().Get(cls).getPriority);
        return m.Valid() ? m.RuntimeInvoke<int32_t>(raw_) : 0;
    }

    void SetPriority(int32_t priority) const {
        if (!raw_) return;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return;
        const Sx::Method m(Detail::AsyncOpMethodCache::Instance().Get(cls).setPriority);
        if (m.Valid()) m.RuntimeInvoke<void>(raw_, priority);
    }

#if SX_SYSTEM_HAS_COROUTINE_HEADER
    struct Awaiter {
        Il2CppObject*            raw  = nullptr;
        Sx::GcRoot<Il2CppObject> root{};

        explicit Awaiter(Il2CppObject* r) noexcept : raw(r) {}

        [[nodiscard]] Il2CppObject* CurrentRaw() const noexcept {
            return root.Valid() ? root.Get() : raw;
        }

        [[nodiscard]] bool await_ready() const {
            return !raw || AsyncOperation(raw).IsDone();
        }

        template <typename Promise>
        bool await_suspend(SX_SYSTEM_CORO_NS::coroutine_handle<Promise> h) {
            if (raw) {
                root.Reset(raw);
            }
            auto poll = +[](void* ud) -> bool {
                const auto* self = static_cast<const Awaiter*>(ud);
                Il2CppObject* cur = self->CurrentRaw();
                return !cur || AsyncOperation(cur).IsDone();
            };
            if constexpr (requires(Promise& p) {
                              requires std::is_convertible_v<
                                  decltype(p.SuspendUntilPoll(poll, static_cast<void*>(this), nullptr)),
                                  bool>;
                          }) {
                return h.promise().SuspendUntilPoll(poll, this, nullptr);
            } else {
                root.Reset();
                return false;
            }
        }

        void await_resume() noexcept {
            root.Reset();
        }
    };

    [[nodiscard]] Awaiter operator co_await() const noexcept {
        return Awaiter(raw_);
    }
#endif

private:
    Il2CppObject* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// Task<T = void>: Trivially copyable managed handle wrapping
// System.Threading.Tasks.Task / System.Threading.Tasks.Task`1<T>
// -----------------------------------------------------------------------------
template <typename T = void>
class Task : public Sx::ManagedHandleTag {
public:
    using value_type = T;

    constexpr Task() noexcept = default;
    constexpr Task(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit Task(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit Task(Sx::Object obj) noexcept : raw_(obj.Raw()) {}

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Task& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object AsObject() const noexcept { return Sx::Object(raw_); }

    [[nodiscard]] bool IsCompleted() const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const Sx::Method m(Detail::TaskMethodCache::Instance().Get(cls).getIsCompleted);
        return m.Valid() ? m.RuntimeInvoke<bool>(raw_) : false;
    }

    [[nodiscard]] bool IsDone() const { return IsCompleted(); }

    [[nodiscard]] bool IsFaulted() const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const Sx::Method m(Detail::TaskMethodCache::Instance().Get(cls).getIsFaulted);
        return m.Valid() ? m.RuntimeInvoke<bool>(raw_) : false;
    }

    [[nodiscard]] bool IsCanceled() const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const Sx::Method m(Detail::TaskMethodCache::Instance().Get(cls).getIsCanceled);
        return m.Valid() ? m.RuntimeInvoke<bool>(raw_) : false;
    }

    [[nodiscard]] bool IsCompletedSuccessfully() const {
        if (!raw_) return false;
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const auto cached = Detail::TaskMethodCache::Instance().Get(cls);
        if (cached.getIsCompletedSuccessfully) {
            return Sx::Method(cached.getIsCompletedSuccessfully).RuntimeInvoke<bool>(raw_);
        }
        return IsCompleted() && !IsFaulted() && !IsCanceled();
    }

    [[nodiscard]] Sx::Exception GetException() const {
        if (!raw_) return {};
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return {};
        const Sx::Method m(Detail::TaskMethodCache::Instance().Get(cls).getException);
        if (!m.Valid()) return {};
        return Sx::Exception(m.RuntimeInvoke<Il2CppException*>(raw_));
    }

    // Non-blocking result extraction: never calls Task.Result while incomplete!
    template <typename U = T>
        requires (!std::is_void_v<U>)
    [[nodiscard]] bool TryGetResult(U& outValue) const {
        if (!raw_ || !IsCompleted() || IsFaulted() || IsCanceled()) {
            return false;
        }
        const Sx::Class cls = AsObject().GetClass();
        if (!cls.Valid()) return false;
        const Sx::Method m(Detail::TaskMethodCache::Instance().Get(cls).getResult);
        if (!m.Valid()) return false;
        auto res = m.TryRuntimeInvoke<U>(raw_);
        if (!res.Ok()) return false;
        outValue = std::move(res.Value());
        return true;
    }

    template <typename U = T>
        requires std::is_void_v<U>
    [[nodiscard]] bool TryGetResult() const {
        return IsCompletedSuccessfully();
    }

    template <typename U = T>
        requires (!std::is_void_v<U>)
    [[nodiscard]] U Result() const {
        U out{};
        (void)TryGetResult(out);
        return out;
    }

#if SX_SYSTEM_HAS_COROUTINE_HEADER
    struct Awaiter {
        Il2CppObject*            raw  = nullptr;
        Sx::GcRoot<Il2CppObject> root{};

        explicit Awaiter(Il2CppObject* r) noexcept : raw(r) {}

        [[nodiscard]] Il2CppObject* CurrentRaw() const noexcept {
            return root.Valid() ? root.Get() : raw;
        }

        [[nodiscard]] bool await_ready() const {
            return !raw || Task<T>(raw).IsCompleted();
        }

        template <typename Promise>
        bool await_suspend(SX_SYSTEM_CORO_NS::coroutine_handle<Promise> h) {
            if (raw) {
                root.Reset(raw);
            }
            auto poll = +[](void* ud) -> bool {
                const auto* self = static_cast<const Awaiter*>(ud);
                Il2CppObject* cur = self->CurrentRaw();
                return !cur || Task<T>(cur).IsCompleted();
            };
            if constexpr (requires(Promise& p) {
                              requires std::is_convertible_v<
                                  decltype(p.SuspendUntilPoll(poll, static_cast<void*>(this), nullptr)),
                                  bool>;
                          }) {
                return h.promise().SuspendUntilPoll(poll, this, nullptr);
            } else {
                root.Reset();
                return false;
            }
        }

        auto await_resume() {
            Il2CppObject* cur = CurrentRaw();
            if constexpr (std::is_void_v<T>) {
                (void)cur;
                root.Reset();
                return;
            } else {
                T out{};
                if (cur) {
                    (void)Task<T>(cur).TryGetResult(out);
                }
                root.Reset();
                return out;
            }
        }
    };

    [[nodiscard]] Awaiter operator co_await() const noexcept {
        return Awaiter(raw_);
    }
#endif

private:
    Il2CppObject* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// TypeMapTraits Specializations for Modern C# & Unity Value/Async Types
// -----------------------------------------------------------------------------
template <>
struct TypeMapTraits<DateTime> {
    [[nodiscard]] static Sx::Class Resolve() {
        return Detail::FindClassAcrossImages("System", "DateTime", true);
    }
};

template <>
struct TypeMapTraits<TimeSpan> {
    [[nodiscard]] static Sx::Class Resolve() {
        return Detail::FindClassAcrossImages("System", "TimeSpan", true);
    }
};

template <>
struct TypeMapTraits<Guid> {
    [[nodiscard]] static Sx::Class Resolve() {
        return Detail::FindClassAcrossImages("System", "Guid", true);
    }
};

template <>
struct TypeMapTraits<Decimal> {
    [[nodiscard]] static Sx::Class Resolve() {
        return Detail::FindClassAcrossImages("System", "Decimal", true);
    }
};

template <>
struct TypeMapTraits<ValueTuple<>> {
    [[nodiscard]] static Sx::Class Resolve() {
        return Detail::FindClassAcrossImages("System", "ValueTuple", true);
    }
};

template <typename... Ts>
    requires (sizeof...(Ts) >= 1u && sizeof...(Ts) <= 7u)
struct TypeMapTraits<ValueTuple<Ts...>> {
    [[nodiscard]] static Sx::Class Resolve() {
        static constexpr const char* kNames[8] = {
            "ValueTuple",
            "ValueTuple`1",
            "ValueTuple`2",
            "ValueTuple`3",
            "ValueTuple`4",
            "ValueTuple`5",
            "ValueTuple`6",
            "ValueTuple`7"
        };
        const Sx::Class defCls = Detail::FindClassAcrossImages("System", kNames[sizeof...(Ts)], true);
        if (!defCls.Valid()) return {};
        const Sx::Class args[sizeof...(Ts)] = { ToIl2CppClass<Ts>()... };
        for (const Sx::Class& a : args) {
            if (!a.Valid()) return {};
        }
        return defCls.Inflate(args);
    }
};

template <typename T1, typename T2, typename T3, typename T4,
          typename T5, typename T6, typename T7, typename T8, typename... Rest>
struct TypeMapTraits<ValueTuple<T1, T2, T3, T4, T5, T6, T7, T8, Rest...>> {
    [[nodiscard]] static Sx::Class Resolve() {
        const Sx::Class defCls = Detail::FindClassAcrossImages("System", "ValueTuple`8", true);
        if (!defCls.Valid()) return {};
        const Sx::Class args[8] = {
            ToIl2CppClass<T1>(), ToIl2CppClass<T2>(), ToIl2CppClass<T3>(), ToIl2CppClass<T4>(),
            ToIl2CppClass<T5>(), ToIl2CppClass<T6>(), ToIl2CppClass<T7>(),
            ToIl2CppClass<ValueTuple<T8, Rest...>>()
        };
        for (const Sx::Class& a : args) {
            if (!a.Valid()) return {};
        }
        return defCls.Inflate(args);
    }
};

template <typename T>
struct TypeMapTraits<NativeArray<T>> {
    [[nodiscard]] static Sx::Class Resolve() {
        const Sx::Class defCls  = Detail::FindClassAcrossImages("Unity.Collections", "NativeArray`1", false);
        const Sx::Class elemCls = ToIl2CppClass<T>();
        if (!defCls.Valid() || !elemCls.Valid()) return {};
        const Sx::Class args[1] = { elemCls };
        return defCls.Inflate(args);
    }
};

template <>
struct TypeMapTraits<AsyncOperation> {
    [[nodiscard]] static Sx::Class Resolve() {
        return Detail::FindClassAcrossImages("UnityEngine", "AsyncOperation", false);
    }
};

template <>
struct TypeMapTraits<Task<void>> {
    [[nodiscard]] static Sx::Class Resolve() {
        return Detail::FindClassAcrossImages("System.Threading.Tasks", "Task", true);
    }
};

template <typename T>
    requires (!std::is_void_v<T>)
struct TypeMapTraits<Task<T>> {
    [[nodiscard]] static Sx::Class Resolve() {
        const Sx::Class defCls  = Detail::FindClassAcrossImages("System.Threading.Tasks", "Task`1", true);
        const Sx::Class elemCls = ToIl2CppClass<T>();
        if (!defCls.Valid() || !elemCls.Valid()) return {};
        const Sx::Class args[1] = { elemCls };
        return defCls.Inflate(args);
    }
};

template <typename T>
struct TypeMapTraits<Nullable<T>> {
    [[nodiscard]] static Sx::Class Resolve() {
        const Sx::Class defCls  = Detail::FindClassAcrossImages("System", "Nullable`1", true);
        const Sx::Class elemCls = ToIl2CppClass<T>();
        if (!defCls.Valid() || !elemCls.Valid()) return {};
        const Sx::Class args[1] = { elemCls };
        return defCls.Inflate(args);
    }
};

// -----------------------------------------------------------------------------
// ABI Layout & Handle Guarantees
// -----------------------------------------------------------------------------
static_assert(sizeof(DateTime) == 8,  "DateTime must be 8 bytes");
static_assert(sizeof(TimeSpan) == 8,  "TimeSpan must be 8 bytes");
static_assert(sizeof(Guid)     == 16, "Guid must be 16 bytes");
static_assert(sizeof(Decimal)  == 16, "Decimal must be 16 bytes");
static_assert(sizeof(ValueTuple<int32_t, float>) == 8, "ValueTuple<int32_t, float> must be 8 bytes");
static_assert(sizeof(NativeArray<int32_t>) == sizeof(void*) + 2 * sizeof(int32_t),
              "NativeArray<T> must match Unity.Collections.NativeArray<T> layout");

static_assert(std::is_trivially_copyable_v<DateTime>);
static_assert(std::is_trivially_copyable_v<TimeSpan>);
static_assert(std::is_trivially_copyable_v<Guid>);
static_assert(std::is_trivially_copyable_v<Decimal>);
static_assert(std::is_trivially_copyable_v<ValueTuple<int32_t, float>>);
static_assert(std::is_trivially_copyable_v<NativeArray<int32_t>>);

static_assert(sizeof(AsyncOperation) == sizeof(void*) && std::is_trivially_copyable_v<AsyncOperation>);
static_assert(Sx::ManagedHandle<AsyncOperation>, "AsyncOperation must satisfy Sx::ManagedHandle");
static_assert(sizeof(Task<void>) == sizeof(void*) && std::is_trivially_copyable_v<Task<void>>);
static_assert(Sx::ManagedHandle<Task<void>>, "Task<void> must satisfy Sx::ManagedHandle");
static_assert(sizeof(Task<int32_t>) == sizeof(void*) && std::is_trivially_copyable_v<Task<int32_t>>);
static_assert(Sx::ManagedHandle<Task<int32_t>>, "Task<T> must satisfy Sx::ManagedHandle");

} // namespace Sx::System

// Structured binding support for Sx::System::ValueTuple<Ts...>
namespace std {

template <typename... Ts>
struct tuple_size<Sx::System::ValueTuple<Ts...>>
    : std::integral_constant<size_t, sizeof...(Ts)> {};

template <size_t I, typename... Ts>
struct tuple_element<I, Sx::System::ValueTuple<Ts...>> {
    using type = std::tuple_element_t<I, std::tuple<Ts...>>;
};

} // namespace std

// ECMA-335 / IL2CPP Nullable<T> boxing & unboxing customization for Core/Marshal.hpp & API/Object.hpp.
// In IL2CPP, a boxed non-null Nullable<T> is a boxed T (payload == sizeof(T)), and boxed null is nullptr.
namespace Sx::Detail {

template <typename T>
struct NullableTraits<::Sx::System::Nullable<T>> {
    static constexpr bool kIsNullable = true;
    using ValueType                   = T;

    [[nodiscard]] static bool HasValue(const ::Sx::System::Nullable<T>& v) noexcept {
        return v.HasValue();
    }

    [[nodiscard]] static T GetValue(const ::Sx::System::Nullable<T>& v) noexcept {
        return v.Value();
    }

    [[nodiscard]] static ::Sx::System::Nullable<T> Unbox(Il2CppObject* retObj) noexcept {
        if (!retObj) return {};
        const Exports& ex = GetExports();
        if (!ex.il2cpp_object_unbox) return {};
        void* unboxed = ex.il2cpp_object_unbox(retObj);
        if (!unboxed) return {};

        if (ex.il2cpp_object_get_class) {
            if (Il2CppClass* objCls = ex.il2cpp_object_get_class(retObj)) {
                if (ex.il2cpp_class_get_name) {
                    const char* cn = ex.il2cpp_class_get_name(objCls);
                    if (cn && std::strncmp(cn, "Nullable`1", 10) == 0) {
                        return ::Sx::System::Nullable<T>::ReadFrom(unboxed);
                    }
                }
                if (ex.il2cpp_class_value_size) {
                    uint32_t align = 0u;
                    const int32_t sz = ex.il2cpp_class_value_size(objCls, &align);
                    if (sz > 0 && static_cast<size_t>(sz) < sizeof(T)) {
                        return {};
                    }
                }
            }
        }

        T val{};
        std::memcpy(&val, unboxed, sizeof(T));
        return ::Sx::System::Nullable<T>(val);
    }

    [[nodiscard]] static Il2CppObject* Box(Il2CppClass* klass, const ::Sx::System::Nullable<T>& v) noexcept {
        if (!v.HasValue()) return nullptr;
        const Exports& ex = GetExports();
        if (!ex.il2cpp_value_box) return nullptr;

        T inner = v.Value();
        const ::Sx::Class elemCls = ::Sx::System::ToIl2CppClass<T>();
        if (elemCls.Valid()) {
            return ex.il2cpp_value_box(elemCls.Raw(), &inner);
        }
        if (!klass) return nullptr;
        alignas(alignof(T)) uint8_t buf[sizeof(T) + alignof(T)]{};
        v.WriteTo(buf);
        return ex.il2cpp_value_box(klass, buf);
    }
};

} // namespace Sx::Detail

#ifdef SX_SYSTEM_CORO_NS
    #undef SX_SYSTEM_CORO_NS
#endif
#undef SX_SYSTEM_HAS_COROUTINE_HEADER
