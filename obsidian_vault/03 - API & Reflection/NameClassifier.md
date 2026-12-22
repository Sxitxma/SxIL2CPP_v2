---
title: NameClassifier
tags:
  - api
  - reflection
  - obfuscation
  - beebyte
  - heuristics
  - il2cpp
aliases:
  - Sx::NameClassifier
  - Sx::ObfuscationReason
  - Sx::IsLikelyObfuscated
  - Sx::SemanticObfTag
layer: api
header: include/SxIL2CPP/API/NameClassifier.hpp
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# `Sx::NameClassifier`

## Plain-English Overview

`Sx::NameClassifier` is SxIL2CPP_v2's **zero-allocation obfuscation detector and semantic type tagger**. Legacy tools only flagged non-ASCII/Unicode symbol names (`\u200B`, CJK blocks, control bytes), which completely missed modern ASCII-only obfuscators like **BeeByte** (`KDJFHGTPLMN`), **Obfuz / ConfuserEx confusable charsets** (`O0I1l1O0I1`), **random hex hashes** (`Class_a7f3c9e1b2d4`), and **high-entropy alphanumeric gibberish** (`xK9mP2vQ7nR4`).

`NameClassifier` classifies any class, field, method, or nested path name in a single zero-heap-allocation pass and also maps any [Class](Class.md) to one of five canonical semantic category tags (`OBF_ENUM`, `OBF_DELEGATE`, `OBF_IFACE`, `OBF_STRUCT`, `OBF_CLASS`) consumed natively by [Query v2](Query%20v2.md) — while deliberately **preserving** `Sx::IsObfuscated` ([Type](Type.md)) as strict non-ASCII so `Field::Pattern()` / `Method::Pattern()` keep 100% parity with AdvancedDumper's `"nullptr"` format!

---

## Header, Umbrella & Memory Layout

```cpp
#include "include/SxIL2CPP/API/NameClassifier.hpp"  // Direct header
#include "./SxIL2CPP_v2/api.h"                      // Reflection layer umbrella
#include "./SxIL2CPP_v2/include.h"                  // Full library umbrella
```

| Property | Details |
| --- | --- |
| **Namespace** | `Sx` (static utility class + free-function wrappers) |
| **Heap Allocations** | **Zero** — operates purely on `std::string_view` slices and a `constexpr` 104-byte English/C# bigram bitmask table (`kCommonBigrams[26]`). |
| **Inherits `ManagedHandleTag`?** | **No** |
| **Custom Hook & Teardown** | `SetCustomClassifier` uses a lock-free `std::atomic<bool>` fast path (zero mutex overhead when unset) and auto-clears on `Sx::Shutdown()` via [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md). |

---

## Complete Function & Method Reference

### `Sx::ObfuscationReason` Enum & Callback Alias

```cpp
enum class ObfuscationReason : uint8_t {
    None              = 0,
    NonAscii,
    ConfusableCharset,
    BeeBytePattern,
    EntropyAnomaly,
    UserRule,
};

using CustomNameClassifier = bool (*)(std::string_view name, void* userData);
```

### `Sx::NameClassifier` Static Methods & Free Functions

| Signature | Description |
| --- | --- |
| `[[nodiscard]] static ObfuscationReason Classify(std::string_view name) noexcept` | Runs the full zero-allocation classification pipeline (details below) and returns the first triggered `ObfuscationReason`, or `ObfuscationReason::None` if the identifier looks clean. |
| `[[nodiscard]] static bool IsLikelyObfuscated(std::string_view name) noexcept` | Returns `Classify(name) != ObfuscationReason::None`. |
| `static void SetCustomClassifier(CustomNameClassifier fn, void* userData = nullptr) noexcept` | Registers a game-specific custom rule evaluated **first** (returns `ObfuscationReason::UserRule` when `fn(name, userData)` returns `true`). Exceptions thrown by `fn` are caught safely. Auto-cleared on `Sx::Shutdown()`. |
| `static void ClearCustomClassifier() noexcept` | Unregisters any custom classifier callback and resets the atomic fast-path flag. |
| `[[nodiscard]] static std::string_view SemanticObfTag(Class cls) noexcept` | Classifies a valid [Class](Class.md) into its structural semantic tag (evaluated in strict precedence order):<br>1. `cls.IsEnum()` -> `"OBF_ENUM"`<br>2. Derives from `System.Delegate` / `System.MulticastDelegate` -> `"OBF_DELEGATE"`<br>3. `cls.IsInterface()` -> `"OBF_IFACE"`<br>4. `cls.IsValueType()` -> `"OBF_STRUCT"`<br>5. Otherwise -> `"OBF_CLASS"`<br>Returns empty `std::string_view{}` if `!cls.Valid()`. |
| `[[nodiscard]] bool IsLikelyObfuscated(std::string_view name) noexcept` | Free-function convenience wrapper calling `NameClassifier::IsLikelyObfuscated(name)`. |
| `[[nodiscard]] std::string_view SemanticObfTag(Class cls) noexcept` | Free-function convenience wrapper calling `NameClassifier::SemanticObfTag(cls)`. |

---

## Classification Pipeline Details (`src/API/NameClassifier.cpp`)

`NameClassifier::Classify(name)` evaluates signals in exact priority order, minimizing false positives on legitimate C# / Unity names:

1. **Custom User Rule (`UserRule`)** — If `SetCustomClassifier` is registered and returns `true`.
2. **Non-ASCII / Control Bytes (`NonAscii`)** — Any byte `< 0x20` or `>= 0x7F` (catches Unicode/CJK/invisible-character obfuscators immediately).
3. **Constructor Whitelist (`None`)** — Exact `".ctor"` and `".cctor"` always pass as unobfuscated.
4. **Path Segmentation** — Splits qualified/nested names on `.`, `/`, and `+` without allocating; each segment strips trailing generic arity (`` `1 ``, `` `2 ``), unwraps compiler-generated names (`<Health>k__BackingField` -> checks `Health`; `<>c` -> `None`), and checks after stripping common C#/Unity prefixes (`remove_`, `raise_`, `get_`, `set_`, `add_`, `op_`, `m_`, `s_`, `k_`, `g_`, `_`) as well as underscore-delimited subtokens of length $\ge 6$ (`Class_a7f3c9e1b2d4`, `Field_KDJFHGTPLMN`):
   - **`ConfusableCharset`**: Token length $\ge 6$ made exclusively of `O`, `0`, `o`, `I`, `l`, `1`, `i`, `_` (with at least one non-underscore).
   - **`BeeBytePattern`**: All-uppercase ASCII `[A-Z]{10,}` triggering any of:
     - $\ge 90\%$ strict consonants, or $\ge 82\%$ strict consonants with consonant run $\ge 4$ and common bigram share $< 75\%$;
     - $\ge 78\%$ semi-consonants (excluding `Y`) with consonant run $\ge 4$ and common bigram share $< 65\%$;
     - Consonant run $\ge 5$ with common bigram share $< 70\%$;
     - Common English/C# bigram share $< 45\%$.
   - **`EntropyAnomaly`**:
     - Random hex hashes: length $\ge 10$, all hex, $\ge 2$ digits & $\ge 2$ hex letters, with $\ge 3$ digit/alpha transitions (or length $\ge 16$ with $\ge 3$ each);
     - Random alphanumeric interleaving: length $\ge 8$, $\ge 4$ digit/alpha transitions, Shannon entropy $\ge 2.85$ bits;
     - Random mixed-case / pure-alpha gibberish: length $\ge 10$ ($\ge 10$ letters), high Shannon entropy ($\ge 3.0$ / $\ge 3.10$) paired with excessive case flips or low common bigram ratio ($< 55\%$ / $< 38\%$).

---

## Real-World Game RE & Modding Examples

### 1. Auditing an Assembly's Obfuscator Style & Registering a Custom Prefix Rule

```cpp
#include "./SxIL2CPP_v2/api.h"
#include <cstdio>

// Suppose a custom studio obfuscator renames classes to "OBF_004921" or "SYM_99213":
static bool StudioObfRule(std::string_view name, void*) {
    return name.starts_with("OBF_") || name.starts_with("SYM_");
}

void AuditAssemblyObfuscation() {
    Sx::NameClassifier::SetCustomClassifier(&StudioObfRule);

    size_t counts[6]{};
    Sx::Image::AssemblyCSharp().ForEachClass([&](Sx::Class cls) {
        auto reason = Sx::NameClassifier::Classify(cls.Name());
        ++counts[static_cast<size_t>(reason)];
    });

    std::printf("Clean=%zu NonAscii=%zu Confusable=%zu BeeByte=%zu Entropy=%zu UserRule=%zu\n",
                counts[0], counts[1], counts[2], counts[3], counts[4], counts[5]);
}
```

### 2. Combining `SemanticObfTag` With [Query v2](Query%20v2.md)

```cpp
#include "./SxIL2CPP_v2/api.h"

Sx::Class FindObfuscatedCombatController(Sx::Image game) {
    // Match a class holding an obfuscated enum, an obfuscated delegate callback,
    // and an obfuscated struct state — regardless of what random names the obfuscator picked!
    Sx::ClassQuery q;
    q.Inherits("MonoBehaviour")
     .HasFieldType("OBF_ENUM")
     .HasFieldType("OBF_DELEGATE")
     .HasFieldType("OBF_STRUCT")
     .HasMethod(Sx::MethodQuery{}.Returns("System.Void").Params({"OBF_CLASS", "System.Single"}));

    return q.Find(game);
}
```

---

## Gotchas & Best Practices

> [!NOTE]
> **Two Different Obfuscation Functions — Know Which One to Call!**
> - **`Sx::IsObfuscated(sv)`** (in [Type.hpp](Type.md)): strictly checks non-ASCII/control bytes only. Used by `Field::Pattern()`, `Method::Pattern()`, and `Type::PatternFullName()` so AdvancedDumper `"nullptr"` patterns never change unexpectedly.
> - **`Sx::IsLikelyObfuscated(sv)` / `Sx::NameClassifier::Classify(sv)`** (in `NameClassifier.hpp`): full multi-heuristic detector covering BeeByte, Confusable, Entropy, Non-ASCII, and Custom rules!

> [!WARNING]
> **Semantic Tags Match *Category*, Not Obfuscation Status**
> Notice that `NameClassifier::SemanticObfTag(cls)` returns `"OBF_ENUM"` / `"OBF_DELEGATE"` / `"OBF_IFACE"` / `"OBF_STRUCT"` / `"OBF_CLASS"` for **any** valid class of that kind (whether its name is scrambled or not). That makes `OBF_*` tags inside [Query v2](Query%20v2.md) behave as resilient structural category wildcards that keep working even if a future build partially de-obfuscates or re-obfuscates a type!

> [!TIP]
> **Keep `CustomNameClassifier` Callbacks Fast & Lock-Free**
> If you install a custom classifier via `SetCustomClassifier`, it runs on every `Classify()` call (including during full-assembly dumps). Avoid heap allocations or regex engines inside your callback!

---

## Cross-References (XRefs)

- **Layer MOC**: [_API & Reflection MOC](_API%20&%20Reflection%20MOC.md)
- **Direct Partners**: [Query v2](Query%20v2.md) · [Type](Type.md) · [Class](Class.md)
- **Concepts & Recipes**: [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md) · [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md)
- **Core Dependencies**: [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md)
- **Tooling**: [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) · [Offline CLI (sx_cli)](../07%20-%20Dumpers%20Binary%20&%20Tooling/Offline%20CLI%20%28sx_cli%29.md) · [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md)
