# Sx::System::Enum

`Sx::System::Enum` provides static reflection helpers to convert between C# enum constant names and their integer values. It is mainly used to look up enum values by name, print readable enum labels in logs/UI, and list every member of a managed enum at runtime.

**Include:** `#include "./SxIL2CPP_v2/include.h"` (or `#include "./SxIL2CPP_v2/system.h"`) · **Header:** `include/SxIL2CPP/System/Enum.hpp`

## Quick Examples

### 1. Convert a C# enum value to its name (`NameOf`)

```cpp
Sx::Class dmgClass = Sx::Image::AssemblyCSharp().GetClass("Game", "DamageType");
int32_t rawType = hitObj.GetField<int32_t>("damageType");

std::string label = Sx::System::Enum::NameOf(dmgClass, rawType);
if (!label.empty()) {
    SX_LOG_INFO("Combat", "Hit type: %s (%d)", label.c_str(), rawType);
}
```

### 2. Look up an enum's numeric value by name (`Parse`)

```cpp
Sx::Class keyCodeCls = Sx::Image::UnityCore().GetClass("UnityEngine", "KeyCode");
int64_t spaceCode = 0;

if (Sx::System::Enum::Parse(keyCodeCls, "Space", spaceCode)) {
    bool down = getKeyDownMethod.Invoke<bool>(static_cast<int32_t>(spaceCode));
    SX_LOG_DEBUG("Input", "Space=%lld down=%d", (long long)spaceCode, down);
}
```

### 3. List all constants in a managed enum (`Values`)

```cpp
Sx::Class stateCls = Sx::Image::AssemblyCSharp().GetClass("Game", "MatchState");
for (const auto& [name, value] : Sx::System::Enum::Values(stateCls)) {
    SX_LOG_DEBUG("Enum", "%s = %lld", name.c_str(), (long long)value);
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::System::Enum::NameOf(enumClass, value)` | Returns the constant name matching `value` as `std::string`, or empty string if not found. |
| `Sx::System::Enum::Parse(enumClass, name, outValue)` | Finds the constant with exact name `name`, writes its integer value to `outValue`, and returns `true`. |
| `Sx::System::Enum::Values(enumClass)` | Returns `std::vector<std::pair<std::string, int64_t>>` of every named constant in `enumClass`. |

## Good to Know

- All underlying C# enum storage types (`byte`, `sbyte`, `short`, `ushort`, `int`, `uint`, `long`, `ulong`) are detected automatically via `il2cpp_class_enum_basetype` and returned as `int64_t`.
- `Parse` does an exact case-sensitive match against metadata field names, and all three methods return safely if `enumClass` is invalid or not an enum (`!enumClass.IsEnum()`).
- For `[Flags]` bitmask enums with combined values (like `A | B`), `NameOf` only matches single named constants; iterate `Values()` to check individual bit flags.

## See Also

- [`Sx::Class`](../api/Class.md)
- [`Sx::Field`](../api/Field.md)
- [`Sx::Type`](../api/Type.md)
- [`TypeMap`](TypeMap.md)
- [Back to All Features](../../APIReference.md)
