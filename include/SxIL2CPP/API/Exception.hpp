#pragma once

#include "../Core/Types.hpp"

#include <string>
#include <utility>

namespace Sx {

class Object;

// -----------------------------------------------------------------------------
// Exception: Lightweight value handle wrapping Il2CppException*
// -----------------------------------------------------------------------------
class Exception : public ManagedHandleTag {
public:
    constexpr Exception() noexcept = default;
    constexpr explicit Exception(Il2CppException* raw) noexcept : raw_(raw) {}

    [[nodiscard]] constexpr Il2CppException* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Exception&) const noexcept = default;

    [[nodiscard]] Il2CppObject* AsObjectRaw() const noexcept {
        return reinterpret_cast<Il2CppObject*>(raw_);
    }

    [[nodiscard]] std::string Message() const;
    [[nodiscard]] std::string StackTrace() const;
    [[nodiscard]] std::string Format() const;

private:
    Il2CppException* raw_ = nullptr;
};

static_assert(sizeof(Exception) == sizeof(void*) && std::is_trivially_copyable_v<Exception>,
              "Sx::Exception must be pointer-sized and trivially copyable");
static_assert(ManagedHandle<Exception>, "Sx::Exception must satisfy Sx::ManagedHandle");

// -----------------------------------------------------------------------------
// InvokeResult<R>: Result of TryRuntimeInvoke / TryCall (value or Exception)
// -----------------------------------------------------------------------------
#if defined(_MSC_VER)
    #pragma warning(push)
    #pragma warning(disable : 4324) // structure padded due to alignas(T) on R (e.g. Nullable<T>)
#endif

template <typename R>
class InvokeResult {
public:
    InvokeResult() = default;

    [[nodiscard]] static InvokeResult Success(R value) {
        InvokeResult res;
        res.ok_    = true;
        res.value_ = std::move(value);
        return res;
    }

    [[nodiscard]] static InvokeResult Failure(Sx::Exception exc = {}) {
        InvokeResult res;
        res.ok_        = false;
        res.exception_ = exc;
        return res;
    }

    [[nodiscard]] bool Ok() const noexcept { return ok_ && !exception_.Valid(); }
    [[nodiscard]] explicit operator bool() const noexcept { return Ok(); }
    [[nodiscard]] bool HasException() const noexcept { return exception_.Valid(); }

    [[nodiscard]] const R& Value() const noexcept { return value_; }
    [[nodiscard]] R& Value() noexcept { return value_; }
    [[nodiscard]] Sx::Exception Exception() const noexcept { return exception_; }

private:
    bool          ok_        = false;
    R             value_{};
    Sx::Exception exception_{};
};

#if defined(_MSC_VER)
    #pragma warning(pop)
#endif

template <>
class InvokeResult<void> {
public:
    InvokeResult() = default;

    [[nodiscard]] static InvokeResult Success() noexcept {
        InvokeResult res;
        res.ok_ = true;
        return res;
    }

    [[nodiscard]] static InvokeResult Failure(Sx::Exception exc = {}) noexcept {
        InvokeResult res;
        res.ok_        = false;
        res.exception_ = exc;
        return res;
    }

    [[nodiscard]] bool Ok() const noexcept { return ok_ && !exception_.Valid(); }
    [[nodiscard]] explicit operator bool() const noexcept { return Ok(); }
    [[nodiscard]] bool HasException() const noexcept { return exception_.Valid(); }

    [[nodiscard]] Sx::Exception Exception() const noexcept { return exception_; }

private:
    bool          ok_ = false;
    Sx::Exception exception_{};
};

} // namespace Sx
