#pragma once

#include "../Core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Sx {

class Class;
class ClassQuery;
class Field;
class FieldQuery;
class Image;
class Method;

// -----------------------------------------------------------------------------
// ScoredMatch<T> / ScoredClassMatch: Weighted fuzzy match result
// -----------------------------------------------------------------------------
template <typename T>
struct ScoredMatch {
    T     klass{};
    float score         = 0.0f;
    float runnerUpScore = 0.0f;

    [[nodiscard]] constexpr float Margin() const noexcept {
        return score - runnerUpScore;
    }

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return static_cast<bool>(klass);
    }

    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return Valid();
    }
};

using ScoredClassMatch = ScoredMatch<Class>;

namespace Detail {

// Lightweight value-semantic recursive query holder (avoids <memory>/<functional> in public headers).
template <typename T>
class QueryBox {
public:
    constexpr QueryBox() noexcept = default;
    explicit QueryBox(T value);
    QueryBox(const QueryBox& other);
    QueryBox(QueryBox&& other) noexcept : ptr_(other.ptr_) { other.ptr_ = nullptr; }
    QueryBox& operator=(const QueryBox& other);
    QueryBox& operator=(QueryBox&& other) noexcept;
    ~QueryBox() noexcept;

    void Reset() noexcept;
    [[nodiscard]] constexpr bool HasValue() const noexcept { return ptr_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return ptr_ != nullptr; }
    [[nodiscard]] constexpr const T* Get() const noexcept { return ptr_; }
    [[nodiscard]] constexpr const T& operator*() const noexcept { return *ptr_; }
    [[nodiscard]] constexpr const T* operator->() const noexcept { return ptr_; }

private:
    T* ptr_ = nullptr;
};

} // namespace Detail

// -----------------------------------------------------------------------------
// FieldQuery: Structural & relational query builder for obfuscation-resilient field lookup
// -----------------------------------------------------------------------------
class FieldQuery {
public:
    FieldQuery& Name(std::string_view name);
    FieldQuery& Type(std::string_view typeName);
    FieldQuery& TypeClass(Class cls);
    FieldQuery& TypeMatches(ClassQuery query);
    FieldQuery& GenericArg(size_t argIndex, std::string_view typeName);
    FieldQuery& IsStatic(bool value);
    FieldQuery& Offset(size_t offset);
    FieldQuery& Access(std::string_view access);
    FieldQuery& Pattern(std::string_view pattern);
    FieldQuery& PatternContains(std::string_view fragment);
    FieldQuery& Between(FieldQuery anchorBefore, FieldQuery anchorAfter);
    FieldQuery& Nth(size_t index);
    FieldQuery& Unique(bool value = true);

    [[nodiscard]] bool RequiresUnique() const noexcept { return unique_; }
    [[nodiscard]] bool Matches(Field field) const;
    [[nodiscard]] Field Find(Class cls) const;
    [[nodiscard]] std::vector<Field> FindAll(Class cls) const;

private:
    [[nodiscard]] bool MatchesBase(Field field) const;
    [[nodiscard]] std::vector<FieldInfo*> EvaluateRaw(Class cls) const;

    std::optional<std::string>                    name_;
    std::optional<std::string>                    type_;
    std::optional<Il2CppClass*>                   typeClass_;
    Detail::QueryBox<ClassQuery>                  typeQuery_;
    std::vector<std::pair<size_t, std::string>>   genericArgs_;
    std::optional<bool>                           isStatic_;
    std::optional<size_t>                         offset_;
    std::optional<std::string>                    access_;
    std::optional<std::string>                    pattern_;
    std::optional<std::string>                    patternContains_;
    Detail::QueryBox<FieldQuery>                  anchorBefore_;
    Detail::QueryBox<FieldQuery>                  anchorAfter_;
    std::optional<size_t>                         nth_;
    bool                                          unique_ = false;
};

// -----------------------------------------------------------------------------
// MethodQuery: Structural & relational query builder for obfuscation-resilient method lookup
// -----------------------------------------------------------------------------
class MethodQuery {
public:
    MethodQuery& Name(std::string_view name);
    MethodQuery& Returns(std::string_view returnType);
    MethodQuery& ReturnsClass(Class cls);
    MethodQuery& Params(std::initializer_list<std::string_view> paramTypes);
    MethodQuery& Params(std::vector<std::string> paramTypes);
    MethodQuery& ParamCount(uint32_t count);
    MethodQuery& ParamCountRange(int32_t minArgs, int32_t maxArgs);
    MethodQuery& ContainsParamType(std::string_view typeName);
    MethodQuery& IsStatic(bool value);
    MethodQuery& IsVirtual(bool value);
    MethodQuery& Access(std::string_view access);
    MethodQuery& Pattern(std::string_view pattern);
    MethodQuery& PatternContains(std::string_view fragment);
    MethodQuery& Nth(size_t index);
    MethodQuery& Unique(bool value = true);

    [[nodiscard]] bool RequiresUnique() const noexcept { return unique_; }
    [[nodiscard]] bool Matches(Method method) const;
    [[nodiscard]] Method Find(Class cls) const;
    [[nodiscard]] std::vector<Method> FindAll(Class cls) const;

private:
    [[nodiscard]] bool MatchesBase(Method method) const;
    [[nodiscard]] std::vector<const MethodInfo*> EvaluateRaw(Class cls) const;

    std::optional<std::string>              name_;
    std::optional<std::string>              returns_;
    std::optional<Il2CppClass*>             returnsClass_;
    std::optional<std::vector<std::string>> params_;
    std::optional<uint32_t>                 paramCount_;
    std::optional<int32_t>                  minParamCount_;
    std::optional<int32_t>                  maxParamCount_;
    std::vector<std::string>                containsParamTypes_;
    std::optional<bool>                     isStatic_;
    std::optional<bool>                     isVirtual_;
    std::optional<std::string>              access_;
    std::optional<std::string>              pattern_;
    std::optional<std::string>              patternContains_;
    std::optional<size_t>                   nth_;
    bool                                    unique_ = false;
};

// -----------------------------------------------------------------------------
// ClassQuery: Structural, relational & fuzzy query builder for class lookup
// -----------------------------------------------------------------------------
class ClassQuery {
public:
    // Hard structural predicates
    ClassQuery& Namespace(std::string_view ns);
    ClassQuery& Name(std::string_view name);
    ClassQuery& Inherits(std::string_view baseClassName);
    ClassQuery& Inherits(Class baseClass);
    ClassQuery& Implements(std::string_view interfaceName);
    ClassQuery& Implements(Class iface);
    ClassQuery& HasFieldType(std::string_view typeName);
    ClassQuery& HasField(FieldQuery query);
    ClassQuery& HasFieldCount(size_t count);
    ClassQuery& FieldCountRange(size_t minCount, size_t maxCount);
    ClassQuery& HasFieldMultiset(std::initializer_list<std::pair<std::string_view, size_t>> requiredCounts);
    ClassQuery& HasFieldMultiset(std::vector<std::pair<std::string, size_t>> requiredCounts);
    ClassQuery& HasFieldSubsequence(std::initializer_list<std::string_view> orderedTypes, size_t maxGap = 4);
    ClassQuery& HasFieldSubsequence(std::vector<std::string> orderedTypes, size_t maxGap = 4);
    ClassQuery& HasMethod(MethodQuery query);
    ClassQuery& IsEnum(bool value);
    ClassQuery& IsValueType(bool value);
    ClassQuery& IsInterface(bool value);
    ClassQuery& IsAbstract(bool value);

    // Relational & enum-literal predicates (accelerated via MetadataIndex)
    ClassQuery& ReferencedByFieldOf(Class ownerClass);
    ClassQuery& ReferencedByFieldOf(ClassQuery ownerQuery);
    ClassQuery& ReferencesClass(Class targetClass);
    ClassQuery& ReferencesClass(ClassQuery targetQuery);
    ClassQuery& DeclaringClass(Class declaringClass);
    ClassQuery& DeclaringClass(ClassQuery declaringQuery);
    ClassQuery& HasNested(ClassQuery nestedQuery);
    ClassQuery& HasEnumValues(std::initializer_list<std::pair<std::string_view, int64_t>> requiredValues);
    ClassQuery& HasEnumValues(std::initializer_list<int64_t> requiredValues);

    // Search scope & uniqueness
    ClassQuery& AcrossAllImages(bool value = true);
    ClassQuery& Unique(bool value = true);

    // Weighted fuzzy soft predicates (used by Score / FindBest / FindTopK)
    ClassQuery& PreferFieldType(std::string_view typeName, float weight = 1.0f);
    ClassQuery& PreferMethod(MethodQuery mq, float weight = 1.0f);
    ClassQuery& PreferInherits(std::string_view parentName, float weight = 2.0f);
    ClassQuery& PreferFieldCountNear(size_t targetCount, float weight = 1.0f);

    [[nodiscard]] bool RequiresUnique() const noexcept { return unique_; }
    [[nodiscard]] bool IsAcrossAllImages() const noexcept { return acrossAllImages_; }
    [[nodiscard]] bool Matches(Class cls) const;
    [[nodiscard]] float Score(Class cls) const;

    // Direct execution helpers
    [[nodiscard]] Class Find(Image image) const;
    [[nodiscard]] std::vector<Class> FindAll(Image image) const;
    [[nodiscard]] ScoredClassMatch FindBest(Image image,
                                            float minScore = 0.5f,
                                            float minMargin = 0.1f) const;
    [[nodiscard]] ScoredClassMatch FindBest(float minScore = 0.5f,
                                            float minMargin = 0.1f) const;
    [[nodiscard]] std::vector<ScoredClassMatch> FindTopK(Image image, size_t k = 5) const;
    [[nodiscard]] std::vector<ScoredClassMatch> FindTopK(size_t k = 5) const;

private:
    struct FieldSubsequenceSpec {
        std::vector<std::string> orderedTypes;
        size_t                   maxGap = 4;
    };

    struct PreferStringSpec {
        std::string value;
        float       weight = 1.0f;
    };

    struct PreferMethodSpec {
        MethodQuery query;
        float       weight = 1.0f;
    };

    struct PreferCountSpec {
        size_t targetCount = 0;
        float  weight      = 1.0f;
    };

    [[nodiscard]] std::vector<Il2CppClass*> CollectCandidates(Image image, bool forceAllImages) const;
    [[nodiscard]] float ScoreAssumingMatched(Class cls) const;

    std::optional<std::string>                        namespace_;
    std::optional<std::string>                        name_;
    std::vector<std::string>                          inheritsNames_;
    std::vector<Il2CppClass*>                         inheritsClasses_;
    std::vector<std::string>                          implementsNames_;
    std::vector<Il2CppClass*>                         implementsClasses_;
    std::vector<std::string>                          requiredFieldTypes_;
    std::vector<FieldQuery>                           requiredFields_;
    std::optional<size_t>                             fieldCount_;
    std::optional<size_t>                             minFieldCount_;
    std::optional<size_t>                             maxFieldCount_;
    std::vector<std::pair<std::string, size_t>>       requiredFieldMultiset_;
    std::vector<FieldSubsequenceSpec>                 requiredFieldSubsequences_;
    std::vector<MethodQuery>                          requiredMethods_;
    std::optional<bool>                               isEnum_;
    std::optional<bool>                               isValueType_;
    std::optional<bool>                               isInterface_;
    std::optional<bool>                               isAbstract_;
    std::vector<Il2CppClass*>                         referencedByClasses_;
    std::vector<Detail::QueryBox<ClassQuery>>         referencedByQueries_;
    std::vector<Il2CppClass*>                         referencesClasses_;
    std::vector<Detail::QueryBox<ClassQuery>>         referencesQueries_;
    std::optional<Il2CppClass*>                       declaringClass_;
    Detail::QueryBox<ClassQuery>                      declaringQuery_;
    std::vector<Detail::QueryBox<ClassQuery>>         nestedQueries_;
    std::vector<std::pair<std::string, int64_t>>      requiredEnumPairs_;
    std::vector<int64_t>                              requiredEnumValues_;
    std::vector<PreferStringSpec>                     preferFieldTypes_;
    std::vector<PreferMethodSpec>                     preferMethods_;
    std::vector<PreferStringSpec>                     preferInherits_;
    std::vector<PreferCountSpec>                      preferFieldCounts_;
    bool                                              acrossAllImages_ = false;
    bool                                              unique_          = false;
};

extern template class Detail::QueryBox<FieldQuery>;
extern template class Detail::QueryBox<ClassQuery>;

} // namespace Sx
