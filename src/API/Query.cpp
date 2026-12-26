#include "../../include/SxIL2CPP/API/Query.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Field.hpp"
#include "../../include/SxIL2CPP/API/Image.hpp"
#include "../../include/SxIL2CPP/API/MetadataIndex.hpp"
#include "../../include/SxIL2CPP/API/Method.hpp"
#include "../../include/SxIL2CPP/API/NameClassifier.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <span>

namespace Sx {

namespace Detail {

template <typename T>
QueryBox<T>::QueryBox(T value)
    : ptr_(new T(std::move(value))) {}

template <typename T>
QueryBox<T>::QueryBox(const QueryBox& other)
    : ptr_(other.ptr_ ? new T(*other.ptr_) : nullptr) {}

template <typename T>
QueryBox<T>& QueryBox<T>::operator=(const QueryBox& other) {
    if (this != &other) {
        T* copy = other.ptr_ ? new T(*other.ptr_) : nullptr;
        delete ptr_;
        ptr_ = copy;
    }
    return *this;
}

template <typename T>
QueryBox<T>& QueryBox<T>::operator=(QueryBox&& other) noexcept {
    if (this != &other) {
        delete ptr_;
        ptr_       = other.ptr_;
        other.ptr_ = nullptr;
    }
    return *this;
}

template <typename T>
QueryBox<T>::~QueryBox() noexcept {
    delete ptr_;
    ptr_ = nullptr;
}

template <typename T>
void QueryBox<T>::Reset() noexcept {
    delete ptr_;
    ptr_ = nullptr;
}

template class QueryBox<FieldQuery>;
template class QueryBox<ClassQuery>;

} // namespace Detail

namespace {

// Stable internal ABI views matching Type.cpp (strictly .cpp-local)
struct QueryTypeView {
    const void* data;
    uint32_t    bits;
};

struct QueryGenericInstView {
    uint32_t                 argc;
    const Il2CppType* const* argv;
};

struct QueryGenericClassView {
    const void*                 definition;
    const QueryGenericInstView* classInst;
    const QueryGenericInstView* methodInst;
    Il2CppClass*                cachedClass;
};

struct QueryArrayTypeView {
    const Il2CppType* elementType;
    uint8_t           rank;
};

constexpr int kMaxRefDepth = 8;

[[nodiscard]] bool IsSemanticObfTagSpec(std::string_view spec) noexcept {
    return spec == "OBF_ENUM" ||
           spec == "OBF_DELEGATE" ||
           spec == "OBF_IFACE" ||
           spec == "OBF_STRUCT" ||
           spec == "OBF_CLASS";
}

[[nodiscard]] bool MatchesQualifiedView(std::string_view ns,
                                        std::string_view name,
                                        std::string_view spec) noexcept {
    if (name == spec) return true;
    if (ns.empty()) return false;
    if (spec.size() != ns.size() + 1u + name.size()) return false;
    return spec[ns.size()] == '.' &&
           spec.substr(0, ns.size()) == ns &&
           spec.substr(ns.size() + 1u) == name;
}

[[nodiscard]] bool SpecCouldMatchPatternOnly(std::string_view spec) noexcept {
    return spec.find("nullptr") != std::string_view::npos ||
           spec.find("ENUM") != std::string_view::npos ||
           spec.find('<') != std::string_view::npos ||
           spec.find('[') != std::string_view::npos ||
           spec.find('&') != std::string_view::npos;
}

[[nodiscard]] bool MatchesTypeSpec(Type type, std::string_view spec) {
    if (spec == "*") return true;
    if (!type.Valid()) return false;

    const TypeEnum kind = type.Kind();
    if (IsSemanticObfTagSpec(spec)) {
        if (kind == TypeEnum::Var || kind == TypeEnum::MVar) return false;
        const Class cls = type.GetClass();
        return cls.Valid() && NameClassifier::SemanticObfTag(cls) == spec;
    }

    // Zero-allocation fast path for >90% of types (non-ByRef, non-nested, non-generic, non-array, non-ptr)
    if (!type.IsByRef() &&
        kind != TypeEnum::Var && kind != TypeEnum::MVar &&
        kind != TypeEnum::SzArray && kind != TypeEnum::Array &&
        kind != TypeEnum::Ptr && kind != TypeEnum::GenericInst) {
        const Class cls = type.GetClass();
        if (cls.Valid() && !cls.DeclaringType().Valid()) {
            const std::string_view nm = cls.Name();
            const std::string_view ns = cls.Namespace();
            if (MatchesQualifiedView(ns, nm, spec)) {
                return true;
            }
            if (cls.IsEnum()) {
                return spec == "ENUM";
            }
            if (nm.empty() || IsObfuscated(nm)) {
                return spec == "nullptr";
            }
            return false;
        }
    }

    if (type.FullName() == spec) return true;
    if (type.Name() == spec) return true;
    if (SpecCouldMatchPatternOnly(spec) && type.PatternFullName() == spec) return true;

    if (kind != TypeEnum::Var && kind != TypeEnum::MVar) {
        const Class cls = type.GetClass();
        if (cls.Valid()) {
            if (cls.Name() == spec || cls.FullName() == spec) return true;
        }
    }
    return false;
}

[[nodiscard]] bool MatchesClassNameSpec(Class cls, std::string_view spec) {
    if (spec == "*") return true;
    if (!cls.Valid()) return false;
    if (IsSemanticObfTagSpec(spec)) {
        return NameClassifier::SemanticObfTag(cls) == spec;
    }
    return cls.Name() == spec || cls.FullName() == spec;
}

[[nodiscard]] std::string_view TrimAscii(std::string_view sv) noexcept {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t')) sv.remove_prefix(1u);
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t')) sv.remove_suffix(1u);
    return sv;
}

[[nodiscard]] bool MatchesFormattedTypeName(std::string_view formatted, std::string_view spec) noexcept {
    if (spec == "*") return true;
    formatted = TrimAscii(formatted);
    if (formatted.empty()) return false;
    if (formatted == spec) return true;

    // Also match unqualified name after the last '.' outside '<...>'
    int depth = 0;
    size_t lastDot = std::string_view::npos;
    for (size_t i = 0; i < formatted.size(); ++i) {
        const char c = formatted[i];
        if (c == '<') {
            ++depth;
        } else if (c == '>' && depth > 0) {
            --depth;
        } else if (c == '.' && depth == 0) {
            lastDot = i;
        }
    }
    if (lastDot != std::string_view::npos && lastDot + 1u < formatted.size()) {
        if (formatted.substr(lastDot + 1u) == spec) return true;
    }
    return false;
}

[[nodiscard]] bool ExtractFormattedGenericArg(std::string_view typeName,
                                              size_t argIndex,
                                              std::string_view& outArg) noexcept {
    const size_t open = typeName.find('<');
    if (open == std::string_view::npos) return false;
    const size_t close = typeName.rfind('>');
    if (close == std::string_view::npos || close <= open + 1u) return false;

    const std::string_view inner = typeName.substr(open + 1u, close - open - 1u);
    size_t curArg = 0;
    size_t start  = 0;
    int    depth  = 0;

    for (size_t i = 0; i <= inner.size(); ++i) {
        if (i < inner.size()) {
            const char c = inner[i];
            if (c == '<' || c == '[') {
                ++depth;
                continue;
            }
            if ((c == '>' || c == ']') && depth > 0) {
                --depth;
                continue;
            }
            if (c != ',' || depth != 0) {
                continue;
            }
        }
        if (curArg == argIndex) {
            outArg = TrimAscii(inner.substr(start, i - start));
            return !outArg.empty();
        }
        ++curArg;
        start = i + 1u;
    }
    return false;
}

[[nodiscard]] bool MatchesGenericArgSpec(Type type, size_t argIndex, std::string_view spec) {
    if (!type.Valid()) return false;

    const TypeEnum kind = type.Kind();
    if (kind == TypeEnum::GenericInst) {
        const auto* view = reinterpret_cast<const QueryTypeView*>(type.Raw());
        if (view && view->data && Platform::SafeMem::IsReadable(view->data, sizeof(QueryGenericClassView))) {
            const auto* genClass = reinterpret_cast<const QueryGenericClassView*>(view->data);
            const QueryGenericInstView* inst = genClass->classInst;
            if (inst && Platform::SafeMem::IsReadable(inst, sizeof(QueryGenericInstView))) {
                if (inst->argv && argIndex < inst->argc && inst->argc <= 64u &&
                    Platform::SafeMem::IsReadable(inst->argv, inst->argc * sizeof(const Il2CppType*))) {
                    const Il2CppType* argRaw = inst->argv[argIndex];
                    return argRaw && MatchesTypeSpec(Type(argRaw), spec);
                }
            }
        }
    }

    // Fallback for inflated types exposing `<Arg0, Arg1>` via RawName() or FullName()
    std::string_view extracted;
    const std::string rawName = type.RawName();
    if (ExtractFormattedGenericArg(rawName, argIndex, extracted)) {
        return MatchesFormattedTypeName(extracted, spec);
    }
    const std::string fullName = type.FullName();
    if (ExtractFormattedGenericArg(fullName, argIndex, extracted)) {
        return MatchesFormattedTypeName(extracted, spec);
    }
    return false;
}

void CollectReferencedClasses(Type type, std::vector<Il2CppClass*>& outClasses, int depth) {
    if (!type.Valid() || depth > kMaxRefDepth) return;
    const TypeEnum kind = type.Kind();
    if (kind == TypeEnum::Var || kind == TypeEnum::MVar) return;

    const auto* view = reinterpret_cast<const QueryTypeView*>(type.Raw());

    if (kind == TypeEnum::SzArray || kind == TypeEnum::Ptr) {
        if (view && view->data && Platform::SafeMem::IsReadable(view->data, sizeof(QueryTypeView))) {
            CollectReferencedClasses(Type(reinterpret_cast<const Il2CppType*>(view->data)), outClasses, depth + 1);
        }
        const Class cls = type.GetClass();
        if (cls.Valid()) {
            outClasses.push_back(cls.Raw());
            const Class elem = cls.ElementClass();
            if (elem.Valid() && elem != cls) {
                outClasses.push_back(elem.Raw());
            }
        }
        return;
    }

    if (kind == TypeEnum::Array) {
        if (view && view->data && Platform::SafeMem::IsReadable(view->data, sizeof(QueryArrayTypeView))) {
            const auto* arr = reinterpret_cast<const QueryArrayTypeView*>(view->data);
            if (arr->elementType) {
                CollectReferencedClasses(Type(arr->elementType), outClasses, depth + 1);
            }
        }
        const Class cls = type.GetClass();
        if (cls.Valid()) {
            const Class elem = cls.ElementClass();
            if (elem.Valid() && elem != cls) {
                outClasses.push_back(elem.Raw());
            }
        }
        return;
    }

    const Class cls = type.GetClass();
    if (cls.Valid()) {
        outClasses.push_back(cls.Raw());
    }

    if (kind == TypeEnum::GenericInst && view && view->data &&
        Platform::SafeMem::IsReadable(view->data, sizeof(QueryGenericClassView))) {
        const auto* genClass = reinterpret_cast<const QueryGenericClassView*>(view->data);
        const QueryGenericInstView* inst = genClass->classInst;
        if (inst && Platform::SafeMem::IsReadable(inst, sizeof(QueryGenericInstView))) {
            if (inst->argv && inst->argc > 0u && inst->argc <= 32u &&
                Platform::SafeMem::IsReadable(inst->argv, inst->argc * sizeof(const Il2CppType*))) {
                for (uint32_t i = 0; i < inst->argc; ++i) {
                    if (inst->argv[i]) {
                        CollectReferencedClasses(Type(inst->argv[i]), outClasses, depth + 1);
                    }
                }
            }
        }
    }
}

[[nodiscard]] bool ClassFieldReferencesRaw(Class owner, Il2CppClass* targetRaw) {
    if (!owner.Valid() || !targetRaw) return false;
    const bool isEnumOwner = owner.IsEnum();
    std::vector<Il2CppClass*> refs;
    refs.reserve(8u);
    for (FieldInfo* rawField : owner.FieldsSpan()) {
        const Field f(rawField);
        if (isEnumOwner && f.IsLiteral()) continue;
        refs.clear();
        CollectReferencedClasses(f.GetType(), refs, 0);
        for (Il2CppClass* r : refs) {
            if (r == targetRaw) return true;
        }
    }
    return false;
}

[[nodiscard]] TypeEnum ResolveEnumBaseKind(Class enumClass) noexcept {
    const Exports& ex = GetExports();
    if (enumClass.Valid() && ex.il2cpp_class_enum_basetype) {
        if (const Il2CppType* baseType = ex.il2cpp_class_enum_basetype(enumClass.Raw())) {
            return Type(baseType).Kind();
        }
    }
    return TypeEnum::I4;
}

[[nodiscard]] bool IsSafeQueryEnumField(const Exports& ex, FieldInfo* field) noexcept {
    if (!field) return false;
    if (ex.il2cpp_field_get_flags) {
        const uint32_t flags = static_cast<uint32_t>(ex.il2cpp_field_get_flags(field));
        if ((flags & FieldAttr::Static) == 0u) return false;
    }
    if (ex.il2cpp_field_get_type && ex.il2cpp_type_get_type) {
        if (const Il2CppType* ft = ex.il2cpp_field_get_type(field)) {
            const TypeEnum k = static_cast<TypeEnum>(ex.il2cpp_type_get_type(ft) & 0xFF);
            switch (k) {
                case TypeEnum::I1:
                case TypeEnum::U1:
                case TypeEnum::Boolean:
                case TypeEnum::I2:
                case TypeEnum::U2:
                case TypeEnum::Char:
                case TypeEnum::I4:
                case TypeEnum::U4:
                case TypeEnum::I8:
                case TypeEnum::U8:
                case TypeEnum::Enum:
                    return true;
                case TypeEnum::ValueType:
                    if (ex.il2cpp_class_from_type) {
                        if (Il2CppClass* cls = ex.il2cpp_class_from_type(ft)) {
                            if (ex.il2cpp_class_is_enum && ex.il2cpp_class_is_enum(cls)) {
                                if (ex.il2cpp_class_value_size) {
                                    uint32_t align = 0u;
                                    const int32_t sz = ex.il2cpp_class_value_size(cls, &align);
                                    return sz > 0 && sz <= 8;
                                }
                                return true;
                            }
                        }
                    }
                    return false;
                default:
                    return false;
            }
        }
    }
    return true;
}

[[nodiscard]] int64_t ReadEnumFieldValue(FieldInfo* field, TypeEnum baseKind) noexcept {
    const Exports& ex = GetExports();
    if (!field || !ex.il2cpp_field_static_get_value || !IsSafeQueryEnumField(ex, field)) return 0;

    uint8_t buf[16]{};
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

// Exact O(k * n) DP subsequence match allowing at most maxGap non-matching fields between steps.
[[nodiscard]] bool MatchesFieldSubsequence(std::span<FieldInfo* const> rawFields,
                                           const std::vector<std::string>& orderedTypes,
                                           size_t maxGap) {
    const size_t k = orderedTypes.size();
    if (k == 0u) return true;
    const size_t n = rawFields.size();
    if (n < k) return false;

    std::vector<Type> fieldTypes;
    fieldTypes.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        fieldTypes.push_back(Field(rawFields[i]).GetType());
    }

    std::vector<uint8_t> prev(n, 0u);
    std::vector<uint8_t> curr(n, 0u);

    bool anyPrev = false;
    for (size_t i = 0; i < n; ++i) {
        if (MatchesTypeSpec(fieldTypes[i], orderedTypes[0])) {
            prev[i] = 1u;
            anyPrev = true;
        }
    }
    if (!anyPrev) return false;

    constexpr size_t kNoIdx = (std::numeric_limits<size_t>::max)();
    for (size_t step = 1u; step < k; ++step) {
        std::fill(curr.begin(), curr.end(), uint8_t{0});
        size_t lastReachable = kNoIdx;
        bool   anyCurr       = false;

        for (size_t i = 0; i < n; ++i) {
            if (lastReachable != kNoIdx && (i - lastReachable - 1u) <= maxGap) {
                if (MatchesTypeSpec(fieldTypes[i], orderedTypes[step])) {
                    curr[i] = 1u;
                    anyCurr = true;
                }
            }
            if (prev[i] != 0u) {
                lastReachable = i;
            }
        }
        if (!anyCurr) return false;
        prev.swap(curr);
    }

    return true;
}

} // namespace

// =============================================================================
// FieldQuery
// =============================================================================

FieldQuery& FieldQuery::Name(std::string_view name) {
    name_ = std::string(name);
    return *this;
}

FieldQuery& FieldQuery::Type(std::string_view typeName) {
    type_ = std::string(typeName);
    return *this;
}

FieldQuery& FieldQuery::TypeClass(Class cls) {
    typeClass_ = cls.Raw();
    return *this;
}

FieldQuery& FieldQuery::TypeMatches(ClassQuery query) {
    typeQuery_ = Detail::QueryBox<ClassQuery>(std::move(query));
    return *this;
}

FieldQuery& FieldQuery::GenericArg(size_t argIndex, std::string_view typeName) {
    genericArgs_.emplace_back(argIndex, std::string(typeName));
    return *this;
}

FieldQuery& FieldQuery::IsStatic(bool value) {
    isStatic_ = value;
    return *this;
}

FieldQuery& FieldQuery::Offset(size_t offset) {
    offset_ = offset;
    return *this;
}

FieldQuery& FieldQuery::Access(std::string_view access) {
    access_ = std::string(access);
    return *this;
}

FieldQuery& FieldQuery::Pattern(std::string_view pattern) {
    pattern_ = std::string(pattern);
    return *this;
}

FieldQuery& FieldQuery::PatternContains(std::string_view fragment) {
    patternContains_ = std::string(fragment);
    return *this;
}

FieldQuery& FieldQuery::Between(FieldQuery anchorBefore, FieldQuery anchorAfter) {
    anchorBefore_ = Detail::QueryBox<FieldQuery>(std::move(anchorBefore));
    anchorAfter_  = Detail::QueryBox<FieldQuery>(std::move(anchorAfter));
    return *this;
}

FieldQuery& FieldQuery::Nth(size_t index) {
    nth_ = index;
    return *this;
}

FieldQuery& FieldQuery::Unique(bool value) {
    unique_ = value;
    return *this;
}

bool FieldQuery::MatchesBase(Field field) const {
    if (!field.Valid()) return false;

    if (name_.has_value() && *name_ != "*" && field.Name() != *name_) {
        return false;
    }
    if (isStatic_.has_value() && field.IsStatic() != *isStatic_) {
        return false;
    }
    if (offset_.has_value() && field.Offset() != *offset_) {
        return false;
    }
    if (access_.has_value() && *access_ != "*" && field.AccessName() != *access_) {
        return false;
    }

    const bool needType = type_.has_value() || typeClass_.has_value() ||
                          typeQuery_.HasValue() || !genericArgs_.empty();
    if (needType) {
        const Sx::Type ft = field.GetType();
        if (type_.has_value() && !MatchesTypeSpec(ft, *type_)) {
            return false;
        }
        if (typeClass_.has_value()) {
            if (!*typeClass_ || !ft.Valid()) return false;
            const TypeEnum k = ft.Kind();
            if (k == TypeEnum::Var || k == TypeEnum::MVar) return false;
            if (ft.GetClass().Raw() != *typeClass_) return false;
        }
        if (typeQuery_.HasValue()) {
            if (!ft.Valid()) return false;
            const TypeEnum k = ft.Kind();
            if (k == TypeEnum::Var || k == TypeEnum::MVar) return false;
            const Class fc = ft.GetClass();
            if (!fc.Valid() || !typeQuery_->Matches(fc)) return false;
        }
        for (const auto& [argIdx, argSpec] : genericArgs_) {
            if (!MatchesGenericArgSpec(ft, argIdx, argSpec)) {
                return false;
            }
        }
    }

    if (pattern_.has_value() && field.Pattern() != *pattern_) {
        return false;
    }
    if (patternContains_.has_value() && field.Pattern().find(*patternContains_) == std::string::npos) {
        return false;
    }
    return true;
}

std::vector<FieldInfo*> FieldQuery::EvaluateRaw(Class cls) const {
    std::vector<FieldInfo*> result;
    if (!cls.Valid()) return result;

    const auto rawFields = cls.FieldsSpan();
    if (rawFields.empty()) return result;

    size_t startIdx = 0;
    size_t endIdx   = rawFields.size();

    if (anchorBefore_.HasValue() && anchorAfter_.HasValue()) {
        constexpr size_t kNoIdx = (std::numeric_limits<size_t>::max)();
        size_t beforeIdx = kNoIdx;
        for (size_t i = 0; i < rawFields.size(); ++i) {
            if (anchorBefore_->Matches(Field(rawFields[i]))) {
                beforeIdx = i;
                break;
            }
        }
        if (beforeIdx == kNoIdx) return result;

        size_t afterIdx = kNoIdx;
        for (size_t j = beforeIdx + 1u; j < rawFields.size(); ++j) {
            if (anchorAfter_->Matches(Field(rawFields[j]))) {
                afterIdx = j;
                break;
            }
        }
        if (afterIdx == kNoIdx || beforeIdx + 1u >= afterIdx) {
            return result;
        }
        startIdx = beforeIdx + 1u;
        endIdx   = afterIdx;
    }

    for (size_t i = startIdx; i < endIdx; ++i) {
        if (MatchesBase(Field(rawFields[i]))) {
            result.push_back(rawFields[i]);
        }
    }

    if (unique_ && result.size() != 1u) {
        result.clear();
        return result;
    }

    if (nth_.has_value()) {
        if (*nth_ < result.size()) {
            FieldInfo* chosen = result[*nth_];
            result.clear();
            result.push_back(chosen);
        } else {
            result.clear();
        }
    }

    return result;
}

bool FieldQuery::Matches(Field field) const {
    if (!field.Valid()) return false;
    if (!MatchesBase(field)) return false;

    if (!anchorBefore_.HasValue() && !anchorAfter_.HasValue() && !nth_.has_value() && !unique_) {
        return true;
    }

    const Class owner = field.Parent();
    if (!owner.Valid()) return false;

    const std::vector<FieldInfo*> candidates = EvaluateRaw(owner);
    for (FieldInfo* cand : candidates) {
        if (cand == field.Raw()) {
            return true;
        }
    }
    return false;
}

Field FieldQuery::Find(Class cls) const {
    const std::vector<FieldInfo*> matches = EvaluateRaw(cls);
    return matches.empty() ? Field{} : Field(matches[0]);
}

std::vector<Field> FieldQuery::FindAll(Class cls) const {
    const std::vector<FieldInfo*> matches = EvaluateRaw(cls);
    std::vector<Field> out;
    out.reserve(matches.size());
    for (FieldInfo* f : matches) {
        out.emplace_back(f);
    }
    return out;
}

// =============================================================================
// MethodQuery
// =============================================================================

MethodQuery& MethodQuery::Name(std::string_view name) {
    name_ = std::string(name);
    return *this;
}

MethodQuery& MethodQuery::Returns(std::string_view returnType) {
    returns_ = std::string(returnType);
    return *this;
}

MethodQuery& MethodQuery::ReturnsClass(Class cls) {
    returnsClass_ = cls.Raw();
    return *this;
}

MethodQuery& MethodQuery::Params(std::initializer_list<std::string_view> paramTypes) {
    std::vector<std::string> vec;
    vec.reserve(paramTypes.size());
    for (std::string_view sv : paramTypes) {
        vec.emplace_back(sv);
    }
    params_ = std::move(vec);
    return *this;
}

MethodQuery& MethodQuery::Params(std::vector<std::string> paramTypes) {
    params_ = std::move(paramTypes);
    return *this;
}

MethodQuery& MethodQuery::ParamCount(uint32_t count) {
    paramCount_ = count;
    return *this;
}

MethodQuery& MethodQuery::ParamCountRange(int32_t minArgs, int32_t maxArgs) {
    minParamCount_ = minArgs;
    maxParamCount_ = maxArgs;
    return *this;
}

MethodQuery& MethodQuery::ContainsParamType(std::string_view typeName) {
    containsParamTypes_.emplace_back(typeName);
    return *this;
}

MethodQuery& MethodQuery::IsStatic(bool value) {
    isStatic_ = value;
    return *this;
}

MethodQuery& MethodQuery::IsVirtual(bool value) {
    isVirtual_ = value;
    return *this;
}

MethodQuery& MethodQuery::Access(std::string_view access) {
    access_ = std::string(access);
    return *this;
}

MethodQuery& MethodQuery::Pattern(std::string_view pattern) {
    pattern_ = std::string(pattern);
    return *this;
}

MethodQuery& MethodQuery::PatternContains(std::string_view fragment) {
    patternContains_ = std::string(fragment);
    return *this;
}

MethodQuery& MethodQuery::Nth(size_t index) {
    nth_ = index;
    return *this;
}

MethodQuery& MethodQuery::Unique(bool value) {
    unique_ = value;
    return *this;
}

bool MethodQuery::MatchesBase(Method method) const {
    if (!method.Valid()) return false;

    if (name_.has_value() && *name_ != "*" && method.Name() != *name_) {
        return false;
    }
    if (isStatic_.has_value() && method.IsStatic() != *isStatic_) {
        return false;
    }
    if (isVirtual_.has_value() && method.IsVirtual() != *isVirtual_) {
        return false;
    }

    const uint32_t argc = method.ParamCount();
    if (paramCount_.has_value() && argc != *paramCount_) {
        return false;
    }
    if (minParamCount_.has_value() && maxParamCount_.has_value()) {
        const int32_t minA = *minParamCount_ < 0 ? 0 : *minParamCount_;
        const int32_t maxA = *maxParamCount_;
        if (static_cast<int32_t>(argc) < minA) return false;
        if (maxA >= 0 && static_cast<int32_t>(argc) > maxA) return false;
    }

    if (params_.has_value()) {
        const auto& expected = *params_;
        if (argc != static_cast<uint32_t>(expected.size())) {
            return false;
        }
        for (uint32_t i = 0; i < static_cast<uint32_t>(expected.size()); ++i) {
            if (!MatchesTypeSpec(method.ParamType(i), expected[i])) {
                return false;
            }
        }
    }

    if (!containsParamTypes_.empty()) {
        for (const std::string& reqParam : containsParamTypes_) {
            bool found = false;
            for (uint32_t i = 0; i < argc; ++i) {
                if (MatchesTypeSpec(method.ParamType(i), reqParam)) {
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
    }

    if (access_.has_value() && *access_ != "*" && method.AccessName() != *access_) {
        return false;
    }
    if (returns_.has_value() && !MatchesTypeSpec(method.ReturnType(), *returns_)) {
        return false;
    }
    if (returnsClass_.has_value()) {
        if (!*returnsClass_) return false;
        const Type rt = method.ReturnType();
        if (!rt.Valid()) return false;
        const TypeEnum k = rt.Kind();
        if (k == TypeEnum::Var || k == TypeEnum::MVar) return false;
        if (rt.GetClass().Raw() != *returnsClass_) return false;
    }
    if (pattern_.has_value() && method.Pattern() != *pattern_) {
        return false;
    }
    if (patternContains_.has_value() && method.Pattern().find(*patternContains_) == std::string::npos) {
        return false;
    }
    return true;
}

std::vector<const MethodInfo*> MethodQuery::EvaluateRaw(Class cls) const {
    std::vector<const MethodInfo*> result;
    if (!cls.Valid()) return result;

    const auto rawMethods = cls.MethodsSpan();
    for (const MethodInfo* rawMethod : rawMethods) {
        if (MatchesBase(Method(rawMethod))) {
            result.push_back(rawMethod);
        }
    }

    if (unique_ && result.size() != 1u) {
        result.clear();
        return result;
    }

    if (nth_.has_value()) {
        if (*nth_ < result.size()) {
            const MethodInfo* chosen = result[*nth_];
            result.clear();
            result.push_back(chosen);
        } else {
            result.clear();
        }
    }

    return result;
}

bool MethodQuery::Matches(Method method) const {
    if (!method.Valid()) return false;
    if (!MatchesBase(method)) return false;

    if (!nth_.has_value() && !unique_) {
        return true;
    }

    const Class owner = method.DeclaringClass();
    if (!owner.Valid()) return false;

    const std::vector<const MethodInfo*> candidates = EvaluateRaw(owner);
    for (const MethodInfo* cand : candidates) {
        if (cand == method.Raw()) {
            return true;
        }
    }
    return false;
}

Method MethodQuery::Find(Class cls) const {
    const std::vector<const MethodInfo*> matches = EvaluateRaw(cls);
    return matches.empty() ? Method{} : Method(matches[0]);
}

std::vector<Method> MethodQuery::FindAll(Class cls) const {
    const std::vector<const MethodInfo*> matches = EvaluateRaw(cls);
    std::vector<Method> out;
    out.reserve(matches.size());
    for (const MethodInfo* m : matches) {
        out.emplace_back(m);
    }
    return out;
}

// =============================================================================
// ClassQuery
// =============================================================================

ClassQuery& ClassQuery::Namespace(std::string_view ns) {
    namespace_ = std::string(ns);
    return *this;
}

ClassQuery& ClassQuery::Name(std::string_view name) {
    name_ = std::string(name);
    return *this;
}

ClassQuery& ClassQuery::Inherits(std::string_view baseClassName) {
    inheritsNames_.emplace_back(baseClassName);
    return *this;
}

ClassQuery& ClassQuery::Inherits(Class baseClass) {
    if (baseClass.Valid()) {
        inheritsClasses_.push_back(baseClass.Raw());
    }
    return *this;
}

ClassQuery& ClassQuery::Implements(std::string_view interfaceName) {
    implementsNames_.emplace_back(interfaceName);
    return *this;
}

ClassQuery& ClassQuery::Implements(Class iface) {
    if (iface.Valid()) {
        implementsClasses_.push_back(iface.Raw());
    }
    return *this;
}

ClassQuery& ClassQuery::HasFieldType(std::string_view typeName) {
    requiredFieldTypes_.emplace_back(typeName);
    return *this;
}

ClassQuery& ClassQuery::HasField(FieldQuery query) {
    requiredFields_.push_back(std::move(query));
    return *this;
}

ClassQuery& ClassQuery::HasFieldCount(size_t count) {
    fieldCount_ = count;
    return *this;
}

ClassQuery& ClassQuery::FieldCountRange(size_t minCount, size_t maxCount) {
    minFieldCount_ = minCount;
    maxFieldCount_ = maxCount;
    return *this;
}

ClassQuery& ClassQuery::HasFieldMultiset(std::initializer_list<std::pair<std::string_view, size_t>> requiredCounts) {
    for (const auto& [typeName, count] : requiredCounts) {
        bool merged = false;
        for (auto& existing : requiredFieldMultiset_) {
            if (existing.first == typeName) {
                existing.second += count;
                merged = true;
                break;
            }
        }
        if (!merged) {
            requiredFieldMultiset_.emplace_back(std::string(typeName), count);
        }
    }
    return *this;
}

ClassQuery& ClassQuery::HasFieldMultiset(std::vector<std::pair<std::string, size_t>> requiredCounts) {
    for (auto& [typeName, count] : requiredCounts) {
        bool merged = false;
        for (auto& existing : requiredFieldMultiset_) {
            if (existing.first == typeName) {
                existing.second += count;
                merged = true;
                break;
            }
        }
        if (!merged) {
            requiredFieldMultiset_.emplace_back(std::move(typeName), count);
        }
    }
    return *this;
}

ClassQuery& ClassQuery::HasFieldSubsequence(std::initializer_list<std::string_view> orderedTypes, size_t maxGap) {
    FieldSubsequenceSpec spec;
    spec.maxGap = maxGap;
    spec.orderedTypes.reserve(orderedTypes.size());
    for (std::string_view sv : orderedTypes) {
        spec.orderedTypes.emplace_back(sv);
    }
    requiredFieldSubsequences_.push_back(std::move(spec));
    return *this;
}

ClassQuery& ClassQuery::HasFieldSubsequence(std::vector<std::string> orderedTypes, size_t maxGap) {
    FieldSubsequenceSpec spec;
    spec.orderedTypes = std::move(orderedTypes);
    spec.maxGap       = maxGap;
    requiredFieldSubsequences_.push_back(std::move(spec));
    return *this;
}

ClassQuery& ClassQuery::HasMethod(MethodQuery query) {
    requiredMethods_.push_back(std::move(query));
    return *this;
}

ClassQuery& ClassQuery::IsEnum(bool value) {
    isEnum_ = value;
    return *this;
}

ClassQuery& ClassQuery::IsValueType(bool value) {
    isValueType_ = value;
    return *this;
}

ClassQuery& ClassQuery::IsInterface(bool value) {
    isInterface_ = value;
    return *this;
}

ClassQuery& ClassQuery::IsAbstract(bool value) {
    isAbstract_ = value;
    return *this;
}

ClassQuery& ClassQuery::ReferencedByFieldOf(Class ownerClass) {
    referencedByClasses_.push_back(ownerClass.Raw());
    return *this;
}

ClassQuery& ClassQuery::ReferencedByFieldOf(ClassQuery ownerQuery) {
    referencedByQueries_.emplace_back(std::move(ownerQuery));
    return *this;
}

ClassQuery& ClassQuery::ReferencesClass(Class targetClass) {
    referencesClasses_.push_back(targetClass.Raw());
    return *this;
}

ClassQuery& ClassQuery::ReferencesClass(ClassQuery targetQuery) {
    referencesQueries_.emplace_back(std::move(targetQuery));
    return *this;
}

ClassQuery& ClassQuery::DeclaringClass(Class declaringClass) {
    declaringClass_ = declaringClass.Raw();
    return *this;
}

ClassQuery& ClassQuery::DeclaringClass(ClassQuery declaringQuery) {
    declaringQuery_ = Detail::QueryBox<ClassQuery>(std::move(declaringQuery));
    return *this;
}

ClassQuery& ClassQuery::HasNested(ClassQuery nestedQuery) {
    nestedQueries_.emplace_back(std::move(nestedQuery));
    return *this;
}

ClassQuery& ClassQuery::HasEnumValues(std::initializer_list<std::pair<std::string_view, int64_t>> requiredValues) {
    for (const auto& [name, val] : requiredValues) {
        requiredEnumPairs_.emplace_back(std::string(name), val);
    }
    return *this;
}

ClassQuery& ClassQuery::HasEnumValues(std::initializer_list<int64_t> requiredValues) {
    for (int64_t val : requiredValues) {
        requiredEnumValues_.push_back(val);
    }
    return *this;
}

ClassQuery& ClassQuery::AcrossAllImages(bool value) {
    acrossAllImages_ = value;
    return *this;
}

ClassQuery& ClassQuery::Unique(bool value) {
    unique_ = value;
    return *this;
}

ClassQuery& ClassQuery::PreferFieldType(std::string_view typeName, float weight) {
    preferFieldTypes_.push_back(PreferStringSpec{std::string(typeName), weight});
    return *this;
}

ClassQuery& ClassQuery::PreferMethod(MethodQuery mq, float weight) {
    preferMethods_.push_back(PreferMethodSpec{std::move(mq), weight});
    return *this;
}

ClassQuery& ClassQuery::PreferInherits(std::string_view parentName, float weight) {
    preferInherits_.push_back(PreferStringSpec{std::string(parentName), weight});
    return *this;
}

ClassQuery& ClassQuery::PreferFieldCountNear(size_t targetCount, float weight) {
    preferFieldCounts_.push_back(PreferCountSpec{targetCount, weight});
    return *this;
}

bool ClassQuery::Matches(Class cls) const {
    if (!cls.Valid()) return false;

    if (namespace_.has_value() && *namespace_ != "*" && cls.Namespace() != *namespace_) {
        return false;
    }
    if (name_.has_value() && *name_ != "*" && cls.Name() != *name_) {
        return false;
    }
    if (isEnum_.has_value() && cls.IsEnum() != *isEnum_) {
        return false;
    }
    if (isValueType_.has_value() && cls.IsValueType() != *isValueType_) {
        return false;
    }
    if (isInterface_.has_value() && cls.IsInterface() != *isInterface_) {
        return false;
    }
    if (isAbstract_.has_value() && cls.IsAbstract() != *isAbstract_) {
        return false;
    }

    if (declaringClass_.has_value()) {
        if (!*declaringClass_ || cls.DeclaringType().Raw() != *declaringClass_) {
            return false;
        }
    }
    if (declaringQuery_.HasValue()) {
        const Class decl = cls.DeclaringType();
        if (!decl.Valid() || !declaringQuery_->Matches(decl)) {
            return false;
        }
    }

    for (Il2CppClass* baseRaw : inheritsClasses_) {
        if (!cls.IsSubclassOf(Class(baseRaw))) return false;
    }

    if (!inheritsNames_.empty()) {
        const std::vector<Class> parents = cls.Parents();
        for (const std::string& reqBase : inheritsNames_) {
            bool found = false;
            for (const Class& p : parents) {
                if (MatchesClassNameSpec(p, reqBase)) {
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
    }

    for (Il2CppClass* ifaceRaw : implementsClasses_) {
        if (!cls.Implements(Class(ifaceRaw))) return false;
    }

    if (!implementsNames_.empty()) {
        std::vector<Class> allIfaces = cls.Interfaces();
        for (const Class& parent : cls.Parents()) {
            const std::vector<Class> parentIfaces = parent.Interfaces();
            allIfaces.insert(allIfaces.end(), parentIfaces.begin(), parentIfaces.end());
        }
        for (const std::string& reqIface : implementsNames_) {
            bool found = false;
            for (const Class& iface : allIfaces) {
                if (MatchesClassNameSpec(iface, reqIface)) {
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
    }

    // Enum literal checks (work even when enum member names are obfuscated)
    if (!requiredEnumPairs_.empty() || !requiredEnumValues_.empty()) {
        if (!cls.IsEnum()) return false;

        const TypeEnum baseKind = ResolveEnumBaseKind(cls);
        const auto rawFields = cls.FieldsSpan();
        std::vector<std::pair<std::string_view, int64_t>> enumEntries;
        enumEntries.reserve(rawFields.size());
        for (FieldInfo* rawField : rawFields) {
            const Field f(rawField);
            if (!f.IsStatic() || !f.IsLiteral()) continue;
            const std::string_view fn = f.Name();
            if (fn.empty() || fn == "value__") continue;
            enumEntries.emplace_back(fn, ReadEnumFieldValue(rawField, baseKind));
        }

        for (const auto& [reqName, reqVal] : requiredEnumPairs_) {
            bool found = false;
            for (const auto& [en, ev] : enumEntries) {
                if (ev == reqVal && (reqName.empty() || reqName == "*" || en == reqName)) {
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }

        for (int64_t reqVal : requiredEnumValues_) {
            bool found = false;
            for (const auto& [en, ev] : enumEntries) {
                (void)en;
                if (ev == reqVal) {
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
    }

    // Field structural checks using zero-copy FieldsSpan()
    const bool needFields = fieldCount_.has_value() ||
                            (minFieldCount_.has_value() && maxFieldCount_.has_value()) ||
                            !requiredFieldTypes_.empty() ||
                            !requiredFieldMultiset_.empty() ||
                            !requiredFieldSubsequences_.empty() ||
                            !referencesClasses_.empty() ||
                            !referencesQueries_.empty();
    if (needFields) {
        const auto rawFields = cls.FieldsSpan();
        if (fieldCount_.has_value() && rawFields.size() != *fieldCount_) {
            return false;
        }
        if (minFieldCount_.has_value() && maxFieldCount_.has_value()) {
            if (rawFields.size() < *minFieldCount_ || rawFields.size() > *maxFieldCount_) {
                return false;
            }
        }
        for (const std::string& reqType : requiredFieldTypes_) {
            bool found = false;
            for (FieldInfo* rawField : rawFields) {
                if (MatchesTypeSpec(Field(rawField).GetType(), reqType)) {
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
        for (const auto& [reqType, minCount] : requiredFieldMultiset_) {
            if (minCount == 0u) continue;
            size_t count = 0;
            for (FieldInfo* rawField : rawFields) {
                if (MatchesTypeSpec(Field(rawField).GetType(), reqType)) {
                    ++count;
                    if (count >= minCount) break;
                }
            }
            if (count < minCount) return false;
        }
        for (const FieldSubsequenceSpec& seq : requiredFieldSubsequences_) {
            if (!MatchesFieldSubsequence(rawFields, seq.orderedTypes, seq.maxGap)) {
                return false;
            }
        }

        if (!referencesClasses_.empty() || !referencesQueries_.empty()) {
            const bool isEnumCls = cls.IsEnum();
            std::vector<Il2CppClass*> refs;
            refs.reserve(rawFields.size() * 2u);
            for (FieldInfo* rawField : rawFields) {
                const Field f(rawField);
                if (isEnumCls && f.IsLiteral()) continue;
                CollectReferencedClasses(f.GetType(), refs, 0);
            }
            std::sort(refs.begin(), refs.end());
            refs.erase(std::unique(refs.begin(), refs.end()), refs.end());

            for (Il2CppClass* targetRaw : referencesClasses_) {
                if (!targetRaw || !std::binary_search(refs.begin(), refs.end(), targetRaw)) {
                    return false;
                }
            }
            for (const auto& targetQueryBox : referencesQueries_) {
                bool found = false;
                for (Il2CppClass* refRaw : refs) {
                    if (targetQueryBox.HasValue() && targetQueryBox->Matches(Class(refRaw))) {
                        found = true;
                        break;
                    }
                }
                if (!found) return false;
            }
        }
    }

    // Complex field queries (supports Between / Nth / Unique cleanly in O(N) per query)
    for (const FieldQuery& fq : requiredFields_) {
        if (!fq.Find(cls).Valid()) {
            return false;
        }
    }

    // Method queries (supports ParamCountRange / ContainsParamType / ReturnsClass / Nth / Unique)
    for (const MethodQuery& mq : requiredMethods_) {
        if (!mq.Find(cls).Valid()) {
            return false;
        }
    }

    // Nested class predicates (via MetadataIndex with direct fallback)
    if (!nestedQueries_.empty()) {
        std::vector<Class> nested = MetadataIndex::NestedClassesOf(cls);
        if (nested.empty()) {
            nested = cls.NestedClasses();
        }
        for (const auto& nqBox : nestedQueries_) {
            bool found = false;
            for (const Class& n : nested) {
                if (nqBox.HasValue() && nqBox->Matches(n)) {
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
    }

    // Reverse-edge field reference predicates (O(degree) via MetadataIndex)
    if (!referencedByClasses_.empty() || !referencedByQueries_.empty()) {
        const std::vector<Class> owners = MetadataIndex::ClassesWithFieldOfType(cls);

        for (Il2CppClass* ownerRaw : referencedByClasses_) {
            if (!ownerRaw) return false;
            bool found = false;
            for (const Class& o : owners) {
                if (o.Raw() == ownerRaw) {
                    found = true;
                    break;
                }
            }
            // Fallback for dynamically inflated classes not present in the static TypeDef index
            if (!found && ClassFieldReferencesRaw(Class(ownerRaw), cls.Raw())) {
                found = true;
            }
            if (!found) return false;
        }

        for (const auto& ownerQueryBox : referencedByQueries_) {
            bool found = false;
            for (const Class& o : owners) {
                if (ownerQueryBox.HasValue() && ownerQueryBox->Matches(o)) {
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
    }

    return true;
}

float ClassQuery::Score(Class cls) const {
    if (!Matches(cls)) {
        return 0.0f;
    }
    return ScoreAssumingMatched(cls);
}

float ClassQuery::ScoreAssumingMatched(Class cls) const {
    float totalWeight  = 0.0f;
    float earnedWeight = 0.0f;

    const bool needFields = !preferFieldTypes_.empty() || !preferFieldCounts_.empty();
    const std::span<FieldInfo* const> rawFields = needFields ? cls.FieldsSpan() : std::span<FieldInfo* const>{};

    for (const PreferStringSpec& p : preferFieldTypes_) {
        if (p.weight <= 0.0f) continue;
        totalWeight += p.weight;
        for (FieldInfo* rawField : rawFields) {
            if (MatchesTypeSpec(Field(rawField).GetType(), p.value)) {
                earnedWeight += p.weight;
                break;
            }
        }
    }

    for (const PreferMethodSpec& p : preferMethods_) {
        if (p.weight <= 0.0f) continue;
        totalWeight += p.weight;
        if (p.query.Find(cls).Valid()) {
            earnedWeight += p.weight;
        }
    }

    if (!preferInherits_.empty()) {
        const std::vector<Class> parents = cls.Parents();
        for (const PreferStringSpec& p : preferInherits_) {
            if (p.weight <= 0.0f) continue;
            totalWeight += p.weight;
            for (const Class& parent : parents) {
                if (MatchesClassNameSpec(parent, p.value)) {
                    earnedWeight += p.weight;
                    break;
                }
            }
        }
    }

    for (const PreferCountSpec& p : preferFieldCounts_) {
        if (p.weight <= 0.0f) continue;
        totalWeight += p.weight;
        const size_t actual = rawFields.size();
        const size_t diff   = (actual > p.targetCount) ? (actual - p.targetCount) : (p.targetCount - actual);
        const float  scale  = (std::max)(2.0f, static_cast<float>(p.targetCount) * 0.25f);
        const float  prox   = 1.0f / (1.0f + static_cast<float>(diff) / scale);
        earnedWeight += p.weight * prox;
    }

    if (totalWeight <= 0.0f) {
        return 1.0f;
    }
    return earnedWeight / totalWeight;
}

std::vector<Il2CppClass*> ClassQuery::CollectCandidates(Image image, bool forceAllImages) const {
    const bool searchAll = forceAllImages || acrossAllImages_ || !image.Valid();
    std::vector<Il2CppClass*> candidates;

    auto filterAndAppend = [&](const std::vector<Class>& list, Il2CppClass* extraSelf = nullptr) {
        candidates.reserve(list.size() + (extraSelf ? 1u : 0u));
        if (extraSelf && (searchAll || Class(extraSelf).GetImage() == image)) {
            candidates.push_back(extraSelf);
        }
        for (const Class& c : list) {
            if (!c.Valid()) continue;
            if (!searchAll && c.GetImage() != image) continue;
            if (c.Raw() != extraSelf) {
                candidates.push_back(c.Raw());
            }
        }
    };

    auto isAuthoritativeIndexAnchor = [](Il2CppClass* raw) noexcept {
        if (!raw) return false;
        const Class c(raw);
        return !c.IsGeneric() && !c.IsInflated() && MetadataIndex::IsIndexed(c);
    };

    // Fast O(degree) candidate narrowing using MetadataIndex whenever sharp anchors exist.
    // Never inject baseRaw / ifaceRaw itself into candidates (a class does not inherit/implement itself).
    if (!inheritsClasses_.empty() && inheritsClasses_[0] != nullptr) {
        Il2CppClass* baseRaw = inheritsClasses_[0];
        filterAndAppend(MetadataIndex::DerivedClasses(Class(baseRaw), true));
        if (!candidates.empty() || isAuthoritativeIndexAnchor(baseRaw)) return candidates;
    }
    if (!implementsClasses_.empty() && implementsClasses_[0] != nullptr) {
        Il2CppClass* ifaceRaw = implementsClasses_[0];
        filterAndAppend(MetadataIndex::Implementers(Class(ifaceRaw)));
        if (!candidates.empty() || isAuthoritativeIndexAnchor(ifaceRaw)) return candidates;
    }
    if (!referencesClasses_.empty() && referencesClasses_[0] != nullptr) {
        Il2CppClass* targetRaw = referencesClasses_[0];
        filterAndAppend(MetadataIndex::ClassesWithFieldOfType(Class(targetRaw)));
        if (!candidates.empty() || isAuthoritativeIndexAnchor(targetRaw)) return candidates;
    }
    if (declaringClass_.has_value() && *declaringClass_ != nullptr) {
        Il2CppClass* declRaw = *declaringClass_;
        filterAndAppend(MetadataIndex::NestedClassesOf(Class(declRaw)));
        if (!candidates.empty() || isAuthoritativeIndexAnchor(declRaw)) return candidates;
    }

    if (searchAll) {
        const auto all = MetadataIndex::AllClasses();
        if (!all.empty()) {
            candidates.assign(all.begin(), all.end());
            return candidates;
        }
        // Fallback if index couldn't build
        for (const Image& img : Image::All()) {
            const size_t n = img.ClassCount();
            for (size_t i = 0; i < n; ++i) {
                if (Il2CppClass* raw = img.ClassAt(i).Raw()) {
                    candidates.push_back(raw);
                }
            }
        }
        return candidates;
    }

    const size_t n = image.ClassCount();
    candidates.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        if (Il2CppClass* raw = image.ClassAt(i).Raw()) {
            candidates.push_back(raw);
        }
    }
    return candidates;
}

Class ClassQuery::Find(Image image) const {
    const std::vector<Il2CppClass*> candidates = CollectCandidates(image, false);
    Class match{};
    for (Il2CppClass* raw : candidates) {
        const Class cls(raw);
        if (!cls.Valid() || !Matches(cls)) continue;
        if (!unique_) {
            return cls;
        }
        if (match.Valid()) {
            return {};
        }
        match = cls;
    }
    return match;
}

std::vector<Class> ClassQuery::FindAll(Image image) const {
    const std::vector<Il2CppClass*> candidates = CollectCandidates(image, false);
    std::vector<Class> out;
    for (Il2CppClass* raw : candidates) {
        const Class cls(raw);
        if (cls.Valid() && Matches(cls)) {
            out.push_back(cls);
        }
    }
    return out;
}

std::vector<ScoredClassMatch> ClassQuery::FindTopK(Image image, size_t k) const {
    std::vector<ScoredClassMatch> scored;
    if (k == 0u) return scored;

    const std::vector<Il2CppClass*> candidates = CollectCandidates(image, false);
    for (Il2CppClass* raw : candidates) {
        const Class cls(raw);
        if (!cls.Valid() || !Matches(cls)) continue;
        const float s = ScoreAssumingMatched(cls);
        scored.push_back(ScoredClassMatch{cls, s, 0.0f});
    }

    std::stable_sort(scored.begin(), scored.end(), [](const ScoredClassMatch& a, const ScoredClassMatch& b) {
        return a.score > b.score;
    });

    for (size_t i = 0; i < scored.size(); ++i) {
        scored[i].runnerUpScore = (i + 1u < scored.size()) ? scored[i + 1u].score : 0.0f;
    }

    if (scored.size() > k) {
        scored.resize(k);
    }
    return scored;
}

std::vector<ScoredClassMatch> ClassQuery::FindTopK(size_t k) const {
    return FindTopK(Image{}, k);
}

ScoredClassMatch ClassQuery::FindBest(Image image, float minScore, float minMargin) const {
    const std::vector<ScoredClassMatch> top = FindTopK(image, 2u);
    if (top.empty()) {
        return {};
    }
    const ScoredClassMatch& best = top[0];
    if (best.score < minScore || best.Margin() < minMargin) {
        return {};
    }
    return best;
}

ScoredClassMatch ClassQuery::FindBest(float minScore, float minMargin) const {
    return FindBest(Image{}, minScore, minMargin);
}

} // namespace Sx
