# Sx::Exception

`Sx::Exception` is a lightweight handle wrapping `Il2CppException*`, and `Sx::InvokeResult<R>` is the result wrapper returned by safe managed calls. They are mainly used to catch and log C# exceptions from `TryRuntimeInvoke()`, `TryCall()`, `MirrorMethod::TryInvoke()`, and `Class::Instantiate()` without crashing the native thread.

Include: `#include "./SxIL2CPP_v2/api.h"` (or `#include "./SxIL2CPP_v2/include/SxIL2CPP/API/Exception.hpp"`) · Header: `include/SxIL2CPP/API/Exception.hpp`

## Quick Examples

### 1. Inspect a return value or C# exception from `TryRuntimeInvoke`

```cpp
Sx::Method calc = combatCls.Method("CalculateDamage", 1);
Sx::InvokeResult<float> res = calc.TryRuntimeInvoke<float>(enemyObj, 25.0f);

if (res.Ok()) {
    SX_LOG_INFO("Combat", "Damage = %.1f", res.Value());
} else if (res.HasException()) {
    Sx::Exception ex = res.Exception();
    SX_LOG_WARN("Combat", "C# threw: %s\n%s",
                ex.Message().c_str(), ex.StackTrace().c_str());
}
```

### 2. Handle a `void` managed call safely

```cpp
Sx::InvokeResult<void> res = playerObj.TryCall<void>("Teleport", targetPos);
if (!res) {
    if (res.HasException()) {
        SX_LOG_ERROR("Teleport", "%s", res.Exception().Format().c_str());
    } else {
        SX_LOG_ERROR("Teleport", "Method or target object was invalid");
    }
}
```

### 3. Capture constructor exceptions during `Class::Instantiate`

```cpp
Sx::Exception ctorExc{};
Sx::Object instance = itemCls.Instantiate(/*callCtor=*/true, ctorExc);

if (!instance && ctorExc) {
    SX_LOG_ERROR("Spawn", "Item ctor failed: %s", ctorExc.Format().c_str());
}
```

## Key APIs

| API | What it does |
|---|---|
| `Exception::Valid()` / `operator bool()` / `Raw()` | Checks if `Il2CppException*` is non-null or returns the raw pointer |
| `Exception::AsObjectRaw()` | Casts the exception to `Il2CppObject*` |
| `Exception::Message()` | Extracts the C# exception message string (UTF-8) |
| `Exception::StackTrace()` | Formats the managed C# stack trace string |
| `Exception::Format()` | Returns a combined formatted message and stack trace |
| `InvokeResult<R>::Ok()` / `operator bool()` | Returns `true` when the call succeeded with no exception |
| `InvokeResult<R>::HasException()` / `Exception()` | Checks for and retrieves the thrown `Sx::Exception` |
| `InvokeResult<R>::Value()` | Accesses the returned `R` value (available when `R` is not `void`) |
| `InvokeResult<R>::Success(...)` / `Failure(exc)` | Factory helpers to construct success or failure results |

## Good to Know

- `!res.Ok()` can mean either a C# exception was thrown **or** the method/object handle was invalid — always check `res.HasException()` before printing `res.Exception()`.
- `Sx::Exception` is a non-owning `ManagedHandle` (`sizeof == sizeof(void*)`), so read `Message()` or `Format()` right away instead of keeping the raw handle across frames.
- Fast direct calls (`Method::Invoke`, `MirrorMethod::CallDirect`) do **not** catch C# exceptions; use `TryRuntimeInvoke`, `Object::TryCall`, or `MirrorMethod::TryInvoke` whenever managed code may throw.

## See Also

- [Sx::Method](Method.md) — `TryRuntimeInvoke<R>()` managed method calls
- [Sx::Object](Object.md) — `TryCall<R>()` dynamic exception-safe calls
- [Sx::Class](Class.md) — `Instantiate(callCtor, outException)`
- [Result](../core/Result.md) — Native C++ `Sx::Result<T>` error handling
- [Back to All Features](../../APIReference.md)
