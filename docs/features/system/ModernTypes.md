# Modern .NET & Async Types

`ModernTypes.hpp` provides layout-exact C++ structs for `TimeSpan`, `DateTime`, `Guid`, `Decimal`, `ValueTuple<Ts...>`, and Unity's `NativeArray<T>`, plus managed handles for `AsyncOperation` and `Task<T>`. They are mainly used to read modern C# timestamps, IDs, DOTS buffers, and async results cleanly from C++.

**Include:** `#include "./SxIL2CPP_v2/include.h"` (or `#include "./SxIL2CPP_v2/system.h"`) · **Header:** `include/SxIL2CPP/System/ModernTypes.hpp`

## Quick Examples

### 1. Work with `DateTime`, `TimeSpan`, `Guid`, and `Decimal`

```cpp
Sx::DateTime now   = Sx::DateTime::FromUnixSeconds(1700000000);
Sx::DateTime later = now + Sx::TimeSpan::FromSeconds(90.0);
int64_t      ms    = later.ToUnixMilliseconds();

Sx::Guid id{};
if (Sx::Guid::TryParse("550e8400-e29b-41d4-a716-446655440000", id)) {
    SX_LOG_INFO("Id", "%s", id.ToString().c_str());
}

Sx::Decimal price = Sx::Decimal::FromParts(1999, 0, 0, /*isNegative=*/false, /*scale=*/2);
double dollars = price.ToDouble();               // 19.99
```

### 2. Unpack C# `ValueTuple` with structured bindings and read `NativeArray<T>`

```cpp
// Matches C# (int, float, Guid) return values or fields (supports 0..8+ elements)
auto drop = getDropMethod.Invoke<Sx::ValueTuple<int32_t, float, Sx::Guid>>(lootTable);
auto [itemId, chance, uuid] = drop;

// Zero-copy view over Unity.Collections.NativeArray<T> (DOTS / Jobs)
auto verts = meshJob.GetField<Sx::NativeArray<Sx::System::Vector3>>("vertices");
for (const auto& v : verts.AsSpan()) {
    ProcessVertex(v);
}
```

### 3. Poll Unity `AsyncOperation` and C# `Task<T>` without blocking

```cpp
Sx::AsyncOperation loadOp = loadSceneMethod.Invoke<Sx::AsyncOperation>("Level2");
if (loadOp.Valid() && !loadOp.IsDone()) {
    SX_LOG_INFO("Load", "Progress: %.0f%%", loadOp.Progress() * 100.0f);
    loadOp.SetAllowSceneActivation(true);
}

Sx::Task<Sx::String> authTask = loginMethod.Invoke<Sx::Task<Sx::String>>(client);
Sx::String token{};
if (authTask.TryGetResult(token)) {              // Never calls .Result while incomplete!
    SX_LOG_INFO("Auth", "Token: %s", token.ToSmallUtf8().c_str());
}
```

### 4. Extract raw pointers or `co_await` inside C++20 coroutines

```cpp
// AsyncOperation and Task<T> are pointer-sized ManagedHandles
Il2CppObject* rawTask = authTask.Raw();
Sx::GcRoot<Il2CppObject> taskRoot(authTask.Raw());
waitMethod.Invoke<void>(mgr, authTask);          // Auto-unwraps Task / AsyncOperation

// When SX_ENABLE_COROUTINES == 1, both support `co_await` inside Sx::Unity::Coro:
// co_await loadOp;
// Sx::String token = co_await authTask;
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::TimeSpan` | 8B struct: `Zero()`, `FromTicks`, `FromSeconds`, `FromMilliseconds`, `Ticks()`, `TotalMilliseconds()`..`TotalDays()`, `+`/`-`. |
| `Sx::DateTime` | 8B struct: `FromTicks`, `FromUnixSeconds`, `FromUnixMilliseconds`, `ToUnixSeconds`, `ToUnixMilliseconds`, `Kind()`, `+`/`-`. |
| `Sx::Guid` | 16B struct: `Empty()`, `IsEmpty()`, `ToString()`, `TryParse(sv, out)`, `ToBytes()`, `FromBytes(span)`. |
| `Sx::Decimal` | 16B struct: `Zero()`, `FromInt64`, `FromUInt64`, `FromInt32`, `FromParts`, `IsNegative()`, `Scale()`, `ToDouble()`. |
| `Sx::ValueTuple<Ts...>` | Matches C# `ValueTuple` (0..8+ items), supports `Get<I>()` and C++ `auto [a, b] = t;` bindings. |
| `Sx::NativeArray<T>` | Release-player `Unity.Collections.NativeArray<T>` view (`Data`, `Length`, `Empty`, `Valid`, `AsSpan`, `At`, range-for). |
| `Sx::AsyncOperation` | Handle (`Raw`, `Valid`, `AsObject`): `IsDone()`, `Progress()`, `AllowSceneActivation()`, `SetAllowSceneActivation`, `Priority()`, `SetPriority`. |
| `Sx::Task<T = void>` | Handle (`Raw`, `Valid`, `AsObject`): `IsCompleted`, `IsDone`, `IsFaulted`, `IsCanceled`, `IsCompletedSuccessfully`, `GetException`, `TryGetResult`, `Result`. |

## Good to Know

- `Task<T>::TryGetResult` checks `IsCompleted()`, `!IsFaulted()`, and `!IsCanceled()` before reading `Result`, so it will never deadlock Unity's main thread.
- `AsyncOperation` and `Task<T>` are non-owning handles (`sizeof == void*`) — wrap `.Raw()` in `Sx::GcRoot<Il2CppObject>` if you poll them across multiple frames.
- Every type in this header (plus `Sx::System::Nullable<T>`) automatically registers a `TypeMapTraits` specialization so it works with `ToIl2CppClass<T>()`, `List<T>`, and `ManagedArg<Sx::Object>`.

## See Also

- [`TypeMap`](TypeMap.md)
- [`Sx::Unity::Coro`](../unity/Coroutine.md)
- [`Sx::GcRoot`](../core/GcHandle.md)
- [`Nullable & Span`](NullableAndSpan.md)
- [Back to All Features](../../APIReference.md)
