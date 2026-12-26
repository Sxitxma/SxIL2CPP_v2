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

enum class ResultState : uint8_t {
    Error = 0,
    Value = 1,
    Empty = 2,
};

struct ResultUninitTag {
    explicit constexpr ResultUninitTag() noexcept = default;
};

#if defined(_MSC_VER)
    #pragma warning(push)
    #pragma warning(disable : 4324) // structure padded due to alignas(...) on T (e.g. Nullable<T>)
#endif

// Layered storage & special-member bases avoid constrained `= default` on a class
// directly holding a non-trivial union (Clang 14 / NDK r25c pre-CWG2596 compatibility)
// while preserving triviality traits and constexpr evaluation for trivial T/E.
template <typename T, typename E,
          bool TrivialDtor = (std::is_trivially_destructible_v<T> && std::is_trivially_destructible_v<E>)>
struct ResultStorage {
    union {
        uint8_t uninit_;
        T       value_;
        E       error_;
    };
    ResultState state_ = ResultState::Error;

    constexpr explicit ResultStorage(ResultUninitTag, ResultState st) noexcept
        : uninit_(0), state_(st) {}

    template <typename... Args>
    constexpr explicit ResultStorage(ResultValueTag, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<T, Args...>)
        : value_(std::forward<Args>(args)...), state_(ResultState::Value) {}

    template <typename... Args>
    constexpr explicit ResultStorage(ResultErrorTag, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<E, Args...>)
        : error_(std::forward<Args>(args)...), state_(ResultState::Error) {}

    ResultStorage(const ResultStorage&)            = default;
    ResultStorage(ResultStorage&&)                 = default;
    ResultStorage& operator=(const ResultStorage&) = default;
    ResultStorage& operator=(ResultStorage&&)      = default;
    ~ResultStorage()                               = default;

    constexpr void Destroy() noexcept {
        state_ = ResultState::Empty;
    }
};

template <typename T, typename E>
struct ResultStorage<T, E, false> {
    union {
        uint8_t uninit_;
        T       value_;
        E       error_;
    };
    ResultState state_ = ResultState::Error;

    constexpr explicit ResultStorage(ResultUninitTag, ResultState st) noexcept
        : uninit_(0), state_(st) {}

    template <typename... Args>
    constexpr explicit ResultStorage(ResultValueTag, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<T, Args...>)
        : value_(std::forward<Args>(args)...), state_(ResultState::Value) {}

    template <typename... Args>
    constexpr explicit ResultStorage(ResultErrorTag, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<E, Args...>)
        : error_(std::forward<Args>(args)...), state_(ResultState::Error) {}

    ResultStorage(const ResultStorage&)            = default;
    ResultStorage(ResultStorage&&)                 = default;
    ResultStorage& operator=(const ResultStorage&) = default;
    ResultStorage& operator=(ResultStorage&&)      = default;

    ~ResultStorage() noexcept(std::is_nothrow_destructible_v<T> && std::is_nothrow_destructible_v<E>) {
        Destroy();
    }

    void Destroy() noexcept(std::is_nothrow_destructible_v<T> && std::is_nothrow_destructible_v<E>) {
        const ResultState prev = state_;
        state_ = ResultState::Empty;
        if (prev == ResultState::Value) {
            Detail::DestroyAt(Detail::AddressOf(value_));
        } else if (prev == ResultState::Error) {
            Detail::DestroyAt(Detail::AddressOf(error_));
        }
    }
};

template <typename T, typename E>
inline constexpr int ResultCopyCtorModeV =
    !(std::is_copy_constructible_v<T> && std::is_copy_constructible_v<E>)
        ? 0
        : ((std::is_trivially_copy_constructible_v<T> && std::is_trivially_copy_constructible_v<E>) ? 1 : 2);

template <typename T, typename E, int Mode = ResultCopyCtorModeV<T, E>>
struct ResultCopyBase : ResultStorage<T, E> {
    using Base = ResultStorage<T, E>;
    using Base::Base;

    ResultCopyBase(const ResultCopyBase&)            = default;
    ResultCopyBase(ResultCopyBase&&)                 = default;
    ResultCopyBase& operator=(const ResultCopyBase&) = default;
    ResultCopyBase& operator=(ResultCopyBase&&)      = default;
};

template <typename T, typename E>
struct ResultCopyBase<T, E, 0> : ResultStorage<T, E> {
    using Base = ResultStorage<T, E>;
    using Base::Base;

    ResultCopyBase(const ResultCopyBase&)            = delete;
    ResultCopyBase(ResultCopyBase&&)                 = default;
    ResultCopyBase& operator=(const ResultCopyBase&) = default;
    ResultCopyBase& operator=(ResultCopyBase&&)      = default;
};

template <typename T, typename E>
struct ResultCopyBase<T, E, 2> : ResultStorage<T, E> {
    using Base = ResultStorage<T, E>;
    using Base::Base;

    ResultCopyBase(const ResultCopyBase& other)
        noexcept(std::is_nothrow_copy_constructible_v<T> && std::is_nothrow_copy_constructible_v<E>)
        : Base(ResultUninitTag{}, other.state_) {
        if (this->state_ == ResultState::Value) {
            Detail::ConstructAt(Detail::AddressOf(this->value_), other.value_);
        } else if (this->state_ == ResultState::Error) {
            Detail::ConstructAt(Detail::AddressOf(this->error_), other.error_);
        }
    }

    ResultCopyBase(ResultCopyBase&&)                 = default;
    ResultCopyBase& operator=(const ResultCopyBase&) = default;
    ResultCopyBase& operator=(ResultCopyBase&&)      = default;
};

template <typename T, typename E>
inline constexpr int ResultMoveCtorModeV =
    !(std::is_move_constructible_v<T> && std::is_move_constructible_v<E>)
        ? 0
        : ((std::is_trivially_move_constructible_v<T> && std::is_trivially_move_constructible_v<E>) ? 1 : 2);

template <typename T, typename E, int Mode = ResultMoveCtorModeV<T, E>>
struct ResultMoveBase : ResultCopyBase<T, E> {
    using Base = ResultCopyBase<T, E>;
    using Base::Base;

    ResultMoveBase(const ResultMoveBase&)            = default;
    ResultMoveBase(ResultMoveBase&&)                 = default;
    ResultMoveBase& operator=(const ResultMoveBase&) = default;
    ResultMoveBase& operator=(ResultMoveBase&&)      = default;
};

template <typename T, typename E>
struct ResultMoveBase<T, E, 0> : ResultCopyBase<T, E> {
    using Base = ResultCopyBase<T, E>;
    using Base::Base;

    ResultMoveBase(const ResultMoveBase&)            = default;
    ResultMoveBase(ResultMoveBase&&)                 = delete;
    ResultMoveBase& operator=(const ResultMoveBase&) = default;
    ResultMoveBase& operator=(ResultMoveBase&&)      = default;
};

template <typename T, typename E>
struct ResultMoveBase<T, E, 2> : ResultCopyBase<T, E> {
    using Base = ResultCopyBase<T, E>;
    using Base::Base;

    ResultMoveBase(const ResultMoveBase&) = default;

    ResultMoveBase(ResultMoveBase&& other)
        noexcept(std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_constructible_v<E>)
        : Base(ResultUninitTag{}, other.state_) {
        if (this->state_ == ResultState::Value) {
            Detail::ConstructAt(Detail::AddressOf(this->value_), std::move(other.value_));
        } else if (this->state_ == ResultState::Error) {
            Detail::ConstructAt(Detail::AddressOf(this->error_), std::move(other.error_));
        }
    }

    ResultMoveBase& operator=(const ResultMoveBase&) = default;
    ResultMoveBase& operator=(ResultMoveBase&&)      = default;
};

template <typename T, typename E>
inline constexpr int ResultCopyAssignModeV =
    !(std::is_copy_constructible_v<T> && std::is_copy_constructible_v<E>)
        ? 0
        : ((std::is_trivially_copy_assignable_v<T> && std::is_trivially_copy_assignable_v<E> &&
            std::is_trivially_copy_constructible_v<T> && std::is_trivially_copy_constructible_v<E> &&
            std::is_trivially_destructible_v<T> && std::is_trivially_destructible_v<E>)
               ? 1
               : 2);

template <typename T, typename E, int Mode = ResultCopyAssignModeV<T, E>>
struct ResultCopyAssignBase : ResultMoveBase<T, E> {
    using Base = ResultMoveBase<T, E>;
    using Base::Base;

    ResultCopyAssignBase(const ResultCopyAssignBase&)            = default;
    ResultCopyAssignBase(ResultCopyAssignBase&&)                 = default;
    ResultCopyAssignBase& operator=(const ResultCopyAssignBase&) = default;
    ResultCopyAssignBase& operator=(ResultCopyAssignBase&&)      = default;
};

template <typename T, typename E>
struct ResultCopyAssignBase<T, E, 0> : ResultMoveBase<T, E> {
    using Base = ResultMoveBase<T, E>;
    using Base::Base;

    ResultCopyAssignBase(const ResultCopyAssignBase&)            = default;
    ResultCopyAssignBase(ResultCopyAssignBase&&)                 = default;
    ResultCopyAssignBase& operator=(const ResultCopyAssignBase&) = delete;
    ResultCopyAssignBase& operator=(ResultCopyAssignBase&&)      = default;
};

template <typename T, typename E>
struct ResultCopyAssignBase<T, E, 2> : ResultMoveBase<T, E> {
    using Base = ResultMoveBase<T, E>;
    using Base::Base;

    ResultCopyAssignBase(const ResultCopyAssignBase&) = default;
    ResultCopyAssignBase(ResultCopyAssignBase&&)      = default;

    ResultCopyAssignBase& operator=(const ResultCopyAssignBase& other)
        noexcept(std::is_nothrow_copy_constructible_v<T> &&
                 std::is_nothrow_copy_constructible_v<E> &&
                 (!std::is_copy_assignable_v<T> || std::is_nothrow_copy_assignable_v<T>) &&
                 (!std::is_copy_assignable_v<E> || std::is_nothrow_copy_assignable_v<E>) &&
                 std::is_nothrow_destructible_v<T> &&
                 std::is_nothrow_destructible_v<E>) {
        if (this == &other) return *this;
        if (this->state_ == ResultState::Value && other.state_ == ResultState::Value) {
            if constexpr (std::is_copy_assignable_v<T>) {
                this->value_ = other.value_;
            } else if constexpr (std::is_nothrow_move_constructible_v<T>) {
                T tmp(other.value_);
                this->Destroy();
                Detail::ConstructAt(Detail::AddressOf(this->value_), std::move(tmp));
                this->state_ = ResultState::Value;
            } else {
                this->Destroy();
                Detail::ConstructAt(Detail::AddressOf(this->value_), other.value_);
                this->state_ = ResultState::Value;
            }
        } else if (this->state_ == ResultState::Error && other.state_ == ResultState::Error) {
            if constexpr (std::is_copy_assignable_v<E>) {
                this->error_ = other.error_;
            } else if constexpr (std::is_nothrow_move_constructible_v<E>) {
                E tmp(other.error_);
                this->Destroy();
                Detail::ConstructAt(Detail::AddressOf(this->error_), std::move(tmp));
                this->state_ = ResultState::Error;
            } else {
                this->Destroy();
                Detail::ConstructAt(Detail::AddressOf(this->error_), other.error_);
                this->state_ = ResultState::Error;
            }
        } else if (other.state_ == ResultState::Value) {
            if constexpr (std::is_nothrow_move_constructible_v<T>) {
                T tmp(other.value_);
                this->Destroy();
                Detail::ConstructAt(Detail::AddressOf(this->value_), std::move(tmp));
                this->state_ = ResultState::Value;
            } else {
                this->Destroy();
                Detail::ConstructAt(Detail::AddressOf(this->value_), other.value_);
                this->state_ = ResultState::Value;
            }
        } else if (other.state_ == ResultState::Error) {
            if constexpr (std::is_nothrow_move_constructible_v<E>) {
                E tmp(other.error_);
                this->Destroy();
                Detail::ConstructAt(Detail::AddressOf(this->error_), std::move(tmp));
                this->state_ = ResultState::Error;
            } else {
                this->Destroy();
                Detail::ConstructAt(Detail::AddressOf(this->error_), other.error_);
                this->state_ = ResultState::Error;
            }
        } else {
            this->Destroy();
        }
        return *this;
    }

    ResultCopyAssignBase& operator=(ResultCopyAssignBase&&) = default;
};

template <typename T, typename E>
inline constexpr int ResultMoveAssignModeV =
    !(std::is_move_constructible_v<T> && std::is_move_constructible_v<E>)
        ? 0
        : ((std::is_trivially_move_assignable_v<T> && std::is_trivially_move_assignable_v<E> &&
            std::is_trivially_move_constructible_v<T> && std::is_trivially_move_constructible_v<E> &&
            std::is_trivially_destructible_v<T> && std::is_trivially_destructible_v<E>)
               ? 1
               : 2);

template <typename T, typename E, int Mode = ResultMoveAssignModeV<T, E>>
struct ResultMoveAssignBase : ResultCopyAssignBase<T, E> {
    using Base = ResultCopyAssignBase<T, E>;
    using Base::Base;

    ResultMoveAssignBase(const ResultMoveAssignBase&)            = default;
    ResultMoveAssignBase(ResultMoveAssignBase&&)                 = default;
    ResultMoveAssignBase& operator=(const ResultMoveAssignBase&) = default;
    ResultMoveAssignBase& operator=(ResultMoveAssignBase&&)      = default;
};

template <typename T, typename E>
struct ResultMoveAssignBase<T, E, 0> : ResultCopyAssignBase<T, E> {
    using Base = ResultCopyAssignBase<T, E>;
    using Base::Base;

    ResultMoveAssignBase(const ResultMoveAssignBase&)            = default;
    ResultMoveAssignBase(ResultMoveAssignBase&&)                 = default;
    ResultMoveAssignBase& operator=(const ResultMoveAssignBase&) = default;
    ResultMoveAssignBase& operator=(ResultMoveAssignBase&&)      = delete;
};

template <typename T, typename E>
struct ResultMoveAssignBase<T, E, 2> : ResultCopyAssignBase<T, E> {
    using Base = ResultCopyAssignBase<T, E>;
    using Base::Base;

    ResultMoveAssignBase(const ResultMoveAssignBase&)            = default;
    ResultMoveAssignBase(ResultMoveAssignBase&&)                 = default;
    ResultMoveAssignBase& operator=(const ResultMoveAssignBase&) = default;

    ResultMoveAssignBase& operator=(ResultMoveAssignBase&& other)
        noexcept(std::is_nothrow_move_constructible_v<T> &&
                 std::is_nothrow_move_constructible_v<E> &&
                 (!std::is_move_assignable_v<T> || std::is_nothrow_move_assignable_v<T>) &&
                 (!std::is_move_assignable_v<E> || std::is_nothrow_move_assignable_v<E>) &&
                 std::is_nothrow_destructible_v<T> &&
                 std::is_nothrow_destructible_v<E>) {
        if (this == &other) return *this;
        if (this->state_ == ResultState::Value && other.state_ == ResultState::Value) {
            if constexpr (std::is_move_assignable_v<T>) {
                this->value_ = std::move(other.value_);
            } else {
                this->Destroy();
                Detail::ConstructAt(Detail::AddressOf(this->value_), std::move(other.value_));
                this->state_ = ResultState::Value;
            }
        } else if (this->state_ == ResultState::Error && other.state_ == ResultState::Error) {
            if constexpr (std::is_move_assignable_v<E>) {
                this->error_ = std::move(other.error_);
            } else {
                this->Destroy();
                Detail::ConstructAt(Detail::AddressOf(this->error_), std::move(other.error_));
                this->state_ = ResultState::Error;
            }
        } else if (other.state_ == ResultState::Value) {
            this->Destroy();
            Detail::ConstructAt(Detail::AddressOf(this->value_), std::move(other.value_));
            this->state_ = ResultState::Value;
        } else if (other.state_ == ResultState::Error) {
            this->Destroy();
            Detail::ConstructAt(Detail::AddressOf(this->error_), std::move(other.error_));
            this->state_ = ResultState::Error;
        } else {
            this->Destroy();
        }
        return *this;
    }
};

// Storage & special-member layers for Result<void, E>
template <typename E, bool TrivialDtor = std::is_trivially_destructible_v<E>>
struct VoidResultStorage {
    union {
        uint8_t dummy_;
        E       error_;
    };
    bool ok_ = true;

    constexpr VoidResultStorage() noexcept : dummy_(0), ok_(true) {}
    constexpr explicit VoidResultStorage(ResultUninitTag, bool ok) noexcept : dummy_(0), ok_(ok) {}

    template <typename... Args>
    constexpr explicit VoidResultStorage(ResultErrorTag, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<E, Args...>)
        : error_(std::forward<Args>(args)...), ok_(false) {}

    VoidResultStorage(const VoidResultStorage&)            = default;
    VoidResultStorage(VoidResultStorage&&)                 = default;
    VoidResultStorage& operator=(const VoidResultStorage&) = default;
    VoidResultStorage& operator=(VoidResultStorage&&)      = default;
    ~VoidResultStorage()                                   = default;
};

template <typename E>
struct VoidResultStorage<E, false> {
    union {
        uint8_t dummy_;
        E       error_;
    };
    bool ok_ = true;

    constexpr VoidResultStorage() noexcept : dummy_(0), ok_(true) {}
    constexpr explicit VoidResultStorage(ResultUninitTag, bool ok) noexcept : dummy_(0), ok_(ok) {}

    template <typename... Args>
    constexpr explicit VoidResultStorage(ResultErrorTag, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<E, Args...>)
        : error_(std::forward<Args>(args)...), ok_(false) {}

    VoidResultStorage(const VoidResultStorage&)            = default;
    VoidResultStorage(VoidResultStorage&&)                 = default;
    VoidResultStorage& operator=(const VoidResultStorage&) = default;
    VoidResultStorage& operator=(VoidResultStorage&&)      = default;

    ~VoidResultStorage() noexcept(std::is_nothrow_destructible_v<E>) {
        if (!ok_) {
            Detail::DestroyAt(Detail::AddressOf(error_));
        }
    }
};

template <typename E, int Mode = ResultCopyCtorModeV<uint8_t, E>>
struct VoidResultCopyBase : VoidResultStorage<E> {
    using Base = VoidResultStorage<E>;
    using Base::Base;

    VoidResultCopyBase(const VoidResultCopyBase&)            = default;
    VoidResultCopyBase(VoidResultCopyBase&&)                 = default;
    VoidResultCopyBase& operator=(const VoidResultCopyBase&) = default;
    VoidResultCopyBase& operator=(VoidResultCopyBase&&)      = default;
};

template <typename E>
struct VoidResultCopyBase<E, 0> : VoidResultStorage<E> {
    using Base = VoidResultStorage<E>;
    using Base::Base;

    VoidResultCopyBase(const VoidResultCopyBase&)            = delete;
    VoidResultCopyBase(VoidResultCopyBase&&)                 = default;
    VoidResultCopyBase& operator=(const VoidResultCopyBase&) = default;
    VoidResultCopyBase& operator=(VoidResultCopyBase&&)      = default;
};

template <typename E>
struct VoidResultCopyBase<E, 2> : VoidResultStorage<E> {
    using Base = VoidResultStorage<E>;
    using Base::Base;

    VoidResultCopyBase(const VoidResultCopyBase& other) noexcept(std::is_nothrow_copy_constructible_v<E>)
        : Base(ResultUninitTag{}, other.ok_) {
        if (!this->ok_) {
            Detail::ConstructAt(Detail::AddressOf(this->error_), other.error_);
        }
    }

    VoidResultCopyBase(VoidResultCopyBase&&)                 = default;
    VoidResultCopyBase& operator=(const VoidResultCopyBase&) = default;
    VoidResultCopyBase& operator=(VoidResultCopyBase&&)      = default;
};

template <typename E, int Mode = ResultMoveCtorModeV<uint8_t, E>>
struct VoidResultMoveBase : VoidResultCopyBase<E> {
    using Base = VoidResultCopyBase<E>;
    using Base::Base;

    VoidResultMoveBase(const VoidResultMoveBase&)            = default;
    VoidResultMoveBase(VoidResultMoveBase&&)                 = default;
    VoidResultMoveBase& operator=(const VoidResultMoveBase&) = default;
    VoidResultMoveBase& operator=(VoidResultMoveBase&&)      = default;
};

template <typename E>
struct VoidResultMoveBase<E, 0> : VoidResultCopyBase<E> {
    using Base = VoidResultCopyBase<E>;
    using Base::Base;

    VoidResultMoveBase(const VoidResultMoveBase&)            = default;
    VoidResultMoveBase(VoidResultMoveBase&&)                 = delete;
    VoidResultMoveBase& operator=(const VoidResultMoveBase&) = default;
    VoidResultMoveBase& operator=(VoidResultMoveBase&&)      = default;
};

template <typename E>
struct VoidResultMoveBase<E, 2> : VoidResultCopyBase<E> {
    using Base = VoidResultCopyBase<E>;
    using Base::Base;

    VoidResultMoveBase(const VoidResultMoveBase&) = default;

    VoidResultMoveBase(VoidResultMoveBase&& other) noexcept(std::is_nothrow_move_constructible_v<E>)
        : Base(ResultUninitTag{}, other.ok_) {
        if (!this->ok_) {
            Detail::ConstructAt(Detail::AddressOf(this->error_), std::move(other.error_));
        }
    }

    VoidResultMoveBase& operator=(const VoidResultMoveBase&) = default;
    VoidResultMoveBase& operator=(VoidResultMoveBase&&)      = default;
};

template <typename E, int Mode = ResultCopyAssignModeV<uint8_t, E>>
struct VoidResultCopyAssignBase : VoidResultMoveBase<E> {
    using Base = VoidResultMoveBase<E>;
    using Base::Base;

    VoidResultCopyAssignBase(const VoidResultCopyAssignBase&)            = default;
    VoidResultCopyAssignBase(VoidResultCopyAssignBase&&)                 = default;
    VoidResultCopyAssignBase& operator=(const VoidResultCopyAssignBase&) = default;
    VoidResultCopyAssignBase& operator=(VoidResultCopyAssignBase&&)      = default;
};

template <typename E>
struct VoidResultCopyAssignBase<E, 0> : VoidResultMoveBase<E> {
    using Base = VoidResultMoveBase<E>;
    using Base::Base;

    VoidResultCopyAssignBase(const VoidResultCopyAssignBase&)            = default;
    VoidResultCopyAssignBase(VoidResultCopyAssignBase&&)                 = default;
    VoidResultCopyAssignBase& operator=(const VoidResultCopyAssignBase&) = delete;
    VoidResultCopyAssignBase& operator=(VoidResultCopyAssignBase&&)      = default;
};

template <typename E>
struct VoidResultCopyAssignBase<E, 2> : VoidResultMoveBase<E> {
    using Base = VoidResultMoveBase<E>;
    using Base::Base;

    VoidResultCopyAssignBase(const VoidResultCopyAssignBase&) = default;
    VoidResultCopyAssignBase(VoidResultCopyAssignBase&&)      = default;

    VoidResultCopyAssignBase& operator=(const VoidResultCopyAssignBase& other)
        noexcept(std::is_nothrow_copy_constructible_v<E> &&
                 (!std::is_copy_assignable_v<E> || std::is_nothrow_copy_assignable_v<E>) &&
                 std::is_nothrow_destructible_v<E>) {
        if (this == &other) return *this;
        if (this->ok_ && other.ok_) return *this;
        if (!this->ok_ && !other.ok_) {
            if constexpr (std::is_copy_assignable_v<E>) {
                this->error_ = other.error_;
            } else if constexpr (std::is_nothrow_move_constructible_v<E>) {
                E tmp(other.error_);
                Detail::DestroyAt(Detail::AddressOf(this->error_));
                this->dummy_ = 0;
                this->ok_    = true;
                Detail::ConstructAt(Detail::AddressOf(this->error_), std::move(tmp));
                this->ok_    = false;
            } else {
                Detail::DestroyAt(Detail::AddressOf(this->error_));
                this->dummy_ = 0;
                this->ok_    = true;
                Detail::ConstructAt(Detail::AddressOf(this->error_), other.error_);
                this->ok_    = false;
            }
        } else if (other.ok_) {
            Detail::DestroyAt(Detail::AddressOf(this->error_));
            this->dummy_ = 0;
            this->ok_    = true;
        } else {
            Detail::ConstructAt(Detail::AddressOf(this->error_), other.error_);
            this->ok_ = false;
        }
        return *this;
    }

    VoidResultCopyAssignBase& operator=(VoidResultCopyAssignBase&&) = default;
};

template <typename E, int Mode = ResultMoveAssignModeV<uint8_t, E>>
struct VoidResultMoveAssignBase : VoidResultCopyAssignBase<E> {
    using Base = VoidResultCopyAssignBase<E>;
    using Base::Base;

    VoidResultMoveAssignBase(const VoidResultMoveAssignBase&)            = default;
    VoidResultMoveAssignBase(VoidResultMoveAssignBase&&)                 = default;
    VoidResultMoveAssignBase& operator=(const VoidResultMoveAssignBase&) = default;
    VoidResultMoveAssignBase& operator=(VoidResultMoveAssignBase&&)      = default;
};

template <typename E>
struct VoidResultMoveAssignBase<E, 0> : VoidResultCopyAssignBase<E> {
    using Base = VoidResultCopyAssignBase<E>;
    using Base::Base;

    VoidResultMoveAssignBase(const VoidResultMoveAssignBase&)            = default;
    VoidResultMoveAssignBase(VoidResultMoveAssignBase&&)                 = default;
    VoidResultMoveAssignBase& operator=(const VoidResultMoveAssignBase&) = default;
    VoidResultMoveAssignBase& operator=(VoidResultMoveAssignBase&&)      = delete;
};

template <typename E>
struct VoidResultMoveAssignBase<E, 2> : VoidResultCopyAssignBase<E> {
    using Base = VoidResultCopyAssignBase<E>;
    using Base::Base;

    VoidResultMoveAssignBase(const VoidResultMoveAssignBase&)            = default;
    VoidResultMoveAssignBase(VoidResultMoveAssignBase&&)                 = default;
    VoidResultMoveAssignBase& operator=(const VoidResultMoveAssignBase&) = default;

    VoidResultMoveAssignBase& operator=(VoidResultMoveAssignBase&& other)
        noexcept(std::is_nothrow_move_constructible_v<E> &&
                 (!std::is_move_assignable_v<E> || std::is_nothrow_move_assignable_v<E>) &&
                 std::is_nothrow_destructible_v<E>) {
        if (this == &other) return *this;
        if (this->ok_ && other.ok_) return *this;
        if (!this->ok_ && !other.ok_) {
            if constexpr (std::is_move_assignable_v<E>) {
                this->error_ = std::move(other.error_);
            } else {
                Detail::DestroyAt(Detail::AddressOf(this->error_));
                this->dummy_ = 0;
                this->ok_    = true;
                Detail::ConstructAt(Detail::AddressOf(this->error_), std::move(other.error_));
                this->ok_    = false;
            }
        } else if (other.ok_) {
            Detail::DestroyAt(Detail::AddressOf(this->error_));
            this->dummy_ = 0;
            this->ok_    = true;
        } else {
            Detail::ConstructAt(Detail::AddressOf(this->error_), std::move(other.error_));
            this->ok_ = false;
        }
        return *this;
    }
};

} // namespace Detail

// -----------------------------------------------------------------------------
// Result<T, E>: Lightweight, move-aware, -fno-exceptions-safe result type
// -----------------------------------------------------------------------------
template <typename T, typename E>
class Result : private Detail::ResultMoveAssignBase<T, E> {
    static_assert(!std::is_reference_v<T>, "Sx::Result<T, E> does not support reference value types");
    static_assert(!std::is_reference_v<E>, "Sx::Result<T, E> does not support reference error types");

    using StorageBase = Detail::ResultMoveAssignBase<T, E>;
    using State       = Detail::ResultState;

public:
    using value_type = T;
    using error_type = E;

    // Default constructs an Ok result when T is default-constructible
    constexpr Result() noexcept(std::is_nothrow_default_constructible_v<T>)
        requires std::is_default_constructible_v<T>
        : StorageBase(Detail::ResultValueTag{}) {}

    // Implicit conversion from value (disabled when T and E are the same type)
    constexpr Result(const T& value) noexcept(std::is_nothrow_copy_constructible_v<T>)
        requires (!std::is_same_v<std::remove_cvref_t<T>, std::remove_cvref_t<E>> &&
                  std::is_copy_constructible_v<T>)
        : StorageBase(Detail::ResultValueTag{}, value) {}

    constexpr Result(T&& value) noexcept(std::is_nothrow_move_constructible_v<T>)
        requires (!std::is_same_v<std::remove_cvref_t<T>, std::remove_cvref_t<E>> &&
                  std::is_move_constructible_v<T>)
        : StorageBase(Detail::ResultValueTag{}, std::move(value)) {}

    // Implicit conversion from error (disabled when T and E are the same type)
    constexpr Result(const E& err) noexcept(std::is_nothrow_copy_constructible_v<E>)
        requires (!std::is_same_v<std::remove_cvref_t<T>, std::remove_cvref_t<E>> &&
                  std::is_copy_constructible_v<E>)
        : StorageBase(Detail::ResultErrorTag{}, err) {}

    constexpr Result(E&& err) noexcept(std::is_nothrow_move_constructible_v<E>)
        requires (!std::is_same_v<std::remove_cvref_t<T>, std::remove_cvref_t<E>> &&
                  std::is_move_constructible_v<E>)
        : StorageBase(Detail::ResultErrorTag{}, std::move(err)) {}

    // Explicit tagged constructors (always unambiguous even when T == E)
    template <typename... Args>
        requires std::is_constructible_v<T, Args...>
    constexpr explicit Result(Detail::ResultValueTag, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<T, Args...>)
        : StorageBase(Detail::ResultValueTag{}, std::forward<Args>(args)...) {}

    template <typename... Args>
        requires std::is_constructible_v<E, Args...>
    constexpr explicit Result(Detail::ResultErrorTag, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<E, Args...>)
        : StorageBase(Detail::ResultErrorTag{}, std::forward<Args>(args)...) {}

    Result(const Result&)            = default;
    Result(Result&&)                 = default;
    Result& operator=(const Result&) = default;
    Result& operator=(Result&&)      = default;
    ~Result()                        = default;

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
    [[nodiscard]] constexpr bool Ok() const noexcept { return this->state_ == State::Value; }
    [[nodiscard]] constexpr bool HasError() const noexcept { return this->state_ != State::Value; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return this->state_ == State::Value; }

    // Unchecked value accessors (precondition: Ok() == true)
    [[nodiscard]] constexpr T&        Value() & noexcept        { return this->value_; }
    [[nodiscard]] constexpr const T&  Value() const& noexcept   { return this->value_; }
    [[nodiscard]] constexpr T&&       Value() && noexcept       { return std::move(this->value_); }
    [[nodiscard]] constexpr const T&& Value() const&& noexcept  { return std::move(this->value_); }

    [[nodiscard]] constexpr T*       operator->() noexcept       { return Detail::AddressOf(this->value_); }
    [[nodiscard]] constexpr const T* operator->() const noexcept { return Detail::AddressOf(this->value_); }
    [[nodiscard]] constexpr T&       operator*() & noexcept      { return this->value_; }
    [[nodiscard]] constexpr const T& operator*() const& noexcept { return this->value_; }
    [[nodiscard]] constexpr T&&      operator*() && noexcept     { return std::move(this->value_); }

    // Safe fallback value accessor
    template <typename U>
        requires (std::is_copy_constructible_v<T> && std::is_convertible_v<U&&, T>)
    [[nodiscard]] constexpr T ValueOr(U&& defaultVal) const&
        noexcept(std::is_nothrow_copy_constructible_v<T> && std::is_nothrow_convertible_v<U&&, T>) {
        return (this->state_ == State::Value) ? this->value_ : static_cast<T>(std::forward<U>(defaultVal));
    }

    template <typename U>
        requires (std::is_move_constructible_v<T> && std::is_convertible_v<U&&, T>)
    [[nodiscard]] constexpr T ValueOr(U&& defaultVal) &&
        noexcept(std::is_nothrow_move_constructible_v<T> && std::is_nothrow_convertible_v<U&&, T>) {
        return (this->state_ == State::Value) ? std::move(this->value_) : static_cast<T>(std::forward<U>(defaultVal));
    }

    // Unchecked error accessors (precondition: Ok() == false)
    [[nodiscard]] constexpr E&        Err() & noexcept        { return this->error_; }
    [[nodiscard]] constexpr const E&  Err() const& noexcept   { return this->error_; }
    [[nodiscard]] constexpr E&&       Err() && noexcept       { return std::move(this->error_); }
    [[nodiscard]] constexpr const E&& Err() const&& noexcept  { return std::move(this->error_); }

    // Monadic Map: transforms T -> U (or void) if Ok(), preserves E otherwise
    template <typename Fn>
        requires std::is_invocable_v<Fn, const T&>
    [[nodiscard]] constexpr auto Map(Fn&& fn) const&
        noexcept(std::is_nothrow_invocable_v<Fn, const T&> && std::is_nothrow_copy_constructible_v<E>) {
        using U = std::remove_cvref_t<std::invoke_result_t<Fn, const T&>>;
        if (this->state_ != State::Value) {
            return Result<U, E>::Failure(this->error_);
        }
        if constexpr (std::is_void_v<U>) {
            std::forward<Fn>(fn)(this->value_);
            return Result<void, E>::Success();
        } else {
            return Result<U, E>::Success(std::forward<Fn>(fn)(this->value_));
        }
    }

    template <typename Fn>
        requires std::is_invocable_v<Fn, T&>
    [[nodiscard]] constexpr auto Map(Fn&& fn) &
        noexcept(std::is_nothrow_invocable_v<Fn, T&> && std::is_nothrow_copy_constructible_v<E>) {
        using U = std::remove_cvref_t<std::invoke_result_t<Fn, T&>>;
        if (this->state_ != State::Value) {
            return Result<U, E>::Failure(this->error_);
        }
        if constexpr (std::is_void_v<U>) {
            std::forward<Fn>(fn)(this->value_);
            return Result<void, E>::Success();
        } else {
            return Result<U, E>::Success(std::forward<Fn>(fn)(this->value_));
        }
    }

    template <typename Fn>
        requires std::is_invocable_v<Fn, T&&>
    [[nodiscard]] constexpr auto Map(Fn&& fn) &&
        noexcept(std::is_nothrow_invocable_v<Fn, T&&> && std::is_nothrow_move_constructible_v<E>) {
        using U = std::remove_cvref_t<std::invoke_result_t<Fn, T&&>>;
        if (this->state_ != State::Value) {
            return Result<U, E>::Failure(std::move(this->error_));
        }
        if constexpr (std::is_void_v<U>) {
            std::forward<Fn>(fn)(std::move(this->value_));
            return Result<void, E>::Success();
        } else {
            return Result<U, E>::Success(std::forward<Fn>(fn)(std::move(this->value_)));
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
        if (this->state_ != State::Value) {
            return Res::Failure(this->error_);
        }
        return std::forward<Fn>(fn)(this->value_);
    }

    template <typename Fn>
        requires (std::is_invocable_v<Fn, T&> &&
                  Detail::IsResultV<std::invoke_result_t<Fn, T&>> &&
                  std::is_same_v<typename std::remove_cvref_t<std::invoke_result_t<Fn, T&>>::error_type, E>)
    [[nodiscard]] constexpr auto AndThen(Fn&& fn) &
        noexcept(std::is_nothrow_invocable_v<Fn, T&> && std::is_nothrow_copy_constructible_v<E>) {
        using Res = std::remove_cvref_t<std::invoke_result_t<Fn, T&>>;
        if (this->state_ != State::Value) {
            return Res::Failure(this->error_);
        }
        return std::forward<Fn>(fn)(this->value_);
    }

    template <typename Fn>
        requires (std::is_invocable_v<Fn, T&&> &&
                  Detail::IsResultV<std::invoke_result_t<Fn, T&&>> &&
                  std::is_same_v<typename std::remove_cvref_t<std::invoke_result_t<Fn, T&&>>::error_type, E>)
    [[nodiscard]] constexpr auto AndThen(Fn&& fn) &&
        noexcept(std::is_nothrow_invocable_v<Fn, T&&> && std::is_nothrow_move_constructible_v<E>) {
        using Res = std::remove_cvref_t<std::invoke_result_t<Fn, T&&>>;
        if (this->state_ != State::Value) {
            return Res::Failure(std::move(this->error_));
        }
        return std::forward<Fn>(fn)(std::move(this->value_));
    }
};

// -----------------------------------------------------------------------------
// Result<void, E>: Specialization for void success results
// -----------------------------------------------------------------------------
template <typename E>
class Result<void, E> : private Detail::VoidResultMoveAssignBase<E> {
    static_assert(!std::is_reference_v<E>, "Sx::Result<void, E> does not support reference error types");

    using StorageBase = Detail::VoidResultMoveAssignBase<E>;

public:
    using value_type = void;
    using error_type = E;

    constexpr Result() noexcept : StorageBase() {}

    constexpr Result(const E& err) noexcept(std::is_nothrow_copy_constructible_v<E>)
        requires std::is_copy_constructible_v<E>
        : StorageBase(Detail::ResultErrorTag{}, err) {}

    constexpr Result(E&& err) noexcept(std::is_nothrow_move_constructible_v<E>)
        requires std::is_move_constructible_v<E>
        : StorageBase(Detail::ResultErrorTag{}, std::move(err)) {}

    template <typename... Args>
        requires std::is_constructible_v<E, Args...>
    constexpr explicit Result(Detail::ResultErrorTag, Args&&... args)
        noexcept(std::is_nothrow_constructible_v<E, Args...>)
        : StorageBase(Detail::ResultErrorTag{}, std::forward<Args>(args)...) {}

    Result(const Result&)            = default;
    Result(Result&&)                 = default;
    Result& operator=(const Result&) = default;
    Result& operator=(Result&&)      = default;
    ~Result()                        = default;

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
    [[nodiscard]] constexpr bool Ok() const noexcept { return this->ok_; }
    [[nodiscard]] constexpr bool HasError() const noexcept { return !this->ok_; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return this->ok_; }

    constexpr void Value() const noexcept {}

    // Error accessors (precondition: Ok() == false)
    [[nodiscard]] constexpr E&        Err() & noexcept        { return this->error_; }
    [[nodiscard]] constexpr const E&  Err() const& noexcept   { return this->error_; }
    [[nodiscard]] constexpr E&&       Err() && noexcept       { return std::move(this->error_); }
    [[nodiscard]] constexpr const E&& Err() const&& noexcept  { return std::move(this->error_); }

    // Monadic Map: invokes fn() -> U if Ok(), propagates E otherwise
    template <typename Fn>
        requires std::is_invocable_v<Fn>
    [[nodiscard]] constexpr auto Map(Fn&& fn) const&
        noexcept(std::is_nothrow_invocable_v<Fn> && std::is_nothrow_copy_constructible_v<E>) {
        using U = std::remove_cvref_t<std::invoke_result_t<Fn>>;
        if (!this->ok_) {
            return Result<U, E>::Failure(this->error_);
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
        if (!this->ok_) {
            return Result<U, E>::Failure(std::move(this->error_));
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
        if (!this->ok_) {
            return Res::Failure(this->error_);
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
        if (!this->ok_) {
            return Res::Failure(std::move(this->error_));
        }
        return std::forward<Fn>(fn)();
    }
};

#if defined(_MSC_VER)
    #pragma warning(pop)
#endif

} // namespace Sx
