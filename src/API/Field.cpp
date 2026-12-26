#include "../../include/SxIL2CPP/API/Field.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace Sx {

namespace {

[[nodiscard]] bool IsReadableStaticField(const Exports& ex, FieldInfo* field) noexcept {
    if (!field || !IsInitialized() || !ex.il2cpp_field_static_get_value) return false;
    if (ex.il2cpp_field_is_literal && ex.il2cpp_field_is_literal(field)) {
        return true;
    }
    if (!ex.il2cpp_field_get_flags) return false;
    const uint32_t flags = static_cast<uint32_t>(ex.il2cpp_field_get_flags(field));
    return (flags & (FieldAttr::Static | FieldAttr::Literal)) != 0u;
}

[[nodiscard]] bool IsWritableStaticField(const Exports& ex, FieldInfo* field) noexcept {
    if (!field || !IsInitialized() || !ex.il2cpp_field_static_set_value || !ex.il2cpp_field_get_flags) {
        return false;
    }
    if (ex.il2cpp_field_is_literal && ex.il2cpp_field_is_literal(field)) {
        return false;
    }
    const uint32_t flags = static_cast<uint32_t>(ex.il2cpp_field_get_flags(field));
    if ((flags & FieldAttr::Static) == 0u) return false;
    if ((flags & (FieldAttr::Literal | FieldAttr::HasFieldRVA)) != 0u) return false;
    return true;
}

enum class FieldStorageClass : uint8_t {
    Unknown   = 0,
    Reference = 1,
    Value     = 2,
};

[[nodiscard]] FieldStorageClass ClassifyFieldStorage(const Exports& ex, FieldInfo* field) noexcept {
    if (!field || !ex.il2cpp_field_get_type || !ex.il2cpp_type_get_type) {
        return FieldStorageClass::Unknown;
    }
    const Il2CppType* ft = ex.il2cpp_field_get_type(field);
    if (!ft) return FieldStorageClass::Unknown;

    const TypeEnum kind = static_cast<TypeEnum>(ex.il2cpp_type_get_type(ft) & 0xFF);
    switch (kind) {
        case TypeEnum::String:
        case TypeEnum::Object:
        case TypeEnum::Class:
        case TypeEnum::SzArray:
        case TypeEnum::Array:
            return FieldStorageClass::Reference;

        case TypeEnum::Boolean:
        case TypeEnum::Char:
        case TypeEnum::I1:
        case TypeEnum::U1:
        case TypeEnum::I2:
        case TypeEnum::U2:
        case TypeEnum::I4:
        case TypeEnum::U4:
        case TypeEnum::I8:
        case TypeEnum::U8:
        case TypeEnum::R4:
        case TypeEnum::R8:
        case TypeEnum::I:
        case TypeEnum::U:
        case TypeEnum::Ptr:
        case TypeEnum::FnPtr:
        case TypeEnum::ValueType:
        case TypeEnum::Enum:
        case TypeEnum::TypedByRef:
            return FieldStorageClass::Value;

        case TypeEnum::GenericInst:
        default: {
            if (ex.il2cpp_class_from_type && ex.il2cpp_class_is_valuetype) {
                if (Il2CppClass* cls = ex.il2cpp_class_from_type(ft)) {
                    return ex.il2cpp_class_is_valuetype(cls)
                        ? FieldStorageClass::Value
                        : FieldStorageClass::Reference;
                }
            }
            return FieldStorageClass::Unknown;
        }
    }
}

[[nodiscard]] size_t QueryFieldManagedValueSize(const Exports& ex, FieldInfo* field) noexcept {
    if (!field || !ex.il2cpp_field_get_type || !ex.il2cpp_type_get_type) return 0u;
    const Il2CppType* ft = ex.il2cpp_field_get_type(field);
    if (!ft) return 0u;

    const TypeEnum kind = static_cast<TypeEnum>(ex.il2cpp_type_get_type(ft) & 0xFF);
    switch (kind) {
        case TypeEnum::Boolean:
        case TypeEnum::I1:
        case TypeEnum::U1:
            return 1u;
        case TypeEnum::Char:
        case TypeEnum::I2:
        case TypeEnum::U2:
            return 2u;
        case TypeEnum::I4:
        case TypeEnum::U4:
        case TypeEnum::R4:
            return 4u;
        case TypeEnum::I8:
        case TypeEnum::U8:
        case TypeEnum::R8:
            return 8u;
        case TypeEnum::I:
        case TypeEnum::U:
        case TypeEnum::Ptr:
        case TypeEnum::FnPtr:
            return sizeof(void*);
        default:
            break;
    }

    if (ex.il2cpp_class_from_type && ex.il2cpp_class_value_size) {
        if (Il2CppClass* cls = ex.il2cpp_class_from_type(ft)) {
            uint32_t align = 0u;
            const int32_t sz = ex.il2cpp_class_value_size(cls, &align);
            if (sz > 0) return static_cast<size_t>(sz);
        }
    }
    return 0u;
}

} // namespace

namespace Detail {

void* FieldStaticGetRefRaw(FieldInfo* field) noexcept {
    const Exports& ex = GetExports();
    if (!IsReadableStaticField(ex, field)) return nullptr;
    if (ClassifyFieldStorage(ex, field) == FieldStorageClass::Value) {
        return nullptr;
    }
    void* out = nullptr;
    ex.il2cpp_field_static_get_value(field, &out);
    return out;
}

void FieldStaticGetValueRaw(FieldInfo* field, void* outBuffer, size_t outSize) noexcept {
    if (!outBuffer || outSize == 0u) return;
    const Exports& ex = GetExports();
    if (!IsReadableStaticField(ex, field)) return;
    if (ClassifyFieldStorage(ex, field) == FieldStorageClass::Reference) {
        return;
    }

    const size_t managedSz = QueryFieldManagedValueSize(ex, field);
    if (managedSz > 0u && managedSz <= outSize) {
        ex.il2cpp_field_static_get_value(field, outBuffer);
        return;
    }

    // Bounce buffer protects caller stack whensizeof(T) < managedSz or managedSz is unprobed.
    const size_t bounceSz = (std::max)(managedSz, size_t{64u});
    if (bounceSz <= 64u) {
        uint8_t stackTmp[64]{};
        ex.il2cpp_field_static_get_value(field, stackTmp);
        const size_t toCopy = (managedSz > 0u) ? (std::min)(outSize, managedSz) : outSize;
        std::memcpy(outBuffer, stackTmp, toCopy);
        return;
    }

    auto* heapTmp = static_cast<uint8_t*>(std::calloc(bounceSz, 1u));
    if (heapTmp) {
        ex.il2cpp_field_static_get_value(field, heapTmp);
        const size_t toCopy = (managedSz > 0u) ? (std::min)(outSize, managedSz) : outSize;
        std::memcpy(outBuffer, heapTmp, toCopy);
        std::free(heapTmp);
    }
}

void FieldStaticSetRefRaw(FieldInfo* field, void* rawObj) noexcept {
    const Exports& ex = GetExports();
    if (!IsWritableStaticField(ex, field)) return;
    // Reject reference/nullptr writes on value-type static fields (prevents NULL deref in SetValueRaw).
    if (ClassifyFieldStorage(ex, field) != FieldStorageClass::Reference) {
        return;
    }
    // In IL2CPP VM (Field::StaticSetValue -> SetValueRaw(..., deref_pointer=false)),
    // reference-type static fields expect the Il2CppObject* pointer directly.
    ex.il2cpp_field_static_set_value(field, rawObj);
}

void FieldStaticSetValueRaw(FieldInfo* field, const void* inBuffer, size_t inSize) noexcept {
    if (!inBuffer || inSize == 0u) return;
    const Exports& ex = GetExports();
    if (!IsWritableStaticField(ex, field)) return;
    if (ClassifyFieldStorage(ex, field) == FieldStorageClass::Reference) {
        return;
    }
    const size_t managedSz = QueryFieldManagedValueSize(ex, field);
    if (managedSz > 0u && managedSz > inSize) {
        return;
    }
    ex.il2cpp_field_static_set_value(field, const_cast<void*>(inBuffer));
}

void FieldStaticGetRaw(FieldInfo* field, void* outBuffer) noexcept {
    if (!field || !outBuffer) return;
    const Exports& ex = GetExports();
    if (!IsReadableStaticField(ex, field)) return;
    if (ClassifyFieldStorage(ex, field) == FieldStorageClass::Reference) {
        void* refOut = FieldStaticGetRefRaw(field);
        std::memcpy(outBuffer, &refOut, sizeof(void*));
        return;
    }
    ex.il2cpp_field_static_get_value(field, outBuffer);
}

void FieldStaticSetRaw(FieldInfo* field, const void* inBuffer) noexcept {
    if (!field) return;
    const Exports& ex = GetExports();
    if (!IsWritableStaticField(ex, field)) return;
    if (ClassifyFieldStorage(ex, field) == FieldStorageClass::Reference) {
        void* refObj = nullptr;
        if (inBuffer) {
            std::memcpy(&refObj, inBuffer, sizeof(void*));
        }
        FieldStaticSetRefRaw(field, refObj);
        return;
    }
    if (!inBuffer) return;
    ex.il2cpp_field_static_set_value(field, const_cast<void*>(inBuffer));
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

bool Field::IsThreadStatic() const noexcept {
    if (!raw_ || !IsStatic() || IsLiteral()) return false;
    const size_t off = Offset();
    return off == static_cast<size_t>(-1) || off == static_cast<size_t>(0xFFFFFFFFu);
}

bool Field::HasFieldRva() const noexcept {
    return (Flags() & FieldAttr::HasFieldRVA) != 0;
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

    std::string result;
    result.reserve(32);
    auto appendPart = [&result](std::string_view part) {
        if (!result.empty()) result.push_back(' ');
        result.append(part);
    };

    const uint32_t attrs = Flags();
    const uint32_t access = attrs & FieldAttr::AccessMask;

    switch (access) {
        case FieldAttr::Private:
            appendPart("private");
            break;
        case FieldAttr::Public:
            appendPart("public");
            break;
        case FieldAttr::Family:
            appendPart("protected");
            break;
        case FieldAttr::Assembly:
        case FieldAttr::FamAndAssem:
            appendPart("internal");
            break;
        case FieldAttr::FamOrAssem:
            appendPart("protected internal");
            break;
        default:
            break;
    }

    if ((attrs & FieldAttr::Literal) != 0) {
        appendPart("const");
    } else {
        if ((attrs & FieldAttr::Static) != 0) {
            appendPart("static");
        }
        if ((attrs & FieldAttr::InitOnly) != 0) {
            appendPart("readonly");
        }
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
