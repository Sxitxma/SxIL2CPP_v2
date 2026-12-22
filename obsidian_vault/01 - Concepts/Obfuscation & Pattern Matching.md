---
title: Obfuscation & Pattern Matching
tags:
  - concept
  - obfuscation
  - beebyte
  - patterns
  - query
aliases:
  - Obfuscation Strategy
  - BeeByte Survival
  - Pattern Matching
layer: Concepts
header: include/SxIL2CPP/API/Query.hpp
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Obfuscation & Pattern Matching

Modern Unity IL2CPP games routinely ship with **BeeByte**, **Obfuscator Pro**, non-ASCII Unicode symbol renaming (CJK, Cyrillic homoglyphs, zero-width characters), obfuscated `mscorlib` field names, and prefixed/suffixed or stripped `il2cpp_*` native exports.

`SxIL2CPP_v2` treats obfuscation as a **first-class architectural problem** across all layers — from binary export discovery up to declarative `Sx::Mirror` queries and offline diff tooling.

---

## The 5-Layer Obfuscation Defense Stack

```mermaid
flowchart TD
    L1["1. Export Layer: Single-Pass O(S) Affix Recovery + Optional Binary ExportRecovery"] --> L2["2. VM & BCL Layout: 3-Tier RuntimeLayout (Name -> Structural -> Fallback)"]
    L2 --> L3["3. Identifier Classification: Zero-Alloc NameClassifier + SemanticObfTag"]
    L3 --> L4["4. Graph & Structural Queries: <4 MiB CSR MetadataIndex + Query v2 + Canonical Patterns"]
    L4 --> L5["5. Update Survival: ResolveChain Fallbacks + BindingSet Health Report + Sx::Profile Hotfixes"]
```

---

## Layer 1: Obfuscated & Stripped Export Recovery

Games commonly mangle IL2CPP C exports with prefixes/suffixes (e.g., `game_il2cpp_domain_get_wasting_your_life`) or strip them completely:

1. **Built-in Single-Pass `O(S)` Affix Learner (`Core/Exports.hpp`):** When `InitOptions::allowObfuscatedExports` is `true` (default), if any required `il2cpp_*` export fails direct lookup, [Exports](../02%20-%20Platform%20&%20Core/Exports.md) walks the binary's PE / ELF / Mach-O export table **once** (`DynLib::EnumerateExports`), detects common prefix/suffix affixes from 11 canonical anchor symbols (e.g., `il2cpp_domain_get_assemblies`, `il2cpp_class_from_name`), locks the winning affix once ≥2 anchor votes include a unique anchor, replays pre-anchor buffered symbols, and resolves every remaining export in `O(1)` via a 512-bucket FNV-1a hash table.
2. **Fully Stripped Exports (`SX_ENABLE_BINARY_ANALYSIS=1`):** When exports are removed from the export directory altogether, [Binary ExportRecovery](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ExportRecovery.md) recovers core IL2CPP entrypoints via 4-stage binary analysis and feeds them into `InitOptions::customExportResolver` ([Initializer](../02%20-%20Platform%20&%20Core/Initializer.md)).

---

## Layer 2: 3-Tier Structural `RuntimeLayout`

Even when corlib (`mscorlib.dll`) or `UnityEngine.CoreModule.dll` has its private field names renamed or stripped (`_items`, `_buckets`, `m_target`, `m_CachedPtr`), `Sx::ProbeRuntimeLayout()` ([RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md)) resolves offsets through a strict **3-tier cascade**:

| Tier | `LayoutSource` | Strategy | Survives Obfuscated Field Names? |
|---|---|---|---|
| **Tier 1** | `LayoutSource::Name` | Multi-name lookup across Mono, CoreFX, and Unity 6 names (`_items` / `items`, `m_CachedPtr` / `_cachedPtr`) | No (fast path on clean builds) |
| **Tier 2** | `LayoutSource::Structural` | Matches field **type signatures & declaration order** (e.g., `List` = sole `SZARRAY` + 1st `I4` + 2nd `I4`; `Dictionary` = `SZARRAY<I4>` + `SZARRAY<ValueType>` + 4 `I4`s; `UnityObject` = sole `IntPtr`) | **Yes — 100% immune to field renaming!** |
| **Tier 3** | `LayoutSource::Fallback` | Architecture-verified (`32-bit` / `64-bit`) VM header defaults | Fallback safety net |

---

## Layer 3: `NameClassifier` & Canonical Pattern Parity

[NameClassifier](../03%20-%20API%20&%20Reflection/NameClassifier.md) inspects any UTF-8 symbol name with **zero heap allocations** and classifies it into `ObfuscationReason`:
- `NonAscii` — non-ASCII code points (CJK, symbols, control/zero-width chars)
- `ConfusableCharset` — mixed Cyrillic/Greek/homoglyph alphabets or `Il1O0` confusable runs
- `BeeBytePattern` — classic fixed-length all-uppercase BeeByte tokens (e.g. `ABCDEFGHJKL`)
- `EntropyAnomaly` — high-entropy randomized identifiers
- `UserRule` — optional custom predicate via `NameClassifier::SetCustomClassifier`

### Canonical Pattern Parity vs. Semantic Tags

- **Canonical `Pattern()`:** Replaces obfuscated type names with the literal token `"nullptr"` — maintaining **byte-for-byte parity** with [Sx::Dumper::Advanced](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) so patterns copied directly from an Advanced Dump match identically at runtime.
- **`SemanticObfTag(Class)`:** Used by [Query v2](../03%20-%20API%20&%20Reflection/Query%20v2.md) when you want richer structural discrimination without breaking canonical `Pattern()` parity — classifies obfuscated types into `"OBF_ENUM"`, `"OBF_DELEGATE"`, `"OBF_IFACE"`, `"OBF_STRUCT"`, or `"OBF_CLASS"`.

---

## Layer 4: `<4 MiB` `MetadataIndex` & Relational/Fuzzy `Query v2`

Instead of scanning every class linearly on every lookup, [MetadataIndex](../03%20-%20API%20&%20Reflection/MetadataIndex.md) builds a lazy, thread-safe **Compressed Sparse Row (CSR)** inverted metadata graph (typically `<4 MiB` even on 30,000+ class games) indexing:
- Inheritance (`DerivedClasses`)
- Interface implementations (`Implementers`)
- Field-type references (`ClassesWithFieldOfType`)
- Nested declaring classes (`NestedClassesOf`)

[Query v2](../03%20-%20API%20&%20Reflection/Query%20v2.md) (`ClassQuery`, `FieldQuery`, `MethodQuery`) leverages `MetadataIndex` to express **name-independent structural fingerprints**:

```cpp
// Locate an obfuscated Player class purely by inheritance, field multiset, and graph edges:
Sx::Class playerCls = Sx::ClassQuery{}
    .Inherits("UnityEngine.MonoBehaviour")
    .HasFieldMultiset({ {"Single", 2}, {"Int32", 1}, {"String", 1} })
    .HasFieldSubsequence({ "Single", "Single", "Int32" }, /*maxGap=*/2)
    .HasMethod(Sx::MethodQuery{}.Returns("Void").Params({"Single"}).IsVirtual(false))
    .Unique()
    .Find(Sx::Domain::Current().FindImage("Assembly-CSharp.dll"));

// Locate an obfuscated Health field anchored between two recognizable fields:
Sx::Field healthField = Sx::FieldQuery{}
    .Type("Single")
    .Between(
        Sx::FieldQuery{}.Type("String"),
        Sx::FieldQuery{}.Type("Int32"))
    .Unique()
    .Find(playerCls);
```

When a game patch shifts field counts slightly, **fuzzy weighted scoring** (`PreferFieldType`, `PreferMethod`, `PreferInherits`, `PreferFieldCountNear`) paired with `FindBest(image, minScore, minMargin)` returns a `ScoredClassMatch` that only accepts a match when its margin over the runner-up exceeds `minMargin` — preventing silent false positives!

---

## Layer 5: Patch-Day Survival (`ResolveChain`, `BindingSet`, `Profile`, `sx_cli`)

Combine runtime fallback chains with offline tooling for zero-downtime game updates:
1. **`ResolveChain` / `.Or(...)`:** Attach ordered fallbacks (exact name → structural `ClassQuery` → fuzzy `FindBest`) to `BoundClass`, `BoundField<T>`, and `BoundMethod<Sig>` ([Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md)).
2. **`BindingSet::ResolveAll()`:** Validates every binding at startup, checks C++ vs. IL2CPP ABI compatibility, and prints a `BindingHealthReport` listing the **top-3 closest candidate** classes/fields/methods for any broken binding.
3. **`Sx::Profile` (`SX_ENABLE_PROFILES=1`):** Caches resolved bindings per `ModuleBuildId` for instant cold start and accepts metadata-validated JSON hotfix overrides without recompiling ([Profile](../02%20-%20Platform%20&%20Core/Profile.md)).
4. **Offline `sx_cli.py diff`:** Diffs two `Sx::Dumper` JSON dumps across game updates to generate ready-to-use override maps ([Offline CLI (sx_cli)](../07%20-%20Dumpers%20Binary%20&%20Tooling/Offline%20CLI%20%28sx_cli%29.md)).

---

## Pitfalls & Best Practices

> [!TIP]
> **Always Use `.Unique()` on Structural Queries**
> Without `.Unique()`, `.Find()` returns the first matching candidate. If a game patch adds a second class with similar fields, `.Unique()` fails loudly (`Class{}` / invalid handle) so `BindingHealthReport` alerts you instead of silently corrupting the wrong class's memory!

> [!WARNING]
> **Never Mix `Pattern()` Strings with `SemanticObfTag` Tokens**
> `FieldQuery::Pattern(...)` and `MethodQuery::Pattern(...)` match against canonical dump patterns (`"nullptr"` for obfuscated types), matching `AdvancedDumper`'s Pattern Collision Linter. Use `HasField` / `TypeMatches` / `ReferencedByFieldOf` when you need relational class predicates.

---

## Cross-References (XRefs)

- **Core Support:** [Exports](../02%20-%20Platform%20&%20Core/Exports.md) · [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md) · [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) · [Profile](../02%20-%20Platform%20&%20Core/Profile.md) · [Env](../02%20-%20Platform%20&%20Core/Env.md)
- **Reflection & Query Engine:** [NameClassifier](../03%20-%20API%20&%20Reflection/NameClassifier.md) · [MetadataIndex](../03%20-%20API%20&%20Reflection/MetadataIndex.md) · [Query v2](../03%20-%20API%20&%20Reflection/Query%20v2.md) · [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md)
- **Dumpers & Binary Recovery:** [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) · [Offline CLI (sx_cli)](../07%20-%20Dumpers%20Binary%20&%20Tooling/Offline%20CLI%20%28sx_cli%29.md) · [Binary ExportRecovery](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ExportRecovery.md)
- **Recipe:** [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md)
