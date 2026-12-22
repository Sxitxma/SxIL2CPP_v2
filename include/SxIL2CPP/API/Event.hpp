#pragma once

#include "Method.hpp"
#include "../Core/Types.hpp"

#include <string_view>

namespace Sx {

class Class;
class Object;
class Type;

// -----------------------------------------------------------------------------
// Event: Lightweight value handle wrapping const EventInfo*
// -----------------------------------------------------------------------------
class Event {
public:
    constexpr Event() noexcept = default;
    constexpr explicit Event(const EventInfo* raw) noexcept : raw_(raw) {}

    [[nodiscard]] constexpr const EventInfo* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Event&) const noexcept = default;

    [[nodiscard]] std::string_view Name() const noexcept;
    [[nodiscard]] Sx::Type GetType() const noexcept;
    [[nodiscard]] Sx::Type Type() const noexcept;
    [[nodiscard]] Sx::Class Parent() const noexcept;

    [[nodiscard]] Method Adder() const noexcept;
    [[nodiscard]] Method Remover() const noexcept;
    [[nodiscard]] Method Raiser() const noexcept;

    bool Subscribe(Object instance, Object delegate) const;
    bool Unsubscribe(Object instance, Object delegate) const;

private:
    const EventInfo* raw_ = nullptr;
};

} // namespace Sx
