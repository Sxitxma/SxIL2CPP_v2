#pragma once

#include "Class.hpp"
#include "Exception.hpp"
#include "Field.hpp"
#include "Method.hpp"
#include "Property.hpp"
#include "../Core/Marshal.hpp"
#include "../Core/Types.hpp"

#include <cstring>
#include <string_view>
#include <utility>

namespace Sx {

namespace Detail {
[[nodiscard]] Il2CppObject* ValueBoxRaw(Il2CppClass* klass, void* data) noexcept;
[[nodiscard]] bool          ValidateObjectUnboxSize(Il2CppObject* obj, size_t expectedSize) noexcept;
} // namespace Detail

// -----------------------------------------------------------------------------
// Object: Lightweight value handle wrapping Il2CppObject*
// -----------------------------------------------------------------------------
class Object : public ManagedHandleTag {
public:
    constexpr Object() noexcept = default;
    constexpr explicit Object(Il2CppObject* raw) noexcept : raw_(raw) {}

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Object&) const noexcept = default;

    // Runtime type inspection
    [[nodiscard]] Sx::Class GetClass() const noexcept;
    [[nodiscard]] bool Is(Sx::Class klass) const noexcept;

    // Field access
    [[nodiscard]] Sx::Field Field(std::string_view name) const;

    template <typename T>
    [[nodiscard]] T GetField(std::string_view name) const {
        const Sx::Field f = Field(name);
        if (!f.Valid()) return T{};
        return f.Get<T>(*this);
    }

    template <typename T>
    void SetField(std::string_view name, const T& value) const {
        const Sx::Field f = Field(name);
        if (!f.Valid()) return;
        f.Set<T>(*this, value);
    }

    // Property access
    template <typename T>
    [[nodiscard]] T Prop(std::string_view name) const {
        const Sx::Class cls = GetClass();
        if (!cls.Valid()) return T{};
        const Sx::Property p = cls.Property(name);
        if (!p.Valid()) return T{};
        return p.Get<T>(*this);
    }

    template <typename T>
    void SetProp(std::string_view name, const T& value) const {
        const Sx::Class cls = GetClass();
        if (!cls.Valid()) return;
        const Sx::Property p = cls.Property(name);
        if (!p.Valid()) return;
        p.Set<T>(*this, value);
    }

    // Method invocation
    template <typename R = void, typename... Args>
    [[nodiscard]] InvokeResult<R> TryCall(std::string_view methodName, Args&&... args) const {
        const Sx::Class cls = GetClass();
        if (!cls.Valid()) {
            return InvokeResult<R>::Failure();
        }
        const Sx::Method m = cls.Method(methodName, static_cast<int>(sizeof...(Args)));
        if (!m.Valid()) {
            return InvokeResult<R>::Failure();
        }
        return m.TryRuntimeInvoke<R>(*this, std::forward<Args>(args)...);
    }

    template <typename R = void, typename... Args>
    R Call(std::string_view methodName, Args&&... args) const {
        auto res = TryCall<R>(methodName, std::forward<Args>(args)...);
        if constexpr (!std::is_void_v<R>) {
            return res.Ok() ? std::move(res.Value()) : R{};
        }
    }

    // Boxing & Unboxing
    template <typename T>
    [[nodiscard]] T Unbox() const noexcept {
        using Decayed = std::remove_cvref_t<T>;
        if constexpr (Detail::NullableTraits<Decayed>::kIsNullable) {
            return Detail::NullableTraits<Decayed>::Unbox(raw_);
        } else if constexpr (ManagedHandle<Decayed>) {
            if (!raw_) return T{};
            return Detail::FromRawHandle<Decayed>(raw_);
        } else {
            if (!raw_ || !Detail::ValidateObjectUnboxSize(raw_, sizeof(T))) return T{};
            void* ptr = Detail::ObjectUnboxRaw(raw_);
            if (!ptr) return T{};
            T value{};
            std::memcpy(&value, ptr, sizeof(T));
            return value;
        }
     }

    template <typename T>
    [[nodiscard]] static Object Box(Sx::Class valueTypeClass, const T& value) noexcept {
        using Decayed = std::remove_cvref_t<T>;
        if constexpr (Detail::NullableTraits<Decayed>::kIsNullable &&
                      requires { Detail::NullableTraits<Decayed>::Box(valueTypeClass.Raw(), value); }) {
            return Object(Detail::NullableTraits<Decayed>::Box(valueTypeClass.Raw(), value));
        } else {
            if (!valueTypeClass.Valid()) return {};
            T copy = value;
            return Object(Detail::ValueBoxRaw(valueTypeClass.Raw(), &copy));
        }
    }

private:
    Il2CppObject* raw_ = nullptr;
};

static_assert(sizeof(Object) == sizeof(void*) && std::is_trivially_copyable_v<Object>,
              "Sx::Object must be pointer-sized and trivially copyable");
static_assert(ManagedHandle<Object>, "Sx::Object must satisfy Sx::ManagedHandle");

} // namespace Sx
