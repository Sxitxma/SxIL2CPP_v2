---
title: ModernTypes
tags:
  - system
  - datetime
  - timespan
  - guid
  - decimal
  - valuetuple
  - nativearray
  - task
  - asyncoperation
  - coroutines
aliases:
  - DateTime
  - TimeSpan
  - DateTimeKind
  - Guid
  - Decimal
  - ValueTuple
  - NativeArray
  - AsyncOperation
  - Task
  - Sx::DateTime
  - Sx::TimeSpan
  - Sx::Guid
  - Sx::Decimal
  - Sx::ValueTuple
  - Sx::NativeArray
  - Sx::AsyncOperation
  - Sx::Task
layer: system
header: include/SxIL2CPP/System/ModernTypes.hpp
namespace: Sx::System
platforms: [windows, linux, android, ios]
---

# `ModernTypes` (`DateTime`, `TimeSpan`, `Guid`, `Decimal`, `ValueTuple`, `NativeArray`, `AsyncOperation`, `Task`)

> [!NOTE]
> **Plain-English Overview**
> `ModernTypes.hpp` implements modern .NET BCL value structs, Unity DOTS/Jobs `NativeArray<T>`, and managed async handles (`UnityEngine.AsyncOperation`, `System.Threading.Tasks.Task` / `Task<T>`). Every type has **compile-time `static_assert` ABI verification**, full **`TypeMapTraits<T>` specializations** (so they work seamlessly in `Array`, `List`, `Dictionary`, `ManagedArg<Sx::Object>` boxing, and `ManagedCallback` `Action`/`Func` delegates!), and — when `SX_ENABLE_COROUTINES == 1` — **native C++20 `co_await` support** with automatic GC rooting on `Task<T>` and `AsyncOperation`!

All 8 primary types are aliased directly into `namespace Sx` by `include.h` (`Sx::TimeSpan`, `Sx::DateTime`, `Sx::Guid`, `Sx::Decimal`, `Sx::ValueTuple`, `Sx::NativeArray`, `Sx::AsyncOperation`, `Sx::Task`). `DateTimeKind` lives in `Sx::System::DateTimeKind`.

---

> [!NOTE]
> **Memory, GC & ABI Guarantees**
> - **Automatic `TypeMapTraits` (including `Nullable<T>`)**: Specializes `TypeMapTraits<T>` for all 8 types plus `Sx::System::Nullable<T>` (and `Detail::NullableTraits<Nullable<T>>` for ECMA-335 boxing/unboxing).
> - **Value Struct ABI (`static_assert` verified, trivially copyable)**:
>   - `TimeSpan`: **8 bytes** (`int64_t ticks`, 100 ns resolution).
>   - `DateTime`: **8 bytes** (`uint64_t dateData`: low 62 bits = 100 ns ticks since `0001-01-01`, top 2 bits = `DateTimeKind`).
>   - `Guid`: **16 bytes** (exact RFC 4122 / .NET mixed-endian layout `{ a, b, c, d..k }`).
>   - `Decimal`: **16 bytes** (exact .NET / Mono / CoreFX / COM `DECIMAL` field order `{ flags, hi, lo, mid }`).
>   - `ValueTuple<Ts...>`: exact layout of ``System.ValueTuple`1``..``ValueTuple`7`` (and 0-element `ValueTuple`), plus recursive ``ValueTuple`8<T1..T7, TRest>`` nesting for 8+ elements, AND `std::tuple_size` / `std::tuple_element` for C++20 structured bindings!
>   - `NativeArray<T>`: **`sizeof(void*) + 8` bytes** (`{ void* buffer; int32_t length; int32_t allocator; }` matching Unity DOTS/Jobs release player layout).
> - **Managed Async Handles (`static_assert` verified, `ManagedHandle`)**:
>   - `AsyncOperation`, `Task<void>`, and `Task<T>`: pointer-sized (`sizeof == sizeof(void*)`), trivially copyable, satisfy `Sx::ManagedHandle`.
>   - Use lock-free 64-slot `AsyncOpMethodCache` and `TaskMethodCache` (cleared automatically on `Sx::Shutdown()` via [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md)).
>   - **Non-blocking `Task<T>::TryGetResult`**: Explicitly checks `IsCompleted() && !IsFaulted() && !IsCanceled()` BEFORE calling `get_Result`, so it **never deadlocks** the Unity main thread on an incomplete task!
>   - **GC-safe `co_await`** (`SX_ENABLE_COROUTINES == 1`): Both `AsyncOperation::Awaiter` and `Task<T>::Awaiter` pin the managed object inside an owned `Sx::GcRoot<Il2CppObject>` while the coroutine is suspended, and release the root in `await_resume()`.

---

## Complete Type & Method Reference

### 1. `Sx::System::TimeSpan` (`Sx::TimeSpan`, 8 bytes)

| Member | Signature | Notes |
|---|---|---|
| Constants | `kTicksPerMillisecond` (`10000LL`), `kTicksPerSecond` (`10000000LL`), `kTicksPerMinute` (`600000000LL`), `kTicksPerHour` (`36000000000LL`), `kTicksPerDay` (`864000000000LL`) | 100 ns tick conversion constants |
| Field | `int64_t ticks = 0;` | Signed 100 ns ticks |
| Constructors | `constexpr TimeSpan() noexcept = default`<br>`constexpr explicit TimeSpan(int64_t rawTicks) noexcept` | — |
| Factories | `Zero()`, `FromTicks(int64_t)`, `FromSeconds(double)`, `FromMilliseconds(double)` | `FromSeconds`/`FromMilliseconds` guard against `NaN`/`Inf` (returns `Zero()`) and clamp to `INT64_MIN..INT64_MAX` |
| Conversions | `Ticks()`, `TotalMilliseconds()`, `TotalSeconds()`, `TotalMinutes()`, `TotalHours()`, `TotalDays()` | `constexpr` |
| Operators | unary `-`, `+`, `-`, `+=`, `-=`, `==`, `<=>` | Exact tick arithmetic & three-way comparison |

---

### 2. `Sx::System::DateTimeKind` & `Sx::System::DateTime` (`Sx::DateTime`, 8 bytes)

```cpp
enum class DateTimeKind : uint8_t { Unspecified = 0, Utc = 1, Local = 2 };
```

| Member | Signature | Notes |
|---|---|---|
| Constants | `kTicksMask` (`0x3FFFFFFFFFFFFFFFULL`), `kMaxTicks` (`3155378975999999999LL`), `kUnixEpochTicks` (`621355968000000000LL`) | `9999-12-31T23:59:59.9999999` and `1970-01-01T00:00:00Z` |
| Field | `uint64_t dateData = 0;` | Packed 62-bit ticks + 2-bit kind |
| Constructors | `constexpr DateTime() noexcept = default`<br>`constexpr explicit DateTime(uint64_t rawDateData) noexcept`<br>`constexpr DateTime(int64_t ticks, DateTimeKind kind = DateTimeKind::Unspecified) noexcept` | Clamps ticks into `[0, kMaxTicks]` via `Encode()` |
| Factories | `Encode(int64_t, DateTimeKind)`, `FromTicks(int64_t, DateTimeKind = Unspecified)`, `FromUnixSeconds(int64_t)`, `FromUnixMilliseconds(int64_t)` | Unix factories produce `DateTimeKind::Utc` with overflow clamping |
| Inspection | `Ticks() -> int64_t`, `Kind() -> DateTimeKind`, `ToUnixSeconds() -> int64_t`, `ToUnixMilliseconds() -> int64_t` | Floor-divides pre-1970 timestamps accurately |
| Operators | `DateTime + TimeSpan -> DateTime`, `DateTime - TimeSpan -> DateTime`, `DateTime - DateTime -> TimeSpan`, `operator==`, `operator<=>` | Equality & ordering compare `Ticks()` (matching .NET `DateTime.Equals`) |

---

### 3. `Sx::System::Guid` (`Sx::Guid`, 16 bytes)

| Member | Signature | Notes |
|---|---|---|
| Fields | `uint32_t a; uint16_t b, c; uint8_t d, e, f, g, h, i, j, k;` | Exact .NET `System.Guid` memory layout |
| `Empty()` / `IsEmpty()` | `static constexpr Guid Empty() noexcept`<br>`constexpr bool IsEmpty() const noexcept` | All-zero GUID check |
| `operator==` | `constexpr bool operator==(const Guid& rhs) const noexcept = default` | Component-wise equality |
| `ToString()` | `[[nodiscard]] std::string ToString() const` | Lowercase 36-char RFC 4122 `xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx` (`D` format) |
| `TryParse` | `[[nodiscard]] static bool TryParse(std::string_view text, Guid& out) noexcept` | Trims ASCII whitespace; accepts `D` (36-char hyphenated), `N` (32-char plain hex), `B` (`{...}`), and `P` (`(...)`) formats |
| `ToBytes()` | `[[nodiscard]] constexpr std::array<uint8_t, 16> ToBytes() const noexcept` | Exact .NET `Guid.ToByteArray()` little-endian `a,b,c` + big-endian `d..k` |
| `FromBytes` | `[[nodiscard]] static constexpr Guid FromBytes(std::span<const uint8_t, 16> bytes) noexcept` | Exact inverse of `ToBytes()` |

---

### 4. `Sx::System::Decimal` (`Sx::Decimal`, 16 bytes)

| Member | Signature | Notes |
|---|---|---|
| Fields | `int32_t flags; uint32_t hi; uint32_t lo; uint32_t mid;` | Exact .NET / COM `DECIMAL` order (bit 31 of `flags` = sign, bits 16..23 = scale `0..28`) |
| Constructors | `constexpr Decimal() noexcept = default`<br>`constexpr Decimal(int32_t flags_, uint32_t hi_, uint32_t lo_, uint32_t mid_) noexcept` | — |
| Factories | `Zero()`, `FromInt64(int64_t)`, `FromUInt64(uint64_t)`, `FromInt32(int32_t)`, `FromParts(int32_t lo_, int32_t mid_, int32_t hi_, bool isNegative, uint8_t scale)` | Clamps scale to `<= 28`; handles `INT64_MIN` without UB |
| Inspection | `IsNegative() -> bool`, `Scale() -> uint8_t`, `ToDouble() -> double`, `operator==` | Fast precomputed `10^0..10^28` lookup table in `ToDouble()` |

---

### 5. `Sx::System::ValueTuple<Ts...>` (`Sx::ValueTuple`)

| Member / Feature | Signature | Notes |
|---|---|---|
| Fields (`1..7`) | `T1 item1; ... T7 item7;` | Matches ``System.ValueTuple`1``..``ValueTuple`7`` |
| Fields (`8+`) | `T1 item1; ... T7 item7; ValueTuple<T8, Rest...> rest;` | Matches C# ``System.ValueTuple`8<T1..T7, TRest>`` recursive nesting |
| `Get<I>()` | `template <size_t I> constexpr auto& Get() noexcept` (const & non-const) | Zero-based compile-time accessor (automatically traverses `.rest`) |
| `get<I>(tuple)` | ADL `get<I>` for `&`, `const&`, `&&` | Enables C++17/20 structured bindings (`auto [x, y, z] = vt;`) via `std::tuple_size` & `std::tuple_element` |
| `operator==` | `constexpr bool operator==(const ValueTuple&) const noexcept = default` | Component-wise equality |

---

### 6. `Sx::System::NativeArray<T>` (`Sx::NativeArray`)

| Member | Signature | Notes |
|---|---|---|
| Type alias | `using value_type = T;` | Element type |
| Fields | `void* buffer = nullptr; int32_t length = 0; int32_t allocator = 0;` | Matches Unity DOTS/Jobs release player `Unity.Collections.NativeArray<T>` |
| Constructors | `constexpr NativeArray() noexcept = default`<br>`constexpr NativeArray(void* buf, int32_t len, int32_t alloc = 0) noexcept` | — |
| Accessors | `Data() -> T*`, `Length() -> int32_t`, `Empty() -> bool`, `Valid() -> bool`, `explicit operator bool()`, `AsSpan() -> std::span<T>`, `operator[](int32_t)`, `At(int32_t)` (bounds-checked), `begin()`, `end()`, `operator==` | Zero-copy traversal over unmanaged DOTS/Jobs memory! |

---

### 7. `Sx::System::AsyncOperation` (`Sx::AsyncOperation`, `ManagedHandle`)

| Member | Signature | Notes |
|---|---|---|
| Constructors | `()`, `(nullptr_t)`, `explicit (Il2CppObject*)`, `explicit (Sx::Object)` | Non-owning `ManagedHandle` |
| Handle access | `Raw()`, `Valid()`, `explicit operator bool()`, `operator==`, `AsObject()` | Standard `ManagedHandle` API |
| Properties | `IsDone() -> bool`, `Progress() -> float`, `AllowSceneActivation() -> bool`, `SetAllowSceneActivation(bool)`, `Priority() -> int32_t`, `SetPriority(int32_t)` | Backed by lock-free `AsyncOpMethodCache` |
| Coroutine (`SX_ENABLE_COROUTINES == 1`) | `struct Awaiter` + `[[nodiscard]] Awaiter operator co_await() const noexcept` | Roots object in `Sx::GcRoot<Il2CppObject>` while suspended; polls `IsDone()` via `Promise::SuspendUntilPoll` |

---

### 8. `Sx::System::Task<T = void>` (`Sx::Task`, `ManagedHandle`)

| Member | Signature | Notes |
|---|---|---|
| Type alias | `using value_type = T;` | Result type (`void` for non-generic `Task`) |
| Constructors | `()`, `(nullptr_t)`, `explicit (Il2CppObject*)`, `explicit (Sx::Object)` | Non-owning `ManagedHandle` |
| Handle access | `Raw()`, `Valid()`, `explicit operator bool()`, `operator==`, `AsObject()` | Standard `ManagedHandle` API |
| Status queries | `IsCompleted()`, `IsDone()` (alias), `IsFaulted()`, `IsCanceled()`, `IsCompletedSuccessfully()` (with fallback), `GetException() -> Sx::Exception` | Backed by lock-free `TaskMethodCache` |
| Result extraction | `TryGetResult(U& outValue) -> bool` (`T != void`)<br>`TryGetResult() -> bool` (`T == void`)<br>`Result() -> U` (`T != void`) | **Non-blocking**: returns `false` / `U{}` if incomplete, faulted, or canceled — never blocks waiting for completion! |
| Coroutine (`SX_ENABLE_COROUTINES == 1`) | `struct Awaiter` + `[[nodiscard]] Awaiter operator co_await() const noexcept` | Roots task in `Sx::GcRoot<Il2CppObject>` while suspended; `await_resume()` returns `void` or `T` via `TryGetResult` |

---

## Real-World C++20 Game RE/Modding Examples

### Example 1: Reading `DateTime`, `Guid`, `Decimal`, `ValueTuple` & DOTS `NativeArray<Vector3>`

```cpp
#include "./SxIL2CPP_v2/include.h"

void InspectEconomyAndJobs(Sx::Object accountObj, Sx::Field createdAtField, Sx::Field idField, Sx::Field balanceField) {
    // 1. DateTime & TimeSpan
    Sx::DateTime created = createdAtField.Get<Sx::DateTime>(accountObj);
    Sx::DateTime plusDay = created + Sx::TimeSpan::FromSeconds(86400.0);
    SX_LOG_INFO("Acct", "Created unix=%lld (+24h=%lld)",
                static_cast<long long>(created.ToUnixSeconds()),
                static_cast<long long>(plusDay.ToUnixSeconds()));

    // 2. Guid formatting & parsing
    Sx::Guid id = idField.Get<Sx::Guid>(accountObj);
    SX_LOG_INFO("Acct", "UUID: %s", id.ToString().c_str());

    // 3. Exact 128-bit Decimal currency
    Sx::Decimal gold = balanceField.Get<Sx::Decimal>(accountObj);
    SX_LOG_INFO("Acct", "Balance: %.2f (scale=%u)", gold.ToDouble(), gold.Scale());
    balanceField.Set(accountObj, Sx::Decimal::FromParts(999999, 0, 0, false, 2)); // 9999.99

    // 4. ValueTuple with C++20 structured bindings
    auto stats = getStatsTupleMethod.Invoke<Sx::ValueTuple<int32_t, float, Sx::String>>(accountObj);
    auto [level, kdRatio, rankName] = stats;
    SX_LOG_INFO("Acct", "Lv=%d K/D=%.2f Rank=%s", level, kdRatio, rankName.ToSmallUtf8().c_str());

    // 5. Zero-copy Unity DOTS NativeArray<Vector3>
    auto positions = getPositionsMethod.Invoke<Sx::NativeArray<Sx::System::Vector3>>(jobSystemObj);
    for (const auto& pos : positions) {
        // Direct unmanaged pointer traversal — zero managed calls!
    }
}
```

### Example 2: `co_await` on `AsyncOperation` & `Task<String>` + `ManagedCallback` Interop

```cpp
#if SX_ENABLE_COROUTINES
Sx::Unity::Coro<void> LoadSceneAndFetchProfile(Sx::AsyncOperation loadOp, Sx::Task<Sx::String> profileTask) {
    // Automatically pins loadOp in Sx::GcRoot while suspended across frames!
    co_await loadOp;

    // Automatically pins profileTask in Sx::GcRoot and extracts result non-blockingly!
    Sx::String json = co_await profileTask;
    if (json.Valid()) {
        SX_LOG_INFO("Async", "Profile JSON length: %d", json.Length());
    }
}
#endif

// Receiving AsyncOperation / Task<T> / DateTime / Guid directly inside ManagedCallback:
auto onSceneDone = Sx::ManagedCallback::CreateAction<Sx::AsyncOperation>(
    [](Sx::AsyncOperation op) {
        SX_LOG_INFO("Scene", "Completed! progress=%.2f", op.Progress());
    });
```

---

> [!WARNING]
> **Pitfalls & Gotchas**
> - **`NativeArray<T>` in Unity Editor / Development Builds**: In Unity Editor or builds compiled with `ENABLE_UNITY_COLLECTIONS_CHECKS`, `Unity.Collections.NativeArray<T>` appends an `AtomicSafetyHandle` field after `m_AllocatorLabel`. `Sx::NativeArray<T>` matches the **shipping Release player layout** (`{ buffer, length, allocator }`), which covers retail IL2CPP games on Windows, Linux, Android, and iOS.
> - **Always check `Task::IsFaulted()` / `IsCanceled()`**: `Task<T>::Result()` returns default-constructed `T{}` if a task is incomplete, faulted, or canceled. Use `TryGetResult(out)` or check `IsCompletedSuccessfully()` / `GetException()` to distinguish failure from a real zero value.
> - **`co_await` requires `SX_ENABLE_COROUTINES == 1`**: Define `SX_ENABLE_COROUTINES=1` (see [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) and [Coroutines](../05%20-%20Unity%20Engine/Coroutines.md)) to enable `AsyncOperation::operator co_await()` and `Task<T>::operator co_await()`.

> [!TIP]
> **Performance Tip**
> `DateTime`, `TimeSpan`, `Guid`, `Decimal`, `ValueTuple`, and `NativeArray<T>` are all pure value types with zero IL2CPP method calls — ideal for tight loops, hook trampolines, and background threads!

---

## Cross-References (XRefs)

- **System MOC**: [_System Types MOC](_System%20Types%20MOC.md)
- **Related System Types**: [TypeMap](TypeMap.md), [ManagedArg](ManagedArg.md), [Nullable & Span](Nullable%20&%20Span.md), [Math Suite](Math%20Suite.md), [String & SmallCStr](String%20&%20SmallCStr.md), [Action Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md)
- **Core & API**: [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md), [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md), [Exception](../03%20-%20API%20&%20Reflection/Exception.md), [Field](../03%20-%20API%20&%20Reflection/Field.md), [Method](../03%20-%20API%20&%20Reflection/Method.md), [Object](../03%20-%20API%20&%20Reflection/Object.md), [Class](../03%20-%20API%20&%20Reflection/Class.md)
- **Unity & Concepts**: [Coroutines](../05%20-%20Unity%20Engine/Coroutines.md), [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md), [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md), [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md)
