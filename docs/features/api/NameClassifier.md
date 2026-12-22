# Sx::NameClassifier

`Sx::NameClassifier` is a zero-allocation detector that spots both Unicode and ASCII obfuscated IL2CPP names (such as BeeByte, `Il1O0o` confusables, and random high-entropy strings). It is mainly used by dumpers, resolvers, and `Sx::ClassQuery` to tell real C# names apart from obfuscated ones and group hidden types by kind.

Include: `#include "./SxIL2CPP_v2/api.h"` (or `#include "./SxIL2CPP_v2/include/SxIL2CPP/API/NameClassifier.hpp"`) · Header: `include/SxIL2CPP/API/NameClassifier.hpp`

## Quick Examples

### 1. Check whether a class or member name is obfuscated and why

```cpp
Sx::ObfuscationReason reason = Sx::NameClassifier::Classify(cls.Name());
if (reason != Sx::ObfuscationReason::None) {
    SX_LOG_INFO("Obf", "Obfuscated class (reason=%u): %s",
                static_cast<unsigned>(reason), cls.FullName().c_str());
}

// Short helper for quick yes/no checks
bool hidden = Sx::IsLikelyObfuscated(field.Name());
```

### 2. Register a custom studio-specific obfuscation rule

```cpp
bool MyGameRule(std::string_view name, void*) {
    return name.starts_with("OBF_") || name.starts_with("GClass");
}

Sx::NameClassifier::SetCustomClassifier(&MyGameRule);
// Classify("GClass104") now returns Sx::ObfuscationReason::UserRule

// Remove when no longer needed (also cleared automatically on Sx::Shutdown())
Sx::NameClassifier::ClearCustomClassifier();
```

### 3. Get a stable category tag for an obfuscated class

```cpp
for (const Sx::Field& f : playerCls.Fields()) {
    Sx::Class fieldCls = f.GetType().GetClass();
    if (fieldCls && Sx::IsLikelyObfuscated(fieldCls.Name())) {
        std::string_view tag = Sx::SemanticObfTag(fieldCls);
        // tag is "OBF_ENUM", "OBF_DELEGATE", "OBF_IFACE", "OBF_STRUCT", or "OBF_CLASS"
        SX_LOG_INFO("Obf", "Field offset 0x%zx -> %.*s",
                    f.Offset(), (int)tag.size(), tag.data());
    }
}
```

## Key APIs

| API | What it does |
|---|---|
| `NameClassifier::Classify(name)` | Returns `ObfuscationReason` (`None`, `NonAscii`, `ConfusableCharset`, `BeeBytePattern`, `EntropyAnomaly`, `UserRule`) |
| `NameClassifier::IsLikelyObfuscated(name)` | Returns `true` if `Classify(name) != ObfuscationReason::None` |
| `NameClassifier::SetCustomClassifier(fn, userData)` | Registers a custom callback checked before built-in rules |
| `NameClassifier::ClearCustomClassifier()` | Clears the active custom classifier callback |
| `NameClassifier::SemanticObfTag(cls)` | Returns `"OBF_ENUM"`, `"OBF_DELEGATE"`, `"OBF_IFACE"`, `"OBF_STRUCT"`, or `"OBF_CLASS"` |
| `Sx::IsLikelyObfuscated(name)` / `Sx::SemanticObfTag(cls)` | Convenience free functions forwarding to `NameClassifier` |

## Good to Know

- `Classify()` makes zero heap allocations, understands C# prefixes (`get_`, `set_`, `m_`) and compiler names (`<Health>k__BackingField`), and treats `.ctor`/`.cctor` as normal.
- Any custom callback set with `SetCustomClassifier()` is automatically cleared on `Sx::Shutdown()` via `CacheRegistry`.
- `SemanticObfTag()` is for obfuscation-safe matching and does not alter `Field::Pattern()` / `Method::Pattern()` strings (which use `Sx::IsObfuscated()` from `API/Type.hpp`).

## See Also

- [Query Builders](Query.md) — Finding obfuscated classes, fields, and methods by structure
- [Sx::Type](Type.md) — `Sx::IsObfuscated()` and `Sx::PatternFormat()` for dumper patterns
- [Sx::Class](Class.md) — Inspecting classes classified as obfuscated
- [Dumper](../tooling/Dumper.md) — Generating patterns and dumps for obfuscated games
- [Back to All Features](../../APIReference.md)
