---
title: Nullable & Span
tags:
  - system
  - nullable
  - span
  - keyvaluepair
  - abi
aliases:
  - Nullable
  - NullableView
  - NullableLayout
  - NullableMono
  - NullableCoreFX
  - KeyValuePair
  - Span
  - ReadOnlySpan
layer: system
header: include/SxIL2CPP/System/Nullable.hpp
namespace: Sx::System
platforms: [windows, linux, android, ios]
---

# `Nullable<T>`, `NullableView<T>`, `KeyValuePair<K, V>` & `Span<T>` / `ReadOnlySpan<T>`

> [!NOTE]
> **Plain-English Overview**
> `Nullable.hpp` provides layout-accurate C++20 value structs and memory views for four ubiquitous .NET BCL structs:
> 1. **``System.Nullable`1<T>``** (`Nullable<T>`, `NullableMono<T>`, `NullableCoreFX<T>`, `NullableLayout<T>`, `NullableView<T>`): Solves one of the nastiest cross-Unity ABI traps — Mono/.NET 4.x stores `{ T value; bool hasValue; }` while Unity 2021.2+/Unity 6 CoreFX flips it to `{ bool hasValue; T value; }`!
> 2. **``System.Collections.Generic.KeyValuePair`2<K, V>``** (`KeyValuePair<K, V>`)
> 3. **``System.Span`1<T>``** (`Span<T>`)
> 4. **``System.ReadOnlySpan`1<T>``** (`ReadOnlySpan<T>`)

---

> [!NOTE]
> **Memory, GC & ABI Guarantees**
> - **Cross-Unity `Nullable<T>` ABI Protection**: During `Sx::Init()`, [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md) probes ``System.Nullable`1``'s actual field offsets and sets `Sx::Layout().nullableHasValueFirst`:
>   - **Mono / .NET 4.x** (`nullableHasValueFirst == false`): `{ T value; bool hasValue; }` (`NullableMono<T>`).
>   - **Unity 2021.2+ / Unity 6 CoreFX** (`nullableHasValueFirst == true`): `{ bool hasValue; T value; }` (`NullableCoreFX<T>`).
>   - `static_assert` verifies `sizeof(NullableMono<int32_t>) == sizeof(int32_t) + alignof(int32_t)` and `sizeof(NullableCoreFX<int32_t>) == sizeof(int32_t) + alignof(int32_t)`.
> - **`NullableLayout<T>` & `NullableView<T>`** enforce `std::is_trivially_copyable_v<T>` and use strict-aliasing-safe `std::memcpy` / `std::memset` at the runtime-probed offsets (`HasValueOffset()`, `ValueOffset()`).
> - **`Span<T>` / `ReadOnlySpan<T>`**: Match ``System.Span`1<T>`` / ``System.ReadOnlySpan`1<T>`` (`{ pointer, int32_t length }`) as ref-struct ABI values passed directly in hooked IL2CPP method signatures and bridge zero-copy to C++20 `std::span<T>` / `std::span<const T>` via `.AsStdSpan()`.
> - **Zero GC overhead**: All types in `Nullable.hpp` are plain stack/inline value structs or raw memory views (not `ManagedHandle`s).
> - **Namespace note**: These types live in `Sx::System::*` (not hoisted into `namespace Sx` by `include.h`).

---

## Complete Struct, Class & Method Reference

### 1. Explicit ABI Structs: `NullableMono<T>` & `NullableCoreFX<T>`

```cpp
template <typename T>
struct NullableMono {
    T    value{};
    bool hasValue = false;
};

template <typename T>
struct NullableCoreFX {
    bool hasValue = false;
    T    value{};
};
```

Use these directly only when writing a hook for a known single-runtime game target where you need by-value register ABI matching. For cross-Unity portable memory reads/writes, use `NullableLayout<T>`, `NullableView<T>`, or `Nullable<T>::ReadFrom/WriteTo`.

---

### 2. `Sx::System::NullableLayout<T>` (Requires `std::is_trivially_copyable_v<T>`)

| Static Method | Signature | Description |
|---|---|---|
| `HasValueFirst()` | `[[nodiscard]] static bool HasValueFirst() noexcept` | Returns `Sx::Layout().nullableHasValueFirst` |
| `HasValueOffset()` | `[[nodiscard]] static size_t HasValueOffset() noexcept` | `0` on CoreFX, `sizeof(T)` on Mono |
| `ValueOffset()` | `[[nodiscard]] static size_t ValueOffset() noexcept` | `alignof(T)` on CoreFX, `0` on Mono |
| `Size()` | `[[nodiscard]] static size_t Size() noexcept` | `sizeof(T) + alignof(T)` |
| `ReadHasValue(addr)` | `[[nodiscard]] static bool ReadHasValue(const void* addr) noexcept` | Null-safe read of the `hasValue` byte |
| `ReadValue(addr)` | `[[nodiscard]] static T ReadValue(const void* addr) noexcept` | Null-safe `memcpy` of `T` at `ValueOffset()` |
| `Read(addr)` | `[[nodiscard]] static std::optional<T> Read(const void* addr) noexcept` | Returns `std::nullopt` if null/empty, else `ReadValue(addr)` |
| `Write(addr, val)` | `static void Write(void* addr, const T& val) noexcept` | Writes `val` at `ValueOffset()`, then sets `hasValue = 1` |
| `Clear(addr)` | `static void Clear(void* addr) noexcept` | Zeroes `Size()` bytes (clears both `hasValue` and `value`) |

---

### 3. `Sx::System::NullableView<T>` (Requires `std::is_trivially_copyable_v<T>`)

Non-owning runtime-layout-aware view over live managed memory storing ``System.Nullable`1<T>``.

| Member | Signature | Description |
|---|---|---|
| Constructors | `constexpr NullableView() noexcept = default`<br>`constexpr explicit NullableView(void* addr) noexcept` | Wraps raw address of a `Nullable<T>` field or array slot |
| `Valid()` | `[[nodiscard]] constexpr bool Valid() const noexcept` | `addr_ != nullptr` |
| `HasValue()` / `operator bool()` | `[[nodiscard]] bool HasValue() const noexcept` | Reads live `hasValue` using `NullableLayout<T>` |
| `Value()` | `[[nodiscard]] T Value() const noexcept` | Reads live `value` |
| `ValueOr(fallback)` | `[[nodiscard]] T ValueOr(const T& fallback) const noexcept` | Returns `Value()` if `HasValue()`, else `fallback` |
| `ToOptional()` | `[[nodiscard]] std::optional<T> ToOptional() const noexcept` | Converts directly to C++ `std::optional<T>` |
| `Set(val)` | `void Set(const T& val) const noexcept` | Writes `val` and sets `hasValue = 1` in live memory |
| `Clear()` | `void Clear() const noexcept` | Clears managed nullable to `null` |

---

### 4. `Sx::System::Nullable<T>`

Runtime-layout-aware value wrapper for ``System.Nullable`1<T>`` (`alignas(alignof(T)) uint8_t storage[sizeof(T) + alignof(T)]`). Its internal byte representation dynamically matches `Sx::Layout().nullableHasValueFirst` (`{bool hasValue, pad, T value}` on CoreFX / Unity 2021.2+ / Unity 6, and `{T value, bool hasValue, pad}` on Mono / .NET 4.x), and integrates with `TypeMapTraits<Nullable<T>>` (`ModernTypes.hpp`) and ECMA-335 boxing/unboxing (`Object::Box` / `Object::Unbox` / `Method::TryRuntimeInvoke` / `BoundMethod::TryInvoke`).

| Member | Signature | Description |
|---|---|---|
| Storage | `uint8_t storage[sizeof(T) + alignof(T)]{};` | Dynamically formatted according to `Sx::Layout().nullableHasValueFirst` |
| Constructors | `constexpr Nullable() noexcept = default`<br>`constexpr Nullable(std::nullopt_t) noexcept`<br>`Nullable(const T& val) noexcept` | Default/nullopt (`HasValue() == false`) or populated (`Set(val)`) |
| `HasValue()` / `operator bool()` | `[[nodiscard]] bool HasValue() const noexcept` | Reads `hasValue` via `NullableLayout<T>::ReadHasValue(storage)` |
| `Value()` / `ValueOr(fallback)` | `[[nodiscard]] T Value() const noexcept`<br>`[[nodiscard]] T ValueOr(const T& fallback) const noexcept` | Reads `value` or returns `fallback` when empty |
| `ToOptional()` | `[[nodiscard]] std::optional<T> ToOptional() const noexcept` | Converts to `std::optional<T>` |
| `Set(val)` / `Reset()` | `void Set(const T& val) noexcept`<br>`void Reset() noexcept` | Populates `storage` via `NullableLayout<T>::Write` or zeroes `storage` |
| `RawStorage()` | `const void* RawStorage() const noexcept` / `void*` | Direct pointer to raw runtime-formatted bytes |
| `ReadFrom(addr)` / `WriteTo(addr)` | `[[nodiscard]] static Nullable<T> ReadFrom(const void* addr) noexcept`<br>`void WriteTo(void* addr) const noexcept` | Layout-aware read/write to live managed memory |
| `operator==` | `bool operator==(const Nullable& rhs) const noexcept`<br>`bool operator==(std::nullopt_t) const noexcept` | Value and nullopt equality |

---

### 5. `Sx::System::KeyValuePair<K, V>`

| Member | Signature | Description |
|---|---|---|
| Fields | `K key{}; V value{};` | Matches ``System.Collections.Generic.KeyValuePair`2<K, V>`` |
| Constructors | `constexpr KeyValuePair() noexcept = default`<br>`constexpr KeyValuePair(const K& k, const V& v) noexcept` | Value- or pair-initialized |

---

### 6. `Sx::System::Span<T>` & `Sx::System::ReadOnlySpan<T>`

| Member | `Span<T>` | `ReadOnlySpan<T>` | Description |
|---|---|---|---|
| Fields | `T* pointer = nullptr;`<br>`int32_t length = 0;` | `const T* pointer = nullptr;`<br>`int32_t length = 0;` | Exact IL2CPP ``Span`1`` / ``ReadOnlySpan`1`` layout |
| Constructors | `Span()`, `Span(T*, int32_t)` | `ReadOnlySpan()`, `ReadOnlySpan(const T*, int32_t)`, `ReadOnlySpan(const Span<T>&)` | Implicit `Span<T>` → `ReadOnlySpan<T>` conversion |
| `Data()` | `constexpr T* Data() const noexcept` | `constexpr const T* Data() const noexcept` | Raw pointer |
| `Length()` | `constexpr int32_t Length() const noexcept` | Same | Clamped to `>= 0` |
| `Empty()` | `constexpr bool Empty() const noexcept` | Same | `!pointer \|\| length <= 0` |
| `operator[]` | `constexpr T& operator[](int32_t) const noexcept` | `constexpr const T& operator[](int32_t) const noexcept` | Unchecked element access |
| `begin()` / `end()` | `T*` | `const T*` | Null-safe range-for |
| `AsStdSpan()` | `constexpr std::span<T> AsStdSpan() const noexcept` | `constexpr std::span<const T> AsStdSpan() const noexcept` | Zero-copy bridge to C++20 `std::span` |

---

## Real-World C++20 Game RE/Modding Examples

### Example 1: Reading & Modifying a `float?` (`Nullable<float>`) Field Across Mono & Unity 6 CoreFX

```cpp
#include "./SxIL2CPP_v2/include.h"

void BoostOptionalCritChance(Sx::Object weaponObj, Sx::Field optCritField) {
    // Compute live field address on the managed object
    auto* fieldAddr = reinterpret_cast<uint8_t*>(weaponObj.Raw()) + optCritField.Offset();

    // Works identically whether the game runs Mono/.NET 4.x or Unity 2021.2+/Unity 6 CoreFX!
    Sx::System::NullableView<float> critView(fieldAddr);
    if (std::optional<float> cur = critView.ToOptional()) {
        SX_LOG_INFO("Weapon", "Current optional crit: %.2f", *cur);
        critView.Set(1.0f); // 100% crit
    } else {
        critView.Set(0.5f); // Populate previously-null Nullable<float>
    }
}
```

### Example 2: Intercepting a `ReadOnlySpan<byte>` Method in a Hook or `ManagedCallback`

```cpp
// Hook signature matching C# `void ProcessPacket(ReadOnlySpan<byte> payload)`
void OnProcessPacket(Il2CppObject* self, Sx::System::ReadOnlySpan<uint8_t> payload, const MethodInfo* mi) {
    std::span<const uint8_t> bytes = payload.AsStdSpan();
    if (!bytes.empty()) {
        SX_LOG_INFO("Net", "Span packet: %zu bytes, opcode=0x%02X", bytes.size(), bytes[0]);
    }
}

// Also works directly as a parameter in ManagedCallback::CreateClosure for custom Span delegates!
```

---

> [!WARNING]
> **Pitfalls & Gotchas**
> - **ECMA-335 `Nullable<T>` boxing semantics**: In IL2CPP/.NET, boxing an empty `Nullable<T>` produces `nullptr`, and boxing a non-empty `Nullable<T>` produces a boxed **`T`** (not a boxed `Nullable<T>` struct!). `Object::Box`, `Object::Unbox<Nullable<T>>()`, and `TryRuntimeInvoke<Nullable<T>>()` handle this automatically via `Detail::NullableTraits`.
> - **`Span<T>` is stack-scoped (`ref struct`)**: Never store a `Span<T>` or `ReadOnlySpan<T>` pointer beyond the current hook/callback call — the underlying managed array or `stackalloc` buffer may be moved or popped immediately after the function returns. Copy bytes out if you need them later.
> - **`Nullable<T>` with `T` smaller than `alignof` padding**: `NullableLayout<T>::Size()` computes `sizeof(T) + alignof(T)` (accurate for primitives and standard structs like `int32_t`, `float`, `double`, `Vector3`, `DateTime`).

> [!TIP]
> **Performance Tip**
> `NullableView<T>` reads `Sx::Layout().nullableHasValueFirst` (a cached single `bool`) and performs a direct `memcpy` — zero managed invocations, zero allocations, and 100% portable across Unity 2018 through Unity 6+.

---

## Cross-References (XRefs)

- **System MOC**: [_System Types MOC](_System%20Types%20MOC.md)
- **Related System Types**: [Array & ByteArray](Array%20&%20ByteArray.md), [Dictionary](Dictionary.md), [ModernTypes](ModernTypes.md), [Math Suite](Math%20Suite.md), [Action Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md)
- **Core & API**: [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md), [Field](../03%20-%20API%20&%20Reflection/Field.md), [Object](../03%20-%20API%20&%20Reflection/Object.md), [Hook & ScopedHook](../06%20-%20Hooking%20&%20Memory/Hook%20&%20ScopedHook.md)
- **Concepts**: [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md), [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md)
