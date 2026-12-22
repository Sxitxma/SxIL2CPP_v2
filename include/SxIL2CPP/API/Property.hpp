#pragma once

#include "Method.hpp"
#include "../Core/Types.hpp"

#include <cstdint>
#include <string_view>

namespace Sx {

class Class;
class Object;

// -----------------------------------------------------------------------------
// Property: Lightweight value handle wrapping const PropertyInfo*
// -----------------------------------------------------------------------------
class Property {
public:
    constexpr Property() noexcept = default;
    constexpr explicit Property(const PropertyInfo* raw) noexcept : raw_(raw) {}

    [[nodiscard]] constexpr const PropertyInfo* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Property&) const noexcept = default;

    [[nodiscard]] std::string_view Name() const noexcept;
    [[nodiscard]] Sx::Class Parent() const noexcept;
    [[nodiscard]] uint32_t Flags() const noexcept;

    [[nodiscard]] Method Getter() const noexcept;
    [[nodiscard]] Method Setter() const noexcept;

    template <typename T, typename Obj>
    [[nodiscard]] T Get(const Obj& instance) const {
        const Method getter = Getter();
        if (!getter.Valid()) return T{};
        return getter.RuntimeInvoke<T>(instance);
    }

    template <typename T, typename Obj>
    void Set(const Obj& instance, const T& value) const {
        const Method setter = Setter();
        if (!setter.Valid()) return;
        setter.RuntimeInvoke<void>(instance, value);
    }

private:
    const PropertyInfo* raw_ = nullptr;
};

} // namespace Sx
