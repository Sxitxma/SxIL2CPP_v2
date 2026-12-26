#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Object.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <cstdint>
#include <vector>

namespace Sx {

namespace {

// Stable IL2CPP ABI views (internal to .cpp only)
struct TypeView {
    const void* data;
    uint32_t    bits;
};

struct GenericInstView {
    uint32_t                 argc;
    const Il2CppType* const* argv;
};

struct GenericClassView {
    const void*            definition;
    const GenericInstView* classInst;
    const GenericInstView* methodInst;
    Il2CppClass*           cachedClass;
};

struct ArrayTypeView {
    const Il2CppType* elementType;
    uint8_t           rank;
};

constexpr int kMaxTypeDepth = 32;

// Strips trailing generic arity suffix (`1, `2, ..., `10, `17, etc.)
void StripGenericArity(std::string& name) {
    const size_t tick = name.rfind('`');
    if (tick == std::string::npos || tick + 1 >= name.size()) return;
    for (size_t i = tick + 1; i < name.size(); ++i) {
        if (name[i] < '0' || name[i] > '9') return;
    }
    name.resize(tick);
}

// Walks the full nested DeclaringType chain (outermost -> innermost), without namespace.
std::string BuildNestedClassName(Class cls) {
    if (!cls.Valid()) return {};

    std::vector<std::string_view> chain;
    chain.reserve(4);
    Class cur = cls;
    for (int depth = 0; depth < kMaxTypeDepth && cur.Valid(); ++depth) {
        const std::string_view n = cur.Name();
        if (!n.empty()) {
            chain.push_back(n);
        }
        Class decl = cur.DeclaringType();
        if (!decl.Valid() || decl == cur) break;
        cur = decl;
    }

    std::string out;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        if (!out.empty()) out.push_back('.');
        out.append(*it);
    }
    return out;
}

// Walks the full nested DeclaringType chain (outermost -> innermost), prefixed with outermost namespace.
std::string BuildNestedClassFullName(Class cls) {
    if (!cls.Valid()) return {};

    std::vector<std::string_view> chain;
    chain.reserve(4);
    Class cur = cls;
    Class outermost = cls;
    for (int depth = 0; depth < kMaxTypeDepth && cur.Valid(); ++depth) {
        outermost = cur;
        const std::string_view n = cur.Name();
        if (!n.empty()) {
            chain.push_back(n);
        }
        Class decl = cur.DeclaringType();
        if (!decl.Valid() || decl == cur) break;
        cur = decl;
    }

    std::string out;
    const std::string_view ns = outermost.Namespace();
    if (!ns.empty()) {
        out.append(ns);
        out.push_back('.');
    }
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        if (it != chain.rbegin()) out.push_back('.');
        out.append(*it);
    }
    return out;
}

std::string FormatFullNameImpl(Type type, int depth) {
    if (!type.Valid() || depth > kMaxTypeDepth) return {};

    const TypeEnum kind = type.Kind();
    const bool byRef = type.IsByRef();
    const auto* view = Platform::SafeMem::IsReadable(type.Raw(), sizeof(TypeView))
        ? reinterpret_cast<const TypeView*>(type.Raw())
        : nullptr;

    // Guard open generic type parameters before calling GetClass().
    if (kind == TypeEnum::Var || kind == TypeEnum::MVar) {
        std::string raw = type.RawName();
        if (raw.empty()) {
            raw = (kind == TypeEnum::Var) ? "T" : "M";
        }
        if (byRef && (raw.empty() || raw.back() != '&')) {
            raw.push_back('&');
        }
        return raw;
    }

    // Properly separate SZARRAY (single-dim, data = Il2CppType*) vs ARRAY (multi-dim, data = Il2CppArrayType*)
    if (kind == TypeEnum::SzArray) {
        std::string out = (view && view->data && Platform::SafeMem::IsReadable(view->data, sizeof(TypeView)))
            ? FormatFullNameImpl(Type(reinterpret_cast<const Il2CppType*>(view->data)), depth + 1) + "[]"
            : std::string("[]");
        if (byRef) out.push_back('&');
        return out;
    }

    if (kind == TypeEnum::Array) {
        std::string out;
        if (view && view->data && Platform::SafeMem::IsReadable(view->data, sizeof(ArrayTypeView))) {
            const auto* arr = reinterpret_cast<const ArrayTypeView*>(view->data);
            out = (arr->elementType && Platform::SafeMem::IsReadable(arr->elementType, sizeof(TypeView)))
                ? FormatFullNameImpl(Type(arr->elementType), depth + 1)
                : std::string{};
            const uint8_t rank = arr->rank > 0 ? arr->rank : 1;
            out.push_back('[');
            for (uint8_t i = 1; i < rank; ++i) {
                out.push_back(',');
            }
            out.push_back(']');
        } else {
            out = "[]";
        }
        if (byRef) out.push_back('&');
        return out;
    }

    if (kind == TypeEnum::Ptr) {
        std::string out = (view && view->data && Platform::SafeMem::IsReadable(view->data, sizeof(TypeView)))
            ? FormatFullNameImpl(Type(reinterpret_cast<const Il2CppType*>(view->data)), depth + 1) + "*"
            : std::string("void*");
        if (byRef) out.push_back('&');
        return out;
    }

    const Class cls = type.GetClass();
    std::string result = BuildNestedClassFullName(cls);

    if (kind != TypeEnum::GenericInst) {
        if (byRef) {
            result.push_back('&');
        }
        return result;
    }

    StripGenericArity(result);
    result.push_back('<');

    if (view && view->data && Platform::SafeMem::IsReadable(view->data, sizeof(GenericClassView))) {
        const auto* genClass = reinterpret_cast<const GenericClassView*>(view->data);
        const GenericInstView* inst = genClass ? genClass->classInst : nullptr;
        if (inst && Platform::SafeMem::IsReadable(inst, sizeof(GenericInstView)) &&
            inst->argv && inst->argc > 0 && inst->argc <= 64 &&
            Platform::SafeMem::IsReadable(inst->argv, inst->argc * sizeof(const Il2CppType*))) {
            for (uint32_t i = 0; i < inst->argc; ++i) {
                if (i > 0) result.append(", ");
                const Il2CppType* argRaw = inst->argv[i];
                if (argRaw && Platform::SafeMem::IsReadable(argRaw, sizeof(TypeView))) {
                    result.append(FormatFullNameImpl(Type(argRaw), depth + 1));
                } else {
                    result.append("UnknownType");
                }
            }
        }
    }

    result.push_back('>');
    if (byRef) {
        result.push_back('&');
    }
    return result;
}

std::string FormatPatternFullNameImpl(Type type, int depth) {
    if (!type.Valid() || depth > kMaxTypeDepth) return "nullptr";

    const TypeEnum kind = type.Kind();
    const bool byRef = type.IsByRef();
    const auto* view = Platform::SafeMem::IsReadable(type.Raw(), sizeof(TypeView))
        ? reinterpret_cast<const TypeView*>(type.Raw())
        : nullptr;

    // Guard open generic type parameters (Var/MVar) before calling GetClass()/IsEnum().
    if (kind == TypeEnum::Var || kind == TypeEnum::MVar) {
        return byRef ? std::string("nullptr&") : std::string("nullptr");
    }

    if (type.IsEnum()) {
        return byRef ? std::string("ENUM&") : std::string("ENUM");
    }

    if (kind == TypeEnum::SzArray) {
        std::string out = (view && view->data && Platform::SafeMem::IsReadable(view->data, sizeof(TypeView)))
            ? FormatPatternFullNameImpl(Type(reinterpret_cast<const Il2CppType*>(view->data)), depth + 1) + "[]"
            : std::string("nullptr[]");
        if (byRef) out.push_back('&');
        return out;
    }

    if (kind == TypeEnum::Array) {
        std::string out;
        if (view && view->data && Platform::SafeMem::IsReadable(view->data, sizeof(ArrayTypeView))) {
            const auto* arr = reinterpret_cast<const ArrayTypeView*>(view->data);
            out = (arr->elementType && Platform::SafeMem::IsReadable(arr->elementType, sizeof(TypeView)))
                ? FormatPatternFullNameImpl(Type(arr->elementType), depth + 1)
                : std::string("nullptr");
            const uint8_t rank = arr->rank > 0 ? arr->rank : 1;
            out.push_back('[');
            for (uint8_t i = 1; i < rank; ++i) {
                out.push_back(',');
            }
            out.push_back(']');
        } else {
            out = "nullptr[]";
        }
        if (byRef) out.push_back('&');
        return out;
    }

    if (kind == TypeEnum::Ptr) {
        std::string out = (view && view->data && Platform::SafeMem::IsReadable(view->data, sizeof(TypeView)))
            ? FormatPatternFullNameImpl(Type(reinterpret_cast<const Il2CppType*>(view->data)), depth + 1) + "*"
            : std::string("void*");
        if (byRef) out.push_back('&');
        return out;
    }

    std::string result = BuildNestedClassName(type.GetClass());

    if (kind != TypeEnum::GenericInst) {
        std::string out = (result.empty() || IsObfuscated(result))
            ? std::string("nullptr")
            : std::move(result);
        if (byRef) out.push_back('&');
        return out;
    }

    StripGenericArity(result);
    if (result.empty() || IsObfuscated(result)) {
        result = "nullptr";
    }

    result.push_back('<');

    if (view && view->data && Platform::SafeMem::IsReadable(view->data, sizeof(GenericClassView))) {
        const auto* genClass = reinterpret_cast<const GenericClassView*>(view->data);
        const GenericInstView* inst = genClass ? genClass->classInst : nullptr;
        if (inst && Platform::SafeMem::IsReadable(inst, sizeof(GenericInstView)) &&
            inst->argv && inst->argc > 0 && inst->argc <= 64 &&
            Platform::SafeMem::IsReadable(inst->argv, inst->argc * sizeof(const Il2CppType*))) {
            for (uint32_t i = 0; i < inst->argc; ++i) {
                if (i > 0) result.append(", ");
                const Il2CppType* argRaw = inst->argv[i];
                if (argRaw && Platform::SafeMem::IsReadable(argRaw, sizeof(TypeView))) {
                    std::string argName = FormatPatternFullNameImpl(Type(argRaw), depth + 1);
                    if (IsObfuscated(argName)) {
                        argName = "nullptr";
                    }
                    result.append(argName);
                } else {
                    result.append("nullptr");
                }
            }
        }
    }

    result.push_back('>');
    if (byRef) {
        result.push_back('&');
    }
    return result;
}

} // namespace

bool IsObfuscated(std::string_view sv) noexcept {
    if (sv.empty()) return false;
    for (char ch : sv) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20u || c >= 0x7Fu) {
            return true;
        }
    }
    return false;
}

std::string PatternFormat(std::string_view sv) {
    if (IsObfuscated(sv)) {
        return "nullptr";
    }
    return std::string(sv);
}

bool Type::Equals(Type other) const noexcept {
    if (raw_ == other.raw_) return true;
    if (!raw_ || !other.raw_) return false;
    const Exports& ex = GetExports();
    if (ex.il2cpp_type_equals) {
        return ex.il2cpp_type_equals(raw_, other.raw_);
    }
    return false;
}

TypeEnum Type::Kind() const noexcept {
    if (!raw_) return TypeEnum::End;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_type_get_type) return TypeEnum::End;
    return static_cast<TypeEnum>(ex.il2cpp_type_get_type(raw_) & 0xFF);
}

bool Type::IsVoid() const noexcept     { return Kind() == TypeEnum::Void; }
bool Type::IsBoolean() const noexcept  { return Kind() == TypeEnum::Boolean; }
bool Type::IsChar() const noexcept     { return Kind() == TypeEnum::Char; }
bool Type::IsInt() const noexcept      { return Kind() == TypeEnum::I4; }
bool Type::IsFloat() const noexcept    { return Kind() == TypeEnum::R4; }
bool Type::IsDouble() const noexcept   { return Kind() == TypeEnum::R8; }
bool Type::IsString() const noexcept   { return Kind() == TypeEnum::String; }
bool Type::IsObject() const noexcept   { return Kind() == TypeEnum::Object; }
bool Type::IsSzArray() const noexcept  { return Kind() == TypeEnum::SzArray; }
bool Type::IsMultiDimArray() const noexcept { return Kind() == TypeEnum::Array; }
bool Type::IsArray() const noexcept    { const TypeEnum k = Kind(); return k == TypeEnum::SzArray || k == TypeEnum::Array; }
bool Type::IsGenericInst() const noexcept { return Kind() == TypeEnum::GenericInst; }
bool Type::IsClass() const noexcept    { return Kind() == TypeEnum::Class; }

bool Type::IsGeneric() const noexcept {
    const Class cls = GetClass();
    return cls.Valid() && cls.IsGeneric();
}

bool Type::IsByRef() const noexcept {
    if (!raw_) return false;
    const Exports& ex = GetExports();
    return ex.il2cpp_type_is_byref ? ex.il2cpp_type_is_byref(raw_) : false;
}

bool Type::IsPointer() const noexcept {
    if (!raw_) return false;
    const Exports& ex = GetExports();
    if (ex.il2cpp_type_is_pointer_type) {
        return ex.il2cpp_type_is_pointer_type(raw_);
    }
    return Kind() == TypeEnum::Ptr;
}

bool Type::IsStatic() const noexcept {
    if (!raw_) return false;
    const Exports& ex = GetExports();
    return ex.il2cpp_type_is_static ? ex.il2cpp_type_is_static(raw_) : false;
}

bool Type::IsValueType() const noexcept {
    const Class cls = GetClass();
    return cls.Valid() && cls.IsValueType();
}

bool Type::IsEnum() const noexcept {
    const Class cls = GetClass();
    return cls.Valid() && cls.IsEnum();
}

Sx::Class Type::GetClass() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_class_from_type) return {};
    return Sx::Class(ex.il2cpp_class_from_type(raw_));
}

Sx::Object Type::ReflectionObject() const noexcept {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_type_get_object) return {};
    return Sx::Object(ex.il2cpp_type_get_object(raw_));
}

std::string Type::Name() const {
    if (!raw_) return {};
    const TypeEnum kind = Kind();
    if (kind == TypeEnum::Var || kind == TypeEnum::MVar) {
        return RawName();
    }
    return BuildNestedClassName(GetClass());
}

std::string Type::FullName() const {
    return FormatFullNameImpl(*this, 0);
}

std::string Type::PatternFullName() const {
    return FormatPatternFullNameImpl(*this, 0);
}

std::string Type::RawName() const {
    if (!raw_) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_type_get_name) return {};
    char* str = ex.il2cpp_type_get_name(raw_);
    if (!str) return {};
    std::string out(str);
    if (ex.il2cpp_free) {
        ex.il2cpp_free(str);
    }
    return out;
}

} // namespace Sx
