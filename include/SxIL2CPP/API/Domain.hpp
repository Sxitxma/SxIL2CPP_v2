#pragma once

#include "../Core/Types.hpp"

#include <string_view>
#include <vector>

namespace Sx {

class Assembly;
class Class;
class ClassQuery;
class Image;

template <typename T>
struct ScoredMatch;
using ScoredClassMatch = ScoredMatch<Class>;

// -----------------------------------------------------------------------------
// Domain: Lightweight value handle wrapping Il2CppDomain*
// -----------------------------------------------------------------------------
class Domain {
public:
    constexpr Domain() noexcept = default;
    constexpr explicit Domain(Il2CppDomain* raw) noexcept : raw_(raw) {}

    [[nodiscard]] constexpr Il2CppDomain* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Domain&) const noexcept = default;

    [[nodiscard]] static Domain Current() noexcept;

    [[nodiscard]] std::vector<Assembly> Assemblies() const;
    [[nodiscard]] Assembly OpenAssembly(std::string_view name) const;
    [[nodiscard]] Image FindImage(std::string_view name) const;

    // Cross-image structural & fuzzy queries (accelerated via MetadataIndex)
    [[nodiscard]] Class FindClass(const ClassQuery& q) const;
    [[nodiscard]] std::vector<Class> FindClasses(const ClassQuery& q) const;
    [[nodiscard]] ScoredClassMatch FindBestClass(const ClassQuery& q,
                                                 float minScore = 0.5f,
                                                 float minMargin = 0.1f) const;

private:
    Il2CppDomain* raw_ = nullptr;
};

} // namespace Sx
