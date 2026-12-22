---
title: Exception
tags:
  - api
  - reflection
  - exception
  - invoke-result
  - managed-handle
  - il2cpp
aliases:
  - Sx::Exception
  - Sx::InvokeResult
  - Il2CppException
layer: api
header: include/SxIL2CPP/API/Exception.hpp
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# `Sx::Exception` & `Sx::InvokeResult<R>`

## Plain-English Overview

`Exception.hpp` defines two tightly coupled types for safe managed error handling without relying on C++ exceptions:

1. **`Sx::Exception`** — A pointer-sized `ManagedHandleTag` handle wrapping IL2CPP's `Il2CppException*` (C#'s `System.Exception`). Extracts clean UTF-8 error messages (`Message()`), managed call stacks (`StackTrace()`), and combined diagnostic strings (`Format()`).
2. **`Sx::InvokeResult<R>`** (plus its `InvokeResult<void>` specialization) — The value-or-exception return container returned by `Method::TryRuntimeInvoke<R>`, `Object::TryCall<R>`, `MirrorMethod::TryInvoke`, and `MirrorMethod::TryInvokeStatic`. It distinguishes three clear outcomes:
   - **Success**: `Ok() == true` (`Value()` is populated for non-void `R`).
   - **Managed exception thrown**: `Ok() == false && HasException() == true` (`Exception()` holds the thrown `Il2CppException*`).
   - **Pre-call failure** (invalid method handle, null unboxing error, missing export): `Ok() == false && HasException() == false`.

---

## Header, Umbrella & Memory Layout

```cpp
#include "include/SxIL2CPP/API/Exception.hpp"  // Direct header
#include "./SxIL2CPP_v2/api.h"                 // Reflection layer umbrella
#include "./SxIL2CPP_v2/include.h"             // Full library umbrella
```

| Type | Layout / Invariants | Inherits `ManagedHandleTag`? |
| --- | --- | --- |
| `Sx::Exception` | `sizeof(Exception) == sizeof(void*)`, trivially copyable, wraps `Il2CppException*`<br>`static_assert(ManagedHandle<Exception>)` | **Yes** — non-owning GC heap handle! Read `Message()` / `Format()` immediately or root with [GcRoot](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) before crossing frames. |
| `Sx::InvokeResult<R>` | Holds `bool ok_`, `R value_`, `Sx::Exception exception_` | No (value container holding an `Exception` handle) |
| `Sx::InvokeResult<void>` | Holds `bool ok_`, `Sx::Exception exception_` | No |

---

## Complete Function & Method Reference

### `Sx::Exception`

| Signature | Description |
| --- | --- |
| `constexpr Exception() noexcept = default` | Constructs a null `Exception` handle (`Valid() == false`). |
| `constexpr explicit Exception(Il2CppException* raw) noexcept` | Wraps a raw `Il2CppException*`. |
| `[[nodiscard]] constexpr Il2CppException* Raw() const noexcept` | Returns the underlying `Il2CppException*`. |
| `[[nodiscard]] constexpr bool Valid() const noexcept` | Returns `true` iff `Raw() != nullptr`. |
| `[[nodiscard]] constexpr explicit operator bool() const noexcept` | Equivalent to `Valid()`. |
| `[[nodiscard]] constexpr bool operator==(const Exception&) const noexcept = default` | Pointer equality comparison. |
| `[[nodiscard]] Il2CppObject* AsObjectRaw() const noexcept` | Reinterprets `raw_` as `Il2CppObject*` (safe because `Il2CppException` derives from `Il2CppObject`). |
| `[[nodiscard]] std::string Message() const` | Extracts the exception message as UTF-8. Walks the inheritance chain to read `System.Exception`'s `message` or `_message` managed string field directly (giving the cleanest message without type prefix); falls back to `il2cpp_format_exception` (4096-byte buffer) if neither field is present. |
| `[[nodiscard]] std::string StackTrace() const` | Extracts the managed stack trace as UTF-8. Calls `il2cpp_format_stack_trace` (8192-byte buffer) first; if unavailable or empty, falls back to reading the `stack_trace` or `_stackTraceString` string fields directly. |
| `[[nodiscard]] std::string Format() const` | Formats `"<il2cpp_format_exception (or Message())>\n<StackTrace()>"`. Ideal for logging with [SX_LOG_ERROR](../02%20-%20Platform%20&%20Core/Log.md). |

### `Sx::InvokeResult<R>`

| Signature | Description |
| --- | --- |
| `InvokeResult() = default` | Default-constructs a failed result (`Ok() == false`, `HasException() == false`). |
| `[[nodiscard]] static InvokeResult Success(R value)` | Creates a successful result moving `value` in. |
| `[[nodiscard]] static InvokeResult Failure(Sx::Exception exc = {})` | Creates a failed result optionally carrying a thrown `Sx::Exception`. |
| `[[nodiscard]] bool Ok() const noexcept` | Returns `ok_ && !exception_.Valid()`. |
| `[[nodiscard]] explicit operator bool() const noexcept` | Equivalent to `Ok()`. |
| `[[nodiscard]] bool HasException() const noexcept` | Returns `exception_.Valid()`. |
| `[[nodiscard]] const R& Value() const noexcept` | Accesses the returned value (valid when `Ok() == true`). |
| `[[nodiscard]] R& Value() noexcept` | Mutable access to the returned value (supports `std::move(res.Value())`). |
| `[[nodiscard]] Sx::Exception Exception() const noexcept` | Returns the captured `Sx::Exception` handle (invalid if `!HasException()`). |

### `Sx::InvokeResult<void>`

| Signature | Description |
| --- | --- |
| `InvokeResult() = default` | Default-constructs a failed result. |
| `[[nodiscard]] static InvokeResult Success() noexcept` | Creates a successful void result. |
| `[[nodiscard]] static InvokeResult Failure(Sx::Exception exc = {}) noexcept` | Creates a failed void result with optional `Sx::Exception`. |
| `[[nodiscard]] bool Ok() const noexcept` | Returns `ok_ && !exception_.Valid()`. |
| `[[nodiscard]] explicit operator bool() const noexcept` | Equivalent to `Ok()`. |
| `[[nodiscard]] bool HasException() const noexcept` | Returns `exception_.Valid()`. |
| `[[nodiscard]] Sx::Exception Exception() const noexcept` | Returns the captured `Sx::Exception` handle. |

---

## Real-World Game RE & Modding Examples

### 1. Safely Calling Risky Managed Methods with Full Exception Reporting

```cpp
#include "./SxIL2CPP_v2/api.h"
#include "./SxIL2CPP_v2/core.h"

void SafePurchaseItem(Sx::Object shop, std::string_view itemId) {
    auto res = shop.TryCall<bool>("TryPurchase", itemId);
    if (!res) {
        if (res.HasException()) {
            SX_LOG_ERROR("Shop", "Managed exception during TryPurchase:\n%s",
                         res.Exception().Format().c_str());
        } else {
            SX_LOG_WARN("Shop", "TryPurchase method not found or invalid receiver");
        }
        return;
    }

    SX_LOG_INFO("Shop", "Purchase result: %s", res.Value() ? "OK" : "Declined");
}
```

### 2. Catching Constructor Exceptions on `Class::Instantiate`

```cpp
#include "./SxIL2CPP_v2/api.h"
#include <cstdio>

Sx::Object ConstructWithDiagnostics(Sx::Class cls) {
    Sx::Exception exc{};
    Sx::Object instance = cls.Instantiate(/*callCtor=*/true, exc);
    if (!instance && exc) {
        std::printf("Constructor threw: %s\nStack:\n%s\n",
                    exc.Message().c_str(),
                    exc.StackTrace().c_str());
    }
    return instance;
}
```

### 3. Inspecting Custom Fields on a Derived C# Exception

Because `Exception` wraps `Il2CppException*` (an `Il2CppObject*` subclass), you can wrap `exc.AsObjectRaw()` in [Object](Object.md) to read custom exception properties like `HResult` or `ParamName`:

```cpp
#include "./SxIL2CPP_v2/api.h"

void InspectExceptionExtras(Sx::Exception exc) {
    if (!exc) return;
    Sx::Object excObj(exc.AsObjectRaw());
    std::string typeName = excObj.GetClass().FullName();
    int32_t hresult = excObj.GetField<int32_t>("_HResult");
    SX_LOG_ERROR("Exc", "%s (0x%08X): %s", typeName.c_str(), hresult, exc.Message().c_str());
}
```

---

## Gotchas & Best Practices

> [!NOTE]
> **`Sx::InvokeResult<R>` vs `Sx::Result<T>`**
> `Sx::InvokeResult<R>` (in `API/Exception.hpp`) specifically captures **managed IL2CPP exceptions** (`Il2CppException*`) from `TryRuntimeInvoke` / `TryCall` / `MirrorMethod::TryInvoke`. For native C++ API errors (export lookup, hooking, binary parsing, I/O), SxIL2CPP_v2 uses `Sx::Result<T>` and `Sx::Error` in [Result & Error](../02%20-%20Platform%20&%20Core/Result%20&%20Error.md).

> [!WARNING]
> **Do Not Hold `Sx::Exception` Across Frames Without Rooting**
> `Sx::Exception` inherits `ManagedHandleTag` and is a non-owning pointer to a GC-collected managed exception object. Extract `Format()` / `Message()` / `StackTrace()` into `std::string` immediately on the calling thread, or pin/root `exc.AsObjectRaw()` with [Sx::GcRoot](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) if you need to pass it asynchronously.

> [!TIP]
> **Buffer Truncation Limits in `il2cpp_format_exception` / `il2cpp_format_stack_trace`**
> `Exception::Message()` allocates a 4096-byte buffer for `il2cpp_format_exception` (fallback only) and `Exception::StackTrace()` allocates an 8192-byte buffer for `il2cpp_format_stack_trace`. Deep recursive stack overflows may be truncated cleanly with null-termination at 8 KiB.

---

## Cross-References (XRefs)

- **Layer MOC**: [_API & Reflection MOC](_API%20&%20Reflection%20MOC.md)
- **Producers**: [Method](Method.md) (`TryRuntimeInvoke`) · [Object](Object.md) (`TryCall`) · [Class](Class.md) (`Instantiate`) · [Mirror](Mirror.md) (`MirrorMethod::TryInvoke`, `Try_<Name>`)
- **GC & Core Types**: [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) · [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md) · [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [Result & Error](../02%20-%20Platform%20&%20Core/Result%20&%20Error.md) · [Log](../02%20-%20Platform%20&%20Core/Log.md)
- **Diagnostics & Stack Traces**: [Diagnostics & StackWalk](../04%20-%20System%20Types/Diagnostics%20&%20StackWalk.md) · [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md)
