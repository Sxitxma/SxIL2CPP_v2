#pragma once

#include "Class.hpp"
#include "../Core/Types.hpp"

#include <cstddef>
#include <string_view>
#include <type_traits>
#include <vector>

namespace Sx {

class Assembly;
class Class;
class ClassQuery;

// -----------------------------------------------------------------------------
// Image: Lightweight value handle wrapping const Il2CppImage*
// -----------------------------------------------------------------------------
class Image {
public:
    constexpr Image() noexcept = default;
    constexpr explicit Image(const Il2CppImage* raw) noexcept : raw_(raw) {}

    [[nodiscard]] constexpr const Il2CppImage* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Image&) const noexcept = default;

    // Static lookups (thread-safe cached, cleared on Sx::Shutdown())
    [[nodiscard]] static Image Find(std::string_view name);
    [[nodiscard]] static std::vector<Image> All();
    [[nodiscard]] static Image Corlib();
    [[nodiscard]] static Image AssemblyCSharp();
    [[nodiscard]] static Image UnityCore();

    // Metadata
    [[nodiscard]] std::string_view Name() const noexcept;
    [[nodiscard]] std::string_view FileName() const noexcept;
    [[nodiscard]] Assembly GetAssembly() const noexcept;

    // Class enumeration & lookup
    [[nodiscard]] size_t ClassCount() const noexcept;
    [[nodiscard]] Sx::Class ClassAt(size_t index) const noexcept;
    [[nodiscard]] Sx::Class GetClass(std::string_view ns, std::string_view name) const;

    // Resolves "Namespace.Name", "Name", nested "Outer.Inner" / "Outer/Inner" / "Outer+Inner"
    [[nodiscard]] Sx::Class Class(std::string_view fullName) const;

    template <typename Fn>
    void ForEachClass(Fn&& cb) const {
        const size_t count = ClassCount();
        for (size_t i = 0; i < count; ++i) {
            Sx::Class cls = ClassAt(i);
            if (!cls.Valid()) continue;
            if constexpr (std::is_convertible_v<decltype(cb(cls)), bool>) {
                if (!cb(cls)) break;
            } else {
                cb(cls);
            }
        }
    }

    // Structural queries
    [[nodiscard]] Sx::Class FindClass(const ClassQuery& query) const;
    [[nodiscard]] std::vector<Sx::Class> FindClasses(const ClassQuery& query) const;

private:
    const Il2CppImage* raw_ = nullptr;
};

} // namespace Sx
