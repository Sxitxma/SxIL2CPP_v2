#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>
#include <type_traits>
#include <utility>

namespace Sx {

// -----------------------------------------------------------------------------
// ErrorCode: Lightweight, -fno-exceptions-safe diagnostic error codes
// -----------------------------------------------------------------------------
enum class ErrorCode : uint16_t {
    Ok = 0,
    NotInitialized,
    NullHandle,
    ImageNotFound,
    ClassNotFound,
    AmbiguousMatch,
    FieldNotFound,
    MethodNotFound,
    PropertyNotFound,
    EventNotFound,
    StaticFieldMismatch,
    AbiMismatch,
    ThreadNotAttached,
    WrongThread,
    ManagedException,
    HookFailed,
    HookLimitReached,
    MemoryFault,
    InvalidArgument,
    Unsupported,
};

[[nodiscard]] constexpr const char* ErrorCodeName(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::Ok:                  return "Ok";
        case ErrorCode::NotInitialized:      return "NotInitialized";
        case ErrorCode::NullHandle:          return "NullHandle";
        case ErrorCode::ImageNotFound:       return "ImageNotFound";
        case ErrorCode::ClassNotFound:       return "ClassNotFound";
        case ErrorCode::AmbiguousMatch:      return "AmbiguousMatch";
        case ErrorCode::FieldNotFound:       return "FieldNotFound";
        case ErrorCode::MethodNotFound:      return "MethodNotFound";
        case ErrorCode::PropertyNotFound:    return "PropertyNotFound";
        case ErrorCode::EventNotFound:       return "EventNotFound";
        case ErrorCode::StaticFieldMismatch: return "StaticFieldMismatch";
        case ErrorCode::AbiMismatch:         return "AbiMismatch";
        case ErrorCode::ThreadNotAttached:   return "ThreadNotAttached";
        case ErrorCode::WrongThread:         return "WrongThread";
        case ErrorCode::ManagedException:    return "ManagedException";
        case ErrorCode::HookFailed:          return "HookFailed";
        case ErrorCode::HookLimitReached:    return "HookLimitReached";
        case ErrorCode::MemoryFault:         return "MemoryFault";
        case ErrorCode::InvalidArgument:     return "InvalidArgument";
        case ErrorCode::Unsupported:         return "Unsupported";
    }
    return "Unknown";
}

// -----------------------------------------------------------------------------
// Error: Zero-allocation error value with compact fixed diagnostic detail buffer
// -----------------------------------------------------------------------------
struct Error {
    static constexpr size_t kDetailCapacity = 96;

    ErrorCode   code    = ErrorCode::Ok;
    const char* message = "";
    char        detail[kDetailCapacity]{};

    constexpr Error() noexcept = default;

    constexpr Error(ErrorCode c, const char* msg = "") noexcept
        : code(c), message(msg ? msg : "") {}

    [[nodiscard]] constexpr bool Ok() const noexcept { return code == ErrorCode::Ok; }

    // True when an error is present (matches std::error_code; use Ok() for ErrorCode::Ok).
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return code != ErrorCode::Ok; }

    [[nodiscard]] constexpr bool HasDetail() const noexcept { return detail[0] != '\0'; }

    [[nodiscard]] constexpr const char* Message() const noexcept {
        return message ? message : "";
    }

    // Returns formatted detail if present, else static message if non-empty, else ErrorCodeName(code).
    [[nodiscard]] constexpr const char* What() const noexcept {
        if (detail[0] != '\0') return detail;
        if (message && message[0] != '\0') return message;
        return ErrorCodeName(code);
    }

    [[nodiscard]] constexpr bool operator==(const Error& other) const noexcept {
        return code == other.code;
    }

    [[nodiscard]] static constexpr Error None() noexcept { return Error{}; }

    [[nodiscard]] static constexpr Error Make(ErrorCode c, const char* msg = "") noexcept {
        return Error(c, msg);
    }

    [[nodiscard]] static Error Formatted(ErrorCode c, const char* msg, const char* fmt, ...) noexcept {
        Error err(c, msg);
        if (fmt && fmt[0] != '\0') {
            va_list args;
            va_start(args, fmt);
            (void)std::vsnprintf(err.detail, kDetailCapacity, fmt, args);
            va_end(args);
            err.detail[kDetailCapacity - 1] = '\0';
        }
        return err;
    }

    constexpr void SetDetail(const char* text) noexcept {
        if (!text) {
            detail[0] = '\0';
            return;
        }
        size_t i = 0;
        for (; i + 1 < kDetailCapacity && text[i] != '\0'; ++i) {
            detail[i] = text[i];
        }
        detail[i] = '\0';
    }
};

// -----------------------------------------------------------------------------
// Result<T, E> forward declaration & trait
// -----------------------------------------------------------------------------
template <typename T, typename E = Error>
class Result;

namespace Detail {

template <typename X>
struct IsResult : std::false_type {};

template <typename T, typename E>
struct IsResult<Result<T, E>> : std::true_type {};

template <typename X>
inline constexpr bool IsResultV = IsResult<std::remove_cvref_t<X>>::value;

struct ResultValueTag {
    explicit constexpr ResultValueTag() noexcept = default;
};

struct ResultErrorTag {
    explicit constexpr ResultErrorTag() noexcept = default;
};

template <typename T>
[[nodiscard]] constexpr T* AddressOf(T& v) noexcept {
#if defined(_MSC_VER) || defined(__clang__) || defined(__GNUC__)
    return __builtin_addressof(v);
#else
    return &v;
#endif
}

template <typename T, typename... Args>
inline void ConstructAt(T* p, Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
    ::new (static_cast<void*>(p)) T(std::forward<Args>(args)...);
}

template <typename T>
inline void DestroyAt(T* p) noexcept(std::is_nothrow_destructible_v<T>) {
    p->~T();
}

} // namespace Detail

// -----------------------------------------------------------------------------
// Result<T, E>: Lightweight, move-aware, -fno-exceptions-safe result type
// -----------------------------------------------------------------------------
template <typename T, typename E>
class Result {
    static_assert(!std::is_reference_v<T>, "Sx::Result<T, E> does not support reference value types");
    static_assert(!std::is_reference_v<E>, "Sx::Result<T, E> does not support reference error types");

public:
    using value_type = T;
    using error_type = E;

    // Default constructs an Ok result when T is default-constructible
    constexpr Result() noexcept(std::is_nothrow_default_constructible_v<T>)
        requires std::is_default_constructible_v<T>
        : value_(), ok_(true) {}

    // Implicit conversion from value (disabled when T and E are the same type)
    constexpr Result(const T& value) noexcept(std::is_nothrow_copy_constructible_v<T>)
        requires (!std::is_same_v<std::remove_cvref_t<T>, std::remove_cvref_t<E>> &&
                  std::is_copy_constructible_v<T>)
        : value_(value), ok_(true) {}

    constexpr Result(T&& value) noexcept(std::is_nothrow_move_constructible_v<T>)
        requires (!std::is_same_v<std::remove_cvref_t<T>, std::remove_cvref_t<E>> &&
                  std::is_move_constructible_v<T>)
        : value_(std::move(value)), ok_(true) {}

    // Implicit conversion from error (disabled when T and E are the same type)
    constexpr Result(const E& err) noexcept(std::is_nothrow_copy_constructible_v<E>)
        requires (!std::is_same_v<std::remove_cvref_t<T>, std::remove_cvref_t<E>> &&
                  std::is_copy_constructible_v<E>)
        : error_(err), ok_(false) {}

    constexpr Result(E&& err) noexcept(std::is_nothrow_move_constructible_v<E>)
        requires (!std::is_same_v<std::remove_cvref_t<T>, std::remove_cvref_t<E>> &&
                  std::is_move_constructible_v<E>)
        : error_(std::move(err)), ok_(false) {}

    // Explicit tagged constructors (always unambiguous even when T == E)
    template <typename... Args>
        requires std::is_constructible_v<T, Args...>
    constexpr explicit Result(Detail::ResultValueTag, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<T, Args...>)
        : value_(std::forward<Args>(args)...), ok_(true) {}

    template <typename... Args>
        requires std::is_constructible_v<E, Args...>
    constexpr explicit Result(Detail::ResultErrorTag, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<E, Args...>)
        : error_(std::forward<Args>(args)...), ok_(false) {}

    // Copy constructor (trivially defaulted when both T and E are trivially copy-constructible)
    constexpr Result(const Result&)
        requires (std::is_trivially_copy_constructible_v<T> && std::is_trivially_copy_constructible_v<E>)
        = default;

    Result(const Result& other)
        noexcept(std::is_nothrow_copy_constructible_v<T> && std::is_nothrow_copy_constructible_v<E>)
        requires (std::is_copy_constructible_v<T> && std::is_copy_constructible_v<E> &&
                  !(std::is_trivially_copy_constructible_v<T> && std::is_trivially_copy_constructible_v<E>))
        : ok_(other.ok_) {
        if (ok_) {
            Detail::ConstructAt(Detail::AddressOf(value_), other.value_);
        } else {
            Detail::ConstructAt(Detail::AddressOf(error_), other.error_);
        }
    }

    Result(const Result&)
        requires (!(std::is_copy_constructible_v<T> && std::is_copy_constructible_v<E>))
        = delete;

    // Move constructor (trivially defaulted when both T and E are trivially move-constructible)
    constexpr Result(Result&&)
        requires (std::is_trivially_move_constructible_v<T> && std::is_trivially_move_constructible_v<E>)
        = default;

    Result(Result&& other)
        noexcept(std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_constructible_v<E>)
        requires (std::is_move_constructible_v<T> && std::is_move_constructible_v<E> &&
                  !(std::is_trivially_move_constructible_v<T> && std::is_trivially_move_constructible_v<E>))
        : ok_(other.ok_) {
        if (ok_) {
            Detail::ConstructAt(Detail::AddressOf(value_), std::move(other.value_));
        } else {
            Detail::ConstructAt(Detail::AddressOf(error_), std::move(other.error_));
        }
    }

    Result(Result&&)
        requires (!(std::is_move_constructible_v<T> && std::is_move_constructible_v<E>))
        = delete;

    // Copy assignment
    constexpr Result& operator=(const Result&)
        requires (std::is_trivially_copy_assignable_v<T> && std::is_trivially_copy_assignable_v<E> &&
                  std::is_trivially_copy_constructible_v<T> && std::is_trivially_copy_constructible_v<E> &&
                  std::is_trivially_destructible_v<T> && std::is_trivially_destructible_v<E>)
        = default;

    Result& operator=(const Result& other)
        noexcept(std::is_nothrow_copy_constructible_v<T> &&
                 std::is_nothrow_copy_constructible_v<E> &&
                 std::is_nothrow_destructible_v<T> &&
                 std::is_nothrow_destructible_v<E>)
        requires (std::is_copy_constructible_v<T> && std::is_copy_constructible_v<E> &&
                  !(std::is_trivially_copy_assignable_v<T> && std::is_trivially_copy_assignable_v<E> &&
                    std::is_trivially_copy_constructible_v<T> && std::is_trivially_copy_constructible_v<E> &&
                    std::is_trivially_destructible_v<T> && std::is_trivially_destructible_v<E>)) {
        if (this == &other) return *this;
        if (ok_ && other.ok_) {
            if constexpr (std::is_copy_assignable_v<T>) {
                value_ = other.value_;
            } else {
                Detail::DestroyAt(Detail::AddressOf(value_));
                Detail::ConstructAt(Detail::AddressOf(value_), other.value_);
            }
        } else if (!ok_ && !other.ok_) {
            if constexpr (std::is_copy_assignable_v<E>) {
                error_ = other.error_;
            } else {
                Detail::DestroyAt(Detail::AddressOf(error_));
                Detail::ConstructAt(Detail::AddressOf(error_), other.error_);
            }
        } else {
            Destroy();
            if (other.ok_) {
                Detail::ConstructAt(Detail::AddressOf(value_), other.value_);
                ok_ = true;
            } else {
                Detail::ConstructAt(Detail::AddressOf(error_), other.error_);
                ok_ = false;
            }
        }
        return *this;
    }

    Result& operator=(const Result&)
        requires (!(std::is_copy_constructible_v<T> && std::is_copy_constructible_v<E>))
        = delete;

    // Move assignment
    constexpr Result& operator=(Result&&)
        requires (std::is_trivially_move_assignable_v<T> && std::is_trivially_move_assignable_v<E> &&
                  std::is_trivially_move_constructible_v<T> && std::is_trivially_move_constructible_v<E> &&
                  std::is_trivially_destructible_v<T> && std::is_trivially_destructible_v<E>)
        = default;

    Result& operator=(Result&& other)
        noexcept(std::is_nothrow_move_constructible_v<T> &&
                 std::is_nothrow_move_constructible_v<E> &&
                 std::is_nothrow_destructible_v<T> &&
                 std::is_nothrow_destructible_v<E>)
        requires (std::is_move_constructible_v<T> && std::is_move_constructible_v<E> &&
                  !(std::is_trivially_move_assignable_v<T> && std::is_trivially_move_assignable_v<E> &&
                    std::is_trivially_move_constructible_v<T> && std::is_trivially_move_constructible_v<E> &&
                    std::is_trivially_destructible_v<T> && std::is_trivially_destructible_v<E>)) {
        if (this == &other) return *this;
        if (ok_ && other.ok_) {
            if constexpr (std::is_move_assignable_v<T>) {
                value_ = std::move(other.value_);
            } else {
                Detail::DestroyAt(Detail::AddressOf(value_));
                Detail::ConstructAt(Detail::AddressOf(value_), std::move(other.value_));
            }
        } else if (!ok_ && !other.ok_) {
            if constexpr (std::is_move_assignable_v<E>) {
                error_ = std::move(other.error_);
            } else {
                Detail::DestroyAt(Detail::AddressOf(error_));
                Detail::ConstructAt(Detail::AddressOf(error_), std::move(other.error_));
            }
        } else {
            Destroy();
            if (other.ok_) {
                Detail::ConstructAt(Detail::AddressOf(value_), std::move(other.value_));
                ok_ = true;
            } else {
                Detail::ConstructAt(Detail::AddressOf(error_), std::move(other.error_));
                ok_ = false;
            }
        }
        return *this;
    }

    Result& operator=(Result&&)
        requires (!(std::is_move_constructible_v<T> && std::is_move_constructible_v<E>))
        = delete;

    // Trivial destructor when both T and E are trivially destructible
    constexpr ~Result()
        requires (std::is_trivially_destructible_v<T> && std::is_trivially_destructible_v<E>)
        = default;

    ~Result()
        noexcept(std::is_nothrow_destructible_v<T> && std::is_nothrow_destructible_v<E>) {
        Destroy();
    }

    // Factory helpers
    [[nodiscard]] static constexpr Result Success(const T& value)
        noexcept(std::is_nothrow_copy_constructible_v<T>)
        requires std::is_copy_constructible_v<T> {
        return Result(Detail::ResultValueTag{}, value);
    }

    [[nodiscard]] static constexpr Result Success(T&& value)
        noexcept(std::is_nothrow_move_constructible_v<T>)
        requires std::is_move_constructible_v<T> {
        return Result(Detail::ResultValueTag{}, std::move(value));
    }

    template <typename... Args>
        requires std::is_constructible_v<T, Args...>
    [[nodiscard]] static constexpr Result Emplace(Args&&... args)
        noexcept(std::is_nothrow_constructible_v<T, Args...>) {
        return Result(Detail::ResultValueTag{}, std::forward<Args>(args)...);
    }

    [[nodiscard]] static constexpr Result Failure(const E& err)
        noexcept(std::is_nothrow_copy_constructible_v<E>)
        requires std::is_copy_constructible_v<E> {
        return Result(Detail::ResultErrorTag{}, err);
    }

    [[nodiscard]] static constexpr Result Failure(E&& err)
        noexcept(std::is_nothrow_move_constructible_v<E>)
        requires std::is_move_constructible_v<E> {
        return Result(Detail::ResultErrorTag{}, std::move(err));
    }

    [[nodiscard]] static constexpr Result Failure(ErrorCode code, const char* msg = "") noexcept
        requires std::is_same_v<E, Error> {
        return Result(Detail::ResultErrorTag{}, Error(code, msg));
    }

    // State inspection
    [[nodiscard]] constexpr bool Ok() const noexcept { return ok_; }
    [[nodiscard]] constexpr bool HasError() const noexcept { return !ok_; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return ok_; }

    // Unchecked value accessors (precondition: Ok() == true)
    [[nodiscard]] constexpr T&        Value() & noexcept        { return value_; }
    [[nodiscard]] constexpr const T&  Value() const& noexcept   { return value_; }
    [[nodiscard]] constexpr T&&       Value() && noexcept       { return std::move(value_); }
    [[nodiscard]] constexpr const T&& Value() const&& noexcept  { return std::move(value_); }

    [[nodiscard]] constexpr T*       operator->() noexcept       { return Detail::AddressOf(value_); }
    [[nodiscard]] constexpr const T* operator->() const noexcept { return Detail::AddressOf(value_); }
    [[nodiscard]] constexpr T&       operator*() & noexcept      { return value_; }
    [[nodiscard]] constexpr const T& operator*() const& noexcept { return value_; }
    [[nodiscard]] constexpr T&&      operator*() && noexcept     { return std::move(value_); }

    // Safe fallback value accessor
    template <typename U>
        requires (std::is_copy_constructible_v<T> && std::is_convertible_v<U&&, T>)
    [[nodiscard]] constexpr T ValueOr(U&& defaultVal) const&
        noexcept(std::is_nothrow_copy_constructible_v<T> && std::is_nothrow_convertible_v<U&&, T>) {
        return ok_ ? value_ : static_cast<T>(std::forward<U>(defaultVal));
    }

    template <typename U>
        requires (std::is_move_constructible_v<T> && std::is_convertible_v<U&&, T>)
    [[nodiscard]] constexpr T ValueOr(U&& defaultVal) &&
        noexcept(std::is_nothrow_move_constructible_v<T> && std::is_nothrow_convertible_v<U&&, T>) {
        return ok_ ? std::move(value_) : static_cast<T>(std::forward<U>(defaultVal));
    }

    // Unchecked error accessors (precondition: Ok() == false)
    [[nodiscard]] constexpr E&        Err() & noexcept        { return error_; }
    [[nodiscard]] constexpr const E&  Err() const& noexcept   { return error_; }
    [[nodiscard]] constexpr E&&       Err() && noexcept       { return std::move(error_); }
    [[nodiscard]] constexpr const E&& Err() const&& noexcept  { return std::move(error_); }

    // Monadic Map: transforms T -> U (or void) if Ok(), preserves E otherwise
    template <typename Fn>
        requires std::is_invocable_v<Fn, const T&>
    [[nodiscard]] constexpr auto Map(Fn&& fn) const&
        noexcept(std::is_nothrow_invocable_v<Fn, const T&> && std::is_nothrow_copy_constructible_v<E>) {
        using U = std::remove_cvref_t<std::invoke_result_t<Fn, const T&>>;
        if (!ok_) {
            return Result<U, E>::Failure(error_);
        }
        if constexpr (std::is_void_v<U>) {
            std::forward<Fn>(fn)(value_);
            return Result<void, E>::Success();
        } else {
            return Result<U, E>::Success(std::forward<Fn>(fn)(value_));
        }
    }

    template <typename Fn>
        requires std::is_invocable_v<Fn, T&>
    [[nodiscard]] constexpr auto Map(Fn&& fn) &
        noexcept(std::is_nothrow_invocable_v<Fn, T&> && std::is_nothrow_copy_constructible_v<E>) {
        using U = std::remove_cvref_t<std::invoke_result_t<Fn, T&>>;
        if (!ok_) {
            return Result<U, E>::Failure(error_);
        }
        if constexpr (std::is_void_v<U>) {
            std::forward<Fn>(fn)(value_);
            return Result<void, E>::Success();
        } else {
            return Result<U, E>::Success(std::forward<Fn>(fn)(value_));
        }
    }

    template <typename Fn>
        requires std::is_invocable_v<Fn, T&&>
    [[nodiscard]] constexpr auto Map(Fn&& fn) &&
        noexcept(std::is_nothrow_invocable_v<Fn, T&&> && std::is_nothrow_move_constructible_v<E>) {
        using U = std::remove_cvref_t<std::invoke_result_t<Fn, T&&>>;
        if (!ok_) {
            return Result<U, E>::Failure(std::move(error_));
        }
        if constexpr (std::is_void_v<U>) {
            std::forward<Fn>(fn)(std::move(value_));
            return Result<void, E>::Success();
        } else {
            return Result<U, E>::Success(std::forward<Fn>(fn)(std::move(value_)));
        }
    }

    // Monadic AndThen: chains T -> Result<U, E> if Ok(), propagates E otherwise
    template <typename Fn>
        requires (std::is_invocable_v<Fn, const T&> &&
                  Detail::IsResultV<std::invoke_result_t<Fn, const T&>> &&
                  std::is_same_v<typename std::remove_cvref_t<std::invoke_result_t<Fn, const T&>>::error_type, E>)
    [[nodiscard]] constexpr auto AndThen(Fn&& fn) const&
        noexcept(std::is_nothrow_invocable_v<Fn, const T&> && std::is_nothrow_copy_constructible_v<E>) {
        using Res = std::remove_cvref_t<std::invoke_result_t<Fn, const T&>>;
        if (!ok_) {
            return Res::Failure(error_);
        }
        return std::forward<Fn>(fn)(value_);
    }

    template <typename Fn>
        requires (std::is_invocable_v<Fn, T&> &&
                  Detail::IsResultV<std::invoke_result_t<Fn, T&>> &&
                  std::is_same_v<typename std::remove_cvref_t<std::invoke_result_t<Fn, T&>>::error_type, E>)
    [[nodiscard]] constexpr auto AndThen(Fn&& fn) &
        noexcept(std::is_nothrow_invocable_v<Fn, T&> && std::is_nothrow_copy_constructible_v<E>) {
        using Res = std::remove_cvref_t<std::invoke_result_t<Fn, T&>>;
        if (!ok_) {
            return Res::Failure(error_);
        }
        return std::forward<Fn>(fn)(value_);
    }

    template <typename Fn>
        requires (std::is_invocable_v<Fn, T&&> &&
                  Detail::IsResultV<std::invoke_result_t<Fn, T&&>> &&
                  std::is_same_v<typename std::remove_cvref_t<std::invoke_result_t<Fn, T&&>>::error_type, E>)
    [[nodiscard]] constexpr auto AndThen(Fn&& fn) &&
        noexcept(std::is_nothrow_invocable_v<Fn, T&&> && std::is_nothrow_move_constructible_v<E>) {
        using Res = std::remove_cvref_t<std::invoke_result_t<Fn, T&&>>;
        if (!ok_) {
            return Res::Failure(std::move(error_));
        }
        return std::forward<Fn>(fn)(std::move(value_));
    }

private:
    void Destroy() noexcept(std::is_nothrow_destructible_v<T> && std::is_nothrow_destructible_v<E>) {
        if (ok_) {
            Detail::DestroyAt(Detail::AddressOf(value_));
        } else {
            Detail::DestroyAt(Detail::AddressOf(error_));
        }
    }

    union {
        T value_;
        E error_;
    };
    bool ok_ = false;
};

// -----------------------------------------------------------------------------
// Result<void, E>: Specialization for void success results
// -----------------------------------------------------------------------------
template <typename E>
class Result<void, E> {
    static_assert(!std::is_reference_v<E>, "Sx::Result<void, E> does not support reference error types");

public:
    using value_type = void;
    using error_type = E;

    constexpr Result() noexcept : dummy_(0), ok_(true) {}

    constexpr Result(const E& err) noexcept(std::is_nothrow_copy_constructible_v<E>)
        requires std::is_copy_constructible_v<E>
        : error_(err), ok_(false) {}

    constexpr Result(E&& err) noexcept(std::is_nothrow_move_constructible_v<E>)
        requires std::is_move_constructible_v<E>
        : error_(std::move(err)), ok_(false) {}

    template <typename... Args>
        requires std::is_constructible_v<E, Args...>
    constexpr explicit Result(Detail::ResultErrorTag, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<E, Args...>)
        : error_(std::forward<Args>(args)...), ok_(false) {}

    constexpr Result(const Result&)
        requires std::is_trivially_copy_constructible_v<E>
        = default;

    Result(const Result& other) noexcept(std::is_nothrow_copy_constructible_v<E>)
        requires (std::is_copy_constructible_v<E> && !std::is_trivially_copy_constructible_v<E>)
        : ok_(other.ok_) {
        if (ok_) {
            dummy_ = 0;
        } else {
            Detail::ConstructAt(Detail::AddressOf(error_), other.error_);
        }
    }

    Result(const Result&) requires (!std::is_copy_constructible_v<E>) = delete;

    constexpr Result(Result&&)
        requires std::is_trivially_move_constructible_v<E>
        = default;

    Result(Result&& other) noexcept(std::is_nothrow_move_constructible_v<E>)
        requires (std::is_move_constructible_v<E> && !std::is_trivially_move_constructible_v<E>)
        : ok_(other.ok_) {
        if (ok_) {
            dummy_ = 0;
        } else {
            Detail::ConstructAt(Detail::AddressOf(error_), std::move(other.error_));
        }
    }

    Result(Result&&) requires (!std::is_move_constructible_v<E>) = delete;

    constexpr Result& operator=(const Result&)
        requires (std::is_trivially_copy_assignable_v<E> &&
                  std::is_trivially_copy_constructible_v<E> &&
                  std::is_trivially_destructible_v<E>)
        = default;

    Result& operator=(const Result& other)
        noexcept(std::is_nothrow_copy_constructible_v<E> && std::is_nothrow_destructible_v<E>)
        requires (std::is_copy_constructible_v<E> &&
                  !(std::is_trivially_copy_assignable_v<E> &&
                    std::is_trivially_copy_constructible_v<E> &&
                    std::is_trivially_destructible_v<E>)) {
        if (this == &other) return *this;
        if (ok_ && other.ok_) {
            return *this;
        }
        if (!ok_ && !other.ok_) {
            if constexpr (std::is_copy_assignable_v<E>) {
                error_ = other.error_;
            } else {
                Detail::DestroyAt(Detail::AddressOf(error_));
                Detail::ConstructAt(Detail::AddressOf(error_), other.error_);
            }
        } else if (other.ok_) {
            Detail::DestroyAt(Detail::AddressOf(error_));
            dummy_ = 0;
            ok_ = true;
        } else {
            Detail::ConstructAt(Detail::AddressOf(error_), other.error_);
            ok_ = false;
        }
        return *this;
    }

    Result& operator=(const Result&) requires (!std::is_copy_constructible_v<E>) = delete;

    constexpr Result& operator=(Result&&)
        requires (std::is_trivially_move_assignable_v<E> &&
                  std::is_trivially_move_constructible_v<E> &&
                  std::is_trivially_destructible_v<E>)
        = default;

    Result& operator=(Result&& other)
        noexcept(std::is_nothrow_move_constructible_v<E> && std::is_nothrow_destructible_v<E>)
        requires (std::is_move_constructible_v<E> &&
                  !(std::is_trivially_move_assignable_v<E> &&
                    std::is_trivially_move_constructible_v<E> &&
                    std::is_trivially_destructible_v<E>)) {
        if (this == &other) return *this;
        if (ok_ && other.ok_) {
            return *this;
        }
        if (!ok_ && !other.ok_) {
            if constexpr (std::is_move_assignable_v<E>) {
                error_ = std::move(other.error_);
            } else {
                Detail::DestroyAt(Detail::AddressOf(error_));
                Detail::ConstructAt(Detail::AddressOf(error_), std::move(other.error_));
            }
        } else if (other.ok_) {
            Detail::DestroyAt(Detail::AddressOf(error_));
            dummy_ = 0;
            ok_ = true;
        } else {
            Detail::ConstructAt(Detail::AddressOf(error_), std::move(other.error_));
            ok_ = false;
        }
        return *this;
    }

    Result& operator=(Result&&) requires (!std::is_move_constructible_v<E>) = delete;

    constexpr ~Result() requires std::is_trivially_destructible_v<E> = default;

    ~Result() noexcept(std::is_nothrow_destructible_v<E>) {
        if (!ok_) {
            Detail::DestroyAt(Detail::AddressOf(error_));
        }
    }

    // Factory helpers
    [[nodiscard]] static constexpr Result Success() noexcept { return Result(); }

    [[nodiscard]] static constexpr Result Failure(const E& err)
        noexcept(std::is_nothrow_copy_constructible_v<E>)
        requires std::is_copy_constructible_v<E> {
        return Result(Detail::ResultErrorTag{}, err);
    }

    [[nodiscard]] static constexpr Result Failure(E&& err)
        noexcept(std::is_nothrow_move_constructible_v<E>)
        requires std::is_move_constructible_v<E> {
        return Result(Detail::ResultErrorTag{}, std::move(err));
    }

    [[nodiscard]] static constexpr Result Failure(ErrorCode code, const char* msg = "") noexcept
        requires std::is_same_v<E, Error> {
        return Result(Detail::ResultErrorTag{}, Error(code, msg));
    }

    // State inspection
    [[nodiscard]] constexpr bool Ok() const noexcept { return ok_; }
    [[nodiscard]] constexpr bool HasError() const noexcept { return !ok_; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return ok_; }

    constexpr void Value() const noexcept {}

    // Error accessors (precondition: Ok() == false)
    [[nodiscard]] constexpr E&        Err() & noexcept        { return error_; }
    [[nodiscard]] constexpr const E&  Err() const& noexcept   { return error_; }
    [[nodiscard]] constexpr E&&       Err() && noexcept       { return std::move(error_); }
    [[nodiscard]] constexpr const E&& Err() const&& noexcept  { return std::move(error_); }

    // Monadic Map: invokes fn() -> U if Ok(), propagates E otherwise
    template <typename Fn>
        requires std::is_invocable_v<Fn>
    [[nodiscard]] constexpr auto Map(Fn&& fn) const&
        noexcept(std::is_nothrow_invocable_v<Fn> && std::is_nothrow_copy_constructible_v<E>) {
        using U = std::remove_cvref_t<std::invoke_result_t<Fn>>;
        if (!ok_) {
            return Result<U, E>::Failure(error_);
        }
        if constexpr (std::is_void_v<U>) {
            std::forward<Fn>(fn)();
            return Result<void, E>::Success();
        } else {
            return Result<U, E>::Success(std::forward<Fn>(fn)());
        }
    }

    template <typename Fn>
        requires std::is_invocable_v<Fn>
    [[nodiscard]] constexpr auto Map(Fn&& fn) &&
        noexcept(std::is_nothrow_invocable_v<Fn> && std::is_nothrow_move_constructible_v<E>) {
        using U = std::remove_cvref_t<std::invoke_result_t<Fn>>;
        if (!ok_) {
            return Result<U, E>::Failure(std::move(error_));
        }
        if constexpr (std::is_void_v<U>) {
            std::forward<Fn>(fn)();
            return Result<void, E>::Success();
        } else {
            return Result<U, E>::Success(std::forward<Fn>(fn)());
        }
    }

    // Monadic AndThen: chains () -> Result<U, E> if Ok(), propagates E otherwise
    template <typename Fn>
        requires (std::is_invocable_v<Fn> &&
                  Detail::IsResultV<std::invoke_result_t<Fn>> &&
                  std::is_same_v<typename std::remove_cvref_t<std::invoke_result_t<Fn>>::error_type, E>)
    [[nodiscard]] constexpr auto AndThen(Fn&& fn) const&
        noexcept(std::is_nothrow_invocable_v<Fn> && std::is_nothrow_copy_constructible_v<E>) {
        using Res = std::remove_cvref_t<std::invoke_result_t<Fn>>;
        if (!ok_) {
            return Res::Failure(error_);
        }
        return std::forward<Fn>(fn)();
    }

    template <typename Fn>
        requires (std::is_invocable_v<Fn> &&
                  Detail::IsResultV<std::invoke_result_t<Fn>> &&
                  std::is_same_v<typename std::remove_cvref_t<std::invoke_result_t<Fn>>::error_type, E>)
    [[nodiscard]] constexpr auto AndThen(Fn&& fn) &&
        noexcept(std::is_nothrow_invocable_v<Fn> && std::is_nothrow_move_constructible_v<E>) {
        using Res = std::remove_cvref_t<std::invoke_result_t<Fn>>;
        if (!ok_) {
            return Res::Failure(std::move(error_));
        }
        return std::forward<Fn>(fn)();
    }

private:
    union {
        uint8_t dummy_;
        E       error_;
    };
    bool ok_ = true;
};

} // namespace Sx
