---
title: Result & Error
tags:
  - api
  - layer/platform-core
  - core
  - error-handling
  - cpp20
aliases:
  - Result.hpp
  - Sx::Result
  - Sx::Error
  - ErrorCode
layer: Platform & Core
header: include/SxIL2CPP/Core/Result.hpp
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Result & Error (`Core/Result.hpp`)

## Plain-English Overview

Many mobile and injected C++ projects compile with `-fno-exceptions` or cannot afford heap allocations on failure paths. Returning raw `nullptr` or `false` hides *why* an operation failed (Was the class missing? Ambiguous? Wrong thread? ABI mismatch? Hit the 6-hook limit?).

`Core/Result.hpp` provides **`Sx::ErrorCode`**, zero-allocation **`Sx::Error`** (with an inline 96-byte formatted detail buffer), and a lightweight C++20 **`Sx::Result<T, E = Error>`** (plus **`Sx::Result<void, E>`** specialization) supporting `constexpr`, trivial copy/move/destruction propagation, move-only value types, and Rust/`std::expected`-style monadic chaining (`Map`, `AndThen`, `ValueOr`).

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Core/Result.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx`
> - **Toggle:** Always-On
> - **4-Platform Support:** Header-only, zero heap allocations, 100% `-fno-exceptions`-safe across Windows, Linux, Android, and iOS.

---

## Complete Enum, Struct & Class Reference

### 1. `enum class ErrorCode : uint16_t` & `ErrorCodeName`

| Enumerator | Value / Meaning |
|---|---|
| `Ok` (`0`) | No error |
| `NotInitialized` | `Sx::Init()` has not succeeded |
| `NullHandle` | Null or invalid IL2CPP/managed handle |
| `ImageNotFound` | Assembly/image not found in current domain |
| `ClassNotFound` | Class not found |
| `AmbiguousMatch` | `.Unique()` query matched more than one candidate |
| `FieldNotFound` | Field not found on class |
| `MethodNotFound` | Method not found on class |
| `PropertyNotFound` | Property not found on class |
| `EventNotFound` | Event not found on class |
| `StaticFieldMismatch` | Static vs. instance access mismatch |
| `AbiMismatch` | C++ signature/type disagrees with IL2CPP metadata ABI |
| `ThreadNotAttached` | Calling thread is not attached to the IL2CPP domain |
| `WrongThread` | Main-thread-only Unity API called from a background thread |
| `ManagedException` | Managed C# exception thrown during invocation |
| `HookFailed` | Hook installation/removal failed in backend |
| `HookLimitReached` | Non-JB iOS 6-hook HW breakpoint cap (or HookHub 32-slot cap) reached |
| `MemoryFault` | Unreadable/unwritable memory address |
| `InvalidArgument` | Invalid caller argument |
| `Unsupported` | Operation not supported on current platform/runtime/open generic |

`constexpr const char* ErrorCodeName(ErrorCode code) noexcept` returns the string name for any enumerator (or `"Unknown"`).

### 2. `struct Error`

```cpp
struct Error {
    static constexpr size_t kDetailCapacity = 96;

    ErrorCode   code    = ErrorCode::Ok;
    const char* message = "";
    char        detail[kDetailCapacity]{};

    constexpr Error() noexcept = default;
    constexpr Error(ErrorCode c, const char* msg = "") noexcept;

    [[nodiscard]] constexpr bool Ok() const noexcept;
    [[nodiscard]] constexpr explicit operator bool() const noexcept; // TRUE when error present!
    [[nodiscard]] constexpr bool HasDetail() const noexcept;
    [[nodiscard]] constexpr const char* Message() const noexcept;
    [[nodiscard]] constexpr const char* What() const noexcept;
    [[nodiscard]] constexpr bool operator==(const Error& other) const noexcept; // compares `code`

    [[nodiscard]] static constexpr Error None() noexcept;
    [[nodiscard]] static constexpr Error Make(ErrorCode c, const char* msg = "") noexcept;
    [[nodiscard]] static Error Formatted(ErrorCode c, const char* msg, const char* fmt, ...) noexcept;
    constexpr void SetDetail(const char* text) noexcept;
};
```

- **`What()`**: Returns `detail` if non-empty, else `message` if non-empty, else `ErrorCodeName(code)`.
- **`operator bool()`**: Mirrors `std::error_code` — returns **`true` when an error is present** (`code != ErrorCode::Ok`). Use `.Ok()` to test for `ErrorCode::Ok`.

### 3. `class Result<T, E = Error>` & `class Result<void, E>`

Both templates disallow reference types via `static_assert` and preserve trivial copy/move/destruction whenever `T` and `E` are trivial (implemented via layered base storage templates `Detail::ResultStorage` / `Detail::VoidResultStorage` → `*CopyBase` → `*MoveBase` → `*CopyAssignBase` → `*MoveAssignBase` so Clang 14 / Android NDK r25c pre-CWG2596 handles move-only union payloads like `std::unique_ptr<T>` cleanly alongside `constexpr` trivial results).

| Category | Methods (`Result<T, E>`) | `Result<void, E>` Differences |
|---|---|---|
| **Factories** | `Success(const T&)`, `Success(T&&)`, `Emplace(Args&&...)`, `Failure(const E&)`, `Failure(E&&)`, `Failure(ErrorCode, msg = "")` (when `E == Error`), plus implicit conversions from `T` or `E` when `T != E` | `Success()` (0 args), `Failure(...)`; default constructor creates `Ok()` state |
| **State Checks** | `Ok()` → `bool`, `HasError()` → `bool`, `explicit operator bool()` → `bool` (**`true` when `Ok()`!**) | Same |
| **Value Access** (precondition: `Ok()`) | `Value()` (`&`, `const&`, `&&`, `const&&`), `operator->()`, `operator*()` | `constexpr void Value() const noexcept {}` |
| **Safe Fallback** | `ValueOr(U&& defaultVal)` (`const&` and `&&`) | N/A |
| **Error Access** (precondition: `HasError()`) | `Err()` (`&`, `const&`, `&&`, `const&&`) | Same |
| **Monadic `Map`** | `Map(Fn&& fn)`: if `Ok()`, invokes `fn(value_)` and wraps in `Result<U, E>` (or `Result<void, E>`); else propagates `error_`. | `Map(Fn&& fn)`: invokes `fn()` (0 args) if `Ok()`. |
| **Monadic `AndThen`** | `AndThen(Fn&& fn)`: chains `T -> Result<U, E>` if `Ok()`; propagates `error_` otherwise. | `AndThen(Fn&& fn)`: chains `() -> Result<U, E>` if `Ok()`. |

---

## Real-World Game RE/Modding Examples

### Example 1: Composing Fallible Resolution & ABI Checks with `AndThen` / `Map`

```cpp
#include "./SxIL2CPP_v2/include.h"

Sx::Result<Sx::Method> FindValidatedTakeDamage() {
    Sx::Image img = Sx::Domain::Current().FindImage("Assembly-CSharp.dll");
    if (!img) {
        return Sx::Error::Make(Sx::ErrorCode::ImageNotFound, "Assembly-CSharp.dll not loaded");
    }

    Sx::Class player = img.GetClass("Game", "Player");
    if (!player) {
        return Sx::Error::Make(Sx::ErrorCode::ClassNotFound, "Game.Player not found");
    }

    Sx::Method m = player.Method("TakeDamage", 1);
    if (!m) {
        return Sx::Error::Formatted(Sx::ErrorCode::MethodNotFound, "TakeDamage missing",
                                    "Player::TakeDamage(1) missing on %s", player.FullName().c_str());
    }

    return Sx::Debug::VerifyDirectCallAbi<void(float)>(m, Sx::Debug::CallMode::Instance)
        .Map([m]() { return m; });
}

void SetupTakeDamage() {
    auto res = FindValidatedTakeDamage();
    if (!res) {
        SX_LOG_ERROR("Setup", "[%s] %s", Sx::ErrorCodeName(res.Err().code), res.Err().What());
        return;
    }
    SX_LOG_INFO("Setup", "Verified TakeDamage @ %p", res->MethodPointer());
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Notice the Polarity Difference Between `bool(result)` and `bool(error)`!**
> - `if (result)` is **`true` on success** (`result.Ok()`) — just like `std::expected` / `std::optional`.
> - `if (err)` is **`true` when an error occurred** (`err.code != ErrorCode::Ok`) — just like `std::error_code`.
> When in doubt, write `.Ok()` / `.HasError()` explicitly for crystal clarity!

> [!CAUTION]
> **Never Call `.Value()` When `!res.Ok()` or `.Err()` When `res.Ok()`**
> Because `Result<T, E>` is `-fno-exceptions`-safe and union-backed, `.Value()` and `.Err()` are unchecked accessors. Always branch on `if (res)` or use `res.ValueOr(fallback)`.

---

## Cross-References (XRefs)

- **Used Directly By:** [DebugChecks](DebugChecks.md) (`VerifyDirectCallAbi`) · [Query v2](../03%20-%20API%20&%20Reflection/Query%20v2.md) · [Memory Patch](../06%20-%20Hooking%20&%20Memory/Memory%20Patch.md)
- **Concepts:** [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md)
