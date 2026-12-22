---
title: Query v2
tags:
  - api
  - reflection
  - query
  - obfuscation
  - fuzzy-matching
  - il2cpp
aliases:
  - Query
  - Sx::ClassQuery
  - Sx::FieldQuery
  - Sx::MethodQuery
  - Sx::ScoredMatch
  - Sx::ScoredClassMatch
layer: api
header: include/SxIL2CPP/API/Query.hpp
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# Query v2 (`ClassQuery`, `FieldQuery`, `MethodQuery`, `ScoredMatch`)

## Plain-English Overview

**Query v2** (`include/SxIL2CPP/API/Query.hpp`) is SxIL2CPP_v2's obfuscation-resilient structural, relational, and weighted fuzzy metadata search engine. When a game runs BeeByte, Obfuz, ConfuserEx, or Unicode symbol scrambling — or when a game patch reorders fields and renames classes — brittle string lookups (`img.Class("PlayerController")`) break immediately.

Query v2 lets you describe **what a class, field, or method *is* structurally** rather than what it is named:
- **Hard structural predicates**: inheritance, implemented interfaces, exact/range field counts, field type multisets (`HasFieldMultiset`), ordered field-type subsequences with gap tolerance (`HasFieldSubsequence` — exact $O(k \cdot n)$ DP), `Between(anchorBefore, anchorAfter)` field bracketing, generic type arguments (`GenericArg`), and parameter count ranges (`ParamCountRange`).
- **Relational graph predicates** (accelerated to $O(\text{degree})$ via [MetadataIndex](MetadataIndex.md)): `ReferencedByFieldOf`, `ReferencesClass`, `DeclaringClass`, `HasNested`, and value-only `HasEnumValues` (matches enums even when 100% of enum member names are obfuscated!).
- **Semantic obfuscation wildcards**: any type or class string specifier accepts `"*"` or [NameClassifier](NameClassifier.md)'s semantic tags (`"OBF_CLASS"`, `"OBF_STRUCT"`, `"OBF_ENUM"`, `"OBF_IFACE"`, `"OBF_DELEGATE"`).
- **Weighted fuzzy scoring (`Score` / `FindBest` / `FindTopK`)**: combine hard guarantees with soft hints (`PreferFieldType`, `PreferMethod`, `PreferInherits`, `PreferFieldCountNear`) and enforce both `minScore` and winner-vs-runner-up `minMargin` to eliminate false positives!

---

## Header, Umbrella & Memory Layout

```cpp
#include "include/SxIL2CPP/API/Query.hpp"  // Direct header
#include "./SxIL2CPP_v2/api.h"             // Reflection layer umbrella
#include "./SxIL2CPP_v2/include.h"         // Full library umbrella
```

| Type | Nature & Memory Behavior |
| --- | --- |
| `Sx::FieldQuery`, `Sx::MethodQuery`, `Sx::ClassQuery` | Value-semantic fluent builder objects (copyable, movable, reusable). Recursive nested queries (`TypeMatches`, `Between`, `ReferencedByFieldOf`, `ReferencesClass`, `DeclaringClass`, `HasNested`) are held via lightweight `Detail::QueryBox<T>` (explicitly instantiated in `Query.cpp` so public headers avoid `<memory>` and `<functional>`). |
| `Sx::ScoredMatch<T>` / `Sx::ScoredClassMatch` | Lightweight result struct holding `{ T klass; float score; float runnerUpScore; }`. |
| **Inherits `ManagedHandleTag`?** | **No** — query builders operate purely on immortal VM metadata (`Il2CppClass*`, `FieldInfo*`, `const MethodInfo*`). |
| **Thread Safety** | Built query objects are immutable during `Matches`/`Score`/`Find`/`FindAll`/`FindBest`/`FindTopK` and can be shared safely across threads once constructed. |

---

## Complete Function & Method Reference

### Type Specifier Matching Rules (`MatchesTypeSpec` / `MatchesClassNameSpec`)

Whenever a query method accepts a type or class name string (e.g., `FieldQuery::Type`, `MethodQuery::Returns`, `ClassQuery::HasFieldType`, `ClassQuery::Inherits`), Query v2 matches in this order:
1. `"*"` matches **any** valid type/class.
2. Semantic obfuscation tags from [NameClassifier](NameClassifier.md) (`"OBF_ENUM"`, `"OBF_DELEGATE"`, `"OBF_IFACE"`, `"OBF_STRUCT"`, `"OBF_CLASS"`) match iff `NameClassifier::SemanticObfTag(cls) == spec`.
3. Exact match against `Type::FullName()`, `Type::Name()`, `Type::PatternFullName()`, `Class::FullName()`, or `Class::Name()`.

### `Sx::ScoredMatch<T>` & `Sx::ScoredClassMatch`

```cpp
template <typename T>
struct ScoredMatch {
    T     klass{};
    float score         = 0.0f;
    float runnerUpScore = 0.0f;

    [[nodiscard]] constexpr float Margin() const noexcept { return score - runnerUpScore; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return static_cast<bool>(klass); }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return Valid(); }
};

using ScoredClassMatch = ScoredMatch<Class>;
```

### `Sx::FieldQuery`

Every builder method returns `FieldQuery&` for fluent chaining.

| Builder / Execution Signature | Semantics |
| --- | --- |
| `FieldQuery& Name(std::string_view name)` | Exact field name (`"*"` matches any). |
| `FieldQuery& Type(std::string_view typeName)` | Matches field [Type](Type.md) against `MatchesTypeSpec` (supports full name, short name, pattern name, `"*"`, or `"OBF_*"`). |
| `FieldQuery& TypeClass(Class cls)` | Exact `Field::GetType().GetClass() == cls` pointer match (guards `Var`/`MVar`). |
| `FieldQuery& TypeMatches(ClassQuery query)` | Matches iff the field's type class satisfies nested `ClassQuery`! |
| `FieldQuery& GenericArg(size_t argIndex, std::string_view typeName)` | Inspects `GenericInst` argument `argIndex` (e.g. `0` for `T` in `List<T>`, `1` for `V` in `Dictionary<K, V>`) via `SafeMem`-guarded ABI read with string fallback. Can be chained multiple times for multi-arg generics! |
| `FieldQuery& IsStatic(bool value)` | Filters `Field::IsStatic() == value`. |
| `FieldQuery& Offset(size_t offset)` | Filters exact byte `Field::Offset() == offset`. |
| `FieldQuery& Access(std::string_view access)` | Matches `Field::AccessName()` (e.g. `"private"`, `"public static"`, `"*"`). |
| `FieldQuery& Pattern(std::string_view pattern)` | Exact `Field::Pattern()` match. |
| `FieldQuery& PatternContains(std::string_view fragment)` | Substring match inside `Field::Pattern()`. |
| `FieldQuery& Between(FieldQuery anchorBefore, FieldQuery anchorAfter)` | Restricts candidate fields to the slice strictly between the first field matching `anchorBefore` and the first subsequent field matching `anchorAfter`. |
| `FieldQuery& Nth(size_t index)` | Selects the `index`-th (0-based) matching field from the class's declared fields. |
| `FieldQuery& Unique(bool value = true)` | Requires **exactly one** matching field in the class; returns empty if 0 or $\ge 2$ fields match (evaluated before `Nth`). |
| `[[nodiscard]] bool RequiresUnique() const noexcept` | Returns whether `Unique(true)` is set. |
| `[[nodiscard]] bool Matches(Field field) const` | Tests whether `field` satisfies all predicates (including `Between`/`Nth`/`Unique` evaluated on `field.Parent()`). |
| `[[nodiscard]] Field Find(Class cls) const` | Evaluates on `cls.FieldsSpan()` and returns the first surviving [Field](Field.md) (or invalid). |
| `[[nodiscard]] std::vector<Field> FindAll(Class cls) const` | Returns all surviving [Field](Field.md)s declared on `cls`. |

### `Sx::MethodQuery`

Every builder method returns `MethodQuery&` for fluent chaining.

| Builder / Execution Signature | Semantics |
| --- | --- |
| `MethodQuery& Name(std::string_view name)` | Exact method name (`"*"` matches any). |
| `MethodQuery& Returns(std::string_view returnType)` | Matches `Method::ReturnType()` via `MatchesTypeSpec`. |
| `MethodQuery& ReturnsClass(Class cls)` | Exact `Method::ReturnType().GetClass() == cls` match. |
| `MethodQuery& Params(std::initializer_list<std::string_view> paramTypes)` | Requires exact parameter count and positional `MatchesTypeSpec` for each parameter (supports `"*"` and `"OBF_*"` slots!). |
| `MethodQuery& Params(std::vector<std::string> paramTypes)` | Vector overload of `Params(...)`. |
| `MethodQuery& ParamCount(uint32_t count)` | Exact `Method::ParamCount() == count`. |
| `MethodQuery& ParamCountRange(int32_t minArgs, int32_t maxArgs)` | Inclusive parameter count range `[minArgs, maxArgs]`. Pass `maxArgs < 0` for no upper bound! |
| `MethodQuery& ContainsParamType(std::string_view typeName)` | Requires at least one parameter matching `typeName` (order-independent; chainable). |
| `MethodQuery& IsStatic(bool value)` | Filters `Method::IsStatic() == value`. |
| `MethodQuery& IsVirtual(bool value)` | Filters `Method::IsVirtual() == value`. |
| `MethodQuery& Access(std::string_view access)` | Matches `Method::AccessName()` (e.g. `"public virtual"`, `"private static"`, `"*"`). |
| `MethodQuery& Pattern(std::string_view pattern)` | Exact `Method::Pattern()` match. |
| `MethodQuery& PatternContains(std::string_view fragment)` | Substring match inside `Method::Pattern()`. |
| `MethodQuery& Nth(size_t index)` | Selects the `index`-th (0-based) matching method in `cls.MethodsSpan()`. |
| `MethodQuery& Unique(bool value = true)` | Fails (returns empty) if match count `!= 1`. |
| `[[nodiscard]] bool RequiresUnique() const noexcept` | Returns whether `Unique(true)` is set. |
| `[[nodiscard]] bool Matches(Method method) const` | Tests all predicates (evaluating `Nth`/`Unique` on `method.DeclaringClass()`). |
| `[[nodiscard]] Method Find(Class cls) const` | Returns first surviving [Method](Method.md) on `cls` (or invalid). |
| `[[nodiscard]] std::vector<Method> FindAll(Class cls) const` | Returns all surviving [Method](Method.md)s on `cls`. |

### `Sx::ClassQuery`

#### 1. Hard Structural Predicates

| Signature | Semantics |
| --- | --- |
| `ClassQuery& Namespace(std::string_view ns)` | Exact `Class::Namespace()` (`""` for global, `"*"` for any). |
| `ClassQuery& Name(std::string_view name)` | Exact `Class::Name()` (`"*"` for any). |
| `ClassQuery& Inherits(std::string_view baseClassName)` | Checks `Class::Parents()` against `MatchesClassNameSpec` (chainable). |
| `ClassQuery& Inherits(Class baseClass)` | Exact `Class::IsSubclassOf(baseClass)`. **Triggers $O(\text{degree})$ [MetadataIndex](MetadataIndex.md) narrowing!** |
| `ClassQuery& Implements(std::string_view interfaceName)` | Checks direct + inherited interfaces against `MatchesClassNameSpec`. |
| `ClassQuery& Implements(Class iface)` | Exact `Class::Implements(iface)`. **Triggers $O(\text{degree})$ [MetadataIndex](MetadataIndex.md) narrowing!** |
| `ClassQuery& HasFieldType(std::string_view typeName)` | Requires at least one declared field matching `typeName` (chainable). |
| `ClassQuery& HasField(FieldQuery query)` | Requires `query.Find(cls).Valid()` (chainable; supports full `Between`/`Nth`/`Unique`!). |
| `ClassQuery& HasFieldCount(size_t count)` | Exact `cls.FieldsSpan().size() == count`. |
| `ClassQuery& FieldCountRange(size_t minCount, size_t maxCount)` | Inclusive declared field count `[minCount, maxCount]`. |
| `ClassQuery& HasFieldMultiset(std::initializer_list<std::pair<std::string_view, size_t>> requiredCounts)` | Requires **at least** `count` fields of each type (order-independent; repeated entries merge counts!). |
| `ClassQuery& HasFieldMultiset(std::vector<std::pair<std::string, size_t>> requiredCounts)` | Vector overload of `HasFieldMultiset`. |
| `ClassQuery& HasFieldSubsequence(std::initializer_list<std::string_view> orderedTypes, size_t maxGap = 4)` | Exact $O(k \cdot n)$ dynamic-programming ordered field-type subsequence match allowing at most `maxGap` unrelated fields between consecutive steps! Survives patch field insertions! |
| `ClassQuery& HasFieldSubsequence(std::vector<std::string> orderedTypes, size_t maxGap = 4)` | Vector overload of `HasFieldSubsequence`. |
| `ClassQuery& HasMethod(MethodQuery query)` | Requires `query.Find(cls).Valid()` (chainable). |
| `ClassQuery& IsEnum(bool value)` | Filters `Class::IsEnum() == value`. |
| `ClassQuery& IsValueType(bool value)` | Filters `Class::IsValueType() == value`. |
| `ClassQuery& IsInterface(bool value)` | Filters `Class::IsInterface() == value`. |
| `ClassQuery& IsAbstract(bool value)` | Filters `Class::IsAbstract() == value`. |

#### 2. Relational & Enum-Literal Predicates ([MetadataIndex](MetadataIndex.md)-Accelerated)

| Signature | Semantics |
| --- | --- |
| `ClassQuery& ReferencedByFieldOf(Class ownerClass)` | Matches classes that appear in a field (direct, array element, pointer, or generic arg) of `ownerClass`. Uses `MetadataIndex::ClassesWithFieldOfType` with direct fallback for dynamically inflated types. |
| `ClassQuery& ReferencedByFieldOf(ClassQuery ownerQuery)` | Matches classes referenced by a field of *any* class satisfying `ownerQuery`! |
| `ClassQuery& ReferencesClass(Class targetClass)` | Matches classes holding a field that references `targetClass`. **Triggers $O(\text{degree})$ [MetadataIndex](MetadataIndex.md) narrowing!** |
| `ClassQuery& ReferencesClass(ClassQuery targetQuery)` | Matches classes holding a field whose referenced class satisfies `targetQuery`. |
| `ClassQuery& DeclaringClass(Class declaringClass)` | Matches nested classes declared directly inside `declaringClass`. **Triggers $O(\text{degree})$ [MetadataIndex](MetadataIndex.md) narrowing!** |
| `ClassQuery& DeclaringClass(ClassQuery declaringQuery)` | Matches nested classes whose `DeclaringType()` satisfies `declaringQuery`. |
| `ClassQuery& HasNested(ClassQuery nestedQuery)` | Matches classes possessing at least one direct nested class matching `nestedQuery`. |
| `ClassQuery& HasEnumValues(std::initializer_list<std::pair<std::string_view, int64_t>> requiredValues)` | Matches `enum` types containing each `(name, int64Value)` constant (handles all underlying integer types `I1`..`U8`). Pass `""` or `"*"` as the name to ignore obfuscated member names! |
| `ClassQuery& HasEnumValues(std::initializer_list<int64_t> requiredValues)` | Pure numeric-value enum fingerprint — matches even when **every** enum label is obfuscated! |

#### 3. Scope, Uniqueness & Weighted Fuzzy Soft Predicates

| Signature | Semantics |
| --- | --- |
| `ClassQuery& AcrossAllImages(bool value = true)` | Overrides single-image scope and searches all loaded images via `MetadataIndex::AllClasses()`. |
| `ClassQuery& Unique(bool value = true)` | `Find()` returns invalid [Class](Class.md) unless **exactly one** candidate matches. |
| `ClassQuery& PreferFieldType(std::string_view typeName, float weight = 1.0f)` | Soft scoring hint: awards `weight` if any declared field matches `typeName`. |
| `ClassQuery& PreferMethod(MethodQuery mq, float weight = 1.0f)` | Soft scoring hint: awards `weight` if `mq.Find(cls).Valid()`. |
| `ClassQuery& PreferInherits(std::string_view parentName, float weight = 2.0f)` | Soft scoring hint: awards `weight` if any parent matches `parentName`. |
| `ClassQuery& PreferFieldCountNear(size_t targetCount, float weight = 1.0f)` | Soft scoring hint: awards `weight / (1.0f + absDiff / max(2.0f, targetCount * 0.25f))`. |

#### 4. Evaluation & Direct Execution

| Signature | Semantics |
| --- | --- |
| `[[nodiscard]] bool RequiresUnique() const noexcept` | Returns whether `Unique(true)` is set. |
| `[[nodiscard]] bool IsAcrossAllImages() const noexcept` | Returns whether `AcrossAllImages(true)` is set. |
| `[[nodiscard]] bool Matches(Class cls) const` | Returns `true` iff `cls` satisfies **all** hard & relational predicates. |
| `[[nodiscard]] float Score(Class cls) const` | Returns `0.0f` if `!Matches(cls)`. Otherwise evaluates soft predicates and returns `earnedWeight / totalWeight` in `[0.0f, 1.0f]` (returns `1.0f` if no soft predicates with `weight > 0` exist). |
| `[[nodiscard]] Class Find(Image image) const` | Searches candidates (with [MetadataIndex](MetadataIndex.md) narrowing if sharp anchors exist) in `image` (or all images if `AcrossAllImages()` or `!image.Valid()`). Respects `Unique()`. |
| `[[nodiscard]] std::vector<Class> FindAll(Image image) const` | Returns all matching classes in `image` (or all images). |
| `[[nodiscard]] ScoredClassMatch FindBest(Image image, float minScore = 0.5f, float minMargin = 0.1f) const` | Scores all matches, stable-sorts descending, populates `runnerUpScore`, and returns the winner **only** if `best.score >= minScore && best.Margin() >= minMargin`. |
| `[[nodiscard]] ScoredClassMatch FindBest(float minScore = 0.5f, float minMargin = 0.1f) const` | Cross-image overload (`FindBest(Image{}, minScore, minMargin)`). |
| `[[nodiscard]] std::vector<ScoredClassMatch> FindTopK(Image image, size_t k = 5) const` | Returns up to `k` highest-scoring matches (each with `runnerUpScore` populated from the next entry) — ideal for debugging ambiguous queries! |
| `[[nodiscard]] std::vector<ScoredClassMatch> FindTopK(size_t k = 5) const` | Cross-image overload (`FindTopK(Image{}, k)`). |

---

## Real-World Game RE & Modding Examples

### 1. Surviving 100% BeeByte Obfuscation with Relational + Subsequence + Fuzzy Scoring

Suppose a shooter obfuscated `PlayerController`, `WeaponInventory`, and `TeamSide` enum into `KDJFHGTPLMN`, `O0I1l1O0I1`, and `X9P2M7V4Q1R8`:

```cpp
#include "./SxIL2CPP_v2/api.h"

void ResolveObfuscatedGameplayTypes() {
    Sx::Image game = Sx::Image::AssemblyCSharp();
    Sx::Class monoBehaviour = Sx::Image::UnityCore().GetClass("UnityEngine", "MonoBehaviour");

    // Step 1: Identify obfuscated TeamSide enum purely by its bitmask/literal values (0, 1, 2, 255)
    Sx::Class teamEnum = Sx::ClassQuery{}
        .IsEnum(true)
        .HasEnumValues({0, 1, 2, 255})
        .Unique()
        .Find(game);

    // Step 2: Locate obfuscated PlayerController using MonoBehaviour anchor (MetadataIndex-accelerated!),
    //         field subsequence with patch-tolerant gap, generic collection inspection, and fuzzy weights!
    Sx::ClassQuery playerQ;
    playerQ.Inherits(monoBehaviour) // O(degree) CSR candidate narrowing!
           .ReferencesClass(teamEnum)
           .HasFieldSubsequence({"UnityEngine.Camera", "System.Single", "System.Single"}, /*maxGap=*/3)
           .HasField(Sx::FieldQuery{}.Type("List").GenericArg(0, "OBF_CLASS"))
           .HasMethod(Sx::MethodQuery{}.Returns("System.Void").Params({"System.Single", "UnityEngine.Vector3"}))
           .PreferFieldCountNear(28, 1.5f)
           .PreferFieldType("UnityEngine.CharacterController", 2.0f);

    Sx::ScoredClassMatch playerMatch = playerQ.FindBest(game, /*minScore=*/0.65f, /*minMargin=*/0.15f);
    if (!playerMatch) return;

    // Step 3: Navigate relationally from PlayerController to its obfuscated WeaponInventory class!
    Sx::Class inventoryCls = Sx::ClassQuery{}
        .ReferencedByFieldOf(playerMatch.klass)
        .HasFieldMultiset({{"System.Int32", 3}, {"System.Single", 2}})
        .Unique()
        .Find(game);
    (void)inventoryCls;
}
```

### 2. Plugging `ClassQuery` / `FieldQuery` / `MethodQuery` Directly Into [Mirror](Mirror.md)

```cpp
#include "./SxIL2CPP_v2/api.h"

class ObfPlayer : public Sx::Mirror<ObfPlayer> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll",
        Sx::ClassQuery{}
            .Inherits("MonoBehaviour")
            .HasFieldSubsequence({"UnityEngine.Camera", "System.Single", "System.Single"}, 3)
            .Unique());

    SX_MIRROR_FIELD(float, Health,
        Sx::FieldQuery{}
            .Type("System.Single")
            .Between(Sx::FieldQuery{}.Type("UnityEngine.Camera"),
                     Sx::FieldQuery{}.Type("System.Boolean"))
            .Nth(0));

    SX_MIRROR_METHOD(void, ApplyDamage, (float dmg, int32_t kind),
        Sx::MethodQuery{}
            .Returns("System.Void")
            .Params({"System.Single", "System.Int32"})
            .IsStatic(false)
            .Unique());
};
```

---

## Gotchas & Best Practices

> [!TIP]
> **Always Pass a `Class` Handle (Not Just a String) to `Inherits` / `Implements` / `ReferencesClass` When Possible**
> `ClassQuery::Inherits(monoBehaviourClass)` narrows candidates in $O(\text{degree})$ via [MetadataIndex](MetadataIndex.md) before running any predicate checks, whereas `ClassQuery::Inherits("MonoBehaviour")` has to scan every class in the image/domain.

> [!WARNING]
> **`Unique()` Is Evaluated *Before* `Nth()` in `FieldQuery` and `MethodQuery`**
> Never combine `.Unique()` with `.Nth(1)` — if a query produces 2 fields so you can pick index 1, `.Unique()` clears the result set first! Use `.Unique()` when you expect exactly 1 match; use `.Nth(k)` when multiple fields share the same type and you want the $k$-th occurrence.

> [!TIP]
> **Debug Failed `FindBest()` Calls With `FindTopK(img, 5)`**
> When `FindBest` returns empty because `score < minScore` or `Margin() < minMargin`, call `q.FindTopK(img, 5)` and log each `m.klass.FullName()`, `m.score`, and `m.runnerUpScore` — you will immediately see which sibling class tied with your target and which structural predicate separates them!

---

## Cross-References (XRefs)

- **Layer MOC**: [_API & Reflection MOC](_API%20&%20Reflection%20MOC.md)
- **Core Partners**: [MetadataIndex](MetadataIndex.md) · [NameClassifier](NameClassifier.md) · [Mirror](Mirror.md)
- **Reflection Targets**: [Domain](Domain.md) · [Image](Image.md) · [Class](Class.md) · [Type](Type.md) · [Field](Field.md) · [Method](Method.md)
- **Concepts & Recipes**: [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md) · [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md)
- **Caching & Tooling**: [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) · [Profile](../02%20-%20Platform%20&%20Core/Profile.md) · [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) · [Offline CLI (sx_cli)](../07%20-%20Dumpers%20Binary%20&%20Tooling/Offline%20CLI%20%28sx_cli%29.md)
