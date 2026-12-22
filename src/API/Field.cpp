#include "../../include/SxIL2CPP/API/Field.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"

#include <vector>

namespace Sx {

namespace Detail {

void FieldStaticGetRaw(FieldInfo* field, void* outBuffer) noexcept {
    if (!field || !outBuffer) return;
    const Exports& ex = GetExports();
    if (ex.il2cpp_field_static_get_value) {
        ex.il2cpp_field_static_get_value(field, outBuffer);
    }
}

void FieldStaticSetRaw(FieldInfo* field, const void* inBuffer) noexcept {
    if (!field || !inBuffer) return;
    const Exports& ex = GetExports();
    if (ex.il2cpp_field_static_set_value) {
        ex.il2cpp_field_static_set_value(field, const_cast<void*>(inBuffer));
    }
}

} // namespace Detail

std::string_view Field::Name() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_field_get_name) return {};
    const char* n = ex.il2cpp_field_get_name(raw_);
    return n ? std::string_view(n) : std::string_view{};
}

Sx::Type Field::GetType() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_field_get_type) return {};
    return Sx::Type(ex.il2cpp_field_get_type(raw_));
}

Sx::Type Field::Type() const noexcept {
    return GetType();
}

Sx::Class Field::Parent() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_field_get_parent) return {};
    return Sx::Class(ex.il2cpp_field_get_parent(raw_));
}

size_t Field::Offset() const noexcept {
    if (!raw_) return 0;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_field_get_offset) return 0;
    return ex.il2cpp_field_get_offset(raw_);
}

uint32_t Field::Flags() const noexcept {
    if (!raw_) return 0;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_field_get_flags) return 0;
    return static_cast<uint32_t>(ex.il2cpp_field_get_flags(raw_));
}

bool Field::IsStatic() const noexcept {
    return (Flags() & FieldAttr::Static) != 0;
}

bool Field::IsLiteral() const noexcept {
    if (!raw_) return false;
    const Exports& ex = GetExports();
    if (ex.il2cpp_field_is_literal) {
        return ex.il2cpp_field_is_literal(raw_);
    }
    return (Flags() & FieldAttr::Literal) != 0;
}

bool Field::IsReadonly() const noexcept {
    return (Flags() & FieldAttr::InitOnly) != 0;
}

bool Field::IsPrivate() const noexcept {
    return (Flags() & FieldAttr::AccessMask) == FieldAttr::Private;
}

bool Field::IsPublic() const noexcept {
    return (Flags() & FieldAttr::AccessMask) == FieldAttr::Public;
}

std::string Field::AccessName() const {
    if (!raw_) return {};

    std::vector<std::string_view> parts;
    parts.reserve(4);

    const uint32_t attrs = Flags();
    const uint32_t access = attrs & FieldAttr::AccessMask;

    switch (access) {
        case FieldAttr::Private:
            parts.push_back("private");
            break;
        case FieldAttr::Public:
            parts.push_back("public");
            break;
        case FieldAttr::Family:
            parts.push_back("protected");
            break;
        case FieldAttr::Assembly:
        case FieldAttr::FamAndAssem:
            parts.push_back("internal");
            break;
        case FieldAttr::FamOrAssem:
            parts.push_back("protected");
            parts.push_back("internal");
            break;
        default:
            break;
    }

    if ((attrs & FieldAttr::Literal) != 0) {
        parts.push_back("const");
    } else {
        if ((attrs & FieldAttr::Static) != 0) {
            parts.push_back("static");
        }
        if ((attrs & FieldAttr::InitOnly) != 0) {
            parts.push_back("readonly");
        }
    }

    std::string result;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) result.push_back(' ');
        result.append(parts[i]);
    }
    return result;
}

std::string Field::Pattern() const {
    if (!raw_) return {};
    std::string out;
    out.push_back('{');
    out.append(PatternFormat(AccessName()));
    out.append(", ");
    out.append(PatternFormat(GetType().PatternFullName()));
    out.append(", ");
    out.append(PatternFormat(Name()));
    out.push_back('}');
    return out;
}

std::string Field::Dump() const {
    if (!raw_) return {};
    std::string out = AccessName();
    if (!out.empty()) out.push_back(' ');
    out.append(GetType().FullName());
    out.push_back(' ');
    out.append(Name());
    return out;
}

} // namespace Sx
