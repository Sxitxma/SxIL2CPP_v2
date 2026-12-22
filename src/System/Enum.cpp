#include "../../include/SxIL2CPP/System/Enum.hpp"
#include "../../include/SxIL2CPP/API/Field.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Types.hpp"

#include <cstdint>
#include <cstring>

namespace Sx::System {

namespace {

[[nodiscard]] int64_t ReadEnumFieldValue(FieldInfo* field, TypeEnum baseKind) noexcept {
    const Exports& ex = GetExports();
    if (!field || !ex.il2cpp_field_static_get_value) return 0;

    uint8_t buf[8] = {};
    ex.il2cpp_field_static_get_value(field, buf);

    switch (baseKind) {
        case TypeEnum::I1: {
            int8_t v = 0;
            std::memcpy(&v, buf, sizeof(v));
            return static_cast<int64_t>(v);
        }
        case TypeEnum::U1:
        case TypeEnum::Boolean: {
            uint8_t v = 0;
            std::memcpy(&v, buf, sizeof(v));
            return static_cast<int64_t>(v);
        }
        case TypeEnum::I2: {
            int16_t v = 0;
            std::memcpy(&v, buf, sizeof(v));
            return static_cast<int64_t>(v);
        }
        case TypeEnum::U2:
        case TypeEnum::Char: {
            uint16_t v = 0;
            std::memcpy(&v, buf, sizeof(v));
            return static_cast<int64_t>(v);
        }
        case TypeEnum::U4: {
            uint32_t v = 0;
            std::memcpy(&v, buf, sizeof(v));
            return static_cast<int64_t>(v);
        }
        case TypeEnum::I8: {
            int64_t v = 0;
            std::memcpy(&v, buf, sizeof(v));
            return v;
        }
        case TypeEnum::U8: {
            uint64_t v = 0;
            std::memcpy(&v, buf, sizeof(v));
            return static_cast<int64_t>(v);
        }
        case TypeEnum::I4:
        default: {
            int32_t v = 0;
            std::memcpy(&v, buf, sizeof(v));
            return static_cast<int64_t>(v);
        }
    }
}

[[nodiscard]] TypeEnum ResolveEnumBaseKind(Sx::Class enumClass) noexcept {
    const Exports& ex = GetExports();
    if (enumClass.Valid() && ex.il2cpp_class_enum_basetype) {
        if (const Il2CppType* baseType = ex.il2cpp_class_enum_basetype(enumClass.Raw())) {
            return Sx::Type(baseType).Kind();
        }
    }
    return TypeEnum::I4;
}

} // namespace

std::vector<std::pair<std::string, int64_t>> Enum::Values(Sx::Class enumClass) {
    std::vector<std::pair<std::string, int64_t>> result;
    if (!enumClass.Valid() || !enumClass.IsEnum()) {
        return result;
    }

    const TypeEnum baseKind = ResolveEnumBaseKind(enumClass);
    const std::vector<Sx::Field> fields = enumClass.Fields();
    result.reserve(fields.size());

    for (const Sx::Field& field : fields) {
        if (!field.Valid() || !field.IsStatic() || !field.IsLiteral()) {
            continue;
        }
        const std::string_view name = field.Name();
        if (name.empty() || name == "value__") {
            continue;
        }
        result.emplace_back(std::string(name), ReadEnumFieldValue(field.Raw(), baseKind));
    }

    return result;
}

std::string Enum::NameOf(Sx::Class enumClass, int64_t value) {
    if (!enumClass.Valid() || !enumClass.IsEnum()) {
        return {};
    }

    const TypeEnum baseKind = ResolveEnumBaseKind(enumClass);
    const std::vector<Sx::Field> fields = enumClass.Fields();
    for (const Sx::Field& field : fields) {
        if (!field.Valid() || !field.IsStatic() || !field.IsLiteral()) {
            continue;
        }
        const std::string_view name = field.Name();
        if (name.empty() || name == "value__") {
            continue;
        }
        if (ReadEnumFieldValue(field.Raw(), baseKind) == value) {
            return std::string(name);
        }
    }
    return {};
}

bool Enum::Parse(Sx::Class enumClass, std::string_view name, int64_t& outValue) {
    if (!enumClass.Valid() || !enumClass.IsEnum() || name.empty()) {
        return false;
    }

    const TypeEnum baseKind = ResolveEnumBaseKind(enumClass);
    const std::vector<Sx::Field> fields = enumClass.Fields();
    for (const Sx::Field& field : fields) {
        if (!field.Valid() || !field.IsStatic() || !field.IsLiteral()) {
            continue;
        }
        const std::string_view fieldName = field.Name();
        if (fieldName == name) {
            outValue = ReadEnumFieldValue(field.Raw(), baseKind);
            return true;
        }
    }
    return false;
}

} // namespace Sx::System
