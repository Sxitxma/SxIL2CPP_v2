# Nullable, KeyValuePair & Span

`Nullable.hpp` provides layout-safe helpers for C#'s `Nullable<T>` (automatically adapting to Mono vs. CoreFX/Unity 6 field order), plus layout-matching structs for `KeyValuePair<K, V>`, `Span<T>`, and `ReadOnlySpan<T>`. They are mainly used when reading or hooking managed fields and methods that pass `T?`, dictionary pairs, or stack spans.

**Include:** `#include "./SxIL2CPP_v2/include.h"` (or `#include "./SxIL2CPP_v2/system.h"`) · **Header:** `include/SxIL2CPP/System/Nullable.hpp`

## Quick Examples

### 1. Read and write a live C# `Nullable<T>` (`T?`) field safely across Unity versions

```cpp
// Works on both Mono ({value, hasValue}) and Unity 2021.2+/Unity 6 CoreFX ({hasValue, value})
Sx::Field cdField = skillClass.Field("cooldown");
void*     rawAddr = cdField.Ptr<void>(skillObj);

Sx::System::NullableView<float> cooldown(rawAddr);
float seconds = cooldown.ValueOr(0.0f);          // Or cooldown.ToOptional() -> std::optional<float>

cooldown.Set(5.0f);                              // Writes value + sets hasValue = true
cooldown.Clear();                                // Resets to C# null
```

### 2. Value-semantic `Nullable<T>` and ECMA-335 boxing/unboxing

```cpp
// In-memory storage dynamically matches Sx::Layout().nullableHasValueFirst (Mono vs CoreFX)
auto parsed = Sx::System::Nullable<int32_t>::ReadFrom(fieldPtr);
if (parsed.HasValue()) {
    SX_LOG_INFO("Opt", "Value = %d", parsed.Value());
}

Sx::System::Nullable<int32_t> updated(42);       // Or std::nullopt / updated.Reset()
updated.WriteTo(fieldPtr);

// ECMA-335 boxing/unboxing works directly with Sx::Object::Box and Unbox:
auto unboxedOpt = boxedObj.Unbox<Sx::System::Nullable<int32_t>>(); // null -> empty, boxed int -> value
```

### 3. Read `Span<T>` and `ReadOnlySpan<T>` in a hooked method

```cpp
// Matches C# System.ReadOnlySpan<uint8_t> passed by value in hooks or direct calls
void Hook_ParsePacket(Il2CppObject* self,
                      Sx::System::ReadOnlySpan<uint8_t> packet,
                      const MethodInfo* mi) {
    if (!packet.Empty()) {
        std::span<const uint8_t> bytes = packet.AsStdSpan();
        SX_LOG_DEBUG("Net", "Packet size=%zu first=0x%02X", bytes.size(), bytes[0]);
    }
    origParsePacket(self, packet, mi);
}
```

### 4. Use `KeyValuePair<K, V>` with managed APIs

```cpp
// Layout-compatible with System.Collections.Generic.KeyValuePair<K, V>
Sx::System::KeyValuePair<Sx::String, int32_t> pair("Gold", 500);
SX_LOG_DEBUG("KVP", "%s = %d", pair.key.ToSmallUtf8().c_str(), pair.value);
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::System::NullableView<T>(void* addr)` | Non-owning view over live managed `T?` memory (`Valid`, `HasValue`, `Value`, `ValueOr`, `ToOptional`, `Set`, `Clear`). |
| `Sx::System::Nullable<T>` | Runtime-layout-matching value wrapper (`std::nullopt`, `HasValue`, `Value`, `ValueOr`, `ToOptional`, `Set`, `Reset`, `ReadFrom`, `WriteTo`) supporting `Object::Box`/`Unbox` and `TryRuntimeInvoke`. |
| `Sx::System::NullableLayout<T>` | Low-level offset/read/write helper (`HasValueFirst`, `HasValueOffset`, `ValueOffset`, `Size`, `Read`, `Write`, `Clear`). |
| `Sx::System::NullableMono<T>` / `NullableCoreFX<T>` | Explicit ABI structs when calling a known Mono or CoreFX function signature directly. |
| `Sx::System::KeyValuePair<K, V>` | Layout-compatible `{ key, value }` struct matching C# `KeyValuePair<K, V>`. |
| `Sx::System::Span<T>` / `ReadOnlySpan<T>` | Layout-compatible `{ pointer, length }` structs (`Data`, `Length`, `Empty`, `operator[]`, `begin`/`end`, `AsStdSpan`). |

## Good to Know

- Both `Nullable<T>` and `NullableView<T>` dynamically adapt to `Sx::Layout().nullableHasValueFirst` (Mono `{ value, hasValue }` vs CoreFX/Unity 2021.2+/Unity 6 `{ hasValue, value }`), and `Object::Unbox<Sx::System::Nullable<T>>()` handles ECMA-335 `Nullable<T>` unboxing automatically.
- `Span<T>` and `ReadOnlySpan<T>` are non-owning pointers into managed or native memory — never store them past the hook or call that received them.
- `NullableView<T>` and `NullableLayout<T>` require a trivially copyable `T` (primitives, enums, or value structs).

## See Also

- [`Sx::Field`](../api/Field.md)
- [`Sx::Dictionary<K, V>`](Dictionary.md)
- [`Sx::Array<T>`](Array.md)
- [`ModernTypes`](ModernTypes.md)
- [Back to All Features](../../APIReference.md)
