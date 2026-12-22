# Error Handling & `Result<T, E>` (`Result`)

`Result.hpp` provides zero-allocation error reporting (`Sx::ErrorCode`, `Sx::Error`) and a C++20 `Sx::Result<T, E>` (plus `Sx::Result<void, E>`) that works cleanly even with `-fno-exceptions`. Use it to return structured failures with readable diagnostic details instead of magic sentinel values or throwing exceptions.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Core/Result.hpp`

## Quick Examples

### 1. Return a typed value or formatted error

```cpp
#include "./SxIL2CPP_v2/core.h"

Sx::Result<float> ReadPlayerSpeed(Il2CppObject* player, const Sx::BoundField<float>& speedField) {
    if (!player) {
        return Sx::Error::Make(Sx::ErrorCode::NullHandle, "Player pointer is null");
    }
    if (!speedField.Valid()) {
        return Sx::Error::Formatted(Sx::ErrorCode::FieldNotFound,
                                    "Missing speed field",
                                    "Field '%s' failed to resolve",
                                    speedField.HintName() ? speedField.HintName() : "<unknown>");
    }
    return Sx::Result<float>::Success(speedField.Get(player));
}
```

### 2. Check a `Result` or fall back with `ValueOr`

```cpp
#include "./SxIL2CPP_v2/core.h"

void PrintSpeed(Il2CppObject* player, const Sx::BoundField<float>& speedField) {
    Sx::Result<float> res = ReadPlayerSpeed(player, speedField);
    if (!res) {
        SX_LOG_WARN("Speed", "[%s] %s",
                    Sx::ErrorCodeName(res.Err().code),
                    res.Err().What());
    }
    float safeSpeed = res.ValueOr(1.0f);
    SX_LOG_INFO("Speed", "Using speed = %.2f", safeSpeed);
}
```

### 3. Chain operations with `Map` and `AndThen`

```cpp
#include "./SxIL2CPP_v2/core.h"

Sx::Result<int> ScaledSpeedPercent(Il2CppObject* player, const Sx::BoundField<float>& speedField) {
    return ReadPlayerSpeed(player, speedField)
        .AndThen([](float speed) -> Sx::Result<float> {
            if (speed < 0.0f) return Sx::Error::Make(Sx::ErrorCode::InvalidArgument, "Negative speed");
            return speed;
        })
        .Map([](float speed) { return static_cast<int>(speed * 100.0f); });
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::ErrorCode` / `Sx::ErrorCodeName(code)` | Compact `uint16_t` error enum (`Ok`, `NotInitialized`, `NullHandle`, `ClassNotFound`, `AbiMismatch`, `MemoryFault`, etc.) and string name helper. |
| `Sx::Error` | Zero-heap error value with `code`, `message`, and 96-byte `detail` buffer (`Make`, `Formatted`, `What()`, `Ok()`, `HasDetail()`, `SetDetail()`). |
| `Sx::Result<T, E = Error>` | Holds either a `T` value or an error `E` (`Success`, `Emplace`, `Failure`). |
| `Sx::Result<void, E = Error>` | Specialization for operations with no return value (`Success()`, `Failure(...)`). |
| `Ok()` / `HasError()` / `operator bool()` | Checks whether the `Result` succeeded (`operator bool()` is `true` on success). |
| `Value()` / `*res` / `res->` / `ValueOr(defaultVal)` | Accesses the stored value (`ValueOr` safely returns a fallback on error). |
| `Err()` | Accesses the stored error (call only when `!Ok()`). |
| `Map(fn)` / `AndThen(fn)` | Transforms `T -> U` or chains `T -> Result<U, E>` when `Ok()`, forwarding any error unchanged. |

## Good to Know

- Watch the `operator bool()` polarity: `if (result)` means **success** (`result.Ok()`), whereas `if (err)` on `Sx::Error` means **an error occurred** (matching `std::error_code`; use `err.Ok()` to test for `ErrorCode::Ok`).
- Never call `.Value()`, `*res`, or `res->` when `!res.Ok()`, and never call `.Err()` when `res.Ok()`.
- `Sx::Error::Formatted` stores up to 95 characters plus null terminator in a fixed buffer with zero heap allocation.

## See Also

- [Debug Checks](../core/DebugChecks.md)
- [Logging](../core/Log.md)
- [Exception](../api/Exception.md)
- [Back to All Features](../../APIReference.md)
