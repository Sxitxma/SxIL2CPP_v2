#pragma once

#include "../API/Object.hpp"
#include "../Core/GcHandle.hpp"
#include "../Core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

namespace Sx::System {

// -----------------------------------------------------------------------------
// SmallCStr<N>: Stack-buffered null-terminated UTF-8 string (zero heap alloc)
// -----------------------------------------------------------------------------
template <size_t N = 128>
struct SmallCStr {
    static_assert(N >= 1u, "SmallCStr buffer size must be at least 1 byte for NUL terminator");

    constexpr SmallCStr() noexcept = default;

    [[nodiscard]] constexpr const char* c_str() const noexcept { return buf_; }
    [[nodiscard]] constexpr const char* Data() const noexcept { return buf_; }
    [[nodiscard]] constexpr std::string_view View() const noexcept { return std::string_view(buf_, size_); }
    [[nodiscard]] constexpr size_t Size() const noexcept { return size_; }
    [[nodiscard]] constexpr size_t Length() const noexcept { return size_; }
    [[nodiscard]] constexpr bool Empty() const noexcept { return size_ == 0u; }
    [[nodiscard]] constexpr bool Truncated() const noexcept { return truncated_; }
    [[nodiscard]] static constexpr size_t Capacity() noexcept { return N - 1u; }

    [[nodiscard]] constexpr operator std::string_view() const noexcept { return View(); }

    [[nodiscard]] constexpr bool operator==(std::string_view rhs) const noexcept { return View() == rhs; }
    [[nodiscard]] constexpr bool operator==(const char* rhs) const noexcept {
        return rhs ? (View() == std::string_view(rhs)) : false;
    }
    [[nodiscard]] constexpr bool operator==(const SmallCStr& rhs) const noexcept { return View() == rhs.View(); }

private:
    friend class String;

    char   buf_[N]{};
    size_t size_      = 0u;
    bool   truncated_ = false;
};

static_assert(std::is_trivially_copyable_v<SmallCStr<128>>, "SmallCStr must be trivially copyable");

// -----------------------------------------------------------------------------
// String: Trivially copyable non-owning handle wrapping Il2CppString*
// -----------------------------------------------------------------------------
class String : public Sx::ManagedHandleTag {
public:
    constexpr String() noexcept = default;
    constexpr String(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit String(Il2CppString* raw) noexcept : raw_(raw) {}
    explicit String(Sx::Object obj) noexcept : raw_(reinterpret_cast<Il2CppString*>(obj.Raw())) {}

    // C#-style ergonomic implicit construction (allocates GC-collectible temp string)
    String(const char* utf8) noexcept
        : raw_(utf8 ? NewTemp(std::string_view(utf8)).Raw() : nullptr) {}
    String(std::string_view utf8) noexcept
        : raw_(NewTemp(utf8).Raw()) {}
    String(const std::string& utf8) noexcept
        : raw_(NewTemp(utf8).Raw()) {}

    [[nodiscard]] constexpr Il2CppString* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }

    [[nodiscard]] Sx::Object AsObject() const noexcept {
        return Sx::Object(reinterpret_cast<Il2CppObject*>(raw_));
    }

    // String inspection (null-safe)
    [[nodiscard]] int32_t Length() const noexcept;
    [[nodiscard]] bool Empty() const noexcept { return Length() == 0; }
    [[nodiscard]] const Il2CppChar* Chars() const noexcept;
    [[nodiscard]] std::u16string_view ViewUtf16() const noexcept;
    [[nodiscard]] std::string ToUtf8() const;

    // Zero-allocation UTF-8 conversion into caller stack buffer (null-terminates
    // when outBuf is non-empty; returns UTF-8 bytes written excluding NUL).
    [[nodiscard]] size_t ToUtf8(std::span<char> outBuf) const noexcept;

    // Zero-allocation stack-buffered UTF-8 conversion (default 128 bytes).
    [[nodiscard]] SmallCStr<128> ToSmallUtf8() const noexcept;

    template <size_t N>
    [[nodiscard]] SmallCStr<N> ToSmallUtf8() const noexcept {
        SmallCStr<N> out{};
        out.size_ = ToUtf8Impl(std::span<char>(out.buf_, N), &out.truncated_);
        return out;
    }

    // Null-safe, zero-allocation equality (decodes UTF-16 inline against UTF-8;
    // explicit overloads prevent allocating temporary Strings on compare;
    // C++20 synthesizes != and reversed comparisons automatically).
    [[nodiscard]] bool operator==(const String& other) const noexcept;
    [[nodiscard]] bool Equals(std::string_view utf8) const noexcept;
    [[nodiscard]] bool operator==(std::string_view utf8) const noexcept { return Equals(utf8); }
    [[nodiscard]] bool operator==(const std::string& utf8) const noexcept { return Equals(utf8); }
    [[nodiscard]] bool operator==(const char* utf8) const noexcept {
        return utf8 ? Equals(std::string_view(utf8)) : (raw_ == nullptr);
    }
    [[nodiscard]] bool operator==(std::nullptr_t) const noexcept { return raw_ == nullptr; }

    // Allocation & lifetime helpers
    // NewTemp: unpinned, GC-collectible, zero temporary std::string allocation.
    [[nodiscard]] static String NewTemp(std::string_view utf8) noexcept;
    [[nodiscard]] static String NewTempUtf16(std::u16string_view utf16) noexcept;

    // NewPinned: returns an RAII strong GcRoot keeping the allocated string alive.
    [[nodiscard]] static Sx::GcRoot<Il2CppString> NewPinned(std::string_view utf8) noexcept;

    // Intern: bounded thread-safe string cache backed by GcRoot, cleared on Sx::Shutdown().
    [[nodiscard]] static String Intern(std::string_view utf8);

private:
    [[nodiscard]] size_t ToUtf8Impl(std::span<char> outBuf, bool* outTruncated) const noexcept;

    Il2CppString* raw_ = nullptr;
};

static_assert(std::is_trivially_copyable_v<String>, "String handle must be trivially copyable");
static_assert(sizeof(String) == sizeof(void*), "String handle must be pointer-sized");
static_assert(Sx::ManagedHandle<String>, "String must satisfy Sx::ManagedHandle");

} // namespace Sx::System
