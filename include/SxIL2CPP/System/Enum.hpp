#pragma once

#include "../API/Class.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Sx::System {

// -----------------------------------------------------------------------------
// Enum: Managed enum reflection & value conversion utilities
// -----------------------------------------------------------------------------
class Enum {
public:
    [[nodiscard]] static std::string NameOf(Sx::Class enumClass, int64_t value);
    [[nodiscard]] static bool Parse(Sx::Class enumClass, std::string_view name, int64_t& outValue);
    [[nodiscard]] static std::vector<std::pair<std::string, int64_t>> Values(Sx::Class enumClass);
};

} // namespace Sx::System
