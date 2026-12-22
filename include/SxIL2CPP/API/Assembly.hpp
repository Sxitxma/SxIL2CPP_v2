#pragma once

#include "../Core/Types.hpp"

#include <string_view>

namespace Sx {

class Image;

// -----------------------------------------------------------------------------
// Assembly: Lightweight value handle wrapping const Il2CppAssembly*
// -----------------------------------------------------------------------------
class Assembly {
public:
    constexpr Assembly() noexcept = default;
    constexpr explicit Assembly(const Il2CppAssembly* raw) noexcept : raw_(raw) {}

    [[nodiscard]] constexpr const Il2CppAssembly* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Assembly&) const noexcept = default;

    [[nodiscard]] Image GetImage() const noexcept;
    [[nodiscard]] std::string_view Name() const noexcept;

private:
    const Il2CppAssembly* raw_ = nullptr;
};

} // namespace Sx
