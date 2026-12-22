# Query Builders (`ClassQuery`, `FieldQuery`, `MethodQuery`)

`Query.hpp` provides fluent builders (`Sx::ClassQuery`, `Sx::FieldQuery`, `Sx::MethodQuery`) and weighted fuzzy scoring (`Sx::ScoredClassMatch`) to locate IL2CPP classes, fields, and methods by structure instead of fragile symbol names. It is mainly used to survive BeeByte obfuscation and game updates without hardcoding offsets.

Include: `#include "./SxIL2CPP_v2/api.h"` (or `#include "./SxIL2CPP_v2/include/SxIL2CPP/API/Query.hpp"`) · Header: `include/SxIL2CPP/API/Query.hpp`

## Quick Examples

### 1. Find an obfuscated class by its base type and field layout

```cpp
Sx::Image game = Sx::Image::AssemblyCSharp();
Sx::Class playerCls = Sx::ClassQuery{}
    .Inherits("UnityEngine.MonoBehaviour")
    .FieldCountRange(10, 45)
    .HasFieldMultiset({ { "Single", 3 }, { "Boolean", 2 } })
    .HasFieldSubsequence({ "Transform", "Single", "Single" }, /*maxGap=*/3)
    .Unique()
    .Find(game);
```

### 2. Find a method by signature and a field by its neighbors

```cpp
Sx::Method takeDamage = playerCls.FindMethod(
    Sx::MethodQuery{}
        .Returns("Void")
        .Params({ "Single", "Boolean" })
        .IsStatic(false)
        .Unique());

Sx::Field ammoField = weaponCls.FindField(
    Sx::FieldQuery{}
        .Type("Int32")
        .Between(Sx::FieldQuery{}.Type("Single"), Sx::FieldQuery{}.Type("Boolean"))
        .Nth(0));
```

### 3. Score candidates with `FindTopK` and pick the winner with `FindBest`

```cpp
Sx::ClassQuery q = Sx::ClassQuery{}
    .Inherits("UnityEngine.MonoBehaviour")
    .PreferFieldType("UnityEngine.Camera", 2.0f)
    .PreferMethod(Sx::MethodQuery{}.Returns("Void").ContainsParamType("Single"), 2.0f)
    .PreferFieldCountNear(20, 1.0f);

for (const Sx::ScoredClassMatch& cand : q.FindTopK(game, 5)) {
    SX_LOG_INFO("Query", "%s -> score=%.2f (margin=%.2f)",
                cand.klass.FullName().c_str(), cand.score, cand.Margin());
}
Sx::ScoredClassMatch best = q.FindBest(game, /*minScore=*/0.60f, /*minMargin=*/0.15f);
```

## Key APIs

| API | What it does |
|---|---|
| `ClassQuery` (type & hierarchy) | `Namespace`, `Name`, `Inherits`, `Implements`, `IsEnum`, `IsValueType`, `IsInterface`, `IsAbstract` |
| `ClassQuery` (members & enums) | `HasFieldType`, `HasField`, `HasFieldCount`, `FieldCountRange`, `HasFieldMultiset`, `HasFieldSubsequence`, `HasMethod`, `HasEnumValues` |
| `ClassQuery` (relations & scope) | `ReferencedByFieldOf`, `ReferencesClass`, `DeclaringClass`, `HasNested`, `AcrossAllImages`, `Unique` |
| `ClassQuery` (fuzzy & run) | `PreferFieldType`, `PreferMethod`, `PreferInherits`, `PreferFieldCountNear` · `Find`, `FindAll`, `FindBest`, `FindTopK`, `Matches`, `Score` |
| `FieldQuery` | `Name`, `Type`, `TypeClass`, `TypeMatches`, `GenericArg`, `IsStatic`, `Offset`, `Access`, `Pattern`, `PatternContains`, `Between`, `Nth`, `Unique` · `Find`, `FindAll`, `Matches` |
| `MethodQuery` | `Name`, `Returns`, `ReturnsClass`, `Params`, `ParamCount`, `ParamCountRange`, `ContainsParamType`, `IsStatic`, `IsVirtual`, `Access`, `Pattern`, `PatternContains`, `Nth`, `Unique` · `Find`, `FindAll`, `Matches` |
| `ScoredMatch<T>` (`ScoredClassMatch`) | Holds `klass`, `score`, `runnerUpScore`, `Margin()`, `Valid()`, `operator bool()` |

## Good to Know

- Add `.Unique()` whenever you expect one exact target — if more than one candidate matches, `Find()` returns an invalid handle instead of binding the wrong class or member.
- `FindBest(img, minScore, minMargin)` returns invalid when the top candidate scores below `minScore` or does not beat #2 by at least `minMargin`; print `FindTopK(img, 5)` while tuning weights.
- Passing a `Sx::Class` handle to `Inherits(cls)`, `Implements(iface)`, `ReferencesClass(cls)`, or `DeclaringClass(cls)` narrows candidates through `Sx::MetadataIndex` instead of scanning every class.

## See Also

- [Sx::MetadataIndex](MetadataIndex.md) — Reverse class graph that speeds up relational queries
- [Sx::NameClassifier](NameClassifier.md) — Detecting obfuscated names and semantic tags
- [Sx::Domain](Domain.md) — Running cross-image `FindClass` / `FindBestClass` queries
- [Sx::Mirror](Mirror.md) — Binding `ClassQuery`, `FieldQuery`, and `MethodQuery` directly into typed structs
- [Bindings](../core/Bindings.md) — Fallback chains and startup health reports
- [Back to All Features](../../APIReference.md)
