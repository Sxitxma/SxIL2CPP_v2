#pragma once

#include "Event.hpp"
#include "Field.hpp"
#include "Method.hpp"
#include "Property.hpp"
#include "Type.hpp"
#include "../Core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Sx {

class FieldQuery;
class Image;
class MethodQuery;
class Object;

// -----------------------------------------------------------------------------
// Class: Lightweight value handle wrapping Il2CppClass*
// -----------------------------------------------------------------------------
class Class {
public:
    constexpr Class() noexcept = default;
    constexpr explicit Class(Il2CppClass* raw) noexcept : raw_(raw) {}
    explicit Class(const Il2CppClass* raw) noexcept : raw_(const_cast<Il2CppClass*>(raw)) {}

    [[nodiscard]] constexpr Il2CppClass* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Class&) const noexcept = default;

    // Metadata & hierarchy
    [[nodiscard]] std::string_view Name() const noexcept;
    [[nodiscard]] std::string_view Namespace() const noexcept;
    [[nodiscard]] std::string FullName() const;

    [[nodiscard]] Class Parent() const noexcept;
    [[nodiscard]] Class DeclaringType() const noexcept;
    [[nodiscard]] Image GetImage() const noexcept;

    [[nodiscard]] std::vector<Class> Parents() const;
    [[nodiscard]] std::vector<Class> Interfaces() const;
    [[nodiscard]] std::vector<Class> NestedClasses() const;
    [[nodiscard]] Class NestedClass(std::string_view name) const;

    [[nodiscard]] bool IsAssignableFrom(Class other) const noexcept;
    [[nodiscard]] bool IsSubclassOf(Class base, bool checkInterfaces = false) const noexcept;
    [[nodiscard]] bool Implements(Class iface) const noexcept;

    [[nodiscard]] uint32_t Flags() const noexcept;
    [[nodiscard]] bool IsValueType() const noexcept;
    [[nodiscard]] bool IsEnum() const noexcept;
    [[nodiscard]] bool IsInterface() const noexcept;
    [[nodiscard]] bool IsAbstract() const noexcept;
    [[nodiscard]] bool IsGeneric() const noexcept;
    [[nodiscard]] bool IsInflated() const noexcept;

    [[nodiscard]] int32_t InstanceSize() const noexcept;
    [[nodiscard]] Class ElementClass() const noexcept;
    [[nodiscard]] Sx::Type GetType() const noexcept;
    [[nodiscard]] Sx::Type Type() const noexcept { return GetType(); }
    [[nodiscard]] void* StaticFieldData() const noexcept;
    void EnsureStaticInit() const noexcept;

    // Zero-copy, lock-free immutable metadata spans (valid until Sx::Shutdown())
    [[nodiscard]] std::span<FieldInfo* const> FieldsSpan() const noexcept;
    [[nodiscard]] std::span<const MethodInfo* const> MethodsSpan() const noexcept;

    // Member enumeration (Fields & Methods backed by lock-free FlatClassTable)
    [[nodiscard]] std::vector<Sx::Field> Fields() const;
    [[nodiscard]] std::vector<Sx::Method> Methods() const;
    [[nodiscard]] std::vector<Sx::Property> Properties() const;
    [[nodiscard]] std::vector<Sx::Event> Events() const;

    // Field lookup (zero-copy / zero-alloc hot path via FlatClassTable)
    [[nodiscard]] Sx::Field Field(std::string_view name, bool includeInherited = true) const;
    [[nodiscard]] Sx::Field Field(size_t index) const;
    [[nodiscard]] Sx::Field FieldByOffset(size_t offset, bool isStatic = false) const;
    [[nodiscard]] Sx::Field FieldByPattern(std::string_view pattern) const;
    [[nodiscard]] Sx::Field FieldByPatternContains(std::string_view fragment) const;
    [[nodiscard]] Sx::Field FindField(const FieldQuery& query) const;
    [[nodiscard]] std::string FieldPattern() const;

    // Method lookup (zero-copy / zero-alloc hot path via FlatClassTable)
    [[nodiscard]] Sx::Method Method(std::string_view name, int argCount = -1, bool includeInherited = true) const;
    [[nodiscard]] Sx::Method Method(size_t index) const;
    [[nodiscard]] Sx::Method MethodByPattern(std::string_view pattern, int additionalIndex = 0) const;
    [[nodiscard]] Sx::Method MethodByPatternContains(std::string_view fragment, int additionalIndex = 0) const;
    [[nodiscard]] Sx::Method FindMethod(const MethodQuery& query) const;

    // Property & Event lookup
    [[nodiscard]] Sx::Property Property(std::string_view name, bool includeInherited = true) const;
    [[nodiscard]] Sx::Event Event(std::string_view name, bool includeInherited = true) const;

    // Instantiation & generic inflation
    [[nodiscard]] Sx::Object Instantiate(bool callCtor = true) const;
    [[nodiscard]] Sx::Object Instantiate(bool callCtor, Sx::Exception& outException) const;
    [[nodiscard]] Class Inflate(std::span<const Class> typeArgs) const;

    // Well-known BCL classes (lazily resolved & cleared on Sx::Shutdown())
    struct WellKnown {
        [[nodiscard]] static Class Void();
        [[nodiscard]] static Class Int32();
        [[nodiscard]] static Class UInt32();
        [[nodiscard]] static Class Int64();
        [[nodiscard]] static Class UInt64();
        [[nodiscard]] static Class Int16();
        [[nodiscard]] static Class UInt16();
        [[nodiscard]] static Class SByte();
        [[nodiscard]] static Class Byte();
        [[nodiscard]] static Class Char();
        [[nodiscard]] static Class Single();
        [[nodiscard]] static Class Double();
        [[nodiscard]] static Class Boolean();
        [[nodiscard]] static Class IntPtr();
        [[nodiscard]] static Class UIntPtr();
        [[nodiscard]] static Class String();
        [[nodiscard]] static Class Object();
        [[nodiscard]] static Class Type();
        [[nodiscard]] static Class List();
        [[nodiscard]] static Class Dictionary();
        [[nodiscard]] static Class Delegate();
        [[nodiscard]] static Class MulticastDelegate();
        [[nodiscard]] static Class Array();
        [[nodiscard]] static Class Exception();
    };

private:
    Il2CppClass* raw_ = nullptr;
};

} // namespace Sx
