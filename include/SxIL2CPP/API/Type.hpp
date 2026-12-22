#pragma once

#include "../Core/Types.hpp"

#include <string>
#include <string_view>

namespace Sx {

class Class;
class Object;

// -----------------------------------------------------------------------------
// Obfuscation Detection & Pattern Formatting Helpers
// -----------------------------------------------------------------------------
[[nodiscard]] bool IsObfuscated(std::string_view sv) noexcept;
[[nodiscard]] std::string PatternFormat(std::string_view sv);

// -----------------------------------------------------------------------------
// Type: Lightweight value handle wrapping const Il2CppType*
// -----------------------------------------------------------------------------
class Type {
public:
    constexpr Type() noexcept = default;
    constexpr explicit Type(const Il2CppType* raw) noexcept : raw_(raw) {}

    [[nodiscard]] constexpr const Il2CppType* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Type&) const noexcept = default;

    [[nodiscard]] bool Equals(Type other) const noexcept;
    [[nodiscard]] TypeEnum Kind() const noexcept;

    // Type predicates
    [[nodiscard]] bool IsVoid() const noexcept;
    [[nodiscard]] bool IsBoolean() const noexcept;
    [[nodiscard]] bool IsChar() const noexcept;
    [[nodiscard]] bool IsInt() const noexcept;
    [[nodiscard]] bool IsFloat() const noexcept;
    [[nodiscard]] bool IsDouble() const noexcept;
    [[nodiscard]] bool IsString() const noexcept;
    [[nodiscard]] bool IsObject() const noexcept;
    [[nodiscard]] bool IsArray() const noexcept;
    [[nodiscard]] bool IsSzArray() const noexcept;
    [[nodiscard]] bool IsMultiDimArray() const noexcept;
    [[nodiscard]] bool IsGenericInst() const noexcept;
    [[nodiscard]] bool IsInflated() const noexcept { return IsGenericInst(); }
    [[nodiscard]] bool IsGeneric() const noexcept;
    [[nodiscard]] bool IsByRef() const noexcept;
    [[nodiscard]] bool IsPointer() const noexcept;
    [[nodiscard]] bool IsStatic() const noexcept;
    [[nodiscard]] bool IsValueType() const noexcept;
    [[nodiscard]] bool IsEnum() const noexcept;
    [[nodiscard]] bool IsClass() const noexcept;

    // Conversions
    [[nodiscard]] Sx::Class GetClass() const noexcept;
    [[nodiscard]] Sx::Object ReflectionObject() const noexcept;

    // Naming & obfuscation-resistant pattern formatting
    [[nodiscard]] std::string Name() const;
    [[nodiscard]] std::string FullName() const;
    [[nodiscard]] std::string PatternFullName() const;
    [[nodiscard]] std::string RawName() const;

private:
    const Il2CppType* raw_ = nullptr;
};

} // namespace Sx
