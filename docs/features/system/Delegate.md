# Sx::Delegate & MulticastDelegate

`Sx::Delegate` and `Sx::MulticastDelegate` are pointer-sized handles around C#'s `System.Delegate` and `System.MulticastDelegate`. They are mainly used to inspect existing game callbacks, call them from C++, list every subscribed handler, and combine or remove delegates.

**Include:** `#include "./SxIL2CPP_v2/include.h"` (or `#include "./SxIL2CPP_v2/system.h"`) · **Header:** `include/SxIL2CPP/System/Delegate.hpp`

## Quick Examples

### 1. Inspect a game delegate's target and method

```cpp
Sx::Delegate onDeath = playerObj.GetField<Sx::Delegate>("OnDeath");
if (onDeath.Valid()) {
    Sx::Object target = onDeath.Target();        // nullptr for static methods
    Sx::Method method = onDeath.GetMethod();     // Underlying Sx::Method
    void*      entry  = onDeath.MethodPtr();     // Native function pointer

    SX_LOG_INFO("Del", "Calls %.*s (static=%d)",
                (int)method.Name().size(), method.Name().data(), !target.Valid());
}
```

### 2. Invoke an existing game delegate safely

```cpp
Sx::Delegate onScore = hudObj.GetField<Sx::Delegate>("OnScoreChanged");
if (onScore.Valid()) {
    // Call the delegate's managed Invoke(...) method via AsObject()
    auto res = onScore.AsObject().TryCall<void>("Invoke", 250);
    if (!res.Ok()) {
        SX_LOG_WARN("Del", "Delegate threw: %s", res.Exception().Message().c_str());
    }
}
```

### 3. List every handler in a `MulticastDelegate`

```cpp
Sx::MulticastDelegate multi(playerObj.GetField<Sx::Object>("OnHit"));
for (const Sx::Delegate& sub : multi.InvocationList()) {
    Sx::Method m = sub.GetMethod();
    SX_LOG_DEBUG("Sub", "Handler: %s.%.*s",
                 m.DeclaringClass().FullName().c_str(),
                 (int)m.Name().size(), m.Name().data());
}
```

### 4. Combine, remove, and extract raw delegate pointers

```cpp
Sx::Delegate combined = Sx::Delegate::Combine(firstDel, secondDel);
Sx::Delegate trimmed  = Sx::Delegate::Remove(combined, firstDel);

Il2CppObject* rawDel = combined.Raw();           // Raw pointer for hooks or C-API
Sx::GcRoot<Il2CppObject> root(combined.Raw());   // Keep alive across frames
setCallbackMethod.Invoke<void>(gameObj, combined); // Auto-unwraps Sx::Delegate
```

## Key APIs

| API | What it does |
|---|---|
| `Raw()` / `Valid()` / `AsObject()` | Extracts `Il2CppObject*`, checks non-null, or views as `Sx::Object`. |
| `MethodPtr()` / `InvokeImpl()` | Reads the delegate's runtime-probed native function and invoke pointers. |
| `Target()` | Returns the bound `Sx::Object` receiver (`!Valid()` if static). |
| `GetMethod()` | Returns the underlying `Sx::Method` referenced by the delegate. |
| `Delegate::Combine(a, b)` | Null-safe `System.Delegate.Combine(a, b)` returning a new combined delegate. |
| `Delegate::Remove(source, value)` | Null-safe `System.Delegate.Remove(source, value)`. |
| `MulticastDelegate::AsDelegate()` | Converts a `MulticastDelegate` handle to `Sx::Delegate`. |
| `MulticastDelegate::InvocationList()` | Returns `std::vector<Sx::Delegate>` with every target delegate in the chain. |

## Good to Know

- `Sx::Delegate` and `Sx::MulticastDelegate` are non-owning handles (`sizeof == void*`); store `.Raw()` in `Sx::GcRoot<Il2CppObject>` to keep a delegate alive across frames.
- `Delegate::Combine` and `Delegate::Remove` return a **new** delegate object (just like in C#), so write the result back to the game field or event if needed.
- To create a brand-new managed delegate backed by a C++ lambda, use [`Sx::ManagedCallback`](ManagedCallback.md).

## See Also

- [`Sx::ManagedCallback` & `EventSubscription`](ManagedCallback.md)
- [`Sx::Event`](../api/Event.md)
- [`Sx::Method`](../api/Method.md)
- [`Sx::GcRoot`](../core/GcHandle.md)
- [Back to All Features](../../APIReference.md)
