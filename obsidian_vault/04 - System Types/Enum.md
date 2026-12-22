---
title: Enum
tags:
  - system
  - enum
  - reflection
aliases:
  - Sx::System::Enum
layer: system
header: include/SxIL2CPP/System/Enum.hpp
namespace: Sx::System
platforms: [windows, linux, android, ios]
---

# `Enum` — Managed Enum Reflection & Conversion

> [!NOTE]
> **Plain-English Overview**
> `Sx::System::Enum` is a static reflection utility for inspecting, formatting, and parsing any managed C# `enum` class at runtime. It translates raw integer enum values into symbolic names (`NameOf`), parses symbolic names back to integer values (`Parse`), and enumerates all defined `(name, value)` pairs (`Values`) directly from IL2CPP static literal field metadata — with **zero managed boxing**, **zero `il2cpp_runtime_invoke` overhead**, and full support for every C# underlying integral type (`sbyte`, `byte`, `short`, `ushort`, `int`, `uint`, `long`, `ulong`).

---

> [!NOTE]
> **Memory, GC & ABI Guarantees**
> - **Zero GC allocations & zero boxing**: Reads enum literal values directly via `il2cpp_field_static_get_value()` on static `FieldAttr::Literal` fields (automatically skipping the instance backing field `value__`). Never allocates managed objects or strings on the GC heap!
> - **Underlying-type sign/width correctness**: Queries `il2cpp_class_enum_basetype()` to determine the exact `TypeEnum`:
>   - Signed (`I1`/`sbyte`, `I2`/`short`, `I4`/`int`, `I8`/`long`) values are properly **sign-extended** to `int64_t`.
>   - Unsigned (`U1`/`byte`, `Boolean`, `U2`/`ushort`, `Char`, `U4`/`uint`) values are **zero-extended** to `int64_t` (`U8`/`ulong` is bit-preserved as `int64_t`).
>   - Defaults to `TypeEnum::I4` if `il2cpp_class_enum_basetype` is unavailable.
> - **Null & non-enum safe**: Returns `{}` / `false` if `!enumClass.Valid() || !enumClass.IsEnum()`.
> - **Namespace note**: `Enum` lives in `Sx::System::Enum` (not aliased into `namespace Sx` by `include.h`).

---

## Complete Method Reference

### `Sx::System::Enum`

| Static Method | Signature | Return / Behavior |
|---|---|---|
| `NameOf` | `[[nodiscard]] static std::string NameOf(Sx::Class enumClass, int64_t value)` | Returns the first enum constant name matching `value`, or empty `std::string{}` if not found / not an enum |
| `Parse` | `[[nodiscard]] static bool Parse(Sx::Class enumClass, std::string_view name, int64_t& outValue)` | Case-sensitive exact match on constant name; writes numeric value to `outValue` and returns `true`, or `false` if not found |
| `Values` | `[[nodiscard]] static std::vector<std::pair<std::string, int64_t>> Values(Sx::Class enumClass)` | Returns all `(name, value)` static literal constants defined on `enumClass` (excluding `value__`) |

---

## Real-World C++20 Game RE/Modding Examples

### Example 1: Logging Enum Fields & Parsing Symbolic Enum Values Safely Across Game Updates

```cpp
#include "./SxIL2CPP_v2/include.h"

void InspectItemRarity(Sx::Object itemObj, Sx::Field rarityField) {
    Sx::Class rarityEnum = rarityField.Type().GetClass();

    // Read raw underlying int32_t (or int8_t/uint8_t depending on enum base type)
    int32_t rawRarity = rarityField.Get<int32_t>(itemObj);
    std::string rarityName = Sx::System::Enum::NameOf(rarityEnum, rawRarity);
    SX_LOG_INFO("Loot", "Item rarity: %s (%d)", rarityName.c_str(), rawRarity);

    // Parse by name instead of hardcoding magic numbers that shift across patches
    int64_t legendaryVal = 0;
    if (Sx::System::Enum::Parse(rarityEnum, "Legendary", legendaryVal)) {
        rarityField.Set<int32_t>(itemObj, static_cast<int32_t>(legendaryVal));
    }
}
```

### Example 2: Dumping All Enum Constants & Using Them Inside a `ManagedCallback`

```cpp
void LogAllStatesAndSubscribe(Sx::Class stateEnumCls, Sx::Event onStateChanged, Sx::Object fsmObj) {
    for (const auto& [name, val] : Sx::System::Enum::Values(stateEnumCls)) {
        SX_LOG_INFO("FSM", "  %s = %lld", name.c_str(), static_cast<long long>(val));
    }

    // Receive an Int32-backed enum directly in a zero-JIT Action<int32_t> / CreateClosure
    Sx::Class delCls = onStateChanged.AddMethod().ParamType(0).GetClass();
    auto cb = Sx::ManagedCallback::CreateClosure<void, int32_t>(
        delCls,
        [stateEnumCls](int32_t newState) {
            std::string label = Sx::System::Enum::NameOf(stateEnumCls, newState);
            SX_LOG_INFO("FSM", "Transitioned to: %s (%d)", label.c_str(), newState);
        });
    auto sub = Sx::EventSubscription::Subscribe(onStateChanged, fsmObj, std::move(cb));
}
```

---

> [!WARNING]
> **Pitfalls & Gotchas**
> - **`[Flags]` bitmask combinations**: `NameOf` matches a single exact constant value — if a `[Flags]` enum holds a bitwise OR like `CanMove | CanJump` (`3`) with no combined constant named `3`, `NameOf` returns `""`. For flags enums, iterate `Enum::Values(cls)` and test `(rawValue & val) == val`.
> - **Case sensitivity**: `Enum::Parse` performs an exact case-sensitive match against IL2CPP field names (`fieldName == name`).
> - **Alias constants**: If two enum constants share the same numeric value, `NameOf` returns the first one encountered in `enumClass.Fields()`.
> - **Underlying field width when reading via `Field::Get<T>`**: Check `enumClass`'s base type (`TypeEnum::U1` vs `I4` vs `I8`) before calling `field.Get<int32_t>()` so you don't over-read a `byte`-backed enum!

> [!TIP]
> **Performance Tip**
> `Enum::NameOf` and `Enum::Parse` scan `enumClass.Fields()` on each call. If you format an enum thousands of times per frame (e.g., ESP weapon type labels), call `Enum::Values(cls)` **once** at startup and store the mapping in a local `std::unordered_map<int64_t, std::string>` or flat array.

---

## Cross-References (XRefs)

- **System MOC**: [_System Types MOC](_System%20Types%20MOC.md)
- **Related System Types**: [TypeMap](TypeMap.md), [Action Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md), [String & SmallCStr](String%20&%20SmallCStr.md)
- **API & Core**: [Class](../03%20-%20API%20&%20Reflection/Class.md), [Field](../03%20-%20API%20&%20Reflection/Field.md), [Type](../03%20-%20API%20&%20Reflection/Type.md), [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md), [Exports](../02%20-%20Platform%20&%20Core/Exports.md), [Event](../03%20-%20API%20&%20Reflection/Event.md)
- **Tooling**: [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md), [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md), [Watch & FieldWatcher](../07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md)
