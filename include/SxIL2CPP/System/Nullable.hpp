#pragma once

#include "../Core/RuntimeLayout.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <type_traits>

namespace Sx::System {

// -----------------------------------------------------------------------------
// Explicit ABI structs for Mono/.NET 4.x vs Unity 2021.2+/Unity 6 CoreFX
// -----------------------------------------------------------------------------
template <typename T>
struct NullableMono {
    T    value{};
    bool hasValue = false;
};

template <typename T>
struct NullableCoreFX {
    bool hasValue = false;
    T    value{};
};

// -----------------------------------------------------------------------------
// NullableLayout<T>: Runtime-layout-aware System.Nullable`1<T> helper honoring
// Sx::Layout().nullableHasValueFirst across Mono/.NET 4.x and CoreFX runtimes.
// -----------------------------------------------------------------------------
template <typename T>
struct NullableLayout {
    static_assert(std::is_trivially_copyable_v<T>, "NullableLayout<T> requires a trivially copyable T");

    [[nodiscard]] static bool HasValueFirst() noexcept {
        return Sx::Layout().nullableHasValueFirst;
    }

    [[nodiscard]] static size_t HasValueOffset() noexcept {
        return HasValueFirst() ? size_t{0} : sizeof(T);
    }

    [[nodiscard]] static size_t ValueOffset() noexcept {
        return HasValueFirst() ? alignof(T) : size_t{0};
    }

    [[nodiscard]] static size_t Size() noexcept {
        return sizeof(T) + alignof(T);
    }

    [[nodiscard]] static bool ReadHasValue(const void* addr) noexcept {
        if (!addr) return false;
        uint8_t b = 0;
        std::memcpy(&b, static_cast<const uint8_t*>(addr) + HasValueOffset(), sizeof(uint8_t));
        return b != 0;
    }

    [[nodiscard]] static T ReadValue(const void* addr) noexcept {
        if (!addr) return T{};
        T out{};
        std::memcpy(&out, static_cast<const uint8_t*>(addr) + ValueOffset(), sizeof(T));
        return out;
    }

    [[nodiscard]] static std::optional<T> Read(const void* addr) noexcept {
        if (!ReadHasValue(addr)) return std::nullopt;
        return ReadValue(addr);
    }

    static void Write(void* addr, const T& val) noexcept {
        if (!addr) return;
        auto* bytes = static_cast<uint8_t*>(addr);
        const uint8_t one = 1;
        std::memcpy(bytes + ValueOffset(), &val, sizeof(T));
        std::memcpy(bytes + HasValueOffset(), &one, sizeof(uint8_t));
    }

    static void Clear(void* addr) noexcept {
        if (!addr) return;
        std::memset(addr, 0, Size());
    }
};

// -----------------------------------------------------------------------------
// NullableView<T>: Runtime-layout-aware non-owning view over managed memory
// storing System.Nullable`1<T> (works identically on Mono and CoreFX).
// -----------------------------------------------------------------------------
template <typename T>
class NullableView {
public:
    static_assert(std::is_trivially_copyable_v<T>, "NullableView<T> requires a trivially copyable T");

    constexpr NullableView() noexcept = default;
    constexpr explicit NullableView(void* addr) noexcept : addr_(addr) {}

    [[nodiscard]] constexpr bool Valid() const noexcept { return addr_ != nullptr; }
    [[nodiscard]] bool HasValue() const noexcept { return NullableLayout<T>::ReadHasValue(addr_); }
    [[nodiscard]] explicit operator bool() const noexcept { return HasValue(); }

    [[nodiscard]] T Value() const noexcept { return NullableLayout<T>::ReadValue(addr_); }
    [[nodiscard]] T ValueOr(const T& fallback) const noexcept {
        return HasValue() ? Value() : fallback;
    }
    [[nodiscard]] std::optional<T> ToOptional() const noexcept {
        return NullableLayout<T>::Read(addr_);
    }

    void Set(const T& val) const noexcept { NullableLayout<T>::Write(addr_, val); }
    void Clear() const noexcept { NullableLayout<T>::Clear(addr_); }

private:
    void* addr_ = nullptr;
};

// -----------------------------------------------------------------------------
// Nullable<T>: Value wrapper for System.Nullable`1<T>.
// NOTE: Direct struct fields follow Mono order ({value, hasValue}) for legacy
// compatibility; use NullableLayout<T> / NullableView<T> or ReadFrom/WriteTo
// when reading/writing live managed memory across Unity 2018-6000+.
// -----------------------------------------------------------------------------
template <typename T>
struct Nullable {
    T    value{};
    bool hasValue = false;

    constexpr Nullable() noexcept = default;
    constexpr Nullable(const T& val) noexcept : value(val), hasValue(true) {}

    [[nodiscard]] constexpr bool HasValue() const noexcept { return hasValue; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return hasValue; }
    [[nodiscard]] constexpr const T& Value() const noexcept { return value; }
    [[nodiscard]] constexpr T ValueOr(const T& fallback) const noexcept { return hasValue ? value : fallback; }

    [[nodiscard]] static Nullable<T> ReadFrom(const void* addr) noexcept
        requires std::is_trivially_copyable_v<T>
    {
        if (!NullableLayout<T>::ReadHasValue(addr)) {
            return {};
        }
        return Nullable<T>(NullableLayout<T>::ReadValue(addr));
    }

    void WriteTo(void* addr) const noexcept
        requires std::is_trivially_copyable_v<T>
    {
        if (hasValue) {
            NullableLayout<T>::Write(addr, value);
        } else {
            NullableLayout<T>::Clear(addr);
        }
    }
};

static_assert(sizeof(NullableMono<int32_t>) == sizeof(int32_t) + alignof(int32_t));
static_assert(sizeof(NullableCoreFX<int32_t>) == sizeof(int32_t) + alignof(int32_t));

// -----------------------------------------------------------------------------
// KeyValuePair<K, V>: Layout-compatible struct matching System.Collections.Generic.KeyValuePair`2
// -----------------------------------------------------------------------------
template <typename K, typename V>
struct KeyValuePair {
    K key{};
    V value{};

    constexpr KeyValuePair() noexcept = default;
    constexpr KeyValuePair(const K& k, const V& v) noexcept : key(k), value(v) {}
};

// -----------------------------------------------------------------------------
// Span<T>: Layout-compatible struct matching System.Span`1<T>
// -----------------------------------------------------------------------------
template <typename T>
struct Span {
    T*      pointer = nullptr;
    int32_t length  = 0;

    constexpr Span() noexcept = default;
    constexpr Span(T* ptr, int32_t len) noexcept : pointer(ptr), length(len) {}

    [[nodiscard]] constexpr T* Data() const noexcept { return pointer; }
    [[nodiscard]] constexpr int32_t Length() const noexcept { return length > 0 ? length : 0; }
    [[nodiscard]] constexpr bool Empty() const noexcept { return !pointer || length <= 0; }
    [[nodiscard]] constexpr T& operator[](int32_t index) const noexcept { return pointer[index]; }

    [[nodiscard]] constexpr T* begin() const noexcept { return pointer; }
    [[nodiscard]] constexpr T* end() const noexcept { return pointer ? pointer + Length() : nullptr; }

    [[nodiscard]] constexpr std::span<T> AsStdSpan() const noexcept {
        return (!pointer || length <= 0) ? std::span<T>{} : std::span<T>(pointer, static_cast<size_t>(length));
    }
};

// -----------------------------------------------------------------------------
// ReadOnlySpan<T>: Layout-compatible struct matching System.ReadOnlySpan`1<T>
// -----------------------------------------------------------------------------
template <typename T>
struct ReadOnlySpan {
    const T* pointer = nullptr;
    int32_t  length  = 0;

    constexpr ReadOnlySpan() noexcept = default;
    constexpr ReadOnlySpan(const T* ptr, int32_t len) noexcept : pointer(ptr), length(len) {}
    constexpr ReadOnlySpan(const Span<T>& s) noexcept : pointer(s.pointer), length(s.length) {}

    [[nodiscard]] constexpr const T* Data() const noexcept { return pointer; }
    [[nodiscard]] constexpr int32_t Length() const noexcept { return length > 0 ? length : 0; }
    [[nodiscard]] constexpr bool Empty() const noexcept { return !pointer || length <= 0; }
    [[nodiscard]] constexpr const T& operator[](int32_t index) const noexcept { return pointer[index]; }

    [[nodiscard]] constexpr const T* begin() const noexcept { return pointer; }
    [[nodiscard]] constexpr const T* end() const noexcept { return pointer ? pointer + Length() : nullptr; }

    [[nodiscard]] constexpr std::span<const T> AsStdSpan() const noexcept {
        return (!pointer || length <= 0) ? std::span<const T>{} : std::span<const T>(pointer, static_cast<size_t>(length));
    }
};

} // namespace Sx::System
